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
#include "cpppreprocessor.h"
#include "macroengine.h"
#include "directiveengine.h"

#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QDebug>
#include <QElapsedTimer>
#include <QMessageBox>
#include <QMultiHash>
#include <qt_utils/utils.h>
#include <qt_utils/charsetinfo.h>

namespace {
struct PreprocessorProfile {
    bool enabled = qEnvironmentVariableIsSet("REDPANDA_PARSER_PROFILE");
    qint64 openIncludeNs = 0;
    qint64 closeIncludeNs = 0;
    qint64 fileStampsNs = 0;
    qint64 includeRelationsNs = 0;
    qint64 readFileNs = 0;
    qint64 handleDefineNs = 0;
    qint64 handleIncludeNs = 0;
    qint64 replaceCommentsNs = 0;
    qint64 expandLineNs = 0;
    qint64 evaluateIfNs = 0;
    qint64 expandConditionNs = 0;
    qint64 evaluateConditionNs = 0;
    qint64 openIncludeCalls = 0;
    qint64 closeIncludeCalls = 0;
    qint64 fileStampsCalls = 0;
    qint64 includeRelationsCalls = 0;
    qint64 readFileCalls = 0;
    qint64 handleDefineCalls = 0;
    qint64 handleIncludeCalls = 0;
    qint64 replaceCommentsCalls = 0;
    qint64 expandLineCalls = 0;
    qint64 evaluateIfCalls = 0;
    ~PreprocessorProfile()
    {
        if (!enabled)
            return;
        qWarning() << "PREPROCESSOR_PROFILE"
                   << "openInclude" << openIncludeNs / 1000000.0
                   << "closeInclude" << closeIncludeNs / 1000000.0
                   << "fileStamps" << fileStampsNs / 1000000.0
                   << "includeRelations" << includeRelationsNs / 1000000.0
                   << "readFile" << readFileNs / 1000000.0
                   << "handleDefine" << handleDefineNs / 1000000.0
                   << "handleInclude" << handleIncludeNs / 1000000.0
                   << "replaceComments" << replaceCommentsNs / 1000000.0
                   << "expandLine" << expandLineNs / 1000000.0
                   << "evaluateIf" << evaluateIfNs / 1000000.0
                   << "expandCondition" << expandConditionNs / 1000000.0
                   << "evaluateCondition" << evaluateConditionNs / 1000000.0;
        qWarning() << "PREPROCESSOR_PROFILE_CALLS"
                   << "openInclude" << openIncludeCalls
                   << "closeInclude" << closeIncludeCalls
                   << "fileStamps" << fileStampsCalls
                   << "includeRelations" << includeRelationsCalls
                   << "readFile" << readFileCalls
                   << "handleDefine" << handleDefineCalls
                   << "handleInclude" << handleIncludeCalls
                   << "replaceComments" << replaceCommentsCalls
                   << "expandLine" << expandLineCalls
                   << "evaluateIf" << evaluateIfCalls;
    }
};

PreprocessorProfile preprocessorProfile;

struct PreprocessorProfileScope {
    PreprocessorProfileScope(qint64 &target, qint64 &calls)
        : target(target), calls(calls)
    {
        if (preprocessorProfile.enabled) {
            ++calls;
            timer.start();
        }
    }
    ~PreprocessorProfileScope()
    {
        if (preprocessorProfile.enabled)
            target += timer.nsecsElapsed();
    }
    qint64 &target;
    qint64 &calls;
    QElapsedTimer timer;
};

}

CppPreprocessor::CppPreprocessor()
{
    mParseLocal = true;
    mParseSystem = true;
}

void CppPreprocessor::resetForReuse()
{
    mRegistry.clearAnalysisResults();
    mProjectFiles.clear();
    mHardDefines.clear();
    mIncludePathList.clear();
    mIncludePaths.clear();
    mParsingOptions.cppVersion = CppVersion::Cpp17;
    mParsingOptions.cVersion = CVersion::Unknown;
    mParsingOptions.compilerType = CppCompilerType::GCC;
}

void CppPreprocessor::clearAnalysisResults()
{
    mRegistry.clearAnalysisResults();
}

QString CppPreprocessor::boundaryAncestor(const Session &session, const QString &fileName, int occurrence) const
{
    const QStringList ancestors = session.boundaryAncestors.value(fileName);
    if (occurrence < 0 || occurrence >= ancestors.count())
        return QString();
    return ancestors[occurrence];
}

QHash<QString,QString> CppPreprocessor::userMacroSnapshot(const Session &session) const
{
    QHash<QString,QString> result;
    session.macroIndex.forEach([&result](const QString &key, const PDefine &value) {
        if (!value->hardCoded)
            result.insert(key, signatureOfDefine(value));
    });
    return result;
}

bool CppPreprocessor::hasChangedFiles(const QString &fileName, const QSet<QString> &includes) const
{
    PreprocessorProfileScope profileScope(preprocessorProfile.fileStampsNs,
                                          preprocessorProfile.fileStampsCalls);
    QSet<QString> files = includes;
    files.insert(fileName);
    for (const QString &fileName : files) {
        PParsedFileInfo fileInfo = findFileInfo(fileName);
        if (!fileInfo)
            continue;
        int currentVersion = mOnGetFileVersion ? mOnGetFileVersion(fileName) : 0;
        if (currentVersion > 0 && fileInfo->contentVersion() > 0) {
            if (currentVersion != fileInfo->contentVersion())
                return true;
            continue;
        }
        if (fileInfo->fileSize() < 0)
            continue;
        QFileInfo diskInfo(fileName);
        if (!diskInfo.exists() || diskInfo.lastModified() != fileInfo->lastModified()
                || diskInfo.size() != fileInfo->fileSize())
            return true;
    }
    return false;
}

PReplayRecord CppPreprocessor::findReplayRecord(const QString &fileName) const
{
    return mRegistry.replayRecords.value(fileName);
}

bool CppPreprocessor::isIncludeProtected(const QString &fileName) const
{
    PParsedFileInfo fileInfo = findFileInfo(fileName);
    return fileInfo && fileInfo->includeProtected();
}

PReplayOccurrence CppPreprocessor::replayOccurrenceForFile(const Session &session) const
{
    if (session.includeStack.isEmpty())
        return {};
    return session.includeStack.back()->replayOccurrence;
}

QSet<QString> CppPreprocessor::calculateAffectedFiles(const QString &fileName) const
{
    QSet<QString> affected{fileName};
    for (auto it = mRegistry.replayRecords.constBegin();
            it != mRegistry.replayRecords.constEnd(); ++it) {
        PParsedFileInfo rootInfo = findFileInfo(it.key());
        bool affectedRecord = rootInfo && rootInfo->including(fileName);
        for (int i = 0; !affectedRecord && i < it.value()->occurrenceCount(); ++i) {
            PReplayOccurrence occurrence = it.value()->occurrence(i);
            affectedRecord = occurrence->includes().contains(fileName)
                    || occurrence->boundaryPrefix().contains(fileName);
        }
        if (affectedRecord)
            affected.insert(it.key());
    }
    return affected;
}

void CppPreprocessor::invalidateFileAndDependents(Session &session, const QString &fileName)
{
    QSet<QString> affected = calculateAffectedFiles(fileName);
    for (const PParsedFile &parsedFile : session.includeStack) {
        if (affected.contains(parsedFile->fileName)) {
            mRegistry.pendingInvalidations.insert(parsedFile->fileName);
            affected.remove(parsedFile->fileName);
        }
    }
    for (const QString &affectedFile : affected) {
        if (mFileInvalidationHandler)
            mFileInvalidationHandler(affectedFile);
        else
            removeReplayRecord(affectedFile);
    }
}

void CppPreprocessor::invalidateForReplayRestart(const QString &rootFileName,
                                                 const PParsedFileInfo &oldRootInfo,
                                                 const PParsedFileInfo &currentRootInfo)
{
    QSet<QString> affected{rootFileName};
    for (const PParsedFileInfo &rootInfo : {oldRootInfo, currentRootInfo}) {
        if (!rootInfo)
            continue;
        for (const QString &includedFile : rootInfo->includes()) {
            if (mProjectFiles.contains(includedFile)
                    || !isSystemHeaderFile(includedFile, mIncludePaths))
                affected.insert(includedFile);
        }
    }
    const auto records = mRegistry.replayRecords;
    for (auto it = records.constBegin(); it != records.constEnd(); ++it) {
        if (mProjectFiles.contains(it.key())
                || !isSystemHeaderFile(it.key(), mIncludePaths))
            continue;
        affected.insert(it.key());
        for (int i = 0; i < it.value()->occurrenceCount(); ++i)
            affected += it.value()->occurrence(i)->includes();
    }
    for (const QString &fileName : affected) {
        mRegistry.pendingInvalidations.remove(fileName);
        if (mFileInvalidationHandler) {
            mFileInvalidationHandler(fileName);
        } else {
            removeReplayRecord(fileName);
            removeFileInfo(fileName);
        }
    }
}

#ifdef REDPANDA_PARSER_TEST
CppPreprocessor::EventCounts CppPreprocessor::eventCounts(const QString &fileName) const
{
    EventCounts result;
    result.scan = mScanCounts.value(fileName);
    result.replay = mReplayCounts.value(fileName);
    result.skip = mSkipCounts.value(fileName);
    result.invalidate = mInvalidateCounts.value(fileName);
    return result;
}

void CppPreprocessor::clearEventCounts()
{
    mScanCounts.clear();
    mReplayCounts.clear();
    mSkipCounts.clear();
    mInvalidateCounts.clear();
}
#endif

void CppPreprocessor::registerMacroDefine(Session *session, const QString &fileName, const QString &name, const QString &args, const QString &value, bool hardCoded, SourcePosition sourcePosition)
{
    // Check for duplicates
    PDefine define = std::make_shared<Define>();
    define->name = name;
    define->args = args;
    define->value = value;
    define->filename = fileName;
    define->hardCoded = hardCoded;
    define->sourcePosition = sourcePosition;
    if (hardCoded) {
        mHardDefines.insert(name,define);
        if (session)
            session->macroIndex.insert(define->name, define);
        if (name == "__cplusplus" || name == "__STDC_VERSION__") {
            QString v = value.trimmed();
            while (v.endsWith('U') || v.endsWith('u')
                   || v.endsWith('L') || v.endsWith('l'))
                v.chop(1);
            bool ok;
            long version = v.toLong(&ok);
            int &target = name == "__cplusplus"
                    ? mParsingOptions.cppVersion : mParsingOptions.cVersion;
            target = ok ? static_cast<int>(version) : 0;
        } else if (name == "__clang__") {
            mParsingOptions.compilerType = CppCompilerType::Clang;
        }
    } else {
        PReplayOccurrence occurrence = replayOccurrenceForFile(*session);
        if (occurrence) {
            occurrence->defines()->insert(define->name,define);
            occurrence->undefines()->remove(name);
        }
        session->macroIndex.insert(define->name, define);
    }
    MacroEngine::compileReplacementList(define);
}

void CppPreprocessor::splitDefineLine(const QString &input, QString &name, QString &args, QString &value)
{
    QString s = input.trimmed();
    name = "";
    args = "";
    value = "";

    // Rules:
    // When the character before the first opening brace is nonblank, a function is defined.
    // After that point, switch from name to args
    // The value starts after the first blank character outside of the outermost () pair

    int i = 0;
    int level = 0;
    bool isFunction = false;
    int argStart = 0;
    while (i < s.length()) {
        // When we find the first opening brace, check if this is a function define
        if (s[i] == '(') {
            level++;
            if ((level == 1) && (!isFunction)) { // found a function define!
                name = s.mid(0,i);
                argStart = i;
                isFunction = true;
            }
        } else if (s[i]==')') {
            level--;
        } else if (isFunction && (level == 0)) {
            break;
        } else if (isSpaceChar(s[i]) && (level == 0)) {
            break;
        }
        i++;
    }
    if (isFunction) {
        // Name has already been found
        args = s.mid(argStart,i-argStart);
        //todo: expand macro (if already have)
    } else {
        name = s.mid(0,i);
        args = "";
    }
    value = removeGCCAttributes(s.mid(i).trimmed());
    name.squeeze();
    value.squeeze();
    args.squeeze();
}

void CppPreprocessor::addHardDefineByLine(const QString &line)
{
    Q_ASSERT(line.startsWith('#'));
    addMacroDefineFromLine(line.mid(1),true);
}

void CppPreprocessor::addMacroDefineFromLine(const QString &line, bool hardCoded)
{
    // Remove define
    constexpr int DEFINE_LEN=6;
    QString s = line.mid(DEFINE_LEN).trimmed();

    QString name, args, value;
    // Get parts from generalized function
    splitDefineLine(s, name, args, value);

    // Add to the list
    registerMacroDefine(nullptr, QString(), name, args, value, hardCoded);
}


bool CppPreprocessor::preprocess(Session &session, const QString &fileName)
{
    runPreprocessPasses(session, fileName);
    return !session.restartRequested && !stopRequested();
}

void CppPreprocessor::runPreprocessPasses(Session &session, const QString &fileName)
{
    PParsedFileInfo oldRootInfo = findFileInfo(fileName);
    QHash<QString, PReplayRecord> previousRecords = mRegistry.replayRecords;
    QSet<QString> baselineReplayRootFiles;
    if (oldRootInfo) {
        for (const QString &includedFile : oldRootInfo->includes()) {
            if (!mProjectFiles.contains(includedFile)
                    && isSystemHeaderFile(includedFile, mIncludePaths)
                    && hasReplayRecord(includedFile))
                baselineReplayRootFiles.insert(includedFile);
        }
    }

    while (true) {
        QHash<QString, PParsedFileInfo> baselineFileInfos = std::move(session.baselineFileInfos);
        session = Session{};
        session.baselineFileInfos = std::move(baselineFileInfos);
        session.baselineReplayRecords = previousRecords;
        session.baselineReplayRootFiles = baselineReplayRootFiles;
        mStopPreprocessing = false;
        if (stopRequested())
            return;
        QSet<QString> pendingInvalidations = mRegistry.pendingInvalidations;
        mRegistry.pendingInvalidations.clear();
        for (const QString &pendingFile : pendingInvalidations)
            invalidateFileAndDependents(session, pendingFile);
        for (const PDefine &d : mHardDefines)
            session.macroIndex.insert(d->name, d);
        session.fileName = fileName;
        PParsedFileInfo rootInfoBeforePass = findFileInfo(fileName);
        if (rootInfoBeforePass
                && hasChangedFiles(rootInfoBeforePass->fileName(), rootInfoBeforePass->includes()))
            invalidateFileAndDependents(session, fileName);
        else
            removeReplayRecord(fileName);
        openInclude(session, fileName);
        DirectiveEngine engine(*this, session);
        engine.run();

        if (!session.restartRequested && !stopRequested()) {
            for (const QString &previousFile : session.baselineReplayRootFiles) {
                PReplayRecord previousRecord = session.baselineReplayRecords.value(previousFile);
                if (previousRecord && findReplayRecord(previousFile) == previousRecord
                        && previousRecord->occurrenceCount()
                                != session.occurrenceCounts.value(previousFile, 0)) {
                    session.restartRequested = true;
                    break;
                }
            }
        }
        if (!session.restartRequested || stopRequested())
            break;

        PParsedFileInfo currentRootInfo = findFileInfo(fileName);
        invalidateForReplayRestart(fileName, oldRootInfo, currentRootInfo);
        previousRecords.clear();
        baselineReplayRootFiles.clear();
        oldRootInfo.reset();
    }
    if (preprocessorProfile.enabled)
        qWarning() << "PREPROCESSOR_PROTECTION scannedIncludes" << session.scannedIncludeCount;
}

void CppPreprocessor::addIncludePath(const QString &fileName)
{
    if (fileName.isEmpty())
        return;
    const QString path = QDir(fileName).absolutePath();
    if (!mIncludePaths.contains(path)) {
        mIncludePaths.insert(path);
        mIncludePathList.append(path);
    }
}

void CppPreprocessor::removeReplayRecord(const QString &filename)
{
#ifdef REDPANDA_PARSER_TEST
    if (mRegistry.replayRecords.contains(filename))
        mInvalidateCounts[filename]++;
#endif
    mRegistry.replayRecords.remove(filename);
}

QString CppPreprocessor::signatureOfDefine(const PDefine &define)
{
    if (!define)
        return QStringLiteral("\x02");
    return define->args + QStringLiteral("\x01") + define->value;
}

QString CppPreprocessor::removeGCCAttributes(const QString &line)
{
    QString newLine = "";
    QString word = "";
    int lenLine = line.length();
    int i=0;
    while(i< lenLine) {
        if (isWordChar(line[i])) {
            word += line[i];
        } else {
            if (!word.isEmpty()) {
                removeGCCAttribute(line,newLine,i,word);
            }
            word = "";
            if (i<lenLine) {
                newLine += line[i];
            }
        }
        i++;
    }
    if (!word.isEmpty())
        removeGCCAttribute(line,newLine,i,word);
    return newLine;
}

void CppPreprocessor::removeGCCAttribute(const QString &line, QString &newLine, int &i, const QString &word)
{
    int lenLine = line.length();
    int level = 0;
    if (word=="__attribute__") {
        while ( (i<lenLine) && isSpaceChar(line[i]))
            i++;
        if ((i<lenLine) && (line[i]=='(')) {
            level=0;
            while (i<lenLine) {
                switch(line[i].unicode()) {
                case '(': level++;
                    break;
                case ')': level--;
                    break;
                }
                i++;
                if (level==0)
                    break;
            }
        }
    } else {
        newLine += word;
    }
}

static void readFileLinesWithBacking(const QString &fileName, QVector<QString> &backingStore,
                                     QStringList &outLines)
{
    outLines.clear();
    QFile file(fileName);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QByteArray bytes = file.readAll();

    bool ok = false;
    QString text;
    auto tryDecode = [&](const QByteArray &enc) {
        if (ok)
            return;
        TextDecoder decoder(enc);
        if (!decoder.isValid())
            return;
        auto res = decoder.decode(bytes);
        if (res.first) {
            ok = true;
            text = std::move(res.second);
        }
    };

    tryDecode(ENCODING_UTF8);
    if (!ok && pCharsetInfoManager) {
        const QByteArray defaultEncoding = pCharsetInfoManager->getDefaultSystemEncoding();
        if (defaultEncoding != ENCODING_UTF8)
            tryDecode(defaultEncoding);
        if (!ok) {
            const QList<PCharsetInfo> charsets =
                    pCharsetInfoManager->findCharsetByLocale(pCharsetInfoManager->localeName());
            for (const PCharsetInfo &ci : charsets) {
                if (ok)
                    break;
                if (!ci || ci->name == ENCODING_UTF8 || ci->name == defaultEncoding)
                    continue;
                tryDecode(ci->name);
            }
        }
    }
    if (!ok || text.isEmpty())
        return;

    backingStore.append(std::move(text));
    const QString &backing = backingStore.last();
    const QChar *data = backing.constData();
    const qsizetype n = backing.size();
    outLines.reserve(backing.count(QLatin1Char('\n')) + 1);
    qsizetype start = 0;
    while (start <= n) {
        const qsizetype nl = backing.indexOf(QLatin1Char('\n'), start);
        const qsizetype end = nl < 0 ? n : nl;
        qsizetype len = end - start;
        if (len > 0 && data[start + len - 1] == QLatin1Char('\r'))
            --len;
        outLines.append(QString::fromRawData(data + start, static_cast<int>(len)));
        if (nl < 0)
            break;
        start = nl + 1;
    }
    if (!outLines.isEmpty() && outLines.last().isEmpty())
        outLines.removeLast();
}

void CppPreprocessor::openInclude(Session &session, QString fileName, int parentIncludeLogicalLine)
{
    PreprocessorProfileScope profileScope(preprocessorProfile.openIncludeNs,
                                          preprocessorProfile.openIncludeCalls);
    if (stopRequested())
        return;
    if (session.includeStack.count() >= mMaxIncludeNestingDepth) {
#ifdef REDPANDA_PARSER_TEST
        mSkipCounts[fileName]++;
#endif
        return;
    }

    PParsedFileInfo fileInfo = findFileInfo(fileName);
    if (fileInfo) {
        fileName = fileInfo->fileName();
    } else {
        fileInfo = std::make_shared<ParsedFileInfo>(fileName);
        mRegistry.fileInfos.insert(fileName, fileInfo);
    }

    PParsedFile stackEntry;
    for (const PParsedFile &parsedFile : session.includeStack) {
        if (parsedFile->fileName == fileName) {
            stackEntry = parsedFile;
            break;
        }
    }
    bool inStack = stackEntry != nullptr;

    bool isSystemFile = isSystemHeaderFile(fileName, mIncludePaths);
    bool childInside = !mProjectFiles.contains(fileName) && isSystemFile;
    bool boundaryEntry = false;
    QString boundaryAncestor;
    if (session.includeStack.isEmpty()) {
        boundaryEntry = childInside;
        boundaryAncestor = boundaryEntry ? fileName : QString();
    } else {
        const PParsedFile &parent = session.includeStack.back();
        bool parentInside = parent->boundaryEntry || !parent->boundaryAncestor.isEmpty();
        boundaryEntry = !parentInside && childInside;
        boundaryAncestor = boundaryEntry ? fileName : parent->boundaryAncestor;
        if (parentInside && !childInside)
            qWarning() << "Boundary-inside file includes a boundary-outside file:"
                       << parent->fileName << fileName;
    }

    bool includeProtected = isIncludeProtected(fileName);
    if (session.includeStack.count() > 0) {
        PreprocessorProfileScope relationsScope(preprocessorProfile.includeRelationsNs,
                                                preprocessorProfile.includeRelationsCalls);
        for (PParsedFile &parsedFile : session.includeStack) {
            parsedFile->fileInfo->addInclude(fileName);
            for (const QString &includedFileName : fileInfo->includes())
                parsedFile->fileInfo->addInclude(includedFileName);
        }
        PParsedFile innerMostFile = session.includeStack.back();
        innerMostFile->fileInfo->addDirectInclude(fileName);
        innerMostFile->parentIncludeLogicalLine = parentIncludeLogicalLine;
        innerMostFile->branchStackDepthOnEntry = session.branchResultStack.count();
    }

    bool insideActiveGuard = stackEntry
            && !stackEntry->includeGuardMacroName.isEmpty()
            && session.branchResultStack.count() > stackEntry->guardBranchDepth
            && session.macroIndex.contains(stackEntry->includeGuardMacroName);
    // Recursive inclusion inside an active, defined guard is a no-op.
    // Unguarded cycles still re-enter and may produce different content.
    if ((includeProtected && session.processedFiles.contains(fileName))
            || insideActiveGuard) {
#ifdef REDPANDA_PARSER_TEST
        mSkipCounts[fileName]++;
#endif
        return;
    }

    int occurrenceIndex = boundaryEntry ? session.occurrenceCounts.value(fileName, 0) : 0;
    if (boundaryEntry)
        session.occurrenceCounts[fileName] = occurrenceIndex + 1;
    PReplayRecord previousRecord = boundaryEntry && !inStack
            ? session.baselineReplayRecords.value(fileName) : PReplayRecord();
    if (previousRecord && findReplayRecord(fileName) != previousRecord)
        previousRecord.reset();
    if (previousRecord) {
        PReplayOccurrence previousOccurrence = previousRecord->occurrence(occurrenceIndex);
        if (!previousOccurrence) {
            session.restartRequested = true;
            return;
        }
        if (hasChangedFiles(fileName, previousOccurrence->includes())) {
            invalidateFileAndDependents(session, fileName);
            previousRecord.reset();
            fileInfo = findFileInfo(fileName);
            if (!fileInfo) {
                fileInfo = std::make_shared<ParsedFileInfo>(fileName);
                mRegistry.fileInfos.insert(fileName, fileInfo);
            }
        } else {
            bool valid = previousOccurrence->hasReplayCondition()
                    && previousOccurrence->userMacros() == userMacroSnapshot(session)
                    && previousOccurrence->boundaryPrefix() == session.boundaryPrefix;
            if (!valid) {
                session.restartRequested = true;
                return;
            }
#ifdef REDPANDA_PARSER_TEST
            mReplayCounts[fileName]++;
#endif
            applyReplayOccurrence(session, fileName, previousOccurrence);
            session.boundaryPrefix.append(fileName);
            return;
        }
    }

    if (!inStack) {
        QDateTime lastModified = fileInfo->lastModified();
        qint64 fileSize = fileInfo->fileSize();
        if (!session.baselineFileInfos.contains(fileName))
            session.baselineFileInfos.insert(fileName, fileInfo);
        fileInfo = std::make_shared<ParsedFileInfo>(fileName);
        fileInfo->setFileMetadata(lastModified, fileSize);
        fileInfo->setIncludeProtected(includeProtected);
        mRegistry.fileInfos.insert(fileName, fileInfo);
    }

    PParsedFile parsedFile = std::make_shared<ParsedFile>();
    parsedFile->parentIncludeLogicalLine = 0;
    parsedFile->fileName = fileName;
    parsedFile->branchStackDepthOnEntry = 0;
    parsedFile->fileInfo = fileInfo;
    parsedFile->boundaryEntry = boundaryEntry;
    parsedFile->boundaryAncestor = boundaryAncestor;
    parsedFile->occurrenceIndex = occurrenceIndex;
    if (boundaryEntry)
        parsedFile->userMacros = userMacroSnapshot(session);
    parsedFile->boundaryPrefix = session.boundaryPrefix;

    session.currentFileInfo = fileInfo;
    bool replayRoot = boundaryEntry || boundaryAncestor.isEmpty();
    if (!session.includeStack.isEmpty() && !replayRoot)
        parsedFile->replayOccurrence = session.includeStack.back()->replayOccurrence;
    if (replayRoot) {
        PReplayRecord record = findReplayRecord(fileName);
        if (!record) {
            record = std::make_shared<ReplayRecord>();
            mRegistry.replayRecords.insert(fileName, record);
        }
        PReplayOccurrence occurrence = record->occurrence(occurrenceIndex);
        if (!occurrence) {
            Q_ASSERT(occurrenceIndex == record->occurrenceCount());
            occurrence = record->appendOccurrence();
        }
        parsedFile->replayOccurrence = occurrence;
    }
    bool scanContent = (mParseSystem && isSystemFile) || (mParseLocal && !isSystemFile);
    if (scanContent) {
        if (session.scannedIncludeCount >= INCLUDE_SCAN_STOP_THRESHOLD) {
            qWarning() << "Too many files scanned during preprocessing; stopping at"
                       << session.scannedIncludeCount << fileName;
            mStopPreprocessing = true;
            Q_ASSERT_X(false, "openInclude", "Too many files scanned during preprocessing");
            return;
        }
        ++session.scannedIncludeCount;
        if (session.scannedIncludeCount == INCLUDE_SCAN_WARNING_THRESHOLD) {
            qWarning() << "Preprocessing has scanned" << session.scannedIncludeCount
                       << "files; the latest file is" << fileName;
        }
#ifdef REDPANDA_PARSER_TEST
        mScanCounts[fileName]++;
#endif
    }
    session.processedFiles.insert(fileName);
    session.boundaryAncestors[fileName].append(boundaryAncestor);

    QStringList rawLines;
    int contentVersion = 0;
    const auto cachedLines = session.rawLinesCache.constFind(fileName);
    if (cachedLines != session.rawLinesCache.constEnd()) {
        rawLines = cachedLines.value();
    } else if (scanContent) {
        if (mOnGetFileStream && mOnGetFileStream(fileName, rawLines, contentVersion)) {
            fileInfo->setContentVersion(contentVersion);
        } else {
            PreprocessorProfileScope readScope(preprocessorProfile.readFileNs,
                                               preprocessorProfile.readFileCalls);
            readFileLinesWithBacking(fileName, session.sourceTextStorage, rawLines);
            QFileInfo diskInfo(fileName);
            fileInfo->setFileMetadata(diskInfo.lastModified(), diskInfo.size());
            fileInfo->setContentVersion(0);
        }
    }
    session.sourceLineStorage.append(rawLines);
    parsedFile->buffer = rawLines;
    session.includeStack.append(parsedFile);

    session.currentDirectiveLogicalLine = 0;
    session.fileName = parsedFile->fileName;
    if (boundaryEntry)
        session.boundaryPrefix.append(fileName);
    session.canStillSetIncludeGuard = true;
}


void CppPreprocessor::closeInclude(Session &session)
{
    PreprocessorProfileScope profileScope(preprocessorProfile.closeIncludeNs,
                                          preprocessorProfile.closeIncludeCalls);
    if (session.includeStack.isEmpty())
        return;
    PParsedFile lastFile = session.includeStack.back();
    bool replayRoot = lastFile->boundaryEntry || lastFile->boundaryAncestor.isEmpty();
    if (replayRoot && lastFile->replayOccurrence) {
        if (lastFile->boundaryEntry)
            lastFile->replayOccurrence->setReplayCondition(
                    lastFile->userMacros, lastFile->boundaryPrefix);
        lastFile->replayOccurrence->setIncludes(lastFile->fileInfo->includes());
    }
    if (lastFile->guardBranchDepth >= 0) {
        bool fullGuard = lastFile->guardClosed && !lastFile->contentAfterGuard;
        lastFile->fileInfo->setIncludeProtected(
                lastFile->fileInfo->includeProtected() || fullGuard);
    }
    if (!isIncludeProtected(lastFile->fileName))
        session.rawLinesCache.insert(lastFile->fileName, lastFile->buffer);
    lastFile->fileInfo->setBranchActiveByLine(lastFile->branchActiveByLine);
    session.includeStack.pop_back();

    if (session.includeStack.isEmpty())
        return;
    PParsedFile parsedFile = session.includeStack.back();

    while (session.branchResultStack.count()>parsedFile->branchStackDepthOnEntry) {
        session.branchResultStack.pop_back();
    }

    // Start augmenting previous include list again
    session.currentFileInfo = parsedFile->fileInfo;
    session.fileName = parsedFile->fileName;
    session.boundaryAncestors[parsedFile->fileName].append(parsedFile->boundaryAncestor);

}

CppPreprocessor::BranchResult CppPreprocessor::computeElseBranchResult(BranchResult oldResult)
{
    switch(oldResult) {
    case BranchResult::Active: return BranchResult::ChainAlreadyTaken;
    case BranchResult::False: return BranchResult::Active;
    case BranchResult::ChainAlreadyTaken: return BranchResult::ChainAlreadyTaken;
    case BranchResult::ParentInactive: return BranchResult::ParentInactive;
    }
    Q_ASSERT( false ); //We should fail here.
    return BranchResult::False;
}

void CppPreprocessor::applyReplayOccurrence(Session &session, const QString &fileName,
                                            const PReplayOccurrence &occurrence)
{
    session.processedFiles.insert(fileName);
    session.replayedFiles.insert(fileName);
    for (const QString &includedFile : occurrence->includes()) {
        session.processedFiles.insert(includedFile);
        session.replayedFiles.insert(includedFile);
    }

    PDefineMap defineList = occurrence->defines();
    if (defineList) {
        foreach (const PDefine& define, defineList->values()) {
            session.macroIndex.insert(define->name, define);
        }
    }
    PDefineMap undefineList = occurrence->undefines();
    if (undefineList) {
        foreach (const PDefine& define, undefineList->values()) {
            session.macroIndex.remove(define->name);
        }
    }
}

void CppPreprocessor::replaceCommentsBySpaceChar(QStringList &text)
{
    PreprocessorProfileScope profileScope(preprocessorProfile.replaceCommentsNs,
                                          preprocessorProfile.replaceCommentsCalls);
    ContentType currentType = ContentType::Other;
    QString delimiter;
    for (int lineIdx = 0; lineIdx < text.length(); lineIdx++) {
        const QString& line = text[lineIdx];
        int pos = 0;
        int lineLen=line.length();
        int currentLineIdx = lineIdx;
        QString s;
        s.reserve(line.length());
        // String & Char Literal can't to next line
        if (currentType == ContentType::Character
                || currentType ==  ContentType::String
                || currentType ==  ContentType::EscapeSequence)
            currentType = ContentType::Other;
        // Really treat Ansi C Style Comment as a space (and merge lines) only when it's used to define macros.
        while (pos<lineLen) {
            QChar ch =line[pos];
            if (currentType == ContentType::AnsiCComment) {
                if (ch=='*' && (pos+1<lineLen) && line[pos+1]=='/') {
                    pos+=2;
                    currentType = ContentType::Other;
                } else {
                    pos+=1;
                }
                continue;
            }
            switch (ch.unicode()) {
            case '"':
                switch (currentType) {
                case ContentType::String:
                    currentType=ContentType::Other;
                    break;
                case ContentType::RawString:
                    if (QStringView(line.constData(), pos).endsWith(')'+delimiter))
                        currentType = ContentType::Other;
                    break;
                case ContentType::Other:
                    currentType=ContentType::String;
                    break;
                case ContentType::RawStringPrefix:
                    delimiter+=ch;
                    break;
                default:
                    break;
                }
                s+=ch;
                break;
            case '\'':
                switch (currentType) {
                case ContentType::Character:
                    currentType=ContentType::Other;
                    break;
                case ContentType::Other:
                    currentType=ContentType::Character;
                    break;
                case ContentType::RawStringPrefix:
                    delimiter+=ch;
                    break;
                default:
                    break;
                }
                s+=ch;
                break;
            case 'R':
                if (currentType == ContentType::Other && pos+1<lineLen && line[pos+1]=='"') {
                    s+=ch;
                    pos++;
                    ch = line[pos];
                    currentType=ContentType::RawStringPrefix;
                    delimiter = "";
                }
                s+=ch;
                break;
            case '(':
                switch(currentType) {
                case ContentType::RawStringPrefix:
                    currentType = ContentType::RawString;
                    break;
                default:
                    break;
                }
                s+=ch;
                break;
            case '/':
                if (currentType == ContentType::Other) {
                    if (pos+1<lineLen && line[pos+1]=='/') {
                        // line comment
                        pos = lineLen+1; // skip chars left in the current line
                        break;
                    } else if (pos+1<lineLen && line[pos+1]=='*') {
                        /* ansi c comment */
                        s+=' '; // replace comments with a space
                        pos++;
                        currentType = ContentType::AnsiCComment;
                        break;
                    }
                }
                s+=ch;
                break;
            case '\\':
                switch (currentType) {
                case ContentType::String:
                case ContentType::Character:
                    pos++;
                    s+=ch;
                    if (pos<lineLen) {
                        ch = line[pos];
                        s+=ch;
                    }
                    break;
                default:
                    s+=ch;
                }
                break;
            default:
                if (currentType == ContentType::RawStringPrefix)
                    delimiter += ch;
                s+=ch;
            }
            pos++;
        }
        text[currentLineIdx] = s;
        if (currentLineIdx!=lineIdx)
            text[lineIdx].clear();
    }
}
