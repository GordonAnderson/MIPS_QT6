// =============================================================================
// ccontrol.cpp
//
// Ccontrol — generic configurable control widget for the MIPS custom control
// panel. Extracted from controlpanel.cpp/.h during Phase 3 refactoring.
//
// Supports control types: LineEdit, CheckBox, Button, ComboBox.
// Each type has configurable Get, Set, and Readback MIPS commands.
//
// Depends on:  ccontrol.h, Utilities.h
// Author:      Gordon Anderson, GAA Custom Electronics, LLC
// Revised:     March  2026 — Phase 3 extraction
//              May 15 2026 - Disable update is not visable
//
// Copyright 2026 GAA Custom Electronics, LLC. All rights reserved.
// =============================================================================

#include "ccontrol.h"
#include "Utilities.h"

// -----------------------------------------------------------------------------
// Constructor — stores parent widget, control name, MIPS parameter name, type,
// and MIPS commands. Underscore characters in command strings are converted to
// commas to allow comma-containing commands to be represented in flat config
// files.
// -----------------------------------------------------------------------------
Ccontrol::Ccontrol(QWidget *parent, QString name, QString MIPSname, QString Type,
                   QString Gcmd, QString Scmd, QString RBcmd, QString Units, int x, int y)
    : QWidget(parent)
{
    p           = parent;
    Title       = name;
    MIPSnm      = MIPSname;
    GetCmd      = Gcmd.replace("_", ",");
    SetCmd      = Scmd.replace("_", ",");
    ReadbackCmd = RBcmd.replace("_", ",");
    UnitsText   = Units;
    Ctype       = Type;
    X           = x;
    Y           = y;
    comms       = nullptr;
    Step        = 1.0;
    isShutdown  = false;
    Updating    = false;
    UpdateOff   = false;
    ShutdownValue.clear();
    Dtype    = "Double";
    comboBox = nullptr;
}

// eventFilter — handles widget drag (moveWidget) and mouse-wheel value
// adjustment (adjustValue). String-typed controls pass directly through.
bool Ccontrol::eventFilter(QObject *obj, QEvent *event)
{
    if (obj == frmCc)    if (moveWidget(obj, frmCc,    frmCc,    event)) return true;
    if (obj == pbButton) if (moveWidget(obj, pbButton, pbButton, event)) return true;

    if (Dtype.toUpper() == "STRINGL") return QObject::eventFilter(obj, event);
    if (Dtype.toUpper() == "STRING")  return QObject::eventFilter(obj, event);
    if (Updating) return true;
    UpdateOff = true;
    if (adjustValue(obj, Vsp, event, Step))
    {
        UpdateOff = false;
        return true;
    }
    UpdateOff = false;
    return QObject::eventFilter(obj, event);
}

// Show — creates the appropriate UI widgets for the configured control type
// and installs event filters so the widget can be repositioned by dragging.
//
// LineEdit: one or two QLineEdits (setpoint and optional readback).
// CheckBox: a single checkbox labelled with Title.
// Button:   a push button labelled with Title.
// ComboBox: a labelled combo box with optional units label.
void Ccontrol::Show(void)
{
    updateCount = generateRandomInt(1, skipCount);
    if (Ctype == "LineEdit")
    {
        frmCc    = new QFrame(p);
        labels[0] = new QLabel(Title, frmCc);
        labels[0]->setGeometry(0, 0, 59, 16);
        labels[1] = new QLabel(UnitsText, frmCc);
        // If readback command or set command is empty there is only one line-edit box,
        // otherwise there are two.
        if (SetCmd.isEmpty() || ReadbackCmd.isEmpty())
        {
            if (Dtype.toUpper() == "STRINGL") frmCc->setGeometry(X, Y, 400, 21);
            else                              frmCc->setGeometry(X, Y, 175, 21);
            if (SetCmd.isEmpty())
            {
                Vrb = new QLineEdit(frmCc);
                Vrb->setGeometry(70, 0, 70, 21);
                Vrb->setReadOnly(true);
            }
            else if (ReadbackCmd.isEmpty())
            {
                Vsp = new QLineEdit(frmCc);
                if (Dtype.toUpper() == "STRINGL") Vsp->setGeometry(70, 0, 300, 21);
                else                              Vsp->setGeometry(70, 0, 70, 21);
                if (Dtype.toUpper() == "DOUBLE") Vsp->setValidator(new QDoubleValidator);
                Vsp->setToolTip(MIPSnm + "," + SetCmd);
                connect(Vsp, &QLineEdit::returnPressed,   this, [this]() {Vsp->setModified(true);});
                connect(Vsp, &QLineEdit::editingFinished, this, &Ccontrol::VspChange);
            }
            labels[1]->setGeometry(150, 0, 30, 16);
        }
        else
        {
            frmCc->setGeometry(X, Y, 245, 21);
            Vsp = new QLineEdit(frmCc);
            Vsp->setGeometry(70, 0, 70, 21);
            Vrb = new QLineEdit(frmCc);
            Vrb->setGeometry(140, 0, 70, 21);
            Vrb->setReadOnly(true);
            labels[1]->setGeometry(220, 0, 30, 16);
            Vsp->setToolTip(MIPSnm + "," + SetCmd);
            connect(Vsp, &QLineEdit::returnPressed,   this, [this]() {Vsp->setModified(true);});
            connect(Vsp, &QLineEdit::editingFinished, this, &Ccontrol::VspChange);
        }
    }
    if (Ctype == "CheckBox")
    {
        frmCc  = new QFrame(p);
        frmCc->setGeometry(X, Y, 241, 21);
        chkBox = new QCheckBox(frmCc);
        chkBox->setGeometry(0, 0, 200, 21);
        chkBox->setText(Title);
        connect(chkBox, &QCheckBox::checkStateChanged, this, &Ccontrol::chkBoxStateChanged);
    }
    if (Ctype == "Button")
    {
        pbButton = new QPushButton(Title, p);
        pbButton->setGeometry(X, Y, 150, 32);
        pbButton->setAutoDefault(false);
        connect(pbButton, &QPushButton::pressed, this, &Ccontrol::pbButtonPressed);
    }
    if (Ctype == "ComboBox")
    {
        frmCc    = new QFrame(p);
        frmCc->setGeometry(X, Y, 241, 21);
        labels[0] = new QLabel(Title, frmCc);
        labels[0]->setGeometry(0, 0, 59, 16);
        comboBox = new QComboBox(frmCc);
        comboBox->setGeometry(70, 0, 70, 21);
        labels[1] = new QLabel(UnitsText, frmCc);
        labels[1]->setGeometry(150, 0, 30, 16);
        connect(comboBox, &QComboBox::currentIndexChanged, this, &Ccontrol::comboBoxChanged);
    }
    if (frmCc != nullptr)
    {
        frmCc->installEventFilter(this);
        frmCc->setMouseTracking(true);
    }
    if (labels[0] != nullptr)
    {
        labels[0]->installEventFilter(this);
        labels[0]->setMouseTracking(true);
    }
    if (pbButton != nullptr)
    {
        pbButton->installEventFilter(this);
        pbButton->setMouseTracking(true);
    }
    if (Vsp != nullptr)
    {
        Vsp->installEventFilter(this);
        Vsp->setMouseTracking(true);
    }
}

// Update — polls the hardware for the current value and updates the UI.
// Updates are throttled by skipCount to reduce communication load; the first
// update after Show() always runs regardless of the counter.
void Ccontrol::Update(void)
{
    QString res;

    if (++updateCount > skipCount) updateCount = 1;
    if (comms == nullptr) return;
    comms->rb.clear();
    if (Ctype == "LineEdit")
    {
        if (!ReadbackCmd.isEmpty())
        {
            if((Vrb->isVisible()) || (forceUpdate))
            {
                forceUpdate = false;
                res = comms->SendMess(ReadbackCmd + "\n");
                if (res == "") return;
                Vrb->setText(res);
            }
        }
        if (!GetCmd.isEmpty())
        {
            if((!Vsp->isVisible()) && !firstUpdate) return;
            if ((updateCount != 1) && !firstUpdate) return;
            firstUpdate = false;
            res = comms->SendMess(GetCmd + "\n");
            if (res == "") return;
            if (!Vsp->hasFocus()) Vsp->setText(res);
        }
    }
    if (Ctype == "CheckBox")
    {
        // If there is a readback string it is the update command. The string
        // contains the checked and unchecked responses delimited by commas.
        if (!ReadbackCmd.isEmpty())
        {
            QStringList resList = ReadbackCmd.split(",");
            if (resList.count() >= 3)
            {
                if((!chkBox->isVisible()) && !firstUpdate) return;
                if ((updateCount != 1) && !firstUpdate) return;
                firstUpdate = false;
                if (resList.count() == 3) res = comms->SendMess(resList[0] + "\n");
                if (resList.count() == 4) res = comms->SendMess(resList[0] + "," + resList[1] + "\n");
                if (resList.count() == 5) res = comms->SendMess(resList[0] + "," + resList[1] + "," + resList[2] + "\n");
                chkBox->blockSignals(true);
                if (res == resList[resList.count() - 2]) chkBox->setChecked(true);
                else if (res == resList[resList.count() - 1]) chkBox->setChecked(false);
                chkBox->blockSignals(false);
            }
            frmCc->repaint();
        }
    }
    if (Ctype == "ComboBox")
    {
        if (!GetCmd.isEmpty())
        {
            if((!comboBox->isVisible()) && !firstUpdate) return;
            if ((updateCount != 1) && !firstUpdate) return;
            firstUpdate = false;
            res = comms->SendMess(GetCmd + "\n");
            if (res == "") return;
            int i = comboBox->findText(res.trimmed());
            if (i < 0) return;
            comboBox->setCurrentIndex(i);
        }
        frmCc->repaint();
    }
}

// Report — returns a string representation of the current control state for
// save/restore operations. Format varies by control type.
QString Ccontrol::Report(void)
{
    QString res;

    res.clear();
    if (p->objectName() != "") res = p->objectName() + ".";
    res += Title;
    if (Ctype == "LineEdit")
    {
        if (!GetCmd.isEmpty() || !SetCmd.isEmpty())
        {
            res += "," + Vsp->text();
            if (isShutdown) res += "," + ActiveValue;
            else            res += "," + Vsp->text();
        }
        if (!ReadbackCmd.isEmpty()) res += "," + Vrb->text();
        return res;
    }
    if (Ctype == "CheckBox")
    {
        bool checked = isShutdown ? (ActiveValue == "TRUE") : chkBox->isChecked();
        if (!ReadbackCmd.isEmpty())
        {
            QStringList resList = ReadbackCmd.split(",");
            if (resList.count() >= 3)
            {
                if (checked) return res + "," + resList[resList.count() - 2];
                else                     return res + "," + resList[resList.count() - 1];
            }
        }
        if (checked) return res + "," + "TRUE";
        else                     return res + "," + "FALSE";
    }
    if (Ctype == "ComboBox")
    {
        return res + "," + (isShutdown ? ActiveValue : comboBox->currentText());
    }
    return "";
}

// setCheckBox — sets the check box, or while shut down the state it will go back to.
void Ccontrol::setCheckBox(bool on)
{
    if (isShutdown) ActiveValue = on ? "TRUE" : "FALSE";
    else            chkBox->setChecked(on);
}

// SetValues — restores the control state from a save-file line. Returns true
// if the prefix matches this control, false otherwise.
bool Ccontrol::SetValues(QString strVals)
{
    QStringList resList;
    QString res;

    firstUpdate = true;
    res.clear();
    if (p->objectName() != "") res = p->objectName() + ".";
    res += Title;
    if (Ctype == "LineEdit")
    {
        if (!strVals.startsWith(res)) return false;
        resList = strVals.split(",");
        if (resList.count() < 2) return false;
        if (resList[0] != res) return false;
        if (SetCmd.isEmpty()) return false;
        if (isShutdown) ActiveValue = resList[1];
        else
        {
            Vsp->setText(resList[1]);
            Vsp->setModified(true);
            emit Vsp->editingFinished();
        }
        return true;
    }
    if (Ctype == "CheckBox")
    {
        if (!strVals.startsWith(res)) return false;
        resList = strVals.split(",");
        if (resList.count() < 2) return false;
        if (resList[0] != res) return false;
        if (!ReadbackCmd.isEmpty())
        {
            QStringList resCmd = ReadbackCmd.split(",");
            if (resCmd.count() >= 3)
            {
                // Mapped responses first; TRUE/FALSE is still accepted below so
                // method files written by earlier versions load correctly.
                if (resCmd[resCmd.count() - 2] == resList[1]) { setCheckBox(true);  return true; }
                if (resCmd[resCmd.count() - 1] == resList[1]) { setCheckBox(false); return true; }
            }
        }
        bool returnstate = true;
        if      (resList[1] == "TRUE")  setCheckBox(true);
        else if (resList[1] == "FALSE") setCheckBox(false);
        else returnstate = false;
        return returnstate;
    }
    if (Ctype == "ComboBox")
    {
        if (!strVals.startsWith(res)) return false;
        resList = strVals.split(",");
        if (resList.count() < 2) return false;
        if (resList[0] != res) return false;
        int i = comboBox->findText(resList[1].trimmed());
        if (i < 0) return false;
        if (isShutdown)
        {
            ActiveValue = resList[1].trimmed();
            return true;
        }
        comboBox->setCurrentIndex(i);
        comboBoxChanged(i);
        return true;
    }
    return false;
}

// Shutdown — for a LineEdit with a ShutdownValue in the cfg, saves the value and
// sends the ShutdownValue. A CheckBox, or a ComboBox with the choice FALSE, that has
// "enable" in its name is turned off. Everything else is left alone.
void Ccontrol::Shutdown(void)
{
    if (isShutdown) return;
    bool enable = Title.contains("ENABLE", Qt::CaseInsensitive);

    if ((Ctype == "LineEdit") && !ShutdownValue.isEmpty() && !SetCmd.isEmpty())
    {
        firstUpdate = true;     // read it even if it is on a page that is not showing
        Update();
        isShutdown  = true;
        ActiveValue = Vsp->text();
        Vsp->setText(ShutdownValue);
        Vsp->setModified(true);
        emit Vsp->editingFinished();
    }
    else if ((Ctype == "CheckBox") && enable)
    {
        firstUpdate = true;
        Update();
        isShutdown  = true;
        ActiveValue = chkBox->isChecked() ? "TRUE" : "FALSE";
        chkBox->setChecked(false);
    }
    else if ((Ctype == "ComboBox") && enable && (comboBox->findText("FALSE") >= 0))
    {
        firstUpdate = true;
        Update();
        isShutdown  = true;
        ActiveValue = comboBox->currentText();
        comboBox->setCurrentText("FALSE");
        comboBoxChanged(comboBox->currentIndex());
    }
    firstUpdate = true;
}

// Restore — puts back the value saved by Shutdown.
void Ccontrol::Restore(void)
{
    if (!isShutdown) return;
    isShutdown = false;
    if (Ctype == "LineEdit")
    {
        Vsp->setText(ActiveValue);
        Vsp->setModified(true);
        emit Vsp->editingFinished();
    }
    else if (Ctype == "CheckBox") chkBox->setChecked(ActiveValue == "TRUE");
    else if (Ctype == "ComboBox")
    {
        comboBox->setCurrentText(ActiveValue);
        comboBoxChanged(comboBox->currentIndex());
    }
    firstUpdate = true;
}

// SetList — populates the combo box with a comma-separated list of options.
void Ccontrol::SetList(QString strOptions)
{
    if (comboBox != nullptr)
    {
        comboBox->clear();
        QStringList resList = strOptions.split(",");
        for (int i = 0; i < resList.count(); i++)
        {
            comboBox->addItem(resList[i]);
        }
    }
}

// fieldWidth — returns the width in pixels of the control's active field.
int Ccontrol::fieldWidth(void)
{
    if (pbButton != nullptr) return pbButton->width();
    if (chkBox   != nullptr) return chkBox->width();
    if (comboBox != nullptr) return comboBox->width();
    if (Vsp      != nullptr) return Vsp->width();
    if (Vrb      != nullptr) return Vrb->width();
    return 0;
}

// setFieldWidth — sets the width in pixels of the control's field. The readback
// and units label move to stay right of the field. The frame only grows when its
// contents no longer fit, and never gets smaller than its original width.
void Ccontrol::setFieldWidth(int w)
{
    if (pbButton != nullptr) { pbButton->resize(w, pbButton->height()); return; }
    if (frmCc == nullptr) return;
    if (frameWidth == 0) frameWidth = frmCc->width();
    int right = 0;
    if (chkBox != nullptr)
    {
        chkBox->resize(w, chkBox->height());
        right = w;
    }
    else
    {
        right = 70;
        if (comboBox != nullptr) { comboBox->setGeometry(right, 0, w, 21); right += w; }
        if (Vsp      != nullptr) { Vsp->setGeometry(right, 0, w, 21);      right += w; }
        if (Vrb      != nullptr) { Vrb->setGeometry(right, 0, w, 21);      right += w; }
        labels[1]->move(right + 10, 0);
        if (!UnitsText.isEmpty()) right += 10 + labels[1]->width();
    }
    frmCc->resize(qMax(frameWidth, right), frmCc->height());
}

// ProcessCommand — handles text commands for reading or writing the control
// state, and for configuring scripting, colour, visibility, and MIPS commands.
// Returns "?" if the command does not match this control.
//
// Supported commands:
//   title              — returns the setpoint (LineEdit/ComboBox) or state (CheckBox)
//   title=val          — sets the value
//   title.readback     — returns the readback value (LineEdit only)
//   title.script=name  — assigns a script to the change event
//   title.scriptCall=x — assigns a script call string
//   title.color=c      — sets the frame background colour
//   title.hide=TRUE/FALSE — shows or hides the frame
//   title.width        — returns the width, in pixels, of the control's field
//   title.width=n      — sets the width of the control's field, 20 to 2000 pixels.
//                        The field is the combo box, line edit, check box or
//                        button; with a setpoint and a readback both are set.
//   title.getCmd=c     — overrides the Get command
//   title.setCmd=c     — overrides the Set command
//   title.rbCmd=c      — overrides the Readback command
//   title.mips=name    — overrides the MIPS parameter name
//   title.toolTip=text — sets the tooltip on the active widget
QString Ccontrol::ProcessCommand(QString cmd)
{
    QString res;

    res.clear();
    if (p->objectName() != "") res = p->objectName() + ".";
    res += Title;
    QStringList resList = cmd.split("=");
    if ((resList.count() == 2) && (resList[0] == res + ".script"))
    {
        scriptName = resList[1].trimmed();
        return "";
    }
    if ((resList.count() == 2) && (resList[0] == res + ".scriptCall"))
    {
        scriptCall = resList[1].trimmed();
        return "";
    }
    if ((resList.count() == 2) && (resList[0] == res + ".color"))
    {
        if (frmCc != nullptr) frmCc->setStyleSheet("background-color: " + resList[1].trimmed());
        return "";
    }
    if ((resList.count() == 2) && (resList[0] == res + ".hide"))
    {
        if (frmCc != nullptr)
        {
            if      (resList[1].toUpper() == "TRUE")  frmCc->setVisible(false);
            else if (resList[1].toUpper() == "FALSE") frmCc->setVisible(true);
            else return "?";
        }
        return "";
    }
    if (cmd.trimmed() == res + ".width") return QString::number(fieldWidth());
    if ((resList.count() == 2) && (resList[0].trimmed() == res + ".width"))
    {
        bool ok;
        int  w = resList[1].trimmed().toInt(&ok);
        if (!ok || (w < 20) || (w > 2000)) return "?";
        setFieldWidth(w);
        return "";
    }
    if ((resList.count() == 2) && (resList[0] == res + ".getCmd"))
    {
        GetCmd = resList[1].trimmed();
        return "";
    }
    if ((resList.count() == 2) && (resList[0] == res + ".setCmd"))
    {
        SetCmd = resList[1].trimmed();
        return "";
    }
    if ((resList.count() == 2) && (resList[0] == res + ".rbCmd"))
    {
        ReadbackCmd = resList[1].trimmed();
        return "";
    }
    if ((resList.count() == 2) && (resList[0] == res + ".mips"))
    {
        MIPSnm = resList[1].trimmed();
        return "";
    }
    if (cmd.startsWith(res + ".toolTip"))
    {
        int startIndex = cmd.indexOf('=') + 1;
        if      (Ctype == "LineEdit")  Vsp->setToolTip(cmd.mid(startIndex));
        else if (Ctype == "CheckBox")  chkBox->setToolTip(cmd.mid(startIndex));
        else if (Ctype == "Button")    pbButton->setToolTip(cmd.mid(startIndex));
        else if (Ctype == "ComboBox")  comboBox->setToolTip(cmd.mid(startIndex));
        return "";
    }
    if (Ctype == "LineEdit")
    {
        if (!cmd.startsWith(res)) return "?";
        if (cmd == res)
        {
            firstUpdate = true;
            if (!SetCmd.isEmpty() || !GetCmd.isEmpty()) return Vsp->text();
            if (!ReadbackCmd.isEmpty()) return Vrb->text();
        }
        if (cmd == res + ".getCmd")  return GetCmd;
        if (cmd == res + ".setCmd")  return SetCmd;
        if (cmd == res + ".rbCmd")   return ReadbackCmd;
        if (cmd == res + ".mips")    return MIPSnm;
        if (cmd == res + ".script")  return scriptName;
        if (cmd == res + ".readback")
        {
            forceUpdate = true;
            if ((!SetCmd.isEmpty() || !GetCmd.isEmpty()) && !ReadbackCmd.isEmpty()) return Vrb->text();
            return "?";
        }
        QStringList resList = cmd.split("=");
        if ((resList.count() == 2) && !SetCmd.isEmpty() && (resList[0] == res) && (Vsp != nullptr))
        {
            Vsp->setText(resList[1].trimmed());
            Vsp->setModified(true);
            emit Vsp->editingFinished();
            firstUpdate = true;
            return "";
        }
        return "?";
    }
    if (Ctype == "CheckBox")
    {
        if (!cmd.startsWith(res)) return "?";
        if (cmd == res)
        {
            // Underscores were converted to commas in the constructor, so the
            // readback mapping is COMMAND[,arg1[,arg2]],CHECKED,UNCHECKED.
            if (!ReadbackCmd.isEmpty())
            {
                QStringList resCmd = ReadbackCmd.split(",");
                if (resCmd.count() >= 3)
                {
                    firstUpdate = true;
                    if (chkBox->isChecked()) return resCmd[resCmd.count() - 2];
                    else                     return resCmd[resCmd.count() - 1];
                }
            }
            if (chkBox->isChecked()) return "TRUE";
            else                     return "FALSE";
        }
        QStringList resList = cmd.split("=");
        if ((resList.count() == 2) && !SetCmd.isEmpty() && (resList[0] == res))
        {
            // Accept the mapped responses (e.g. HIGH/LOW) as well as TRUE/FALSE.
            if (!ReadbackCmd.isEmpty())
            {
                QStringList resCmd = ReadbackCmd.split(",");
                if (resCmd.count() >= 3)
                {
                    if      (resCmd[resCmd.count() - 2] == resList[1]) { firstUpdate = true; chkBox->setChecked(true);  return ""; }
                    else if (resCmd[resCmd.count() - 1] == resList[1]) { firstUpdate = true; chkBox->setChecked(false); return ""; }
                }
            }
            if      (resList[1] == "TRUE")  chkBox->setChecked(true);
            else if (resList[1] == "FALSE") chkBox->setChecked(false);
            else return "?";
            return "";
        }
        if ((resList.count() == 2) && (resList[0] == res + ".color"))
        {
            frmCc->setStyleSheet("background-color: " + resList[1].trimmed());
            return "";
        }
    }
    if (Ctype == "Button")
    {
        if (!cmd.startsWith(res)) return "?";
        if (cmd == res)
        {
            pbButtonPressed();
            return "";
        }
    }
    if (Ctype == "ComboBox")
    {
        if (!cmd.startsWith(res)) return "?";
        if (cmd == res) return comboBox->currentText();
        QStringList resList = cmd.split("=");
        if (resList.count() != 2) return "?";
        int i = comboBox->findText(resList[1].trimmed());
        if ((i < 0) || (resList[0] != res)) return "?";
        comboBox->setCurrentIndex(i);
        comboBoxChanged(i);
        firstUpdate = true;
        return "";
    }
    return "?";
}

// VspChange — called when the user presses Return in the setpoint line-edit.
// Sends the new value to the hardware and emits change() if a script is assigned.
void Ccontrol::VspChange(void)
{
    if (!Vsp->isModified()) return;
    updateCount = 0;
    QString res = SetCmd + "," + Vsp->text() + "\n";
    if (comms != nullptr) comms->SendCommand(res);
    Vsp->setModified(false);
    if (!scriptName.isEmpty()) emit change(scriptName);
}

// pbButtonPressed — sends the Set command to the hardware when the button is
// pressed, and emits change() if a script is assigned.
void Ccontrol::pbButtonPressed(void)
{
    pbButton->setFocus();
    pbButton->setDown(false);
    if (comms != nullptr) comms->SendCommand(SetCmd + "\n");
    if (!scriptName.isEmpty()) emit change(scriptName);
}

// chkBoxStateChanged — sends the Set or Get command to the hardware when the
// checkbox state changes, and emits change() if a script is assigned.
void Ccontrol::chkBoxStateChanged(Qt::CheckState state)
{
    chkBox->setFocus();
    if (comms != nullptr)
    {
        updateCount = 0;
        if      (state == Qt::Checked)   comms->SendCommand(SetCmd + "\n");
        else if (state == Qt::Unchecked) comms->SendCommand(GetCmd + "\n");
    }
    if (!scriptName.isEmpty()) emit change(scriptName);
}

// comboBoxChanged — sends the Set command with the selected item text to the
// hardware when the combo box selection changes, and emits change() if a
// script is assigned.
void Ccontrol::comboBoxChanged(int i)
{
    updateCount = 0;
    if (comms != nullptr) comms->SendCommand(SetCmd + "," + comboBox->itemText(i) + "\n");
    if (!scriptName.isEmpty()) emit change(scriptName);
}
