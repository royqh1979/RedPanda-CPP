/*
 * Copyright (C) 2020-2022 Roy Qu (royqh1979@gmail.com)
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
#ifndef CPPPREPROCESSOR_H
#define CPPPREPROCESSOR_H

#include <QObject>
#include <QMap>
#include <qsynedit/cppidentifier.h>
#include "parserutils.h"
#include "tokentextarena.h"
#include "preprocessedtoken.h"

struct ParsedFile {
    int parentIncludeLogicalLine; // include directive line in parent file (logical line index)
    QString fileName; // file path of this include instance
    QStringList buffer; // do not concat them all
    int branchStackDepthOnEntry; // branch result stack size when file opened
    QMap<int, bool> branchActiveByLine;
    PParsedFileInfo fileInfo;
    PReplayOccurrence replayOccurrence;
    bool boundaryEntry = false;
    QString boundaryAncestor;
    QHash<QString,QString> userMacros;
    QStringList boundaryPrefix;
    int guardBranchDepth = -1;
    QString includeGuardMacroName;
    bool includeGuardDefined = false;
    bool guardClosed = false;
    bool contentAfterGuard = false;
    int occurrenceIndex = 0;
};

using PParsedFile = std::shared_ptr<ParsedFile>;

class DirectiveEngine;

class CppPreprocessor
{
    enum class ContentType {
        AnsiCComment,
        CppComment,
        String,
        Character,
        EscapeSequence,
        RawStringPrefix,
        RawString,
        Other
    };
public:

    using FileInvalidationHandler = std::function<void(const QString&)>;
    using StopRequestedHandler = std::function<bool()>;

    explicit CppPreprocessor();
    CppPreprocessor(const CppPreprocessor&)=delete;
    CppPreprocessor& operator=(const CppPreprocessor&)=delete;

    void resetForReuse();
    void clearAnalysisResults();
    void addHardDefineByLine(const QString& line);
    void setScanOptions(bool parseSystem, bool parseLocal) {
        mParseSystem = parseSystem;
        mParseLocal=parseLocal;
    }
    void setStopRequestedHandler(const StopRequestedHandler &handler) {
        mStopRequestedHandler = handler;
    }

    // Safety net for unconditional include cycles (a user error): real
    // compilers recurse until a nesting limit and then error out; we
    // skip the include at this depth instead. Depth-bounded intentional
    // patterns (Boost-style iteration) terminate by branch evaluation
    // and never reach it.
    static constexpr int DEFAULT_MAX_INCLUDE_NESTING_DEPTH = 200;
    static constexpr qint64 INCLUDE_SCAN_WARNING_THRESHOLD = 1000;
    static constexpr qint64 INCLUDE_SCAN_STOP_THRESHOLD = 10000;
    void setMaxIncludeNestingDepth(int depth) { mMaxIncludeNestingDepth = depth; }

    void addIncludePath(const QString& fileName);
    const CppParsingOptions &parsingOptions() const { return mParsingOptions; }
    void setLanguage(ParserLanguage language) { mParsingOptions.language = language; }
    const QSet<QString>& includePaths() const {
        return mIncludePaths;
    }
    const DefineMap &hardDefines() const { return mHardDefines; }
    const QList<QString> &includePathList() const { return mIncludePathList; }
    void setOnGetFileStream(const GetFileStreamFunc &stream, const GetFileVersionFunc &version) {
        mOnGetFileStream = stream;
        mOnGetFileVersion = version;
    }
    void setFileInvalidationHandler(const FileInvalidationHandler &handler) { mFileInvalidationHandler = handler; }
    void addProjectFile(const QString &fileName) { mProjectFiles.insert(fileName); }
    void removeProjectFile(const QString &fileName) { mProjectFiles.remove(fileName); }

#ifdef REDPANDA_PARSER_TEST
    PReplayRecord replayRecordForTest(const QString &fileName) const {
        return findReplayRecord(fileName);
    }
    struct EventCounts {
        int scan = 0;
        int replay = 0;
        int skip = 0;
        int invalidate = 0;
    };
    EventCounts eventCounts(const QString &fileName) const;
    void clearEventCounts();
#endif

    // Legacy text comment-stripping helper retained for component test fixtures.
    static void replaceCommentsBySpaceChar(QStringList& text);

private:
    friend class CppParser;
    friend class TestCppPreprocessor;
    friend class TestCppPreprocessorInclude;
    friend class DirectiveEngine;
    friend class TestMacroEngine;
    friend class TestDirectivePipeline;
    friend class TestPreprocessorSnapshot;
    friend class TestTokenModel;

    enum class BranchResult {
        Active,
        ChainAlreadyTaken,
        False,
        ParentInactive
    };

    struct Session {
        int currentDirectiveLogicalLine = 0;
        QString fileName;
        PParsedFileInfo currentFileInfo;
        QList<PParsedFile> includeStack;
        QList<BranchResult> branchResultStack;
        FixedQStringViewHashMap<PDefine> macroIndex{65536}; // session macro table
        QSet<QString> processedFiles;
        qint64 scannedIncludeCount = 0;
        bool canStillSetIncludeGuard = false;
        QHash<QString, QStringList> rawLinesCache;
        // Pins source line QString buffers so token QStringView text/leadingSpace
        // stay valid after closed include ParsedFile instances are destroyed.
        QVector<QStringList> sourceLineStorage;
        // Backing decoded file text for fromRawData lines in sourceLineStorage / rawLinesCache
        // and their token QStringViews; kept alive for the whole Session. Moving QString
        // handles never moves their QChar data, so pointers into backing entries stay fixed.
        QVector<QString> sourceTextStorage;
        QStringList boundaryPrefix;
        QHash<QString, QStringList> boundaryAncestors;
        QHash<QString, PReplayRecord> baselineReplayRecords;
        QHash<QString, PParsedFileInfo> baselineFileInfos;
        QSet<QString> baselineReplayRootFiles;
        QHash<QString, int> occurrenceCounts;
        bool restartRequested = false;
        QVector<PreprocessedToken> tokens; // session-owned token list
        TokenTextArena tokenPool; // arena backing synthetic token strings
        QSet<QString> replayedFiles;
    };

    void splitDefineLine(const QString& input, QString &name, QString &args, QString &value);
    bool preprocess(Session &session, const QString &fileName);
    void runPreprocessPasses(Session &session, const QString &fileName);
    void removeReplayRecord(const QString& filename);
    QSet<QString> calculateAffectedFiles(const QString &fileName) const;
    void invalidateFileAndDependents(Session &session, const QString &fileName);
    void invalidateForReplayRestart(const QString &rootFileName,
                                    const PParsedFileInfo &oldRootInfo,
                                    const PParsedFileInfo &currentRootInfo);
    PParsedFileInfo findFileInfo(const QString& fileName) const {
        return mRegistry.fileInfos.value(fileName);
    }
    void removeFileInfo(const QString& fileName) {
        mRegistry.fileInfos.remove(fileName);
    }
    bool hasReplayRecord(const QString& fileName) const {
        return mRegistry.replayRecords.contains(fileName);
    }
    bool includesFile(const QString &contextFileName, const QString &fileName) const {
        PParsedFileInfo contextInfo = findFileInfo(contextFileName);
        return contextInfo && contextInfo->includes().contains(fileName);
    }
    QString boundaryAncestor(const Session &session, const QString &fileName, int occurrence) const;

    bool stopRequested() const {
        return mStopPreprocessing || (mStopRequestedHandler && mStopRequestedHandler());
    }

    QString removeGCCAttributes(const QString& line);
    void removeGCCAttribute(const QString&line, QString& newLine, int &i, const QString& word);

    // current file stuff
    PParsedFile getInclude(const Session &session, int index) const {
        return session.includeStack[index];
    }
    void openInclude(Session &session, QString fileName, int parentIncludeLogicalLine = -1);
    void closeInclude(Session &session);

    // branch stuff
    BranchResult topBranchResult(const Session &session){
        if (!session.branchResultStack.isEmpty())
            return session.branchResultStack.last();
        else
            return BranchResult::Active;
    }
    BranchResult computeElseBranchResult(BranchResult oldResult);
    bool sameActiveStateAsTop(const Session &session, BranchResult value) {
        return (topBranchResult(session)==BranchResult::Active && value == BranchResult::Active)
                || (topBranchResult(session)!=BranchResult::Active && value != BranchResult::Active);
    }
    void pushBranchResult(Session &session, BranchResult value){
        if (!sameActiveStateAsTop(session, value)) {
            session.includeStack.back()->branchActiveByLine.insert(
                    session.currentDirectiveLogicalLine+1,value==BranchResult::Active);
        }
        session.branchResultStack.append(value);
    }
    void popBranchResult(Session &session){
        BranchResult value = topBranchResult(session);
        if (session.branchResultStack.size()>0) {
            session.branchResultStack.pop_back();
        }
        if (!sameActiveStateAsTop(session, value)) {
            session.includeStack.back()->branchActiveByLine.insert(
                    session.currentDirectiveLogicalLine+1,topBranchResult(session)==BranchResult::Active);
        }
    }
    void applyReplayOccurrence(Session &session, const QString &fileName,
                               const PReplayOccurrence &occurrence);
    void registerMacroDefine(Session *session, const QString &fileName, const QString& name, const QString& args,
                          const QString& value, bool hardCoded,
                          SourcePosition sourcePosition = SourcePosition{});
    void addMacroDefineFromLine(const QString& line, bool hardCoded);
    static QString signatureOfDefine(const PDefine& define);
    QHash<QString,QString> userMacroSnapshot(const Session &session) const;
    bool hasChangedFiles(const QString &fileName, const QSet<QString> &includes) const;
    bool isIncludeProtected(const QString &fileName) const;
    PReplayRecord findReplayRecord(const QString &fileName) const;
    PReplayOccurrence replayOccurrenceForFile(const Session &session) const;


    static  bool isWordChar(const QChar& ch) {
        return isCppIdPartChar(ch);
    }

    /*
     *  '\t' ' '
     */
    static  bool isSpaceChar(const QChar& ch) { return ch == ' ' || ch == '\t'; }

private:
    struct Registry {
        QHash<QString, PParsedFileInfo> fileInfos;
        QHash<QString, PReplayRecord> replayRecords;
        QSet<QString> pendingInvalidations;

        void clearAnalysisResults() {
            fileInfos.clear();
            replayRecords.clear();
            pendingInvalidations.clear();
        }
    };

    Registry mRegistry;

    //option data for the parser
    DefineMap mHardDefines; // set by "cpp -dM -E -xc NUL"
    QSet<QString> mProjectFiles;
    // Ordered include paths are required by #include_next.
    QList<QString> mIncludePathList;
    QSet<QString> mIncludePaths;


    bool mParseSystem;
    bool mParseLocal;
    CppParsingOptions mParsingOptions;

    bool mStopPreprocessing = false;
    int mMaxIncludeNestingDepth = DEFAULT_MAX_INCLUDE_NESTING_DEPTH;

    GetFileStreamFunc mOnGetFileStream;
    GetFileVersionFunc mOnGetFileVersion;
    FileInvalidationHandler mFileInvalidationHandler;
    StopRequestedHandler mStopRequestedHandler;

#ifdef REDPANDA_PARSER_TEST
    QHash<QString, int> mScanCounts;
    QHash<QString, int> mReplayCounts;
    QHash<QString, int> mSkipCounts;
    QHash<QString, int> mInvalidateCounts;
#endif
};

using PCppPreprocessor = std::shared_ptr<CppPreprocessor>;

#endif // CPPPREPROCESSOR_H
