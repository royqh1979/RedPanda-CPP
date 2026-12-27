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
#include <utility>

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

    const PreprocessedToken *nextToken()
    {
        if (mStopped)
            return nullptr;
        if (mHasPeeked) {
            mHasPeeked = false;
            return &mCurrentToken;
        }
        return nextTokenImpl() ? &mCurrentToken : nullptr;
    }
    const PreprocessedToken *peekToken()
    {
        if (mStopped)
            return nullptr;
        if (!mHasPeeked) {
            if (!nextTokenImpl())
                return nullptr;
            mHasPeeked = true;
        }
        return &mCurrentToken;
    }
    bool skipToBranchDirective();
    void skipRestOfLogicalLine(int logicalLine);
    SourcePosition physicalPosition() const
    {
        return SourcePosition{mLine, mCol};
    }
    bool stopped() const
    {
        return mStopped;
    }
    int lastTokenLogicalLine() const { return mLastTokenLogicalLine; }

private:
    class SegmentAccumulator
    {
    public:
        SegmentAccumulator(TokenTextArena &sources, const QStringList *lines,
                           int line, int startCh)
            : mTextArena(sources), mLines(lines), mStartLine(line),
              mStartCh(startCh), mSegLine(line), mSegStartCh(startCh)
        {
        }

        void cutSegment(int endChOnCurrentLine, int newLine,
                        const QString &separator, int nextStartCh = 0)
        {
            appendSlice(mSegLine, mSegStartCh, endChOnCurrentLine);
            mText.append(separator);
            mMultiLine = true;
            mSegLine = newLine;
            mSegStartCh = nextStartCh;
        }

        QStringView finish(int endCh)
        {
            if (!mMultiLine) {
                Q_ASSERT(endCh >= mStartCh && endCh <= (*mLines)[mStartLine].size());
                return QStringView((*mLines)[mStartLine].constData() + mStartCh,
                                   endCh - mStartCh);
            }
            appendSlice(mSegLine, mSegStartCh, endCh);
            return mTextArena.copyText(std::move(mText));
        }

    private:
        void appendSlice(int line, int from, int to)
        {
            Q_ASSERT(from >= 0 && to >= from && to <= (*mLines)[line].size());
            if (to > from)
                mText.append((*mLines)[line].constData() + from, to - from);
        }

        TokenTextArena &mTextArena;
        const QStringList *mLines;
        int mStartLine;
        int mStartCh;
        int mSegLine;
        int mSegStartCh;
        bool mMultiLine = false;
        QString mText;
    };

    struct TokenStart {
        SourcePosition position;
        int logicalLine;
        QStringView leadingSpace;
    };

    bool nextTokenImpl();
    bool skipInterTokenTrivia();
    SourcePosition savePosition() const { return SourcePosition{mLine, mCol}; }
    void restorePosition(const SourcePosition &pos) { mLine = pos.line; mCol = pos.column; }
    QChar peekChar() const
    {
        if (mLine >= mLines->size())
            return QChar();
        const QString &line = (*mLines)[mLine];
        if (mCol >= line.size())
            return QChar();
        return line.at(mCol);
    }
    bool advanceChar()
    {
        ++mCol;
        return skipSplices();
    }
    void advanceTokenChar(SegmentAccumulator &acc)
    {
        const int endChOnLine = mCol + 1;
        if (advanceChar())
            acc.cutSegment(endChOnLine, mLine, QString(), mCol);
    }
    bool isSpliceBackslashAt() const
    {
        if (mLine + 1 >= mLines->size() || mCol >= (*mLines)[mLine].size())
            return false;
        const QString &s = (*mLines)[mLine];
        if (s.at(mCol) != QLatin1Char('\\'))
            return false;
        for (int i = mCol + 1; i < s.size(); ++i) {
            const QChar c = s.at(i);
            if (c != QLatin1Char(' ') && c != QLatin1Char('\t'))
                return false;
        }
        return true;
    }
    bool skipSplices()
    {
        bool skipped = false;
        while (isSpliceBackslashAt()) {
            ++mLine;
            mCol = 0;
            materializePendingText();
            skipped = true;
        }
        return skipped;
    }
    bool advanceLine()
    {
        ++mLine;
        mCol = 0;
        return skipSplices();
    }
    void appendPendingSpaceChars(int line, int startCh, int length)
    {
        if (length <= 0)
            return;
        if (mPendingSpaceCanView) {
            if (mPendingSpaceViewLength == 0) {
                mPendingSpaceViewLine = line;
                mPendingSpaceViewStart = startCh;
                mPendingSpaceViewLength = length;
                return;
            }
            if (line == mPendingSpaceViewLine
                    && mPendingSpaceViewStart + mPendingSpaceViewLength == startCh) {
                mPendingSpaceViewLength += length;
                return;
            }
            materializePendingText();
        }
        mPendingSpaceText.append((*mLines)[line].constData() + startCh, length);
    }
    void materializePendingText()
    {
        if (mPendingSpaceCanView && mPendingSpaceViewLength > 0) {
            mPendingSpaceText.append((*mLines)[mPendingSpaceViewLine].constData() + mPendingSpaceViewStart,
                                mPendingSpaceViewLength);
        }
        mPendingSpaceCanView = false;
    }
    QStringView takePendingWhitespace()
    {
        QStringView result;
        if (mPendingSpaceCanView) {
            if (mPendingSpaceViewLength > 0)
                result = QStringView((*mLines)[mPendingSpaceViewLine].constData()
                                     + mPendingSpaceViewStart, mPendingSpaceViewLength);
        } else if (!mPendingSpaceText.isEmpty()) {
            result = mTextArena->copyText(mPendingSpaceText);
        }
        mPendingSpaceText.clear();
        mPendingSpaceCanView = true;
        mPendingSpaceViewLength = 0;
        return result;
    }
    void discardPendingWhitespace()
    {
        mPendingSpaceText.clear();
        mPendingSpaceCanView = true;
        mPendingSpaceViewLength = 0;
    }
    bool checkStopped()
    {
        if (mStopped)
            return true;
        if (!mStopRequested)
            return false;
        if (mStopCheckCountdown > 0) {
            --mStopCheckCountdown;
            return false;
        }
        mStopCheckCountdown = 31;
        if (mStopRequested()) {
            mStopped = true;
            return true;
        }
        return false;
    }
    bool scanBlockComment();
    bool scanRawString(int prefixLen, const TokenStart &ts);
    bool isValidRawPrefixAt(int &prefixLen);
    int literalQuoteOffset();
    bool scanStringOrCharLiteral(int quoteOffset, const TokenStart &ts);
    bool readUdlSuffix(SegmentAccumulator &acc);
    bool scanIdentifier(const TokenStart &ts);
    bool scanNumber(const TokenStart &ts);
    bool scanOperator(const TokenStart &ts);
    bool scanDirectiveHead(const TokenStart &ts);
    bool finishToken(CppTokenizer::TokenKind kind,
                      const QStringView &spelling,
                      const TokenStart &ts)
    {
        mCurrentToken.kind = kind;
        mCurrentToken.text = spelling;
        mCurrentToken.fileName = mFileName;
        mCurrentToken.position = ts.position;
        mCurrentToken.leadingSpace = ts.leadingSpace;
        mCurrentToken.atBol = ts.logicalLine != mLastTokenLogicalLine;
        mCurrentToken.matchingBracketIndex = -1;
        mCurrentToken.noExpand = false;
        if (kind == CppTokenizer::TokenKind::Identifier) {
            mCurrentToken.identifierHash = hashIdentifierText(spelling);
            mCurrentToken.keyword = lookupCppKeyword(mCurrentToken.identifierHash, spelling);
        } else {
            mCurrentToken.identifierHash = 0;
            mCurrentToken.keyword = CppKeyword::None;
        }
        mLastTokenLogicalLine = ts.logicalLine;
        return true;
    }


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
