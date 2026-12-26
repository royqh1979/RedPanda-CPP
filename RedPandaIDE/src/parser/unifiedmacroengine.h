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

#include <vector>
#include <memory>
#include <functional>
#include <optional>

#include <QHash>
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
    static void compileReplacementList(const PDefine &define);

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

    struct TokenBlock {
        std::unique_ptr<char[]> mem;
        UnifiedToken *items = nullptr;
        TokenBlock *next = nullptr;
        // Active item count in the current arena round; count <= constructed always holds.
        int count = 0;
        // Lifetime high-water of placement-constructed UnifiedToken slots in this block.
        // Slots [0, constructed) stay alive until ~TokenArena() and are reused by assignment.
        int constructed = 0;
    };
    struct ArenaBuilder {
        TokenBlock *head = nullptr;
        TokenBlock *cur = nullptr;
        int count = 0;
    };
    struct TokenArena {
        static constexpr int kBlockTokens = 4096;
        std::vector<std::unique_ptr<TokenBlock>> mBlocks;
        size_t mNextBlock = 0;

        ~TokenArena();
        TokenBlock *acquireBlock();
        void reset();
        UnifiedToken &append(ArenaBuilder &b, const UnifiedToken &t);
        UnifiedToken &emplace(ArenaBuilder &b);
        void appendRange(ArenaBuilder &b, const UnifiedToken *src, int n);
        UnifiedToken *at(ArenaBuilder &b, int index);
    };

    struct Frame {
        const UnifiedToken *items = nullptr;
        int count = 0;
        int pos = 0;
        bool fromMacro = false;
        bool inputLines = false;
        Define *expandingMacro = nullptr;
        const TokenBlock *curBlock = nullptr;
        int blockPos = 0;
    };

    QVector<UnifiedToken> expandSequence(QVector<UnifiedToken> tokens);

    void pushRefFrame(const QVector<UnifiedToken> &tokens, bool inputLines, bool fromMacro,
                      Define *expandingMacro = nullptr);
    void pushArenaFrame(const ArenaBuilder &b, bool fromMacro, Define *expandingMacro);
    void popFrame();
    void popFramesTo(int baseFrameDepth);
    const UnifiedToken *nextFromFrames(int baseFrameDepth, bool *crossedEol = nullptr, bool *itemFromMacro = nullptr);

    const PDefine *lookupDefine(QStringView name, quint32 hash = 0);
    bool hasActiveExpansion(const Define *define) const;
    void appendWithPendingLeadingSpace(QVector<UnifiedToken> &out, const UnifiedToken &token,
                             QString &pendingLeadingSpace, int posChShift = 0);

    void expandOrEmitToken(const UnifiedToken &token, QVector<UnifiedToken> &out,
                      QString &pendingLeadingSpace, int baseFrameDepth, bool fromMacro);
    void expandFunctionLike(const UnifiedToken &openParen,
                            const UnifiedToken &nameToken,
                            const PDefine &define,
                            QVector<UnifiedToken> &out,
                            QString &pendingLeadingSpace, int baseFrameDepth,
                            bool fromMacro);
    struct ArgRange {
        int from = 0;
        int to = 0;
        bool isEmpty() const { return from == to; }
    };
    bool collectArgs(QVector<UnifiedToken> &collected,
                     QVector<ArgRange> &args, int baseFrameDepth);
    bool argumentCountMatches(const PDefine &define,
                              const QVector<ArgRange> &args) const;
    ArenaBuilder buildFunctionReplacement(const PDefine &define,
                            const QVector<UnifiedToken> &collected,
                            const QVector<ArgRange> &args,
                            const QString &callFileName,
                            const SourcePosition &callPosition);
    struct PreparedReplacement;
    PreparedReplacement &preparedReplacementFor(const PDefine &define);
    const UnifiedReplacementList &replacementEntriesFor(const PDefine &define);
    UnifiedToken mergeTokens(const UnifiedToken &first, const UnifiedToken &second);
    QStringView stringizeToArena(const QVector<UnifiedToken> &tokens, int from, int to) const;

    UnifiedToken makeNumberToken(bool one, QStringView leadingSpace);
    void handleDefined(QVector<UnifiedToken> &out, QStringView leadingSpace, int baseFrameDepth);
    void handleHasInclude(QVector<UnifiedToken> &out, QStringView leadingSpace, bool includeNext, int baseFrameDepth);
    void handleHasBuiltin(QVector<UnifiedToken> &out, QStringView leadingSpace, int baseFrameDepth);
    void skipFunctionAndEmitZero(QVector<UnifiedToken> &out, QStringView leadingSpace, int baseFrameDepth);

    SourceManager *mPool;
    DefineLookup mLookup;
    const QStringViewHashMap<PDefine> *mMacroIndex = nullptr;
    PDefine mLookupScratch;
    HasIncludeOperand mHasIncludeHandler;
    QVector<Frame> mFrames;
    TokenArena mTokenArena;
    int mPublicCallDepth = 0;
    struct PreparedReplacement {
        PDefine define;
        UnifiedReplacementList entries;
        QVector<UnifiedToken> objectTokens;
    };
    QHash<const Define *, PreparedReplacement> mPreparedReplacements;
    CppCompilerType mCompilerType = CppCompilerType::GCC;
    bool mConditionMode = false;
    bool mExpandingConditionArgument = false;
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
    void ensureTokenBuffered() const;

    UnifiedMacroEngine *mEngine;
    int mBaseFrameDepth = 0;
    bool mSavedConditionMode = false;
    QVector<UnifiedToken> mInputTokens;
    mutable QVector<UnifiedToken> mOut;
    mutable int mOutPos = 0;
    mutable QString mPendingWs;
};

#endif // UNIFIEDMACROENGINE_H
