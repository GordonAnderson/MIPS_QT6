// =============================================================================
// positiontool.cpp
//
// PositionTool — shows and tries control positions, see positiontool.h.
//
// Positions are those of the cfg line plus the distance dragged, not those of the
// widgets, because some controls place their widgets with an offset.
//
// Author:      Gordon Anderson, GAA Custom Electronics, LLC
// Created:     December 2026
//
// Copyright 2026 GAA Custom Electronics, LLC. All rights reserved.
// =============================================================================
#include "positiontool.h"

#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QFileInfo>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QScreen>
#include <QScrollBar>
#include <QTabBar>

// xField — most commands end with x and y, these have more fields after them.
int PanelItem::xField(const QStringList &fields)
{
    static const QMap<QString, int> known = {
        {"GROUPBOX", 4}, {"TAB", 4}, {"ADCCHANNEL", 4}, {"DACCHANNEL", 4}, {"DIOCHANNEL", 4}, {"CCONTROL", 8}};
    static const QStringList last = {
        "PLOTDATA", "IMAGEBOX", "DEVICE", "TEXTLABEL", "TABLE", "SLIDER", "RFCHANNEL", "RFCCHANNEL", "CPANEL", "DCBCHANNEL",
        "DCBOFFSET", "DCBENABLE", "ESICHANNEL", "ARBCHANNEL", "RFAMP", "MODCHANNEL", "SCRIPTBUTTON", "CPBUTTON", "STATUSLIGHT",
        "TEXTMESSAGE", "TIMING", "EVENTCONTROL", "SHUTDOWN", "SAVELOAD", "COMPRESSOR", "MIPSCOMMS", "SCRIPT", "DCBGROUPS"};
    if(fields.isEmpty()) return 0;
    QString cmd = fields[0].toUpper();
    int     x   = known.value(cmd, last.contains(cmd) ? int(fields.count()) - 2 : 0);
    return x > 0 && x + 1 < fields.count() ? x : 0;
}

PositionTool::PositionTool(QWidget *panel, const QList<PanelItem> &panelItems)
    : QObject(panel), panel(panel), items(panelItems)
{
    for(int i = 0; i < items.count(); i++) moved.append(QPoint());
    text = new QLabel(panel, Qt::ToolTip | Qt::WindowTransparentForInput);
    text->setAttribute(Qt::WA_ShowWithoutActivating);
    text->setStyleSheet("QLabel { color: black; background-color: rgb(255,255,220); border: 1px solid gray; padding: 4px; }");
    frame = new QWidget(panel);
    frame->setObjectName("PositionFrame");
    frame->setAttribute(Qt::WA_TransparentForMouseEvents);
    frame->setAttribute(Qt::WA_StyledBackground);
    frame->setStyleSheet("#PositionFrame { border: 2px solid rgb(90,90,255); background: transparent; }");
    frame->hide();
    if(QApplication::focusWidget() != nullptr && QApplication::focusWidget()->window() == panel) QApplication::focusWidget()->clearFocus();
    qApp->installEventFilter(this);
    // Labels and buttons don't report the mouse moving over them, so look where it is
    connect(&timer, &QTimer::timeout, this, &PositionTool::update);
    timer.start(50);
}

// ~PositionTool — puts everything back where the cfg has it.
PositionTool::~PositionTool()
{
    qApp->removeEventFilter(this);
    for(int i = 0; i < items.count(); i++)
        foreach(const QPointer<QWidget> &part, items[i].parts) if(part) part->move(part->pos() - moved[i]);
    delete text;
    delete frame;
}

// area — the space an item takes, in panel coordinates. Empty if it can't be seen.
QRect PositionTool::area(const PanelItem &item) const
{
    QRect res;

    foreach(const QPointer<QWidget> &part, item.parts)
    {
        if(!part || !part->isVisible()) continue;
        QRect r(part->mapTo(panel, QPoint(0, 0)), part->size());
        // Only what its containers don't cut off
        for(QWidget *w = part->parentWidget(); w != nullptr && w != panel; w = w->parentWidget())
            r = r.intersected(QRect(w->mapTo(panel, QPoint(0, 0)), w->size()));
        res = res.united(r);
    }
    return res;
}

// find — the smallest item at a point, that is the innermost. -1 if there is none.
int PositionTool::find(QPoint point) const
{
    int res = -1, size = 0;

    for(int i = 0; i < items.count(); i++)
    {
        QRect r = area(items[i]);
        if(!r.contains(point)) continue;
        int s = r.width() * r.height();
        if(res >= 0 && s > size) continue;      // the later one of two the same, it is on top
        res  = i;
        size = s;
    }
    return res;
}

// emptyPlace — the x,y a new control would need to be at a point, and the name of
// the group or page it would be in.
QPoint PositionTool::emptyPlace(QPoint point, QString *container) const
{
    QWidget *in = panel;
    int     size = 0;

    foreach(const PanelItem &item, items)
    {
        QWidget    *w   = item.inside;
        QTabWidget *tab = qobject_cast<QTabWidget *>(w);
        if(tab != nullptr) w = tab->currentWidget();
        if(w == nullptr || !w->isVisible() || !area(item).contains(point)) continue;
        if(!QRect(w->mapTo(panel, QPoint(0, 0)), w->size()).contains(point)) continue;
        int s = w->width() * w->height();
        if(in != panel && s > size) continue;
        in   = w;
        size = s;
    }
    *container = in == panel ? QString() : in->objectName();
    return in->mapFrom(panel, point);
}

/*! \brief PositionTool::describe
 * The text shown for a point of the panel.
 */
QString PositionTool::describe(QPoint point)
{
    QString container, res;
    int     i = dragging ? dragged : find(point);
    auto    xy = [](QPoint p) { return QString::number(p.x()) + "," + QString::number(p.y()); };

    if(!dragging && (i < 0 || items[i].inside))
    {
        QPoint p = emptyPlace(point, &container);
        res = "Here: " + xy(p) + (container.isEmpty() ? QString() : " in " + container);
        if(i < 0) return res;
        res += "\n\n";
    }
    const PanelItem &item = items[i];
    QRect r;
    foreach(const QPointer<QWidget> &part, item.parts) if(part) r = r.united(part->geometry());
    res += item.command + (item.name.isEmpty() ? QString() : "  " + item.name) + "\n";
    res += "x,y: " + xy(item.at + moved[i]);
    if(!moved[i].isNull()) res += "  (cfg has " + xy(item.at) + ")";
    if(dragging && area(item).isEmpty()) res += "\noutside its group or page, it can't be seen there";
    res += "\nsize: " + QString::number(r.width()) + " x " + QString::number(r.height()) + "\n";
    res += QFileInfo(item.place.file).fileName() + " line " + QString::number(item.place.line);
    foreach(const QString &via, item.place.via) res += "\n" + via;
    return res;
}

void PositionTool::hideText(void)
{
    text->hide();
    frame->hide();
}

// showAt — shows the text beside a point of the panel, on the same screen.
void PositionTool::showAt(QPoint point)
{
    int i = dragging ? dragged : find(point);

    if(i >= 0)
    {
        frame->setGeometry(area(items[i]).adjusted(-2, -2, 2, 2));
        frame->raise();
    }
    frame->setVisible(i >= 0);
    text->setText(describe(point));
    text->adjustSize();
    QPoint  at = panel->mapToGlobal(point) + QPoint(16, 16);
    QScreen *screen = panel->screen();
    if(screen != nullptr)
    {
        QRect s = screen->availableGeometry();
        if(at.x() + text->width() > s.right())   at.setX(at.x() - text->width() - 32);
        if(at.y() + text->height() > s.bottom()) at.setY(at.y() - text->height() - 32);
    }
    text->move(at);
    text->show();
}

// update — follows the mouse while it is over the panel and nothing covers it.
void PositionTool::update(void)
{
    if(dragged >= 0) return;            // the drag does it
    QPoint  global = QCursor::pos();
    QWidget *under = QApplication::widgetAt(global);
    if(!panel->isVisible() || QApplication::activePopupWidget() != nullptr || QApplication::activeModalWidget() != nullptr ||
       under == nullptr || (under->window() != panel && under != text)) { hideText(); return; }
    showAt(panel->mapFromGlobal(global));
}

void PositionTool::copy(QPoint at, const QString &what)
{
    QString xy = QString::number(at.x()) + "," + QString::number(at.y());

    QApplication::clipboard()->setText(xy);
    emit copied(xy + what);
}

// eventFilter — sees the events of the whole application. Those for this panel stop
// here, except for changing the tab page and scrolling.
bool PositionTool::eventFilter(QObject *object, QEvent *event)
{
    QWidget *widget = qobject_cast<QWidget *>(object);
    if(widget == nullptr || widget->window() != panel) return false;

    switch(event->type())
    {
    case QEvent::KeyPress:
        if(static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) emit finished();
        return true;
    case QEvent::KeyRelease:
    case QEvent::ShortcutOverride:
    case QEvent::ContextMenu:
    case QEvent::Wheel:
    case QEvent::MouseButtonDblClick:
        return true;
    case QEvent::MouseButtonPress:
    case QEvent::MouseMove:
    case QEvent::MouseButtonRelease:
        break;
    default:
        return false;
    }
    if(dragged < 0 && (qobject_cast<QTabBar *>(widget) != nullptr || qobject_cast<QScrollBar *>(widget) != nullptr)) return false;

    QMouseEvent *mouse = static_cast<QMouseEvent *>(event);
    QPoint      point  = panel->mapFromGlobal(mouse->globalPosition().toPoint());
    if(event->type() == QEvent::MouseButtonPress)
    {
        if(mouse->button() == Qt::RightButton && dragged < 0)
        {
            hideText();
            // Queued, the menu may end this tool
            QMetaObject::invokeMethod(this, [this, point]() { emit menuRequested(point); }, Qt::QueuedConnection);
        }
        if(mouse->button() == Qt::LeftButton)
        {
            dragging  = false;
            dragStart = point;
            dragged   = find(point);
            if(dragged >= 0) dragFrom = moved[dragged];
            else
            {
                QString container;
                copy(emptyPlace(point, &container), "");
            }
        }
        return true;
    }
    if(dragged < 0) return true;
    QPoint by = point - dragStart;
    if(event->type() == QEvent::MouseMove)
    {
        if(!dragging && by.manhattanLength() < 4) return true;
        dragging = true;
        QPoint step = dragFrom + by - moved[dragged];
        foreach(const QPointer<QWidget> &part, items[dragged].parts) if(part) part->move(part->pos() + step);
        moved[dragged] += step;
        showAt(point);
        return true;
    }
    if(mouse->button() != Qt::LeftButton) return true;
    // Released: copy where it is now, or for a click inside a group the place clicked
    const PanelItem &item = items[dragged];
    QString container;
    QPoint  empty = emptyPlace(point, &container);
    if(!dragging && item.inside) copy(empty, container.isEmpty() ? QString() : ", a place in " + container);
    else copy(item.at + moved[dragged], item.name.isEmpty() ? " of the " + item.command : " of " + item.name);
    dragged  = -1;
    dragging = false;
    return true;
}
