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
    return t.kind == CppTokenizer::TokenKind::Operator && t.spelling == text;
}

} // namespace

UnifiedMacroEngine::UnifiedMacroEngine(SourceManager &syntheticTexts, DefineLookup lookup)
    : mSyntheticTexts(&syntheticTexts), mLookup(std::move(lookup))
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
            if (token.spelling == QLatin1String("(") || token.spelling == QLatin1String("{")
                    || token.spelling == QLatin1String("[")) {
                ++depth;
            } else if (token.spelling == QLatin1String(")") || token.spelling == QLatin1String("}")
                       || token.spelling == QLatin1String("]")) {
                --depth;
            } else if (token.spelling == QLatin1String(",") && depth == 0) {
                flush();
                sawComma = true;
                continue;
            }
        }
        if (hasContent)
            current += token.leadingWhitespace.toString();
        current += token.spelling.toString();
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
    SourceManager tempSources;
    const SourceFileId fid = tempSources.addFile(QString(), {define->value});
    UnifiedSourceCursor cursor(tempSources, fid);

    bool pendingStringize = false;
    QStringView stringizeWhitespace;
    bool pendingPaste = false;
    int varOptDepth = -1;

    while (std::optional<UnifiedToken> next = cursor.nextToken()) {
        const UnifiedToken &raw = *next;
        const int start = raw.spellingLocation.position.ch;
        const int len = raw.spelling.size();
        Q_ASSERT(raw.spellingLocation.position.line == 0);
        Q_ASSERT(start >= 0 && start + len <= define->value.size());
        QStringView spellingView(define->value.constData() + start, len);
        Q_ASSERT(spellingView == raw.spelling);

        const int wsLen = raw.leadingWhitespace.size();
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
                && raw.spelling == QLatin1String("__VA_OPT__")) {
            UnifiedReplacementEntry entry;
            entry.kind = UnifiedReplacementEntry::Kind::VarOptBegin;
            result.append(entry);
            varOptDepth = 0;
            pendingStringize = false;
            pendingPaste = false;
            continue;
        }
        if (varOptDepth >= 0 && raw.kind == CppTokenizer::TokenKind::Operator) {
            if (raw.spelling == QLatin1String("(")) {
                ++varOptDepth;
                if (varOptDepth == 1) {
                    pendingStringize = false;
                    pendingPaste = false;
                    continue;
                }
            } else if (raw.spelling == QLatin1String(")")) {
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
            if (argIndex < 0 && raw.spelling == QLatin1String("__VA_ARGS__"))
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
            entry.token.spelling = spellingView;
            entry.token.spellingLocation = UnifiedSourceLocation{InvalidSourceFileId, SourcePosition{}};
            entry.token.leadingWhitespace = pendingPaste ? QStringView() : wsView;
            entry.token.logicalLine = 0;
            entry.token.matchIndex = -1;
            entry.token.directiveIndex = -1;
            entry.pasteBefore = pendingPaste;
        }
        result.append(entry);
        pendingStringize = false;
        pendingPaste = false;
    }
    define->unifiedReplacement = result;
}

QVector<UnifiedMacroEngine::Item> UnifiedMacroEngine::makeInputItems(
        const QVector<UnifiedToken> &tokens)
{
    QVector<Item> items;
    items.reserve(tokens.size() + 1);
    for (int i = 0; i < tokens.size(); ++i) {
        if (i > 0 && tokens.at(i).atBol) {
            Item eol;
            eol.eol = true;
            items.append(eol);
        }
        items.append(Item{tokens.at(i), false});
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
    mFrames.append(Frame{std::move(items), 0, paint});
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

std::optional<UnifiedMacroEngine::Item> UnifiedMacroEngine::nextItem(int floor)
{
    while (mFrames.size() > floor) {
        Frame &top = mFrames.last();
        if (top.pos < top.items.size())
            return top.items.at(top.pos++);
        popFrame();
    }
    return std::nullopt;
}

std::optional<UnifiedToken> UnifiedMacroEngine::nextNonEolToken(int floor)
{
    while (true) {
        std::optional<Item> item = nextItem(floor);
        if (!item.has_value())
            return std::nullopt;
        if (!item->eol)
            return item->token;
    }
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

UnifiedToken UnifiedMacroEngine::withPendingWs(const UnifiedToken &token,
                                               QString &pendingWhitespace)
{
    if (pendingWhitespace.isEmpty())
        return token;
    UnifiedToken t = token;
    t.leadingWhitespace = mSyntheticTexts->storeSyntheticText(
                pendingWhitespace + t.leadingWhitespace.toString());
    pendingWhitespace.clear();
    return t;
}

QVector<UnifiedToken> UnifiedMacroEngine::expandTokens(const QVector<UnifiedToken> &tokens)
{
    const bool savedConditionMode = mConditionMode;
    mConditionMode = false;
    QVector<UnifiedToken> result = expandSequence(tokens);
    mConditionMode = savedConditionMode;
    return result;
}

QVector<UnifiedToken> UnifiedMacroEngine::expandConditionTokens(const QVector<UnifiedToken> &tokens)
{
    const bool savedConditionMode = mConditionMode;
    mConditionMode = true;
    QVector<UnifiedToken> result = expandSequence(tokens);
    mConditionMode = savedConditionMode;
    return result;
}

QVector<UnifiedToken> UnifiedMacroEngine::expandSequence(const QVector<UnifiedToken> &tokens)
{
    QVector<UnifiedToken> result;
    if (tokens.isEmpty())
        return result;

    const int floor = mFrames.size();
    pushFrame(makeInputItems(tokens), nullptr);

    QString pendingWhitespace;
    bool eolPending = false;
    int activeLogicalLine = tokens.first().logicalLine;

    while (mFrames.size() > floor) {
        std::optional<Item> item = nextItem(floor);
        if (!item.has_value())
            break;
        if (item->eol) {
            eolPending = true;
            continue;
        }
        if (eolPending) {
            activeLogicalLine = item->token.logicalLine;
            eolPending = false;
        }
        QVector<UnifiedToken> produced;
        processToken(item->token, produced, pendingWhitespace, floor);
        for (UnifiedToken &t : produced)
            t.logicalLine = activeLogicalLine;
        result.append(produced);
    }
    popFramesTo(floor);
    return result;
}

void UnifiedMacroEngine::processToken(const UnifiedToken &token,
                                      QVector<UnifiedToken> &out,
                                      QString &pendingWhitespace, int floor)
{
    if (token.kind != CppTokenizer::TokenKind::Identifier) {
        out.append(withPendingWs(token, pendingWhitespace));
        return;
    }

    if (mConditionMode) {
        if (token.spelling == QLatin1String("defined")) {
            handleDefined(out, token.leadingWhitespace, floor);
            return;
        }
        if (token.spelling == QLatin1String("__has_include")) {
            handleHasInclude(out, token.leadingWhitespace, false, floor);
            return;
        }
        if (token.spelling == QLatin1String("__has_include_next")) {
            handleHasInclude(out, token.leadingWhitespace, true, floor);
            return;
        }
        if (token.spelling == QLatin1String("__has_builtin")) {
            handleHasBuiltin(out, token.leadingWhitespace, floor);
            return;
        }
        if ((token.spelling == QLatin1String("__has_feature")
                || token.spelling == QLatin1String("__building_module"))
                && UnifiedConditionEvaluator::supportsConditionBuiltin(mCompilerType, token.spelling)) {
            handleZeroConditionFunction(out, token.leadingWhitespace, floor);
            return;
        }
        for (const AltToken &alt : alternativeTokens()) {
            if (token.spelling == QLatin1String(alt.from)) {
                UnifiedToken t = token;
                t.kind = CppTokenizer::TokenKind::Operator;
                t.spelling = QStringView(*alt.to);
                out.append(withPendingWs(t, pendingWhitespace));
                return;
            }
        }
    }

    PDefine define = lookupDefine(token.spelling);
    if (define && !token.noExpand && !isPainted(define.get())) {
        if (define->args.isEmpty()) {
            QVector<Item> replacement;
            replacement.reserve(define->unifiedReplacement.size());
            for (const UnifiedReplacementEntry &entry : define->unifiedReplacement) {
                if (entry.kind != UnifiedReplacementEntry::Kind::Text)
                    continue;
                UnifiedToken t = entry.token;
                t.logicalLine = token.logicalLine;
                t.effectiveLocation = token.effectiveLocation;
                replacement.append(Item{t, false});
            }
            if (replacement.isEmpty()) {
                pendingWhitespace += token.leadingWhitespace.toString();
            } else {
                replacement[0].token.leadingWhitespace = mSyntheticTexts->storeSyntheticText(
                            pendingWhitespace + token.leadingWhitespace.toString());
                pendingWhitespace.clear();
#ifdef REDPANDA_PARSER_TEST
                ++sMacroExpansionCount;
#endif
                pushFrame(std::move(replacement), define.get());
            }
            return;
        }

        QVector<Item> peeked;
        std::optional<Item> next;
        while (true) {
            next = nextItem(floor);
            if (!next.has_value())
                break;
            peeked.append(*next);
            if (!next->eol)
                break;
        }
        if (next.has_value() && !next->eol && isOperator(next->token, QLatin1String("("))) {
            expandFunctionLike(next->token, token, define, out, pendingWhitespace, floor);
            return;
        }
        out.append(withPendingWs(token, pendingWhitespace));
        if (!peeked.isEmpty())
            pushFrame(std::move(peeked), nullptr);
        return;
    }

    if (mConditionMode && !mConditionArgumentExpansion) {
        // Any identifier left unexpanded after macro substitution (undefined,
        // self-painted, or carrying noExpand) evaluates as 0 in a condition.
        UnifiedToken t = token;
        t.kind = CppTokenizer::TokenKind::IntegerLiteral;
        t.spelling = token.spelling == QLatin1String("true")
                ? QStringView(oneText()) : QStringView(zeroText());
        t.noExpand = false;
        out.append(withPendingWs(t, pendingWhitespace));
        return;
    }

    UnifiedToken t = token;
    if (define)
        t.noExpand = true;
    out.append(withPendingWs(t, pendingWhitespace));
}

void UnifiedMacroEngine::expandFunctionLike(const UnifiedToken &openParen,
                                            const UnifiedToken &nameToken,
                                            const PDefine &define,
                                            QVector<UnifiedToken> &out,
                                            QString &pendingWhitespace, int floor)
{
    QVector<QVector<UnifiedToken>> args;
    QVector<UnifiedToken> collected;
    int firstEolIndex = -1;
    const bool collectedOk = collectArgs(collected, args, firstEolIndex, floor);
    const bool ok = collectedOk && argumentCountMatches(define, args);
    if (!ok) {
        out.append(withPendingWs(nameToken, pendingWhitespace));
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
                define, args, nameToken.logicalLine, nameToken.effectiveLocation);
    if (replacement.isEmpty()) {
        pendingWhitespace += nameToken.leadingWhitespace.toString();
    } else {
        replacement[0].leadingWhitespace = mSyntheticTexts->storeSyntheticText(
                    pendingWhitespace + nameToken.leadingWhitespace.toString());
        pendingWhitespace.clear();
#ifdef REDPANDA_PARSER_TEST
        ++sMacroExpansionCount;
#endif
        QVector<Item> items;
        items.reserve(replacement.size());
        for (const UnifiedToken &t : replacement)
            items.append(Item{t, false});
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
        std::optional<Item> item = nextItem(floor);
        if (!item.has_value())
            return false;
        if (item->eol) {
            if (firstEolIndex < 0)
                firstEolIndex = collected.size();
            pendingJoinWs = true;
            continue;
        }
        UnifiedToken token = item->token;
        if (pendingJoinWs) {
            if (token.leadingWhitespace.isEmpty())
                token.leadingWhitespace = QStringView(spaceText());
            pendingJoinWs = false;
        }
        if (token.kind == CppTokenizer::TokenKind::StringLiteral
                && token.spelling.contains(QLatin1Char('\n'))) {
            QString normalized;
            const QStringView view = token.spelling;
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
            token.spelling = mSyntheticTexts->storeSyntheticText(std::move(normalized));
        }
        collected.append(token);
        if (token.kind == CppTokenizer::TokenKind::Operator) {
            if (token.spelling == QLatin1String("(")) {
                ++depth;
            } else if (token.spelling == QLatin1String(")")) {
                --depth;
                if (depth == 0) {
                    args.append(current);
                    return true;
                }
            } else if (token.spelling == QLatin1String(",") && depth == 1) {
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
        int callLogicalLine, const UnifiedSourceLocation &callEffectiveLocation)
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
                comma.spelling = QStringView(commaText());
                comma.logicalLine = callLogicalLine;
                comma.effectiveLocation = callEffectiveLocation;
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

    for (const UnifiedReplacementEntry &entry : define->unifiedReplacement) {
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
            t.logicalLine = callLogicalLine;
            t.effectiveLocation = callEffectiveLocation;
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
                token.spelling = mSyntheticTexts->storeSyntheticText(stringize(argTokens));
                token.leadingWhitespace = entry.whitespaceBefore;
                token.logicalLine = callLogicalLine;
                token.effectiveLocation = callEffectiveLocation;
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
                        argTokens[0].leadingWhitespace = entry.whitespaceBefore;
                }
                piece = argTokens;
            }
        }

        for (UnifiedToken &t : piece) {
            t.logicalLine = callLogicalLine;
            t.effectiveLocation = callEffectiveLocation;
        }

        if (entry.pasteBefore && !out.isEmpty()) {
            if (piece.isEmpty()) {
                if (isOperator(out.last(), QLatin1String(",")))
                    out.removeLast();
            } else if (varIndex >= 0 && entry.argumentIndex >= varIndex) {
                if (piece[0].leadingWhitespace.isEmpty())
                    piece[0].leadingWhitespace = QStringView(spaceText());
                out += piece;
            } else {
                UnifiedToken first = piece.takeFirst();
                out.last() = mergeTokens(out.last(), first);
                out.last().logicalLine = callLogicalLine;
                out.last().effectiveLocation = callEffectiveLocation;
                out += piece;
            }
        } else {
            out += piece;
        }
    }
    return out;
}

UnifiedToken UnifiedMacroEngine::mergeTokens(const UnifiedToken &first,
                                             const UnifiedToken &second)
{
    const QString merged = first.spelling.toString() + second.spelling.toString();
    SourceManager tempSources;
    const SourceFileId fid = tempSources.addFile(QString(), {merged});
    UnifiedSourceCursor cursor(tempSources, fid);
    std::optional<UnifiedToken> relexed = cursor.nextToken();
    std::optional<UnifiedToken> after = cursor.nextToken();

    UnifiedToken token;
    token.leadingWhitespace = first.leadingWhitespace;
    token.logicalLine = first.logicalLine;
    token.effectiveLocation = first.effectiveLocation;
    if (relexed.has_value() && !after.has_value()) {
        token.kind = relexed->kind;
        token.spelling = mSyntheticTexts->storeSyntheticText(relexed->spelling.toString());
    } else {
        token.kind = CppTokenizer::TokenKind::Operator;
        token.spelling = mSyntheticTexts->storeSyntheticText(merged);
    }
    return token;
}

QString UnifiedMacroEngine::stringize(const QVector<UnifiedToken> &tokens) const
{
    QString content;
    for (const UnifiedToken &token : tokens) {
        content += token.leadingWhitespace.toString();
        content += token.spelling.toString();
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
    token.spelling = one ? QStringView(oneText()) : QStringView(zeroText());
    token.leadingWhitespace = ws;
    return token;
}

void UnifiedMacroEngine::handleDefined(QVector<UnifiedToken> &out,
                                       QStringView whitespace, int floor)
{
    std::optional<UnifiedToken> next = nextNonEolToken(floor);
    QString name;
    bool ok = false;
    if (next.has_value() && isOperator(*next, QLatin1String("("))) {
        std::optional<UnifiedToken> ident = nextNonEolToken(floor);
        std::optional<UnifiedToken> close = nextNonEolToken(floor);
        ok = ident.has_value() && close.has_value()
                && ident->kind == CppTokenizer::TokenKind::Identifier
                && isOperator(*close, QLatin1String(")"));
        if (ok)
            name = ident->spelling.toString();
    } else if (next.has_value()
               && next->kind == CppTokenizer::TokenKind::Identifier) {
        name = next->spelling.toString();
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
    std::optional<UnifiedToken> next = nextNonEolToken(floor);
    if (!next.has_value() || !isOperator(*next, QLatin1String("("))) {
        out.append(makeNumberToken(false, whitespace));
        return;
    }
    QVector<UnifiedToken> args;
    int depth = 1;
    bool ok = false;
    while (true) {
        std::optional<UnifiedToken> token = nextNonEolToken(floor);
        if (!token.has_value())
            break;
        if (token->kind == CppTokenizer::TokenKind::Operator) {
            if (token->spelling == QLatin1String("(")) {
                ++depth;
            } else if (token->spelling == QLatin1String(")")) {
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
    std::optional<UnifiedToken> next = nextNonEolToken(floor);
    if (!next.has_value() || !isOperator(*next, QLatin1String("("))) {
        out.append(makeNumberToken(false, whitespace));
        return;
    }
    QVector<UnifiedToken> args;
    int depth = 1;
    bool ok = false;
    while (true) {
        std::optional<UnifiedToken> token = nextNonEolToken(floor);
        if (!token.has_value())
            break;
        if (token->kind == CppTokenizer::TokenKind::Operator) {
            if (token->spelling == QLatin1String("(")) {
                ++depth;
            } else if (token->spelling == QLatin1String(")")) {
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
        name += t.spelling.toString();
    name = name.trimmed();
    const bool supported = ok
            && UnifiedConditionEvaluator::supportsBuiltinName(mCompilerType, name);
    out.append(makeNumberToken(supported, whitespace));
}

void UnifiedMacroEngine::handleZeroConditionFunction(QVector<UnifiedToken> &out,
                                                     QStringView whitespace, int floor)
{
    std::optional<UnifiedToken> next = nextNonEolToken(floor);
    if (!next.has_value() || !isOperator(*next, QLatin1String("("))) {
        out.append(makeNumberToken(false, whitespace));
        return;
    }
    int depth = 1;
    while (depth > 0) {
        std::optional<UnifiedToken> token = nextNonEolToken(floor);
        if (!token.has_value())
            break;
        if (token->kind == CppTokenizer::TokenKind::Operator) {
            if (token->spelling == QLatin1String("("))
                ++depth;
            else if (token->spelling == QLatin1String(")"))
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
    mEngine->pushFrame(UnifiedMacroEngine::makeInputItems(input), nullptr);
}

UnifiedConditionTokenCursor::~UnifiedConditionTokenCursor()
{
    mEngine->popFramesTo(mFloor);
    mEngine->mConditionMode = mSavedConditionMode;
}

void UnifiedConditionTokenCursor::pumpUntilBuffered() const
{
    while (mOutPos >= mOut.size() && mEngine->mFrames.size() > mFloor) {
        mOut.clear();
        mOutPos = 0;
        std::optional<UnifiedMacroEngine::Item> item = mEngine->nextItem(mFloor);
        if (!item.has_value())
            break;
        if (item->eol)
            continue;
        mEngine->processToken(item->token, mOut, mPendingWs, mFloor);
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
