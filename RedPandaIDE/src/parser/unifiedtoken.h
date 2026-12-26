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
#ifndef UNIFIEDTOKEN_H
#define UNIFIEDTOKEN_H

#include <QString>
#include <QStringView>
#include <QVector>

#include "cpptokenizer.h"

inline quint32 unifiedIdentifierHash(QStringView view)
{
    return static_cast<quint32>(qHashBits(view.data(), static_cast<size_t>(view.size()) * sizeof(QChar)));
}

struct UnifiedToken {
    CppTokenizer::TokenKind kind = CppTokenizer::TokenKind::Operator;
    QStringView text;
    QString fileName;
    SourcePosition pos;
    int matchIndex = -1;
    QStringView leadingSpace;
    bool atBol = false;
    bool noExpand = false;
    quint32 hash = 0;
};

struct UnifiedTokenCheckpoint {
    int index = -1;
    int greaterConsumed = 0;
};

struct UnifiedTokenRange {
    UnifiedTokenCheckpoint start;
    UnifiedTokenCheckpoint end;

    bool isValid() const;
};

struct UnifiedReplacementEntry {
    enum class Kind { Text, Argument, VarOptBegin, VarOptEnd };
    Kind kind = Kind::Text;
    UnifiedToken token;
    int argumentIndex = -1;
    bool stringize = false;
    bool pasteBefore = false;
    bool pasteAfter = false;
    QStringView whitespaceBefore;
};
using UnifiedReplacementList = QVector<UnifiedReplacementEntry>;


class UnifiedTokenCursor
{
public:
    using Checkpoint = UnifiedTokenCheckpoint;
    enum class MatchStatus { SameFile, FileEnd, CrossFile, Unmatched };

    explicit UnifiedTokenCursor(const QVector<UnifiedToken> &tokens);
    bool atEnd() const
    {
        return mIndex > mEndIndex
                || (mIndex == mEndIndex && mGreaterConsumed >= mEndGreaterConsumed);
    }
    int index() const { return mIndex; }
    int greaterConsumed() const { return mGreaterConsumed; }
    UnifiedTokenCursor subCursor(Checkpoint start, Checkpoint end) const;
    const UnifiedToken &current() const { return (mIndex < 0 || atEnd()) ? fileEndToken() : mTokens->at(mIndex); }
    const UnifiedToken &peek(int offset = 1) const
    {
        const int target = mIndex + offset;
        return (target < 0 || target >= mEndIndex) ? fileEndToken() : mTokens->at(target);
    }
    QStringView currentText() const
    {
        static const QString sGreater = QStringLiteral(">");
        if (atEnd() || mIndex < 0)
            return QStringView();
        if (mGreaterConsumed > 0)
            return QStringView(sGreater);
        return current().text;
    }
    void advance();
    bool consume(const char *text);
    bool consume(QStringView text);
    bool consumeGreater();
    Checkpoint checkpoint() const { return Checkpoint{mIndex, mGreaterConsumed}; }
    void restore(Checkpoint checkpoint);
    bool isFileBoundaryToken() const;
    bool isFileBoundaryToken(int index) const;
    MatchStatus matchStatus() const;
    MatchStatus skipToMatch();
    void advanceToFileEnd();

private:
    static const UnifiedToken &fileEndToken()
    {
        static const UnifiedToken sFileEnd = []() {
            UnifiedToken token;
            token.kind = CppTokenizer::TokenKind::FileEnd;
            return token;
        }();
        return sFileEnd;
    }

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

    const QVector<UnifiedToken> *mTokens;
    int mIndex = 0;
    int mGreaterConsumed = 0;
    int mEndIndex = 0;
    int mEndGreaterConsumed = 0;
};

inline QVector<UnifiedToken> toUnifiedTokenViews(const CppTokenizer::TokenList &tokens)
{
    QVector<UnifiedToken> result;
    result.reserve(tokens.size());
    for (const CppTokenizer::Token &t : tokens) {
        UnifiedToken u;
        u.kind = t.kind;
        u.text = QStringView(t.text);
        u.fileName = t.fileName;
        u.pos = t.position;
        u.matchIndex = t.matchIndex;
        result.append(u);
    }
    return result;
}

#endif // UNIFIEDTOKEN_H
