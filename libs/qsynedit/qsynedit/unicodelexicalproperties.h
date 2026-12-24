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
#ifndef UNICODE_LEXICAL_PROPERTIES_H
#define UNICODE_LEXICAL_PROPERTIES_H

namespace UnicodeLexicalProperties {

enum class Property : unsigned char {
    CppIdentifierStart = 1,
    CppIdentifierPart = 2,
    SearchWordChar = 4
};

struct Range {
    char32_t first;
    char32_t last;
};

extern const unsigned char bmpTable[0x10000];
extern const Range cppIdentifierStartRanges[];
extern const Range cppIdentifierPartRanges[];
extern const Range searchWordCharRanges[];
extern const int cppIdentifierStartRangeCount;
extern const int cppIdentifierPartRangeCount;
extern const int searchWordCharRangeCount;

inline bool inRanges(char32_t codePoint, const Range ranges[], int rangeCount)
{
    int first = 0;
    int last = rangeCount - 1;
    while (first <= last) {
        int middle = first + (last - first) / 2;
        if (codePoint < ranges[middle].first)
            last = middle - 1;
        else if (codePoint > ranges[middle].last)
            first = middle + 1;
        else
            return true;
    }
    return false;
}

inline bool has(char32_t codePoint, Property property)
{
    if (codePoint < 0x10000)
        return bmpTable[codePoint] & static_cast<unsigned char>(property);
    switch (property) {
    case Property::CppIdentifierStart:
        return inRanges(codePoint, cppIdentifierStartRanges, cppIdentifierStartRangeCount);
    case Property::CppIdentifierPart:
        return inRanges(codePoint, cppIdentifierPartRanges, cppIdentifierPartRangeCount);
    case Property::SearchWordChar:
        return inRanges(codePoint, searchWordCharRanges, searchWordCharRangeCount);
    }
    return false;
}

inline bool isSearchWordCodePoint(char32_t codePoint)
{
    return has(codePoint, Property::SearchWordChar);
}

}

#endif // UNICODE_LEXICAL_PROPERTIES_H
