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
#include "unifiedtokenbuffer.h"

#include <algorithm>
#include <utility>

int UnifiedTokenBuffer::append(const UnifiedToken &token)
{
    Q_ASSERT(!mFrozen);
    Q_ASSERT(token.kind != CppTokenizer::TokenKind::Whitespace);
    const int index = mTokens.size();
    UnifiedToken copy = token;
    copy.matchIndex = -1;
    copy.boundaryIndex = -1;
    mTokens.append(copy);
    appendPairingIndex(index);
    return index;
}

int UnifiedTokenBuffer::appendBoundary(const UnifiedToken &token,
                                       UnifiedFileBoundary boundary)
{
    Q_ASSERT(!mFrozen);
    Q_ASSERT(token.kind == CppTokenizer::TokenKind::Whitespace);
    Q_ASSERT(boundary.kind == UnifiedBoundaryKind::Enter
             || boundary.kind == UnifiedBoundaryKind::Return);
    Q_ASSERT(!token.spelling.isEmpty());
    for (QChar ch : token.spelling)
        Q_ASSERT(ch.isSpace());

    const int index = mTokens.size();
    const int boundaryVecIndex = mBoundaries.size();
    UnifiedToken copy = token;
    copy.matchIndex = -1;
    copy.boundaryIndex = boundaryVecIndex;
    mTokens.append(copy);

    boundary.tokenIndex = index;
    mBoundaries.append(boundary);
    return index;
}

void UnifiedTokenBuffer::appendPairingIndex(int tokenIndex)
{
    UnifiedToken &token = mTokens[tokenIndex];
    if (token.kind != CppTokenizer::TokenKind::Operator)
        return;

    const QStringView text = token.spelling;
    if (text == QLatin1String("{")) {
        mUnmatchedBraces.append(tokenIndex);
    } else if (text == QLatin1String("}")) {
        if (!mUnmatchedBraces.isEmpty()) {
            const int open = mUnmatchedBraces.takeLast();
            mTokens[open].matchIndex = tokenIndex;
            token.matchIndex = open;
        }
    } else if (text == QLatin1String("[")) {
        mUnmatchedBrackets.append(tokenIndex);
    } else if (text == QLatin1String("]")) {
        if (!mUnmatchedBrackets.isEmpty()) {
            const int open = mUnmatchedBrackets.takeLast();
            mTokens[open].matchIndex = tokenIndex;
            token.matchIndex = open;
        }
    } else if (text == QLatin1String("(")) {
        mUnmatchedParentheses.append(tokenIndex);
    } else if (text == QLatin1String(")")) {
        if (!mUnmatchedParentheses.isEmpty()) {
            const int open = mUnmatchedParentheses.takeLast();
            mTokens[open].matchIndex = tokenIndex;
            token.matchIndex = open;
        }
    }
}

void UnifiedTokenBuffer::freeze()
{
    if (mFrozen)
        return;

    QVector<int> boundaryTokenIndices;
    boundaryTokenIndices.reserve(mBoundaries.size());
    for (const UnifiedFileBoundary &boundary : mBoundaries)
        boundaryTokenIndices.append(boundary.tokenIndex);

    auto firstBoundaryAfter = [&](int openIndex) {
        auto it = std::upper_bound(boundaryTokenIndices.constBegin(),
                                   boundaryTokenIndices.constEnd(), openIndex);
        return it == boundaryTokenIndices.constEnd() ? mTokens.size() : *it;
    };

    for (int open : mUnmatchedBraces)
        mTokens[open].matchIndex = firstBoundaryAfter(open);
    for (int open : mUnmatchedBrackets)
        mTokens[open].matchIndex = firstBoundaryAfter(open);
    for (int open : mUnmatchedParentheses)
        mTokens[open].matchIndex = firstBoundaryAfter(open);

    mUnmatchedBraces.clear();
    mUnmatchedBrackets.clear();
    mUnmatchedParentheses.clear();
    mFrozen = true;
}

bool UnifiedTokenBuffer::isFrozen() const
{
    return mFrozen;
}

int UnifiedTokenBuffer::size() const
{
    return mTokens.size();
}

const UnifiedToken &UnifiedTokenBuffer::at(int index) const
{
    return mTokens.at(index);
}

const UnifiedToken &UnifiedTokenBuffer::operator[](int index) const
{
    return mTokens.at(index);
}

const QVector<UnifiedToken> &UnifiedTokenBuffer::tokens() const
{
    return mTokens;
}

const QVector<UnifiedFileBoundary> &UnifiedTokenBuffer::boundaries() const
{
    return mBoundaries;
}

const UnifiedFileBoundary *UnifiedTokenBuffer::boundaryForToken(int tokenIndex) const
{
    if (tokenIndex < 0 || tokenIndex >= mTokens.size())
        return nullptr;
    const UnifiedToken &token = mTokens.at(tokenIndex);
    if (token.kind != CppTokenizer::TokenKind::Whitespace
            || token.boundaryIndex < 0 || token.boundaryIndex >= mBoundaries.size())
        return nullptr;
    return &mBoundaries.at(token.boundaryIndex);
}

const UnifiedToken &UnifiedTokenBuffer::fileEndToken()
{
    static const UnifiedToken sFileEnd = []() {
        UnifiedToken token;
        token.kind = CppTokenizer::TokenKind::FileEnd;
        return token;
    }();
    return sFileEnd;
}

QVector<bool> computeUnifiedLayoutOccupancy(const UnifiedTokenBuffer &buffer, int rowCount)
{
    QVector<bool> occupied(rowCount, false);
    int row = -1;
    for (const UnifiedToken &t : buffer.tokens()) {
        if (t.kind == CppTokenizer::TokenKind::Whitespace
                || t.kind == CppTokenizer::TokenKind::Preprocessor)
            continue;
        const int logicalStart = t.logicalLine;
        if (logicalStart < 0 || logicalStart >= rowCount)
            continue;
        row = row < 0 ? logicalStart : qMax(row, logicalStart);
        const QStringList fragments = t.spelling.toString().split(QLatin1Char('\n'));
        for (int f = 0; f < fragments.size(); ++f) {
            if (f > 0)
                row = qMax(row + 1, logicalStart + f);
            if (row >= 0 && row < rowCount)
                occupied[row] = true;
        }
    }
    return occupied;
}

SourceManager &UnifiedTokenBatch::sources()
{
    return mSources;
}

const SourceManager &UnifiedTokenBatch::sources() const
{
    return mSources;
}

UnifiedTokenBuffer &UnifiedTokenBatch::buffer()
{
    return mBuffer;
}

const UnifiedTokenBuffer &UnifiedTokenBatch::buffer() const
{
    return mBuffer;
}

const QVector<UnifiedDirective> &UnifiedTokenBatch::directives() const
{
    return mDirectives;
}

const QVector<UnifiedLayoutLine> &UnifiedTokenBatch::layoutLines() const
{
    return mLayoutLines;
}

int UnifiedTokenBatch::appendDirective(UnifiedToken token, UnifiedDirective directive)
{
    Q_ASSERT(!isFrozen());
    const int directiveIndex = mDirectives.size();
    mDirectives.append(std::move(directive));
    token.kind = CppTokenizer::TokenKind::Preprocessor;
    token.directiveIndex = directiveIndex;
    mBuffer.append(token);
    return directiveIndex;
}

int UnifiedTokenBatch::appendLayoutLine(const UnifiedLayoutLine &line)
{
    Q_ASSERT(!isFrozen());
    mLayoutLines.append(line);
    return mLayoutLines.size() - 1;
}

void UnifiedTokenBatch::patchLayoutLine(int index, const UnifiedLayoutLine &line)
{
    Q_ASSERT(!isFrozen());
    mLayoutLines[index] = line;
}

void UnifiedTokenBatch::freeze()
{
    mBuffer.freeze();
}

bool UnifiedTokenBatch::isFrozen() const
{
    return mBuffer.isFrozen();
}

UnifiedTokenCursor::UnifiedTokenCursor(const UnifiedTokenBuffer &buffer)
    : mBuffer(&buffer)
{
}

bool UnifiedTokenCursor::atEnd() const
{
    return mIndex >= mBuffer->size();
}

int UnifiedTokenCursor::index() const
{
    return mIndex;
}

int UnifiedTokenCursor::greaterConsumed() const
{
    return mGreaterConsumed;
}

const UnifiedToken &UnifiedTokenCursor::current() const
{
    if (mIndex < 0 || atEnd())
        return UnifiedTokenBuffer::fileEndToken();
    return mBuffer->at(mIndex);
}

const UnifiedToken &UnifiedTokenCursor::peek(int offset) const
{
    const int target = mIndex + offset;
    if (target < 0 || target >= mBuffer->size())
        return UnifiedTokenBuffer::fileEndToken();
    return mBuffer->at(target);
}

QStringView UnifiedTokenCursor::currentText() const
{
    static const QString sGreater = QStringLiteral(">");
    if (atEnd() || mIndex < 0)
        return QStringView();
    if (mGreaterConsumed > 0)
        return QStringView(sGreater);
    return current().spelling;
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
    if (current().spelling == QLatin1String(">>") && mGreaterConsumed == 0) {
        mGreaterConsumed = 1;
        return true;
    }
    if (currentText() == QLatin1String(">")) {
        advance();
        return true;
    }
    return false;
}

UnifiedTokenCursor::Checkpoint UnifiedTokenCursor::checkpoint() const
{
    return Checkpoint{mIndex, mGreaterConsumed};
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
    return index >= 0 && index < mBuffer->size()
            && mBuffer->at(index).kind == CppTokenizer::TokenKind::Whitespace;
}

UnifiedTokenCursor::MatchStatus UnifiedTokenCursor::matchStatus() const
{
    if (atEnd() || mIndex < 0)
        return MatchStatus::Unmatched;
    const int target = current().matchIndex;
    if (target < 0 || target > mBuffer->size())
        return MatchStatus::Unmatched;
    if (target == mBuffer->size() || isFileBoundaryToken(target))
        return MatchStatus::FileEnd;
    if (mBuffer->at(target).effectiveLocation.fileId
            == current().effectiveLocation.fileId)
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
    int target = mBuffer->size();
    for (int i = mIndex + 1; i < mBuffer->size(); ++i) {
        if (isFileBoundaryToken(i)) {
            target = i;
            break;
        }
    }
    mIndex = target;
    mGreaterConsumed = 0;
}
