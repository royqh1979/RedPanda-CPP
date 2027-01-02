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
#include "codeformatterwidget.h"
#include "ui_codeformatterwidget.h"
#include "../settings.h"
#include "../settings/codeformattersettings.h"
#include "../settings/editorsettings.h"
#include "../editor/editor.h"
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabWidget>
#include <qsynedit/syntaxer/cpp.h>

using namespace CodeFormat;

namespace {
constexpr int kWrapIndexType = 2;

SpaceMode FormatOptions::* const kSpaceMembers[] = {
    &FormatOptions::spaceBeforeParenControl,
    &FormatOptions::spaceInsideParens,
    &FormatOptions::spaceBeforeInitListBrace,
    &FormatOptions::spaceInsideInitBrace,
    &FormatOptions::spaceAroundBinaryOps,
    &FormatOptions::spaceAfterComma
};

BraceWrap BraceWrapRules::* const kWrapField[] = {
    &BraceWrapRules::function,
    &BraceWrapRules::control,
    nullptr, // Type family handles class_ and enum_ together
    &BraceWrapRules::namespace_,
    &BraceWrapRules::extern_,
    &BraceWrapRules::else_,
    &BraceWrapRules::catch_
};

void fillWrapCombo(QComboBox *cb)
{
    cb->addItem(QCoreApplication::translate("CodeFormatterWidget", "Attach (same line)"), int(BraceWrap::Attach));
    cb->addItem(QCoreApplication::translate("CodeFormatterWidget", "Break (new line)"), int(BraceWrap::Break));
}

QWidget *makeFormPage(QString &formObjectName)
{
    QWidget *page = new QWidget();
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(4, 4, 4, 4);
    auto *form = new QFormLayout();
    form->setObjectName(formObjectName);
    layout->addLayout(form);
    return page;
}
}

CodeFormatterWidget::CodeFormatterWidget(ColorManager *colorManager, const QString &name,
                                         const QString &group, IconsManager *iconsManager,
                                         QWidget *parent) :
    SettingsWidget(name, group, iconsManager, parent),
    ui(new Ui::CodeFormatterWidget)
{
    ui->setupUi(this);
    if (colorManager)
        ui->editDemo->setColorManager(colorManager);
    if (iconsManager)
        ui->editDemo->setIconsManager(iconsManager);
    if (pSettings) {
        ui->editDemo->setEditorSettings(&pSettings->editor());
        ui->editDemo->applySettings();
    }
    ui->editDemo->setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    if (pSettings)
        ui->editDemo->applyColorScheme(pSettings->editor().colorScheme());
    ui->editDemo->setAutoReparseEnabled(false);
    ui->editDemo->setUseCodeFolding(false);
    ui->editDemo->setReadOnly(true);

    mPresetCombo = new QComboBox(this);
    mPresetCombo->setObjectName(QStringLiteral("cbPreset"));
    mPresetCombo->addItem(tr("Red Panda (Keep braces)"), QStringLiteral("Red Panda"));
    mPresetCombo->addItem(QStringLiteral("LLVM"), QStringLiteral("LLVM"));
    mPresetCombo->addItem(QStringLiteral("Google"), QStringLiteral("Google"));
    mPresetCombo->addItem(QStringLiteral("Allman"), QStringLiteral("Allman"));
    mPresetCombo->addItem(QStringLiteral("Attach (Java)"), QStringLiteral("Attach"));
    mPresetCombo->addItem(QStringLiteral("Linux"), QStringLiteral("Linux"));
    mPresetCombo->addItem(QStringLiteral("Stroustrup"), QStringLiteral("Stroustrup"));
    mPresetCombo->addItem(QStringLiteral("Mozilla"), QStringLiteral("Mozilla"));
    mPresetCombo->addItem(QStringLiteral("WebKit"), QStringLiteral("WebKit"));
    mPresetCombo->addItem(QStringLiteral("Microsoft"), QStringLiteral("Microsoft"));
    mPresetCombo->addItem(tr("Custom"), QStringLiteral("Custom"));
    ui->formPreset->addRow(tr("Style preset"), mPresetCombo);

    setupGeneralTab();
    setupBracesTab();
    setupIndentTab();
    setupBlankLinesTab();

    mDemoTimer.setSingleShot(true);
    mDemoTimer.setInterval(250);
    connect(&mDemoTimer, &QTimer::timeout, this, &CodeFormatterWidget::updateDemo);

    connect(mPresetCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int index) { onPresetSelected(index); });
    connect(ui->tabWidget, &QTabWidget::currentChanged, this, [this](int) {
        if (!mLoading)
            updateDemo();
    });
}

CodeFormatterWidget::~CodeFormatterWidget()
{
    delete ui;
}

void CodeFormatterWidget::setupGeneralTab()
{
    QString formName = QStringLiteral("formGeneral");
    QWidget *page = makeFormPage(formName);
    page->setObjectName(QStringLiteral("tabGeneral"));
    QFormLayout *form = page->findChild<QFormLayout *>(formName);

    mPointerCombo = new QComboBox(this);
    mPointerCombo->setObjectName(QStringLiteral("cbPointerAlign"));
    mPointerCombo->addItem(QStringLiteral("int* p"), int(PointerAlign::LeftStar));
    mPointerCombo->addItem(QStringLiteral("int * p"), int(PointerAlign::MiddleStar));
    mPointerCombo->addItem(QStringLiteral("int *p"), int(PointerAlign::RightStar));
    form->addRow(tr("Pointer/reference alignment"), mPointerCombo);

    const char *const kSpaceNames[] = {
        "cbSpaceBeforeParen", "cbSpaceInsideParens", "cbSpaceBeforeInitBrace",
        "cbSpaceInsideInitBrace", "cbSpaceAroundBinaryOps", "cbSpaceAfterComma"
    };
    const QStringList spaceLabels{
        tr("Space before '(' in control headers"),
        tr("Space inside parentheses"),
        tr("Space before initializer list brace"),
        tr("Space inside initializer braces"),
        tr("Space around binary operators"),
        tr("Space after comma")
    };
    mSpaceCombos.reserve(6);
    for (int i = 0; i < 6; ++i) {
        auto *cb = new QComboBox(this);
        cb->setObjectName(QString::fromLatin1(kSpaceNames[i]));
        cb->addItem(tr("Keep unchanged"), int(SpaceMode::Keep));
        cb->addItem(tr("Add space"), int(SpaceMode::Space));
        cb->addItem(tr("Remove space"), int(SpaceMode::NoSpace));
        form->addRow(spaceLabels.value(i), cb);
        mSpaceCombos.append(cb);
        connect(cb, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this](int) { onStyleEdited(); });
    }

    mReflowCombo = new QComboBox(this);
    mReflowCombo->setObjectName(QStringLiteral("cbReflowMode"));
    mReflowCombo->addItem(tr("Keep user line breaks"), int(ReflowMode::KeepUserBreaks));
    mReflowCombo->addItem(tr("Reflow to column limit"), int(ReflowMode::ReflowToColumnLimit));
    form->addRow(tr("Line wrapping"), mReflowCombo);

    mColumnLimitSpin = new QSpinBox(this);
    mColumnLimitSpin->setObjectName(QStringLiteral("spinColumnLimit"));
    mColumnLimitSpin->setRange(0, 500);
    form->addRow(tr("Column limit"), mColumnLimitSpin);

    mAlignAssignCheck = new QCheckBox(tr("Align consecutive assignment '=' signs"), this);
    mAlignAssignCheck->setObjectName(QStringLiteral("chkAlignConsecutiveAssignments"));
    form->addRow(mAlignAssignCheck);

    mBreakBeforeOpsCheck = new QCheckBox(tr("Break before binary operators when wrapping"), this);
    mBreakBeforeOpsCheck->setObjectName(QStringLiteral("chkBreakBeforeBinaryOperators"));
    form->addRow(mBreakBeforeOpsCheck);

    mUseParserCheck = new QCheckBox(tr("Use parser semantic hints"), this);
    mUseParserCheck->setObjectName(QStringLiteral("chkUseParserSemantics"));
    form->addRow(mUseParserCheck);

    ui->tabWidget->addTab(page, tr("General"));

    connect(mPointerCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { onStyleEdited(); });
    connect(mReflowCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { onStyleEdited(); });
    connect(mColumnLimitSpin, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this](int) { onStyleEdited(); });
    connect(mUseParserCheck, &QCheckBox::toggled, this, [this](bool) { onNonStyleEdited(); });
    connect(mBreakBeforeOpsCheck, &QCheckBox::toggled, this, [this](bool) { onStyleEdited(); });
    connect(mAlignAssignCheck, &QCheckBox::toggled, this, [this](bool) { onStyleEdited(); });
}

void CodeFormatterWidget::setupBracesTab()
{
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("tabBraces"));
    auto *layout = new QVBoxLayout(page);

    mPreserveBraces = new QCheckBox(tr("Keep brace line positions"), page);
    mPreserveBraces->setObjectName(QStringLiteral("chkPreserveBraces"));
    layout->addWidget(mPreserveBraces);

    mWrapGroup = new QGroupBox(tr("Brace positions"), page);
    mWrapGroup->setObjectName(QStringLiteral("grpWrap"));
    auto *wrapForm = new QFormLayout(mWrapGroup);

    const QStringList names{
        QStringLiteral("cbWrapFunction"), QStringLiteral("cbWrapControl"), QStringLiteral("cbWrapType"),
        QStringLiteral("cbWrapNamespace"), QStringLiteral("cbWrapExtern"), QStringLiteral("cbWrapElse"),
        QStringLiteral("cbWrapCatch")
    };
    const QStringList labels{
        tr("Function body brace"),
        tr("Control block brace (if/for/while)"),
        tr("Type brace (class/struct/union/enum)"),
        tr("Namespace brace"),
        tr("extern block brace"),
        tr("else position after '}'"),
        tr("catch position after '}'")
    };
    mWrapCombos.reserve(int(labels.size()));
    for (int i = 0; i < labels.size(); ++i) {
        auto *cb = new QComboBox(mWrapGroup);
        cb->setObjectName(names.value(i));
        fillWrapCombo(cb);
        wrapForm->addRow(labels.value(i), cb);
        mWrapCombos.append(cb);
        connect(cb, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this](int) { onStyleEdited(); });
    }
    layout->addWidget(mWrapGroup);

    auto *oneLineLayout = new QFormLayout();
    mShortBlockCombo = new QComboBox(page);
    mShortBlockCombo->setObjectName(QStringLiteral("cbShortBlockRule"));
    mShortStatementCombo = new QComboBox(page);
    mShortStatementCombo->setObjectName(QStringLiteral("cbShortStatementRule"));
    mShortFunctionCombo = new QComboBox(page);
    mShortFunctionCombo->setObjectName(QStringLiteral("cbShortFunctionRule"));
    for (QComboBox *cb : {mShortBlockCombo, mShortStatementCombo, mShortFunctionCombo}) {
        cb->addItem(tr("Default brace rules"), int(ShortLineRule::Keep));
        cb->addItem(tr("Break into multiple lines"), int(ShortLineRule::Expand));
        cb->addItem(tr("Merge into one line"), int(ShortLineRule::Merge));
    }
    mShortStatementCombo->addItem(tr("Merge, for if only without else"),
                                  int(ShortStatementRule::MergeIfNoElse));
    oneLineLayout->addRow(tr("Short block body rule:"), mShortBlockCombo);
    oneLineLayout->addRow(tr("Short statement body rule:"), mShortStatementCombo);
    oneLineLayout->addRow(tr("Short function body rule:"), mShortFunctionCombo);

    mCtorInitCombo = new QComboBox(page);
    mCtorInitCombo->setObjectName(QStringLiteral("cbCtorInitBreak"));
    mCtorInitCombo->addItem(tr("Keep unchanged"), int(CtorInitBreak::Keep));
    mCtorInitCombo->addItem(tr("Break before ':'"), int(CtorInitBreak::BeforeColon));
    mCtorInitCombo->addItem(tr("Break before ','"), int(CtorInitBreak::BeforeComma));
    mCtorInitCombo->addItem(tr("Break after ':'"), int(CtorInitBreak::AfterColon));
    oneLineLayout->addRow(tr("Constructor initializer breaks:"), mCtorInitCombo);

    mBreakAfterReturnTypeCheck = new QCheckBox(tr("Break after function definition return type"), page);
    mBreakAfterReturnTypeCheck->setObjectName(QStringLiteral("chkBreakAfterReturnType"));
    oneLineLayout->addRow(mBreakAfterReturnTypeCheck);
    layout->addLayout(oneLineLayout);
    layout->addStretch();

    ui->tabWidget->addTab(page, tr("Braces"));

    connect(mPreserveBraces, &QCheckBox::toggled, this, [this](bool on) {
        mWrapGroup->setEnabled(!on);
        onStyleEdited();
    });
    for (QComboBox *cb : {mShortBlockCombo, mShortStatementCombo, mShortFunctionCombo, mCtorInitCombo})
        connect(cb, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this](int) { onStyleEdited(); });
    connect(mBreakAfterReturnTypeCheck, &QCheckBox::toggled, this,
            [this](bool) { onStyleEdited(); });
}

void CodeFormatterWidget::setupIndentTab()
{
    QString formName = QStringLiteral("formIndent");
    QWidget *page = makeFormPage(formName);
    page->setObjectName(QStringLiteral("tabIndentation"));
    QFormLayout *form = page->findChild<QFormLayout *>(formName);

    auto *defaultRow = new QWidget(page);
    auto *rowLayout = new QHBoxLayout(defaultRow);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    mTabs = new QCheckBox(tr("Tabs"), defaultRow);
    mTabs->setObjectName(QStringLiteral("chkUseTabs"));
    mTabs->setToolTip(tr("Tabs or Spaces and indent width used when Follow document indent style is unchecked (shared with new file indent settings)."));
    mWidthLabel = new QLabel(tr("Width:"), defaultRow);
    mWidthLabel->setObjectName(QStringLiteral("labelIndentWidth"));
    mIndentWidth = new QSpinBox(defaultRow);
    mIndentWidth->setObjectName(QStringLiteral("spinIndentWidth"));
    mIndentWidth->setRange(1, 16);
    rowLayout->addWidget(mTabs);
    rowLayout->addWidget(mWidthLabel);
    rowLayout->addWidget(mIndentWidth);
    rowLayout->addStretch();
    form->addRow(tr("Indent style"), defaultRow);

    mAlignAfterParen = new QCheckBox(tr("Align after open bracket"), page);
    mAlignAfterParen->setObjectName(QStringLiteral("chkAlignAfterOpenBracket"));
    form->addRow(mAlignAfterParen);

    mIndentNamespaces = new QCheckBox(tr("Indent namespaces"), page);
    mIndentNamespaces->setObjectName(QStringLiteral("chkIndentNamespaces"));
    form->addRow(mIndentNamespaces);

    mIndentClasses = new QCheckBox(tr("Indent class/struct blocks"), page);
    mIndentClasses->setObjectName(QStringLiteral("chkIndentClasses"));
    form->addRow(mIndentClasses);

    mAccessIndentSpin = new QSpinBox(page);
    mAccessIndentSpin->setObjectName(QStringLiteral("spinAccessModifierIndent"));
    mAccessIndentSpin->setRange(0, 64);
    mAccessIndentSpin->setToolTip(tr("Spaces from the class keyword column (0 = aligned with class, 1 = Google style, indent width = full member indent)."));
    form->addRow(tr("Access label indent (columns):"), mAccessIndentSpin);

    mAccessBlankCombo = new QComboBox(page);
    mAccessBlankCombo->setObjectName(QStringLiteral("cbAccessBlankBefore"));
    mAccessBlankCombo->addItem(tr("Keep unchanged"), int(AccessBlankBefore::Keep));
    mAccessBlankCombo->addItem(tr("Blank line before each label (except first)"),
                               int(AccessBlankBefore::BeforeEachExceptFirst));
    mAccessBlankCombo->addItem(tr("No blank line before labels"), int(AccessBlankBefore::Remove));
    form->addRow(tr("Blank lines before access labels:"), mAccessBlankCombo);

    mIndentCase = new QCheckBox(tr("Indent case labels"), page);
    mIndentCase->setObjectName(QStringLiteral("chkIndentSwitchCase"));
    form->addRow(mIndentCase);

    mPPIndentCombo = new QComboBox(page);
    mPPIndentCombo->setObjectName(QStringLiteral("cbIndentPreprocessor"));
    mPPIndentCombo->addItem(tr("Keep unchanged"), int(PreprocessorIndentMode::None));
    mPPIndentCombo->addItem(tr("Indent before '#'"), int(PreprocessorIndentMode::BeforeHash));
    mPPIndentCombo->addItem(tr("Indent after '#'"), int(PreprocessorIndentMode::AfterHash));
    mPPIndentCombo->addItem(tr("Flush '#' to line start"), int(PreprocessorIndentMode::FlushLeft));
    form->addRow(tr("Preprocessor indent:"), mPPIndentCombo);

    ui->tabWidget->addTab(page, tr("Indentation"));

    connect(mTabs, &QCheckBox::toggled, this, [this](bool) {
        syncSharedIndentEnabled();
        onNonStyleEdited();
    });
    connect(mIndentWidth, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this](int) { onNonStyleEdited(); });

    const QList<QCheckBox *> styleChecks{mAlignAfterParen, mIndentNamespaces,
                                        mIndentClasses, mIndentCase};
    for (QCheckBox *cb : styleChecks)
        connect(cb, &QCheckBox::toggled, this, [this](bool) { onStyleEdited(); });
    connect(mAccessIndentSpin, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this](int) { onStyleEdited(); });
    connect(mAccessBlankCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { onStyleEdited(); });
    connect(mPPIndentCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this](int) { onStyleEdited(); });
}

void CodeFormatterWidget::setupBlankLinesTab()
{
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("tabBlankLines"));
    auto *layout = new QVBoxLayout(page);

    auto *grpCompress = new QGroupBox(tr("Consecutive blank lines"), page);
    grpCompress->setObjectName(QStringLiteral("grpCompress"));
    auto *compressLayout = new QHBoxLayout(grpCompress);
    mCompressBlankLines = new QCheckBox(tr("Compress consecutive blank lines to at most"), grpCompress);
    mCompressBlankLines->setObjectName(QStringLiteral("chkCompressBlankLines"));
    mMaxBlankLines = new QSpinBox(grpCompress);
    mMaxBlankLines->setObjectName(QStringLiteral("spinMaxBlankLines"));
    mMaxBlankLines->setMinimum(1);
    mMaxBlankLines->setMaximum(10);
    mBlankUnit = new QLabel(tr("blank line(s)"), grpCompress);
    mBlankUnit->setObjectName(QStringLiteral("labelBlankUnit"));
    compressLayout->addWidget(mCompressBlankLines);
    compressLayout->addWidget(mMaxBlankLines);
    compressLayout->addWidget(mBlankUnit);
    compressLayout->addStretch();
    layout->addWidget(grpCompress);

    auto *grpAfterDefs = new QGroupBox(tr("Blank lines after definitions"), page);
    grpAfterDefs->setObjectName(QStringLiteral("grpAfterDefs"));
    auto *afterDefLayout = new QFormLayout(grpAfterDefs);
    const QStringList labels{
        tr("Function definitions"),
        tr("Type definitions (class/struct/union/enum)"),
        tr("Namespaces"),
        tr("extern linkage blocks")
    };
    const char *const kModeNames[] = {
        "cbAfterBlankFunction", "cbAfterBlankType", "cbAfterBlankNamespace", "cbAfterBlankExtern"
    };
    mModeCombos.reserve(int(DefBlankCategory::Count));
    for (int i = 0; i < int(DefBlankCategory::Count); ++i) {
        auto *combo = new QComboBox(grpAfterDefs);
        combo->setObjectName(QString::fromLatin1(kModeNames[i]));
        combo->addItem(tr("Keep unchanged"), int(AfterDefBlankMode::Keep));
        combo->addItem(tr("Add blank line"), int(AfterDefBlankMode::Ensure));
        combo->addItem(tr("Remove blank lines"), int(AfterDefBlankMode::Remove));
        afterDefLayout->addRow(labels.value(i), combo);
        mModeCombos.append(combo);
        connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
                [this](int) { onNonStyleEdited(); });
    }
    layout->addWidget(grpAfterDefs);
    layout->addStretch();

    ui->tabWidget->addTab(page, tr("Blank Lines"));

    connect(mCompressBlankLines, &QCheckBox::toggled, this, [this](bool) { onNonStyleEdited(); });
    connect(mMaxBlankLines, QOverload<int>::of(&QSpinBox::valueChanged), this,
            [this](int) { onNonStyleEdited(); });
}

int CodeFormatterWidget::presetIndexForName(const QString &name) const
{
    const int idx = mPresetCombo->findData(name);
    return idx >= 0 ? idx : mPresetCombo->count() - 1;
}

void CodeFormatterWidget::setPresetComboIndex(int index)
{
    const QSignalBlocker b(mPresetCombo);
    mPresetCombo->setCurrentIndex(index);
}

void CodeFormatterWidget::doLoad()
{
    mLoading = true;
    mOptions = pSettings ? pSettings->codeFormatter().formatOptions() : FormatOptions::defaults();
    applyWidgets();
    if (pSettings) {
        mTabs->setChecked(pSettings->editor().defaultIndentType() == QSynedit::IndentStyleType::Tab);
        mIndentWidth->setValue(pSettings->editor().defaultIndentWidth());
    } else {
        mTabs->setChecked(false);
        mIndentWidth->setValue(4);
    }
    syncSharedIndentEnabled();
    mLoading = false;
    updateDemo();
}

void CodeFormatterWidget::doSave()
{
    if (!pSettings)
        return;
    mOptions = collectOptions();
    pSettings->editor().setDefaultIndentType(mTabs->isChecked()
            ? QSynedit::IndentStyleType::Tab : QSynedit::IndentStyleType::Spaces);
    pSettings->editor().setDefaultIndentWidth(mIndentWidth->value());
    pSettings->editor().save();

    pSettings->codeFormatter().setFormatOptions(mOptions);
    pSettings->codeFormatter().save();
}

void CodeFormatterWidget::applyWidgets()
{
    setPresetComboIndex(presetIndexForName(mOptions.presetName));
    mPointerCombo->setCurrentIndex(mPointerCombo->findData(int(mOptions.pointerAlignment)));
    for (int i = 0; i < mSpaceCombos.size(); ++i) {
        const int idx = mSpaceCombos[i]->findData(int(mOptions.*kSpaceMembers[i]));
        mSpaceCombos[i]->setCurrentIndex(idx >= 0 ? idx : 0);
    }
    mReflowCombo->setCurrentIndex(mReflowCombo->findData(int(mOptions.reflowMode)));
    mColumnLimitSpin->setValue(mOptions.columnLimit);
    mColumnLimitSpin->setEnabled(mOptions.reflowMode == ReflowMode::ReflowToColumnLimit);
    mUseParserCheck->setChecked(mOptions.useParserSemantics);
    mBreakBeforeOpsCheck->setChecked(mOptions.breakBeforeBinaryOperators);
    mAlignAssignCheck->setChecked(mOptions.alignConsecutiveAssignments);

    mPreserveBraces->setChecked(mOptions.preserveBraces);
    mWrapGroup->setEnabled(!mOptions.preserveBraces);
    mShortBlockCombo->setCurrentIndex(mShortBlockCombo->findData(int(mOptions.shortBlockRule)));
    mShortStatementCombo->setCurrentIndex(mShortStatementCombo->findData(int(mOptions.shortStatementRule)));
    mShortFunctionCombo->setCurrentIndex(mShortFunctionCombo->findData(int(mOptions.shortFunctionRule)));
    mCtorInitCombo->setCurrentIndex(mCtorInitCombo->findData(int(mOptions.ctorInitBreak)));
    mBreakAfterReturnTypeCheck->setChecked(mOptions.breakAfterReturnType);
    mAccessBlankCombo->setCurrentIndex(mAccessBlankCombo->findData(int(mOptions.accessBlankBefore)));
    for (int i = 0; i < mWrapCombos.size(); ++i) {
        QComboBox *cb = mWrapCombos[i];
        cb->clear();
        fillWrapCombo(cb);
        if (i == kWrapIndexType && mOptions.braceWrap.class_ != mOptions.braceWrap.enum_) {
            cb->addItem(tr("Mixed"), -1);
            cb->setCurrentIndex(cb->findData(-1));
        } else if (i == kWrapIndexType) {
            cb->setCurrentIndex(cb->findData(int(mOptions.braceWrap.class_)));
        } else {
            cb->setCurrentIndex(cb->findData(int(mOptions.braceWrap.*kWrapField[i])));
        }
    }

    mAlignAfterParen->setChecked(mOptions.alignAfterOpenBracket);
    mIndentNamespaces->setChecked(mOptions.indentNamespaces);
    mIndentClasses->setChecked(mOptions.indentClasses);
    mAccessIndentSpin->setValue(mOptions.accessModifierIndent);
    mIndentCase->setChecked(mOptions.indentSwitchCase);
    mPPIndentCombo->setCurrentIndex(mPPIndentCombo->findData(int(mOptions.preprocessorIndent)));

    mCompressBlankLines->setChecked(mOptions.compressBlankLines);
    mMaxBlankLines->setValue(mOptions.maxBlankLines);
    mMaxBlankLines->setEnabled(mOptions.compressBlankLines);
    mBlankUnit->setEnabled(mOptions.compressBlankLines);
    for (int i = 0; i < mModeCombos.size(); ++i) {
        const int idx = mModeCombos[i]->findData(int(mOptions.afterDefBlank[size_t(i)]));
        mModeCombos[i]->setCurrentIndex(idx >= 0 ? idx : 0);
    }
}

FormatOptions CodeFormatterWidget::collectOptions() const
{
    FormatOptions opt = mOptions;
    opt.pointerAlignment = static_cast<PointerAlign>(mPointerCombo->currentData().toInt());
    for (int i = 0; i < mSpaceCombos.size(); ++i) {
        const QVariant data = mSpaceCombos[i]->currentData();
        if (data.isValid())
            opt.*kSpaceMembers[i] = static_cast<SpaceMode>(data.toInt());
    }
    const QVariant rm = mReflowCombo->currentData();
    if (rm.isValid())
        opt.reflowMode = static_cast<ReflowMode>(rm.toInt());
    opt.columnLimit = mColumnLimitSpin->value();
    opt.useParserSemantics = mUseParserCheck->isChecked();
    opt.breakBeforeBinaryOperators = mBreakBeforeOpsCheck->isChecked();
    opt.alignConsecutiveAssignments = mAlignAssignCheck->isChecked();

    opt.preserveBraces = mPreserveBraces->isChecked();
    opt.shortBlockRule = static_cast<ShortLineRule>(mShortBlockCombo->currentData().toInt());
    opt.shortStatementRule = static_cast<ShortStatementRule>(mShortStatementCombo->currentData().toInt());
    opt.shortFunctionRule = static_cast<ShortLineRule>(mShortFunctionCombo->currentData().toInt());
    opt.ctorInitBreak = static_cast<CtorInitBreak>(mCtorInitCombo->currentData().toInt());
    opt.breakAfterReturnType = mBreakAfterReturnTypeCheck->isChecked();
    opt.accessBlankBefore = static_cast<AccessBlankBefore>(mAccessBlankCombo->currentData().toInt());
    for (int i = 0; i < mWrapCombos.size(); ++i) {
        const QVariant data = mWrapCombos[i]->currentData();
        if (!data.isValid() || data.toInt() < 0)
            continue; // Mixed stays untouched
        const BraceWrap bw = static_cast<BraceWrap>(data.toInt());
        if (i == kWrapIndexType) {
            opt.braceWrap.class_ = bw;
            opt.braceWrap.enum_ = bw;
        } else {
            opt.braceWrap.*kWrapField[i] = bw;
        }
    }

    opt.alignAfterOpenBracket = mAlignAfterParen->isChecked();
    opt.indentNamespaces = mIndentNamespaces->isChecked();
    opt.indentClasses = mIndentClasses->isChecked();
    opt.accessModifierIndent = mAccessIndentSpin->value();
    opt.indentSwitchCase = mIndentCase->isChecked();
    opt.preprocessorIndent = static_cast<PreprocessorIndentMode>(mPPIndentCombo->currentData().toInt());
    applyIndentSettings(opt, mTabs->isChecked(), mIndentWidth->value(),
                        pSettings ? pSettings->editor().tabWidth() : mIndentWidth->value());

    opt.compressBlankLines = mCompressBlankLines->isChecked();
    opt.maxBlankLines = mMaxBlankLines->value();
    for (int i = 0; i < mModeCombos.size(); ++i) {
        const QVariant data = mModeCombos[i]->currentData();
        if (data.isValid())
            opt.afterDefBlank[size_t(i)] = static_cast<AfterDefBlankMode>(data.toInt());
    }
    return opt;
}

void CodeFormatterWidget::onPresetSelected(int index)
{
    if (mLoading || index < 0 || index >= mPresetCombo->count() - 1)
        return;

    FormatOptions opt = mOptions;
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
    default: break;
    }

    // Style presets do not own shared indent-from-editor, blank-line or parser-hint choices.
    opt.indentFromEditor = mOptions.indentFromEditor;
    opt.useParserSemantics = mOptions.useParserSemantics;
    opt.compressBlankLines = mOptions.compressBlankLines;
    opt.maxBlankLines = mOptions.maxBlankLines;
    opt.afterDefBlank = mOptions.afterDefBlank;

    mLoading = true;
    mOptions = opt;
    applyWidgets();
    mLoading = false;
    scheduleDemo();
}

void CodeFormatterWidget::onStyleEdited()
{
    if (mLoading)
        return;
    mOptions = collectOptions();
    mOptions.presetName = QStringLiteral("Custom");
    setPresetComboIndex(presetIndexForName(mOptions.presetName));
    mColumnLimitSpin->setEnabled(mReflowCombo->currentData().toInt() == int(ReflowMode::ReflowToColumnLimit));
    scheduleDemo();
}

void CodeFormatterWidget::onNonStyleEdited()
{
    if (mLoading)
        return;
    mMaxBlankLines->setEnabled(mCompressBlankLines->isChecked());
    mBlankUnit->setEnabled(mCompressBlankLines->isChecked());
    mOptions = collectOptions();
    scheduleDemo();
}

void CodeFormatterWidget::syncSharedIndentEnabled()
{
    mIndentWidth->setEnabled(!mTabs->isChecked());
    mWidthLabel->setEnabled(!mTabs->isChecked());
}

void CodeFormatterWidget::scheduleDemo()
{
    if (!mLoading)
        mDemoTimer.start();
}

void CodeFormatterWidget::updateDemo()
{
    QString demo;
    switch (ui->tabWidget->currentIndex()) {
    case 1:
        demo = QStringLiteral(
            "class Foo{public:void run(){if(x){a();}else{\nb();}}\nprivate:int x;};\n"
            "struct S{int a;};enum class E{A,B};\nnamespace N{\nvoid f(){\nwhile(x){break;}\n}\n}\n"
            "extern \"C\" {\nint cfun();\n}\n");
        break;
    case 2:
        demo = QStringLiteral(
            "namespace N{\nclass C{\npublic:\nint m(int a){\nif(a>0){\nint x=1;\nreturn x;\n}\nswitch(a){case 1:break;default:break;}\nreturn 0;\n}\nprivate:int v;\n};\n}\n");
        break;
    case 3:
        demo = QStringLiteral(
            "void first() {\n\n\n    int a=1;\n\n\n}\n"
            "class Demo{public:void run(){int x=1;}private:int v;};\n\n\n"
            "struct Item{int id;};\n"
            "union Value{int i;float f;};\n"
            "enum class Color{Red,Green};\n"
            "namespace Ns{\nint n=0;\n}\n"
            "extern \"C\" {\nint cfun();\n}\n");
        break;
    default:
        demo = QStringLiteral(
            "void f(int* p,const std::string& s){if(p&&!s.empty()){int x=1+2;f(x,y);}else{\nstop();}\n}\n"
            "class Demo{public:int run(int a){return a*2;}private:int v;};\n");
        break;
    }
    QVector<LineTokensInput> lines = CodeFormat::scanTextForFormat(demo);
    FormatRequest req;
    req.lines = lines;
    req.options = collectOptions();
    const QString out = applyReplacementsToLines(lines, formatLines(req));
    ui->editDemo->loadContent(out);
}
