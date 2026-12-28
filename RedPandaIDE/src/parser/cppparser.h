/*
 * Copyright (C) 2020-2026 Roy Qu (royqh1979@gmail.com)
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
#ifndef CPPPARSER_H
#define CPPPARSER_H

#include <QMutex>
#include <QObject>
#include <QThread>
#include <QVector>
#include <atomic>
#include <functional>
#include <memory>
#include <qsynedit/cppidentifier.h>
#include "statementmodel.h"
#include "cpppreprocessor.h"
#include "cppexpressionevaluator.h"

class CppParser;
using PCppParser = std::shared_ptr<CppParser>;

class CppParser : public QObject
{
    Q_OBJECT
public:
    struct ParseFileCommand {
        QString fileName;
        QString contextFilename;
        bool updateView;
    };
    struct FunctionCallDisplay {
        QString name;
        QString fullName;
        QString returnType;
        QStringList parameters;
        QString suffix;
    };
    using PParseFileCommand = std::unique_ptr<ParseFileCommand>;

    explicit CppParser();
    CppParser(const CppParser&)=delete;
    CppParser& operator=(const CppParser&)=delete;
    ~CppParser();

    void addHardDefineByLine(const QString& line);
    void addProjectFile(const QString &fileName);
    void addIncludePath(const QString& value);
    void removeProjectFile(const QString& value);
    QList<PStatement> getListOfFunctions(const QString& fileName, const QString& phrase, int line, int ch) const;
    QList<RankedFunctionCandidate> matchFunctionOverloads(
            const QList<PStatement> &candidates, const QVector<TypeInfo> &arguments,
            int minimumArgumentCount, const PTemplateBindingFrame &outerBindings = {}) const;
    PStatement findScopeStatement(const QString& filename, int line, int ch) const;
    PParsedFileInfo findFileInfo(const QString &filename) const;
    PStatement findFunctionAt(const QString& fileName, int line) const;
    PStatementList findNamespace(const QString& name, bool includeInline = false) const;
    PStatement findStatement(const QString& fullname) const;
    QList<PStatement> membersOfStatement(const PStatement &scopeStatement) const;
    QList<PStatement> resolveMembersOfClass(const PStatement &classStatement,
                                            const PStatement &accessScope) const;
    PStatement findStatementOf(const QString& fileName, const QString& phrase, int line, int ch) const;
    PStatement findStatementOf(const QString& fileName, const QString& phrase,
                               const PStatement& currentScope, PStatement& parentScopeType) const;
    PStatement findStatementOf(const QString& fileName, const QStringList& expression,
                               const PStatement& currentScope) const;
    PStatement findStatementOf(const QString& fileName, const QStringList& expression, int line, int ch) const;
    PStatement findAliasedStatement(const PStatement& statement) const;
    QStringList getFunctionParameterNames(const PStatement& statement) const;
    QList<PStatement> listTypeStatements(const QString& fileName, int line) const;
    QList<PStatement> listLiteralOperators(const QString& fileName, int line) const;
    EvalResult evalExpression(const QString& fileName, QStringList& expression,
                              const PStatement& currentScope,
                              ExpressionEvalTrace *trace = nullptr,
                              ExpressionEvaluationMode mode = ExpressionEvaluationMode::Complete) const;
    EvalResult evalExpression(const QString &fileName, const CppTokenizer::TokenList &expression,
                              const PStatement &currentScope,
                              ExpressionEvalTrace *trace = nullptr,
                              ExpressionEvaluationMode mode = ExpressionEvaluationMode::Complete) const;
    bool evalArgumentList(const QString &fileName, const QString &argumentListText,
                          const PStatement &currentScope, QVector<TypeInfo> &arguments) const;
    PStatement findTypeDefinitionOf(const QString& fileName, const QString& typeName,
                                    const PStatement& currentClass) const;
    PStatement findTypeDef(const PStatement& statement, const QString& fileName) const;
    bool freeze();
    bool freeze(const QString& serialId);
    QStringList getFileDirectIncludes(const QString& filename) const;
    QSet<QString> getIncludedFiles(const QString& filename) const;
    QSet<QString> getFileUsings(const QString& filename) const;
    QString getHeaderFileName(const QString& relativeTo, const QString& headerName,
                              bool fromNext = false) const;
    void invalidateFileAndDependents(const QString& fileName);
    void invalidateFile(const QString &fileName);
#ifdef REDPANDA_PARSER_TEST
    PReplayRecord findReplayRecord(const QString &filename) const;
    void invalidateSingleFileForTest(const QString &fileName) { invalidateSingleFile(fileName); }
    CppPreprocessor::EventCounts preprocessorEventCountsForTest(const QString &fileName) const {
        return mPreprocessor->eventCounts(fileName);
    }
    const QVector<PreprocessedToken> &sessionTokensForTest() const { static const QVector<PreprocessedToken> sEmpty; return mPreprocessSessionForTest ? mPreprocessSessionForTest->tokens : sEmpty; }
    const QSet<QString> &projectFiles() const { return mProjectFiles; }
    bool hasPendingParseFileCommandForTest() const { QMutexLocker locker(&mMutex); return mLastParseFileCommand != nullptr; }
    void setAfterParsingReadHookForTest(std::function<void()> hook) { mAfterParsingReadHookForTest = std::move(hook); }
    void setBlockingWaitHookForTest(std::function<void()> hook) { mBlockingWaitHookForTest = std::move(hook); }
    bool parseFileDirectForTest(const QString &fileName, const QString &contextFilename) { return parseFile(fileName, contextFilename, false); }
    int blockingWaiterCountForTest() const { QMutexLocker locker(&mMutex); return mBlockingWaiters; }
    static void resetApplicationExitFlagForTest();
#endif
    bool isFileParsedInContext(const QString &fileName, const QString &contextFileName) const;
    bool isLineInActiveBranch(const QString& fileName, int line) const;
    bool isIncludeLine(const QString &line) const;
    bool isIncludeNextLine(const QString &line) const;
    bool isProjectHeaderFile(const QString& fileName) const;
    bool isSystemHeaderFile(const QString& fileName) const;
    void parseHardDefines();
    CppParsingOptions parsingOptions() const;
    bool parsing() const;
    static void prepareForApplicationExit();
    void stopParsing();
    void resetForReuse();
    void unFreeze();
    bool hasReplayRecord(const QString& fileName) const;
    QString prettyPrintStatement(const PStatement& statement, const QString& filename, int line = -1) const;
    FunctionCallDisplay functionCallDisplay(const EvalResult &result) const;
    QVector<FunctionCallDisplay> functionCallDisplays(const QVector<EvalResult> &results) const;
    QString prettyPrintCall(const EvalResult &result) const;
    bool enabled() const;
    void setEnabled(bool newEnabled);
    void setOnGetFileStream(const GetFileStreamFunc &stream, const GetFileVersionFunc &version);
    const QSet<QString>& includePaths();
    const StatementModel &statementList() const;
    ParserLanguage language() const;
    void setLanguage(ParserLanguage newLanguage);

    static bool isIdentifier(const QString& token) {
        return !token.isEmpty()
                && ((token.startsWith("::") && token.length() > 2)
                    || cppIdStartCodePointLen(token, 0) > 0);
    }
    static constexpr bool isSpaceChar(const QChar& ch) { return ch == ' ' || ch == '\t'; }

    bool sharedByFiles() const;
    void setSharedByFiles(bool newSharedByFiles);

    bool parseFileBlocking(const QString &fileName,
                         const QString &contextFilename, bool updateView = true);
    static void parseFileBlocking(PCppParser parser, const QString &fileName,
                                  const QString &contextFilename, bool updateView = true);
    static void parseFileNonBlocking(PCppParser parser, const QString &fileName,
                                     const QString &contextFilename, bool updateView = true);

signals:
    void progress(const QString& fileName, int total, int current);
    void onBusy();
    void parseStarted();
    void parseFinished(int total, int updateView);

private:
    bool parseFile(const QString& fileName, const QString& contextFilename, bool updateView);
    bool doParseFile(const QString &fileName, const QString &contextFilename, bool updateView);
    PParseFileCommand retrievePendingParseFileCommand();
    void internalParse(const QString& fileName);
    void collectPreprocessorStatements(
            const QVector<PreprocessedToken> &tokens,
            const QHash<QString, QStringList> &boundaryAncestors);
    void internalParseHardDefines();
    bool shouldStopParsing() const;
    void clearAnalysisResults();
    CppParsingOptions doParsingOptions() const;
    void invalidateSingleFile(const QString& fileName);
    void removeStatementsInFile(
            const QString &fileName,
            const QHash<QString, PParsedFileInfo> &baselineFileInfos = {},
            const QSet<QString> *preservedFiles = nullptr);
    void cleanStatementsForBatch(const QString &fileName,
                                       const QHash<QString, PParsedFileInfo> &baselineFileInfos,
                                       const QSet<QString> &processedFiles,
                                       const QSet<QString> &replayedFiles);
    void invalidateOutsideBoundaryFiles(const QString &fileName);
    QSet<QString> outsideBoundaryFiles(const QString &fileName) const;
    void internalInvalidateFiles(const QSet<QString>& files);

    PStatement doFindStatementOf(const QString& fileName, const QString& phrase, int line, int ch) const;
    PStatement doFindStatementOf(const QString& fileName, const QString& phrase,
                                 const PStatement& currentScope, PStatement& parentScopeType) const;
    PStatement doFindStatementOf(const QString& fileName, const QStringList& expression,
                                 const PStatement& currentScope) const;
    PStatement doFindStatementOf(const QString& fileName, const QStringList& expression, int line, int ch) const;
    EvalResult doEvalExpression(const QString& fileName, QStringList& expression,
                                const PStatement& currentScope,
                                ExpressionEvalTrace *trace = nullptr,
                                ExpressionEvaluationMode mode = ExpressionEvaluationMode::Complete) const;
    EvalResult doEvalExpression(const QString &fileName, const CppTokenizer &tokenizer,
                                const PStatement &currentScope,
                                ExpressionEvalTrace *trace,
                                ExpressionEvaluationMode mode) const;
    PStatementList doFindNamespace(const QString& name, bool includeInline = false) const;
    QList<PStatement> doMembersOfStatement(const PStatement &scopeStatement) const;
    PStatement findStatementStartingFrom(const QString& fileName, const QString& phrase,
                                         const PStatement& startScope) const;
    PStatement findMemberOfStatement(const QString& phrase, const PStatement& scopeStatement) const;
    QList<PStatement> findMembersOfStatement(const QString& phrase,
                                             const PStatement& scopeStatement) const;
    PStatement findStatementInScope(const QString& name, const PStatement& scope) const;
    PStatement findStatementInNamespace(const QString& name, const QString& namespaceName) const;
    PStatement visibleStatement(const QString& fileName, const PStatement& statement) const;
    QList<PStatement> doListStatements(const QString& fileName, int line,
                                       const QSet<StatementKind>& kinds) const;
    TypeInfo parseTypeInfo(const QString& text) const;
    PStatement findMacro(const QString& phrase, const QString& fileName) const;
    QString getScopePrefix(const PStatement& statement) const;
    FunctionCallDisplay doFunctionCallDisplay(
            const EvalResult &result, const CppTypeResolver &resolver,
            CppTypeResolver::EvaluationContext &evaluation) const;
    void updateSerialId();

private:
    struct Session {
        int filesScannedCount = 0;
        int filesToScanCount = 0;
    };

    int mParserId;
    int mSerialCount;
    QString mSerialId;
    int mUniqId;
    bool mEnabled;
    bool mSharedByFiles;
    bool mIsSystemHeader;
    static std::atomic_bool sApplicationExiting;
    mutable std::unique_ptr<StatementModel> mStatementList;
    std::unique_ptr<CppPreprocessor> mPreprocessor;
    QSet<QString> mProjectFiles;
    QString mActiveFileName;
    QString mActiveContextFilename;
    int mBlockingWaiters = 0;
    int mLockCount;
    bool mParsing;
    std::atomic_bool mStopParsing;
    PParseFileCommand mLastParseFileCommand;
    mutable QRecursiveMutex mMutex;
    bool mDeferStatementInvalidation = false;
    QSet<QString> mDeferredInvalidationFiles;
    QHash<QString, PParsedFileInfo> mDeferredFileInfoSnapshots;
#ifdef REDPANDA_PARSER_TEST
    std::shared_ptr<CppPreprocessor::Session> mPreprocessSessionForTest;
    mutable std::function<void()> mAfterParsingReadHookForTest;
    std::function<void()> mBlockingWaitHookForTest;
#endif

    friend class CppFileParserThread;
};

class CppFileParserThread : public QThread {
    Q_OBJECT
public:
    explicit CppFileParserThread(PCppParser parser, const QString &fileName,
                                 const QString &contextFilename, bool updateView,
                                 QObject *parent = nullptr);
    ~CppFileParserThread();
private:
    PCppParser mParser;
    QString mFileName;
    QString mContextFilename;
    bool mUpdateView;
    int mId;
protected:
    void run() override;
};
using PCppParserThread = std::shared_ptr<CppFileParserThread>;

#endif // CPPPARSER_H
