/*
 * Copyright (C) 2026 Roy Qu (royqh1979@gmail.com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
#include "autoformatwidget.h"
#include "ui_autoformatwidget.h"
#include "../settings.h"
#include "../mainwindow.h"
#include "../settings/editorsettings.h"
#include <QCheckBox>
#include <QComboBox>
#include <QGroupBox>

AutoFormatWidget::AutoFormatWidget(ColorManager *colorManager, const QString &name,
                                   const QString &group, IconsManager *iconsManager,
                                   QWidget *parent) :
    SettingsWidget(name, group, iconsManager, parent),
    ui(new Ui::AutoFormatWidget)
{
    Q_UNUSED(colorManager);
    ui->setupUi(this);

    ui->cbAction->addItem(tr("Auto indent"), int(QSynedit::InputFormatAction::AutoIndent));
    ui->cbAction->addItem(tr("Auto format"), int(QSynedit::InputFormatAction::AutoFormat));
    ui->cbAction->addItem(tr("Keep unchanged"), int(QSynedit::InputFormatAction::KeepUnchanged));

    connect(ui->chkAutoIndent, &QCheckBox::toggled, this, [this](bool on) {
        ui->grpTriggers->setEnabled(on);
    });
}

AutoFormatWidget::~AutoFormatWidget()
{
    delete ui;
}

void AutoFormatWidget::doLoad()
{
    if (!pSettings)
        return;
    const QSynedit::InputFormatOptions opt = pSettings->editor().inputFormatOptions();
    ui->chkAutoIndent->setChecked(pSettings->editor().autoIndent());
    ui->chkOnEnter->setChecked(opt.onEnter);
    ui->chkOnPaste->setChecked(opt.onPaste);
    const int idx = ui->cbAction->findData(int(opt.action));
    ui->cbAction->setCurrentIndex(idx >= 0 ? idx : ui->cbAction->findData(int(QSynedit::InputFormatAction::AutoFormat)));
    ui->grpTriggers->setEnabled(ui->chkAutoIndent->isChecked());
}

void AutoFormatWidget::doSave()
{
    if (!pSettings)
        return;
    QSynedit::InputFormatOptions opt = pSettings->editor().inputFormatOptions();
    opt.onEnter = ui->chkOnEnter->isChecked();
    opt.onPaste = ui->chkOnPaste->isChecked();
    const QVariant data = ui->cbAction->currentData();
    if (data.isValid())
        opt.action = static_cast<QSynedit::InputFormatAction>(data.toInt());
    pSettings->editor().setAutoIndent(ui->chkAutoIndent->isChecked());
    pSettings->editor().setInputFormatOptions(opt);
    pSettings->editor().save();
    if (pMainWindow)
        pMainWindow->updateEditorSettings();
}
