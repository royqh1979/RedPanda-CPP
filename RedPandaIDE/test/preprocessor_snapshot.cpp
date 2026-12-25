#include "preprocessor_snapshot.h"

#include <QDebug>
#include <QTest>
#include <algorithm>

#include "src/parser/unifiedtokenbuffer.h"

#include <qsynedit/cppidentifier.h>

namespace PreprocessorTest {

bool TokenItem::operator==(const TokenItem &other) const
{
    return kind == other.kind
            && text == other.text
            && fileName == other.fileName
            && line == other.line
            && ch == other.ch
            && logicalLine == other.logicalLine
            && matchIndex == other.matchIndex
            && atBol == other.atBol
            && leadingWhitespace == other.leadingWhitespace
            && boundaryKind == other.boundaryKind
            && boundaryTargetLine == other.boundaryTargetLine;
}

namespace {

QVector<int> computeLineStarts(const QString &buffer)
{
    QVector<int> starts;
    starts.append(0);
    for (int i = 0; i < buffer.size(); ++i) {
        if (buffer.at(i) == QLatin1Char('\n'))
            starts.append(i + 1);
    }
    return starts;
}

void fillGeometry(const QString &buffer, const QVector<int> &lineStarts,
                  int startOffset, TokenItem &item)
{
    auto it = std::upper_bound(lineStarts.constBegin(), lineStarts.constEnd(), startOffset);
    int lineIndex = int(it - lineStarts.constBegin()) - 1;
    if (lineIndex < 0)
        lineIndex = 0;
    const int lineStartOffset = lineStarts.at(lineIndex);

    int wsStart = startOffset;
    while (wsStart > lineStartOffset && buffer.at(wsStart - 1).isSpace())
        --wsStart;

    item.logicalLine = lineIndex;
    item.leadingWhitespace = buffer.mid(wsStart, startOffset - wsStart);
    item.atBol = buffer.mid(lineStartOffset, wsStart - lineStartOffset).trimmed().isEmpty();
}

bool isCodeToken(const TokenItem &token)
{
    return token.kind != CppTokenizer::TokenKind::Preprocessor
            && token.kind != CppTokenizer::TokenKind::FileBoundary
            && token.kind != CppTokenizer::TokenKind::FileEnd
            && token.kind != CppTokenizer::TokenKind::Whitespace;
}

const char *kindName(CppTokenizer::TokenKind kind)
{
    switch (kind) {
    case CppTokenizer::TokenKind::Identifier: return "Identifier";
    case CppTokenizer::TokenKind::IntegerLiteral: return "IntegerLiteral";
    case CppTokenizer::TokenKind::FloatingLiteral: return "FloatingLiteral";
    case CppTokenizer::TokenKind::StringLiteral: return "StringLiteral";
    case CppTokenizer::TokenKind::CharacterLiteral: return "CharacterLiteral";
    case CppTokenizer::TokenKind::Operator: return "Operator";
    case CppTokenizer::TokenKind::Preprocessor: return "Preprocessor";
    case CppTokenizer::TokenKind::FileBoundary: return "FileBoundary";
    case CppTokenizer::TokenKind::FileEnd: return "FileEnd";
    case CppTokenizer::TokenKind::Whitespace: return "Whitespace";
    }
    return "?";
}

QString itemSummary(const TokenItem &t)
{
    return QStringLiteral("kind=%1 text=%2 file=%3 pos=(%4,%5) logicalLine=%6 match=%7 bol=%8 ws=%9 boundary=%10/%11")
            .arg(QLatin1String(kindName(t.kind)))
            .arg(QStringLiteral("'%1'").arg(t.text))
            .arg(QStringLiteral("'%1'").arg(t.fileName))
            .arg(t.line).arg(t.ch).arg(t.logicalLine).arg(t.matchIndex)
            .arg(t.atBol).arg(QStringLiteral("'%1'").arg(t.leadingWhitespace))
            .arg(static_cast<int>(t.boundaryKind)).arg(t.boundaryTargetLine);
}

class ReferenceLexer {
public:
    explicit ReferenceLexer(const QStringList &lines)
        : mLines(lines), mBuffer(lines.join(QLatin1Char('\n'))), mLineStarts(computeLineStarts(mBuffer))
    {}

    TokenSnapshot run()
    {
        while (true) {
            skipWhitespace();
            if (atEnd())
                break;

            const int start = pos();
            const int startFileLine = mFileLine;
            const int startFileCh = mFileCh;
            const QChar ch = mBuffer.at(pos());

            if (ch == QLatin1Char('[') && startsWith("[")) {
                if (startsWith("[[", start)) {
                    skipDoubleBracketAttribute();
                    continue;
                }
            }

            if (ch == QLatin1Char('#')) {
                readPreprocessorToken(startFileLine, startFileCh);
            } else if (isLiteralStart(pos())) {
                readLiteralToken(startFileLine, startFileCh);
            } else if (cppIdStartCodePointLen(mBuffer.constData() + pos()) > 0) {
                QString identifier = readIdentifierText();
                if (identifier == QLatin1String("__extension__"))
                    continue;
                if (identifier == QLatin1String("__attribute__")
                        || identifier == QLatin1String("__attribute")
                        || identifier == QLatin1String("alignas")
                        || identifier == QLatin1String("_Pragma")) {
                    skipWhitespace();
                    if (!atEnd() && mBuffer.at(pos()) == QLatin1Char('(')) {
                        skipParenthesizedAttribute();
                        continue;
                    }
                }
                appendToken(CppTokenizer::TokenKind::Identifier, identifier,
                            start, startFileLine, startFileCh);
            } else if (ch.isDigit()
                       || (ch == QLatin1Char('.') && pos() + 1 < mBuffer.size()
                           && mBuffer.at(pos() + 1).isDigit())) {
                readNumberToken(startFileLine, startFileCh);
            } else {
                readOperatorToken(startFileLine, startFileCh);
            }
        }
        resolveUnmatchedPairs();
        return mResult;
    }

private:
    int pos() const { return mPos; }
    bool atEnd() const { return mPos >= mBuffer.size(); }

    bool startsWith(const char *literal, int at = -1) const
    {
        const int p = at < 0 ? mPos : at;
        int i = 0;
        while (literal[i] != '\0') {
            if (p + i >= mBuffer.size() || mBuffer.at(p + i) != QLatin1Char(literal[i]))
                return false;
            ++i;
        }
        return true;
    }

    void advance()
    {
        if (atEnd())
            return;
        if (mBuffer.at(mPos) == QLatin1Char('\n')) {
            ++mFileLine;
            mFileCh = 0;
        } else {
            ++mFileCh;
        }
        ++mPos;
    }

    void advanceUnits(int count)
    {
        for (int i = 0; i < count; ++i)
            advance();
    }

    void skipWhitespace()
    {
        while (!atEnd() && mBuffer.at(mPos).isSpace())
            advance();
    }

    void skipQuoted(QChar quote)
    {
        advance();
        while (!atEnd() && mBuffer.at(mPos) != quote
               && mBuffer.at(mPos) != QLatin1Char('\n')
               && mBuffer.at(mPos) != QLatin1Char('\r')) {
            if (mBuffer.at(mPos) == QLatin1Char('\\')) {
                advance();
                if (!atEnd())
                    advance();
            } else {
                advance();
            }
        }
        if (!atEnd() && mBuffer.at(mPos) == quote)
            advance();
    }

    void skipDoubleBracketAttribute()
    {
        int level = 0;
        while (!atEnd()) {
            if (startsWith("[[", mPos)) {
                ++level;
                advanceUnits(2);
            } else if (startsWith("]]", mPos)) {
                --level;
                advanceUnits(2);
                if (level == 0)
                    return;
            } else if (mBuffer.at(mPos) == QLatin1Char('"')
                       || mBuffer.at(mPos) == QLatin1Char('\'')) {
                skipQuoted(mBuffer.at(mPos));
            } else {
                advance();
            }
        }
    }

    void skipParenthesizedAttribute()
    {
        int level = 0;
        while (!atEnd()) {
            if (mBuffer.at(mPos) == QLatin1Char('"')
                    || mBuffer.at(mPos) == QLatin1Char('\'')) {
                skipQuoted(mBuffer.at(mPos));
                continue;
            }
            if (mBuffer.at(mPos) == QLatin1Char('('))
                ++level;
            else if (mBuffer.at(mPos) == QLatin1Char(')'))
                --level;
            advance();
            if (level == 0)
                return;
        }
    }

    bool isLiteralStart(int at) const
    {
        const QChar c = mBuffer.at(at);
        if (c == QLatin1Char('"') || c == QLatin1Char('\''))
            return true;
        if (c != QLatin1Char('R') && c != QLatin1Char('L')
                && c != QLatin1Char('u') && c != QLatin1Char('U'))
            return false;
        static const char *prefixes[] = {
            "R\"", "LR\"", "uR\"", "UR\"", "u8R\"",
            "L\"", "u\"", "U\"", "u8\"",
            "L'", "u'", "U'", "u8'"
        };
        for (const char *prefix : prefixes) {
            if (startsWith(prefix, at))
                return true;
        }
        return false;
    }

    void skipRawString()
    {
        while (!atEnd() && mBuffer.at(mPos) != QLatin1Char('"'))
            advance();
        if (!atEnd())
            advance();

        QString delimiter;
        while (!atEnd() && mBuffer.at(mPos) != QLatin1Char('(')
               && mBuffer.at(mPos) != QLatin1Char('\n')
               && mBuffer.at(mPos) != QLatin1Char('\r')) {
            delimiter += mBuffer.at(mPos);
            advance();
        }
        if (!atEnd() && mBuffer.at(mPos) == QLatin1Char('('))
            advance();

        const QString ending = QStringLiteral(")") + delimiter + QStringLiteral("\"");
        while (!atEnd()) {
            if (QStringView(mBuffer).mid(mPos).startsWith(ending)) {
                for (int i = 0; i < ending.size(); ++i)
                    advance();
                return;
            }
            advance();
        }
    }

    QString readIdentifierText()
    {
        const int start = mPos;
        while (true) {
            const int len = cppIdPartCodePointLen(mBuffer.constData() + mPos);
            if (len <= 0)
                break;
            advanceUnits(len);
        }
        return mBuffer.mid(start, mPos - start);
    }

    void readLiteralToken(int startFileLine, int startFileCh)
    {
        const int start = mPos;
        CppTokenizer::TokenKind kind = CppTokenizer::TokenKind::StringLiteral;
        if (startsWith("'", mPos) || startsWith("L'", mPos) || startsWith("u'", mPos)
                || startsWith("U'", mPos) || startsWith("u8'", mPos))
            kind = CppTokenizer::TokenKind::CharacterLiteral;

        const bool raw = startsWith("R\"", mPos) || startsWith("LR\"", mPos)
                || startsWith("uR\"", mPos) || startsWith("UR\"", mPos)
                || startsWith("u8R\"", mPos);
        if (raw) {
            skipRawString();
        } else {
            QChar quote = mBuffer.at(mPos);
            if (quote != QLatin1Char('"') && quote != QLatin1Char('\'')) {
                while (!atEnd() && mBuffer.at(mPos) != QLatin1Char('"')
                       && mBuffer.at(mPos) != QLatin1Char('\''))
                    advance();
                if (atEnd()) {
                    appendToken(kind, mBuffer.mid(start, mPos - start),
                                start, startFileLine, startFileCh);
                    return;
                }
                quote = mBuffer.at(mPos);
            }
            if (!atEnd())
                skipQuoted(quote);
        }

        while (true) {
            const int length = cppIdPartCodePointLen(mBuffer.constData() + mPos);
            if (length <= 0)
                break;
            advanceUnits(length);
        }
        appendToken(kind, mBuffer.mid(start, mPos - start),
                    start, startFileLine, startFileCh);
    }

    void readNumberToken(int startFileLine, int startFileCh)
    {
        const int start = mPos;
        const bool hexadecimal = startsWith("0x", mPos) || startsWith("0X", mPos);
        bool floating = mBuffer.at(mPos) == QLatin1Char('.');
        QChar previous;
        while (!atEnd()) {
            const QChar ch = mBuffer.at(mPos);
            const int idLength = cppIdPartCodePointLen(mBuffer.constData() + mPos);
            if (idLength > 0 || ch == QLatin1Char('\'')) {
                if ((!hexadecimal && (ch == QLatin1Char('e') || ch == QLatin1Char('E')
                                      || ch == QLatin1Char('f') || ch == QLatin1Char('F')))
                        || (hexadecimal && (ch == QLatin1Char('p') || ch == QLatin1Char('P'))))
                    floating = true;
                previous = ch;
                if (idLength > 0)
                    advanceUnits(idLength);
                else
                    advance();
            } else if (ch == QLatin1Char('.')) {
                floating = true;
                previous = ch;
                advance();
            } else if ((ch == QLatin1Char('+') || ch == QLatin1Char('-'))
                       && (previous == QLatin1Char('e') || previous == QLatin1Char('E')
                           || (hexadecimal && (previous == QLatin1Char('p')
                                               || previous == QLatin1Char('P'))))) {
                previous = ch;
                advance();
            } else {
                break;
            }
        }
        appendToken(floating ? CppTokenizer::TokenKind::FloatingLiteral
                             : CppTokenizer::TokenKind::IntegerLiteral,
                    mBuffer.mid(start, mPos - start),
                    start, startFileLine, startFileCh);
    }

    void readOperatorToken(int startFileLine, int startFileCh)
    {
        const int start = mPos;
        int length = 1;
        auto charAt = [this](int offset) -> QChar {
            return offset < mBuffer.size() ? mBuffer.at(offset) : QChar(0);
        };
        const QChar second = charAt(mPos + 1);
        const QChar third = charAt(mPos + 2);
        switch (mBuffer.at(mPos).unicode()) {
        case '<':
            if (second == QLatin1Char('<') || second == QLatin1Char('='))
                length = ((second == QLatin1Char('<') && third == QLatin1Char('='))
                          || (second == QLatin1Char('=') && third == QLatin1Char('>'))) ? 3 : 2;
            break;
        case '>':
            if (second == QLatin1Char('>') || second == QLatin1Char('='))
                length = (second == QLatin1Char('>') && third == QLatin1Char('=')) ? 3 : 2;
            break;
        case '.':
            if (second == QLatin1Char('.') && third == QLatin1Char('.'))
                length = 3;
            else if (second == QLatin1Char('*'))
                length = 2;
            break;
        case '-':
            if (second == QLatin1Char('>')) {
                length = third == QLatin1Char('*') ? 3 : 2;
            } else if (second == QLatin1Char('-') || second == QLatin1Char('=')) {
                length = 2;
            }
            break;
        case ':':
        case '#':
            if (second == mBuffer.at(mPos))
                length = 2;
            break;
        case '+':
        case '&':
        case '|':
            if (second == mBuffer.at(mPos) || second == QLatin1Char('='))
                length = 2;
            break;
        case '*':
        case '/':
        case '%':
        case '=':
        case '!':
        case '^':
            if (second == QLatin1Char('='))
                length = 2;
            break;
        default:
            break;
        }
        const QString text = mBuffer.mid(start, length);
        advanceUnits(length);
        appendToken(CppTokenizer::TokenKind::Operator, text,
                    start, startFileLine, startFileCh);
    }

    void readPreprocessorToken(int startFileLine, int startFileCh)
    {
        const int start = mPos;
        while (!atEnd()) {
            if (mBuffer.at(mPos) == QLatin1Char('\n')
                    || mBuffer.at(mPos) == QLatin1Char('\r')) {
                if (mPos > start && mBuffer.at(mPos - 1) == QLatin1Char('\\')) {
                    advance();
                    continue;
                }
                break;
            }
            advance();
        }
        const QString text = mBuffer.mid(start, mPos - start);
        const CppTokenizer::TokenKind kind = text.startsWith(QLatin1String("#include "))
                ? CppTokenizer::TokenKind::FileBoundary
                : CppTokenizer::TokenKind::Preprocessor;
        appendToken(kind, text, start, startFileLine, startFileCh);
        if (kind == CppTokenizer::TokenKind::FileBoundary) {
            const int delimiter = text.lastIndexOf(QLatin1Char(':'));
            if (delimiter >= 0) {
                const int prefixLen = QStringLiteral("#include ").length();
                mCurrentFile = text.mid(prefixLen, delimiter - prefixLen);
                bool ok = false;
                const int line = text.mid(delimiter + 1).toInt(&ok);
                if (ok) {
                    mFileLine = line;
                    mFileCh = 0;
                }
            }
            mResult.last().fileName = mCurrentFile;
        }
    }

    void appendToken(CppTokenizer::TokenKind kind, const QString &text,
                     int startOffset, int startFileLine, int startFileCh)
    {
        const int index = mResult.size();
        int opening = -1;
        if (kind == CppTokenizer::TokenKind::Operator) {
            if (text == QLatin1String("{")) {
                mUnmatchedBraces.append(index);
            } else if (text == QLatin1String("}") && !mUnmatchedBraces.isEmpty()) {
                opening = mUnmatchedBraces.takeLast();
                mResult[opening].matchIndex = index;
            } else if (text == QLatin1String("[")) {
                mUnmatchedBrackets.append(index);
            } else if (text == QLatin1String("]") && !mUnmatchedBrackets.isEmpty()) {
                opening = mUnmatchedBrackets.takeLast();
                mResult[opening].matchIndex = index;
            } else if (text == QLatin1String("(")) {
                mUnmatchedParens.append(index);
            } else if (text == QLatin1String(")") && !mUnmatchedParens.isEmpty()) {
                opening = mUnmatchedParens.takeLast();
                mResult[opening].matchIndex = index;
            }
        }

        TokenItem item;
        item.kind = kind;
        item.text = text;
        item.fileName = mCurrentFile;
        item.line = startFileLine;
        item.ch = startFileCh;
        item.matchIndex = opening;
        fillGeometry(mBuffer, mLineStarts, startOffset, item);
        fillLegacyBoundaryFields(item);
        mResult.append(item);

        if (kind == CppTokenizer::TokenKind::FileBoundary)
            mBoundaries.append(index);
    }

    void resolveUnmatchedPairs()
    {
        const QVector<QVector<int>*> stacks{&mUnmatchedBraces, &mUnmatchedBrackets,
                                            &mUnmatchedParens};
        for (QVector<int> *stack : stacks) {
            for (int index : *stack) {
                int match = mResult.size();
                for (int boundary : mBoundaries) {
                    if (boundary > index) {
                        match = boundary;
                        break;
                    }
                }
                mResult[index].matchIndex = match;
            }
        }
    }

    const QStringList mLines;
    const QString mBuffer;
    const QVector<int> mLineStarts;
    int mPos = 0;
    int mFileLine = 0;
    int mFileCh = 0;
    QString mCurrentFile;
    TokenSnapshot mResult;
    QVector<int> mUnmatchedBraces;
    QVector<int> mUnmatchedBrackets;
    QVector<int> mUnmatchedParens;
    QVector<int> mBoundaries;
};

} // namespace

void fillLegacyBoundaryFields(TokenItem &item)
{
    item.boundaryKind = BoundaryKind::None;
    item.boundaryTargetLine = -1;
    if (item.kind != CppTokenizer::TokenKind::FileBoundary)
        return;
    const int delimiter = item.text.lastIndexOf(QLatin1Char(':'));
    if (delimiter < 0)
        return;
    bool ok = false;
    const int line = item.text.mid(delimiter + 1).toInt(&ok);
    if (!ok)
        return;
    item.boundaryKind = line < 0 ? BoundaryKind::Enter : BoundaryKind::Return;
    item.boundaryTargetLine = line + 1;
}

PreprocessSnapshot fromLegacyResult(const QStringList &resultLines)
{
    PreprocessSnapshot snapshot;
    snapshot.layout.lines = resultLines;

    CppTokenizer tokenizer;
    tokenizer.tokenize(resultLines);

    const QString buffer = resultLines.join(QLatin1Char('\n'));
    const QVector<int> lineStarts = computeLineStarts(buffer);
    int bufferPos = 0;

    const auto legacyTokens = tokenizer.tokens();
    for (const CppTokenizer::Token &token : legacyTokens) {
        TokenItem item;
        item.kind = token.kind;
        item.text = token.text;
        item.fileName = token.fileName;
        item.line = token.position.line;
        item.ch = token.position.ch;
        item.matchIndex = token.matchIndex;

        const int found = token.text.isEmpty() ? bufferPos
                                              : buffer.indexOf(token.text, bufferPos);
        Q_ASSERT(found >= 0);
        const int startOffset = found >= 0 ? found : bufferPos;
        fillGeometry(buffer, lineStarts, startOffset, item);
        fillLegacyBoundaryFields(item);
        bufferPos = startOffset + token.text.size();
        snapshot.tokens.append(item);
    }
    return snapshot;
}

TokenSnapshot referenceTokenize(const QStringList &resultLines)
{
    return ReferenceLexer(resultLines).run();
}

PreprocessSnapshot fromUnifiedBatch(const UnifiedTokenBatch &batch)
{
    const SourceManager &sources = batch.sources();
    const UnifiedTokenBuffer &buffer = batch.buffer();
    const QVector<UnifiedLayoutLine> &layouts = batch.layoutLines();
    const QVector<UnifiedDirective> &directives = batch.directives();

    PreprocessSnapshot snapshot;
    snapshot.layout.lines.clear();
    for (int i = 0; i < layouts.size(); ++i)
        snapshot.layout.lines.append(QString());

    QHash<int, int> boundaryLayoutRows;
    for (int i = 0; i < layouts.size(); ++i) {
        if (layouts.at(i).kind == UnifiedLayoutKind::Boundary)
            boundaryLayoutRows.insert(layouts.at(i).payloadIndex, i);
    }

    const auto filePathForId = [&sources](SourceFileId id) -> QString {
        if (id < 0 || id >= sources.fileCount())
            return QString();
        return sources.file(id).canonicalPath();
    };

    for (int i = 0; i < buffer.size(); ++i) {
        const UnifiedToken &t = buffer.at(i);
        TokenItem item;
        item.matchIndex = t.matchIndex;
        if (t.kind == CppTokenizer::TokenKind::Whitespace) {
            const UnifiedFileBoundary *b = buffer.boundaryForToken(i);
            item.kind = CppTokenizer::TokenKind::Whitespace;
            item.text = QStringLiteral(" ");
            item.fileName = b ? filePathForId(b->targetFileId) : QString();
            item.boundaryKind = (b && b->kind == UnifiedBoundaryKind::Enter)
                    ? BoundaryKind::Enter : BoundaryKind::Return;
            item.boundaryTargetLine = b ? b->targetLine : -1;
            item.logicalLine = b ? boundaryLayoutRows.value(t.boundaryIndex, -1) : -1;
            item.line = -1;
            item.ch = -1;
            item.atBol = true;
        } else {
            item.kind = t.kind;
            item.text = t.spelling.toString();
            const SourceFileId fid = t.effectiveLocation.fileId != InvalidSourceFileId
                    ? t.effectiveLocation.fileId : t.spellingLocation.fileId;
            item.fileName = filePathForId(fid);
            item.line = t.effectiveLocation.position.line;
            item.ch = t.effectiveLocation.position.ch;
            item.logicalLine = t.logicalLine;
            item.atBol = t.atBol;
            item.leadingWhitespace = t.leadingWhitespace.toString();
        }
        snapshot.tokens.append(item);
    }

    const QVector<bool> occupied = computeUnifiedLayoutOccupancy(buffer, layouts.size());
    int row = -1;
    for (const UnifiedToken &t : buffer.tokens()) {
        if (t.kind == CppTokenizer::TokenKind::Whitespace
                || t.kind == CppTokenizer::TokenKind::Preprocessor)
            continue;
        const int logicalStart = t.logicalLine;
        if (logicalStart < 0 || logicalStart >= layouts.size())
            continue;
        row = row < 0 ? logicalStart : qMax(row, logicalStart);
        const QStringList fragments = t.spelling.toString().split(QLatin1Char('\n'));
        for (int f = 0; f < fragments.size(); ++f) {
            if (f == 0) {
                if (row < 0 || row >= snapshot.layout.lines.size())
                    break;
                snapshot.layout.lines[row] += t.leadingWhitespace.toString();
            } else {
                row = qMax(row + 1, logicalStart + f);
            }
            if (row < 0 || row >= snapshot.layout.lines.size())
                break;
            snapshot.layout.lines[row] += fragments.at(f);
        }
    }

    for (int i = 0; i < layouts.size(); ++i) {
        UnifiedLayoutKind kind = layouts.at(i).kind;
        if (occupied.at(i))
            kind = UnifiedLayoutKind::Code;
        else if (kind == UnifiedLayoutKind::Code)
            kind = UnifiedLayoutKind::Blank;
        if (kind == UnifiedLayoutKind::Directive) {
            const int pi = layouts.at(i).payloadIndex;
            snapshot.layout.lines[i] = (pi >= 0 && pi < directives.size())
                    ? directives.at(pi).displayText : QString();
        } else if (kind == UnifiedLayoutKind::Boundary) {
            snapshot.layout.lines[i].clear();
        } else {
            snapshot.layout.lines[i] += layouts.at(i).trailingWhitespace.toString();
        }
    }
    return snapshot;
}

PreprocessSnapshot toContractView(const PreprocessSnapshot &snapshot)
{
    PreprocessSnapshot out = snapshot;
    for (TokenItem &item : out.tokens) {
        const bool isBoundary = item.kind == CppTokenizer::TokenKind::FileBoundary
                || (item.kind == CppTokenizer::TokenKind::Whitespace
                    && item.boundaryKind != BoundaryKind::None);
        if (!isBoundary)
            continue;
        item.kind = CppTokenizer::TokenKind::Whitespace;
        item.text = QStringLiteral(" ");
        item.line = -1;
        item.ch = -1;
        item.leadingWhitespace.clear();
        item.atBol = true;
        if (item.logicalLine >= 0 && item.logicalLine < out.layout.lines.size())
            out.layout.lines[item.logicalLine] = QString();
    }
    return out;
}

int countWholeLineTokens(const TokenSnapshot &tokens,
                         const QStringList &tokenTexts)
{
    if (tokenTexts.isEmpty())
        return 0;
    int count = 0;
    int i = 0;
    while (i < tokens.size()) {
        int end = i + 1;
        while (end < tokens.size() && tokens.at(end).logicalLine == tokens.at(i).logicalLine)
            ++end;
        bool allCode = true;
        for (int k = i; k < end; ++k) {
            if (!isCodeToken(tokens.at(k))) {
                allCode = false;
                break;
            }
        }
        if (allCode && end - i == tokenTexts.size()) {
            bool match = true;
            for (int k = 0; k < tokenTexts.size(); ++k) {
                if (tokens.at(i + k).text != tokenTexts.at(k)) {
                    match = false;
                    break;
                }
            }
            if (match)
                ++count;
        }
        i = end;
    }
    return count;
}

bool hasWholeLineTokens(const TokenSnapshot &tokens,
                        const QStringList &tokenTexts)
{
    return countWholeLineTokens(tokens, tokenTexts) > 0;
}

QStringList codeTokenTexts(const TokenSnapshot &tokens)
{
    QStringList result;
    for (const TokenItem &token : tokens) {
        if (isCodeToken(token))
            result.append(token.text);
    }
    return result;
}

QString compareTokenSnapshots(const TokenSnapshot &actual,
                              const TokenSnapshot &expected)
{
    if (actual.size() != expected.size()) {
        return QStringLiteral("token count mismatch: actual %1, expected %2\nactual last: %3\nexpected last: %4")
                .arg(actual.size()).arg(expected.size())
                .arg(actual.isEmpty() ? QStringLiteral("<none>") : itemSummary(actual.last()))
                .arg(expected.isEmpty() ? QStringLiteral("<none>") : itemSummary(expected.last()));
    }
    for (int i = 0; i < actual.size(); ++i) {
        if (actual.at(i) != expected.at(i)) {
            return QStringLiteral("token %1 differs:\n  actual:   %2\n  expected: %3")
                    .arg(i).arg(itemSummary(actual.at(i)), itemSummary(expected.at(i)));
        }
    }
    return QString();
}

void expectPreprocessLines(const QStringList &actualResultLines,
                           const QStringList &expectedLines)
{
    const PreprocessSnapshot snapshot = fromLegacyResult(actualResultLines);
    QCOMPARE(snapshot.layout.lines, expectedLines);
    const QString diff = compareTokenSnapshots(snapshot.tokens,
                                               referenceTokenize(expectedLines));
    QVERIFY2(diff.isEmpty(), qPrintable(diff));
}

} // namespace PreprocessorTest
