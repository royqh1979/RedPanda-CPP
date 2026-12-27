/*
 * Copyright (C) 2020-2026 Roy Qu (royqh1979@gmail.com)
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
#ifndef QT_UTILS_STRINGVIEWHASHMAP_H
#define QT_UTILS_STRINGVIEWHASHMAP_H

#include <QString>
#include <QStringView>
#include <cstddef>
#include <vector>

// Single-threaded fixed-capacity open-addressing map with stable slot addresses.
template <typename T>
class QStringViewHashMap
{
public:
    struct Slot {
        QString key;
        T value = T();
        quint32 hash = 0;
        int state = 0; // 0 empty, 1 used, 2 tombstone (key bound to slot)
    };

    explicit QStringViewHashMap(int fixedCapacity)
    {
        int cap = 16;
        while (cap < fixedCapacity)
            cap <<= 1;
        mCapacity = cap;
        mSlots.reserve(static_cast<size_t>(cap));
    }

    QStringViewHashMap(const QStringViewHashMap &) = delete;
    QStringViewHashMap &operator=(const QStringViewHashMap &) = delete;
    QStringViewHashMap(QStringViewHashMap &&) noexcept = default;
    QStringViewHashMap &operator=(QStringViewHashMap &&) noexcept = default;

    static quint32 hashKey(QStringView view)
    {
        return static_cast<quint32>(qHashBits(view.data(), static_cast<size_t>(view.size()) * sizeof(QChar)));
    }

    void insert(const QString &key, const T &value)
    {
        const quint32 h = hashKey(QStringView(key));
        const size_t mask = static_cast<size_t>(mCapacity - 1);
        size_t i = h & mask;
        for (int n = 0; n < mCapacity; ++n) {
            if (i >= mSlots.size())
                mSlots.resize(i + 1);
            Slot &s = mSlots[i];
            if (s.state == 0) {
                s.key = key;
                s.value = value;
                s.hash = h;
                s.state = 1;
                ++mSize;
                mKeyIndices.push_back(static_cast<int>(i));
                return;
            }
            if (s.hash == h && s.key == key) {
                if (s.state == 2) {
                    s.state = 1;
                    ++mSize;
                }
                s.value = value;
                return;
            }
            i = (i + 1) & mask;
        }
    }

    T value(const QString &key, const T &defaultValue = T()) const
    {
        const T *ptr = valuePtr(key, hashKey(QStringView(key)));
        return ptr ? *ptr : defaultValue;
    }

    T value(QStringView key, const T &defaultValue = T()) const
    {
        const T *ptr = valuePtr(key, hashKey(key));
        return ptr ? *ptr : defaultValue;
    }

    const T *valuePtr(QStringView key, quint32 h) const
    {
        const int idx = findIndex(key, h);
        return idx >= 0 ? &mSlots[idx].value : nullptr;
    }

    bool contains(const QString &key) const
    {
        return findIndex(key, hashKey(QStringView(key))) >= 0;
    }

    bool contains(QStringView key) const
    {
        return findIndex(key, hashKey(key)) >= 0;
    }

    bool remove(const QString &key)
    {
        return removeImpl(key, hashKey(QStringView(key)));
    }

    bool remove(QStringView key)
    {
        return removeImpl(key, hashKey(key));
    }

    template <typename F>
    void forEach(const F &fn) const
    {
        for (int idx : mKeyIndices) {
            const Slot &s = mSlots[idx];
            if (s.state == 1)
                fn(s.key, s.value);
        }
    }

    int size() const { return mSize; }
    bool isEmpty() const { return mSize == 0; }

    void clear()
    {
        for (Slot &s : mSlots) {
            s.value = T();
            s.key.clear();
            s.hash = 0;
            s.state = 0;
        }
        mSize = 0;
        mKeyIndices.clear();
    }

private:
    template <typename Q>
    int findIndex(const Q &key, quint32 h) const
    {
        const size_t mask = static_cast<size_t>(mCapacity - 1);
        size_t i = h & mask;
        for (int n = 0; n < mCapacity; ++n) {
            if (i >= mSlots.size() || mSlots[i].state == 0)
                return -1;
            const Slot &s = mSlots[i];
            if (s.state == 1 && s.hash == h && s.key == key)
                return static_cast<int>(i);
            i = (i + 1) & mask;
        }
        return -1;
    }

    template <typename Q>
    bool removeImpl(const Q &key, quint32 h)
    {
        const int idx = findIndex(key, h);
        if (idx < 0)
            return false;
        Slot &s = mSlots[idx];
        s.value = T();
        s.state = 2;
        --mSize;
        return true;
    }

    std::vector<Slot> mSlots;
    std::vector<int> mKeyIndices; // indices of slots ever assigned a key (state 0 -> 1 only)
    int mCapacity = 0;
    int mSize = 0;
};

#endif // QT_UTILS_STRINGVIEWHASHMAP_H
