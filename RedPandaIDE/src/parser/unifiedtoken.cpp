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

UnifiedTokenCursor::UnifiedTokenCursor(const QVector<UnifiedToken> &tokens)
    : mTokens(&tokens), mEndIndex(tokens.size())
{
}

UnifiedTokenCursor UnifiedTokenCursor::subCursor(Checkpoint start, Checkpoint end) const
{
    UnifiedTokenCursor cursor(*mTokens);
    cursor.mIndex = start.index;
    cursor.mGreaterConsumed = start.greaterConsumed;
    cursor.mEndIndex = end.index;
    cursor.mEndGreaterConsumed = end.greaterConsumed;
    return cursor;
}

void UnifiedTokenCursor::advance()
{
    if (atEnd())
        return;
    ++mIndex;
    mGreaterConsumed = 0;
}

bool UnifiedTokenCursor::consume(const char *text)
{
    return consumeImpl<QLatin1String>(QLatin1String(text ? text : ""));
}

bool UnifiedTokenCursor::consume(QStringView text)
{
    return consumeImpl(text);
}

bool UnifiedTokenCursor::consumeGreater()
{
    if (atEnd())
        return false;
    if (current().text == QLatin1String(">>") && mGreaterConsumed == 0) {
        mGreaterConsumed = 1;
        return true;
    }
    if (currentText() == QLatin1String(">")) {
        advance();
        return true;
    }
    return false;
}

void UnifiedTokenCursor::restore(Checkpoint checkpoint)
{
    mIndex = checkpoint.index;
    mGreaterConsumed = checkpoint.greaterConsumed;
}

bool UnifiedTokenCursor::isFileBoundaryToken() const
{
    return isFileBoundaryToken(mIndex);
}

bool UnifiedTokenCursor::isFileBoundaryToken(int index) const
{
    return index >= 0 && index < mTokens->size()
            && mTokens->at(index).kind == CppTokenizer::TokenKind::FileBoundary;
}

UnifiedTokenCursor::MatchStatus UnifiedTokenCursor::matchStatus() const
{
    if (atEnd() || mIndex < 0)
        return MatchStatus::Unmatched;
    const int target = current().matchIndex;
    if (target < 0 || target > mTokens->size())
        return MatchStatus::Unmatched;
    if (target == mTokens->size() || isFileBoundaryToken(target))
        return MatchStatus::FileEnd;
    if (mTokens->at(target).fileName == current().fileName)
        return MatchStatus::SameFile;
    return MatchStatus::CrossFile;
}

UnifiedTokenCursor::MatchStatus UnifiedTokenCursor::skipToMatch()
{
    const MatchStatus status = matchStatus();
    switch (status) {
    case MatchStatus::SameFile:
    case MatchStatus::FileEnd:
        mIndex = current().matchIndex;
        mGreaterConsumed = 0;
        break;
    case MatchStatus::CrossFile:
        advanceToFileEnd();
        break;
    case MatchStatus::Unmatched:
        break;
    }
    return status;
}

void UnifiedTokenCursor::advanceToFileEnd()
{
    int target = mTokens->size();
    for (int i = mIndex + 1; i < mTokens->size(); ++i) {
        if (isFileBoundaryToken(i)) {
            target = i;
            break;
        }
    }
    mIndex = target;
    mGreaterConsumed = 0;
}
