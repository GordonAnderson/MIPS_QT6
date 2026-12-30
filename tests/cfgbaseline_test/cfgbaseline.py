#!/usr/bin/env python3
"""Records and checks the commands ControlPanel::loadConfig() gets from a cfg file.

The cfg reading code (Options, Define, Subroutine, Call, Script blocks) and the
SendCommand block are copied out of controlpanel.cpp as they stand, compiled into
a small console program, and run on each cfg file. Nothing is sent to a MIPS and
no widgets are made. Use it to show that a change to loadConfig() leaves version 1
cfg files alone.

  python3 cfgbaseline.py                      check cases/ against expected/
  python3 cfgbaseline.py --record             rewrite expected/ (only when a change is intended)
  python3 cfgbaseline.py --record DIR a.cfg   save the output for other cfg files in DIR
  python3 cfgbaseline.py --check  DIR a.cfg   compare those files with DIR

Needs qmake (or qmake6) for Qt 6 and make on the PATH; set QMAKE to use another one.
"""
import difflib, glob, os, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SOURCE = os.path.join(HERE, "..", "..", "controlpanel.cpp")

HARNESS = r'''
#include <QtCore>
#include <cstdio>
struct Define { QString Name, Value; };
struct ScriptString { QString Name, ScriptText; };
static QList<Define *> Defines;
static QList<ScriptString *> scriptStr;
static QString SendMess(QString, QString) { return "?"; }    // no MIPS: no Options file
static const int cfgVersion = 1;
struct CfgExpander { static QStringList splitFields(QString) { return QStringList(); } };   // version 2 only
static bool SendCommand(QString name, QString message)
{
    printf("  sends to [%s]: [%s]\n", qPrintable(name), qPrintable(message.trimmed()));
    return true;
}
int main(int, char **argv)
{
    QStringList resList;
    QString readOption;
    qint64 filePos = -1, optionsFilePos = -1;
    int NextRecord = 0, commands = 0;
    QList<Define *> savedDefines;
    QFile file(argv[1]);
    if(!file.open(QIODevice::ReadOnly|QIODevice::Text)) return 1;
    QTextStream stream(&file);
@PARSER@
            if(line.trimmed().isEmpty()) continue;
            if(++commands > 5000) { printf("STOPPED: more than 5000 commands\n"); return 0; }
            printf("%s\n", qPrintable(resList.join(" | ")));
@SENDCOMMAND@
        } while(!line.isNull());
    foreach(ScriptString *s, scriptStr)
        printf("script %s: %d characters, crc %u\n", qPrintable(s->Name), int(s->ScriptText.size()),
               qChecksum(s->ScriptText.toUtf8()));
    return 0;
}
'''


def find(lines, text, start=0):
    for i in range(start, len(lines)):
        if text in lines[i]:
            return i
    sys.exit("cfgbaseline: can't find '%s' in controlpanel.cpp" % text)


def build(folder):
    lines = open(SOURCE, encoding="utf-8").read().split("\n")
    first = find(lines, "QString line;", find(lines, "void ControlPanel::loadConfig("))
    last = find(lines, '"SERIALWATCHDOG"', first)
    send = find(lines, '"SENDCOMMAND"', last)
    send_end = next(i for i in range(send, len(lines)) if lines[i] == "            }")
    code = HARNESS.replace("@PARSER@", "\n".join(lines[first:last]))
    code = code.replace("@SENDCOMMAND@", "\n".join(lines[send:send_end + 1]))
    open(os.path.join(folder, "main.cpp"), "w", encoding="utf-8").write(code)
    open(os.path.join(folder, "harness.pro"), "w").write(
        "QT = core\nCONFIG += console\nCONFIG -= app_bundle debug_and_release\nTARGET = harness\n"
        "SOURCES = main.cpp\nmacx: QMAKE_CXXFLAGS += -include arm_acle.h\n"
        "CONFIG += sdk_no_version_check\n")
    qmake = os.environ.get("QMAKE") or shutil.which("qmake6") or shutil.which("qmake")
    if not qmake:
        sys.exit("cfgbaseline: qmake not found, set QMAKE")
    for cmd in ([qmake, "harness.pro"], ["make"]):
        r = subprocess.run(cmd, cwd=folder, capture_output=True, text=True)
        if r.returncode:
            sys.exit("cfgbaseline: build failed\n" + r.stdout + r.stderr)
    return os.path.join(folder, "harness")


def main():
    args = sys.argv[1:]
    record = "--record" in args
    args = [a for a in args if a not in ("--record", "--check")]
    expected = args[0] if args else os.path.join(HERE, "expected")
    files = args[1:] or sorted(glob.glob(os.path.join(HERE, "cases", "*.cfg")))
    if record:
        os.makedirs(expected, exist_ok=True)
    changed = 0
    with tempfile.TemporaryDirectory() as folder:
        harness = build(folder)
        for name in files:
            got = subprocess.run([harness, name], capture_output=True, text=True, timeout=60).stdout
            ref = os.path.join(expected, os.path.splitext(os.path.basename(name))[0] + ".txt")
            if record:
                open(ref, "w", encoding="utf-8").write(got)
                continue
            want = open(ref, encoding="utf-8").read()
            same = got == want
            changed += not same
            print("%-8s %s" % ("same" if same else "CHANGED", os.path.basename(name)))
            if not same:
                print("\n".join(difflib.unified_diff(want.split("\n"), got.split("\n"),
                                                     "expected", "now", lineterm="", n=0)))
    print("%d recorded" % len(files) if record else "%d of %d the same" % (len(files) - changed, len(files)))
    return 1 if changed else 0


if __name__ == "__main__":
    sys.exit(main())
