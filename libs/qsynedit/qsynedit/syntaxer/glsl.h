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
#ifndef QSYNEDIT_GLSL_SYNTAXER_H
#define QSYNEDIT_GLSL_SYNTAXER_H
#include "syntaxer.h"
#include <QSet>

namespace QSynedit {

class GLSLSyntaxer: public Syntaxer
{
    enum class TokenId {
        Comment,
        Directive,
        Identifier,
        Key,
        Null,
        Number,
        Space,
        String,
        StringEscapeSeq,
        Symbol,
        Unknown,
        Char,
        Float,
        Hex,
        HexFloat,
        Octal,
        RawString
    };

    enum RangeState {
        rsUnknown, rsAnsiC, rsDirective, rsDirectiveComment, rsString,
        rsMultiLineString, rsMultiLineDirective, rsCppComment,
        rsStringEscapeSeq, rsMultiLineStringEscapeSeq,
        rsRawString, rsSpace,rsRawStringEscaping,rsRawStringNotEscaping,rsChar,
        rsCppCommentEnded
    };

public:
    explicit GLSLSyntaxer();
    GLSLSyntaxer(const GLSLSyntaxer&)=delete;
    GLSLSyntaxer& operator=(const GLSLSyntaxer&)=delete;

    const PTokenAttribute &preprocessorAttribute() const;

    const PTokenAttribute &invalidAttribute() const;

    const PTokenAttribute &numberAttribute() const;

    const PTokenAttribute &floatAttribute() const;

    const PTokenAttribute &hexAttribute() const;

    const PTokenAttribute &octAttribute() const;

    const PTokenAttribute &stringEscapeSequenceAttribute() const;

    const PTokenAttribute &charAttribute() const;

    const PTokenAttribute &variableAttribute() const;

    const PTokenAttribute &functionAttribute() const;

    const PTokenAttribute &classAttribute() const;

    const PTokenAttribute &globalVarAttribute() const;

    const PTokenAttribute &localVarAttribute() const;

    static const QSet<QString> Keywords;

    TokenId getTokenId();
private:
    void andSymbolProc();
    void ansiCppProc();
    void ansiCProc();
    void asciiCharProc();
    void atSymbolProc();
    void braceCloseProc();
    void braceOpenProc();
    void colonProc();
    void commaProc();
    void directiveProc();
    void directiveEndProc();
    void equalProc();
    void greaterProc();
    void identProc();
    void lowerProc();
    void minusProc();
    void modSymbolProc();
    void notSymbolProc();
    void nullProc();
    void numberProc();
    void orSymbolProc();
    void plusProc();
    void pointProc();
    void questionProc();
    void rawStringProc();
    void roundCloseProc();
    void roundOpenProc();
    void semiColonProc();
    void slashProc();
    void spaceProc();
    void squareCloseProc();
    void squareOpenProc();
    void starProc();
    void stringEndProc();
    void stringEscapeSeqProc();
    void stringProc();
    void stringStartProc();
    void tildeProc();
    void unknownProc();
    void xorSymbolProc();
    void processChar();
    void popIndents(IndentType indentType);
    void pushIndents(IndentType indentType, size_t lineSeq);

private:
    SyntaxState mRange;
//    SynRangeState mSpaceRange;
    QString mLineString;
    const QChar* mLine;
    int mLineSize;
    size_t mLineSeq;
    int mRun;
    int mStringLen;
    int mToIdent;
    int mTokenPos;
    TokenId mTokenId;
    int mLineNumber;
    int mLeftBraces;
    int mRightBraces;

    PTokenAttribute mPreprocessorAttribute;
    PTokenAttribute mInvalidAttribute;
    PTokenAttribute mNumberAttribute;
    PTokenAttribute mFloatAttribute;
    PTokenAttribute mHexAttribute;
    PTokenAttribute mOctAttribute;
    PTokenAttribute mStringEscapeSequenceAttribute;
    PTokenAttribute mCharAttribute;
    PTokenAttribute mVariableAttribute;
    PTokenAttribute mFunctionAttribute;
    PTokenAttribute mClassAttribute;
    PTokenAttribute mGlobalVarAttribute;
    PTokenAttribute mLocalVarAttribute;

    // SynHighligterBase interface
public:
    bool isCommentNotFinished(const PSyntaxState &state) const override;
    bool isStringNotFinished(const PSyntaxState &state) const override;
    bool eol() const override;
    QString getToken() const override;
    int getTokenLen() const override { return mRun - mTokenPos; }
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
    bool currentStateEquals(const PSyntaxState &other) const override { return other && mRange.equalsFields(*other); }
    QSet<QString> keywords() const override;
    bool supportBraceLevel() const override;
    QString lineCommentSymbol() const override;
    QString blockCommentBeginSymbol() const override;
    QString blockCommentEndSymbol() const override;
    bool supportFolding() const override;
    bool needsLineState() const override;
    virtual PSyntaxer createInstance() const override;

protected:
    int currentSyntaxStateValue() const override { return mRange.state; }
    int currentBracketNestingSum() const override {
        return mRange.bracketLevel + mRange.braceLevel + mRange.parenthesisLevel;
    }
};

}
#endif // QSYNEDIT_GLSL_SYNTAXER_H
