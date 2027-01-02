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
#ifndef FORMATTERGENERALWIDGET_H
#define FORMATTERGENERALWIDGET_H

#include "settingswidget.h"
#include "../formatter/codeformatter.h"
#include <QTimer>

namespace Ui {
class FormatterGeneralWidget;
}

class ColorManager;

class FormatterGeneralWidget : public SettingsWidget
{
    Q_OBJECT

public:
    explicit FormatterGeneralWidget(ColorManager *colorManager, const QString &name, const QString &group,
                                    IconsManager *iconsManager, QWidget *parent = nullptr);
    ~FormatterGeneralWidget();

private slots:
    void updateDemo();
    void onPresetChanged(int index);
    void scheduleDemo();

private:
    Ui::FormatterGeneralWidget *ui;
    QTimer mDemoTimer;
    CodeFormat::FormatOptions mLoadingOptions;
    bool mLoading = false;

    CodeFormat::FormatOptions collectOptions() const;
    void applyOptionsToWidgets(const CodeFormat::FormatOptions &opt);
    void syncPresetName();
    void onSharedIndentChanged();

protected:
    void doLoad() override;
    void doSave() override;
};

#endif // FORMATTERGENERALWIDGET_H
