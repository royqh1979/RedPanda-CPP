/*
 * Copyright (C) 2020-2026 Roy Qu (royqh1979@gmail.com)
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
#ifndef CPPTOKENIZER_H
#define CPPTOKENIZER_H

#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>
#include <memory>
#include "cpptypes.h"
#include <qsynedit/cppidentifier.h>

class CppTokenizer
{
public:
    enum class TokenKind {
        Identifier,
        IntegerLiteral,
        FloatingLiteral,
        StringLiteral,
        CharacterLiteral,
        Operator,
        Preprocessor, // full directive line (CppTokenizer) or macro directive statement token (session tokens)
        DirectiveHead, // '#' or '#name' directive head token from SourceTokenCursor in directive mode
        FileBoundary,
        FileEnd
    };

    struct Token {
        QString text;
        SourcePosition position;
        // Pairs (), [] and {} (stores the matching token index on either side), not only [].
        // '<' and '>' are never paired here. Unmatched opening tokens point to the next
        // FileBoundary (or token count); unmatched closing tokens stay -1.
        int matchingBracketIndex = -1;
        TokenKind kind = TokenKind::Operator;
        QString fileName;
    };

    using TokenList = QVector<Token>;

    explicit CppTokenizer();
    CppTokenizer(const CppTokenizer&) = delete;
    CppTokenizer& operator=(const CppTokenizer&) = delete;

    void resetTokenizationState();
    void tokenize(const QStringList &buffer);
    void setTokens(const TokenList &tokens);
    static TokenKind numberTokenKind(const QString &text);
    void rebaseTokenPositions(const QString &fileName, const SourcePosition &start);
    const Token &operator[](int index) const { return mTokenList[index]; }
    int tokenCount() const { return mTokenList.count(); }
    const TokenList &tokens() const { return mTokenList; }
    const QStringList &sourceLines() const { return mSourceLines; }
    static const Token &fileEndToken() {
        static const Token token = [] {
            Token result;
            result.kind = TokenKind::FileEnd;
            return result;
        }();
        return token;
    }
    void setStopRequestedHandler(const std::function<bool()> &handler) {
        mStopRequestedHandler = handler;
    }

private:
    void addToken(QString text, TokenKind kind, const SourcePosition &position);
    void resolveUnmatchedPairs();
    int nextFileBoundary(int tokenIndex) const;

    void skipWhitespace();
    void skipSquareBracketAttribute();
    void skipParenExtension();
    void skipQuoted(QChar quote);
    void skipRawString();
    QString readIdentifier();
    QString readNumber(TokenKind &kind);
    QString readLiteral(TokenKind &kind);
    QString readDirectiveLine();
    QString readOperator();
    void applyIncludeMarkerText(const QString &text);

    bool atEnd() const { return *mCurrent == 0; }
    bool startsWith(const char *text) const;
    bool startsWith(const QString &text) const;
    void advance();

private:
    QStringList mSourceLines;
    QString mJoinedText;
    const QChar *mCurrent = nullptr;
    SourcePosition mCurrentPosition;
    QString mCurrentFile;
    TokenList mTokenList;
    QVector<int> mUnmatchedBraces;
    QVector<int> mUnmatchedBrackets;
    QVector<int> mUnmatchedParentheses;
    QVector<int> mFileBoundaries;
    std::function<bool()> mStopRequestedHandler;
};

Q_DECLARE_TYPEINFO(CppTokenizer::Token, Q_RELOCATABLE_TYPE);

using PCppTokenizer = std::shared_ptr<CppTokenizer>;

#endif // CPPTOKENIZER_H
