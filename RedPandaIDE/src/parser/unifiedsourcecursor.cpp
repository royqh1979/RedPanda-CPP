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
#include "unifiedsourcecursor.h"

#include <cstring>
#include <utility>

#include <qsynedit/cppidentifier.h>

namespace {

bool isValidRawDelimiterChar(QChar ch)
{
    return ch.isPrint() && ch != QLatin1Char(' ') && ch != QLatin1Char('(')
            && ch != QLatin1Char(')') && ch != QLatin1Char('\\');
}

} // namespace

class UnifiedSourceCursor::SegmentAccumulator
{
public:
    SegmentAccumulator(SourceManager &sources, const QStringList *lines,
                       int line, int startCh)
        : mSources(sources), mLines(lines), mStartLine(line),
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
        return mSources.storeSyntheticText(std::move(mText));
    }

private:
    SourceManager &mSources;
    void appendSlice(int line, int from, int to)
    {
        Q_ASSERT(from >= 0 && to >= from && to <= (*mLines)[line].size());
        if (to > from)
            mText.append((*mLines)[line].constData() + from, to - from);
    }

    const QStringList *mLines;
    int mStartLine;
    int mStartCh;
    int mSegLine;
    int mSegStartCh;
    bool mMultiLine = false;
    QString mText;
};


UnifiedSourceCursor::UnifiedSourceCursor(SourceManager &syntheticTexts, const QStringList &lines,
                                         const QString &fileName, SourcePosition start,
                                         StopRequestedHandler stopRequested, bool mergeDirectiveHeadTokens)
    : mSources(&syntheticTexts),
      mLines(&lines),
      mFileName(fileName),
      mStopRequested(std::move(stopRequested)),
      mMergeDirectiveHeadTokens(mergeDirectiveHeadTokens),
      mLine(start.line),
      mCol(start.ch),
      mLogicalLine(start.line)
{
    Q_ASSERT(start.line >= 0 && start.ch >= 0);
    if (!mLines->isEmpty() && start.line < mLines->size())
        Q_ASSERT(start.ch <= (*mLines)[start.line].size());
}

const UnifiedToken *UnifiedSourceCursor::nextToken()
{
    if (mStopped)
        return nullptr;
    if (mHasPeeked) {
        mHasPeeked = false;
        return &mCurrentToken;
    }
    return nextTokenImpl() ? &mCurrentToken : nullptr;
}

const UnifiedToken *UnifiedSourceCursor::peekToken()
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

namespace {

bool isBranchDirectiveText(QStringView rest)
{
    auto cmdEq = [rest](QStringView word) {
        if (!rest.startsWith(word))
            return false;
        if (rest.size() == word.size())
            return true;
        const QChar c = rest.at(word.size());
        return !(c.isLetterOrNumber() || c == QLatin1Char('_'));
    };
    return cmdEq(QStringView(QStringLiteral("if")))
            || cmdEq(QStringView(QStringLiteral("ifdef")))
            || cmdEq(QStringView(QStringLiteral("ifndef")))
            || cmdEq(QStringView(QStringLiteral("elif")))
            || cmdEq(QStringView(QStringLiteral("elifdef")))
            || cmdEq(QStringView(QStringLiteral("elifndef")))
            || cmdEq(QStringView(QStringLiteral("else")))
            || cmdEq(QStringView(QStringLiteral("endif")));
}

} // namespace

bool UnifiedSourceCursor::skipToBranchDirective()
{
    // Skips non-active lines to logical line ends without emitting tokens into a stream;
    // stops only at BOL conditional directives (#if/#ifdef/#ifndef/#elif/#else/#endif...).
    if (mHasPeeked) {
        if (mCurrentToken.kind == CppTokenizer::TokenKind::Preprocessor
                && mCurrentToken.atBol
                && isBranchDirectiveText(mCurrentToken.text.mid(1)))
            return true;
        mHasPeeked = false;
        if (mLine < mLines->size() && !mEof)
            skipRestOfLogicalLine(mLogicalLine);
    }
    while (!mStopped && !mEof) {
        discardPendingWhitespace();
        if (checkStopped() || !skipInterTokenTrivia() || mLine >= mLines->size() || mEof)
            return false;
        const QString &line = (*mLines)[mLine];
        if (mCol < line.size() && line.at(mCol) == QLatin1Char('#') && mLogicalLine != mLastTokenLogicalLine) {
            int p = mCol + 1;
            while (p < line.size() && (line.at(p) == QLatin1Char(' ') || line.at(p) == QLatin1Char('\t')))
                ++p;
            if (isBranchDirectiveText(QStringView(line.constData() + p, line.size() - p)))
                return true;
        }
        skipRestOfLogicalLine(mLogicalLine);
    }
    return false;
}

void UnifiedSourceCursor::skipRestOfLogicalLine(int logicalLine)
{
    if (mHasPeeked) {
        if (mLastTokenLogicalLine != logicalLine)
            return;
        mHasPeeked = false;
    }
    while (!mEof && !mStopped && mLogicalLine == logicalLine) {
        if (!skipInterTokenTrivia())
            return;
        if (mLogicalLine != logicalLine || mEof || mStopped)
            return;
        if (!nextTokenImpl())
            return;
    }
}

SourcePosition UnifiedSourceCursor::physicalPosition() const
{
    return SourcePosition{mLine, mCol};
}

bool UnifiedSourceCursor::stopped() const
{
    return mStopped;
}

bool UnifiedSourceCursor::nextTokenImpl()
{
    if (mStopped || mEof)
        return false;
    if (mLines->isEmpty() || mLine < 0 || mLine >= mLines->size()) {
        mEof = true;
        return false;
    }
    if (!skipInterTokenTrivia())
        return false;
    if (mLine >= mLines->size() || mCol >= (*mLines)[mLine].size()) {
        mEof = true;
        return false;
    }

    TokenStart ts;
    ts.position = SourcePosition{mLine, mCol};
    ts.logicalLine = mLogicalLine;
    ts.leadingSpace = takePendingWhitespace();

    int rawPrefixLen = 0;
    if (isValidRawPrefixAt(mLine, mCol, rawPrefixLen))
        return scanRawString(rawPrefixLen, ts);

    bool isChar = false;
    const int quoteOffset = literalQuoteOffsetAt(mLine, mCol, isChar);
    if (quoteOffset >= 0)
        return scanStringOrCharLiteral(quoteOffset, ts);

    const QString &line = (*mLines)[mLine];
    if (mMergeDirectiveHeadTokens && line.at(mCol) == QLatin1Char('#') && ts.logicalLine != mLastTokenLogicalLine)
        return scanDirectiveHead(ts);
    if (cppIdStartCodePointLen(line.constData() + mCol) > 0)
        return scanIdentifier(ts);

    if (line.at(mCol).isDigit() || line.at(mCol) == QLatin1Char('.')) {
        LogicalChar numHead[2];
        const int nh = readLogicalChars(mLine, mCol, numHead, 2);
        if (nh >= 1 && (numHead[0].ch.isDigit()
                        || (numHead[0].ch == QLatin1Char('.') && nh >= 2
                            && numHead[1].ch.isDigit()))) {
            return scanNumber(ts);
        }
    }
    return scanOperator(ts);
}

bool UnifiedSourceCursor::skipInterTokenTrivia()
{
    if (checkStopped())
        return false;
    while (true) {
        skipSplices();
        if (mLine >= mLines->size()) {
            mEof = true;
            return false;
        }

        const QString &line = (*mLines)[mLine];
        if (mCol >= line.size()) {
            if (mLine + 1 < mLines->size()) {
                if (checkStopped())
                    return false;
                crossUnsplicedNewline();
                continue;
            }
            discardPendingWhitespace();
            mEof = true;
            return false;
        }

        const QChar ch = line.at(mCol);
        if (ch == QLatin1Char(' ') || ch == QLatin1Char('\t')) {
            int p = mCol + 1;
            while (p < line.size() && (line.at(p) == QLatin1Char(' ')
                                       || line.at(p) == QLatin1Char('\t'))) {
                ++p;
            }
            appendPendingSpaceChars(mLine, mCol, p - mCol);
            mCol = p;
            continue;
        }

        if (ch == QLatin1Char('/')) {
            LogicalChar head[2];
            if (readLogicalChars(mLine, mCol, head, 2) == 2
                    && head[0].ch == QLatin1Char('/')) {
                if (head[1].ch == QLatin1Char('/')) {
                    advancePhysicalToCharEnd(head[1]);
                    while (true) {
                        if ((mCol & 255) == 0 && checkStopped())
                            return false;
                        skipSplices();
                        if (mLine >= mLines->size()
                                || mCol >= (*mLines)[mLine].size()) {
                            break;
                        }
                        ++mCol;
                    }
                    continue;
                }
                if (head[1].ch == QLatin1Char('*')) {
                    advancePhysicalToCharEnd(head[1]);
                    if (!scanBlockComment())
                        return false;
                    continue;
                }
            }
        }
        return true;
    }
}


int UnifiedSourceCursor::readLogicalChars(int line, int col,
                                                LogicalChar *out, int maxOut) const
{
    int count = 0;
    while (count < maxOut) {
        while (isSpliceBackslashAt(line, col)) {
            ++line;
            col = 0;
        }
        if (line < 0 || line >= mLines->size())
            return count;
        const QString &s = (*mLines)[line];
        if (col < 0 || col >= s.size())
            return count;
        out[count].ch = s.at(col);
        out[count].line = line;
        out[count].col = col;
        ++count;
        ++col;
    }
    return count;
}

void UnifiedSourceCursor::advancePhysicalToCharEnd(const LogicalChar &lastChar)
{
    while (mLine < lastChar.line) {
        ++mLine;
    }
    mCol = lastChar.col + 1;
}

void UnifiedSourceCursor::advanceOverLogicalChars(SegmentAccumulator &acc,
                                              const LogicalChar *units, int count)
{
    if (count <= 0)
        return;
    for (int i = 1; i < count; ++i) {
        if (units[i].line != units[i - 1].line) {
            acc.cutSegment(units[i - 1].col + 1, units[i].line,
                           QString(), units[i].col);
        }
    }
    advancePhysicalToCharEnd(units[count - 1]);
}

void UnifiedSourceCursor::cutTokenTextAcrossSplices(SegmentAccumulator &acc)
{
    const int endChOnOldLine = mCol;
    skipSplices();
    acc.cutSegment(endChOnOldLine, mLine, QString(), mCol);
}

bool UnifiedSourceCursor::isSpliceBackslashAt(int line, int col) const
{
    if (line < 0 || line + 1 >= mLines->size() || col < 0)
        return false;
    const QString &s = (*mLines)[line];
    if (col >= s.size() || s.at(col) != QLatin1Char('\\'))
        return false;
    for (int i = col + 1; i < s.size(); ++i) {
        const QChar c = s.at(i);
        if (c != QLatin1Char(' ') && c != QLatin1Char('\t'))
            return false;
    }
    return true;
}

bool UnifiedSourceCursor::skipSplices()
{
    bool skipped = false;
    while (isSpliceBackslashAt(mLine, mCol)) {
        ++mLine;
        mCol = 0;
        materializePendingText();
        skipped = true;
    }
    return skipped;
}

void UnifiedSourceCursor::crossUnsplicedNewline()
{
    const int fromLine = mLine;
    discardPendingWhitespace();
    ++mLine;
    mCol = 0;
    mLogicalLine = mLine;
}

void UnifiedSourceCursor::appendPendingSpaceChars(int line, int startCh, int length)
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

void UnifiedSourceCursor::materializePendingText()
{
    if (mPendingSpaceCanView && mPendingSpaceViewLength > 0) {
        mPendingSpaceText.append((*mLines)[mPendingSpaceViewLine].constData() + mPendingSpaceViewStart,
                            mPendingSpaceViewLength);
    }
    mPendingSpaceCanView = false;
}

QStringView UnifiedSourceCursor::takePendingWhitespace()
{
    QStringView result;
    if (mPendingSpaceCanView) {
        if (mPendingSpaceViewLength > 0)
            result = QStringView((*mLines)[mPendingSpaceViewLine].constData()
                                 + mPendingSpaceViewStart, mPendingSpaceViewLength);
    } else if (!mPendingSpaceText.isEmpty()) {
        result = mSources->storeSyntheticText(mPendingSpaceText);
    }
    mPendingSpaceText.clear();
    mPendingSpaceCanView = true;
    mPendingSpaceViewLength = 0;
    return result;
}

void UnifiedSourceCursor::discardPendingWhitespace()
{
    mPendingSpaceText.clear();
    mPendingSpaceCanView = true;
    mPendingSpaceViewLength = 0;
}

bool UnifiedSourceCursor::checkStopped()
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

bool UnifiedSourceCursor::scanBlockComment()
{
    bool spaceCommitted = false;
    while (true) {
        if ((mCol & 255) == 0 && checkStopped())
            return false;
        skipSplices();
        const QString &line = (*mLines)[mLine];
        if (mCol >= line.size()) {
            if (mLine + 1 < mLines->size()) {
                if (!spaceCommitted) {
                    materializePendingText();
                    mPendingSpaceText.append(QLatin1Char(' '));
                    spaceCommitted = true;
                }
                // A block comment is replaced by one space (Phase 3): newlines inside
                // the comment do not split a directive's logical line. Keep mLogicalLine.
                discardPendingWhitespace();
                ++mLine;
                mCol = 0;
                continue;
            }
            if (!spaceCommitted) {
                materializePendingText();
                mPendingSpaceText.append(QLatin1Char(' '));
            }
            discardPendingWhitespace();
            mEof = true;
            return false;
        }
        if (line.at(mCol) == QLatin1Char('*')) {
            LogicalChar closeUnits[2];
            if (readLogicalChars(mLine, mCol, closeUnits, 2) == 2
                    && closeUnits[0].ch == QLatin1Char('*')
                    && closeUnits[1].ch == QLatin1Char('/')) {
                advancePhysicalToCharEnd(closeUnits[1]);
                if (!spaceCommitted) {
                    materializePendingText();
                    mPendingSpaceText.append(QLatin1Char(' '));
                }
                return true;
            }
        }
        ++mCol;
    }
}

bool UnifiedSourceCursor::isValidRawPrefixAt(int line, int col, int &prefixLen) const
{
    if (line < 0 || line >= mLines->size())
        return false;
    const QString &s = (*mLines)[line];
    if (col < 0 || col >= s.size())
        return false;
    const QChar c0 = s.at(col);
    if (c0 != QLatin1Char('u') && c0 != QLatin1Char('L')
            && c0 != QLatin1Char('U') && c0 != QLatin1Char('R'))
        return false;
    if (col + 1 < s.size()) {
        const QChar c1 = s.at(col + 1);
        if (c1 != QLatin1Char('\\')) {
            const bool okSecond = (c0 == QLatin1Char('R') && c1 == QLatin1Char('"'))
                    || ((c0 == QLatin1Char('L') || c0 == QLatin1Char('U')) && c1 == QLatin1Char('R'))
                    || (c0 == QLatin1Char('u') && (c1 == QLatin1Char('8') || c1 == QLatin1Char('R')));
            if (!okSecond)
                return false;
        }
    }
    LogicalChar head[4];
    const int n = readLogicalChars(line, col, head, 4);
    int len = -1;
    if (n >= 4 && head[0].ch == QLatin1Char('u')
            && head[1].ch == QLatin1Char('8')
            && head[2].ch == QLatin1Char('R')
            && head[3].ch == QLatin1Char('"')) {
        len = 3;
    } else if (n >= 3
               && (head[0].ch == QLatin1Char('L') || head[0].ch == QLatin1Char('u')
                   || head[0].ch == QLatin1Char('U'))
               && head[1].ch == QLatin1Char('R')
               && head[2].ch == QLatin1Char('"')) {
        len = 2;
    } else if (n >= 2 && head[0].ch == QLatin1Char('R')
               && head[1].ch == QLatin1Char('"')) {
        len = 1;
    } else {
        return false;
    }

    LogicalChar delimUnits[18];
    const int dn = readLogicalChars(head[len].line, head[len].col + 1,
                                          delimUnits, 18);
    int idx = 0;
    while (idx < dn && delimUnits[idx].ch != QLatin1Char('(')) {
        if (idx >= 16 || !isValidRawDelimiterChar(delimUnits[idx].ch))
            return false;
        ++idx;
    }
    if (idx >= dn || delimUnits[idx].ch != QLatin1Char('('))
        return false;
    prefixLen = len;
    return true;
}

bool UnifiedSourceCursor::scanRawString(int prefixLen, const TokenStart &ts)
{
    LogicalChar openUnits[24];
    const int openCap = readLogicalChars(mLine, mCol, openUnits, 24);
    int openParenIdx = -1;
    for (int i = prefixLen + 1; i < openCap; ++i) {
        if (openUnits[i].ch == QLatin1Char('(')) {
            openParenIdx = i;
            break;
        }
    }
    Q_ASSERT(openParenIdx >= prefixLen + 1);

    QString delimiter;
    for (int i = prefixLen + 1; i < openParenIdx; ++i)
        delimiter.append(openUnits[i].ch);
    const QString terminator = QLatin1String(")") + delimiter + QLatin1String("\"");
    Q_ASSERT(terminator.size() <= 18);

    SegmentAccumulator acc(*mSources, mLines, mLine, ts.position.ch);
    advanceOverLogicalChars(acc, openUnits, openParenIdx + 1);

    const QString newlineSep = QStringLiteral("\n");
    while (true) {
        if ((mCol & 1023) == 0 && checkStopped())
            return false;
        if (isSpliceBackslashAt(mLine, mCol)) {
            cutTokenTextAcrossSplices(acc);
            continue;
        }
        const QString &line = (*mLines)[mLine];
        if (mCol >= line.size()) {
            if (mLine + 1 >= mLines->size()) {
                mEof = true;
                const QStringView spelling = acc.finish(mCol);
                return finishToken(CppTokenizer::TokenKind::StringLiteral, spelling, ts);
            }
            acc.cutSegment(line.size(), mLine + 1, newlineSep);
            ++mLine;
            mCol = 0;
            mLogicalLine = mLine;
            continue;
        }
        if (line.at(mCol) == QLatin1Char(')')) {
            LogicalChar closeUnits[18];
            const int got = readLogicalChars(mLine, mCol, closeUnits,
                                                   terminator.size());
            if (got == terminator.size()) {
                bool match = true;
                for (int i = 0; i < got; ++i) {
                    if (closeUnits[i].ch != terminator.at(i)) {
                        match = false;
                        break;
                    }
                }
                if (match) {
                    advanceOverLogicalChars(acc, closeUnits, got);
                    if (!readUdlSuffix(acc))
                        return false;
                    const QStringView spelling = acc.finish(mCol);
                    return finishToken(CppTokenizer::TokenKind::StringLiteral, spelling, ts);
                }
            }
        }
        ++mCol;
    }
}

bool UnifiedSourceCursor::scanStringOrCharLiteral(int quoteOffset, const TokenStart &ts)
{
    LogicalChar openUnits[3];
    const int openCount = quoteOffset + 1;
    const int got = readLogicalChars(mLine, mCol, openUnits, openCount);
    Q_ASSERT(got == openCount);
    const QChar quote = openUnits[quoteOffset].ch;
    const CppTokenizer::TokenKind kind = quote == QLatin1Char('\'')
            ? CppTokenizer::TokenKind::CharacterLiteral
            : CppTokenizer::TokenKind::StringLiteral;

    SegmentAccumulator acc(*mSources, mLines, mLine, ts.position.ch);
    advanceOverLogicalChars(acc, openUnits, openCount);

    bool escapedNext = false;
    while (true) {
        if ((mCol & 1023) == 0 && checkStopped())
            return false;
        if (isSpliceBackslashAt(mLine, mCol)) {
            cutTokenTextAcrossSplices(acc);
            continue;
        }
        const QString &line = (*mLines)[mLine];
        if (mCol >= line.size())
            break;
        const QChar c = line.at(mCol);
        ++mCol;
        if (escapedNext) {
            escapedNext = false;
            continue;
        }
        if (c == quote)
            break;
        if (c == QLatin1Char('\\'))
            escapedNext = true;
    }
    if (!readUdlSuffix(acc))
        return false;
    const QStringView spelling = acc.finish(mCol);
    return finishToken(kind, spelling, ts);
}

int UnifiedSourceCursor::literalQuoteOffsetAt(int line, int col, bool &isChar) const
{
    if (line < 0 || line >= mLines->size())
        return -1;
    const QString &s = (*mLines)[line];
    if (col < 0 || col >= s.size())
        return -1;
    const QChar c0 = s.at(col);
    if (c0 != QLatin1Char('u') && c0 != QLatin1Char('L')
            && c0 != QLatin1Char('U') && c0 != QLatin1Char('"')
            && c0 != QLatin1Char('\''))
        return -1;
    if (c0 == QLatin1Char('u') && col + 1 < s.size()) {
        const QChar c1 = s.at(col + 1);
        if (c1 != QLatin1Char('\\') && c1 != QLatin1Char('8')
                && c1 != QLatin1Char('"') && c1 != QLatin1Char('\''))
            return -1;
    }
    LogicalChar u[3];
    const int n = readLogicalChars(line, col, u, 3);
    isChar = false;
    auto isQuote = [](QChar c) {
        return c == QLatin1Char('"') || c == QLatin1Char('\'');
    };
    if (n >= 3 && u[0].ch == QLatin1Char('u') && u[1].ch == QLatin1Char('8')
            && isQuote(u[2].ch)) {
        isChar = u[2].ch == QLatin1Char('\'');
        return 2;
    }
    if (n >= 2 && (u[0].ch == QLatin1Char('L') || u[0].ch == QLatin1Char('u')
                   || u[0].ch == QLatin1Char('U')) && isQuote(u[1].ch)) {
        isChar = u[1].ch == QLatin1Char('\'');
        return 1;
    }
    if (n >= 1 && isQuote(u[0].ch)) {
        isChar = u[0].ch == QLatin1Char('\'');
        return 0;
    }
    return -1;
}

bool UnifiedSourceCursor::readUdlSuffix(SegmentAccumulator &acc)
{
    while (true) {
        if (checkStopped())
            return false;
        if (isSpliceBackslashAt(mLine, mCol)) {
            LogicalChar nextUnit[1];
            if (readLogicalChars(mLine, mCol, nextUnit, 1) != 1)
                return true;
            const QString &nextLine = (*mLines)[nextUnit[0].line];
            if (cppIdPartCodePointLen(nextLine.constData() + nextUnit[0].col) <= 0)
                return true;
            cutTokenTextAcrossSplices(acc);
            continue;
        }
        if (mLine >= mLines->size())
            return true;
        const QString &line = (*mLines)[mLine];
        if (mCol >= line.size())
            return true;
        const int len = cppIdPartCodePointLen(line.constData() + mCol);
        if (len <= 0 || mCol + len > line.size())
            return true;
        mCol += len;
    }
}

bool UnifiedSourceCursor::scanIdentifier(const TokenStart &ts)
{
    SegmentAccumulator acc(*mSources, mLines, mLine, ts.position.ch);
    while (true) {
        if (isSpliceBackslashAt(mLine, mCol)) {
            if (checkStopped())
                return false;
            cutTokenTextAcrossSplices(acc);
            continue;
        }
        const QString &line = (*mLines)[mLine];
        if (mCol >= line.size())
            break;
        const int len = cppIdPartCodePointLen(line.constData() + mCol);
        if (len <= 0 || mCol + len > line.size())
            break;
        mCol += len;
    }
    const QStringView spelling = acc.finish(mCol);
    return finishToken(CppTokenizer::TokenKind::Identifier, spelling, ts);
}

bool UnifiedSourceCursor::scanNumber(const TokenStart &ts)
{
    LogicalChar head[2];
    const int hn = readLogicalChars(mLine, mCol, head, 2);
    Q_ASSERT(hn >= 1);
    const bool hex = head[0].ch == QLatin1Char('0') && hn >= 2
            && (head[1].ch == QLatin1Char('x') || head[1].ch == QLatin1Char('X'));
    bool floating = head[0].ch == QLatin1Char('.');
    QChar previous;

    SegmentAccumulator acc(*mSources, mLines, mLine, ts.position.ch);
    while (true) {
        if (isSpliceBackslashAt(mLine, mCol)) {
            if (checkStopped())
                return false;
            cutTokenTextAcrossSplices(acc);
            continue;
        }
        const QString &line = (*mLines)[mLine];
        if (mCol >= line.size())
            break;
        const QChar ch = line.at(mCol);
        const int idLen = cppIdPartCodePointLen(line.constData() + mCol);
        if (idLen > 0 || ch == QLatin1Char('\'')) {
            if ((!hex && (ch == QLatin1Char('e') || ch == QLatin1Char('E')
                          || ch == QLatin1Char('f') || ch == QLatin1Char('F')))
                    || (hex && (ch == QLatin1Char('p') || ch == QLatin1Char('P')))) {
                floating = true;
            }
            previous = ch;
            mCol += idLen > 0 ? idLen : 1;
            if (mCol > line.size())
                mCol = line.size();
        } else if (ch == QLatin1Char('.')) {
            floating = true;
            previous = ch;
            ++mCol;
        } else if ((ch == QLatin1Char('+') || ch == QLatin1Char('-'))
                   && (previous == QLatin1Char('e') || previous == QLatin1Char('E')
                       || (hex && (previous == QLatin1Char('p') || previous == QLatin1Char('P'))))) {
            previous = ch;
            ++mCol;
        } else {
            break;
        }
    }
    const CppTokenizer::TokenKind kind = floating
            ? CppTokenizer::TokenKind::FloatingLiteral
            : CppTokenizer::TokenKind::IntegerLiteral;
    const QStringView spelling = acc.finish(mCol);
    return finishToken(kind, spelling, ts);
}

bool UnifiedSourceCursor::scanDirectiveHead(const TokenStart &ts)
{
    using Kind = CppTokenizer::TokenKind;
    const int startLine = mLine;
    const int startCh = mCol;
    const QString &startLineText = (*mLines)[startLine];
    mCol = startCh + 1;

    while (true) {
        skipSplices();
        if (mLine >= mLines->size())
            break;
        const QString &l = (*mLines)[mLine];
        if (mCol < l.size() && (l.at(mCol) == QLatin1Char(' ') || l.at(mCol) == QLatin1Char('\t'))) {
            ++mCol;
            continue;
        }
        break;
    }

    const int kwLine = mLine, kwCh = mCol;
    QChar chars[128];
    int n = 0;
    if (mLine < mLines->size() && mCol < (*mLines)[mLine].size()
            && cppIdStartCodePointLen((*mLines)[mLine].constData() + mCol) > 0) {
        while (mLine < mLines->size() && n < 128) {
            skipSplices();
            if (mLine >= mLines->size())
                break;
            const QString &l = (*mLines)[mLine];
            if (mCol >= l.size())
                break;
            const int partLen = cppIdPartCodePointLen(l.constData() + mCol);
            if (partLen <= 0) {
                if (isSpliceBackslashAt(mLine, mCol)) {
                    skipSplices();
                    continue;
                }
                break;
            }
            for (int j = 0; j < partLen && n < 128; ++j)
                chars[n++] = l.at(mCol + j);
            mCol += partLen;
        }
    }

    if (n > 0) {
        if (kwLine == startLine && kwCh == startCh + 1 && mLine == startLine)
            return finishToken(Kind::Preprocessor,
                               QStringView(startLineText.constData() + startCh, mCol - startCh), ts);
        QChar *buf = mSources->allocate(n + 1);
        buf[0] = QLatin1Char('#');
        std::memcpy(buf + 1, chars, static_cast<size_t>(n) * sizeof(QChar));
        return finishToken(Kind::Preprocessor, QStringView(buf, n + 1), ts);
    }

    mLine = startLine;
    mCol = startCh;
    mLogicalLine = ts.logicalLine;
    if (startCh + 1 < startLineText.size() && startLineText.at(startCh + 1) == QLatin1Char('#'))
        return scanOperator(ts);
    mCol = startCh + 1;
    return finishToken(Kind::Preprocessor, QStringView(startLineText.constData() + startCh, 1), ts);
}

bool UnifiedSourceCursor::scanOperator(const TokenStart &ts)
{
    LogicalChar u[3];
    const int n = readLogicalChars(mLine, mCol, u, 3);
    const QChar first = u[0].ch;
    const QChar second = n > 1 ? u[1].ch : QChar();
    const QChar third = n > 2 ? u[2].ch : QChar();
    int unitCount = 1;

    switch (first.unicode()) {
    case '<':
        if (second == QLatin1Char('<') || second == QLatin1Char('=')) {
            unitCount = ((second == QLatin1Char('<') && third == QLatin1Char('='))
                         || (second == QLatin1Char('=') && third == QLatin1Char('>'))) ? 3 : 2;
        }
        break;
    case '>':
        if (second == QLatin1Char('>') || second == QLatin1Char('='))
            unitCount = (second == QLatin1Char('>') && third == QLatin1Char('=')) ? 3 : 2;
        break;
    case '.':
        if (second == QLatin1Char('.') && third == QLatin1Char('.'))
            unitCount = 3;
        else if (second == QLatin1Char('*'))
            unitCount = 2;
        break;
    case '-':
        if (second == QLatin1Char('>'))
            unitCount = third == QLatin1Char('*') ? 3 : 2;
        else if (second == QLatin1Char('-') || second == QLatin1Char('='))
            unitCount = 2;
        break;
    case ':':
    case '#':
        if (second == first)
            unitCount = 2;
        break;
    case '+':
    case '&':
    case '|':
        if (second == first || second == QLatin1Char('='))
            unitCount = 2;
        break;
    case '*':
    case '/':
    case '%':
    case '=':
    case '!':
    case '^':
        if (second == QLatin1Char('='))
            unitCount = 2;
        break;
    default:
        break;
    }

    const LogicalChar &last = u[unitCount - 1];
    QStringView spelling;
    if (u[0].line == last.line) {
        spelling = QStringView((*mLines)[u[0].line].constData() + u[0].col,
                               last.col - u[0].col + 1);
    } else {
        QString text;
        for (int i = 0; i < unitCount; ++i)
            text.append(u[i].ch);
        spelling = mSources->storeSyntheticText(std::move(text));
    }
    advancePhysicalToCharEnd(last);
    return finishToken(CppTokenizer::TokenKind::Operator, spelling, ts);
}

bool UnifiedSourceCursor::finishToken(CppTokenizer::TokenKind kind,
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
    mCurrentToken.identifierHash = kind == CppTokenizer::TokenKind::Identifier ? hashIdentifierText(spelling) : 0;
    mLastTokenLogicalLine = ts.logicalLine;
    return true;
}
