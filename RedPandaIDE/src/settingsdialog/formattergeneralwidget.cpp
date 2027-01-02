/*
 * Copyright (C) 2020-2026 Roy Qu (royqh1979@gmail.com)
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
#include "formattergeneralwidget.h"
#include "ui_formattergeneralwidget.h"
#include "../settings.h"
#include "../settings/codeformattersettings.h"
#include "../settings/editorsettings.h"
#include <QComboBox>
#include <QFontDatabase>
#include <QPlainTextEdit>
#include <QSignalBlocker>
#include <qsynedit/syntaxer/cpp.h>
#include <qsynedit/document.h>

using namespace CodeFormat;

FormatterGeneralWidget::FormatterGeneralWidget(ColorManager *colorManager, const QString &name,
                                               const QString &group, IconsManager *iconsManager,
                                               QWidget *parent) :
    SettingsWidget(name, group, iconsManager, parent),
    ui(new Ui::FormatterGeneralWidget)
{
    Q_UNUSED(colorManager);
    ui->setupUi(this);
    ui->editDemo->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));

    ui->cbPreset->addItem(tr("Red Panda (Keep braces)"));
    ui->cbPreset->addItem(QStringLiteral("LLVM"));
    ui->cbPreset->addItem(QStringLiteral("Google"));
    ui->cbPreset->addItem(QStringLiteral("Allman"));
    ui->cbPreset->addItem(QStringLiteral("Attach (Java)"));
    ui->cbPreset->addItem(QStringLiteral("Linux"));
    ui->cbPreset->addItem(QStringLiteral("Stroustrup"));
    ui->cbPreset->addItem(QStringLiteral("Mozilla"));
    ui->cbPreset->addItem(QStringLiteral("WebKit"));
    ui->cbPreset->addItem(QStringLiteral("Microsoft"));
    ui->cbPreset->addItem(tr("Custom"));

    ui->cbPointerAlign->addItem(QStringLiteral("int* p"));
    ui->cbPointerAlign->addItem(QStringLiteral("int * p"));
    ui->cbPointerAlign->addItem(QStringLiteral("int *p"));

    mDemoTimer.setSingleShot(true);
    mDemoTimer.setInterval(250);
    connect(&mDemoTimer, &QTimer::timeout, this, &FormatterGeneralWidget::updateDemo);

    connect(ui->cbPreset, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &FormatterGeneralWidget::onPresetChanged);
    connect(ui->chkUseTabs, &QCheckBox::toggled, this, [this](bool) {
        onSharedIndentChanged();
    });
    connect(ui->spinIndentWidth, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) {
        onSharedIndentChanged();
    });

    const QList<QWidget*> inputs{
        ui->chkPreserveBraces, ui->chkIndentFromEditor,
        ui->cbPointerAlign, ui->spinColumnLimit,
        ui->chkIndentNamespaces, ui->chkIndentSwitchCase, ui->chkSpaceBeforeParen,
        ui->chkKeepOneLineBlocks, ui->chkKeepOneLineStatements, ui->chkUseParserSemantics
    };
    for (QWidget *w : inputs) {
        if (auto *cb = qobject_cast<QCheckBox*>(w)) {
            connect(cb, &QCheckBox::toggled, this, [this](bool) {
                syncPresetName();
                scheduleDemo();
            });
        } else if (auto *sb = qobject_cast<QSpinBox*>(w)) {
            connect(sb, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) {
                syncPresetName();
                scheduleDemo();
            });
        } else if (auto *combo = qobject_cast<QComboBox*>(w)) {
            connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
                syncPresetName();
                scheduleDemo();
            });
        }
    }
}

FormatterGeneralWidget::~FormatterGeneralWidget()
{
    delete ui;
}

void FormatterGeneralWidget::doLoad()
{
    mLoading = true;
    if (pSettings)
        mLoadingOptions = pSettings->codeFormatter().formatOptions();
    applyOptionsToWidgets(mLoadingOptions);
    mLoadingOptions = collectOptions();
    mLoading = false;
    updateDemo();
}

void FormatterGeneralWidget::doSave()
{
    if (pSettings) {
        pSettings->editor().setDefaultIndentType(ui->chkUseTabs->isChecked()
                ? QSynedit::IndentStyleType::Tab : QSynedit::IndentStyleType::Spaces);
        pSettings->editor().setDefaultIndentWidth(ui->spinIndentWidth->value());
        pSettings->editor().save();
    }
    mLoadingOptions = collectOptions();
    if (pSettings) {
        pSettings->codeFormatter().setFormatOptions(mLoadingOptions);
        pSettings->codeFormatter().save();
    }
}

void FormatterGeneralWidget::applyOptionsToWidgets(const FormatOptions &opt)
{
    int presetIdx = ui->cbPreset->count() - 1;
    const QString p = opt.presetName;
    if (p == QLatin1String("Red Panda")) presetIdx = 0;
    else if (p == QLatin1String("LLVM")) presetIdx = 1;
    else if (p == QLatin1String("Google")) presetIdx = 2;
    else if (p == QLatin1String("Allman")) presetIdx = 3;
    else if (p == QLatin1String("Attach")) presetIdx = 4;
    else if (p == QLatin1String("Linux")) presetIdx = 5;
    else if (p == QLatin1String("Stroustrup")) presetIdx = 6;
    else if (p == QLatin1String("Mozilla")) presetIdx = 7;
    else if (p == QLatin1String("WebKit")) presetIdx = 8;
    else if (p == QLatin1String("Microsoft")) presetIdx = 9;

    const QSignalBlocker b1(ui->cbPreset);
    ui->cbPreset->setCurrentIndex(presetIdx);
    ui->chkPreserveBraces->setChecked(opt.preserveBraces);
    ui->chkIndentFromEditor->setChecked(opt.indentFromEditor);
    bool sharedTabs = ui->chkUseTabs->isChecked();
    int sharedWidth = ui->spinIndentWidth->value();
    if (pSettings) {
        sharedTabs = (pSettings->editor().defaultIndentType() == QSynedit::IndentStyleType::Tab);
        sharedWidth = pSettings->editor().defaultIndentWidth();
    }
    ui->chkUseTabs->setChecked(sharedTabs);
    ui->spinIndentWidth->setValue(sharedWidth);
    ui->spinIndentWidth->setEnabled(!sharedTabs);
    ui->labelIndentWidth->setEnabled(!sharedTabs);
    ui->cbPointerAlign->setCurrentIndex(int(opt.pointerAlignment));
    ui->spinColumnLimit->setValue(opt.columnLimit);
    ui->chkIndentNamespaces->setChecked(opt.indentNamespaces);
    ui->chkIndentSwitchCase->setChecked(opt.indentSwitchCase);
    ui->chkSpaceBeforeParen->setChecked(opt.spaceBeforeParenControl);
    ui->chkKeepOneLineBlocks->setChecked(opt.keepOneLineBlocks);
    ui->chkKeepOneLineStatements->setChecked(opt.keepOneLineStatements);
    ui->chkUseParserSemantics->setChecked(opt.useParserSemantics);
}

FormatOptions FormatterGeneralWidget::collectOptions() const
{
    FormatOptions opt = mLoadingOptions;
    opt.preserveBraces = ui->chkPreserveBraces->isChecked();
    opt.indentFromEditor = ui->chkIndentFromEditor->isChecked();
    opt.useTabs = ui->chkUseTabs->isChecked();
    opt.indentWidth = ui->spinIndentWidth->value();
    opt.tabWidth = pSettings ? pSettings->editor().tabWidth() : opt.tabWidth;
    opt.continuationIndent = opt.indentWidth;
    opt.pointerAlignment = static_cast<PointerAlign>(ui->cbPointerAlign->currentIndex());
    opt.columnLimit = ui->spinColumnLimit->value();
    opt.indentNamespaces = ui->chkIndentNamespaces->isChecked();
    opt.indentSwitchCase = ui->chkIndentSwitchCase->isChecked();
    opt.spaceBeforeParenControl = ui->chkSpaceBeforeParen->isChecked();
    opt.keepOneLineBlocks = ui->chkKeepOneLineBlocks->isChecked();
    opt.keepOneLineStatements = ui->chkKeepOneLineStatements->isChecked();
    opt.useParserSemantics = ui->chkUseParserSemantics->isChecked();
    return opt;
}

void FormatterGeneralWidget::syncPresetName()
{
    if (mLoading)
        return;
    mLoadingOptions = collectOptions();
    mLoadingOptions.presetName = QStringLiteral("Custom");
    const QSignalBlocker b(ui->cbPreset);
    ui->cbPreset->setCurrentIndex(ui->cbPreset->count() - 1);
}

void FormatterGeneralWidget::onSharedIndentChanged()
{
    ui->spinIndentWidth->setEnabled(!ui->chkUseTabs->isChecked());
    ui->labelIndentWidth->setEnabled(!ui->chkUseTabs->isChecked());
    if (mLoading)
        return;
    mLoadingOptions = collectOptions();
    scheduleDemo();
}

void FormatterGeneralWidget::onPresetChanged(int index)
{
    if (mLoading)
        return;
    FormatOptions opt;
    switch (index) {
    case 0: opt = FormatOptions::defaults(); break;
    case 1: opt = FormatOptions::presetLLVM(); break;
    case 2: opt = FormatOptions::presetGoogle(); break;
    case 3: opt = FormatOptions::presetAllman(); break;
    case 4: opt = FormatOptions::presetAttach(); break;
    case 5: opt = FormatOptions::presetLinux(); break;
    case 6: opt = FormatOptions::presetStroustrup(); break;
    case 7: opt = FormatOptions::presetMozilla(); break;
    case 8: opt = FormatOptions::presetWebKit(); break;
    case 9: opt = FormatOptions::presetMicrosoft(); break;
    default: scheduleDemo(); return;
    }
    if (ui->chkIndentFromEditor->isChecked())
        opt.indentFromEditor = true;
    mLoadingOptions = opt;
    mLoading = true;
    applyOptionsToWidgets(opt);
    mLoadingOptions = collectOptions();
    mLoading = false;
    updateDemo();
}

void FormatterGeneralWidget::scheduleDemo()
{
    if (!mLoading)
        mDemoTimer.start();
}

void FormatterGeneralWidget::updateDemo()
{
    const QString demo = QStringLiteral(
        "class Demo{public:void run(int* p,std::vector<int> v){if(p&&v.size()>0){for(int i=0;i<v.size();i++){auto f=[&](int x){return x+i;};}}}else{stop();}}};\n"
        "std::vector<int> make(){return {1,2,3};}");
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
        lines.append(in);
    }
    FormatRequest req;
    req.lines = lines;
    req.options = mLoadingOptions;
    ui->editDemo->setPlainText(applyReplacementsToLines(lines, formatLines(req)));
}
