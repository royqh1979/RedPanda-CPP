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

enum class IndentKeyword : uint8_t {
    None = 0, If, For, Try, Catch, Else, While, Do
};

QString indentKeywordToString(IndentKeyword keyword);

struct BlockDelimiterEvent {
    int ch;
    bool started;
    CodeBlockKind kind = CodeBlockKind::Code;
    bool operator==(const BlockDelimiterEvent &other) const {
        return ch == other.ch && started == other.started && kind == other.kind;
    }
};

enum LineStateFlagBits : uint32_t {
    LineFlagNone = 0,
    LineFlagPureNonCode = 1u << 0,   // whole line is inside comment or string/raw-string body
    LineFlagHasOpenBrace = 1u << 1,  // a '{' opened on this line is still unclosed at line end
    LineFlagHasCloseBrace = 1u << 2, // a '}' on this line closes a '{' opened on an earlier line
    LineFlagHasOpenParen = 1u << 3,  // a '(' opened on this line is still unclosed at line end
    LineFlagHasCloseParen = 1u << 4, // a ')' on this line closes a '(' opened on an earlier line
    LineFlagHasOpenBracket = 1u << 5,  // a '[' opened on this line is still unclosed at line end
    LineFlagHasCloseBracket = 1u << 6, // a ']' on this line closes a '[' opened on an earlier line
    LineFlagEndsOpenHeader = 1u << 7,  // line ends with a control header expecting body on next line
    LineFlagHasIfKw = 1u << 8,         // line has a code 'if' keyword (not in comment/string/macro)
    LineFlagHasElseKw = 1u << 9        // line has a code 'else' keyword (not in comment/string/macro)
};

struct SyntaxState;

// Mutable per-syntaxer working state during line scanning; never shared across lines.
struct SyntaxStateData {
    QVector<BlockDelimiterEvent> blockEvents;
    int state = 0;
    int blockLevel = 0;
    int blockStarted = 0;
    int blockEnded = 0;
    int braceLevel = 0;
    int bracketLevel = 0;
    int parenthesisLevel = 0;
    bool hasTrailingSpaces = false;
    uint32_t lineFlags = 0;

    SyntaxStateData() = default;
    bool equalsFields(const SyntaxState &o) const;
    explicit SyntaxStateData(const SyntaxState &s);
    SyntaxStateData &operator=(const SyntaxState &s);
};

// Immutable end-of-line snapshot; const fields make sharing across lines safe.
struct SyntaxState {
    const QVector<BlockDelimiterEvent> blockEvents; // needed by block folding
    const int state;  // current syntax parsing state
    const int blockLevel; // needed by block folding
    const int blockStarted;  // needed by block folding
    const int blockEnded;    // needed by block folding;
    const int braceLevel; // current braces embedding level (needed by rainbow color)
    const int bracketLevel; // current brackets embedding level (needed by rainbow color)
    const int parenthesisLevel; // current parenthesis embedding level (needed by rainbow color)
    const bool hasTrailingSpaces;
    const uint32_t lineFlags;

    SyntaxState();
    explicit SyntaxState(const SyntaxStateData &d);
    virtual ~SyntaxState() = default;
    bool equalsFields(const SyntaxState &o) const;
    virtual bool equals(const std::shared_ptr<SyntaxState>& s2) const;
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
    // Copy attribute values + word-break chars into target's own attributes
    // (nothing is shared); also used to reuse a scan instance across calls.
    virtual void copySettingsTo(Syntaxer *target) const;

    const PTokenAttribute &attributeForSlot(int slot) const;
    bool hasAttributeSlot(int slot) const { return slot >= 0 && slot < mAttributeSlots.size(); }
    TokenScanMeta currentTokenScanMeta() const;
    virtual TokenScanMeta currentCacheTokenMeta(int &outPos, int &outLen);
    uint8_t currentLineTokenKind() const { return currentLineTokenKindByte(); }
    virtual bool currentStateEquals(const PSyntaxState &other) const;
    // Optional cascade shortcut: compute line's new state from prev line's latest end state
    // and this line's stored entry state without scanning its text. Returns oldState itself
    // when converged, or nullptr when a real scan is required. Default: nullptr.
    virtual PSyntaxState shiftStateByPrevLevelDelta(const PSyntaxState &oldState,
                                                     const PSyntaxState &prevNewState) const { return nullptr; }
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
        resetSlotCache();
    }
    void clearAttributes() { mAttributes.clear(); mAttributeSlots.clear(); resetSlotCache(); }
    int slotForAttribute(const PTokenAttribute &attr) const;

    virtual int currentSyntaxStateValue() const { return 0; }
    virtual uint8_t currentTokenDetailByte() const { return 0; }
    virtual uint8_t currentLineTokenKindByte() const { return 0; }
    virtual int currentBracketNestingSum() const { return 0; }
    virtual int attributesCount() const { return mAttributes.size(); }

private:
    QMap<QString,PTokenAttribute> mAttributes;
    QSet<QChar> mWordBreakChars;
    QVector<PTokenAttribute> mAttributeSlots;
    PTokenAttribute mNullAttribute;
    mutable const void *mSlotCachePtr[4] = {nullptr, nullptr, nullptr, nullptr};
    mutable int mSlotCacheVal[4] = {-1, -1, -1, -1};
    void resetSlotCache() {
        for (int i = 0; i < 4; ++i) { mSlotCachePtr[i] = nullptr; mSlotCacheVal[i] = -1; }
    }
};

using PSyntaxer = std::shared_ptr<Syntaxer>;
using PConstSyntaxer = std::shared_ptr<const Syntaxer>;
using SyntaxerList = QVector<PSyntaxer>;
}
#endif // QSYNEDIT_SYNTAXER_H
