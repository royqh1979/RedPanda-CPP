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
#ifndef CPP_IDENTIFIER_H
#define CPP_IDENTIFIER_H

#include <QString>
#include "unicodelexicalproperties.h"

inline bool isCppIdStartChar(QChar ch)
{
    return UnicodeLexicalProperties::has(
                ch.unicode(), UnicodeLexicalProperties::Property::CppIdentifierStart);
}

inline bool isCppIdPartChar(QChar ch)
{
    return UnicodeLexicalProperties::has(
                ch.unicode(), UnicodeLexicalProperties::Property::CppIdentifierPart);
}

inline int cppIdStartCodePointLen(const QChar *current)
{
    char32_t codePoint = current->unicode();
    int length = 1;
    if (current->isHighSurrogate() && current[1].isLowSurrogate()) {
        codePoint = QChar::surrogateToUcs4(current[0], current[1]);
        length = 2;
    }
    return UnicodeLexicalProperties::has(
                codePoint, UnicodeLexicalProperties::Property::CppIdentifierStart)
            ? length : 0;
}

inline int cppIdStartCodePointLen(const QString &text, int startCh)
{
    return cppIdStartCodePointLen(text.constData() + startCh);
}

inline int cppIdPartCodePointLen(const QChar *current)
{
    char32_t codePoint = current->unicode();
    int length = 1;
    if (current->isHighSurrogate() && current[1].isLowSurrogate()) {
        codePoint = QChar::surrogateToUcs4(current[0], current[1]);
        length = 2;
    }
    return UnicodeLexicalProperties::has(
                codePoint, UnicodeLexicalProperties::Property::CppIdentifierPart)
            ? length : 0;
}

inline int cppIdPartCodePointLen(const QString &text, int startCh)
{
    return cppIdPartCodePointLen(text.constData() + startCh);
}

inline bool isValidCppIdentifier(const QString &text)
{
    int currentCh = 0;
    int length = cppIdStartCodePointLen(text, currentCh);
    if (length == 0)
        return false;
    currentCh += length;
    while (currentCh < text.size()) {
        length = cppIdPartCodePointLen(text, currentCh);
        if (length == 0)
            return false;
        currentCh += length;
    }
    return true;
}

#endif // CPP_IDENTIFIER_H
