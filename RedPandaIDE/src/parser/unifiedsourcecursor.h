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
#ifndef UNIFIEDSOURCECURSOR_H
#define UNIFIEDSOURCECURSOR_H

#include <functional>
#include <optional>

#include <QVector>
#include <QStringView>

#include "unifiedsourcemanager.h"

struct UnifiedSourceLineLayout {
    int physicalLine = -1;
    QStringView trailingWhitespace;
};

class UnifiedSourceCursor
{
public:
    using StopRequestedHandler = std::function<bool()>;

    UnifiedSourceCursor(SourceManager &sources, SourceFileId fileId,
                        SourcePosition start = SourcePosition{0, 0},
                        StopRequestedHandler stopRequested = {});
    UnifiedSourceCursor(const UnifiedSourceCursor &) = delete;
    UnifiedSourceCursor &operator=(const UnifiedSourceCursor &) = delete;

    std::optional<UnifiedToken> nextToken();
    std::optional<UnifiedToken> peekToken();
    SourcePosition position() const;
    bool stopped() const;
    const QVector<UnifiedSourceLineLayout> &lineLayouts() const;

private:
    class SegmentAccumulator;

    struct LogicalUnit {
        QChar ch;
        int line = -1;
        int col = -1;
    };

    struct TokenStart {
        SourcePosition position;
        int logicalLine;
        QStringView leadingWs;
    };

    std::optional<UnifiedToken> nextTokenImpl();
    bool skipInterTokenTrivia();
    int readLogicalUnitsOnLine(int line, int col, LogicalUnit *out, int maxOut) const;
    void advancePhysicalToUnitEnd(const LogicalUnit &lastUnit);
    void consumeLogicalUnits(SegmentAccumulator &acc, const LogicalUnit *units, int count);
    void cutSegmentAcrossSplices(SegmentAccumulator &acc);
    bool isSpliceBackslashAt(int line, int col) const;
    bool skipSplices();
    void crossUnsplicedNewline();
    void ensureLayoutForCurrentLine();
    UnifiedSourceLineLayout &layoutForPhysicalLine(int line);
    void appendRealWhitespace(int line, int startCh, int length);
    QStringView takePendingWhitespace();
    void flushPendingToTrailing(int line);
    bool checkStopped();
    bool scanBlockComment();
    std::optional<UnifiedToken> scanRawString(int prefixLen, const TokenStart &ts);
    bool isValidRawPrefixAt(int line, int col, int &prefixLen) const;
    std::optional<UnifiedToken> scanStringOrCharLiteral(int quoteOffset, const TokenStart &ts);
    int literalQuoteOffsetAt(int line, int col, bool &isChar) const;
    bool readUdlSuffix(SegmentAccumulator &acc);
    std::optional<UnifiedToken> scanIdentifier(const TokenStart &ts);
    std::optional<UnifiedToken> scanNumber(const TokenStart &ts);
    std::optional<UnifiedToken> scanOperator(const TokenStart &ts);
    UnifiedToken finishToken(CppTokenizer::TokenKind kind, const QStringView &spelling,
                             const TokenStart &ts);

    SourceManager *mSources;
    const QStringList *mLines;
    SourceFileId mFileId;
    StopRequestedHandler mStopRequested;

    int mLine = 0;
    int mCol = 0;
    int mLogicalLine = 0;
    int mLastTokenLogicalLine = -1;
    bool mEof = false;
    bool mStopped = false;

    QString mPendingText;
    bool mPendingCanView = true;
    int mPendingViewLine = -1;
    int mPendingViewStart = 0;
    int mPendingViewLength = 0;

    int mFirstLayoutLine = 0;
    QVector<UnifiedSourceLineLayout> mLineLayouts;
    std::optional<UnifiedToken> mPeekedToken;
};

#endif // UNIFIEDSOURCECURSOR_H
