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
#ifndef UNIFIEDMACROENGINE_H
#define UNIFIEDMACROENGINE_H

#include <deque>
#include <functional>
#include <optional>

#include <QHash>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <QVector>

#include "parserutils.h"
#include "unifiedsourcemanager.h"
#include "unifiedtoken.h"

class UnifiedConditionTokenCursor;

class UnifiedMacroEngine
{
public:
    using DefineLookup = std::function<PDefine(QStringView)>;
    using HasIncludeOperand = std::function<bool(const QVector<UnifiedToken> &, bool)>;

    UnifiedMacroEngine(SourceManager &syntheticTexts, DefineLookup lookup,
                       const QStringViewHashMap<PDefine> *macroIndex = nullptr);

    static QStringList splitParameterCells(const QVector<UnifiedToken> &tokens);
    static void compileDefine(const PDefine &define);

    QVector<UnifiedToken> expandTokens(QVector<UnifiedToken> tokens);
    QVector<UnifiedToken> expandConditionTokens(const QVector<UnifiedToken> &tokens);

    void setCompilerType(CppCompilerType type) { mCompilerType = type; }
    void setHasIncludeHandler(const HasIncludeOperand &handler) { mHasIncludeHandler = handler; }

#ifdef REDPANDA_PARSER_TEST
    static void resetCountersForTest();
    static int argumentPreExpansionCountForTest();
    static int macroExpansionCountForTest();
    static int macroLookupCountForTest();
    static int macroLookupKeyStringAllocationsForTest();
#endif

private:
    friend class UnifiedConditionTokenCursor;

    struct Frame {
        const UnifiedToken *items = nullptr;
        int count = 0;
        int pos = 0;
        bool fromMacro = false;
        bool inputLines = false;
        Define *paint = nullptr;
    };

    QVector<UnifiedToken> expandSequence(QVector<UnifiedToken> tokens);

    void pushRefFrame(const QVector<UnifiedToken> &tokens, bool inputLines, bool fromMacro,
                      Define *paint = nullptr);
    void pushOwnedFrame(QVector<UnifiedToken> items, bool fromMacro, Define *paint);
    void popFrame();
    void popFramesTo(int floor);
    const UnifiedToken *nextItem(int floor, bool *crossedEol = nullptr, bool *itemFromMacro = nullptr);
    const UnifiedToken *nextNonEolToken(int floor);

    const PDefine *lookupDefine(QStringView name, quint32 hash = 0);
    bool isPainted(const Define *define) const;
    void appendWithPendingWs(QVector<UnifiedToken> &out, const UnifiedToken &token,
                             QString &pendingWhitespace, int posChShift = 0);

    void processToken(const UnifiedToken &token, QVector<UnifiedToken> &out,
                      QString &pendingWhitespace, int floor, bool fromMacro);
    void expandFunctionLike(const UnifiedToken &openParen,
                            const UnifiedToken &nameToken,
                            const PDefine &define,
                            QVector<UnifiedToken> &out,
                            QString &pendingWhitespace, int floor,
                            bool fromMacro);
    struct ArgRange {
        int from = 0;
        int to = 0;
        bool isEmpty() const { return from == to; }
    };
    bool collectArgs(QVector<UnifiedToken> &collected,
                     QVector<ArgRange> &args, int floor);
    bool argumentCountMatches(const PDefine &define,
                              const QVector<ArgRange> &args) const;
    QVector<UnifiedToken> substitute(const PDefine &define,
                                     const QVector<UnifiedToken> &collected,
                                     const QVector<ArgRange> &args,
                                     const QString &callFileName,
                                     const SourcePosition &callPosition);
    const UnifiedReplacementList &replacementFor(const PDefine &define);
    UnifiedToken mergeTokens(const UnifiedToken &first, const UnifiedToken &second);
    QStringView stringizeToArena(const QVector<UnifiedToken> &tokens, int from, int to) const;

    UnifiedToken makeNumberToken(bool one, QStringView ws);
    void handleDefined(QVector<UnifiedToken> &out, QStringView whitespace, int floor);
    void handleHasInclude(QVector<UnifiedToken> &out, QStringView whitespace, bool includeNext, int floor);
    void handleHasBuiltin(QVector<UnifiedToken> &out, QStringView whitespace, int floor);
    void handleZeroConditionFunction(QVector<UnifiedToken> &out, QStringView whitespace, int floor);

    SourceManager *mPool;
    DefineLookup mLookup;
    const QStringViewHashMap<PDefine> *mMacroIndex = nullptr;
    PDefine mLookupScratch;
    HasIncludeOperand mHasIncludeHandler;
    QVector<Frame> mFrames;
    std::deque<QVector<UnifiedToken>> mTokenArena;
    int mPublicCallDepth = 0;
    struct PooledReplacement {
        PDefine define;
        UnifiedReplacementList entries;
    };
    QMap<const Define *, PooledReplacement> mPooledReplacements;
    CppCompilerType mCompilerType = CppCompilerType::GCC;
    bool mConditionMode = false;
    bool mConditionArgumentExpansion = false;
    int mLineChShift = 0;
    int mShiftLine = -1;
};

class UnifiedConditionTokenCursor
{
public:
    UnifiedConditionTokenCursor(UnifiedMacroEngine &engine,
                                QVector<UnifiedToken> input);
    ~UnifiedConditionTokenCursor();
    UnifiedConditionTokenCursor(const UnifiedConditionTokenCursor &) = delete;
    UnifiedConditionTokenCursor &operator=(const UnifiedConditionTokenCursor &) = delete;

    const UnifiedToken *next();
    bool atEnd() const;

private:
    void pumpUntilBuffered() const;

    UnifiedMacroEngine *mEngine;
    int mFloor = 0;
    bool mSavedConditionMode = false;
    QVector<UnifiedToken> mInputTokens;
    mutable QVector<UnifiedToken> mOut;
    mutable int mOutPos = 0;
    mutable QString mPendingWs;
};

#endif // UNIFIEDMACROENGINE_H
