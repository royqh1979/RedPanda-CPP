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
#ifndef QSYNEDIT_GLYPHCALCULATOR_H
#define QSYNEDIT_GLYPHCALCULATOR_H

#include <QFont>
#include <QFontMetrics>
#include <QVector>
#include <QByteArray>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <QString>

namespace QSynedit {

// glyph segmentation utilities (font-independent):
// a glyph may be represented by more than one code points (chars);
// the "segment list" below is a list of segment start values.
// Packed list of non-negative positions (char indices or pixel X): quint16
// (2-byte) elements while values stay <= 65535 and int32_t (4-byte) in wide mode.
// Backed by QByteArray implicit sharing (COW), so copies, assignments and
// by-value returns are O(1)
// and never unpack; reads access the packed elements directly in place. Writes
// detach on demand and widen from 2 to 4 bytes automatically when an appended
// position exceeds 65535; capacity grows geometrically (floor 4 entries).
class PackedIntList {
public:
    explicit PackedIntList(bool wide = false) : mWide(wide) {}
    PackedIntList(std::initializer_list<int> values) {
        reserve(int(values.size()));
        for (int v : values) append(v);
    }
    PackedIntList &operator=(std::initializer_list<int> values) {
        clear();
        reserve(int(values.size()));
        for (int v : values) append(v);
        return *this;
    }
    int size() const { return mSize; }
    int length() const { return mSize; }
    int count() const { return mSize; }
    bool isEmpty() const { return mSize == 0; }
    int first() const { Q_ASSERT(mSize > 0); return (*this)[0]; }
    int last() const { Q_ASSERT(mSize > 0); return (*this)[mSize - 1]; }
    int operator[](int i) const;
    int at(int i) const { Q_ASSERT(i >= 0 && i < mSize); return (*this)[i]; }
    int value(int i, int defaultValue = 0) const {
        return (i < 0 || i >= mSize) ? defaultValue : (*this)[i];
    }
    void append(int value) {
        Q_ASSERT(value >= 0);
        const int elemBytes = mWide ? 4 : 2;
        if ((!mWide && value > 65535) || mBytes.size() < (mSize + 1) * elemBytes
                || !mBytes.isDetached()) {
            ensureAppendCapacity(value);
        }
        char *p = mBytes.data() + mSize * (mWide ? 4 : 2);
        if (mWide) {
            const int32_t v = value;
            memcpy(p, &v, 4);
        } else {
            const quint16 v = static_cast<quint16>(value);
            memcpy(p, &v, 2);
        }
        ++mSize;
    }
    void set(int i, int value) {
        Q_ASSERT(i >= 0 && i < mSize);
        Q_ASSERT(value >= 0);
        if (!mWide && value > 65535)
            widen();
        char *p = mBytes.data() + i * (mWide ? 4 : 2);
        if (mWide) {
            const int32_t v = value;
            memcpy(p, &v, 4);
        } else {
            const quint16 v = static_cast<quint16>(value);
            memcpy(p, &v, 2);
        }
    }
    void reserve(int count);
    void clear() { mBytes.clear(); mSize = 0; mWide = false; }
    QVector<int> toVector() const;
    bool operator==(const PackedIntList &other) const;
    bool operator!=(const PackedIntList &other) const { return !(*this == other); }
private:
    void widen();
    void ensureAppendCapacity(int value);
    // mBytes byte length is allocated capacity; mSize is logical element count.
    QByteArray mBytes;
    int mSize = 0;
    bool mWide = false;
};

// Lengths up to 65535 start narrow (2-byte elements); longer ones start wide.
inline bool packedIntListUsesWide(int length) { return length > 65535; }

int searchForSegmentIdx(const QVector<int> &segList, int maxVal, int value);
int searchForSegmentIdx(const PackedIntList &segList, int maxVal, int value);

//calc length of each segments
int calcSegmentInterval(const QVector<int> &segList, int maxVal, int idx);
int segmentIntervalStart(const QVector<int> &segList, int maxVal, int idx);
int calcSegmentInterval(const PackedIntList &segList, int maxVal, int idx);
int segmentIntervalStart(const PackedIntList &segList, int maxVal, int idx);

// std::lower_bound / std::upper_bound equivalents returning indices in [0, list.length()]
int lowerBoundIndex(const PackedIntList &list, int value);
int upperBoundIndex(const PackedIntList &list, int value);

PackedIntList calcGlyphStartCharList(const QString &text);
void expandGlyphStartCharList(const QString& strAdded, int oldStrLen, PackedIntList &glyphStartCharList);
int glyphLogicalWidth(const QString &glyph);
int calcLogicalColumn(const QString &lineText, int charPos, int tabSize);

/**
 * @brief The GlyphCalculator class
 *
 * Font-dependent glyph geometry: computes pixel positions/widths of the
 * glyphs in a text, using a specific font. This is a per-view concern —
 * views sharing a document may use different fonts, so the document never
 * holds an instance of it.
 */
class GlyphCalculator {
public:
    explicit GlyphCalculator(const QFont& font);

    int tabSize() const {
        return mTabSize;
    }
    void setTabSize(int newTabSize) { mTabSize = newTabSize; }


    int tabWidth() const {
        return mTabSize * spaceWidth();
    }

    int spaceWidth() const {
        if (mForceMonospace)
            return mCharWidth;
        return mSpaceWidth;
    }

    bool forceMonospace() const { return mForceMonospace; }

    void setForceMonospace(bool newForceMonospace) { mForceMonospace = newForceMonospace; }

    const QFontMetrics &fontMetrics() const { return mFontMetrics; }

    void setFont(const QFont &newFont);

    int glyphWidth(const QString& glyph, int left,
                   const QFontMetrics &fontMetrics,
                   bool forceMonospace) const;

    int glyphWidth(const QString &glyph, int left) const{
        return glyphWidth(glyph,left,mFontMetrics,mForceMonospace);
    }

    QVector<int> calcGlyphPositionList(const QString& lineText, const PackedIntList &glyphStartCharList,
                                     const QFontMetrics &fontMetrics,
                                     int left, int &right) const;

    QVector<int> calcGlyphPositionList(const QString& lineText, const PackedIntList &glyphStartCharList, int left, int &right) const {
        return calcGlyphPositionList(lineText, glyphStartCharList,
                                     mFontMetrics,
                                     left,right);
    }

    /**
     * @brief calculate display width of a string
     *
     * The string may contains the tab char, whose width depends on the tab size and it's position
     *
     * @param str the string to be displayed
     * @param left start x pos of the string
     * @return width of the string, don't including colsBefore
     */
    int stringWidth(const QString &str, int left) const;

    int stringWidth(const QString &str, int left, const QFontMetrics &fontMetrics) const;

    QVector<int> calcLineWidth(const QString& lineText, const PackedIntList &glyphStartCharList, int &width) const {
        return calcGlyphPositionList(lineText,glyphStartCharList,0,width);
    }
    QVector<int> calcGlyphPositionList(const QString& lineText, int &width) const;

    int updateGlyphStartPositionList(
            const QString& lineText,
            const PackedIntList &glyphStartCharList,
            int startChar, int endChar,
            const QFontMetrics &fontMetrics,
            PackedIntList &glyphStartXList,
            int left, int &right, int &startGlyph, int &endGlyph) const;
private:
    QFontMetrics mFontMetrics;
    int mTabSize;
    int mCharWidth;
    int mSpaceWidth;
    bool mForceMonospace;
};

}

#endif // QSYNEDIT_GLYPHCALCULATOR_H
