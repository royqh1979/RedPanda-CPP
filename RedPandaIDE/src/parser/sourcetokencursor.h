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
#ifndef SOURCETOKENCURSOR_H
#define SOURCETOKENCURSOR_H

#include <functional>
#include <optional>

#include <QVector>
#include <QString>
#include <QStringView>

#include "tokentextarena.h"
#include "preprocessedtoken.h"


class SourceTokenCursor
{
public:
    using StopRequestedHandler = std::function<bool()>;

    SourceTokenCursor(TokenTextArena &textArena, const QStringList &lines, const QString &fileName,
                        SourcePosition start = SourcePosition{0, 0},
                        StopRequestedHandler stopRequested = {}, bool mergeDirectiveHeadTokens = false);
    SourceTokenCursor(const SourceTokenCursor &) = delete;
    SourceTokenCursor &operator=(const SourceTokenCursor &) = delete;

    const PreprocessedToken *nextToken();
    const PreprocessedToken *peekToken();
    bool skipToBranchDirective();
    void skipRestOfLogicalLine(int logicalLine);
    SourcePosition physicalPosition() const;
    bool stopped() const;
    int lastTokenLogicalLine() const { return mLastTokenLogicalLine; }

private:
    class SegmentAccumulator;

    struct LogicalChar {
        QChar ch;
        int line = -1;
        int col = -1;
    };

    struct TokenStart {
        SourcePosition position;
        int logicalLine;
        QStringView leadingSpace;
    };

    bool nextTokenImpl();
    bool skipInterTokenTrivia();
    int readLogicalChars(int line, int col, LogicalChar *out, int maxOut) const;
    void advancePhysicalToCharEnd(const LogicalChar &lastChar);
    void advanceOverLogicalChars(SegmentAccumulator &acc, const LogicalChar *units, int count);
    void cutTokenTextAcrossSplices(SegmentAccumulator &acc);
    bool isSpliceBackslashAt(int line, int col) const;
    bool skipSplices();
    void crossUnsplicedNewline();
    void appendPendingSpaceChars(int line, int startCh, int length);
    void materializePendingText();
    QStringView takePendingWhitespace();
    void discardPendingWhitespace();
    bool checkStopped();
    bool scanBlockComment();
    bool scanRawString(int prefixLen, const TokenStart &ts);
    bool isValidRawPrefixAt(int line, int col, int &prefixLen) const;
    bool scanStringOrCharLiteral(int quoteOffset, const TokenStart &ts);
    int literalQuoteOffsetAt(int line, int col, bool &isChar) const;
    bool readUdlSuffix(SegmentAccumulator &acc);
    bool scanIdentifier(const TokenStart &ts);
    bool scanNumber(const TokenStart &ts);
    bool scanOperator(const TokenStart &ts);
    bool scanDirectiveHead(const TokenStart &ts);
    bool finishToken(CppTokenizer::TokenKind kind, const QStringView &text,
                     const TokenStart &ts);

    TokenTextArena *mTextArena;
    const QStringList *mLines;
    QString mFileName;
    StopRequestedHandler mStopRequested;
    bool mMergeDirectiveHeadTokens = false;

    int mLine = 0;
    int mCol = 0;
    int mLogicalLine = 0;
    int mLastTokenLogicalLine = -1;
    bool mEof = false;
    bool mStopped = false;
    int mStopCheckCountdown = 0;

    QString mPendingSpaceText;
    bool mPendingSpaceCanView = true;
    int mPendingSpaceViewLine = -1;
    int mPendingSpaceViewStart = 0;
    int mPendingSpaceViewLength = 0;
    PreprocessedToken mCurrentToken;
    bool mHasPeeked = false;
};

#endif // SOURCETOKENCURSOR_H
