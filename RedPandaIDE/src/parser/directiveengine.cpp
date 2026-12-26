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
#include "directiveengine.h"

#include <algorithm>
#include <cstring>
#include <utility>

#include <qt_utils/utils.h>

#include "conditionevaluator.h"

namespace {

using Kind = CppTokenizer::TokenKind;

const QString &spaceString()
{
    static const QString s = QStringLiteral(" ");
    return s;
}

bool isOp(const PreprocessedToken &t, QLatin1String text)
{
    return t.kind == Kind::Operator && t.text == text;
}

QStringView concatTokenRangeArena(TokenTextArena &pool, const QVector<PreprocessedToken> &ops,
                                  int from, int to, bool skipFirstLeading)
{
    qsizetype total = 0;
    for (int i = from; i < to; ++i) {
        if (i != from || !skipFirstLeading)
            total += ops.at(i).leadingSpace.size();
        total += ops.at(i).text.size();
    }
    if (total <= 0)
        return QStringView();
    QChar *dst = pool.allocateChars(total);
    qsizetype pos = 0;
    for (int i = from; i < to; ++i) {
        const QStringView ws = (i == from && skipFirstLeading) ? QStringView()
                                                               : ops.at(i).leadingSpace;
        const QStringView txt = ops.at(i).text;
        if (!ws.isEmpty()) {
            std::memcpy(dst + pos, ws.data(), static_cast<size_t>(ws.size()) * sizeof(QChar));
            pos += ws.size();
        }
        if (!txt.isEmpty()) {
            std::memcpy(dst + pos, txt.data(), static_cast<size_t>(txt.size()) * sizeof(QChar));
            pos += txt.size();
        }
    }
    return QStringView(dst, total);
}

bool isAttributeParenKeyword(const PreprocessedToken &t)
{
    if (t.kind != Kind::Identifier)
        return false;
    return t.text == QLatin1String("__attribute__")
            || t.text == QLatin1String("__attribute")
            || t.text == QLatin1String("alignas")
            || t.text == QLatin1String("_Pragma");
}

int findBalancedCloseIndex(const QVector<PreprocessedToken> &tokens, int openIdx,
                           QChar openChar, QChar closeChar)
{
    int depth = 0;
    for (int j = openIdx; j < tokens.size(); ++j) {
        if (tokens.at(j).kind != Kind::Operator || tokens.at(j).text.size() != 1)
            continue;
        const QChar ch = tokens.at(j).text.at(0);
        if (ch == openChar)
            ++depth;
        else if (ch == closeChar) {
            --depth;
            if (depth == 0)
                return j;
        }
    }
    return -1;
}

void filterDefineOperandTokens(const QVector<PreprocessedToken> &in,
                               QVector<PreprocessedToken> &out)
{
    out.clear();
    out.reserve(in.size());
    int i = 0;
    while (i < in.size()) {
        const PreprocessedToken &t = in.at(i);
        const bool isParenKw = isAttributeParenKeyword(t);
        if (isParenKw || (t.kind == Kind::Identifier && t.text == QLatin1String("__extension__"))) {
            if (isParenKw && i + 1 < in.size() && isOp(in.at(i + 1), QLatin1String("("))) {
                const int closeIdx = findBalancedCloseIndex(in, i + 1, QLatin1Char('('), QLatin1Char(')'));
                if (closeIdx >= 0) {
                    i = closeIdx + 1;
                    continue;
                }
            }
            ++i;
            continue;
        }
        if (isOp(t, QLatin1String("["))
                && i + 1 < in.size() && isOp(in.at(i + 1), QLatin1String("["))) {
            const int closeIdx = findBalancedCloseIndex(in, i, QLatin1Char('['), QLatin1Char(']'));
            if (closeIdx >= 0) {
                i = closeIdx + 1;
                continue;
            }
        }
        out.append(t);
        ++i;
    }
}

bool startsWithAngleOrQuote(const QVector<PreprocessedToken> &tokens)
{
    if (tokens.isEmpty() || tokens.first().text.isEmpty())
        return false;
    const QChar c = tokens.first().text.at(0);
    return c == QLatin1Char('<') || c == QLatin1Char('"');
}


enum class DirectiveCommand {
    If, Ifdef, Ifndef, Elif, Elifdef, Elifndef, Else, Endif,
    Define, Undef, Include, IncludeNext, Pragma, Unknown
};

DirectiveCommand classifyDirective(QStringView command)
{
    switch (command.size()) {
    case 2:
        if (command == QLatin1String("if"))
            return DirectiveCommand::If;
        break;
    case 4:
        if (command == QLatin1String("elif"))
            return DirectiveCommand::Elif;
        if (command == QLatin1String("else"))
            return DirectiveCommand::Else;
        break;
    case 5:
        if (command == QLatin1String("ifdef"))
            return DirectiveCommand::Ifdef;
        if (command == QLatin1String("undef"))
            return DirectiveCommand::Undef;
        if (command == QLatin1String("endif"))
            return DirectiveCommand::Endif;
        break;
    case 6:
        if (command == QLatin1String("ifndef"))
            return DirectiveCommand::Ifndef;
        if (command == QLatin1String("pragma"))
            return DirectiveCommand::Pragma;
        if (command == QLatin1String("define"))
            return DirectiveCommand::Define;
        break;
    case 7:
        if (command == QLatin1String("elifdef"))
            return DirectiveCommand::Elifdef;
        if (command == QLatin1String("include"))
            return DirectiveCommand::Include;
        break;
    case 8:
        if (command == QLatin1String("elifndef"))
            return DirectiveCommand::Elifndef;
        break;
    case 12:
        if (command == QLatin1String("include_next"))
            return DirectiveCommand::IncludeNext;
        break;
    default:
        break;
    }
    return DirectiveCommand::Unknown;
}
} // namespace

std::optional<IncludeHeaderName> readHeaderNameOperand(
        const QVector<PreprocessedToken> &operand)
{
    int ltIndex = -1;
    for (int i = 0; i < operand.size(); ++i) {
        if (isOp(operand.at(i), QLatin1String("<"))) {
            ltIndex = i;
            break;
        }
    }
    if (ltIndex >= 0) {
        qsizetype cap = 0;
        for (int i = ltIndex + 1; i < operand.size(); ++i) {
            cap += operand.at(i).leadingSpace.size() + operand.at(i).text.size();
        }
        QString name;
        name.reserve(cap);
        for (int i = ltIndex + 1; i < operand.size(); ++i) {
            name.append(operand.at(i).leadingSpace);
            if (isOp(operand.at(i), QLatin1String(">"))) {
                IncludeHeaderName result;
                result.fileName = name;
                result.angleBrackets = true;
                return result;
            }
            name.append(operand.at(i).text);
        }
        return std::nullopt;
    }

    for (const PreprocessedToken &t : operand) {
        if (t.kind != Kind::StringLiteral)
            continue;
        const int q1 = t.text.indexOf(QLatin1Char('"'));
        if (q1 < 0)
            continue;
        const int q2 = t.text.indexOf(QLatin1Char('"'), q1 + 1);
        if (q2 < 0)
            continue;
        IncludeHeaderName result;
        result.fileName = t.text.mid(q1 + 1, q2 - q1 - 1).toString();
        result.angleBrackets = false;
        return result;
    }
    return std::nullopt;
}

DirectiveEngine::DirectiveEngine(CppPreprocessor &owner,
                                               CppPreprocessor::Session &session)
    : mOwner(owner),
      mSession(session),
      mMacroEngine(session.tokenPool, [this](QStringView name) -> PDefine {
          return mSession.macroIndex.value(name, PDefine());
      }, &session.macroIndex)
{
    mMacroEngine.setCompilerType(mOwner.mParsingOptions.compilerType);
    mMacroEngine.setHasIncludeHandler(
                [this](const QVector<PreprocessedToken> &args, bool includeNext) -> bool {
        if (args.isEmpty() || !mSession.currentFileInfo)
            return false;
        QVector<PreprocessedToken> operand = args;
        if (!startsWithAngleOrQuote(args))
            operand = mMacroEngine.expandTokens(args);
        const std::optional<IncludeHeaderName> header = readHeaderNameOperand(operand);
        if (!header.has_value())
            return false;
        const QString current = mSession.includeStack.isEmpty()
                ? mSession.currentFileInfo->fileName()
                : mSession.includeStack.back()->fileName;
        return !resolveHeaderPath(*header, includeNext, current).isEmpty();
    });
}

DirectiveEngine::~DirectiveEngine() = default;

void DirectiveEngine::run()
{
    if (mSession.includeStack.isEmpty() || mOwner.stopRequested()
            || mSession.restartRequested)
        return;

    mSession.tokens.reserve(600000);
    pushFileFrame(mSession.includeStack.back());
    emitRootEnter();

    while (!mSession.includeStack.isEmpty() && !mSession.restartRequested
           && !mOwner.stopRequested()) {
        if (mFileFrames.empty()
                || mSession.includeStack.back() != mFileFrames.back()->parsedFile)
            break;
        if (mOwner.topBranchResult(mSession) == CppPreprocessor::BranchResult::Active)
            emitActiveCodeSegment();
        else
            skipInactiveBranchSegment();
    }
    for (auto &frame : mFileFrames)
        rollbackUnclosedAttrFilter(*frame);
    finishTokenPairing();
}

void DirectiveEngine::pushFileFrame(const PParsedFile &parsedFile)
{
    std::unique_ptr<FileFrame> state = std::make_unique<FileFrame>();
    state->parsedFile = parsedFile;
    state->cursor = std::make_unique<SourceTokenCursor>(
                mSession.tokenPool, state->parsedFile->buffer, parsedFile->fileName,
                SourcePosition{0, 0},
                [this]() { return mOwner.stopRequested() || mSession.restartRequested; }, true);
    mFileFrames.push_back(std::move(state));
}

void DirectiveEngine::emitRootEnter()
{
    PParsedFile root = mSession.includeStack.back();
    appendBoundaryToken(root->fileName, 0);
}

void DirectiveEngine::appendBoundaryToken(
        const QString &targetFileName, int targetLine)
{
    if (!mFileFrames.empty())
        rollbackUnclosedAttrFilter(*mFileFrames.back());
    PreprocessedToken token;
    token.kind = Kind::FileBoundary;
    token.text = QStringView(spaceString());
    token.leadingSpace = QStringView();
    token.atBol = true;
    token.fileName = targetFileName;
    token.position = SourcePosition{targetLine, 0};
    appendToken(token);
}

void DirectiveEngine::closeCurrentFileFrame()
{
    if (!mFileFrames.empty())
        rollbackUnclosedAttrFilter(*mFileFrames.back());
    mFileFrames.pop_back();
    mOwner.closeInclude(mSession);

    if (mSession.includeStack.isEmpty() || mSession.restartRequested
            || mOwner.stopRequested())
        return;

    PParsedFile parent = mSession.includeStack.back();
    appendBoundaryToken(parent->fileName, parent->parentIncludeLogicalLine + 1);
}











bool DirectiveEngine::isDirectiveStart(const PreprocessedToken &token) const
{
    return token.kind == Kind::DirectiveHead && token.atBol;
}

void DirectiveEngine::processDirective(PreprocessedToken directiveHead, int directiveLogicalLine)
{

    FileFrame &fs = *mFileFrames.back();
    SourceTokenCursor *const lineCursor = fs.cursor.get();
    rollbackUnclosedAttrFilter(fs);
    mSession.currentDirectiveLogicalLine = directiveLogicalLine;

    mDirectiveOperands.clear();
    QVector<PreprocessedToken> &operands = mDirectiveOperands;
    const DirectiveCommand cmd = classifyDirective(directiveHead.text.mid(1));
    const bool branchTrue = mOwner.topBranchResult(mSession)
            == CppPreprocessor::BranchResult::Active;
    const bool skipDeadOperands = !branchTrue
            && (cmd == DirectiveCommand::If || cmd == DirectiveCommand::Ifdef
                || cmd == DirectiveCommand::Ifndef || cmd == DirectiveCommand::Define
                || cmd == DirectiveCommand::Undef || cmd == DirectiveCommand::Include
                || cmd == DirectiveCommand::IncludeNext);
    const bool allOperands = cmd == DirectiveCommand::If || cmd == DirectiveCommand::Elif
            || cmd == DirectiveCommand::Define || cmd == DirectiveCommand::Include
            || cmd == DirectiveCommand::IncludeNext;
    if (skipDeadOperands) {
        fs.cursor->skipRestOfLogicalLine(directiveLogicalLine);
    } else if (allOperands) {
        while (const PreprocessedToken *peek = fs.cursor->peekToken()) {
            if (fs.cursor->lastTokenLogicalLine() != directiveLogicalLine)
                break;
            operands.append(*peek);
            fs.cursor->nextToken();
        }
    } else if (cmd == DirectiveCommand::Undef || cmd == DirectiveCommand::Pragma
               || cmd == DirectiveCommand::Ifdef || cmd == DirectiveCommand::Ifndef
               || cmd == DirectiveCommand::Elifdef || cmd == DirectiveCommand::Elifndef) {
        if (const PreprocessedToken *peek = fs.cursor->peekToken()) {
            if (fs.cursor->lastTokenLogicalLine() == directiveLogicalLine) {
                operands.append(*peek);
                fs.cursor->nextToken();
            }
        }
    }

    PParsedFile current = mSession.includeStack.back();
    if (current->guardClosed)
        current->contentAfterGuard = true;

    using BR = CppPreprocessor::BranchResult;
    switch (cmd) {
    case DirectiveCommand::If:
        if (!branchTrue) {
            mOwner.pushBranchResult(mSession, BR::ParentInactive);
        } else {
            const bool result = evaluateCondition(operands);
            mOwner.pushBranchResult(mSession, result ? BR::Active : BR::False);
        }
        break;
    case DirectiveCommand::Ifdef:
    case DirectiveCommand::Ifndef:
        if (!branchTrue) {
            mOwner.pushBranchResult(mSession, BR::ParentInactive);
        } else {
            const QStringView nameView = operands.isEmpty()
                    ? QStringView() : operands.first().text;
            const bool isIfndef = cmd == DirectiveCommand::Ifndef;
            if (isIfndef && mSession.canStillSetIncludeGuard) {
                mSession.includeStack.back()->guardBranchDepth = mSession.branchResultStack.count();
                mSession.includeStack.back()->includeGuardMacroName = nameView.toString();
            }
            const quint32 nameHash = operands.isEmpty() ? 0 : operands.first().identifierHash;
            bool defined = (!operands.isEmpty() && mSession.macroIndex.valuePtr(nameView, nameHash) != nullptr)
                    || ConditionEvaluator::isConditionOperatorSupported(
                        mOwner.mParsingOptions.compilerType, nameView);
            if (isIfndef)
                defined = !defined;
            mOwner.pushBranchResult(mSession, defined ? BR::Active : BR::False);
        }
        break;
    case DirectiveCommand::Elif:
    case DirectiveCommand::Elifdef:
    case DirectiveCommand::Elifndef: {
        const bool simpleElif = cmd == DirectiveCommand::Elif;
        if (!simpleElif && !mOwner.mParsingOptions.supportsCppStandard(CppVersion::Cpp23))
            break;
        const BR oldResult = mOwner.topBranchResult(mSession);
        mOwner.popBranchResult(mSession);
        const BR elseResult = mOwner.computeElseBranchResult(oldResult);
        if (elseResult != BR::Active) {
            mOwner.pushBranchResult(mSession, elseResult);
            break;
        }
        if (simpleElif) {
            const bool testResult = evaluateCondition(operands);
            mOwner.pushBranchResult(mSession, testResult ? BR::Active : BR::False);
        } else {
            const QStringView nameView = operands.isEmpty()
                    ? QStringView() : operands.first().text;
            const quint32 nameHash = operands.isEmpty() ? 0 : operands.first().identifierHash;
            bool defined = !operands.isEmpty() && mSession.macroIndex.valuePtr(nameView, nameHash) != nullptr;
            if (cmd == DirectiveCommand::Elifndef)
                defined = !defined;
            mOwner.pushBranchResult(mSession, defined ? BR::Active : BR::False);
        }
        break;
    }
    case DirectiveCommand::Else: {
        const BR oldResult = mOwner.topBranchResult(mSession);
        mOwner.popBranchResult(mSession);
        mOwner.pushBranchResult(mSession, mOwner.computeElseBranchResult(oldResult));
        break;
    }
    case DirectiveCommand::Endif:
        mOwner.popBranchResult(mSession);
        if (current->guardBranchDepth >= 0
                && mSession.branchResultStack.count() == current->guardBranchDepth
                && current->includeGuardDefined)
            current->guardClosed = true;
        break;
    case DirectiveCommand::Define:
        if (branchTrue)
            processDefineDirective(operands, directiveHead);
        break;
    case DirectiveCommand::Undef:
        if (branchTrue)
            processUndefDirective(operands, directiveHead);
        break;
    case DirectiveCommand::Include:
        processIncludeDirective(operands, false, directiveLogicalLine);
        break;
    case DirectiveCommand::IncludeNext:
        processIncludeDirective(operands, true, directiveLogicalLine);
        break;
    case DirectiveCommand::Pragma:
        if (!operands.isEmpty() && operands.first().text == QLatin1String("once")
                && mSession.currentFileInfo)
            mSession.currentFileInfo->setIncludeProtected(true);
        break;
    case DirectiveCommand::Unknown:
        break;
    }

    if (cmd != DirectiveCommand::Include && cmd != DirectiveCommand::IncludeNext
            && cmd != DirectiveCommand::Pragma && cmd != DirectiveCommand::Undef
            && cmd != DirectiveCommand::Unknown)
        mSession.canStillSetIncludeGuard = false;
    lineCursor->skipRestOfLogicalLine(directiveLogicalLine);
}


void DirectiveEngine::emitActiveCodeSegment()
{
    FileFrame &frame = *mFileFrames.back();
    QVector<PreprocessedToken> &chunk = mCodeChunk;
    chunk.clear();
    while (true) {
        const PreprocessedToken *tok = frame.cursor->nextToken();
        if (!tok) {
            if (mOwner.stopRequested() || mSession.restartRequested)
                return;
            emitCodeChunk(chunk);
            closeCurrentFileFrame();
            return;
        }
        if (isDirectiveStart(*tok)) {
            const int logicalLine = frame.cursor->lastTokenLogicalLine();
            emitCodeChunk(chunk);
            if (mOwner.stopRequested() || mSession.restartRequested)
                return;
            processDirective(*tok, logicalLine);
            return;
        }
        chunk.append(*tok);
    }
}

void DirectiveEngine::skipInactiveBranchSegment()
{
    FileFrame &frame = *mFileFrames.back();
    PParsedFile activeFile = mSession.includeStack.back();
    if (activeFile->guardClosed)
        activeFile->contentAfterGuard = true;
    if (!frame.cursor->skipToBranchDirective()) {
        if (!mOwner.stopRequested() && !mSession.restartRequested)
            closeCurrentFileFrame();
        return;
    }
    if (mOwner.stopRequested() || mSession.restartRequested)
        return;

    // skipToBranchDirective only stops right before a BOL branch directive.
    const PreprocessedToken *tok = frame.cursor->nextToken();
    if (!tok) {
        if (!mOwner.stopRequested() && !mSession.restartRequested)
            closeCurrentFileFrame();
        return;
    }
    if (isDirectiveStart(*tok)) {
        const int logicalLine = frame.cursor->lastTokenLogicalLine();
        if (mOwner.stopRequested() || mSession.restartRequested)
            return;
        processDirective(*tok, logicalLine);
    }
}

void DirectiveEngine::emitExpandedCodeToken(void *ctx, const PreprocessedToken &token)
{
    static_cast<DirectiveEngine *>(ctx)->appendCodeTokenFiltered(token);
}

void DirectiveEngine::emitCodeChunk(const QVector<PreprocessedToken> &chunk)
{
    if (chunk.isEmpty())
        return;
    PParsedFile current = mSession.includeStack.back();
    if (current->guardClosed)
        current->contentAfterGuard = true;
    mMacroEngine.setCompilerType(mOwner.mParsingOptions.compilerType);
    mMacroEngine.expandTokensToSink(chunk, &DirectiveEngine::emitExpandedCodeToken, this);
}

int DirectiveEngine::appendToken(const PreprocessedToken &token)
{
    const int index = mSession.tokens.size();
    mSession.tokens.append(token);
    PreprocessedToken &stored = mSession.tokens[index];
    stored.matchingBracketIndex = -1;
    if (token.kind == Kind::FileBoundary) {
        mBoundaryIndices.append(index);
    } else if (token.kind == Kind::Operator) {
        const QStringView text = token.text;
        if (text == QLatin1String("{")) {
            mUnmatchedBraces.append(index);
        } else if (text == QLatin1String("}")) {
            if (!mUnmatchedBraces.isEmpty()) {
                const int open = mUnmatchedBraces.takeLast();
                mSession.tokens[open].matchingBracketIndex = index;
                stored.matchingBracketIndex = open;
            }
        } else if (text == QLatin1String("[")) {
            mUnmatchedBrackets.append(index);
        } else if (text == QLatin1String("]")) {
            if (!mUnmatchedBrackets.isEmpty()) {
                const int open = mUnmatchedBrackets.takeLast();
                mSession.tokens[open].matchingBracketIndex = index;
                stored.matchingBracketIndex = open;
            }
        } else if (text == QLatin1String("(")) {
            mUnmatchedParentheses.append(index);
        } else if (text == QLatin1String(")")) {
            if (!mUnmatchedParentheses.isEmpty()) {
                const int open = mUnmatchedParentheses.takeLast();
                mSession.tokens[open].matchingBracketIndex = index;
                stored.matchingBracketIndex = open;
            }
        }
    }
    return index;
}

void DirectiveEngine::rollbackUnclosedAttrFilter(FileFrame &fs)
{
    if (fs.attrSpanStartIndex >= 0) {
        const int start = fs.attrSpanStartIndex;
        if (start >= 0 && start < mSession.tokens.size()) {
            const QStringView ws = mSession.tokens.at(start).leadingSpace;
            const bool bol = mSession.tokens.at(start).atBol;
            mSession.tokens.resize(start);
            fs.attrPendingLeadingSpace = ws;
            fs.attrHasPendingLeadingSpace = true;
            fs.attrPendingAtBol = bol;
        }
    }
    fs.attrSpanStartIndex = -1;
    fs.attrFilterDepth = 0;
    fs.attrCandidateIndex = -1;
}

inline int DirectiveEngine::appendTokenAfterAttrFilter(const PreprocessedToken &token)
{
    const int idx = appendToken(token);
    FileFrame &fs = *mFileFrames.back();
    if (!fs.attrHasPendingLeadingSpace)
        return idx;
    if (!fs.attrPendingLeadingSpace.isEmpty()) {
        PreprocessedToken &dst = mSession.tokens[idx];
        QString merged(fs.attrPendingLeadingSpace.toString());
        merged.append(dst.leadingSpace);
        dst.leadingSpace = mSession.tokenPool.copyText(merged);
    }
    if (fs.attrPendingAtBol)
        mSession.tokens[idx].atBol = true;
    fs.attrPendingLeadingSpace = QStringView();
    fs.attrHasPendingLeadingSpace = false;
    fs.attrPendingAtBol = false;
    return idx;
}

inline void DirectiveEngine::appendCodeTokenFiltered(const PreprocessedToken &token)
{
    FileFrame &fs = *mFileFrames.back();

    if (fs.attrSpanStartIndex >= 0) {
        mSession.tokens.append(token);
        mSession.tokens.last().matchingBracketIndex = -1;
        if (token.kind == Kind::Operator && token.text.size() == 1) {
            const QChar ch = token.text.at(0);
            if (ch == fs.attrOpenChar)
                ++fs.attrFilterDepth;
            else if (ch == fs.attrCloseChar)
                --fs.attrFilterDepth;
        }
        if (fs.attrFilterDepth == 0)
            rollbackUnclosedAttrFilter(fs);
        return;
    }

    if (fs.attrCandidateIndex >= 0) {
        const bool bracketCandidate = fs.attrCandidateIsBracket;
        const int candidateIdx = fs.attrCandidateIndex;
        const bool opensSpan = token.kind == Kind::Operator
                && ((bracketCandidate && token.text == QLatin1String("["))
                    || (!bracketCandidate && token.text == QLatin1String("(")));
        if (opensSpan) {
            if (bracketCandidate) {
                if (!mUnmatchedBrackets.isEmpty() && mUnmatchedBrackets.last() == candidateIdx)
                    mUnmatchedBrackets.removeLast();
                fs.attrFilterDepth = 2;
            } else {
                fs.attrFilterDepth = 1;
            }
            fs.attrSpanStartIndex = candidateIdx;
            fs.attrCandidateIndex = -1;
            fs.attrOpenChar = bracketCandidate ? QLatin1Char('[') : QLatin1Char('(');
            fs.attrCloseChar = bracketCandidate ? QLatin1Char(']') : QLatin1Char(')');
            mSession.tokens.append(token);
            mSession.tokens.last().matchingBracketIndex = -1;
            return;
        }
        fs.attrCandidateIndex = -1;
    }

    if (token.kind == Kind::Operator && token.text == QLatin1String("[")) {
        fs.attrCandidateIndex = appendTokenAfterAttrFilter(token);
        fs.attrCandidateIsBracket = true;
        return;
    }
    if (token.kind == Kind::Identifier) {
        bool isKw = false;
        switch (token.text.size()) {
        case 7:
            isKw = token.text == QLatin1String("alignas")
                    || token.text == QLatin1String("_Pragma");
            break;
        case 11:
            isKw = token.text == QLatin1String("__attribute");
            break;
        case 13:
            if (token.text == QLatin1String("__extension__")) {
                if (!fs.attrHasPendingLeadingSpace) {
                    fs.attrPendingLeadingSpace = token.leadingSpace;
                    fs.attrHasPendingLeadingSpace = true;
                    fs.attrPendingAtBol = token.atBol;
                }
                return;
            }
            isKw = token.text == QLatin1String("__attribute__");
            break;
        default:
            break;
        }
        if (isKw) {
            fs.attrCandidateIndex = appendTokenAfterAttrFilter(token);
            fs.attrCandidateIsBracket = false;
            return;
        }
    }
    appendTokenAfterAttrFilter(token);
}

void DirectiveEngine::finishTokenPairing()
{
    auto closeUnmatched = [&](QVector<int> &stack) {
        for (int open : stack) {
            auto it = std::upper_bound(mBoundaryIndices.constBegin(),
                                       mBoundaryIndices.constEnd(), open);
            mSession.tokens[open].matchingBracketIndex = it == mBoundaryIndices.constEnd()
                    ? mSession.tokens.size() : *it;
        }
        stack.clear();
    };
    closeUnmatched(mUnmatchedBraces);
    closeUnmatched(mUnmatchedBrackets);
    closeUnmatched(mUnmatchedParentheses);
}

void DirectiveEngine::processDefineDirective(const QVector<PreprocessedToken> &operands,
                                             const PreprocessedToken &directiveHead)
{
    QVector<PreprocessedToken> kept;
    filterDefineOperandTokens(operands, kept);
    if (kept.isEmpty())
        return;
    const QString name = kept.first().text.toString();
    int idx = 1;
    QString args;
    if (idx < kept.size() && isOp(kept.at(idx), QLatin1String("("))
            && kept.at(idx).leadingSpace.isEmpty()) {
        int depth = 0;
        int closeIdx = -1;
        for (int i = idx; i < kept.size(); ++i) {
            if (isOp(kept.at(i), QLatin1String("(")))
                ++depth;
            else if (isOp(kept.at(i), QLatin1String(")"))) {
                --depth;
                if (depth == 0) {
                    closeIdx = i;
                    break;
                }
            }
        }
        if (closeIdx < 0)
            closeIdx = kept.size() - 1;
        args = concatTokenRangeArena(mSession.tokenPool, kept, idx, closeIdx + 1, true).toString();
        idx = closeIdx + 1;
    }

    // Like GCC, reject a macro whose replacement body starts or ends with '##'
    // and leave any previous definition untouched.
    if (idx < kept.size() && (isOp(kept.at(idx), QLatin1String("##"))
                             || isOp(kept.last(), QLatin1String("##"))))
        return;

    const QStringView valueView = concatTokenRangeArena(mSession.tokenPool, kept,
                                                        idx, kept.size(), false);
    const QString value = valueView.trimmed().toString();

    PParsedFile current = mSession.includeStack.back();
    if (name == current->includeGuardMacroName)
        current->includeGuardDefined = true;

    mOwner.registerMacroDefine(&mSession, current->fileName, name, args, value, false,
                            directiveHead.position);

    qsizetype dispLen = 8;
    for (int i = 0; i < kept.size(); ++i) {
        if (i > 0)
            dispLen += kept.at(i).leadingSpace.size();
        dispLen += kept.at(i).text.size();
    }
    QChar *dispBuf = mSession.tokenPool.allocateChars(dispLen);
    for (int k = 0; k < 8; ++k)
        dispBuf[k] = QLatin1Char("#define "[k]);
    qsizetype at = 8;
    for (int i = 0; i < kept.size(); ++i) {
        const QStringView ws = i > 0 ? kept.at(i).leadingSpace : QStringView();
        const QStringView txt = kept.at(i).text;
        if (!ws.isEmpty()) {
            std::memcpy(dispBuf + at, ws.data(), static_cast<size_t>(ws.size()) * sizeof(QChar));
            at += ws.size();
        }
        if (!txt.isEmpty()) {
            std::memcpy(dispBuf + at, txt.data(), static_cast<size_t>(txt.size()) * sizeof(QChar));
            at += txt.size();
        }
    }

    PreprocessedToken token;
    token.kind = Kind::Preprocessor;
    token.text = QStringView(dispBuf, dispLen);
    token.fileName = directiveHead.fileName;
    token.position = directiveHead.position;
    token.leadingSpace = directiveHead.leadingSpace;
    token.atBol = true;
    appendToken(token);
}

void DirectiveEngine::processUndefDirective(const QVector<PreprocessedToken> &operands,
                                            const PreprocessedToken &directiveHead)
{
    const QStringView nameView = operands.isEmpty() ? QStringView() : operands.first().text;
    const PDefine *found = operands.isEmpty()
            ? nullptr : mSession.macroIndex.valuePtr(nameView, operands.first().identifierHash);
    if (found) {
        const PDefine define = *found;
        mSession.macroIndex.remove(nameView);
        const QString name = nameView.toString();
        PReplayOccurrence occurrence = mOwner.replayOccurrenceForFile(mSession);
        if (occurrence) {
            occurrence->defines()->remove(name);
            occurrence->undefines()->insert(name, define);
        }
    }

    PreprocessedToken token;
    token.kind = Kind::Preprocessor;
    QChar *buf = mSession.tokenPool.allocateChars(7 + nameView.size());
    for (int k = 0; k < 7; ++k)
        buf[k] = QLatin1Char("#undef "[k]);
    if (!nameView.isEmpty())
        std::memcpy(buf + 7, nameView.data(), static_cast<size_t>(nameView.size()) * sizeof(QChar));
    token.text = QStringView(buf, 7 + nameView.size());
    token.fileName = directiveHead.fileName;
    token.position = directiveHead.position;
    token.leadingSpace = directiveHead.leadingSpace;
    token.atBol = true;
    appendToken(token);
}

void DirectiveEngine::processIncludeDirective(const QVector<PreprocessedToken> &operands,
                                        bool fromNext, int directiveLogicalLine)
{
    if (mOwner.topBranchResult(mSession) != CppPreprocessor::BranchResult::Active)
        return;
    if (operands.isEmpty())
        return;

    QVector<PreprocessedToken> operand = operands;
    if (!startsWithAngleOrQuote(operands)) {
        mMacroEngine.setCompilerType(mOwner.mParsingOptions.compilerType);
        operand = mMacroEngine.expandTokens(operands);
    }
    const std::optional<IncludeHeaderName> header = readHeaderNameOperand(operand);
    if (!header.has_value())
        return;

    PParsedFile parent = mSession.includeStack.back();
    const QString path = resolveHeaderPath(*header, fromNext, parent->fileName);
    if (path.isEmpty())
        return;

    const int beforeSize = mSession.includeStack.size();
    mOwner.openInclude(mSession, path, directiveLogicalLine);
    if (mSession.restartRequested || mOwner.stopRequested())
        return;
    if (mSession.includeStack.size() <= beforeSize)
        return;

    PParsedFile child = mSession.includeStack.back();
    appendBoundaryToken(child->fileName, 0);
    pushFileFrame(child);
}

bool DirectiveEngine::evaluateCondition(const QVector<PreprocessedToken> &operands)
{
    mMacroEngine.setCompilerType(mOwner.mParsingOptions.compilerType);
    ConditionTokenCursor cursor(mMacroEngine, operands);
    ConditionEvaluator evaluator(cursor);
    qlonglong result = 0;
    const bool valid = evaluator.evaluate(result);
    return valid && result != 0;
}

QString DirectiveEngine::resolveHeaderPath(const IncludeHeaderName &header,
                                                  bool fromNext,
                                                  const QString &relativeTo) const
{
    int fromIndex = 0;
    if (fromNext) {
        const QString currentDir = excludeTrailingPathDelimiter(extractFileDir(relativeTo));
        const int index = mOwner.mIncludePathList.indexOf(currentDir);
        if (index >= 0)
            fromIndex = index + 1;
    }
    if (header.angleBrackets)
        return getSystemHeaderFilename(header.fileName, mOwner.mIncludePathList, fromIndex);
    QString local = getLocalHeaderFilename(relativeTo, header.fileName);
    if (local.isEmpty())
        local = getSystemHeaderFilename(header.fileName, mOwner.mIncludePathList, fromIndex);
    return local;
}
