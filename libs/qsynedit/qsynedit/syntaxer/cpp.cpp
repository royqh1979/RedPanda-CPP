/*
 * Copyright (C) 2020-2022 Roy Qu (royqh1979@gmail.com)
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
#include "cpp.h"
#include "../constants.h"
#include "qt_utils/utils.h"
#include "../cppidentifier.h"

#include <QFont>
#include <QDebug>
#include <QVariant>


namespace QSynedit {

static const QSet<QString> CppStatementKeyWords {
    "if",
    "for",
    "try",
    "catch",
    "else",
    "while",
    "do"
};

namespace {
enum class KeywordKind : quint8 {
    Regular,
    Statement,
    Else,
    If
};

struct KeywordSlot {
    quint32 hash = 0;
    QString word;
    KeywordKind kind = KeywordKind::Regular;
    IndentKeyword indentKeyword = IndentKeyword::None;
};

quint32 sliceHash(QStringView view)
{
    return static_cast<quint32>(qHashBits(view.data(), static_cast<size_t>(view.size()) * sizeof(QChar)));
}

const QVector<KeywordSlot> &keywordHashTable()
{
    static const QVector<KeywordSlot> table = []() {
        QVector<KeywordSlot> t(512);
        for (const QString &keyword : CppSyntaxer::Keywords) {
            quint32 h = sliceHash(keyword);
            int pos = static_cast<int>(h & 511);
            while (!t[pos].word.isEmpty())
                pos = (pos + 1) & 511;
            t[pos].hash = h;
            t[pos].word = keyword;
            if (keyword == QLatin1String("else")) {
                t[pos].kind = KeywordKind::Else;
                t[pos].indentKeyword = IndentKeyword::Else;
            } else if (keyword == QLatin1String("if")) {
                t[pos].kind = KeywordKind::If;
                t[pos].indentKeyword = IndentKeyword::If;
            } else if (CppStatementKeyWords.contains(keyword)) {
                t[pos].kind = KeywordKind::Statement;
                if (keyword == QLatin1String("for"))
                    t[pos].indentKeyword = IndentKeyword::For;
                else if (keyword == QLatin1String("try"))
                    t[pos].indentKeyword = IndentKeyword::Try;
                else if (keyword == QLatin1String("catch"))
                    t[pos].indentKeyword = IndentKeyword::Catch;
                else if (keyword == QLatin1String("while"))
                    t[pos].indentKeyword = IndentKeyword::While;
                else if (keyword == QLatin1String("do"))
                    t[pos].indentKeyword = IndentKeyword::Do;
            }
        }
        return t;
    }();
    return table;
}

const KeywordSlot *findKeywordSlot(QStringView view)
{
    const QVector<KeywordSlot> &table = keywordHashTable();
    const quint32 h = sliceHash(view);
    int pos = static_cast<int>(h & 511);
    while (!table[pos].word.isEmpty()) {
        if (table[pos].hash == h && QStringView(table[pos].word) == view)
            return &table[pos];
        pos = (pos + 1) & 511;
    }
    return nullptr;
}

uint8_t lineTokenKindForIndentKeyword(IndentKeyword keyword)
{
    switch (keyword) {
    case IndentKeyword::If: return static_cast<uint8_t>(LineTokenKind::If);
    case IndentKeyword::Else: return static_cast<uint8_t>(LineTokenKind::Else);
    case IndentKeyword::For: return static_cast<uint8_t>(LineTokenKind::For);
    case IndentKeyword::While: return static_cast<uint8_t>(LineTokenKind::While);
    case IndentKeyword::Do: return static_cast<uint8_t>(LineTokenKind::Do);
    case IndentKeyword::Try: return static_cast<uint8_t>(LineTokenKind::Try);
    case IndentKeyword::Catch: return static_cast<uint8_t>(LineTokenKind::Catch);
    default: return 0;
    }
}
}
const QSet<QString> CppSyntaxer::ValidIntegerSuffixes {
    "u",
    "ll",
    "z",
    "l",
    "uz",
    "zu",
    "ull",
    "llu",
    "lu",
    "ul"
};


const QSet<QString> CppSyntaxer::Keywords {
    "and",
    "and_eq",
    "bitand",
    "bitor",
    "break",
    "compl",
    "constexpr",
    "const_cast",
    "continue",
    "dynamic_cast",
    "else",
    "explicit",
    "export",
    "extern",
    "false",
    "for",
    "mutable",
    "noexcept",
    "not",
    "not_eq",
    "nullptr",
    "or",
    "or_eq",
    "register",
    "reinterpret_cast",
    "static_assert",
    "static_cast",
    "template",
    "this",
    "thread_local",
    "true",
    "typename",
    "virtual",
    "volatile",
    "xor",
    "xor_eq",
    "delete",
    "delete[]",
    "goto",
    "new",
    "return",
    "throw",
    "using",
    "case",
    "default",

    "alignas",
    "alignof",
    "decltype",
    "if",
    "sizeof",
    "switch",
    "typeid",
    "while",

    "asm",
    "catch",
    "do",
    "namespace",
    "try",

    "atomic_cancel",
    "atomic_commit",
    "atomic_noexcept",
    "concept",
    "consteval",
    "constinit",
    "co_await",
    "co_return",
    "co_yield",
    "reflexpr",
    "requires",

    "auto",
    "bool",
    "char",
    "char8_t",
    "char16_t",
    "char32_t",
    "double",
    "float",
    "int",
    "long",
    "short",
    "signed",
    "unsigned",
    "void",
    "wchar_t",

    "const",
    "inline",

    "class",
    "enum",
    "friend",
    "operator",
    "private",
    "protected",
    "public",
    "static",
    "struct",
    "typedef",
    "union",

    "nullptr",
    "override",
    "final",
    "import",
    "module",
};

const QSet<QString> CppSyntaxer::StandardAttributes {
    "noreturn",
    "carries_dependency",
    "deprecated",
    "fallthrough",
    "nodiscard",
    "maybe_unused",
    "likely",
    "unlikely",
    "no_unique_address",
    "assume",
    "optimize_for_synchronized"
};

static bool isEscapingSeqChar(const QChar& ch) {
    switch(ch.unicode()) {
        case '\'':
        case '"':
        case '\\':
        case '?':
        case 'a':
        case 'b':
        case 'f':
        case 'n':
        case 'r':
        case 't':
        case 'v':
        case '0':
        case '1':
        case '2':
        case '3':
        case '4':
        case '5':
        case '6':
        case '7':
        case '8':
        case '9':
        case 'x':
        case 'u':
        case 'U':
            return true;
    }
    return false;
}

CppSyntaxer::CppSyntaxer(): Syntaxer()
{
    mCharAttribute = std::make_shared<TokenAttribute>(SYNS_AttrCharacter);
    addAttribute(mCharAttribute);

    mClassAttribute = std::make_shared<TokenAttribute>(SYNS_AttrClass);
    addAttribute(mClassAttribute);
    mFloatAttribute = std::make_shared<TokenAttribute>(SYNS_AttrFloat);
    addAttribute(mFloatAttribute);
    mFunctionAttribute = std::make_shared<TokenAttribute>(SYNS_AttrFunction);
    addAttribute(mFunctionAttribute);
    mGlobalVarAttribute = std::make_shared<TokenAttribute>(SYNS_AttrGlobalVariable);
    addAttribute(mGlobalVarAttribute);
    mHexAttribute = std::make_shared<TokenAttribute>(SYNS_AttrHexadecimal);
    addAttribute(mHexAttribute);
    mInvalidAttribute = std::make_shared<TokenAttribute>(SYNS_AttrIllegalChar);
    addAttribute(mInvalidAttribute);
    mLocalVarAttribute = std::make_shared<TokenAttribute>(SYNS_AttrLocalVariable);
    addAttribute(mLocalVarAttribute);
    mNumberAttribute = std::make_shared<TokenAttribute>(SYNS_AttrNumber);
    addAttribute(mNumberAttribute);
    mOctAttribute = std::make_shared<TokenAttribute>(SYNS_AttrOctal);
    addAttribute(mOctAttribute);
    mPreprocessorAttribute = std::make_shared<TokenAttribute>(SYNS_AttrPreprocessor);
    addAttribute(mPreprocessorAttribute);

    mStringEscapeSequenceAttribute = std::make_shared<TokenAttribute>(SYNS_AttrStringEscapeSequences);
    addAttribute(mStringEscapeSequenceAttribute);
    mStringFormatSpecifierAttribute = std::make_shared<TokenAttribute>(SYNS_AttrStringFormatSpecifiers);
    addAttribute(mStringFormatSpecifierAttribute);
    mVariableAttribute = std::make_shared<TokenAttribute>(SYNS_AttrVariable);
    addAttribute(mVariableAttribute);
    CppSyntaxer::resetState();

    mHandleLastBackSlash = true;

    const TokenId savedTokenId = mTokenId;
    const int savedState = mRange.state;
    mRange.state = rsUnknown;
    for (int i = 0; i < kTokenIdTableSize; ++i) {
        mTokenId = static_cast<TokenId>(i);
        mCacheAttrSlot[i] = slotForAttribute(getTokenAttribute());
        mCacheTokenType[i] = static_cast<uint8_t>(getTokenType());
    }
    mTokenId = savedTokenId;
    mRange.state = savedState;
}

void CppSyntaxer::procAndSymbol()
{
    mTokenId = TokenId::Symbol;
    if (mRun+1<mLineSize) {
        switch (mLine[mRun+1].unicode()) {
        case '=':
            mRun+=2;
            return;
        case '&':
            mRun+=2;
            return;
        }
    }
    mRun+=1;
}

void CppSyntaxer::procCppStyleComment()
{
    if (mRun>=mLineSize) {
        procNull();
        return;
    }
    mTokenId = TokenId::Comment;
    bool isWord = isIdentChar(mLine[mRun]);
    while (mRun<mLineSize) {
        if (isSpaceChar(mLine[mRun])) {
            break;
        } else {
            if (isWord) {
                if (!isIdentChar(mLine[mRun]))
                    break;
            } else {
                if (isIdentChar(mLine[mRun]))
                    break;
            }
        }
        mRun++;
    }
}

void CppSyntaxer::procDocstring()
{
    mTokenId = TokenId::Comment;
    if (mRun>=mLineSize) {
        procNull();
        return;
    }
    if( mLine[mRun] == '@' && mRun+1 < mLineSize && isIdentChar(mLine[mRun+1])) {
        mTokenId = TokenId::Keyword;
        mRun++;
    }
    bool isWord = isIdentChar(mLine[mRun]);
    while (mRun<mLineSize) {
        if(isSpaceChar(mLine[mRun]))
            break;
        else if (mLine[mRun] == '*') {
            if (mRun+1<mLineSize && mLine[mRun+1] == '/') {
                if (isWord)
                    break;
                mRange.blockEvents.append({mRun, false, CodeBlockKind::Comment});
                mRun += 2;
                mRange.state = RangeState::rsUnknown;
                break;
            }
        } else {
            if (isWord) {
                if (!isIdentChar(mLine[mRun]))
                    break;
            } else {
                if (isIdentChar(mLine[mRun]))
                    break;
            }
        }
        mRun++;
    }
}

void CppSyntaxer::procAnsiCStyleComment()
{
    mTokenId = TokenId::Comment;
    if (mRun>=mLineSize) {
        procNull();
        return;
    }
    bool isWord = isIdentChar(mLine[mRun]);
    while (mRun<mLineSize) {
        if(isSpaceChar(mLine[mRun])) {
            break;
        } else if (mLine[mRun] == '*') {
            if (mRun+1<mLineSize && mLine[mRun+1] == '/') {
                if (isWord)
                    break;
                mRange.blockEvents.append({mRun, false, CodeBlockKind::Comment});
                mRun += 2;
                if (mRange.state == RangeState::rsDirectiveComment &&
                            mRun<mLineSize && mLine[mRun]!='\r' && mLine[mRun]!='\n') {
                    mRange.state = RangeState::rsMultiLineDirective;
                } else {
                    mRange.state = RangeState::rsUnknown;
                }
                break;
            }
        } else {
            if (isWord) {
                if (!isIdentChar(mLine[mRun]))
                    break;
            } else {
                if (isIdentChar(mLine[mRun]))
                    break;
            }
        }
        mRun++;
    }
}

void CppSyntaxer::procAsciiChar()
{
    mTokenId = TokenId::Char;
    while (mRun < mLineSize) {
        if (mLine[mRun] =='\'') {
            mRun++;
            mRange.state = RangeState::rsUnknown;
            return;
        } if (mLine[mRun] == '\\') {
            if ((mRun+1>=mLineSize)
                    || (mRun+1<mLineSize && isEscapingSeqChar(mLine[mRun+1])) ) {
                mRange.state = RangeState::rsCharEscaping;
                return;
            }
        } else if (isSpaceChar(mLine[mRun])) {
            return;
        }
        mRun+=1;
    }
}

void CppSyntaxer::procBraceClose()
{
    mRun += 1;
    mTokenId = TokenId::Symbol;
    if (mRange.state == RangeState::rsDefineRemaining)
        return;

    mRange.braceLevel -= 1;
    mRange.blockLevel -= 1;
    --mLineRawBraceDelta;
    --mLineRawBlockDelta;
    if (mRange.braceLevel < 0)
        mRange.braceLevel = 0;
    if (mRange.blockLevel < 0)
        mRange.blockLevel = 0;
    if (mRange.blockStarted>0) {
        mRange.blockStarted--;
    } else {
        mRange.blockEnded++ ;
    }
    mRange.blockEvents.append({mRun - 1, false});
    mLineHeaderState = 0;
    mLineHeaderParen = 0;
    if (mLineBraceOwnOpen > 0)
        --mLineBraceOwnOpen;
    else
        mRange.lineFlags |= LineFlagHasCloseBrace;
}

void CppSyntaxer::procBraceOpen()
{
    mRun += 1;
    mTokenId = TokenId::Symbol;
    if (mRange.state == RangeState::rsDefineRemaining)
        return;

    mRange.braceLevel += 1;
    mRange.blockLevel += 1;
    ++mLineRawBraceDelta;
    ++mLineRawBlockDelta;
    mRange.blockStarted++;
    mRange.blockEvents.append({mRun - 1, true});
    mLineHeaderState = 0;
    mLineHeaderParen = 0;
    ++mLineBraceOwnOpen;
}

void CppSyntaxer::procColon()
{
    mTokenId = TokenId::Symbol;
    if (mRun+1<mLineSize && mLine[mRun+1]==':') {
        mRun+=2;
    } else {
        mRun+=1;
    }
}

void CppSyntaxer::procComma()
{
    mRun+=1;
    mTokenId = TokenId::Symbol;
}

void CppSyntaxer::procDirective()
{
    for (int i = 0; i < mRun; ++i) {
        if (!isSpaceChar(mLine[i])) { // '#' is not first non-space char on the line, treat it as an invalid char
            mTokenId = TokenId::Unknown;
            mRun+=1;
            return;
        }
    }
    mTokenId = TokenId::Directive;
    mRun+=1;
    //skip spaces
    while (mRun < mLineSize && isSpaceChar(mLine[mRun])) {
        mRun+=1;
    }

    int directiveStart = mRun;
    while (mRun < mLineSize && isIdentChar(mLine[mRun]))
        mRun+=1;
    QStringView directive(mLine + directiveStart, mRun - directiveStart);
    if (directive == QStringView(u"define")) {
        mRange.state = RangeState::rsDefineIdentifier;
    } else {
        mRange.state = RangeState::rsUnknown;
        if (directive == QStringView(u"if")
                || directive == QStringView(u"ifdef")
                || directive == QStringView(u"ifndef")) {
            mRange.blockLevel++;
            ++mLineRawBlockDelta;
            mRange.blockStarted=1;
            mRange.blockEvents.append({-1, true, CodeBlockKind::Preprocessor});
        } else if (directive == QStringView(u"else")
                   || directive == QStringView(u"elif")
                   || directive == QStringView(u"elifdef")
                   || directive == QStringView(u"elifndef")) {
            mRange.blockStarted=1;
            mRange.blockEnded=1;
            mRange.blockEvents.append({0, false, CodeBlockKind::Preprocessor});
            mRange.blockEvents.append({-1, true, CodeBlockKind::Preprocessor});
        } else if (directive == QStringView(u"endif")) {
            mRange.blockLevel--;
            --mLineRawBlockDelta;
            if (mRange.blockLevel < 0)
                mRange.blockLevel = 0;
            mRange.blockEnded=1;
            mRange.blockEvents.append({-1, false, CodeBlockKind::Preprocessor});
        }
    }
}

void CppSyntaxer::procDefineIdent()
{
    mTokenId = TokenId::Identifier;

    while (mRun < mLineSize) {
        int length = cppIdPartCodePointLen(mLine + mRun);
        if (length == 0)
            break;
        mRun += length;
    }

    if (mRun<mLineSize)
        mRange.state = RangeState::rsDefineRemaining;
    else
        mRange.state = RangeState::rsUnknown;
}

void CppSyntaxer::procDefineRemaining()
{
    mTokenId = TokenId::Directive;
    while (mRun<mLineSize) {
        switch(mLine[mRun].unicode()) {
        case ' ':
        case '\t':
            return;
        case '/': //comment?
            if (mRun+1<mLineSize) {
                switch (mLine[mRun+1].unicode()) {
                case '/': // is end of directive as well
                    mRange.state = RangeState::rsUnknown;
                    return;
                case '*': // might be embeded only
                    mRange.blockEvents.append({mRun, true, CodeBlockKind::Comment});
                    mRange.state = RangeState::rsDirectiveComment;
                    return;
                }
            }
            break;
        }
        mRun+=1;
    }
    mRange.state=RangeState::rsUnknown;
}

void CppSyntaxer::procDirectiveEnd()
{
    mTokenId = TokenId::Directive;
    if (mRun >= mLineSize) {
        procNull();
        return;
    }
    mRange.state = RangeState::rsUnknown;
    do {
        switch(mLine[mRun].unicode()) {
        case '/': //comment?
            if (mRun+1<mLineSize) {
                switch (mLine[mRun+1].unicode()) {
                case '/': // is end of directive as well
                    mRange.state = RangeState::rsUnknown;
                    return;
                case '*': // might be embeded only
                    mRange.blockEvents.append({mRun, true, CodeBlockKind::Comment});
                    mRange.state = RangeState::rsDirectiveComment;
                    return;
                }
            }
            break;
        }
        mRun+=1;
    } while (mRun < mLineSize);
}

void CppSyntaxer::procEqual()
{
    mTokenId = TokenId::Symbol;
    if (mRun+1<mLineSize && mLine[mRun+1] == '=') {
        mRun += 2;
    } else {
        mRun += 1;
    }
}

void CppSyntaxer::procGreater()
{
    mTokenId = TokenId::Symbol;
    if (mRun+1<mLineSize) {
        switch (mLine[mRun+1].unicode()) {
        case '=':
            mRun += 2;
            if (mRun<mLineSize && mLine[mRun]=='>') // C++20 <=>
                mRun++;
            return;
        case '>':
            if (mRun+2<mLineSize && mLine[mRun+2] == '=') { // >>=
                mRun+=3;
            } else {
                mRun += 2; // >>
            }
            return;
        }
    }
    mRun+=1;
}

void CppSyntaxer::procIdentifier()
{
    const int startCh = mRun;
    int wordEnd = mRun;
    while (wordEnd < mLineSize) {
        int length = cppIdPartCodePointLen(mLine + wordEnd);
        if (length == 0)
            break;
        wordEnd += length;
    }
    const QStringView wordView(mLine + startCh, wordEnd - startCh);
    mRun = wordEnd;
    const KeywordSlot *kwSlot = findKeywordSlot(wordView);
    mKeywordLineKindByte = kwSlot ? lineTokenKindForIndentKeyword(kwSlot->indentKeyword) : 0;
    if (kwSlot && mRange.state == RangeState::rsUnknown) {
        switch (kwSlot->indentKeyword) {
        case IndentKeyword::If:
            mRange.lineFlags |= LineFlagHasIfKw;
            mLineHeaderState = 1;
            mLineHeaderParen = 0;
            break;
        case IndentKeyword::Else:
            mRange.lineFlags |= LineFlagHasElseKw;
            mLineHeaderState = 2;
            mLineHeaderParen = 0;
            break;
        case IndentKeyword::For:
        case IndentKeyword::While:
        case IndentKeyword::Catch:
            mLineHeaderState = 1;
            mLineHeaderParen = 0;
            break;
        case IndentKeyword::Do:
        case IndentKeyword::Try:
            mLineHeaderState = 2;
            mLineHeaderParen = 0;
            break;
        default:
            break;
        }
    }
    bool keyword = (kwSlot != nullptr);
    if (!keyword && !mCustomKeywordIndex.isEmpty())
        keyword = mCustomKeywordIndex.contains(wordView);
    if (keyword) {
        mTokenId = TokenId::Keyword;
    } else if (mRange.inAttribute && StandardAttributes.contains(wordView.toString())) {
        mTokenId = TokenId::Keyword;
    } else {
        mTokenId = TokenId::Identifier;
    }
}

void CppSyntaxer::procLower()
{
    mTokenId = TokenId::Symbol;
    if (mRun+1<mLineSize) {
        switch(mLine[mRun+1].unicode()) {
        case '=':
            mRun+=2;
            return;
        case '<':
            if (mRun+2<mLineSize && mLine[mRun+2] == '=') {
                mRun+=3;
            } else {
                mRun+=2;
            }
            return;
        }
    }
    mRun+=1;
}

void CppSyntaxer::procMinus()
{
    mTokenId = TokenId::Symbol;
    if (mRun+1<mLineSize) {
        switch(mLine[mRun+1].unicode()) {
        case '=':
            mRun += 2;
            return;
        case '-':
            mRun += 2;
            return;
        case '>':
            if (mRun+2<mLineSize && mLine[mRun+2]=='*') {
                mRun += 3;
            } else {
                mRun += 2;
            }
            return;
        }
    }
    mRun += 1;
}

void CppSyntaxer::procMod()
{
    mTokenId = TokenId::Symbol;
    if (mRun+1<mLineSize && mLine[mRun+1]=='=') {
        mRun += 2;
    } else {
        mRun += 1;
    }
}

void CppSyntaxer::procNot()
{
    mTokenId = TokenId::Symbol;
    if (mRun+1<mLineSize && mLine[mRun+1]=='=') {
        mRun+=2;
    } else {
        mRun+=1;
    }
}

void CppSyntaxer::procNull()
{
    if (mMergeWithNextLine) {
        switch(mProcessStage) {
        case ProcessStage::Normal:
            mTokenId = TokenId::LastBackSlash;
            mProcessStage = ProcessStage::LastBackSlash;
            break;
        case ProcessStage::LastBackSlash:
            if (mSpacesAfterLastBackSlash.isEmpty()) {
                mTokenId = TokenId::Null;
            } else {
                mTokenId = TokenId::SpaceAfterBackSlash;
                mProcessStage = ProcessStage::SpacesAfterLastSlash;
            }
            break;
        case ProcessStage::SpacesAfterLastSlash:
            mTokenId = TokenId::Null;
            break;
        }
    } else {
        mTokenId = TokenId::Null;
    }
}

void CppSyntaxer::procNumber(bool isFloat)
{
    if (isFloat) {
        mTokenId = TokenId::Float;
        mRun++;
    } else {
        mTokenId = TokenId::DecInteger;
        if (mRun+1<mLineSize && mLine[mRun]=='0') {
            if (mLine[mRun+1]=='x' || mLine[mRun+1]=='X') {
                mTokenId=TokenId::HexInteger;
                mRun+=2;
            } else if (mLine[mRun+1]=='b' || mLine[mRun+1]=='B') {
                    mTokenId=TokenId::BinInteger;
                    mRun+=2;
            } else if (mLine[mRun+1]>='0' && mLine[mRun+1]<='7') {
                mTokenId=TokenId::OctInteger;
                mRun+=2;
            }
        } else
            mRun+=1;
    }
    switch(mTokenId) {
    case TokenId::HexInteger:
        procHexNumber();
        break;
    case TokenId::OctInteger:
        procOctNumber();
        break;
    case TokenId::BinInteger:
        procBinNumber();
        break;
    default:
        procDecNumber();
    }
}

void CppSyntaxer::procDecNumber()
{

    while (mRun<mLineSize) {
        switch(mLine[mRun].unicode()) {
        case '.':
            if (mTokenId != TokenId::DecInteger) {
                mTokenId = TokenId::Unknown;
                return;
            }
            mTokenId = TokenId::Float;
            mRun++;
            break;
        case '0':
        case '1':
        case '2':
        case '3':
        case '4':
        case '5':
        case '6':
        case '7':
        case '8':
        case '9':
        case '\'':
            mRun++;
            break;
        case 'e':
        case 'E':
            mTokenId = TokenId::Float;
            mRun++;
            if (mRun < mLineSize && (mLine[mRun]== '+' || mLine[mRun]== '-'))  // number = float, but no exponent. an arithmetic operator
                mRun++;
            break;
        default:
            procNumberSuffix();
            return;
        }
    }
}

void CppSyntaxer::procHexNumber()
{

    while (mRun<mLineSize) {
        switch(mLine[mRun].unicode()) {
        case '.':
            if (mTokenId != TokenId::HexInteger) {
                mTokenId = TokenId::Unknown;
                return;
            }
            mTokenId = TokenId::HexFloat;
            mRun++;
            break;
        case '0':
        case '1':
        case '2':
        case '3':
        case '4':
        case '5':
        case '6':
        case '7':
        case '8':
        case '9':
        case 'a':
        case 'b':
        case 'c':
        case 'd':
        case 'e':
        case 'f':
        case 'A':
        case 'B':
        case 'C':
        case 'D':
        case 'E':
        case 'F':
        case '\'':
            mRun++;
            break;
        case 'p':
        case 'P':
            mTokenId = TokenId::HexFloat;
            mRun++;
            if (mRun < mLineSize && (mLine[mRun]== '+' || mLine[mRun]== '-'))  // number = float, but no exponent. an arithmetic operator
                mRun++;
            break;
        default:
            procNumberSuffix();
            return;
        }
    }
}

void CppSyntaxer::procOctNumber()
{

    while (mRun<mLineSize) {
        switch(mLine[mRun].unicode()) {
        case '0':
        case '1':
        case '2':
        case '3':
        case '4':
        case '5':
        case '6':
        case '7':
        case '\'':
            mRun++;
            break;
        default:
            procIntegerSuffix();
            return;
        }
    }
}

void CppSyntaxer::procBinNumber()
{
    while (mRun<mLineSize) {
        switch(mLine[mRun].unicode()) {
        case '0':
        case '1':
        case '\'':
            mRun++;
            break;
        default:
            procIntegerSuffix();
            return;
        }
    }
}

void CppSyntaxer::procNumberSuffix()
{
    if (mTokenId==TokenId::HexFloat
            || mTokenId==TokenId::Float )
        procFloatSuffix();
    else
        procIntegerSuffix();
}

void CppSyntaxer::procIntegerSuffix()
{
    if (mRun>=mLineSize)
        return;
    int i=mRun;
    bool shouldExit = false;
    while (i<mLineSize && !shouldExit) {
        switch (mLine[i].unicode()) {
        case 'u':
        case 'U':
        case 'l':
        case 'L':
        case 'z':
        case 'Z':
            i++;
            break;
        default:
            shouldExit=true;
        }
    }
    if (i>mRun) {
        const QString s = QString(mLine + mRun, i - mRun).toLower();
        if (ValidIntegerSuffixes.contains(s)) {
            mRun=i;
        }
    }
    return ;
}

void CppSyntaxer::procFloatSuffix()
{
    if (mRun>=mLineSize)
        return;
    switch (mLine[mRun].unicode()) {
    case 'f':
    case 'F':
    case 'l':
    case 'L':
        mRun++;
        break;
    }
    return ;
}

void CppSyntaxer::procOr()
{
    mTokenId = TokenId::Symbol;
    if (mRun+1<mLineSize) {
        switch ( mLine[mRun+1].unicode()) {
        case '=':
            mRun+=2;
            return;
        case '|':
            mRun+=2;
            return;
        }
    }
    mRun+=1;
}

void CppSyntaxer::procPlus()
{
    mTokenId = TokenId::Symbol;
    if (mRun+1<mLineSize) {
        switch(mLine[mRun+1].unicode()){
        case '=':
            mRun+=2;
            return;
        case '+':
            mRun+=2;
            return;
        }
    }
    mRun+=1;
}

void CppSyntaxer::procPoint()
{
    mTokenId = TokenId::Symbol;
    if (mRun+1<mLineSize && mLine[mRun+1] == '*' ) {
        mRun+=2;
    } else if (mRun+2<mLineSize && mLine[mRun+1] == '.' && mLine[mRun+2] == '.') {
        mRun+=3;
    } else if (mRun+1<mLineSize && mLine[mRun+1]>='0' && mLine[mRun+1]<='9') {
        procNumber(true);
    } else {
        mRun+=1;
    }
}

void CppSyntaxer::procQuestion()
{
    mTokenId = TokenId::Symbol;
    mRun+=1;
}

void CppSyntaxer::procRawString()
{
    if (mRange.state == RangeState::rsRawStringStart) {
        int delimiterStart = mRun;
        mRange.initialDCharSeq = "";
        mTokenId = TokenId::RawStringStart;
        while (mRun<mLineSize) {
            if (!isValidDChar(mLine[mRun])) {
                mRun = mLineSize;
                return;
            }
            if (mLine[mRun].unicode()=='(') {
                mRange.state = RangeState::rsRawStringNotEscaping;
                mRange.initialDCharSeq = QString(mLine + delimiterStart, mRun - delimiterStart);
                mTokenId = TokenId::RawStringStart;
                mRun++;
                return;
            }
            mRun++;
        }
    } else if (mRange.state == RangeState::rsRawStringNotEscaping) {
        mTokenId = TokenId::RawStringNotEscaping;
        while (mRun<mLineSize) {
            switch (mLine[mRun].unicode()) {
            case ' ':
            case '\t':
                return;
            case ')': {
                int delimiterLength = mRange.initialDCharSeq.length();
                if (mRun+delimiterLength+1<mLineSize
                        && QStringView(mLine + mRun + 1, delimiterLength)
                            == QStringView(mRange.initialDCharSeq)
                        && mLine[mRun+1+delimiterLength] == '\"') {
                    if (mRun==mTokenPos) {
                        mRun = mRun+delimiterLength+1;
                        mTokenId = TokenId::RawStringEnd;
                        mRange.state = RangeState::rsUnknown;
                        mRun++;
                        mRange.initialDCharSeq = "";
                    }
                    return;
                }
                break;
            }
            }
            mRun++;
        }
    }
}

void CppSyntaxer::procRoundClose()
{
    mRun += 1;
    mTokenId = TokenId::Symbol;
    mRange.parenthesisLevel--;
    --mLineRawParenDelta;
    if (mRange.parenthesisLevel<0) {
        mRange.parenthesisLevel=0;
    }
    if (mLineParenOwnOpen > 0)
        --mLineParenOwnOpen;
    else
        mRange.lineFlags |= LineFlagHasCloseParen;
    if (mLineHeaderState == 1) {
        if (mLineHeaderParen > 0)
            --mLineHeaderParen;
        if (mLineHeaderParen == 0)
            mLineHeaderState = 2;
    }
}

void CppSyntaxer::procRoundOpen()
{
    mRun += 1;
    mTokenId = TokenId::Symbol;
    mRange.parenthesisLevel++;
    ++mLineRawParenDelta;
    ++mLineParenOwnOpen;
    if (mLineHeaderState == 1)
        ++mLineHeaderParen;
}

void CppSyntaxer::procSemiColon()
{
    mRun += 1;
    mTokenId = TokenId::Symbol;
    if (mRange.state == RangeState::rsUnknown
            && !(mLineHeaderState == 1 && mLineHeaderParen > 0))
        mLineHeaderState = 0;
}

void CppSyntaxer::procSlash()
{
    if (mRun+1<mLineSize) {
        switch(mLine[mRun+1].unicode()) {
        case '/': // Cpp style comment
            mTokenId = TokenId::Comment;
            mRun+=2;
            if (mRun<mLineSize)
                mRange.state = RangeState::rsCppComment;
            else
                mRange.state = RangeState::rsUnknown;
            return;
        case '*': // C style comment
            mTokenId = TokenId::Comment;
            mRange.blockEvents.append({mRun, true, CodeBlockKind::Comment});
            if (mRange.state == RangeState::rsDirective) {
                mRange.state = RangeState::rsDirectiveComment;
            } else {
                mRange.state = RangeState::rsAnsiCComment;
            }
            mRun += 2;
            if (mRun < mLineSize) {
                if (mRange.state == RangeState::rsAnsiCComment && mLine[mRun] == '*' ) {
                    mRange.state = RangeState::rsDocstring;
                }
            }
            return;
        case '=':
            mRun+=2;
            mTokenId = TokenId::Symbol;
            return;
        }
    }
    mRun += 1;
    mTokenId = TokenId::Symbol;
}

void CppSyntaxer::procBackSlash()
{
    if (mRun+1==mLineSize-1) {
        mTokenId = TokenId::Symbol;
    } else {
        mTokenId = TokenId::Unknown;
    }
    mRun+=1;
}

void CppSyntaxer::procSpace()
{
    mRun += 1;
    mTokenId = TokenId::Space;
    while (mRun < mLineSize && isLexicalSpace(mLine[mRun]))
        mRun+=1;
    if (mRun>=mLineSize) {
        mRange.hasTrailingSpaces = true;
    }
}

void CppSyntaxer::procSquareClose()
{
    mRun++;
    if (mRun < mLineSize && mLine[mRun]==']') {
        if (mRange.inAttribute) {
            mTokenId = TokenId::Symbol;
            mRun++;
            mRange.inAttribute = false;
            return;
        }
    }
    mTokenId = TokenId::Symbol;
    mRange.bracketLevel--;
    --mLineRawBracketDelta;
    if (mRange.bracketLevel < 0)
        mRange.bracketLevel=0;
    if (mLineBracketOwnOpen > 0)
        --mLineBracketOwnOpen;
    else
        mRange.lineFlags |= LineFlagHasCloseBracket;
}

void CppSyntaxer::procSquareOpen()
{
    mRun++;
    if (mRun < mLineSize && mLine[mRun]=='[') {
        mRun++;
        mTokenId = TokenId::Symbol;
        mRange.inAttribute=true;
    } else{
        mTokenId = TokenId::Symbol;
        mRange.bracketLevel++;
        ++mLineRawBracketDelta;
        ++mLineBracketOwnOpen;
    }
}

void CppSyntaxer::procStar()
{
    mTokenId = TokenId::Symbol;
    if (mRun+1<mLineSize && mLine[mRun+1] == '=') {
        mRun += 2;
    } else {
        mRun += 1;
    }
}

void CppSyntaxer::procStringEscapeSeq()
{
    mTokenId = TokenId::StringEscapeSeq;
    mRun+=1;
    if (mRun>=mLineSize) {
        return;
    }
    switch(mLine[mRun].unicode()) {
    case '\'':
    case '"':
    case '?':
    case 'a':
    case 'b':
    case 'f':
    case 'n':
    case 'r':
    case 't':
    case 'v':
    case '\\':
        mRun+=1;
        break;
    case '0':
    case '1':
    case '2':
    case '3':
    case '4':
    case '5':
    case '6':
    case '7':
        for (int i=0;i<3;i++) {
            if (mRun>=mLineSize ||
               (mLine[mRun]<'0' || mLine[mRun]>'7')
               )
                break;
            mRun+=1;
        }
        break;
    case '8':
    case '9':
        mTokenId = TokenId::Unknown;
        mRun+=1;
        break;
    case 'x':
        mRun+=1;
        while (mRun<mLineSize && (
               (mLine[mRun]>='0' && mLine[mRun]<='9')
             ||  (mLine[mRun]>='a' && mLine[mRun]<='f')
             ||  (mLine[mRun]>='A' && mLine[mRun]<='F')
               ))  {
            mRun+=1;
        }
        break;
    case 'o':
        mRun+=1;
        while (mRun<mLineSize && (
               (mLine[mRun]>='0' && mLine[mRun]<='7')
               ))  {
            mRun+=1;
        }
        break;
    case 'u':
        mRun+=5;
        break;
    case 'U':
        mRun+=9;
        break;
    }
    if (mRange.state == RangeState::rsStringEscapeSeq)
        mRange.state = RangeState::rsString;
    else if (mRange.state == RangeState::rsCharEscaping)
        mRange.state = RangeState::rsChar;
}

int CppSyntaxer::stringFormatSpecifierEnd(int start) const
{
    if (start >= mLineSize || mLine[start] != '%' || start + 1 >= mLineSize)
        return start;
    int i = start + 1;
    if (mLine[i] == '%')
        return i + 1;
    auto consumeDigits = [this, &i] {
        while (i < mLineSize && mLine[i].isDigit())
            ++i;
    };
    int argumentStart = i;
    consumeDigits();
    if (i < mLineSize && mLine[i] == '$') {
        if (i == argumentStart)
            return start;
        ++i;
    } else {
        i = argumentStart;
    }
    static const QLatin1String flags("-+ #0'");
    while (i < mLineSize && flags.contains(mLine[i]))
        ++i;
    if (i < mLineSize && mLine[i] == '*') {
        ++i;
        int widthArgumentStart = i;
        consumeDigits();
        if (i < mLineSize && mLine[i] == '$') {
            if (i == widthArgumentStart)
                return start;
            ++i;
        }
    } else {
        consumeDigits();
    }
    if (i < mLineSize && mLine[i] == '.') {
        ++i;
        if (i < mLineSize && mLine[i] == '*') {
            ++i;
            int precisionArgumentStart = i;
            consumeDigits();
            if (i < mLineSize && mLine[i] == '$') {
                if (i == precisionArgumentStart)
                    return start;
                ++i;
            }
        } else {
            consumeDigits();
        }
    }
    QStringView remaining(mLine + i, mLineSize - i);
    if (remaining.startsWith(QStringView(u"hh"))
            || remaining.startsWith(QStringView(u"ll"))
            || remaining.startsWith(QStringView(u"I32"))
            || remaining.startsWith(QStringView(u"I64"))) {
        i += remaining.startsWith(QStringView(u"I32"))
                || remaining.startsWith(QStringView(u"I64")) ? 3 : 2;
    } else if (i < mLineSize && QLatin1String("hlqjzZtLIw").contains(mLine[i])) {
        ++i;
    }
    if (i >= mLineSize || !QLatin1String("diouxXfFeEgGaAcspnmbBCS").contains(mLine[i]))
        return start;
    return i + 1;
}

void CppSyntaxer::procString() {
    Q_ASSERT(mRun < mLineSize);
    mTokenId = TokenId::String;
    if (mLine[mRun]=='"') {
        mRun++;
        mRange.state = RangeState::rsUnknown;
        return;
    } else if (cppIdStartCodePointLen(mLine + mRun) > 0) {
        while (mRun < mLineSize) {
            int length = cppIdPartCodePointLen(mLine + mRun);
            if (length == 0)
                break;
            mRun += length;
        }
        return;
    }
    int formatEnd = stringFormatSpecifierEnd(mRun);
    if (formatEnd > mRun) {
        mTokenId = TokenId::StringFormatSpecifier;
        mRun = formatEnd;
        return;
    }
    while (mRun < mLineSize) {
        if (mLine[mRun]=='"') {
            return;
        } else if (mLine[mRun]==' ' || mLine[mRun]=='\t') {
            return;
        } else if (mLine[mRun]=='\\') {
            if ((mRun+1>=mLineSize)
                    || (mRun+1<mLineSize && isEscapingSeqChar(mLine[mRun+1])) ) {
                mRange.state = RangeState::rsStringEscapeSeq;
                return;
            }
        } else if (mLine[mRun]=='%' && stringFormatSpecifierEnd(mRun) > mRun) {
            return;
        } else if (cppIdStartCodePointLen(mLine + mRun) > 0) {
            return;
        }
        mRun+=1;
    }
}

void CppSyntaxer::procStringStart()
{
    mTokenId = TokenId::String;
    mRange.state = RangeState::rsString;
    mRun++; //skip "
    //procString();
}

void CppSyntaxer::procTilde()
{
    mRun+=1;
    mTokenId = TokenId::Symbol;
}

void CppSyntaxer::procUnknown()
{
    mRun+=1;
    mTokenId = TokenId::Unknown;
}

void CppSyntaxer::procXor()
{
    mTokenId = TokenId::Symbol;
    if (mRun+1<mLineSize && mLine[mRun+1]=='=') {
        mRun+=2;
    } else {
        mRun+=1;
    }
}

void CppSyntaxer::processChar()
{
    if (mRun>=mLineSize) {
        procNull();
    } else {
        switch(mLine[mRun].unicode()) {
        case '&':
            procAndSymbol();
            break;
        case '\'':
            mTokenId = TokenId::Char;
            mRange.state = RangeState::rsChar;
            mRun++;
            procAsciiChar();
            break;
        case '}':
            procBraceClose();
            break;
        case '{':
            procBraceOpen();
            break;
        case ':':
            procColon();
            break;
        case ',':
            procComma();
            break;
        case '#':
            procDirective();
            break;
        case '=':
            procEqual();
            break;
        case '>':
            procGreater();
            break;
        case '?':
            procQuestion();
            break;
        case '<':
            procLower();
            break;
        case '-':
            procMinus();
            break;
        case '%':
            procMod();
            break;
        case '!':
            procNot();
            break;
        case '\\':
            procBackSlash();
            break;
        case '0':
        case '1':
        case '2':
        case '3':
        case '4':
        case '5':
        case '6':
        case '7':
        case '8':
        case '9':
            procNumber();
            break;
        case '|':
            procOr();
            break;
        case '+':
            procPlus();
            break;
        case '.':
            procPoint();
            break;
        case ')':
            procRoundClose();
            break;
        case '(':
            procRoundOpen();
            break;
        case ';':
            procSemiColon();
            break;
        case '/':
            procSlash();
            break;
        case ']':
            procSquareClose();
            break;
        case '[':
            procSquareOpen();
            break;
        case '*':
            procStar();
            break;
        case '"':
            procStringStart();
            break;
        case '~':
            procTilde();
            break;
        case '^':
            procXor();
            break;
        default:
            if (cppIdStartCodePointLen(mLine + mRun) > 0) {
                procIdentifier();
            } else {
                procUnknown();
            }
        }
    }
}

bool CppSyntaxer::isValidDChar(const QChar &ch)
{
    //valid d-seq-char, see https://cppreference.com/w/cpp/language/string_literal.html
    return (ch.unicode()==0x9)
            || (ch.unicode()>=0xB && ch.unicode()<=0xC)
            || (ch.unicode()>=0x20 && ch.unicode() <=0x21)
            || (ch.unicode()>=0x23 && ch.unicode() <=0x5B)
            || (ch.unicode()>=0x5D && ch.unicode() <=0x7E);
}

bool CppSyntaxer::handleLastBackSlash() const
{
    return mHandleLastBackSlash;
}

void CppSyntaxer::setHandleLastBackSlash(bool newHandleLastBackSlash)
{
    mHandleLastBackSlash = newHandleLastBackSlash;
}

PSyntaxer CppSyntaxer::createInstance() const
{
    auto result = std::make_shared<CppSyntaxer>();
    copySettingsTo(result.get());
    return result;
}

void CppSyntaxer::copySettingsTo(Syntaxer *target) const
{
    Syntaxer::copySettingsTo(target);
    CppSyntaxer *cppTarget = static_cast<CppSyntaxer *>(target);
    if (cppTarget->mCustomTypeKeywords != mCustomTypeKeywords)
        cppTarget->setCustomTypeKeywords(mCustomTypeKeywords);
    cppTarget->mHandleLastBackSlash = mHandleLastBackSlash;
}

const QSet<QString> &CppSyntaxer::customTypeKeywords() const
{
    return mCustomTypeKeywords;
}

void CppSyntaxer::setCustomTypeKeywords(const QSet<QString> &newCustomTypeKeywords)
{
    mCustomTypeKeywords = newCustomTypeKeywords;
    mCustomKeywordIndex.clear();
    for (const QString &key : mCustomTypeKeywords)
        mCustomKeywordIndex.insert(key, 0);
}

bool CppSyntaxer::supportBraceLevel() const
{
    return true;
}

QString CppSyntaxer::lineCommentSymbol() const
{
    return "//";
}

QString CppSyntaxer::blockCommentBeginSymbol() const
{
    return "/*";
}

QString CppSyntaxer::blockCommentEndSymbol() const
{
    return "*/";
}

bool CppSyntaxer::supportFolding() const
{
    return true;
}

bool CppSyntaxer::needsLineState() const
{
    return true;
}

bool CppSyntaxer::isCommentNotFinished(const PSyntaxState &state) const
{
    return (state->state == RangeState::rsAnsiCComment ||
            state->state == RangeState::rsDirectiveComment||
            state->state == RangeState::rsDocstring ||
            state->state == RangeState::rsCppComment);
}

bool CppSyntaxer::isStringNotFinished(const PSyntaxState &state) const
{
    return (state->state == RangeState::rsString || state->state == RangeState::rsStringEscapeSeq);
}

bool CppSyntaxer::isDocstringNotFinished(const PSyntaxState &state) const
{
    return state->state == RangeState::rsDocstring;
}

bool CppSyntaxer::eol() const
{
    return mTokenId == TokenId::Null;
}

QString CppSyntaxer::getToken() const
{
    switch (mProcessStage) {
    case ProcessStage::Normal:
        if (mRun<mPrevLineLastTokenSize)
            return "";
        else if (mTokenPos<mPrevLineLastTokenSize)
            return QString(mLine + mPrevLineLastTokenSize, mRun - mPrevLineLastTokenSize);
        else
            return QString(mLine + mTokenPos, mRun - mTokenPos);
    case ProcessStage::LastBackSlash:
        return "\\";
    case ProcessStage::SpacesAfterLastSlash:
        return mSpacesAfterLastBackSlash;
    }
    return QString();
}

uint8_t CppSyntaxer::currentLineTokenKindByte() const
{
    return computeLineTokenKind(getTokenLen());
}

uint8_t CppSyntaxer::computeLineTokenKind(int len) const
{
    switch (mRange.state) {
    case RangeState::rsDirective:
    case RangeState::rsMultiLineDirective:
    case RangeState::rsDirectiveComment:
    case RangeState::rsDefineIdentifier:
    case RangeState::rsDefineRemaining:
        return 0;
    default:
        break;
    }
    if (mTokenId == TokenId::Keyword)
        return mKeywordLineKindByte;
    if (mTokenId == TokenId::Symbol && len == 1) {
        switch (mLine[mTokenPos].unicode()) {
        case '(': return static_cast<uint8_t>(LineTokenKind::LParen);
        case ')': return static_cast<uint8_t>(LineTokenKind::RParen);
        case '[': return static_cast<uint8_t>(LineTokenKind::LBracket);
        case ']': return static_cast<uint8_t>(LineTokenKind::RBracket);
        case '{': return static_cast<uint8_t>(LineTokenKind::LBrace);
        case '}': return static_cast<uint8_t>(LineTokenKind::RBrace);
        case ';': return static_cast<uint8_t>(LineTokenKind::Semicolon);
        case ':': return static_cast<uint8_t>(LineTokenKind::Colon);
        case ',': return static_cast<uint8_t>(LineTokenKind::Comma);
        default: break;
        }
    }
    return 0;
}

TokenScanMeta CppSyntaxer::currentCacheTokenMeta(int &outPos, int &outLen)
{
    switch (mProcessStage) {
    case ProcessStage::Normal: {
        outPos = (mTokenPos < mPrevLineLastTokenSize) ? 0 : (mTokenPos - mPrevLineLastTokenSize);
        const int start = (mTokenPos > mPrevLineLastTokenSize) ? mTokenPos : mPrevLineLastTokenSize;
        outLen = (mRun > start) ? (mRun - start) : 0;
        break;
    }
    case ProcessStage::LastBackSlash:
        outPos = mLineSize - mPrevLineLastTokenSize;
        outLen = 1;
        break;
    case ProcessStage::SpacesAfterLastSlash:
        outPos = mLineSize - mPrevLineLastTokenSize + 1;
        outLen = mSpacesAfterLastBackSlash.length();
        break;
    default:
        outPos = mTokenPos - mPrevLineLastTokenSize;
        outLen = 0;
        break;
    }

    const int tid = static_cast<int>(mTokenId);
    TokenScanMeta m;
    if (tid >= 0 && tid < kTokenIdTableSize) {
        m.attrSlot = mCacheAttrSlot[tid];
        m.tokenType = static_cast<TokenType>(mCacheTokenType[tid]);
    }
    if ((mRange.state == RangeState::rsDefineRemaining
         || mRange.stateBeforeLastToken == RangeState::rsDefineRemaining)
            && mTokenId == TokenId::Directive)
        m.tokenType = TokenType::Default;
    m.lexState = mRange.state;
    m.tokenDetail = static_cast<uint8_t>(mTokenId);
    m.kind = computeLineTokenKind(outLen);
    return m;
}

int CppSyntaxer::getTokenLen() const
{
    switch (mProcessStage) {
    case ProcessStage::Normal: {
        int start = mTokenPos > mPrevLineLastTokenSize ? mTokenPos : mPrevLineLastTokenSize;
        return mRun > start ? mRun - start : 0;
    }
    case ProcessStage::LastBackSlash:
        return 1;
    case ProcessStage::SpacesAfterLastSlash:
        return mSpacesAfterLastBackSlash.length();
    }
    return 0;
}

const PTokenAttribute &CppSyntaxer::getTokenAttribute() const
{
    switch (mTokenId) {
    case TokenId::Comment:
        return mCommentAttribute;
    case TokenId::Directive:
        return mPreprocessorAttribute;
    case TokenId::Identifier:
        return mIdentifierAttribute;
    case TokenId::Keyword:
        return mKeywordAttribute;
    case TokenId::DecInteger:
        return mNumberAttribute;
    case TokenId::Float:
    case TokenId::HexFloat:
        return mFloatAttribute;
    case TokenId::HexInteger:
        return mHexAttribute;
    case TokenId::OctInteger:
        return mOctAttribute;
    case TokenId::BinInteger:
        return mOctAttribute;
    case TokenId::Space:
        return mWhitespaceAttribute;
    case TokenId::String:
        return mStringAttribute;
    case TokenId::StringEscapeSeq:
        return mStringEscapeSequenceAttribute;
    case TokenId::StringFormatSpecifier:
        return mStringFormatSpecifierAttribute;
    case TokenId::RawStringStart:
    case TokenId::RawStringNotEscaping:
    case TokenId::RawStringEnd:
        return mStringAttribute;
    case TokenId::Char:
        return mCharAttribute;
    case TokenId::Symbol:
        return mSymbolAttribute;
    case TokenId::Unknown:
        return mInvalidAttribute;
    case TokenId::LastBackSlash:
        return mSymbolAttribute;
    case TokenId::SpaceAfterBackSlash:
        return mWhitespaceAttribute;
    default:
        return mInvalidAttribute;
    }
}

TokenType CppSyntaxer::getTokenType() const
{
    if ((mRange.state == RangeState::rsDefineRemaining
         || mRange.stateBeforeLastToken == RangeState::rsDefineRemaining)
            && mTokenId == TokenId::Directive)
        return TokenType::Default;
    switch (mTokenId) {
    case TokenId::Comment:
        return TokenType::Comment;
    case TokenId::Directive:
        return TokenType::Preprocessor;
    case TokenId::Identifier:
        return TokenType::Identifier;
    case TokenId::Keyword:
        return TokenType::Keyword;
    case TokenId::DecInteger:
    case TokenId::Float:
    case TokenId::HexFloat:
    case TokenId::HexInteger:
    case TokenId::OctInteger:
    case TokenId::BinInteger:
        return TokenType::Number;
    case TokenId::Space:
    case TokenId::SpaceAfterBackSlash:
        return TokenType::Space;
    case TokenId::String:
    case TokenId::StringEscapeSeq:
    case TokenId::StringFormatSpecifier:
    case TokenId::RawStringStart:
    case TokenId::RawStringNotEscaping:
    case TokenId::RawStringEnd:
        return TokenType::String;
    case TokenId::Char:
        return TokenType::Character;
    case TokenId::Symbol:
    case TokenId::LastBackSlash:
        return TokenType::Symbol;
    case TokenId::Unknown:
        return TokenType::Error;
    default:
        return TokenType::Default;
    }
}

int CppSyntaxer::getTokenPos()
{
    switch (mProcessStage) {
    case ProcessStage::Normal:
        if (mTokenPos<mPrevLineLastTokenSize)
            return 0;
        else
            return mTokenPos - mPrevLineLastTokenSize;
    case ProcessStage::LastBackSlash:
        return mLineSize - mPrevLineLastTokenSize;
    case ProcessStage::SpacesAfterLastSlash:
        return mLineSize - mPrevLineLastTokenSize+1;
    }
    return mTokenPos - mPrevLineLastTokenSize;
}

void CppSyntaxer::next()
{
    if (mProcessStage==ProcessStage::Normal && mRun<mLineSize)
        mRange.stateBeforeLastToken = (RangeState)mRange.state;
    mTokenPos = mRun;
    do {
        if (mRun>=mLineSize) {
            procNull();
            break;
        }
        if (mRun<mLineSize && isSpaceChar(mLine[mRun])) {
            procSpace();
            break;
        }
        switch (mRange.state) {
        case RangeState::rsAnsiCComment:
        case RangeState::rsDirectiveComment:
            //qDebug()<<"*0-0-0*";
            procAnsiCStyleComment();
            break;
        case RangeState::rsDocstring:
            procDocstring();
            break;
        case RangeState::rsString:
            //qDebug()<<"*1-0-0*";
            procString();
            break;
        case RangeState::rsCppComment:
            //qDebug()<<"*2-0-0*";
            procCppStyleComment();
            break;
        case RangeState::rsMultiLineDirective:
            //qDebug()<<"*3-0-0*";
            procDirectiveEnd();
            break;
//        case RangeState::rsMultiLineString:
//            //qDebug()<<"*4-0-0*";
//            stringEndProc();
//            break;
        case RangeState::rsStringEscapeSeq:
        case RangeState::rsCharEscaping:
            //qDebug()<<"*6-0-0*";
            procStringEscapeSeq();
            break;
        case RangeState::rsChar:
            procAsciiChar();
            break;
        case RangeState::rsDefineIdentifier:
            //qDebug()<<"*8-0-0*";
            procDefineIdent();
            break;
        case RangeState::rsDefineRemaining:
            //qDebug()<<"*9-0-0*";
            procDefineRemaining();
            break;
        case RangeState::rsRawStringNotEscaping:
        case RangeState::rsRawStringStart:
            //qDebug()<<"*9-0-0*";
            procRawString();
            break;
        default:
            //qDebug()<<"*a-0-0*";
            mRange.state = RangeState::rsUnknown;
            if (mRun>=mLineSize) {
                //qDebug()<<"*b-0-0*";
                procNull();
            } else if (mRun+1<mLineSize && mLine[mRun] == 'R' && mLine[mRun+1] == '"') {
                //qDebug()<<"*c-0-0*";
                mRun+=2;
                mRange.state = RangeState::rsRawStringStart;
                procRawString();
            } else if (mRun+2<mLineSize && (mLine[mRun] == 'L' || mLine[mRun] == 'u' || mLine[mRun]=='U')  && mLine[mRun+1] == 'R' && mLine[mRun+2]=='\"') {
                mRun+=3;
                mRange.state = RangeState::rsRawStringStart;
                procRawString();
            } else if (mRun+3<mLineSize && mLine[mRun] == 'u' && mLine[mRun+1] == '8' && mLine[mRun+2] == 'R' && mLine[mRun+3]=='\"') {
                mRun+=4;
                mRange.state = RangeState::rsRawStringStart;
                procRawString();
            } else if (mRun+1<mLineSize && (mLine[mRun] == 'L' || mLine[mRun] == 'u' || mLine[mRun]=='U') && mLine[mRun+1]=='\"') {
                //qDebug()<<"*d-0-0*";
                mRun+=1;
                procStringStart();
            } else if (mRun+2<mLineSize && mLine[mRun] == 'u' && mLine[mRun+1] == '8' && mLine[mRun+2]=='\"') {
                //qDebug()<<"*e-0-0*";
                mRun+=2;
                procStringStart();
            } else {
                //qDebug()<<"*f-0-0*";
                processChar();
            }
        }
    } while (mTokenId!=TokenId::Null && mRun<=mTokenPos);
    if (mMergeWithNextLine && mRun >= mLineSize && mProcessStage==ProcessStage::Normal) {
        mRange.lastToken = getToken();
    }
    //qDebug()<<"1-1-1";
}

void CppSyntaxer::setLine(int lineNumber, const QString &newLine, size_t lineSeq)
{
    mOrigLine = newLine;
    mLineNumber = lineNumber;
    (void)lineSeq;
    mRun = 0;
    mRange.blockStarted = 0;
    mRange.blockEnded = 0;
    mRange.blockEvents.clear();
    mRange.lineFlags = LineFlagNone;
    mLineBraceOwnOpen = 0;
    mLineParenOwnOpen = 0;
    mLineBracketOwnOpen = 0;
    mLineRawBraceDelta = 0;
    mLineRawBlockDelta = 0;
    mLineRawBracketDelta = 0;
    mLineRawParenDelta = 0;
    mLineHeaderState = 0;
    mLineHeaderParen = 0;

    mRange.hasTrailingSpaces = false;

    mMergeWithNextLine = false;
    mSpacesAfterLastBackSlash = "";
    mLineString = newLine;
    if (mHandleLastBackSlash) {
        int i=newLine.length()-1;
        while (i>=0 && isSpaceChar(newLine[i])) {
            i--;
        }
        if (i>=0 && newLine[i]=='\\') {
            mMergeWithNextLine = true;
            mSpacesAfterLastBackSlash = newLine.mid(i+1);
            mLineString = newLine.left(i);
        }
    }
    bool mergeWithPrevLine = mRange.mergeWithNextLine;
    if (mergeWithPrevLine) {
        mRange.state = mRange.stateBeforeLastToken;
        mLineString = mRange.lastToken + mLineString;
        mPrevLineLastTokenSize = mRange.lastToken.length();
    } else {
        if ((mRange.state == RangeState::rsString)
                || (mRange.state == RangeState::rsStringEscapeSeq)
                || (mRange.state == RangeState::rsRawStringStart)
                || (mRange.state == RangeState::rsChar)
                || (mRange.state == RangeState::rsCppComment)
                || (mRange.state == RangeState::rsCharEscaping)
                || (mRange.state == RangeState::rsDefineRemaining)
                || (mRange.state == RangeState::rsMultiLineDirective) )
            mRange.state=RangeState::rsUnknown;
        mPrevLineLastTokenSize = 0;
    }
    mLineStartRangeState = mRange.state;
    mLineSize = mLineString.size();
    mLine = getNullTerminatedStringData(mLineString);
    mRange.lastToken = "";
    mRange.mergeWithNextLine = mMergeWithNextLine;
    mRange.stateBeforeLastToken = RangeState::rsUnknown;
    mProcessStage = ProcessStage::Normal;
    next();
    if (mergeWithPrevLine) {
        while (mRun <= mPrevLineLastTokenSize && !eol()) {
            next();
        }
    }
}

bool CppSyntaxer::isKeyword(const QString &word)
{
    return Keywords.contains(word) || mCustomTypeKeywords.contains(word);
}

void CppSyntaxer::setState(const PSyntaxState& rangeState)
{
    std::shared_ptr<CppSyntaxState> cppState = std::dynamic_pointer_cast<CppSyntaxState>(rangeState);
    if (!cppState) {
        // no usable predecessor state (e.g. line never parsed): start over
        resetState();
        return;
    }
    mRange = *cppState;
    // current line's left / right parenthesis count should be reset before parsing each line
}

void CppSyntaxer::resetState()
{
    mRange.state = RangeState::rsUnknown;
    mRange.braceLevel = 0;
    mRange.bracketLevel = 0;
    mRange.parenthesisLevel = 0;
    mRange.blockLevel = 0;
    mRange.blockStarted = 0;
    mRange.blockEnded = 0;
    mRange.hasTrailingSpaces = false;
    mRange.lineFlags = LineFlagNone;
    mLineBraceOwnOpen = 0;
    mLineParenOwnOpen = 0;
    mLineBracketOwnOpen = 0;
    mLineRawBraceDelta = 0;
    mLineRawBlockDelta = 0;
    mLineRawBracketDelta = 0;
    mLineRawParenDelta = 0;
    mLineHeaderState = 0;
    mLineHeaderParen = 0;
    mLineStartRangeState = 0;

    mRange.initialDCharSeq = "";
    mRange.inAttribute = false;

    mRange.mergeWithNextLine = false;
    mRange.lastToken = "";
    mRange.stateBeforeLastToken = RangeState::rsUnknown;
}

QString CppSyntaxer::languageName() const
{
    return "cpp";
}

ProgrammingLanguage CppSyntaxer::language() const
{
    return ProgrammingLanguage::CPP;
}

PSyntaxState CppSyntaxer::shiftStateByPrevLevelDelta(const PSyntaxState &oldState,
                                                     const PSyntaxState &prevNewState) const
{
    const auto *oldC = dynamic_cast<const CppSyntaxState *>(oldState.get());
    const auto *prevNewC = dynamic_cast<const CppSyntaxState *>(prevNewState.get());
    if (!oldC || !prevNewC)
        return nullptr;
    // Levels clamp at 0 on lines closing earlier-line brackets: running level may hit the
    // clamp mid-line, so skip linear delta shifting on those lines.
    if (oldC->lineFlags & (LineFlagHasCloseBrace | LineFlagHasCloseParen | LineFlagHasCloseBracket))
        return nullptr;
    if (prevNewC->mergeWithNextLine)
        return nullptr;

    int expectedStart = prevNewC->state;
    switch (expectedStart) {
    case rsString:
    case rsStringEscapeSeq:
    case rsRawStringStart:
    case rsChar:
    case rsCppComment:
    case rsCharEscaping:
    case rsDefineRemaining:
    case rsMultiLineDirective:
        expectedStart = rsUnknown;
        break;
    default:
        break;
    }
    const uint32_t oldPacked = oldC->startRangePacked;
    if (int(expectedStart) != int(oldPacked & 0x3FFFFFFFu)
            || bool(prevNewC->inAttribute) != bool(oldPacked & 0x40000000u))
        return nullptr;
    if (expectedStart == RangeState::rsRawStringNotEscaping
            && prevNewC->initialDCharSeq != oldC->initialDCharSeq)
        return nullptr;

    CppSyntaxStateData shifted(*oldC);
    shifted.braceLevel = std::max(0, prevNewC->braceLevel + oldC->deltaBraceLevel);
    shifted.blockLevel = std::max(0, prevNewC->blockLevel + oldC->deltaBlockLevel);
    shifted.bracketLevel = std::max(0, prevNewC->bracketLevel + oldC->deltaBracketLevel);
    shifted.parenthesisLevel = std::max(0, prevNewC->parenthesisLevel + oldC->deltaParenthesisLevel);
    if (shifted.braceLevel == oldC->braceLevel && shifted.blockLevel == oldC->blockLevel
            && shifted.bracketLevel == oldC->bracketLevel && shifted.parenthesisLevel == oldC->parenthesisLevel)
        return oldState;
    return internSnapshot(shifted);
}

template <typename A, typename B>
static bool sameCoreSyntaxFields(const A &a, const B &b)
{
    return a.state == b.state
            && a.braceLevel == b.braceLevel
            && a.bracketLevel == b.bracketLevel
            && a.parenthesisLevel == b.parenthesisLevel
            && a.blockLevel == b.blockLevel
            && a.blockStarted == b.blockStarted
            && a.blockEnded == b.blockEnded
            && a.blockEvents == b.blockEvents;
}

static bool sameSnapshotFields(const CppSyntaxer::CppSyntaxState &a, const CppSyntaxer::CppSyntaxStateData &b)
{
    return sameCoreSyntaxFields(a, b)
            && a.hasTrailingSpaces == b.hasTrailingSpaces
            && a.lineFlags == b.lineFlags
            && a.initialDCharSeq == b.initialDCharSeq
            && a.lastToken == b.lastToken
            && a.stateBeforeLastToken == b.stateBeforeLastToken
            && a.tokenId == b.tokenId
            && a.inAttribute == b.inAttribute
            && a.mergeWithNextLine == b.mergeWithNextLine
            && a.deltaBraceLevel == b.deltaBraceLevel
            && a.deltaBlockLevel == b.deltaBlockLevel
            && a.deltaBracketLevel == b.deltaBracketLevel
            && a.deltaParenthesisLevel == b.deltaParenthesisLevel
            && a.startRangePacked == b.startRangePacked;
}

static uint64_t snapshotHash(const CppSyntaxer::CppSyntaxStateData &s)
{
    uint64_t h = 0x9e3779b97f4a7c15ULL;
    auto mix = [&h](uint64_t v) { h ^= v + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2); };
    mix(uint32_t(s.state)); mix(uint32_t(s.blockLevel)); mix(uint32_t(s.blockStarted)); mix(uint32_t(s.blockEnded));
    mix(uint32_t(s.braceLevel)); mix(uint32_t(s.bracketLevel)); mix(uint32_t(s.parenthesisLevel));
    mix(s.hasTrailingSpaces ? 1u : 0u); mix(s.lineFlags);
    mix(uint64_t(s.blockEvents.size()));
    for (const BlockDelimiterEvent &e : s.blockEvents) {
        mix(uint32_t(e.ch)); mix(e.started ? 1u : 0u); mix(uint32_t(e.kind));
    }
    mix(uint64_t(qHash(s.initialDCharSeq))); mix(uint64_t(qHash(s.lastToken)));
    mix(uint32_t(s.stateBeforeLastToken)); mix(uint32_t(s.tokenId));
    mix(s.inAttribute ? 1u : 0u); mix(s.mergeWithNextLine ? 1u : 0u);
    mix(uint32_t(s.deltaBraceLevel)); mix(uint32_t(s.deltaBlockLevel));
    mix(uint32_t(s.deltaBracketLevel)); mix(uint32_t(s.deltaParenthesisLevel));
    mix(s.startRangePacked);
    return h;
}

PSyntaxState CppSyntaxer::internSnapshot(const CppSyntaxStateData &tmp) const
{
    const uint64_t h = snapshotHash(tmp);
    auto &bucket = mSnapshotIntern[h];
    for (const std::weak_ptr<SyntaxState> &w : bucket) {
        if (std::shared_ptr<SyntaxState> locked = w.lock()) {
            if (sameSnapshotFields(static_cast<const CppSyntaxState &>(*locked), tmp))
                return locked;
        }
    }
    auto result = std::make_shared<CppSyntaxState>(tmp);
    bucket.push_back(result);
    if (++mInternMissCount % 4096 == 0) {
        for (auto it = mSnapshotIntern.begin(); it != mSnapshotIntern.end();) {
            auto &v = it->second;
            for (auto wit = v.begin(); wit != v.end();) {
                if (wit->expired()) wit = v.erase(wit); else ++wit;
            }
            if (v.empty()) it = mSnapshotIntern.erase(it); else ++it;
        }
    }
    return result;
}

PSyntaxState CppSyntaxer::getState() const
{
    CppSyntaxStateData tmp = mRange;
    tmp.startRangePacked = static_cast<uint32_t>(mLineStartRangeState) | (mRange.inAttribute ? 0x40000000u : 0u);
    tmp.deltaBraceLevel = mLineRawBraceDelta;
    tmp.deltaBlockLevel = mLineRawBlockDelta;
    tmp.deltaBracketLevel = mLineRawBracketDelta;
    tmp.deltaParenthesisLevel = mLineRawParenDelta;
    uint32_t flags = mRange.lineFlags;
    auto isNonCodeBody = [](int st) {
        return st == RangeState::rsAnsiCComment || st == RangeState::rsDocstring
                || st == RangeState::rsRawStringNotEscaping || st == RangeState::rsString
                || st == RangeState::rsStringEscapeSeq || st == RangeState::rsChar;
    };
    if (isNonCodeBody(mLineStartRangeState) && isNonCodeBody(mRange.state))
        flags |= LineFlagPureNonCode;
    if (mLineBraceOwnOpen > 0)
        flags |= LineFlagHasOpenBrace;
    if (mLineParenOwnOpen > 0)
        flags |= LineFlagHasOpenParen;
    if (mLineBracketOwnOpen > 0)
        flags |= LineFlagHasOpenBracket;
    if (mLineHeaderState == 2)
        flags |= LineFlagEndsOpenHeader;
    tmp.lineFlags = flags;
    tmp.tokenId = mTokenId;
    return internSnapshot(tmp);
}

PSyntaxState CppSyntaxer::makeStateFromTokenMeta(int lexState, uint8_t tokenDetail) const
{
    CppSyntaxStateData d;
    d.state = lexState;
    d.tokenId = static_cast<TokenId>(tokenDetail);
    return std::make_shared<CppSyntaxState>(d);
}

bool CppSyntaxer::isIdentChar(const QChar &ch) const
{
    return isCppIdPartChar(ch);
}

bool CppSyntaxer::isIdentStartChar(const QChar &ch) const
{
    return isCppIdStartChar(ch);
}

QSet<QString> CppSyntaxer::keywords() const
{
    QSet<QString> set=Keywords;
    set.unite(mCustomTypeKeywords);
    return set;
}

QString CppSyntaxer::foldString(QString endLine)
{
    if (endLine.trimmed().startsWith("#"))
        return "...";
    return "...}";
}

template <typename A, typename B>
static bool sameCppStateFields(const A &a, const B &b)
{
    return sameCoreSyntaxFields(a, b)
            && a.inAttribute == b.inAttribute
            && a.mergeWithNextLine == b.mergeWithNextLine
            && a.stateBeforeLastToken == b.stateBeforeLastToken
            && a.initialDCharSeq == b.initialDCharSeq
            && a.lastToken == b.lastToken;
}

CppSyntaxer::CppSyntaxStateData::CppSyntaxStateData(const CppSyntaxState &s)
{
    *this = s;
}

CppSyntaxer::CppSyntaxStateData &CppSyntaxer::CppSyntaxStateData::operator=(const CppSyntaxState &s)
{
    SyntaxStateData::operator=(s);
    initialDCharSeq = s.initialDCharSeq;
    lastToken = s.lastToken;
    stateBeforeLastToken = s.stateBeforeLastToken;
    tokenId = s.tokenId;
    inAttribute = s.inAttribute;
    mergeWithNextLine = s.mergeWithNextLine;
    deltaBraceLevel = s.deltaBraceLevel;
    deltaBlockLevel = s.deltaBlockLevel;
    deltaBracketLevel = s.deltaBracketLevel;
    deltaParenthesisLevel = s.deltaParenthesisLevel;
    startRangePacked = s.startRangePacked;
    return *this;
}

CppSyntaxer::CppSyntaxState::CppSyntaxState()
    : CppSyntaxState(CppSyntaxStateData())
{
}

CppSyntaxer::CppSyntaxState::CppSyntaxState(const CppSyntaxStateData &d)
    : SyntaxState(d),
      initialDCharSeq(d.initialDCharSeq),
      lastToken(d.lastToken),
      stateBeforeLastToken(d.stateBeforeLastToken),
      tokenId(d.tokenId),
      inAttribute(d.inAttribute),
      mergeWithNextLine(d.mergeWithNextLine),
      deltaBraceLevel(d.deltaBraceLevel),
      deltaBlockLevel(d.deltaBlockLevel),
      deltaBracketLevel(d.deltaBracketLevel),
      deltaParenthesisLevel(d.deltaParenthesisLevel),
      startRangePacked(d.startRangePacked)
{
}

bool CppSyntaxer::CppSyntaxState::equals(const std::shared_ptr<SyntaxState> &s2) const
{
    const CppSyntaxState *cppS2 = dynamic_cast<const CppSyntaxState *>(s2.get());
    return cppS2 && sameCppStateFields(*this, *cppS2);
}

bool CppSyntaxer::currentStateEquals(const PSyntaxState &other) const
{
    const CppSyntaxState *otherState = dynamic_cast<const CppSyntaxState *>(other.get());
    return otherState && sameCppStateFields(mRange, *otherState);
}

}
