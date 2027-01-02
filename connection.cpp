// =============================================================================
// connection.cpp
//
// MIPS connection management — serial/TCP discovery, connect, disconnect, and
// multi-system setup. Extracted from mips.cpp during Phase 3 refactoring.
//
// Depends on:  mips.h
// Author:      Gordon Anderson, GAA Custom Electronics, LLC
// Revised:     March 2026 — Phase 3 extraction
//              May 2026   — Bug fixes:
//                           - MIPSsearch: QMessageBox was leaked; replaced
//                             with QScopedPointer for guaranteed cleanup
//                           - FindAllMIPSsystems: previous Systems entries
//                             were leaked on repeated search; heap-allocated
//                             Comms objects (those != member comms) are now
//                             deleted before Systems.clear()
//                           - FindAllMIPSsystems: failed port probes (isMIPS/
//                             isAMPS returning false, or ConnectToMIPS failing)
//                             now delete the probed Comms* immediately
//                           - MIPSconnect: same guarded delete applied before
//                             Systems.clear() in case a prior search left
//                             heap objects in the list
//                           - MIPSdisconnect: removed separate
//                             comms->DisconnectFromMIPS() call that
//                             double-disconnected Systems[0]; single loop
//                             over Systems now covers all including comms
//                           - UpdateSystem: added bounds check on combo index//
// Copyright 2026 GAA Custom Electronics, LLC. All rights reserved.
// =============================================================================
#include "mips.h"
#include "ui_mips.h"
#include "comms.h"
#include "console.h"
#include "settingsdialog.h"
#include "properties.h"
#include "program.h"
#include "arb.h"
#include "rfdriver.h"
#include "dcbias.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMessageBox>

/*! \brief delay
 * Blocking one-second delay that keeps the event loop alive.
 */
void delay()
{
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < 1000)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
}

/*! \brief MIPS::MIPSsetup
 * Queries the connected MIPS for version, module configuration, and uptime, then
 * configures subsystem tab visibility and channel counts accordingly.
 */
void MIPS::MIPSsetup(void)
{
    QString res,ver;
    int numRF=0,numDCB=0,i;

    pgm->comms = comms;

    AddTab("ADC");
    AddTab("Digital IO");
    AddTab("DCbias");
    AddTab("RFdriver");
    AddTab("ARB");
    AddTab("Twave");
    AddTab("FAIMS");
    AddTab("Filament");
    AddTab("Pulse Sequence Generation");
    res = "Serial port: " + comms->serialPort()->portName() + "\n\n";
    ui->lblMIPSconfig->setFixedHeight(471);
    ui->lblMIPSconfig->clear();
    ui->lblMIPSconfig->setText(ui->lblMIPSconfig->text() + res);
    comms->SendString("\n");
    // ECHO is a MIPS command; GAACE_Core devices (the GAACE Gateway, IsoElectrometer, ...) NAK
    // it and have echo off already. Send it without checking the reply, so no NAK is reported,
    // then drop the reply so it is not read as the GVER answer below.
    comms->SendString("ECHO,FALSE\n");
    comms->waitforline(200);
    comms->rb.clear();
    ver = comms->SendMess("GVER\n");
    if(ver=="") return;  // Exit if we timeout, no MIPS comms

    res = comms->SendMess("ABOUT\n") + "\n";
    if(!res.contains("?"))
    {
        while(true)
        {
            comms->waitforline(100);
            QString line = comms->rb.getline();
            if(line == "") break;
            res += line + "\n";
        }
        ui->lblMIPSconfig->setText(ui->lblMIPSconfig->text() + res + "\n");
        numRF = res.count("RFdriver") * 2;
        numDCB = res.count("DCbias") * 8;
        i = res.count("ARB") * 8;
        if(i==0) RemoveTab("ARB");
        else AddTab("ARB");
        arb->SetNumberOfChannels(i);
        i = res.count("Twave");
        if(i==0) RemoveTab("Twave");
        else AddTab("Twave");
        i = res.count("FAIMS");
        if(i==0) RemoveTab("FAIMS");
        else AddTab("FAIMS");
        i = res.count("Filament");
        if(i==0) RemoveTab("Filament");
        else AddTab("Filament");
    }
    else
    {
        // Here if the connected device does not support About command,
        // This indicates its not a MIPS box so just print the version string
        ui->lblMIPSconfig->setText(ui->lblMIPSconfig->text() + ver + "\n\n");
        // Remove the unused tabs
        RemoveTab("ADC");
        RemoveTab("Digital IO");
        RemoveTab("DCbias");
        RemoveTab("RFdriver");
        RemoveTab("ARB");
        RemoveTab("Twave");
        RemoveTab("FAIMS");
        RemoveTab("Filament");
        RemoveTab("Pulse Sequence Generation");
    }
    res = comms->SendMess("THREADS\n") + "\n";
    if(!res.contains("?"))
    {
        while(true)
        {
            comms->waitforline(100);
            QString line = comms->rb.getline();
            if(line == "") break;
            res += line + "\n";
        }
        ui->lblMIPSconfig->setText(ui->lblMIPSconfig->text() + res + "\n");
    }
    res = comms->SendMess("UPTIME\n") + "\n";
    if(!res.contains("?")) ui->lblMIPSconfig->setText(ui->lblMIPSconfig->text() + res);
    res = "CPU temp: " + comms->SendMess("CPUTEMP\n") + "\n";
    if(!res.contains("?")) ui->lblMIPSconfig->setText(ui->lblMIPSconfig->text() + res);
    rfdriver->SetNumberOfChannels(numRF);
    dcbias->SetNumberOfChannels(numDCB);
}

/*! \brief MIPS::MIPSconnect
 * Slot: attempts a serial or TCP connection using the current settings and host name,
 * then calls MIPSsetup on success.
 */
void MIPS::MIPSconnect(void)
{
    comms->setSettings(settings->settings());
    comms->setProperties(properties);
    comms->setHost(ui->comboMIPSnetNames->currentText());
    if(comms->ConnectToMIPS())
    {
        // FIX: delete any heap-allocated Comms objects from a prior search
        // before clearing. comms is member-owned so skip it.
        for(int j = 0; j < Systems.count(); j++)
            if(Systems.at(j) != comms) delete Systems.at(j);
        Systems.clear();
        Systems << comms;
        console->setEnabled(true);
        console->setLocalEchoEnabled(settings->settings().localEchoEnabled);
        ui->lblMIPSconnectionNotes->setHidden(true);
        MIPSsetup();
    }
}

/*! \brief MIPS::MIPSsearch
 * Slot: scans available ports and network names for MIPS systems and connects to all found.
 */
// True while MIPSsearch() runs. The search calls processEvents() between ports, so the poll timer
// (AutoConnect) or another button press could otherwise start a second search inside the first,
// and that one deletes the systems the first had found. pollLoop() also skips its work while set.
bool MIPSsearchActive = false;

void MIPS::MIPSsearch(void)
{
    if(MIPSsearchActive) return;
    MIPSsearchActive = true;
    ui->pbSearchandConnect->setEnabled(false);

    // FIX: use a scoped pointer so the dialog is always deleted
    QScopedPointer<QMessageBox> msg(new QMessageBox());
    msg->setText("Searching for MIPS system(s)...");
    msg->setStandardButtons(QMessageBox::NoButton);
    msg->setWindowModality(Qt::NonModal);
    msg->show();

    settings->fillPortsParameters();
    settings->fillPortsInfo();
    FindMIPSandConnect();

    msg->hide();
    // QScopedPointer deletes msg here automatically
    ui->pbSearchandConnect->setEnabled(true);
    MIPSsearchActive = false;
}

/*! \brief MIPS::FindAllMIPSsystems
 * Enumerates all reachable MIPS/AMPS systems and populates the Systems list and combo box.
 */
void MIPS::FindAllMIPSsystems(void)
{
    Comms *cp;

    disconnect(ui->comboSystems, &QComboBox::currentIndexChanged, nullptr, nullptr);

    // FIX: delete heap-allocated Comms objects from any previous search before clearing
    // Only delete entries that were heap-allocated (not the member-owned comms pointer).
    // We track this by checking whether each pointer equals the member comms.
    for(int j = 0; j < Systems.count(); j++)
    {
        // Close it first, a USB port that is still open can't be searched
        Systems.at(j)->DisconnectFromMIPS();
        if(Systems.at(j) != comms)
            delete Systems.at(j);
    }
    Systems.clear();

    // If there are a defined list of net names or IP addresses
    // then use them and do not search for USB connected systems,
    // unless "Search USB and TCP/IP list" is checked in properties
    if(ui->comboMIPSnetNames->count() > 0)
    {
        for(int j=0;j<ui->comboMIPSnetNames->count();j++)
        {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
            cp = new Comms(settings,"",ui->statusBar);
            cp->setProperties(properties);
            cp->setHost(ui->comboMIPSnetNames->itemText(j));
            if(cp->ConnectToMIPS())
            {
                Systems << (cp);
            }
            else
            {
                // FIX: delete failed probe immediately to avoid leak
                delete cp;
            }
        }
    }
    if((ui->comboMIPSnetNames->count() == 0) || ((properties != nullptr) && properties->SearchUSB))
    {
        int i = settings->numberOfPorts();
        settings->fillPortsInfo();
        for(int j=0;j<i;j++)
        {
            if(settings->getPortName(j).contains("Bluetooth-Incoming-Port")) continue;
            ui->statusBar->showMessage("Trying: " + settings->getPortName(j));
            QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
            cp = new Comms(settings,"",ui->statusBar);
            cp->setProperties(properties);
            bool added = false;
            if(cp->isMIPS(settings->getPortName(j)))
            {
                delay();
                QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
                cp->setHost("");
                cp->SendString("ECHO,FALSE\n");
                if(cp->ConnectToMIPS())
                {
                    Systems << (cp);
                    added = true;
                }
            }
            else if(properties != nullptr)
            {
                if(properties->SearchAMPS)
                {
                    if(cp->isAMPS(settings->getPortName(j),properties->AMPSbaud))
                    {
                        delay();
                        QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
                        cp->setHost("");
                        if(cp->ConnectToMIPS())
                        {
                            Systems << (cp);
                            added = true;
                        }
                    }
                }
            }
            // FIX: delete probe object if it was never added to Systems
            if(!added) delete cp;
        }
    }
    ui->comboSystems->clear();
    for(int j=0;j<Systems.count();j++)
    {
        ui->comboSystems->addItem(Systems.at(j)->MIPSname);
    }
    if(ui->comboSystems->count() > 1)
    {
        ui->comboSystems->setVisible(true);
        ui->lblSystems->setVisible(true);
    }
}

/*! \brief MIPS::FindMIPSandConnect
 * Finds all MIPS systems, connects to the first one, and starts MIPSsetup.
 */
void MIPS::FindMIPSandConnect(void)
{
    ui->pbSearchandConnect->setDown(false);
    QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
    FindAllMIPSsystems();
    if(ui->comboSystems->count() > 0)
    {
        delay();
        comms = Systems.at(0);
        console->setEnabled(true);
        console->setLocalEchoEnabled(settings->settings().localEchoEnabled);
        ui->lblMIPSconnectionNotes->setHidden(true);
        MIPSsetup();
        connect(ui->comboSystems, &QComboBox::currentIndexChanged, this, [this](int){ UpdateSystem(); });
    }
    else ui->statusBar->showMessage(tr("Can't find MIPS system!"));
    return;
}

/*! \brief MIPS::MIPSdisconnect
 * Slot: restores all tabs, disconnects all systems, and hides the multi-system combo box.
 */
void MIPS::MIPSdisconnect(void)
{
    AddTab("ADC");
    AddTab("Digital IO");
    AddTab("DCbias");
    AddTab("RFdriver");
    AddTab("ARB");
    AddTab("Twave");
    AddTab("FAIMS");
    AddTab("Filament");
    AddTab("Pulse Sequence Generation");

    // FIX: disconnect through the list to avoid double-disconnecting comms.
    // comms == Systems[0] after any successful connect, so one loop covers all.
    for(int j=0;j<Systems.count();j++)
    {
        Systems.at(j)->DisconnectFromMIPS();
    }

    // FIX: delete heap-allocated search objects without touching member-owned comms
    for(int j = 0; j < Systems.count(); j++)
    {
        if(Systems.at(j) != comms)
            delete Systems.at(j);
    }
    Systems.clear();

    ui->comboSystems->setVisible(false);
    ui->lblSystems->setVisible(false);
    ui->lblMIPSconfig->setText("");
    ui->lblMIPSconnectionNotes->setHidden(false);
}

/*! \brief MIPS::UpdateSystem
 * Slot: switches the active Comms pointer to the system selected in the combo box
 * and re-runs MIPSsetup.
 */
void MIPS::UpdateSystem(void)
{
    // FIX: guard against empty list and out-of-range index
    if(Systems.isEmpty()) return;
    int idx = ui->comboSystems->currentIndex();
    if(idx < 0 || idx >= Systems.count()) return;
    comms = Systems.at(idx);
    MIPSsetup();
}
