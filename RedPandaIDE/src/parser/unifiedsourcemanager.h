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
#ifndef UNIFIEDSOURCEMANAGER_H
#define UNIFIEDSOURCEMANAGER_H

#include <deque>

#include <QString>
#include <QStringView>

class SourceManager
{
public:
    SourceManager() = default;
    SourceManager(const SourceManager &) = delete;
    SourceManager &operator=(const SourceManager &) = delete;
    SourceManager(SourceManager &&) noexcept = default;
    SourceManager &operator=(SourceManager &&) noexcept = default;

    QStringView storeSyntheticText(QString text);

private:
    std::deque<QString> mSyntheticTexts;
};

#endif // UNIFIEDSOURCEMANAGER_H
