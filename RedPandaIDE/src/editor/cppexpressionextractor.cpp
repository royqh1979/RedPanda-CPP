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
#include "cppexpressionextractor.h"

#include <algorithm>
#include <qsynedit/document.h>
#include <qsynedit/qsynedit.h>
#include <qsynedit/syntaxer/cpp.h>

namespace {
struct Token {
    QString text;
    QSynedit::TokenType type;
    int inputIndex;
};

bool isAtom(const Token &token)
{
    if (token.type == QSynedit::TokenType::Identifier
            || token.type == QSynedit::TokenType::Number
            || token.type == QSynedit::TokenType::String
            || token.type == QSynedit::TokenType::Character) {
        return true;
    }
    return token.text == QLatin1String("this")
            || token.text == QLatin1String("true")
            || token.text == QLatin1String("false")
            || token.text == QLatin1String("nullptr")
            || token.text == QLatin1String("const_cast")
            || token.text == QLatin1String("dynamic_cast")
            || token.text == QLatin1String("reinterpret_cast")
            || token.text == QLatin1String("static_cast")
            || token.text == QLatin1String("decltype")
            || token.text == QLatin1String("typeid");
}

bool isElaboratedKeyword(const QString &text)
{
    return text == "class" || text == "struct" || text == "union" || text == "enum";
}

bool isMemberOperator(const QString &text)
{
    return text == "." || text == "->" || text == "::"
            || text == ".*" || text == "->*";
}

bool isCloseGroup(const QString &text)
{
    return text == ")" || text == "]" || text == "}";
}

bool isTemplateOpen(const QString &text)
{
    return !text.isEmpty()
            && std::all_of(text.begin(), text.end(), [](const QChar &ch) {
        return ch == '<';
    });
}

bool isTemplateClose(const QString &text)
{
    return !text.isEmpty()
            && std::all_of(text.begin(), text.end(), [](const QChar &ch) {
        return ch == '>';
    });
}

int updateGroupDepth(const QString &text, int &round, int &square, int &curly)
{
    if (text == ")")
        ++round;
    else if (text == "(")
        --round;
    else if (text == "]")
        ++square;
    else if (text == "[")
        --square;
    else if (text == "}")
        ++curly;
    else if (text == "{")
        --curly;
    return round + square + curly;
}

QSynedit::Syntaxer *scanSyntaxerFor(const QSynedit::PConstSyntaxer &syntaxer)
{
    if (!std::dynamic_pointer_cast<const QSynedit::CppSyntaxer>(syntaxer))
        return nullptr;
    static thread_local QSynedit::PSyntaxer scanner;
    static thread_local QSynedit::PConstSyntaxer source;
    if (source != syntaxer) {
        scanner.reset();
        source.reset();
    }
    if (!scanner) {
        scanner = syntaxer->createInstance();
        source = syntaxer;
    }
    return scanner.get();
}

struct QStringListLineSource {
    const QStringList *lines = nullptr;
    const QVector<QSynedit::PSyntaxState> *lineEndStates = nullptr;

    QVector<Token> readLineTokens(QSynedit::Syntaxer *syntaxer, int lineIndex,
                                  const QSynedit::CharPos &target, bool &targetRejected,
                                  int &targetIndex) const
    {
        QVector<Token> result;
        if (lineIndex == 0)
            syntaxer->resetState();
        else
            syntaxer->setState(lineEndStates->at(lineIndex - 1));
        syntaxer->setLine(lineIndex, lines->at(lineIndex), size_t(lineIndex));
        while (!syntaxer->eol()) {
            Token token{
                syntaxer->getToken(),
                syntaxer->getTokenType(),
                -1
            };
            int tokenPos = syntaxer->getTokenPos();
            if (lineIndex == target.line
                    && tokenPos <= target.ch
                    && target.ch < tokenPos + token.text.length()) {
                if (token.type == QSynedit::TokenType::Comment
                        || token.type == QSynedit::TokenType::String) {
                    targetRejected = true;
                } else if (token.type != QSynedit::TokenType::Space) {
                    targetIndex = result.size();
                }
            }
            if (token.type != QSynedit::TokenType::Comment
                    && token.type != QSynedit::TokenType::Space)
                result.append(token);
            syntaxer->next();
        }
        return result;
    }
};

// Reads tokens from a Document via a shared read-only cursor (never writes back
// into mTokens). Short lock per line only while copying token text out.
struct DocumentLineSource {
    QSynedit::PDocument doc;
    mutable QSynedit::DocumentLineTokenCursor cursor;

    explicit DocumentLineSource(const QSynedit::PDocument &document)
        : doc(document), cursor(document.get()) {}

    QVector<Token> readLineTokens(QSynedit::Syntaxer *, int lineIndex,
                                  const QSynedit::CharPos &target, bool &targetRejected,
                                  int &targetIndex) const
    {
        QVector<Token> result;
        if (!doc || lineIndex < 0 || lineIndex >= doc->count())
            return result;
        {
            QSynedit::Document::LockGuard guard(doc.get());
            const QSynedit::LineTokensView view = cursor.get(lineIndex);
            if (!view.tokens)
                return result;
            const QVector<QSynedit::LineToken> &tokens = *view.tokens;
            result.reserve(tokens.size());
            for (int ti = 0; ti < tokens.size(); ++ti) {
                const QSynedit::LineToken &t = tokens.at(ti);
                const int endPos = QSynedit::lineTokenEnd(tokens, ti, int(view.text.size()));
                const QSynedit::TokenType type = static_cast<QSynedit::TokenType>(t.tokenType());
                if (lineIndex == target.line
                        && t.pos <= target.ch
                        && target.ch < endPos) {
                    if (type == QSynedit::TokenType::Comment
                            || type == QSynedit::TokenType::String) {
                        targetRejected = true;
                    } else if (type != QSynedit::TokenType::Space) {
                        targetIndex = result.size();
                    }
                }
                if (type != QSynedit::TokenType::Comment
                        && type != QSynedit::TokenType::Space)
                    result.append(Token{view.text.mid(t.pos, endPos - t.pos), type, -1});
            }
        }
        return result;
    }
};

template <typename Source>
QVector<Token> readLine(const Source *source,
                        QSynedit::Syntaxer *syntaxer, int line,
                        const QSynedit::CharPos &target, bool &targetRejected,
                        int &targetIndex)
{
    return source->readLineTokens(syntaxer, line, target, targetRejected, targetIndex);
}

template <typename Source>
class BackwardTokenStream
{
public:
    BackwardTokenStream(const Source *editor,
                        QSynedit::Syntaxer *syntaxer,
                        const QVector<Token> &tokens, int index, int previousLine)
        : mEditor(editor), mSyntaxer(syntaxer), mBaseTokens(&tokens),
          mBaseCount(tokens.size()), mIndex(index), mPreviousLine(previousLine)
    {
    }

    bool next(Token &token)
    {
        if (!ensureAvailable())
            return false;
        token = tokenAt(mIndex++);
        return true;
    }

    bool peek(Token &token)
    {
        if (!ensureAvailable())
            return false;
        token = tokenAt(mIndex);
        return true;
    }

    int index() const
    {
        return mIndex;
    }

private:
    const Token &tokenAt(int i) const
    {
        return i < mBaseCount ? (*mBaseTokens)[i] : mExtraTokens[i - mBaseCount];
    }

    bool ensureAvailable()
    {
        while (mIndex >= mBaseCount + mExtraTokens.size() && mPreviousLine >= 0) {
            QSynedit::CharPos noTarget{-1, -1};
            bool rejected = false;
            int targetIndex = -1;
            QVector<Token> line = readLine(mEditor, mSyntaxer, mPreviousLine, noTarget,
                                           rejected, targetIndex);
            --mPreviousLine;
            std::reverse(line.begin(), line.end());
            mExtraTokens.append(line);
        }
        return mIndex < mBaseCount + mExtraTokens.size();
    }

    const Source *mEditor;
    QSynedit::Syntaxer *mSyntaxer;
    const QVector<Token> *mBaseTokens;
    int mBaseCount;
    QVector<Token> mExtraTokens;
    int mIndex;
    int mPreviousLine;
};

struct TemplateSuffix {
    int open = -1;
    int close = -1;
};

TemplateSuffix findTemplateSuffix(const QVector<Token> &tokens, int targetIndex)
{
    TemplateSuffix result;
    int angle = 0;
    int round = 0;
    int square = 0;
    int curly = 0;
    for (int i = 0; i < targetIndex; ++i) {
        const Token &token = tokens[i];
        if (round + square + curly > 0) {
            updateGroupDepth(token.text, round, square, curly);
            if (round < 0 || square < 0 || curly < 0)
                return {};
            continue;
        }
        if (isCloseGroup(token.text)) {
            updateGroupDepth(token.text, round, square, curly);
            continue;
        }
        if (angle > 0) {
            if (isTemplateClose(token.text)) {
                angle += token.text.length();
            } else if (isTemplateOpen(token.text)) {
                angle -= token.text.length();
                if (angle == 0 && i == targetIndex - 1) {
                    result.open = i;
                    return result;
                }
                if (angle < 0)
                    return {};
            } else if (token.text == ";" || token.text == "=") {
                return {};
            }
            continue;
        }
        if (isTemplateClose(token.text)) {
            angle = token.text.length();
            result.close = i;
        }
    }
    return {};
}

struct ExtractionResult {
    QVector<Token> expression;
    int nextIndex = -1;
};

template <typename Source>
ExtractionResult extractTokens(const Source *editor,
                               QSynedit::Syntaxer *scanSyntaxer,
                               const QVector<Token> &tokens, int targetIndex, int previousLine)
{
    QVector<Token> expression;
    TemplateSuffix suffix;
    if (targetIndex > 0 && tokens[targetIndex - 1].text == "<")
        suffix = findTemplateSuffix(tokens, targetIndex);
    if (suffix.open >= 0) {
        for (int i = suffix.close; i <= suffix.open; ++i)
            expression.append(tokens[i]);
    }
    expression.append(tokens[targetIndex]);
    bool targetIsMemberOperator = isMemberOperator(tokens[targetIndex].text);
    bool targetIsGlobalScope = targetIsMemberOperator && tokens[targetIndex].text == "::";

    BackwardTokenStream<Source> stream(editor, scanSyntaxer, tokens, targetIndex + 1, previousLine);
    int round = 0;
    int square = 0;
    int curly = 0;
    int angle = 0;
    bool needReceiver = targetIsMemberOperator;
    bool needBase = false;
    bool memberChain = false;
    bool globalScope = targetIsGlobalScope;
    int nextIndex = -1;
    Token token;
    while (stream.next(token)) {
        if (token.text == "\\")
            continue;
        if (round + square + curly > 0) {
            expression.append(token);
            updateGroupDepth(token.text, round, square, curly);
            if (round < 0 || square < 0 || curly < 0)
                return {};
            if (round + square + curly == 0 && angle == 0)
                needBase = true;
            continue;
        }
        if (angle > 0) {
            expression.append(token);
            if (isTemplateClose(token.text)) {
                angle += token.text.length();
            } else if (isTemplateOpen(token.text)) {
                angle -= token.text.length();
                if (angle < 0)
                    return {};
                if (angle == 0)
                    needBase = true;
            } else if (isCloseGroup(token.text)) {
                updateGroupDepth(token.text, round, square, curly);
            }
            continue;
        }
        if (needReceiver) {
            if (isCloseGroup(token.text)) {
                expression.append(token);
                updateGroupDepth(token.text, round, square, curly);
                needReceiver = false;
                needBase = false;
                continue;
            }
            if (isTemplateClose(token.text)) {
                expression.append(token);
                angle = token.text.length();
                needReceiver = false;
                needBase = false;
                continue;
            }
            if (isAtom(token)) {
                expression.append(token);
                needReceiver = false;
                needBase = false;
                continue;
            }
            if (globalScope) {
                needReceiver = false;
                nextIndex = stream.index() - 1;
                break;
            }
            return {};
        }
        if (needBase) {
            if (isCloseGroup(token.text)) {
                expression.append(token);
                updateGroupDepth(token.text, round, square, curly);
                needBase = false;
                continue;
            }
            if (isTemplateClose(token.text)) {
                expression.append(token);
                angle = token.text.length();
                needBase = false;
                continue;
            }
            if (isAtom(token)) {
                expression.append(token);
                needBase = false;
                continue;
            }
            needBase = false;
        }
        if (isMemberOperator(token.text)) {
            expression.append(token);
            needReceiver = true;
            globalScope = token.text == "::" && !memberChain;
            memberChain = true;
            continue;
        }
        if (token.text == "~") {
            Token previous;
            if (stream.peek(previous) && isMemberOperator(previous.text)) {
                expression.append(token);
                continue;
            }
        }
        if (isElaboratedKeyword(token.text)) {
            expression.append(token);
            Token previous;
            if ((token.text == "class" || token.text == "struct")
                    && stream.peek(previous) && previous.text == "enum") {
                stream.next(previous);
                expression.append(previous);
            }
            nextIndex = stream.index();
        } else if (token.text == "new" && memberChain) {
            expression.append(token);
        } else {
            nextIndex = stream.index() - 1;
        }
        break;
    }

    if ((needReceiver && !globalScope)
            || round != 0 || square != 0 || curly != 0 || angle != 0)
        return {};
    std::reverse(expression.begin(), expression.end());
    return {expression, nextIndex >= 0 ? nextIndex : stream.index()};
}
}

QStringList CppExpressionExtractor::extract(
        const QSynedit::QSynEdit *editor, const QSynedit::PConstSyntaxer &syntaxer,
        const QSynedit::CharPos &pos)
{
    if (!editor || !std::dynamic_pointer_cast<const QSynedit::CppSyntaxer>(syntaxer)
            || pos.ch < 0 || pos.line < 0 || pos.line >= editor->lineCount())
        return {};
    DocumentLineSource source(editor->document());
    bool targetRejected = false;
    int targetIndex = -1;
    QVector<Token> line = readLine(&source, nullptr, pos.line, pos,
                                  targetRejected, targetIndex);
    if (targetRejected || targetIndex < 0)
        return {};
    if (line[targetIndex].type != QSynedit::TokenType::Identifier
            && !isMemberOperator(line[targetIndex].text))
        return {};
    targetIndex = line.size() - 1 - targetIndex;
    std::reverse(line.begin(), line.end());
    ExtractionResult extracted = extractTokens(
                &source, nullptr, line, targetIndex, pos.line - 1);
    QStringList result;
    result.reserve(extracted.expression.size());
    for (const Token &token : extracted.expression)
        result.append(token.text);
    return result;
}

QStringList CppExpressionExtractor::extract(
        const QStringList &lines,
        const QVector<QSynedit::PSyntaxState> &lineEndStates,
        const QSynedit::PConstSyntaxer &syntaxer,
        const QSynedit::CharPos &pos)
{
    QSynedit::Syntaxer *scanSyntaxer = scanSyntaxerFor(syntaxer);
    if (!scanSyntaxer || pos.ch < 0 || pos.line < 0 || pos.line >= lines.size())
        return {};
    QStringListLineSource source{&lines, &lineEndStates};
    bool targetRejected = false;
    int targetIndex = -1;
    QVector<Token> line = readLine(&source, scanSyntaxer, pos.line, pos,
                                  targetRejected, targetIndex);
    if (targetRejected || targetIndex < 0)
        return {};
    if (line[targetIndex].type != QSynedit::TokenType::Identifier
            && !isMemberOperator(line[targetIndex].text))
        return {};
    targetIndex = line.size() - 1 - targetIndex;
    std::reverse(line.begin(), line.end());
    ExtractionResult extracted = extractTokens(
                &source, scanSyntaxer, line, targetIndex, pos.line - 1);
    QStringList result;
    result.reserve(extracted.expression.size());
    for (const Token &token : extracted.expression)
        result.append(token.text);
    return result;
}

QVector<CppExpressionUnit> CppExpressionExtractor::extractLine(
        const QSynedit::QSynEdit *editor, const QSynedit::PConstSyntaxer &syntaxer,
        int line, const QVector<CppExpressionInputToken> &input)
{
    QVector<CppExpressionUnit> result;
    if (!editor || !std::dynamic_pointer_cast<const QSynedit::CppSyntaxer>(syntaxer)
            || line < 0 || line >= editor->lineCount())
        return result;
    DocumentLineSource source(editor->document());

    QVector<Token> tokens;
    tokens.reserve(input.size());
    for (int i = 0; i < input.size(); ++i) {
        if (input[i].type != QSynedit::TokenType::Comment
                && input[i].type != QSynedit::TokenType::Space) {
            tokens.append({input[i].text, input[i].type, i});
        }
    }
    std::reverse(tokens.begin(), tokens.end());
    for (int i = 0; i < tokens.size();) {
        const Token &target = tokens[i];
        if (target.type != QSynedit::TokenType::Identifier) {
            ++i;
            continue;
        }
        const int targetInputIndex = target.inputIndex;
        ExtractionResult extracted = extractTokens(
                    &source, nullptr, tokens, i, line - 1);
        if (extracted.expression.isEmpty()) {
            ++i;
            continue;
        }
        CppExpressionUnit unit;
        unit.targetTokenIndex = targetInputIndex;
        unit.expression.reserve(extracted.expression.size());
        unit.tokenTypes.reserve(extracted.expression.size());
        unit.inputTokenIndexes.reserve(extracted.expression.size());
        for (const Token &token : extracted.expression) {
            unit.expression.append(token.text);
            unit.tokenTypes.append(token.type);
            unit.inputTokenIndexes.append(token.inputIndex);
        }
        result.append(std::move(unit));
        i = qMax(i + 1, extracted.nextIndex);
    }
    return result;
}
