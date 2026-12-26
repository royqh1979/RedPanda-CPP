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
#ifndef DIRECTIVEENGINE_H
#define DIRECTIVEENGINE_H

#include <memory>
#include <vector>
#include <optional>

#include <QHash>
#include <QString>
#include <QVector>

#include "cpppreprocessor.h"
#include "macroengine.h"
#include "sourcetokencursor.h"

struct IncludeHeaderName {
    QString fileName;
    bool angleBrackets = false;
};

std::optional<IncludeHeaderName> readHeaderNameOperand(
        const QVector<PreprocessedToken> &operand);

class DirectiveEngine
{
public:
    DirectiveEngine(CppPreprocessor &owner,
                           CppPreprocessor::Session &session);
    ~DirectiveEngine();
    DirectiveEngine(const DirectiveEngine &) = delete;
    DirectiveEngine &operator=(const DirectiveEngine &) = delete;

    void run();

private:
    struct FileFrame {
        PParsedFile parsedFile;
        std::unique_ptr<SourceTokenCursor> cursor;
        int attrSpanStartIndex = -1;
        int attrFilterDepth = 0;
        QChar attrOpenChar;
        QChar attrCloseChar;
        int attrCandidateIndex = -1;
        bool attrCandidateIsBracket = false;
        QStringView attrPendingLeadingSpace;
        bool attrHasPendingLeadingSpace = false;
        bool attrPendingAtBol = false;
    };


    void pushFileFrame(const PParsedFile &parsedFile);
    void emitRootEnter();
    void closeCurrentFileFrame();


    bool isDirectiveStart(const PreprocessedToken &token) const;
    void processDirective(PreprocessedToken directiveHead, int directiveLogicalLine);
    void emitActiveCodeSegment();
    void skipInactiveBranchSegment();
    struct SegmentEmitContext {
        DirectiveEngine *engine;
        bool anyCodeEmitted = false;
    };
    static void emitSegmentCodeToken(void *ctx, const PreprocessedToken &token);
    void processDefineDirective(const QVector<PreprocessedToken> &operands, const PreprocessedToken &directiveHead);
    void processUndefDirective(const QVector<PreprocessedToken> &operands, const PreprocessedToken &directiveHead);
    void processIncludeDirective(const QVector<PreprocessedToken> &operands, bool fromNext, int directiveLogicalLine);

    bool evaluateCondition(const QVector<PreprocessedToken> &operands);
    QString resolveHeaderPath(const IncludeHeaderName &header, bool fromNext,
                              const QString &relativeTo) const;
    void appendBoundaryToken(const QString &targetFileName,
                             int targetLine);
    int appendToken(const PreprocessedToken &token);
    void appendCodeTokenFiltered(const PreprocessedToken &token);
    int appendTokenAfterAttrFilter(const PreprocessedToken &token);
    void rollbackUnclosedAttrFilter(FileFrame &fs);
    void finishTokenPairing();

    CppPreprocessor &mOwner;
    CppPreprocessor::Session &mSession;
    MacroEngine mMacroEngine;
    std::vector<std::unique_ptr<FileFrame>> mFileFrames;
    QVector<int> mUnmatchedBraces;
    QVector<int> mUnmatchedBrackets;
    QVector<int> mUnmatchedParentheses;
    QVector<int> mBoundaryIndices;
    QVector<PreprocessedToken> mDirectiveOperands;
};

#endif // DIRECTIVEENGINE_H
