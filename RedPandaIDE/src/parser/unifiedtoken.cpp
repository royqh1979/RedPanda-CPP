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
#include "unifiedtoken.h"

#include <utility>

bool UnifiedSourceLocation::operator==(const UnifiedSourceLocation &other) const
{
    return fileId == other.fileId && position == other.position;
}

bool UnifiedTokenRange::isValid() const
{
    if (start.index < 0 || end.index < start.index)
        return false;
    if ((start.greaterConsumed != 0 && start.greaterConsumed != 1)
            || (end.greaterConsumed != 0 && end.greaterConsumed != 1))
        return false;
    if (start.index == end.index && start.greaterConsumed > end.greaterConsumed)
        return false;
    return true;
}

UnifiedDefine::UnifiedDefine(QString name, QString replacementText)
    : mName(std::move(name)), mReplacementText(std::move(replacementText))
{
}

const QString &UnifiedDefine::name() const
{
    return mName;
}

const QString &UnifiedDefine::replacementText() const
{
    return mReplacementText;
}

QStringView UnifiedDefine::replacementView() const
{
    return QStringView(mReplacementText);
}
