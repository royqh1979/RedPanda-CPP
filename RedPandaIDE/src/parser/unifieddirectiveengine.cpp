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
    return t.kind == Kind::Operator && t.spelling == text;
}

bool startsWithAngleOrQuote(const QVector<UnifiedToken> &tokens)
{
    if (tokens.isEmpty() || tokens.first().spelling.isEmpty())
        return false;
    const QChar c = tokens.first().spelling.at(0);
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
            name += operand.at(i).leadingWhitespace.toString();
            if (isOp(operand.at(i), QLatin1String(">"))) {
                UnifiedHeaderName result;
                result.fileName = name;
                result.angle = true;
                return result;
            }
            name += operand.at(i).spelling.toString();
        }
        return std::nullopt;
    }

    for (const UnifiedToken &t : operand) {
        if (t.kind != Kind::StringLiteral)
            continue;
        const int q1 = t.spelling.indexOf(QLatin1Char('"'));
        if (q1 < 0)
            continue;
        const int q2 = t.spelling.indexOf(QLatin1Char('"'), q1 + 1);
        if (q2 < 0)
            continue;
        UnifiedHeaderName result;
        result.fileName = t.spelling.mid(q1 + 1, q2 - q1 - 1).toString();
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
        skippedWs += t.leadingWhitespace.toString();
    }

    void emitVisible(const UnifiedToken &t, SourceManager &sources,
                     QVector<UnifiedToken> &out)
    {
        UnifiedToken v = t;
        if (!skippedWs.isEmpty()) {
            v.leadingWhitespace = sources.storeSyntheticText(
                        skippedWs + v.leadingWhitespace.toString());
        }
        if (hasSkippedWs && skippedFirstAtBol)
            v.atBol = true;
        skippedWs.clear();
        hasSkippedWs = false;
        skippedFirstAtBol = false;
        out.append(v);
    }

    void process(QVector<UnifiedToken> tokens, bool flush, SourceManager &sources,
                 QVector<UnifiedToken> &out)
    {
        QVector<UnifiedToken> buf = carry + tokens;
        int i = 0;
        const int n = buf.size();

        while (i < n) {
            const UnifiedToken &t = buf.at(i);
            if (attrBracketDepth > 0) {
                if (t.kind == Kind::Operator && t.spelling == QLatin1String("[")) {
                    if (i + 1 < n && isOp(buf.at(i + 1), QLatin1String("["))) {
                        noteSkipped(t);
                        noteSkipped(buf.at(i + 1));
                        i += 2;
                        ++attrBracketDepth;
                        continue;
                    }
                    if (i + 1 >= n && !flush) {
                        break;
                    }
                }
                if (t.kind == Kind::Operator && t.spelling == QLatin1String("]")) {
                    if (i + 1 < n && isOp(buf.at(i + 1), QLatin1String("]"))) {
                        noteSkipped(t);
                        noteSkipped(buf.at(i + 1));
                        i += 2;
                        --attrBracketDepth;
                        continue;
                    }
                    if (i + 1 >= n && !flush) {
                        break;
                    }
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
                emitVisible(t, sources, out);
                ++i;
                continue;
            }

            if (t.kind == Kind::Identifier) {
                const QStringView text = t.spelling;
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

            emitVisible(t, sources, out);
            ++i;
        }

        carry = buf.mid(i);
        if (flush && carry.isEmpty() && !skippedWs.isEmpty()) {
            skippedWs.clear();
            hasSkippedWs = false;
            skippedFirstAtBol = false;
        }
    }
};

UnifiedDirectiveEngine::UnifiedDirectiveEngine(CppPreprocessor &owner,
                                               CppPreprocessor::Session &session,
                                               UnifiedTokenBatch &batch)
    : mOwner(owner),
      mSession(session),
      mBatch(batch),
      mMacroEngine(batch.sources(), [this](QStringView name) -> PDefine {
          return mSession.defines.value(
                      QString::fromRawData(name.data(), name.size()), PDefine());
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

    pushFrameState(mSession.includeStack.back());
    emitRootEnter();

    while (!mSession.includeStack.isEmpty() && !mSession.restartRequested
           && !mOwner.stopRequested()) {
        if (mFrames.empty()
                || mSession.includeStack.back() != mFrames.back()->parsedFile)
            break;
        FrameState &fs = *mFrames.back();
        const std::optional<UnifiedToken> peek = fs.cursor->peekToken();
        if (mOwner.stopRequested() || mSession.restartRequested)
            break;
        if (!peek.has_value()) {
            closeCurrentFrame();
            continue;
        }
        if (isDirectiveStart(*peek))
            processDirective();
        else
            processCodeRun();
    }

    if (mSession.includeStack.isEmpty() && !mSession.restartRequested
            && !mOwner.stopRequested())
        finalizeLayoutClassification();
}

void UnifiedDirectiveEngine::pushFrameState(const PParsedFile &parsedFile)
{
    std::unique_ptr<FrameState> state = std::make_unique<FrameState>();
    state->parsedFile = parsedFile;
    state->cursor = std::make_unique<UnifiedSourceCursor>(
                mBatch.sources(), parsedFile->sourceFileId, SourcePosition{0, 0},
                [this]() { return mOwner.stopRequested() || mSession.restartRequested; });
    mFrames.push_back(std::move(state));
}

void UnifiedDirectiveEngine::emitRootEnter()
{
    PParsedFile root = mSession.includeStack.back();
    const int boundaryVecIndex = appendBoundaryToken(
                UnifiedBoundaryKind::Enter, root->sourceFileId, 0,
                root->occurrenceIndex, root->boundaryAncestor, 0);
    UnifiedLayoutLine line;
    line.kind = UnifiedLayoutKind::Boundary;
    line.payloadIndex = boundaryVecIndex;
    mBatch.appendLayoutLine(line);
}

int UnifiedDirectiveEngine::appendBoundaryToken(UnifiedBoundaryKind kind,
                                                SourceFileId targetFileId,
                                                int targetLine, int occurrence,
                                                const QString &ancestor,
                                                int layoutLogicalRow)
{
    UnifiedToken token;
    token.kind = Kind::Whitespace;
    token.spelling = QStringView(spaceString());
    token.leadingWhitespace = QStringView();
    token.atBol = true;
    token.logicalLine = layoutLogicalRow;
    token.spellingLocation = UnifiedSourceLocation{targetFileId, SourcePosition{targetLine, 0}};
    token.effectiveLocation = token.spellingLocation;

    UnifiedFileBoundary boundary;
    boundary.kind = kind;
    boundary.targetFileId = targetFileId;
    boundary.targetLine = targetLine;
    boundary.occurrence = occurrence;
    boundary.boundaryAncestor = ancestor;

    mBatch.buffer().appendBoundary(token, boundary);
    return mBatch.buffer().boundaries().size() - 1;
}

void UnifiedDirectiveEngine::closeCurrentFrame()
{
    FrameState &fs = *mFrames.back();
    emitFilteredCode(QVector<UnifiedToken>(), true);

    const int lineCount = mBatch.sources().file(fs.parsedFile->sourceFileId).lines().size();
    if (lineCount > 0) {
        reserveThrough(fs, lineCount - 1);
        const bool activeAtEnd = mOwner.getCurrentBranch(mSession)
                == CppPreprocessor::BranchResult::isTrue;
        for (int p = fs.lastScannedPhysLine + 1; p < fs.plainCodeLine.size(); ++p)
            fs.plainCodeLine[p] = activeAtEnd;
    }
    finalizeTrailingWhitespace(fs);

    mFrames.pop_back();
    mOwner.closeInclude(mSession);

    if (mSession.includeStack.isEmpty() || mSession.restartRequested
            || mOwner.stopRequested())
        return;

    PParsedFile parent = mSession.includeStack.back();
    const int returnLayoutRow = mBatch.mLayoutLines.size();
    const int boundaryVecIndex = appendBoundaryToken(
                UnifiedBoundaryKind::Return, parent->sourceFileId,
                parent->index + 1, parent->occurrenceIndex,
                parent->boundaryAncestor, returnLayoutRow);
    UnifiedLayoutLine line;
    line.kind = UnifiedLayoutKind::Boundary;
    line.payloadIndex = boundaryVecIndex;
    mBatch.appendLayoutLine(line);
}

int UnifiedDirectiveEngine::reserveThrough(FrameState &fs, int localPhysicalLine)
{
    if (localPhysicalLine < 0)
        return -1;
    while (fs.localToLayoutRow.size() <= localPhysicalLine) {
        UnifiedLayoutLine line;
        line.kind = UnifiedLayoutKind::Blank;
        const int row = mBatch.appendLayoutLine(line);
        fs.localToLayoutRow.append(row);
        fs.plainCodeLine.append(false);
    }
    return fs.localToLayoutRow.at(localPhysicalLine);
}

int UnifiedDirectiveEngine::layoutRowFor(FrameState &fs, int localLogicalLine)
{
    reserveThrough(fs, localLogicalLine);
    return fs.localToLayoutRow.value(localLogicalLine, -1);
}

QStringView UnifiedDirectiveEngine::trailingWhitespaceForPhysicalLine(
        FrameState &fs, int localPhysicalLine) const
{
    const QVector<UnifiedSourceLineLayout> &layouts = fs.cursor->lineLayouts();
    for (const UnifiedSourceLineLayout &l : layouts) {
        if (l.physicalLine == localPhysicalLine)
            return l.trailingWhitespace;
    }
    return QStringView();
}

void UnifiedDirectiveEngine::finalizeTrailingWhitespace(FrameState &fs)
{
    for (const UnifiedSourceLineLayout &l : fs.cursor->lineLayouts()) {
        const int localLine = l.physicalLine;
        if (localLine < 0 || localLine >= fs.localToLayoutRow.size())
            continue;
        if (!fs.plainCodeLine.at(localLine))
            continue;
        const int row = fs.localToLayoutRow.at(localLine);
        UnifiedLayoutLine line = mBatch.mLayoutLines.at(row);
        if (line.kind == UnifiedLayoutKind::Directive
                || line.kind == UnifiedLayoutKind::Boundary)
            continue;
        line.trailingWhitespace = l.trailingWhitespace;
        mBatch.patchLayoutLine(row, line);
    }
}

void UnifiedDirectiveEngine::finalizeLayoutClassification()
{
    const QVector<bool> occupied = computeUnifiedLayoutOccupancy(
                mBatch.buffer(), mBatch.mLayoutLines.size());
    for (int i = 0; i < mBatch.mLayoutLines.size(); ++i) {
        UnifiedLayoutLine line = mBatch.mLayoutLines.at(i);
        if (occupied.at(i)) {
            line.kind = UnifiedLayoutKind::Code;
        } else if (line.kind != UnifiedLayoutKind::Directive
                   && line.kind != UnifiedLayoutKind::Boundary) {
            line.kind = UnifiedLayoutKind::Blank;
        }
        mBatch.patchLayoutLine(i, line);
    }
}

bool UnifiedDirectiveEngine::isDirectiveStart(const UnifiedToken &token) const
{
    return token.kind == Kind::Operator && token.spelling == QLatin1String("#")
            && token.atBol;
}

bool UnifiedDirectiveEngine::isKnownCommand(const QString &command) const
{
    static const QSet<QString> commands{
        QStringLiteral("if"), QStringLiteral("ifdef"), QStringLiteral("ifndef"),
        QStringLiteral("elif"), QStringLiteral("elifdef"), QStringLiteral("elifndef"),
        QStringLiteral("else"), QStringLiteral("endif"), QStringLiteral("define"),
        QStringLiteral("undef"), QStringLiteral("include"), QStringLiteral("include_next"),
        QStringLiteral("pragma")
    };
    return commands.contains(command);
}

void UnifiedDirectiveEngine::processDirective()
{
    emitFilteredCode(QVector<UnifiedToken>(), true);

    FrameState &fs = *mFrames.back();
    const std::optional<UnifiedToken> hashOpt = fs.cursor->nextToken();
    if (!hashOpt.has_value())
        return;
    const UnifiedToken hashToken = *hashOpt;
    const int localLine = hashToken.logicalLine;
    mSession.index = localLine;

    QVector<UnifiedToken> operands;
    std::optional<UnifiedToken> commandToken;
    if (std::optional<UnifiedToken> peek = fs.cursor->peekToken()) {
        if (peek->logicalLine == localLine) {
            commandToken = *fs.cursor->nextToken();
            while (std::optional<UnifiedToken> opPeek = fs.cursor->peekToken()) {
                if (opPeek->logicalLine != localLine)
                    break;
                operands.append(*fs.cursor->nextToken());
            }
        }
    }

    int endPhysicalLine = localLine;
    if (commandToken.has_value())
        endPhysicalLine = qMax(endPhysicalLine, commandToken->spellingLocation.position.line);
    for (const UnifiedToken &t : operands)
        endPhysicalLine = qMax(endPhysicalLine, t.spellingLocation.position.line);
    reserveThrough(fs, endPhysicalLine);

    PParsedFile current = mSession.includeStack.back();
    if (current->guardClosed)
        current->contentAfterGuard = true;

    const bool branchBefore = mOwner.getCurrentBranch(mSession)
            == CppPreprocessor::BranchResult::isTrue;
    for (int p = fs.lastScannedPhysLine + 1; p < localLine
         && p < fs.plainCodeLine.size(); ++p)
        fs.plainCodeLine[p] = branchBefore;
    for (int p = localLine + 1; p <= endPhysicalLine
         && p < fs.plainCodeLine.size(); ++p)
        fs.plainCodeLine[p] = false;
    fs.lastScannedPhysLine = qMax(fs.lastScannedPhysLine, endPhysicalLine);

    const QString command = commandToken.has_value()
            ? commandToken->spelling.toString() : QString();
    if (isKnownCommand(command)) {
        const bool branchTrue = mOwner.getCurrentBranch(mSession)
                == CppPreprocessor::BranchResult::isTrue;
        if (handleConditionDirective(command, operands, fs, localLine)) {
            // handled conditional branch directive
        } else if (command == QLatin1String("define")) {
            if (branchTrue)
                runActiveDefine(operands, hashToken, endPhysicalLine);
        } else if (command == QLatin1String("undef")) {
            if (branchTrue)
                runActiveUndef(operands, hashToken, endPhysicalLine);
        } else if (command == QLatin1String("include") || command == QLatin1String("include_next")) {
            runInclude(operands, command == QLatin1String("include_next"),
                       localLine, endPhysicalLine);
        } else if (command == QLatin1String("pragma")) {
            if (reconstructTokensText(operands, true).trimmed() == QLatin1String("once")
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
    QVector<UnifiedToken> chunk;
    int maxPhysLine = 0;
    while (true) {
        std::optional<UnifiedToken> peek = fs.cursor->peekToken();
        if (!peek.has_value() || isDirectiveStart(*peek))
            break;
        const UnifiedToken t = *fs.cursor->nextToken();
        maxPhysLine = qMax(maxPhysLine, t.spellingLocation.position.line);
        chunk.append(t);
        if (mOwner.stopRequested() || mSession.restartRequested)
            return;
    }
    if (chunk.isEmpty())
        return;

    PParsedFile current = mSession.includeStack.back();
    const bool active = mOwner.getCurrentBranch(mSession)
            == CppPreprocessor::BranchResult::isTrue;
    int firstPhys = chunk.first().spellingLocation.position.line;
    for (const UnifiedToken &t : chunk)
        firstPhys = qMin(firstPhys, t.spellingLocation.position.line);
    reserveThrough(fs, maxPhysLine);
    for (int p = fs.lastScannedPhysLine + 1; p < firstPhys
         && p < fs.plainCodeLine.size(); ++p)
        fs.plainCodeLine[p] = active;
    fs.lastScannedPhysLine = qMax(fs.lastScannedPhysLine, maxPhysLine);
    if (!active)
        return;

    if (current->guardClosed)
        current->contentAfterGuard = true;

    mMacroEngine.setCompilerType(mOwner.mParsingOptions.compilerType);
    QVector<UnifiedToken> expanded = mMacroEngine.expandTokens(chunk);

    const int fallbackRow = layoutRowFor(fs, chunk.first().logicalLine);
    QHash<int, bool> occupiedLocalLines;
    for (UnifiedToken &t : expanded) {
        const int localLogical = t.logicalLine;
        occupiedLocalLines.insert(localLogical, true);
        const int mappedRow = fs.localToLayoutRow.value(localLogical, fallbackRow);
        t.logicalLine = mappedRow;
    }
    QHash<int, bool> inputPhysicalLines;
    for (const UnifiedToken &t : chunk)
        inputPhysicalLines.insert(t.spellingLocation.position.line, true);
    for (int p = firstPhys; p <= maxPhysLine && p < fs.plainCodeLine.size(); ++p)
        fs.plainCodeLine[p] = occupiedLocalLines.contains(p) || !inputPhysicalLines.contains(p);

    emitFilteredCode(expanded, false);
}

void UnifiedDirectiveEngine::emitFilteredCode(const QVector<UnifiedToken> &tokens, bool flush)
{
    QVector<UnifiedToken> visible;
    mFilter->process(tokens, flush, mBatch.sources(), visible);
    for (const UnifiedToken &t : visible)
        mBatch.buffer().append(t);
}

void UnifiedDirectiveEngine::runActiveDefine(const QVector<UnifiedToken> &operands,
                                             const UnifiedToken &hashToken,
                                             int endPhysicalLine)
{
    if (operands.isEmpty())
        return;
    const QString name = operands.first().spelling.toString();
    int idx = 1;
    QString args;
    if (idx < operands.size() && isOp(operands.at(idx), QLatin1String("("))
            && operands.at(idx).leadingWhitespace.isEmpty()) {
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
                argText += operands.at(i).leadingWhitespace.toString();
            argText += operands.at(i).spelling.toString();
        }
        args = argText;
        args.squeeze();
        idx = closeIdx + 1;
    }

    QString valueText;
    for (int i = idx; i < operands.size(); ++i) {
        valueText += operands.at(i).leadingWhitespace.toString();
        valueText += operands.at(i).spelling.toString();
    }
    QString value = mOwner.removeGCCAttributes(valueText.trimmed());
    value.squeeze();

    QString operandText = operands.first().spelling.toString();
    for (int i = 1; i < operands.size(); ++i) {
        operandText += operands.at(i).leadingWhitespace.toString();
        operandText += operands.at(i).spelling.toString();
    }
    FrameState &fs = *mFrames.back();
    const QString displayText = QStringLiteral("#define ") + operandText
            + trailingWhitespaceForPhysicalLine(fs, endPhysicalLine).toString();

    PParsedFile current = mSession.includeStack.back();
    if (name == current->includeGuardToken)
        current->includeGuardDefined = true;

    mOwner.addDefineByParts(&mSession, current->fileName, name, args, value, false,
                            SourcePosition{hashToken.spellingLocation.position.line,
                                           hashToken.spellingLocation.position.ch});

    UnifiedDirective dir;
    dir.kind = UnifiedDirective::Kind::Define;
    dir.name = name;
    dir.args = args;
    dir.value = value;
    dir.displayText = displayText;
    dir.sourceLocation = hashToken.spellingLocation;
    dir.sourceEndCh = operands.last().spellingLocation.position.ch
            + operands.last().spelling.size();

    UnifiedToken token;
    token.spelling = mBatch.sources().storeSyntheticText(displayText);
    token.spellingLocation = hashToken.spellingLocation;
    token.effectiveLocation = hashToken.effectiveLocation;
    token.leadingWhitespace = hashToken.leadingWhitespace;
    token.atBol = true;
    token.logicalLine = layoutRowFor(fs, hashToken.logicalLine);

    const int dirIndex = mBatch.appendDirective(token, dir);
    UnifiedLayoutLine line;
    line.kind = UnifiedLayoutKind::Directive;
    line.payloadIndex = dirIndex;
    mBatch.patchLayoutLine(token.logicalLine, line);
    if (hashToken.logicalLine >= 0 && hashToken.logicalLine < fs.plainCodeLine.size())
        fs.plainCodeLine[hashToken.logicalLine] = false;
}

void UnifiedDirectiveEngine::runActiveUndef(const QVector<UnifiedToken> &operands,
                                            const UnifiedToken &hashToken,
                                            int endPhysicalLine)
{
    Q_UNUSED(endPhysicalLine);
    const QString name = reconstructTokensText(operands, true).trimmed();
    PDefine define = mOwner.getDefine(mSession, name);
    if (define) {
        mSession.defines.remove(name);
        PReplayOccurrence occurrence = mOwner.replayOccurrenceForFile(mSession);
        if (occurrence) {
            occurrence->defines()->remove(name);
            occurrence->undefines()->insert(name, define);
        }
    }

    UnifiedDirective dir;
    dir.kind = UnifiedDirective::Kind::Undef;
    dir.name = name;
    dir.displayText = QStringLiteral("#undef ") + name;
    dir.sourceLocation = hashToken.spellingLocation;
    dir.sourceEndCh = operands.isEmpty() ? hashToken.spellingLocation.position.ch
            : operands.last().spellingLocation.position.ch + operands.last().spelling.size();

    FrameState &fs = *mFrames.back();
    UnifiedToken token;
    token.spelling = mBatch.sources().storeSyntheticText(dir.displayText);
    token.spellingLocation = hashToken.spellingLocation;
    token.effectiveLocation = hashToken.effectiveLocation;
    token.leadingWhitespace = hashToken.leadingWhitespace;
    token.atBol = true;
    token.logicalLine = layoutRowFor(fs, hashToken.logicalLine);

    const int dirIndex = mBatch.appendDirective(token, dir);
    UnifiedLayoutLine line;
    line.kind = UnifiedLayoutKind::Directive;
    line.payloadIndex = dirIndex;
    mBatch.patchLayoutLine(token.logicalLine, line);
    if (hashToken.logicalLine >= 0 && hashToken.logicalLine < fs.plainCodeLine.size())
        fs.plainCodeLine[hashToken.logicalLine] = false;
}

void UnifiedDirectiveEngine::runInclude(const QVector<UnifiedToken> &operands,
                                        bool fromNext, int startLocalLine,
                                        int endPhysicalLine)
{
    Q_UNUSED(endPhysicalLine);
    FrameState &fs = *mFrames.back();
    const int layoutRow = layoutRowFor(fs, startLocalLine);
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
    const int boundaryVecIndex = appendBoundaryToken(
                UnifiedBoundaryKind::Enter, child->sourceFileId, 0,
                child->occurrenceIndex, child->boundaryAncestor, layoutRow);
    UnifiedLayoutLine line;
    line.kind = UnifiedLayoutKind::Boundary;
    line.payloadIndex = boundaryVecIndex;
    mBatch.patchLayoutLine(layoutRow, line);
    if (startLocalLine >= 0 && startLocalLine < fs.plainCodeLine.size())
        fs.plainCodeLine[startLocalLine] = false;

    pushFrameState(child);
}

bool UnifiedDirectiveEngine::handleConditionDirective(
        const QString &command, const QVector<UnifiedToken> &operands,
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
            const QString name = reconstructTokensText(operands, true).trimmed();
            if (command == QLatin1String("ifndef") && mSession.fileJustOpenned) {
                mSession.includeStack.back()->guardBranchDepth = mSession.branchResults.count();
                mSession.includeStack.back()->includeGuardToken = name;
            }
            bool defined = mOwner.getDefine(mSession, name) != nullptr
                    || UnifiedConditionEvaluator::supportsConditionBuiltin(
                        mOwner.mParsingOptions.compilerType, name);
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
                const QString name = reconstructTokensText(operands, true).trimmed();
                bool defined = mOwner.getDefine(mSession, name) != nullptr;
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

QString UnifiedDirectiveEngine::reconstructTokensText(
        const QVector<UnifiedToken> &tokens, bool skipFirstWs) const
{
    QString result;
    for (int i = 0; i < tokens.size(); ++i) {
        if (i > 0 || !skipFirstWs)
            result += tokens.at(i).leadingWhitespace.toString();
        result += tokens.at(i).spelling.toString();
    }
    return result;
}
