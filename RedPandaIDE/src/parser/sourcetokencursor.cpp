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
#include "sourcetokencursor.h"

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

SourceTokenCursor::SourceTokenCursor(TokenTextArena &textArena, const QStringList &lines,
                                         const QString &fileName, SourcePosition start,
                                         StopRequestedHandler stopRequested, bool mergeDirectiveHeadTokens)
    : mTextArena(&textArena),
      mLines(&lines),
      mFileName(fileName),
      mStopRequested(std::move(stopRequested)),
      mMergeDirectiveHeadTokens(mergeDirectiveHeadTokens),
      mLine(start.line),
      mCol(start.column),
      mLogicalLine(start.line)
{
    Q_ASSERT(start.line >= 0 && start.column >= 0);
    if (!mLines->isEmpty() && start.line < mLines->size())
        Q_ASSERT(start.column <= (*mLines)[start.line].size());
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

bool SourceTokenCursor::skipToBranchDirective()
{
    // Skips non-active lines to logical line ends without emitting tokens into a stream;
    // stops only at BOL conditional directives (#if/#ifdef/#ifndef/#elif/#else/#endif...).
    if (mHasPeeked) {
        if (mCurrentToken.kind == CppTokenizer::TokenKind::DirectiveHead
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

void SourceTokenCursor::skipRestOfLogicalLine(int logicalLine)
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

bool SourceTokenCursor::nextTokenImpl()
{
    if (mStopped || mEof)
        return false;
    if (mLines->isEmpty() || mLine < 0 || mLine >= mLines->size()) {
        mEof = true;
        return false;
    }
    if (!skipInterTokenTrivia())
        return false;

    TokenStart ts;
    ts.position = SourcePosition{mLine, mCol};
    ts.logicalLine = mLogicalLine;
    ts.leadingSpace = takePendingWhitespace();

    int rawPrefixLen = 0;
    if (isValidRawPrefixAt(rawPrefixLen))
        return scanRawString(rawPrefixLen, ts);

    const int quoteOffset = literalQuoteOffset();
    if (quoteOffset >= 0)
        return scanStringOrCharLiteral(quoteOffset, ts);

    const QString &line = (*mLines)[mLine];
    if (mMergeDirectiveHeadTokens && line.at(mCol) == QLatin1Char('#') && ts.logicalLine != mLastTokenLogicalLine)
        return scanDirectiveHead(ts);
    if (cppIdStartCodePointLen(line.constData() + mCol) > 0)
        return scanIdentifier(ts);

    if (line.at(mCol).isDigit()) {
        return scanNumber(ts);
    }
    if (line.at(mCol) == QLatin1Char('.')) {
        const SourcePosition savedPos = savePosition();
        advanceChar();
        const bool dotNumber = peekChar().isDigit();
        restorePosition(savedPos);
        if (dotNumber)
            return scanNumber(ts);
    }
    return scanOperator(ts);
}

bool SourceTokenCursor::skipInterTokenTrivia()
{
    if (checkStopped())
        return false;
    skipSplices();
    while (true) {
        const QString &line = (*mLines)[mLine];
        if (mCol >= line.size()) {
            if (mLine + 1 < mLines->size()) {
                if (checkStopped())
                    return false;
                discardPendingWhitespace();
                advanceLine();
                mLogicalLine = mLine;
                continue;
            }
            discardPendingWhitespace();
            mEof = true;
            return false;
        }

        const QChar ch = peekChar();
        if (ch == QLatin1Char(' ') || ch == QLatin1Char('\t')) {
            const int wsStart = mCol;
            const int lineSize = line.size();
            const QChar *d = line.constData();
            int p = mCol;
            while (p < lineSize && (d[p] == QLatin1Char(' ') || d[p] == QLatin1Char('\t')))
                ++p;
            appendPendingSpaceChars(mLine, wsStart, p - wsStart);
            mCol = p;
            skipSplices();
            continue;
        }

        if (ch == QLatin1Char('/')) {
            const SourcePosition savedPos = savePosition();
            advanceChar();
            const QChar nextCh = peekChar();
            if (nextCh == QLatin1Char('/') || nextCh == QLatin1Char('*')) {
                advanceChar();
                if (nextCh == QLatin1Char('/')) {
                    while (mCol < (*mLines)[mLine].size()) {
                        if ((mCol & 255) == 0 && checkStopped())
                            return false;
                        advanceChar();
                    }
                    continue;
                }
                if (!scanBlockComment())
                    return false;
                continue;
            }
            restorePosition(savedPos);
        }
        return true;
    }
}


bool SourceTokenCursor::scanBlockComment()
{
    bool spaceCommitted = false;
    while (true) {
        if ((mCol & 255) == 0 && checkStopped())
            return false;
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
                advanceLine();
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
            advanceChar();
            if (peekChar() == QLatin1Char('/')) {
                advanceChar();
                if (!spaceCommitted) {
                    materializePendingText();
                    mPendingSpaceText.append(QLatin1Char(' '));
                }
                return true;
            }
            continue;
        }
        advanceChar();
    }
}

bool SourceTokenCursor::isValidRawPrefixAt(int &prefixLen)
{
    const int line = mLine, col = mCol;
    const QString &s = (*mLines)[line];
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

    const SourcePosition savedPos = savePosition();
    const bool ok = [&]() -> bool {
        int len = -1;
        if (peekChar() == QLatin1Char('R')) {
            advanceChar();
            if (peekChar() == QLatin1Char('"'))
                len = 1;
        } else if (peekChar() == QLatin1Char('L') || peekChar() == QLatin1Char('U')) {
            advanceChar();
            if (peekChar() == QLatin1Char('R')) {
                advanceChar();
                if (peekChar() == QLatin1Char('"'))
                    len = 2;
            }
        } else if (peekChar() == QLatin1Char('u')) {
            advanceChar();
            if (peekChar() == QLatin1Char('R')) {
                advanceChar();
                if (peekChar() == QLatin1Char('"'))
                    len = 2;
            } else if (peekChar() == QLatin1Char('8')) {
                advanceChar();
                if (peekChar() == QLatin1Char('R')) {
                    advanceChar();
                    if (peekChar() == QLatin1Char('"'))
                        len = 3;
                }
            }
        }
        if (len < 0)
            return false;
        // Cursor is currently on the opening quote; move to first char after it.
        advanceChar();
        int idx = 0;
        while (true) {
            const QChar ch = peekChar();
            if (ch.isNull())
                return false;
            if (ch == QLatin1Char('('))
                break;
            if (idx >= 16 || !isValidRawDelimiterChar(ch))
                return false;
            ++idx;
            advanceChar();
        }
        prefixLen = len;
        return true;
    }();
    restorePosition(savedPos);
    return ok;
}

bool SourceTokenCursor::scanRawString(int prefixLen, const TokenStart &ts)
{
    SegmentAccumulator acc(*mTextArena, mLines, mLine, ts.position.column);

    // Consume raw prefix through the opening quote, then the delimiter and '('.
    for (int i = 0; i <= prefixLen; ++i)
        advanceTokenChar(acc);

    QString delimiter;
    while (!peekChar().isNull() && peekChar() != QLatin1Char('(')) {
        delimiter.append(peekChar());
        advanceTokenChar(acc);
    }
    Q_ASSERT(peekChar() == QLatin1Char('('));
    advanceTokenChar(acc);

    const QString terminator = QLatin1String(")") + delimiter + QLatin1String("\"");
    Q_ASSERT(terminator.size() <= 18);

    const QString newlineSep = QStringLiteral("\n");
    while (true) {
        if ((mCol & 1023) == 0 && checkStopped())
            return false;
        const QString &line = (*mLines)[mLine];
        if (mCol >= line.size()) {
            if (mLine + 1 >= mLines->size()) {
                mEof = true;
                const QStringView spelling = acc.finish(mCol);
                return finishToken(CppTokenizer::TokenKind::StringLiteral, spelling, ts);
            }
            acc.cutSegment(line.size(), mLine + 1, newlineSep);
            const int newlineLogicalLine = mLine + 1;
            const bool spliced = advanceLine();
            mLogicalLine = newlineLogicalLine;
            if (spliced)
                acc.cutSegment(0, mLine, QString(), mCol);
            continue;
        }
        if (line.at(mCol) == QLatin1Char(')')) {
            const SourcePosition savedPos = savePosition();
            bool match = true;
            for (int i = 0; i < terminator.size(); ++i) {
                if (peekChar() != terminator.at(i)) {
                    match = false;
                    break;
                }
                advanceChar();
            }
            if (match) {
                restorePosition(savedPos);
                for (int i = 0; i < terminator.size(); ++i)
                    advanceTokenChar(acc);
                if (!readUdlSuffix(acc))
                    return false;
                const QStringView spelling = acc.finish(mCol);
                return finishToken(CppTokenizer::TokenKind::StringLiteral, spelling, ts);
            }
            restorePosition(savedPos);
        }
        advanceTokenChar(acc);
    }
}

bool SourceTokenCursor::scanStringOrCharLiteral(int quoteOffset, const TokenStart &ts)
{
    const int openCount = quoteOffset + 1;
    SegmentAccumulator acc(*mTextArena, mLines, mLine, ts.position.column);
    QChar quote = QLatin1Char('"');
    for (int i = 0; i < openCount; ++i) {
        if (i == quoteOffset)
            quote = peekChar();
        advanceTokenChar(acc);
    }
    const CppTokenizer::TokenKind kind = quote == QLatin1Char('\'')
            ? CppTokenizer::TokenKind::CharacterLiteral
            : CppTokenizer::TokenKind::StringLiteral;

    bool escapedNext = false;
    while (true) {
        if ((mCol & 1023) == 0 && checkStopped())
            return false;
        const QString &line = (*mLines)[mLine];
        if (mCol >= line.size())
            break;
        const QChar c = line.at(mCol);
        advanceTokenChar(acc);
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

int SourceTokenCursor::literalQuoteOffset()
{
    const QChar c0 = peekChar();
    auto isQuote = [](QChar c) {
        return c == QLatin1Char('"') || c == QLatin1Char('\'');
    };
    if (isQuote(c0))
        return 0;

    if (c0 != QLatin1Char('u') && c0 != QLatin1Char('L') && c0 != QLatin1Char('U'))
        return -1;

    const QString &line = (*mLines)[mLine];
    const int lineSize = line.size();
    if (mCol + 1 < lineSize && line.at(mCol + 1) != QLatin1Char('\\')) {
        const QChar c1 = line.at(mCol + 1);
        if (isQuote(c1))
            return 1;
        if (c0 == QLatin1Char('u') && c1 == QLatin1Char('8') && mCol + 2 < lineSize) {
            const QChar c2 = line.at(mCol + 2);
            if (isQuote(c2))
                return 2;
            if (c2 != QLatin1Char('\\'))
                return -1;
        } else if (!(c0 == QLatin1Char('u') && c1 == QLatin1Char('8'))) {
            return -1;
        }
    }

    const SourcePosition savedPos = savePosition();
    advanceChar();
    const QChar c1 = peekChar();
    int offset = -1;
    if (isQuote(c1)) {
        offset = 1;
    } else if (c0 == QLatin1Char('u') && c1 == QLatin1Char('8')) {
        advanceChar();
        if (isQuote(peekChar()))
            offset = 2;
    }
    restorePosition(savedPos);
    return offset;
}

bool SourceTokenCursor::readUdlSuffix(SegmentAccumulator &acc)
{
    while (true) {
        if (checkStopped())
            return false;
        const QString &line = (*mLines)[mLine];
        if (mCol >= line.size())
            return true;
        const int len = cppIdPartCodePointLen(line.constData() + mCol);
        if (len <= 0)
            return true;
        for (int i = 0; i < len; ++i)
            advanceTokenChar(acc);
    }
}

bool SourceTokenCursor::scanIdentifier(const TokenStart &ts)
{
    SegmentAccumulator acc(*mTextArena, mLines, mLine, ts.position.column);
    while (true) {
        const QString &line = (*mLines)[mLine];
        const int lineSize = line.size();
        if (mCol >= lineSize)
            break;
        const QChar *d = line.constData();
        int p = mCol;
        while (p < lineSize && cppIdPartCodePointLen(d + p) == 1)
            ++p;
        if (p > mCol) {
            mCol = p;
            if (skipSplices())
                acc.cutSegment(p, mLine, QString(), mCol);
            continue;
        }
        const int len = cppIdPartCodePointLen(d + mCol);
        if (len <= 0)
            break;
        for (int i = 0; i < len; ++i)
            advanceTokenChar(acc);
    }
    const QStringView spelling = acc.finish(mCol);
    return finishToken(CppTokenizer::TokenKind::Identifier, spelling, ts);
}

bool SourceTokenCursor::scanNumber(const TokenStart &ts)
{
    SegmentAccumulator acc(*mTextArena, mLines, mLine, ts.position.column);
    const QChar head0 = peekChar();
    advanceTokenChar(acc);
    const QChar head1 = peekChar();
    const bool hex = head0 == QLatin1Char('0')
            && (head1 == QLatin1Char('x') || head1 == QLatin1Char('X'));
    bool floating = head0 == QLatin1Char('.');
    QChar previous;

    while (true) {
        const QString &line = (*mLines)[mLine];
        if (mCol >= line.size())
            break;
        const QChar ch = line.at(mCol);
        const int idLen = cppIdPartCodePointLen(line.constData() + mCol);
        int steps = 0;
        if (idLen > 0 || ch == QLatin1Char('\'')) {
            if ((!hex && (ch == QLatin1Char('e') || ch == QLatin1Char('E')
                          || ch == QLatin1Char('f') || ch == QLatin1Char('F')))
                    || (hex && (ch == QLatin1Char('p') || ch == QLatin1Char('P')))) {
                floating = true;
            }
            previous = ch;
            steps = idLen > 0 ? idLen : 1;
        } else if (ch == QLatin1Char('.')) {
            floating = true;
            previous = ch;
            steps = 1;
        } else if ((ch == QLatin1Char('+') || ch == QLatin1Char('-'))
                   && (previous == QLatin1Char('e') || previous == QLatin1Char('E')
                       || (hex && (previous == QLatin1Char('p') || previous == QLatin1Char('P'))))) {
            previous = ch;
            steps = 1;
        } else {
            break;
        }
        for (int i = 0; i < steps; ++i)
            advanceTokenChar(acc);
    }
    const CppTokenizer::TokenKind kind = floating
            ? CppTokenizer::TokenKind::FloatingLiteral
            : CppTokenizer::TokenKind::IntegerLiteral;
    const QStringView spelling = acc.finish(mCol);
    return finishToken(kind, spelling, ts);
}

bool SourceTokenCursor::scanDirectiveHead(const TokenStart &ts)
{
    using Kind = CppTokenizer::TokenKind;
    const int startLine = mLine;
    const int startCh = mCol;
    const QString &startLineText = (*mLines)[startLine];
    advanceChar();

    while (mLine < mLines->size()) {
        const QString &wsLine = (*mLines)[mLine];
        const int wsSize = wsLine.size();
        const QChar *d = wsLine.constData();
        int p = mCol;
        while (p < wsSize && (d[p] == QLatin1Char(' ') || d[p] == QLatin1Char('\t')))
            ++p;
        if (p == mCol)
            break;
        mCol = p;
        skipSplices();
    }

    const int kwLine = mLine, kwCh = mCol;
    QChar chars[128];
    int n = 0;
    if (mLine < mLines->size() && mCol < (*mLines)[mLine].size()
            && cppIdStartCodePointLen((*mLines)[mLine].constData() + mCol) > 0) {
        while (mLine < mLines->size() && n < 128) {
            const QString &kwLineText = (*mLines)[mLine];
            const int kwSize = kwLineText.size();
            const QChar *d = kwLineText.constData();
            int p = mCol;
            while (p < kwSize && n + (p - mCol) < 128 && cppIdPartCodePointLen(d + p) == 1)
                ++p;
            const int count = p - mCol;
            if (count > 0) {
                std::memcpy(chars + n, d + mCol, static_cast<size_t>(count) * sizeof(QChar));
                n += count;
                mCol = p;
                skipSplices();
                continue;
            }
            if (mCol >= kwSize)
                break;
            const int partLen = cppIdPartCodePointLen(d + mCol);
            if (partLen <= 0)
                break;
            for (int j = 0; j < partLen && n < 128; ++j) {
                chars[n++] = peekChar();
                advanceChar();
            }
        }
    }

    if (n > 0) {
        if (kwLine == startLine && kwCh == startCh + 1 && mLine == startLine)
            return finishToken(Kind::DirectiveHead,
                               QStringView(startLineText.constData() + startCh, mCol - startCh), ts);
        QChar *buf = mTextArena->allocateChars(n + 1);
        buf[0] = QLatin1Char('#');
        std::memcpy(buf + 1, chars, static_cast<size_t>(n) * sizeof(QChar));
        return finishToken(Kind::DirectiveHead, QStringView(buf, n + 1), ts);
    }

    restorePosition(SourcePosition{startLine, startCh});
    if (startCh + 1 < startLineText.size() && startLineText.at(startCh + 1) == QLatin1Char('#'))
        return scanOperator(ts);
    advanceChar();
    return finishToken(Kind::DirectiveHead, QStringView(startLineText.constData() + startCh, 1), ts);
}

bool SourceTokenCursor::scanOperator(const TokenStart &ts)
{
    const int startLine = mLine, startCol = mCol;
    const QChar first = peekChar();
    QChar second, third;
    int unitCount = 1;
    int advanced = 0;

    switch (first.unicode()) {
    case '<':
        advanceChar();
        second = peekChar();
        advanced = 1;
        if (second == QLatin1Char('<') || second == QLatin1Char('=')) {
            advanceChar();
            third = peekChar();
            advanced = 2;
            unitCount = ((second == QLatin1Char('<') && third == QLatin1Char('='))
                         || (second == QLatin1Char('=') && third == QLatin1Char('>'))) ? 3 : 2;
        }
        break;
    case '>':
        advanceChar();
        second = peekChar();
        advanced = 1;
        if (second == QLatin1Char('>') || second == QLatin1Char('=')) {
            advanceChar();
            third = peekChar();
            advanced = 2;
            unitCount = (second == QLatin1Char('>') && third == QLatin1Char('=')) ? 3 : 2;
        }
        break;
    case '.':
        advanceChar();
        second = peekChar();
        advanced = 1;
        if (second == QLatin1Char('*')) {
            unitCount = 2;
        } else if (second == QLatin1Char('.')) {
            const SourcePosition savedPos = savePosition();
            advanceChar();
            third = peekChar();
            restorePosition(savedPos);
            unitCount = third == QLatin1Char('.') ? 3 : 1;
        }
        break;
    case '-':
        advanceChar();
        second = peekChar();
        advanced = 1;
        if (second == QLatin1Char('>')) {
            advanceChar();
            third = peekChar();
            advanced = 2;
            unitCount = third == QLatin1Char('*') ? 3 : 2;
        } else if (second == QLatin1Char('-') || second == QLatin1Char('=')) {
            unitCount = 2;
        }
        break;
    case ':':
    case '#':
        advanceChar();
        second = peekChar();
        advanced = 1;
        if (second == first)
            unitCount = 2;
        break;
    case '+':
    case '&':
    case '|':
        advanceChar();
        second = peekChar();
        advanced = 1;
        if (second == first || second == QLatin1Char('='))
            unitCount = 2;
        break;
    case '*':
    case '/':
    case '%':
    case '=':
    case '!':
    case '^':
        advanceChar();
        second = peekChar();
        advanced = 1;
        if (second == QLatin1Char('='))
            unitCount = 2;
        break;
    default:
        advanceChar();
        advanced = 1;
        break;
    }

    while (advanced < unitCount) {
        advanceChar();
        ++advanced;
    }

    QStringView spelling;
    if (mLine == startLine) {
        spelling = QStringView((*mLines)[startLine].constData() + startCol, mCol - startCol);
    } else {
        QString text;
        text.append(first);
        if (unitCount > 1)
            text.append(second);
        if (unitCount > 2)
            text.append(third);
        spelling = mTextArena->copyText(text);
    }
    return finishToken(CppTokenizer::TokenKind::Operator, spelling, ts);
}
