// =============================================================================
// controlpanel.h
//
// ControlPanel — user-defined custom control panel for MIPS hardware.
// Reads a .cfg configuration file and dynamically creates widgets (RF channels,
// DC bias channels, timing generators, scripting, etc.) at positions specified
// in the file. Supports multiple simultaneous MIPS systems identified by name.
//
// Depends on:  comms.h, Utilities.h, and the extracted widget headers
// Author:      Gordon Anderson, GAA Custom Electronics, LLC
// Revised:     March 2026 — Phase 3 refactoring
//
// Copyright 2026 GAA Custom Electronics, LLC. All rights reserved.
// =============================================================================
#ifndef CONTROLPANEL_H
#define CONTROLPANEL_H

// Project includes
#include "comms.h"
#include "mipscomms.h"
#include "help.h"
#include "rfamp.h"
#include "tcpserver.h"
#include "arb.h"
#include "adc.h"
#include "dio.h"
#include "dcbias.h"
#include "rfdriver.h"
#include "timinggenerator.h"
#include "compressor.h"
#include "properties.h"
#include "scriptingconsole.h"
#include "plot.h"
#include "device.h"
#include "modbus.h"
#include "cmdlineapp.h"
#include "zmqworker.h"
#include "textlabel.h"
#include "shutdown.h"
#include "saveload.h"
#include "dacchannel.h"
#include "dcbgroups.h"
#include "esi.h"
#include "ccontrol.h"
#include "cpanel.h"
#include "cpbutton.h"
#include "statuslight.h"
#include "textmessage.h"
#include "table.h"
#include "slider.h"
#include "quadscanreader.h"
#include "GAACEDiscovery.h"
#include "positiontool.h"


// Qt includes
#include <QDialog>
#include <QLineEdit>
#include <QGroupBox>
#include <QLabel>
#include <QPushButton>
#include <QCheckBox>
#include <QRadioButton>
#include <QComboBox>
#include <QProcess>
#include <QKeyEvent>
#include <QBoxLayout>
#include <QUdpSocket>
#include <QMenu>
#include <QTabWidget>
#include <QSemaphore>
#include <QSlider>
#include <QElapsedTimer>
#include <QPointer>

extern QString Version;
extern QString MakePathUnique(QString path);  // Source is located in TimingGenerator.cpp
extern QSemaphore UpdateSemaphore;

namespace Ui {
class ControlPanel;
}

/*! \brief Name/value pair used for cfg-file DEFINE substitutions. */
typedef struct
{
   QString  Name;
   QString  Value;
} Define;

/*! \brief Named script text block read from the cfg file. */
typedef struct
{
   QString  Name;
   QString  ScriptText;
} ScriptString;

/*! \class ControlPanel
 * \brief User-defined custom control panel dialog for MIPS hardware.
 *
 * Reads a .cfg configuration file and dynamically creates widgets (RF channels,
 * DC bias, timing generators, scripting, etc.). Supports multiple simultaneous
 * MIPS systems. Provides a rich scripting API callable from QJSEngine scripts.
 */
class ControlPanel : public QDialog
{
    Q_OBJECT

signals:
    void DialogClosed(QString NextCP);

public:
    explicit ControlPanel(QWidget *parent, QString CPfileName, QList<Comms*> S, Properties *prop, ControlPanel *pcp = nullptr);
    ~ControlPanel();
    virtual void reject();
    void Update(void);
    void UpdateStateMachine(void);
    bool stopScripts(void);
    bool scriptsRunning(void);
    void InitMIPSsystems(QString initFilename);
    void LogDataFile(void);
    QString findFile(QString filename, QString possiblePath);
    QList<Comms*> Systems;
    QStatusBar  *statusBar;
    DCBchannel  *FindDCBchannel(QString name);
    bool LoadedConfig;
    bool reloading = false;                 //!< Closing to be opened again in the same place.
    Properties *properties;
    QList<QWidget *> Containers;
    QList<QVariant> cpObjects;
    ControlPanel *parentCP;
    Q_INVOKABLE bool SystemIsShutdown;  //!< Accessible from QJSEngine scripts.

private:
    // System shutdown and enable
    void          requestPower(bool enable);
    void          showSilentSystems(void);
    void          checkConnections(void);
    void          reconnectSystems(bool keepTrying);
    void          schedulePower(int ms);
    void          processPower(void);
    void          applyShutdown(void);
    void          applyRestore(void);
    void          resendShutdown(void);
    void          shutdownOutputs(QHash<Comms *, bool> &supplyOn);
    void          restoreOutputs(void);
    bool          readSupply(Comms *comms, QHash<Comms *, bool> &supplyOn);
    void          biasSystems(QList<Comms *> &systems);
    bool          powerPending(void);
    bool          quadCapturing(bool abort);
    bool          timingDownloading(void);
    bool          interruptScripts(const QObject *except);
    QObject      *scriptCaller(void);
    ControlPanel *topPanel(void);

    Comms   *FindCommPort(QString name, QList<Comms*> Systems);
    int     updateState = 0;
    int     updateIndex = 0;
    Ui::ControlPanel *ui;
    TCPserver *tcp;
    void    msDelay(int ms);
    void    loadConfig(QString fileName);
    bool    expandConfig(QString fileName, QByteArray *expanded, bool checkOnly = false);
    QStringList runningScripts(void);
    void    addPanelItem(const QStringList &fields, const CfgPlace &place, QWidget *container, const QObjectList &before);
    QString applicationFolder(void);
    void    wireDiscoveredDevice(Comms *comms);
    QMenu   *contextMenu2Dplot;
    QAction *Comments;
    QAction *SaveCP;
    QAction *ReloadCP;
    QAction *ShowPositions;
    QAction *GeneralHelp;
    QAction *MIPScommands;
    QAction *ScriptHelp;
    QAction *ThisHelp;
    QAction *OpenLogFile;
    QAction *CloseLogFile;
    QString HelpFile;
    QString LogFile;
    QString ControlPanelFile;
    int     cfgVersion = 1;                 //!< From CfgVersion in the cfg file, 1 if it has none.
    QList<CfgLine>   cfgLines;              //!< The expanded lines of a version 2 cfg, while it is loaded.
    QList<PanelItem> panelItems;            //!< What each line of a version 2 cfg made, for Show positions.
    PositionTool     *positionTool = nullptr;
    QString          panelTitle;            //!< Window title while Show positions is on.
    QString MIPSnames;
    QRandomGenerator generator;
    int              updateCount;

    QList<Define *>         Defines;
    QList<QTabWidget *>     Tabs;
    QList<QGroupBox *>      GroupBoxes;
    QList<ScriptButton *>   ScripButtons;
    QList<Cpanel *>         Cpanels;
    QList<TextLabel *>      TextLabels;
    QList<Table *>          Tables;
    QList<RFchannel *>      RFchans;
    QList<RFCchannel *>     RFCchans;
    QList<ADCchannel *>     ADCchans;
    QList<DACchannel *>     DACchans;
    QList<DCBchannel *>     DCBchans;
    QList<DCBoffset *>      DCBoffsets;
    QList<DCBenable *>      DCBenables;
    QList<DIOchannel *>     DIOchannels;
    QList<ESI *>            ESIchans;
    QList<ARBchannel *>     ARBchans;
    QList<RFamp *>          rfa;
    QList<Ccontrol *>       Ccontrols;
    QList<QStringList *>    CSVdata;
    QList<Plot *>           plots;
    Plot                    *activePlot = nullptr;
    QList<Device *>         devices;
    QList<CPbutton *>       CPbuttons;
    QList<ScriptString *>   scriptStr;
    QList<Script *>         scriptObj;
    QList<PlotData *>       plotData;
    ModBus                  *modbus;
    QList<ModChannel *>     ModChans;
    QList<TimingControl *>  TC;
    QList<Compressor  *>    comp;
    QList<StatusLight *>    sl;
    QList<TextMessage *>    tm;
    QList<QLabel *>         iBox;
    QList<Slider *>         Sliders;
    QList<extProcess *>     extProcs;
    ZmqReqRep               zmq;
    uint                    LogStartTime;
    int                     skipCount = 1;
    int                     LogPeriod;
    int                     UpdateHoldOff;
    int                     SerialWatchDog;
    bool                    UpdateStop;
    bool                    MIPScommsOpen = false;    //!< The MIPS comms dialog has the updates halted.
    bool                    isUpdating = false;
    bool                    closing = false;          //!< Set by stopScripts(), stops the update cycle.
    bool                    closeAbortSent = false;   //!< stopScripts() has aborted the QSCAN in progress.
    bool                    ShutdownFlag;             //!< A shutdown was asked for and is not done yet.
    bool                    RestoreFlag;              //!< The same for enable. A shutdown request clears it.
    bool                    shutdownByParent = false; //!< Child panel: shut down from the panel that opened it.
    QHash<Comms *, QStringList> unconfirmed;          //!< Shutdown commands of systems that did not answer.
    QList<Comms *>          suppliesOff;              //!< DC bias supplies turned off that no control here turns on again.
    QPointer<QMessageBox>   reconnectBox;             //!< The question to reconnect, while it is open.
    QString                 silentSystems;            //!< The message about systems that are lost or not answering.
    bool                    powerScheduled = false;   //!< processPower() is about to be called.
    bool                    powerWaiting = false;     //!< processPower() had to wait, powerWait is running.
    QElapsedTimer           powerWait;
    bool                    scriptsStopped = false;   //!< The shutdown in progress has stopped a script.
    QPointer<QObject>       powerCaller;              //!< The script engine that asked for the shutdown, if any.
    bool                    StartMIPScomms;
    bool                    firstCall = true;
    QString                 CommentText = "";
    Shutdown                *SD = nullptr;
    SaveLoad                *SL;
    MIPScomms               *mc;
    DCBiasGroups            *DCBgroups;
    QPushButton             *MIPScommsButton;
    QList<QPushButton *>    ARBcompressorButton;
    QPushButton             *scriptButton;
    ScriptingConsole        *scriptconsole;
    QUdpSocket              *udpSocket;
    Help                    *help;
    Help                    *comments;
    QMap<QString, QVariant> m_storage;

    // --- QSCAN (firmware resident QUAD m/z scan) capture state ---
    QUADscanReader           *qsReader = nullptr;
    QList<QVector<qint32> >  QUADscans;      //!< One entry per completed scan.
    QList<bool>              QUADcomplete;   //!< False if the matching scan aborted.
    QStringList              QUADmessages;   //!< frameError text from the last capture.
    Comms                    *QUADcomms = nullptr;
    bool                     QUADcapturing = false;

    QTimer                  *updateTimer;
    GAACEDiscovery          *m_discovery = nullptr;
    QTimer                  *m_discoveryTimer;

public slots:
    void pbSD(void);
    void pbSE(void);
    void pbSave(void);
    void pbLoad(void);
    void pbMIPScomms(void);
    void CloseMIPScomms(void);
    void scriptShutdown(void);
    void DCBgroupDisable(void);
    void DCBgroupEnable(void);
    void slotDataAcquired(QString filepath);
    void slotDataFileDefined(QString filepath);
    void pbScript(void);
    void popupHelp(QPoint);
    void slotComments(void);
    void slotCommentsFinished(void);
    void slotSaveCP(void);
    void slotReloadCP(void);
    void slotShowPositions(bool on);
    void slotGeneralHelp(void);
    void slotMIPScommands(void);
    void slotScriptHelp(void);
    void slotThisControlPanelHelp(void);
    void tcpCommand(void);
    void pbARBcompressor(void);
    void slotLogStatusBarMessage(QString);
    void slotOpenLogFile(void);
    void slotCloseLogFile(void);
    void slotCPselected(QString);
    void slotPlotDialogClosed(Plot *);
    void controlChange(QString);
    void slotExtProcessClosed(QString);
    void slotExternalProcessChange(QString);
    void onNewDeviceFound(const GAACEDeviceInfo &info);

    QString  Save(QString Filename);
    QString  Load(QString Filename);
    QString  GetLine(QString MIPSname);
    bool     SendString(QString MIPSname, QString message);
    bool     SendCommand(QString MIPSname, QString message);
    QString  SendMess(QString MIPSname, QString message);
    void     SystemEnable(void);
    void     SystemShutdown(void);
    bool     isShutDown(void);
    void     Acquire(QString filePath);
    bool     isAcquiring(void);
    void     DismissAcquire(void);
    void     statusMessage(QString message);
    void     popupMessage(QString message);
    bool     popupYesNoMessage(QString message);
    QString  popupUserInput(QString title, QString message);
    bool     sysUpdating(void);
    bool     UpdateHalted(bool stop);
    QString  SelectFile(QString fType, QString Title, QString Ext);
    int      ReadCSVfile(QString fileName, QString delimiter);
    QString  ReadCSVentry(int line, int entry);
    QString  Command(QString cmd);
    void     CreatePlot(QString Title, QString Yaxis, QString Xaxis, int NumPlots);
    void     PlotCommand(QString cmd);
    bool     isComms(void);
    QString  MakePathNameUnique(QString path);
    QString  GenerateUniqueFileName(void);
    QString  MakeFileNameUnique(QString fileName);
    QString  AppendToFile(QString fileName, QString record);
    QString  ReadFileLine(QString fileName, int line);
    QString  ReadFile(QString fileName);
    int      elapsedTime(bool init);
    QString  tcpSocket(QString cmd, QString arg1, QString arg2);
    void     setValue(const QString &key, const QVariant &value);
    QVariant getValue(const QString &key);
    bool     CreateProcess(QString name, QString program);
    QString  ZMQ(QString command);
    int      QuadScan(QString MIPSname, int module);
    int      QuadScanCount(void);
    QString  QuadScanPoints(int scan);
    bool     QuadScanComplete(int scan);
    QString  QuadScanMessages(void);
    void     QuadScanAbort(void);

protected:
    bool    eventFilter(QObject *obj, QEvent *event);
};

#endif // CONTROLPANEL_H
