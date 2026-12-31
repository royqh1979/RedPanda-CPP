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
#include "syntaxer.h"
#include "../constants.h"

namespace QSynedit {
Syntaxer::Syntaxer() :
    mWordBreakChars{ WordBreakChars }
{
    mCommentAttribute = std::make_shared<TokenAttribute>(SYNS_AttrComment);
    addAttribute(mCommentAttribute);
    mIdentifierAttribute = std::make_shared<TokenAttribute>(SYNS_AttrIdentifier);
    addAttribute(mIdentifierAttribute);
    mKeywordAttribute = std::make_shared<TokenAttribute>(SYNS_AttrReservedWord);
    addAttribute(mKeywordAttribute);
    mStringAttribute = std::make_shared<TokenAttribute>(SYNS_AttrString);
    addAttribute(mStringAttribute);
    mWhitespaceAttribute = std::make_shared<TokenAttribute>(SYNS_AttrSpace);
    addAttribute(mWhitespaceAttribute);
    mSymbolAttribute = std::make_shared<TokenAttribute>(SYNS_AttrSymbol);
    addAttribute(mSymbolAttribute);
}

bool Syntaxer::isKeyword(const QString &)
{
    return false;
}

void Syntaxer::nextToEol()
{
    while (!eol())
        next();
}

QSet<QString> Syntaxer::keywords() const
{
    return QSet<QString>();
}

QSet<QString> Syntaxer::keywords(const QString &prefix) const
{
    QSet<QString> result;
    foreach(const QString& w, keywords()) {
        if (w.startsWith(prefix))
            result.insert(w);
    }
    return result;
}

QMap<QString, QSet<QString> > Syntaxer::scopedKeywords() const
{
    return QMap<QString, QSet<QString> >();
}

QString Syntaxer::foldString(QString /*startLine*/)
{
    return " ... }";
}

bool Syntaxer::supportBraceLevel() const
{
    return false;
}

bool Syntaxer::isSpaceChar(const QChar &ch) const
{
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch.isSpace();
}

bool Syntaxer::isWordBreakChar(const QChar &ch) const
{
    switch (ch.unicode()) {
    case '.':
    case ',':
    case ';':
    case ':':
    case '"':
    case '\'':
    case '!':
    case '?':
    case '[':
    case ']':
    case '(':
    case ')':
    case '{':
    case '}':
    case '<':
    case '>':
    case '^':
    case '|':
    case '&':
    case '-':
    case '=':
    case '+':
    case '*':
    case '/':
    case '\\':
        return true;
    default:
        return false;
    }
}

bool Syntaxer::isIdentChar(const QChar &ch) const
{
    return (ch == '_')
        || ((ch>='0') && (ch <= '9'))
        || ((ch>='a') && (ch <= 'z'))
           || ((ch>='A') && (ch <= 'Z'));
}

bool Syntaxer::isIdentStartChar(const QChar &ch) const
{
    return (ch == '_')
           || ((ch>='a') && (ch <= 'z'))
           || ((ch>='A') && (ch <= 'Z'));
}

PTokenAttribute Syntaxer::getAttribute(const QString& name) const
{
    return mAttributes.value(name,PTokenAttribute());
}

QString Syntaxer::lineCommentSymbol() const
{
    return QString();
}

QString Syntaxer::blockCommentBeginSymbol() const
{
    return QString();
}

QString Syntaxer::blockCommentEndSymbol() const
{
    return QString();
}

TokenAttribute::TokenAttribute(const QString &name):
    mForeground(QColor()),
    mBackground(QColor()),
    mName(name),
    mStyles(FontStyle::fsNone)
{

}

bool SyntaxState::equals(const std::shared_ptr<SyntaxState> &s2) const
{
    if (s2 == nullptr)
        return false;
    // indents contains the information of brace/parenthesis/brackets embedded levels
    return (state == s2->state)
            && (blockLevel == s2->blockLevel) // needed by block folding
            && (blockStarted == s2->blockStarted)  // needed by block folding
            && (blockEnded == s2->blockEnded)    // needed by block folding;
            && (blockEvents == s2->blockEvents)
            && (braceLevel == s2->braceLevel) // current braces embedding level (needed by rainbow color)
            && (bracketLevel == s2->bracketLevel) // current brackets embedding level (needed by rainbow color)
            && (parenthesisLevel == s2->parenthesisLevel) // current parenthesis embedding level (needed by rainbow color)
            && (indents == s2->indents)
            && (lastUnindent == s2->lastUnindent)
            ;
}

IndentInfo SyntaxState::getLastIndent()
{
    if (indents.isEmpty())
        return IndentInfo{IndentType::None,0, ""};
    return indents.back();
}

IndentType SyntaxState::getLastIndentType()
{
    if (indents.isEmpty())
        return IndentType::None;
    return indents.back().type;
}

SyntaxState::SyntaxState():
    state{0},
    blockLevel{0},
    blockStarted{0},
    blockEnded{0},
    braceLevel{0},
    bracketLevel{0},
    parenthesisLevel{0},
//    leftBraces(0),
//    rightBraces(0),
    lastUnindent{IndentType::None,0,""},
    hasTrailingSpaces{false}
{
}

bool IndentInfo::operator==(const IndentInfo &i2) const
{
    return type==i2.type && lineSeq==i2.lineSeq && keyword == i2.keyword;
}

void Syntaxer::copySettingsTo(Syntaxer *target) const
{
    // copy values into the target's own attribute objects, so the target's
    // member pointers stay valid and nothing is shared across instances
    for (auto it = mAttributes.constBegin(); it != mAttributes.constEnd(); ++it) {
        PTokenAttribute targetAttr = target->mAttributes.value(it.key());
        if (targetAttr)
            targetAttr->copyFrom(*it.value());
    }
    target->mWordBreakChars = mWordBreakChars;
}

const PTokenAttribute &Syntaxer::attributeForSlot(int slot) const
{
    if (!hasAttributeSlot(slot)) {
        Q_ASSERT(false);
        return mNullAttribute;
    }
    return mAttributeSlots.at(slot);
}

int Syntaxer::slotForAttribute(const PTokenAttribute &attr) const
{
    const TokenAttribute *ptr = attr.get();
    for (int i = 0; i < mAttributeSlots.size(); ++i) {
        if (mAttributeSlots.at(i).get() == ptr)
            return i;
    }
    return -1;
}

TokenScanMeta Syntaxer::currentTokenScanMeta() const
{
    TokenScanMeta m;
    m.attrSlot = slotForAttribute(getTokenAttribute());
    m.tokenType = getTokenType();
    m.lexState = currentSyntaxStateValue();
    m.tokenDetail = currentTokenDetailByte();
    m.bracketNestingSum = currentBracketNestingSum();
    return m;
}

PSyntaxState Syntaxer::makeStateFromTokenMeta(int lexState, uint8_t /*tokenDetail*/) const
{
    PSyntaxState state = std::make_shared<SyntaxState>();
    state->state = lexState;
    return state;
}

}
