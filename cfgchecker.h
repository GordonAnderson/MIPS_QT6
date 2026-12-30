// =============================================================================
// cfgchecker.h
//
// CfgChecker — reads a version 2 control panel cfg file with CfgExpander and
// checks the commands that come out: names, number of fields, whole numbers,
// GroupBox and TabSelect pairs, control names used twice, files, and MIPS
// systems. Child panels that are version 2 are checked too.
//
// Uses Qt Core only and never talks to a MIPS (tests/cfgchecker_test).
//
// Author:      Gordon Anderson, GAA Custom Electronics, LLC
// Created:     December 2026
//
// Copyright 2026 GAA Custom Electronics, LLC. All rights reserved.
// =============================================================================
#ifndef CFGCHECKER_H
#define CFGCHECKER_H

#include "cfgexpander.h"

/*! \class CfgChecker
 * \brief Expands and checks a version 2 cfg file before any widget is made.
 */
class CfgChecker
{
public:
    QStringList  systems;           //!< Names of the connected MIPS systems.
    QString      appFolder;         //!< Searched last for files, as ControlPanel::findFile() does.

    bool         check(const QString &fileName);

    CfgExpander  expander;          //!< Holds the expanded cfg after check().
    QStringList  errors;            //!< The panel can't be loaded.
    QStringList  warnings;          //!< The panel can be loaded.

private:
    void         checkPanel(const QString &fileName, const QStringList &openPanels, CfgExpander *cfg);
    QString      findFile(QString name, const QString &cfgFolder) const;
    void         error(const CfgPlace &place, const QString &message);

    struct Unknown { int uses; QString first; };
    QMap<QString, Unknown> unknownSystems;
};

#endif // CFGCHECKER_H
