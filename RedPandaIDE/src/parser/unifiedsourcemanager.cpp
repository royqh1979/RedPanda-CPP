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
#include "unifiedsourcemanager.h"

#include <cstring>

QChar *SourceManager::allocate(qsizetype count)
{
    if (count <= 0)
        return nullptr;
    constexpr qsizetype BLOCK_CHARS = 65536;
    if (mRemaining < count) {
        const qsizetype blockChars = qMax(count, BLOCK_CHARS);
        mBlocks.emplace_back(std::make_unique<QChar[]>(static_cast<size_t>(blockChars)));
        mCur = mBlocks.back().get();
        mRemaining = blockChars;
    }
    QChar *p = mCur;
    mCur += count;
    mRemaining -= count;
    return p;
}

QStringView SourceManager::storeSyntheticText(QStringView text)
{
    if (text.isEmpty())
        return QStringView();
    QChar *dst = allocate(text.size());
    std::memcpy(dst, text.data(), static_cast<size_t>(text.size()) * sizeof(QChar));
    return QStringView(dst, text.size());
}
