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
#ifndef UNIFIEDTOKENBUFFER_H
#define UNIFIEDTOKENBUFFER_H

#include <QVector>

#include "unifiedsourcemanager.h"

class UnifiedTokenBuffer
{
public:
    UnifiedTokenBuffer() = default;
    UnifiedTokenBuffer(const UnifiedTokenBuffer &) = delete;
    UnifiedTokenBuffer &operator=(const UnifiedTokenBuffer &) = delete;

    int append(const UnifiedToken &token);
    int appendBoundary(const UnifiedToken &token,
                       UnifiedFileBoundary boundary);
    void freeze();
    bool isFrozen() const;
    int size() const;
    const UnifiedToken &at(int index) const;
    const UnifiedToken &operator[](int index) const;
    const QVector<UnifiedToken> &tokens() const;
    const QVector<UnifiedFileBoundary> &boundaries() const;
    const UnifiedFileBoundary *boundaryForToken(int tokenIndex) const;
    static const UnifiedToken &fileEndToken();

private:
    void appendPairingIndex(int tokenIndex);

    QVector<UnifiedToken> mTokens;
    QVector<UnifiedFileBoundary> mBoundaries;
    QVector<int> mUnmatchedBraces;
    QVector<int> mUnmatchedBrackets;
    QVector<int> mUnmatchedParentheses;
    bool mFrozen = false;
};

QVector<bool> computeUnifiedLayoutOccupancy(const UnifiedTokenBuffer &buffer, int rowCount);

class UnifiedTokenBatch
{
public:
    UnifiedTokenBatch() = default;
    UnifiedTokenBatch(const UnifiedTokenBatch &) = delete;
    UnifiedTokenBatch &operator=(const UnifiedTokenBatch &) = delete;

    SourceManager &sources();
    const SourceManager &sources() const;
    UnifiedTokenBuffer &buffer();
    const UnifiedTokenBuffer &buffer() const;
    const QVector<UnifiedDirective> &directives() const;
    const QVector<UnifiedLayoutLine> &layoutLines() const;
    void freeze();
    bool isFrozen() const;

private:
    friend class UnifiedDirectiveEngine;
    int appendDirective(UnifiedToken token, UnifiedDirective directive);
    int appendLayoutLine(const UnifiedLayoutLine &line);
    void patchLayoutLine(int index, const UnifiedLayoutLine &line);

    SourceManager mSources;
    UnifiedTokenBuffer mBuffer;
    QVector<UnifiedDirective> mDirectives;
    QVector<UnifiedLayoutLine> mLayoutLines;
};

class UnifiedTokenCursor
{
public:
    using Checkpoint = UnifiedTokenCheckpoint;
    enum class MatchStatus { SameFile, FileEnd, CrossFile, Unmatched };

    explicit UnifiedTokenCursor(const UnifiedTokenBuffer &buffer);
    bool atEnd() const;
    int index() const;
    int greaterConsumed() const;
    const UnifiedToken &current() const;
    const UnifiedToken &peek(int offset = 1) const;
    QStringView currentText() const;
    void advance();
    bool consume(const char *text);
    bool consume(QStringView text);
    bool consumeGreater();
    Checkpoint checkpoint() const;
    void restore(Checkpoint checkpoint);
    bool isFileBoundaryToken() const;
    bool isFileBoundaryToken(int index) const;
    MatchStatus matchStatus() const;
    MatchStatus skipToMatch();
    void advanceToFileEnd();

private:
    template <typename TextLike>
    bool consumeImpl(const TextLike &text)
    {
        if (text == QLatin1String(">"))
            return consumeGreater();
        if (atEnd() || currentText() != text)
            return false;
        advance();
        return true;
    }

    const UnifiedTokenBuffer *mBuffer;
    int mIndex = 0;
    int mGreaterConsumed = 0;
};

#endif // UNIFIEDTOKENBUFFER_H
