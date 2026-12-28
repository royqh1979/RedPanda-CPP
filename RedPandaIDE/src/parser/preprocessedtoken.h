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
#ifndef PREPROCESSEDTOKEN_H
#define PREPROCESSEDTOKEN_H

#include <QString>
#include <QStringView>
#include <QVector>

#include "cpptokenizer.h"

enum class CppKeyword : quint8 {
    None = 0,
    Alignas, Alignof, And, AndEq, Asm, Auto,
    AtomicCancel, AtomicCommit, AtomicNoexcept, Bitand, Bitor, Bool,
    Break, Case, Catch, Char, Char8T, Char16T,
    Char32T, Class, Compl, Concept, Const, ConstCast,
    Consteval, Constexpr, Constinit, Continue, CoAwait, CoReturn,
    CoYield, Decltype, Default, Delete, Do, Double,
    DynamicCast, Else, Enum, Explicit, Export, Extern,
    False, Float, For, Friend, Goto, If,
    Inline, Int, Long, Mutable, Namespace, New,
    Noexcept, Not, NotEq, Nullptr, Operator, Or,
    OrEq, Private, Protected, Public, Reflexpr, Register,
    ReinterpretCast, Requires, Return, Short, Signed, Sizeof,
    Static, StaticAssert, StaticCast, Struct, Switch, Template,
    This, ThreadLocal, Throw, True, Try, Typedef,
    Typeid, Typename, Union, Unsigned, Using, Virtual,
    Void, Volatile, WcharT, While, Xor, XorEq,
    PragmaKeyword, GnuInline, GnuInlineAlt, ForceInlineMs, GnuVolatile, MsCdecl,
    MsStdcall, MsThiscall, MsFastcall, MsVectorcall, MsUnaligned, GnuRestrict,
    GnuRestrictAlt, MsPtr64, GnuTypeof, GnuTypeofAlt, ComplexExt, GnuComplexAlt,
    GnuInt128, GnuFloat128, GnuExtension, GnuAttribute, GnuAttributeAlt, GnuAsm,
    Count
};

inline quint32 hashIdentifierText(QStringView view)
{
    return static_cast<quint32>(qHashBits(view.data(), static_cast<size_t>(view.size()) * sizeof(QChar)));
}

struct PreprocessedToken {
    CppTokenizer::TokenKind kind = CppTokenizer::TokenKind::Operator;
    QStringView text;
    QString fileName;
    SourcePosition position;
    // Pairs (), [] and {} (stores the matching token index on either side), not only [].
    // '<' and '>' are never paired here. Unmatched opening tokens point to the next
    // FileBoundary (or token count); unmatched closing tokens stay -1.
    int matchingBracketIndex = -1;
    QStringView leadingSpace;
    bool atBol = false;
    bool noExpand = false;
    // Non-None only when kind == TokenKind::Identifier and text is a known keyword.
    CppKeyword keyword = CppKeyword::None;
    quint32 identifierHash = 0;
};

#if QT_POINTER_SIZE == 8 && QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
static_assert(sizeof(PreprocessedToken) == 72, "keyword should fit in PreprocessedToken padding");
#endif

struct CppKeywordSlot {
    quint32 hash = 0;
    const char *name = nullptr;
    CppKeyword keyword = CppKeyword::None;
    int length = 0;
};

struct CppKeywordTable {
    CppKeywordSlot entries[512];
};

CppKeywordTable makeCppKeywordTable();

template <typename Left, typename Right>
inline bool tokenTextEquals(const Left &lhs, const Right &rhs) noexcept
{
    const qsizetype n = lhs.size();
    if (n != rhs.size())
        return false;
    for (qsizetype i = 0; i < n; ++i)
        if (lhs.at(i).unicode() != rhs.at(i).unicode())
            return false;
    return true;
}

template <typename Left, typename Right>
inline int compareTokenText(const Left &lhs, const Right &rhs) noexcept
{
    const qsizetype n = qMin(qsizetype(lhs.size()), qsizetype(rhs.size()));
    for (qsizetype i = 0; i < n; ++i) {
        const int diff = int(lhs.at(i).unicode()) - int(rhs.at(i).unicode());
        if (diff != 0)
            return diff;
    }
    return int(lhs.size()) - int(rhs.size());
}

inline CppKeyword lookupCppKeyword(quint32 identifierHash, QStringView text)
{
    static const CppKeywordTable CppKeywords = makeCppKeywordTable();
    int pos = static_cast<int>(identifierHash & 511);
    while (CppKeywords.entries[pos].keyword != CppKeyword::None) {
        const CppKeywordSlot &slot = CppKeywords.entries[pos];
        if (slot.hash == identifierHash
                && tokenTextEquals(text, QLatin1String(slot.name, slot.length)))
            return slot.keyword;
        pos = (pos + 1) & 511;
    }
    return CppKeyword::None;
}

struct TokenCheckpoint {
    int index = -1;
    int gtHalfConsumed = 0;
};

struct TokenCheckpointRange {
    TokenCheckpoint start;
    TokenCheckpoint end;

    bool isValid() const;
};

struct MacroReplacementEntry {
    enum class Kind { Text, Argument, VarOptBegin, VarOptEnd };
    Kind kind = Kind::Text;
    PreprocessedToken token;
    int argumentIndex = -1;
    bool stringize = false;
    bool pasteBefore = false;
    bool pasteAfter = false;
    QStringView leadingSpace;
};
using MacroReplacementList = QVector<MacroReplacementEntry>;


class TokenCursor
{
public:
    using Checkpoint = TokenCheckpoint;
    enum class MatchScope { SameFile, FileEnd, CrossFile, Unmatched };

    explicit TokenCursor(const QVector<PreprocessedToken> &tokens);
    bool atEnd() const
    {
        return mIndex > mEndIndex
                || (mIndex == mEndIndex && mGtHalfConsumed >= mEndGtHalfConsumed);
    }
    int index() const { return mIndex; }
    int gtHalfConsumed() const { return mGtHalfConsumed; }
    TokenCursor subCursor(Checkpoint start, Checkpoint end) const;
    const PreprocessedToken &current() const { return (mIndex < 0 || atEnd()) ? fileEndToken() : mTokens->at(mIndex); }
    const PreprocessedToken &tokenAt(int index) const { return mTokens->at(index); }
    const PreprocessedToken &peek(int offset = 1) const
    {
        const int target = mIndex + offset;
        return (target < 0 || target >= mEndIndex) ? fileEndToken() : mTokens->at(target);
    }
    QStringView currentText() const
    {
        static const QString sGreater = QStringLiteral(">");
        if (atEnd() || mIndex < 0)
            return QStringView();
        if (mGtHalfConsumed > 0)
            return QStringView(sGreater);
        return current().text;
    }
    void advance();
    bool consume(const char *text);
    bool consume(QStringView text);
    bool consumeGreater();
    Checkpoint checkpoint() const { return Checkpoint{mIndex, mGtHalfConsumed}; }
    void restore(Checkpoint checkpoint);
    bool isFileBoundaryToken() const;
    bool isFileBoundaryToken(int index) const;
    MatchScope matchScope() const;
    MatchScope skipToMatch();
    void advanceToFileEnd();

private:
    static const PreprocessedToken &fileEndToken()
    {
        static const PreprocessedToken sFileEnd = []() {
            PreprocessedToken token;
            token.kind = CppTokenizer::TokenKind::FileEnd;
            return token;
        }();
        return sFileEnd;
    }

    template <typename TextLike>
    bool consumeImpl(const TextLike &text)
    {
        if (text.size() == 1 && text.at(0).unicode() == '>')
            return consumeGreater();
        if (atEnd() || !tokenTextEquals(currentText(), text))
            return false;
        advance();
        return true;
    }

    const QVector<PreprocessedToken> *mTokens;
    int mIndex = 0;
    int mGtHalfConsumed = 0;
    int mEndIndex = 0;
    int mEndGtHalfConsumed = 0;
};

inline QVector<PreprocessedToken> toTokenList(const CppTokenizer::TokenList &tokens)
{
    QVector<PreprocessedToken> result;
    result.reserve(tokens.size());
    for (const CppTokenizer::Token &t : tokens) {
        PreprocessedToken u;
        u.kind = t.kind;
        u.text = QStringView(t.text);
        u.fileName = t.fileName;
        u.position = t.position;
        u.matchingBracketIndex = t.matchingBracketIndex;
        if (u.kind == CppTokenizer::TokenKind::Identifier) {
            u.identifierHash = hashIdentifierText(u.text);
            u.keyword = lookupCppKeyword(u.identifierHash, u.text);
        }
        result.append(u);
    }
    return result;
}

#endif // PREPROCESSEDTOKEN_H
