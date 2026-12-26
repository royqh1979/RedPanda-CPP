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
                           CppPreprocessor::Session &session);
    ~UnifiedDirectiveEngine();
    UnifiedDirectiveEngine(const UnifiedDirectiveEngine &) = delete;
    UnifiedDirectiveEngine &operator=(const UnifiedDirectiveEngine &) = delete;

    void run();

private:
    struct FrameState {
        PParsedFile parsedFile;
        std::unique_ptr<UnifiedSourceCursor> cursor;
        int filterSpanStart = -1;
        int filterDepth = 0;
        QChar filterOpenChar;
        QChar filterCloseChar;
        int filterCandidateIndex = -1;
        bool filterCandidateIsBracket = false;
        QStringView filterPendingWs;
        bool filterHasPendingWs = false;
        bool filterPendingAtBol = false;
    };


    void pushFrameState(const PParsedFile &parsedFile);
    void emitRootEnter();
    void closeCurrentFrame();


    bool isDirectiveStart(const UnifiedToken &token) const;
    void processDirective(UnifiedToken hashToken, int localLine);
    void processCodeRun();
    void runActiveDefine(const QVector<UnifiedToken> &operands, const UnifiedToken &hashToken);
    void runActiveUndef(const QVector<UnifiedToken> &operands, const UnifiedToken &hashToken);
    void runInclude(const QVector<UnifiedToken> &operands, bool fromNext, int startLocalLine);

    bool evaluateCondition(const QVector<UnifiedToken> &operands);
    QString resolveHeaderPath(const UnifiedHeaderName &header, bool fromNext,
                              const QString &relativeTo) const;
    void appendBoundaryToken(const QString &targetFileName,
                             int targetLine);
    int appendToken(const UnifiedToken &token);
    void appendCodeToken(const UnifiedToken &token);
    void settleFrameFilter(FrameState &fs);
    void applyPendingFilterWs(FrameState &fs, UnifiedToken &token);
    void finishTokenPairing();

    CppPreprocessor &mOwner;
    CppPreprocessor::Session &mSession;
    UnifiedMacroEngine mMacroEngine;
    std::vector<std::unique_ptr<FrameState>> mFrames;
    QVector<int> mUnmatchedBraces;
    QVector<int> mUnmatchedBrackets;
    QVector<int> mUnmatchedParentheses;
    QVector<int> mBoundaryIndices;
    QVector<UnifiedToken> mDirectiveOperands;
};

#endif // UNIFIEDDIRECTIVEENGINE_H
