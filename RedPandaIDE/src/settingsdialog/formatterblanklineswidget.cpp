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
#include "formatterblanklineswidget.h"
#include "ui_formatterblanklineswidget.h"
#include "../settings.h"
#include "../settings/codeformattersettings.h"
#include <QCheckBox>
#include <QComboBox>
#include <QFontDatabase>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <qsynedit/syntaxer/cpp.h>

using namespace CodeFormat;

FormatterBlankLinesWidget::FormatterBlankLinesWidget(ColorManager *colorManager, const QString &name,
                                                     const QString &group, IconsManager *iconsManager,
                                                     QWidget *parent) :
    SettingsWidget(name, group, iconsManager, parent),
    ui(new Ui::FormatterBlankLinesWidget)
{
    Q_UNUSED(colorManager);
    ui->setupUi(this);
    ui->editDemo->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));

    const QStringList labels{
        tr("Function definitions"),
        tr("Classes (class)"),
        tr("Structs (struct)"),
        tr("Unions (union)"),
        tr("Enumerations (enum)"),
        tr("Namespaces"),
        tr("extern linkage blocks")
    };
    mModeCombos.reserve(int(DefBlankCategory::Count));
    for (int i = 0; i < int(DefBlankCategory::Count); ++i) {
        auto *combo = new QComboBox(this);
        combo->addItem(tr("Keep unchanged"), int(AfterDefBlankMode::Keep));
        combo->addItem(tr("Add blank line"), int(AfterDefBlankMode::Ensure));
        combo->addItem(tr("Remove blank lines"), int(AfterDefBlankMode::Remove));
        ui->afterDefLayout->addRow(labels.value(i), combo);
        mModeCombos.append(combo);
        connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            if (mLoading)
                return;
            mOptions = collectOptions();
            scheduleDemo();
        });
    }

    mDemoTimer.setSingleShot(true);
    mDemoTimer.setInterval(250);
    connect(&mDemoTimer, &QTimer::timeout, this, &FormatterBlankLinesWidget::updateDemo);

    connect(ui->chkCompressBlankLines, &QCheckBox::toggled, this, [this](bool on) {
        ui->spinMaxBlankLines->setEnabled(on);
        ui->labelBlankUnit->setEnabled(on);
        if (mLoading)
            return;
        mOptions = collectOptions();
        scheduleDemo();
    });
    connect(ui->spinMaxBlankLines, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) {
        if (mLoading)
            return;
        mOptions = collectOptions();
        scheduleDemo();
    });
}

FormatterBlankLinesWidget::~FormatterBlankLinesWidget()
{
    delete ui;
}

void FormatterBlankLinesWidget::doLoad()
{
    mLoading = true;
    mOptions = pSettings ? pSettings->codeFormatter().formatOptions() : FormatOptions::defaults();
    ui->chkCompressBlankLines->setChecked(mOptions.compressBlankLines);
    ui->spinMaxBlankLines->setValue(mOptions.maxBlankLines);
    ui->spinMaxBlankLines->setEnabled(mOptions.compressBlankLines);
    ui->labelBlankUnit->setEnabled(mOptions.compressBlankLines);
    for (int i = 0; i < mModeCombos.size() && i < int(DefBlankCategory::Count); ++i) {
        const int val = int(mOptions.afterDefBlank[size_t(i)]);
        const int idx = mModeCombos[i]->findData(val);
        mModeCombos[i]->setCurrentIndex(idx >= 0 ? idx : 0);
    }
    mLoading = false;
    mOptions = collectOptions();
    updateDemo();
}

void FormatterBlankLinesWidget::doSave()
{
    if (pSettings) {
        mOptions = collectOptions();
        pSettings->codeFormatter().setFormatOptions(mOptions);
        pSettings->codeFormatter().save();
    }
}

FormatOptions FormatterBlankLinesWidget::collectOptions() const
{
    FormatOptions opt = mOptions;
    opt.compressBlankLines = ui->chkCompressBlankLines->isChecked();
    opt.maxBlankLines = ui->spinMaxBlankLines->value();
    for (int i = 0; i < mModeCombos.size() && i < int(DefBlankCategory::Count); ++i) {
        const QVariant data = mModeCombos[i]->currentData();
        if (data.isValid())
            opt.afterDefBlank[size_t(i)] = static_cast<AfterDefBlankMode>(data.toInt());
    }
    return opt;
}

void FormatterBlankLinesWidget::scheduleDemo()
{
    if (!mLoading)
        mDemoTimer.start();
}

void FormatterBlankLinesWidget::updateDemo()
{
    const QString demo = QStringLiteral(
        "void first() {\n\n\n    int a=1;\n\n\n}\n"
        "class Demo{public:void run(){int x=1;}private:int v;};\n\n\n"
        "struct Item{int id;};\n"
        "union Value{int i;float f;};\n"
        "enum class Color{Red,Green};\n"
        "namespace Ns{\nint n=0;\n}\n"
        "extern \"C\" {\nint cfun();\n}\n");
    QVector<LineTokensInput> lines;
    const QStringList parts = demo.split(QLatin1Char('\n'));
    QSynedit::CppSyntaxer syn;
    for (int i = 0; i < parts.size(); ++i) {
        const QString &s = parts.at(i);
        syn.setLine(i, s, size_t(i) + 1);
        LineTokensInput in;
        in.text = s;
        in.tokensComplete = true;
        int expected = 0;
        while (!syn.eol()) {
            int pos = 0, len = 0;
            const QSynedit::TokenScanMeta meta = syn.currentCacheTokenMeta(pos, len);
            if (len == 0) {
                syn.next();
                continue;
            }
            if (pos != expected)
                in.tokensComplete = false;
            in.tokens.append(QSynedit::LineToken::fromScanMeta(pos, meta));
            expected = pos + len;
            syn.next();
        }
        if (expected != s.size())
            in.tokensComplete = false;
        lines.append(in);
    }
    FormatRequest req;
    req.lines = lines;
    req.options = mOptions;
    ui->editDemo->setPlainText(applyReplacementsToLines(lines, formatLines(req)));
}
