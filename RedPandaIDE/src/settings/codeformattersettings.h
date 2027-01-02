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
#ifndef CODE_FORMATTER_SETTINGS_H
#define CODE_FORMATTER_SETTINGS_H

#include "basesettings.h"
#include "../formatter/codeformatter.h"

#define SETTING_CODE_FORMATTER "CodeFormatter"

class CodeFormatterSettings : public BaseSettings
{
public:
    explicit CodeFormatterSettings(SettingsPersistor* persistor);

    CodeFormat::FormatOptions formatOptions() const { return mOptions; }
    void setFormatOptions(const CodeFormat::FormatOptions &options) { mOptions = options; }

protected:
    void doSave() override;
    void doLoad() override;

private:
    CodeFormat::FormatOptions mOptions;
};

#endif // CODE_FORMATTER_SETTINGS_H
