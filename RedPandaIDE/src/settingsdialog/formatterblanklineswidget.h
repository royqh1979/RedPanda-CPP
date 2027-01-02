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
#ifndef FORMATTER_BLANK_LINES_WIDGET_H
#define FORMATTER_BLANK_LINES_WIDGET_H

#include "settingswidget.h"
#include "../formatter/codeformatter.h"
#include <QTimer>
#include <QVector>

class QComboBox;

namespace Ui {
class FormatterBlankLinesWidget;
}

class ColorManager;

class FormatterBlankLinesWidget : public SettingsWidget
{
    Q_OBJECT

public:
    explicit FormatterBlankLinesWidget(ColorManager *colorManager, const QString &name,
                                       const QString &group, IconsManager *iconsManager,
                                       QWidget *parent = nullptr);
    ~FormatterBlankLinesWidget();

protected:
    void doLoad() override;
    void doSave() override;

private slots:
    void updateDemo();

private:
    Ui::FormatterBlankLinesWidget *ui;
    QVector<QComboBox *> mModeCombos;
    QTimer mDemoTimer;
    CodeFormat::FormatOptions mOptions;
    bool mLoading = false;

    CodeFormat::FormatOptions collectOptions() const;
    void scheduleDemo();
};

#endif // FORMATTER_BLANK_LINES_WIDGET_H
