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
#ifndef QSYNEDIT_SYNTAXER_H
#define QSYNEDIT_SYNTAXER_H

#include <QColor>
#include <QObject>
#include <memory>
#include <QMap>
#include <QSet>
#include <QVector>
#include <QVariant>
#include <cstdint>
#include "../types.h"

namespace QSynedit {

enum class IndentType {
    Brace,
    Parenthesis,
    Bracket,
    Statement,
    Block,
    None
};

enum class IndentKeyword : uint8_t {
    None = 0, If, For, Try, Catch, Else, While, Do
};

QString indentKeywordToString(IndentKeyword keyword);

struct IndentInfo {
    size_t lineSeq = 0;
    IndentType type = IndentType::None;
    IndentKeyword keyword = IndentKeyword::None;
    bool operator==(const IndentInfo &i2) const {
        return lineSeq == i2.lineSeq && type == i2.type && keyword == i2.keyword;
    }
    bool operator!=(const IndentInfo &i2) const { return !(*this == i2); }
};

struct BlockDelimiterEvent {
    int ch;
    bool started;
    CodeBlockKind kind = CodeBlockKind::Code;
    bool operator==(const BlockDelimiterEvent &other) const {
        return ch == other.ch && started == other.started && kind == other.kind;
    }
};

struct SyntaxState {
    QVector<BlockDelimiterEvent> blockEvents; // needed by block folding
    QVector<IndentInfo> indents; // indents stack (needed by auto indent)
    IndentInfo lastUnindent;
    int state;  // current syntax parsing state
    int blockLevel; // needed by block folding
    int blockStarted;  // needed by block folding
    int blockEnded;    // needed by block folding;
    int braceLevel; // current braces embedding level (needed by rainbow color)
    int bracketLevel; // current brackets embedding level (needed by rainbow color)
    int parenthesisLevel; // current parenthesis embedding level (needed by rainbow color)
    bool hasTrailingSpaces;

    bool equalsFields(const SyntaxState &o) const;
    virtual bool equals(const std::shared_ptr<SyntaxState>& s2) const;
    IndentInfo getLastIndent();
    IndentType getLastIndentType();
    SyntaxState();
};

using PSyntaxState = std::shared_ptr<SyntaxState>;

enum class TokenType {
    Default,
    Comment, // any comment
    Space,
    String,   // part of a string literal: "this is a string"
    Character, // part of a character literal: 'c', '\n'
    Number, // a number literal: 234, 0xff
    Identifier,
    Keyword,
    Symbol, // "{", "+", "*", etc.
    Preprocessor,    //generic Preprocessor
    Error,
    Embeded  //language embeded in others
    };

enum class LineTokenKind : uint8_t {
    None = 0,
    LParen, RParen, LBracket, RBracket, LBrace, RBrace,
    Semicolon, Colon, Comma,
    If, Else, For, While, Do, Try, Catch
};

struct TokenScanMeta {
    int attrSlot = -1;
    TokenType tokenType = TokenType::Default;
    int lexState = 0;
    uint8_t tokenDetail = 0;
    int bracketNestingSum = 0;
    uint8_t kind = 0;
};

class TokenAttribute {
public:
    explicit TokenAttribute(const QString& name);
    TokenAttribute(const TokenAttribute&)=delete;
    TokenAttribute& operator=(const TokenAttribute&)=delete;

    QString name() const { return mName; }

    FontStyles styles() const { return mStyles; }
    void setStyles(const FontStyles &styles) {
        if (mStyles!=styles) {
            mStyles = styles;
        }
    }

    // copy the color/style values from another attribute of the same name
    // (used when cloning a syntaxer: the clone's own attribute objects
    // receive the source's values, so nothing is shared across threads)
    void copyFrom(const TokenAttribute &other) {
        mForeground = other.mForeground;
        mBackground = other.mBackground;
        mStyles = other.mStyles;
    }

    const QColor &foreground() const { return mForeground; }
    void setForeground(const QColor &color) { mForeground = color; }

    const QColor &background() const { return mBackground; }
    void setBackground(const QColor &background) { mBackground = background; }

private:
    QColor mForeground;
    QColor mBackground;
    QString mName;
    FontStyles mStyles;
};

using PTokenAttribute = std::shared_ptr<TokenAttribute> ;

class Syntaxer {
public:
    explicit Syntaxer();
    Syntaxer(const Syntaxer&)=delete;
    Syntaxer& operator=(const Syntaxer&)=delete;

    QMap<QString, PTokenAttribute> attributes() const { return mAttributes; }

    const QSet<QChar>& wordBreakChars() const { return mWordBreakChars; }

    const PTokenAttribute& identifierAttribute() const { return mIdentifierAttribute; }

    const PTokenAttribute& keywordAttribute() const { return mKeywordAttribute; }

    const PTokenAttribute& commentAttribute() const { return mCommentAttribute; }

    const PTokenAttribute& stringAttribute() const { return mStringAttribute; }

    const PTokenAttribute& whitespaceAttribute() const { return mWhitespaceAttribute; }

    const PTokenAttribute& symbolAttribute() const { return mSymbolAttribute; }

    virtual bool isIdentChar(const QChar& ch) const;
    virtual bool isIdentStartChar(const QChar& ch) const;

    virtual bool isCommentNotFinished(const PSyntaxState &state) const = 0;
    virtual bool isStringNotFinished(const PSyntaxState &state) const = 0;
    virtual bool isDocstringNotFinished(const PSyntaxState &/* state */) const { return false; }
    virtual bool eol() const = 0;
    virtual PSyntaxState getState() const = 0;
    virtual QString getToken() const=0;
    virtual int getTokenLen() const { return getToken().length(); }
    virtual const PTokenAttribute &getTokenAttribute() const=0;
    virtual TokenType getTokenType() const { return TokenType::Default; }
    virtual int getTokenPos() = 0;
    virtual bool isKeyword(const QString& word);
    virtual void next() = 0;
    virtual void nextToEol();
    virtual void setState(const PSyntaxState& rangeState) = 0;
    virtual void setLine(int lineNumber, const QString& newLine, size_t lineSeq) = 0;
    virtual void resetState() = 0;
    virtual QSet<QString> keywords() const;
    QSet<QString> keywords(const QString& prefix) const;
    virtual QMap<QString,QSet<QString>> scopedKeywords() const;

    virtual QString languageName() const = 0 ;
    virtual ProgrammingLanguage language() const = 0 ;

    virtual QString foldString(QString startLine);

    virtual bool supportBraceLevel() const;
    virtual bool isSpaceChar(const QChar& ch) const;
    virtual bool isWordBreakChar(const QChar& ch) const;
    virtual PTokenAttribute getAttribute(const QString& name) const;
    virtual QString lineCommentSymbol() const;
    virtual QString blockCommentBeginSymbol() const;
    virtual QString blockCommentEndSymbol() const;

    virtual bool supportFolding() const = 0;
    virtual bool needsLineState() const = 0;

    // a fresh instance of the same language with ALL configuration copied
    // (attribute color/style values, word-break chars, subclass options);
    // transient parse state is not copied
    virtual std::shared_ptr<Syntaxer> createInstance() const = 0;

    const PTokenAttribute &attributeForSlot(int slot) const;
    bool hasAttributeSlot(int slot) const { return slot >= 0 && slot < mAttributeSlots.size(); }
    TokenScanMeta currentTokenScanMeta() const;
    virtual bool currentStateEquals(const PSyntaxState &other) const;
    virtual PSyntaxState makeStateFromTokenMeta(int lexState, uint8_t tokenDetail) const;


protected:
    PTokenAttribute mCommentAttribute;
    PTokenAttribute mIdentifierAttribute;
    PTokenAttribute mKeywordAttribute;
    PTokenAttribute mStringAttribute;
    PTokenAttribute mWhitespaceAttribute;
    PTokenAttribute mSymbolAttribute;

    void addAttribute(PTokenAttribute attribute) {
        auto it = mAttributes.constFind(attribute->name());
        if (it == mAttributes.constEnd()) {
            mAttributeSlots.append(attribute);
        } else {
            const TokenAttribute *oldPtr = it.value().get();
            for (int i = 0; i < mAttributeSlots.size(); ++i) {
                if (mAttributeSlots.at(i).get() == oldPtr) {
                    mAttributeSlots[i] = attribute;
                    break;
                }
            }
        }
        mAttributes[attribute->name()]=attribute;
    }
    void clearAttributes() { mAttributes.clear(); mAttributeSlots.clear(); }
    int slotForAttribute(const PTokenAttribute &attr) const;

    virtual int currentSyntaxStateValue() const { return 0; }
    virtual uint8_t currentTokenDetailByte() const { return 0; }
    virtual uint8_t currentLineTokenKindByte() const { return 0; }
    virtual int currentBracketNestingSum() const { return 0; }
    virtual int attributesCount() const { return mAttributes.size(); }
    // copy attribute values + word-break chars into the target's own
    // attribute objects (nothing is shared); for subclasses' createInstance
    void copySettingsTo(Syntaxer *target) const;

private:
    QMap<QString,PTokenAttribute> mAttributes;
    QSet<QChar> mWordBreakChars;
    QVector<PTokenAttribute> mAttributeSlots;
    PTokenAttribute mNullAttribute;
};

using PSyntaxer = std::shared_ptr<Syntaxer>;
using PConstSyntaxer = std::shared_ptr<const Syntaxer>;
using SyntaxerList = QVector<PSyntaxer>;
}
#endif // QSYNEDIT_SYNTAXER_H
