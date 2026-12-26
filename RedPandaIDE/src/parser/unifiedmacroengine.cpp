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
#include "unifiedmacroengine.h"

#include <cstring>
#include <utility>

#include "unifiedconditionevaluator.h"
#include "unifiedsourcecursor.h"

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
        cursor.ch += text.size();
    } else {
        cursor.line += text.count(QLatin1Char('\n'));
        cursor.ch = text.size() - nl - 1;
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

bool isOperator(const UnifiedToken &t, QLatin1String text)
{
    return t.kind == CppTokenizer::TokenKind::Operator && t.text == text;
}

} // namespace

UnifiedMacroEngine::UnifiedMacroEngine(SourceManager &syntheticTexts, DefineLookup lookup,
                                       const QStringViewHashMap<PDefine> *macroIndex)
    : mPool(&syntheticTexts), mLookup(std::move(lookup)), mMacroIndex(macroIndex)
{
}

QStringList UnifiedMacroEngine::splitParameterCells(const QVector<UnifiedToken> &tokens)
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
    for (const UnifiedToken &token : tokens) {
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

void UnifiedMacroEngine::compileReplacementList(const PDefine &define)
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

    UnifiedReplacementList result;
    SourceManager tempPool;
    const QStringList lines{define->value};
    UnifiedSourceCursor cursor(tempPool, lines, QString());

    bool pendingStringize = false;
    QStringView stringizeLeadingSpace;
    bool pendingPaste = false;
    int varOptDepth = -1;

    while (const UnifiedToken *next = cursor.nextToken()) {
        const UnifiedToken &raw = *next;
        const int start = raw.position.ch;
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
                    && result.last().kind == UnifiedReplacementEntry::Kind::Argument)
                result.last().pasteAfter = true;
            pendingPaste = true;
            pendingStringize = false;
            continue;
        }
        if (raw.kind == CppTokenizer::TokenKind::Identifier
                && raw.text == QLatin1String("__VA_OPT__")) {
            UnifiedReplacementEntry entry;
            entry.kind = UnifiedReplacementEntry::Kind::VarOptBegin;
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
                    UnifiedReplacementEntry entry;
                    entry.kind = UnifiedReplacementEntry::Kind::VarOptEnd;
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

        UnifiedReplacementEntry entry;
        if (argIndex >= 0) {
            entry.kind = UnifiedReplacementEntry::Kind::Argument;
            entry.argumentIndex = argIndex;
            entry.stringize = pendingStringize;
            entry.pasteBefore = pendingPaste;
            entry.leadingSpace = pendingPaste ? QStringView()
                    : (pendingStringize ? stringizeLeadingSpace : wsView);
        } else {
            entry.kind = UnifiedReplacementEntry::Kind::Text;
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
    define->unifiedReplacement = result;
}

void UnifiedMacroEngine::pushRefFrame(const QVector<UnifiedToken> &tokens, bool inputLines,
                                      bool fromMacro, Define *expandingMacro)
{
    if (expandingMacro)
        ++expandingMacro->activeExpansionDepth;
    mFrames.append(Frame{tokens.constData(), tokens.size(), 0, fromMacro, inputLines, expandingMacro});
}

void UnifiedMacroEngine::pushArenaFrame(const ArenaBuilder &b, bool fromMacro, Define *expandingMacro)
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

UnifiedMacroEngine::TokenArena::~TokenArena()
{
    // Destroy each placement-constructed slot exactly once across all pool blocks.
    for (const std::unique_ptr<TokenBlock> &b : mBlocks) {
        for (int i = 0; i < b->constructed; ++i)
            b->items[i].~UnifiedToken();
    }
}

void UnifiedMacroEngine::TokenArena::reset()
{
    // Intentionally no destructors and no memory release here. Every slot in
    // [0, constructed) still holds a live UnifiedToken (only operator= is used
    // on reuse, which releases the old fileName ref itself), and reset() runs only
    // when all frames are popped so slots in [count, constructed) are unreferenced.
    // Invariant future code must preserve: never explicitly destruct or placement-new
    // into a slot with index < constructed; only placement-construct at index == constructed.
    for (size_t i = 0; i < mBlocks.size(); ++i)
        mBlocks[i]->count = 0;
    mNextBlock = 0;
}

UnifiedMacroEngine::TokenBlock *UnifiedMacroEngine::TokenArena::acquireBlock()
{
    if (mNextBlock < mBlocks.size()) {
        TokenBlock *b = mBlocks[mNextBlock++].get();
        b->next = nullptr;
        b->count = 0;
        return b;
    }
    std::unique_ptr<TokenBlock> b = std::unique_ptr<TokenBlock>(new TokenBlock());
    const qsizetype bytes = static_cast<qsizetype>(kBlockTokens) * static_cast<qsizetype>(sizeof(UnifiedToken));
    b->mem.reset(new char[static_cast<size_t>(bytes) + 64]);
    const uintptr_t align = static_cast<uintptr_t>(alignof(UnifiedToken));
    const uintptr_t addr = (reinterpret_cast<uintptr_t>(b->mem.get()) + align - 1) & ~(align - 1);
    b->items = reinterpret_cast<UnifiedToken *>(addr);
    TokenBlock *raw = b.get();
    mBlocks.push_back(std::move(b));
    ++mNextBlock;
    return raw;
}

UnifiedToken &UnifiedMacroEngine::TokenArena::append(ArenaBuilder &b, const UnifiedToken &t)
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
    UnifiedToken *p = &b.cur->items[idx];
    if (idx < b.cur->constructed) {
        // Slot already holds a live UnifiedToken: assign, do not placement-new over it.
        *p = t;
    } else {
        new (p) UnifiedToken(t);
        ++b.cur->constructed;
    }
    ++b.count;
    return *p;
}

UnifiedToken &UnifiedMacroEngine::TokenArena::emplace(ArenaBuilder &b)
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
    UnifiedToken *p = &b.cur->items[idx];
    if (idx < b.cur->constructed) {
        *p = UnifiedToken();
    } else {
        new (p) UnifiedToken();
        ++b.cur->constructed;
    }
    ++b.count;
    return *p;
}

void UnifiedMacroEngine::TokenArena::appendRange(ArenaBuilder &b, const UnifiedToken *src, int n)
{
    for (int i = 0; i < n; ++i)
        append(b, src[i]);
}

UnifiedToken *UnifiedMacroEngine::TokenArena::at(ArenaBuilder &b, int index)
{
    for (TokenBlock *blk = b.head; blk; blk = blk->next) {
        if (index < blk->count)
            return &blk->items[index];
        index -= blk->count;
    }
    return nullptr;
}

void UnifiedMacroEngine::popFrame()
{
    if (mFrames.isEmpty())
        return;
    Define *expandingMacro = mFrames.last().expandingMacro;
    mFrames.removeLast();
    if (expandingMacro && expandingMacro->activeExpansionDepth > 0)
        --expandingMacro->activeExpansionDepth;
}

void UnifiedMacroEngine::popFramesTo(int baseFrameDepth)
{
    while (mFrames.size() > baseFrameDepth)
        popFrame();
}

const UnifiedToken *UnifiedMacroEngine::nextFromFrames(int baseFrameDepth, bool *crossedEol, bool *itemFromMacro)
{
    while (mFrames.size() > baseFrameDepth) {
        Frame &top = mFrames.last();
        if (top.pos < top.count) {
            if (top.curBlock) {
                while (top.curBlock && top.blockPos >= top.curBlock->count) {
                    top.curBlock = top.curBlock->next;
                    top.blockPos = 0;
                }
                if (!top.curBlock)
                    break;
                const UnifiedToken *p = &top.curBlock->items[top.blockPos++];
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

UnifiedMacroEngine::PreparedReplacement &UnifiedMacroEngine::preparedReplacementFor(const PDefine &define)
{
    auto it = mPreparedReplacements.find(define.get());
    if (it != mPreparedReplacements.end())
        return it.value();

    PreparedReplacement pooled;
    pooled.define = define;
    pooled.entries = define->unifiedReplacement;
    if (!define->value.isEmpty()) {
        const QStringView base = mPool->storeSyntheticText(define->value);
        const int valueSize = define->value.size();
        const QChar *valueData = define->value.constData();
        auto rebind = [&](QStringView &view) {
            if (view.isEmpty())
                return;
            const ptrdiff_t off = view.data() - valueData;
            if (off >= 0 && off + view.size() <= valueSize)
                view = base.mid(static_cast<int>(off), view.size());
        };
        for (UnifiedReplacementEntry &entry : pooled.entries) {
            rebind(entry.token.text);
            rebind(entry.token.leadingSpace);
            rebind(entry.leadingSpace);
        }
    }
    if (define->args.isEmpty()) {
        pooled.objectTokens.reserve(pooled.entries.size());
        for (const UnifiedReplacementEntry &entry : pooled.entries) {
            if (entry.kind == UnifiedReplacementEntry::Kind::Text)
                pooled.objectTokens.append(entry.token);
        }
    }
    return mPreparedReplacements.insert(define.get(), std::move(pooled)).value();
}

const UnifiedReplacementList &UnifiedMacroEngine::replacementEntriesFor(const PDefine &define)
{
    return preparedReplacementFor(define).entries;
}

const PDefine *UnifiedMacroEngine::lookupDefine(QStringView name, quint32 hash)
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

bool UnifiedMacroEngine::hasActiveExpansion(const Define *define) const
{
    return define && define->activeExpansionDepth > 0;
}

static QStringView concatIntoArena(SourceManager &pool, QStringView a, QStringView b)
{
    const qsizetype n1 = a.size();
    const qsizetype n2 = b.size();
    QChar *dst = pool.allocate(n1 + n2);
    std::memcpy(dst, a.data(), static_cast<size_t>(n1) * sizeof(QChar));
    std::memcpy(dst + n1, b.data(), static_cast<size_t>(n2) * sizeof(QChar));
    return QStringView(dst, n1 + n2);
}

void UnifiedMacroEngine::appendWithPendingLeadingSpace(QVector<UnifiedToken> &out,
                                             const UnifiedToken &token,
                                             QString &pendingLeadingSpace, int posChShift)
{
    out.append(token);
    UnifiedToken &dst = out.last();
    if (posChShift != 0)
        dst.position.ch = qMax(0, dst.position.ch + posChShift);
    if (!pendingLeadingSpace.isEmpty()) {
        dst.leadingSpace = concatIntoArena(*mPool, pendingLeadingSpace, dst.leadingSpace);
        pendingLeadingSpace.clear();
    }
}

QVector<UnifiedToken> UnifiedMacroEngine::expandTokens(QVector<UnifiedToken> tokens)
{
    ++mPublicCallDepth;
    const bool savedConditionMode = mConditionMode;
    mConditionMode = false;
    QVector<UnifiedToken> result = expandSequence(std::move(tokens));
    mConditionMode = savedConditionMode;
    --mPublicCallDepth;
    if (mPublicCallDepth == 0 && mFrames.isEmpty())
        mTokenArena.reset();
    return result;
}

QVector<UnifiedToken> UnifiedMacroEngine::expandConditionTokens(const QVector<UnifiedToken> &tokens)
{
    ++mPublicCallDepth;
    const bool savedConditionMode = mConditionMode;
    mConditionMode = true;
    QVector<UnifiedToken> result = expandSequence(tokens);
    mConditionMode = savedConditionMode;
    --mPublicCallDepth;
    if (mPublicCallDepth == 0 && mFrames.isEmpty())
        mTokenArena.reset();
    return result;
}

QVector<UnifiedToken> UnifiedMacroEngine::expandSequence(QVector<UnifiedToken> tokens)
{
    QVector<UnifiedToken> result;
    if (tokens.isEmpty())
        return result;
    result.reserve(tokens.size());

    const int baseFrameDepth = mFrames.size();
    pushRefFrame(tokens, true, false, nullptr);

    QString pendingLeadingSpace;
    mLineChShift = 0;
    mShiftLine = -1;
    while (mFrames.size() > baseFrameDepth) {
        bool itemFromMacro = false;
        const UnifiedToken *item = nextFromFrames(baseFrameDepth, nullptr, &itemFromMacro);
        if (!item)
            break;
        expandOrEmitToken(*item, result, pendingLeadingSpace, baseFrameDepth, itemFromMacro);
    }
    popFramesTo(baseFrameDepth);
    return result;
}

void UnifiedMacroEngine::expandOrEmitToken(const UnifiedToken &token,
                                      QVector<UnifiedToken> &out,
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
                && UnifiedConditionEvaluator::isConditionOperatorSupported(mCompilerType, token.text)) {
            skipFunctionAndEmitZero(out, token.leadingSpace, baseFrameDepth);
            return;
        }
        for (const AltToken &alt : alternativeTokens()) {
            if (token.text == QLatin1String(alt.from)) {
                appendWithPendingLeadingSpace(out, token, pendingLeadingSpace, chShift);
                out.last().kind = CppTokenizer::TokenKind::Operator;
                out.last().text = QStringView(*alt.to);
                return;
            }
        }
    }

    const PDefine *found = lookupDefine(token.text, token.identifierHash);
    PDefine define = found ? *found : PDefine();
    if (define && !token.noExpand && !hasActiveExpansion(define.get())) {
        if (define->args.isEmpty()) {
            QVector<UnifiedToken> &obj = preparedReplacementFor(define).objectTokens;
            if (obj.isEmpty()) {
                pendingLeadingSpace += token.leadingSpace;
            } else {
                SourcePosition effPos = token.position;
                effPos.ch = qMax(0, effPos.ch + chShift);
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
                    UnifiedToken &t = obj[i];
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
                            ? cursor.ch : token.position.ch + token.text.size();
                    const int delta = endCh - token.position.ch - token.text.size();
                    mLineChShift = (mShiftLine == token.position.line) ? mLineChShift + delta : delta;
                    mShiftLine = token.position.line;
                }
                // Safe to share obj across frames: activeExpansionDepth prevents the same
                // Define from being re-entered while a frame referencing obj is active.
                pushRefFrame(obj, false, true, define.get());
            }
            return;
        }

        bool nextFromMacro = false;
        const UnifiedToken *next = nextFromFrames(baseFrameDepth, nullptr, &nextFromMacro);
        if (next && isOperator(*next, QLatin1String("("))) {
            UnifiedToken nameToken = token;
            nameToken.position.ch = qMax(0, nameToken.position.ch + chShift);
            expandFunctionLike(*next, nameToken, define, out, pendingLeadingSpace, baseFrameDepth, fromMacro);
            return;
        }
        appendWithPendingLeadingSpace(out, token, pendingLeadingSpace, chShift);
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
        appendWithPendingLeadingSpace(out, token, pendingLeadingSpace, chShift);
        UnifiedToken &dst = out.last();
        dst.kind = CppTokenizer::TokenKind::IntegerLiteral;
        dst.text = token.text == QLatin1String("true")
                ? QStringView(oneText()) : QStringView(zeroText());
        dst.noExpand = false;
        return;
    }

    appendWithPendingLeadingSpace(out, token, pendingLeadingSpace, chShift);
    if (define)
        out.last().noExpand = true;
}

void UnifiedMacroEngine::expandFunctionLike(const UnifiedToken &openParen,
                                            const UnifiedToken &nameToken,
                                            const PDefine &define,
                                            QVector<UnifiedToken> &out,
                                            QString &pendingLeadingSpace, int baseFrameDepth,
                                            bool fromMacro)
{
    QVector<ArgRange> args;
    QVector<UnifiedToken> collected;
    const bool collectedOk = collectArgs(collected, args, baseFrameDepth);
    const bool ok = collectedOk && argumentCountMatches(define, args);
    if (!ok) {
        appendWithPendingLeadingSpace(out, nameToken, pendingLeadingSpace);
        ArenaBuilder pb;
        mTokenArena.append(pb, openParen);
        for (const UnifiedToken &t : collected)
            mTokenArena.append(pb, t);
        pushArenaFrame(pb, false, nullptr);
        return;
    }

    ArenaBuilder subOut = buildFunctionReplacement(
                define, collected, args, nameToken.fileName, nameToken.position);
    if (!fromMacro) {
        int span = 0;
        if (subOut.count > 0) {
            const UnifiedToken &last = subOut.cur->items[subOut.cur->count - 1];
            span = (last.position.line == nameToken.position.line)
                    ? (last.position.ch + last.text.size() - nameToken.position.ch) : 0;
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

bool UnifiedMacroEngine::argumentCountMatches(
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

bool UnifiedMacroEngine::collectArgs(QVector<UnifiedToken> &collected,
                                     QVector<ArgRange> &args, int baseFrameDepth)
{
    int depth = 1;
    int argStart = 0;
    bool pendingJoinWs = false;

    while (true) {
        bool crossedEol = false;
        const UnifiedToken *item = nextFromFrames(baseFrameDepth, &crossedEol);
        if (!item)
            return false;
        if (crossedEol)
            pendingJoinWs = true;
        collected.append(*item);
        UnifiedToken &token = collected.last();
        if (pendingJoinWs) {
            if (token.leadingSpace.isEmpty())
                token.leadingSpace = QStringView(spaceText());
            pendingJoinWs = false;
        }
        if (token.kind == CppTokenizer::TokenKind::StringLiteral
                && token.text.contains(QLatin1Char('\n'))) {
            const QStringView view = token.text;
            QChar *buf = mPool->allocate(view.size());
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
                    args.append(ArgRange{argStart, collected.size() - 1});
                    return true;
                }
            } else if (token.text == QLatin1String(",") && depth == 1) {
                args.append(ArgRange{argStart, collected.size() - 1});
                argStart = collected.size();
            }
        }
    }
}

UnifiedMacroEngine::ArenaBuilder UnifiedMacroEngine::buildFunctionReplacement(
        const PDefine &define, const QVector<UnifiedToken> &collected,
        const QVector<ArgRange> &args,
        const QString &callFileName, const SourcePosition &callPosition)
{
    ArenaBuilder out;
    const int varIndex = define->paramNames.indexOf(QStringLiteral("..."));
    bool varArgsEmpty = false;
    QVector<UnifiedToken> variadic;
    if (varIndex >= 0) {
        varArgsEmpty = true;
        for (int i = varIndex; i < args.size(); ++i) {
            const ArgRange &r = args.at(i);
            if (!r.isEmpty())
                varArgsEmpty = false;
            if (i > varIndex) {
                UnifiedToken comma;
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
        QVector<UnifiedToken> expanded;
        QStringView stringified;
        bool hasExpanded = false;
        bool hasStringified = false;
    };
    QVector<ArgCache> argCaches(rawArgCount);
    const UnifiedReplacementList &repl = replacementEntriesFor(define);
    int varOptSkip = 0;

    for (const UnifiedReplacementEntry &entry : repl) {
        switch (entry.kind) {
        case UnifiedReplacementEntry::Kind::VarOptBegin:
            if (varArgsEmpty)
                ++varOptSkip;
            continue;
        case UnifiedReplacementEntry::Kind::VarOptEnd:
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
        if (entry.kind == UnifiedReplacementEntry::Kind::Text) {
            mTokenArena.append(out, entry.token);
        } else {
            int argumentIndex = entry.argumentIndex;
            if (varIndex >= 0 && argumentIndex >= varIndex)
                argumentIndex = varIndex;
            const bool validArgument = argumentIndex >= 0
                    && argumentIndex < rawArgCount;
            const QVector<UnifiedToken> *src = &collected;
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
                UnifiedToken &dst = mTokenArena.emplace(out);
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
                    argCaches[argumentIndex].expanded = expandSequence(src->mid(from, to - from));
                    argCaches[argumentIndex].hasExpanded = true;
                    mExpandingConditionArgument = previousArgumentExpansion;
                }
                const QVector<UnifiedToken> &ex = argCaches[argumentIndex].expanded;
                if (!ex.isEmpty()) {
                    UnifiedToken &first = mTokenArena.append(out, ex.at(0));
                    first.leadingSpace = entry.leadingSpace;
                    mTokenArena.appendRange(out, ex.constData() + 1, ex.size() - 1);
                }
            } else if (validArgument && to > from) {
                mTokenArena.appendRange(out, src->constData() + from, to - from);
            }
        }

        if (entry.pasteBefore && hasPrevOut) {
            if (out.count == outStart) {
                const UnifiedToken &lastTok = *mTokenArena.at(out, out.count - 1);
                if (isOperator(lastTok, QLatin1String(","))) {
                    --out.cur->count;
                    --out.count;
                }
            } else if (varIndex >= 0 && entry.argumentIndex >= varIndex) {
                UnifiedToken &first = *mTokenArena.at(out, outStart);
                if (first.leadingSpace.isEmpty())
                    first.leadingSpace = QStringView(spaceText());
            } else {
                UnifiedToken *prevTok = mTokenArena.at(out, outStart - 1);
                UnifiedToken *curTok = mTokenArena.at(out, outStart);
                UnifiedToken merged = mergeTokens(*prevTok, *curTok);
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
            UnifiedToken &t = blk->items[j];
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

UnifiedToken UnifiedMacroEngine::mergeTokens(const UnifiedToken &first,
                                             const UnifiedToken &second)
{
    QString merged;
    merged.reserve(first.text.size() + second.text.size());
    merged.append(first.text);
    merged.append(second.text);
    const QStringList lines{merged};
    UnifiedSourceCursor cursor(*mPool, lines, QString());
    CppTokenizer::TokenKind firstKind = CppTokenizer::TokenKind::FileEnd;
    QStringView firstText;
    bool hasFirst = false;
    if (const UnifiedToken *t = cursor.nextToken()) {
        firstKind = t->kind;
        firstText = t->text;
        hasFirst = true;
    }
    const bool hasAfter = cursor.nextToken() != nullptr;

    UnifiedToken token;
    token.leadingSpace = first.leadingSpace;
    token.fileName = first.fileName;
    token.position = first.position;
    if (hasFirst && !hasAfter) {
        token.kind = firstKind;
        token.text = mPool->storeSyntheticText(firstText);
    } else {
        token.kind = CppTokenizer::TokenKind::Operator;
        token.text = mPool->storeSyntheticText(merged);
    }
    if (token.kind == CppTokenizer::TokenKind::Identifier)
        token.identifierHash = hashIdentifierText(token.text);
    return token;
}

QStringView UnifiedMacroEngine::stringizeToArena(const QVector<UnifiedToken> &tokens, int from, int to) const
{
    qsizetype chars = 0;
    qsizetype escapes = 0;
    auto countPiece = [&](QStringView piece) {
        chars += piece.size();
        for (const QChar ch : piece) {
            if (ch == QLatin1Char('\\') || ch == QLatin1Char('"'))
                ++escapes;
        }
    };
    for (int i = from; i < to; ++i) {
        const UnifiedToken &token = tokens.at(i);
        countPiece(token.leadingSpace);
        countPiece(token.text);
    }
    const qsizetype total = 2 + chars + escapes;
    QChar *dst = mPool->allocate(total);
    qsizetype at = 0;
    dst[at++] = QLatin1Char('"');
    auto writePiece = [&](QStringView piece) {
        for (const QChar ch : piece) {
            if (ch == QLatin1Char('\\') || ch == QLatin1Char('"'))
                dst[at++] = QLatin1Char('\\');
            dst[at++] = ch;
        }
    };
    for (int i = from; i < to; ++i) {
        const UnifiedToken &token = tokens.at(i);
        writePiece(token.leadingSpace);
        writePiece(token.text);
    }
    dst[at++] = QLatin1Char('"');
    return QStringView(dst, total);
}

UnifiedToken UnifiedMacroEngine::makeNumberToken(bool one, QStringView leadingSpace)
{
    UnifiedToken token;
    token.kind = CppTokenizer::TokenKind::IntegerLiteral;
    token.text = one ? QStringView(oneText()) : QStringView(zeroText());
    token.leadingSpace = leadingSpace;
    return token;
}

void UnifiedMacroEngine::handleDefined(QVector<UnifiedToken> &out,
                                       QStringView leadingSpace, int baseFrameDepth)
{
    const UnifiedToken *next = nextFromFrames(baseFrameDepth);
    QStringView name;
    quint32 nameHash = 0;
    bool ok = false;
    if (next != nullptr && isOperator(*next, QLatin1String("("))) {
        const UnifiedToken *ident = nextFromFrames(baseFrameDepth);
        const UnifiedToken *close = nextFromFrames(baseFrameDepth);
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
        defined = UnifiedConditionEvaluator::isConditionOperatorSupported(mCompilerType, name)
                || lookupDefine(name, nameHash) != nullptr;
    }
    out.append(makeNumberToken(ok && defined, leadingSpace));
}

void UnifiedMacroEngine::handleHasInclude(QVector<UnifiedToken> &out,
                                          QStringView leadingSpace, bool includeNext, int baseFrameDepth)
{
    const UnifiedToken *next = nextFromFrames(baseFrameDepth);
    if (next == nullptr || !isOperator(*next, QLatin1String("("))) {
        out.append(makeNumberToken(false, leadingSpace));
        return;
    }
    QVector<UnifiedToken> args;
    int depth = 1;
    bool ok = false;
    while (true) {
        const UnifiedToken *token = nextFromFrames(baseFrameDepth);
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

void UnifiedMacroEngine::handleHasBuiltin(QVector<UnifiedToken> &out,
                                          QStringView leadingSpace, int baseFrameDepth)
{
    const UnifiedToken *next = nextFromFrames(baseFrameDepth);
    if (next == nullptr || !isOperator(*next, QLatin1String("("))) {
        out.append(makeNumberToken(false, leadingSpace));
        return;
    }
    QVector<UnifiedToken> args;
    int depth = 1;
    bool ok = false;
    while (true) {
        const UnifiedToken *token = nextFromFrames(baseFrameDepth);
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
    for (const UnifiedToken &t : args)
        name += t.text;
    name = name.trimmed();
    const bool supported = ok
            && UnifiedConditionEvaluator::isBuiltinSupportedInHasBuiltin(mCompilerType, name);
    out.append(makeNumberToken(supported, leadingSpace));
}

void UnifiedMacroEngine::skipFunctionAndEmitZero(QVector<UnifiedToken> &out,
                                                     QStringView leadingSpace, int baseFrameDepth)
{
    const UnifiedToken *next = nextFromFrames(baseFrameDepth);
    if (next == nullptr || !isOperator(*next, QLatin1String("("))) {
        out.append(makeNumberToken(false, leadingSpace));
        return;
    }
    int depth = 1;
    while (depth > 0) {
        const UnifiedToken *token = nextFromFrames(baseFrameDepth);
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

UnifiedConditionTokenCursor::UnifiedConditionTokenCursor(UnifiedMacroEngine &engine,
                                                         QVector<UnifiedToken> input)
    : mEngine(&engine), mBaseFrameDepth(engine.mFrames.size()),
      mSavedConditionMode(engine.mConditionMode),
      mInputTokens(std::move(input))
{
    mEngine->mConditionMode = true;
    mEngine->pushRefFrame(mInputTokens, true, false, nullptr);
}

UnifiedConditionTokenCursor::~UnifiedConditionTokenCursor()
{
    mEngine->popFramesTo(mBaseFrameDepth);
    mEngine->mConditionMode = mSavedConditionMode;
    if (mEngine->mPublicCallDepth == 0 && mEngine->mFrames.isEmpty())
        mEngine->mTokenArena.reset();
}

void UnifiedConditionTokenCursor::ensureTokenBuffered() const
{
    while (mOutPos >= mOut.size() && mEngine->mFrames.size() > mBaseFrameDepth) {
        mOut.clear();
        mOutPos = 0;
        bool itemFromMacro = false;
        const UnifiedToken *item = mEngine->nextFromFrames(mBaseFrameDepth, nullptr, &itemFromMacro);
        if (!item)
            break;
        mEngine->expandOrEmitToken(*item, mOut, mPendingWs, mBaseFrameDepth, itemFromMacro);
    }
}

const UnifiedToken *UnifiedConditionTokenCursor::next()
{
    ensureTokenBuffered();
    if (mOutPos >= mOut.size())
        return nullptr;
    return &mOut[mOutPos++];
}

bool UnifiedConditionTokenCursor::atEnd() const
{
    ensureTokenBuffered();
    return mOutPos >= mOut.size();
}

#ifdef REDPANDA_PARSER_TEST
void UnifiedMacroEngine::resetCountersForTest()
{
    sArgumentPreExpansionCount = 0;
    sMacroExpansionCount = 0;
    sMacroLookupCount = 0;
    sMacroLookupKeyStringAllocations = 0;
}
int UnifiedMacroEngine::argumentPreExpansionCountForTest() { return sArgumentPreExpansionCount; }
int UnifiedMacroEngine::macroExpansionCountForTest() { return sMacroExpansionCount; }
int UnifiedMacroEngine::macroLookupCountForTest() { return sMacroLookupCount; }
int UnifiedMacroEngine::macroLookupKeyStringAllocationsForTest() { return sMacroLookupKeyStringAllocations; }
#endif
