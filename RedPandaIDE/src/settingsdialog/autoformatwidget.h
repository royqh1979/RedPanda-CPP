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
#ifndef AUTO_FORMAT_WIDGET_H
#define AUTO_FORMAT_WIDGET_H

#include "settingswidget.h"
#include <QVector>

class QCheckBox;
class QComboBox;

namespace Ui {
class AutoFormatWidget;
}

class ColorManager;

class AutoFormatWidget : public SettingsWidget
{
    Q_OBJECT

public:
    explicit AutoFormatWidget(ColorManager *colorManager, const QString &name,
                              const QString &group, IconsManager *iconsManager,
                              QWidget *parent = nullptr);
    ~AutoFormatWidget();

protected:
    void doLoad() override;
    void doSave() override;

private:
    Ui::AutoFormatWidget *ui;
    QCheckBox *mFollowDocIndent = nullptr;
    QVector<QCheckBox *> mScenarioChecks;
    QVector<QComboBox *> mScenarioCombos;
};

#endif // AUTO_FORMAT_WIDGET_H
