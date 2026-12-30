// =============================================================================
// positiontool.h
//
// PositionTool — "Show positions" for a version 2 control panel. While it is on,
// pointing at a control shows its name, position, size and the cfg line that made
// it. Dragging moves a control on the screen only and copies the new x,y. The
// mouse and keyboard don't reach the controls, and everything goes back to its
// place when it is turned off.
//
// Author:      Gordon Anderson, GAA Custom Electronics, LLC
// Created:     December 2026
//
// Copyright 2026 GAA Custom Electronics, LLC. All rights reserved.
// =============================================================================
#ifndef POSITIONTOOL_H
#define POSITIONTOOL_H

#include "cfgexpander.h"

#include <QLabel>
#include <QPointer>
#include <QTabWidget>
#include <QTimer>
#include <QWidget>

/*! \brief One cfg command with a position, and the widgets it made. */
struct PanelItem
{
    QString                 command;    //!< As written in the cfg, "DCBchannel".
    QString                 name;       //!< Full name, as a script uses it.
    CfgPlace                place;
    QPoint                  at;         //!< x,y from the cfg line.
    QList<QPointer<QWidget>> parts;
    QPointer<QWidget>       inside;     //!< For a GroupBox or Tab: what its controls are placed in.

    static int xField(const QStringList &fields);   //!< Index of the x field, y follows. 0: no position.
};

class PositionTool : public QObject
{
    Q_OBJECT

public:
    PositionTool(QWidget *panel, const QList<PanelItem> &panelItems);
    ~PositionTool();

    QString describe(QPoint point);     //!< Text for a point of the panel, in panel coordinates.

signals:
    void finished(void);                //!< Escape was pressed.
    void menuRequested(QPoint point);   //!< Right click, in panel coordinates.
    void copied(QString text);          //!< "12,40 of DC bias.CH1" was put on the clipboard.

protected:
    bool eventFilter(QObject *object, QEvent *event);

private:
    int     find(QPoint point) const;
    QPoint  emptyPlace(QPoint point, QString *container) const;
    QRect   area(const PanelItem &item) const;
    void    update(void);
    void    showAt(QPoint point);
    void    hideText(void);
    void    copy(QPoint at, const QString &what);

    QWidget          *panel;
    QList<PanelItem> items;
    QList<QPoint>    moved;             // how far each item has been dragged
    QTimer           timer;
    QLabel           *text;
    QWidget          *frame;            // outline around the control
    int              dragged = -1;
    bool             dragging = false;
    QPoint           dragStart;         // panel coordinates
    QPoint           dragFrom;          // moved[] at the start
};

#endif // POSITIONTOOL_H
