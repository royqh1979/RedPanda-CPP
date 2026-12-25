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
#ifndef UNIFIEDDIRECTIVEENGINE_H
#define UNIFIEDDIRECTIVEENGINE_H

#include <memory>
#include <vector>
#include <optional>

#include <QHash>
#include <QString>
#include <QVector>

#include "cpppreprocessor.h"
#include "unifiedmacroengine.h"
#include "unifiedtokenbuffer.h"
#include "unifiedsourcecursor.h"

struct UnifiedHeaderName {
    QString fileName;
    bool angle = false;
};

std::optional<UnifiedHeaderName> readHeaderNameOperand(
        const QVector<UnifiedToken> &operand);

class UnifiedDirectiveEngine
{
public:
    UnifiedDirectiveEngine(CppPreprocessor &owner,
                           CppPreprocessor::Session &session,
                           UnifiedTokenBatch &batch);
    ~UnifiedDirectiveEngine();
    UnifiedDirectiveEngine(const UnifiedDirectiveEngine &) = delete;
    UnifiedDirectiveEngine &operator=(const UnifiedDirectiveEngine &) = delete;

    void run();

private:
    struct FrameState {
        PParsedFile parsedFile;
        std::unique_ptr<UnifiedSourceCursor> cursor;
        QVector<int> localToLayoutRow;
        QVector<bool> plainCodeLine;
        int lastScannedPhysLine = -1;
    };

    struct CppCompatibilityFilterState;

    void pushFrameState(const PParsedFile &parsedFile);
    void emitRootEnter();
    void closeCurrentFrame();

    int reserveThrough(FrameState &fs, int localPhysicalLine);
    int layoutRowFor(FrameState &fs, int localLogicalLine);
    QStringView trailingWhitespaceForPhysicalLine(FrameState &fs, int localPhysicalLine) const;
    void finalizeTrailingWhitespace(FrameState &fs);
    void finalizeLayoutClassification();

    bool isDirectiveStart(const UnifiedToken &token) const;
    bool isKnownCommand(const QString &command) const;
    void processDirective();
    void processCodeRun();
    void runActiveDefine(const QVector<UnifiedToken> &operands, const UnifiedToken &hashToken, int endPhysicalLine);
    void runActiveUndef(const QVector<UnifiedToken> &operands, const UnifiedToken &hashToken, int endPhysicalLine);
    void runInclude(const QVector<UnifiedToken> &operands, bool fromNext, int startLocalLine, int endPhysicalLine);
    bool handleConditionDirective(const QString &command, const QVector<UnifiedToken> &operands,
                                  FrameState &fs, int startLocalLine);

    bool evaluateCondition(const QVector<UnifiedToken> &operands);
    QString resolveHeaderPath(const UnifiedHeaderName &header, bool fromNext,
                              const QString &relativeTo) const;
    QString reconstructTokensText(const QVector<UnifiedToken> &tokens, bool skipFirstWs) const;
    void emitFilteredCode(const QVector<UnifiedToken> &tokens, bool flush);
    int appendBoundaryToken(UnifiedBoundaryKind kind, SourceFileId targetFileId,
                            int targetLine, int occurrence, const QString &ancestor,
                            int layoutLogicalRow);

    CppPreprocessor &mOwner;
    CppPreprocessor::Session &mSession;
    UnifiedTokenBatch &mBatch;
    UnifiedMacroEngine mMacroEngine;
    std::vector<std::unique_ptr<FrameState>> mFrames;
    std::unique_ptr<CppCompatibilityFilterState> mFilter;
};

#endif // UNIFIEDDIRECTIVEENGINE_H
