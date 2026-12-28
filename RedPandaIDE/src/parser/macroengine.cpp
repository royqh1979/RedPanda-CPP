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
#include "macroengine.h"

#include <cstring>
#include <utility>

#include "conditionevaluator.h"
#include "sourcetokencursor.h"

namespace {

QStringList splitParamNameList(QStringView inner)
{
    QStringList result;
    int depth = 0;
    qsizetype start = 0;
    for (qsizetype i = 0; i < inner.size(); ++i) {
        const QChar c = inner.at(i);
        if (c == QLatin1Char('('))
            ++depth;
        else if (c == QLatin1Char(')'))
            --depth;
        else if (c == QLatin1Char(',') && depth == 0) {
            result.append(inner.mid(start, i - start).trimmed().toString());
            start = i + 1;
        }
    }
    const QString tail = inner.mid(start).trimmed().toString();
    if (!tail.isEmpty() || !result.isEmpty())
        result.append(tail);
    return result;
}

void advancePosByText(SourcePosition &cursor, QStringView text)
{
    const int nl = text.lastIndexOf(QLatin1Char('\n'));
    if (nl < 0) {
        cursor.column += text.size();
    } else {
        cursor.line += text.count(QLatin1Char('\n'));
        cursor.column = text.size() - nl - 1;
    }
}

} // namespace


namespace {

#ifdef REDPANDA_PARSER_TEST
int sArgumentPreExpansionCount = 0;
int sMacroExpansionCount = 0;
int sMacroLookupCount = 0;
int sMacroLookupKeyStringAllocations = 0;
#endif

const QString &oneText()
{
    static const QString s = QStringLiteral("1");
    return s;
}

const QString &zeroText()
{
    static const QString s = QStringLiteral("0");
    return s;
}

const QString &commaText()
{
    static const QString s = QStringLiteral(",");
    return s;
}

const QString &spaceText()
{
    static const QString s = QStringLiteral(" ");
    return s;
}

struct AltToken {
    const char *from;
    const QString *to;
};

const QVector<AltToken> &alternativeTokens()
{
    static const QString sAnd = QStringLiteral("&&");
    static const QString sAndEq = QStringLiteral("&=");
    static const QString sBitAnd = QStringLiteral("&");
    static const QString sBitOr = QStringLiteral("|");
    static const QString sCompl = QStringLiteral("~");
    static const QString sNot = QStringLiteral("!");
    static const QString sNotEq = QStringLiteral("!=");
    static const QString sOr = QStringLiteral("||");
    static const QString sOrEq = QStringLiteral("|=");
    static const QString sXor = QStringLiteral("^");
    static const QString sXorEq = QStringLiteral("^=");
    static const QVector<AltToken> table{
        {"and", &sAnd}, {"and_eq", &sAndEq}, {"bitand", &sBitAnd},
        {"bitor", &sBitOr}, {"compl", &sCompl}, {"not", &sNot},
        {"not_eq", &sNotEq}, {"or", &sOr}, {"or_eq", &sOrEq},
        {"xor", &sXor}, {"xor_eq", &sXorEq}
    };
    return table;
}

bool isOperator(const PreprocessedToken &t, QLatin1String text)
{
    return t.kind == CppTokenizer::TokenKind::Operator && t.text == text;
}

} // namespace

MacroEngine::MacroEngine(TokenTextArena &textArena, DefineLookup lookup,
                                       const FixedQStringViewHashMap<PDefine> *macroIndex)
    : mPool(&textArena), mLookup(std::move(lookup)), mMacroIndex(macroIndex)
{
}

QStringList MacroEngine::splitParameterCells(const QVector<PreprocessedToken> &tokens)
{
    QStringList result;
    int depth = 0;
    QString current;
    bool hasContent = false;
    bool sawComma = false;
    auto flush = [&]() {
        result.append(current.trimmed());
        current.clear();
        hasContent = false;
    };
    for (const PreprocessedToken &token : tokens) {
        if (token.kind == CppTokenizer::TokenKind::Operator) {
            if (token.text == QLatin1String("(") || token.text == QLatin1String("{")
                    || token.text == QLatin1String("[")) {
                ++depth;
            } else if (token.text == QLatin1String(")") || token.text == QLatin1String("}")
                       || token.text == QLatin1String("]")) {
                --depth;
            } else if (token.text == QLatin1String(",") && depth == 0) {
                flush();
                sawComma = true;
                continue;
            }
        }
        if (hasContent)
            current += token.leadingSpace;
        current += token.text;
        hasContent = true;
    }
    if (hasContent || sawComma)
        flush();
    return result;
}

void MacroEngine::compileReplacementList(const PDefine &define)
{
    if (!define)
        return;
    if (define->args.size() >= 2 && define->args.startsWith(QLatin1Char('('))
            && define->args.endsWith(QLatin1Char(')'))) {
        define->paramNames = splitParamNameList(
                    QStringView(define->args).mid(1, define->args.size() - 2));
    } else {
        define->paramNames.clear();
    }

    MacroReplacementList result;
    TokenTextArena tempPool;
    const QStringList lines{define->value};
    SourceTokenCursor cursor(tempPool, lines, QString());

    bool pendingStringize = false;
    QStringView stringizeLeadingSpace;
    bool pendingPaste = false;
    int varOptDepth = -1;

    while (const PreprocessedToken *next = cursor.nextToken()) {
        const PreprocessedToken &raw = *next;
        const int start = raw.position.column;
        const int len = raw.text.size();
        Q_ASSERT(raw.position.line == 0);
        Q_ASSERT(start >= 0 && start + len <= define->value.size());
        QStringView spellingView(define->value.constData() + start, len);
        Q_ASSERT(spellingView == raw.text);

        const int wsLen = raw.leadingSpace.size();
        QStringView wsView;
        if (wsLen > 0 && start >= wsLen)
            wsView = QStringView(define->value.constData() + (start - wsLen), wsLen);

        if (isOperator(raw, QLatin1String("#"))) {
            pendingStringize = true;
            stringizeLeadingSpace = wsView;
            pendingPaste = false;
            continue;
        }
        if (isOperator(raw, QLatin1String("##"))) {
            if (!result.isEmpty()
                    && result.last().kind == MacroReplacementEntry::Kind::Argument)
                result.last().pasteAfter = true;
            pendingPaste = true;
            pendingStringize = false;
            continue;
        }
        if (raw.kind == CppTokenizer::TokenKind::Identifier
                && raw.text == QLatin1String("__VA_OPT__")) {
            MacroReplacementEntry entry;
            entry.kind = MacroReplacementEntry::Kind::VarOptBegin;
            result.append(entry);
            varOptDepth = 0;
            pendingStringize = false;
            pendingPaste = false;
            continue;
        }
        if (varOptDepth >= 0 && raw.kind == CppTokenizer::TokenKind::Operator) {
            if (raw.text == QLatin1String("(")) {
                ++varOptDepth;
                if (varOptDepth == 1) {
                    pendingStringize = false;
                    pendingPaste = false;
                    continue;
                }
            } else if (raw.text == QLatin1String(")")) {
                --varOptDepth;
                if (varOptDepth == 0) {
                    MacroReplacementEntry entry;
                    entry.kind = MacroReplacementEntry::Kind::VarOptEnd;
                    result.append(entry);
                    pendingStringize = false;
                    pendingPaste = false;
                    continue;
                }
            }
        }

        int argIndex = -1;
        if (raw.kind == CppTokenizer::TokenKind::Identifier) {
            for (int pi = 0; pi < define->paramNames.size(); ++pi) {
                if (spellingView == QStringView(define->paramNames.at(pi))) {
                    argIndex = pi;
                    break;
                }
            }
            if (argIndex < 0 && raw.text == QLatin1String("__VA_ARGS__"))
                argIndex = define->paramNames.indexOf(QStringLiteral("..."));
        }

        MacroReplacementEntry entry;
        if (argIndex >= 0) {
            entry.kind = MacroReplacementEntry::Kind::Argument;
            entry.argumentIndex = argIndex;
            entry.stringize = pendingStringize;
            entry.pasteBefore = pendingPaste;
            entry.leadingSpace = pendingPaste ? QStringView()
                    : (pendingStringize ? stringizeLeadingSpace : wsView);
        } else {
            entry.kind = MacroReplacementEntry::Kind::Text;
            entry.token = raw;
            entry.token.text = spellingView;
            entry.token.fileName.clear();
            entry.token.position = SourcePosition{};
            entry.token.leadingSpace = pendingPaste ? QStringView() : wsView;
            entry.token.matchingBracketIndex = -1;
            entry.pasteBefore = pendingPaste;
        }
        result.append(entry);
        pendingStringize = false;
        pendingPaste = false;
    }
    define->replacementEntries = result;
}

void MacroEngine::pushRefFrame(const PreprocessedToken *items, int count, bool inputLines,
                                      bool fromMacro, Define *expandingMacro)
{
    if (count <= 0)
        return;
    if (expandingMacro)
        ++expandingMacro->activeExpansionDepth;
    mFrames.append(Frame{items, count, 0, fromMacro, inputLines, expandingMacro});
}

void MacroEngine::pushRefFrame(const QVector<PreprocessedToken> &tokens, bool inputLines,
                                      bool fromMacro, Define *expandingMacro)
{
    pushRefFrame(tokens.constData(), tokens.size(), inputLines, fromMacro, expandingMacro);
}

void MacroEngine::pushArenaFrame(const ArenaBuilder &b, bool fromMacro, Define *expandingMacro)
{
    if (b.count <= 0)
        return;
    if (expandingMacro)
        ++expandingMacro->activeExpansionDepth;
    Frame f{nullptr, b.count, 0, fromMacro, false, expandingMacro};
    f.curBlock = b.head;
    f.blockPos = 0;
    mFrames.append(f);
}

MacroEngine::TokenArena::~TokenArena()
{
    // Destroy each placement-constructed slot exactly once across all pool blocks.
    for (const std::unique_ptr<TokenBlock> &b : mBlocks) {
        for (int i = 0; i < b->constructed; ++i)
            b->items[i].~PreprocessedToken();
    }
}

void MacroEngine::TokenArena::reset()
{
    // Intentionally no destructors and no memory release here. Every slot in
    // [0, constructed) still holds a live PreprocessedToken (only operator= is used
    // on reuse, which releases the old fileName ref itself), and reset() runs only
    // when all frames are popped so slots in [count, constructed) are unreferenced.
    // Invariant future code must preserve: never explicitly destruct or placement-new
    // into a slot with index < constructed; only placement-construct at index == constructed.
    for (size_t i = 0; i < mBlocks.size(); ++i)
        mBlocks[i]->count = 0;
    mNextBlock = 0;
}

MacroEngine::TokenBlock *MacroEngine::TokenArena::acquireBlock()
{
    if (mNextBlock < mBlocks.size()) {
        TokenBlock *b = mBlocks[mNextBlock++].get();
        b->next = nullptr;
        b->count = 0;
        return b;
    }
    std::unique_ptr<TokenBlock> b = std::unique_ptr<TokenBlock>(new TokenBlock());
    const qsizetype bytes = static_cast<qsizetype>(kBlockTokens) * static_cast<qsizetype>(sizeof(PreprocessedToken));
    b->mem.reset(new char[static_cast<size_t>(bytes) + 64]);
    const uintptr_t align = static_cast<uintptr_t>(alignof(PreprocessedToken));
    const uintptr_t addr = (reinterpret_cast<uintptr_t>(b->mem.get()) + align - 1) & ~(align - 1);
    b->items = reinterpret_cast<PreprocessedToken *>(addr);
    TokenBlock *raw = b.get();
    mBlocks.push_back(std::move(b));
    ++mNextBlock;
    return raw;
}

PreprocessedToken &MacroEngine::TokenArena::append(ArenaBuilder &b, const PreprocessedToken &t)
{
    if (!b.cur || b.cur->count >= kBlockTokens) {
        TokenBlock *nb = acquireBlock();
        if (b.cur)
            b.cur->next = nb;
        else
            b.head = nb;
        b.cur = nb;
    }
    const int idx = b.cur->count++;
    PreprocessedToken *p = &b.cur->items[idx];
    if (idx < b.cur->constructed) {
        // Slot already holds a live PreprocessedToken: assign, do not placement-new over it.
        *p = t;
    } else {
        new (p) PreprocessedToken(t);
        ++b.cur->constructed;
    }
    ++b.count;
    return *p;
}

PreprocessedToken &MacroEngine::TokenArena::emplace(ArenaBuilder &b)
{
    if (!b.cur || b.cur->count >= kBlockTokens) {
        TokenBlock *nb = acquireBlock();
        if (b.cur)
            b.cur->next = nb;
        else
            b.head = nb;
        b.cur = nb;
    }
    const int idx = b.cur->count++;
    PreprocessedToken *p = &b.cur->items[idx];
    if (idx < b.cur->constructed) {
        *p = PreprocessedToken();
    } else {
        new (p) PreprocessedToken();
        ++b.cur->constructed;
    }
    ++b.count;
    return *p;
}

void MacroEngine::TokenArena::appendRange(ArenaBuilder &b, const PreprocessedToken *src, int n)
{
    for (int i = 0; i < n; ++i)
        append(b, src[i]);
}

PreprocessedToken *MacroEngine::TokenArena::at(ArenaBuilder &b, int index)
{
    for (TokenBlock *blk = b.head; blk; blk = blk->next) {
        if (index < blk->count)
            return &blk->items[index];
        index -= blk->count;
    }
    return nullptr;
}

void MacroEngine::popFrame()
{
    if (mFrames.isEmpty())
        return;
    Define *expandingMacro = mFrames.last().expandingMacro;
    mFrames.removeLast();
    if (expandingMacro && expandingMacro->activeExpansionDepth > 0)
        --expandingMacro->activeExpansionDepth;
}

void MacroEngine::popFramesTo(int baseFrameDepth)
{
    while (mFrames.size() > baseFrameDepth)
        popFrame();
}

const PreprocessedToken *MacroEngine::nextFromFrames(int baseFrameDepth, bool *crossedEol, bool *itemFromMacro)
{
    while (mFrames.size() > baseFrameDepth) {
        Frame &top = mFrames.last();
        if (top.cursor) {
            const PreprocessedToken *peeked = top.cursor->peekToken();
            if (!peeked || (peeked->kind == CppTokenizer::TokenKind::DirectiveHead && peeked->atBol)) {
                popFrame();
                continue;
            }
            if (crossedEol)
                *crossedEol = top.inputLines && top.pos > 0 && peeked->atBol;
            if (itemFromMacro)
                *itemFromMacro = false;
            ++top.pos;
            return top.cursor->nextToken();
        }
        if (top.pos < top.count) {
            if (top.curBlock) {
                while (top.curBlock && top.blockPos >= top.curBlock->count) {
                    top.curBlock = top.curBlock->next;
                    top.blockPos = 0;
                }
                if (!top.curBlock)
                    break;
                const PreprocessedToken *p = &top.curBlock->items[top.blockPos++];
                ++top.pos;
                if (crossedEol)
                    *crossedEol = false;
                if (itemFromMacro)
                    *itemFromMacro = top.fromMacro;
                return p;
            }
            const int idx = top.pos++;
            if (crossedEol)
                *crossedEol = top.inputLines && idx > 0 && top.items[idx].atBol;
            if (itemFromMacro)
                *itemFromMacro = top.fromMacro;
            return top.items + idx;
        }
        popFrame();
    }
    if (crossedEol)
        *crossedEol = false;
    return nullptr;
}

MacroEngine::PreparedReplacement &MacroEngine::preparedReplacementFor(const PDefine &define)
{
    auto it = mPreparedReplacements.find(define.get());
    if (it != mPreparedReplacements.end())
        return it.value();

    PreparedReplacement pooled;
    pooled.define = define;
    pooled.entries = define->replacementEntries;
    if (!define->value.isEmpty()) {
        const QStringView base = mPool->copyText(define->value);
        const int valueSize = define->value.size();
        const QChar *valueData = define->value.constData();
        auto rebind = [&](QStringView &view) {
            if (view.isEmpty())
                return;
            const ptrdiff_t off = view.data() - valueData;
            if (off >= 0 && off + view.size() <= valueSize)
                view = base.mid(static_cast<int>(off), view.size());
        };
        for (MacroReplacementEntry &entry : pooled.entries) {
            rebind(entry.token.text);
            rebind(entry.token.leadingSpace);
            rebind(entry.leadingSpace);
        }
    }
    if (define->args.isEmpty()) {
        pooled.objectTokens.reserve(pooled.entries.size());
        for (const MacroReplacementEntry &entry : pooled.entries) {
            if (entry.kind == MacroReplacementEntry::Kind::Text)
                pooled.objectTokens.append(entry.token);
        }
    }
    return mPreparedReplacements.insert(define.get(), std::move(pooled)).value();
}

const MacroReplacementList &MacroEngine::replacementEntriesFor(const PDefine &define)
{
    return preparedReplacementFor(define).entries;
}

const PDefine *MacroEngine::lookupDefine(QStringView name, quint32 hash)
{
#ifdef REDPANDA_PARSER_TEST
    ++sMacroLookupCount;
#endif
    if (mMacroIndex)
        return mMacroIndex->valuePtr(name, hash ? hash : hashIdentifierText(name));
    if (!mLookup)
        return nullptr;
    mLookupScratch = mLookup(name);
    return mLookupScratch ? &mLookupScratch : nullptr;
}

bool MacroEngine::hasActiveExpansion(const Define *define) const
{
    return define && define->activeExpansionDepth > 0;
}

static QStringView concatIntoArena(TokenTextArena &pool, QStringView a, QStringView b)
{
    const qsizetype n1 = a.size();
    const qsizetype n2 = b.size();
    QChar *dst = pool.allocateChars(n1 + n2);
    std::memcpy(dst, a.data(), static_cast<size_t>(n1) * sizeof(QChar));
    std::memcpy(dst + n1, b.data(), static_cast<size_t>(n2) * sizeof(QChar));
    return QStringView(dst, n1 + n2);
}

void MacroEngine::appendWithPendingLeadingSpace(const TokenOutput &out,
                                             const PreprocessedToken &token,
                                             QString &pendingLeadingSpace, int posChShift)
{
    if (posChShift != 0 || !pendingLeadingSpace.isEmpty()) {
        PreprocessedToken dst = token;
        if (posChShift != 0)
            dst.position.column = qMax(0, dst.position.column + posChShift);
        if (!pendingLeadingSpace.isEmpty()) {
            dst.leadingSpace = concatIntoArena(*mPool, pendingLeadingSpace, dst.leadingSpace);
            pendingLeadingSpace.clear();
        }
        out.append(std::move(dst));
        return;
    }
    out.append(token);
}

QVector<PreprocessedToken> MacroEngine::expandTokens(QVector<PreprocessedToken> tokens)
{
    QVector<PreprocessedToken> result;
    runExpansion(tokens.constData(), tokens.size(), false, TokenOutput(&result));
    return result;
}

void MacroEngine::expandCursorToSink(SourceTokenCursor *cursor,
                                     void (*emitFn)(void *, const PreprocessedToken &), void *ctx)
{
    if (!cursor)
        return;
    ++mPublicCallDepth;
    const bool savedConditionMode = mConditionMode;
    mConditionMode = false;

    const int baseFrameDepth = mFrames.size();
    Frame baseFrame;
    baseFrame.cursor = cursor;
    baseFrame.inputLines = true;
    mFrames.append(baseFrame);

    TokenOutput out(emitFn, ctx);
    QString pendingLeadingSpace;
    mLineChShift = 0;
    mShiftLine = -1;
    while (mFrames.size() > baseFrameDepth) {
        bool itemFromMacro = false;
        const PreprocessedToken *item = nextFromFrames(baseFrameDepth, nullptr, &itemFromMacro);
        if (!item)
            break;
        expandOrEmitToken(*item, out, pendingLeadingSpace, baseFrameDepth, itemFromMacro);
    }
    popFramesTo(baseFrameDepth);

    mConditionMode = savedConditionMode;
    --mPublicCallDepth;
    if (mPublicCallDepth == 0 && mFrames.isEmpty())
        mTokenArena.reset();
}

QVector<PreprocessedToken> MacroEngine::expandConditionTokens(const QVector<PreprocessedToken> &tokens)
{
    QVector<PreprocessedToken> result;
    runExpansion(tokens.constData(), tokens.size(), true, TokenOutput(&result));
    return result;
}

void MacroEngine::runExpansion(const PreprocessedToken *items, int count, bool conditionMode,
                               const TokenOutput &out)
{
    ++mPublicCallDepth;
    const bool savedConditionMode = mConditionMode;
    mConditionMode = conditionMode;
    expandSequence(items, count, out);
    mConditionMode = savedConditionMode;
    --mPublicCallDepth;
    if (mPublicCallDepth == 0 && mFrames.isEmpty())
        mTokenArena.reset();
}

void MacroEngine::expandSequence(const PreprocessedToken *items, int count,
                                 const TokenOutput &out)
{
    out.clear();
    if (count <= 0)
        return;
    out.reserve(count);

    const int baseFrameDepth = mFrames.size();
    pushRefFrame(items, count, true, false, nullptr);

    QString pendingLeadingSpace;
    mLineChShift = 0;
    mShiftLine = -1;
    while (mFrames.size() > baseFrameDepth) {
        bool itemFromMacro = false;
        const PreprocessedToken *item = nextFromFrames(baseFrameDepth, nullptr, &itemFromMacro);
        if (!item)
            break;
        expandOrEmitToken(*item, out, pendingLeadingSpace, baseFrameDepth, itemFromMacro);
    }
    popFramesTo(baseFrameDepth);
}

void MacroEngine::expandOrEmitToken(const PreprocessedToken &token,
                                      const TokenOutput &out,
                                      QString &pendingLeadingSpace, int baseFrameDepth, bool fromMacro)
{
    const int chShift = (!fromMacro && mShiftLine == token.position.line && mLineChShift != 0)
            ? mLineChShift : 0;
    if (token.kind != CppTokenizer::TokenKind::Identifier) {
        appendWithPendingLeadingSpace(out, token, pendingLeadingSpace, chShift);
        return;
    }

    if (mConditionMode) {
        if (token.text == QLatin1String("defined")) {
            handleDefined(out, token.leadingSpace, baseFrameDepth);
            return;
        }
        if (token.text == QLatin1String("__has_include")) {
            handleHasInclude(out, token.leadingSpace, false, baseFrameDepth);
            return;
        }
        if (token.text == QLatin1String("__has_include_next")) {
            handleHasInclude(out, token.leadingSpace, true, baseFrameDepth);
            return;
        }
        if (token.text == QLatin1String("__has_builtin")) {
            handleHasBuiltin(out, token.leadingSpace, baseFrameDepth);
            return;
        }
        if ((token.text == QLatin1String("__has_feature")
                || token.text == QLatin1String("__building_module"))
                && ConditionEvaluator::isConditionOperatorSupported(mCompilerType, token.text)) {
            skipFunctionAndEmitZero(out, token.leadingSpace, baseFrameDepth);
            return;
        }
        for (const AltToken &alt : alternativeTokens()) {
            if (token.text == QLatin1String(alt.from)) {
                PreprocessedToken altToken = token;
                altToken.kind = CppTokenizer::TokenKind::Operator;
                altToken.keyword = CppKeyword::None;
                altToken.text = QStringView(*alt.to);
                appendWithPendingLeadingSpace(out, altToken, pendingLeadingSpace, chShift);
                return;
            }
        }
    }

    const PDefine *found = lookupDefine(token.text, token.identifierHash);
    PDefine define = found ? *found : PDefine();
    if (define && !token.noExpand && !hasActiveExpansion(define.get())) {
        if (define->args.isEmpty()) {
            QVector<PreprocessedToken> &obj = preparedReplacementFor(define).objectTokens;
            if (obj.isEmpty()) {
                pendingLeadingSpace += token.leadingSpace;
            } else {
                SourcePosition effPos = token.position;
                effPos.column = qMax(0, effPos.column + chShift);
                if (pendingLeadingSpace.isEmpty()) {
                    obj[0].leadingSpace = token.leadingSpace;
                } else {
                    obj[0].leadingSpace = concatIntoArena(*mPool, pendingLeadingSpace,
                                                          token.leadingSpace);
                    pendingLeadingSpace.clear();
                }
#ifdef REDPANDA_PARSER_TEST
                ++sMacroExpansionCount;
#endif
                SourcePosition cursor = effPos;
                for (int i = 0; i < obj.size(); ++i) {
                    PreprocessedToken &t = obj[i];
                    t.fileName = token.fileName;
                    if (i == 0) {
                        t.position = effPos;
                    } else {
                        advancePosByText(cursor, t.leadingSpace);
                        t.position = cursor;
                    }
                    advancePosByText(cursor, t.text);
                }
                if (!fromMacro) {
                    const int endCh = cursor.line == token.position.line
                            ? cursor.column : token.position.column + token.text.size();
                    const int delta = endCh - token.position.column - token.text.size();
                    mLineChShift = (mShiftLine == token.position.line) ? mLineChShift + delta : delta;
                    mShiftLine = token.position.line;
                }
                // Safe to share obj across frames: activeExpansionDepth prevents the same
                // Define from being re-entered while a frame referencing obj is active.
                pushRefFrame(obj, false, true, define.get());
            }
            return;
        }

        // Copy before peeking next input token: on cursor-backed input frames both token
        // and next point into the same cursor-owned current token slot.
        PreprocessedToken tokenCopy = token;
        bool nextFromMacro = false;
        const PreprocessedToken *next = nextFromFrames(baseFrameDepth, nullptr, &nextFromMacro);
        if (next && isOperator(*next, QLatin1String("("))) {
            PreprocessedToken nameToken = std::move(tokenCopy);
            nameToken.position.column = qMax(0, nameToken.position.column + chShift);
            expandFunctionLike(*next, nameToken, define, out, pendingLeadingSpace, baseFrameDepth, fromMacro);
            return;
        }
        appendWithPendingLeadingSpace(out, tokenCopy, pendingLeadingSpace, chShift);
        if (next) {
            ArenaBuilder one;
            mTokenArena.append(one, *next);
            pushArenaFrame(one, nextFromMacro, nullptr);
        }
        return;
    }

    if (mConditionMode && !mExpandingConditionArgument) {
        // Any identifier left unexpanded after macro substitution (undefined,
        // self-painted, or carrying noExpand) evaluates as 0 in a condition.
        PreprocessedToken dst = token;
        dst.kind = CppTokenizer::TokenKind::IntegerLiteral;
        dst.keyword = CppKeyword::None;
        dst.text = token.text == QLatin1String("true")
                ? QStringView(oneText()) : QStringView(zeroText());
        dst.noExpand = false;
        appendWithPendingLeadingSpace(out, dst, pendingLeadingSpace, chShift);
        return;
    }

    if (define) {
        PreprocessedToken dst = token;
        dst.noExpand = true;
        appendWithPendingLeadingSpace(out, dst, pendingLeadingSpace, chShift);
    } else {
        appendWithPendingLeadingSpace(out, token, pendingLeadingSpace, chShift);
    }
}

void MacroEngine::expandFunctionLike(const PreprocessedToken &openParen,
                                            const PreprocessedToken &nameToken,
                                            const PDefine &define,
                                            const TokenOutput &out,
                                            QString &pendingLeadingSpace, int baseFrameDepth,
                                            bool fromMacro)
{
    // Keep a copy: openParen may point into a cursor's current token slot that collectArgs overwrites.
    const PreprocessedToken openParenCopy = openParen;
    QVector<ArgRange> args;
    QVector<PreprocessedToken> collected;
    const bool collectedOk = collectArgs(collected, args, baseFrameDepth);
    const bool ok = collectedOk && argumentCountMatches(define, args);
    if (!ok) {
        appendWithPendingLeadingSpace(out, nameToken, pendingLeadingSpace);
        ArenaBuilder pb;
        mTokenArena.append(pb, openParenCopy);
        for (const PreprocessedToken &t : collected)
            mTokenArena.append(pb, t);
        pushArenaFrame(pb, false, nullptr);
        return;
    }

    ArenaBuilder subOut = buildFunctionReplacement(
                define, collected, args, nameToken.fileName, nameToken.position);
    if (!fromMacro) {
        int span = 0;
        if (subOut.count > 0) {
            const PreprocessedToken &last = subOut.cur->items[subOut.cur->count - 1];
            span = (last.position.line == nameToken.position.line)
                    ? (last.position.column + last.text.size() - nameToken.position.column) : 0;
        }
        const int delta = span - nameToken.text.size();
        mLineChShift = (mShiftLine == nameToken.position.line) ? mLineChShift + delta : delta;
        mShiftLine = nameToken.position.line;
    }
    if (subOut.count == 0) {
        pendingLeadingSpace += nameToken.leadingSpace;
    } else {
        if (pendingLeadingSpace.isEmpty()) {
            subOut.head->items[0].leadingSpace = nameToken.leadingSpace;
        } else {
            subOut.head->items[0].leadingSpace = concatIntoArena(*mPool, pendingLeadingSpace,
                                                             nameToken.leadingSpace);
            pendingLeadingSpace.clear();
        }
#ifdef REDPANDA_PARSER_TEST
        ++sMacroExpansionCount;
#endif
        pushArenaFrame(subOut, true, define.get());
    }
}

bool MacroEngine::argumentCountMatches(
        const PDefine &define, const QVector<ArgRange> &args) const
{
    if (define->paramNames.isEmpty())
        return args.size() == 1 && args.at(0).isEmpty();
    const int varIndex = define->paramNames.indexOf(QStringLiteral("..."));
    const int namedCount = varIndex >= 0 ? varIndex : define->paramNames.size();
    if (varIndex < 0)
        return args.size() == namedCount;
    return args.size() >= namedCount;
}

bool MacroEngine::collectArgs(QVector<PreprocessedToken> &collected,
                                     QVector<ArgRange> &args, int baseFrameDepth)
{
    int depth = 1;
    int argStart = 0;
    bool pendingJoinWs = false;

    while (true) {
        bool crossedEol = false;
        const PreprocessedToken *item = nextFromFrames(baseFrameDepth, &crossedEol);
        if (!item)
            return false;
        if (crossedEol)
            pendingJoinWs = true;
        collected.append(*item);
        PreprocessedToken &token = collected.last();
        if (pendingJoinWs) {
            if (token.leadingSpace.isEmpty())
                token.leadingSpace = QStringView(spaceText());
            pendingJoinWs = false;
        }
        if (token.kind == CppTokenizer::TokenKind::StringLiteral
                && token.text.contains(QLatin1Char('\n'))) {
            const QStringView view = token.text;
            QChar *buf = mPool->allocateChars(view.size());
            qsizetype written = 0;
            int i = 0;
            while (i < view.size()) {
                if (view.at(i) == QLatin1Char('\n')) {
                    buf[written++] = QLatin1Char(' ');
                    while (i < view.size() && view.at(i) == QLatin1Char('\n'))
                        ++i;
                } else {
                    buf[written++] = view.at(i);
                    ++i;
                }
            }
            token.text = QStringView(buf, written);
        }
        if (token.kind == CppTokenizer::TokenKind::Operator) {
            if (token.text == QLatin1String("(")) {
                ++depth;
            } else if (token.text == QLatin1String(")")) {
                --depth;
                if (depth == 0) {
                    args.append(ArgRange{argStart, (int)collected.size() - 1});
                    return true;
                }
            } else if (token.text == QLatin1String(",") && depth == 1) {
                args.append(ArgRange{argStart, (int)collected.size() - 1});
                argStart = collected.size();
            }
        }
    }
}

MacroEngine::ArenaBuilder MacroEngine::buildFunctionReplacement(
        const PDefine &define, const QVector<PreprocessedToken> &collected,
        const QVector<ArgRange> &args,
        const QString &callFileName, const SourcePosition &callPosition)
{
    ArenaBuilder out;
    const int varIndex = define->paramNames.indexOf(QStringLiteral("..."));
    bool varArgsEmpty = false;
    QVector<PreprocessedToken> variadic;
    if (varIndex >= 0) {
        varArgsEmpty = true;
        for (int i = varIndex; i < args.size(); ++i) {
            const ArgRange &r = args.at(i);
            if (!r.isEmpty())
                varArgsEmpty = false;
            if (i > varIndex) {
                PreprocessedToken comma;
                comma.kind = CppTokenizer::TokenKind::Operator;
                comma.text = QStringView(commaText());
                comma.position = callPosition;
                variadic.append(comma);
            }
            for (int k = r.from; k < r.to; ++k)
                variadic.append(collected.at(k));
        }
    }

    const int rawArgCount = varIndex >= 0 ? varIndex + 1 : args.size();
    struct ArgCache {
        QVector<PreprocessedToken> expanded;
        QStringView stringified;
        bool hasExpanded = false;
        bool hasStringified = false;
    };
    QVector<ArgCache> argCaches(rawArgCount);
    const MacroReplacementList &repl = replacementEntriesFor(define);
    int varOptSkip = 0;

    for (const MacroReplacementEntry &entry : repl) {
        switch (entry.kind) {
        case MacroReplacementEntry::Kind::VarOptBegin:
            if (varArgsEmpty)
                ++varOptSkip;
            continue;
        case MacroReplacementEntry::Kind::VarOptEnd:
            if (varOptSkip > 0)
                --varOptSkip;
            continue;
        default:
            break;
        }
        if (varOptSkip > 0)
            continue;

        const bool hasPrevOut = out.count > 0;
        const int outStart = out.count;
        if (entry.kind == MacroReplacementEntry::Kind::Text) {
            mTokenArena.append(out, entry.token);
        } else {
            int argumentIndex = entry.argumentIndex;
            if (varIndex >= 0 && argumentIndex >= varIndex)
                argumentIndex = varIndex;
            const bool validArgument = argumentIndex >= 0
                    && argumentIndex < rawArgCount;
            const QVector<PreprocessedToken> *src = &collected;
            int from = 0, to = 0;
            if (validArgument) {
                if (varIndex >= 0 && argumentIndex == varIndex) {
                    src = &variadic;
                    to = variadic.size();
                } else {
                    from = args.at(argumentIndex).from;
                    to = args.at(argumentIndex).to;
                }
            }
            if (entry.stringize) {
                PreprocessedToken &dst = mTokenArena.emplace(out);
                dst.kind = CppTokenizer::TokenKind::StringLiteral;
                if (validArgument && argCaches[argumentIndex].hasStringified) {
                    dst.text = argCaches[argumentIndex].stringified;
                } else {
                    dst.text = stringizeToArena(*src, from, to);
                    if (validArgument) {
                        argCaches[argumentIndex].stringified = dst.text;
                        argCaches[argumentIndex].hasStringified = true;
                    }
                }
                dst.leadingSpace = entry.leadingSpace;
            } else if (!entry.pasteBefore && !entry.pasteAfter && validArgument) {
                if (!argCaches[argumentIndex].hasExpanded) {
                    const bool previousArgumentExpansion = mExpandingConditionArgument;
                    mExpandingConditionArgument = true;
#ifdef REDPANDA_PARSER_TEST
                    ++sArgumentPreExpansionCount;
#endif
                    expandSequence(src->constData() + from, to - from, TokenOutput(&argCaches[argumentIndex].expanded));
                    argCaches[argumentIndex].hasExpanded = true;
                    mExpandingConditionArgument = previousArgumentExpansion;
                }
                const QVector<PreprocessedToken> &ex = argCaches[argumentIndex].expanded;
                if (!ex.isEmpty()) {
                    PreprocessedToken &first = mTokenArena.append(out, ex.at(0));
                    first.leadingSpace = entry.leadingSpace;
                    mTokenArena.appendRange(out, ex.constData() + 1, ex.size() - 1);
                }
            } else if (validArgument && to > from) {
                mTokenArena.appendRange(out, src->constData() + from, to - from);
            }
        }

        if (entry.pasteBefore && hasPrevOut) {
            if (out.count == outStart) {
                const PreprocessedToken &lastTok = *mTokenArena.at(out, out.count - 1);
                if (isOperator(lastTok, QLatin1String(","))) {
                    --out.cur->count;
                    --out.count;
                }
            } else if (varIndex >= 0 && entry.argumentIndex >= varIndex) {
                PreprocessedToken &first = *mTokenArena.at(out, outStart);
                if (first.leadingSpace.isEmpty())
                    first.leadingSpace = QStringView(spaceText());
            } else {
                PreprocessedToken *prevTok = mTokenArena.at(out, outStart - 1);
                PreprocessedToken *curTok = mTokenArena.at(out, outStart);
                PreprocessedToken merged = mergeTokens(*prevTok, *curTok);
                const int tailCount = out.count - outStart;
                for (int i = 0; i < tailCount - 1; ++i)
                    *mTokenArena.at(out, outStart + i) = std::move(*mTokenArena.at(out, outStart + i + 1));
                --out.cur->count;
                --out.count;
                *mTokenArena.at(out, outStart - 1) = std::move(merged);
            }
        }
    }

    SourcePosition cursor = callPosition;
    int idx = 0;
    for (TokenBlock *blk = out.head; blk; blk = blk->next) {
        for (int j = 0; j < blk->count; ++j, ++idx) {
            PreprocessedToken &t = blk->items[j];
            t.fileName = callFileName;
            if (idx == 0) {
                t.position = callPosition;
            } else {
                advancePosByText(cursor, t.leadingSpace);
                t.position = cursor;
            }
            advancePosByText(cursor, t.text);
        }
    }
    return out;
}

PreprocessedToken MacroEngine::mergeTokens(const PreprocessedToken &first,
                                             const PreprocessedToken &second)
{
    QString merged;
    merged.reserve(first.text.size() + second.text.size());
    merged.append(first.text);
    merged.append(second.text);
    const QStringList lines{merged};
    SourceTokenCursor cursor(*mPool, lines, QString());
    CppTokenizer::TokenKind firstKind = CppTokenizer::TokenKind::FileEnd;
    QStringView firstText;
    bool hasFirst = false;
    if (const PreprocessedToken *t = cursor.nextToken()) {
        firstKind = t->kind;
        firstText = t->text;
        hasFirst = true;
    }
    const bool hasAfter = cursor.nextToken() != nullptr;

    PreprocessedToken token;
    token.leadingSpace = first.leadingSpace;
    token.fileName = first.fileName;
    token.position = first.position;
    if (hasFirst && !hasAfter) {
        token.kind = firstKind;
        token.text = mPool->copyText(firstText);
    } else {
        token.kind = CppTokenizer::TokenKind::Operator;
        token.text = mPool->copyText(merged);
    }
    if (token.kind == CppTokenizer::TokenKind::Identifier) {
        token.identifierHash = hashIdentifierText(token.text);
        token.keyword = lookupCppKeyword(token.identifierHash, token.text);
    }
    return token;
}

QStringView MacroEngine::stringizeToArena(const QVector<PreprocessedToken> &tokens, int from, int to) const
{
    qsizetype chars = 0;
    qsizetype escapes = 0;
    for (int i = from; i < to; ++i) {
        if (i > from && !tokens.at(i).leadingSpace.isEmpty())
            ++chars;
        const QStringView text = tokens.at(i).text;
        chars += text.size();
        for (const QChar ch : text) {
            if (ch == QLatin1Char('\\') || ch == QLatin1Char('"'))
                ++escapes;
        }
    }
    const qsizetype total = 2 + chars + escapes;
    QChar *dst = mPool->allocateChars(total);
    qsizetype at = 0;
    dst[at++] = QLatin1Char('"');
    for (int i = from; i < to; ++i) {
        if (i > from && !tokens.at(i).leadingSpace.isEmpty())
            dst[at++] = QLatin1Char(' ');
        for (const QChar ch : tokens.at(i).text) {
            if (ch == QLatin1Char('\\') || ch == QLatin1Char('"'))
                dst[at++] = QLatin1Char('\\');
            dst[at++] = ch;
        }
    }
    dst[at++] = QLatin1Char('"');
    return QStringView(dst, total);
}

PreprocessedToken MacroEngine::makeNumberToken(bool one, QStringView leadingSpace)
{
    PreprocessedToken token;
    token.kind = CppTokenizer::TokenKind::IntegerLiteral;
    token.text = one ? QStringView(oneText()) : QStringView(zeroText());
    token.leadingSpace = leadingSpace;
    return token;
}

void MacroEngine::handleDefined(const TokenOutput &out,
                                       QStringView leadingSpace, int baseFrameDepth)
{
    const PreprocessedToken *next = nextFromFrames(baseFrameDepth);
    QStringView name;
    quint32 nameHash = 0;
    bool ok = false;
    if (next != nullptr && isOperator(*next, QLatin1String("("))) {
        const PreprocessedToken *ident = nextFromFrames(baseFrameDepth);
        const PreprocessedToken *close = nextFromFrames(baseFrameDepth);
        ok = ident != nullptr && close != nullptr
                && ident->kind == CppTokenizer::TokenKind::Identifier
                && isOperator(*close, QLatin1String(")"));
        if (ok) {
            name = ident->text;
            nameHash = ident->identifierHash;
        }
    } else if (next != nullptr
               && next->kind == CppTokenizer::TokenKind::Identifier) {
        name = next->text;
        nameHash = next->identifierHash;
        ok = true;
    }

    bool defined = false;
    if (ok) {
        defined = ConditionEvaluator::isConditionOperatorSupported(mCompilerType, name)
                || lookupDefine(name, nameHash) != nullptr;
    }
    out.append(makeNumberToken(ok && defined, leadingSpace));
}

void MacroEngine::handleHasInclude(const TokenOutput &out,
                                          QStringView leadingSpace, bool includeNext, int baseFrameDepth)
{
    const PreprocessedToken *next = nextFromFrames(baseFrameDepth);
    if (next == nullptr || !isOperator(*next, QLatin1String("("))) {
        out.append(makeNumberToken(false, leadingSpace));
        return;
    }
    QVector<PreprocessedToken> args;
    int depth = 1;
    bool ok = false;
    while (true) {
        const PreprocessedToken *token = nextFromFrames(baseFrameDepth);
        if (token == nullptr)
            break;
        if (token->kind == CppTokenizer::TokenKind::Operator) {
            if (token->text == QLatin1String("(")) {
                ++depth;
            } else if (token->text == QLatin1String(")")) {
                --depth;
                if (depth == 0) {
                    ok = true;
                    break;
                }
            }
        }
        args.append(*token);
    }
    bool found = false;
    if (ok && mHasIncludeHandler)
        found = mHasIncludeHandler(args, includeNext);
    out.append(makeNumberToken(found, leadingSpace));
}

void MacroEngine::handleHasBuiltin(const TokenOutput &out,
                                          QStringView leadingSpace, int baseFrameDepth)
{
    const PreprocessedToken *next = nextFromFrames(baseFrameDepth);
    if (next == nullptr || !isOperator(*next, QLatin1String("("))) {
        out.append(makeNumberToken(false, leadingSpace));
        return;
    }
    QVector<PreprocessedToken> args;
    int depth = 1;
    bool ok = false;
    while (true) {
        const PreprocessedToken *token = nextFromFrames(baseFrameDepth);
        if (token == nullptr)
            break;
        if (token->kind == CppTokenizer::TokenKind::Operator) {
            if (token->text == QLatin1String("(")) {
                ++depth;
            } else if (token->text == QLatin1String(")")) {
                --depth;
                if (depth == 0) {
                    ok = true;
                    break;
                }
            }
        }
        args.append(*token);
    }
    QString name;
    for (const PreprocessedToken &t : args)
        name += t.text;
    name = name.trimmed();
    const bool supported = ok
            && ConditionEvaluator::isBuiltinSupportedInHasBuiltin(mCompilerType, name);
    out.append(makeNumberToken(supported, leadingSpace));
}

void MacroEngine::skipFunctionAndEmitZero(const TokenOutput &out,
                                                     QStringView leadingSpace, int baseFrameDepth)
{
    const PreprocessedToken *next = nextFromFrames(baseFrameDepth);
    if (next == nullptr || !isOperator(*next, QLatin1String("("))) {
        out.append(makeNumberToken(false, leadingSpace));
        return;
    }
    int depth = 1;
    while (depth > 0) {
        const PreprocessedToken *token = nextFromFrames(baseFrameDepth);
        if (token == nullptr)
            break;
        if (token->kind == CppTokenizer::TokenKind::Operator) {
            if (token->text == QLatin1String("("))
                ++depth;
            else if (token->text == QLatin1String(")"))
                --depth;
        }
    }
    out.append(makeNumberToken(false, leadingSpace));
}

ConditionTokenCursor::ConditionTokenCursor(MacroEngine &engine,
                                                         QVector<PreprocessedToken> input)
    : mEngine(&engine), mBaseFrameDepth(engine.mFrames.size()),
      mSavedConditionMode(engine.mConditionMode),
      mInputTokens(std::move(input))
{
    mEngine->mConditionMode = true;
    mEngine->pushRefFrame(mInputTokens, true, false, nullptr);
}

ConditionTokenCursor::~ConditionTokenCursor()
{
    mEngine->popFramesTo(mBaseFrameDepth);
    mEngine->mConditionMode = mSavedConditionMode;
    if (mEngine->mPublicCallDepth == 0 && mEngine->mFrames.isEmpty())
        mEngine->mTokenArena.reset();
}

void ConditionTokenCursor::ensureTokenBuffered() const
{
    while (mOutPos >= mOut.size() && mEngine->mFrames.size() > mBaseFrameDepth) {
        mOut.clear();
        mOutPos = 0;
        bool itemFromMacro = false;
        const PreprocessedToken *item = mEngine->nextFromFrames(mBaseFrameDepth, nullptr, &itemFromMacro);
        if (!item)
            break;
        mEngine->expandOrEmitToken(*item, MacroEngine::TokenOutput(&mOut), mPendingWs, mBaseFrameDepth, itemFromMacro);
    }
}

const PreprocessedToken *ConditionTokenCursor::next()
{
    ensureTokenBuffered();
    if (mOutPos >= mOut.size())
        return nullptr;
    return &mOut[mOutPos++];
}

bool ConditionTokenCursor::atEnd() const
{
    ensureTokenBuffered();
    return mOutPos >= mOut.size();
}

#ifdef REDPANDA_PARSER_TEST
void MacroEngine::resetCountersForTest()
{
    sArgumentPreExpansionCount = 0;
    sMacroExpansionCount = 0;
    sMacroLookupCount = 0;
    sMacroLookupKeyStringAllocations = 0;
}
int MacroEngine::argumentPreExpansionCountForTest() { return sArgumentPreExpansionCount; }
int MacroEngine::macroExpansionCountForTest() { return sMacroExpansionCount; }
int MacroEngine::macroLookupCountForTest() { return sMacroLookupCount; }
int MacroEngine::macroLookupKeyStringAllocationsForTest() { return sMacroLookupKeyStringAllocations; }
#endif
