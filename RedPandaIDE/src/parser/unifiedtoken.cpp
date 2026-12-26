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
    if ((start.gtHalfConsumed != 0 && start.gtHalfConsumed != 1)
            || (end.gtHalfConsumed != 0 && end.gtHalfConsumed != 1))
        return false;
    if (start.index == end.index && start.gtHalfConsumed > end.gtHalfConsumed)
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
    cursor.mGtHalfConsumed = start.gtHalfConsumed;
    cursor.mEndIndex = end.index;
    cursor.mEndGtHalfConsumed = end.gtHalfConsumed;
    return cursor;
}

void UnifiedTokenCursor::advance()
{
    if (atEnd())
        return;
    ++mIndex;
    mGtHalfConsumed = 0;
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
    if (current().text == QLatin1String(">>") && mGtHalfConsumed == 0) {
        mGtHalfConsumed = 1;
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
    mGtHalfConsumed = checkpoint.gtHalfConsumed;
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

UnifiedTokenCursor::MatchScope UnifiedTokenCursor::matchScope() const
{
    if (atEnd() || mIndex < 0)
        return MatchScope::Unmatched;
    const int target = current().matchingBracketIndex;
    if (target < 0 || target > mTokens->size())
        return MatchScope::Unmatched;
    if (target == mTokens->size() || isFileBoundaryToken(target))
        return MatchScope::FileEnd;
    if (mTokens->at(target).fileName == current().fileName)
        return MatchScope::SameFile;
    return MatchScope::CrossFile;
}

UnifiedTokenCursor::MatchScope UnifiedTokenCursor::skipToMatch()
{
    const MatchScope status = matchScope();
    switch (status) {
    case MatchScope::SameFile:
    case MatchScope::FileEnd:
        mIndex = current().matchingBracketIndex;
        mGtHalfConsumed = 0;
        break;
    case MatchScope::CrossFile:
        advanceToFileEnd();
        break;
    case MatchScope::Unmatched:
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
    mGtHalfConsumed = 0;
}
