// =============================================================================
// shutdown.h
//
// Shutdown — system shutdown/enable toggle button for the MIPS custom control
// panel. Extracted from controlpanel.cpp/.h during Phase 3 refactoring.
//
// Depends on:  Utilities.h
// Author:      Gordon Anderson, GAA Custom Electronics, LLC
// Revised:     March 2026 — Phase 3 extraction
//
// Copyright 2026 GAA Custom Electronics, LLC. All rights reserved.
// =============================================================================
#ifndef SHUTDOWN_H
#define SHUTDOWN_H

#include <QWidget>
#include <QPushButton>

// -----------------------------------------------------------------------------
// Shutdown
//
// Displays a single push button, "System shutdown" or "System enable". Emits
// ShutdownSystem() or EnableSystem() when pressed. The control panel calls
// SetState() as it acts on the request, so the button shows what has been done
// and not what was asked for.
// The button can be dragged to a new position on the control panel background.
// -----------------------------------------------------------------------------
class Shutdown : public QWidget
{
    Q_OBJECT
signals:
    void ShutdownSystem(void);
    void EnableSystem(void);
public:
    enum State {Running, ShuttingDown, IsShutdown, Enabling};

    Shutdown(QWidget *parent, QString name, int x, int y);
    void Show(void);
    void SetState(State newState);

    QWidget     *p;
    QString      Title;
    int          X, Y;
    QPushButton *pbShutdown = nullptr;
    State        state = Running;

private slots:
    void pbPressed(void);

protected:
    bool eventFilter(QObject *obj, QEvent *event);
};

#endif // SHUTDOWN_H
