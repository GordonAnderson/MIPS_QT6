// =============================================================================
// cfgexpander.cpp
//
// CfgExpander — expands version 2 control panel cfg files, see cfgexpander.h.
//
// A file is read once, split into fields and checked for unclosed blocks
// (load, checkBlocks). run() then goes through a range of lines: it emits plain
// commands and calls itself for the inside of If, For, Call and Include.
//
// Author:      Gordon Anderson, GAA Custom Electronics, LLC
// Created:     December 2026
//
// Copyright 2026 GAA Custom Electronics, LLC. All rights reserved.
// =============================================================================
#include "cfgexpander.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTextStream>
#include <QtMath>
#include <cmath>

static const int maxSteps       = 200000;   // lines and loop passes run, stops loops that emit nothing
static const int maxFieldLength = 10000;
static const int maxNesting     = 100;      // parentheses in one expression

// command — the command name of a line, in upper case.
static QString command(const QStringList &fields)
{
    return fields.isEmpty() ? QString() : fields[0].toUpper();
}

QString CfgPlace::toString(void) const
{
    QString res = QFileInfo(file).fileName();
    if(line > 0) res += " line " + QString::number(line);
    foreach(const QString &v, via) res += ", " + v;
    return res;
}

// =============================================================================
// Expression — evaluates the inside of ${...}
// =============================================================================
// Lowest to highest: || && (== !=) (< <= > >=) (+ -) (* / %) unary (! - +).
// Comparisons and logic give 1 or 0. The right side of && and || is parsed but
// not evaluated when the left side decides (skip), so defined(X) && X > 3 works.
class CfgExpander::Expression
{
public:
    Expression(CfgExpander *owner, const QString &text) : cfg(owner), s(text) {}

    // Returns false on an error. message is empty if the cause was already reported.
    bool evaluate(QString *result, QString *message)
    {
        Value v = logicOr();
        space();
        if(ok && pos < s.length()) fail("unexpected \"" + s.mid(pos) + "\" in ${" + s + "}");
        *message = why;
        if(!ok) return false;
        *result = v.isNumber && v.text.isEmpty() ? numberText(v.number) : v.text;
        return true;
    }

private:
    CfgExpander *cfg;
    QString     s;
    QString     why;
    int         pos   = 0;
    int         skip  = 0;
    int         depth = 0;
    bool        ok    = true;

    void fail(const QString &message)
    {
        if(ok) why = message;
        ok = false;
    }
    void space(void) { while(pos < s.length() && s[pos].isSpace()) pos++; }
    bool take(const char *op)
    {
        space();
        if(!QStringView(s).mid(pos).startsWith(QLatin1String(op))) return false;
        pos += int(qstrlen(op));
        return true;
    }
    static Value number(double d)
    {
        Value v;
        v.number   = d;
        v.isNumber = true;
        return v;
    }
    static Value fromText(const QString &text)
    {
        Value v;
        v.text     = text;
        v.isNumber = CfgExpander::isNumber(text, &v.number);
        return v;
    }
    double num(const Value &v)
    {
        if(!v.isNumber && !skip && ok) fail("\"" + v.text + "\" is not a number in ${" + s + "}");
        return v.number;
    }
    bool yes(const Value &v)
    {
        bool good = true;
        bool res  = CfgExpander::truth(v, &good);
        if(!good && !skip && ok) fail("\"" + v.text + "\" is not true or false in ${" + s + "}");
        return res;
    }
    // Decimal arithmetic leaves small errors, 0.1 + 0.2 has to equal 0.3
    static bool same(double a, double b)
    {
        return qAbs(a - b) <= 1e-9 * qMax(1.0, qMax(qAbs(a), qAbs(b)));
    }
    static double snap(double d) { return same(d, std::round(d)) ? std::round(d) : d; }

    Value logicOr(void)
    {
        Value v = logicAnd();
        while(ok && take("||"))
        {
            bool left = yes(v);
            skip += left;
            bool right = yes(logicAnd());
            skip -= left;
            v = number(left || right);
        }
        return v;
    }
    Value logicAnd(void)
    {
        Value v = equality();
        while(ok && take("&&"))
        {
            bool left = yes(v);
            skip += !left;
            bool right = yes(equality());
            skip -= !left;
            v = number(left && right);
        }
        return v;
    }
    Value equality(void)
    {
        Value v = relation();
        while(ok)
        {
            bool equal = take("==");
            if(!equal && !take("!=")) break;
            Value r   = relation();
            bool  res = (v.isNumber && r.isNumber) ? same(v.number, r.number) : textOf(v) == textOf(r);
            v = number(res == equal);
        }
        return v;
    }
    static QString textOf(const Value &v)
    {
        return v.isNumber && v.text.isEmpty() ? numberText(v.number) : v.text;
    }
    Value relation(void)
    {
        Value v = sum();
        while(ok)
        {
            int op;
            if(take("<="))      op = 0;
            else if(take(">=")) op = 1;
            else if(take("<"))  op = 2;
            else if(take(">"))  op = 3;
            else break;
            double a = num(v), b = num(sum());
            bool   e = same(a, b);
            v = number(op == 0 ? (a < b || e) : op == 1 ? (a > b || e) : op == 2 ? (a < b && !e) : (a > b && !e));
        }
        return v;
    }
    Value sum(void)
    {
        Value v = product();
        while(ok)
        {
            if(take("+"))      { double a = num(v); v = number(a + num(product())); }
            else if(take("-")) { double a = num(v); v = number(a - num(product())); }
            else break;
        }
        return v;
    }
    Value product(void)
    {
        Value v = unary();
        while(ok)
        {
            if(take("*")) { double a = num(v); v = number(a * num(unary())); continue; }
            bool divide = take("/");
            if(!divide && !take("%")) break;
            double a = num(v), b = num(unary());
            if(!ok) break;
            if(b == 0)
            {
                if(!skip) fail("division by zero in ${" + s + "}");
                v = number(0);
            }
            else v = number(divide ? a / b : std::fmod(a, b));
        }
        return v;
    }
    Value unary(void)
    {
        Value v;
        if(++depth > maxNesting) fail("expression is nested too deep");
        if(ok)
        {
            space();
            if(!QStringView(s).mid(pos).startsWith(QLatin1String("!=")) && take("!")) v = number(!yes(unary()));
            else if(take("-")) v = number(-num(unary()));
            else if(take("+")) v = number(num(unary()));
            else v = primary();
        }
        depth--;
        return v;
    }
    Value primary(void)
    {
        space();
        if(pos >= s.length()) { fail(s.trimmed().isEmpty() ? QString("${} is empty") : "something is missing at the end of ${" + s + "}"); return Value(); }
        if(take("("))
        {
            Value v = logicOr();
            if(ok && !take(")")) fail("missing ) in ${" + s + "}");
            return v;
        }
        if(s[pos] == '"')
        {
            int end = s.indexOf('"', pos + 1);
            if(end < 0) { fail("missing \" in ${" + s + "}"); return Value(); }
            Value v = fromText(s.mid(pos + 1, end - pos - 1));
            pos = end + 1;
            return v;
        }
        static const QRegularExpression reNumber("\\G(\\d+\\.?\\d*|\\.\\d+)([eE][+-]?\\d+)?");
        static const QRegularExpression reName("\\G[A-Za-z_][A-Za-z0-9_]*");
        QRegularExpressionMatch m = reNumber.match(s, pos);
        if(m.hasMatch())
        {
            pos = m.capturedEnd();
            return number(m.captured().toDouble());
        }
        m = reName.match(s, pos);
        if(!m.hasMatch()) { fail("unexpected \"" + s.mid(pos) + "\" in ${" + s + "}"); return Value(); }
        pos = m.capturedEnd();
        QString name = m.captured();
        if(take("(")) return function(name);
        const Variable *var = cfg->find(name);
        if(take("[")) return item(name, var);
        if(skip) return number(0);
        if(var == nullptr)
        {
            fail(name == "INDEX" ? QString("INDEX can only be used inside a loop") : name + " is not defined");
            return Value();
        }
        if(var->bad) { fail(""); return Value(); }
        if(var->list) { fail(listMisuse(name)); return Value(); }
        return fromText(var->value);
    }
    // item — NAME[n], the [ has been read. Items are numbered from 1.
    Value item(const QString &name, const Variable *var)
    {
        Value  index = logicOr();
        double n = num(index);
        if(ok && !take("]")) fail("missing ] in ${" + s + "}");
        if(skip || !ok) return number(0);
        if(var == nullptr)     fail(name + " is not defined");
        else if(var->bad)      fail("");
        else if(!var->list)    fail(name + " is not a list");
        else if(!same(n, std::round(n))) fail("the item number " + numberText(n) + " of " + name + " is not a whole number");
        else if(std::round(n) < 1 || std::round(n) > var->items.count())
            fail(name + " has " + QString::number(var->items.count()) + (var->items.count() == 1 ? " item" : " items") +
                 ", there is no item " + numberText(n));
        if(!ok) return Value();
        return fromText(var->items[int(std::round(n)) - 1]);
    }
    Value function(const QString &name)
    {
        if(name == "defined")
        {
            space();
            int end = s.indexOf(')', pos);
            QString arg = end < 0 ? QString() : s.mid(pos, end - pos).trimmed();
            if(!isName(arg)) { fail("defined() needs a name in ${" + s + "}"); return Value(); }
            pos = end + 1;
            return number(cfg->find(arg) != nullptr);
        }
        if(name == "count")
        {
            space();
            int end = s.indexOf(')', pos);
            QString arg = end < 0 ? QString() : s.mid(pos, end - pos).trimmed();
            if(!isName(arg)) { fail("count() needs the name of a list in ${" + s + "}"); return Value(); }
            pos = end + 1;
            if(skip) return number(0);
            const Variable *var = cfg->find(arg);
            if(var == nullptr)  fail(arg + " is not defined");
            else if(var->bad)   fail("");
            else if(!var->list) fail(arg + " is not a list");
            return number(ok ? var->items.count() : 0);
        }
        QList<double> args;
        do args.append(num(logicOr())); while(ok && take(","));
        if(ok && !take(")")) fail("missing ) in ${" + s + "}");
        if(!ok) return Value();
        if(name == "min" || name == "max")
        {
            if(args.count() < 2) { fail(name + "() needs at least 2 values"); return Value(); }
            double res = args[0];
            foreach(double a, args) res = name == "min" ? qMin(res, a) : qMax(res, a);
            return number(res);
        }
        if(name != "int" && name != "round" && name != "abs")
        {
            fail("unknown function " + name + "()");
            return Value();
        }
        if(args.count() != 1) { fail(name + "() needs 1 value"); return Value(); }
        if(name == "abs")   return number(qAbs(args[0]));
        if(name == "round") return number(std::round(snap(args[0] * 2) / 2));
        return number(std::trunc(snap(args[0])));
    }
};

// =============================================================================
// Names, numbers and fields
// =============================================================================
bool CfgExpander::isName(const QString &text)
{
    static const QRegularExpression re("^[A-Za-z_][A-Za-z0-9_]*\\z");
    return re.match(text).hasMatch();
}

// isReserved — names that already mean something in an expression.
bool CfgExpander::isReserved(const QString &text)
{
    static const QStringList names = {"INDEX", "int", "round", "abs", "min", "max", "defined", "count"};
    return names.contains(text);
}

bool CfgExpander::isNumber(const QString &text, double *value)
{
    static const QRegularExpression re("^[+-]?(\\d+\\.?\\d*|\\.\\d+)([eE][+-]?\\d+)?\\z");
    if(!re.match(text).hasMatch()) return false;
    double d = text.toDouble();
    if(!qIsFinite(d)) return false;
    if(value != nullptr) *value = d;
    return true;
}

// truth — a number is true if it is not 0, and the words TRUE and FALSE count.
bool CfgExpander::truth(const Value &value, bool *ok)
{
    *ok = true;
    if(value.isNumber) return value.number != 0;
    if(value.text.compare("TRUE", Qt::CaseInsensitive) == 0) return true;
    if(value.text.compare("FALSE", Qt::CaseInsensitive) != 0) *ok = false;
    return false;
}

bool CfgExpander::isTrue(const QString &text, bool *ok)
{
    Value v;
    v.text     = text;
    v.isNumber = isNumber(text, &v.number);
    return truth(v, ok);
}

// numberText — the result of a calculation as text: whole numbers without a
// decimal point, others to 10 significant digits, never with an exponent.
QString CfgExpander::numberText(double value)
{
    double whole = std::round(value);
    if(qAbs(value - whole) <= 1e-9 * qMax(1.0, qAbs(value)) && qAbs(whole) < 1e15)
        if(whole != 0 || qAbs(value) < 1e-15) return QString::number(qint64(whole));
    QString res = QString::number(value, 'g', 10);
    if(!res.contains('e')) return res;
    int places = qBound(0, 9 - int(std::floor(std::log10(qAbs(value)))), 40);
    res = QString::number(value, 'f', places);
    if(res.contains('.'))
    {
        while(res.endsWith('0')) res.chop(1);
        if(res.endsWith('.')) res.chop(1);
    }
    return res;
}

// expressionEnd — start is the $ of "${". Returns the position of the closing
// brace, or -1. Braces inside quoted text don't count.
int CfgExpander::expressionEnd(const QString &text, int start)
{
    bool quoted = false;
    for(int i = start + 2; i < text.length(); i++)
    {
        if(text[i] == '"') quoted = !quoted;
        else if(text[i] == '}' && !quoted) return i;
    }
    return -1;
}

/*! \brief CfgExpander::splitFields
 * Splits a cfg line at its commas and trims the fields. A field that starts with
 * a double quote runs to the closing quote and can hold commas, "" is one quote
 * mark. Commas inside ${...} don't split. Returns an empty list on an error.
 */
QStringList CfgExpander::splitFields(const QString &line, QString *error)
{
    QStringList fields;
    int pos = 0, len = line.length();

    while(true)
    {
        while(pos < len && line[pos].isSpace()) pos++;
        QString field;
        if(pos < len && line[pos] == '"')
        {
            bool closed = false;
            for(pos++; pos < len; pos++)
            {
                if(line[pos] != '"') { field += line[pos]; continue; }
                if(pos + 1 < len && line[pos + 1] == '"') { field += '"'; pos++; continue; }
                closed = true;
                pos++;
                break;
            }
            while(pos < len && line[pos].isSpace()) pos++;
            if(!closed || (pos < len && line[pos] != ','))
            {
                if(error != nullptr) *error = closed ? "text after a closing quote" : "missing closing quote";
                return QStringList();
            }
        }
        else
        {
            int start = pos;
            while(pos < len && line[pos] != ',')
            {
                QStringView rest = QStringView(line).mid(pos);
                if(rest.startsWith(QLatin1String("$${"))) { pos += 3; continue; }
                if(rest.startsWith(QLatin1String("${")))
                {
                    int end = expressionEnd(line, pos);
                    if(end < 0)
                    {
                        if(error != nullptr) *error = "missing } after ${";
                        return QStringList();
                    }
                    pos = end;
                }
                pos++;
            }
            field = line.mid(start, pos - start).trimmed();
        }
        fields.append(field);
        if(pos >= len) return fields;
        pos++;      // the comma
    }
}

/*! \brief CfgExpander::joinFields
 * The reverse of splitFields(): quotes only the fields that need it.
 */
QString CfgExpander::joinFields(const QStringList &fields)
{
    QStringList res;
    foreach(QString f, fields)
    {
        if(f.contains(',') || f.contains('"') || f.contains("${") || f != f.trimmed())
            f = "\"" + f.replace("\"", "\"\"") + "\"";
        res.append(f);
    }
    return res.join(",");
}

// =============================================================================
// Reading files
// =============================================================================
/*! \brief CfgExpander::fileVersion
 * Returns the number from CfgVersion if that is the first command, 1 if the first
 * command is anything else and -1 if the number is missing or not a number.
 */
int CfgExpander::fileVersion(const QString &fileName)
{
    QFile file(fileName);
    if(!file.open(QIODevice::ReadOnly | QIODevice::Text)) return 1;
    QTextStream stream(&file);
    QString line;
    while(stream.readLineInto(&line))
    {
        line = line.trimmed();
        if(line.isEmpty() || line.startsWith("#")) continue;
        QStringList fields = line.split(",");
        if(fields[0].trimmed().toUpper() != "CFGVERSION") return 1;
        bool ok = false;
        int  version = fields.count() == 2 ? fields[1].trimmed().toInt(&ok) : -1;
        return ok && version > 0 ? version : -1;
    }
    return 1;
}

// load — reads a file and splits it into fields, once however often it is included.
CfgExpander::Source *CfgExpander::load(const QString &path)
{
    if(loaded.contains(path)) return loaded[path];
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly | QIODevice::Text)) return nullptr;
    Source *source = new Source;
    source->file = path;
    sources.append(source);
    loaded.insert(path, source);
    QTextStream stream(&file);
    QString line;
    bool inScript = false;
    while(stream.readLineInto(&line))
    {
        QStringList fields;
        QString     text = line.trimmed();
        source->raw.append(line);
        if(inScript)
        {
            // Same test as loadConfig()
            if(text.toUpper().startsWith("ENDSCRIPT")) { fields = QStringList("EndScript"); inScript = false; }
        }
        else if(!text.isEmpty() && !text.startsWith("#"))
        {
            QString why;
            fields = splitFields(text, &why);
            CfgPlace place;
            place.file = path;
            place.line = int(source->raw.count());
            if(fields.isEmpty()) errorAt(place, why);
            // Script,Name starts a block, Script,x,y places the scripting button
            if(command(fields) == "SCRIPT" && fields.count() == 2) inScript = true;
        }
        source->fields.append(fields);
    }
    checkBlocks(source);
    return source;
}

// checkBlocks — matches the start and end of every block. Reports blocks left
// open and ends without a start, and leaves them out of source->next.
void CfgExpander::checkBlocks(Source *source)
{
    struct Open { QString what; int first; int last; bool hasElse; };
    QList<Open> open;
    CfgPlace    place;

    place.file = source->file;
    for(int i = 0; i < source->fields.count(); i++)
    {
        QString cmd = command(source->fields[i]);
        place.line = i + 1;
        if(cmd == "IF" || cmd == "FOR" || cmd == "FOREACH" || cmd == "SUBROUTINE" ||
           (cmd == "SCRIPT" && source->fields[i].count() == 2))
        {
            if(cmd == "SUBROUTINE")
            {
                foreach(const Open &o, open)
                    if(o.what == "SUBROUTINE") errorAt(place, "a Subroutine can't be defined inside another one");
            }
            open.append({cmd, i, i, false});
            continue;
        }
        QString starts;
        if(cmd == "ELSEIF" || cmd == "ELSE" || cmd == "ENDIF") starts = "IF";
        else if(cmd == "ENDFOR")                               starts = "FOR";
        else if(cmd == "ENDSUBROUTINE")                        starts = "SUBROUTINE";
        else if(cmd == "ENDSCRIPT")                            starts = "SCRIPT";
        else continue;
        // Drop blocks that were never closed, but only if the one that ends here is open
        int match = int(open.count()) - 1;
        while(match >= 0 && open[match].what != starts && !(starts == "FOR" && open[match].what == "FOREACH")) match--;
        if(match < 0)
        {
            errorAt(place, source->fields[i][0] + " without " + (starts == "IF" ? "If" : starts == "FOR" ? "For" :
                           starts == "SCRIPT" ? "Script" : "Subroutine"));
            continue;
        }
        while(open.count() > match + 1)
        {
            place.line = open.last().first + 1;
            errorAt(place, source->fields[open.last().first][0] + " is not closed");
            open.removeLast();
        }
        place.line = i + 1;
        Open &o = open.last();
        if(cmd == "ELSEIF" || cmd == "ELSE")
        {
            if(o.hasElse) errorAt(place, source->fields[i][0] + " after Else");
            o.hasElse = o.hasElse || cmd == "ELSE";
            source->next.insert(o.last, i);
            o.last = i;
            continue;
        }
        source->next.insert(o.last, i);
        open.removeLast();
    }
    foreach(const Open &o, open)
    {
        place.line = o.first + 1;
        errorAt(place, source->fields[o.first][0] + " is not closed");
    }
}

// =============================================================================
// Expanding
// =============================================================================
/*! \brief CfgExpander::expand
 * Expands fileName into lines. Returns true if there were no errors.
 */
bool CfgExpander::expand(const QString &fileName)
{
    lines.clear();
    errors.clear();
    defines.clear();
    qDeleteAll(sources);
    sources.clear();
    loaded.clear();
    scopes = {Scope()};
    subroutines.clear();
    includeStack.clear();
    here = CfgPlace();
    commands = steps = callDepth = 0;
    stopped = hasScripts = false;

    mainFile  = QFileInfo(fileName).absoluteFilePath();
    here.file = mainFile;
    int version = fileVersion(mainFile);
    if(version != 2)
    {
        error(version == 1 ? "the first command has to be CfgVersion,2" :
              version  < 0 ? "CfgVersion needs a number, CfgVersion,2" :
              "cfg version " + QString::number(version) + " needs a newer version of the MIPS application");
        return false;
    }
    if(!include(mainFile)) error("can't read the file");
    if(commands > maxCommands) step();      // reports it if the last command was one too many
    QHash<QString, Variable> &vars = scopes[0].vars;
    for(auto it = vars.constBegin(); it != vars.constEnd(); ++it)
        defines.insert(it.key(), it.value().list ? QVariant(it.value().items) : QVariant(it.value().value));
    if(hasScripts) addScriptDefines();
    return errors.isEmpty();
}

QString CfgExpander::text(void) const
{
    QString res;
    foreach(const CfgLine &l, lines) res += l.text + "\n";
    return res;
}

// include — runs a whole file. Returns false if it can't be read.
bool CfgExpander::include(const QString &path)
{
    Source *source = load(path);
    if(source == nullptr) return false;
    CfgPlace back = here;
    if(!includeStack.isEmpty()) here.via.prepend("included from " + QFileInfo(back.file).fileName() +
                                                 " line " + QString::number(back.line));
    includeStack.append(path);
    run(source, 0, int(source->fields.count()));
    includeStack.removeLast();
    here = back;
    return true;
}

// step — counts work done, so that no mistake in a cfg can hang the application.
bool CfgExpander::step(void)
{
    if(stopped) return false;
    if(++steps <= maxSteps && commands <= maxCommands) return true;
    error("the cfg expands to more than " + QString::number(maxCommands) + " commands, check the loops");
    stopped = true;
    return false;
}

// run — expands the lines first to last - 1 of a source.
void CfgExpander::run(Source *source, int first, int last)
{
    bool atStart = first == 0;      // still before the first command of the file

    for(int i = first; i < last; i++)
    {
        const QStringList &raw = source->fields[i];
        if(raw.isEmpty()) continue;
        here.file = source->file;
        here.line = i + 1;
        if(!step()) return;
        QString cmd   = command(raw);
        bool    start = atStart;
        atStart = false;

        if(cmd == "CFGVERSION")
        {
            if(!start) error("CfgVersion has to be the first command");
            else if(raw.count() != 2 || raw[1] != "2") error("an included file has to be CfgVersion,2 or have no CfgVersion");
            continue;
        }
        if(cmd == "OPTIONS" || cmd == "NEXT")
        {
            error(raw[0] + " is not used in version 2 cfg files");
            continue;
        }
        if(cmd == "ENDIF" || cmd == "ENDFOR" || cmd == "ENDSUBROUTINE" || cmd == "ENDSCRIPT" ||
           cmd == "ELSE" || cmd == "ELSEIF") continue;      // only ends without a start get here, already reported

        // Blocks. One that is not closed has been reported, skip its first line.
        if(cmd == "IF" || cmd == "FOR" || cmd == "FOREACH" || cmd == "SUBROUTINE" || (cmd == "SCRIPT" && raw.count() == 2))
        {
            int end = source->next.value(i, -1);
            if(end < 0) continue;
            if(cmd == "IF")
            {
                int branch = i, chosen = -1;
                while(command(source->fields[branch]) != "ENDIF")
                {
                    const QStringList &test = source->fields[branch];
                    if(chosen == -1)
                    {
                        here.line = branch + 1;
                        if(command(test) == "ELSE")
                        {
                            if(test.count() != 1) error("Else has no other fields");
                            chosen = branch;
                        }
                        else
                        {
                            QString value;
                            bool    ok = true;
                            if(test.count() != 2) { error(test[0] + " needs one condition, such as " + test[0] + ",${N > 1}"); chosen = -2; }
                            else if(!expandField(test[1], &value)) chosen = -2;
                            else if(isTrue(value, &ok)) chosen = branch;
                            else if(!ok) { error("\"" + value + "\" is not true or false"); chosen = -2; }
                        }
                    }
                    int next = source->next.value(branch, -1);
                    if(next < 0) { chosen = -2; break; }
                    branch = next;
                }
                if(chosen >= 0) run(source, chosen + 1, source->next.value(chosen));
                if(stopped) return;
                if(command(source->fields[branch]) == "ENDIF") i = branch;
                continue;
            }
            if(cmd == "FOR" || cmd == "FOREACH") doFor(source, i, raw, cmd == "FOREACH");
            else if(cmd == "SUBROUTINE")         doSubroutine(source, i, raw);
            else
            {
                // Script block: the name is expanded, the text is not
                QStringList fields;
                if(expandFields(raw, &fields))
                {
                    hasScripts = true;
                    commands++;
                    for(int j = i; j <= end; j++)
                    {
                        CfgLine l;
                        l.place      = here;
                        l.place.line = j + 1;
                        if(j == i)        l.fields = fields;
                        else if(j == end) l.fields = QStringList("EndScript");
                        l.text = l.fields.isEmpty() ? source->raw[j] : joinFields(l.fields);
                        lines.append(l);
                    }
                }
            }
            if(stopped) return;
            i = end;
            continue;
        }

        if(cmd == "DEFINE")
        {
            doDefine(raw);
            continue;
        }
        if(cmd == "LIST" || cmd == "LISTADD")
        {
            doList(raw, cmd == "LISTADD");
            continue;
        }
        if(cmd == "CALL")
        {
            doCall(raw);
            continue;
        }
        CfgLine l;
        l.place = here;
        if(!expandFields(raw, &l.fields)) continue;
        if(cmd == "INCLUDE")
        {
            if(l.fields.count() != 2 || l.fields[1].isEmpty()) { error("Include needs a file name"); continue; }
            QString name = l.fields[1], path;
            if(name.startsWith("~")) name = QDir::homePath() + "/" + name.mid(2);
            QStringList folders = {QFileInfo(source->file).path(), QFileInfo(mainFile).path()};
            folders += searchFolders;
            if(QFileInfo(name).isFile()) path = name;
            foreach(const QString &folder, folders)
            {
                if(!path.isEmpty()) break;
                if(QFileInfo(folder + "/" + name).isFile()) path = folder + "/" + name;
                else if(QFileInfo(folder + "/" + QFileInfo(name).fileName()).isFile()) path = folder + "/" + QFileInfo(name).fileName();
            }
            if(path.isEmpty()) { error("Include file not found: " + l.fields[1]); continue; }
            path = QFileInfo(path).canonicalFilePath();
            bool circular = path == QFileInfo(mainFile).canonicalFilePath() || includeStack.contains(path);
            if(circular) error(QFileInfo(path).fileName() + " includes itself");
            else if(includeStack.count() > maxIncludeDepth) error("Include files are nested more than " + QString::number(maxIncludeDepth) + " deep");
            else if(!include(path)) error("can't read " + QFileInfo(path).fileName());
            if(stopped) return;
            continue;
        }
        if(l.fields[0].isEmpty()) { error("the command name is missing"); continue; }
        static const QStringList language = {"CFGVERSION", "OPTIONS", "NEXT", "DEFINE", "LIST", "LISTADD", "IF", "ELSEIF", "ELSE", "ENDIF", "FOR",
            "FOREACH", "ENDFOR", "SUBROUTINE", "ENDSUBROUTINE", "CALL", "INCLUDE", "SCRIPT", "ENDSCRIPT"};
        if(command(l.fields) != cmd && language.contains(command(l.fields)))
        {
            error(l.fields[0] + " can't come from a define");
            continue;
        }
        commands++;
        l.text = joinFields(l.fields);
        lines.append(l);
    }
}

void CfgExpander::doDefine(const QStringList &fields)
{
    if(fields.count() != 3)
    {
        error("Define needs a name and one value, put a value with commas in double quotes");
        if(fields.count() < 2) return;
    }
    if(!newName(fields[1])) return;
    Variable var;
    // Kept if it is bad, so that its uses don't give an error each
    var.bad = fields.count() != 3 || !expandField(fields[2], &var.value);
    defineScope().vars.insert(fields[1], var);
}

// newName — checks a name that Define or List is about to set.
bool CfgExpander::newName(const QString &name)
{
    const Variable *old = find(name);

    if(!isName(name))                      error("\"" + name + "\" can't be used as a name");
    else if(isReserved(name))              error(name + " is a reserved name");
    else if(old != nullptr && old->loop)   error(name + " is the name of a loop");
    else return true;
    return false;
}

// doList — List,name,item,item... and ListAdd,name,item,item...
void CfgExpander::doList(const QStringList &raw, bool add)
{
    Variable    var;
    QStringList items;

    if(raw.count() < (add ? 3 : 2)) { error(add ? "ListAdd needs the name of a list and at least one item" : "List needs a name"); return; }
    if(!newName(raw[1])) return;
    if(add)
    {
        const Variable *old = find(raw[1]);
        if(old == nullptr)              { error("there is no List " + raw[1] + " above this line"); return; }
        if(!old->list && !old->bad)     { error(raw[1] + " is not a list"); return; }
        var = *old;
    }
    var.list = true;
    if(!expandFields(raw.mid(2), &items)) var.bad = true;
    if(var.items.count() + items.count() > maxItems)
    {
        error("a list can't have more than " + QString::number(maxItems) + " items");
        items.clear();
        var.bad = true;
    }
    var.items += items;
    defineScope().vars.insert(raw[1], var);
}

// doFor — For,name,start,end[,step] and ForEach,name,item,item...
void CfgExpander::doFor(Source *source, int line, const QStringList &raw, bool each)
{
    int         end = source->next.value(line);
    QStringList fields, items;
    double      from = 0, to = 0, by = 1;
    qint64      count;

    if(!expandFields(raw, &fields)) return;
    if(each ? raw.count() < 3 : (fields.count() != 4 && fields.count() != 5))
    {
        error(each ? "ForEach needs a name and at least one item" : "For needs a name, start, end and an optional step");
        return;
    }
    if(!isName(fields[1])) { error("\"" + fields[1] + "\" can't be used as a name"); return; }
    if(isReserved(fields[1])) { error(fields[1] + " is a reserved name"); return; }
    if(find(fields[1]) != nullptr) { error(fields[1] + " is already defined, use another name for the loop"); return; }
    if(each)
    {
        // Items of a list are taken as they are, the text of a define can hold several
        for(int i = 2; i < raw.count(); i++)
        {
            const Variable *list = wholeList(raw[i]);
            QString         text;
            if(list != nullptr) items += list->items;
            else if(expandField(raw[i], &text))
            {
                foreach(const QString &item, text.split(",")) items.append(item.trimmed());
            }
        }
        count = items.count();
    }
    else
    {
        bool ok = isNumber(fields[2], &from) && isNumber(fields[3], &to) && (fields.count() == 4 || isNumber(fields[4], &by));
        if(!ok) { error("For needs numbers for start, end and step"); return; }
        if(by == 0) { error("the step of a For can't be 0"); return; }
        double passes = std::floor((to - from) / by + 1e-9) + 1;
        count = passes < 1 ? 0 : passes > maxSteps ? maxSteps + 1 : qint64(passes);
    }
    CfgPlace place = here;
    for(qint64 i = 0; i < count; i++)
    {
        here = place;
        if(!step()) return;
        Scope    scope;
        Variable var;
        scope.loop = var.loop = true;
        var.value  = each ? items[int(i)] : numberText(from + double(i) * by);
        scope.vars.insert(fields[1], var);
        var.value  = QString::number(i);
        scope.vars.insert("INDEX", var);
        scopes.append(scope);
        run(source, line + 1, end);
        scopes.removeLast();
        if(stopped) return;
    }
}

void CfgExpander::doSubroutine(Source *source, int line, const QStringList &fields)
{
    Subroutine sub;

    if(fields.count() < 2 || fields[1].isEmpty()) { error("Subroutine needs a name"); return; }
    sub.name   = fields[1];
    sub.params = fields.mid(2);
    sub.source = source;
    sub.line   = line;
    for(int i = 0; i < sub.params.count(); i++)
    {
        const QString &param = sub.params[i];
        if(!isName(param))                             { error("\"" + param + "\" can't be used as a name"); return; }
        if(isReserved(param))                          { error(param + " is a reserved name"); return; }
        if(sub.params.indexOf(param) != i)             { error("parameter " + param + " is used twice"); return; }
    }
    foreach(const Subroutine &s, subroutines)
    {
        if(s.name != sub.name || s.params.count() != sub.params.count()) continue;
        if(s.source == source && s.line == line) return;    // the file was included again
        error("Subroutine " + sub.name + " with " + QString::number(sub.params.count()) + " parameters is already defined");
        return;
    }
    subroutines.append(sub);
}

// doCall — a value that is only ${LIST} hands the whole list to the subroutine.
void CfgExpander::doCall(const QStringList &raw)
{
    int found = -1;
    QStringList     counts, fields;
    QList<Variable> values;

    for(int i = 0; i < raw.count(); i++)
    {
        const Variable *list = i < 2 ? nullptr : wholeList(raw[i]);
        Variable var;
        if(list != nullptr) var = *list;
        else if(!expandField(raw[i], &var.value)) return;
        fields.append(var.value);
        values.append(var);
    }
    if(fields.count() < 2) { error("Call needs the name of a Subroutine"); return; }
    for(int i = 0; i < subroutines.count(); i++)
    {
        if(subroutines[i].name != fields[1]) continue;
        counts.append(QString::number(subroutines[i].params.count()));
        if(subroutines[i].params.count() == fields.count() - 2) found = i;
    }
    if(counts.isEmpty())
    {
        error("there is no Subroutine " + fields[1] + " above this line");
        return;
    }
    if(found < 0)
    {
        error("Subroutine " + fields[1] + " needs " + counts.join(" or ") + " values, found " + QString::number(fields.count() - 2));
        return;
    }
    if(callDepth >= maxCallDepth)
    {
        error("Calls are nested more than " + QString::number(maxCallDepth) + " deep, does " + fields[1] + " call itself?");
        stopped = true;     // or every call on the way out reports it too
        return;
    }
    Subroutine sub  = subroutines[found];
    CfgPlace   back = here;
    Scope      scope;
    scope.subroutine = true;
    for(int i = 0; i < sub.params.count(); i++)
    {
        scope.vars.insert(sub.params[i], values[i + 2]);
    }
    here.via.prepend("called from " + QFileInfo(back.file).fileName() + " line " + QString::number(back.line));
    scopes.append(scope);
    callDepth++;
    run(sub.source, sub.line + 1, sub.source->next.value(sub.line));
    callDepth--;
    scopes.removeLast();
    here = back;
}

// addScriptDefines — gives the scripts cfg("NAME"). loadConfig() adds every
// Script,Common block to each script in the cfg, so this needs no other change.
void CfgExpander::addScriptDefines(void)
{
    QJsonObject values;
    auto json = [](const QString &text)
    {
        double number;
        // Long digit strings, such as serial numbers, don't fit a number exactly
        return isNumber(text, &number) && text.length() <= 15 ? QJsonValue(number) : QJsonValue(text);
    };
    for(auto it = defines.constBegin(); it != defines.constEnd(); ++it)
    {
        if(it.value().userType() != QMetaType::QStringList) { values.insert(it.key(), json(it.value().toString())); continue; }
        QJsonArray items;
        foreach(const QString &item, it.value().toStringList()) items.append(json(item));
        values.insert(it.key(), items);
    }
    QStringList script = {"Script,Common",
        "function cfg(name) { var d = " + QString::fromUtf8(QJsonDocument(values).toJson(QJsonDocument::Compact)) +
        "; if (!Object.prototype.hasOwnProperty.call(d, name)) throw new Error(\"cfg: \" + name + \" is not defined\"); return d[name]; }",
        "EndScript"};
    foreach(const QString &text, script)
    {
        CfgLine l;
        l.text       = text;
        l.place.file = mainFile;
        if(!text.startsWith("function")) l.fields = text.split(",");
        lines.append(l);
    }
}

// =============================================================================
// Defines and substitution
// =============================================================================
// find — looks from the innermost scope out. Inside a subroutine the scopes of
// its callers are hidden, but the file level defines are not.
const CfgExpander::Variable *CfgExpander::find(const QString &name) const
{
    for(int i = int(scopes.count()) - 1; i > 0; i--)
    {
        auto it = scopes[i].vars.constFind(name);
        if(it != scopes[i].vars.constEnd()) return &it.value();
        if(scopes[i].subroutine) break;
    }
    auto it = scopes[0].vars.constFind(name);
    return it == scopes[0].vars.constEnd() ? nullptr : &it.value();
}

// defineScope — where Define puts a name: the subroutine, or the file. Loops don't count.
CfgExpander::Scope &CfgExpander::defineScope(void)
{
    int i = int(scopes.count()) - 1;
    while(i > 0 && scopes[i].loop) i--;
    return scopes[i];
}

// wholeList — returns the list if a field is only ${LIST}, else nullptr.
const CfgExpander::Variable *CfgExpander::wholeList(const QString &field) const
{
    if(!field.startsWith("${") || !field.endsWith("}")) return nullptr;
    QString name = field.mid(2, field.length() - 3).trimmed();
    const Variable *var = isName(name) ? find(name) : nullptr;
    return var != nullptr && var->list && !var->bad ? var : nullptr;
}

QString CfgExpander::listMisuse(const QString &name)
{
    return name + " is a list, use one item of it, such as " + name + "[1]";
}

// expandField — replaces every ${...} in a field. $${ gives a literal ${.
bool CfgExpander::expandField(const QString &field, QString *result)
{
    QString res;
    int     pos = 0;

    while(true)
    {
        int start = field.indexOf("${", pos);
        if(start < 0) break;
        if(start > pos && field[start - 1] == '$')
        {
            res += field.mid(pos, start - pos - 1) + "${";
            pos = start + 2;
            continue;
        }
        res += field.mid(pos, start - pos);
        int end = expressionEnd(field, start);
        if(end < 0) { error("missing } after ${"); return false; }
        QString inside = field.mid(start + 2, end - start - 2), value, why;
        const Variable *var = isName(inside.trimmed()) ? find(inside.trimmed()) : nullptr;
        if(var != nullptr && !var->bad && !var->list) value = var->value;     // a plain name keeps its text, 007 stays 007
        else if(!Expression(this, inside).evaluate(&value, &why))
        {
            if(!why.isEmpty()) error(why);
            return false;
        }
        res += value;
        pos = end + 1;
        if(res.length() > maxFieldLength) break;
    }
    res += field.mid(pos);
    if(res.length() > maxFieldLength) { error("a field is longer than " + QString::number(maxFieldLength) + " characters"); return false; }
    *result = res;
    return true;
}

// expandFields — a field that is only ${LIST} becomes one field for each item.
bool CfgExpander::expandFields(const QStringList &fields, QStringList *result)
{
    bool ok = true;

    result->clear();
    foreach(const QString &field, fields)
    {
        QString value;
        const Variable *list = wholeList(field);
        if(list != nullptr) { *result += list->items; continue; }
        if(!expandField(field, &value)) ok = false;
        result->append(value);
    }
    return ok;
}

// =============================================================================
// Errors
// =============================================================================
void CfgExpander::error(const QString &message)
{
    errorAt(here, message);
}

// errorAt — a line in a loop can fail on every pass, report it once.
void CfgExpander::errorAt(const CfgPlace &place, const QString &message)
{
    QString text = place.toString() + ": " + message;
    if(stopped || errors.contains(text)) return;
    if(errors.count() >= maxMessages)
    {
        errors.append("More than " + QString::number(maxMessages) + " errors, the rest are not shown");
        stopped = true;
        return;
    }
    errors.append(text);
}
