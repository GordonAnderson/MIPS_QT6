// =============================================================================
// controlpanel.cpp
//
// ControlPanel — user-defined custom control panel for MIPS hardware.
// Reads a .cfg configuration file and dynamically creates widgets (RF channels,
// DC bias channels, timing generators, scripting, etc.) at positions specified
// in the file. Supports multiple simultaneous MIPS systems identified by name.
//
// Depends on:  controlpanel.h, Utilities.h
// Author:      Gordon Anderson, GAA Custom Electronics, LLC
// Revised:     March 2026 — Phase 3 refactoring (loadConfig extraction)
//              May 2026 - removed single-shot update timer and replaced with
//              qtimer that is restarted at the end of each UpdateStateMachine() call.
//              fixed bugs in string processing.
//
// Copyright 2026 GAA Custom Electronics, LLC. All rights reserved.
// =============================================================================
#include "controlpanel.h"
#include "ui_controlpanel.h"
#include "cdirselectiondlg.h"
#include "scriptingconsole.h"
#include "Utilities.h"
#include "cfgchecker.h"
#include "cfgmessages.h"

#include <QBuffer>
#include <QPixmap>
#include <QEventLoop>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QString>
#include <QTextEdit>
#include <QTreeView>
#include <QUdpSocket>
#include <QTcpSocket>
#include <QTcpServer>
#include <QTabWidget>

QSemaphore UpdateSemaphore(1);

/*! \brief ControlPanel::ControlPanel
 *  Constructor for the ControlPanel class. This constructor will read the configuration file
 *  and create the control panel.
 *  \param parent The parent widget of this control panel.
 *  \param CPfileName The name of the control panel configuration file to load.
 *  \param S The list of MIPS systems connected to this control panel.
 *  \param prop Pointer to the Properties object for logging.
 *  \param pcp Pointer to the parent control panel, if any.
 */
ControlPanel::ControlPanel(QWidget *parent, QString CPfileName, QList<Comms*> S, Properties *prop, ControlPanel *pcp) :
    QDialog(parent),
    ui(new Ui::ControlPanel)
{
    m_storage.clear();
    ui->setupUi(this);
    ControlPanel::setWindowTitle("Custom control panel, right click for options");
    Systems = S;
    // Init a number of variables
    parentCP = pcp;
    SerialWatchDog = 0;
    HelpFile.clear();
    LoadedConfig = false;
    mc        = nullptr;
    DCBgroups = nullptr;
    statusBar = nullptr;
    modbus = nullptr;
    Defines.clear();
    ARBcompressorButton.clear();
    comp.clear();
    TC.clear();
    TextLabels.clear();
    Tables.clear();
    RFchans.clear();
    RFCchans.clear();
    rfa.clear();
    ADCchans.clear();
    DACchans.clear();
    DCBchans.clear();
    DCBoffsets.clear();
    DCBenables.clear();
    DIOchannels.clear();
    ESIchans.clear();
    ARBchans.clear();
    Ccontrols.clear();
    Cpanels.clear();
    GroupBoxes.clear();
    Tabs.clear();
    ScripButtons.clear();
    devices.clear();
    scriptStr.clear();
    scriptObj.clear();
    plots.clear();
    Containers.clear();
    CPbuttons.clear();
    ModChans.clear();
    cpObjects.clear();
    iBox.clear();
    Sliders.clear();
    extProcs.clear();
    plotData.clear();
    UpdateHoldOff  = 0;
    UpdateStop     = false;
    ShutdownFlag   = false;
    RestoreFlag    = false;
    StartMIPScomms = false;
    SystemIsShutdown = false;
    isUpdating = false;
    scriptconsole = nullptr;
    tcp = nullptr;
    sl.clear();
    tm.clear();
    properties = prop;
    help = new Help();
    comments = new Help();
    LogFile.clear();
    updateCount = generateRandomInt(1, skipCount);
    // Allow user to select the configuration file
    QString fileName;
    if(CPfileName == "") fileName = QFileDialog::getOpenFileName(this, tr("Load Configuration from File"),"",tr("cfg (*.cfg);;All files (*.*)"));
    else fileName = CPfileName;
    if((fileName == "") || (fileName.isEmpty())) return;
    loadConfig(fileName);

    updateTimer = new QTimer(this);
    updateTimer->setSingleShot(true);
    updateTimer->setInterval(10);
    connect(updateTimer, &QTimer::timeout, this, &ControlPanel::UpdateStateMachine);
}

// -----------------------------------------------------------------------------
// loadConfig — reads the .cfg file and creates all widgets and connections.
// -----------------------------------------------------------------------------
/*! \brief ControlPanel::loadConfig
 * Reads the .cfg configuration file and creates all widgets defined in it.
 * Also handles post-load setup (timing signals, script injection, QAction
 * creation, and serial watchdog enable).
 */
void ControlPanel::loadConfig(QString fileName)
{
    QString readOption;
    QStringList resList;
    qint64 filePos = -1, optionsFilePos = -1;
    int NextRecord;
    int nextLine = 0;
    QList<Define *> savedDefines;
    float StepSize = 1.0;
    QString *shutdownValue = nullptr;       // of the last DACchannel or Ccontrol
    // A version 2 file is expanded to plain commands first, and those are read below
    // in place of the file. A version 1 file is read as it is.
    QByteArray expanded;
    cfgVersion = CfgExpander::fileVersion(fileName) == 1 ? 1 : 2;
    if((cfgVersion == 2) && !expandConfig(fileName, &expanded)) return;
    QFile   cfgFile(fileName);
    QBuffer cfgBuffer(&expanded);
    QIODevice &file = cfgVersion == 2 ? static_cast<QIODevice &>(cfgBuffer) : cfgFile;
    // The full path: the working folder changes, for example when settings are loaded
    ControlPanelFile = QFileInfo(fileName).absoluteFilePath();
    if(properties != nullptr) properties->Log("Control panel loaded: " + ControlPanelFile);
    MIPSnames.clear();
    for(int i=0;i<Systems.count();i++)
    {
       QString res = Systems[i]->MIPSname + ": " + Systems[i]->SendMess("GVER\n");
       // Add MIPS firmware version to log file
       if(properties != nullptr) properties->Log(Systems[i]->MIPSname + ": " + Systems[i]->SendMess("GVER\n"));
       MIPSnames += "# " + res + "\n";
    }
    // Open UDP socket to send commands to reader app
    udpSocket = new QUdpSocket(this);
    udpSocket->bind(QHostAddress("127.0.0.1"), 7755);
    QString mess = "Loading control panel, "+ ControlPanelFile;
    udpSocket->writeDatagram(mess.toLocal8Bit(),QHostAddress("127.0.0.1"), 7755);
    // Read the configuration file and create the form as
    // well as all the controls.
    ui->lblBackground->setObjectName("");
    Containers.append(ui->lblBackground);
    if(file.open(QIODevice::ReadOnly|QIODevice::Text))
    {
        QTextStream stream(&file);
        QString line;
        do
        {
            line = stream.readLine();
            if(line.isNull()) break;
            if(line.trimmed().startsWith("#")) continue;
            // First look for sections in double quotes
            // Added Jan 4, 2025, this code will only work for
            // a single double quoted token on a line
            QStringList lineList = line.trimmed().split("\"");
            resList.clear();
            if(lineList.length() > 1) for(int i=0;i<lineList.length();i++)
            {
                // all odd index elements are within double quotes
                if((i&1) == 1)  resList.append(lineList[i].trimmed());
                else if(i == 0) resList += lineList[i].chopped(1).split(",");
                else resList += lineList[i].remove(0,1).split(",");
            }
            else resList = line.trimmed().split(",");
            // Expanded lines have their own rules for quotes
            if(cfgVersion == 2) resList = CfgExpander::splitFields(line);

            // Look for the Options command. This command defines an Options file on
            // the defined MIPS system. This file contins config file options to allow
            // the cfg file to change based on the file found on the attched MIPS system.
            // Options,filename,MIPSname
            if((resList[0].toUpper() == "OPTIONS") && (resList.length()==3))
            {
                readOption = "READSD," + resList[1].trimmed() + ",";
                QString option = SendMess(resList[2].trimmed(),readOption + "1\n").trimmed();
                if(option.contains("?")) continue;
                if(option.contains("not found!")) continue;
                if(option.toUpper() == "EOL") continue;
                line = option;
                resList = line.trimmed().split(",");
                // Save the current file pointer for the NEXT command
                optionsFilePos = stream.pos();
                NextRecord = 2;
            }
            if((resList[0].toUpper() == "NEXT") && (resList.length()==2))
            {
                if(optionsFilePos >= 0)
                {
                    QString option = SendMess(resList[1].trimmed(),readOption + QString::number(NextRecord) + "\n").trimmed();
                    if((option.contains("?")) || (option.contains("not found!")) || (option.toUpper() == "EOL"))
                    {
                        optionsFilePos = -1;
                        continue;
                    }
                    line = option;
                    resList = line.trimmed().split(",");
                    NextRecord++;
                    stream.seek(optionsFilePos);
                }
            }
            // Add the Define subsitutions here, also trim all the tokens to allow
            // the use of white space.
            if((resList[0].toUpper() == "DEFINE") && (resList.length()==3))
            {
                Defines.append(new Define);
                Defines.last()->Name = resList[1].trimmed();
                Defines.last()->Value = resList[2].trimmed();
            }
            for(int i=0;i<Defines.count();i++)
            {
                for(int j=0;j<resList.count();j++)
                {
                    resList[j] = resList[j].trimmed();
                    if(resList[j] == Defines[i]->Name) resList[j] = Defines[i]->Value;
                }
            }
            // Ignore subroutines while processing the cfg file
            if(resList[0].toUpper() == "SUBROUTINE")
            {
                // Read lines until end of subroutine statement
                do
                {
                    line = stream.readLine();
                    if(line.trimmed().startsWith("#")) continue;
                    if(line.trimmed().toUpper().startsWith("ENDSUBROUTINE")) break;
                } while(!line.isNull());
                continue;
            }
            // Process subroutine call. Do the following:
            //  - Save the file pointer
            //  - Find the Subroutine, add its arguments to the list of defines
            //  - Execute until we see EndSubroutine then restore the file pointer
            if((resList[0].toUpper() == "CALL") && (resList.length()>=2))
            {
                // Save file pointer
                filePos = stream.pos();
                // Find the subroutine in the CFG file
                stream.seek(0);
                do
                {
                   line = stream.readLine();
                   if(line.trimmed().startsWith("#")) continue;
                   if(line.trimmed().toUpper().startsWith("SUBROUTINE"))
                   {
                       // We found a subroutine, see if its the right one and has the correct number of args
                       // note this supports overloading
                       QStringList subList;
                       subList = line.trimmed().split(',');
                       if((subList[1] == resList[1]) && (subList.count() == resList.count()))
                       {
                           // Save the current define list and apply args using the define list
                           savedDefines = Defines;
                           Defines.clear();
                           for(int i=2;i<subList.count();i++)
                           {
                               Defines.append((new Define));
                               Defines.last()->Name = subList[i];
                               Defines.last()->Value = resList[i];
                           }
                           break;
                       }
                   }
                   if(line.isNull()) { stream.seek(filePos); filePos = -1; line = "not empty"; break;}
                } while(!line.isNull());               
             }
            // End of Call processing
            if((resList[0].toUpper() == "ENDSUBROUTINE") && (resList.length()==1))
            {
                if(filePos >= 0)
                {
                    stream.seek(filePos);
                    Defines.clear();
                    Defines = savedDefines;
                    savedDefines.clear();
                    filePos = -1;
                }
            }
            if((resList[0].toUpper() == "SCRIPT") && (resList.length()==2))
            {
                scriptStr.append(new ScriptString);
                scriptStr.last()->Name = resList[1].trimmed();
                scriptStr.last()->ScriptText="";
                // Now read the config file until the ENDSCRIPT statement
                do
                {
                    line = stream.readLine();
                    if(line.trimmed().toUpper().startsWith("ENDSCRIPT")) break;
                    scriptStr.last()->ScriptText += line.trimmed() + "\n";
                } while(!line.isNull());
                continue;
            }
            if((resList[0].toUpper() == "SERIALWATCHDOG") && (resList.length()==2)) SerialWatchDog = resList[1].toInt();
            // For Show positions: the widgets this line adds to the container it is in
            QWidget *container = Containers.last();
            QObjectList before;
            if(cfgVersion == 2) before = container->children();
            if((resList[0].toUpper() == "SIZE") && (resList.length()==3))
            {
                this->setFixedSize(resList[1].toInt(),resList[2].toInt());
                ui->lblBackground->setGeometry(0,0,resList[1].toInt(),resList[2].toInt());
                statusBar = new QStatusBar(this);
                statusBar->setGeometry(0,resList[2].toInt()-18,resList[1].toInt(),18);
                statusBar->showMessage("Control panel loaded: " + QDateTime().currentDateTime().toString());
                statusBar->raise();
                connect(statusBar, &QStatusBar::messageChanged, this, &ControlPanel::slotLogStatusBarMessage);
            }
            if((resList[0].toUpper() == "IMAGE") && (resList.length()==2))
            {
                #ifdef Q_OS_MAC
                if(resList[1].startsWith("~")) resList[1] = QDir::homePath() + "/" + resList[1].mid(2);
                #endif
                QPixmap img(findFile(resList[1],QFileInfo(ControlPanelFile).canonicalPath()));
                ui->lblBackground->clear();
                ui->lblBackground->setPixmap(img);
            }
            // scriptObj,name,fileName (or script text name)
            if((resList[0].toUpper() == "SCRIPTOBJ") && (resList.length()==3))
            {
                scriptObj.append(new Script(this,resList[1],resList[2],properties,statusBar));
            }
            // scriptObj,name,fileName (or script text name), call(arguments)
            if((resList[0].toUpper() == "SCRIPTOBJ") && (resList.length()==4))
            {
                scriptObj.append(new Script(this,resList[1],resList[2],properties,statusBar));
                scriptObj.last()->scriptCall = resList[3];
            }
            // PlotData,name,yaxis name, x axis name, num graphs, width, height, x, y
            if((resList[0].toUpper() == "PLOTDATA") && (resList.length()==9))
            {
                plotData.append(new PlotData(Containers.last(),resList[1],resList[2],resList[3],resList[4].toInt(),resList[5].toInt(),resList[6].toInt(),resList[7].toInt(),resList[8].toInt()));
                plotData.last()->Show();
                plotData.last()->w->installEventFilter(this);
                plotData.last()->w->setMouseTracking(true);
                cpObjects.append(stream.pos());
                cpObjects.append("PlotData");
                cpObjects.append(QVariant::fromValue(plotData.last()->w));
            }
            if((resList[0].toUpper() == "SKIPCOUNT") && (resList.length()==2))
            {
                skipCount = resList[1].toInt();
                if(skipCount <= 0) skipCount = 1;
                if(skipCount > 100) skipCount = 100;
                updateCount = generateRandomInt(1, skipCount);
            }
            // ImageBox,filename,width,height,x,y
            if((resList[0].toUpper() == "IMAGEBOX") && (resList.length()==6))
            {
                iBox.append(new QLabel(Containers.last()));
                iBox.last()->setGeometry(resList[4].toInt(),resList[5].toInt(),resList[2].toInt(),resList[3].toInt());
                #ifdef Q_OS_MAC
                if(resList[1].startsWith("~")) resList[1] = QDir::homePath() + "/" + resList[1].mid(2);
                #endif
                QPixmap img(findFile(resList[1],QFileInfo(ControlPanelFile).canonicalPath()));
                img = img.scaled(resList[2].toInt(),resList[3].toInt(), Qt::IgnoreAspectRatio);
                iBox.last()->clear();
                iBox.last()->setPixmap(img);
                iBox.last()->show();
                iBox.last()->lower();
                iBox.last()->installEventFilter(this);
                iBox.last()->setMouseTracking(true);
                cpObjects.append(stream.pos());
                cpObjects.append("ImageBox");
                cpObjects.append(QVariant::fromValue(iBox.last()));
            }
            if((resList[0].toUpper() == "DEVICE") && (resList.length()==6))
            {
                devices.append(new Device(Containers.last(),resList[1],findFile(resList[2],QFileInfo(ControlPanelFile).canonicalPath()),resList[3],resList[4].toInt(),resList[5].toInt()));
                devices.last()->Show();
                cpObjects.append(stream.pos());
                cpObjects.append("Device");
                cpObjects.append(QVariant::fromValue(devices.last()));
            }
            if((resList[0].toUpper() == "DISCOVER") && (resList.length()==2))
            {
                if(resList[1].toUpper().trimmed() == "TRUE")
                {
                    // Create the discovery object (once, lives for the session).
                    if(m_discovery == nullptr) m_discovery = new GAACEDiscovery(this);
                }
                if(resList[1].toUpper().trimmed() == "FALSE")
                {
                    delete m_discovery;
                    m_discovery = nullptr;
                }
            }
            if((resList[0].toUpper() == "TEXTLABEL") && (resList.length()==5))
            {
                TextLabels.append(new TextLabel(Containers.last(),resList[1],resList[2].toInt(),resList[3].toInt(),resList[4].toInt()));
                TextLabels.last()->Show();
                cpObjects.append(stream.pos());
                cpObjects.append("TextLabel");
                cpObjects.append(QVariant::fromValue(TextLabels.last()));
            }
            if((resList[0].toUpper() == "TABLE") && (resList.length()==8))
            {
                Tables.append(new Table(Containers.last(),resList[1],resList[2].toInt(),resList[3].toInt(),resList[4].toInt(),resList[5].toInt(),resList[6].toInt(),resList[7].toInt()));
                Tables.last()->Show();
                cpObjects.append(stream.pos());
                cpObjects.append("Table");
                cpObjects.append(QVariant::fromValue(Tables.last()));
                connect(Tables.last(), &Table::change, this, &ControlPanel::controlChange);
            }
            if((resList[0].toUpper() == "SLIDER") && (resList.length()==8))
            {
                Sliders.append(new Slider(Containers.last(),resList[1],resList[2],resList[3].toInt(),resList[4].toInt(),resList[5].toInt(),resList[6].toInt(),resList[7].toInt()));
                Sliders.last()->Show();
                cpObjects.append(stream.pos());
                cpObjects.append("Slider");
                cpObjects.append(QVariant::fromValue(Sliders.last()));
                connect(Sliders.last(), &Slider::change, this, &ControlPanel::controlChange);
            }
            if((resList[0].toUpper() == "RFCHANNEL") && (resList.length()==6))
            {
                RFchans.append(new RFchannel(Containers.last(),resList[1],resList[2],resList[4].toInt(),resList[5].toInt()));
                RFchans.last()->Channel = resList[3].toInt();
                RFchans.last()->comms = FindCommPort(resList[2],Systems);
                RFchans.last()->Show();
                cpObjects.append(stream.pos());
                cpObjects.append("RFchannel");
                cpObjects.append(QVariant::fromValue(RFchans.last()));
            }
            if((resList[0].toUpper() == "RFCCHANNEL") && (resList.length()==6))
            {
                RFCchans.append(new RFCchannel(Containers.last(),resList[1],resList[2],resList[4].toInt(),resList[5].toInt()));
                RFCchans.last()->Channel = resList[3].toInt();
                RFCchans.last()->comms = FindCommPort(resList[2],Systems);
                RFCchans.last()->Show();
                cpObjects.append(stream.pos());
                cpObjects.append("RFCchannel");
                cpObjects.append(QVariant::fromValue(RFCchans.last()));
            }
            if((resList[0].toUpper() == "ADCCHANNEL") && (resList.length()>=6))
            {
                ADCchans.append(new ADCchannel(Containers.last(),resList[1],resList[2],resList[4].toInt(),resList[5].toInt()));
                ADCchans.last()->Channel = resList[3].toInt();
                ADCchans.last()->comms = FindCommPort(resList[2],Systems);
                if(resList.length()>=7)  ADCchans.last()->m = resList[6].toFloat();
                if(resList.length()>=8)  ADCchans.last()->b = resList[7].toFloat();
                if(resList.length()>=9)  ADCchans.last()->Units = resList[8];
                if(resList.length()>=10) ADCchans.last()->Format = resList[9];
                if(resList.length()>=11) ADCchans.last()->U = resList[10].toFloat();
                if(resList.length()>=12) ADCchans.last()->LLimit = resList[11].trimmed();
                ADCchans.last()->Show();
                cpObjects.append(stream.pos());
                cpObjects.append("ADCchannel");
                cpObjects.append(QVariant::fromValue(ADCchans.last()));
            }
            if((resList[0].toUpper() == "DACCHANNEL") && (resList.length()>=6))
            {
                DACchans.append(new DACchannel(Containers.last(),resList[1],resList[2],resList[4].toInt(),resList[5].toInt()));
                DACchans.last()->Channel = resList[3].toInt();
                DACchans.last()->comms = FindCommPort(resList[2],Systems);
                if(resList.length()>=7)  DACchans.last()->m = resList[6].toFloat();
                if(resList.length()>=8)  DACchans.last()->b = resList[7].toFloat();
                if(resList.length()>=9)  DACchans.last()->Units = resList[8];
                if(resList.length()>=10) DACchans.last()->Format = resList[9];
                DACchans.last()->Show();
                shutdownValue = &DACchans.last()->ShutdownValue;
                cpObjects.append(stream.pos());
                cpObjects.append("DACchannel");
                cpObjects.append(QVariant::fromValue(DACchans.last()));
            }
            // ShutdownValue,value: for the DACchannel or Ccontrol above it, what a shutdown sets
            if((resList[0].toUpper() == "SHUTDOWNVALUE") && (resList.length()==2) && (shutdownValue != nullptr)) *shutdownValue = resList[1].trimmed();
            if((resList[0].toUpper() == "CPANEL") && (resList.length()==5))
            {
                Cpanels.append(new Cpanel(Containers.last(),resList[1],findFile(resList[2],QFileInfo(ControlPanelFile).canonicalPath()),resList[3].toInt(),resList[4].toInt(),Systems,properties,this));
                Cpanels.last()->Show();
                cpObjects.append(stream.pos());
                cpObjects.append("Cpanel");
                cpObjects.append(QVariant::fromValue(Cpanels.last()));
            }
            if((resList[0].toUpper() == "STEP") && (resList.length()==2))
            {
                StepSize = resList[1].toFloat();
            }
            if((resList[0].toUpper() == "CCONTROL") && (resList.length()>=10))
            {
                Ccontrols.append(new Ccontrol(Containers.last(),resList[1],resList[2],resList[3],resList[4],resList[5],resList[6],resList[7],resList[8].toInt(),resList[9].toInt()));
                if(resList.length()>=11) Ccontrols.last()->Dtype = resList[10];
                shutdownValue = &Ccontrols.last()->ShutdownValue;
                Ccontrols.last()->comms = FindCommPort(resList[2],Systems);
                Ccontrols.last()->Step = StepSize;
                Ccontrols.last()->skipCount = skipCount;
                Ccontrols.last()->Show();
                cpObjects.append(stream.pos());
                cpObjects.append("Ccontrol");
                cpObjects.append(QVariant::fromValue(Ccontrols.last()));
                connect(Ccontrols.last(), &Ccontrol::change, this, &ControlPanel::controlChange);
            }
            if(resList[0].toUpper() == "COMBOBOXLIST")
            {
                QString list;
                list.clear();
                for(int i=1;i<resList.count();i++)
                {
                    if(i>1) list += ",";
                    list += resList[i];
                }
                Ccontrols.last()->SetList(list);
            }
            if((resList[0].toUpper() == "DCBCHANNEL") && (resList.length()==6))
            {
                DCBchans.append(new DCBchannel(Containers.last(),resList[1],resList[2],resList[4].toInt(),resList[5].toInt()));
                DCBchans.last()->Channel = resList[3].toInt();
                DCBchans.last()->comms = FindCommPort(resList[2],Systems);
                DCBchans.last()->Show();
                cpObjects.append(stream.pos());
                cpObjects.append("DCBchannel");
                cpObjects.append(QVariant::fromValue(DCBchans.last()));
            }
            if((resList[0].toUpper() == "DCBOFFSET") && (resList.length()==6))
            {
                DCBoffsets.append(new DCBoffset(Containers.last(),resList[1],resList[2],resList[4].toInt(),resList[5].toInt()));
                DCBoffsets.last()->Channel = resList[3].toInt();
                DCBoffsets.last()->comms = FindCommPort(resList[2],Systems);
                DCBoffsets.last()->Show();
                cpObjects.append(stream.pos());
                cpObjects.append("DCBoffset");
                cpObjects.append(QVariant::fromValue(DCBoffsets.last()));
            }
            if((resList[0].toUpper() == "DCBENABLE") && (resList.length()==5))
            {
                DCBenables.append(new DCBenable(Containers.last(),resList[1],resList[2],resList[3].toInt(),resList[4].toInt()));
                DCBenables.last()->comms = FindCommPort(resList[2],Systems);
                DCBenables.last()->Show();
                cpObjects.append(stream.pos());
                cpObjects.append("DCBenable");
                cpObjects.append(QVariant::fromValue(DCBenables.last()));
            }
            if((resList[0].toUpper() == "DIOCHANNEL") && (resList.length()>=6))
            {
                DIOchannels.append(new DIOchannel(Containers.last(),resList[1],resList[2],resList[4].toInt(),resList[5].toInt()));
                DIOchannels.last()->Channel = resList[3];
                DIOchannels.last()->comms = FindCommPort(resList[2],Systems);
                DIOchannels.last()->Show();
                cpObjects.append(stream.pos());
                cpObjects.append("DIOchannel");
                cpObjects.append(QVariant::fromValue(DIOchannels.last()));
                if(resList.length() >= 7)
                {
                    if(resList[6].toUpper().trimmed() == "TRUE") DIOchannels.last()->ReadOnly=true;
                    if(resList[6].toUpper().trimmed() == "FALSE") DIOchannels.last()->ReadOnly=false;
                }
            }
            if((resList[0].toUpper() == "ESICHANNEL") && (resList.length()==6))
            {
                ESIchans.append(new ESI(Containers.last(),resList[1],resList[2],resList[4].toInt(),resList[5].toInt()));
                ESIchans.last()->Channel = resList[3].toInt();
                ESIchans.last()->comms = FindCommPort(resList[2],Systems);
                ESIchans.last()->Show();
                cpObjects.append(stream.pos());
                cpObjects.append("ESI");
                cpObjects.append(QVariant::fromValue(ESIchans.last()));
            }
            if((resList[0].toUpper() == "ARBCHANNEL") && (resList.length()==6))
            {
                ARBchans.append(new ARBchannel(Containers.last(),resList[1],resList[2],resList[4].toInt(),resList[5].toInt()));
                ARBchans.last()->Channel = resList[3].toInt();
                ARBchans.last()->comms = FindCommPort(resList[2],Systems);
                ARBchans.last()->Show();
                cpObjects.append(stream.pos());
                cpObjects.append("ARBchannel");
                cpObjects.append(QVariant::fromValue(ARBchans.last()));
            }
            if((resList[0].toUpper() == "RFAMP") && (resList.length()==6))
            {
                rfa.append(new RFamp(Containers.last(),resList[1],resList[2],resList[3].toInt()));
                rfa.last()->comms = FindCommPort(resList[2],Systems);
                QWidget *widget = new QWidget(Containers.last());
                widget->setGeometry(resList[4].toInt(),resList[5].toInt(),280,290);
                QVBoxLayout *layout = new QVBoxLayout(widget);
                layout->addWidget(rfa.last());
                rfa.last()->show();
                rfa.last()->installEventFilter(this);
                rfa.last()->setMouseTracking(true);
                widget->setMouseTracking(true);
                cpObjects.append(stream.pos());
                cpObjects.append("RFamp");
                cpObjects.append(QVariant::fromValue(widget));
            }
            if((resList[0].toUpper() == "MODBUS") && (resList.length()==4))
            {
               modbus = new ModBus(resList[1],resList[2],resList[3]);
            }
            if((resList[0].toUpper() == "MODCHANNEL") && (resList.length()==10))
            {
               // ModChannel,Name,Add,Table,Chan,m,b,units,x,y
               ModChans.append(new ModChannel(Containers.last(),resList[1],resList[2].toInt(),resList[3].toInt(),resList[4].toInt(),resList[5].toFloat(),resList[6].toFloat(),resList[7],resList[8].toInt(),resList[9].toInt()));
               ModChans.last()->modbus = modbus;
               ModChans.last()->Show();
               cpObjects.append(stream.pos());
               cpObjects.append("ModChannel");
               cpObjects.append(QVariant::fromValue(ModChans.last()));
            }
            if((resList[0].toUpper() == "MODCHANNELWRITABLE") && (resList.length()==2))
            {
               if(ModChans.count() > 0)
               {
                   if(resList[1].toUpper() == "TRUE")
                   {
                       ModChans.last()->Writable = true;
                   }
                   else
                   {
                       ModChans.last()->Writable = false;
                   }
               }
            }
            if((resList[0].toUpper() == "SCRIPTBUTTON") && (resList.length()==5))
            {
                QString sfn = findFile(resList[2],QFileInfo(ControlPanelFile).canonicalPath());
                if(sfn == "") sfn = resList[2];
                ScripButtons.append(new ScriptButton(Containers.last(), resList[1], sfn, resList[3].toInt(), resList[4].toInt(), properties, statusBar));
                ScripButtons.last()->Show();
                cpObjects.append(stream.pos());
                cpObjects.append("ScriptButton");
                cpObjects.append(QVariant::fromValue(ScripButtons.last()));
            }
            if((resList[0].toUpper() == "SCRIPTBUTTON") && (resList.length()==6))
            {
                QString sfn = findFile(resList[2],QFileInfo(ControlPanelFile).canonicalPath());
                if(sfn == "") sfn = resList[2];
                ScripButtons.append(new ScriptButton(Containers.last(), resList[1], sfn, resList[4].toInt(), resList[5].toInt(), properties, statusBar));
                ScripButtons.last()->Show();
                ScripButtons.last()->scriptCall = resList[3];
                cpObjects.append(stream.pos());
                cpObjects.append("ScriptButton");
                cpObjects.append(QVariant::fromValue(ScripButtons.last()));
            }
            if((resList[0].toUpper() == "CALLONUPDATE") && (resList.length()==2))
            {
               if(ScripButtons.count() >= 1)
                  if(resList[1].toUpper().trimmed() == "TRUE") ScripButtons.last()->CallOnUpdate = true;
            }
            if((resList[0].toUpper() == "CALLONSTART") && (resList.length()==2))
            {
               if(ScripButtons.count() >= 1)
                  if(resList[1].toUpper().trimmed() == "TRUE") ScripButtons.last()->CallOnStart = true;
            }
            if((resList[0].toUpper() == "CPBUTTON") && (resList.length()==5))
            {
                CPbuttons.append(new CPbutton(Containers.last(), resList[1], findFile(resList[2],QFileInfo(ControlPanelFile).canonicalPath()), resList[3].toInt(), resList[4].toInt()));
                CPbuttons.last()->Show();
                connect(CPbuttons.last(), &CPbutton::CPselected, this, &ControlPanel::slotCPselected);
                cpObjects.append(stream.pos());
                cpObjects.append("CPbutton");
                cpObjects.append(QVariant::fromValue(CPbuttons.last()));
            }
            if((resList[0].toUpper() == "STATUSLIGHT") && (resList.length()==4))
            {
                sl.append(new StatusLight(Containers.last(),resList[1],resList[2].toInt(), resList[3].toInt()));
                sl.last()->Show();
                cpObjects.append(stream.pos());
                cpObjects.append("StatusLight");
                cpObjects.append(QVariant::fromValue(sl.last()));
            }
            if((resList[0].toUpper() == "TEXTMESSAGE") && (resList.length()==4))
            {
                tm.append(new TextMessage(Containers.last(),resList[1],resList[2].toInt(), resList[3].toInt()));
                tm.last()->Show();
                cpObjects.append(stream.pos());
                cpObjects.append("TextMessage");
                cpObjects.append(QVariant::fromValue(tm.last()));
            }
            // Tab,width, Name, height, X, Y, Tab names....
            if((resList[0].toUpper() == "TAB") && (resList.length()>=7))
            {
                Tabs.append(new QTabWidget(Containers.last()));
                Tabs.last()->setGeometry(resList[4].toInt(),resList[5].toInt(),resList[2].toInt(),resList[3].toInt());
                Tabs.last()->tabBar()->setStyleSheet("QTabBar::tab:selected {color: white; background-color: rgb(90,90,255);}");
                for(int i=6; i<resList.length(); i++)
                {
                    Tabs.last()->addTab(new QWidget(),resList[i]);
                    Tabs.last()->widget(i-6)->setObjectName(resList[i]);
                }
                if(Containers.last()->objectName() != "") Tabs.last()->setObjectName(Containers.last()->objectName() + "." + resList[1]);
                else Tabs.last()->setObjectName(resList[1]);
                Tabs.last()->installEventFilter(this);
                Tabs.last()->setMouseTracking(true);
                cpObjects.append(stream.pos());
                cpObjects.append("Tab");
                cpObjects.append(QVariant::fromValue(Tabs.last()));
            }
            // Select tab for control placement
            // TabSelect,Name,TabName
            // TabSelectEnd
            if((resList[0].toUpper() == "TABSELECT") && (resList.length()==3))
            {
                // Find this tab name in the list of tabs
                QTabWidget *tab;
                foreach(tab, Tabs)
                {
                    if(tab->objectName().endsWith(resList[1]))
                    {
                        // Now find the proper tab
                        for(int i = 0; i<tab->count(); i++)
                        {

                            if(Containers.last()->objectName() != "") tab->widget(i)->setObjectName(Containers.last()->objectName() + "." + tab->tabText(i));
                            else tab->widget(i)->setObjectName(tab->tabText(i));

                            if(tab->tabText(i) == resList[2])
                            {
                                Containers.append(tab->widget(i));
                            }
                        }
                    }
                }
            }
            if(resList[0].toUpper() == "TABSELECTEND")
            {
                Containers.removeLast();
                if(Containers.count() == 0) Containers.append(ui->lblBackground);
            }
            // GroupBox,name,width,height,X,Y  // Command to start group
            // GroupBoxEnd                     // Signals end of group box
            if((resList[0].toUpper() == "GROUPBOX") && ((resList.length()==6) || (resList.length()==8)))
            {
                if(resList.length()==8)
                {
                    QScrollArea *scrollArea = new QScrollArea(Containers.last());
                    scrollArea->setGeometry(resList[4].toInt(),resList[5].toInt(),resList[6].toInt(),resList[7].toInt());
                    scrollArea->setStyleSheet("QScrollArea { border: 0px; }");
                    GroupBoxes.append(new QGroupBox(Containers.last()));
                    GroupBoxes.last()->setGeometry(resList[4].toInt(),resList[5].toInt(),resList[2].toInt(),resList[3].toInt());
                    GroupBoxes.last()->setTitle(resList[1]);
                    if(resList[1] != "")
                    {
                        if(Containers.last()->objectName() != "") GroupBoxes.last()->setObjectName(Containers.last()->objectName() + "." + resList[1]);
                        else GroupBoxes.last()->setObjectName(resList[1]);
                    }
                    else if(Containers.last()->objectName() != "") GroupBoxes.last()->setObjectName(Containers.last()->objectName());
                    Containers.append(GroupBoxes.last());
                    GroupBoxes.last()->installEventFilter(this);
                    GroupBoxes.last()->setMouseTracking(true);
                    GroupBoxes.last()->setMinimumSize(resList[2].toInt(),resList[3].toInt());
                    scrollArea->setWidget(GroupBoxes.last());
                }
                else
                {
                    GroupBoxes.append(new QGroupBox(Containers.last()));
                    GroupBoxes.last()->setGeometry(resList[4].toInt(),resList[5].toInt(),resList[2].toInt(),resList[3].toInt());
                    GroupBoxes.last()->setTitle(resList[1]);
                    if(resList[1] != "")
                    {
                        if(Containers.last()->objectName() != "") GroupBoxes.last()->setObjectName(Containers.last()->objectName() + "." + resList[1]);
                        else GroupBoxes.last()->setObjectName(resList[1]);
                    }
                    else if(Containers.last()->objectName() != "") GroupBoxes.last()->setObjectName(Containers.last()->objectName());
                    Containers.append(GroupBoxes.last());
                    GroupBoxes.last()->installEventFilter(this);
                    GroupBoxes.last()->setMouseTracking(true);
                }
                cpObjects.append(stream.pos());
                cpObjects.append("GroupBox");
                cpObjects.append(QVariant::fromValue(GroupBoxes.last()));
            }
            if(resList[0].toUpper() == "GROUPBOXEND")
            {
                Containers.removeLast();
                if(Containers.count() == 0) Containers.append(ui->lblBackground);
            }
            if((resList[0].toUpper() == "TIMING") && (resList.length()==5))
            {
                TC.append(new TimingControl(Containers.last(),resList[1],resList[2],resList[3].toInt(),resList[4].toInt()));
                TC.last()->comms = FindCommPort(resList[2],Systems);
                TC.last()->statusBar = statusBar;
                TC.last()->properties = properties;
                TC.last()->Show();
                connect(TC.last(), &TimingControl::dataAcquired, this, &ControlPanel::slotDataAcquired);
                connect(TC.last(), &TimingControl::dataFileDefined, this, &ControlPanel::slotDataFileDefined);
                connect(TC.last()->TG, &TimingGenerator::change, this, &ControlPanel::controlChange);
                cpObjects.append(stream.pos());
                cpObjects.append("Timing");
                cpObjects.append(QVariant::fromValue(TC.last()));
            }
            if((resList[0].toUpper() == "FRAMECNTADJ") && (resList.length()==2))
            {
                if(TC.count() > 0)
                {
                    TC.last()->FrameCtAdj = resList[1].toInt();
                    TC.last()->TG->FrameCtAdj = resList[1].toInt();
                }
            }
            if((resList[0].toUpper() == "ALWAYSGENERATE") && (resList.length()==2))
            {
                if((resList[1].toUpper() == "YES"))
                {
                    if(TC.count() > 0) TC.last()->AlwaysGenerate = true;
                }
            }
            if((resList[0].toUpper() == "EVENTCONTROL") && (resList.length()==5))
            {
                TC.last()->TG->EC.append(new EventControl(Containers.last(),resList[1],resList[2],resList[3].toInt(),resList[4].toInt()));
                TC.last()->TG->EC.last()->Show();
                connect(TC.last()->TG->EC.last(), &EventControl::EventChanged, TC.last(), &TimingControl::slotEventChanged);
            }
            if((resList[0].toUpper() == "FILENAME") && (resList.length()==2)) if(TC.count() > 0) TC.last()->fileName = resList[1];
            if((resList[0].toUpper() == "SHUTDOWN") && (resList.length()==4))
            {
                SD = new Shutdown(Containers.last(),resList[1],resList[2].toInt(),resList[3].toInt());
                SD->Show();
                connect(SD, &Shutdown::ShutdownSystem, this, &ControlPanel::pbSD);
                connect(SD, &Shutdown::EnableSystem, this, &ControlPanel::pbSE);
                SD->setFocus();
                cpObjects.append(stream.pos());
                cpObjects.append("Shutdown");
                cpObjects.append(QVariant::fromValue(SD));
            }
            if((resList[0].toUpper() == "SAVELOAD") && (resList.length()==5))
            {
                SL = new SaveLoad(Containers.last(),resList[1],resList[2],resList[3].toInt(),resList[4].toInt());
                SL->Show();
                connect(SL, &SaveLoad::Save, this, &ControlPanel::pbSave);
                connect(SL, &SaveLoad::Load, this, &ControlPanel::pbLoad);
                cpObjects.append(stream.pos());
                cpObjects.append("SaveLoad");
                cpObjects.append(QVariant::fromValue(SL));
            }
            // COMPRESSOR,name,MIPS name,X,Y
            if((resList[0].toUpper() == "COMPRESSOR") && (resList.length()==5))
            {
                // Enable the ARB compressor button
                ARBcompressorButton.append(new QPushButton(resList[1],Containers.last()));
                ARBcompressorButton.last()->setGeometry(resList[3].toInt(),resList[4].toInt(),150,32);
                ARBcompressorButton.last()->setAutoDefault(false);
                ARBcompressorButton.last()->setToolTip("Press this button to edit the compression options");
                comp.append(new Compressor(Containers.last(),resList[1],resList[2]));
                comp.last()->comms = FindCommPort(resList[2],Systems);
                connect(ARBcompressorButton.last(), &QPushButton::pressed, this, &ControlPanel::pbARBcompressor);
                ARBcompressorButton.last()->installEventFilter(this);
                ARBcompressorButton.last()->setMouseTracking(true);
                cpObjects.append(stream.pos());
                cpObjects.append("Compressor");
                cpObjects.append(QVariant::fromValue(ARBcompressorButton.last()));
            }
            if((resList[0].toUpper() == "MIPSCOMMS") && (resList.length()==3))
            {
                if(parentCP == nullptr)
                {
                    // Enable the MIPS communication button
                    MIPScommsButton = new QPushButton("MIPS comms",Containers.last());
                    MIPScommsButton->setGeometry(resList[1].toInt(),resList[2].toInt(),150,32);
                    MIPScommsButton->setAutoDefault(false);
                    MIPScommsButton->setToolTip("Press this button to manually send commands to MIPS");
                    connect(MIPScommsButton, &QPushButton::pressed, this, &ControlPanel::pbMIPScomms);
                    MIPScommsButton->installEventFilter(this);
                    MIPScommsButton->setMouseTracking(true);
                    cpObjects.append(stream.pos());
                    cpObjects.append("MIPScomms");
                    cpObjects.append(QVariant::fromValue(MIPScommsButton));
                }
            }
            if(resList[0].toUpper() == "ACQUIRE")
            {
                if(TC.count() > 0)
                {
                    TC.last()->AD->Acquire = line.mid(line.indexOf(",")+1);
                    if(cfgVersion == 2) TC.last()->AD->Acquire = QStringList(resList.mid(1)).join(",");
                    #ifdef Q_OS_MAC
                    if(TC.last()->AD->Acquire .startsWith("~")) TC.last()->AD->Acquire  = QDir::homePath() + "/" + TC.last()->AD->Acquire .mid(2);
                    #endif
                }
            }
            if((resList[0].toUpper() == "SCRIPT") && (resList.length()==3))
            {
                // Use QTscript and place a button at the defined location.
                scriptButton = new QPushButton("Scripting",Containers.last());
                scriptButton->setGeometry(resList[1].toInt(),resList[2].toInt(),150,32);
                scriptButton->setAutoDefault(false);
                scriptButton->setToolTip("Press this button load or define a script");
                connect(scriptButton, &QPushButton::pressed, this, &ControlPanel::pbScript);
                scriptconsole = new ScriptingConsole(this,properties);
                scriptButton->installEventFilter(this);
                scriptButton->setMouseTracking(true);
                cpObjects.append(stream.pos());
                cpObjects.append("ScriptButton");
                cpObjects.append(QVariant::fromValue(scriptButton));
            }
            if((resList[0].toUpper() == "DCBGROUPS") && (resList.length()==3))
            {
                DCBgroups = new DCBiasGroups(Containers.last(),resList[1].toInt(),resList[2].toInt());
                DCBgroups->Show();
                connect(DCBgroups, &DCBiasGroups::disable, this, &ControlPanel::DCBgroupDisable);
                connect(DCBgroups, &DCBiasGroups::enable, this, &ControlPanel::DCBgroupEnable);
                cpObjects.append(stream.pos());
                cpObjects.append("DCBgroups");
                cpObjects.append(QVariant::fromValue(DCBgroups));
            }
            if((resList[0].toUpper() == "INITPARMS") && (resList.length()==2))
            {
                // Load the file and apply the initialization MIPS commands
                #ifdef Q_OS_MAC
                if(resList[1].startsWith("~")) resList[1] = QDir::homePath() + "/" + resList[1].mid(2);
                #endif
                InitMIPSsystems(findFile(resList[1],QFileInfo(ControlPanelFile).canonicalPath()));
            }
            if((resList[0].toUpper() == "SENDCOMMAND") && (resList.length()>2))
            {
                // Send a command to the selected MIPS system. The command is built from
                // the fields, not from the line as read, so Define names are replaced.
                SendCommand(resList[1],QStringList(resList.mid(2)).join(",") + "\n");
            }
            if((resList[0].toUpper() == "HELP") && (resList.length()==2))
            {
                HelpFile = resList[1];
                #ifdef Q_OS_MAC
                if(HelpFile.startsWith("~")) HelpFile = QDir::homePath() + "/" + HelpFile.mid(2);
                #endif
                // Look for the help file the same way as the other file
                // commands: as given, then in the cfg file's folder, then in
                // the application folder. If it is not found the name is kept
                // and a status message reports it when help is requested.
                {
                    QString found = findFile(HelpFile,QFileInfo(ControlPanelFile).canonicalPath());
                    if(!found.isEmpty()) HelpFile = found;
                }
            }
            if((resList[0].toUpper() == "TCPSERVER") && (resList.length()==2))
            {
                tcp = new TCPserver();
                tcp->port = resList[1].toInt();
                tcp->statusbar = statusBar;
                tcp->listen();
                connect(tcp, &TCPserver::lineReady, this, &ControlPanel::tcpCommand);
            }
            if(cfgVersion == 2)
            {
                // Find the line in the expanded cfg, script text was read above
                while((nextLine < cfgLines.count()) && (cfgLines[nextLine].fields.isEmpty() || (cfgLines[nextLine].text != line))) nextLine++;
                if(nextLine < cfgLines.count()) addPanelItem(resList, cfgLines[nextLine++].place, container, before);
            }
        } while(!line.isNull());
    }
    file.close();
    cfgLines.clear();
    foreach(TimingControl *tc, TC)
    {
        tc->TG->AddSignal("Trig out","t");
        tc->TG->AddSignal("Delta t","d");
        foreach(ARBchannel *arb, ARBchans)
        {
            if(arb->MIPSnm == tc->MIPSnm)
            {
                tc->TG->AddSignal("ARBcomp","r");
                tc->TG->AddSignal("ARBsync","s");
                tc->TG->AddSignal("ARBct","c");
                tc->TG->AddSignal("ARB1aux","101");
                tc->TG->AddSignal("ARB2aux","102");
                tc->TG->AddSignal("ARB3aux","103");
                tc->TG->AddSignal("ARB4aux","104");
                break;
            }
        }
        ControlPanel *cp = this;
        while(cp != nullptr)
        {
            // Add DC bias channels
            foreach(DCBchannel *dcb, cp->DCBchans) if(dcb->MIPSnm == tc->MIPSnm) tc->TG->AddSignal(dcb->Title, QString::number(dcb->Channel));
            // Add DIO channels
            foreach(DIOchannel *dio, cp->DIOchannels) if(dio->MIPSnm == tc->MIPSnm) tc->TG->AddSignal(dio->Title, dio->Channel);
            // Add RF drive channels
            foreach(RFchannel *rfc, cp->RFchans) if(rfc->MIPSnm == tc->MIPSnm) tc->TG->AddSignal(rfc->Title, QString::number(rfc->Channel + 32));
            foreach(RFCchannel *rfc, cp->RFCchans) if(rfc->MIPSnm == tc->MIPSnm) tc->TG->AddSignal(rfc->Title, QString::number(rfc->Channel + 32));
            cp = cp->parentCP;
        }
    }
    // Look at all the script buttons and if the file name matches a script
    // string then place script text in the script button and set the
    // fixed string flag
    foreach(ScriptButton *scrpt, ScripButtons)
    {
        foreach(ScriptString *SS, scriptStr)
        {
            if(SS->Name == scrpt->FileName)
            {
                scrpt->ScriptText = SS->ScriptText;
                scrpt->ScriptTextFixed = true;
                // Look for a script string named Common and append it
                // to the current script
                foreach(ScriptString *CS, scriptStr)
                {
                    if(CS->Name == "Common")
                    {
                        scrpt->ScriptText += CS->ScriptText;
                    }
                }
            }
        }
    }
    // Look at all the script objects and if the file name matches a script
    // string then place script text in the scriptObj
    foreach(Script *scrpt, scriptObj)
    {
        foreach(ScriptString *SS, scriptStr)
        {
            if(SS->Name == scrpt->fileName)
            {
                scrpt->scriptText = SS->ScriptText;
                // Look for a script string named Common and append it
                // to the current script
                foreach(ScriptString *CS, scriptStr)
                {
                    if(CS->Name == "Common")
                    {
                        scrpt->scriptText += CS->ScriptText;
                    }
                }
            }
        }
    }
    LoadedConfig = true;
    ui->lblBackground->installEventFilter(this);

    // Popup options menu actions
    Comments = new QAction("Comments", this);
    connect(Comments, &QAction::triggered, this, &ControlPanel::slotComments);
    SaveCP = new QAction("Save this Control Panel", this);
    connect(SaveCP, &QAction::triggered, this, &ControlPanel::slotSaveCP);
    ReloadCP = new QAction("Reload panel", this);
    // Queued, so that the menu has closed before the panel asks anything
    connect(ReloadCP, &QAction::triggered, this, &ControlPanel::slotReloadCP, Qt::QueuedConnection);
    ShowPositions = new QAction("Show positions", this);
    ShowPositions->setCheckable(true);
    connect(ShowPositions, &QAction::toggled, this, &ControlPanel::slotShowPositions, Qt::QueuedConnection);
    GeneralHelp = new QAction("General help", this);
    connect(GeneralHelp, &QAction::triggered, this, &ControlPanel::slotGeneralHelp);
    MIPScommands = new QAction("MIPS commands", this);
    connect(MIPScommands, &QAction::triggered, this, &ControlPanel::slotMIPScommands);
    ScriptHelp  = new QAction("Script help", this);
    connect(ScriptHelp, &QAction::triggered, this, &ControlPanel::slotScriptHelp);
    if(!HelpFile.isEmpty())
    {
        ThisHelp = new QAction("This control panel help", this);
        connect(ThisHelp, &QAction::triggered, this, &ControlPanel::slotThisControlPanelHelp);
    }
    OpenLogFile = new QAction("Open data log", this);
    connect(OpenLogFile, &QAction::triggered, this, &ControlPanel::slotOpenLogFile);
    CloseLogFile = new QAction("Close data log", this);
    connect(CloseLogFile, &QAction::triggered, this, &ControlPanel::slotCloseLogFile);
    if(SerialWatchDog > 0)
    {
        if(properties != nullptr) properties->Log("Enabling serial watch dog on MIPS system(s)");
        for(int i=0;i<Systems.count();i++)
        {
           Systems[i]->SendCommand("SSERWD," + QString::number(SerialWatchDog) + "\n");
        }
    }
    if(m_discovery != nullptr)
    {
        // Log or act on each new device as it's found within the window.
        connect(m_discovery, &GAACEDiscovery::newDeviceFound,
                this, &ControlPanel::onNewDeviceFound);

        // Log when each discovery cycle finishes.
        connect(m_discovery, &GAACEDiscovery::discoveryComplete,
                this, [](int count)
                {
                    qDebug("Discovery complete: %d new device(s) found", count);
                });

        // Run discovery immediately on startup, then every 60 seconds.
        m_discovery->start();

        m_discoveryTimer = new QTimer(this);
        m_discoveryTimer->setInterval(60000);
        connect(m_discoveryTimer, &QTimer::timeout,
                m_discovery, &GAACEDiscovery::start);
        m_discoveryTimer->start();
    }
}

/*! \brief ControlPanel::addPanelItem
 * Records what a cfg line made, if it has a position: the widgets in its container
 * that are not in before. Not simply the last ones, a picture is moved to the front.
 */
void ControlPanel::addPanelItem(const QStringList &fields, const CfgPlace &place, QWidget *container, const QObjectList &before)
{
    static const QStringList noName = {"IMAGEBOX", "SHUTDOWN", "SAVELOAD", "MIPSCOMMS", "SCRIPT", "DCBGROUPS"};
    PanelItem item;
    QString   cmd = fields[0].toUpper();
    int       x   = PanelItem::xField(fields);

    if(x == 0) return;
    item.command = fields[0];
    item.place   = place;
    item.at      = QPoint(fields[x].toInt(), fields[x + 1].toInt());
    if(!noName.contains(cmd))
    {
        item.name = fields[1];
        // A text label has no name, show its text
        if((cmd != "TEXTLABEL") && !container->objectName().isEmpty()) item.name = container->objectName() + "." + fields[1];
    }
    QSet<QObject *> old(before.begin(), before.end());
    foreach(QObject *object, container->children())
    {
        if(old.contains(object)) continue;
        // Leave out dialogs, and the control classes: those are not seen, their widgets are
        QWidget *widget = qobject_cast<QWidget *>(object);
        if((widget != nullptr) && !widget->isWindow() && QByteArray(widget->metaObject()->className()).startsWith('Q')) item.parts.append(widget);
    }
    if(cmd == "GROUPBOX") item.inside = GroupBoxes.last();
    if(cmd == "TAB")      item.inside = Tabs.last();
    if(!item.parts.isEmpty()) panelItems.append(item);
}

/*! \brief ControlPanel::expandConfig
 * Reads and checks a version 2 cfg file. Returns false, and lists the errors in a
 * window, if it can't be loaded. Warnings are listed too, by the main panel only:
 * its check includes the child panels. With checkOnly warnings are left for when
 * the file is loaded.
 */
bool ControlPanel::expandConfig(QString fileName, QByteArray *expanded, bool checkOnly)
{
    CfgChecker checker;

    if(parentCP == nullptr) CfgMessages::closeAll();
    foreach(Comms *system, Systems) checker.systems.append(system->MIPSname);
    checker.appFolder = applicationFolder();
    bool good = checker.check(fileName);
    if(properties != nullptr)
    {
        foreach(QString message, checker.errors)   properties->Log("Control panel error: " + message);
        foreach(QString message, checker.warnings) properties->Log("Control panel warning: " + message);
    }
    bool mainChecked = (parentCP != nullptr) && (parentCP->cfgVersion == 2);
    if(!good || (!checker.warnings.isEmpty() && !mainChecked && !checkOnly))
    {
        CfgMessages *messages = new CfgMessages(fileName, checker.errors, checker.warnings);
        messages->show();
        // The panel is shown after this, bring the messages back in front of it
        QTimer::singleShot(500, messages, [messages]() { messages->raise(); messages->activateWindow(); });
    }
    *expanded = checker.expander.text().toUtf8();
    if(!checkOnly) cfgLines = checker.expander.lines;
    return good;
}

// Called once per new device found in a discovery cycle.
void ControlPanel::onNewDeviceFound(const GAACEDeviceInfo &info)
{
    qDebug("New device: name=%s  type=%s  version=%s  ip=%s  port=%d",
           qPrintable(info.name),
           qPrintable(info.type),
           qPrintable(info.version),
           qPrintable(info.ip.toString()),
           info.port);

    // TODO: open your TCP connection here using info.ip and info.port,
    // then call m_discovery->markConnected(info.name) once it's up,
    // and m_discovery->markDisconnected(info.name) when it drops.
    Comms *comms = new Comms(info.ip.toString(), info.port, statusBar);
    bool *wasConnected = new bool(false);  // heap so lambdas share it safely

    connect(&comms->client, &QTcpSocket::connected, this, [=]()
            {
                *wasConnected = true;
                Systems.append(comms);
                m_discovery->discoveredSystems.append(comms);
                m_discovery->markConnected(info.name);
                wireDiscoveredDevice(comms);  // wire Ccontrol objects to this device
            });

    connect(&comms->client, &QTcpSocket::disconnected, this, [=]()
            {
                if (*wasConnected)
                {
                    // Unwire all Ccontrols that were using this comms
                    for (int i = 1; i < cpObjects.size(); i += 3)
                    {
                        if (cpObjects[i].toString() != "Ccontrol") continue;
                        Ccontrol *obj = cpObjects[i + 1].value<Ccontrol*>();
                        if (obj && obj->comms == comms)
                            obj->comms = nullptr;
                    }
                    m_discovery->markDisconnected(info.name);
                    Systems.removeOne(comms);
                    m_discovery->discoveredSystems.removeOne(comms);
                }
                delete wasConnected;
                unconfirmed.remove(comms);
                suppliesOff.removeOne(comms);
                comms->deleteLater();
            });

    connect(&comms->client, &QAbstractSocket::errorOccurred, this,
            [=](QAbstractSocket::SocketError err)
            {
                qDebug() << "GAACEDiscovery connection error:" << err
                         << comms->client.errorString();
                // disconnected will fire after this and handle cleanup
            });

    comms->ConnectToDevice(info.ip, info.port, info.name);
}

void ControlPanel::wireDiscoveredDevice(Comms *comms)
{
    for (int i = 1; i < cpObjects.size(); i += 3)
    {
        if (cpObjects[i].toString() != "Ccontrol") continue;

        Ccontrol *obj = cpObjects[i + 1].value<Ccontrol*>();
        if (obj && obj->MIPSnm == comms->MIPSname)
        {
            obj->comms = comms;
            qDebug() << "Wired" << obj->MIPSnm << "to discovered device" << comms->MIPSname;
        }
    }
}


/*! \brief ControlPanel::eventFilter
 * This function is called when an event occurs in the control panel.
 * It will move the widget to the correct position if it is being moved
 * and will also handle the right click event to display the help popup.
 */
bool ControlPanel::eventFilter(QObject* object, QEvent* event)
{
    if(object == scriptButton) if(moveWidget(object, scriptButton, scriptButton, event)) return true;
    if(object == MIPScommsButton) if(moveWidget(object, MIPScommsButton, MIPScommsButton, event)) return true;
    for(int i=0;i<ARBcompressorButton.count();i++) if(object == ARBcompressorButton[i]) if(moveWidget(object, ARBcompressorButton[i], ARBcompressorButton[i], event)) return true;
    for(int i=0;i<GroupBoxes.count();i++) if(object == GroupBoxes[i]) if(moveWidget(object, GroupBoxes[i], GroupBoxes[i], event)) return true;
    for(int i=0;i<Tabs.count();i++) if(object == Tabs[i]) if(moveWidget(object, Tabs[i], Tabs[i], event)) return true;
    for(int i=0;i<rfa.count();i++) if(object == rfa[i]) if(moveWidget(rfa[i]->parentWidget(), rfa[i]->parentWidget(), rfa[i]->parentWidget(), event)) return true;
    for(int i=0;i<iBox.count();i++) if(object == iBox[i]) if(moveWidget(iBox[i], iBox[i], iBox[i], event)) { if(!iBox[i]->property("moving").toBool()) iBox[i]->lower(); return true; }
    for(int i=0;i<plotData.count();i++) if(object == plotData[i]->w) if(moveWidget(object, plotData[i]->w, plotData[i]->w, event)) return true;

    if(event->type() == QEvent::KeyPress)
    {
        // This code stops the control panel from unloading when the escape key is pressed
        QKeyEvent *key = static_cast<QKeyEvent *>(event);
        if(key->key() == 16777216) return true;
    }
    if(event->type() == QEvent::MouseButtonPress)
    {
        QMouseEvent* mouseEvent = static_cast<QMouseEvent*>(event);
        if (mouseEvent->button() == Qt::RightButton)
        {
            // Check if the click happened within lblBackground's child widgets
            if (ui->lblBackground->childAt(mouseEvent->pos()) == nullptr)
            {
                // Handle right click event (e.g., call popupHelp)
                popupHelp(mouseEvent->pos());
                return true; // Consume the event (optional)
            }
        }
    }
    // Pass the event to the base class for further processing
    return QObject::eventFilter(object, event);
}

/*! \brief ControlPanel::~ControlPanel
 * This function is called when the control panel is unloaded. It will
 * send the exit script to the MIPS system and then delete all the
 * objects created by this control panel.
 */
ControlPanel::~ControlPanel()
{
    delete positionTool;        // while the widgets it moved are still there
    positionTool = nullptr;
    // Stop the scripts before anything is deleted. A script waiting on a mips. call needs
    // this thread to answer it, so keep answering until they have all stopped.
    QElapsedTimer stopTimer;
    stopTimer.start();
    while(!stopScripts() && (stopTimer.elapsed() < 2000))
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 10);
    if(ShutdownFlag) applyShutdown();
    // Press the "On exit" button to run the exit script, and let it finish while the panel
    // is still complete. Give up after 30 seconds, not counting time spent in its popups.
    Command("On exit");
    int waited = 0;
    while(scriptsRunning() && (waited < 30000))
    {
        QElapsedTimer pass;
        pass.start();
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 10);
        QThread::msleep(1);
        waited += qMin(pass.elapsed(), (qint64)1000);
    }
    // A shutdown asked for just before the panel closed, or by the exit script
    if(ShutdownFlag) applyShutdown();
    //
    if(SerialWatchDog > 0)
    {
        if(properties != nullptr) properties->Log("Disabling serial watch dog on MIPS system(s)");
        for(int i=0;i<Systems.count();i++)
        {
           Systems[i]->SendCommand("SSERWD,0\n");
        }
    }
    if(properties != nullptr) properties->Log("Control panel unloading");
    for(int i=0;i<devices.count();i++) delete devices[i];
    for(int i=0;i<Cpanels.count();i++) delete Cpanels[i]->cp;
    for(int i=0;i<ScripButtons.count();i++) delete ScripButtons[i];
    for(int i=0;i<scriptObj.count();i++) delete scriptObj[i];
    for(int i=0;i<ModChans.count();i++) delete ModChans[i];
    if(modbus != nullptr) delete(modbus);
    for(int i=0;i<plots.count();i++) delete plots[i];
    delete tcp;
    delete ui;
    if(m_discovery != nullptr)
    {
        m_discoveryTimer->deleteLater();
        m_discovery->deleteLater();
        // Only clean up what discovery created
        for (Comms *c : m_discovery->discoveredSystems)
        {
            c->DisconnectFromMIPS();
            Systems.removeOne(c);
            c->deleteLater();
        }
        m_discovery->discoveredSystems.clear();
        m_discoveryTimer->deleteLater();
        m_discovery->deleteLater();
    }
    this->deleteLater();
}

/*! \brief ControlPanel::stopScripts
 * Stops the update cycle and interrupts every script on this panel and its child
 * panels, for closing the panel. Returns true when no script is running.
 *
 * It does not wait. A script inside a mips. call waits for the GUI thread, and that
 * call may be lower on this thread's stack (QuadScan() and the popups run a nested
 * event loop), so the caller has to return to its event loop and call this again
 * until it returns true. Only then is it safe to delete the panel.
 */
bool ControlPanel::stopScripts(void)
{
    bool stopped = true;

    closing = true;
    if(QUADcapturing && !closeAbortSent)
    {
        closeAbortSent = true;
        QuadScanAbort();
    }
    foreach(Script *scrpt, scriptObj)          if(scrpt->isRunning()) { scrpt->interrupt(); stopped = false; }
    foreach(ScriptButton *button, ScripButtons) if(button->isRunning()) { button->interrupt(); stopped = false; }
    if((scriptconsole != nullptr) && scriptconsole->isRunning()) { scriptconsole->interrupt(); stopped = false; }
    foreach(Cpanel *child, Cpanels)            if(!child->cp->stopScripts()) stopped = false;
    return stopped;
}

/*! \brief ControlPanel::scriptsRunning
 * Returns true if a script button or script object on this panel is running.
 */
bool ControlPanel::scriptsRunning(void)
{
    foreach(Script *scrpt, scriptObj)           if(scrpt->isRunning())  return true;
    foreach(ScriptButton *button, ScripButtons) if(button->isRunning()) return true;
    return false;
}

/*! \brief ControlPanel::reject
 * This function is called when the control panel is closed. It will
 * check if the system is shutdown and if so, it will warn the user
 * that all voltages are disabled and all RF drive levels are set to 0.
 * The user will be asked to confirm if they want to exit.
 */
void ControlPanel::reject()
{
    QMessageBox msgBox;

    if(SystemIsShutdown)  // If its shutdown send warning
    {
        QString msg = "The system is currently shutdown, this means all voltages are disabled and ";
        msg += "all RF drive levels are set to 0. Make sure you have saved all your settings ";
        msg += "because when the control panel is restarted you will lose the shutdown recover data.\n";
        msgBox.setText(msg);
        msgBox.setInformativeText("Are you sure you want to exit?");
        msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
        msgBox.setDefaultButton(QMessageBox::Yes);
        int ret = msgBox.exec();
        if(ret == QMessageBox::No) return;
    }
    emit DialogClosed("");
}

/*! \brief ControlPanel::controlChange
 * Slot called when a control emits a change event with a script name.
 * Finds the matching scriptObj and runs it.
 */
void ControlPanel::controlChange(QString scriptName)
{
    foreach(Script *scrpt, scriptObj)
    {
        if(scrpt->scriptName == scriptName)
        {
            scrpt->scriptCall = "";
            QObject* callingObject = sender();
            Ccontrol *cc = qobject_cast<Ccontrol*>(callingObject);
            if(cc != nullptr) scrpt->scriptCall = cc->scriptCall;
            Table *tbl = qobject_cast<Table*>(callingObject);
            if(tbl != nullptr) scrpt->scriptCall = tbl->scriptCall;
            Slider *sld = qobject_cast<Slider*>(callingObject);
            if(sld != nullptr) scrpt->scriptCall = sld->scriptCall;
            scrpt->run();
        }
    }
}

/*! \brief ControlPanel::findFile
 * Locates a file by checking the given path, a possible base path, and the
 * application directory. Returns the full path or empty string if not found.
 */
QString ControlPanel::findFile(QString filename, QString possiblePath)
{
    QString fn = QFileInfo(filename).fileName();
    if(QFileInfo::exists(filename)) return filename;
    if(QFileInfo::exists(possiblePath + QDir::separator() + fn)) return possiblePath + QDir::separator() + fn;
    QString ap = applicationFolder();
    if(!ap.isEmpty() && QFileInfo::exists(ap + fn)) return ap + fn;
    return "";
}

/*! \brief ControlPanel::applicationFolder
 * Returns the folder the application is in, ending in a separator, or an empty
 * string if it can't be found.
 */
QString ControlPanel::applicationFolder(void)
{
#ifdef Q_OS_MAC
    QString ext = ".app";
#else
    QString ext = ".exe";
#endif
    int i = QApplication::applicationFilePath().indexOf(QApplication::applicationName() + ext);
    if(i == -1) return "";
    return QApplication::applicationFilePath().left(i);
}

/*! \brief ControlPanel::checkConnections
 * Starts to reconnect systems that have lost their connection. That happens in the
 * background, the other systems on the panel carry on. If AutoRestore is not enabled in
 * properties the user is asked first, and again if it has not worked after 10 seconds.
 */
void ControlPanel::checkConnections(void)
{
    QStringList names;
    bool        trying = false;
    bool        automatic = (properties != nullptr) && properties->AutoRestore;

    foreach(Comms *comms, Systems) if(!comms->isConnected())
    {
        if(!names.contains(comms->MIPSname)) names.append(comms->MIPSname);
        if(comms->isReconnecting()) trying = true;
    }
    if(names.isEmpty())
    {
        if(!reconnectBox.isNull()) reconnectBox->deleteLater();     // it came back by itself
        return;
    }
    if(!automatic && !trying)
    {
        // Not exec(), the systems that are connected keep updating behind the question
        if(!reconnectBox.isNull()) return;
        reconnectBox = new QMessageBox(this);
        reconnectBox->setAttribute(Qt::WA_DeleteOnClose);
        reconnectBox->setText("Connection(s) have been lost to " + names.join(", ") +
                              ". Would you like to try and reestablish the connection(s) or exit this control panel.");
        reconnectBox->setInformativeText("Select Yes to reestablish connection(s)?");
        reconnectBox->setStandardButtons(QMessageBox::Yes | QMessageBox::No);
        reconnectBox->setDefaultButton(QMessageBox::Yes);
        connect(reconnectBox, &QMessageBox::finished, this, [this](int answer)
        {
            if(answer == QMessageBox::Yes) reconnectSystems(false);
            else reject();
        });
        reconnectBox->open();
        return;
    }
    reconnectSystems(automatic);
}

/*! \brief ControlPanel::reconnectSystems
 * Starts to reconnect every system on the panel that has no connection.
 */
void ControlPanel::reconnectSystems(bool keepTrying)
{
    foreach(Comms *comms, Systems)
        if(!comms->isConnected() && !comms->isReconnecting()) comms->startReconnect(keepTrying);
}

/*! \brief ControlPanel::showSilentSystems
 * Shows in the status bar which systems are not connected or not answering. It comes back
 * when a shorter lived one has been cleared.
 */
void ControlPanel::showSilentSystems(void)
{
    if((statusBar == nullptr) || (parentCP != nullptr)) return;
    QStringList silent, lost, messages;
    foreach(Comms *comms, Systems)
    {
        if(!comms->isConnected()) { if(!lost.contains(comms->MIPSname)) lost.append(comms->MIPSname); }
        else if(!comms->isAnswering() && !silent.contains(comms->MIPSname)) silent.append(comms->MIPSname);
    }
    if(!lost.isEmpty())   messages.append("CONNECTION LOST: " + lost.join(", "));
    if(!silent.isEmpty()) messages.append("NOT ANSWERING: " + silent.join(", "));
    if(!unconfirmed.isEmpty()) messages.append("Shutdown NOT CONFIRMED, it is sent again when the system is back");
    QString now = messages.join(". ");
    if(!now.isEmpty() && ((now != silentSystems) || statusBar->currentMessage().isEmpty()))
        statusBar->showMessage(now + ". Values shown for it are old, trying again every 2 seconds");
    if(now.isEmpty() && !silentSystems.isEmpty() && !SystemIsShutdown) statusBar->showMessage("All MIPS systems are answering again", 5000);
    silentSystems = now;
}

/*! \brief ControlPanel::isComms
 * This function checks if all the MIPS systems are connected and answering.
 */
bool ControlPanel::isComms(void)
{
    if(Systems.count() == 0) return false;
    for(int i=0;i<Systems.count();i++)
    {
        if(!Systems[i]->isConnected() || !Systems[i]->isAnswering()) return false;
    }
    return true;
}

/*! \brief ControlPanel::popupHelp
 * This function is called when the user right clicks on the control panel.
 * It will display a popup menu with options for help, saving the control
 * panel, and other actions.
 */
void ControlPanel::popupHelp(QPoint qp)
{
    statusMessage("X= " + QString::number(qp.x()) + ",Y= " + QString::number(qp.y()));
    contextMenu2Dplot = new QMenu(tr("Help options"),this);
    contextMenu2Dplot->addAction(Comments);
    if(parentCP == nullptr) contextMenu2Dplot->addAction(ReloadCP);     // child panels reload with it
    if(cfgVersion == 1) contextMenu2Dplot->addAction(SaveCP);   // the user edits version 2 files
    if(cfgVersion == 2) contextMenu2Dplot->addAction(ShowPositions);
    contextMenu2Dplot->addAction(GeneralHelp);
    contextMenu2Dplot->addAction(MIPScommands);
    contextMenu2Dplot->addAction(ScriptHelp);
    if(!HelpFile.isEmpty()) contextMenu2Dplot->addAction(ThisHelp);
    if(LogFile == "") contextMenu2Dplot->addAction(OpenLogFile);
    if(LogFile != "") contextMenu2Dplot->addAction(CloseLogFile);
    QPoint p = this->pos();
    p.setX(p.x() + qp.x());
    p.setY(p.y() + qp.y());
    contextMenu2Dplot->exec(p);
}

/*! \brief ControlPanel::slotComments
 * This function is called when the user selects the Comments option
 * from the popup menu. It will display a dialog box where the user
 * can enter comments about the control panel.
 */
void ControlPanel::slotComments(void)
{
    comments->SetTitle("Comments");
    comments->setText(CommentText);
    comments->show();
    connect(comments, &Help::finished, this, &ControlPanel::slotCommentsFinished);

}

/*! \brief ControlPanel::slotCommentsFinished
 * Saves the comment text when the comments dialog closes.
 */
void ControlPanel::slotCommentsFinished(void)
{
    CommentText = comments->getText();
}

/*! \brief ControlPanel::slotSaveCP
 * Saves the current control panel layout to a user-selected .cfg file.
 */
void ControlPanel::slotSaveCP(void)
{
    QStringList resList;
    QFileDialog fileDialog;

    if(properties != nullptr) fileDialog.setDirectory(properties->MethodesPath);
    QString fileName = fileDialog.getSaveFileName(this, tr("Save to Config File"),"",tr("Config (*.cfg);;All files (*.*)"));
    if(fileName == "") return;
    QFile fileOut(fileName);
    if(!fileOut.open(QIODevice::WriteOnly | QIODevice::Text)) return;
    QTextStream streamOut(&fileOut);

    // Open the current control panel file and look for each
    // object in the displayed control panel
    QFile file(ControlPanelFile);
    if(file.open(QIODevice::ReadOnly|QIODevice::Text))
    {
        // We're going to streaming the file
        // to a QString
        QTextStream stream(&file);
        QString line;
        int cpp = 0;
        do
        {
            line = stream.readLine();
            resList = line.split(",");

            if(cpObjects.count() > cpp)
            {
                if(cpObjects[cpp] == stream.pos())
                {
                    cpp++;
                    if(cpObjects[cpp] == "DCBchannel")
                    {
                        cpp++;
                        DCBchannel *dcb = cpObjects[cpp++].value<DCBchannel*>();
                        if(resList.count() == 6)
                        {
                            resList[4] = QString::number(dcb->frmDCB->x());
                            resList[5] = QString::number(dcb->frmDCB->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "DCBoffset")
                    {
                        cpp++;
                        DCBoffset *dcbo = cpObjects[cpp++].value<DCBoffset*>();
                        if(resList.count() == 6)
                        {
                            resList[4] = QString::number(dcbo->frmDCBO->x());
                            resList[5] = QString::number(dcbo->frmDCBO->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "DCBenable")
                    {
                        cpp++;
                        DCBenable *dcbe = cpObjects[cpp++].value<DCBenable*>();
                        if(resList.count() == 5)
                        {
                            resList[3] = QString::number(dcbe->frmDCBena->x());
                            resList[4] = QString::number(dcbe->frmDCBena->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "RFchannel")
                    {
                        cpp++;
                        RFchannel *rfc = cpObjects[cpp++].value<RFchannel*>();
                        if(resList.count() == 6)
                        {
                            resList[4] = QString::number(rfc->gbRF->x());
                            resList[5] = QString::number(rfc->gbRF->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "RFCchannel")
                    {
                        cpp++;
                        RFCchannel *rfc = cpObjects[cpp++].value<RFCchannel*>();
                        if(resList.count() == 6)
                        {
                            resList[4] = QString::number(rfc->gbRF->x());
                            resList[5] = QString::number(rfc->gbRF->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "ESI")
                    {
                        cpp++;
                        ESI *esi = cpObjects[cpp++].value<ESI*>();
                        if(resList.count() == 6)
                        {
                            resList[4] = QString::number(esi->frmESI->x());
                            resList[5] = QString::number(esi->frmESI->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "ARBchannel")
                    {
                        cpp++;
                        ARBchannel *arbc = cpObjects[cpp++].value<ARBchannel*>();
                        if(resList.count() == 6)
                        {
                            resList[4] = QString::number(arbc->gbARB->x());
                            resList[5] = QString::number(arbc->gbARB->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "DIOchannel")
                    {
                        cpp++;
                        DIOchannel *dioc = cpObjects[cpp++].value<DIOchannel*>();
                        if(resList.count() >= 6)
                        {
                            resList[4] = QString::number(dioc->frmDIO->x());
                            resList[5] = QString::number(dioc->frmDIO->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "Device")
                    {
                        cpp++;
                        Device *dev = cpObjects[cpp++].value<Device*>();
                        if(resList.count() == 6)
                        {
                            resList[4] = QString::number(dev->frmDevice->x());
                            resList[5] = QString::number(dev->frmDevice->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "TextLabel")
                    {
                        cpp++;
                        TextLabel *txt = cpObjects[cpp++].value<TextLabel*>();
                        if(resList.count() == 5)
                        {
                            resList[3] = QString::number(txt->label->x());
                            resList[4] = QString::number(txt->label->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "ADCchannel")
                    {
                        cpp++;
                        ADCchannel *adc = cpObjects[cpp++].value<ADCchannel*>();
                        if(resList.count() >= 6)
                        {
                            resList[4] = QString::number(adc->frmADC->x());
                            resList[5] = QString::number(adc->frmADC->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "DACchannel")
                    {
                        cpp++;
                        DACchannel *dac = cpObjects[cpp++].value<DACchannel*>();
                        if(resList.count() >= 6)
                        {
                            resList[4] = QString::number(dac->frmDAC->x());
                            resList[5] = QString::number(dac->frmDAC->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "Cpanel")
                    {
                        cpp++;
                        Cpanel *cpl = cpObjects[cpp++].value<Cpanel*>();
                        if(resList.count() == 5)
                        {
                            resList[3] = QString::number(cpl->pbButton->x());
                            resList[4] = QString::number(cpl->pbButton->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "Ccontrol")
                    {
                        cpp++;
                        Ccontrol *cctrl = cpObjects[cpp++].value<Ccontrol*>();
                        if(resList.count() >= 10)
                        {
                            if(cctrl->Ctype == "Button")
                            {
                                resList[8] = QString::number(cctrl->pbButton->x());
                                resList[9] = QString::number(cctrl->pbButton->y());
                            }
                            else
                            {
                                resList[8] = QString::number(cctrl->frmCc->x());
                                resList[9] = QString::number(cctrl->frmCc->y());
                            }
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "RFamp")
                    {
                        cpp++;
                        QWidget *rfa = cpObjects[cpp++].value<QWidget*>();
                        if(resList.count() == 6)
                        {
                            resList[4] = QString::number(rfa->x());
                            resList[5] = QString::number(rfa->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "ModChannel")
                    {
                        cpp++;
                        ModChannel *modch = cpObjects[cpp++].value<ModChannel*>();
                        if(resList.count() == 10)
                        {
                            resList[8] = QString::number(modch->frmModChannel->x());
                            resList[9] = QString::number(modch->frmModChannel->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "ScriptButton")
                    {
                        cpp++;
                        ScriptButton *scrpt = cpObjects[cpp++].value<ScriptButton*>();
                        if(resList.count() == 5)
                        {
                            resList[3] = QString::number(scrpt->pbButton->x());
                            resList[4] = QString::number(scrpt->pbButton->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "CPbutton")
                    {
                        cpp++;
                        CPbutton *cpb = cpObjects[cpp++].value<CPbutton*>();
                        if(resList.count() == 5)
                        {
                            resList[3] = QString::number(cpb->pbCPselect->x());
                            resList[4] = QString::number(cpb->pbCPselect->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "StatusLight")
                    {
                        cpp++;
                        StatusLight *sl = cpObjects[cpp++].value<StatusLight*>();
                        if(resList.count() == 4)
                        {
                            resList[2] = QString::number(sl->label->x());
                            resList[3] = QString::number(sl->label->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "TextMessage")
                    {
                        cpp++;
                        TextMessage *tm = cpObjects[cpp++].value<TextMessage*>();
                        if(resList.count() == 4)
                        {
                            resList[2] = QString::number(tm->label->x());
                            resList[3] = QString::number(tm->label->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "Tab")
                    {
                        cpp++;
                        QTabWidget *tab = cpObjects[cpp++].value<QTabWidget*>();
                        if(resList.count() >= 7)
                        {
                            resList[4] = QString::number(tab->x());
                            resList[5] = QString::number(tab->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "GroupBox")
                    {
                        cpp++;
                        QGroupBox *gb = cpObjects[cpp++].value<QGroupBox*>();
                        if(resList.count() == 6)
                        {
                            resList[4] = QString::number(gb->x());
                            resList[5] = QString::number(gb->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "Timing")
                    {
                        cpp++;
                        TimingControl *tc = cpObjects[cpp++].value<TimingControl*>();
                        if(resList.count() == 5)
                        {
                            resList[3] = QString::number(tc->gbTC->x());
                            resList[4] = QString::number(tc->gbTC->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "SaveLoad")
                    {
                        cpp++;
                        SaveLoad *sl = cpObjects[cpp++].value<SaveLoad*>();
                        if(resList.count() == 5)
                        {
                            resList[3] = QString::number(sl->pbSave->x());
                            resList[4] = QString::number(sl->pbSave->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "Compressor")
                    {
                        cpp++;
                        Compressor *cmp = cpObjects[cpp++].value<Compressor*>();
                        if(resList.count() == 6)
                        {
                            resList[4] = QString::number(cmp->x());
                            resList[5] = QString::number(cmp->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "MIPScomms")
                    {
                        cpp++;
                        QPushButton *mipsc = cpObjects[cpp++].value<QPushButton*>();
                        if(resList.count() == 3)
                        {
                            resList[1] = QString::number(mipsc->x());
                            resList[2] = QString::number(mipsc->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "DCBgroups")
                    {
                        cpp++;
                        DCBiasGroups *dcbg = cpObjects[cpp++].value<DCBiasGroups*>();
                        if(resList.count() == 3)
                        {
                            resList[1] = QString::number(dcbg->gbDCBgroups->x());
                            resList[2] = QString::number(dcbg->gbDCBgroups->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "Shutdown")
                    {
                        cpp++;
                        Shutdown *sd = cpObjects[cpp++].value<Shutdown*>();
                        if(resList.count() == 4)
                        {
                            resList[2] = QString::number(sd->pbShutdown->x());
                            resList[3] = QString::number(sd->pbShutdown->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "ImageBox")
                    {
                        cpp++;
                        QLabel *lbl = cpObjects[cpp++].value<QLabel*>();
                        if(resList.count() == 6)
                        {
                            resList[4] = QString::number(lbl->x());
                            resList[5] = QString::number(lbl->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else if(cpObjects[cpp] == "PlotData")
                    {
                        cpp++;
                        QWidget *w = cpObjects[cpp++].value<QWidget*>();
                        if(resList.count() == 9)
                        {
                            resList[7] = QString::number(w->x());
                            resList[8] = QString::number(w->y());
                        }
                        streamOut << resList.join(",") + "\n";
                    }
                    else
                    {
                        cpp += 2;
                        streamOut << resList.join(",") + "\n";
                    }
                }
                else streamOut << resList.join(",") + "\n";
            }
            else streamOut << resList.join(",") + "\n";
        } while(!line.isNull());
        file.close();
        fileOut.close();
    }
}

/*! \brief ControlPanel::runningScripts
 * Names of the scripts running on this panel and its child panels. Scripts that
 * run on every update are left out, they come and go by themselves.
 */
QStringList ControlPanel::runningScripts(void)
{
    QStringList names;

    foreach(Script *scrpt, scriptObj)           if(scrpt->isRunning()) names.append(scrpt->scriptName);
    foreach(ScriptButton *button, ScripButtons) if(button->isRunning() && !button->CallOnUpdate) names.append(button->Title);
    if((scriptconsole != nullptr) && scriptconsole->isRunning()) names.append("the scripting console");
    foreach(Cpanel *child, Cpanels)             names += child->cp->runningScripts();
    return names;
}

/*! \brief ControlPanel::slotReloadCP
 * Closes this control panel and opens its cfg file again, to show changes made to the
 * file. A version 2 file is checked first, if it has errors they are listed and this
 * panel stays open. The MIPS connections are not touched.
 */
void ControlPanel::slotReloadCP(void)
{
    QMessageBox msgBox;
    QStringList notes;
    QString     name = QFileInfo(ControlPanelFile).fileName();
    bool        acquiring = isAcquiring();

    if(closing) return;
    msgBox.setWindowTitle("Reload panel");
    foreach(Cpanel *child, Cpanels) if(child->cp->isAcquiring()) acquiring = true;
    if(acquiring || !QFileInfo::exists(ControlPanelFile))
    {
        msgBox.setText(acquiring ? "The panel can't be reloaded while data is being acquired." : "The panel can't be reloaded, " + ControlPanelFile + " was not found.");
        msgBox.exec();
        return;
    }
    CfgMessages::closeAll();
    QByteArray expanded;
    if((CfgExpander::fileVersion(ControlPanelFile) != 1) && !expandConfig(ControlPanelFile, &expanded, true)) return;

    // Ask only if something would be lost
    QStringList scripts = runningScripts();
    if(!scripts.isEmpty()) notes.append("Running now, and will be stopped: " + scripts.join(", ") + ".");
    if(SystemIsShutdown)   notes.append("The system is shut down. The voltages and RF levels it would go back to will be lost, save your settings first.");
    if(!LogFile.isEmpty()) notes.append("The data log will be closed.");
    if(!notes.isEmpty())
    {
        msgBox.setText("Reload " + name + "?");
        msgBox.setInformativeText(notes.join("\n\n"));
        msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
        msgBox.setDefaultButton(QMessageBox::Yes);
        if(msgBox.exec() != QMessageBox::Yes) return;
        if(closing) return;     // closed while the question was open
    }
    if(properties != nullptr) properties->Log("Control panel reload: " + ControlPanelFile);
    if(statusBar != nullptr) statusBar->showMessage("Reloading " + name);
    // The same way a CPbutton closes this panel and opens another
    reloading = true;
    emit DialogClosed(ControlPanelFile);
}

/*! \brief ControlPanel::slotShowPositions
 * Turns Show positions on or off, see PositionTool.
 */
void ControlPanel::slotShowPositions(bool on)
{
    if(on == (positionTool != nullptr)) return;
    if(!on)
    {
        delete positionTool;
        positionTool = nullptr;
        ControlPanel::setWindowTitle(panelTitle);
        if(statusBar != nullptr) statusBar->showMessage("Show positions is off");
        return;
    }
    panelTitle = windowTitle();
    ControlPanel::setWindowTitle("Show positions: drag to try a place, click to copy x,y, Esc to end");
    positionTool = new PositionTool(this, panelItems);
    connect(positionTool, &PositionTool::finished, this, [this]() { ShowPositions->setChecked(false); });
    connect(positionTool, &PositionTool::menuRequested, this, &ControlPanel::popupHelp);
    connect(positionTool, &PositionTool::copied, this, [this](QString text)
            { if(statusBar != nullptr) statusBar->showMessage("Copied " + text); });
}

/*! \brief ControlPanel::slotGeneralHelp
 * Displays the general MIPS help text.
 */
void ControlPanel::slotGeneralHelp(void)
{
    help->SetTitle("MIPS Help");
    help->LoadHelpText(":/MIPShelp.txt");
    help->show();
}

/*! \brief ControlPanel::slotMIPScommands
 * Displays the MIPS commands reference.
 */
void ControlPanel::slotMIPScommands(void)
{
    help->SetTitle("MIPS Commands");
    help->LoadHelpText(":/MIPScommands.txt");
    help->show();
}

/*! \brief ControlPanel::slotScriptHelp
 * Displays the script help text.
 */
void ControlPanel::slotScriptHelp(void)
{
    help->SetTitle("Script help");
    help->LoadHelpText(":/scripthelp.txt");
    help->show();
}

/*! \brief ControlPanel::slotThisControlPanelHelp
 * Displays the help file specific to this control panel.
 */
void ControlPanel::slotThisControlPanelHelp(void)
{
    if(!QFileInfo::exists(HelpFile) && (statusBar != nullptr))
        statusBar->showMessage("Help file not found: " + HelpFile, 5000);
    help->SetTitle("This Control panel help");
    help->LoadHelpText(HelpFile);
    help->show();
}

/*! \brief ControlPanel::slotLogStatusBarMessage
 * Logs non-empty status bar messages to the properties log.
 */
void ControlPanel::slotLogStatusBarMessage(QString statusMess)
{
    if(statusMess == "") return;
    if(statusMess.isEmpty()) return;
    if(properties != nullptr) properties->Log("CP StatusBar: " + statusMess);
}

/*! \brief ControlPanel::slotOpenLogFile
 * Prompts for a log file name and sample period, then opens data logging.
 */
void ControlPanel::slotOpenLogFile(void)
{
    QFileDialog fileDialog;
    QMessageBox msgBox;
    bool ok;

    QString msg = "This option will open a data log file allowing you to define the ";
    msg += "minimum time between samples. The data file in CSV with a header holding ";
    msg += "the value names. Most control parameter values are saved.\n";
    msgBox.setText(msg);
    msgBox.setInformativeText("Are you sure you want to continue?");
    msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    msgBox.setDefaultButton(QMessageBox::Yes);
    int ret = msgBox.exec();
    if(ret == QMessageBox::No) return;
    // Ask for file name
    QString dataFile = fileDialog.getSaveFileName(this, tr("Save data to log File"),"",tr("Log (*.log);;All files (*.*)"));
    if(dataFile == "") return;
    // Ask for time between samples
    QString res = QInputDialog::getText(this, "Log file sample period", "Enter the minimum time in seconds between samples.", QLineEdit::Normal,"10", &ok);
    // Initalize the logging parameters
    LogStartTime = 0;
    LogPeriod = res.toInt();
    if(LogPeriod <= 0) LogPeriod = 1;
    LogFile = dataFile;
    statusBar->showMessage("Data log file opened: " + dataFile);
    ControlPanel::setWindowTitle("Custom control panel, right click for options, data log file open: " + dataFile);
}

/*! \brief ControlPanel::slotCloseLogFile
 * Closes the currently open data log file.
 */
void ControlPanel::slotCloseLogFile(void)
{
    LogFile.clear();
    statusBar->showMessage("Data log file closed!");
    ControlPanel::setWindowTitle("Custom control panel, right click for options");
}

/*! \brief ControlPanel::LogDataFile
 * Appends a CSV data record to the open log file at the configured sample interval.
 */
void ControlPanel::LogDataFile(void)
{
   QStringList vals;
   QString     header;
   QString     record;
   int         i;
   QDateTime   qt;
   static uint NextSampleTime;

   if(LogFile.isEmpty()) return;
   header.clear();
   record.clear();
   if(LogStartTime == 0)
   {
       LogStartTime = qt.currentDateTime().toMSecsSinceEpoch();
       NextSampleTime = qt.currentDateTime().toSecsSinceEpoch();
       // Write the file header
       header = QDateTime().currentDateTime().toString() + "\n";
       // Build the CSV header record
       header += "Seconds";
       for(i=0;i<DCBchans.count();i++)
       {
           vals = DCBchans[i]->Report().split(",");
           header += "," + vals[0] + ".SP," + vals[0] + ".RP";
       }
       for(i=0;i<RFchans.count();i++)
       {
           vals = RFchans[i]->Report().split(",");
           header += "," + vals[0] + ".DRV," + vals[0] + ".FREQ," + vals[0] + ".RF+," + vals[0] + ".RF-," + vals[0] + ".PWR";
       }
       for(i=0;i<RFCchans.count();i++)
       {
           vals = RFCchans[i]->Report().split(",");
           header += "," + vals[0] + ".DRV," + vals[0] + ".STP," + vals[0] + ".FREQ," + vals[0] + ".RF+," + vals[0] + ".RF-," + vals[0] + ".PWR";
       }
       header += "\n";
   }
   if(qt.currentDateTime().toMSecsSinceEpoch() >= NextSampleTime)
   {
       while(NextSampleTime <= qt.currentDateTime().toSecsSinceEpoch()) NextSampleTime += LogPeriod;
       record = QString::number(qt.currentDateTime().toMSecsSinceEpoch() - LogStartTime);
       // Build the data string to write to the log file
       for(i=0;i<DCBchans.count();i++)
       {
           vals = DCBchans[i]->Report().split(",");
           record += "," + vals[1] + "," + vals[2];
       }
       for(i=0;i<RFchans.count();i++)
       {
           vals = RFchans[i]->Report().split(",");
           record += "," + vals[1] + "," + vals[2] + "," + vals[3] + "," + vals[4] + "," + vals[5];
       }
       for(i=0;i<RFCchans.count();i++)
       {
           vals = RFCchans[i]->Report().split(",");
           record += "," + vals[1] + "," + vals[2] + "," + vals[3] + "," + vals[4] + "," + vals[5] + "," + vals[6];
       }
       record += "\n";
   }
   if(!header.isEmpty() || !record.isEmpty())
   {
       // Open file for append and save log results
       QFile file(LogFile);
       if(file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
       {
           QTextStream stream(&file);
           if(!header.isEmpty()) stream << header;
           if(!record.isEmpty()) stream << record;
           file.close();
       }
   }
}

/*! \brief ControlPanel::InitMIPSsystems
 * Sends initialization commands from a file to the named MIPS systems.
 */
void ControlPanel::InitMIPSsystems(QString initFilename)
{
    // Open the file and send commands to MIPS systems.
    QFile file(initFilename);
    if(file.open(QIODevice::ReadOnly|QIODevice::Text))
    {
        QTextStream stream(&file);
        QString line;
        do
        {
            line = stream.readLine();
            if(line.trimmed().startsWith("#")) continue;
            QStringList resList = line.split(",");
            Comms *cp =  FindCommPort(resList[0],Systems);
            if(cp!=nullptr) cp->SendString(line.mid(line.indexOf(resList[0]) + resList[0].length() + 1) + "\n");
        } while(!line.isNull());
        file.close();
    }
}

/*! \brief ControlPanel::FindCommPort
 * Returns the Comms pointer for the named MIPS system, or nullptr if not found.
 */
Comms* ControlPanel::FindCommPort(QString name, QList<Comms*> Systems)
{
   for(int i = 0; i < Systems.length(); i++) if(Systems.at(i)->MIPSname == name) return(Systems.at(i));
   return nullptr;
}

/*! \brief ControlPanel::Update
 * Called by the MIPS class each update cycle; delegates to UpdateStateMachine.
 */
void ControlPanel::Update(void)
{
    if(updateState == 0) UpdateStateMachine();
}

/*! \brief UpdateStateMachine is the main state machine for the control panel.
 *
 * This function is called by the MIPS class to update the control panel.
 * It will read all the controls from the attached MIPS system and update the
 * control panel with the values. It also handles the MIPScomms dialog and
 * other control panel functions.
 */
void ControlPanel::UpdateStateMachine(void)
{
    int i,j,k;

    if(closing) return;     // the panel is about to be deleted
    if(topPanel()->powerPending())
    {
        // Wait for the shutdown or enable. A cycle that has started carries on after it.
        if(updateState != 0) updateTimer->start();
        return;
    }
    // Make sure the UpdateSemaphore is avaliable, if not exit

    switch (updateState)
    {
    case 0:
        if(++updateCount > skipCount) updateCount = 1;
        if(firstCall)
        {
            foreach(Script *scrpt, scriptObj)
            {
                if(scrpt->scriptName == "StartUp") scrpt->run();
            }
            firstCall = false;
        }
        // If the watch dog is enabled send a \n to MIPS to keep them
        // alive.
        if(SerialWatchDog > 0)
        {
            for(i=0;i<Systems.count();i++)
            {
                Systems[i]->SendString("\n");
            }
        }
        if(tcp != nullptr) if(tcp->bytesAvailable() > 0) tcp->readData();
        if(scriptconsole!=nullptr) scriptconsole->UpdateStatus();
        if(UpdateStop) return;
        // loop so it can be called from the MIPScomms dialog
        for(i=0;i<TC.count();i++) if(TC[i]->Downloading) return;
        // This flag is set in a pushbutton event, this code
        // will start the MIPScomms dialog if its not already running.
        if(StartMIPScomms)
        {
            mc = new MIPScomms(0,Systems);
            mc->show();
            UpdateStop = true;
            MIPScommsOpen = true;
            connect(mc, &MIPScomms::DialogClosed, this, &ControlPanel::CloseMIPScomms);
            StartMIPScomms = false;
            UpdateStop = true;
            return;
        }
        if(UpdateHoldOff > 0)
        {
            UpdateHoldOff--;
            return;
        }
        // Look for any broken connections and warn the user.
        // Also allow user to try and reconnect.
        isUpdating = true;
        showSilentSystems();
        if(parentCP == nullptr) checkConnections();
        break;
    case 1:
        for(i=0;i<ScripButtons.count();i++) ScripButtons[i]->Update();
        // For each MIPS system present if there are RF channels for the selected
        // MIPS system then read all values using the read all commands to speed up the process.
        for(i=0;i<Systems.count();i++)
        {
            for(j=0;j<RFchans.count();j++) if(RFchans[j]->comms == Systems[i])
                {
                    // Read all the RF parameters
                    QString RFallRes = Systems[i]->SendMess("GRFALL\n");
                    QStringList RFallResList = RFallRes.split(",");
                    if(RFallResList.count() < 1)
                    {
                        // Here with group read error so process one at a time
                        for(k=0;k<RFchans.count();k++) if(RFchans[k]->comms == Systems[i]) RFchans[k]->Update();
                    }
                    else
                    {
                        // build strings and update all channels that use this comm port
                        for(k=0;k<RFchans.count();k++) if(RFchans[k]->comms == Systems[i])
                            {
                                if(RFallResList.count() < (RFchans[k]->Channel * 4)) RFchans[k]->Update();
                                else RFchans[k]->Update(RFallResList[(RFchans[k]->Channel - 1) * 4 + 0] + "," + \
                                                       RFallResList[(RFchans[k]->Channel - 1) * 4 + 1] + "," + \
                                                       RFallResList[(RFchans[k]->Channel - 1) * 4 + 2] + "," + \
                                                       RFallResList[(RFchans[k]->Channel - 1) * 4 + 3]);
                            }
                    }
                    break;
                }
        }
        break;
    case 2:
        for(i=0;i<Systems.count();i++)
        {
            for(j=0;j<RFCchans.count();j++) if(RFCchans[j]->comms == Systems[i])
                {
                    // Read all the RF parameters
                    QString RFallRes = Systems[i]->SendMess("GRFALL\n");
                    QStringList RFallResList = RFallRes.split(",");
                    if(RFallResList.count() < 1)
                    {
                        // Here with group read error so process one at a time
                        for(k=0;k<RFCchans.count();k++) if(RFCchans[k]->comms == Systems[i]) RFCchans[k]->Update();
                    }
                    else
                    {
                        // build strings and update all channels that use this comm port
                        for(k=0;k<RFCchans.count();k++) if(RFCchans[k]->comms == Systems[i])
                            {
                                if(RFallResList.count() < (RFCchans[k]->Channel * 4)) RFCchans[k]->Update();
                                else RFCchans[k]->Update(RFallResList[(RFCchans[k]->Channel - 1) * 4 + 0] + "," + \
                                                        RFallResList[(RFCchans[k]->Channel - 1) * 4 + 1] + "," + \
                                                        RFallResList[(RFCchans[k]->Channel - 1) * 4 + 2] + "," + \
                                                        RFallResList[(RFCchans[k]->Channel - 1) * 4 + 3]);
                            }
                    }
                    break;
                }
        }
        break;
    case 3:
        for(i=0;i<ADCchans.count();i++)    ADCchans[i]->Update();
        for(i=0;i<DACchans.count();i++)    DACchans[i]->Update();
        // For each MIPS system present if there are DCBchannels for the selected
        // MIPS system then read all setpoints and values using the read all
        // commands to speed up the process.
        // Updated March 30, 2025
        // The readbacks are read on every update cycle, the setpoints are read based on the
        // SKIPCOUNT, this is done to reduce traffic.
        for(i=0;i<Systems.count();i++)
        {
            for(j=0;j<DCBchans.count();j++) if(DCBchans[j]->comms == Systems[i])
                {
                    // Read all the setpoints and readbacks and parse the strings
                    QString VspRes;
                    QStringList VspResList;
                    if(updateCount == 1) VspRes = Systems[i]->SendMess("GDCBALL\n");
                    if(VspRes.isEmpty()) VspResList.clear();
                    else VspResList = VspRes.split(",");
                    if(VspResList.count() <= 1) VspResList.clear();
                    QString VrbRes = Systems[i]->SendMess("GDCBALLV\n");
                    QStringList VrbResList = VrbRes.split(",");
                    if(VrbResList.count() <= 1) VrbResList.clear();
                    if((VspResList.count() == 0) && (VrbResList.count() == 0))
                    {
                        // Here with group read error so process one at a time.
                        // This support old MIPS firmware that did not have the DCB group commands
                        for(k=0;k<DCBchans.count();k++) if(DCBchans[k]->comms == Systems[i]) DCBchans[k]->Update();
                    }
                    else if (VspResList.count() == 0)
                    {
                        // build strings and update the readbacks for all channels that use this comm port
                        for (k = 0; k < DCBchans.count(); k++)
                        {
                            if (DCBchans[k]->comms == Systems[i])
                            {
                                if (VrbResList.count() < DCBchans[k]->Channel)
                                    DCBchans[k]->Update();
                                else
                                    DCBchans[k]->Update("," + VrbResList[DCBchans[k]->Channel - 1]);
                            }
                        }
                    }
                    else
                    {
                        // build strings and update all channels that use this comm port
                        for (k = 0; k < DCBchans.count(); k++)
                        {
                            if (DCBchans[k]->comms == Systems[i])
                            {
                                if (VspResList.count() < DCBchans[k]->Channel || VrbResList.count() < DCBchans[k]->Channel)
                                    DCBchans[k]->Update();
                                else
                                    DCBchans[k]->Update(VspResList[DCBchans[k]->Channel - 1] + "," + VrbResList[DCBchans[k]->Channel - 1]);
                            }
                        }
                    }
                    break;
                }
        }
        break;
    case 4:
        for(i=0;i<DCBoffsets.count();i++)       DCBoffsets[i]->Update();
        for(i=0;i<DCBenables.count();i++)       DCBenables[i]->Update();
        for(i=0;i<DIOchannels.count();i++)      DIOchannels[i]->Update();
        break;
    case 5:
        for(i=0;i<ESIchans.count();i++)         ESIchans[i]->Update();
        for(i=0;i<ARBchans.count();i++)         ARBchans[i]->Update();
        break;
    case 6:
        if(Ccontrols.count() > updateIndex) while(true)
        {
            Ccontrols[updateIndex++]->Update();
            if(updateIndex >= Ccontrols.count()) break;
            if(updateIndex > 0 && updateIndex % 10 == 0)
            {
                updateTimer->start();
                return;
            }
        }
        break;
    case 7:
        for(i=0;i<Cpanels.count();i++)          Cpanels[i]->Update();
        break;
    case 8:
        for(i=0;i<rfa.count();i++)              rfa[i]->Update();
        for(i=0;i<devices.count();i++)          devices[i]->Update();
        for(i=0;i<TC.count();i++)               for(j=0;j<TC[i]->TG->EC.count();j++) TC[i]->TG->EC[j]->Update();
        for(i=0;i<comp.count();i++)             comp[i]->Update();
        for(i=0;i<ModChans.count();i++)         ModChans[i]->Update();
        isUpdating = false;
        LogDataFile();
        updateState = 0;
        return;
    default:
        updateState = 0;
        return;
    }
    // Advance to next state and restart this function after a delay
    updateState++;
    updateIndex=0;
    updateTimer->start();
}

/*! \brief Save is the main save method for the control panel.
 *
 * This function saves the control panel settings to a file.
 * The file format is a text file with a header and the control
 * panel settings.
 */
QString ControlPanel::Save(QString Filename)
{
    ControlPanel *cp;

    #ifdef Q_OS_MAC
    if(Filename.startsWith("~")) Filename = QDir::homePath() + "/" + Filename.mid(2);
    #endif
    if(Filename == "") return "No file defined!";
    UpdateHoldOff = 1000;
    if(properties != nullptr) properties->Log("Save method file: " + Filename);
    QFile file(Filename);
    if(file.open(QIODevice::WriteOnly | QIODevice::Text))
    {
        // We're going to streaming text to the file
        QTextStream stream(&file);
        QDateTime dateTime = QDateTime::currentDateTime();
        stream << "# Control panel settings, " + dateTime.toString() + "\n";
        stream << "# " + Version + "\n";
        stream << "# Control panel file, " + ControlPanelFile + "\n";
        stream << MIPSnames;
        // Add uptime if MIPS systems are connected
        for(int i=0;i<Systems.count();i++)
        {
           QString res = Systems[i]->SendMess("UPTIME\n");
           if(res!="" && !res.contains("?")) stream << "# " + Systems[i]->MIPSname + ": " + res + "\n";
        }
        if(!CommentText.isEmpty())
        {
            stream << "CommentText\n";
            stream << CommentText;
            stream << "\n";
            stream << "EndCommentText\n";
            CommentText.clear();
        }
        for(int cpnum = -1; cpnum < Cpanels.count(); cpnum++)
        {
            if(cpnum == -1) cp=this;
            else
            {
                cp = Cpanels[cpnum]->cp;
                stream << "Control panel," + Cpanels[cpnum]->Title + "\n";
            }
            if(cp->DCBoffsets.count() > 0)
            {
                stream << "DCB offsets," + QString::number(cp->DCBoffsets.count()) + "\n";
                for(int i=0; i<cp->DCBoffsets.count(); i++) if(cp->DCBoffsets[i] != nullptr) stream << cp->DCBoffsets[i]->Report() + "\n";
            }
            if(cp->DCBgroups != nullptr)
            {
                stream << "DC bias groups\n";
                stream << cp->DCBgroups->Report() + "\n";
            }
            if(cp->RFchans.count() > 0)
            {
                stream << "RF channels," + QString::number(cp->RFchans.count()) + "\n";
                for(int i=0;i<cp->RFchans.count();i++) stream << cp->RFchans[i]->Report() + "\n";
            }
            if(cp->RFCchans.count() > 0)
            {
                stream << "RFC channels," + QString::number(cp->RFCchans.count()) + "\n";
                for(int i=0;i<cp->RFCchans.count();i++) stream << cp->RFCchans[i]->Report() + "\n";
            }
            if(cp->DCBchans.count() > 0)
            {
                stream << "DCB channels," + QString::number(cp->DCBchans.count()) + "\n";
                for(int i=0; i<cp->DCBchans.count(); i++) stream << cp->DCBchans[i]->Report() + "\n";
            }
            if(cp->DACchans.count() > 0)
            {
                stream << "DAC channels," + QString::number(cp->DACchans.count()) + "\n";
                for(int i=0; i<cp->DACchans.count(); i++) stream << cp->DACchans[i]->Report() + "\n";
            }
            if(cp->DCBenables.count() > 0)
            {
                stream << "DCB enables," + QString::number(cp->DCBenables.count()) + "\n";
                for(int i=0; i<cp->DCBenables.count(); i++) stream << cp->DCBenables[i]->Report() + "\n";
            }
            if(cp->DIOchannels.count() > 0)
            {
                stream << "DIO channels," + QString::number(cp->DIOchannels.count()) + "\n";
                for(int i=0; i<cp->DIOchannels.count(); i++) stream << cp->DIOchannels[i]->Report() + "\n";
            }
            if(cp->ESIchans.count() > 0)
            {
                stream << "ESI channels," + QString::number(cp->ESIchans.count()) + "\n";
                for(int i=0; i<cp->ESIchans.count(); i++) stream << cp->ESIchans[i]->Report() + "\n";
            }
            if(cp->ARBchans.count() > 0)
            {
                stream << "ARB channels," + QString::number(cp->ARBchans.count()) + "\n";
                for(int i=0; i<cp->ARBchans.count(); i++) stream << cp->ARBchans[i]->Report() + "\n";
            }
            if(cp->Ccontrols.count() > 0)
            {
                stream << "Custom control channels," + QString::number(cp->Ccontrols.count()) + "\n";
                for(int i=0; i<cp->Ccontrols.count(); i++) stream << cp->Ccontrols[i]->Report() + "\n";
            }
            if(cp->comp.count() > 0)
            {
                stream << "Compression parameters\n";
                for(int i=0; i<cp->comp.count(); i++) stream << cp->comp[i]->Report() + "\n";
                stream << "CompressionEnd\n";
            }
            if(cp->rfa.count() > 0)
            {
                stream << "RFamp channels," + QString::number(cp->rfa.count()) + "\n";
                for(int i=0; i<cp->rfa.count(); i++) if(cp->rfa[i] != nullptr) stream << cp->rfa[i]->Report() + "\n";
                stream << "RFampEnd\n";
            }
            if(cp->devices.count() > 0)
            {
                stream << "External devices," + QString::number(cp->devices.count()) + "\n";
                for(int i=0; i<cp->devices.count(); i++) if(cp->devices[i] != nullptr) stream << cp->devices[i]->Report() + "\n";
                stream << "ExternalDevicesEnd\n";
            }
            if(cp->ModChans.count() > 0)
            {
                stream << "ModBus channels," + QString::number(cp->ModChans.count()) + "\n";
                for(int i=0; i<cp->ModChans.count(); i++) if(cp->ModChans[i] != nullptr) stream << cp->ModChans[i]->Report() + "\n";
                stream << "ModBusChannelsEnd\n";
            }
            if(cp->plotData.count() > 0)
            {
                stream << "Plot parameters\n";
                for(int i=0; i<cp->plotData.count(); i++) stream << cp->plotData[i]->Report() + "\n";
                stream << "PlotParametersEnd\n";
            }
            if(cp->TC.count() > 0)
            {
                stream << "Timing control parameters\n";
                for(int i=0; i<cp->TC.count(); i++)
                {
                    stream << cp->TC[i]->TG->Report() + "\n";
                    for(int j=0; j<cp->TC[i]->TG->EC.count();j++) stream << cp->TC[i]->TG->EC[j]->Report() + "\n";
                }
                stream << "TCparametersEnd\n";
            }
            if(cp->Tables.count() > 0)
            {
                stream << "Tables parameters\n";
                for(int i=0; i<cp->Tables.count(); i++) stream << cp->Tables[i]->Report() + "\n";
                stream << "TablesEnd\n";
            }
            if(cp->Sliders.count() > 0)
            {
                stream << "Slider parameters\n";
                for(int i=0; i<cp->Sliders.count(); i++) stream << cp->Sliders[i]->Report() + "\n";
                stream << "SlidersEnd\n";
            }
        }
        file.close();
        UpdateHoldOff = 1;
        return "Settings saved to " + Filename;
    }
    UpdateHoldOff = 1;
    return "Can't save file!";
}

/*! \brief Load is the main load method for the control panel.
 *
 * This function loads the control panel settings from a file.
 * The file format is a text file with a header and the control
 * panel settings.
 */
QString ControlPanel::Load(QString Filename)
{
    QStringList resList;
    ControlPanel *cp;

    cp = this;
    // Test is Filename ends in .settings, if not add .settings
    if(!Filename.endsWith(".SETTINGS",Qt::CaseInsensitive)) Filename += ".settings";
    if(properties != nullptr) QDir().setCurrent(properties->MethodesPath);
    #ifdef Q_OS_MAC
    if(Filename.startsWith("~")) Filename = QDir::homePath() + "/" + Filename.mid(2);
    #endif
    if(Filename == "") return "No file defined!";
    UpdateHoldOff = 1000;
    QFile file(Filename);
    if(properties != nullptr) properties->Log("Load method file: " + Filename);
    if(file.open(QIODevice::ReadOnly|QIODevice::Text))
    {
        CommentText.clear();
        // We're going to streaming the file
        // to a QString
        QTextStream stream(&file);
        QString line;
        do
        {
            line = stream.readLine();
            resList = line.split(",");
            if(line=="CommentText")
            {
                while(true)
                {
                    line = stream.readLine();
                    if(line=="EndCommentText") break;
                    if(line.isNull()) break;
                    CommentText += line + "\n";
                }
                continue;
            }
            if(resList.count() >= 2)
            {
                if(resList[0] == "Control panel")
                {
                    // See if we can find this control panel name and then point to it,
                    // quit is we can't find it...
                    cp = nullptr;
                    for(int j=0;j<Cpanels.count();j++)
                    {
                        if(Cpanels[j]->Title == resList[1]) cp = Cpanels[j]->cp;
                    }
                    if(cp == nullptr) break;
                }
                if(resList[0] == "RF channels") for(int i=0;i<resList[1].toInt();i++)
                {
                     line = stream.readLine();
                     if(line.isNull()) break;
                     for(int j=0;j<cp->RFchans.count();j++) if(cp->RFchans[j]->SetValues(line)) break;
                }
                if(resList[0] == "RFC channels") for(int i=0;i<resList[1].toInt();i++)
                {
                     line = stream.readLine();
                     if(line.isNull()) break;
                     for(int j=0;j<cp->RFCchans.count();j++) if(cp->RFCchans[j]->SetValues(line)) break;
                }
                if(resList[0] == "DCB channels") for(int i=0;i<resList[1].toInt();i++)
                {
                     line = stream.readLine();
                     if(line.isNull()) break;
                     for(int j=0;j<cp->DCBchans.count();j++) if(cp->DCBchans[j]->SetValues(line)) break;
                }
                if(resList[0] == "DAC channels") for(int i=0;i<resList[1].toInt();i++)
                {
                     line = stream.readLine();
                     if(line.isNull()) break;
                     for(int j=0;j<cp->DACchans.count();j++) if(cp->DACchans[j]->SetValues(line)) break;
                }
                if(resList[0] == "DCB offsets") for(int i=0;i<resList[1].toInt();i++)
                {
                     line = stream.readLine();
                     if(line.isNull()) break;
                     for(int j=0;j<cp->DCBoffsets.count();j++) if(cp->DCBoffsets[j]->SetValues(line)) break;
                }
                if(resList[0] == "DCB enables") for(int i=0;i<resList[1].toInt();i++)
                {
                     line = stream.readLine();
                     if(line.isNull()) break;
                     for(int j=0;j<cp->DCBenables.count();j++) if(cp->DCBenables[j]->SetValues(line)) break;
                }
                if(resList[0] == "DIO channels") for(int i=0;i<resList[1].toInt();i++)
                {
                     line = stream.readLine();
                     if(line.isNull()) break;
                     for(int j=0;j<cp->DIOchannels.count();j++) if(cp->DIOchannels[j]->SetValues(line)) break;
                }
                if(resList[0] == "ESI channels") for(int i=0;i<resList[1].toInt();i++)
                {
                     line = stream.readLine();
                     if(line.isNull()) break;
                     for(int j=0;j<cp->ESIchans.count();j++) if(cp->ESIchans[j]->SetValues(line)) break;
                }
                if(resList[0] == "ARB channels") for(int i=0;i<resList[1].toInt();i++)
                {
                     line = stream.readLine();
                     if(line.isNull()) break;
                     for(int j=0;j<cp->ARBchans.count();j++) if(cp->ARBchans[j]->SetValues(line)) break;
                }
                if(resList[0] == "Custom control channels") for(int i=0;i<resList[1].toInt();i++)
                {
                     line = stream.readLine();
                     if(line.isNull()) break;
                     for(int j=0;j<cp->Ccontrols.count();j++) if(cp->Ccontrols[j]->SetValues(line)) break;
                }
                if(resList[0] == "RFamp channels") while(true)
                {
                     line = stream.readLine();
                     if(line.isNull()) break;
                     if(line.contains("RFampEnd")) break;
                     for(int j=0;j<cp->rfa.count();j++) if(cp->rfa[j]->SetValues(line)) break;
                }
                if(resList[0] == "ModBus channels") while(true)
                {
                     line = stream.readLine();
                     if(line.isNull()) break;
                     if(line.contains("ModBusChannelsEnd")) break;
                     for(int j=0;j<cp->ModChans.count();j++) if(cp->ModChans[j]->SetValues(line)) break;
                }
            }
            else if(resList.count() == 1)
            {
                if(resList[0] == "Tables parameters") while(true)
                {
                    line = stream.readLine();
                    if(line.isNull()) break;
                    if(line.contains("TablesEnd")) break;
                    for(int j=0;j<cp->Tables.count();j++) if(cp->Tables[j]->SetValues(line)) break;
                }
                if(resList[0] == "Slider parameters") while(true)
                {
                    line = stream.readLine();
                    if(line.isNull()) break;
                    if(line.contains("SlidersEnd")) break;
                    for(int j=0;j<cp->Sliders.count();j++) if(cp->Sliders[j]->SetValues(line)) break;
                }
                if(resList[0] == "DC bias groups")
                {
                    line = stream.readLine();
                    if(line.isNull()) break;
                    if(cp->DCBgroups != nullptr) cp->DCBgroups->SetValues(line);
                }
                if(resList[0] == "Plot parameters") while(true)
                {
                    line = stream.readLine();
                    if(line.isNull()) break;
                    if(line.contains("PlotParametersEnd")) break;
                    for(int j=0;j<cp->plotData.count();j++) if(cp->plotData[j]->SetValues(line)) break;
                }
                if(resList[0] == "Timing control parameters")
                {
                    for(int i=0;i<cp->TC.count();i++) cp->TC[i]->TG->Events.clear();
                    while(true)
                    {
                        line = stream.readLine();
                        if(line.isNull()) break;
                        if(line.contains("TCparametersEnd")) break;
                        for(int i=0;i<cp->TC.count();i++)
                        {
                            cp->TC[i]->TG->SetValues(line);
                            for(int j=0;j<cp->TC[i]->TG->EC.count();j++) cp->TC[i]->TG->EC[j]->SetValues(line);
                        }
                    }
                }
                if(resList[0] == "Compression parameters")
                {
                    while(true)
                    {
                        line = stream.readLine();
                        if(line.isNull()) break;
                        if(line.contains("CompressionEnd")) break;
                        for(int i=0;i<cp->comp.count();i++) cp->comp[i]->SetValues(line);
                    }
                }
            }
        } while(!line.isNull());
        UpdateHoldOff = 1;
        file.close();
        return "Settings loaded from " + Filename;
    }
    UpdateHoldOff = 1;
    return "Can't open file!";
}

/*! \brief ControlPanel::slotDataAcquired
 * Slot: saves method settings and notifies the reader app after data collection.
 */
void ControlPanel::slotDataAcquired(QString filepath)
{
    if(filepath != "")
    {
        if(properties != nullptr) properties->Log("Data acquired: " + filepath);
        Save(filepath + "/Method.settings");
        // Send UDP message to allow reader to open the data file
        QString mess = "Load,"+filepath+"/U1084A.data";
        udpSocket->writeDatagram(mess.toLocal8Bit(),QHostAddress("127.0.0.1"), 7755);
    }
}

/*! \brief ControlPanel::slotDataFileDefined
 * Slot: sends a UDP notification that the data file path has been defined.
 */
void ControlPanel::slotDataFileDefined(QString filepath)
{
    QString mess = "Data file defined,"+filepath;
    udpSocket->writeDatagram(mess.toLocal8Bit(),QHostAddress("127.0.0.1"), 7755);
}

/*! \brief ControlPanel::pbSD
 * Slot: the shutdown button was pressed.
 */
void ControlPanel::pbSD(void)
{
    requestPower(false);
}

/*! \brief ControlPanel::pbSE
 * Slot: the shutdown button was pressed to enable the system.
 */
void ControlPanel::pbSE(void)
{
    requestPower(true);
}

// =============================================================================
// System shutdown and enable
//
// A request, from the button, a script or the TCP server, is carried out by
// processPower() as soon as the MIPS systems can take commands. It does not go
// through the update cycle, which stops while updates are halted. The last
// request wins: a shutdown cancels an enable that has not been done yet.
// =============================================================================

/*! \brief ControlPanel::scriptCaller
 * The script engine whose mips. call is being answered, or nullptr. A command to a
 * child panel arrives through the panels above it.
 */
QObject *ControlPanel::scriptCaller(void)
{
    for(ControlPanel *cp = this; cp != nullptr; cp = cp->parentCP)
        if(JSengine *engine = qobject_cast<JSengine *>(cp->sender())) return engine;
    return nullptr;
}

/*! \brief ControlPanel::requestPower
 * Asks for the system to be shut down (enable false) or enabled again.
 */
void ControlPanel::requestPower(bool enable)
{
    QObject *caller = scriptCaller();

    if(enable)
    {
        if(shutdownByParent)
        {
            if(statusBar != nullptr) statusBar->showMessage("This panel was shut down from the main panel, enable the system there");
            return;
        }
        // Only the script that asked for the shutdown can ask for an enable to follow it
        if(ShutdownFlag && ((caller == nullptr) || (caller != powerCaller))) return;
        RestoreFlag = true;
        if((SD != nullptr) && !ShutdownFlag) SD->SetState(Shutdown::Enabling);
    }
    else
    {
        ShutdownFlag = true;
        RestoreFlag  = false;
        powerCaller  = caller;
        if(SD != nullptr) SD->SetState(Shutdown::ShuttingDown);
    }
    schedulePower(0);
}

/*! \brief ControlPanel::schedulePower
 * Calls processPower() in ms milliseconds.
 */
void ControlPanel::schedulePower(int ms)
{
    if(powerScheduled) return;
    powerScheduled = true;
    QTimer::singleShot(ms, this, [this]() { powerScheduled = false; processPower(); });
}

/*! \brief ControlPanel::powerPending
 * Returns true if this panel or a child panel is about to be shut down or enabled.
 */
bool ControlPanel::powerPending(void)
{
    if(ShutdownFlag || RestoreFlag) return true;
    foreach(Cpanel *child, Cpanels) if(child->cp->powerPending()) return true;
    return false;
}

/*! \brief ControlPanel::topPanel
 * The main panel, for a child panel, or this panel.
 */
ControlPanel *ControlPanel::topPanel(void)
{
    ControlPanel *cp = this;
    while(cp->parentCP != nullptr) cp = cp->parentCP;
    return cp;
}

/*! \brief ControlPanel::quadCapturing
 * Returns true if a QSCAN is being captured on this panel or a child panel, and
 * aborts it if abort is set.
 */
bool ControlPanel::quadCapturing(bool abort)
{
    bool capturing = QUADcapturing;

    if(QUADcapturing && abort) QuadScanAbort();
    foreach(Cpanel *child, Cpanels) if(child->cp->quadCapturing(abort)) capturing = true;
    return capturing;
}

/*! \brief ControlPanel::timingDownloading
 * Returns true while a timing table is being sent from this panel or a child panel.
 */
bool ControlPanel::timingDownloading(void)
{
    foreach(TimingControl *tc, TC)  if(tc->Downloading) return true;
    foreach(Cpanel *child, Cpanels) if(child->cp->timingDownloading()) return true;
    return false;
}

/*! \brief ControlPanel::interruptScripts
 * Stops the scripts on this panel and its child panels, except the one that runs on
 * the given engine. Returns true if one of them has not stopped yet.
 */
bool ControlPanel::interruptScripts(const QObject *except)
{
    bool running = false;

    foreach(Script *scrpt, scriptObj)
        if(scrpt->isRunning() && !scrpt->hasEngine(except)) { scrpt->interrupt(); running = true; }
    foreach(ScriptButton *button, ScripButtons)
        if(button->isRunning() && !button->hasEngine(except)) { button->interrupt(); running = true; }
    if((scriptconsole != nullptr) && scriptconsole->isRunning() && !scriptconsole->hasEngine(except))
    {
        scriptconsole->interrupt();
        running = true;
    }
    foreach(Cpanel *child, Cpanels) if(child->cp->interruptScripts(except)) running = true;
    return running;
}

/*! \brief ControlPanel::processPower
 * Carries out the requested shutdown or enable. Tries again shortly if a MIPS system
 * is in the middle of something that would lose the commands: a QSCAN, which a
 * shutdown aborts, a timing table or a file.
 *
 * A shutdown stops all scripts first, except the one that asked for it, so that none
 * of them turns an output on again. A script that does not stop within a second, for
 * example one with a question on the screen, does not hold up the shutdown; it stops
 * before its next command.
 */
void ControlPanel::processPower(void)
{
    if(!ShutdownFlag && !RestoreFlag) return;

    ControlPanel *top   = topPanel();
    bool          first = !powerWaiting;
    if(first) { powerWaiting = true; powerWait.start(); }

    bool wait = top->quadCapturing(false);
    if(wait && ShutdownFlag && (first || (powerWait.elapsed() > 1000)))
    {
        top->quadCapturing(true);
        powerWait.start();
    }
    if(ShutdownFlag && top->interruptScripts(powerCaller))
    {
        scriptsStopped = true;
        if(powerWait.elapsed() < 1000) wait = true;
    }
    if(top->timingDownloading()) wait = true;
    foreach(Comms *comms, Systems) if(comms->isBusy()) wait = true;
    if(wait) { schedulePower(20); return; }
    powerWaiting = false;

    // A script that was stopped can have left the updates halted
    if(scriptsStopped && (powerCaller == nullptr) && !top->MIPScommsOpen) top->UpdateStop = false;
    if(scriptsStopped && (properties != nullptr)) properties->Log("Scripts stopped by system shutdown");
    scriptsStopped = false;

    if(ShutdownFlag) applyShutdown();
    if(RestoreFlag)  applyRestore();
}

/*! \brief ControlPanel::applyShutdown
 * Turns off the outputs of the MIPS systems and remembers their settings.
 */
void ControlPanel::applyShutdown(void)
{
    QStringList           missing;
    QHash<Comms *, bool>  supplyOn;
    QList<Comms *>        bias;
    QSet<Comms *>         silent;
    QHash<Comms *, QStringList *> sent;

    ShutdownFlag = false;
    // Make sure all MIPS systems are in local mode. A system that already is replies with
    // a NAK, that is not an error. The reply must be read here, or over TCP it is taken for
    // the reply to the next command.
    foreach(Comms *comms, Systems) comms->Transact("SMOD,LOC\n", nullptr, comms->isAnswering() ? 1000 : 100, 100);
    // A connection can look open when the system no longer answers. Its commands are
    // still sent, and Comms does not wait long for the replies.
    foreach(Comms *comms, Systems)
    {
        if(!comms->isConnected() || comms->SendMess("GNAME\n").isEmpty()) silent.insert(comms);
        if(!sent.contains(comms)) sent.insert(comms, comms->commandLog = new QStringList);
    }
    shutdownOutputs(supplyOn);
    // Systems with DC bias channels but no control for the supply on these panels
    biasSystems(bias);
    foreach(Comms *comms, bias) if(!supplyOn.contains(comms))
    {
        if(readSupply(comms, supplyOn) && !suppliesOff.contains(comms)) suppliesOff.append(comms);
        comms->SendCommand("SDCPWR,OFF\n");
    }
    // Keep the commands for a system that did not answer, or stopped answering on the way
    for(auto i = sent.begin(); i != sent.end(); ++i)
    {
        Comms *comms = i.key();
        comms->commandLog = nullptr;
        if(silent.contains(comms) || !comms->isConnected() || !comms->isAnswering())
        {
            unconfirmed[comms] += *i.value();
            if(!missing.contains(comms->MIPSname)) missing.append(comms->MIPSname);
        }
        delete i.value();
    }
    if(!unconfirmed.isEmpty()) QTimer::singleShot(500, this, &ControlPanel::resendShutdown);
    QString message = "System shutdown, " + QDateTime().currentDateTime().toString();
    if(!missing.isEmpty()) message += ". NOT CONFIRMED, no reply from: " + missing.join(", ");
    if(statusBar != nullptr) statusBar->showMessage(message);
    if(properties != nullptr) properties->Log(missing.isEmpty() ? QString("System Shutdown") : message);
}

/*! \brief ControlPanel::resendShutdown
 * Shuts down the systems that did not answer when the panel was shut down, as soon as
 * they are back. Tries every half second until all have confirmed it, or the panel is
 * enabled again. Not part of the update cycle, that can be halted.
 */
void ControlPanel::resendShutdown(void)
{
    if(unconfirmed.isEmpty() || !SystemIsShutdown || RestoreFlag) return;
    ControlPanel *top = topPanel();
    if(!top->quadCapturing(false) && !top->timingDownloading()) foreach(Comms *comms, unconfirmed.keys())
    {
        // Comms does not wait for a system that is not answering, it checks it every 2 seconds
        if(comms->isBusy() || !comms->isConnected() || comms->SendMess("GNAME\n").isEmpty()) continue;
        comms->Transact("SMOD,LOC\n", nullptr, 1000, 100);     // NAK if already in local mode
        foreach(QString command, unconfirmed.value(comms)) comms->SendCommand(command);
        if(!comms->isConnected() || !comms->isAnswering()) continue;    // gone again
        unconfirmed.remove(comms);
        QString message = comms->MIPSname + " is back and has been shut down, " + QDateTime().currentDateTime().toString();
        if(statusBar != nullptr) statusBar->showMessage(message);
        if(properties != nullptr) properties->Log(message);
    }
    if(!unconfirmed.isEmpty()) QTimer::singleShot(500, this, &ControlPanel::resendShutdown);
}

/*! \brief ControlPanel::shutdownOutputs
 * Shuts down the controls of this panel, then those of its child panels.
 */
void ControlPanel::shutdownOutputs(QHash<Comms *, bool> &supplyOn)
{
    SystemIsShutdown = true;
    if((parentCP != nullptr) && !isVisible())
    {
        // Nothing reads the settings of a panel that is not open, so read them now
        foreach(ESI *esi, ESIchans)         esi->Update();
        foreach(RFchannel *rf, RFchans)     rf->Update();
        foreach(RFCchannel *rf, RFCchans)   rf->Update();
        foreach(ARBchannel *arb, ARBchans)  arb->Update();
    }
    foreach(ESI *esi, ESIchans)             esi->Shutdown();
    foreach(DCBenable *enable, DCBenables)  enable->Shutdown(readSupply(enable->comms, supplyOn));
    foreach(RFchannel *rf, RFchans)         rf->Shutdown();
    foreach(RFCchannel *rf, RFCchans)       rf->Shutdown();
    foreach(Ccontrol *control, Ccontrols)   control->Shutdown();
    foreach(RFamp *amp, rfa)                amp->Shutdown(readSupply(amp->comms, supplyOn));
    foreach(ARBchannel *arb, ARBchans)      arb->Shutdown();
    foreach(DACchannel *dac, DACchans)      dac->Shutdown();
    if(SD != nullptr) SD->SetState(Shutdown::IsShutdown);
    UpdateHoldOff = 1;
    foreach(Cpanel *child, Cpanels) if(!child->cp->SystemIsShutdown)
    {
        child->cp->shutdownByParent = true;
        child->cp->ShutdownFlag     = false;
        child->cp->RestoreFlag      = false;
        child->cp->shutdownOutputs(supplyOn);
    }
}

/*! \brief ControlPanel::readSupply
 * Returns true if the DC bias supply of this system was on before the shutdown. It is
 * read once, the first time it is needed, before any control turns it off.
 */
bool ControlPanel::readSupply(Comms *comms, QHash<Comms *, bool> &supplyOn)
{
    if(comms == nullptr) return false;
    if(!supplyOn.contains(comms)) supplyOn.insert(comms, comms->SendMess("GDCPWR\n").contains("ON"));
    return supplyOn[comms];
}

/*! \brief ControlPanel::biasSystems
 * Adds the systems with DC bias channels on this panel and its child panels.
 */
void ControlPanel::biasSystems(QList<Comms *> &systems)
{
    foreach(DCBchannel *bias, DCBchans)  if((bias->comms != nullptr)   && !systems.contains(bias->comms))   systems.append(bias->comms);
    foreach(DCBoffset *offset, DCBoffsets) if((offset->comms != nullptr) && !systems.contains(offset->comms)) systems.append(offset->comms);
    foreach(Cpanel *child, Cpanels) child->cp->biasSystems(systems);
}

/*! \brief ControlPanel::applyRestore
 * Puts the outputs back as they were before the shutdown.
 */
void ControlPanel::applyRestore(void)
{
    RestoreFlag = false;
    unconfirmed.clear();
    restoreOutputs();
    foreach(Comms *comms, suppliesOff) comms->SendCommand("SDCPWR,ON\n");
    suppliesOff.clear();
    if(statusBar != nullptr) statusBar->showMessage("System enabled, " + QDateTime().currentDateTime().toString());
    if(properties != nullptr) properties->Log("System Restored");
}

/*! \brief ControlPanel::restoreOutputs
 * Restores the child panels, then the controls of this panel. A setting that is on both
 * was saved here first, so this panel has the last word. A child panel that was already
 * shut down with its own button stays shut down.
 */
void ControlPanel::restoreOutputs(void)
{
    foreach(Cpanel *child, Cpanels) if(child->cp->shutdownByParent) child->cp->restoreOutputs();
    shutdownByParent = false;
    SystemIsShutdown = false;
    foreach(ESI *esi, ESIchans)             esi->Restore();
    if(!ESIchans.isEmpty()) msDelay(100);
    foreach(DCBenable *enable, DCBenables)  { enable->Restore(); msDelay(250); }
    foreach(RFchannel *rf, RFchans)         { rf->Restore();     msDelay(250); }
    foreach(RFCchannel *rf, RFCchans)       { rf->Restore();     msDelay(250); }
    foreach(Ccontrol *control, Ccontrols)   control->Restore();
    foreach(RFamp *amp, rfa)                amp->Restore();
    foreach(ARBchannel *arb, ARBchans)      arb->Restore();
    foreach(DACchannel *dac, DACchans)      dac->Restore();
    if(SD != nullptr) SD->SetState(Shutdown::Running);
    UpdateHoldOff = 1;
}

/*! \brief Save the settings to a file.
 *
 * This function is called when the user clicks the Save button
 * on the control panel. It opens a file dialog to select the file
 * to save the settings to and then calls the Save method.
 */
void ControlPanel::pbSave(void)
{
    QFileDialog fileDialog;

    if(properties != nullptr) fileDialog.setDirectory(properties->MethodesPath);
    QString fileName = fileDialog.getSaveFileName(this, tr("Save to Settings File"),"",tr("Settings (*.settings);;All files (*.*)"));
    if(fileName == "") return;
    statusBar->showMessage(Save(fileName), 5000);
}

/*! \brief Load the settings from a file.
 *
 * This function is called when the user clicks the Load button
 * on the control panel. It opens a file dialog to select the file
 * to load the settings from and then calls the Load method.
 */
void ControlPanel::pbLoad(void)
{
    QFileDialog fileDialog;

    if(properties != nullptr) fileDialog.setDirectory(properties->MethodesPath);
    QString fileName = fileDialog.getOpenFileName(this, tr("Load Settings from File"),"",tr("Settings (*.settings);;All files (*.*)"));
    if(fileName == "") return;
    statusBar->showMessage(Load(fileName), 5000);
    if(!CommentText.isEmpty())
    {
        QMessageBox msgBox;

        msgBox.setText(CommentText);
        msgBox.setInformativeText("Setting file description");
        msgBox.setStandardButtons(QMessageBox::Ok);
        msgBox.exec();
    }
}

/*! \brief ControlPanel::CloseMIPScomms
 * Slot: re-enables the update loop after the MIPScomms dialog closes.
 */
void ControlPanel::CloseMIPScomms(void)
{
    MIPScommsOpen = false;
    UpdateStop = false;
}

/*! \brief ControlPanel::pbMIPScomms
 * Slot: requests the MIPScomms dialog to be opened on the next update cycle.
 */
void ControlPanel::pbMIPScomms(void)
{
   StartMIPScomms = true;
}

/*! \brief ControlPanel::pbARBcompressor
 * Slot: shows the compressor dialog matching the pressed button.
 */
void ControlPanel::pbARBcompressor(void)
{
    QObject*    obj = sender();

    for(int i=0; i<ARBcompressorButton.count();i++)
    {
        if((QPushButton *)obj == ARBcompressorButton[i])
        {
            ARBcompressorButton[i]->setDown(false);
            comp[i]->show();
            comp[i]->raise();
        }
    }
}

/*! \brief ControlPanel::scriptShutdown
 * Slot: triggers system shutdown from a script.
 */
void ControlPanel::scriptShutdown(void)
{
    requestPower(false);
}

/*! \brief ControlPanel::DCBgroupDisable
 * Disables link-grouping on all DC bias channels.
 */
void ControlPanel::DCBgroupDisable(void)
{
    for(int i=0;i<DCBchans.count();i++) DCBchans[i]->LinkEnable = false;
}

/*! \brief ControlPanel::FindDCBchannel
 * Returns a pointer to the named DC bias channel, or nullptr if not found.
 */
DCBchannel * ControlPanel::FindDCBchannel(QString name)
{
    for(int i=0;i<DCBchans.count();i++)
    {
        if(DCBchans[i]->Title.toUpper() == name.toUpper()) return DCBchans[i];
    }
    return nullptr;
}

/*! \brief ControlPanel::DCBgroupEnable
 * Rebuilds DC bias channel link groups from the DCBgroups combo selection.
 */
void ControlPanel::DCBgroupEnable(void)
{
    DCBchannel            *dcb;
    QList<DCBchannel*>    DCBs;

    for(int i=0;i<DCBgroups->comboGroups->count();i++)
    {
        QStringList resList = DCBgroups->comboGroups->itemText(i).split(",");
        DCBs.clear();
        for(int j=0;j<resList.count();j++)
        {
            if((dcb=FindDCBchannel(resList[j])) != nullptr)
            {
                DCBs.append(dcb);
            }
        }
        for(int j=0;j<DCBchans.count();j++)
        {
            if(DCBs.contains(DCBchans[j]))
            {
               DCBchans[j]->DCBs = DCBs;
               DCBchans[j]->LinkEnable = true;
            }
        }
    }
}

/*! \brief ControlPanel::pbScript
 * Slot: shows and raises the scripting console.
 */
void ControlPanel::pbScript(void)
{
    if(scriptconsole == nullptr) return;
    scriptconsole->show();
    scriptconsole->raise();
    scriptconsole->repaint();
}

/*! \brief ControlPanel::MakePathNameUnique
 * Returns a unique path by delegating to the global MakePathUnique utility.
 */
QString ControlPanel::MakePathNameUnique(QString path)
{
    return MakePathUnique(path);
}

/*! \brief ControlPanel::GenerateUniqueFileName
 * Generates a unique filename under properties->DataFilePath with a sequential suffix.
 */
QString ControlPanel::GenerateUniqueFileName(void)
{
    QString snum;
    QString fname = properties->DataFilePath;
    if((fname.right(1) != "/") && (fname.right(1) != "\\"))
    {
        #ifdef Q_OS_MAC
            fname += "/";
        #else
            fname += "\\";
        #endif
    }
    fname += properties->FileName;
    // Test if this file exists
    if(QFileInfo::exists(fname))
    {
        // Append a sequence number (-xxxx) and advance sequnce number until
        // a unique number is found
        for(int i=0;i<10000;i++)
        {
            snum = snum.asprintf("-%04d",i);
            if(!QFileInfo::exists(fname+snum)) return(fname+snum);
        }
        return("");
    }
    return fname;
}

/*! \brief ControlPanel::MakeFileNameUnique
 * Returns a unique filename by incrementing the four-digit numeric extension.
 */
QString ControlPanel::MakeFileNameUnique(QString fileName)
{
    QFileInfo fileInfo(fileName);
    QString path = fileInfo.path();
    QString baseName = fileInfo.baseName();

    if (!QDir(path).exists()) return "Error: Path does not exist:" + path;

    QString suffix = fileInfo.suffix();
    if(suffix.isEmpty()) suffix = "0000";
    if(suffix.length()!=4)
    {
        baseName += "." + suffix;
        suffix = "0000";
    }
    for(int i=0;i<4;i++)
    {
        if(!suffix[i].isDigit())
        {
            baseName += "." + suffix;
            suffix = "0000";
            break;
        }
    }
    // suffix is now .xxxx where xxxx is a number, scan this number and used it to
    // initalize counter
    int counter = suffix.right(4).toInt();
    QString uniqueFileName;
    do {
        uniqueFileName = QString("%1/%2.%3").arg(path, baseName, QString::number(counter, 'f', 0).rightJustified(4, '0'));
        counter++;
        if (counter > 9999) return "Error: Too many attempts to create unique filename.";
    } while (QFile::exists(uniqueFileName));

    return uniqueFileName;
}

/*! \brief ControlPanel::AppendToFile
 * Appends a record to the named file. Returns empty string on success, error message on failure.
 */
QString ControlPanel::AppendToFile(QString fileName, QString record)
{
    QFile file(fileName);
    if (file.open(QIODevice::Append | QIODevice::Text))
    {
        // Open in Append mode and Text mode
        QTextStream out(&file);
        out << record; // Append the text
        file.close();
        return "";
    }
    else return "Error opening file for appending:" + file.errorString();
}

/*! \brief ControlPanel::ReadFile
 * Reads and returns the entire contents of the named file.
 */
QString ControlPanel::ReadFile(QString fileName)
{
    QFile file(fileName);
    if(file.open(QIODevice::ReadOnly|QIODevice::Text))
    {
        QTextStream stream(&file);
        QString res = stream.readAll();
        file.close();
        return res;
    }
    return "";
}

/*! \brief ControlPanel::ReadFileLine
 * Returns the specified line (1-based) from the named file.
 */
QString ControlPanel::ReadFileLine(QString fileName, int line)
{
    QFile file(fileName);
    if (file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        for(int i=0;i<line;i++)
        {
            file.readLine();
            if(file.atEnd())
            {
                file.close();
                return "Error, line number not found!";
            }
        }
        QString record;
        record = file.readLine();
        file.close();
        return record;
    }
    else return "Error opening file.";
}

/*! \brief ControlPanel::GetLine
 * Reads and returns the next available line from the named MIPS system's buffer.
 */
QString ControlPanel::GetLine(QString MIPSname)
{
   Comms *cp =  FindCommPort(MIPSname,Systems);
   if(cp==nullptr) return "";
   cp->waitforline(500);
   return cp->getline();
}

/*! \brief ControlPanel::SendCommand
 * Sends a command string to the named MIPS system.
 */
bool ControlPanel::SendCommand(QString MIPSname, QString message)
{
   Comms *cp =  FindCommPort(MIPSname,Systems);
   if(cp==nullptr) return false;
   return cp->SendCommand(message);
}

/*! \brief ControlPanel::SendString
 * Sends a raw string to the named MIPS system.
 */
bool ControlPanel::SendString(QString MIPSname, QString message)
{
   Comms *cp =  FindCommPort(MIPSname,Systems);
   if(cp==nullptr) return false;
   return cp->SendString(message);
}

/*! \brief ControlPanel::SendMess
 * Sends a message to the named MIPS system and returns the response.
 */
QString ControlPanel::SendMess(QString MIPSname, QString message)
{
    Comms *cp =  FindCommPort(MIPSname,Systems);
    if(cp==nullptr) return "MIPS not found!";
    return cp->SendMess(message);
}

/*! \brief ControlPanel::SystemEnable
 * Asks for the system to be enabled again.
 */
void ControlPanel::SystemEnable(void)
{
    requestPower(true);
}

/*! \brief ControlPanel::SystemShutdown
 * Asks for the system to be shut down.
 */
void ControlPanel::SystemShutdown(void)
{
    requestPower(false);
}

/*! \brief ControlPanel::isShutDown
 * Returns true if the system is currently in shutdown state.
 */
bool ControlPanel::isShutDown(void)
{
    return(SystemIsShutdown);
}

/*! \brief ControlPanel::Acquire
 * Triggers data acquisition to the given file path via the last TimingControl.
 */
void ControlPanel::Acquire(QString filePath)
{
   filePath.replace("\\","/");
   if(isAcquiring())
   {
       // If here the system is in the acquire state so create the
       // empty folder and log error
       if(properties->AutoFileName) filePath = MakePathUnique(filePath);
       QDir().mkdir(filePath);
       statusBar->showMessage("Already acquiring, request ignored but attempted folder creation!");
       return;
   }
   if(TC.count() > 0) TC.last()->AcquireData(filePath);
}

/*! \brief ControlPanel::isAcquiring
 * Returns true if the last TimingControl is actively acquiring data.
 */
bool ControlPanel::isAcquiring(void)
{
  if(TC.count() > 0) return(TC.last()->AD->Acquiring);
  return(false);
}

/*! \brief ControlPanel::DismissAcquire
 * Dismisses the active acquisition dialog.
 */
void ControlPanel::DismissAcquire(void)
{
  if(TC.count() > 0)  TC.last()->AD->Dismiss();
}

/*! \brief ControlPanel::msDelay
 * Blocking delay of the specified number of milliseconds.
 */
void ControlPanel::msDelay(int ms)
{
    QThread::msleep(ms);
}

/*! \brief ControlPanel::statusMessage
 * Displays a message in the status bar.
 */
void ControlPanel::statusMessage(QString message)
{
    statusBar->showMessage(message);
}

/*! \brief ControlPanel::popupMessage
 * Shows a modal message box with the given text.
 */
void ControlPanel::popupMessage(QString message)
{
    QMessageBox msgBox;

    msgBox.setText(message);
    msgBox.setInformativeText("");
    msgBox.setStandardButtons(QMessageBox::Ok);
    msgBox.exec();
}

/*! \brief ControlPanel::popupYesNoMessage
 * Shows a Yes/No message box; returns true if Yes was selected.
 */
bool ControlPanel::popupYesNoMessage(QString message)
{
    QMessageBox msgBox;

    msgBox.setText(message);
    msgBox.setInformativeText("Are you sure?");
    msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    msgBox.setDefaultButton(QMessageBox::Yes);
    int ret = msgBox.exec();
    if(ret == QMessageBox::No) return false;
    return true;
}

/*! \brief ControlPanel::popupUserInput
 * Shows an input dialog; returns entered text, or empty string on cancel.
 */
QString ControlPanel::popupUserInput(QString title, QString message)
{
    bool ok;

    QString text = QInputDialog::getText(this, title, message, QLineEdit::Normal,QString(), &ok);
    if(!ok) text="";
    return text;
}

/*! \brief sysUpdating is used to check if the system is updating.
 *
 * This function will return true if the system is updating, otherwise false.
 * It will traverse the parent control panels to find the top level control panel
 * and check its isUpdating flag.
 */
bool ControlPanel::sysUpdating(void)
{
    ControlPanel *cp=this;

    while(cp->parentCP != nullptr) cp = cp->parentCP;
    return cp->isUpdating;
}

bool ControlPanel::UpdateHalted(bool stop)
{
    ControlPanel *cp=this;

    while(cp->parentCP != nullptr) cp = cp->parentCP;
    cp->UpdateStop = stop;
    return cp->UpdateStop;
}


// =============================================================================
// QSCAN — firmware resident QUAD m/z scan capture
//
// QuadScan() runs the whole capture and does not return until the stream has
// finished, so the script side stays synchronous: one call replaces the per
// point RFAACQ loop. Structure:
//
//   arm the binary route -> send QSCAN -> nested QEventLoop -> release
//
// A nested QEventLoop rather than QApplication::processEvents() (the
// GetMIPSfile pattern) because the loop has to be quit deterministically from
// three different sources: allScansDone from the reader, the idle watchdog, and
// a NAK sniffed ahead of the first header. Both approaches dispatch events, so
// both keep the GUI alive and both are re-entrant; the event loop just makes
// the exits explicit. Swapping it back is a local change to this function.
//
// The idle watchdog times out on SILENCE, not on total duration, so the limit
// does not need rescaling when ADCnumsamples changes.
// =============================================================================

#define QUADfirstByteMS     5000    //!< Time allowed for the firmware to answer at all.
#define QUADidleTimeoutMS   500     //!< Silence, not total duration. Point period is ~3 mS.
#define QUADsettleTimeoutMS 2000    //!< Wait for an in-flight panel update cycle to finish.

#define QUADSCAN_BUSY      -1       //!< A capture is already running.
#define QUADSCAN_NOMIPS    -2       //!< Named MIPS system not found.
#define QUADSCAN_TIMEOUT   -3       //!< Stream went silent before the last trailer.
#define QUADSCAN_NOPORT    -4       //!< Port not open.
#define QUADSCAN_NODATA    -5       //!< Valid frame(s) received but carrying no points.
#define QUADSCAN_FWBASE    -1000    //!< Firmware NAK: return value is QUADSCAN_FWBASE - GERR.

/*! \brief ControlPanel::QuadScan
 * Captures a complete QSCAN stream from the named MIPS system.
 *
 * Returns the total number of points received across all scans, or a negative
 * error code. A firmware NAK returns QUADSCAN_FWBASE - code, so GERR 127
 * (RF module not enabled) comes back as -1127. Retrieve the data with
 * QuadScanCount() and QuadScanPoints().
 */
int ControlPanel::QuadScan(QString MIPSname, int module)
{
    if(QUADcapturing) return QUADSCAN_BUSY;
    Comms *cp = FindCommPort(MIPSname, Systems);
    if(cp == nullptr)      return QUADSCAN_NOMIPS;
    if(!cp->isConnected()) return QUADSCAN_NOPORT;

    // Halt the panel update state machine. It issues its own commands on this
    // port, and the nested event loop below would let it run mid capture.
    ControlPanel *top = this;
    while(top->parentCP != nullptr) top = top->parentCP;
    bool savedUpdateStop = top->UpdateStop;
    top->UpdateStop = true;

    // UpdateStop is only tested at the top of the cycle, so a cycle already in
    // progress has to be allowed to finish before the port can be taken.
    QElapsedTimer settle;
    settle.start();
    while((top->updateState != 0) && (settle.elapsed() < QUADsettleTimeoutMS))
        QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 10);
    if(closing)
    {
        top->UpdateStop = savedUpdateStop;
        return QUADSCAN_BUSY;
    }

    if(qsReader == nullptr) qsReader = new QUADscanReader(this);
    qsReader->reset();          // every scan, not just the first
    QUADscans.clear();
    QUADcomplete.clear();
    QUADmessages.clear();
    QUADcapturing = true;
    QUADcomms     = cp;

    QEventLoop loop;
    QTimer     idle;
    idle.setSingleShot(true);
    // Two different waits, not one. Before the first byte the firmware still has
    // to validate, claim the ADC and set the first point, and on a cold system
    // that is the slowest it will ever be; after the first byte the only thing
    // being measured is the gap between points. Running both at 500 mS makes a
    // slow answer indistinguishable from a stalled stream.
    idle.setInterval(QUADfirstByteMS);

    bool   sawSignature = false;
    bool   sawNAK       = false;
    bool   sawAnyByte   = false;
    int    byteCount    = 0;
    quint8 prev         = 0;

    QList<QMetaObject::Connection> conn;
    conn << connect(qsReader, &QUADscanReader::scanReady, this,
                    [this](int scanNum, const QVector<qint32> &points, bool complete)
    {
        Q_UNUSED(scanNum)
        QUADscans.append(points);
        QUADcomplete.append(complete);
    });
    conn << connect(qsReader, &QUADscanReader::frameError, this,
                    [this](const QString &message) { QUADmessages.append(message); });
    conn << connect(qsReader, &QUADscanReader::allScansDone, &loop, &QEventLoop::quit);
    conn << connect(&idle,    &QTimer::timeout,            &loop, &QEventLoop::quit);
    conn << connect(cp, &Comms::QUADbytesReceived, this, [&](const QByteArray &data)
    {
        byteCount += data.size();
        if(!sawAnyByte)
        {
            sawAnyByte = true;
            idle.setInterval(QUADidleTimeoutMS);   // switch to the inter byte window
        }
        idle.start();                       // restart the silence window
        if(sawSignature) return;
        // QSCAN NAKs with "?" before emitting any header when validation fails.
        // Sniffing is confined to the bytes ahead of the first frame signature,
        // where the only legitimate traffic is the 1 or 2 byte ACK, so a 0x3F
        // inside point data can never be mistaken for a NAK.
        for(int i = 0; i < data.size(); i++)
        {
            quint8 c = (quint8)data[i];
            if((prev == 0x55) && (c == QUADscanHDRBYTE)) { sawSignature = true; return; }
            if(c == '?') { sawNAK = true; loop.quit(); return; }
            prev = c;
        }
    });

    cp->QUADcaptureArm(qsReader);           // arm BEFORE sending, there is no gap
    idle.start();
    cp->SendString("QSCAN," + QString::number(module) + "\n");
    loop.exec();

    bool timedOut = !qsReader->isDone() && !sawNAK;
    cp->QUADcaptureRelease();
    idle.stop();
    for(const QMetaObject::Connection &c : conn) QObject::disconnect(c);
    QUADcapturing   = false;
    QUADcomms       = nullptr;
    top->UpdateStop = savedUpdateStop;

    if(sawNAK)
    {
        int code = cp->SendMess("GERR\n").trimmed().toInt();
        statusBar->showMessage("QSCAN rejected by firmware, GERR " + QString::number(code), 5000);
        return QUADSCAN_FWBASE - code;
    }
    if(timedOut)
    {
        // Say which kind of timeout this was. Silence and garble have completely
        // different causes and the operator cannot tell them apart from the
        // return code alone.
        if(!sawAnyByte) QUADmessages.append("No response to QSCAN, nothing was received");
        else if(!sawSignature) QUADmessages.append(QString("Received %1 bytes but no frame header was found").arg(byteCount));
        else QUADmessages.append(QString("Stream stopped after %1 bytes with no trailer").arg(byteCount));
        statusBar->showMessage("QSCAN timed out: " + QUADmessages.last(), 8000);
        return QUADSCAN_TIMEOUT;
    }
    int total = 0;
    for(int i = 0; i < QUADscans.count(); i++) total += QUADscans[i].count();
    // A well formed frame carrying no points is a failure, not a success. The
    // firmware emits header + abort trailer when the priming acquisition fails,
    // which is a valid stream the reader parses correctly, so nothing upstream
    // of here treats it as an error. Returning it as 0 made it silent.
    if(total == 0)
    {
        QUADmessages.append(QString("Firmware returned %1 frame(s) containing no points; "
                                    "the scan was aborted before the first point")
                            .arg(QUADscans.count()));
        statusBar->showMessage("QSCAN returned no data: " + QUADmessages.last(), 8000);
        return QUADSCAN_NODATA;
    }
    // Flag a short scan too. This is a real result worth keeping, but the
    // operator needs to know the spectrum is partial.
    for(int i = 0; i < QUADcomplete.count(); i++) if(!QUADcomplete[i])
        QUADmessages.append(QString("Scan %1 aborted after %2 of %3 points")
                            .arg(i).arg(QUADscans[i].count()).arg(qsReader->expectedPoints()));
    return total;
}

/*! \brief ControlPanel::QuadScanCount
 * Number of scans captured by the last QuadScan() call.
 */
int ControlPanel::QuadScanCount(void)
{
    return QUADscans.count();
}

/*! \brief ControlPanel::QuadScanPoints
 * Returns one scan as a comma separated list for the script to split. One call
 * per scan, not per point; the same shape as ReadCSVfile / ReadCSVentry.
 *
 * Values are raw sums of ADCnumsamples readings, NOT averages. Divide by the
 * value from GADCSAMPS for counts.
 */
QString ControlPanel::QuadScanPoints(int scan)
{
    if((scan < 0) || (scan >= QUADscans.count())) return "";
    QStringList sl;
    sl.reserve(QUADscans[scan].count());
    for(int i = 0; i < QUADscans[scan].count(); i++) sl.append(QString::number(QUADscans[scan][i]));
    return sl.join(",");
}

/*! \brief ControlPanel::QuadScanMessages
 * Framing errors and timeout detail from the last QuadScan call, joined with
 * "; ". Empty when the capture was clean. The reader reports a corrupt header
 * point count, a short or over long data block and a resynchronisation through
 * frameError; without this they are collected and discarded, which makes a
 * failed capture look like an unexplained timeout.
 */
QString ControlPanel::QuadScanMessages(void)
{
    return QUADmessages.join("; ");
}

/*! \brief ControlPanel::QuadScanComplete
 * False if the matching scan came back short with an abort trailer.
 */
bool ControlPanel::QuadScanComplete(int scan)
{
    if((scan < 0) || (scan >= QUADcomplete.count())) return false;
    return QUADcomplete[scan];
}

/*! \brief ControlPanel::QuadScanAbort
 * Writes ESC to abort a capture in progress. Callable from a button or from a
 * second script while QuadScan() is blocked, because the nested event loop
 * keeps delivering events.
 *
 * The firmware tests for ESC once per point, so the scan stops at the end of
 * the point in progress and the frame comes back short with an abort trailer.
 */
void ControlPanel::QuadScanAbort(void)
{
    if(!QUADcapturing || (QUADcomms == nullptr)) return;
    QUADcomms->writeData(QByteArray(1, (char)QUADscanABORTCHAR));
}

/*! \brief ControlPanel::tcpSocket
 * Manages a persistent TCP socket. Supports Connect, Write, Read, and Close commands.
 */
QString ControlPanel::tcpSocket(QString cmd, QString arg1, QString arg2)
{
    static QTcpSocket *socket = new QTcpSocket(this);

    if(cmd == "Connect")
    {
        socket->connectToHost(arg1, arg2.toInt());
        if(socket->waitForConnected(3000))
        {
            return "Connected!";
        }
        else
        {
            return "Not connected!";
        }
    }
    if(cmd == "Write")
    {
        if(socket->isOpen())
        {
            socket->flush();
            socket->write(arg1.toLocal8Bit());
            socket->waitForBytesWritten();
            return "";
        }
        return "Not connected!";
    }
    if(cmd == "Read")
    {
        if(socket->isOpen())
        {
            char res[80];
            for(int i=0;i<80;i++) res[i]=0;
            socket->read(res,80);
            return res;
        }
        return "Not connected!";
    }
    if(cmd == "Close")
    {
       if(socket->isOpen()) socket->close();
       return "Closed";
    }
    return "";
}

/*! \brief ControlPanel::tcpCommand
 * Reads a command from the TCP server buffer, processes it, and sends the response.
 */
void ControlPanel::tcpCommand(void)
{
    QString cmd = tcp->readLine();
    tcp->sendMessage(Command(cmd));
    if(tcp->bytesAvailable() > 0) tcp->readData();
}

/*! \brief Command is the main command processing function for the control panel.
 *
 * This function processes commands sent to the control panel. It will
 * process global commands first, then it will process commands for the
 * various channels and controls in the control panel.
 */
QString ControlPanel::Command(QString cmd)
{
   int     i,j;
   QStringList resList;
   QString res;

   res.clear();
   // Process global commands first.
   // Load,Save,Shutdown,Restore
   if(cmd.toUpper() == "SHUTDOWN")
   {
       requestPower(false);
       return res;
   }
   if(cmd.toUpper() == "RESTORE")
   {
       requestPower(true);
       return res;
   }
   if(cmd.startsWith("LOAD",Qt::CaseInsensitive))
   {
       resList = cmd.split(",");
       if(resList[0].trimmed().toUpper() == "LOAD")
       {
            if(resList.count()==2) Load(findFile(resList[1],QFileInfo(ControlPanelFile).canonicalPath()));
            return res;
       }
   }
   if(cmd.startsWith("SAVE",Qt::CaseInsensitive))
   {
       resList = cmd.split(",");
       if(resList[0].trimmed().toUpper() == "SAVE")
       {
            if(resList.count()==2) Save(resList[1]);
            return res;
       }
   }
   // Process commands that will allow communications with the MIPS hardware directly
   if(cmd.trimmed().toUpper().startsWith("SENDMESSAGE"))
   {
       resList = cmd.split(",");
       if(resList.count() > 2)
       {
           QString arg;
           arg.clear();
           for(int i=2;i<resList.count();i++)
           {
               if(i>2) arg += ",";
               arg += resList[i];
           }
           return(SendMess(resList[1],arg + "\n"));
       }
       else return("?\n");
   }
   if(cmd.trimmed().toUpper().startsWith("SENDCOMMAND"))
   {
       resList = cmd.split(",");
       if(resList.count() > 2)
       {
           QString arg;
           arg.clear();
           for(int i=2;i<resList.count();i++)
           {
               if(i>2) arg += ",";
               arg += resList[i];
           }
           if(SendCommand(resList[1],arg + "\n")) return("\n");
           else return("?\n");
       }
       else return("?\n");
   }
   if(cmd.trimmed().toUpper().startsWith("SIZE"))
   {
       resList = cmd.split(",");
       if(resList.count() == 3)
       {
           this->setFixedSize(resList[1].toInt(),resList[2].toInt());
           statusBar->setGeometry(0,resList[2].toInt()-18,resList[1].toInt(),18);
           return "\n";
       }
   }
   // Send the command string to all the controls for someone to process!
   for(i=0;i<Systems.count();i++)
   {
       // Valid commands support asycn messages sent from MIPS
       // .enableAsync=true|false
       // .getMessage
       if(cmd.trimmed().startsWith(Systems[i]->MIPSname))
       {
           if(cmd.trimmed() == Systems[i]->MIPSname + ".getMessage")
           {
               return Systems[i]->getAsyncMessage() + "\n";
           }
           resList = cmd.split("=");
           if(resList.count() == 2)
           {
                if(resList[0] == Systems[i]->MIPSname + ".enableAsync")
                {
                    if(resList[1].toUpper() == "TRUE") Systems[i]->enableAsyncMessages(true);
                    else if(resList[1].toUpper() == "FALSE") Systems[i]->enableAsyncMessages(false);
                    else return("?");
                    return("\n");
                }
           }
        }
   }
   for(i=0;i<sl.count();i++)          if((res = sl[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<tm.count();i++)          if((res = tm[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<DACchans.count();i++)    if((res = DACchans[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<ADCchans.count();i++)    if((res = ADCchans[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<DCBchans.count();i++)    if((res = DCBchans[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<RFchans.count();i++)     if((res = RFchans[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<RFCchans.count();i++)    if((res = RFCchans[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<DCBoffsets.count();i++)  if((res = DCBoffsets[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<DCBenables.count();i++)  if((res = DCBenables[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<DIOchannels.count();i++) if((res = DIOchannels[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<ESIchans.count();i++)    if((res = ESIchans[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<ARBchans.count();i++)    if((res = ARBchans[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<Ccontrols.count();i++)   if((res = Ccontrols[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<devices.count();i++)     if((res = devices[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<ScripButtons.count();i++)if((res = ScripButtons[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<Cpanels.count();i++)     if((res = Cpanels[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<CPbuttons.count();i++)   if((res = CPbuttons[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<ModChans.count();i++)    if((res = ModChans[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<plotData.count();i++)    if((res = plotData[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<rfa.count();i++)         if((res = rfa[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<scriptObj.count();i++)   if((res = scriptObj[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<Tables.count();i++)      if((res = Tables[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<Sliders.count();i++)     if((res = Sliders[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<extProcs.count();i++)    if((res = extProcs[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   for(i=0;i<TC.count();i++)
   {
       if((res = TC[i]->TG->ProcessCommand(cmd)) != "?") return(res + "\n");
       for(j=0;j<TC[i]->TG->EC.count();j++) if((res = TC[i]->TG->EC[j]->ProcessCommand(cmd)) != "?") return(res + "\n");
   }
   for(i=0;i<comp.count();i++) if((res = comp[i]->ProcessCommand(cmd)) != "?") return(res + "\n");
   // Process groupbox commands, support color and hide commands
   for(i=0;i<GroupBoxes.count();i++)
   {
       QStringList cmdList = cmd.split("=");
       if(cmdList[0] == GroupBoxes[i]->objectName()+".color")
       {
            // The following code sets the background color of the group box
            QPalette palette = GroupBoxes[i]->palette();
            palette.setColor(QPalette::Window, cmdList[1]); // A light green
            GroupBoxes[i]->setPalette(palette);
            GroupBoxes[i]->setAutoFillBackground(true);
            return "\n";
       }
       if(cmdList[0] == GroupBoxes[i]->objectName()+".hide")
       {
           if(cmdList[1].toUpper() == "TRUE") GroupBoxes[i]->setVisible(false);
           else if(cmdList[1].toUpper() == "FALSE") GroupBoxes[i]->setVisible(true);
           else return "?\n";
           return "\n";
       }
   }
   return("?\n");
}

/*! \brief ControlPanel::SelectFile
 * Shows an open or save file dialog and returns the selected filename.
 */
QString ControlPanel::SelectFile(QString fType, QString Title, QString Ext)
{
    QString fileName = "";

    if(fType.toUpper() == "OPEN")
    {
        fileName = QFileDialog::getOpenFileName(this, Title,"",Ext + " (*." + Ext + ");;All files (*.*)");
    }
    if(fType.toUpper() == "SAVE")
    {
        fileName = QFileDialog::getSaveFileName(this, Title,"", Ext);
    }
    return fileName;
}

/*! \brief ControlPanel::ReadCSVfile
 * Reads a delimited file into CSVdata. Returns line count or -1 on error.
 */
int ControlPanel::ReadCSVfile(QString fileName, QString delimiter)
{
    CSVdata.clear();
    // Open the file for text read
    QFile file(fileName);
    if(file.open(QIODevice::ReadOnly|QIODevice::Text))
    {
        // We're going to streaming the file to a QString
        QTextStream stream(&file);
        QString line;
        do
        {
            line = stream.readLine();
            QStringList *qsl = new QStringList();
            *qsl = line.split(delimiter);
            CSVdata.append(qsl);
        } while(!line.isNull());
        file.close();
        return(CSVdata.count());
    }
    return -1;
}

/*! \brief ControlPanel::ReadCSVentry
 * Returns the specified entry from the specified line of the last-read CSV file.
 */
QString ControlPanel::ReadCSVentry(int line, int entry)
{
    if(CSVdata.count() <= line) return("");
    if(CSVdata[line]->count() <= entry) return("");
    return (*CSVdata[line])[entry];
}

/*! \brief ControlPanel::slotPlotDialogClosed
 * Slot: removes and deletes the closed Plot from the plots list.
 */
void ControlPanel::slotPlotDialogClosed(Plot *thisPlot)
{
    // Find this plot object in the list and then remove it from the list and
    // schedule it for deletion. deleteLater() is required: this slot is called
    // from Plot::closeEvent(), so the Plot object is still on the call stack
    // (and may have a QMenu::exec() nested event loop running inside it).
    // Deleting it synchronously destroys an object Qt is still using.
    for(int i=0;i<plots.count();i++)
    {
        if(plots[i] == thisPlot)
        {
            plots.removeAt(i);
            thisPlot->deleteLater();
            break;
        }
    }
}

/*! \brief ControlPanel::CreatePlot
 * Creates a new plot window with the given title, axis labels, and trace count.
 */
void ControlPanel::CreatePlot(QString Title, QString Yaxis, QString Xaxis, int NumPlots)
{
    plots.append(new Plot(0, Title, Yaxis, Xaxis, NumPlots));
    plots.last()->show();
    plots.last()->activateWindow();
    plots.last()->raise();
    connect(plots.last(), &Plot::DialogClosed, this, &ControlPanel::slotPlotDialogClosed);
    activePlot = plots.last();
}

/*! \brief ControlPanel::PlotCommand
 * Forwards a command to the active plot, or deletes it if cmd is "DELETE".
 */
void ControlPanel::PlotCommand(QString cmd)
{
    if(plots.count() < 1) return;
    if(plots.last() != activePlot) return;
    if(cmd.toUpper() == "DELETE")
    {
        delete plots.last();
        plots.removeLast();
    }
    else plots.last()->PlotCommand(cmd);
}

/*! \brief ControlPanel::slotCPselected
 * Slot: emits DialogClosed with the selected control panel filename.
 */
void ControlPanel::slotCPselected(QString CPfilename)
{
    emit DialogClosed(CPfilename);
}

/*! \brief ControlPanel::elapsedTime
 * Returns elapsed milliseconds since the last init call (init=true resets the timer).
 */
int ControlPanel::elapsedTime(bool init)
{

    static QElapsedTimer time;

    if(init) time.start();
    return time.elapsed();
}

/*! \brief ControlPanel::setValue
 * Stores a key/value pair in the top-level control panel's persistent storage map.
 */
void ControlPanel::setValue(const QString &key, const QVariant &value)
{
    ControlPanel *cp=this;

    // Find the top level control panel
    while(cp->parentCP != nullptr) cp = cp->parentCP;

    if (key.isEmpty()) {
        return;
    }

    // Insert or update the value in the QMap
    cp->m_storage.insert(key, value);
}

/*! \brief ControlPanel::getValue
 * Retrieves a value by key from the top-level control panel's storage map.
 */
QVariant ControlPanel::getValue(const QString &key)
{
    ControlPanel *cp=this;

    // Find the top level control panel
    while(cp->parentCP != nullptr) cp = cp->parentCP;

    if (key.isEmpty()) {
        return "no key";
    }

    // QMap::value() returns the value associated with the key, or defaultValue if the key is not found.
    QVariant value = cp->m_storage.value(key, "no key");
    return value;
}

/*! \brief CreateProcess creates an external process control.
 *
 * This function creates an external process control with the given name
 * and program path. If a control with the same name already exists, it
 * returns false. Otherwise, it creates the control and returns true.
 */
bool ControlPanel::CreateProcess(QString name, QString program)
{
    // If this name is in use then exit and return false
    for(int i=0;i<extProcs.count();i++)
    {
        if(extProcs[i]->name == name) return false;
    }
    extProcs.append(new extProcess(this,name,program));
    connect(extProcs.last(), &extProcess::DialogClosed, this, &ControlPanel::slotExtProcessClosed);
    connect(extProcs.last(), &extProcess::change, this, &ControlPanel::slotExternalProcessChange);
    return true;
}

/*! \brief ControlPanel::slotExtProcessClosed
 * Slot: removes and deletes the named external process from extProcs.
 */
void ControlPanel::slotExtProcessClosed(QString name)
{
    // It is safer to iterate backward when removing items by index.
    // This ensures that when an item is removed (and the list shifts),
    // the index 'i' still points to the next correct item in the original list.

    // Start from the end of the list and go down to 0
    for(int i = extProcs.count() - 1; i >= 0; i--)
    {
        // Check if the name matches the process we are looking for
        if(extProcs[i]->name == name)
        {
            delete extProcs[i];

            extProcs.removeAt(i);

        }
    }
}

/*! \brief ControlPanel::slotExternalProcessChange
 * Slot: forwards an external process change event to the script system.
 */
void ControlPanel::slotExternalProcessChange(QString script)
{
    // Call the scripting system to process this script
    controlChange(script);
}

/*! \brief ControlPanel::ZMQ
 * Sends a command to the ZMQ worker and returns the response.
 */
QString  ControlPanel::ZMQ(QString command)
{
    return(zmq.command(command));
}
