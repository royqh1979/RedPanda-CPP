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
#ifndef MACROENGINE_H
#define MACROENGINE_H

#include <vector>
#include <memory>
#include <functional>
#include <optional>
#include <utility>

#include <QHash>
#include <QString>
#include <QStringList>
#include <QStringView>
#include <QVector>

#include "parserutils.h"
#include "tokentextarena.h"
#include "preprocessedtoken.h"

class ConditionTokenCursor;

class MacroEngine
{
public:
    using DefineLookup = std::function<PDefine(QStringView)>;
    using HasIncludeOperand = std::function<bool(const QVector<PreprocessedToken> &, bool)>;

    MacroEngine(TokenTextArena &textArena, DefineLookup lookup,
                       const QStringViewHashMap<PDefine> *macroIndex = nullptr);

    static QStringList splitParameterCells(const QVector<PreprocessedToken> &tokens);
    static void compileReplacementList(const PDefine &define);

    QVector<PreprocessedToken> expandTokens(QVector<PreprocessedToken> tokens);
    void expandTokensInto(QVector<PreprocessedToken> &out, const QVector<PreprocessedToken> &input);
    void expandTokensToSink(const QVector<PreprocessedToken> &input,
                            void (*emitFn)(void *, const PreprocessedToken &), void *ctx);
    QVector<PreprocessedToken> expandConditionTokens(const QVector<PreprocessedToken> &tokens);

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
    friend class ConditionTokenCursor;

    struct TokenBlock {
        std::unique_ptr<char[]> mem;
        PreprocessedToken *items = nullptr;
        TokenBlock *next = nullptr;
        // Active item count in the current arena round; count <= constructed always holds.
        int count = 0;
        // Lifetime high-water of placement-constructed PreprocessedToken slots in this block.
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
        PreprocessedToken &append(ArenaBuilder &b, const PreprocessedToken &t);
        PreprocessedToken &emplace(ArenaBuilder &b);
        void appendRange(ArenaBuilder &b, const PreprocessedToken *src, int n);
        PreprocessedToken *at(ArenaBuilder &b, int index);
    };

    struct Frame {
        const PreprocessedToken *items = nullptr;
        int count = 0;
        int pos = 0;
        bool fromMacro = false;
        bool inputLines = false;
        Define *expandingMacro = nullptr;
        const TokenBlock *curBlock = nullptr;
        int blockPos = 0;
    };

    struct TokenOutput {
        QVector<PreprocessedToken> *vec = nullptr;
        void (*emitFn)(void *, const PreprocessedToken &) = nullptr;
        void *ctx = nullptr;

        explicit TokenOutput(QVector<PreprocessedToken> *target) : vec(target) {}
        TokenOutput(void (*fn)(void *, const PreprocessedToken &), void *context) : emitFn(fn), ctx(context) {}

        void clear() const { if (vec) vec->clear(); }
        void reserve(int n) const { if (vec) vec->reserve(n); }
        void append(const PreprocessedToken &t) const {
            if (vec) vec->append(t);
            else emitFn(ctx, t);
        }
        void append(PreprocessedToken &&t) const {
            if (vec) vec->append(std::move(t));
            else emitFn(ctx, t);
        }
    };

    void runExpansion(const PreprocessedToken *items, int count, bool conditionMode,
                      const TokenOutput &out);
    void expandSequence(const PreprocessedToken *items, int count, const TokenOutput &out);

    void pushRefFrame(const PreprocessedToken *items, int count, bool inputLines, bool fromMacro,
                      Define *expandingMacro = nullptr);
    void pushRefFrame(const QVector<PreprocessedToken> &tokens, bool inputLines, bool fromMacro,
                      Define *expandingMacro = nullptr);
    void pushArenaFrame(const ArenaBuilder &b, bool fromMacro, Define *expandingMacro);
    void popFrame();
    void popFramesTo(int baseFrameDepth);
    const PreprocessedToken *nextFromFrames(int baseFrameDepth, bool *crossedEol = nullptr, bool *itemFromMacro = nullptr);

    const PDefine *lookupDefine(QStringView name, quint32 hash = 0);
    bool hasActiveExpansion(const Define *define) const;
    void appendWithPendingLeadingSpace(const TokenOutput &out, const PreprocessedToken &token,
                             QString &pendingLeadingSpace, int posChShift = 0);

    void expandOrEmitToken(const PreprocessedToken &token, const TokenOutput &out,
                      QString &pendingLeadingSpace, int baseFrameDepth, bool fromMacro);
    void expandFunctionLike(const PreprocessedToken &openParen,
                            const PreprocessedToken &nameToken,
                            const PDefine &define,
                            const TokenOutput &out,
                            QString &pendingLeadingSpace, int baseFrameDepth,
                            bool fromMacro);
    struct ArgRange {
        int from = 0;
        int to = 0;
        bool isEmpty() const { return from == to; }
    };
    bool collectArgs(QVector<PreprocessedToken> &collected,
                     QVector<ArgRange> &args, int baseFrameDepth);
    bool argumentCountMatches(const PDefine &define,
                              const QVector<ArgRange> &args) const;
    ArenaBuilder buildFunctionReplacement(const PDefine &define,
                            const QVector<PreprocessedToken> &collected,
                            const QVector<ArgRange> &args,
                            const QString &callFileName,
                            const SourcePosition &callPosition);
    struct PreparedReplacement;
    PreparedReplacement &preparedReplacementFor(const PDefine &define);
    const MacroReplacementList &replacementEntriesFor(const PDefine &define);
    PreprocessedToken mergeTokens(const PreprocessedToken &first, const PreprocessedToken &second);
    QStringView stringizeToArena(const QVector<PreprocessedToken> &tokens, int from, int to) const;

    PreprocessedToken makeNumberToken(bool one, QStringView leadingSpace);
    void handleDefined(const TokenOutput &out, QStringView leadingSpace, int baseFrameDepth);
    void handleHasInclude(const TokenOutput &out, QStringView leadingSpace, bool includeNext, int baseFrameDepth);
    void handleHasBuiltin(const TokenOutput &out, QStringView leadingSpace, int baseFrameDepth);
    void skipFunctionAndEmitZero(const TokenOutput &out, QStringView leadingSpace, int baseFrameDepth);

    TokenTextArena *mPool;
    DefineLookup mLookup;
    const QStringViewHashMap<PDefine> *mMacroIndex = nullptr;
    PDefine mLookupScratch;
    HasIncludeOperand mHasIncludeHandler;
    QVector<Frame> mFrames;
    TokenArena mTokenArena;
    int mPublicCallDepth = 0;
    struct PreparedReplacement {
        PDefine define;
        MacroReplacementList entries;
        QVector<PreprocessedToken> objectTokens;
    };
    QHash<const Define *, PreparedReplacement> mPreparedReplacements;
    CppCompilerType mCompilerType = CppCompilerType::GCC;
    bool mConditionMode = false;
    bool mExpandingConditionArgument = false;
    int mLineChShift = 0;
    int mShiftLine = -1;
};

class ConditionTokenCursor
{
public:
    ConditionTokenCursor(MacroEngine &engine,
                                QVector<PreprocessedToken> input);
    ~ConditionTokenCursor();
    ConditionTokenCursor(const ConditionTokenCursor &) = delete;
    ConditionTokenCursor &operator=(const ConditionTokenCursor &) = delete;

    const PreprocessedToken *next();
    bool atEnd() const;

private:
    void ensureTokenBuffered() const;

    MacroEngine *mEngine;
    int mBaseFrameDepth = 0;
    bool mSavedConditionMode = false;
    QVector<PreprocessedToken> mInputTokens;
    mutable QVector<PreprocessedToken> mOut;
    mutable int mOutPos = 0;
    mutable QString mPendingWs;
};

#endif // MACROENGINE_H
