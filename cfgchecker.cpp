// =============================================================================
// cfgchecker.cpp
//
// CfgChecker — checks version 2 control panel cfg files, see cfgchecker.h.
//
// The table below has to be kept in step with the commands and field counts in
// ControlPanel::loadConfig(), which ignores a command it can't use without a word.
//
// Author:      Gordon Anderson, GAA Custom Electronics, LLC
// Created:     December 2026
//
// Copyright 2026 GAA Custom Electronics, LLC. All rights reserved.
// =============================================================================
#include "cfgchecker.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

// One command. fields has a letter for each field after the command name:
//   i whole number   n number   m MIPS system   c name of a control
//   f file           p child panel cfg          s script or script file
//   b TRUE or FALSE  y YES or NO                . anything
// The first min - 1 fields are required. A + at the end allows any number more.
struct CfgCommand
{
    const char *name;
    int        min;         // fields, with the command name
    const char *fields;
    const char *needs;      // a command that has to come first, or nullptr
};

static const CfgCommand commandTable[] =
{
    {"SERIALWATCHDOG",      2, "i",           nullptr},
    {"SIZE",                3, "ii",          nullptr},
    {"IMAGE",               2, "f",           nullptr},
    {"SCRIPTOBJ",           3, ".s.",         nullptr},
    {"PLOTDATA",            9, "c..iiiii",    nullptr},
    {"SKIPCOUNT",           2, "i",           nullptr},
    {"IMAGEBOX",            6, "fiiii",       nullptr},
    {"DEVICE",              6, "cf.ii",       nullptr},
    {"DISCOVER",            2, "b",           nullptr},
    {"TEXTLABEL",           5, ".iii",        nullptr},
    {"TABLE",               8, "ciiiiii",     nullptr},
    {"SLIDER",              8, "c.iiiii",     nullptr},
    {"RFCHANNEL",           6, "cmiii",       nullptr},
    {"RFCCHANNEL",          6, "cmiii",       nullptr},
    {"ADCCHANNEL",          6, "cmiiinn..n.", nullptr},
    {"DACCHANNEL",          6, "cmiiinn..",   nullptr},
    {"SHUTDOWNVALUE",       2, "n",           nullptr},
    {"CPANEL",              5, "cpii",        nullptr},
    {"STEP",                2, "n",           nullptr},
    {"CCONTROL",           10, "cm.....ii.",  nullptr},
    {"COMBOBOXLIST",        2, ".+",          nullptr},
    {"DCBCHANNEL",          6, "cmiii",       nullptr},
    {"DCBOFFSET",           6, "cmiii",       nullptr},
    {"DCBENABLE",           5, "cmii",        nullptr},
    {"DIOCHANNEL",          6, "cm.iib",      nullptr},
    {"ESICHANNEL",          6, "cmiii",       nullptr},
    {"ARBCHANNEL",          6, "cmiii",       nullptr},
    {"RFAMP",               6, "cmiii",       nullptr},
    {"MODBUS",              4, "...",         nullptr},
    {"MODCHANNEL",         10, "ciiinn.ii",   "ModBus"},
    {"MODCHANNELWRITABLE",  2, "b",           "ModChannel"},
    {"SCRIPTBUTTON",        5, "cs.ii",       nullptr},     // 5 fields: name, script, x, y
    {"CALLONUPDATE",        2, "b",           "ScriptButton"},
    {"CALLONSTART",         2, "b",           "ScriptButton"},
    {"CPBUTTON",            5, "cfii",        nullptr},
    {"STATUSLIGHT",         4, "cii",         nullptr},
    {"TEXTMESSAGE",         4, "cii",         nullptr},
    {"TAB",                 7, ".iiii.+",     nullptr},
    {"TABSELECT",           3, "..",          nullptr},
    {"TABSELECTEND",        1, "",            nullptr},
    {"GROUPBOX",            6, ".iiiiii",     nullptr},     // 6 or 8 fields
    {"GROUPBOXEND",         1, "",            nullptr},
    {"TIMING",              5, "cmii",        nullptr},
    {"FRAMECNTADJ",         2, "i",           "Timing"},
    {"ALWAYSGENERATE",      2, "y",           "Timing"},
    {"EVENTCONTROL",        5, "c.ii",        "Timing"},
    {"FILENAME",            2, ".",           "Timing"},
    {"SHUTDOWN",            4, ".ii",         nullptr},
    {"SAVELOAD",            5, "..ii",        nullptr},
    {"COMPRESSOR",          5, "cmii",        nullptr},
    {"MIPSCOMMS",           3, "ii",          nullptr},
    {"ACQUIRE",             2, ".+",          "Timing"},
    {"SCRIPT",              3, "ii",          nullptr},     // Script,name is a script block
    {"DCBGROUPS",           3, "ii",          nullptr},
    {"INITPARMS",           2, "f",           nullptr},
    {"SENDCOMMAND",         3, "m.+",         nullptr},
    {"HELP",                2, "f",           nullptr},
    {"TCPSERVER",           2, "i",           nullptr},
};

static const CfgCommand *findCommand(const QString &name)
{
    for(const CfgCommand &c : commandTable) if(name == QLatin1String(c.name)) return &c;
    return nullptr;
}

/*! \brief CfgChecker::check
 * Expands and checks fileName and its version 2 child panels. Returns true if the
 * panel can be loaded; warnings can have entries even then.
 */
bool CfgChecker::check(const QString &fileName)
{
    errors.clear();
    warnings.clear();
    unknownSystems.clear();
    checkPanel(fileName, QStringList(), &expander);
    for(auto it = unknownSystems.constBegin(); it != unknownSystems.constEnd(); ++it)
    {
        warnings.append(it.value().first + ": \"" + it.key() + "\" is not connected" +
                        (it.value().uses > 1 ? " (used by " + QString::number(it.value().uses) + " commands)" : QString()));
    }
    if(!unknownSystems.isEmpty())
        warnings.append("Connected MIPS systems: " + (systems.isEmpty() ? QString("none") : systems.join(", ")) +
                        ". For a control without hardware use UI as the system name.");
    if(errors.count() > CfgExpander::maxMessages)
    {
        errors = errors.mid(0, CfgExpander::maxMessages);
        errors.append("More than " + QString::number(CfgExpander::maxMessages) + " errors, the rest are not shown");
    }
    return errors.isEmpty();
}

void CfgChecker::error(const CfgPlace &place, const QString &message)
{
    QString text = place.toString() + ": " + message;
    if(!errors.contains(text)) errors.append(text);
}

// findFile — the same places as ControlPanel::findFile().
QString CfgChecker::findFile(QString name, const QString &cfgFolder) const
{
#ifdef Q_OS_MAC
    if(name.startsWith("~")) name = QDir::homePath() + "/" + name.mid(2);
#endif
    if(name.isEmpty()) return "";
    QString file = QFileInfo(name).fileName();
    if(QFileInfo::exists(name)) return name;
    if(QFileInfo::exists(cfgFolder + "/" + file)) return cfgFolder + "/" + file;
    if(!appFolder.isEmpty() && QFileInfo::exists(appFolder + "/" + file)) return appFolder + "/" + file;
    return "";
}

// checkPanel — one cfg file and the child panels it opens. openPanels are the
// panels that led here, a panel that opens itself would never stop loading.
void CfgChecker::checkPanel(const QString &fileName, const QStringList &openPanels, CfgExpander *cfg)
{
    struct Container { bool tab; QString path; CfgPlace place; };

    static const QRegularExpression whole("^[+-]?\\d+\\z");
    static const QRegularExpression number("^[+-]?(\\d+\\.?\\d*|\\.\\d+)([eE][+-]?\\d+)?\\z");
    QString     folder = QFileInfo(fileName).absoluteFilePath();
    QStringList panels = openPanels;
    folder = QFileInfo(folder).path();
    panels.append(QFileInfo(fileName).canonicalFilePath());

    if(!appFolder.isEmpty()) cfg->searchFolders = QStringList(appFolder);
    cfg->expand(fileName);
    foreach(const QString &e, cfg->errors) if(!errors.contains(e)) errors.append(e);

    QSet<QString>            seen;              // commands that came before
    QSet<QString>            scripts;
    QHash<QString, CfgPlace> controls, objects;
    QHash<QString, QStringList> tabs;           // tab name, its pages
    QList<Container>         containers;
    QString                  lastControlType;
    bool                     canSetShutdown = false;    // the last DACchannel or Ccontrol

    foreach(const CfgLine &l, cfg->lines)
        if(!l.fields.isEmpty() && l.fields.count() == 2 && l.fields[0].toUpper() == "SCRIPT")
        {
            if(scripts.contains(l.fields[1]) && l.fields[1] != "Common")
                warnings.append(l.place.toString() + ": Script " + l.fields[1] + " is defined more than once, the last one is used");
            scripts.insert(l.fields[1]);
        }

    foreach(const CfgLine &l, cfg->lines)
    {
        if(l.fields.isEmpty()) continue;        // script text
        const QStringList &f   = l.fields;
        QString            cmd = f[0].toUpper();
        int                n   = int(f.count());
        if(cmd == "ENDSCRIPT" || (cmd == "SCRIPT" && n == 2)) continue;

        const CfgCommand *c = findCommand(cmd);
        if(c == nullptr) { error(l.place, "unknown command " + f[0]); continue; }

        // Number of fields
        QString spec = c->fields;
        bool    more = spec.endsWith('+');
        if(more) spec.chop(1);
        int     max  = int(spec.length()) + 1;
        QString want = max == c->min ? QString::number(max) :
                       max == c->min + 1 ? QString("%1 or %2").arg(c->min).arg(max) : QString("%1 to %2").arg(c->min).arg(max);
        if(more) want = "at least " + QString::number(c->min);
        bool good = n >= c->min && (more || n <= max);
        if(cmd == "GROUPBOX") { good = n == 6 || n == 8; want = "6 or 8"; }
        if(!good)
        {
            error(l.place, f[0] + " needs " + want + (want == "1" ? " field" : " fields") + ", found " + QString::number(n));
            // Keep the pairs right, so that one mistake doesn't give more errors
            if(cmd != "GROUPBOX" && cmd != "TABSELECT" && cmd != "GROUPBOXEND" && cmd != "TABSELECTEND") continue;
        }
        if(cmd == "SCRIPTBUTTON" && n == 5) spec = "csii";

        // What each field has to be
        if(good) for(int i = 1; i < n; i++)
        {
            char    kind = i - 1 < spec.length() ? spec[i - 1].toLatin1() : '.';
            QString what = "field " + QString::number(i + 1) + " of " + f[0] + ", \"" + f[i] + "\", ";
            if(kind == 'i' && !whole.match(f[i]).hasMatch())
                error(l.place, what + (number.match(f[i]).hasMatch() ? "has to be a whole number, use round() or int()" : "has to be a whole number"));
            else if(kind == 'n' && !number.match(f[i]).hasMatch()) error(l.place, what + "has to be a number");
            else if(kind == 'b' && f[i].toUpper() != "TRUE" && f[i].toUpper() != "FALSE") error(l.place, what + "has to be TRUE or FALSE");
            else if(kind == 'y' && f[i].toUpper() != "YES" && f[i].toUpper() != "NO") error(l.place, what + "has to be YES or NO");
            else if(kind == 'm' && !systems.contains(f[i]) && !(cmd == "CCONTROL" && (f[i].isEmpty() || f[i] == "UI")))
            {
                if(!unknownSystems.contains(f[i])) unknownSystems.insert(f[i], {0, l.place.toString()});
                unknownSystems[f[i]].uses++;
            }
            else if(kind == 'f' && findFile(f[i], folder).isEmpty()) warnings.append(l.place.toString() + ": file not found: " + f[i]);
            else if(kind == 's' && !scripts.contains(f[i]) && findFile(f[i], folder).isEmpty())
                warnings.append(l.place.toString() + ": there is no Script or script file " + f[i]);
            else if(kind == 'p')
            {
                QString child = findFile(f[i], folder);
                if(child.isEmpty()) error(l.place, "child panel file not found: " + f[i]);
                else if(panels.contains(QFileInfo(child).canonicalFilePath())) error(l.place, "the child panel " + f[i] + " opens itself");
                else if(CfgExpander::fileVersion(child) != 1)
                {
                    CfgExpander childCfg;
                    checkPanel(child, panels, &childCfg);
                }
            }
        }

        // Commands that need an earlier one
        if(c->needs != nullptr && !seen.contains(QString(c->needs).toUpper()))
            error(l.place, f[0] + " needs a " + c->needs + " command before it");
        if(cmd == "SIZE" && seen.contains(cmd)) error(l.place, f[0] + " is used more than once");
        seen.insert(cmd);
        if(cmd == "CCONTROL" && good)
        {
            static const QStringList types = {"LineEdit", "CheckBox", "Button", "ComboBox"};
            lastControlType = f[3];
            if(!types.contains(f[3])) error(l.place, "\"" + f[3] + "\" is not a Ccontrol type, use " + types.join(", "));
        }
        if(cmd == "CCONTROL" && good)        canSetShutdown = f[3] == "LineEdit" && !f[5].isEmpty();
        else if(cmd == "DACCHANNEL" && good) canSetShutdown = true;
        if(cmd == "SHUTDOWNVALUE" && !canSetShutdown)
            error(l.place, f[0] + " has to follow a DACchannel, or a LineEdit Ccontrol with a set command");
        if(cmd == "COMBOBOXLIST" && lastControlType != "ComboBox") error(l.place, f[0] + " has to follow a ComboBox Ccontrol");

        // Containers
        QString path = containers.isEmpty() ? QString() : containers.last().path;
        QString prefix = path.isEmpty() ? QString() : path + ".";
        if(cmd == "TAB" && good) tabs[f[1]] += f.mid(6);
        else if(cmd == "GROUPBOX") containers.append({false, n < 2 || f[1].isEmpty() ? path : prefix + f[1], l.place});
        else if(cmd == "TABSELECT")
        {
            if(good && !tabs.contains(f[1])) error(l.place, "there is no Tab " + f[1] + " above this line");
            else if(good && !tabs[f[1]].contains(f[2])) error(l.place, "Tab " + f[1] + " has no page " + f[2]);
            containers.append({true, n < 3 ? path : prefix + f[2], l.place});
        }
        else if(cmd == "GROUPBOXEND" || cmd == "TABSELECTEND")
        {
            bool tab = cmd == "TABSELECTEND";
            if(containers.isEmpty()) error(l.place, f[0] + " without " + (tab ? "TabSelect" : "GroupBox"));
            else if(containers.last().tab != tab)
            {
                // Close it if one is open further out, else ignore this end
                int match = int(containers.count()) - 1;
                while(match >= 0 && containers[match].tab != tab) match--;
                if(match < 0) error(l.place, f[0] + " without " + (tab ? "TabSelect" : "GroupBox"));
                else while(containers.count() > match)
                {
                    if(containers.count() > match + 1) error(containers.last().place, containers.last().tab ? "TabSelect is not closed" : "GroupBox is not closed");
                    containers.removeLast();
                }
            }
            else containers.removeLast();
        }

        // Names. Scripts and settings files find a control by its full name, and split
        // their lines at commas and equal signs.
        QStringList names;
        if(good && (spec.startsWith('c') || cmd == "GROUPBOX")) names.append(f[1]);
        if(good && cmd == "TAB") names = f.mid(6);
        foreach(const QString &name, names)
            if(name.contains(',') || name.contains('=')) error(l.place, "the name \"" + name + "\" can't have a comma or = in it");
        if(good && spec.startsWith('c') && !f[1].isEmpty())
        {
            QString name = prefix + f[1];
            if(controls.contains(name)) error(l.place, "the name " + name + " is already used at " + controls[name].toString());
            else controls.insert(name, l.place);
        }
        if(good && cmd == "SCRIPTOBJ")
        {
            if(objects.contains(f[1])) error(l.place, "the name " + f[1] + " is already used at " + objects[f[1]].toString());
            else objects.insert(f[1], l.place);
        }
    }
    foreach(const Container &open, containers) error(open.place, open.tab ? "TabSelect is not closed" : "GroupBox is not closed");
    if(!seen.contains("SIZE") && cfg->errors.isEmpty()) errors.append(QFileInfo(fileName).fileName() + ": the size command is missing");
}
