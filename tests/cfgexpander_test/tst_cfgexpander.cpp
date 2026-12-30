// =============================================================================
// tst_cfgexpander.cpp
//
// Unit tests for CfgExpander: every rule of the cfg version 2 language and every
// error it reports. Files are written to a temporary folder; no MIPS is needed.
//
// Copyright 2026 GAA Custom Electronics, LLC. All rights reserved.
// =============================================================================
#include "cfgexpander.h"

#include <QElapsedTimer>
#include <QJSEngine>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QtTest>

class TestCfgExpander : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir dir;
    CfgExpander   x;

    QString write(const QString &name, const QString &text)
    {
        QString path = dir.path() + "/" + name;
        QDir().mkpath(QFileInfo(path).path());
        QFile f(path);
        if(!f.open(QIODevice::WriteOnly | QIODevice::Text)) qFatal("can't write %s", qPrintable(path));
        f.write(text.toUtf8());
        return path;
    }
    // Expands a cfg body (CfgVersion is line 1) and returns the commands joined by |
    QString run(const QString &body)
    {
        x.expand(write("main.cfg", "CfgVersion,2\n" + body));
        QStringList res;
        foreach(const CfgLine &l, x.lines) res << l.text;
        return res.join("|");
    }
    QString value(const QString &expression)
    {
        QString res = run("T," + expression);
        return x.errors.isEmpty() ? res.mid(2) : "error: " + x.errors.join("; ");
    }

private slots:
    void init() { x.searchFolders.clear(); }

    // ---- fields ----
    void fields_data()
    {
        QTest::addColumn<QString>("line");
        QTest::addColumn<QStringList>("want");
        QTest::newRow("plain")        << "a,b,c" << QStringList{"a", "b", "c"};
        QTest::newRow("spaces")       << "  a , b c ,d " << QStringList{"a", "b c", "d"};
        QTest::newRow("empty fields") << "a,,b," << QStringList{"a", "", "b", ""};
        QTest::newRow("quoted")       << "a,\"b,c\",d" << QStringList{"a", "b,c", "d"};
        QTest::newRow("two quoted")   << "a,\"b,c\" , \"d,e\"" << QStringList{"a", "b,c", "d,e"};
        QTest::newRow("quote mark")   << "a,\"say \"\"hi\"\"\"" << QStringList{"a", "say \"hi\""};
        QTest::newRow("quote inside") << "a,3.5\" disk,b" << QStringList{"a", "3.5\" disk", "b"};
        QTest::newRow("expression")   << "a,${min(1,2)},b" << QStringList{"a", "${min(1,2)}", "b"};
        QTest::newRow("text in expr") << "a,${X == \"a,}b\"},b" << QStringList{"a", "${X == \"a,}b\"}", "b"};
        QTest::newRow("literal")      << "a,$${x,b" << QStringList{"a", "$${x", "b"};
        QTest::newRow("not closed")   << "a,\"b" << QStringList{};
        QTest::newRow("after quote")  << "a,\"b\"c" << QStringList{};
        QTest::newRow("no brace")     << "a,${b" << QStringList{};
    }
    void fields()
    {
        QFETCH(QString, line);
        QFETCH(QStringList, want);
        QCOMPARE(CfgExpander::splitFields(line), want);
    }
    void joinIsReverseOfSplit()
    {
        QStringList f = {"a", "", "b,c", "say \"hi\"", " x ", "${x", "$${y", "\"", "3.5\""};
        QCOMPARE(CfgExpander::splitFields(CfgExpander::joinFields(f)), f);
        QCOMPARE(CfgExpander::joinFields({"DCBchannel", "CH 1", "MIPS", "1"}), QString("DCBchannel,CH 1,MIPS,1"));
    }

    // ---- CfgVersion ----
    void version_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<int>("want");
        QTest::newRow("version 2")     << "CfgVersion,2\nsize,1,1\n" << 2;
        QTest::newRow("after comment") << "# note\n\n  cfgversion , 2\n" << 2;
        QTest::newRow("none")          << "size,1,1\nCfgVersion,2\n" << 1;
        QTest::newRow("empty")         << "" << 1;
        QTest::newRow("later version") << "CfgVersion,3\n" << 3;
        QTest::newRow("no number")     << "CfgVersion\n" << -1;
        QTest::newRow("text")          << "CfgVersion,two\n" << -1;
    }
    void version()
    {
        QFETCH(QString, text);
        QFETCH(int, want);
        QCOMPARE(CfgExpander::fileVersion(write("v.cfg", text)), want);
    }
    void plainCommandsPassThrough()
    {
        QCOMPARE(run("# comment\n\n  size,860,520\nTextLabel, V ,11,1,2\nScriptButton,Go,S,\"call(1,2)\",5,6\n"),
                 QString("size,860,520|TextLabel,V,11,1,2|ScriptButton,Go,S,\"call(1,2)\",5,6"));
        QVERIFY(x.errors.isEmpty());
        QCOMPARE(x.lines[0].place.line, 4);
    }

    // ---- Define and math ----
    void define()
    {
        QCOMPARE(run("Define,BD,1\nC,GRFMODE_${BD},BD,${ BD }"), QString("C,GRFMODE_1,BD,1"));
        QCOMPARE(run("Define,A,MIPS-A\nDefine,B,${A}\nT,${B}"), QString("T,MIPS-A"));
        QCOMPARE(run("Define,Y,10\nT,${Y}\nDefine,Y,${Y+25}\nT,${Y}"), QString("T,10|T,35"));
        QCOMPARE(run("Define,A,x\nDefine,B,y\nT,${A}${B},${A}-${B}"), QString("T,xy,x-y"));
        QCOMPARE(run("Define,E,\nT,[${E}]"), QString("T,[]"));
        QCOMPARE(run("Define,V,12\nT,V,v"), QString("T,V,v"));
        QCOMPARE(run("Define,F,\"call(${1+1},3)\"\nT,${F}"), QString("T,\"call(2,3)\""));
        QCOMPARE(run("T,$${x},$5"), QString("T,\"${x}\",$5"));
        QVERIFY(x.errors.isEmpty());
    }
    void textIsKept()
    {
        QCOMPARE(run("Define,A,0.36621\nDefine,B,007\nDefine,C,1.50\nT,${A},${B},${C}"), QString("T,0.36621,007,1.50"));
    }
    void math_data()
    {
        QTest::addColumn<QString>("in");
        QTest::addColumn<QString>("want");
        const char *t[][2] = {
            {"${1+2*3}", "7"}, {"${(1+2)*3}", "9"}, {"${10-4-3}", "3"}, {"${5/2}", "2.5"}, {"${6/2}", "3"},
            {"${17%5}", "2"}, {"${-3+1}", "-2"}, {"${2*-3}", "-6"}, {"${- -3}", "3"}, {"${28+30*(8-1)}", "238"},
            {"${0.1+0.2}", "0.3"}, {"${1/3}", "0.3333333333"}, {"${1/100000}", "0.00001"}, {"${1/3000000}", "0.0000003333333333"},
            {"${1000000*1500}", "1500000000"}, {"${1e3+1}", "1001"}, {"${.5*2}", "1"}, {"${0*-1}", "0"},
            {"${int(2.7)}", "2"}, {"${int(-2.7)}", "-2"}, {"${int(0.29*100)}", "29"}, {"${round(2.5)}", "3"},
            {"${round(2.4)}", "2"}, {"${round(-2.5)}", "-3"}, {"${abs(-4)}", "4"}, {"${min(3,1,2)}", "1"}, {"${max(3,1+4)}", "5"},
            {"${1 == 1}", "1"}, {"${1 != 1}", "0"}, {"${0.1+0.2 == 0.3}", "1"}, {"${2 < 10}", "1"}, {"${2 >= 2}", "1"},
            {"${3 <= 2}", "0"}, {"${3 > 2}", "1"}, {"${1 && 0}", "0"}, {"${1 || 0}", "1"}, {"${!1}", "0"}, {"${!0 && 1}", "1"},
            {"${1 < 2 == 1}", "1"}, {"${0 || 1 && 0}", "0"}, {"${\"a\" == \"a\"}", "1"}, {"${\"a\" == \"A\"}", "0"}, {"${\"2\" == 2.0}", "1"},
        };
        for(auto &r : t) QTest::newRow(r[0]) << r[0] << r[1];
    }
    void math()
    {
        QFETCH(QString, in);
        QFETCH(QString, want);
        QCOMPARE(value(in), want);
    }

    // ---- If ----
    void ifElse()
    {
        QString cfg = "If,${N > 8}\nT,many\nElseIf,${N == 8}\nT,eight\nElse\nT,few\nEndIf\nT,end\n";
        QCOMPARE(run("Define,N,9\n" + cfg), QString("T,many|T,end"));
        QCOMPARE(run("Define,N,8\n" + cfg), QString("T,eight|T,end"));
        QCOMPARE(run("Define,N,1\n" + cfg), QString("T,few|T,end"));
        QCOMPARE(run("If,0\nT,a\nEndIf\nT,b"), QString("T,b"));
        QCOMPARE(run("Define,ON,TRUE\nIf,${ON}\nT,a\nEndIf\nIf,${!ON}\nT,b\nEndIf"), QString("T,a"));
        QCOMPARE(run("Define,D,COUNT\nIf,${D == \"COUNT\"}\nIf,0\nT,x\nElse\nT,y\nEndIf\nElse\nT,z\nEndIf"), QString("T,y"));
        QVERIFY(x.errors.isEmpty());
    }
    void definedAndShortCircuit()
    {
        QCOMPARE(run("If,${!defined(DY)}\nDefine,DY,30\nEndIf\nT,${DY}"), QString("T,30"));
        QCOMPARE(run("Define,DY,5\nIf,${!defined(DY)}\nDefine,DY,30\nEndIf\nT,${DY}"), QString("T,5"));
        QCOMPARE(run("T,${defined(N) && N > 3},${!defined(N) || N > 3}"), QString("T,0,1"));
        QVERIFY(x.errors.isEmpty());
        // The branch not taken is not evaluated
        QCOMPARE(run("If,0\nT,${NOPE}\nEndIf"), QString(""));
        QVERIFY(x.errors.isEmpty());
    }

    // ---- For and ForEach ----
    void loops()
    {
        QCOMPARE(run("For,N,1,3\nT,CH${N},${28+30*(N-1)},${INDEX}\nEndFor"), QString("T,CH1,28,0|T,CH2,58,1|T,CH3,88,2"));
        QCOMPARE(run("For,V,0,1,0.25\nT,${V}\nEndFor"), QString("T,0|T,0.25|T,0.5|T,0.75|T,1"));
        QCOMPARE(run("For,V,0,0.3,0.1\nT,${V}\nEndFor"), QString("T,0|T,0.1|T,0.2|T,0.3"));
        QCOMPARE(run("For,V,3,1,-1\nT,${V}\nEndFor"), QString("T,3|T,2|T,1"));
        QCOMPARE(run("For,V,1,0\nT,${V}\nEndFor\nT,end"), QString("T,end"));
        QCOMPARE(run("Define,N,2\nFor,I,1,${N}\nT,${I}\nEndFor"), QString("T,1|T,2"));
        QCOMPARE(run("ForEach,L,A,B,C\nT,DIO ${L},${300+25*INDEX}\nEndFor"), QString("T,DIO A,300|T,DIO B,325|T,DIO C,350"));
        QCOMPARE(run("Define,P,\"A, B\"\nForEach,L,${P},C\nT,${L}\nEndFor"), QString("T,A|T,B|T,C"));
        QVERIFY(x.errors.isEmpty());
    }
    void nestedLoops()
    {
        QCOMPARE(run("ForEach,B,a,b\nFor,N,1,2\nIf,${!(B == \"a\" && N == 2)}\nT,${B}${N},${INDEX}\nEndIf\nEndFor\nT,${INDEX}\nEndFor"),
                 QString("T,a1,0|T,0|T,b1,0|T,b2,1|T,1"));
        // A name is free again after its loop, and a Define inside one lasts
        QCOMPARE(run("For,N,1,2\nDefine,LAST,${N}\nEndFor\nFor,N,5,5\nT,${N},${LAST}\nEndFor"), QString("T,5,2"));
        QVERIFY(x.errors.isEmpty());
    }

    // ---- Subroutine and Call ----
    void subroutines()
    {
        QCOMPARE(run("Define,SYS,QUAD\nSubroutine,Row, NAME, Y\nD,${NAME},${SYS},${Y}\nEndSubroutine\nCall,Row,CH1,30\nCall,Row,CH2,${30+30}"),
                 QString("D,CH1,QUAD,30|D,CH2,QUAD,60"));
        QCOMPARE(run("Subroutine,R,A\nT,one ${A}\nEndSubroutine\nSubroutine,R,A,B\nT,two ${A}${B}\nEndSubroutine\nCall,R,x\nCall,R,x,y"),
                 QString("T,one x|T,two xy"));
        QCOMPARE(run("Subroutine,IN,N\nT,in ${N}\nEndSubroutine\nSubroutine,OUT,M\nCall,IN,${M}1\nT,out ${M}\nEndSubroutine\nCall,OUT,a\nT,end"),
                 QString("T,in a1|T,out a|T,end"));
        QCOMPARE(run("Subroutine,Down,N\nT,${N}\nIf,${N > 1}\nCall,Down,${N-1}\nEndIf\nEndSubroutine\nCall,Down,3"), QString("T,3|T,2|T,1"));
        QCOMPARE(run("Subroutine,S,L\nT,${L}\nEndSubroutine\nCall,S,\"a,b\""), QString("T,\"a,b\""));
        QVERIFY(x.errors.isEmpty());
    }
    void subroutineNames()
    {
        // Its own defines and parameters end with it, and don't change the file's
        QCOMPARE(run("Define,X,1\nSubroutine,S\nDefine,X,2\nT,${X}\nEndSubroutine\nCall,S\nT,${X}"), QString("T,2|T,1"));
        QVERIFY(x.errors.isEmpty());
        // It sees the file's defines as they are when it is called
        QCOMPARE(run("Subroutine,S\nT,${X}\nEndSubroutine\nDefine,X,1\nCall,S\nDefine,X,2\nCall,S"), QString("T,1|T,2"));
        QVERIFY(x.errors.isEmpty());
        // but not the names of the subroutine or loop that calls it
        run("Subroutine,A\nT,${P}\nEndSubroutine\nSubroutine,B,P\nCall,A\nEndSubroutine\nCall,B,1");
        QCOMPARE(x.errors, QStringList("main.cfg line 3, called from main.cfg line 6, called from main.cfg line 8: P is not defined"));
        run("Subroutine,A\nT,${N}\nEndSubroutine\nFor,N,1,2\nCall,A\nEndFor");
        QCOMPARE(x.errors, QStringList("main.cfg line 3, called from main.cfg line 6: N is not defined"));
    }

    // ---- List ----
    void lists()
    {
        QString l = "List,LENS,Entrance,Lens 1,\"Exit, last\"\n";
        QCOMPARE(run(l + "T,${LENS[1]},${LENS[1+1]},x${LENS[ 3 ]}"), QString("T,Entrance,Lens 1,\"xExit, last\""));
        QCOMPARE(run(l + "T,${count(LENS)},${count( LENS )*2},${LENS[count(LENS)-1]}"), QString("T,3,6,Lens 1"));
        QCOMPARE(run("Define,SYS,QUAD\nList,LENS,Entrance,Lens 1,Exit\nFor,N,1,${count(LENS)}\nD,${LENS[N]},${SYS},${N},10,${28+30*(N-1)}\nEndFor"),
                 QString("D,Entrance,QUAD,1,10,28|D,Lens 1,QUAD,2,10,58|D,Exit,QUAD,3,10,88"));
        QCOMPARE(run("List,NAME,a,b\nList,CHAN,5,12\nFor,N,1,2\nD,${NAME[N]},${CHAN[N]},${CHAN[N]+1}\nEndFor"), QString("D,a,5,6|D,b,12,13"));
        QCOMPARE(run("List,A,x,y\nIf,${A[1] == \"x\" && A[2] != \"x\"}\nT,yes\nEndIf"), QString("T,yes"));
        QCOMPARE(run("List,A,007,1.50\nT,${A[1]},${A[2]}"), QString("T,007,1.50"));
        QVERIFY2(x.errors.isEmpty(), qPrintable(x.errors.join("\n")));
    }
    void wholeLists()
    {
        QCOMPARE(run("List,G,1,2,4\nComboBoxList,${G}\nTab,T,1,2,3,4,${G},last"), QString("ComboBoxList,1,2,4|Tab,T,1,2,3,4,1,2,4,last"));
        // ForEach keeps an item with a comma in one piece
        QCOMPARE(run("List,L,a,\"b,c\"\nForEach,X,${L},d\nT,${X},${INDEX}\nEndFor"), QString("T,a,0|T,\"b,c\",1|T,d,2"));
        QCOMPARE(run("List,A,1,2\nList,B,0,${A},3\nT,${count(B)}\nComboBoxList,${B}"), QString("T,4|ComboBoxList,0,1,2,3"));
        // to a subroutine, as one value
        QCOMPARE(run("List,A,x,y\nSubroutine,S,L,Y\nT,${count(L)},${L[2]},${Y}\nEndSubroutine\nCall,S,${A},7"), QString("T,2,y,7"));
        QVERIFY2(x.errors.isEmpty(), qPrintable(x.errors.join("\n")));
    }
    void listAdd()
    {
        QCOMPARE(run("List,A\nListAdd,A,x\nIf,1\nListAdd,A,y,z\nEndIf\nT,${count(A)},${A[3]}"), QString("T,3,z"));
        QCOMPARE(run("List,A\nForEach,X,${A}\nT,${X}\nEndFor\nT,${count(A)}"), QString("T,0"));
        QCOMPARE(run("List,A,1\nList,A,2\nT,${count(A)},${A[1]}"), QString("T,1,2"));
        // A subroutine works on its own copy
        QCOMPARE(run("List,A,x\nSubroutine,S\nListAdd,A,y\nT,${count(A)}\nEndSubroutine\nCall,S\nT,${count(A)}"), QString("T,2|T,1"));
        QVERIFY2(x.errors.isEmpty(), qPrintable(x.errors.join("\n")));
        run("List,A,1,2\nFor,N,1,100\nListAdd,A,${A}\nEndFor");
        QCOMPARE(int(x.errors.count()), 1);
        QVERIFY(x.errors[0].endsWith("a list can't have more than 5000 items"));
    }
    void listInScript()
    {
        run("List,A,x,5,007x\nList,E\nScript,S\nEndScript");
        QString fun = x.lines[x.lines.count() - 2].text;
        QJSEngine js;
        QCOMPARE(js.evaluate("var a = cfg('A'); a.length + a[0] + (a[1] + 1) + a[2] + cfg('E').length\n" + fun).toString(), QString("3x6007x0"));
    }

    // ---- Include ----
    void includes()
    {
        write("inc/common.cfg", "CfgVersion,2\nDefine,SYS,QUAD\nInclude,more.cfg\n");
        write("inc/more.cfg", "# no CfgVersion\nSubroutine,Row,N\nD,${N},${SYS}\nEndSubroutine\n");
        QCOMPARE(run("Include,inc/common.cfg\nCall,Row,CH1\nInclude,inc/common.cfg"), QString("D,CH1,QUAD"));
        QVERIFY2(x.errors.isEmpty(), qPrintable(x.errors.join("\n")));
        QCOMPARE(QFileInfo(x.lines[0].place.file).fileName(), QString("more.cfg"));
        QCOMPARE(x.lines[0].place.toString(), QString("more.cfg line 3, called from main.cfg line 3"));
        // full path, file next to the main cfg, search folder
        QCOMPARE(run("Include," + dir.path() + "/inc/more.cfg\nDefine,SYS,a\nCall,Row,x"), QString("D,x,a"));
        write("beside.cfg", "T,beside\n");
        write("inc/up.cfg", "Include,beside.cfg\n");
        QCOMPARE(run("Include,inc/up.cfg"), QString("T,beside"));
        write("app/shared.cfg", "T,app\n");
        x.searchFolders = QStringList(dir.path() + "/app");
        QCOMPARE(run("Include,shared.cfg"), QString("T,app"));
        // in a condition and in a loop
        QCOMPARE(run("If,0\nInclude,missing.cfg\nElse\nFor,N,1,2\nInclude,beside.cfg\nEndFor\nEndIf"), QString("T,beside|T,beside"));
        QVERIFY(x.errors.isEmpty());
    }

    // ---- Scripts ----
    void scripts()
    {
        run("Define,SYS,QUAD\nDefine,N,5\nDefine,QUOTE,\"it's \"\"x\"\"\"\nDefine,ID,12345678901234567890\nDefine,N,6\n"
            "Script,S\n  # not a comment, ${SYS} $\n\n  var a = `${1+1}`;\nEndScript\nScript,10,20\nT,after");
        QVERIFY(x.errors.isEmpty());
        QCOMPARE(x.lines[0].text, QString("Script,S"));
        QCOMPARE(x.lines[1].text, QString("  # not a comment, ${SYS} $"));
        QCOMPARE(x.lines[3].text, QString("  var a = `${1+1}`;"));
        QCOMPARE(x.lines[4].text, QString("EndScript"));
        QCOMPARE(x.lines[5].text, QString("Script,10,20"));
        QCOMPARE(x.lines[6].text, QString("T,after"));
        QCOMPARE(x.lines[7].text, QString("Script,Common"));
        QCOMPARE(x.lines[9].text, QString("EndScript"));
        QCOMPARE(int(x.lines.count()), 10);
        QString fun = x.lines[8].text;
        QJSEngine js;
        QCOMPARE(js.evaluate("cfg('SYS') + 1\n" + fun).toString(), QString("QUAD1"));
        QCOMPARE(js.evaluate("cfg('N') + 1\n" + fun).toInt(), 7);
        QCOMPARE(js.evaluate("cfg('QUOTE')\n" + fun).toString(), QString("it's \"x\""));
        QCOMPARE(js.evaluate("cfg('ID')\n" + fun).toString(), QString("12345678901234567890"));
        QVERIFY(js.evaluate("cfg('NOPE')\n" + fun).isError());
        QVERIFY(js.evaluate("cfg('toString')\n" + fun).isError());
        // A script that is one function expression still gives the function
        QCOMPARE(js.evaluate("(\nfunction(v) { return v + cfg('SYS'); }\n)\n" + fun).call({QJSValue("a")}).toString(), QString("aQUAD"));
    }
    void noScriptNoCommonBlock()
    {
        QCOMPARE(run("Define,A,1\nT,x"), QString("T,x"));
    }
    void scriptInCondition()
    {
        QString s = run("If,0\nScript,A\nEndIf\nEndScript\nElse\nScript,B${1+1}\nx\nEndScript\nEndIf");
        QVERIFY2(x.errors.isEmpty(), qPrintable(x.errors.join("\n")));
        QVERIFY(s.startsWith("Script,B2|x|EndScript|"));
    }

    // ---- errors ----
    void errors_data()
    {
        QTest::addColumn<QString>("body");
        QTest::addColumn<QString>("want");
        const char *t[][2] = {
            {"T,${NOPE}", "line 2: NOPE is not defined"},
            {"T,${1+}", "line 2: something is missing at the end of ${1+}"},
            {"T,${}", "line 2: ${} is empty"},
            {"T,${1 2}", "line 2: unexpected \"2\" in ${1 2}"},
            {"T,${(1}", "line 2: missing ) in ${(1}"},
            {"T,${1/0}", "line 2: division by zero in ${1/0}"},
            {"T,${5%0}", "line 2: division by zero in ${5%0}"},
            {"Define,A,x\nT,${A+1}", "line 3: \"x\" is not a number in ${A+1}"},
            {"T,${\"a\" < 2}", "line 2: \"a\" is not a number in ${\"a\" < 2}"},
            {"T,${foo(1)}", "line 2: unknown function foo()"},
            {"T,${round(1,2)}", "line 2: round() needs 1 value"},
            {"T,${min(1)}", "line 2: min() needs at least 2 values"},
            {"T,${defined(1)}", "line 2: defined() needs a name in ${defined(1)}"},
            {"T,${INDEX}", "line 2: INDEX can only be used inside a loop"},
            {"T,\"abc", "line 2: missing closing quote"},
            {"T,\"a\"b", "line 2: text after a closing quote"},
            {"T,${a", "line 2: missing } after ${"},
            {"Define,A,1,2", "line 2: Define needs a name and one value, put a value with commas in double quotes"},
            {"Define,1A,2", "line 2: \"1A\" can't be used as a name"},
            {"Define,INDEX,2", "line 2: INDEX is a reserved name"},
            {"If,${1}\nT,a", "line 2: If is not closed"},
            {"For,N,1,2\nT,a", "line 2: For is not closed"},
            {"ForEach,N,1,2\nT,a", "line 2: ForEach is not closed"},
            {"Subroutine,A\nT,a", "line 2: Subroutine is not closed"},
            {"Script,A\nT,a", "line 2: Script is not closed"},
            {"For,N,1,2\nIf,1\nEndFor", "line 3: If is not closed"},
            {"EndIf", "line 2: EndIf without If"},
            {"Else", "line 2: Else without If"},
            {"EndFor", "line 2: EndFor without For"},
            {"EndSubroutine", "line 2: EndSubroutine without Subroutine"},
            {"If,1\nElse\nElse\nEndIf", "line 4: Else after Else"},
            {"If,maybe\nEndIf", "line 2: \"maybe\" is not true or false"},
            {"If\nEndIf", "line 2: If needs one condition, such as If,${N > 1}"},
            {"For,N,1\nEndFor", "line 2: For needs a name, start, end and an optional step"},
            {"For,N,a,2\nEndFor", "line 2: For needs numbers for start, end and step"},
            {"For,N,1,2,0\nEndFor", "line 2: the step of a For can't be 0"},
            {"ForEach,N\nEndFor", "line 2: ForEach needs a name and at least one item"},
            {"Define,N,1\nFor,N,1,2\nEndFor", "line 3: N is already defined, use another name for the loop"},
            {"For,N,1,2\nFor,N,1,2\nEndFor\nEndFor", "line 3: N is already defined, use another name for the loop"},
            {"For,N,1,2\nDefine,N,5\nEndFor", "line 3: N is the name of a loop"},
            {"Call,X,1", "line 2: there is no Subroutine X above this line"},
            {"Call,X\nSubroutine,X\nEndSubroutine", "line 2: there is no Subroutine X above this line"},
            {"Subroutine,X,A\nEndSubroutine\nCall,X", "line 4: Subroutine X needs 1 values, found 0"},
            {"Subroutine,X,A\nEndSubroutine\nSubroutine,X,B\nEndSubroutine", "line 4: Subroutine X with 1 parameters is already defined"},
            {"Subroutine,X,A,A\nEndSubroutine", "line 2: parameter A is used twice"},
            {"Subroutine,X,1\nEndSubroutine", "line 2: \"1\" can't be used as a name"},
            {"Subroutine,X\nSubroutine,Y\nEndSubroutine\nEndSubroutine", "line 3: a Subroutine can't be defined inside another one"},
            {"Include,nope.cfg", "line 2: Include file not found: nope.cfg"},
            {"Include", "line 2: Include needs a file name"},
            {"Include,main.cfg", "line 2: main.cfg includes itself"},
            {"List,A,x,y\nT,${A[3]}", "line 3: A has 2 items, there is no item 3"},
            {"List,A,x\nT,${A[0]}", "line 3: A has 1 item, there is no item 0"},
            {"List,A,x,y\nT,${A[1.5]}", "line 3: the item number 1.5 of A is not a whole number"},
            {"List,A,x,y\nT,${A[\"z\"]}", "line 3: \"z\" is not a number in ${A[\"z\"]}"},
            {"List,A,x,y\nT,${A[1}", "line 3: missing ] in ${A[1}"},
            {"List,A,x,y\nT,a${A}", "line 3: A is a list, use one item of it, such as A[1]"},
            {"List,A,x,y\nT,${A == 1}", "line 3: A is a list, use one item of it, such as A[1]"},
            {"List,A,x,y\nDefine,B,${A}", "line 3: A is a list, use one item of it, such as A[1]"},
            {"Define,A,x\nT,${A[1]}", "line 3: A is not a list"},
            {"Define,A,x\nT,${count(A)}", "line 3: A is not a list"},
            {"T,${A[1]}", "line 2: A is not defined"},
            {"T,${count(A)}", "line 2: A is not defined"},
            {"T,${count(1)}", "line 2: count() needs the name of a list in ${count(1)}"},
            {"List", "line 2: List needs a name"},
            {"List,1A,x", "line 2: \"1A\" can't be used as a name"},
            {"List,count,x", "line 2: count is a reserved name"},
            {"List,A,${B}\nT,${A[1]},${count(A)}", "line 2: B is not defined"},
            {"ListAdd,A,x", "line 2: there is no List A above this line"},
            {"Define,A,1\nListAdd,A,x", "line 3: A is not a list"},
            {"List,A\nListAdd,A", "line 3: ListAdd needs the name of a list and at least one item"},
            {"Options,a.txt,QUAD", "line 2: Options is not used in version 2 cfg files"},
            {"Next,QUAD", "line 2: Next is not used in version 2 cfg files"},
            {"T,1\nCfgVersion,2", "line 3: CfgVersion has to be the first command"},
            {"Define,C,Define\n${C},A,1", "line 3: Define can't come from a define"},
        };
        for(auto &r : t) QTest::newRow(r[0]) << r[0] << QString("main.cfg ") + r[1];
    }
    void errors()
    {
        QFETCH(QString, body);
        QFETCH(QString, want);
        run(body);
        QCOMPARE(x.errors, QStringList(want));
    }
    void versionErrors()
    {
        QVERIFY(!x.expand(write("a.cfg", "size,1,1\n")));
        QCOMPARE(x.errors, QStringList("a.cfg: the first command has to be CfgVersion,2"));
        QVERIFY(!x.expand(write("a.cfg", "CfgVersion,3\n")));
        QCOMPARE(x.errors, QStringList("a.cfg: cfg version 3 needs a newer version of the MIPS application"));
        QVERIFY(!x.expand(write("a.cfg", "CfgVersion,x\n")));
        QCOMPARE(int(x.errors.count()), 1);
        write("old.cfg", "CfgVersion,3\n");
        run("Include,old.cfg");
        QCOMPARE(x.errors, QStringList("old.cfg line 1, included from main.cfg line 2: an included file has to be CfgVersion,2 or have no CfgVersion"));
    }
    void allErrorsAreListed()
    {
        run("T,${A}\nT,ok\nT,${B},${C}\nIf,1\nT,${D}\nEndIf");
        QCOMPARE(int(x.errors.count()), 4);
        QCOMPARE(int(x.lines.count()), 1);
        // Once per line, not per pass, and a bad define is not reported again where it is used
        run("For,N,1,5\nT,${A}\nEndFor\nDefine,X,${B}\nT,${X},${X+1}");
        QCOMPARE(x.errors, QStringList({"main.cfg line 3: A is not defined", "main.cfg line 5: B is not defined"}));
        QString many;
        for(int i = 0; i < 80; i++) many += "T,${A}\n";
        run(many);
        QCOMPARE(int(x.errors.count()), CfgExpander::maxMessages + 1);
    }

    // ---- limits ----
    void limits()
    {
        QElapsedTimer t;
        t.start();
        run("For,N,1,5000\nT,1\nEndFor");
        QVERIFY(x.errors.isEmpty());
        QCOMPARE(int(x.lines.count()), 5000);
        foreach(const QString &body, QStringList({"For,N,1,5001\nT,1\nEndFor", "For,N,1,1e12\nEndFor", "For,N,0,1,1e-15\nT,1\nEndFor",
                "For,A,1,1000\nFor,B,1,1000\nFor,C,1,1000\nEndFor\nEndFor\nEndFor"}))
        {
            run(body);
            QCOMPARE(int(x.errors.count()), 1);
            QVERIFY(x.errors[0].contains("more than 5000 commands"));
        }
        run("Subroutine,R\nCall,R\nCall,R\nEndSubroutine\nCall,R");
        QCOMPARE(int(x.errors.count()), 1);
        QVERIFY(x.errors[0].contains("does R call itself?"));
        run("Define,X,abcdefgh\nFor,N,1,100\nDefine,X,${X}${X}\nEndFor");
        QCOMPARE(int(x.errors.count()), 1);
        write("i1.cfg", "Include,i2.cfg\n");
        write("i2.cfg", "Include,i1.cfg\n");
        run("Include,i1.cfg");
        QCOMPARE(x.errors, QStringList("i2.cfg line 1, included from i1.cfg line 1, included from main.cfg line 2: i1.cfg includes itself"));
        for(int i = 0; i < 12; i++) write(QString("d%1.cfg").arg(i), QString("Include,d%1.cfg\n").arg(i + 1));
        write("d9.cfg", "T,1\n");
        run("Include,d0.cfg");
        QVERIFY(x.errors.isEmpty());
        write("d9.cfg", "Include,d10.cfg\n");
        run("Include,d0.cfg");
        QCOMPARE(int(x.errors.count()), 1);
        QVERIFY(x.errors[0].endsWith("nested more than 10 deep"));
        run("T,${" + QString(5000, '(') + "1}");
        QCOMPARE(int(x.errors.count()), 1);
        QVERIFY(t.elapsed() < 20000);
    }

    // ---- damaged files must give errors, never a crash or a hang ----
    void randomFiles()
    {
        QRandomGenerator r(12345);
        QStringList parts = {"If,", "ElseIf,", "Else", "EndIf", "For,N,1,3", "ForEach,L,A,B", "EndFor", "Subroutine,S,A", "EndSubroutine",
            "Call,S,1", "Define,X,", "List,A,", "ListAdd,A,", "[", "]", "count(", "Script,S", "EndScript", "Include,main.cfg", "${", "}", "\"", "(", ")", "X", "N", "+", "*", "/", "%", "!", "==",
            "&&", "||", "defined(", "min(", ",", "1", "0", "T,", "$", "INDEX", "A"};
        QElapsedTimer t;
        t.start();
        for(int i = 0; i < 3000; i++)
        {
            QString body;
            int lines = r.bounded(1, 15);
            for(int l = 0; l < lines; l++)
            {
                int n = r.bounded(1, 6);
                for(int k = 0; k < n; k++) body += parts[r.bounded(int(parts.count()))];
                body += "\n";
            }
            run(body);
            QVERIFY(x.errors.count() <= CfgExpander::maxMessages + 1);
        }
        QVERIFY(t.elapsed() < 60000);
    }
};

QTEST_GUILESS_MAIN(TestCfgExpander)
#include "tst_cfgexpander.moc"
