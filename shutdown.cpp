// =============================================================================
// shutdown.cpp
//
// Shutdown — system shutdown/enable toggle button for the MIPS custom control
// panel. Extracted from controlpanel.cpp/.h during Phase 3 refactoring.
//
// Depends on:  shutdown.h, Utilities.h
// Author:      Gordon Anderson, GAA Custom Electronics, LLC
// Revised:     March 2026 — Phase 3 extraction
//
// Copyright 2026 GAA Custom Electronics, LLC. All rights reserved.
// =============================================================================

#include "shutdown.h"
#include "Utilities.h"

// -----------------------------------------------------------------------------
// Constructor — stores parent widget and position parameters.
// -----------------------------------------------------------------------------
Shutdown::Shutdown(QWidget *parent, QString name, int x, int y)
    : QWidget(parent)
{
    p     = parent;
    Title = name;
    X     = x;
    Y     = y;
}

// Show — creates the push button and installs the event filter so the button
// can be repositioned by dragging on the control panel background.
void Shutdown::Show(void)
{
    pbShutdown = new QPushButton("System shutdown", p);
    pbShutdown->setGeometry(X, Y, 150, 32);
    pbShutdown->setAutoDefault(false);
    connect(pbShutdown, &QPushButton::pressed, this, &Shutdown::pbPressed);
    pbShutdown->installEventFilter(this);
    pbShutdown->setMouseTracking(true);
}

// eventFilter — delegates mouse drag events to moveWidget() so the button
// can be repositioned interactively on the control panel background.
bool Shutdown::eventFilter(QObject *obj, QEvent *event)
{
    if(moveWidget(obj, pbShutdown, pbShutdown, event)) return true;
    return QObject::eventFilter(obj, event);
}

// SetState — shows the state of the system on the button.
void Shutdown::SetState(State newState)
{
    state = newState;
    if(pbShutdown == nullptr) return;
    switch(state)
    {
    case Running:      pbShutdown->setText("System shutdown");  break;
    case ShuttingDown: pbShutdown->setText("Shutting down..."); break;
    case IsShutdown:   pbShutdown->setText("System enable");    break;
    case Enabling:     pbShutdown->setText("Enabling...");      break;
    }
}

// pbPressed — asks for the other state. While enabling, a press asks for a
// shutdown. While shutting down a press does nothing, so a second press by
// mistake can't turn the system back on.
void Shutdown::pbPressed(void)
{
    if((state == Running) || (state == Enabling)) emit ShutdownSystem();
    else if(state == IsShutdown) emit EnableSystem();
}
