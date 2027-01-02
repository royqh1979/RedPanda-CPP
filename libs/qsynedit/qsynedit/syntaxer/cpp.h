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
#ifndef QSYNEDIT_CPP_SYNTAXER_H
#define QSYNEDIT_CPP_SYNTAXER_H
#include "syntaxer.h"
#include "qt_utils/stringviewhashmap.h"
#include <QSet>
#include <unordered_map>
#include <vector>

namespace QSynedit {

class CppSyntaxer: public Syntaxer
{
public:

    enum class ProcessStage {
        Normal,
        LastBackSlash,
        SpacesAfterLastSlash,
    };

    enum class TokenId {
        Comment,
        Directive,
        Identifier,
        Keyword,
        Null,
        BinInteger,
        DecInteger,
        OctInteger,
        HexInteger,
        Space,
        String,
        StringEscapeSeq,
        StringFormatSpecifier,
        Symbol,
        Unknown,
        Char,
        Float,
        HexFloat,
        RawStringStart,
        RawStringNotEscaping,
        RawStringEnd,
        LastBackSlash,
        SpaceAfterBackSlash
    };

    enum RangeState {
        rsUnknown, rsAnsiCComment, rsDirective, rsDirectiveComment,
        rsString,
        rsMultiLineDirective, rsCppComment,
        rsDocstring,
        rsStringEscapeSeq,
        rsRawStringStart, rsSpace,rsRawStringNotEscaping,
        rsChar, rsCharEscaping,
        rsDefineIdentifier, rsDefineRemaining,
    };


    struct CppSyntaxState;

    struct CppSyntaxStateData : SyntaxStateData {
        QString initialDCharSeq;
        QString lastToken;
        RangeState stateBeforeLastToken = rsUnknown;
        TokenId tokenId = TokenId::Null;
        bool inAttribute = false;
        bool mergeWithNextLine = false;
        int deltaBraceLevel = 0;
        int deltaBlockLevel = 0;
        int deltaBracketLevel = 0;
        int deltaParenthesisLevel = 0;
        uint32_t startRangePacked = 0;

        CppSyntaxStateData() = default;
        explicit CppSyntaxStateData(const CppSyntaxState &s);
        CppSyntaxStateData &operator=(const CppSyntaxState &s);
    };

    // Immutable C++ end-of-line snapshot shared via interning.
    struct CppSyntaxState: SyntaxState {
        const QString initialDCharSeq;
        const QString lastToken;
        const RangeState stateBeforeLastToken;
        const TokenId tokenId;
        const bool inAttribute;
        const bool mergeWithNextLine;
        // Raw per-line level deltas (+1 per open, -1 per close on this line); new end level on
        // a cascade line = prev line's end level + this delta. Entry range state for reuse check.
        const int deltaBraceLevel;
        const int deltaBlockLevel;
        const int deltaBracketLevel;
        const int deltaParenthesisLevel;
        const uint32_t startRangePacked;

        CppSyntaxState();
        explicit CppSyntaxState(const CppSyntaxStateData &d);
        bool equals(const std::shared_ptr<SyntaxState>& s2) const override;
    };

    using PCppSyntaxState = std::shared_ptr<CppSyntaxState>;

    explicit CppSyntaxer();
    CppSyntaxer(const CppSyntaxer&)=delete;
    CppSyntaxer operator=(const CppSyntaxer&)=delete;

    const PTokenAttribute &preprocessorAttribute() const { return mPreprocessorAttribute; }

    const PTokenAttribute &invalidAttribute() const { return mInvalidAttribute; }

    const PTokenAttribute &numberAttribute() const { return mNumberAttribute; }

    const PTokenAttribute &floatAttribute() const { return mFloatAttribute; }

    const PTokenAttribute &hexAttribute() const { return mHexAttribute; }

    const PTokenAttribute &octAttribute() const { return mOctAttribute; }

    const PTokenAttribute &binAttribute() const { return mOctAttribute; }

    const PTokenAttribute &stringEscapeSequenceAttribute() const { return mStringEscapeSequenceAttribute; }

    const PTokenAttribute &stringFormatSpecifierAttribute() const { return mStringFormatSpecifierAttribute; }

    const PTokenAttribute &charAttribute() const { return mCharAttribute; }

    const PTokenAttribute &variableAttribute() const { return mVariableAttribute; }

    const PTokenAttribute &functionAttribute() const { return mFunctionAttribute; }

    const PTokenAttribute &classAttribute() const { return mClassAttribute; }

    const PTokenAttribute &globalVarAttribute() const { return mGlobalVarAttribute; }

    const PTokenAttribute &localVarAttribute() const { return mLocalVarAttribute; }

    static const QSet<QString> Keywords;

    static const QSet<QString> ValidIntegerSuffixes;

    static const QSet<QString> StandardAttributes;

    bool isBlockCommentNotFinished(const PSyntaxState &state) const {
        return state->state == RangeState::rsAnsiCComment
                || state->state == RangeState::rsDirectiveComment
                || state->state == RangeState::rsDocstring;}
    bool isRawStringStart(const PSyntaxState &state) const { return state->state == RangeState::rsRawStringStart || std::dynamic_pointer_cast<CppSyntaxState>(state)->tokenId== TokenId::RawStringStart; }
    bool isRawStringNoEscape(const PSyntaxState &state) const { return state->state == RangeState::rsRawStringNotEscaping && !isRawStringStart(state); }
    bool isRawStringEnd(const PSyntaxState &state) const { return std::dynamic_pointer_cast<CppSyntaxState>(state)->tokenId == TokenId::RawStringEnd; }
    bool isCharNotFinished(const PSyntaxState &state) const { return state->state == RangeState::rsChar || state->state == RangeState::rsCharEscaping; }
    bool isCharEscaping(const PSyntaxState &state) const { return state->state == RangeState::rsCharEscaping; }
    bool isStringEscaping(const PSyntaxState &state) const { return state->state == RangeState::rsStringEscapeSeq; }
    bool mergeWithNextLine(const PSyntaxState &state) const { return std::dynamic_pointer_cast<CppSyntaxState>(state)->mergeWithNextLine; }

    TokenId getTokenId() { return mTokenId; }
private:
    void procAndSymbol();
    void procCppStyleComment();
    void procDocstring();
    void procAnsiCStyleComment();
    void procAsciiChar();
    void procBraceClose();
    void procBraceOpen();
    void procColon();
    void procComma();
    void procDirective();
    void procDefineIdent();
    void procDefineRemaining();
    void procDirectiveEnd();
    void procEqual();
    void procGreater();
    void procIdentifier();
    void procLower();
    void procMinus();
    void procMod();
    void procNot();
    void procNull();
    void procNumber(bool isFloat=false);
    void procDecNumber();
    void procHexNumber();
    void procOctNumber();
    void procBinNumber();
    void procNumberSuffix();
    void procIntegerSuffix();
    void procFloatSuffix();

    void procOr();
    void procPlus();
    void procPoint();
    void procQuestion();
    void procRawString();
    void procRoundClose();
    void procRoundOpen();
    void procSemiColon();
    void procSlash();
    void procBackSlash();
    void procSpace();
    void procSquareClose();
    void procSquareOpen();
    void procStar();
//    void stringEndProc();
    void procStringEscapeSeq();
    void procString();
    void procStringStart();
    int stringFormatSpecifierEnd(int start) const;
    void procTilde();
    void procUnknown();
    void procXor();
    void processChar();

    bool isValidDChar(const QChar& ch);

private:
    CppSyntaxStateData mRange;
    mutable std::unordered_map<uint64_t, std::vector<std::weak_ptr<SyntaxState>>> mSnapshotIntern;
    mutable int mInternMissCount = 0;
    PSyntaxState internSnapshot(const CppSyntaxStateData &tmp) const;
    QString mLineString;
    const QChar *mLine = nullptr;
    int mLineSize;

    int mPrevLineLastTokenSize;
    QString mOrigLine;
    bool mMergeWithNextLine;
    QString mSpacesAfterLastBackSlash;
    ProcessStage mProcessStage;

    int mRun;
    int mStringLen;
    int mToIdent;
    int mTokenPos;
    TokenId mTokenId;
    int mLineNumber;
    int mLeftBraces;
    int mRightBraces;

    bool mHandleLastBackSlash;

    uint8_t mKeywordLineKindByte = 0;
    static constexpr int kTokenIdTableSize = static_cast<int>(TokenId::SpaceAfterBackSlash) + 1;
    int mCacheAttrSlot[kTokenIdTableSize];
    uint8_t mCacheTokenType[kTokenIdTableSize];
    int mLineStartRangeState = 0;
    int mLineBraceOwnOpen = 0;
    int mLineParenOwnOpen = 0;
    int mLineBracketOwnOpen = 0;
    int mLineRawBraceDelta = 0;
    int mLineRawBlockDelta = 0;
    int mLineRawBracketDelta = 0;
    int mLineRawParenDelta = 0;
    int mLineHeaderState = 0;
    int mLineHeaderParen = 0;

    QSet<QString> mCustomTypeKeywords;
    QStringViewHashMap<char> mCustomKeywordIndex;

    PTokenAttribute mPreprocessorAttribute;
    PTokenAttribute mInvalidAttribute;
    PTokenAttribute mNumberAttribute;
    PTokenAttribute mFloatAttribute;
    PTokenAttribute mHexAttribute;
    PTokenAttribute mOctAttribute;
    PTokenAttribute mStringEscapeSequenceAttribute;
    PTokenAttribute mStringFormatSpecifierAttribute;
    PTokenAttribute mCharAttribute;
    PTokenAttribute mVariableAttribute;
    PTokenAttribute mFunctionAttribute;
    PTokenAttribute mClassAttribute;
    PTokenAttribute mGlobalVarAttribute;
    PTokenAttribute mLocalVarAttribute;

    // Syntaxer interface
public:
    bool isCommentNotFinished(const PSyntaxState &state) const override;
    bool isStringNotFinished(const PSyntaxState &state) const override;
    bool isDocstringNotFinished(const PSyntaxState &state) const override;
    bool eol() const override;
    QString getToken() const override;
    int getTokenLen() const override;
    const PTokenAttribute &getTokenAttribute() const override;
    TokenType getTokenType() const override;
    int getTokenPos() override;
    void next() override;
    void setLine(int lineNumber, const QString &newLine, size_t lineSeq) override;
    bool isKeyword(const QString &word) override;
    void setState(const PSyntaxState& rangeState) override;
    void resetState() override;

    QString languageName() const override;
    ProgrammingLanguage language() const override;

    PSyntaxState getState() const override;
    PSyntaxState shiftStateByPrevLevelDelta(const PSyntaxState &oldState,
                                             const PSyntaxState &prevNewState) const override;
    bool isIdentChar(const QChar &ch) const override;
    bool isIdentStartChar(const QChar &ch) const override;
    QSet<QString> keywords() const override;
    QString foldString(QString startLine) override;
    const QSet<QString> &customTypeKeywords() const;
    void setCustomTypeKeywords(const QSet<QString> &newCustomTypeKeywords);

    bool supportBraceLevel() const override;

    QString lineCommentSymbol() const override;
    QString blockCommentBeginSymbol() const override;
    QString blockCommentEndSymbol() const override;
    virtual bool supportFolding() const override;
    virtual bool needsLineState() const override;
    bool handleLastBackSlash() const;
    void setHandleLastBackSlash(bool newHandleLastBackSlash);
    bool isSpaceChar(const QChar& ch) const override { return ch == ' ' || ch == '\t'; }
    void copySettingsTo(Syntaxer *target) const override;
    virtual PSyntaxer createInstance() const override;
    PSyntaxState makeStateFromTokenMeta(int lexState, uint8_t tokenDetail) const override;
    TokenScanMeta currentCacheTokenMeta(int &outPos, int &outLen) override;
    bool currentStateEquals(const PSyntaxState &other) const override;

protected:
    int currentSyntaxStateValue() const override { return mRange.state; }
    uint8_t currentTokenDetailByte() const override { return static_cast<uint8_t>(mTokenId); }
    uint8_t currentLineTokenKindByte() const override;
    uint8_t computeLineTokenKind(int len) const;
    int currentBracketNestingSum() const override {
        return mRange.bracketLevel + mRange.braceLevel + mRange.parenthesisLevel;
    }
};

}

#endif // QSYNEDIT_CPP_SYNTAXER_H
