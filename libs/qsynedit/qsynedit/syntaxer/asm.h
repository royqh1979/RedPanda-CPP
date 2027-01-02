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
#ifndef QSYNEDIT_ASM_SYNTAXER_H
#define QSYNEDIT_ASM_SYNTAXER_H

#include "syntaxer.h"
#include <qt_utils/stringviewhashmap.h>

namespace QSynedit {

class ASMSyntaxer : public Syntaxer
{
protected:
    enum class TokenId {
        Comment,
        Identifier,
        Instruction,        // add mov etc
        Directive, // .section .data etc
        Label,
        Register, //EAX EBX etc
        Null,
        BinInteger,
        DecInteger,
        OctInteger,
        HexInteger,
        Space,
        String,
        Symbol,
        PreprocessorDirective,
        Unknown
    };

public:
    explicit ASMSyntaxer();
    ASMSyntaxer(const ASMSyntaxer&)=delete;
    ASMSyntaxer& operator=(const ASMSyntaxer&)=delete;

    const PTokenAttribute &numberAttribute() const;
    const PTokenAttribute &directiveAttribute() const;
    const PTokenAttribute &labelAttribute() const;
    const PTokenAttribute &registerAttribute() const;

    static QMap<QString,QString> Instructions;
    static QSet<QString> InstructionNames;
    static const QSet<QString> Registers;
    static QSet<QString> PrefixedRegisters;

protected:
    const QChar* mLine;
    QString mLineString;
    int mLineNumber;
    int mRun;
    int mStringLen;
    QChar mToIdent;
    int mTokenPos;
    TokenId mTokenID;
    bool mHasTrailingSpaces;
    PTokenAttribute mNumberAttribute;
    PTokenAttribute mHexAttribute;
    PTokenAttribute mOctAttribute;
    PTokenAttribute mDirectiveAttribute;
    PTokenAttribute mRegisterAttribute;
    PTokenAttribute mLabelAttribute;
    PTokenAttribute mPreprocessDirectiveAttribute;

private:
    void procComment();
    void procCR();
    void procGreaterThan();
    void procIdent(QChar prefix);
    void procLF();
    void proceLowerThan();
    void procNumber();
    void procNumberType();
    void procSingleQuoteString();
    void procSlash();
    void procSpace();
    void procString();
    void procSymbol();
    void procUnknown();
    static void initData();
    TokenId getIdentType(const QString& ident,  QChar nextChar);
protected:
    static const QStringViewHashMap<char> &instructionKeywords();
    static const QStringViewHashMap<char> &plainRegisterKeywords();
    static const QStringViewHashMap<char> &prefixedRegisterKeywords();
    virtual bool isCommentStartChar(QChar ch);
    virtual bool isRegister(const QString &ident) const;
    virtual void procNull();
    virtual bool isDirective(const QString& ident);
    virtual bool isPreprocessDirective(const QString& ident);
    virtual void handleDirective(int line, const QString& directive);
    virtual void handleIdent(int line, const QString& ident);
    // SynHighlighter interface
public:
    bool eol() const override;

    QString languageName() const override;
    ProgrammingLanguage language() const override;
    QString getToken() const override;
    int getTokenLen() const override { return mRun - mTokenPos; }
    const PTokenAttribute &getTokenAttribute() const override;
    TokenType getTokenType() const override;
    int getTokenPos() override;
    void next() override;
    void setLine(int lineNumber, const QString &newLine, size_t lineSeq) override;

    bool isCommentNotFinished(const PSyntaxState &state) const override;
    bool isStringNotFinished(const PSyntaxState &state) const override;
    PSyntaxState getState() const override;
    bool currentStateEquals(const PSyntaxState &other) const override { SyntaxStateData d; d.hasTrailingSpaces = mHasTrailingSpaces; SyntaxState s(d); return s.equals(other); }
    void setState(const PSyntaxState& rangeState) override;
    void resetState() override;

    bool supportFolding() const override;
    bool needsLineState() const override;
    QSet<QString> keywords() const override;

    QString lineCommentSymbol() const override;
    QString blockCommentBeginSymbol() const override;
    QString blockCommentEndSymbol() const override;
    const PTokenAttribute &preprocessDirectiveAttribute() const;
    const PTokenAttribute &hexAttribute() const;
    const PTokenAttribute &octAttribute() const;
    virtual PSyntaxer createInstance() const override;
};

}

#endif // QSYNEDIT_ASM_SYNTAXER_H
