// =============================================================================
// cfgmessages.cpp
//
// CfgMessages — lists the errors and warnings of a cfg file, see cfgmessages.h.
//
// Author:      Gordon Anderson, GAA Custom Electronics, LLC
// Created:     December 2026
//
// Copyright 2026 GAA Custom Electronics, LLC. All rights reserved.
// =============================================================================
#include "cfgmessages.h"

#include <QApplication>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

CfgMessages::CfgMessages(const QString &cfgFile, const QStringList &errors, const QStringList &warnings)
    : QDialog(nullptr)
{
    QString name = QFileInfo(cfgFile).fileName();
    QString text = errors.join("\n");

    if(!warnings.isEmpty())
    {
        if(!errors.isEmpty()) text += "\n\nWarnings\n";
        text += warnings.join("\n");
    }
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(name);
    resize(760, 320);

    QLabel *title = new QLabel(errors.isEmpty() ? name + " was loaded, with warnings:"
                                                : name + " was not loaded. Correct these errors and load it again:");
    title->setWordWrap(true);
    QPlainTextEdit *list = new QPlainTextEdit(text);
    list->setReadOnly(true);
    list->setLineWrapMode(QPlainTextEdit::NoWrap);
    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    QPushButton      *copy    = buttons->addButton("Copy", QDialogButtonBox::ActionRole);
    connect(copy, &QPushButton::clicked, this, [text]() { QApplication::clipboard()->setText(text); });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->addWidget(title);
    layout->addWidget(list);
    layout->addWidget(buttons);
}

/*! \brief CfgMessages::closeAll
 * Closes the windows of earlier loads, whose messages may no longer be true.
 */
void CfgMessages::closeAll(void)
{
    foreach(QWidget *widget, QApplication::topLevelWidgets())
        if(qobject_cast<CfgMessages *>(widget) != nullptr) widget->close();
}
