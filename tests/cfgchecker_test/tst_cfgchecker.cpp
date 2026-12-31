// =============================================================================
// tst_cfgchecker.cpp
//
// Unit tests for CfgChecker: the checks on the commands of a version 2 cfg, and
// that its command table has every command loadConfig() knows.
//
// Copyright 2026 GAA Custom Electronics, LLC. All rights reserved.
// =============================================================================
#include "cfgchecker.h"

#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

class TestCfgChecker : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir dir;
    CfgChecker    x;

    QString write(const QString &name, const QString &text)
    {
        QString path = dir.path() + "/" + name;
        QFile f(path);
        if(!f.open(QIODevice::WriteOnly | QIODevice::Text)) qFatal("can't write %s", qPrintable(path));
        f.write(text.toUtf8());
        return path;
    }
    // The body starts on line 3
    bool run(const QString &body) { return x.check(write("main.cfg", "CfgVersion,2\nsize,600,400\n" + body)); }

private slots:
    void init()
    {
        x.systems   = QStringList({"QUAD", "MIPS-2"});
        x.appFolder = "";
    }

    void goodPanel()
    {
        write("child.cfg", "CfgVersion,2\nsize,100,100\nDCBchannel,CH1,QUAD,1,1,1\n");
        write("old.cfg", "Anything,goes\n");
        write("pic.png", "");
        write("go.txt", "");
        QVERIFY2(run(
            "Image,pic.png\nHelp,pic.png\nTab,Main,500,300,10,10,DC,RF\nTabSelect,Main,DC\nGroupBox,A,100,100,1,1\n"
            "DCBchannel,CH1,QUAD,1,10,28\nGroupBox,,100,100,1,1\nDCBchannel,CH2,QUAD,2,10,58\nGroupBoxEnd\nGroupBoxEnd\n"
            "GroupBox,B,100,100,1,1,50,50\nDCBchannel,CH1,MIPS-2,1,10,28\nGroupBoxEnd\nTabSelectEnd\nTabSelect,Main,RF\n"
            "RFchannel,CH1,QUAD,1,1,1\nTabSelectEnd\nDCBchannel,CH1,QUAD,1,1,1\n"
            "Ccontrol,Mode,QUAD,ComboBox,GRFMODE_1,SRFMODE_1,,,1,-1\nComboBoxList,MANUAL,AUTO\nDACchannel,DAC,QUAD,1,1,1\nShutdownValue,0\nCcontrol,YY,QUAD,LineEdit,GY,SY,,V,1,1\nShutdownValue,-2.5\nCcontrol,X,UI,LineEdit,,x,,V,1,1,String\n"
            "Ccontrol,Y,,CheckBox,,x,,,1,1\nADCchannel,ADC,QUAD,0,1,1,0.00244,-1e-3,V,%.1f\nDIOchannel,D,QUAD,A,1,1\nDIOchannel,E,QUAD,A,1,1,true\n"
            "ScriptButton,Go,S,1,1\nCallOnUpdate,TRUE\nScriptButton,Go 2,S,\"call(1,2)\",1,1\nScriptButton,Go 3,go.txt,1,1\nScriptObj,StartUp,S\n"
            "Script,S\nEndScript\nScript,10,20\nTIMING,T,QUAD,1,1\nAlwaysGenerate,YES\nAcquire,prog,Accumulations,TOFscans\n"
            "Cpanel,Child,child.cfg,1,1\nCpanel,Old,old.cfg,1,1\nSendCommand,QUAD,SDCB,1,5\nStep,0.1\nTextLabel,A,1,1,1\nTextLabel,A,1,1,1\n"),
            qPrintable(x.errors.join("\n")));
        QVERIFY2(x.warnings.isEmpty(), qPrintable(x.warnings.join("\n")));
    }

    void errors_data()
    {
        QTest::addColumn<QString>("body");
        QTest::addColumn<QString>("want");
        const char *t[][2] = {
            {"DCBchanel,CH1,QUAD,1,1,1", "3: unknown command DCBchanel"},
            {"DCBchannel,CH1,QUAD,1,1", "3: DCBchannel needs 6 fields, found 5"},
            {"DCBchannel,CH1,QUAD,1,1,1,1", "3: DCBchannel needs 6 fields, found 7"},
            {"ScriptObj,A", "3: ScriptObj needs 3 or 4 fields, found 2"},
            {"ADCchannel,A,QUAD,1,1", "3: ADCchannel needs 6 to 12 fields, found 5"},
            {"Tab,A,1,1,1,1", "3: Tab needs at least 7 fields, found 6"},
            {"GroupBox,A,1,1,1,1,1\nGroupBoxEnd", "3: GroupBox needs 6 or 8 fields, found 7"},
            {"GroupBox,A,1,1,1,1\nGroupBoxEnd,A", "4: GroupBoxEnd needs 1 field, found 2"},
            {"DCBchannel,CH1,QUAD,1,x,1", "3: field 5 of DCBchannel, \"x\", has to be a whole number"},
            {"DCBchannel,CH1,QUAD,1,${5/2},1", "3: field 5 of DCBchannel, \"2.5\", has to be a whole number, use round() or int()"},
            {"DCBchannel,CH1,QUAD,1,,1", "3: field 5 of DCBchannel, \"\", has to be a whole number"},
            {"Step,x", "3: field 2 of Step, \"x\", has to be a number"},
            {"Discover,maybe", "3: field 2 of Discover, \"maybe\", has to be TRUE or FALSE"},
            {"Timing,T,QUAD,1,1\nAlwaysGenerate,TRUE", "4: field 2 of AlwaysGenerate, \"TRUE\", has to be YES or NO"},
            {"Ccontrol,A,UI,Checkbox,,x,,,1,1", "3: \"Checkbox\" is not a Ccontrol type, use LineEdit, CheckBox, Button, ComboBox"},
            {"ComboBoxList,a", "3: ComboBoxList has to follow a ComboBox Ccontrol"},
            {"Ccontrol,A,UI,ComboBox,,x,,,1,1\nCcontrol,B,UI,Button,,x,,,1,1\nComboBoxList,a", "5: ComboBoxList has to follow a ComboBox Ccontrol"},
            {"ShutdownValue,0", "3: ShutdownValue has to follow a DACchannel, or a LineEdit Ccontrol with a set command"},
            {"DACchannel,D,QUAD,1,1,1\nCcontrol,A,QUAD,LineEdit,,,GX,,1,1\nShutdownValue,0", "5: ShutdownValue has to follow a DACchannel, or a LineEdit Ccontrol with a set command"},
            {"DACchannel,D,QUAD,1,1,1\nShutdownValue,off", "4: field 2 of ShutdownValue, \"off\", has to be a number"},
            {"EventControl,A,B,1,1", "3: EventControl needs a Timing command before it"},
            {"CallOnStart,TRUE", "3: CallOnStart needs a ScriptButton command before it"},
            {"size,1,1", "3: size is used more than once"},
            {"GroupBox,A,1,1,1,1", "3: GroupBox is not closed"},
            {"GroupBoxEnd", "3: GroupBoxEnd without GroupBox"},
            {"Tab,M,1,1,1,1,P\nTabSelect,M,P", "4: TabSelect is not closed"},
            {"TabSelectEnd", "3: TabSelectEnd without TabSelect"},
            {"Tab,M,1,1,1,1,P\nTabSelect,M,P\nGroupBox,A,1,1,1,1\nTabSelectEnd", "5: GroupBox is not closed"},
            {"TabSelect,M,P\nTabSelectEnd", "3: there is no Tab M above this line"},
            {"Tab,M,1,1,1,1,P\nTabSelect,M,Q\nTabSelectEnd", "4: Tab M has no page Q"},
            {"Cpanel,A,nope.cfg,1,1", "3: child panel file not found: nope.cfg"},
            {"Cpanel,A,main.cfg,1,1", "3: the child panel main.cfg opens itself"},
            {"DCBchannel,A,QUAD,1,1,1\nSlider,A,H,0,1,1,1,1", "4: the name A is already used at main.cfg line 3"},
            {"For,N,1,3\nTextMessage,A,1,1\nEndFor", "4: the name A is already used at main.cfg line 4"},
            {"DCBchannel,\"A,b\",QUAD,1,1,1", "3: the name \"A,b\" can't have a comma or = in it"},
            {"GroupBox,A=b,1,1,1,1\nGroupBoxEnd", "3: the name \"A=b\" can't have a comma or = in it"},
            {"Tab,M,1,1,1,1,P,\"Q,R\"", "3: the name \"Q,R\" can't have a comma or = in it"},
            {"ScriptObj,A,S\nScriptObj,A,S\nScript,S\nEndScript", "4: the name A is already used at main.cfg line 3"},
            {"DCBchannel,CH1,QUAD,1,${X},1", "3: X is not defined"},
        };
        for(auto &r : t) QTest::newRow(r[0]) << r[0] << QString("main.cfg line ") + r[1];
    }
    void errors()
    {
        QFETCH(QString, body);
        QFETCH(QString, want);
        QVERIFY(!run(body));
        QCOMPARE(x.errors, QStringList(want));
    }

    void namesInContainers()
    {
        run("GroupBox,G,1,1,1,1\nTextMessage,A,1,1\nGroupBoxEnd\nGroupBox,G,1,1,1,1\nTextMessage,A,1,1\nGroupBoxEnd");
        QCOMPARE(x.errors, QStringList("main.cfg line 7: the name G.A is already used at main.cfg line 4"));
    }
    void sizeMissing()
    {
        QVERIFY(!x.check(write("a.cfg", "CfgVersion,2\nTextLabel,a,1,1,1\n")));
        QCOMPARE(x.errors, QStringList("a.cfg: the size command is missing"));
    }
    void manyErrors()
    {
        run("For,N,1,80\nTextLabel,a,${N}.5,1,1\nEndFor");
        QCOMPARE(int(x.errors.count()), CfgExpander::maxMessages + 1);
    }
    void children()
    {
        write("c1.cfg", "CfgVersion,2\nsize,1,1\nCpanel,B,c2.cfg,1,1\n");
        write("c2.cfg", "CfgVersion,2\nsize,1,1\nTextLabel,x\n");
        QVERIFY(!run("Cpanel,A,c1.cfg,1,1"));
        QCOMPARE(x.errors, QStringList("c2.cfg line 3: TextLabel needs 5 fields, found 2"));
        QCOMPARE(int(x.expander.lines.count()), 2);      // the main panel's, not the child's
        write("c2.cfg", "CfgVersion,2\nsize,1,1\nCpanel,A,c1.cfg,1,1\n");
        QVERIFY(!run("Cpanel,A,c1.cfg,1,1"));
        QCOMPARE(x.errors, QStringList("c2.cfg line 3: the child panel c1.cfg opens itself"));
        write("c1.cfg", "CfgVersion,9\n");
        QVERIFY(!run("Cpanel,A,c1.cfg,1,1"));
        QCOMPARE(int(x.errors.count()), 1);
    }
    void warnings()
    {
        QVERIFY(run("DCBchannel,A,QUDA,1,1,1\nDCBchannel,B,QUDA,1,1,1\nCcontrol,C,Scan,Button,,,,,1,1\nDCBchannel,D,UI,1,1,1\n"
                    "Help,no.txt\nScriptButton,G,Nope,1,1\nScript,S\nEndScript\nScript,S\nEndScript"));
        QCOMPARE(x.warnings, QStringList({
            "main.cfg line 11: Script S is defined more than once, the last one is used",
            "main.cfg line 7: file not found: no.txt",
            "main.cfg line 8: there is no Script or script file Nope",
            "main.cfg line 3: \"QUDA\" is not connected (used by 2 commands)",
            "main.cfg line 5: \"Scan\" is not connected",
            "main.cfg line 6: \"UI\" is not connected",
            "Connected MIPS systems: QUAD, MIPS-2. For a control without hardware use UI as the system name."}));
    }
    void nothingConnected()
    {
        x.systems.clear();
        QVERIFY(run("DCBchannel,A,QUAD,1,1,1"));
        QCOMPARE(x.warnings, QStringList({"main.cfg line 3: \"QUAD\" is not connected",
            "Connected MIPS systems: none. For a control without hardware use UI as the system name."}));
    }
    void appFolder()
    {
        QTemporaryDir app;
        QFile f(app.path() + "/shared.cfg");
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("TextLabel,a,1,1,1\n");
        f.close();
        QVERIFY(!run("Include,shared.cfg"));
        x.appFolder = app.path();
        QVERIFY(run("Include,shared.cfg\nHelp,shared.cfg"));
        QVERIFY(x.warnings.isEmpty());
    }

    // A command added to loadConfig() has to be added to the table too
    void tableHasEveryCommand()
    {
        QFile f(QFINDTESTDATA("../../controlpanel.cpp"));
        QVERIFY(f.open(QIODevice::ReadOnly | QIODevice::Text));
        QString code = QString::fromUtf8(f.readAll());
        int from = code.indexOf("void ControlPanel::loadConfig("), to = code.indexOf("void ControlPanel::onNewDeviceFound(");
        QVERIFY(from > 0 && to > from);
        code = code.mid(from, to - from);
        QRegularExpression re("resList\\[0\\]\\.toUpper\\(\\) == \"([A-Z]+)\"");
        QStringList language = {"OPTIONS", "NEXT", "DEFINE", "SUBROUTINE", "CALL", "ENDSUBROUTINE", "SCRIPT"};
        QSet<QString> found;
        auto it = re.globalMatch(code);
        while(it.hasNext()) found.insert(it.next().captured(1));
        QVERIFY(found.count() > 50);
        foreach(const QString &cmd, found)
        {
            if(language.contains(cmd)) continue;
            run(cmd);
            QVERIFY2(!x.errors.join("").contains("unknown command"), qPrintable(cmd));
        }
    }
};

QTEST_GUILESS_MAIN(TestCfgChecker)
#include "tst_cfgchecker.moc"
