// =============================================================================
// cfgexpander.h
//
// CfgExpander — turns a version 2 control panel cfg file (first command
// "CfgVersion,2") into plain cfg commands: Define, List, math, If, For, ForEach,
// Subroutine, Call and Include are worked out here, once, when a panel loads.
// The result has none of them left, so the widget code needs to know nothing
// about them. Script blocks are passed through unchanged.
//
// Uses Qt Core only and never talks to a MIPS (tests/cfgexpander_test).
//
// Author:      Gordon Anderson, GAA Custom Electronics, LLC
// Created:     December 2026
//
// Copyright 2026 GAA Custom Electronics, LLC. All rights reserved.
// =============================================================================
#ifndef CFGEXPANDER_H
#define CFGEXPANDER_H

#include <QHash>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVariant>

/*! \brief A place in a cfg file, and the Call and Include lines that led to it. */
struct CfgPlace
{
    QString file;           //!< Full path.
    int     line = 0;       //!< Counted from 1, 0 for lines the expander adds.
    QStringList via;        //!< "called from QUAD.cfg line 57", innermost first.
    QString toString(void) const;
};

/*! \brief One line of the expanded cfg. */
struct CfgLine
{
    QString     text;       //!< The line as loadConfig() reads it.
    QStringList fields;     //!< Empty for the text inside a Script block.
    CfgPlace    place;      //!< Where it came from.
};

/*! \class CfgExpander
 * \brief Expands a version 2 cfg file into plain commands.
 */
class CfgExpander
{
public:
    static const int maxCommands = 5000;    //!< Expanded commands, not counting script text.
    static const int maxMessages = 50;
    static const int maxItems = 5000;       //!< Items in one list.
    static const int maxCallDepth = 32;
    static const int maxIncludeDepth = 10;

    static int         fileVersion(const QString &fileName);
    static QStringList splitFields(const QString &line, QString *error = nullptr);
    static QString     joinFields(const QStringList &fields);

    //! Folders searched for Include files after the including and the main cfg's folder.
    QStringList searchFolders;

    bool    expand(const QString &fileName);
    QString text(void) const;               //!< The expanded cfg, one command per line.

    QList<CfgLine>         lines;
    QStringList            errors;          //!< "QUAD.cfg line 42: DY is not defined"
    QMap<QString, QVariant> defines;        //!< Final file level names: QString, or QStringList for a list.

private:
    struct Source
    {
        QString            file;
        QStringList        raw;
        QList<QStringList> fields;          //!< Per line. Empty: blank, comment or script text.
        QHash<int, int>    next;            //!< If/ElseIf/Else -> next branch, opener -> its end.
    };
    struct Variable
    {
        QString     value;
        QStringList items;
        bool        list = false;
        bool        bad = false;            //!< Its Define or List had an error, already reported.
        bool        loop = false;
    };
    struct Scope
    {
        QHash<QString, Variable> vars;
        bool subroutine = false;            //!< Names in the scopes below, except file level, are hidden.
        bool loop = false;
    };
    struct Subroutine
    {
        QString     name;
        QStringList params;
        Source      *source;
        int         line;
    };
    struct Value
    {
        double  number = 0;
        QString text;
        bool    isNumber = false;
    };
    class Expression;

    Source  *load(const QString &path);
    void    checkBlocks(Source *source);
    void    run(Source *source, int first, int last);
    bool    include(const QString &path);
    void    doDefine(const QStringList &fields);
    void    doList(const QStringList &fields, bool add);
    bool    newName(const QString &name);
    void    doFor(Source *source, int line, const QStringList &fields, bool each);
    void    doSubroutine(Source *source, int line, const QStringList &fields);
    void    doCall(const QStringList &raw);
    void    addScriptDefines(void);
    bool    expandField(const QString &field, QString *result);
    bool    expandFields(const QStringList &fields, QStringList *result);
    bool    isTrue(const QString &text, bool *ok);
    const Variable *wholeList(const QString &field) const;
    static QString listMisuse(const QString &name);
    const Variable *find(const QString &name) const;
    Scope   &defineScope(void);
    bool    step(void);
    void    error(const QString &message);
    void    errorAt(const CfgPlace &place, const QString &message);

    static bool    isName(const QString &text);
    static bool    isReserved(const QString &text);
    static bool    isNumber(const QString &text, double *value = nullptr);
    static bool    truth(const Value &value, bool *ok);
    static QString numberText(double value);
    static int     expressionEnd(const QString &text, int start);

    QString                 mainFile;
    QList<Source *>         sources;
    QHash<QString, Source *> loaded;
    QList<Scope>            scopes;
    QList<Subroutine>       subroutines;
    QStringList             includeStack;
    CfgPlace                here;
    int                     commands = 0;
    int                     steps = 0;
    int                     callDepth = 0;
    bool                    stopped = false;
    bool                    hasScripts = false;

public:
    CfgExpander() {}
    ~CfgExpander() { qDeleteAll(sources); }
    CfgExpander(const CfgExpander &) = delete;
    CfgExpander &operator=(const CfgExpander &) = delete;
};

#endif // CFGEXPANDER_H
