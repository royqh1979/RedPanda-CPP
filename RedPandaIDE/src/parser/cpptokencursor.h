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
#ifndef CPPTOKENCURSOR_H
#define CPPTOKENCURSOR_H

#include "cpptokenizer.h"

class CppTokenCursor
{
public:
    struct Checkpoint {
        int index = 0;
        int gtHalfConsumed = 0;
    };

    enum class MatchScope {
        SameFile,
        FileEnd,
        CrossFile,
        Unmatched
    };

    explicit CppTokenCursor(const CppTokenizer &tokenizer);

    bool atEnd() const { return mIndex >= mTokens->count(); }
    int index() const { return mIndex; }
    int gtHalfConsumed() const { return mGtHalfConsumed; }
    const CppTokenizer::Token &current() const;
    const CppTokenizer::Token &peek(int offset = 1) const;
    const QString &currentText() const;
    const QStringList &sourceLines() const { return *mSourceLines; }

    void advance();
    bool consume(const char *text);
    bool consume(const QString &text);
    bool consumeGreater();
    Checkpoint checkpoint() const { return Checkpoint{mIndex, mGtHalfConsumed}; }
    void restore(Checkpoint checkpoint);

    MatchScope matchScope() const;
    MatchScope skipToMatch();
    void advanceToFileEnd();

private:
    const CppTokenizer::TokenList *mTokens;
    const QStringList *mSourceLines;
    int mIndex = 0;
    int mGtHalfConsumed = 0;
};

#endif // CPPTOKENCURSOR_H
