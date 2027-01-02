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
#ifndef CODEFORMATTERWIDGET_H
#define CODEFORMATTERWIDGET_H

#include "settingswidget.h"
#include "../formatter/codeformatter.h"
#include <QTimer>
#include <QVector>

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QSpinBox;

namespace Ui {
class CodeFormatterWidget;
}

class ColorManager;

class CodeFormatterWidget : public SettingsWidget
{
    Q_OBJECT

public:
    explicit CodeFormatterWidget(ColorManager *colorManager, const QString &name,
                                 const QString &group, IconsManager *iconsManager,
                                 QWidget *parent = nullptr);
    ~CodeFormatterWidget();

private slots:
    void updateDemo();

protected:
    void doLoad() override;
    void doSave() override;

private:
    Ui::CodeFormatterWidget *ui;
    QTimer mDemoTimer;
    CodeFormat::FormatOptions mOptions;
    bool mLoading = false;

    QComboBox *mPresetCombo = nullptr;
    QComboBox *mPointerCombo = nullptr;
    QVector<QComboBox *> mSpaceCombos;
    QComboBox *mReflowCombo = nullptr;
    QSpinBox *mColumnLimitSpin = nullptr;
    QCheckBox *mUseParserCheck = nullptr;
    QCheckBox *mBreakBeforeOpsCheck = nullptr;
    QCheckBox *mAlignAssignCheck = nullptr;

    QCheckBox *mPreserveBraces = nullptr;
    QGroupBox *mWrapGroup = nullptr;
    QVector<QComboBox *> mWrapCombos;
    QComboBox *mShortBlockCombo = nullptr;
    QComboBox *mShortStatementCombo = nullptr;
    QComboBox *mShortFunctionCombo = nullptr;
    QComboBox *mCtorInitCombo = nullptr;
    QCheckBox *mBreakAfterReturnTypeCheck = nullptr;

    QCheckBox *mTabs = nullptr;
    QSpinBox *mIndentWidth = nullptr;
    QLabel *mWidthLabel = nullptr;
    QCheckBox *mAlignAfterParen = nullptr;
    QCheckBox *mIndentNamespaces = nullptr;
    QCheckBox *mIndentClasses = nullptr;
    QSpinBox *mAccessIndentSpin = nullptr;
    QComboBox *mAccessBlankCombo = nullptr;
    QCheckBox *mIndentCase = nullptr;
    QComboBox *mPPIndentCombo = nullptr;

    QCheckBox *mCompressBlankLines = nullptr;
    QSpinBox *mMaxBlankLines = nullptr;
    QLabel *mBlankUnit = nullptr;
    QVector<QComboBox *> mModeCombos;

    void setupGeneralTab();
    void setupBracesTab();
    void setupIndentTab();
    void setupBlankLinesTab();
    void applyWidgets();
    CodeFormat::FormatOptions collectOptions() const;
    int presetIndexForName(const QString &name) const;
    void setPresetComboIndex(int index);
    void scheduleDemo();
    void onPresetSelected(int index);
    void onStyleEdited();
    void onNonStyleEdited();
    void syncSharedIndentEnabled();
};

#endif // CODEFORMATTERWIDGET_H
