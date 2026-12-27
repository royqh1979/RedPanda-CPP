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
#include "preprocessedtoken.h"

#include <utility>

bool TokenCheckpointRange::isValid() const
{
    if (start.index < 0 || end.index < start.index)
        return false;
    if ((start.gtHalfConsumed != 0 && start.gtHalfConsumed != 1)
            || (end.gtHalfConsumed != 0 && end.gtHalfConsumed != 1))
        return false;
    if (start.index == end.index && start.gtHalfConsumed > end.gtHalfConsumed)
        return false;
    return true;
}

TokenCursor::TokenCursor(const QVector<PreprocessedToken> &tokens)
    : mTokens(&tokens), mEndIndex(tokens.size())
{
}

TokenCursor TokenCursor::subCursor(Checkpoint start, Checkpoint end) const
{
    TokenCursor cursor(*mTokens);
    cursor.mIndex = start.index;
    cursor.mGtHalfConsumed = start.gtHalfConsumed;
    cursor.mEndIndex = end.index;
    cursor.mEndGtHalfConsumed = end.gtHalfConsumed;
    return cursor;
}

void TokenCursor::advance()
{
    if (atEnd())
        return;
    ++mIndex;
    mGtHalfConsumed = 0;
}

bool TokenCursor::consume(const char *text)
{
    return consumeImpl<QLatin1String>(QLatin1String(text ? text : ""));
}

bool TokenCursor::consume(QStringView text)
{
    return consumeImpl(text);
}

bool TokenCursor::consumeGreater()
{
    if (atEnd())
        return false;
    if (tokenTextEquals(current().text, QLatin1String(">>")) && mGtHalfConsumed == 0) {
        mGtHalfConsumed = 1;
        return true;
    }
    if (tokenTextEquals(currentText(), QLatin1String(">"))) {
        advance();
        return true;
    }
    return false;
}

void TokenCursor::restore(Checkpoint checkpoint)
{
    mIndex = checkpoint.index;
    mGtHalfConsumed = checkpoint.gtHalfConsumed;
}

bool TokenCursor::isFileBoundaryToken() const
{
    return isFileBoundaryToken(mIndex);
}

bool TokenCursor::isFileBoundaryToken(int index) const
{
    return index >= 0 && index < mTokens->size()
            && mTokens->at(index).kind == CppTokenizer::TokenKind::FileBoundary;
}

TokenCursor::MatchScope TokenCursor::matchScope() const
{
    if (atEnd() || mIndex < 0)
        return MatchScope::Unmatched;
    const int target = current().matchingBracketIndex;
    if (target < 0 || target > mTokens->size())
        return MatchScope::Unmatched;
    if (target == mTokens->size() || isFileBoundaryToken(target))
        return MatchScope::FileEnd;
    if (mTokens->at(target).fileName == current().fileName)
        return MatchScope::SameFile;
    return MatchScope::CrossFile;
}

TokenCursor::MatchScope TokenCursor::skipToMatch()
{
    const MatchScope status = matchScope();
    switch (status) {
    case MatchScope::SameFile:
    case MatchScope::FileEnd:
        mIndex = current().matchingBracketIndex;
        mGtHalfConsumed = 0;
        break;
    case MatchScope::CrossFile:
        advanceToFileEnd();
        break;
    case MatchScope::Unmatched:
        break;
    }
    return status;
}

void TokenCursor::advanceToFileEnd()
{
    int target = mTokens->size();
    for (int i = mIndex + 1; i < mTokens->size(); ++i) {
        if (isFileBoundaryToken(i)) {
            target = i;
            break;
        }
    }
    mIndex = target;
    mGtHalfConsumed = 0;
}

CppKeywordTable makeCppKeywordTable()
{
    CppKeywordTable table{};
    struct Def { CppKeyword keyword; const char *name; int length; };
    const Def defs[] = {
        {CppKeyword::Alignas, "alignas", 7},
        {CppKeyword::Alignof, "alignof", 7},
        {CppKeyword::And, "and", 3},
        {CppKeyword::AndEq, "and_eq", 6},
        {CppKeyword::Asm, "asm", 3},
        {CppKeyword::Auto, "auto", 4},
        {CppKeyword::AtomicCancel, "atomic_cancel", 13},
        {CppKeyword::AtomicCommit, "atomic_commit", 13},
        {CppKeyword::AtomicNoexcept, "atomic_noexcept", 15},
        {CppKeyword::Bitand, "bitand", 6},
        {CppKeyword::Bitor, "bitor", 5},
        {CppKeyword::Bool, "bool", 4},
        {CppKeyword::Break, "break", 5},
        {CppKeyword::Case, "case", 4},
        {CppKeyword::Catch, "catch", 5},
        {CppKeyword::Char, "char", 4},
        {CppKeyword::Char8T, "char8_t", 7},
        {CppKeyword::Char16T, "char16_t", 8},
        {CppKeyword::Char32T, "char32_t", 8},
        {CppKeyword::Class, "class", 5},
        {CppKeyword::Compl, "compl", 5},
        {CppKeyword::Concept, "concept", 7},
        {CppKeyword::Const, "const", 5},
        {CppKeyword::ConstCast, "const_cast", 10},
        {CppKeyword::Consteval, "consteval", 9},
        {CppKeyword::Constexpr, "constexpr", 9},
        {CppKeyword::Constinit, "constinit", 9},
        {CppKeyword::Continue, "continue", 8},
        {CppKeyword::CoAwait, "co_await", 8},
        {CppKeyword::CoReturn, "co_return", 9},
        {CppKeyword::CoYield, "co_yield", 8},
        {CppKeyword::Decltype, "decltype", 8},
        {CppKeyword::Default, "default", 7},
        {CppKeyword::Delete, "delete", 6},
        {CppKeyword::Do, "do", 2},
        {CppKeyword::Double, "double", 6},
        {CppKeyword::DynamicCast, "dynamic_cast", 12},
        {CppKeyword::Else, "else", 4},
        {CppKeyword::Enum, "enum", 4},
        {CppKeyword::Explicit, "explicit", 8},
        {CppKeyword::Export, "export", 6},
        {CppKeyword::Extern, "extern", 6},
        {CppKeyword::False, "false", 5},
        {CppKeyword::Float, "float", 5},
        {CppKeyword::For, "for", 3},
        {CppKeyword::Friend, "friend", 6},
        {CppKeyword::Goto, "goto", 4},
        {CppKeyword::If, "if", 2},
        {CppKeyword::Inline, "inline", 6},
        {CppKeyword::Int, "int", 3},
        {CppKeyword::Long, "long", 4},
        {CppKeyword::Mutable, "mutable", 7},
        {CppKeyword::Namespace, "namespace", 9},
        {CppKeyword::New, "new", 3},
        {CppKeyword::Noexcept, "noexcept", 8},
        {CppKeyword::Not, "not", 3},
        {CppKeyword::NotEq, "not_eq", 6},
        {CppKeyword::Nullptr, "nullptr", 7},
        {CppKeyword::Operator, "operator", 8},
        {CppKeyword::Or, "or", 2},
        {CppKeyword::OrEq, "or_eq", 5},
        {CppKeyword::Private, "private", 7},
        {CppKeyword::Protected, "protected", 9},
        {CppKeyword::Public, "public", 6},
        {CppKeyword::Reflexpr, "reflexpr", 8},
        {CppKeyword::Register, "register", 8},
        {CppKeyword::ReinterpretCast, "reinterpret_cast", 16},
        {CppKeyword::Requires, "requires", 8},
        {CppKeyword::Return, "return", 6},
        {CppKeyword::Short, "short", 5},
        {CppKeyword::Signed, "signed", 6},
        {CppKeyword::Sizeof, "sizeof", 6},
        {CppKeyword::Static, "static", 6},
        {CppKeyword::StaticAssert, "static_assert", 13},
        {CppKeyword::StaticCast, "static_cast", 11},
        {CppKeyword::Struct, "struct", 6},
        {CppKeyword::Switch, "switch", 6},
        {CppKeyword::Template, "template", 8},
        {CppKeyword::This, "this", 4},
        {CppKeyword::ThreadLocal, "thread_local", 12},
        {CppKeyword::Throw, "throw", 5},
        {CppKeyword::True, "true", 4},
        {CppKeyword::Try, "try", 3},
        {CppKeyword::Typedef, "typedef", 7},
        {CppKeyword::Typeid, "typeid", 6},
        {CppKeyword::Typename, "typename", 8},
        {CppKeyword::Union, "union", 5},
        {CppKeyword::Unsigned, "unsigned", 8},
        {CppKeyword::Using, "using", 5},
        {CppKeyword::Virtual, "virtual", 7},
        {CppKeyword::Void, "void", 4},
        {CppKeyword::Volatile, "volatile", 8},
        {CppKeyword::WcharT, "wchar_t", 7},
        {CppKeyword::While, "while", 5},
        {CppKeyword::Xor, "xor", 3},
        {CppKeyword::XorEq, "xor_eq", 6},
        {CppKeyword::PragmaKeyword, "_Pragma", 7},
        {CppKeyword::GnuInline, "__inline", 8},
        {CppKeyword::GnuInlineAlt, "__inline__", 10},
        {CppKeyword::ForceInlineMs, "__forceinline", 13},
        {CppKeyword::GnuVolatile, "__volatile__", 12},
        {CppKeyword::MsCdecl, "__cdecl", 7},
        {CppKeyword::MsStdcall, "__stdcall", 9},
        {CppKeyword::MsThiscall, "__thiscall", 10},
        {CppKeyword::MsFastcall, "__fastcall", 10},
        {CppKeyword::MsVectorcall, "__vectorcall", 12},
        {CppKeyword::MsUnaligned, "__unaligned", 11},
        {CppKeyword::GnuRestrict, "__restrict", 10},
        {CppKeyword::GnuRestrictAlt, "__restrict__", 12},
        {CppKeyword::MsPtr64, "__ptr64", 7},
        {CppKeyword::GnuTypeof, "__typeof", 8},
        {CppKeyword::GnuTypeofAlt, "__typeof__", 10},
        {CppKeyword::ComplexExt, "_Complex", 8},
        {CppKeyword::GnuComplexAlt, "__complex__", 11},
        {CppKeyword::GnuInt128, "__int128", 8},
        {CppKeyword::GnuFloat128, "__float128", 10},
        {CppKeyword::GnuExtension, "__extension__", 13},
        {CppKeyword::GnuAttribute, "__attribute", 11},
        {CppKeyword::GnuAttributeAlt, "__attribute__", 13},
        {CppKeyword::GnuAsm, "__asm", 5}
    };
    for (const Def &def : defs) {
        const QString key = QString::fromLatin1(def.name);
        const quint32 h = hashIdentifierText(QStringView(key));
        int pos = static_cast<int>(h & 511);
        while (table.entries[pos].keyword != CppKeyword::None)
            pos = (pos + 1) & 511;
        table.entries[pos].hash = h;
        table.entries[pos].name = def.name;
        table.entries[pos].keyword = def.keyword;
        table.entries[pos].length = def.length;
    }
    return table;
}
