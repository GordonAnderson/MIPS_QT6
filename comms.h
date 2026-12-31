// =============================================================================
// comms.h
//
// Comms — serial-port and TCP-socket communication layer for MIPS/AMPS devices.
// Handles connection management, command send/receive, ADC streaming, and
// binary file transfer (EEPROM, FLASH, SD-card files).
//
// Depends on:  settingsdialog.h, ringbuffer.h, properties.h
// Author:      Gordon Anderson, GAA Custom Electronics, LLC
// Revised:     March 2026 — Phase 3 refactoring
//
// Copyright 2026 GAA Custom Electronics, LLC. All rights reserved.
// =============================================================================
#ifndef COMMS_H
#define COMMS_H

#include <QtCore/QtGlobal>
#include <QtSerialPort/QSerialPort>
#include <QStatusBar>
#include <QMessageBox>
#include <QObject>
#include <QTimer>
#include <QElapsedTimer>
#include <QApplication>
#include <QtNetwork/QTcpSocket>
#include <QFileInfo>
#include <QFileDialog>
#include <QThread>
#include <QPointer>

#include "settingsdialog.h"
#include "ringbuffer.h"
#include "properties.h"

class QUADscanReader;   // quadscanreader.h, forward declared to keep comms.h light


/*! \enum ADCreadStates
 * States for the ADC binary data reception state machine.
 */
enum ADCreadStates
  {
     ADCdone,
     WaitingForHeader,
     ReadingHeader,
     ReadingData,
     ReadingTrailer
  };

/*! \class Comms
 * \brief Serial-port and TCP-socket communication layer for MIPS/AMPS devices.
 *
 * Manages connection, command send/receive (with ACK/NAK and timeout retry),
 * ADC vector streaming, async message buffering, and binary file transfer.
 */
class Comms : public QObject
{
     Q_OBJECT

signals:
    void lineAvailable(void);      //!< Emitted when a complete line arrives in the ring buffer.
    void DataReady(void);           //!< Emitted whenever new bytes are placed into the ring buffer.
    void ADCrecordingDone(void);    //!< Emitted when all ADC vectors have been received.
    void ADCvectorReady(void);      //!< Emitted when a single ADC vector is ready to consume.
    //! Emitted for every chunk received while a QSCAN binary capture is armed.
    //! Carries the raw bytes so the caller can restart an idle watchdog and
    //! sniff for a NAK that arrives before the first frame header.
    void QUADbytesReceived(const QByteArray &data);

public:
    explicit Comms(SettingsDialog *settings, QString Host, QStatusBar *statusbar);
    explicit Comms(const QString &host, int port, QStatusBar *statusbar);
    bool ConnectToMIPS();
    //! Default TCP port for MIPS network connections.
    static const quint16 defaultTcpPort = 2015;
    //! Splits "host", "host:port" or "[ipv6]:port" into host name and port.
    //! The port defaults to defaultTcpPort; returns false if a port was given
    //! but is not a number from 1 to 65535 (the default is then used).
    static bool splitHostPort(const QString &spec, QString *hostName, quint16 *port);
    void DisconnectFromMIPS();
    bool SendCommand(QString name, QString message);
    bool SendCommand(QString message);
    QString SendMessage(QString name, QString message);
    QString SendMessage(QString message);
    QString SendMess(QString name, QString message);
    QString SendMess(QString message);

    //! Outcome of Transact().
    enum ReplyStatus
    {
        ReplyAck,       //!< The device answered with ACK (any data follows in `lines`).
        ReplyNak,       //!< The device answered with NAK.
        ReplyTimeout    //!< No ACK/NAK within the timeout, or the port was busy/closed.
    };
    ReplyStatus Transact(const QString &message, QStringList *lines = nullptr,
                         int timeoutMs = 1000, int idleMs = 0);

    bool    SendString(QString name, QString message);
    bool    SendString(QString message);
    void    writeData(const QByteArray &data);
    bool    openSerialPort();
    void    reopenSerialPort(void);
    void    startReconnect(bool keepTrying);
    bool    isReconnecting(void) const { return reconnectTimer->isActive(); }
    void    closeSerialPort();
    void    releaseModemLines(void);
    void    waitforline(int timeout);
    char    getchar(void);
    void    GetADCbuffer(quint16 *ADCbuffer, int NumSamples);
    void    ADCrelease(void);
    void    QUADcaptureArm(QUADscanReader *reader);
    void    QUADcaptureRelease(void);
    bool    QUADcaptureActive(void) const { return binaryCapture; }
    void    GetMIPSfile(QString MIPSfile, QString LocalFile);
    void    PutMIPSfile(QString MIPSfile, QString LocalFile);
    void    GetEEPROM(QString FileName, QString Board, int Addr);
    void    PutEEPROM(QString FileName, QString Board, int Addr);
    void    GetARBFLASH(QString FileName);
    void    PutARBFLASH(QString FileName);
    void    enableAsyncMessages(bool enable);
    void    processAsyncMessages(void);
    QString getAsyncMessage(void);
    void    ARBupload(QString Faddress, QString FileName);
    bool    isConnected(void);
    QStringList *commandLog = nullptr;  //!< If set, SendCommand() adds every command here, sent or not.
    bool    isAnswering(void) const { return answering; }   //!< False after a command and a check had no reply.
    bool    isBusy(void) const { return serialBusy; }   //!< True while a reply is awaited.
    void    readAvailableData2RingBuffer(void);
    QString getline(void);
    int     CalculateCRC(QByteArray fdata);
    void    GetMIPSnameAndVersion(void);
    bool    ConnectToDevice(const QHostAddress &ip, int port, const QString &name);
    QString MIPSname;
    QByteArray readall(void);
    bool isMIPS(QString port);
    bool isAMPS(QString port, QString baud);
    QTimer *reconnectTimer;

    // Accessors for members used by program.cpp, faims.cpp, and mips.cpp
    QSerialPort*             serialPort() const;
    void                     version(int &maj, int &min) const;
    void                     setProperties(Properties *prop);
    void                     setHost(const QString &h);
    void                     setSettings(const SettingsDialog::Settings &s);

    QStatusBar *sb;
    QTcpSocket client;
    bool client_connected;
    RingBuffer rb;
    RingBuffer *mrb = nullptr;      //!< Optional secondary ring buffer for async (unsolicited) messages.
    QTimer pollTimer;

    // ADC buffer processing
    ADCreadStates ADCstate;          //!< Current state of the ADC binary data reception state machine.
    quint16 *ADCbuf;                //!< Caller-supplied buffer for incoming ADC sample data.
    int ADClen;                     //!< Number of ADC samples expected in the current transfer.
    QTimer *keepAliveTimer;

private:
    //! How often a system that does not answer is asked again, and for how long (mS).
    static const int retryInterval = 2000;
    static const int checkTimeout  = 250;
    bool    checkAnswering(void);
    void    setAnswering(bool ok);
    void    drainReplies(void);
    bool          answering = true;
    QElapsedTimer lastCheck;
    bool    portOpen(void) const;
    bool          keepReconnecting = true;
    QElapsedTimer reconnectTime;        //!< Since startReconnect() was called.
    QElapsedTimer connectTime;          //!< Since the last TCP connection attempt.

    void    msDelay(int ms);
    bool    serialBusy = false;
    bool    readReadyBusy = false;
    bool    binaryCapture = false;      //!< True while a QSCAN capture owns the port.
    QUADscanReader *QUADreader = nullptr;
    QPointer<QSerialPort>    serial;
    SettingsDialog::Settings p;
    Properties              *properties;
    QString                  host;
    int                      major, minor;  //!< MIPS firmware version major.minor

public slots:
    void readData2RingBuffer(void);

private slots:
    void handleError(QSerialPort::SerialPortError error);
    void readData2ADCBuffer(void);
    void readData2QUADreader(void);
    void connected(void);
    void connectedDevice(void);
    void disconnected(void);
    void slotAboutToClose(void);
    void slotKeepAlive(void);
    void slotReconnect(void);
    void pollLoop(void);
};

#endif // COMMS

