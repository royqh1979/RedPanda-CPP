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
#include "unifieddirectiveengine.h"

#include <algorithm>
#include <utility>

#include <qt_utils/utils.h>

#include "unifiedconditionevaluator.h"

namespace {

using Kind = CppTokenizer::TokenKind;

const QString &spaceString()
{
    static const QString s = QStringLiteral(" ");
    return s;
}

bool isOp(const UnifiedToken &t, QLatin1String text)
{
    return t.kind == Kind::Operator && t.text == text;
}

bool startsWithAngleOrQuote(const QVector<UnifiedToken> &tokens)
{
    if (tokens.isEmpty() || tokens.first().text.isEmpty())
        return false;
    const QChar c = tokens.first().text.at(0);
    return c == QLatin1Char('<') || c == QLatin1Char('"');
}

} // namespace

std::optional<UnifiedHeaderName> readHeaderNameOperand(
        const QVector<UnifiedToken> &operand)
{
    int ltIndex = -1;
    for (int i = 0; i < operand.size(); ++i) {
        if (isOp(operand.at(i), QLatin1String("<"))) {
            ltIndex = i;
            break;
        }
    }
    if (ltIndex >= 0) {
        QString name;
        for (int i = ltIndex + 1; i < operand.size(); ++i) {
            name.append(operand.at(i).leadingSpace);
            if (isOp(operand.at(i), QLatin1String(">"))) {
                UnifiedHeaderName result;
                result.fileName = name;
                result.angle = true;
                return result;
            }
            name.append(operand.at(i).text);
        }
        return std::nullopt;
    }

    for (const UnifiedToken &t : operand) {
        if (t.kind != Kind::StringLiteral)
            continue;
        const int q1 = t.text.indexOf(QLatin1Char('"'));
        if (q1 < 0)
            continue;
        const int q2 = t.text.indexOf(QLatin1Char('"'), q1 + 1);
        if (q2 < 0)
            continue;
        UnifiedHeaderName result;
        result.fileName = t.text.mid(q1 + 1, q2 - q1 - 1).toString();
        result.angle = false;
        return result;
    }
    return std::nullopt;
}

struct UnifiedDirectiveEngine::CppCompatibilityFilterState
{
    QVector<UnifiedToken> carry;
    int attrBracketDepth = 0;
    int skipParenDepth = 0;
    QString skippedWs;
    bool skippedFirstAtBol = false;
    bool hasSkippedWs = false;

    void noteSkipped(const UnifiedToken &t)
    {
        if (!hasSkippedWs) {
            skippedFirstAtBol = t.atBol;
            hasSkippedWs = true;
        }
        skippedWs.append(t.leadingSpace);
    }

    void emitVisible(const UnifiedToken &t, UnifiedDirectiveEngine &engine)
    {
        engine.appendToken(t);
        UnifiedToken &dst = engine.mSession.tokens.last();
        if (!skippedWs.isEmpty()) {
            QString merged = skippedWs;
            merged.append(dst.leadingSpace);
            dst.leadingSpace = engine.mSession.tokenPool.storeSyntheticText(std::move(merged));
        }
        if (hasSkippedWs && skippedFirstAtBol)
            dst.atBol = true;
        skippedWs.clear();
        hasSkippedWs = false;
        skippedFirstAtBol = false;
    }

    void process(const QVector<UnifiedToken> &tokens, bool flush, UnifiedDirectiveEngine &engine)
    {
        QVector<UnifiedToken> joined;
        if (!carry.isEmpty()) {
            joined.reserve(carry.size() + tokens.size());
            joined += carry;
            joined += tokens;
        }
        const QVector<UnifiedToken> &buf = joined.isEmpty() ? tokens : joined;
        int i = 0;
        const int n = buf.size();

        while (i < n) {
            const UnifiedToken &t = buf.at(i);
            if (attrBracketDepth > 0) {
                if (t.kind == Kind::Operator && t.text == QLatin1String("[")) {
                    if (i + 1 < n && isOp(buf.at(i + 1), QLatin1String("["))) {
                        noteSkipped(t);
                        noteSkipped(buf.at(i + 1));
                        i += 2;
                        ++attrBracketDepth;
                        continue;
                    }
                    if (i + 1 >= n && !flush)
                        break;
                }
                if (t.kind == Kind::Operator && t.text == QLatin1String("]")) {
                    if (i + 1 < n && isOp(buf.at(i + 1), QLatin1String("]"))) {
                        noteSkipped(t);
                        noteSkipped(buf.at(i + 1));
                        i += 2;
                        --attrBracketDepth;
                        continue;
                    }
                    if (i + 1 >= n && !flush)
                        break;
                }
                noteSkipped(t);
                ++i;
                continue;
            }

            if (skipParenDepth > 0) {
                if (isOp(t, QLatin1String("(")))
                    ++skipParenDepth;
                else if (isOp(t, QLatin1String(")")))
                    --skipParenDepth;
                noteSkipped(t);
                ++i;
                continue;
            }

            if (isOp(t, QLatin1String("["))) {
                if (i + 1 >= n && !flush)
                    break;
                if (i + 1 < n && isOp(buf.at(i + 1), QLatin1String("["))) {
                    noteSkipped(t);
                    noteSkipped(buf.at(i + 1));
                    i += 2;
                    attrBracketDepth = 1;
                    continue;
                }
                emitVisible(t, engine);
                ++i;
                continue;
            }

            if (t.kind == Kind::Identifier) {
                const QStringView text = t.text;
                if (text == QLatin1String("__extension__")) {
                    noteSkipped(t);
                    ++i;
                    continue;
                }
                if (text == QLatin1String("__attribute__")
                        || text == QLatin1String("__attribute")
                        || text == QLatin1String("alignas")
                        || text == QLatin1String("_Pragma")) {
                    if (i + 1 >= n && !flush)
                        break;
                    if (i + 1 < n && isOp(buf.at(i + 1), QLatin1String("("))) {
                        noteSkipped(t);
                        noteSkipped(buf.at(i + 1));
                        skipParenDepth = 1;
                        i += 2;
                        continue;
                    }
                }
            }

            emitVisible(t, engine);
            ++i;
        }

        if (i < n)
            carry = buf.mid(i);
        else
            carry.clear();
        if (flush && carry.isEmpty() && !skippedWs.isEmpty()) {
            skippedWs.clear();
            hasSkippedWs = false;
            skippedFirstAtBol = false;
        }
    }
};

UnifiedDirectiveEngine::UnifiedDirectiveEngine(CppPreprocessor &owner,
                                               CppPreprocessor::Session &session)
    : mOwner(owner),
      mSession(session),
      mMacroEngine(session.tokenPool, [this](QStringView name) -> PDefine {
          return mSession.macroIndex.value(name, PDefine());
      }),
      mFilter(std::make_unique<CppCompatibilityFilterState>())
{
    mMacroEngine.setCompilerType(mOwner.mParsingOptions.compilerType);
    mMacroEngine.setHasIncludeHandler(
                [this](const QVector<UnifiedToken> &args, bool includeNext) -> bool {
        if (args.isEmpty() || !mSession.currentFileInfo)
            return false;
        QVector<UnifiedToken> operand = args;
        if (!startsWithAngleOrQuote(args))
            operand = mMacroEngine.expandTokens(args);
        const std::optional<UnifiedHeaderName> header = readHeaderNameOperand(operand);
        if (!header.has_value())
            return false;
        const QString current = mSession.includeStack.isEmpty()
                ? mSession.currentFileInfo->fileName()
                : mSession.includeStack.back()->fileName;
        return !resolveHeaderPath(*header, includeNext, current).isEmpty();
    });
}

UnifiedDirectiveEngine::~UnifiedDirectiveEngine() = default;

void UnifiedDirectiveEngine::run()
{
    if (mSession.includeStack.isEmpty() || mOwner.stopRequested()
            || mSession.restartRequested)
        return;

    mSession.tokens.reserve(600000);
    pushFrameState(mSession.includeStack.back());
    emitRootEnter();

    while (!mSession.includeStack.isEmpty() && !mSession.restartRequested
           && !mOwner.stopRequested()) {
        if (mFrames.empty()
                || mSession.includeStack.back() != mFrames.back()->parsedFile)
            break;
        processCodeRun();
    }
    finishTokenPairing();
}

void UnifiedDirectiveEngine::pushFrameState(const PParsedFile &parsedFile)
{
    std::unique_ptr<FrameState> state = std::make_unique<FrameState>();
    state->parsedFile = parsedFile;
    state->cursor = std::make_unique<UnifiedSourceCursor>(
                mSession.tokenPool, state->parsedFile->buffer, parsedFile->fileName,
                SourcePosition{0, 0},
                [this]() { return mOwner.stopRequested() || mSession.restartRequested; }, true);
    mFrames.push_back(std::move(state));
}

void UnifiedDirectiveEngine::emitRootEnter()
{
    PParsedFile root = mSession.includeStack.back();
    appendBoundaryToken(root->fileName, 0);
}

void UnifiedDirectiveEngine::appendBoundaryToken(
        const QString &targetFileName, int targetLine)
{
    UnifiedToken token;
    token.kind = Kind::FileBoundary;
    token.text = QStringView(spaceString());
    token.leadingSpace = QStringView();
    token.atBol = true;
    token.fileName = targetFileName;
    token.pos = SourcePosition{targetLine, 0};
    appendToken(token);
}

void UnifiedDirectiveEngine::closeCurrentFrame()
{
    emitFilteredCode(QVector<UnifiedToken>(), true);
    mFrames.pop_back();
    mOwner.closeInclude(mSession);

    if (mSession.includeStack.isEmpty() || mSession.restartRequested
            || mOwner.stopRequested())
        return;

    PParsedFile parent = mSession.includeStack.back();
    appendBoundaryToken(parent->fileName, parent->index + 1);
}











bool UnifiedDirectiveEngine::isDirectiveStart(const UnifiedToken &token) const
{
    return token.kind == Kind::Preprocessor && token.atBol;
}

bool UnifiedDirectiveEngine::isKnownCommand(QStringView command) const
{
    static const char *const commands[] = {
        "if", "ifdef", "ifndef", "elif", "elifdef", "elifndef",
        "else", "endif", "define", "undef", "include", "include_next", "pragma"
    };
    for (const char *c : commands) {
        if (command == QLatin1String(c))
            return true;
    }
    return false;
}

void UnifiedDirectiveEngine::processDirective(UnifiedToken hashToken, int localLine)
{
    emitFilteredCode(QVector<UnifiedToken>(), true);

    FrameState &fs = *mFrames.back();
    mSession.index = localLine;

    mDirectiveOperands.clear();
    QVector<UnifiedToken> &operands = mDirectiveOperands;
    const QStringView command = hashToken.text.mid(1);
    const bool branchTrueBefore = mOwner.getCurrentBranch(mSession)
            == CppPreprocessor::BranchResult::isTrue;
    const bool skipDeadOperands = !branchTrueBefore
            && (command == QLatin1String("if") || command == QLatin1String("ifdef")
                || command == QLatin1String("ifndef") || command == QLatin1String("define")
                || command == QLatin1String("undef") || command == QLatin1String("include")
                || command == QLatin1String("include_next"));
    if (skipDeadOperands) {
        fs.cursor->skipLogicalLine(localLine);
    } else {
        while (const UnifiedToken *peek = fs.cursor->peekToken()) {
            if (fs.cursor->tokenLogicalLine() != localLine)
                break;
            operands.append(*peek);
            fs.cursor->nextToken();
        }
    }

    PParsedFile current = mSession.includeStack.back();
    if (current->guardClosed)
        current->contentAfterGuard = true;

    if (isKnownCommand(command)) {
        const bool branchTrue = mOwner.getCurrentBranch(mSession)
                == CppPreprocessor::BranchResult::isTrue;
        if (handleConditionDirective(command, operands, fs, localLine)) {
            // handled conditional branch directive
        } else if (command == QLatin1String("define")) {
            if (branchTrue)
                runActiveDefine(operands, hashToken);
        } else if (command == QLatin1String("undef")) {
            if (branchTrue)
                runActiveUndef(operands, hashToken);
        } else if (command == QLatin1String("include") || command == QLatin1String("include_next")) {
            runInclude(operands, command == QLatin1String("include_next"),
                       localLine);
        } else if (command == QLatin1String("pragma")) {
            if (!operands.isEmpty() && operands.first().text == QLatin1String("once")
                    && mSession.currentFileInfo)
                mSession.currentFileInfo->setIncludeProtected(true);
        }

        if (!command.startsWith(QLatin1String("include"))
                && !command.startsWith(QLatin1String("pragma"))
                && !command.startsWith(QLatin1String("undef")))
            mSession.fileJustOpenned = false;
    }
}

void UnifiedDirectiveEngine::processCodeRun()
{
    FrameState &fs = *mFrames.back();
    if (mOwner.getCurrentBranch(mSession) != CppPreprocessor::BranchResult::isTrue) {
        if (!fs.cursor->skipToDirective()) {
            if (!mOwner.stopRequested() && !mSession.restartRequested)
                closeCurrentFrame();
            return;
        }
        if (mOwner.stopRequested() || mSession.restartRequested)
            return;
    }
    QVector<UnifiedToken> chunk;
    const bool branchTrue = mOwner.getCurrentBranch(mSession) == CppPreprocessor::BranchResult::isTrue;
    auto emitChunk = [this, branchTrue](QVector<UnifiedToken> &c) {
        if (c.isEmpty() || !branchTrue)
            return;
        PParsedFile current = mSession.includeStack.back();
        if (current->guardClosed)
            current->contentAfterGuard = true;
        mMacroEngine.setCompilerType(mOwner.mParsingOptions.compilerType);
        QVector<UnifiedToken> expanded = mMacroEngine.expandTokens(std::move(c));
        emitFilteredCode(expanded, false);
    };

    while (true) {
        const UnifiedToken *tok = fs.cursor->nextToken();
        if (!tok) {
            if (mOwner.stopRequested() || mSession.restartRequested)
                return;
            emitChunk(chunk);
            closeCurrentFrame();
            return;
        }
        if (isDirectiveStart(*tok)) {
            const int hashLine = fs.cursor->tokenLogicalLine();
            emitChunk(chunk);
            if (mOwner.stopRequested() || mSession.restartRequested)
                return;
            processDirective(*tok, hashLine);
            return;
        }
        if (branchTrue)
            chunk.append(*tok);
    }
}

void UnifiedDirectiveEngine::emitFilteredCode(const QVector<UnifiedToken> &tokens, bool flush)
{
    mFilter->process(tokens, flush, *this);
}

int UnifiedDirectiveEngine::appendToken(const UnifiedToken &token)
{
    const int index = mSession.tokens.size();
    mSession.tokens.append(token);
    UnifiedToken &stored = mSession.tokens[index];
    stored.matchIndex = -1;
    if (token.kind == Kind::FileBoundary) {
        mBoundaryIndices.append(index);
    } else if (token.kind == Kind::Operator) {
        const QStringView text = token.text;
        if (text == QLatin1String("{")) {
            mUnmatchedBraces.append(index);
        } else if (text == QLatin1String("}")) {
            if (!mUnmatchedBraces.isEmpty()) {
                const int open = mUnmatchedBraces.takeLast();
                mSession.tokens[open].matchIndex = index;
                stored.matchIndex = open;
            }
        } else if (text == QLatin1String("[")) {
            mUnmatchedBrackets.append(index);
        } else if (text == QLatin1String("]")) {
            if (!mUnmatchedBrackets.isEmpty()) {
                const int open = mUnmatchedBrackets.takeLast();
                mSession.tokens[open].matchIndex = index;
                stored.matchIndex = open;
            }
        } else if (text == QLatin1String("(")) {
            mUnmatchedParentheses.append(index);
        } else if (text == QLatin1String(")")) {
            if (!mUnmatchedParentheses.isEmpty()) {
                const int open = mUnmatchedParentheses.takeLast();
                mSession.tokens[open].matchIndex = index;
                stored.matchIndex = open;
            }
        }
    }
    return index;
}

void UnifiedDirectiveEngine::finishTokenPairing()
{
    auto closeUnmatched = [&](QVector<int> &stack) {
        for (int open : stack) {
            auto it = std::upper_bound(mBoundaryIndices.constBegin(),
                                       mBoundaryIndices.constEnd(), open);
            mSession.tokens[open].matchIndex = it == mBoundaryIndices.constEnd()
                    ? mSession.tokens.size() : *it;
        }
        stack.clear();
    };
    closeUnmatched(mUnmatchedBraces);
    closeUnmatched(mUnmatchedBrackets);
    closeUnmatched(mUnmatchedParentheses);
}

void UnifiedDirectiveEngine::runActiveDefine(const QVector<UnifiedToken> &operands,
                                             const UnifiedToken &hashToken)
{
    if (operands.isEmpty())
        return;
    const QString name = operands.first().text.toString();
    int idx = 1;
    QString args;
    if (idx < operands.size() && isOp(operands.at(idx), QLatin1String("("))
            && operands.at(idx).leadingSpace.isEmpty()) {
        int depth = 0;
        int closeIdx = -1;
        for (int i = idx; i < operands.size(); ++i) {
            if (isOp(operands.at(i), QLatin1String("(")))
                ++depth;
            else if (isOp(operands.at(i), QLatin1String(")"))) {
                --depth;
                if (depth == 0) {
                    closeIdx = i;
                    break;
                }
            }
        }
        if (closeIdx < 0)
            closeIdx = operands.size() - 1;
        QString argText;
        for (int i = idx; i <= closeIdx; ++i) {
            if (i > idx)
                argText.append(operands.at(i).leadingSpace);
            argText.append(operands.at(i).text);
        }
        args = argText;
        args.squeeze();
        idx = closeIdx + 1;
    }

    QString valueText;
    for (int i = idx; i < operands.size(); ++i) {
        valueText.append(operands.at(i).leadingSpace);
        valueText.append(operands.at(i).text);
    }
    QString value = mOwner.removeGCCAttributes(valueText.trimmed());
    value.squeeze();

    QString operandText = operands.first().text.toString();
    for (int i = 1; i < operands.size(); ++i) {
        operandText.append(operands.at(i).leadingSpace);
        operandText.append(operands.at(i).text);
    }
    const QString displayText = QStringLiteral("#define ") + operandText;

    PParsedFile current = mSession.includeStack.back();
    if (name == current->includeGuardToken)
        current->includeGuardDefined = true;

    mOwner.addDefineByParts(&mSession, current->fileName, name, args, value, false,
                            hashToken.pos);

    UnifiedToken token;
    token.kind = Kind::Preprocessor;
    token.text = mSession.tokenPool.storeSyntheticText(displayText);
    token.fileName = hashToken.fileName;
    token.pos = hashToken.pos;
    token.leadingSpace = hashToken.leadingSpace;
    token.atBol = true;
    appendToken(token);
}

void UnifiedDirectiveEngine::runActiveUndef(const QVector<UnifiedToken> &operands,
                                            const UnifiedToken &hashToken)
{
    const QStringView nameView = operands.isEmpty() ? QStringView() : operands.first().text;
    const QString nameKey = QString::fromRawData(nameView.data(), static_cast<int>(nameView.size()));
    PDefine define = mSession.defines.value(nameKey, PDefine());
    if (define) {
        mSession.defines.remove(nameKey);
        mSession.macroIndex.remove(nameView);
        PReplayOccurrence occurrence = mOwner.replayOccurrenceForFile(mSession);
        if (occurrence) {
            occurrence->defines()->remove(nameKey);
            // QHash::insert stores an implicitly shared key pointer, so the key
            // must own its characters beyond this Session.
            occurrence->undefines()->insert(nameView.toString(), define);
        }
    }

    UnifiedToken token;
    token.kind = Kind::Preprocessor;
    QString text = QStringLiteral("#undef ");
    text.append(nameView);
    token.text = mSession.tokenPool.storeSyntheticText(std::move(text));
    token.fileName = hashToken.fileName;
    token.pos = hashToken.pos;
    token.leadingSpace = hashToken.leadingSpace;
    token.atBol = true;
    appendToken(token);
}

void UnifiedDirectiveEngine::runInclude(const QVector<UnifiedToken> &operands,
                                        bool fromNext, int startLocalLine)
{
    if (mOwner.getCurrentBranch(mSession) != CppPreprocessor::BranchResult::isTrue)
        return;
    if (operands.isEmpty())
        return;

    QVector<UnifiedToken> operand = operands;
    if (!startsWithAngleOrQuote(operands)) {
        mMacroEngine.setCompilerType(mOwner.mParsingOptions.compilerType);
        operand = mMacroEngine.expandTokens(operands);
    }
    const std::optional<UnifiedHeaderName> header = readHeaderNameOperand(operand);
    if (!header.has_value())
        return;

    PParsedFile parent = mSession.includeStack.back();
    const QString path = resolveHeaderPath(*header, fromNext, parent->fileName);
    if (path.isEmpty())
        return;

    const int beforeSize = mSession.includeStack.size();
    mOwner.openInclude(mSession, path, startLocalLine);
    if (mSession.restartRequested || mOwner.stopRequested())
        return;
    if (mSession.includeStack.size() <= beforeSize)
        return;

    PParsedFile child = mSession.includeStack.back();
    appendBoundaryToken(child->fileName, 0);
    pushFrameState(child);
}

bool UnifiedDirectiveEngine::handleConditionDirective(
        QStringView command, const QVector<UnifiedToken> &operands,
        FrameState &fs, int startLocalLine)
{
    Q_UNUSED(fs);
    using BR = CppPreprocessor::BranchResult;
    mSession.index = startLocalLine;

    if (command == QLatin1String("if")) {
        if (mOwner.getCurrentBranch(mSession) != BR::isTrue) {
            mOwner.setCurrentBranch(mSession, BR::parentIsFalse);
        } else {
            const bool result = evaluateCondition(operands);
            mOwner.setCurrentBranch(mSession, result ? BR::isTrue : BR::isFalse);
        }
        return true;
    }
    if (command == QLatin1String("ifdef") || command == QLatin1String("ifndef")) {
        if (mOwner.getCurrentBranch(mSession) != BR::isTrue) {
            mOwner.setCurrentBranch(mSession, BR::parentIsFalse);
        } else {
            const QStringView nameView = operands.isEmpty()
                    ? QStringView() : operands.first().text;
            if (command == QLatin1String("ifndef") && mSession.fileJustOpenned) {
                mSession.includeStack.back()->guardBranchDepth = mSession.branchResults.count();
                mSession.includeStack.back()->includeGuardToken = nameView.toString();
            }
            const QString nameKey = QString::fromRawData(nameView.data(), static_cast<int>(nameView.size()));
            bool defined = mSession.defines.value(nameKey, PDefine()) != nullptr
                    || UnifiedConditionEvaluator::supportsConditionBuiltin(
                        mOwner.mParsingOptions.compilerType, nameView);
            if (command == QLatin1String("ifndef"))
                defined = !defined;
            mOwner.setCurrentBranch(mSession, defined ? BR::isTrue : BR::isFalse);
        }
        return true;
    }
    if (command == QLatin1String("elif")) {
        const BR oldResult = mOwner.getCurrentBranch(mSession);
        mOwner.removeCurrentBranch(mSession);
        const BR elseResult = mOwner.calcElseBranchResult(oldResult);
        if (elseResult == BR::isTrue) {
            const bool testResult = evaluateCondition(operands);
            mOwner.setCurrentBranch(mSession, testResult ? BR::isTrue : BR::isFalse);
        } else {
            mOwner.setCurrentBranch(mSession, elseResult);
        }
        return true;
    }
    if (command == QLatin1String("elifdef") || command == QLatin1String("elifndef")) {
        if (mOwner.mParsingOptions.supportsCppStandard(CppVersion::Cpp23)) {
            const BR oldResult = mOwner.getCurrentBranch(mSession);
            mOwner.removeCurrentBranch(mSession);
            const BR elseResult = mOwner.calcElseBranchResult(oldResult);
            if (elseResult == BR::isTrue) {
                const QStringView nameView = operands.isEmpty()
                        ? QStringView() : operands.first().text;
                const QString nameKey = QString::fromRawData(nameView.data(), static_cast<int>(nameView.size()));
                bool defined = mSession.defines.value(nameKey, PDefine()) != nullptr;
                if (command == QLatin1String("elifndef"))
                    defined = !defined;
                mOwner.setCurrentBranch(mSession, defined ? BR::isTrue : BR::isFalse);
            } else {
                mOwner.setCurrentBranch(mSession, elseResult);
            }
        }
        return true;
    }
    if (command == QLatin1String("else")) {
        const BR oldResult = mOwner.getCurrentBranch(mSession);
        mOwner.removeCurrentBranch(mSession);
        mOwner.setCurrentBranch(mSession, mOwner.calcElseBranchResult(oldResult));
        return true;
    }
    if (command == QLatin1String("endif")) {
        PParsedFile current = mSession.includeStack.back();
        mOwner.removeCurrentBranch(mSession);
        if (current->guardBranchDepth >= 0
                && mSession.branchResults.count() == current->guardBranchDepth
                && current->includeGuardDefined)
            current->guardClosed = true;
        return true;
    }
    return false;
}

bool UnifiedDirectiveEngine::evaluateCondition(const QVector<UnifiedToken> &operands)
{
    mMacroEngine.setCompilerType(mOwner.mParsingOptions.compilerType);
    UnifiedConditionTokenCursor cursor(mMacroEngine, operands);
    UnifiedConditionEvaluator evaluator(cursor);
    qlonglong result = 0;
    const bool valid = evaluator.evaluate(result);
    return valid && result != 0;
}

QString UnifiedDirectiveEngine::resolveHeaderPath(const UnifiedHeaderName &header,
                                                  bool fromNext,
                                                  const QString &relativeTo) const
{
    QStringList includes = mOwner.mIncludePathList;
    if (fromNext) {
        const QString currentDir = excludeTrailingPathDelimiter(extractFileDir(relativeTo));
        const int index = includes.indexOf(currentDir);
        if (index >= 0)
            includes = includes.mid(index + 1);
    }
    if (header.angle)
        return getSystemHeaderFilename(header.fileName, includes);
    QString local = getLocalHeaderFilename(relativeTo, header.fileName);
    if (local.isEmpty())
        local = getSystemHeaderFilename(header.fileName, includes);
    return local;
}
