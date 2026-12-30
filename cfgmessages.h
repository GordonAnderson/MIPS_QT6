// =============================================================================
// cfgmessages.h
//
// CfgMessages — window that lists the errors and warnings found in a version 2
// control panel cfg file, with a Copy button. It does not block the application
// and deletes itself when closed.
//
// Author:      Gordon Anderson, GAA Custom Electronics, LLC
// Created:     December 2026
//
// Copyright 2026 GAA Custom Electronics, LLC. All rights reserved.
// =============================================================================
#ifndef CFGMESSAGES_H
#define CFGMESSAGES_H

#include <QDialog>
#include <QStringList>

class CfgMessages : public QDialog
{
    Q_OBJECT

public:
    explicit CfgMessages(const QString &cfgFile, const QStringList &errors, const QStringList &warnings);
    static void closeAll(void);
};

#endif // CFGMESSAGES_H
