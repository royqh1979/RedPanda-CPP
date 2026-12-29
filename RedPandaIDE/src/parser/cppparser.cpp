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
#include "cppparser.h"

#include "cppdeclarationparser.h"
#include "cppstatementbuilder.h"
#include "cppsyntaxparser.h"
#include <qt_utils/utils.h>
#include <QApplication>
#include <QDebug>
#include <QDate>
#include <QElapsedTimer>
#include <QQueue>
#include <QTime>

static QAtomicInt cppParserCount(0);

std::atomic_bool CppParser::sApplicationExiting{false};

CppParser::CppParser()
    : mParserId(cppParserCount.fetchAndAddRelaxed(1)),
      mSerialCount(0), mUniqId(0), mEnabled(true), mSharedByFiles(false),
      mIsSystemHeader(false),
      mStatementList(std::make_unique<StatementModel>()),
      mPreprocessor(std::make_unique<CppPreprocessor>()),
      mLockCount(0), mParsing(false), mStopParsing(false)
{
    updateSerialId();
    mPreprocessor->setFileInvalidationHandler(
                [this](const QString &fileName) { invalidateSingleFile(fileName); });
    mPreprocessor->setStopRequestedHandler([this] { return shouldStopParsing(); });
}

CppParser::~CppParser()
{
    if (sApplicationExiting.load()) {
        mStatementList.release();
        mPreprocessor.release();
        return;
    }
    resetForReuse();
}

void CppParser::prepareForApplicationExit()
{
    sApplicationExiting.store(true);
}

void CppParser::stopParsing()
{
    mStopParsing.store(true);
}

bool CppParser::shouldStopParsing() const
{
    return mStopParsing.load() || sApplicationExiting.load();
}

#ifdef REDPANDA_PARSER_TEST
void CppParser::resetApplicationExitFlagForTest()
{
    sApplicationExiting.store(false);
}
#endif

void CppParser::addHardDefineByLine(const QString &line)
{
    QMutexLocker locker(&mMutex);
    mPreprocessor->addHardDefineByLine(line.trimmed());
}

void CppParser::addProjectFile(const QString &fileName)
{
    QMutexLocker locker(&mMutex);
    mProjectFiles.insert(fileName);
    mPreprocessor->addProjectFile(fileName);
}

void CppParser::addIncludePath(const QString &value)
{
    QMutexLocker locker(&mMutex);
    mPreprocessor->addIncludePath(value);
}

void CppParser::removeProjectFile(const QString &value)
{
    QMutexLocker locker(&mMutex);
    mProjectFiles.remove(value);
    mPreprocessor->removeProjectFile(value);
    invalidateSingleFile(value);
}

void CppParser::internalParse(const QString &fileName)
{
    if (fileName.isEmpty() || shouldStopParsing())
        return;
#ifdef REDPANDA_PARSER_TEST
    mPreprocessSessionForTest.reset();
#endif
    QElapsedTimer timer;
    timer.start();
    mPreprocessor->setScanOptions(true, true);
    std::shared_ptr<CppPreprocessor::Session> sessionHolder = std::make_shared<CppPreprocessor::Session>();
    CppPreprocessor::Session &session = *sessionHolder;
    if (!mPreprocessor->preprocess(session, fileName) || shouldStopParsing())
        return;
    qint64 preprocessMs = timer.restart();

    cleanStatementsForBatch(fileName, session.baselineFileInfos,
                            session.processedFiles, session.replayedFiles);

#ifdef REDPANDA_PARSER_TEST
    mPreprocessSessionForTest = sessionHolder;
#endif
    TokenCursor cursor(session.tokens);
    CppStatementBuilder builder(*mStatementList, session.tokens, doParsingOptions());
    const QHash<QString, QStringList> &ancestors = session.boundaryAncestors;
    collectPreprocessorStatements(session.tokens, ancestors);
    const qint64 tokenizeMs = 0;
    qint64 parseDeclarationsNs = 0;
    qint64 buildStatementsNs = 0;
    QElapsedTimer stepTimer;
    QHash<QString, qint64> declarationFileTimes;
    QElapsedTimer declarationFileTimer;
    declarationFileTimer.start();
    QHash<QString, int> occurrences;
    QString currentFile;
    QString currentAncestor;
    QStringViewHashMap<QString> namePool;
    while (!cursor.atEnd()) {
        if (shouldStopParsing())
            return;
        const PreprocessedToken &token = cursor.current();
        if (token.kind == CppTokenizer::TokenKind::FileBoundary) {
            declarationFileTimes[currentFile] += declarationFileTimer.restart();
            currentFile = token.fileName;
            int occurrence = occurrences.value(currentFile, 0);
            occurrences[currentFile] = occurrence + 1;
            currentAncestor = ancestors.value(currentFile).value(occurrence);
            cursor.advance();
            continue;
        }
        if (token.kind == CppTokenizer::TokenKind::Preprocessor) {
            cursor.advance();
            continue;
        }
        DeclarationInfo declaration;
        CppSyntaxParser parser(cursor, doParsingOptions(), [this] {
            return QString("__RED_PANDA_IDE__%1").arg(++mUniqId);
        }, &namePool);
        stepTimer.start();
        if (parser.parseDeclaration(declaration)) {
            parseDeclarationsNs += stepTimer.nsecsElapsed();
            if (shouldStopParsing())
                return;
            StatementBuildContext context;
            context.fileName = declaration.fileName.isEmpty() ? currentFile : declaration.fileName;
            context.boundaryAncestor = currentAncestor;
            context.fileInfo = mPreprocessor->findFileInfo(context.fileName).get();
            context.inProject = mProjectFiles.contains(context.fileName);
            context.inSystemHeader = !currentAncestor.isEmpty()
                    || ::isSystemHeaderFile(context.fileName, mPreprocessor->includePaths());
            stepTimer.start();
            builder.build(declaration, context);
            buildStatementsNs += stepTimer.nsecsElapsed();
            continue;
        }
        cursor.advance();
    }
    declarationFileTimes[currentFile] += declarationFileTimer.restart();
    QList<QPair<QString, qint64>> sortedTimes;
    for (auto it = declarationFileTimes.constBegin(); it != declarationFileTimes.constEnd(); ++it)
        sortedTimes.append(qMakePair(it.key(), it.value()));
    std::sort(sortedTimes.begin(), sortedTimes.end(), [](const auto &left, const auto &right) {
        return left.second > right.second;
    });
    for (int i = 0; i < qMin(10, sortedTimes.count()); ++i)
        qWarning() << "PARSE_FILE_TIMING" << sortedTimes[i].first << sortedTimes[i].second;
    qWarning() << "PARSE_TIMING" << fileName
               << "preprocess" << preprocessMs
               << "tokenize" << tokenizeMs
               << "parseDeclarations" << parseDeclarationsNs / 1000000.0
               << "buildStatements" << buildStatementsNs / 1000000.0
               << "declarations" << timer.restart();
}

void CppParser::collectPreprocessorStatements(
        const QVector<PreprocessedToken> &tokens,
        const QHash<QString, QStringList> &boundaryAncestors)
{
    QHash<QString, int> occurrences;
    QString currentFile;
    QString currentAncestor;
    for (const PreprocessedToken &token : tokens) {
        if (shouldStopParsing())
            return;
        if (token.kind == CppTokenizer::TokenKind::FileBoundary) {
            currentFile = token.fileName;
            int occurrence = occurrences.value(currentFile, 0);
            occurrences[currentFile] = occurrence + 1;
            currentAncestor = boundaryAncestors.value(currentFile).value(occurrence);
            continue;
        }
        if (token.kind != CppTokenizer::TokenKind::Preprocessor
                || !token.text.startsWith(QLatin1String("#define "))) {
            continue;
        }
        QString name, args, value;
        mPreprocessor->splitDefineLine(token.text.mid(7).trimmed().toString(), name, args, value);
        if (name.isEmpty())
            continue;
        auto statement = StatementFactory::createPreprocessor(PStatement(), name, name);
        statement->args = args;
        statement->value = value;
        statement->definition = StatementOccurrence{
            currentFile,
            SourceRange{token.position,
                        SourcePosition{token.position.line,
                                       token.position.column + (int)token.text.length() - 1}},
            currentAncestor, {}};
        setStatementHasDefinition(statement, true);
        statement->properties.setFlag(StatementProperty::InProject,
                                      mProjectFiles.contains(currentFile));
        statement->properties.setFlag(StatementProperty::InSystemHeader,
            !currentAncestor.isEmpty()
                    || ::isSystemHeaderFile(currentFile, mPreprocessor->includePaths()));
        mStatementList->add(statement);
        PParsedFileInfo fileInfo = mPreprocessor->findFileInfo(currentFile);
        if (fileInfo)
            fileInfo->addStatement(statement);
    }
}

void CppParser::clearAnalysisResults()
{
    mStatementList->clear();
    mPreprocessor->clearAnalysisResults();
    mActiveFileName.clear();
    mActiveContextFilename.clear();
    internalParseHardDefines();
#ifdef REDPANDA_PARSER_TEST
    mPreprocessSessionForTest.reset();
#endif
}

void CppParser::removeStatementsInFile(
        const QString &fileName,
        const QHash<QString, PParsedFileInfo> &baselineFileInfos,
        const QSet<QString> *preservedFiles)
{
    if (fileName.isEmpty())
        return;
    QSet<QString> candidateFiles{fileName};
    PParsedFileInfo rootInfo = baselineFileInfos.value(fileName);
    if (!rootInfo)
        rootInfo = mPreprocessor->findFileInfo(fileName);
    if (rootInfo)
        candidateFiles += rootInfo->includes();
    QSet<const AbstractStatement *> processed;
    QVector<PStatement> affected;
    for (const QString &candidateFile : candidateFiles) {
        PParsedFileInfo candidateInfo = baselineFileInfos.value(candidateFile);
        if (!candidateInfo)
            candidateInfo = mPreprocessor->findFileInfo(candidateFile);
        if (!candidateInfo)
            continue;
        const WeakStatementMap statements = candidateInfo->statements();
        for (const std::weak_ptr<AbstractStatement> &weak : statements) {
            PStatement statement = weak.lock();
            if (!statement || !mStatementList->isInFile(statement, fileName))
                continue;
            if (processed.contains(statement.get()))
                continue;
            processed.insert(statement.get());
            affected.append(statement);
            bool definitionMatches = statementHasDefinition(statement)
                    && (statement->definition.fileName == fileName
                        || statement->definition.boundaryAncestor == fileName)
                    && (!preservedFiles || !preservedFiles->contains(statement->definition.fileName));
            for (const StatementOccurrence &occurrence : statement->declarations) {
                if (preservedFiles && preservedFiles->contains(occurrence.fileName))
                    continue;
                QString owner = occurrence.boundaryAncestor.isEmpty()
                        ? occurrence.fileName : occurrence.boundaryAncestor;
                if (occurrence.fileName != fileName && owner != fileName)
                    continue;
                PParsedFileInfo fileInfo = mPreprocessor->findFileInfo(occurrence.fileName);
                if (fileInfo)
                    fileInfo->removeStatement(statement);
            }
            if (statement->kind == StatementKind::Class) {
                auto *cls = static_cast<ClassStatement *>(statement.get());
                for (int i = cls->deductionGuides.size() - 1; i >= 0; --i) {
                    const DeductionGuideInfo &g = cls->deductionGuides.at(i);
                    const QString owner = g.boundaryAncestor.isEmpty()
                            ? g.fileName : g.boundaryAncestor;
                    if ((g.fileName == fileName || owner == fileName)
                            && (!preservedFiles || !preservedFiles->contains(g.fileName))) {
                        cls->deductionGuides.remove(i);
                    }
                }
            }
            if (statement->kind == StatementKind::Namespace) {
                mStatementList->removeNamespaceDeclarations(statement, fileName, preservedFiles);
                continue;
            }

            if (definitionMatches) {
                PParsedFileInfo definitionInfo = mPreprocessor->findFileInfo(
                            statement->definition.fileName);
                if (definitionInfo)
                    definitionInfo->removeStatement(statement);
                statement->definition = StatementOccurrence{};
                setStatementHasDefinition(statement, false);
            }
            mStatementList->removeDeclarations(statement, fileName, preservedFiles);
        }
    }
    auto depth = [](PStatement statement) {
        int result = 0;
        for (PStatement parent = statement->parentScope.lock(); parent;
             parent = parent->parentScope.lock()) {
            ++result;
        }
        return result;
    };
    std::sort(affected.begin(), affected.end(), [&](const PStatement &left, const PStatement &right) {
        return depth(left) > depth(right);
    });
    for (const PStatement &statement : affected) {
        if (statement->kind == StatementKind::Namespace) {
            if (statement->declarations.isEmpty())
                mStatementList->deleteStatement(statement);
        } else if (statement->declarations.isEmpty() && !statementHasDefinition(statement)) {
            mStatementList->deleteStatement(statement);
        }
    }
}

void CppParser::cleanStatementsForBatch(
        const QString &fileName,
        const QHash<QString, PParsedFileInfo> &baselineFileInfos,
        const QSet<QString> &processedFiles,
        const QSet<QString> &replayedFiles)
{
    QHash<QString, PParsedFileInfo> merged = baselineFileInfos;
    for (auto it = mDeferredFileInfoSnapshots.constBegin();
         it != mDeferredFileInfoSnapshots.constEnd(); ++it) {
        if (it.value())
            merged.insert(it.key(), it.value());
    }
    QSet<QString> candidates = mDeferredInvalidationFiles;
    candidates += outsideBoundaryFiles(fileName);
    candidates += processedFiles;
    for (const QString &oldFile : merged.keys()) {
        if (processedFiles.contains(oldFile) || replayedFiles.contains(oldFile))
            continue;
        if (mProjectFiles.contains(oldFile)
                || !::isSystemHeaderFile(oldFile, mPreprocessor->includePaths()))
            candidates.insert(oldFile);
    }
    for (const QString &file : candidates) {
        if (replayedFiles.contains(file))
            continue;
        removeStatementsInFile(file, merged, &replayedFiles);
    }
    mDeferredInvalidationFiles.clear();
    mDeferredFileInfoSnapshots.clear();
}

void CppParser::invalidateSingleFile(const QString &fileName)
{
    if (mDeferStatementInvalidation) {
        mDeferredInvalidationFiles.insert(fileName);
        if (!mDeferredFileInfoSnapshots.contains(fileName)) {
            PParsedFileInfo info = mPreprocessor->findFileInfo(fileName);
            if (info)
                mDeferredFileInfoSnapshots.insert(fileName, info);
        }
        mPreprocessor->removeFileInfo(fileName);
        mPreprocessor->removeReplayRecord(fileName);
        return;
    }
    removeStatementsInFile(fileName);
    mPreprocessor->removeFileInfo(fileName);
    mPreprocessor->removeReplayRecord(fileName);
}

void CppParser::internalInvalidateFiles(const QSet<QString> &files)
{
    for (const QString &file : files)
        invalidateSingleFile(file);
}

QSet<QString> CppParser::outsideBoundaryFiles(const QString &fileName) const
{
    QSet<QString> result;
    if (fileName.isEmpty())
        return result;
    QSet<QString> files{fileName};
    PParsedFileInfo info = mPreprocessor->findFileInfo(fileName);
    if (info)
        files += info->includes();
    for (const QString &file : files) {
        if (mProjectFiles.contains(file) || !::isSystemHeaderFile(file, mPreprocessor->includePaths()))
            result.insert(file);
    }
    return result;
}

void CppParser::invalidateOutsideBoundaryFiles(const QString &fileName)
{
    internalInvalidateFiles(outsideBoundaryFiles(fileName));
}

void CppParser::invalidateFileAndDependents(const QString &fileName)
{
    if (!mEnabled)
        return;
    {
        QMutexLocker locker(&mMutex);
        if (mParsing || mLockCount > 0)
            return;
        updateSerialId();
        mParsing = true;
    }
    QSet<QString> affected = mPreprocessor->calculateAffectedFiles(fileName);
    PParsedFileInfo fileInfo = mPreprocessor->findFileInfo(fileName);
    if (fileInfo)
        affected += fileInfo->includes();
    internalInvalidateFiles(affected);
    {
        QMutexLocker locker(&mMutex);
        mParsing = false;
    }
}

void CppParser::invalidateFile(const QString &fileName)
{
    if (!mEnabled)
        return;
    {
        QMutexLocker locker(&mMutex);
        if (mParsing || mLockCount > 0)
            return;
        updateSerialId();
        mParsing = true;
    }
    invalidateOutsideBoundaryFiles(fileName);
    {
        QMutexLocker locker(&mMutex);
        mParsing = false;
    }
}

bool CppParser::doParseFile(const QString &fileName, const QString &contextFilename,
                            bool updateView)
{
    Session session;
    {
        if (updateView)
            emit onBusy();
        emit parseStarted();
    }
    auto action = finally([&, this] {
        if (mStopParsing.load() && !sApplicationExiting.load())
            clearAnalysisResults();
        QMutexLocker locker(&mMutex);
        mParsing = false;
        emit parseFinished(session.filesScannedCount, updateView ? 1 : 0);
    });
    auto analysisResultValid = [this](const QString &fileToCheck) {
        if (fileToCheck.isEmpty())
            return true;
        PParsedFileInfo info = mPreprocessor->findFileInfo(fileToCheck);
        if (!info)
            return false;
        for (const QString &includedFile : info->includes()) {
            if (!mPreprocessor->findFileInfo(includedFile))
                return false;
        }
        return !mPreprocessor->hasChangedFiles(info->fileName(), info->includes());
    };
    if (mActiveFileName == fileName && mActiveContextFilename == contextFilename
            && analysisResultValid(fileName) && analysisResultValid(contextFilename))
        return false;

    mDeferStatementInvalidation = true;
    mDeferredInvalidationFiles.clear();
    mDeferredFileInfoSnapshots.clear();
    auto resetDefer = finally([this] {
        mDeferStatementInvalidation = false;
        mDeferredInvalidationFiles.clear();
        mDeferredFileInfoSnapshots.clear();
    });
    invalidateOutsideBoundaryFiles(fileName);
    invalidateOutsideBoundaryFiles(contextFilename);
    session.filesToScanCount = 2;
    ++session.filesScannedCount;
    emit progress(fileName, session.filesToScanCount, session.filesScannedCount);
    internalParse(contextFilename);
    if (!shouldStopParsing() && fileName != contextFilename
            && !mPreprocessor->includesFile(contextFilename, fileName))
        internalParse(fileName);
    if (!shouldStopParsing()) {
        mActiveFileName = fileName;
        mActiveContextFilename = contextFilename;
    }
    return true;
}

QList<PStatement> CppParser::getListOfFunctions(const QString &fileName,
                                                const QString &phrase, int line, int ch) const
{
    QMutexLocker locker(&mMutex);
    QList<PStatement> result;
    if (mParsing || phrase.isEmpty())
        return result;
    PStatement function = doFindStatementOf(fileName, phrase, line, ch);
    if (!function)
        return result;

    QList<PStatement> scopes;
    PStatement parent = function->parentScope.lock();
    scopes.append(parent);

    QSet<const AbstractStatement *> seen;
    for (const PStatement &scope : scopes) {
        const auto candidates = mStatementList->childrenStatements(scope).values(function->command);
        for (const PStatement &candidate : candidates) {
            PStatement target = candidate;
            if (target && target->kind == StatementKind::InlineAlias)
                target = static_cast<InlineAliasStatement *>(target.get())->target.lock();
            if (!target || seen.contains(target.get()))
                continue;
            if (target->kind != StatementKind::Function
                    && target->kind != StatementKind::Constructor
                    && target->kind != StatementKind::Destructor
                    && target->kind != StatementKind::OverloadedOperator
                    && target->kind != StatementKind::LiteralOperator) {
                continue;
            }
            if (!visibleStatement(fileName, target))
                continue;
            seen.insert(target.get());
            result.append(target);
        }
    }
    return result;
}

QList<RankedFunctionCandidate> CppParser::matchFunctionOverloads(
        const QList<PStatement> &candidates, const QVector<TypeInfo> &arguments,
        int minimumArgumentCount, const PTemplateBindingFrame &outerBindings) const
{
    QMutexLocker locker(&mMutex);
    if (mParsing)
        return {};
    CppTypeResolver resolver(*mStatementList, nullptr, doParsingOptions());
    return resolver.rankFunctionCandidates(candidates, arguments, minimumArgumentCount,
                                           nullptr, outerBindings);
}

PStatement CppParser::findScopeStatement(const QString &filename, int line, int ch) const
{
    QMutexLocker locker(&mMutex);
    if (mParsing)
        return nullptr;
    PParsedFileInfo info = mPreprocessor->findFileInfo(filename);
    return info ? info->findScopeAt(SourcePosition{line, ch}) : PStatement();
}

PParsedFileInfo CppParser::findFileInfo(const QString &filename) const
{
    QMutexLocker locker(&mMutex);
    if (mParsing)
        return nullptr;
    return mPreprocessor->findFileInfo(filename);
}

#ifdef REDPANDA_PARSER_TEST
PReplayRecord CppParser::findReplayRecord(const QString &filename) const
{
    QMutexLocker locker(&mMutex);
    if (mParsing)
        return nullptr;
    return mPreprocessor->findReplayRecord(filename);
}
#endif

PStatement CppParser::findFunctionAt(const QString &fileName, int line) const
{
    QMutexLocker locker(&mMutex);
    if (mParsing)
        return nullptr;
    PParsedFileInfo info = mPreprocessor->findFileInfo(fileName);
    if (!info)
        return {};
    for (const std::weak_ptr<AbstractStatement> &weak : info->statements()) {
        PStatement statement = weak.lock();
        if (!statement || (statement->kind != StatementKind::Function
                           && statement->kind != StatementKind::Constructor
                           && statement->kind != StatementKind::Destructor))
            continue;
        StatementOccurrence declaration = statementDeclarationForNavigation(statement, fileName);
        StatementOccurrence definition = statementDefinitionForNavigation(statement);
        if ((declaration.range.isValid()
             && declaration.range.start.line <= line
             && line <= declaration.range.end.line)
                || (definition.range.isValid()
                    && definition.range.start.line <= line
                    && line <= definition.range.end.line))
            return statement;
    }
    return {};
}

PStatementList CppParser::findNamespace(const QString &name, bool includeInline) const
{
    QMutexLocker locker(&mMutex);
    if (mParsing)
        return std::make_shared<StatementList>();
    return doFindNamespace(name, includeInline);
}

PStatementList CppParser::doFindNamespace(const QString &name, bool includeInline) const
{
    Q_UNUSED(includeInline);
    auto result = std::make_shared<StatementList>();
    PStatement statement = CppTypeResolver(*mStatementList, nullptr,
                        doParsingOptions()).findStatement(name);
    if (statement && statement->kind == StatementKind::Namespace)
        result->append(statement);
    return result;
}

PStatement CppParser::findStatement(const QString &fullname) const
{
    QMutexLocker locker(&mMutex);
    if (mParsing)
        return nullptr;
    CppTypeResolver resolver(*mStatementList, nullptr,
                             doParsingOptions());
    return resolver.findStatement(fullname);
}

PStatement CppParser::findStatementOf(const QString &fileName, const QString &phrase, int line, int ch) const
{
    QMutexLocker locker(&mMutex);
    if (mParsing)
        return nullptr;
    return doFindStatementOf(fileName, phrase, line, ch);
}

PStatement CppParser::doFindStatementOf(const QString &fileName, const QString &phrase, int line, int ch) const
{
    PParsedFileInfo info = mPreprocessor->findFileInfo(fileName);
    PStatement scope = info ? info->findScopeAt(SourcePosition{line, ch}) : PStatement();
    QStringList parts;
    CppTokenizer tokenizer;
    tokenizer.tokenize({phrase});
    for (const CppTokenizer::Token &token : tokenizer.tokens())
        parts.append(token.text);
    return doFindStatementOf(fileName, parts, scope);
}

PStatement CppParser::findStatementOf(const QString &fileName, const QString &phrase,
                                      const PStatement &currentScope,
                                      PStatement &parentScopeType) const
{
    QMutexLocker locker(&mMutex);
    if (mParsing)
        return nullptr;
    return doFindStatementOf(fileName, phrase, currentScope, parentScopeType);
}

PStatement CppParser::doFindStatementOf(const QString &fileName, const QString &phrase,
                                        const PStatement &currentScope,
                                        PStatement &parentScopeType) const
{
    CppTokenizer tokenizer;
    tokenizer.tokenize({phrase});
    QStringList expression;
    for (const CppTokenizer::Token &token : tokenizer.tokens())
        expression.append(token.text);
    EvalResult result = doEvalExpression(fileName, expression, currentScope);
    parentScopeType = result.type.declaration.lock();
    PStatement statement = result.invocation.statement
            && (!result.statement || result.statement == result.baseStatement)
            ? result.invocation.statement : result.statement;
    return visibleStatement(fileName, statement ? statement : parentScopeType);
}

PStatement CppParser::findStatementOf(const QString &fileName, const QStringList &expression,
                                      const PStatement &currentScope) const
{
    QMutexLocker locker(&mMutex);
    if (mParsing)
        return nullptr;
    return doFindStatementOf(fileName, expression, currentScope);
}

PStatement CppParser::doFindStatementOf(const QString &fileName, const QStringList &expression,
                                        const PStatement &currentScope) const
{
    if (!expression.isEmpty()
            && (expression.first() == "class" || expression.first() == "struct"
                || expression.first() == "union" || expression.first() == "enum")) {
        ElaboratedTypeKind kind = ElaboratedTypeKind::None;
        if (expression.first() == "class")
            kind = ElaboratedTypeKind::Class;
        else if (expression.first() == "struct")
            kind = ElaboratedTypeKind::Struct;
        else if (expression.first() == "union")
            kind = ElaboratedTypeKind::Union;
        else
            kind = ElaboratedTypeKind::Enum;
        int prefixSize = 1;
        if (kind == ElaboratedTypeKind::Enum && expression.size() > 1
                && (expression[1] == "class" || expression[1] == "struct")) {
            prefixSize = 2;
        }
        QString qualifiedName;
        for (int i = prefixSize; i < expression.size(); ++i)
            qualifiedName += expression[i];
        CppTypeResolver resolver(*mStatementList, nullptr, doParsingOptions());
        PStatement declaration = resolver.findElaboratedStatement(
                    qualifiedName, kind, currentScope);
        return visibleStatement(fileName, declaration);
    }
    QStringList copy = expression;
    EvalResult result = doEvalExpression(fileName, copy, currentScope);
    PStatement statement = result.invocation.statement
            && (!result.statement || result.statement == result.baseStatement)
            ? result.invocation.statement : result.statement;
    return visibleStatement(fileName,
                            statement ? statement : result.type.declaration.lock());
}

PStatement CppParser::findStatementOf(const QString &fileName, const QStringList &expression,
                                      int line, int ch) const
{
    QMutexLocker locker(&mMutex);
    if (mParsing)
        return nullptr;
    return doFindStatementOf(fileName, expression, line, ch);
}

PStatement CppParser::doFindStatementOf(const QString &fileName, const QStringList &expression,
                                        int line, int ch) const
{
    PParsedFileInfo info = mPreprocessor->findFileInfo(fileName);
    PStatement scope = info ? info->findScopeAt(SourcePosition{line, ch}) : PStatement();
    return doFindStatementOf(fileName, expression, scope);
}

PStatement CppParser::findAliasedStatement(const PStatement &statement) const
{
    QMutexLocker locker(&mMutex);
    if (mParsing)
        return nullptr;
    if (!statement)
        return {};
    if (statement->kind == StatementKind::InlineAlias)
        return static_cast<InlineAliasStatement *>(statement.get())->target.lock();
    if (!isAliasOrTypedefKind(statement->kind))
        return statement;
    CppTypeResolver resolver(*mStatementList, nullptr,
                             doParsingOptions());
    const auto *aliasStmt = static_cast<const Statement *>(statement.get());
    if (!aliasStmt->value.isEmpty()) {
        PStatement target = resolver.findStatement(aliasStmt->value, statement->parentScope.lock());
        if (target)
            return target;
    }
    return resolver.resolve(aliasStmt->typeInfo, {}, statement->parentScope.lock()).declaration.lock();
}

QStringList CppParser::getFunctionParameterNames(const PStatement &statement) const
{
    QStringList result;
    if (!statement)
        return result;
    if (!isFunctionStatement(statement))
        return result;
    for (const ParameterInfo &parameter : static_cast<const FunctionStatement *>(statement.get())->parameters) {
        if (!parameter.name.isEmpty())
            result.append(parameter.name);
    }
    return result;
}

QList<PStatement> CppParser::listTypeStatements(const QString &fileName, int line) const
{
    QMutexLocker locker(&mMutex);
    if (mParsing)
        return {};
    return doListStatements(fileName, line, {
        StatementKind::Class, StatementKind::EnumType, StatementKind::EnumClassType,
        StatementKind::Typedef, StatementKind::Alias
    });
}

QList<PStatement> CppParser::listLiteralOperators(const QString &fileName, int line) const
{
    QMutexLocker locker(&mMutex);
    if (mParsing)
        return {};
    return doListStatements(fileName, line, {StatementKind::LiteralOperator});
}

QList<PStatement> CppParser::doListStatements(const QString &fileName, int line,
                                              const QSet<StatementKind> &kinds) const
{
    QList<PStatement> result;
    PParsedFileInfo info = mPreprocessor->findFileInfo(fileName);
    if (!info)
        return result;
    for (const std::weak_ptr<AbstractStatement> &weak : info->statements()) {
        PStatement statement = weak.lock();
        if (!statement || !kinds.contains(statement->kind))
            continue;
        StatementOccurrence declaration = statementDeclarationForNavigation(statement, fileName);
        if (line < 0 || (declaration.range.start.line <= line
                         && line <= declaration.range.end.line))
            result.append(statement);
    }
    return result;
}

EvalResult CppParser::evalExpression(const QString &fileName, QStringList &expression,
                                     const PStatement &currentScope,
                                     ExpressionEvalTrace *trace,
                                     ExpressionEvaluationMode mode) const
{
    QMutexLocker locker(&mMutex);
    if (trace)
        trace->clear();
    if (mParsing)
        return {};
    EvalResult result = doEvalExpression(fileName, expression, currentScope, trace, mode);
    if (trace) {
        for (ExpressionEvalTraceEntry &entry : *trace)
            entry.statement = visibleStatement(fileName, entry.statement);
    }
    return result;
}

EvalResult CppParser::evalExpression(const QString &fileName,
                                     const CppTokenizer::TokenList &expression,
                                     const PStatement &currentScope,
                                     ExpressionEvalTrace *trace,
                                     ExpressionEvaluationMode mode) const
{
    QMutexLocker locker(&mMutex);
    if (trace)
        trace->clear();
    if (mParsing)
        return {};
    CppTokenizer tokenizer;
    tokenizer.setTokens(expression);
    EvalResult result = doEvalExpression(fileName, tokenizer, currentScope, trace, mode);
    if (trace) {
        for (ExpressionEvalTraceEntry &entry : *trace)
            entry.statement = visibleStatement(fileName, entry.statement);
    }
    return result;
}

bool CppParser::evalArgumentList(
        const QString &fileName, const QString &argumentListText,
        const PStatement &currentScope, QVector<TypeInfo> &arguments) const
{
    QMutexLocker locker(&mMutex);
    arguments.clear();
    if (mParsing)
        return false;
    CppTokenizer tokenizer;
    tokenizer.tokenize(argumentListText.split('\n'));
    CppTypeResolver::EvaluationContext evaluation;
    PParsedFileInfo info = mPreprocessor->findFileInfo(fileName);
    CppTypeResolver resolver(*mStatementList, &evaluation, doParsingOptions(), info.get());
    TypeOperationRegistry operations(resolver);
    CppExpressionEvaluator evaluator(*mStatementList, resolver, operations);
    return evaluator.evaluateArgumentList(tokenizer, currentScope, arguments, &evaluation);
}

EvalResult CppParser::doEvalExpression(const QString &fileName, QStringList &expression,
                                       const PStatement &currentScope,
                                       ExpressionEvalTrace *trace,
                                       ExpressionEvaluationMode mode) const
{
    CppTokenizer tokenizer;
    tokenizer.tokenize({expression.join(' ')});
    return doEvalExpression(fileName, tokenizer, currentScope, trace, mode);
}

EvalResult CppParser::doEvalExpression(const QString &fileName, const CppTokenizer &tokenizer,
                                       const PStatement &currentScope,
                                       ExpressionEvalTrace *trace,
                                       ExpressionEvaluationMode mode) const
{
    const bool profile = qEnvironmentVariableIsSet("REDPANDA_PARSER_PROFILE");
    QElapsedTimer timer;
    QString expressionText;
    if (profile) {
        timer.start();
        for (const CppTokenizer::Token &token : tokenizer.tokens())
            expressionText += token.text + ' ';
    }
    CppTypeResolver::EvaluationContext evaluation;
    evaluation.allowModelChanges = mParsing;
    evaluation.expressionMode = mode;
    PParsedFileInfo info = mPreprocessor->findFileInfo(fileName);
    CppTypeResolver resolver(*mStatementList, &evaluation, doParsingOptions(), info.get());
    TypeOperationRegistry operations(resolver);
    CppExpressionEvaluator evaluator(*mStatementList, resolver, operations);
    EvalResult result = evaluator.evaluate(tokenizer, currentScope, &evaluation, trace);
    if (profile)
        qWarning() << "EVAL_PROFILE" << timer.nsecsElapsed() / 1000000.0 << expressionText;
    return result;
}

PStatement CppParser::findTypeDefinitionOf(const QString &fileName, const QString &typeName,
                                           const PStatement &currentClass) const
{
    QMutexLocker locker(&mMutex);
    if (mParsing)
        return nullptr;
    PParsedFileInfo info = mPreprocessor->findFileInfo(fileName);
    CppTypeResolver resolver(*mStatementList, nullptr, doParsingOptions(), info.get());
    return resolver.resolve(parseTypeInfo(typeName), {}, currentClass).declaration.lock();
}

PStatement CppParser::findTypeDef(const PStatement &statement, const QString &fileName) const
{
    QMutexLocker locker(&mMutex);
    if (mParsing)
        return nullptr;
    if (!statement)
        return {};
    PParsedFileInfo info = mPreprocessor->findFileInfo(fileName);
    CppTypeResolver resolver(*mStatementList, nullptr, doParsingOptions(), info.get());
    if (statement->kind == StatementKind::Namespace
            || statement->kind == StatementKind::InlineAlias)
        return {};
    return resolver.resolve(static_cast<const Statement *>(statement.get())->typeInfo, {}, statement->parentScope.lock()).declaration.lock();
}

bool CppParser::freeze()
{
    QMutexLocker locker(&mMutex);
    if (mParsing)
        return false;
    ++mLockCount;
    return true;
}

bool CppParser::freeze(const QString &serialId)
{
    QMutexLocker locker(&mMutex);
    if (mParsing || mSerialId != serialId)
        return false;
    ++mLockCount;
    return true;
}

QStringList CppParser::getFileDirectIncludes(const QString &filename) const
{
    QMutexLocker locker(&mMutex);
    PParsedFileInfo info = mPreprocessor->findFileInfo(filename);
    return info ? info->directIncludes() : QStringList();
}

QSet<QString> CppParser::getIncludedFiles(const QString &filename) const
{
    QMutexLocker locker(&mMutex);
    PParsedFileInfo info = mPreprocessor->findFileInfo(filename);
    return info ? info->includes() : QSet<QString>();
}

QSet<QString> CppParser::getFileUsings(const QString &filename) const
{
    QMutexLocker locker(&mMutex);
    PParsedFileInfo info = mPreprocessor->findFileInfo(filename);
    return info ? info->usings() : QSet<QString>();
}

QString CppParser::getHeaderFileName(const QString &relativeTo, const QString &headerName,
                                     bool fromNext) const
{
    QMutexLocker locker(&mMutex);
    QStringList includes = mPreprocessor->includePathList();
    if (fromNext) {
        QString currentDir = extractFileDir(relativeTo);
        int index = includes.indexOf(currentDir);
        if (index >= 0)
            includes = includes.mid(index + 1);
    }
    return ::getHeaderFilename(relativeTo, headerName, includes);
}

bool CppParser::isLineInActiveBranch(const QString &fileName, int line) const
{
    QMutexLocker locker(&mMutex);
    if (mParsing)
        return true;
    PParsedFileInfo info = mPreprocessor->findFileInfo(fileName);
    return !info || info->isLineInActiveBranch(line);
}

bool CppParser::isIncludeLine(const QString &line) const
{
    QString trimmed = line.trimmed();
    return trimmed.startsWith('#') && trimmed.mid(1).trimmed().startsWith("include");
}

bool CppParser::isIncludeNextLine(const QString &line) const
{
    QString trimmed = line.trimmed();
    return trimmed.startsWith('#') && trimmed.mid(1).trimmed().startsWith("include_next");
}

bool CppParser::isProjectHeaderFile(const QString &fileName) const
{
    return isHFile(fileName) && mProjectFiles.contains(fileName);
}

bool CppParser::isSystemHeaderFile(const QString &fileName) const
{
    QMutexLocker locker(&mMutex);
    return ::isSystemHeaderFile(fileName, mPreprocessor->includePaths());
}

void CppParser::parseHardDefines()
{
    QMutexLocker locker(&mMutex);
    if (mParsing)
        return;
    internalParseHardDefines();
}

void CppParser::internalParseHardDefines()
{
    for (const PDefine &define : mPreprocessor->hardDefines()) {
        auto statement = StatementFactory::createPreprocessor(PStatement(), define->name, define->name);
        statement->args = define->args;
        statement->value = define->value;
        setStatementHasDefinition(statement, true);
        mStatementList->add(statement);
    }
}

CppParsingOptions CppParser::parsingOptions() const
{
    QMutexLocker locker(&mMutex);
    return doParsingOptions();
}

CppParsingOptions CppParser::doParsingOptions() const
{
    return mPreprocessor->parsingOptions();
}

bool CppParser::parsing() const
{
    bool result = false;
    {
        QMutexLocker locker(&mMutex);
        result = mParsing;
    }
#ifdef REDPANDA_PARSER_TEST
    if (mAfterParsingReadHookForTest)
        mAfterParsingReadHookForTest();
#endif
    return result;
}

void CppParser::resetForReuse()
{
    stopParsing();
    while (true) {
        {
            QMutexLocker locker(&mMutex);
            if (!mParsing && mLockCount == 0) {
                mParsing = true;
                break;
            }
            stopParsing();
        }
        QThread::msleep(50);
        QCoreApplication *app = QApplication::instance();
        if (app)
            app->processEvents();
    }
    auto action = finally([this] {
        QMutexLocker locker(&mMutex);
        mLastParseFileCommand.reset();
        mBlockingToken = 0;
        mParsing = false;
        mStopParsing = false;
    });
    emit onBusy();
    mUniqId = 0;
    mIsSystemHeader = false;
    mStatementList->clear();
    mProjectFiles.clear();
    mActiveFileName.clear();
    mActiveContextFilename.clear();
    mPreprocessor->resetForReuse();
}

void CppParser::unFreeze()
{
    QMutexLocker locker(&mMutex);
    if (mLockCount > 0)
        --mLockCount;
}

bool CppParser::hasReplayRecord(const QString &fileName) const
{
    QMutexLocker locker(&mMutex);
    return !mParsing && mPreprocessor->hasReplayRecord(fileName);
}

bool CppParser::isFileParsedInContext(const QString &fileName, const QString &contextFileName) const
{
    QMutexLocker locker(&mMutex);
    if (mParsing || contextFileName.isEmpty())
        return false;
    PParsedFileInfo contextInfo = mPreprocessor->findFileInfo(contextFileName);
    if (!contextInfo)
        return true;
    return fileName == contextFileName
            || contextInfo->includes().contains(fileName);
}


QString CppParser::getScopePrefix(const PStatement &statement) const
{
    switch (statement->accessibility) {
    case StatementAccessibility::Public:
        return "public";
    case StatementAccessibility::Private:
        return "private";
    case StatementAccessibility::Protected:
        return "protected";
    default:
        return "";
    }
}

QString CppParser::prettyPrintStatement(const PStatement &statement, const QString &filename,
                                        int line) const
{
    if (!statement)
        return {};
    QString result;
    switch (statement->kind) {
    case StatementKind::Preprocessor:
        if (statement->command == "__FILE__")
            result = '"' + filename + '"';
        else if (statement->command == "__LINE__")
            result = QString("\"%1\"").arg(line);
        else if (statement->command == "__DATE__")
            result = QString("\"%1\"").arg(QDate::currentDate().toString(Qt::ISODate));
        else if (statement->command == "__TIME__")
            result = QString("\"%1\"").arg(QTime::currentTime().toString(Qt::ISODate));
        else {
            result = "#define";
            if (!statement->command.isEmpty())
                result += ' ' + statement->command;
            const QString &macroArgs = static_cast<const Statement *>(statement.get())->args;
            const QString &macroValue = static_cast<const Statement *>(statement.get())->value;
            if (!macroArgs.isEmpty())
                result += ' ' + macroArgs;
            if (!macroValue.isEmpty())
                result += ' ' + macroValue;
        }
        break;
    case StatementKind::EnumClassType:
        result = "enum class " + statement->command;
        break;
    case StatementKind::EnumType:
        result = "enum " + statement->command;
        break;
    case StatementKind::Enum: {
        if (!statementType(statement).isEmpty())
            result = statementType(statement) + "::";
        result += statement->command;
        const QString &enumValue = static_cast<const Statement *>(statement.get())->value;
        if (!enumValue.isEmpty())
            result += "(" + enumValue + ")";
        break;
    }
    case StatementKind::Typedef: {
        result = "typedef " + statementType(statement) + " " + statement->command;
        const QString &typedefArgs = static_cast<const Statement *>(statement.get())->args;
        if (!typedefArgs.isEmpty())
            result += " " + typedefArgs;
        break;
    }
    case StatementKind::Alias:
        result = "using " + statement->fullName + " = " + statementType(statement);
        break;
    case StatementKind::InlineAlias:
        result = statement->command;
        break;
    case StatementKind::Function:
    case StatementKind::Variable:
    case StatementKind::LocalVariable:
    case StatementKind::Parameter:
    case StatementKind::Class: {
        const auto *normal = static_cast<const Statement *>(statement.get());
        if (statement->scope != StatementScope::Local)
            result = getScopePrefix(statement) + ' ';
        result += statementType(statement) + ' ';
        if (statement->kind == StatementKind::Variable && normal->args.startsWith("("))
            result += "(*" + statement->fullName + ")";
        else
            result += statement->fullName;
        if (statement->kind == StatementKind::Function)
            result += statementDisplayArgs(statement);
        else
            result += normal->args;
        if ((statement->kind == StatementKind::Variable
             || statement->kind == StatementKind::LocalVariable)
                && !normal->value.isEmpty())
            result += " = " + normal->value;
        break;
    }
    case StatementKind::OverloadedOperator:
        if (statement->scope != StatementScope::Local)
            result = getScopePrefix(statement) + ' ';
        result += statementType(statement) + " operator " + statement->fullName + statementDisplayArgs(statement);
        break;
    case StatementKind::LiteralOperator:
        if (statement->scope != StatementScope::Local)
            result = getScopePrefix(statement) + ' ';
        result += statementType(statement) + " operator \"\"" + statement->fullName + statementDisplayArgs(statement);
        break;
    case StatementKind::Namespace:
        result = statement->fullName;
        break;
    case StatementKind::Constructor:
        result = getScopePrefix(statement) + QObject::tr("constructor") + ' '
                + statementType(statement) + ' ' + statement->fullName + statementDisplayArgs(statement);
        break;
    case StatementKind::Destructor:
        result = getScopePrefix(statement) + QObject::tr("destructor") + ' '
                + statementType(statement) + ' ' + statement->fullName + statementDisplayArgs(statement);
        break;
    default:
        break;
    }
    return result;
}

namespace {
QString displayStatementName(const PStatement &statement, bool stripTemplateArguments)
{
    QStringList parts;
    for (PStatement current = statement; current; current = current->parentScope.lock()) {
        if (current->kind == StatementKind::Namespace
                && current->declSpecifierProperties.testFlag(DeclSpecifierProperty::Inline)) {
            continue;
        }
        QString part = current->command;
        if (stripTemplateArguments && !part.startsWith("operator")) {
            int templateStart = part.indexOf('<');
            if (templateStart >= 0)
                part.truncate(templateStart);
        }
        if (!part.isEmpty())
            parts.prepend(part);
    }
    return parts.join("::");
}

bool directTemplateParameterAlias(const PStatement &alias)
{
    if (!alias || alias->kind == StatementKind::Namespace
            || alias->kind == StatementKind::InlineAlias)
        return false;
    const auto *aliasStatement = static_cast<const Statement *>(alias.get());
    for (PStatement scope = alias->parentScope.lock(); scope; scope = scope->parentScope.lock()) {
        if (scope->kind == StatementKind::Namespace || scope->kind == StatementKind::InlineAlias)
            continue;
        const auto *normal = static_cast<const Statement *>(scope.get());
        for (const TemplateParameterInfo &parameter : normal->templateParameters) {
            if (aliasStatement->typeInfo.qualifiedName == parameter.name)
                return true;
        }
    }
    return false;
}

bool preserveAliasForDisplay(const PStatement &alias, const TypeInfo &resolved)
{
    if (alias->kind == StatementKind::Alias)
        return alias->accessibility != StatementAccessibility::Private;
    if (alias->kind != StatementKind::Typedef
            || alias->accessibility == StatementAccessibility::Private
            || directTemplateParameterAlias(alias)) {
        return false;
    }
    return !resolved.derivations.isEmpty()
            || (arithmeticCategory(resolved) == ArithmeticCategory::None
                && resolved.qualifiedName != "void"
                && resolved.qualifiedName != "std::nullptr_t");
}

TypeInfo displayResolvedType(TypeInfo type, const PStatement &classScope)
{
    PStatement alias = type.aliasDeclaration.lock();
    if (alias && preserveAliasForDisplay(alias, type)) {
        type.declaration = alias;
        type.qualifiedName = displayStatementName(alias, false);
        if (alias->kind != StatementKind::Namespace
                && alias->kind != StatementKind::InlineAlias
                && static_cast<const Statement *>(alias.get())->templateParameters.isEmpty())
            type.templateArguments.clear();
    } else {
        type.aliasDeclaration.reset();
        PStatement declaration = type.declaration.lock();
        if (declaration) {
            type.qualifiedName = displayStatementName(
                        declaration, !type.templateArguments.isEmpty());
        }
    }
    PStatement declaration = type.declaration.lock();
    if (declaration && classScope && classScope->kind == StatementKind::Class
            && (declaration == classScope || declaration->parentScope.lock() == classScope)) {
        type.qualifiedName = declaration->command;
        if (!type.templateArguments.isEmpty()) {
            int templateStart = type.qualifiedName.indexOf('<');
            if (templateStart >= 0)
                type.qualifiedName.truncate(templateStart);
        }
    }
    type.qualifiedNameText = type.qualifiedName;
    for (TemplateArgument &argument : type.templateArguments) {
        if (argument.kind == TemplateArgumentKind::Type && argument.type) {
            argument.type = std::make_shared<TypeInfo>(
                        displayResolvedType(*argument.type, classScope));
        }
    }
    for (TypeDerivation &derivation : type.derivations) {
        if (derivation.kind != TypeDerivationKind::Function)
            continue;
        for (ParameterInfo &parameter : derivation.parameters) {
            if (parameter.type) {
                parameter.type = std::make_shared<TypeInfo>(
                            displayResolvedType(*parameter.type, classScope));
            }
        }
    }
    return type;
}

PStatement aliasForDisplay(const TypeInfo &original, const PStatement &context,
                           const CppTypeResolver &resolver)
{
    PStatement alias = original.aliasDeclaration.lock();
    if (!alias)
        alias = original.declaration.lock();
    if (!alias || (!isAliasOrTypedefKind(alias->kind))) {
        alias = resolver.findStatement(original.qualifiedName, context);
    }
    if (alias && (alias->kind == StatementKind::Alias
                  || alias->kind == StatementKind::Typedef)) {
        return alias;
    }
    return {};
}

TypeInfo displayCallType(const TypeInfo &original, const TypeInfo &resolved,
                         const PStatement &context, const CppTypeResolver &resolver)
{
    TypeInfo display = resolved;
    PStatement alias = aliasForDisplay(original, context, resolver);
    if (alias && (preserveAliasForDisplay(alias, resolved)
                  || alias->accessibility == StatementAccessibility::Private)) {
        display.aliasDeclaration = alias;
    }
    return displayResolvedType(display, context);
}
}

CppParser::FunctionCallDisplay CppParser::functionCallDisplay(const EvalResult &result) const
{
    return functionCallDisplays({result}).value(0);
}

QVector<CppParser::FunctionCallDisplay> CppParser::functionCallDisplays(
        const QVector<EvalResult> &results) const
{
    QMutexLocker locker(&mMutex);
    QVector<FunctionCallDisplay> displays(results.size());
    if (mParsing)
        return displays;
    CppTypeResolver resolver(*mStatementList, nullptr, doParsingOptions());
    CppTypeResolver::EvaluationContext evaluation;
    for (int i = 0; i < results.size(); ++i)
        displays[i] = doFunctionCallDisplay(results[i], resolver, evaluation);
    return displays;
}

CppParser::FunctionCallDisplay CppParser::doFunctionCallDisplay(
        const EvalResult &result, const CppTypeResolver &resolver,
        CppTypeResolver::EvaluationContext &evaluation) const
{
    FunctionCallDisplay display;
    PStatement statement = result.invocation.statement;
    if (!statement)
        return display;
    if (!isFunctionStatement(statement)) {
        if (statement->kind == StatementKind::Namespace
                || statement->kind == StatementKind::InlineAlias)
            return display;
        TypeInfo fpType = resolver.resolveInContext(
                    static_cast<const Statement *>(statement.get())->typeInfo,
                    result.invocation.bindings, statement->parentScope.lock(), &evaluation).type;
        const int fnIndex = functionCallDerivationIndex(fpType);
        if (fnIndex < 0)
            return display;
        display.name = statement->command;
        display.fullName = displayStatementName(statement, true);
        display.suffix.clear();
        for (const ParameterInfo &parameter : fpType.derivations[fnIndex].parameters) {
            ParameterInfo parameterDisplay = parameter;
            if (parameter.type) {
                TypeInfo resolved = resolver.resolveInContext(
                            *parameter.type, result.invocation.bindings,
                            statement->parentScope.lock(), &evaluation).type;
                if (!resolved.qualifiedName.isEmpty())
                    parameterDisplay.type = std::make_shared<TypeInfo>(resolved);
            }
            QString text = parameterDisplay.toString();
            if (!parameter.defaultArgumentText.isEmpty())
                text += " = " + parameter.defaultArgumentText;
            display.parameters.append(text);
        }
        TypeInfo returnType = fpType;
        returnType.derivations.remove(0, fnIndex + 1);
        display.returnType = !result.type.qualifiedName.isEmpty()
                ? result.type.toString() : returnType.toString();
        return display;
    }
    const auto *normal = static_cast<const FunctionStatement *>(statement.get());
    display.name = statement->command;
    display.fullName = displayStatementName(statement, true);
    display.suffix = statementFunctionSuffix(statement);

    for (const ParameterInfo &parameter : normal->parameters) {
        ParameterInfo parameterDisplay = parameter;
        if (parameter.type) {
            TypeInfo resolved = resolver.resolveInContext(
                        *parameter.type, result.invocation.bindings,
                        statement->parentScope.lock(), &evaluation).type;
            if (resolved.qualifiedName.isEmpty()) {
                bool templateParameter = false;
                for (const TemplateParameterInfo &candidate : normal->templateParameters)
                    templateParameter |= candidate.name == parameter.type->qualifiedName;
                if (!templateParameter)
                    return {};
                parameterDisplay.type = std::make_shared<TypeInfo>(*parameter.type);
            } else {
                parameterDisplay.type = std::make_shared<TypeInfo>(displayCallType(
                        *parameter.type, resolved, statement->parentScope.lock(), resolver));
            }
        }
        QString text = parameterDisplay.toString();
        if (!parameter.defaultArgumentText.isEmpty())
            text += " = " + parameter.defaultArgumentText;
        display.parameters.append(text);
    }
    if (statement->properties.testFlag(StatementProperty::Variadic))
        display.parameters.append("...");

    if (isConstructorOrDestructorKind(statement->kind)) {
        display.returnType = statementType(statement);
        return display;
    }
    TypeInfo actualReturn = result.type;
    if (actualReturn.qualifiedName.isEmpty()) {
        actualReturn = resolver.resolveInContext(
                    normal->typeInfo, result.invocation.bindings,
                    statement->parentScope.lock(), &evaluation).type;
    }
    if (actualReturn.qualifiedName.isEmpty()) {
        actualReturn = resolver.resolveConditionalResultForDisplay(
                    normal->typeInfo, result.invocation.bindings,
                    statement->parentScope.lock(), evaluation);
    }
    if (actualReturn.qualifiedName.isEmpty())
        return {};
    TypeInfo returnDisplay = displayCallType(
                normal->typeInfo, actualReturn, statement->parentScope.lock(), resolver);
    if (actualReturn.declaration.lock() == statement->parentScope.lock())
        returnDisplay.templateArguments.clear();
    display.returnType = returnDisplay.toString();
    return display;
}

QString CppParser::prettyPrintCall(const EvalResult &result) const
{
    PStatement statement = result.invocation.statement;
    if (!statement)
        return {};
    FunctionCallDisplay display = functionCallDisplay(result);
    if (display.fullName.isEmpty())
        return {};
    QString arguments = '(' + display.parameters.join(", ") + ')' + display.suffix;
    QString scope = getScopePrefix(statement);
    if (!scope.isEmpty())
        scope += ' ';
    switch (statement->kind) {
    case StatementKind::Function:
    case StatementKind::OverloadedOperator: {
        QString storage;
        if (statement->declSpecifierProperties.testFlag(DeclSpecifierProperty::Static))
            storage = "static ";
        else if (statement->declSpecifierProperties.testFlag(DeclSpecifierProperty::Extern))
            storage = "extern ";
        return scope + storage + display.returnType + ' ' + display.fullName + arguments;
    }
    case StatementKind::LiteralOperator:
        return scope + display.returnType + " operator \"\" " + display.fullName + arguments;
    case StatementKind::Constructor:
        return scope + QObject::tr("constructor") + ' ' + display.returnType + ' '
                + display.fullName + arguments;
    case StatementKind::Destructor:
        return scope + QObject::tr("destructor") + ' ' + display.returnType + ' '
                + display.fullName + arguments;
    default:
        return prettyPrintStatement(statement, QString(), -1);
    }
}

PStatement CppParser::findStatementStartingFrom(const QString &fileName, const QString &phrase,
                                                const PStatement &startScope) const
{
    Q_UNUSED(fileName);
    CppTypeResolver resolver(*mStatementList, nullptr,
                             doParsingOptions());
    return resolver.findStatement(phrase, startScope);
}

QList<PStatement> CppParser::membersOfStatement(const PStatement &scopeStatement) const
{
    QMutexLocker locker(&mMutex);
    QList<PStatement> result;
    if (mParsing || (scopeStatement && scopeStatement->kind == StatementKind::InlineAlias))
        return result;
    for (const PStatement &statement : mStatementList->childrenStatements(scopeStatement)) {
        if (statement)
            result.append(statement);
    }
    return result;
}

QList<PStatement> CppParser::doMembersOfStatement(const PStatement &scopeStatement) const
{
    if (scopeStatement && scopeStatement->kind == StatementKind::InlineAlias)
        return {};
    CppTypeResolver resolver(*mStatementList, nullptr,
                             doParsingOptions());
    return resolver.membersOf(scopeStatement);
}

QList<PStatement> CppParser::resolveMembersOfClass(const PStatement &classStatement,
                                                   const PStatement &accessScope) const
{
    QMutexLocker locker(&mMutex);
    if (mParsing)
        return {};
    CppTypeResolver resolver(*mStatementList, nullptr,
                             doParsingOptions());
    return resolver.resolveMembersOfClass(classStatement, accessScope);
}

PStatement CppParser::findMemberOfStatement(const QString &phrase,
                                            const PStatement &scopeStatement) const
{
    for (const PStatement &statement : doMembersOfStatement(scopeStatement)) {
        if (statement->command == phrase)
            return statement;
    }
    return {};
}

QList<PStatement> CppParser::findMembersOfStatement(const QString &phrase,
                                                    const PStatement &scopeStatement) const
{
    QList<PStatement> result;
    for (const PStatement &statement : doMembersOfStatement(scopeStatement)) {
        if (statement->command == phrase)
            result.append(statement);
    }
    return result;
}

PStatement CppParser::findStatementInScope(const QString &name, const PStatement &scope) const
{
    PStatement current = scope;
    while (current) {
        if (PStatement result = findMemberOfStatement(name, current))
            return result;
        current = current->parentScope.lock();
    }
    const auto values = mStatementList->childrenStatements().values(name);
    for (const PStatement &result : values) {
        if (result)
            return result;
    }
    return {};
}

PStatement CppParser::findStatementInNamespace(const QString &name,
                                               const QString &namespaceName) const
{
    PStatementList list = doFindNamespace(namespaceName);
    for (const PStatement &space : *list) {
        if (PStatement result = findMemberOfStatement(name, space))
            return result;
    }
    return {};
}

PStatement CppParser::visibleStatement(const QString &fileName,
                                       const PStatement &statement) const
{
    if (!statement)
        return {};
    if (statementHasDefinition(statement) && statement->definition.fileName.isEmpty())
        return statement;
    PParsedFileInfo info = mPreprocessor->findFileInfo(fileName);
    const QString contextFile = mActiveContextFilename.isEmpty()
            ? mActiveFileName : mActiveContextFilename;
    if (contextFile != fileName) {
        PParsedFileInfo contextInfo = mPreprocessor->findFileInfo(contextFile);
        if (contextInfo && contextInfo->including(fileName))
            info = contextInfo;
    }
    if (!info)
        return statement;
    if (statement->declarations.contains(info->fileName()))
        return statement;
    for (const StatementOccurrence &occurrence : statement->declarations) {
        if (occurrence.fileName == info->fileName() || info->including(occurrence.fileName))
            return statement;
    }
    if (statementHasDefinition(statement)
            && (statement->definition.fileName == info->fileName()
                || info->including(statement->definition.fileName)))
        return statement;
    return {};
}

TypeInfo CppParser::parseTypeInfo(const QString &text) const
{
    if (text.trimmed().isEmpty())
        return {};
    CppTokenizer tokenizer;
    tokenizer.tokenize({text + " __value;"});
    QVector<PreprocessedToken> tokenViews = toTokenList(tokenizer.tokens());
    TokenCursor cursor(tokenViews);
    CppDeclarationParser parser(cursor);
    DeclarationInfo declaration;
    if (!parser.parseSimpleDeclaration(declaration) || declaration.declarators.isEmpty())
        return {};
    TypeInfo result = declaration.specifiers.type;
    result.derivations += declaration.declarators.first().derivations;
    return result;
}

PStatement CppParser::findMacro(const QString &phrase, const QString &fileName) const
{
    Q_UNUSED(fileName);
    const auto values = mStatementList->childrenStatements().values(phrase);
    for (const PStatement &statement : values) {
        if (statement && statement->kind == StatementKind::Preprocessor)
            return statement;
    }
    return {};
}

bool CppParser::enabled() const
{
    return mEnabled;
}

void CppParser::setEnabled(bool newEnabled)
{
    if (mEnabled != newEnabled) {
        mEnabled = newEnabled;
        if (!mEnabled)
            resetForReuse();
    }
}

void CppParser::setOnGetFileStream(const GetFileStreamFunc &stream, const GetFileVersionFunc &version)
{
    mPreprocessor->setOnGetFileStream(stream, version);
}

const QSet<QString> &CppParser::includePaths()
{
    return mPreprocessor->includePaths();
}

const StatementModel &CppParser::statementList() const
{
    return *mStatementList;
}

ParserLanguage CppParser::language() const
{
    return mPreprocessor->parsingOptions().language;
}

void CppParser::setLanguage(ParserLanguage newLanguage)
{
    mPreprocessor->setLanguage(newLanguage);
}

bool CppParser::sharedByFiles() const
{
    return mSharedByFiles;
}

void CppParser::setSharedByFiles(bool newSharedByFiles)
{
    mSharedByFiles = newSharedByFiles;
}

void CppParser::updateSerialId()
{
    mSerialId = QString("%1:%2").arg(mParserId).arg(++mSerialCount);
}

quint64 CppParser::freezeBlocking()
{
    QMutexLocker locker(&mMutex);
    if (!mEnabled || sApplicationExiting.load() || mBlockingToken != 0 || mLockCount > 0)
        return 0;
    ++mNextBlockingToken;
    if (mNextBlockingToken == 0)
        ++mNextBlockingToken;
    mBlockingToken = mNextBlockingToken;
    mLastParseFileCommand.reset();
    return mBlockingToken;
}

void CppParser::unFreezeBlocking(quint64 token)
{
    QMutexLocker locker(&mMutex);
    if (token != 0 && token == mBlockingToken)
        mBlockingToken = 0;
}

bool CppParser::parseFileBlocking(quint64 token, const QString &fileName,
                                 const QString &contextFilename, bool updateView)
{
    {
        QMutexLocker locker(&mMutex);
        if (token == 0 || token != mBlockingToken || !mEnabled || sApplicationExiting.load()
                || mLockCount > 0)
            return false;
        ++mBlockingWaiters;
    }
    auto decBlockingWaiters = finally([this] {
        QMutexLocker locker(&mMutex);
        --mBlockingWaiters;
    });
    while (true) {
        {
            QMutexLocker locker(&mMutex);
            if (!mEnabled || sApplicationExiting.load() || token != mBlockingToken)
                return false;
            if (!mParsing) {
                mStopParsing.store(false);
                mParsing = true;
                mLastParseFileCommand.reset();
                updateSerialId();
                break;
            }
        }
#ifdef REDPANDA_PARSER_TEST
        if (mBlockingWaitHookForTest)
            mBlockingWaitHookForTest();
#endif
        QThread::msleep(10);
    }
    return doParseFile(fileName, contextFilename, updateView);
}

bool CppParser::parseFileBlocking(PCppParser parser, quint64 token, const QString &fileName,
                                 const QString &contextFilename, bool updateView)
{
    if (!parser)
        return false;
    return parser->parseFileBlocking(token, fileName, contextFilename, updateView);
}

void CppParser::parseFileNonBlocking(PCppParser parser, const QString &fileName,
                                     const QString &contextFilename, bool updateView)
{
    if (!parser)
        return;
    QMutexLocker locker(&parser->mMutex);
    if (!parser->mEnabled || sApplicationExiting.load() || parser->mLockCount > 0
            || parser->mBlockingToken != 0)
        return;
    parser->mLastParseFileCommand = std::make_unique<ParseFileCommand>();
    parser->mLastParseFileCommand->fileName = fileName;
    parser->mLastParseFileCommand->contextFilename = contextFilename;
    parser->mLastParseFileCommand->updateView = updateView;
    if (!parser->mNonBlockingThread) {
        auto *thread = new CppFileParserThread(parser);
        parser->mNonBlockingThread = thread;
        thread->start();
    }
}

void CppParser::runNonBlockingParseLoop()
{
    while (true) {
        std::unique_ptr<ParseFileCommand> command;
        {
            QMutexLocker locker(&mMutex);
            if (!mEnabled || sApplicationExiting.load() || !mLastParseFileCommand) {
                mNonBlockingThread = nullptr;
                return;
            }
            if (!mParsing && mBlockingWaiters == 0 && mLockCount == 0 && mBlockingToken == 0) {
                command = std::move(mLastParseFileCommand);
                mStopParsing.store(false);
                mParsing = true;
                updateSerialId();
            }
        }
        if (!command) {
            QThread::msleep(10);
            continue;
        }
        doParseFile(command->fileName, command->contextFilename, command->updateView);
    }
}

CppFileParserThread::CppFileParserThread(PCppParser parser, QObject *parent)
    : QThread(parent), mParser(parser)
{
    connect(this, &QThread::finished, this, &QObject::deleteLater);
}

CppFileParserThread::~CppFileParserThread() = default;

void CppFileParserThread::run()
{
    if (mParser)
        mParser->runNonBlockingParseLoop();
}
