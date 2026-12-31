// =============================================================================
// comms.cpp
//
// Comms — serial-port and TCP-socket communication layer for MIPS/AMPS devices.
// Handles connection, command send/receive (ACK/NAK + timeout retry), ADC
// streaming, async message buffering, and binary file transfer.
//
// Depends on:  comms.h
// Author:      Gordon Anderson, GAA Custom Electronics, LLC
// Revised:     March 2026   — Phase 3 refactoring
//              May 2026     — readData2RingBuffer rewrite:
//                           - Removed waitForReadyRead(0) (ineffective, misleading)
//                           - Added serial null guard before port access
//                           - Added bytesAvailable() pre-check with 1 ms
//                             waitForReadyRead() to bridge Windows USB-serial
//                             driver timing gap (readyRead fires before bytes
//                             are visible to bytesAvailable())
//                           - DataReady emitted only when bytes actually read
//                           - pollLoop() calls readData2RingBuffer() directly
//                             instead of emitting serial->readyRead() externally
//              July 2026
//                           - Added support for UPD device scanning and connecting
// Copyright 2026 GAA Custom Electronics, LLC. All rights reserved.
// =============================================================================
#include <QElapsedTimer>
#include <QSerialPort>
#include <QtSerialPort/QtSerialPort>
#include <QStringView>
#include <qeventloop.h>
#include "comms.h"
#include "quadscanreader.h"

/*! \brief Comms::Comms
 * Initialises the serial port or TCP socket for communication with MIPS.
 * Connects all signals required for incoming data and connection-state events.
 */
Comms::Comms(SettingsDialog *settings, QString Host, QStatusBar *statusbar)
    : QObject(nullptr)
{
    p = settings->settings();
    sb = statusbar;
    client_connected = false;
    host = Host;
    properties = nullptr;
    serial = new QSerialPort(this);
    keepAliveTimer = new QTimer;
    reconnectTimer = new QTimer;
    connect(&client, &QTcpSocket::readyRead, this, &Comms::readData2RingBuffer);
    connect(serial, &QSerialPort::readyRead, this, &Comms::readData2RingBuffer);
    connect(&client, &QTcpSocket::connected, this, &Comms::connected);
    connect(&client, &QTcpSocket::disconnected, this, &Comms::disconnected);
    connect(&client, &QIODevice::aboutToClose, this, &Comms::slotAboutToClose);
    connect(keepAliveTimer, &QTimer::timeout, this, &Comms::slotKeepAlive);
    connect(reconnectTimer, &QTimer::timeout, this, &Comms::slotReconnect);
    connect(&pollTimer, &QTimer::timeout, this, &Comms::pollLoop);
}

Comms::Comms(const QString &host, int port, QStatusBar *statusbar)
    : QObject(nullptr)
{
    sb = statusbar;
    client_connected = false;
    this->host = host;
    properties = nullptr;
    serial = new QSerialPort(this);
    keepAliveTimer = new QTimer;
    reconnectTimer = new QTimer;
    connect(&client, &QTcpSocket::readyRead,    this, &Comms::readData2RingBuffer);
    connect(serial,  &QSerialPort::readyRead,   this, &Comms::readData2RingBuffer);
    connect(&client, &QTcpSocket::connected,    this, &Comms::connectedDevice);
    connect(&client, &QTcpSocket::disconnected, this, &Comms::disconnected);
    connect(&client, &QIODevice::aboutToClose,  this, &Comms::slotAboutToClose);
    connect(keepAliveTimer, &QTimer::timeout,   this, &Comms::slotKeepAlive);
    connect(reconnectTimer, &QTimer::timeout,   this, &Comms::slotReconnect);
    connect(&pollTimer,     &QTimer::timeout,   this, &Comms::pollLoop);
}

/*! \brief Comms::serialPort
 * Returns the underlying QSerialPort pointer. Used by program.cpp for bootloader
 * operations that require direct port manipulation (baud rate, DTR, open/close).
 */
QSerialPort* Comms::serialPort() const
{
    return serial;
}

/*! \brief Comms::version
 * Returns the connected MIPS firmware version as major/minor integers.
 * Call after GetMIPSnameAndVersion() has been executed.
 */
void Comms::version(int &maj, int &min) const
{
    maj = major;
    min = minor;
}

/*! \brief Comms::setProperties
 * Sets the Properties logger used for diagnostics. Call before ConnectToMIPS().
 */
void Comms::setProperties(Properties *prop)
{
    properties = prop;
}

/*! \brief Comms::setHost
 * Sets the TCP hostname or IP address used when connecting over the network.
 * Call before ConnectToMIPS().
 */
void Comms::setHost(const QString &h)
{
    host = h;
}

/*! \brief Comms::splitHostPort
 * Splits a network address entered as "host", "host:port" or "[ipv6]:port"
 * into the host name and the TCP port. host may be a name or an IP address.
 * A bare IPv6 address (more than one ':') is taken as a host with no port.
 * The port defaults to defaultTcpPort (2015). Returns false if a port was
 * given but is not a number from 1 to 65535; the default port is used then.
 */
bool Comms::splitHostPort(const QString &spec, QString *hostName, quint16 *port)
{
    QString h = spec.trimmed();
    QString portText;

    *port = defaultTcpPort;
    if(h.startsWith("["))
    {
        int close = h.indexOf(']');
        if(close > 0)
        {
            QString rest = h.mid(close + 1);
            h = h.mid(1, close - 1);
            if(rest.startsWith(":")) portText = rest.mid(1);
        }
    }
    else if(h.count(':') == 1)
    {
        portText = h.section(':', 1).trimmed();
        h = h.section(':', 0, 0).trimmed();
    }
    *hostName = h;
    if(portText.isEmpty()) return true;
    bool ok;
    uint value = portText.toUInt(&ok);
    if(!ok || value < 1 || value > 65535) return false;
    *port = (quint16)value;
    return true;
}

/*! \brief Comms::setSettings
 * Updates the port/connection settings (port name, baud rate, etc.).
 * Call before ConnectToMIPS() when settings may have changed.
 */
void Comms::setSettings(const SettingsDialog::Settings &s)
{
    p = s;
}

/*! \brief Comms::pollLoop
 * Timer-driven poll: manually triggers readyRead on the serial port if bytes are waiting.
 */
void Comms::pollLoop(void)
{
    readData2RingBuffer();
}

/*! \brief Comms::getchar
 * Returns the next byte from the ring buffer, or 0 if empty.
 */
char Comms::getchar(void)
{
    return rb.getch();
}

/*! \brief Comms::CalculateCRC
 * Computes an 8-bit CRC of the given byte array using the 0x1D generator polynomial.
 */
int Comms::CalculateCRC(QByteArray fdata)
{
    unsigned char generator = 0x1D;
    unsigned char crc = 0;

    for(int i=0; i<fdata.length(); i++)
    {
      crc ^= fdata[i];
      for(int j=0; j<8; j++)
      {
        if((crc & 0x80) != 0)
        {
          crc = ((crc << 1) ^ generator);
        }
        else
        {
          crc <<= 1;
        }
      }
    }
    return crc;
}

// Reads an ADC vector from MIPS. This function will setup for data from the
// serial port and then fill the buffer passed by reference if valid. This
// function does not block. After a vector is received a signal is sent and
// then the system is reset for the next vector. After all vectors are read
// the comms are reset to normal command processing
/*! \brief Comms::GetADCbuffer
 * Arms ADC streaming mode. Redirects incoming data to the ADC state machine
 * until all vectors for the given buffer have been received.
 */
void Comms::GetADCbuffer(quint16 *ADCbuffer, int NumSamples)
{
    if(ADCbuffer == nullptr) return;
    // Save the pointer and maximum length parameters
    ADCbuf = ADCbuffer;
    ADClen = NumSamples;
    ADCstate = WaitingForHeader;
    // Redirect the input data processing to ADC buffer processing
    disconnect(&client, &QTcpSocket::readyRead, nullptr, nullptr);
    disconnect(serial, &QSerialPort::readyRead, nullptr, nullptr);
    connect(&client, &QTcpSocket::readyRead, this, &Comms::readData2ADCBuffer);
    connect(serial, &QSerialPort::readyRead, this, &Comms::readData2ADCBuffer);
}

// Release the ADC buffer collection mode and return the processing routine
// for incoming data to the ringbuffers
/*! \brief Comms::ADCrelease
 * Releases ADC streaming mode and restores normal ring-buffer data processing.
 */
void Comms::ADCrelease(void)
{
    // Connect the data read signal back to the ring buffers
    disconnect(&client, &QTcpSocket::readyRead, nullptr, nullptr);
    disconnect(serial, &QSerialPort::readyRead, nullptr, nullptr);
    connect(&client, &QTcpSocket::readyRead, this, &Comms::readData2RingBuffer);
    connect(serial, &QSerialPort::readyRead, this, &Comms::readData2RingBuffer);
    ADCbuf = nullptr;
}

/*! \brief Comms::QUADcaptureArm
 * Arms QSCAN binary capture. Every byte that arrives from this point until
 * QUADcaptureRelease() is fed to the supplied reader and none of it reaches the
 * command ring buffer.
 *
 * Call this BEFORE sending QSCAN. The firmware ACKs and then streams binary
 * with no gap, so there is no window in which to switch afterwards. The reader
 * syncs on the frame signature and absorbs the ACK on its own, which also makes
 * the caller independent of echoMode.
 */
void Comms::QUADcaptureArm(QUADscanReader *reader)
{
    if(reader == nullptr) return;
    QUADreader    = reader;
    binaryCapture = true;
    disconnect(&client, &QTcpSocket::readyRead, nullptr, nullptr);
    if(serial) disconnect(serial, &QSerialPort::readyRead, nullptr, nullptr);
    connect(&client, &QTcpSocket::readyRead, this, &Comms::readData2QUADreader);
    if(serial) connect(serial, &QSerialPort::readyRead, this, &Comms::readData2QUADreader);
}

/*! \brief Comms::QUADcaptureRelease
 * Restores normal ring buffer routing. Anything still in flight is drained and
 * discarded first: on an early exit there may be bytes left in the port, and a
 * raw 0x06 followed by binary entering the line oriented parser leaves the
 * tokenizer stuck mid line.
 */
void Comms::QUADcaptureRelease(void)
{
    if(client.isOpen())            client.readAll();
    if(serial && serial->isOpen()) serial->readAll();
    disconnect(&client, &QTcpSocket::readyRead, nullptr, nullptr);
    if(serial) disconnect(serial, &QSerialPort::readyRead, nullptr, nullptr);
    connect(&client, &QTcpSocket::readyRead, this, &Comms::readData2RingBuffer);
    if(serial) connect(serial, &QSerialPort::readyRead, this, &Comms::readData2RingBuffer);
    QUADreader    = nullptr;
    binaryCapture = false;
    rb.clear();
}

/*! \brief Comms::readData2QUADreader
 * Slot: hands every received byte to the QSCAN reader.
 *
 * Unlike readData2ADCBuffer this appends both transports rather than letting
 * the serial read overwrite the socket read, and it null checks serial, which
 * is a QPointer on this branch.
 */
void Comms::readData2QUADreader(void)
{
    QByteArray data;

    if(QUADreader == nullptr) return;
    if(client.isOpen()  && (client.bytesAvailable()  > 0)) data  = client.readAll();
    if(serial && serial->isOpen() && (serial->bytesAvailable() > 0)) data += serial->readAll();
    if(data.isEmpty()) return;
    emit QUADbytesReceived(data);
    QUADreader->processData(data);
}

/*! \brief Comms::readData2ADCBuffer
 * Slot: reads incoming bytes and feeds them through the ADC binary framing
 * state machine. Emits ADCvectorReady per vector and ADCrecordingDone when finished.
 */
void Comms::readData2ADCBuffer(void)
{
    int i;
    QByteArray data;
    static quint8 last = 0, *b;
    static int DataPtr;
    static int Vlength=0,Vnum=0;
    static bool Vlast;

    if(ADCbuf == nullptr) return;
    if(client.isOpen()) data = client.readAll();
    if(serial->isOpen()) data = serial->readAll();
    for(i=0;i<data.size();i++)
    {
        switch(ADCstate)
        {
           case WaitingForHeader:
            // look for 0x55, 0xAA. This flags start of data
            if((last == 0x55) && ((quint8)data[i] == 0xAA))
            {
                ADCstate = ReadingHeader;
                DataPtr =0;
                b = (quint8 *)&Vlength;
                continue;
            }
            break;
          case ReadingHeader:
            // Read, 24 bit length, 16 bit vector num, 8 bit last vector flag 0xFF if last
            if(b == nullptr) break;
            if(DataPtr == 0) b[0] = data[i];
            if(DataPtr == 1) b[1] = data[i];
            if(DataPtr == 2) { b[2] = data[i]; b = (quint8 *)&Vnum; }
            if(DataPtr == 3) b[0] = data[i];
            if(DataPtr == 4) b[1] = data[i];
            if(DataPtr == 5)
            {
                if((unsigned char)data[i] == 0xFF) Vlast =  true;
                else Vlast = false;
            }
            DataPtr++;
            if(DataPtr > 5)
            {
                DataPtr = 0;
                ADCstate = ReadingData;
                b = (quint8 *)ADCbuf;
                continue;
            }
            break;
          case ReadingData:
            // Read the data block
            if(b == nullptr) break;
            b[DataPtr++] = data[i];
            if(DataPtr >= (Vlength * 2))
            {
                ADCstate = ReadingTrailer;
            }
            break;
          case ReadingTrailer:
            // look for 0xAE, 0xEA. This flags end of message
            if((last == 0xAE) && ((quint8)data[i] == 0xEA))
            {
                emit ADCvectorReady();
                if(Vlast)
                {
                    ADCstate = ADCdone;
                }
                else ADCstate = WaitingForHeader;
                if(ADCstate == WaitingForHeader) continue;
            }
            if(ADCstate != ADCdone) break;
          case ADCdone:
            // ADC done so send signal
            emit ADCrecordingDone();
            return;
          default:
            last = data[i];
            break;
        }
        last = data[i];
    }
}


/*! \brief Comms::GetMIPSfile
 * Downloads a file from the MIPS SD card and saves it locally.
 * Verifies the transfer with a CRC check.
 */
void Comms::GetMIPSfile(QString MIPSfile, QString LocalFile)
{
    bool ok = false;
    QString FileData;
    char c;
    int len;

    // Send the command to MIPS to get the file
    if(SendCommand("GET," + MIPSfile + "\n"))
    {
       // Now process the data in the ring buffer
       // First read the length
        waitforline(500);
        QString FileSize = getline();
        // Read the hex data stream
        for(int i=0; i<FileSize.toInt(); i+=1024)
        {
            len = 1024;
            if((FileSize.toInt() - i) < 1024) len = FileSize.toInt() - i;
            // Read the block of data
            for(int j=0; j<len*2; j++)
            {
              while((c = getchar()) == 0) QApplication::processEvents();
              if(c == '\n') break;
              FileData += QChar(c);
            }
            // Send "Next" block request
            if((FileSize.toInt()-i) > 1024) SendString("Next\n");
        }
        while(getchar() == 0) QApplication::processEvents();
        if(FileData.length() != 2 * FileSize.toInt())
        {
            // Here if file data block is not the proper size
            QMessageBox::critical(nullptr, tr("File Error"), "Data block size not correct!");
            return;
        }
        // Read the CRC
        waitforline(500);
        QString FileCRC = getline();
        // Convert data to byte array and calculate CRC
        QByteArray fdata;
        fdata.resize(FileSize.toInt());
        for(int i=0; i<FileSize.toInt(); i++)
        {
            fdata[i] = QStringView{FileData}.mid(i*2,2).toUInt(&ok,16);
        }
        if(CalculateCRC(fdata) == FileCRC.toInt())
        {
            // Now save the data to the user selected file
            QFile file(LocalFile);
            file.open(QIODevice::WriteOnly);
            file.write(fdata);
            file.close();
            QMessageBox::information(nullptr, tr("File saved"), "File from MIPS read and saved successfully!");
        }
        else
        {
            // Here with file CRC error, raise error message
            QMessageBox::critical(nullptr, tr("File Error"), "CRC error!");
        }
    }
}

/*! \brief Comms::PutMIPSfile
 * Uploads a local file to the MIPS SD card in 1 KB chunks.
 * Appends a CRC for integrity verification.
 */
void Comms::PutMIPSfile(QString MIPSfile, QString LocalFile)
{
    QByteArray fdata;
    int fsize,len;
    QString dblock,res;

    // open the local file to send and read the data
    QFile file(LocalFile);
    file.open(QIODevice::ReadOnly);
    fdata = file.readAll();
    // Convert the data into a ascii hex string
    for(int i=0; i<file.size(); i++)
    {
         dblock += QString().asprintf("%02x",(unsigned char)fdata[i]);
    }
    fsize = file.size();
    file.close();
    // Send the data to MIPS
    if(SendCommand("PUT," + MIPSfile + "," + QString().number(fsize) + "\n"))
    {
        for(int i=0; i<dblock.length(); i+=1024)
        {
            len = 1024;
            if((dblock.length() - i) < 1024) len = dblock.length() - i;
            // Send this in chunks in case the sender is a lot faster than MIPS
            for(int k=0;k<len;k+=128)
            {
                if(len > (k + 128)) SendString(dblock.mid(i+k,128));
                else SendString(dblock.mid(i+k,len - k));
                if(serial->isOpen()) serial->waitForBytesWritten();
                if(client.isOpen()) client.waitForBytesWritten();
                msDelay(5);
            }
            //SendString(dblock.mid(i,len));
            if((len == 1024) && ((dblock.length() - i) != 1024))
            {
               waitforline(1000);
               if((res = getline()) == "")
                {
                    // Here if we timed out, display error and exit
                    QMessageBox::critical(nullptr, tr("Data read error"), "Timedout waiting for data from MIPS!");
                    return;
                }
            }
            QApplication::processEvents();
        }
        SendString("\n");
        SendString(QString().number(CalculateCRC(fdata)) + "\n");
        QMessageBox::information(nullptr, tr("File saved"), "File sent to MIPS!");
    }
}

/*! \brief Comms::GetEEPROM
 * Reads the EEPROM of the named board module and saves the data locally.
 */
void Comms::GetEEPROM(QString FileName, QString Board, int Addr)
{
    bool ok = false;
    QString FileData;

    // Send the command to MIPS to get the file
    if(SendCommand("GETEEPROM," + Board + "," + QString().asprintf(",%x\n",Addr)))
    {
       // Now process the data in the ring buffer
       // First read the length
        waitforline(500);
        QString FileSize = getline();
        // Read the hex data stream
        waitforline(1000);
        FileData = getline();
        if(FileData.length() != 2 * FileSize.toInt())
        {
            // Here if file data block is not the proper size
            QMessageBox::critical(nullptr, tr("File Error"), "Data block size not correct!");
            return;
        }
        // Read the CRC
        waitforline(500);
        QString FileCRC = getline();
        // Convert data to byte array and calculate CRC
        QByteArray fdata;
        fdata.resize(FileSize.toInt());
        for(int i=0; i<FileSize.toInt(); i++)
        {
            fdata[i] = QStringView{FileData}.mid(i*2,2).toUInt(&ok,16);
        }
        if(CalculateCRC(fdata) == FileCRC.toInt())
        {
            // Now save the data to the user selected file
            QFile file(FileName);
            file.open(QIODevice::WriteOnly);
            file.write(fdata);
            file.close();
            QMessageBox::information(nullptr, tr("File saved"), "EEPROM from MIPS read and saved successfully!");
        }
        else
        {
            // Here with file CRC error, raise error message
            QMessageBox::critical(nullptr, tr("File Error"), "CRC error!");
        }
    }
}

/*! \brief Comms::GetARBFLASH
 * Reads the ARB module FLASH memory and saves it to a local file.
 */
void Comms::GetARBFLASH(QString FileName)
{
    bool ok = false;
    QString FileData;

    if(SendCommand("GETFLASH\n"))
    {
       // Now process the data in the ring buffer
       // First read the length
        waitforline(500);
        QString FileSize = getline();
        // Read the hex data stream
        waitforline(1000);
        FileData = getline();
        if(FileData.length() != 2 * FileSize.toInt())
        {
            // Here if file data block is not the proper size
            QMessageBox::critical(nullptr, tr("File Error"), "Data block size not correct!");
            return;
        }
        // Read the CRC
        waitforline(500);
        QString FileCRC = getline();
        // Convert data to byte array and calculate CRC
        QByteArray fdata;
        fdata.resize(FileSize.toInt());
        for(int i=0; i<FileSize.toInt(); i++)
        {
            fdata[i] = QStringView{FileData}.mid(i*2,2).toUInt(&ok,16);
        }
        if(CalculateCRC(fdata) == FileCRC.toInt())
        {
            // Now save the data to the user selected file
            QFile file(FileName);
            file.open(QIODevice::WriteOnly);
            file.write(fdata);
            file.close();
            QMessageBox::information(nullptr, tr("File saved"), "FLASH from ARB read and saved successfully!");
        }
        else
        {
            // Here with file CRC error, raise error message
            QMessageBox::critical(nullptr, tr("File Error"), "CRC error!");
        }
    }
}

/*! \brief Comms::PutARBFLASH
 * Writes a local file to the ARB module FLASH memory.
 */
void Comms::PutARBFLASH(QString FileName)
{
    //QString FileData;
    QString dblock;
    QByteArray fdata;

    if(SendCommand("PUTFLASH\n"))
    {
        // open the local file to send and read the data
        QFile file(FileName);
        file.open(QIODevice::ReadOnly);
        fdata = file.readAll();
        // Convert the data into a ascii hex string
        for(int i=0; i<file.size(); i++)
        {
             dblock += QString().asprintf("%02x",(unsigned char)fdata[i]);
        }
        SendString(QString().number(file.size()) + "\n");
        file.close();
        // Send the data to ARB
        SendString(dblock + "\n");
        SendString(QString().number(CalculateCRC(fdata)) + "\n");
        QMessageBox::information(nullptr, tr("FLASH write"), "ARB module FLASH Written!");
    }
}

/*! \brief Comms::PutEEPROM
 * Writes a local file to the EEPROM of the named board module.
 */
void Comms::PutEEPROM(QString FileName, QString Board, int Addr)
{
    //QString FileData;
    QString dblock;
    QByteArray fdata;

    // Send the command to MIPS to get the file
    if(SendCommand("PUTEEPROM," + Board + QString().asprintf(",%x\n",Addr)))
    {
        // open the local file to send and read the data
        QFile file(FileName);
        file.open(QIODevice::ReadOnly);
        fdata = file.readAll();
        // Convert the data into a ascii hex string
        for(int i=0; i<file.size(); i++)
        {
             dblock += QString().asprintf("%02x",(unsigned char)fdata[i]);
        }
        SendString(QString().number(file.size()) + "\n");
        file.close();
        // Send the data to MIPS
        SendString(dblock + "\n");
        SendString(QString().number(CalculateCRC(fdata)) + "\n");
        QMessageBox::information(nullptr, tr("EEPROM write"), "MIPS module's EEPROM Written!");
    }
}

/*! \brief Comms::ARBupload
 * Uploads a local file to the ARB module at the given flash address in 512-byte chunks.
 */
void Comms::ARBupload(QString Faddress, QString FileName)
{
    QByteArray fdata;
    int fsize,len;
    QString dblock,res;

    // open the local file to send and read the data
    QFile file(FileName);
    file.open(QIODevice::ReadOnly);
    fdata = file.readAll();
    // Convert the data into a ascii hex string
    for(int i=0; i<file.size(); i++)
    {
         dblock += QString().asprintf("%02x",(unsigned char)fdata[i]);
    }
    fsize = file.size();
    file.close();
    // Send the data to ARB
    if(SendCommand("ARBPGM," + Faddress + "," + QString().number(fsize) + "\n" ))
    {
        for(int i=0; i<dblock.length(); i+=512)
        {
            len = 512;
            if((dblock.length() - i) < 512) len = dblock.length() - i;
            // Send this in chunks in case the sender is a lot faster than MIPS
            for(int k=0;k<len;k+=128)
            {
                if(len > (k + 128)) SendString(dblock.mid(i+k,128));
                else SendString(dblock.mid(i+k,len - k));
                if(serial->isOpen()) serial->waitForBytesWritten();
                if(client.isOpen()) client.waitForBytesWritten();
                msDelay(10);
            }
            if(len == 512)
            {
                waitforline(2000);
                if((res = getline()) == "")
                {
                    // Here if we timed out, display error and exit
                    QMessageBox::critical(nullptr, tr("Data read error"), "Timedout waiting for data from ARB!");
                    return;
                }
            }
            QApplication::processEvents();
        }
        SendString("\n");
        SendString(QString().number(CalculateCRC(fdata)) + "\n");
        QMessageBox::information(nullptr, tr("File saved"), "File uploaded to ARB FLASH!");
    }
}

/*! \brief Comms::SendString (named overload)
 * Sends a raw string to MIPS only if the name matches this instance's MIPSname.
 */
bool Comms::SendString(QString name, QString message)
{
    if((name == MIPSname) || (name == "")) return SendString(message);
    return false;
}

/*! \brief Comms::SendString
 * Writes a raw string to the open serial port or TCP socket without
 * waiting for a response. Long strings (>100 chars) are sent in 100-byte chunks.
 */
bool Comms::SendString(QString message)
{
    if(serialBusy)
    {
        if(properties != nullptr) properties->Log("SendString is busy!");
        return false;
    }
    serialBusy = true;
    if (!portOpen())
    {
        if(!MIPSname.isEmpty()) sb->showMessage(MIPSname + " SS Disconnected!",2000);
        else sb->showMessage("SS Disconnected!",2000);
        serialBusy = false;
        return true;
    }
    if(client.isOpen()) keepAliveTimer->setInterval(600000);
    if (serial->isOpen())
    {
        QString m;
        if(message.length() > 100) for(int i=0;i<message.length();i++)
        {
            m = message.at(i);
            serial->write(m.toLocal8Bit());
            if(((i+1) % 100) == 0)
            {
                if(serial->isOpen()) serial->waitForBytesWritten();
                if(client.isOpen()) client.waitForBytesWritten();
                msDelay(10);
            }
        }
        else serial->write(message.toLocal8Bit());
    }
    if (client.isOpen()) client.write(message.toLocal8Bit());
    serialBusy = false;
    return true;
}

/*! \brief Comms::enableAsyncMessages
 * Enables or disables asynchronous (unsolicited) message buffering. When enabled,
 * allocates a secondary ring buffer; when disabled, releases it.
 */
void Comms::enableAsyncMessages(bool enable)
{
    if(enable)
    {
        if(mrb == nullptr) mrb = new RingBuffer;
    }
    else
    {
        delete mrb;
        mrb = nullptr;
    }
}

/*! \brief processAsyncMessages processes incoming messages from MIPS asynchronously.
 * This function reads lines from the ring buffer and sends them to MIPS message ringbuffer
 * if it is set up. It will continue to read lines until there are no more lines available.
 * This is useful for processing messages that are sent by MIPS without blocking the main thread.
 */
void Comms::processAsyncMessages(void)
{
    bool acknak = false;

    if(mrb == nullptr) return;
    while(true)
    {
        waitforline(-1);
        if(rb.numLines() > 0)
        {
            QString res = rb.getline(&acknak);
            if(acknak == false) mrb->putString(res + "\n");
        }
        else break;
    }
}

/*! \brief getAsyncMessage retrieves a message from the MIPS message ringbuffer.
 * This function checks if the MIPS message ringbuffer is set up and then retrieves a line
 * from it. If there are no lines available, it returns an empty string.
 * This is useful for retrieving messages that are sent by MIPS asynchronously.
 */
QString Comms::getAsyncMessage(void)
{
    if(mrb == nullptr) return "";
    QString res = mrb->getline();
    if(res == "") return "";
    return res;
}

// =============================================================================
// Systems that stop answering
//
// SendCommand() and SendMessage() run on the GUI thread and wait up to 2 seconds for
// a reply. A panel reads many values each update, so a system that did not answer
// froze the application. When a command, tried twice, and then a short check all get
// no reply at all, the system is marked as not answering. From then on nothing is
// read from it, except for the check, every 2 seconds, until it replies.
// =============================================================================

/*! \brief Comms::portOpen
 * True if there is a connection to send on. A TCP socket that the other side has
 * closed can still be "open" to Qt, so its state is what counts.
 */
bool Comms::portOpen(void) const
{
    return (serial && serial->isOpen()) || (client.state() == QAbstractSocket::ConnectedState);
}

/*! \brief Comms::setAnswering
 * Records if the system is answering, and logs a change.
 */
void Comms::setAnswering(bool ok)
{
    if(answering == ok) return;
    answering = ok;
    QString msg = MIPSname + (ok ? tr(" is answering again") : tr(" is not answering"));
    sb->showMessage(msg);
    if(properties != nullptr) properties->Log(msg);
}

/*! \brief Comms::drainReplies
 * Reads until nothing has come in for 50 mS. A system that was only busy answers
 * everything it was sent, and those replies must not be taken for later ones.
 */
void Comms::drainReplies(void)
{
    QElapsedTimer total, quiet;

    total.start();
    quiet.start();
    while((quiet.elapsed() < 50) && (total.elapsed() < 1000))
    {
        rb.clear();
        readData2RingBuffer();
        if(rb.numLines() > 0) quiet.restart();
    }
    rb.clear();
}

/*! \brief Comms::checkAnswering
 * Asks the system for its name, with a short wait. Any line that comes in, also a late
 * reply to an earlier command, shows that it is there. Called with serialBusy set.
 */
bool Comms::checkAnswering(void)
{
    lastCheck.start();
    processAsyncMessages();
    rb.clear();
    if(serial->isOpen()) serial->write("GNAME\n");
    if(client.isOpen())  client.write("GNAME\n");
    waitforline(checkTimeout);
    bool ok = rb.numLines() > 0;
    if(ok) drainReplies();
    setAnswering(ok);
    return ok;
}

/*! \brief Comms::SendCommand (named overload)
 * Sends a command to MIPS only if the name matches this instance's MIPSname.
 */
bool Comms::SendCommand(QString name, QString message)
{
    if((name == MIPSname) || (name == "")) return(SendCommand(message));
    return false;
}

/*! \brief SendCommand sends a command to MIPS and waits for a response.
 * This function is used to send commands to MIPS and receive the response.
 * The function will return true if the command was sent successfully or false
 * if there was an error or timeout.
 */
bool Comms::SendCommand(QString message)
{
    QString res;
    bool    hasacknak=false;
    bool    replied=false;

    if(commandLog != nullptr) commandLog->append(message);
    if(serialBusy)
    {
        if(properties != nullptr) properties->Log("SendCommand is busy!");
        return false;
    }
    serialBusy = true;
    if (!portOpen())
    {
        if(!MIPSname.isEmpty()) sb->showMessage(MIPSname + " SC Disconnected!",2000);
        else sb->showMessage("SC Disconnected!",2000);
        serialBusy = false;
        return true;
    }
    if(client.isOpen()) keepAliveTimer->setInterval(600000);
    // A setting for a system that is not answering is sent once, without the long wait
    if(!answering && (lastCheck.elapsed() >= retryInterval)) checkAnswering();
    const bool wait = answering;
    for(int i=0;(i<(wait ? 2 : 1)) && portOpen();i++)
    {
        processAsyncMessages();
        rb.clear();
        if (serial->isOpen())
        {
            QString m;
            if(message.length() > 100) for(int j=0;j<message.length();j++)
            {
                m = message.at(j);
                serial->write(m.toLocal8Bit());
                if(((j+1) % 100) == 0)
                {
                    if(serial->isOpen()) serial->waitForBytesWritten();
                    if(client.isOpen()) client.waitForBytesWritten();
                    msDelay(10);
                }
            }
            else serial->write(message.toLocal8Bit());
        }
        if (client.isOpen()) client.write(message.toLocal8Bit());
        if(!wait) waitforline(100);
        else if(message.length() > 100) waitforline(3000);
        else waitforline(1000);
        if(rb.numLines() > 0) replied = true;
        while(rb.numLines() >= 1)
        {
            res = rb.getline(&hasacknak);
            if(!wait)
            {
                // It is back. This can be the reply to something older, so it says
                // nothing about this command.
                drainReplies();
                setAnswering(true);
                break;
            }
            if((mrb != nullptr) && (hasacknak == false))
            {
                // If there is a message ring buffer, put the response into it
                mrb->putString(res + "\n");
                waitforline(100);
                continue; // Continue to read more lines if available
            }
            if(res == "") {serialBusy = false; return true;}
            if(res == "?")
            {
                res = message + " :NAK";
                if(!MIPSname.isEmpty()) sb->showMessage(MIPSname + ", " + res.toLocal8Bit(),2000);
                else sb->showMessage(res.toLocal8Bit(),2000);
                serialBusy = false;
                return false;
            }
            break;
        }
    }
    // Here if the message transaction timed out
    if(wait && !replied && portOpen() && !binaryCapture && !MIPSname.isEmpty()) checkAnswering();
    res = message + (answering ? " :Timeout" : " :Not confirmed, no reply");
    if(!MIPSname.isEmpty()) sb->showMessage(MIPSname + ", " + res.toLocal8Bit(),2000);
    else sb->showMessage(res.toLocal8Bit(),2000);
    serialBusy = false;
    return true;
}

/*! \brief Comms::SendMessage (named overload)
 * Sends a message to MIPS and returns the response, only if name matches MIPSname.
 */
QString Comms::SendMessage(QString name, QString message)
{
    if((name == MIPSname) || (name == "")) return SendMessage(message);
    return "";
}


/*! \brief Comms::SendMess (named overload)
 * Convenience alias for SendMessage(name, message).
 */
QString Comms::SendMess(QString name, QString message)
{
    if((name == MIPSname) || (name == "")) return SendMessage(message);
    return "";
}

/*! \brief waitforline waits for a line to be received from MIPS.
 * This function will block until a line is received or the timeout expires.
 * If the timeout is 0 then it will wait indefinitely until a line is received.
 * If the timeout is -1 then it will read data from the serial port without waiting.
 */
void Comms::waitforline(int timeout)
{
    QElapsedTimer timer;

    if(timeout == 0)
    {
        while(1)
        {
            readData2RingBuffer();
            if((rb.numLines() > 0) || !portOpen()) break;
        }
        return;
    }
    if(timeout == -1)
    {
        readData2RingBuffer();
        return;
    }
    timer.start();
    while(timer.elapsed() < timeout)
    {
        readData2RingBuffer();
        if((rb.numLines() > 0) || !portOpen()) break;     // a TCP connection can close here
    }
}

/*! \brief SendMessage sends a message to MIPS and waits for a response.
 * This function is used to send commands to MIPS and receive the response.
 * The function will return the response string or an empty string if there
 * was a timeout or error.
 */
QString Comms::SendMessage(QString message)
{
    QString res;
    bool    hasacknak=false;
    bool    replied=false;

    if(serialBusy)
    {
        if(properties != nullptr) properties->Log("SendMessage is busy!");
        return "";
    }
    serialBusy = true;
    if (!portOpen())
    {
        if(!MIPSname.isEmpty()) sb->showMessage(MIPSname + " SM Disconnected!",2000);
        else sb->showMessage("SM Disconnected!",2000);
        serialBusy = false;
        return "";
    }
    if(client.isOpen()) keepAliveTimer->setInterval(600000);
    if(!answering && ((lastCheck.elapsed() < retryInterval) || !checkAnswering()))
    {
        serialBusy = false;
        return "";
    }
    for(int i=0;(i<2) && portOpen();i++)
    {
        processAsyncMessages();
        rb.clear();
        if (serial->isOpen())
        {
            QString m;
            if(message.length() > 100) for(int j=0;j<message.length();j++)
            {
                m = message.at(j);
                serial->write(m.toLocal8Bit());
                if(((j+1) % 100) == 0)
                {
                    if(serial->isOpen()) serial->waitForBytesWritten();
                    if(client.isOpen()) client.waitForBytesWritten();
                    msDelay(10);
                }
            }
            else serial->write(message.toLocal8Bit());
        }
        if (client.isOpen()) client.write(message.toLocal8Bit());
        if(message.length() > 100) waitforline(3000);
        else waitforline(1000);
        if(rb.numLines() > 0) replied = true;
        while(rb.numLines() >= 1)
        {
            res = rb.getline(&hasacknak);
            if((mrb != nullptr) && (hasacknak == false))
            {
                // If there is a message ring buffer, put the response into it
                mrb->putString(res + "\n");
                waitforline(100);
                continue; // Continue to read more lines if available
            }
                serialBusy = false;
            if(res != "") return res;
        }
    }
    // Here if the message transaction timed out
    if(!replied && portOpen() && !binaryCapture && !MIPSname.isEmpty()) checkAnswering();
    res = message + " :Timeout";
    if(!MIPSname.isEmpty()) sb->showMessage(MIPSname + ", " + res.toLocal8Bit(),2000);
    else sb->showMessage(res.toLocal8Bit(),2000);
    res = "";
    serialBusy = false;
    return res;
}

/*! \brief Comms::SendMess
 * Convenience alias for SendMessage(message).
 */
QString Comms::SendMess(QString message)
{
    return SendMessage(message);
}

/*! \brief Comms::Transact sends one command and reports ACK / NAK / timeout.
 *
 * Unlike SendMessage() and SendCommand() this tells the three outcomes apart
 * (an ACK-only reply is a success here, not a timeout, and a timeout is never
 * reported as success) and can collect a multi-line reply, which GSYSCALLS and
 * GCMDS need. It makes a single attempt: the caller decides whether a retry is
 * safe.
 *
 * \param message    The command, including its trailing "\n".
 * \param lines      If not null, receives the reply's data lines (ACK/NAK bytes
 *                   and line endings removed). The data that follows the ACK on
 *                   its own line is the first element.
 * \param timeoutMs  How long to wait for the ACK/NAK (raised to 3 s for lines
 *                   over 100 characters, as SendMessage does).
 * \param idleMs     0: return as soon as the first reply line is complete.
 *                   >0: keep collecting lines until the device has been silent
 *                   for this long (replies with no terminator, like GCMDS).
 *                   The reply is read straight from the port (not through the
 *                   10,000 character ring buffer), so its length is unlimited.
 *
 * Lines that arrive before the ACK/NAK are device chatter (an echoed command,
 * an unsolicited message): they go to the async message buffer if there is
 * one and are otherwise dropped.
 */
Comms::ReplyStatus Comms::Transact(const QString &message, QStringList *lines, int timeoutMs, int idleMs)
{
    if(lines != nullptr) lines->clear();
    if(serialBusy)
    {
        if(properties != nullptr) properties->Log("Transact is busy!");
        return ReplyTimeout;
    }
    if (!portOpen())
    {
        if(!MIPSname.isEmpty()) sb->showMessage(MIPSname + " TX Disconnected!",2000);
        else sb->showMessage("TX Disconnected!",2000);
        return ReplyTimeout;
    }
    if(binaryCapture) return ReplyTimeout;   // a QSCAN capture owns the port
    serialBusy = true;
    if(client.isOpen()) keepAliveTimer->setInterval(600000);
    processAsyncMessages();
    rb.clear();

    // Send, pacing long lines the same way SendMessage does (the firmware's
    // serial buffer is small).
    if (serial->isOpen())
    {
        if(message.length() > 100) for(int j=0;j<message.length();j++)
        {
            serial->write(message.mid(j, 1).toLocal8Bit());
            if(((j+1) % 100) == 0)
            {
                if(serial->isOpen()) serial->waitForBytesWritten();
                if(client.isOpen()) client.waitForBytesWritten();
                msDelay(10);
            }
        }
        else serial->write(message.toLocal8Bit());
    }
    if (client.isOpen()) client.write(message.toLocal8Bit());

    int firstWait = timeoutMs;
    if(message.length() > 100 && firstWait < 3000) firstWait = 3000;

    // Read straight from the port into a local buffer rather than through the
    // 10,000 character ring buffer, which silently drops characters when full
    // and so cannot take a long reply like GCMDS arriving in one burst.
    // waitForReadyRead() emits readyRead, whose slot would otherwise move the
    // bytes into the ring buffer before we see them; readReadyBusy makes
    // readData2RingBuffer() stand down for the duration.
    const bool wasReadBusy = readReadyBusy;
    readReadyBusy = true;
    ReplyStatus status = ReplyTimeout;
    QByteArray pending;
    bool gotFirst = false;
    bool done = false;
    QElapsedTimer total, quiet;
    total.start();
    quiet.start();
    while(!done)
    {
        if(client.isOpen())
        {
            if(client.bytesAvailable() == 0) client.waitForReadyRead(1);
            pending += client.readAll();
        }
        if(serial && serial->isOpen())
        {
            if(serial->bytesAvailable() == 0) serial->waitForReadyRead(1);
            pending += serial->readAll();
        }

        int nl;
        while(!done && (nl = pending.indexOf('\n')) >= 0)
        {
            // One line. Keep the ACK / NAK bytes long enough to tell them
            // apart (RingBuffer::getline() merges them into one flag).
            bool ack = false, nak = false;
            QString line;
            for(int i = 0; i < nl; i++)
            {
                const char c = pending.at(i);
                if(c == 0x06)      ack = true;
                else if(c == 0x15) nak = true;
                else if(c != '\r') line += QChar::fromLatin1(c);
            }
            pending.remove(0, nl + 1);

            if(!gotFirst)
            {
                if(!ack && !nak)
                {
                    if(mrb != nullptr) mrb->putString(line + "\n");
                    continue;
                }
                gotFirst = true;
                if(nak)
                {
                    status = ReplyNak;
                    done = true;
                    break;
                }
                status = ReplyAck;
                if(lines != nullptr && !line.trimmed().isEmpty()) lines->append(line);
                if(idleMs <= 0)
                {
                    done = true;
                    break;
                }
            }
            else if(lines != nullptr && !line.trimmed().isEmpty())
            {
                lines->append(line);
            }
            quiet.restart();
        }
        if(done) break;
        if(!gotFirst) { if(total.elapsed() >= firstWait) break; }
        else if(quiet.elapsed() >= idleMs) break;
    }

    readReadyBusy = wasReadBusy;
    if(status == ReplyTimeout)
    {
        QString res = message.trimmed() + " :Timeout";
        if(!MIPSname.isEmpty()) sb->showMessage(MIPSname + ", " + res, 2000);
        else sb->showMessage(res, 2000);
    }
    serialBusy = false;
    return status;
}

// This function is called after a connection to MIPS is established. The function
// reads the MIPS name, its version and optionally sets the MIPS time and date based
// on version number.
// The function also looks in the app dir for a file that contains initalization
// commands and sends them to the MIPS system. The file name is "MIPS name".ini
/*! \brief Comms::GetMIPSnameAndVersion
 * Queries MIPS for its name and firmware version. Sets time/date if firmware
 * supports it. Sends any commands found in the app-directory .ini file.
 */
void Comms::GetMIPSnameAndVersion(void)
{
    MIPSname = SendMessage("GNAME\n");
    MIPSname = SendMessage("GNAME\n");
    // Get the version string
    QStringList reslist = SendMessage("GVER\n").split(" ");
    major = minor = 1;
    if(reslist.count() > 2)
    {
        QStringList verlist = reslist[1].split(".");
        if(verlist.count() == 2)
        {
            major = verlist[0].toInt();
            bool ok;
            for(int i=5;i>0;i--)
            {
                minor = QStringView{verlist[1]}.left(i).toInt(&ok);
                if(ok) break;
            }
        }
    }
    if((major == 1) && (minor >= 201))
    {
        QString str = QDateTime::currentDateTime().time().toString();
        SendCommand("STIME," + str + "\n");
        str = QDateTime::currentDateTime().date().toString("dd/MM/yyyy");
        SendCommand("SDATE," + str + "\n");
    }
    // Open the ini file in the app dir and send data to MIPS.
#ifdef Q_OS_MAC
    QString ext = ".app";
#else
    QString ext = ".exe";
#endif
    int i = QApplication::applicationFilePath().indexOf(QApplication::applicationName() + ext);
    if(i == -1) return;
    QString FileName = QApplication::applicationFilePath().left(i) + QApplication::applicationName() + ".ini";
    QFile file(FileName);
    if(file.open(QIODevice::ReadOnly|QIODevice::Text))
    {
        QTextStream stream(&file);
        QString line;
        do
        {
            line = stream.readLine();
            if(line.trimmed().startsWith("#")) continue;
            if(line.trimmed() == "") continue;
            // If here set the line to MIPS
            SendCommand(line + "\n");
        }while(!line.isNull());
        file.close();
        rb.clear();
    }
}

// Open connection to MIPS and read its name.
/*! \brief Comms::ConnectToMIPS
 * Opens a serial or TCP connection to MIPS and reads the device name and version.
 * Returns true if the connection was established successfully.
 */
bool Comms::ConnectToMIPS()
{
    QElapsedTimer timer;

    if(client.isOpen() || serial->isOpen()) return true;    // already connected, keep the name
    MIPSname = "";
    answering = true;

    if(host != "")
    {
       QString hostName;
       quint16 tcpPort;
       if(!splitHostPort(host, &hostName, &tcpPort))
           sb->showMessage(tr("Invalid port in ") + host + tr(", using ") + QString::number(defaultTcpPort), 5000);
       client_connected = false;
       client.setSocketOption(QAbstractSocket::KeepAliveOption, 1);
       client.connectToHost(hostName, tcpPort);
       sb->showMessage(tr("Connecting to ") + hostName + ":" + QString::number(tcpPort) + "...");
       timer.start();
       while(timer.elapsed() < 30000)
       {
           QApplication::processEvents();
           if(client_connected)
           {
               keepAliveTimer->start(600000);
               GetMIPSnameAndVersion();
               return true;
           }
       }
       sb->showMessage(tr("MIPS failed to connect!"));
       client.abort();
       client.close();
       return false;
    }
    else
    {
       openSerialPort();
       serial->setDataTerminalReady(true);
       GetMIPSnameAndVersion();
    }
    return true;
}

/*! \brief Comms::DisconnectFromMIPS
 * Closes the active TCP or serial connection and stops keep-alive timers.
 */
void Comms::DisconnectFromMIPS()
{
    if(client.isOpen())
    {
       client.close();
       keepAliveTimer->stop();
    }
    reconnectTimer->stop();     // or it opens a lost connection again later
    client.abort();             // a connection attempt that has not finished
    closeSerialPort();
}

/*! \brief Comms::isAMPS
 * Opens the given serial port at the specified baud rate and checks whether
 * the connected device responds as an AMPS unit. Returns true if so.
 */
bool Comms::isAMPS(QString port, QString baud)
{
    QString res;

    if(serial->isOpen()) return false;  // If the port is open then return false
    disconnect(serial, &QSerialPort::errorOccurred, nullptr, nullptr);
    // Init the port parameters
    p.name = port;
    serial->setPortName(p.name);
#if defined(Q_OS_MAC)
    serial->setPortName("cu." + p.name);
#endif
    if(serial->isOpen()) return false;
    p.baudRate = baud.toInt();
    p.dataBits = QSerialPort::Data8;
    p.parity = QSerialPort::EvenParity;
    p.stopBits = QSerialPort::TwoStop;
    p.flowControl = QSerialPort::SoftwareControl;
    serial->setBaudRate(p.baudRate);
    serial->setDataBits(p.dataBits);
    serial->setParity(p.parity);
    serial->setStopBits(p.stopBits);
    serial->setFlowControl(p.flowControl);
    if (serial->open(QIODevice::ReadWrite))
    {
        serial->setDataTerminalReady(true);  // Required on PC but not on a MAC
        QApplication::processEvents(QEventLoop::AllEvents, 100);
        SendMessage("\n");   // Flush anything out!
        rb.clear();
        res = SendMessage("GVER\n");
        SendString("RTM,ON\n");
        QApplication::processEvents(QEventLoop::AllEvents, 100);
        releaseModemLines();
        serial->close();
        serial->clearError();
        QApplication::processEvents(QEventLoop::AllEvents, 100);
        rb.clear();
        if(res.startsWith("V")) return true;
    }
    serial->clearError();
    rb.clear();
    return false;
}

/*! \brief Comms::isMIPS
 * Opens the given serial port at 115200 baud and checks whether the device
 * responds as a MIPS unit. Returns true if so.
 */
bool Comms::isMIPS(QString port)
{
    QString res;

    if(serial->isOpen()) return false;  // If the port is open then return false
    disconnect(serial, &QSerialPort::errorOccurred, nullptr, nullptr);
    // Init the port parameters
    p.name = port;
    serial->setPortName(p.name);
#if defined(Q_OS_MAC)
    serial->setPortName("cu." + p.name);
#endif
    if(serial->isOpen()) return false;
    p.baudRate = QSerialPort::Baud115200;
    p.dataBits = QSerialPort::Data8;
    p.parity = QSerialPort::NoParity;
    p.stopBits = QSerialPort::OneStop;
    p.flowControl = QSerialPort::NoFlowControl;
    serial->setBaudRate(p.baudRate);
    serial->setDataBits(p.dataBits);
    serial->setParity(p.parity);
    serial->setStopBits(p.stopBits);
    serial->setFlowControl(p.flowControl);
    if (serial->open(QIODevice::ReadWrite))
    {
        serial->setDataTerminalReady(true);  // Required on PC but not on a MAC
        QApplication::processEvents(QEventLoop::AllEvents, 100);
        res = SendMessage("GVER\n");
        SendString("ECHO,FALSE\n");
        QApplication::processEvents(QEventLoop::AllEvents, 100);
        releaseModemLines();
        serial->close();
        serial->clearError();
        QApplication::processEvents(QEventLoop::AllEvents, 100);
        rb.clear();
        if(res.contains("Version")) return true;
        if(res.contains("version")) return true;
    }
    serial->clearError();
    rb.clear();
    return false;
}

/*! \brief Comms::msDelay
 * Blocking delay of the specified number of milliseconds.
 */
void Comms::msDelay(int ms)
{
    QThread::msleep(ms);

}

/*! \brief Comms::reopenSerialPort
 * Closes and reopens the serial port with a 250 ms pause between operations.
 */
void Comms::reopenSerialPort(void)
{
    if(!serial->isOpen()) return;
    releaseModemLines();
    serial->close();
    msDelay(250);
    serial->open(QIODevice::ReadWrite);
    serial->setDataTerminalReady(true);
}

/*! \brief Comms::startReconnect
 * Starts to reestablish a lost connection, TCP or serial, in the background. It is
 * tried every 2 seconds, until it works or, if keepTrying is false, for 10 seconds.
 */
void Comms::startReconnect(bool keepTrying)
{
    keepReconnecting = keepTrying;
    reconnectTime.start();
    if(reconnectTimer->isActive()) return;
    reconnectTimer->start(2000);
    slotReconnect();
}

/*! \brief Comms::openSerialPort
 * Configures and opens the serial port using the stored settings.
 * Returns true on success; shows an error dialog on failure.
 */
bool Comms::openSerialPort()
{
    // Queued, not direct: errorOccurred can be emitted from inside
    // waitForReadyRead()/waitForBytesWritten(). A direct handleError() would
    // close the port (deleting Qt's I/O notifier) while that wait is still on
    // the stack, and the wait then writes to freed memory (Windows, seen as
    // Application Verifier stop 0x13). Queuing runs the handler after the wait
    // has returned.
    connect(serial, &QSerialPort::errorOccurred, this, &Comms::handleError,
            Qt::ConnectionType(Qt::QueuedConnection | Qt::UniqueConnection));
    serial->setPortName(p.name);
    #if defined(Q_OS_MAC)
        serial->setPortName("cu." + p.name);
    #endif
    serial->setBaudRate(p.baudRate);
    serial->setDataBits(p.dataBits);
    serial->setParity(p.parity);
    serial->setStopBits(p.stopBits);
    serial->setFlowControl(p.flowControl);
    if (serial->open(QIODevice::ReadWrite))
    {
        sb->showMessage(QString("Connected to %1 : %2, %3, %4, %5, %6")
                            .arg(p.name,p.stringBaudRate,p.stringDataBits,p.stringParity,p.stringStopBits,p.stringFlowControl));
        return true;
    }
    else
    {
        QMessageBox::critical(nullptr, QString("Error"), serial->errorString());
        sb->showMessage(tr("Open error: ") + serial->errorString());
    }
    return false;
}

/*! \brief Comms::releaseModemLines
 * Drops RTS, then DTR, before a serial port is closed.
 * ESP32-S3 boards on native USB (USB Serial/JTAG, e.g. the Vacuum-Gauge) reset
 * in hardware when RTS=1 and DTR=0. Letting close() drop both lines lets the
 * host pass through that state, so the board resets (or sticks in its ROM
 * download mode) and its display goes blank. Dropping RTS first, while DTR is
 * still high, goes 1,1 -> DTR=1,RTS=0 -> 0,0 and never enters the reset state.
 * MIPS (Due/Teensy) ignore RTS, and DTR low at 115200 does not start the Due
 * bootloader (that needs the 1200 baud touch), so MIPS is unaffected.
 */
void Comms::releaseModemLines(void)
{
    if(!serial || !serial->isOpen()) return;
    if(serial->flowControl() != QSerialPort::HardwareControl)
        serial->setRequestToSend(false);
    serial->setDataTerminalReady(false);
}

/*! \brief Comms::closeSerialPort
 * Closes the serial port and disconnects the error-occurred signal handler.
 */
void Comms::closeSerialPort()
{
    releaseModemLines();
    serial->close();
    if(!MIPSname.isEmpty()) sb->showMessage(MIPSname + " Closed!",2000);
    else sb->showMessage("Closed!",2000);
    disconnect(serial, &QSerialPort::errorOccurred, nullptr, nullptr);
}

/*! \brief Comms::handleError
 * Slot: handles serial port errors. On ResourceError, closes the port and
 * starts the reconnect timer if AutoRestore is enabled in properties.
 */
void Comms::handleError(QSerialPort::SerialPortError error)
{
    if (error == QSerialPort::NoError) return;
    // handleError() is queued (see openSerialPort), so the port may have been
    // deleted or already closed by an earlier error before this call runs.
    if (!serial) return;

    QString errMsg = serial->errorString();

    switch (error)
    {
    case QSerialPort::ResourceError:
    case QSerialPort::PermissionError:
    case QSerialPort::DeviceNotFoundError:
    case QSerialPort::UnsupportedOperationError:
        // Fatal — close the port (unless an earlier queued error already did)
        if (serial->isOpen()) closeSerialPort();
        if (!MIPSname.isEmpty())
            sb->showMessage(MIPSname + tr(" Critical Error, port closing: ") + errMsg);
        else
            sb->showMessage(tr("Critical Error, port closing: ") + errMsg);

        if (properties != nullptr && properties->AutoRestore)
        {
            reconnectTimer->setInterval(2000);
            reconnectTimer->start();
        }
        break;

    case QSerialPort::TimeoutError:
        break;
    case QSerialPort::ReadError:
    case QSerialPort::WriteError:
        // Non-fatal — log it, keep port open
        if (!MIPSname.isEmpty())
            sb->showMessage(MIPSname + tr(" Serial error: ") + errMsg);
        else
            sb->showMessage(tr("Serial error: ") + errMsg);
        break;

    default:
        sb->showMessage(tr("Unknown serial error: ") + errMsg);
        break;
    }
}

/*! \brief Comms::writeData
 * Writes a byte array to the open TCP socket or serial port in 100-byte chunks.
 */
void Comms::writeData(const QByteArray &data)
{
    if(client.isOpen())
    {
        for(int i=0;i<data.length();i++)
        {
            client.putChar(data.at(i));
            if(((i+1) % 100) == 0)
            {
                client.waitForBytesWritten();
                msDelay(10);
            }
        }
    }
    if(serial->isOpen())
    {
        for(int i=0;i<data.length();i++)
        {
            serial->putChar(data.at(i));
            if(((i+1) % 100) == 0)
            {
                serial->waitForBytesWritten();
                msDelay(10);
            }
        }
    }
}

/*! \brief Comms::readAvailableData2RingBuffer
 * Reads all currently available bytes from the open connection into the ring
 * buffer and emits DataReady. Does not block.
 */
void Comms::readAvailableData2RingBuffer(void)
{
    int i;

    if(client.isOpen())
    {
        if(client.bytesAvailable() > 0)
        {
           QByteArray data = client.readAll();
           for(i=0;i<data.size();i++) rb.putch(data[i]);
           emit DataReady();
        }
    }
    if(serial->isOpen())
    {
        if(serial->bytesAvailable() > 0)
        {
           QByteArray data = serial->readAll();
           for(i=0;i<data.size();i++) rb.putch(data[i]);
           emit DataReady();
        }
    }
}

/* brief Comms::readData2RingBuffer
 * Slot: drains all available bytes from the open TCP socket and/or serial port
 * into the ring buffer, then emits the appropriate signals.
 *
 * Design notes:
 *  - Called in two contexts:
 *      (a) Event-driven: connected to readyRead signals in the constructor, so
 *          Qt fires this automatically whenever bytes arrive.
 *      (b) Polling: called directly from waitforline() inside synchronous
 *          Send/wait loops where the event loop is not running.
 *  - If nothing is buffered, waitForReadyRead(1) is called once. On Windows the
 *    serial driver only moves received bytes into QSerialPort's buffer through
 *    the event loop or a waitFor...() call, and in case (b) the event loop is
 *    not running, so without this wait waitforline() would never see new data.
 *    Do not remove it. errorOccurred can fire inside this wait, which is why
 *    handleError() is connected with Qt::QueuedConnection.
 *  - DataReady is emitted only when bytes were actually placed in the buffer,
 *    preventing spurious wakeups in the consumer.
 *  - lineAvailable is emitted inside the drain loop so consumers are notified
 *    promptly on large bursts rather than only after the final byte.
 */
void Comms::readData2RingBuffer(void)
{
    // A QSCAN capture owns the port. This guard matters because pollLoop()
    // calls this function directly rather than going through readyRead, so
    // rewiring the readyRead connections alone does not isolate the stream.
    if(binaryCapture) return;
    if(readReadyBusy) return;
    readReadyBusy = true;
    bool gotData = false;

    // --- TCP socket ---
    if (client.isOpen())
    {
        if(client.bytesAvailable() == 0) client.waitForReadyRead(1);
        if(client.bytesAvailable() > 0)
        {
            const QByteArray data = client.readAll();
            for (const char byte : data) rb.putch(byte);
            if (!data.isEmpty())
            {
                gotData = true;
                if (rb.numLines() > 0) emit lineAvailable();
            }
        }
    }

    // --- Serial port ---
    if (serial && serial->isOpen())
    {
        if(serial->bytesAvailable() == 0) serial->waitForReadyRead(1);
        if(serial->bytesAvailable() > 0)
        {
            const QByteArray data = serial->readAll();
            for (const char byte : data) rb.putch(byte);
            if (!data.isEmpty())
            {
                gotData = true;
                if (rb.numLines() > 0) emit lineAvailable();
            }
        }
    }

    if (gotData) emit DataReady();
    readReadyBusy = false;
}

/*! \brief Comms::connected
 * Slot: called when the TCP socket establishes a connection.
 */
void Comms::connected(void)
{
    if(!MIPSname.isEmpty()) sb->showMessage(MIPSname + tr(" MIPS connected"));
    else sb->showMessage(tr("MIPS connected"));
    client_connected = true;
    if(reconnectTimer->isActive()) slotReconnect();     // reports it and stops the timer
}

void Comms::connectedDevice(void)
{
    client_connected = true;
    keepAliveTimer->start(600000);
    sb->showMessage(MIPSname + tr(" connected"));
    if(reconnectTimer->isActive()) slotReconnect();
    //GetMIPSnameAndVersion();
}

/*! \brief Comms::isConnected
 * Returns true if a TCP or serial connection is currently active.
 */
bool Comms::isConnected(void)
{
    if(client_connected) return true;
    if(serial->isOpen()) return true;
    return false;
}

/*! \brief Comms::disconnected
 * Slot: called when the TCP socket connection is lost, or was closed here. Reconnects
 * if AutoRestore is enabled in properties, as handleError() does for a serial port.
 */
void Comms::disconnected(void)
{
    if(!MIPSname.isEmpty()) sb->showMessage(MIPSname + " Disconnect signaled!",2000);
    else sb->showMessage("Disconnect signaled!!",2000);
    client_connected = false;
    // Later, because this can be called from inside a wait for a reply. The socket is
    // still open only if the other side ended the connection.
    QTimer::singleShot(0, this, [this]()
    {
        if((client.state() != QAbstractSocket::UnconnectedState) || !client.isOpen()) return;
        client.close();
        keepAliveTimer->stop();
        if((properties != nullptr) && properties->AutoRestore && !MIPSname.isEmpty()) startReconnect(true);
    });
}

/*! \brief Comms::getline
 * Returns the next complete line from the ring buffer.
 */
QString Comms::getline(void)
{
    return(rb.getline());
}

/*! \brief Comms::readall
 * Drains and returns all bytes currently in the ring buffer.
 */
QByteArray Comms::readall(void)
{
    QByteArray data;
    char c;

    while(1)
    {
      c = rb.getch();
      if(c==0) return data;
      data += c;
    }
}

/*! \brief Comms::slotAboutToClose
 * Slot: called when the TCP socket is about to close. Reserved for cleanup.
 */
void Comms::slotAboutToClose(void)
{
}

/*! \brief Comms::slotKeepAlive
 * Slot: sends a newline to keep the TCP connection alive.
 */
void Comms::slotKeepAlive(void)
{
   SendString("\n");
}

/*! \brief Comms::slotReconnect
 * Slot: attempts to reopen the connection after a drop, stopping the
 * reconnect timer on success.
 */
void Comms::slotReconnect(void)
{
    if(!keepReconnecting && !isConnected() && (reconnectTime.elapsed() > 10000))
    {
        reconnectTimer->stop();
        if(host != "") client.abort();
        sb->showMessage(MIPSname + tr(" failed to connect!"));
        return;
    }
    if(host != "")
    {
        if(client_connected)
        {
            reconnectTimer->stop();
            keepAliveTimer->start(600000);
            rb.clear();
            answering = true;
            sb->showMessage(MIPSname + tr(" reconnected!"));
            if(properties != nullptr) properties->Log(MIPSname + " reconnected");
            return;
        }
        // An attempt to reach an address that does not reply can take minutes to fail
        if((client.state() != QAbstractSocket::UnconnectedState) && (connectTime.elapsed() < 6000)) return;
        client.abort();
        QString hostName;
        quint16 tcpPort;
        splitHostPort(host, &hostName, &tcpPort);
        connectTime.start();
        client.setSocketOption(QAbstractSocket::KeepAliveOption, 1);
        client.connectToHost(hostName, tcpPort);
        return;
    }
    // Queued, not direct: errorOccurred can be emitted from inside
    // waitForReadyRead()/waitForBytesWritten(). A direct handleError() would
    // close the port (deleting Qt's I/O notifier) while that wait is still on
    // the stack, and the wait then writes to freed memory (Windows, seen as
    // Application Verifier stop 0x13). Queuing runs the handler after the wait
    // has returned.
    connect(serial, &QSerialPort::errorOccurred, this, &Comms::handleError,
            Qt::ConnectionType(Qt::QueuedConnection | Qt::UniqueConnection));
    if(!serial->isOpen() && serial->open(QIODevice::ReadWrite)) serial->setDataTerminalReady(true);
    if(serial->isOpen())
    {
        reconnectTimer->stop();
        answering = true;
        if(!MIPSname.isEmpty()) sb->showMessage(MIPSname + tr(" Serial port reconnected!"));
        else sb->showMessage(tr("Serial port reconnected!"));
    }
}

/*! \brief Comms::ConnectToDevice
 * Opens a TCP connection to a GAACE device discovered via UDP broadcast.
 * Equivalent to ConnectToMIPS() but takes an IP and port directly rather
 * than reading from SettingsDialog. Called from GAACEDiscovery's onReadyRead
 * slot when a new device replies to the broadcast.
 */
bool Comms::ConnectToDevice(const QHostAddress &ip, int port, const QString &name)
{
    if (client.isOpen() || serial->isOpen()) return false;

    MIPSname = name;
    answering = true;
    // Keep the device's port with the address so slotReconnect() connects to
    // the discovered port rather than the default.
    if(ip.protocol() == QAbstractSocket::IPv6Protocol) host = "[" + ip.toString() + "]:" + QString::number(port);
    else host = ip.toString() + ":" + QString::number(port);

    client_connected = false;
    client.setSocketOption(QAbstractSocket::KeepAliveOption, 1);
    client.connectToHost(ip.toString(), port);
    sb->showMessage(tr("Connecting to ") + name + "...");

    // Don't block — the connected() slot handles the rest
    return true;
}
