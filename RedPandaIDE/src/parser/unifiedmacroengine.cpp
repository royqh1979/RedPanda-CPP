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

#include <utility>

#include "unifiedconditionevaluator.h"
#include "unifiedsourcecursor.h"

namespace {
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

void assignSequentialPos(QVector<UnifiedToken> &tokens, const SourcePosition &startPos)
{
    SourcePosition cursor = startPos;
    for (int i = 0; i < tokens.size(); ++i) {
        UnifiedToken &t = tokens[i];
        if (i == 0) {
            t.pos = startPos;
        } else {
            advancePosByText(cursor, t.leadingSpace);
            t.pos = cursor;
        }
        advancePosByText(cursor, t.text);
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

UnifiedMacroEngine::UnifiedMacroEngine(SourceManager &syntheticTexts, DefineLookup lookup)
    : mPool(&syntheticTexts), mLookup(std::move(lookup))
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

void UnifiedMacroEngine::compileDefine(const PDefine &define)
{
    if (!define)
        return;
    if (define->args.size() >= 2 && define->args.startsWith(QLatin1Char('('))
            && define->args.endsWith(QLatin1Char(')'))) {
        define->paramNames = splitMacroParams(
                    define->args.mid(1, define->args.size() - 2));
    } else {
        define->paramNames.clear();
    }

    UnifiedReplacementList result;
    SourceManager tempPool;
    const QStringList lines{define->value};
    UnifiedSourceCursor cursor(tempPool, lines, QString());

    bool pendingStringize = false;
    QStringView stringizeWhitespace;
    bool pendingPaste = false;
    int varOptDepth = -1;

    while (const UnifiedToken *next = cursor.nextToken()) {
        const UnifiedToken &raw = *next;
        const int start = raw.pos.ch;
        const int len = raw.text.size();
        Q_ASSERT(raw.pos.line == 0);
        Q_ASSERT(start >= 0 && start + len <= define->value.size());
        QStringView spellingView(define->value.constData() + start, len);
        Q_ASSERT(spellingView == raw.text);

        const int wsLen = raw.leadingSpace.size();
        QStringView wsView;
        if (wsLen > 0 && start >= wsLen)
            wsView = QStringView(define->value.constData() + (start - wsLen), wsLen);

        if (isOperator(raw, QLatin1String("#"))) {
            pendingStringize = true;
            stringizeWhitespace = wsView;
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
            argIndex = define->paramNames.indexOf(spellingView.toString());
            if (argIndex < 0 && raw.text == QLatin1String("__VA_ARGS__"))
                argIndex = define->paramNames.indexOf(QStringLiteral("..."));
        }

        UnifiedReplacementEntry entry;
        if (argIndex >= 0) {
            entry.kind = UnifiedReplacementEntry::Kind::Argument;
            entry.argumentIndex = argIndex;
            entry.stringize = pendingStringize;
            entry.pasteBefore = pendingPaste;
            entry.whitespaceBefore = pendingPaste ? QStringView()
                    : (pendingStringize ? stringizeWhitespace : wsView);
        } else {
            entry.kind = UnifiedReplacementEntry::Kind::Text;
            entry.token = raw;
            entry.token.text = spellingView;
            entry.token.fileName.clear();
            entry.token.pos = SourcePosition{};
            entry.token.leadingSpace = pendingPaste ? QStringView() : wsView;
            entry.token.matchIndex = -1;
            entry.pasteBefore = pendingPaste;
        }
        result.append(entry);
        pendingStringize = false;
        pendingPaste = false;
    }
    define->unifiedReplacement = result;
}

QVector<UnifiedMacroEngine::Item> UnifiedMacroEngine::makeInputItems(
        QVector<UnifiedToken> tokens)
{
    QVector<Item> items;
    items.reserve(tokens.size() + 1);
    for (int i = 0; i < tokens.size(); ++i) {
        if (i > 0 && tokens.at(i).atBol) {
            Item eol;
            eol.eol = true;
            items.append(eol);
        }
        items.append(Item{std::move(tokens[i]), false});
    }
    Item trailingEol;
    trailingEol.eol = true;
    items.append(trailingEol);
    return items;
}

void UnifiedMacroEngine::pushFrame(QVector<Item> items, const Define *paint)
{
    if (paint)
        mActiveCounts[paint] += 1;
    mItemArena.emplace_back(std::move(items));
    const QVector<Item> &stored = mItemArena.back();
    mFrames.append(Frame{stored.constData(), stored.size(), 0, paint});
}

void UnifiedMacroEngine::popFrame()
{
    if (mFrames.isEmpty())
        return;
    const Define *paint = mFrames.last().paint;
    mFrames.removeLast();
    if (paint) {
        auto it = mActiveCounts.find(paint);
        if (it != mActiveCounts.end()) {
            if (*it <= 1)
                mActiveCounts.erase(it);
            else
                --(*it);
        }
    }
}

void UnifiedMacroEngine::popFramesTo(int floor)
{
    while (mFrames.size() > floor)
        popFrame();
}

const UnifiedMacroEngine::Item *UnifiedMacroEngine::nextItem(int floor)
{
    while (mFrames.size() > floor) {
        Frame &top = mFrames.last();
        if (top.pos < top.count)
            return top.items + top.pos++;
        popFrame();
    }
    return nullptr;
}

const UnifiedToken *UnifiedMacroEngine::nextNonEolToken(int floor)
{
    while (true) {
        const Item *item = nextItem(floor);
        if (!item)
            return nullptr;
        if (!item->eol)
            return &item->token;
    }
}

const UnifiedReplacementList &UnifiedMacroEngine::replacementFor(const PDefine &define)
{
    auto it = mPooledReplacements.constFind(define.get());
    if (it != mPooledReplacements.constEnd())
        return it.value().entries;

    UnifiedReplacementList copy = define->unifiedReplacement;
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
        for (UnifiedReplacementEntry &entry : copy) {
            rebind(entry.token.text);
            rebind(entry.token.leadingSpace);
            rebind(entry.whitespaceBefore);
        }
    }
    PooledReplacement pooled{define, std::move(copy)};
    return mPooledReplacements.insert(define.get(), std::move(pooled)).value().entries;
}

PDefine UnifiedMacroEngine::lookupDefine(QStringView name)
{
#ifdef REDPANDA_PARSER_TEST
    ++sMacroLookupCount;
#endif
    if (!mLookup)
        return PDefine();
    return mLookup(name);
}

bool UnifiedMacroEngine::isPainted(const Define *define) const
{
    return define && mActiveCounts.value(define, 0) > 0;
}

void UnifiedMacroEngine::appendWithPendingWs(QVector<UnifiedToken> &out,
                                             const UnifiedToken &token,
                                             QString &pendingWhitespace, int posChShift)
{
    out.append(token);
    UnifiedToken &dst = out.last();
    if (posChShift != 0)
        dst.pos.ch = qMax(0, dst.pos.ch + posChShift);
    if (!pendingWhitespace.isEmpty()) {
        dst.leadingSpace = mPool->storeSyntheticText(pendingWhitespace + dst.leadingSpace.toString());
        pendingWhitespace.clear();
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
        mItemArena.clear();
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
        mItemArena.clear();
    return result;
}

QVector<UnifiedToken> UnifiedMacroEngine::expandSequence(QVector<UnifiedToken> tokens)
{
    QVector<UnifiedToken> result;
    if (tokens.isEmpty())
        return result;

    const int floor = mFrames.size();
    pushFrame(makeInputItems(std::move(tokens)), nullptr);

    QString pendingWhitespace;
    mLineChShift = 0;
    mShiftLine = -1;
    while (mFrames.size() > floor) {
        const Item *item = nextItem(floor);
        if (!item)
            break;
        if (item->eol)
            continue;
        processToken(item->token, result, pendingWhitespace, floor, item->fromMacro);
    }
    popFramesTo(floor);
    return result;
}

void UnifiedMacroEngine::processToken(const UnifiedToken &token,
                                      QVector<UnifiedToken> &out,
                                      QString &pendingWhitespace, int floor, bool fromMacro)
{
    const int chShift = (!fromMacro && mShiftLine == token.pos.line && mLineChShift != 0)
            ? mLineChShift : 0;
    if (token.kind != CppTokenizer::TokenKind::Identifier) {
        appendWithPendingWs(out, token, pendingWhitespace, chShift);
        return;
    }

    if (mConditionMode) {
        if (token.text == QLatin1String("defined")) {
            handleDefined(out, token.leadingSpace, floor);
            return;
        }
        if (token.text == QLatin1String("__has_include")) {
            handleHasInclude(out, token.leadingSpace, false, floor);
            return;
        }
        if (token.text == QLatin1String("__has_include_next")) {
            handleHasInclude(out, token.leadingSpace, true, floor);
            return;
        }
        if (token.text == QLatin1String("__has_builtin")) {
            handleHasBuiltin(out, token.leadingSpace, floor);
            return;
        }
        if ((token.text == QLatin1String("__has_feature")
                || token.text == QLatin1String("__building_module"))
                && UnifiedConditionEvaluator::supportsConditionBuiltin(mCompilerType, token.text)) {
            handleZeroConditionFunction(out, token.leadingSpace, floor);
            return;
        }
        for (const AltToken &alt : alternativeTokens()) {
            if (token.text == QLatin1String(alt.from)) {
                appendWithPendingWs(out, token, pendingWhitespace, chShift);
                out.last().kind = CppTokenizer::TokenKind::Operator;
                out.last().text = QStringView(*alt.to);
                return;
            }
        }
    }

    PDefine define = lookupDefine(token.text);
    if (define && !token.noExpand && !isPainted(define.get())) {
        if (define->args.isEmpty()) {
            const UnifiedReplacementList &repl = replacementFor(define);
            QVector<Item> replacement;
            replacement.reserve(repl.size());
            SourcePosition effPos = token.pos;
            effPos.ch = qMax(0, effPos.ch + chShift);
            for (const UnifiedReplacementEntry &entry : repl) {
                if (entry.kind != UnifiedReplacementEntry::Kind::Text)
                    continue;
                UnifiedToken t = entry.token;
                t.fileName = token.fileName;
                t.pos = effPos;
                replacement.append(Item{t, false, true});
            }
            if (replacement.isEmpty()) {
                pendingWhitespace += token.leadingSpace;
            } else {
                if (pendingWhitespace.isEmpty()) {
                    replacement[0].token.leadingSpace = token.leadingSpace;
                } else {
                    QString mergedWs = pendingWhitespace;
                    mergedWs.append(token.leadingSpace);
                    replacement[0].token.leadingSpace = mPool->storeSyntheticText(std::move(mergedWs));
                    pendingWhitespace.clear();
                }
#ifdef REDPANDA_PARSER_TEST
                ++sMacroExpansionCount;
#endif
                SourcePosition cursor = effPos;
                for (int i = 0; i < replacement.size(); ++i) {
                    UnifiedToken &t = replacement[i].token;
                    if (i == 0) {
                        t.pos = effPos;
                    } else {
                        advancePosByText(cursor, t.leadingSpace);
                        t.pos = cursor;
                    }
                    advancePosByText(cursor, t.text);
                }
                if (!fromMacro) {
                    const int endCh = cursor.line == token.pos.line
                            ? cursor.ch : token.pos.ch + token.text.size();
                    const int delta = endCh - token.pos.ch - token.text.size();
                    mLineChShift = (mShiftLine == token.pos.line) ? mLineChShift + delta : delta;
                    mShiftLine = token.pos.line;
                }
                pushFrame(std::move(replacement), define.get());
            }
            return;
        }

        QVector<Item> peeked;
        const Item *next = nullptr;
        while (true) {
            next = nextItem(floor);
            if (!next)
                break;
            peeked.append(*next);
            if (!next->eol)
                break;
        }
        if (next && !next->eol && isOperator(next->token, QLatin1String("("))) {
            UnifiedToken nameToken = token;
            nameToken.pos.ch = qMax(0, nameToken.pos.ch + chShift);
            expandFunctionLike(next->token, nameToken, define, out, pendingWhitespace, floor, fromMacro);
            return;
        }
        appendWithPendingWs(out, token, pendingWhitespace, chShift);
        if (!peeked.isEmpty())
            pushFrame(std::move(peeked), nullptr);
        return;
    }

    if (mConditionMode && !mConditionArgumentExpansion) {
        // Any identifier left unexpanded after macro substitution (undefined,
        // self-painted, or carrying noExpand) evaluates as 0 in a condition.
        appendWithPendingWs(out, token, pendingWhitespace, chShift);
        UnifiedToken &dst = out.last();
        dst.kind = CppTokenizer::TokenKind::IntegerLiteral;
        dst.text = token.text == QLatin1String("true")
                ? QStringView(oneText()) : QStringView(zeroText());
        dst.noExpand = false;
        return;
    }

    appendWithPendingWs(out, token, pendingWhitespace, chShift);
    if (define)
        out.last().noExpand = true;
}

void UnifiedMacroEngine::expandFunctionLike(const UnifiedToken &openParen,
                                            const UnifiedToken &nameToken,
                                            const PDefine &define,
                                            QVector<UnifiedToken> &out,
                                            QString &pendingWhitespace, int floor,
                                            bool fromMacro)
{
    QVector<QVector<UnifiedToken>> args;
    QVector<UnifiedToken> collected;
    int firstEolIndex = -1;
    const bool collectedOk = collectArgs(collected, args, firstEolIndex, floor);
    const bool ok = collectedOk && argumentCountMatches(define, args);
    if (!ok) {
        appendWithPendingWs(out, nameToken, pendingWhitespace);
        QVector<Item> pushBack;
        pushBack.reserve(collected.size() + 1);
        pushBack.append(Item{openParen, false});
        for (const UnifiedToken &t : collected)
            pushBack.append(Item{t, false});
        if (!pushBack.isEmpty())
            pushFrame(std::move(pushBack), nullptr);
        return;
    }

    QVector<UnifiedToken> replacement = substitute(
                define, args, nameToken.fileName, nameToken.pos);
    if (!fromMacro) {
        int span = 0;
        if (!replacement.isEmpty()) {
            const UnifiedToken &last = replacement.last();
            span = (last.pos.line == nameToken.pos.line)
                    ? (last.pos.ch + last.text.size() - nameToken.pos.ch) : 0;
        }
        const int delta = span - nameToken.text.size();
        mLineChShift = (mShiftLine == nameToken.pos.line) ? mLineChShift + delta : delta;
        mShiftLine = nameToken.pos.line;
    }
    if (replacement.isEmpty()) {
        pendingWhitespace += nameToken.leadingSpace;
    } else {
        if (pendingWhitespace.isEmpty()) {
            replacement[0].leadingSpace = nameToken.leadingSpace;
        } else {
            QString mergedWs = pendingWhitespace;
            mergedWs.append(nameToken.leadingSpace);
            replacement[0].leadingSpace = mPool->storeSyntheticText(std::move(mergedWs));
            pendingWhitespace.clear();
        }
#ifdef REDPANDA_PARSER_TEST
        ++sMacroExpansionCount;
#endif
        QVector<Item> items;
        items.reserve(replacement.size());
        for (const UnifiedToken &t : replacement)
            items.append(Item{t, false, true});
        pushFrame(std::move(items), define.get());
    }
}

bool UnifiedMacroEngine::argumentCountMatches(
        const PDefine &define, const QVector<QVector<UnifiedToken>> &args) const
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
                                     QVector<QVector<UnifiedToken>> &args,
                                     int &firstEolIndex, int floor)
{
    int depth = 1;
    QVector<UnifiedToken> current;
    bool pendingJoinWs = false;

    while (true) {
        const Item *item = nextItem(floor);
        if (!item)
            return false;
        if (item->eol) {
            if (firstEolIndex < 0)
                firstEolIndex = collected.size();
            pendingJoinWs = true;
            continue;
        }
        UnifiedToken token = item->token;
        if (pendingJoinWs) {
            if (token.leadingSpace.isEmpty())
                token.leadingSpace = QStringView(spaceText());
            pendingJoinWs = false;
        }
        if (token.kind == CppTokenizer::TokenKind::StringLiteral
                && token.text.contains(QLatin1Char('\n'))) {
            QString normalized;
            const QStringView view = token.text;
            normalized.reserve(view.size());
            int i = 0;
            while (i < view.size()) {
                if (view.at(i) == QLatin1Char('\n')) {
                    normalized.append(QLatin1Char(' '));
                    while (i < view.size() && view.at(i) == QLatin1Char('\n'))
                        ++i;
                } else {
                    normalized.append(view.at(i));
                    ++i;
                }
            }
            token.text = mPool->storeSyntheticText(normalized);
        }
        collected.append(token);
        if (token.kind == CppTokenizer::TokenKind::Operator) {
            if (token.text == QLatin1String("(")) {
                ++depth;
            } else if (token.text == QLatin1String(")")) {
                --depth;
                if (depth == 0) {
                    args.append(current);
                    return true;
                }
            } else if (token.text == QLatin1String(",") && depth == 1) {
                args.append(current);
                current.clear();
                continue;
            }
        }
        current.append(token);
    }
}

QVector<UnifiedToken> UnifiedMacroEngine::substitute(
        const PDefine &define, const QVector<QVector<UnifiedToken>> &args,
        const QString &callFileName, const SourcePosition &callPosition)
{
    QVector<UnifiedToken> out;
    const int varIndex = define->paramNames.indexOf(QStringLiteral("..."));
    QVector<QVector<UnifiedToken>> rawArguments = args;
    bool varArgsEmpty = false;
    if (varIndex >= 0) {
        varArgsEmpty = true;
        QVector<UnifiedToken> variadic;
        for (int i = varIndex; i < args.size(); ++i) {
            if (!args.at(i).isEmpty())
                varArgsEmpty = false;
            if (i > varIndex) {
                UnifiedToken comma;
                comma.kind = CppTokenizer::TokenKind::Operator;
                comma.text = QStringView(commaText());
                comma.fileName = callFileName;
                comma.pos = callPosition;
                variadic.append(comma);
            }
            variadic += args.at(i);
        }
        rawArguments.resize(varIndex + 1);
        rawArguments[varIndex] = variadic;
    }

    QVector<QVector<UnifiedToken>> expandedArguments(rawArguments.size());
    QVector<bool> argumentExpanded(rawArguments.size(), false);
    int varOptSkip = 0;

    for (const UnifiedReplacementEntry &entry : replacementFor(define)) {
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

        QVector<UnifiedToken> piece;
        if (entry.kind == UnifiedReplacementEntry::Kind::Text) {
            UnifiedToken t = entry.token;
            t.fileName = callFileName;
            t.pos = callPosition;
            piece.append(t);
        } else {
            int argumentIndex = entry.argumentIndex;
            if (varIndex >= 0 && argumentIndex >= varIndex)
                argumentIndex = varIndex;
            const bool validArgument = argumentIndex >= 0
                    && argumentIndex < rawArguments.size();
            QVector<UnifiedToken> argTokens = validArgument
                    ? rawArguments.at(argumentIndex) : QVector<UnifiedToken>();
            if (entry.stringize) {
                UnifiedToken token;
                token.kind = CppTokenizer::TokenKind::StringLiteral;
                token.text = mPool->storeSyntheticText(stringize(argTokens));
                token.leadingSpace = entry.whitespaceBefore;
                token.fileName = callFileName;
                token.pos = callPosition;
                piece.append(token);
            } else {
                if (!entry.pasteBefore && !entry.pasteAfter && validArgument) {
                    if (!argumentExpanded.at(argumentIndex)) {
                        const bool previousArgumentExpansion = mConditionArgumentExpansion;
                        mConditionArgumentExpansion = true;
#ifdef REDPANDA_PARSER_TEST
                        ++sArgumentPreExpansionCount;
#endif
                        expandedArguments[argumentIndex] = expandSequence(argTokens);
                        mConditionArgumentExpansion = previousArgumentExpansion;
                        argumentExpanded[argumentIndex] = true;
                    }
                    argTokens = expandedArguments.at(argumentIndex);
                    if (!argTokens.isEmpty())
                        argTokens[0].leadingSpace = entry.whitespaceBefore;
                }
                piece = argTokens;
            }
        }

        for (UnifiedToken &t : piece) {
            t.fileName = callFileName;
            t.pos = callPosition;
        }

        if (entry.pasteBefore && !out.isEmpty()) {
            if (piece.isEmpty()) {
                if (isOperator(out.last(), QLatin1String(",")))
                    out.removeLast();
            } else if (varIndex >= 0 && entry.argumentIndex >= varIndex) {
                if (piece[0].leadingSpace.isEmpty())
                    piece[0].leadingSpace = QStringView(spaceText());
                out += piece;
            } else {
                UnifiedToken first = piece.takeFirst();
                out.last() = mergeTokens(out.last(), first);
                out.last().fileName = callFileName;
                out.last().pos = callPosition;
                out += piece;
            }
        } else {
            out += piece;
        }
    }
    assignSequentialPos(out, callPosition);
    return out;
}

UnifiedToken UnifiedMacroEngine::mergeTokens(const UnifiedToken &first,
                                             const UnifiedToken &second)
{
    const QString merged = first.text.toString() + second.text.toString();
    SourceManager tempPool;
    const QStringList lines{merged};
    UnifiedSourceCursor cursor(tempPool, lines, QString());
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
    token.pos = first.pos;
    if (hasFirst && !hasAfter) {
        token.kind = firstKind;
        token.text = mPool->storeSyntheticText(firstText.toString());
    } else {
        token.kind = CppTokenizer::TokenKind::Operator;
        token.text = mPool->storeSyntheticText(merged);
    }
    return token;
}

QString UnifiedMacroEngine::stringize(const QVector<UnifiedToken> &tokens) const
{
    QString content;
    for (const UnifiedToken &token : tokens) {
        content += token.leadingSpace;
        content += token.text;
    }
    QString result = QStringLiteral("\"");
    for (const QChar &ch : content) {
        if (ch == QLatin1Char('\\') || ch == QLatin1Char('"'))
            result += QLatin1Char('\\');
        result += ch;
    }
    result += QLatin1Char('"');
    return result;
}

UnifiedToken UnifiedMacroEngine::makeNumberToken(bool one, QStringView ws)
{
    UnifiedToken token;
    token.kind = CppTokenizer::TokenKind::IntegerLiteral;
    token.text = one ? QStringView(oneText()) : QStringView(zeroText());
    token.leadingSpace = ws;
    return token;
}

void UnifiedMacroEngine::handleDefined(QVector<UnifiedToken> &out,
                                       QStringView whitespace, int floor)
{
    const UnifiedToken *next = nextNonEolToken(floor);
    QString name;
    bool ok = false;
    if (next != nullptr && isOperator(*next, QLatin1String("("))) {
        const UnifiedToken *ident = nextNonEolToken(floor);
        const UnifiedToken *close = nextNonEolToken(floor);
        ok = ident != nullptr && close != nullptr
                && ident->kind == CppTokenizer::TokenKind::Identifier
                && isOperator(*close, QLatin1String(")"));
        if (ok)
            name = ident->text.toString();
    } else if (next != nullptr
               && next->kind == CppTokenizer::TokenKind::Identifier) {
        name = next->text.toString();
        ok = true;
    }

    bool defined = false;
    if (ok) {
        defined = UnifiedConditionEvaluator::supportsConditionBuiltin(mCompilerType, name)
                || lookupDefine(name) != nullptr;
    }
    out.append(makeNumberToken(ok && defined, whitespace));
}

void UnifiedMacroEngine::handleHasInclude(QVector<UnifiedToken> &out,
                                          QStringView whitespace, bool includeNext, int floor)
{
    const UnifiedToken *next = nextNonEolToken(floor);
    if (next == nullptr || !isOperator(*next, QLatin1String("("))) {
        out.append(makeNumberToken(false, whitespace));
        return;
    }
    QVector<UnifiedToken> args;
    int depth = 1;
    bool ok = false;
    while (true) {
        const UnifiedToken *token = nextNonEolToken(floor);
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
    out.append(makeNumberToken(found, whitespace));
}

void UnifiedMacroEngine::handleHasBuiltin(QVector<UnifiedToken> &out,
                                          QStringView whitespace, int floor)
{
    const UnifiedToken *next = nextNonEolToken(floor);
    if (next == nullptr || !isOperator(*next, QLatin1String("("))) {
        out.append(makeNumberToken(false, whitespace));
        return;
    }
    QVector<UnifiedToken> args;
    int depth = 1;
    bool ok = false;
    while (true) {
        const UnifiedToken *token = nextNonEolToken(floor);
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
            && UnifiedConditionEvaluator::supportsBuiltinName(mCompilerType, name);
    out.append(makeNumberToken(supported, whitespace));
}

void UnifiedMacroEngine::handleZeroConditionFunction(QVector<UnifiedToken> &out,
                                                     QStringView whitespace, int floor)
{
    const UnifiedToken *next = nextNonEolToken(floor);
    if (next == nullptr || !isOperator(*next, QLatin1String("("))) {
        out.append(makeNumberToken(false, whitespace));
        return;
    }
    int depth = 1;
    while (depth > 0) {
        const UnifiedToken *token = nextNonEolToken(floor);
        if (token == nullptr)
            break;
        if (token->kind == CppTokenizer::TokenKind::Operator) {
            if (token->text == QLatin1String("("))
                ++depth;
            else if (token->text == QLatin1String(")"))
                --depth;
        }
    }
    out.append(makeNumberToken(false, whitespace));
}

UnifiedConditionTokenCursor::UnifiedConditionTokenCursor(UnifiedMacroEngine &engine,
                                                         QVector<UnifiedToken> input)
    : mEngine(&engine), mFloor(engine.mFrames.size()),
      mSavedConditionMode(engine.mConditionMode)
{
    mEngine->mConditionMode = true;
    mEngine->pushFrame(UnifiedMacroEngine::makeInputItems(std::move(input)), nullptr);
}

UnifiedConditionTokenCursor::~UnifiedConditionTokenCursor()
{
    mEngine->popFramesTo(mFloor);
    mEngine->mConditionMode = mSavedConditionMode;
    if (mEngine->mPublicCallDepth == 0 && mEngine->mFrames.isEmpty())
        mEngine->mItemArena.clear();
}

void UnifiedConditionTokenCursor::pumpUntilBuffered() const
{
    while (mOutPos >= mOut.size() && mEngine->mFrames.size() > mFloor) {
        mOut.clear();
        mOutPos = 0;
        const UnifiedMacroEngine::Item *item = mEngine->nextItem(mFloor);
        if (!item)
            break;
        if (item->eol)
            continue;
        mEngine->processToken(item->token, mOut, mPendingWs, mFloor, item->fromMacro);
    }
}

std::optional<UnifiedToken> UnifiedConditionTokenCursor::next()
{
    pumpUntilBuffered();
    if (mOutPos >= mOut.size())
        return std::nullopt;
    return mOut.at(mOutPos++);
}

bool UnifiedConditionTokenCursor::atEnd() const
{
    pumpUntilBuffered();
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
