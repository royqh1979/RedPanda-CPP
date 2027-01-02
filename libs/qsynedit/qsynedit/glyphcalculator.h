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
#include <QString>

namespace QSynedit {

// glyph segmentation utilities (font-independent):
// a glyph may be represented by more than one code points (chars);
// the "segment list" below is a list of segment start values.
// Packed list of non-negative positions (char indices or pixel X): quint8 (1B),
// quint16 (2B) or int32_t (4B) elements selected by mShift (0/1/2, element byte
// size = 1 << mShift). Values <= 255 fit 1B and values <= 65535 fit 2B; writes
// widen automatically to a wider mode when a value exceeds the current range.
// Backed by QByteArray implicit sharing (COW): copies/returns are O(1) without
// unpacking and never detach on reads; writes detach from shared buffers and
// grow capacity geometrically (floor 4 elements) with mBytes byte length
// tracking allocated capacity bytes and mSize logical element count.
class PackedIntList {
public:
    explicit PackedIntList(uint8_t shift = 0) : mShift(shift) {}
    int size() const { return mSize; }
    int length() const { return mSize; }
    int count() const { return mSize; }
    bool isEmpty() const { return mSize == 0; }
    int operator[](int i) const {
        Q_ASSERT(i >= 0 && i < mSize);
        const char *p = mBytes.constData() + (i << mShift);
        if (mShift == 0) {
            quint8 v;
            memcpy(&v, p, 1);
            return v;
        }
        if (mShift == 1) {
            quint16 v;
            memcpy(&v, p, 2);
            return v;
        }
        int32_t v;
        memcpy(&v, p, 4);
        return v;
    }
    int at(int i) const { Q_ASSERT(i >= 0 && i < mSize); return (*this)[i]; }
    int value(int i, int defaultValue = 0) const {
        return (i < 0 || i >= mSize) ? defaultValue : (*this)[i];
    }
    void append(int value) {
        Q_ASSERT(value >= 0);
        const int elemBytes = 1 << mShift;
        if (needsWiden(value) || mBytes.size() < (mSize + 1) * elemBytes
                || !mBytes.isDetached()) {
            ensureAppendCapacity(value);
        }
        char *p = mBytes.data() + (mSize << mShift);
        if (mShift == 0) {
            const quint8 v = static_cast<quint8>(value);
            memcpy(p, &v, 1);
        } else if (mShift == 1) {
            const quint16 v = static_cast<quint16>(value);
            memcpy(p, &v, 2);
        } else {
            const int32_t v = value;
            memcpy(p, &v, 4);
        }
        ++mSize;
    }
    void set(int i, int value) {
        Q_ASSERT(i >= 0 && i < mSize);
        Q_ASSERT(value >= 0);
        if (needsWiden(value))
            widenForValue(value);
        char *p = mBytes.data() + (i << mShift);
        if (mShift == 0) {
            const quint8 v = static_cast<quint8>(value);
            memcpy(p, &v, 1);
        } else if (mShift == 1) {
            const quint16 v = static_cast<quint16>(value);
            memcpy(p, &v, 2);
        } else {
            const int32_t v = value;
            memcpy(p, &v, 4);
        }
    }
    void reserve(int count);
    void clear() { mBytes.clear(); mSize = 0; mShift = 0; }
    QVector<int> toVector() const;
    bool operator==(const PackedIntList &other) const;
    bool operator!=(const PackedIntList &other) const { return !(*this == other); }
private:
    bool needsWiden(int value) const {
        return (mShift == 0 && value > 255) || (mShift == 1 && value > 65535);
    }
    void widenForValue(int value);
    void ensureAppendCapacity(int value);
    // mBytes byte length is allocated capacity; mSize is logical element count.
    QByteArray mBytes;
    int mSize = 0;
    uint8_t mShift = 0; // 0 = quint8, 1 = quint16, 2 = int32_t
};

// Initial mShift for a char-position list of the given text length.
inline uint8_t packedIntListShiftForTextLength(int textLength) {
    if (textLength <= 256) return 0; // indices 0..255
    if (textLength <= 65535) return 1;
    return 2;
}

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
