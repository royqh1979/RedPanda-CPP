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
#include "../settings/codeformattersettings.h"
#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QLabel>

using QSynedit::InputFormatAction;
using QSynedit::InputFormatOptions;

namespace {
bool InputFormatOptions::* const kOnMembers[] = {
    &InputFormatOptions::onEnter,
    &InputFormatOptions::onPaste,
    &InputFormatOptions::onDrop,
    &InputFormatOptions::onBraceHash,
    &InputFormatOptions::onColon,
    &InputFormatOptions::onStar
};

InputFormatAction InputFormatOptions::* const kActionMembers[] = {
    &InputFormatOptions::enterAction,
    &InputFormatOptions::pasteAction,
    &InputFormatOptions::dropAction,
    &InputFormatOptions::braceHashAction,
    &InputFormatOptions::colonAction,
    &InputFormatOptions::starAction
};

const char *const kCheckNames[] = {
    "chkOnEnter", "chkOnPaste", "chkOnDrop", "chkOnBraceHash", "chkOnColon", "chkOnStar"
};

const char *const kComboNames[] = {
    "cbEnterAction", "cbPasteAction", "cbDropAction", "cbBraceHashAction", "cbColonAction", "cbStarAction"
};
}

AutoFormatWidget::AutoFormatWidget(ColorManager *colorManager, const QString &name,
                                   const QString &group, IconsManager *iconsManager,
                                   QWidget *parent) :
    SettingsWidget(name, group, iconsManager, parent),
    ui(new Ui::AutoFormatWidget)
{
    Q_UNUSED(colorManager);
    ui->setupUi(this);

    mFollowDocIndent = new QCheckBox(tr("Use document indent style to calculate indentation"), this);
    mFollowDocIndent->setObjectName(QStringLiteral("chkIndentFromEditor"));
    mFollowDocIndent->setToolTip(tr("When enabled, auto-format and code reformat use the document's own indent type and width; otherwise they use the Code Formatter indent type and width."));
    ui->verticalLayout->insertWidget(0, mFollowDocIndent);

    auto *lblTrigger = new QLabel(tr("Trigger"), this);
    auto *lblAction = new QLabel(tr("Action"), this);
    ui->triggersGrid->addWidget(lblTrigger, 0, 0);
    ui->triggersGrid->addWidget(lblAction, 0, 1);

    const QStringList labels{
        tr("On Enter"),
        tr("On Paste"),
        tr("On text drop"),
        tr("On '{' / '}' / '#'"),
        tr("On ':'"),
        tr("On '*'")
    };
    const int count = int(sizeof(kOnMembers) / sizeof(kOnMembers[0]));
    mScenarioChecks.reserve(count);
    mScenarioCombos.reserve(count);
    for (int i = 0; i < count; ++i) {
        auto *cb = new QCheckBox(labels.value(i), this);
        cb->setObjectName(QString::fromLatin1(kCheckNames[i]));
        auto *combo = new QComboBox(this);
        combo->setObjectName(QString::fromLatin1(kComboNames[i]));
        combo->addItem(tr("Auto indent"), int(InputFormatAction::AutoIndent));
        combo->addItem(tr("Auto format"), int(InputFormatAction::AutoFormat));
        combo->addItem(tr("Keep unchanged"), int(InputFormatAction::KeepUnchanged));
        const int row = i + 1;
        ui->triggersGrid->addWidget(cb, row, 0);
        ui->triggersGrid->addWidget(combo, row, 1);
        mScenarioChecks.append(cb);
        mScenarioCombos.append(combo);
        connect(cb, &QCheckBox::toggled, combo, &QWidget::setEnabled);
    }
    ui->triggersGrid->setColumnStretch(2, 1);
}

AutoFormatWidget::~AutoFormatWidget()
{
    delete ui;
}

void AutoFormatWidget::doLoad()
{
    if (!pSettings)
        return;
    mFollowDocIndent->setChecked(pSettings->codeFormatter().formatOptions().indentFromEditor);
    const InputFormatOptions opt = pSettings->editor().inputFormatOptions();
    const int count = mScenarioChecks.size();
    for (int i = 0; i < count; ++i) {
        const bool on = opt.*kOnMembers[i];
        const int av = int(opt.*kActionMembers[i]);
        mScenarioChecks[i]->setChecked(on);
        QComboBox *combo = mScenarioCombos[i];
        const int idx = combo->findData(av);
        combo->setCurrentIndex(idx >= 0 ? idx : 0);
        combo->setEnabled(on);
    }
}

void AutoFormatWidget::doSave()
{
    if (!pSettings)
        return;
    InputFormatOptions opt = pSettings->editor().inputFormatOptions();
    const int count = mScenarioChecks.size();
    for (int i = 0; i < count; ++i) {
        opt.*kOnMembers[i] = mScenarioChecks[i]->isChecked();
        const QVariant data = mScenarioCombos[i]->currentData();
        if (data.isValid())
            opt.*kActionMembers[i] = static_cast<InputFormatAction>(data.toInt());
    }
    pSettings->editor().setInputFormatOptions(opt);
    pSettings->editor().save();

    CodeFormat::FormatOptions fmt = pSettings->codeFormatter().formatOptions();
    fmt.indentFromEditor = mFollowDocIndent->isChecked();
    pSettings->codeFormatter().setFormatOptions(fmt);
    pSettings->codeFormatter().save();

    if (pMainWindow)
        pMainWindow->updateEditorSettings();
}
