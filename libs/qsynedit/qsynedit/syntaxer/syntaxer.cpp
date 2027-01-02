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

bool SyntaxState::equalsFields(const SyntaxState &o) const
{
    return (state == o.state)
            && (braceLevel == o.braceLevel)
            && (bracketLevel == o.bracketLevel)
            && (parenthesisLevel == o.parenthesisLevel)
            && (blockLevel == o.blockLevel)
            && (blockStarted == o.blockStarted)
            && (blockEnded == o.blockEnded)
            && (blockEvents == o.blockEvents);
}

bool SyntaxState::equals(const std::shared_ptr<SyntaxState> &s2) const
{
    return s2 != nullptr && equalsFields(*s2);
}

bool SyntaxStateData::equalsFields(const SyntaxState &o) const
{
    return state == o.state
            && braceLevel == o.braceLevel
            && bracketLevel == o.bracketLevel
            && parenthesisLevel == o.parenthesisLevel
            && blockLevel == o.blockLevel
            && blockStarted == o.blockStarted
            && blockEnded == o.blockEnded
            && blockEvents == o.blockEvents;
}

SyntaxStateData::SyntaxStateData(const SyntaxState &s)
{
    *this = s;
}

SyntaxStateData &SyntaxStateData::operator=(const SyntaxState &s)
{
    blockEvents = s.blockEvents;
    state = s.state;
    blockLevel = s.blockLevel;
    blockStarted = s.blockStarted;
    blockEnded = s.blockEnded;
    braceLevel = s.braceLevel;
    bracketLevel = s.bracketLevel;
    parenthesisLevel = s.parenthesisLevel;
    hasTrailingSpaces = s.hasTrailingSpaces;
    lineFlags = s.lineFlags;
    return *this;
}

SyntaxState::SyntaxState()
    : SyntaxState(SyntaxStateData())
{
}

SyntaxState::SyntaxState(const SyntaxStateData &d)
    : blockEvents(d.blockEvents),
      state(d.state),
      blockLevel(d.blockLevel),
      blockStarted(d.blockStarted),
      blockEnded(d.blockEnded),
      braceLevel(d.braceLevel),
      bracketLevel(d.bracketLevel),
      parenthesisLevel(d.parenthesisLevel),
      hasTrailingSpaces(d.hasTrailingSpaces),
      lineFlags(d.lineFlags)
{
}

QString indentKeywordToString(IndentKeyword keyword)
{
    switch (keyword) {
    case IndentKeyword::If: return QStringLiteral("if");
    case IndentKeyword::For: return QStringLiteral("for");
    case IndentKeyword::Try: return QStringLiteral("try");
    case IndentKeyword::Catch: return QStringLiteral("catch");
    case IndentKeyword::Else: return QStringLiteral("else");
    case IndentKeyword::While: return QStringLiteral("while");
    case IndentKeyword::Do: return QStringLiteral("do");
    default: return QString();
    }
}

bool Syntaxer::currentStateEquals(const PSyntaxState &other) const
{
    return getState()->equals(other);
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
    if (!ptr)
        return -1;
    const unsigned int slot = static_cast<unsigned int>((reinterpret_cast<quintptr>(ptr) >> 4) & 3);
    if (mSlotCachePtr[slot] == ptr)
        return mSlotCacheVal[slot];
    for (int i = 0; i < mAttributeSlots.size(); ++i) {
        if (mAttributeSlots.at(i).get() == ptr) {
            mSlotCachePtr[slot] = ptr;
            mSlotCacheVal[slot] = i;
            return i;
        }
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
    m.kind = currentLineTokenKindByte();
    return m;
}

TokenScanMeta Syntaxer::currentCacheTokenMeta(int &outPos, int &outLen)
{
    outPos = getTokenPos();
    outLen = getTokenLen();
    TokenScanMeta m;
    m.attrSlot = slotForAttribute(getTokenAttribute());
    m.tokenType = getTokenType();
    m.lexState = currentSyntaxStateValue();
    m.tokenDetail = currentTokenDetailByte();
    m.kind = currentLineTokenKindByte();
    return m;
}

PSyntaxState Syntaxer::makeStateFromTokenMeta(int lexState, uint8_t /*tokenDetail*/) const
{
    SyntaxStateData d;
    d.state = lexState;
    return std::make_shared<SyntaxState>(d);
}

}
