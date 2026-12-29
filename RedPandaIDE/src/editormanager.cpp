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
#include "editormanager.h"
#include "editor/editor.h"
#include <QMessageBox>
#include <QPointer>
#include <QVariant>
#include "mainwindow.h"
#include <QFileInfo>
#include <QDir>
#include "settings.h"
#include "project.h"
#include "systemconsts.h"
#include "visithistorymanager.h"
#include "debugger/debugger.h"
#include "utils/parser.h"
#include <QApplication>

EditorManager::EditorManager(QTabWidget* leftPageWidget,
      QTabWidget* rightPageWidget,
      QSplitter* splitter,
      QWidget* panel,
      QObject* parent):
    QObject(parent),
    mLayout(LayoutShowType::lstLeft),
    mLeftPageWidget(leftPageWidget),
    mRightPageWidget(rightPageWidget),
    mSplitter(splitter),
    mPanel(panel),
    mUpdateCount(0),
    mAutoSaveSettings(nullptr),
    mAutoSaveAllowed([] { return true; }),
    mAutoSaveHasProject([] { return false; }),
    mAutoSaveNow([] { return QDateTime::currentDateTime(); })
{
    connect(&mAutoSaveTimer, &QTimer::timeout,
            this, &EditorManager::onAutoSaveTimeout);
}

Editor* EditorManager::newEditor(const QString& filename, const QByteArray& encoding,
                              FileType fileType, const QString& contextFile,
                              bool newFile,
                              QTabWidget* page) {
    MainWindow *mw = pMainWindow;
    QTabWidget * parentPageControl = nullptr;
    if (page == nullptr)
        parentPageControl = getNewEditorPageControl();
    else
        parentPageControl = page;
    if (fileExists(filename) && mw && mw->fileSystemWatcher()) {
        mw->fileSystemWatcher()->addPath(filename);
    }

    // parentPageControl takes the owner ship
    Editor * e = new Editor(parentPageControl);
    if (mUpdateCount > 0) {
        mSavedAutoReparseStates.insert(e, e->autoReparseEnabled());
        e->setAutoReparseEnabled(false);
    }
    {
        const bool oldAutoReparse = e->autoReparseEnabled();
        e->setAutoReparseEnabled(false);
        auto restoreAutoReparse = finally([e, oldAutoReparse] {
            e->setAutoReparseEnabled(oldAutoReparse);
        });
        e->setEditorSettings(&pSettings->editor());
        e->setCodeCompletionSettings(&pSettings->codeCompletion());
        e->setColorManager(mw ? mw->colorManager() : nullptr);
        e->setIconsManager(mw ? mw->iconsManager() : nullptr);
        e->setGetOpennedFunc(std::bind(&EditorManager::getOpenedEditor,this,std::placeholders::_1));
        e->setGetFileStreamCallBack(std::bind(
                                        &EditorManager::getContentFromOpenedEditor,this,
                                        std::placeholders::_1, std::placeholders::_2,
                                        std::placeholders::_3));
        e->setCanShowEvalTipFunc(std::bind(&EditorManager::debuggerReadyForEvalTip,this));
        e->setRequestEvalTipFunc(std::bind(&EditorManager::requestEvalTip,this,
                                           std::placeholders::_1, std::placeholders::_2));
        e->setEvalTipReadyCallback(std::bind(&EditorManager::onEditorTipEvalValueReady,
                                             this, std::placeholders::_1));
        e->setGetReformatterFunc(std::bind(&EditorManager::createReformatterForEditor,
                                           this, std::placeholders::_1));
        e->setGetMacroVarsFunc(std::bind(&MainWindow::macroVariables,
                                         mw));
        e->setInProjectQueryFunc(std::bind(&EditorManager::isProjectFile,
                                           this, std::placeholders::_1));
#ifdef ENABLE_SDCC
        e->setGetCompilerTypeForEditorFunc(std::bind(
                                               &EditorManager::getCompilerTypeForEditor,
                                               this, std::placeholders::_1));
#endif
        e->setCodeSnippetsManager(mw ? mw->codeSnippetManager() : nullptr);
        e->setFileSystemWatcher(mw ? mw->fileSystemWatcher() : nullptr);
        e->applySettings();
        e->setIndentStyle(pSettings->editor().defaultIndentType(),
                          pSettings->editor().defaultIndentWidth());
        e->setEditorEncoding(encoding);
        e->setFilename(filename);
        e->setFileType(fileType, false);
        e->setContextFile(contextFile, false);
        if (!newFile) {
            e->loadFile(filename, false);
            if (mw) {
                if (mw->bookmarkModel())
                    e->resetBookmarks(mw->bookmarkModel());
                if (mw->debugger())
                    e->resetBreakpoints(mw->debugger()->breakpointModel().get());
            }
        }
        if (mw)
            e->setStatementColors(mw->statementColors());
        if (newFile) {
            const QString defaultNewline = pSettings->editor().defaultNewlineType();
            NewlineType newlineType = NewlineType::Unix;
            if (defaultNewline == QLatin1String("CRLF"))
                newlineType = NewlineType::Windows;
            else if (defaultNewline == QLatin1String("CR"))
                newlineType = NewlineType::MacOld;
            e->setNewlineType(newlineType);

            CodeSnippetsManager *snippets = mw ? mw->codeSnippetManager() : nullptr;
            QString fileTemplate;
            if (snippets) {
                switch (e->fileType()) {
                case FileType::CSource:
                    fileTemplate = snippets->newCFileTemplate();
                    break;
                case FileType::CppSource:
                    fileTemplate = snippets->newCppFileTemplate();
                    break;
                case FileType::ATTASM:
                    fileTemplate = snippets->newGASFileTemplate();
                    break;
                default:
                    break;
                }
            }
            if (!fileTemplate.isEmpty()) {
                e->insertCodeSnippet(fileTemplate);
                e->setCaretPosition(e->fileBegin());
                e->setModified(false);
            }
        }
    }
    e->setAutoBackupEnabled(true);
    e->setFunctionTooltip(mw ? mw->functionTip() : nullptr);
    e->setCompletionPopup(mw ? mw->completionPopup() : nullptr);
    e->setHeaderCompletionPopup(mw ? mw->headerCompletionPopup() : nullptr);

    connect(e, &Editor::breakpointAdded, this, &EditorManager::onBreakpointAdded);
    connect(e, &Editor::breakpointRemoved, this, &EditorManager::onBreakpointRemoved);
    connect(e, &Editor::breakpointsCleared, this, &EditorManager::onBreakpointsCleared);
    connect(e, &Editor::fileSaving, this, &EditorManager::onFileSaving);
    connect(e, &Editor::fileSaved, this, &EditorManager::onFileSaved);
    connect(e, &Editor::fileSaveAsed, this, &EditorManager::onFileSaveAsed);
    connect(e, &Editor::fileRenamed, this, &EditorManager::onFileRenamed);
    connectStructuralSignals(e);
    connect(e, &Editor::statusChanged, this, &EditorManager::onEditorStatusChanged);
    connect(e, &Editor::fontSizeChangedByWheel, this, &EditorManager::onEditorFontSizeChangedByWheel);
    connect(e, &Editor::fileEncodingChanged, this, &EditorManager::onEditorFileEncodingChanged);
    connect(e, &Editor::editorEncodingChanged, this, &EditorManager::onEditorEncodingChanged);
    connect(e, &Editor::fileTypeChanged, this, &EditorManager::onEditorFileTypeChanged);

    if (mw) {
        connect(e, &Editor::syntaxCheckRequested, mw, &MainWindow::checkSyntaxInBack);
        connect(e, &Editor::parseTodoRequested, mw->todoParser().get(), &TodoParser::parseFile);
        connect(e, &Editor::fileEncodingChanged, mw, &MainWindow::updateForEncodingInfo);
        connect(e, &Editor::editorEncodingChanged, mw, &MainWindow::updateForEncodingInfo);
        connect(e, &Editor::newlineTypeChanged, mw, [mw, guard = QPointer<Editor>(e)]() {
            if (guard)
                mw->updateForLineEndingInfo(guard);
        });
        connect(e, &Editor::indentStyleChanged, mw, [mw, guard = QPointer<Editor>(e)]() {
            if (guard)
                mw->updateForIndentInfo(guard);
        });
        connect(e, &Editor::focusInOccured, mw, &MainWindow::refreshInfosForEditor);
        connect(e, &Editor::closeOccured, mw, &MainWindow::removeInfosForEditor);
        connect(e, &Editor::hideOccured, mw, &MainWindow::removeInfosForEditor);
        connect(e, &QWidget::customContextMenuRequested, mw, &MainWindow::onEditorContextMenu);
        connect(e, &Editor::openFileRequested, mw, &MainWindow::openFileWithContext);
        e->setSymbolUsageManager(mw->symbolUsageManager());
        connect(e, &Editor::symbolChoosed, mw->symbolUsageManager(), &SymbolUsageManager::updateUsage);
    }

    parentPageControl->addTab(e, e->caption());
    e->setCppParser(createParserForEditor(e));
    connect(e, &Editor::showOccured, this, &EditorManager::onEditorShown);
    updateEditorTabCaption(e);
    updateLayout();
    if (e->isVisible())
        onEditorShown(e);
    return e;
}

Editor* EditorManager::openFile(QString filename, bool activate, FileType fileType,
                                const QString& contextFile,
                                const QByteArray& encoding, QTabWidget* page)
{
    QFileInfo info = QFileInfo(filename);
    if (info.isDir())
        return nullptr;
    if (info.isAbsolute())
        filename = info.absoluteFilePath();

    Editor* editor = getOpenedEditor(filename);
    if (editor != nullptr) {
        ParserLanguage oldLanguage = editor->calcParserLanguage();
        editor->setContextFile(contextFile, false);
        if (fileType != FileType::None)
            editor->setFileType(fileType, false);
        editor->setCppParser(createParserForEditor(editor));
        if (oldLanguage != editor->calcParserLanguage())
            editor->refreshAnalysis();
        if (activate)
            activeEditor(editor, true);
        return editor;
    }
    if (!fileExists(filename))
        return nullptr;
    try {
        Editor* oldEditor = nullptr;
        if (pageCount() == 1) {
            oldEditor = getEditor(0);
            if (!oldEditor->isNew() || oldEditor->modified())
                oldEditor = nullptr;
        }
        std::shared_ptr<Project> project = pMainWindow ? pMainWindow->project() : nullptr;
        PProjectUnit unit;
        if (project)
            unit = project->findUnit(filename);
        bool inProject = (project && unit);
        QByteArray resolvedEncoding = encoding;
        if (resolvedEncoding.isEmpty())
            resolvedEncoding = unit ? unit->encoding() :
                    (pSettings->editor().autoDetectFileEncoding()
                     ? QByteArray(ENCODING_AUTO_DETECT)
                     : pSettings->editor().defaultEncoding());
        if (inProject && resolvedEncoding == ENCODING_PROJECT)
            resolvedEncoding = project->options().encoding;
        editor = newEditor(filename, resolvedEncoding, fileType, contextFile, false, page);
        if (activate)
            activeEditor(editor, true);
        if (pageCount() > 1 && oldEditor)
            closeEditor(oldEditor);
        return editor;
    } catch (FileError e) {
        QMessageBox::critical(mPanel, tr("Error"), e.reason());
    }
    return nullptr;
}

void EditorManager::openFiles(const QStringList &files)
{
    QList<EditorOpenRequest> requests;
    for (const QString &file : files) {
        EditorOpenRequest req;
        req.filename = file;
        requests.append(req);
    }
    if (!requests.isEmpty())
        requests.last().focused = true;
    openFiles(requests);
}

void EditorManager::openFiles(const QList<EditorOpenRequest> &requests,
                              bool restoreSplitVisibleTabs)
{
    Editor *preferred = nullptr;
    Editor *lastOpened = nullptr;
    beginUpdate();
    auto end = finally([this, restoreSplitVisibleTabs, &preferred, &lastOpened] {
        endUpdate();
        if (!restoreSplitVisibleTabs) {
            Editor *active = preferred ? preferred : (lastOpened ? lastOpened : getEditor());
            if (active) {
                active->refreshAnalysis();
                activeEditor(active, true);
            }
            return;
        }
        Editor *focus = preferred ? preferred : getEditor();
        QVector<Editor*> currentTabs;
        for (QTabWidget *page : {mLeftPageWidget, mRightPageWidget}) {
            Editor *e = getEditor(-1, page);
            if (e && !currentTabs.contains(e))
                currentTabs.append(e);
        }
        if (focus && !currentTabs.contains(focus))
            currentTabs.append(focus);
        for (Editor *e : currentTabs)
            e->reparse();
        if (focus) {
            focus->checkSyntaxInBack();
            focus->reparseTodo();
        }
    });
    for (const EditorOpenRequest &req : requests) {
        Editor *editor = getOpenedEditor(req.filename);
        if (!editor)
            editor = openFile(req.filename, false, req.fileType, req.contextFile,
                              req.encoding, req.page);
        if (!editor)
            continue;
        lastOpened = editor;
        if (req.readOnly >= 0 && editor->readOnly() != (req.readOnly != 0))
            editor->setReadOnly(req.readOnly != 0);
        if (req.applyLayout) {
            editor->setCaretPos(editor->ensureCharPosValid(QSynedit::CharPos{req.caretX, req.caretY}));
            if (req.wordWrap >= 0)
                editor->setWordWrap(req.wordWrap != 0);
            editor->setTopLineSegment(req.topLine, req.topSegment);
            editor->setLeftPos(req.left);
        }
        if (req.focused)
            preferred = editor;
    }
    Editor *target = preferred ? preferred : lastOpened;
    if (target)
        activeEditor(target, true);
}

QTabWidget*  EditorManager::getNewEditorPageControl() const {
    return getFocusedPageControl();
}

QTabWidget* EditorManager::getFocusedPageControl() const {
    switch(mLayout) {
    case LayoutShowType::lstLeft:
        return mLeftPageWidget;
    case LayoutShowType::lstRight:
        return mRightPageWidget;
    case LayoutShowType::lstBoth: {
        Editor* rightEditor = dynamic_cast<Editor*>(mRightPageWidget->currentWidget());
        if (!rightEditor)
            return mLeftPageWidget;
        if (rightEditor->hasFocus())
            return mRightPageWidget;
        Editor *leftEditor = dynamic_cast<Editor*>(mLeftPageWidget->currentWidget());
        if (!leftEditor)
            return mRightPageWidget;
        if (leftEditor->hasFocus())
            return mLeftPageWidget;
        if (rightEditor->lastFocusOutTime() > leftEditor->lastFocusOutTime())
            return mRightPageWidget;
        return mLeftPageWidget;
    }
    default:
        return nullptr;
    }
}

void EditorManager::showLayout(LayoutShowType layout)
{
    if (layout == mLayout)
        return;
    mLayout = layout;
    // Apply widths if layout does not change
    switch(mLayout) {
    case LayoutShowType::lstLeft:
        mLeftPageWidget->setVisible(true);
        mRightPageWidget->setVisible(false);
        break;
    case LayoutShowType::lstRight:
        mLeftPageWidget->setVisible(false);
        mRightPageWidget->setVisible(true);
        break;
    case LayoutShowType::lstBoth:
        mLeftPageWidget->setVisible(true);
        mRightPageWidget->setVisible(true);
        {
            QList<int> sizes=mSplitter->sizes();
            int total = sizes[0]+sizes[1];
            sizes[0] = total / 2;
            sizes[1] = total - sizes[0];
            mSplitter->setSizes(sizes);
        }
        break;
    }
}

void EditorManager::doRemoveEditor(Editor *e)
{
    QTabWidget* parentPage=findPageControlForEditor(e);
    if (parentPage) {
        int index = parentPage->indexOf(e);
        parentPage->removeTab(index);
    }
    // hand the structural-change wiring over to the surviving peer view
    Editor *peer = peerOf(e);
    auto doc = e->document();
    if (mStructuralWired.value(doc.get()) == e) {
        mStructuralWired.remove(doc.get());
        if (peer) {
            connectStructuralSignals(peer);
            mStructuralWired[doc.get()] = peer;
        }
    }
    // keep the watch while another view of the same file is still open
    if (!getOpenedEditor(e->filename()))
        pMainWindow->fileSystemWatcher()->removePath(e->filename());
    pMainWindow->caretList().removeEditor(e);
    pMainWindow->updateCaretActions();
    e->setParent(nullptr);
    delete e;
}

void EditorManager::connectStructuralSignals(Editor *e)
{
    connect(e, &Editor::linesDeleted, this, &EditorManager::onEditorLinesRemoved, Qt::UniqueConnection);
    connect(e, &Editor::linesInserted, this, &EditorManager::onEditorLinesInserted, Qt::UniqueConnection);
    connect(e, &Editor::lineMoved, this, &EditorManager::onEditorLineMoved, Qt::UniqueConnection);
}

void EditorManager::disconnectStructuralSignals(Editor *e)
{
    disconnect(e, &Editor::linesDeleted, this, &EditorManager::onEditorLinesRemoved);
    disconnect(e, &Editor::linesInserted, this, &EditorManager::onEditorLinesInserted);
    disconnect(e, &Editor::lineMoved, this, &EditorManager::onEditorLineMoved);
}

Editor* EditorManager::peerOf(const Editor *editor) const
{
    if (!editor)
        return nullptr;
    QTabWidget *sourcePage = findPageControlForEditor(const_cast<Editor*>(editor));
    QTabWidget *pages[2] = {mLeftPageWidget, mRightPageWidget};
    for (QTabWidget *page : pages) {
        if (page == sourcePage)
            continue;
        for (int i=0;i<page->count();i++) {
            Editor *e = static_cast<Editor*>(page->widget(i));
            if (e != editor && e->document() == editor->document())
                return e;
        }
    }
    return nullptr;
}

bool EditorManager::isProjectFile(const Editor *e) const
{
    if (!e || !findPageControlForEditor(const_cast<Editor*>(e)))
        return false;
    if (!pMainWindow)
        return false;
    auto project = pMainWindow->project();
    return project && project->inProject(e->filename());
}

Editor* EditorManager::splitEditor(Editor *editor)
{
    if (!editor || peerOf(editor))
        return nullptr;
    QMutexLocker locker(&mMutex);
    QTabWidget *sourcePage = findPageControlForEditor(editor);
    QTabWidget *targetPage = (sourcePage == mLeftPageWidget)
            ? mRightPageWidget : mLeftPageWidget;
    Editor *e = newEditor(editor->filename(), editor->editorEncoding(),
                          editor->fileType(), editor->contextFile(),
                          true, targetPage);
    e->setIsNew(editor->isNew());
    e->setWordWrap(editor->wordWrap());
    // attach to the shared document instead of loading the file again:
    // unsaved modifications, undo/redo history and syntax states carry over
    e->setDocument(editor->document());
    e->setCppParser(editor->parser());
    e->setAutoBackupEnabled(false);
    e->applyColorScheme(pSettings->editor().colorScheme());
    e->resetBookmarks(pMainWindow->bookmarkModel());
    e->resetBreakpoints(pMainWindow->debugger()->breakpointModel().get());
    // structural-change handling must run only once per shared document:
    // the existing view keeps the wiring
    mStructuralWired[editor->document().get()] = editor;
    disconnectStructuralSignals(e);
    updateLayout();
    activeEditor(e, true);
    return e;
}

#ifdef ENABLE_SDCC
CompilerType EditorManager::getCompilerTypeForEditor(const Editor *e) const
{
    if (e) {
        PCompilerSet pSet;
        if (e->inProject() && pMainWindow->project()) {
            pSet = pSettings->compilerSets().getSet(pMainWindow->project()->options().compilerSet);
        } else if (!e->inProject()) {
            pSet = pSettings->compilerSets().defaultSet();
        }
        if (pSet)
            return pSet->compilerType();
    }
    return CompilerType::Unknown;
}
#endif

void EditorManager::updateEditorTabCaption(Editor* e)
{
    QTabWidget *parentWidget = mLeftPageWidget;
    int index = mLeftPageWidget->indexOf(e);
    if (index==-1) {
        index = mRightPageWidget->indexOf(e);
        parentWidget = mRightPageWidget;
    }
    if (index==-1)
        return;
    parentWidget->setTabText(index,e->caption());
    QStringList toolTip{e->filename()};
    if (!e->contextFile().isEmpty() && e->contextFile() != e->filename())
        toolTip.append(tr("Context: %1").arg(e->contextFile()));
    parentWidget->setTabToolTip(index, toolTip.join('\n'));
}

void EditorManager::onBreakpointAdded(const Editor *e, int line)
{
    pMainWindow->debugger()->addBreakpoint(line,e->filename(),e->inProject());
}

void EditorManager::onBreakpointRemoved(const Editor *e, int line)
{
    pMainWindow->debugger()->removeBreakpoint(line,e->filename(), e->inProject());
}

void EditorManager::onBreakpointsCleared(const Editor *e)
{
    pMainWindow->debugger()->deleteBreakpoints(e->filename(), e->inProject());
}

void EditorManager::reparseEditor(Editor *editor)
{
    if (!editor)
        return;
    if (pMainWindow && (pMainWindow->isClosingAll() || pMainWindow->isQuitting()))
        return;
    editor->reparse();
}

void EditorManager::onEditorShown(Editor *e)
{
    Q_ASSERT(e!=nullptr);
    if (!pMainWindow || (!pMainWindow->isClosingAll() && !pMainWindow->isQuitting()
                         && (!e->inProject() || !pMainWindow->closingProject()))) {
        e->refreshAnalysis();
    }
    if (pMainWindow) {
        if (pMainWindow->debugger())
            pMainWindow->debugger()->setIsForProject(e->inProject());
        if (pMainWindow->bookmarkModel())
            pMainWindow->bookmarkModel()->setIsForProject(e->inProject());
        if (pMainWindow->todoModel())
            pMainWindow->todoModel()->setIsForProject(e->inProject());
        if (e->inProject() && !pMainWindow->closingProject()) {
            pMainWindow->setProjectCurrentFile(e->filename());
        }
    }
}

void EditorManager::onFileSaving(Editor *e, const QString &filename)
{
    Q_UNUSED(e);
    Q_UNUSED(filename);
}

void EditorManager::onFileSaved(Editor *e, const QString &filename)
{
    pMainWindow->onFileSaved(filename, e->inProject());
}

void EditorManager::onFileRenamed(Editor *e, const QString &oldFilename, const QString &newFilename)
{
    pMainWindow->getOJProblemSetModel()->updateProblemAnswerFilename(oldFilename, newFilename);
    if (!e->inProject()) {
        pMainWindow->bookmarkModel()->renameBookmarkFile(oldFilename,newFilename,false);
        pMainWindow->debugger()->breakpointModel()->renameBreakpointFilenames(oldFilename,newFilename,false);
    }
    if (Editor *peer = peerOf(e)) {
        peer->setFilename(newFilename);
        peer->setIsNew(e->isNew());
        updateEditorTabCaption(peer);
    }
    updateEditorTabCaption(e);
}

void EditorManager::onFileSaveAsed(Editor *e, const QString &oldFilename, const QString &newFilename)
{
    pMainWindow->getOJProblemSetModel()->updateProblemAnswerFilename(oldFilename, newFilename);
    if (!e->inProject()) {
        pMainWindow->bookmarkModel()->renameBookmarkFile(oldFilename,newFilename,false);
        pMainWindow->debugger()->breakpointModel()->renameBreakpointFilenames(oldFilename,newFilename,false);
    }
    if (Editor *peer = peerOf(e)) {
        peer->setFilename(newFilename);
        peer->setIsNew(e->isNew());
        updateEditorTabCaption(peer);
    }
}

void EditorManager::onFileSaveError(Editor *e, const QString& filename, const QString& reason)
{
    Q_UNUSED(e);
    Q_UNUSED(reason);
    Q_UNUSED(filename);
}

void EditorManager::onEditorLinesInserted(int startLine, int count)
{
    Editor * e = static_cast<Editor *>(sender());
    pMainWindow->caretList().onLinesInserted(e,startLine,count);
    pMainWindow->debugger()->breakpointModel()->onFileInsertLines(e->filename(), startLine,count, e->inProject());
    pMainWindow->bookmarkModel()->onFileInsertLines(e->filename(), startLine,count, e->inProject());
    e->resetBreakpoints(pMainWindow->debugger()->breakpointModel().get());
    e->resetBookmarks(pMainWindow->bookmarkModel());
    if (Editor *peer = peerOf(e)) {
        pMainWindow->caretList().onLinesInserted(peer,startLine,count);
        peer->resetBreakpoints(pMainWindow->debugger()->breakpointModel().get());
        peer->resetBookmarks(pMainWindow->bookmarkModel());
    }
}

void EditorManager::onEditorLinesRemoved(int startLine, int count)
{
    Editor * e = static_cast<Editor *>(sender());
    pMainWindow->caretList().onLinesDeleted(e,startLine,count);
    pMainWindow->debugger()->breakpointModel()->onFileDeleteLines(e->filename(),startLine,count,e->inProject());
    pMainWindow->bookmarkModel()->onFileDeleteLines(e->filename(),startLine,count,e->inProject());
    e->resetBreakpoints(pMainWindow->debugger()->breakpointModel().get());
    e->resetBookmarks(pMainWindow->bookmarkModel());
    if (Editor *peer = peerOf(e)) {
        pMainWindow->caretList().onLinesDeleted(peer,startLine,count);
        peer->resetBreakpoints(pMainWindow->debugger()->breakpointModel().get());
        peer->resetBookmarks(pMainWindow->bookmarkModel());
    }
}

void EditorManager::onEditorLineMoved(int fromLine, int toLine)
{
    Editor * e = static_cast<Editor *>(sender());
    pMainWindow->caretList().onLinesMoved(e, fromLine, toLine);
    pMainWindow->debugger()->breakpointModel()->onFileLineMoved(e->filename(),fromLine,toLine,e->inProject());
    pMainWindow->bookmarkModel()->onFileDeleteLines(e->filename(),fromLine,toLine,e->inProject());

    e->resetBreakpoints(pMainWindow->debugger()->breakpointModel().get());
    e->resetBookmarks(pMainWindow->bookmarkModel());
    if (Editor *peer = peerOf(e)) {
        pMainWindow->caretList().onLinesMoved(peer, fromLine, toLine);
        peer->resetBreakpoints(pMainWindow->debugger()->breakpointModel().get());
        peer->resetBookmarks(pMainWindow->bookmarkModel());
    }
}

void EditorManager::onEditorStatusChanged(QSynedit::StatusChanges changes)
{
    Editor *e = static_cast<Editor *>(sender());
    // Per-view state follows the sender even when it is not active.
    if (changes.testFlag(QSynedit::StatusChange::ModifyChanged)
            || changes.testFlag(QSynedit::StatusChange::ReadOnlyChanged)
            || changes.testFlag(QSynedit::StatusChange::Custom0)) {
        updateEditorTabCaption(e);
    }
    // Global UI reflects only the active view. Shared-document edits notify
    // every view, and a later notification from an inactive view must not
    // overwrite the active view's menu/status state.
    if (e != getEditor())
        return;
    if (changes.testFlag(QSynedit::StatusChange::CaretX)
            || changes.testFlag(QSynedit::StatusChange::CaretY)) {
        pMainWindow->updateStatusbarForLineCol(e);
    }
    if (changes.testFlag(QSynedit::StatusChange::InsertMode) || changes.testFlag(QSynedit::StatusChange::ReadOnlyChanged)) {
        pMainWindow->updateForStatusbarModeInfo(e);
    }
    if (changes.testFlag(QSynedit::StatusChange::ModifyChanged)
        || changes.testFlag(QSynedit::StatusChange::Modified)
        || changes.testFlag(QSynedit::StatusChange::Selection)
        || changes.testFlag(QSynedit::StatusChange::ReadOnlyChanged)
            || changes.testFlag(QSynedit::StatusChange::Custom0)) {
        pMainWindow->updateEditorActions(e);
    }

    if (changes.testFlag(QSynedit::StatusChange::CaretY)) {
        pMainWindow->caretList().addCaret(e,e->caretLine(),e->caretCh());
        pMainWindow->updateCaretActions();
    }
}

void EditorManager::onEditorFontSizeChangedByWheel(int newSize)
{
    pSettings->editor().setFontSize(newSize);
    pSettings->editor().save();
    pMainWindow->updateEditorSettings();
}

void EditorManager::onEditorFileEncodingChanged(Editor *e)
{
    if (pMainWindow->project()) {
        PProjectUnit unit = pMainWindow->project()->findUnit(e);
        if (unit) {
            unit->setRealEncoding(e->fileEncoding());
        }
    }
    if (Editor *peer = peerOf(e))
        peer->syncEncoding(e->editorEncoding(), e->fileEncoding());
}

void EditorManager::onEditorEncodingChanged(Editor *e)
{
    if (Editor *peer = peerOf(e))
        peer->syncEncoding(e->editorEncoding(), e->fileEncoding());
}

void EditorManager::onEditorFileTypeChanged(Editor *e)
{
    if (Editor *peer = peerOf(e))
        peer->syncFileTypeFromPeer(e->fileType());
    if (e && findPageControlForEditor(e))
        e->setCppParser(createParserForEditor(e));
}

void EditorManager::updateParserForEditor(Editor *e)
{
    if (!e)
        return;
    PCppParser newParser = createParserForEditor(e);
    if (newParser != e->parser()) {
        e->setCppParser(newParser);
        e->reparse();
    }
}

QTabWidget *EditorManager::rightPageWidget() const
{
    return mRightPageWidget;
}

PCppParser EditorManager::sharedParser(QHash<ParserLanguage,std::weak_ptr<CppParser>> & sharedParsers, ParserLanguage language)
{
    PCppParser parser;
    if (sharedParsers.contains(language)) {
        parser=sharedParsers[language].lock();
    }
    if (!parser) {
        parser = std::make_shared<CppParser>();
        parser->setSharedByFiles(true);
        parser->setLanguage(language);
        parser->setOnGetFileStream(
                    std::bind(
                        &EditorManager::getContentFromOpenedEditor,this,
                        std::placeholders::_1, std::placeholders::_2, std::placeholders::_3),
                    std::bind(&EditorManager::getVersionOfOpenedEditor,
                              this, std::placeholders::_1));
        reconfigureCppParser(parser, {});
        sharedParsers.insert(language,parser);
    }
    return parser;
}


PCppParser EditorManager::sharedParser(ParserLanguage language, const QTabWidget *widget)
{
    if (widget == mLeftPageWidget)
        return sharedParser(mSharedParsersForLeft, language);
    else if (widget == mRightPageWidget)
        return sharedParser(mSharedParsersForRight, language);
    else
        return sharedParser(mSharedParsers, language);
}

void EditorManager::refreshNonProjectParsers()
{
    std::shared_ptr<Project> project = pMainWindow ? pMainWindow->project() : nullptr;
    PCppParser projectParser = project ? project->cppParser() : PCppParser();
    QSet<const CppParser *> resetSet;
    QVector<PCppParser> toReset;
    auto collectReset = [&](const PCppParser &p) {
        if (!p || (projectParser && p == projectParser) || resetSet.contains(p.get()))
            return;
        resetSet.insert(p.get());
        toReset.append(p);
    };
    for (auto *map : {&mSharedParsers, &mSharedParsersForLeft, &mSharedParsersForRight}) {
        for (auto it = map->constBegin(); it != map->constEnd(); ++it)
            collectReset(it.value().lock());
    }
    for (int i = 0; i < pageCount(); ++i) {
        Editor *e = (*this)[i];
        if (e && !e->inProject())
            collectReset(e->parser());
    }
    for (const PCppParser &p : toReset)
        reconfigureCppParser(p, {});

    for (int i = 0; i < pageCount(); ++i) {
        Editor *e = (*this)[i];
        if (e && !e->inProject())
            e->setCppParser(createParserForEditor(e));
    }

    QSet<const CppParser *> reparsed;
    for (int i = 0; i < pageCount(); ++i) {
        Editor *e = (*this)[i];
        if (!e || !e->isVisible() || e->inProject())
            continue;
        PCppParser p = e->parser();
        if (!p || reparsed.contains(p.get()))
            continue;
        reparsed.insert(p.get());
        e->reparse();
    }
}


PCppParser EditorManager::createParserForEditor(Editor *editor)
{
    Q_ASSERT(editor!=nullptr);
    Q_ASSERT(editor->syntaxer()!=nullptr);
    if (editor->syntaxer()->language() != QSynedit::ProgrammingLanguage::CPP)
        return nullptr;
    if (pMainWindow && pMainWindow->project() && pMainWindow->project()->inProject(editor)) {
        return pMainWindow->project()->cppParser();
    }
    if (editor->codeCompletionEnabled()) {
        if (!editor->contextFile().isEmpty())  {
            Editor * e = getOpenedEditor(editor->contextFile());
            if (e)
                return e->parser();
        }
        if (pSettings->codeCompletion().shareParser()) {
            return sharedParser(editor->calcParserLanguage(), findPageControlForEditor(editor));
        } else if (editor->syntaxer()->language() == QSynedit::ProgrammingLanguage::CPP) {
            PCppParser parser = std::make_shared<CppParser>();
            parser->setSharedByFiles(false);
            parser->setLanguage(editor->calcParserLanguage());
            parser->setOnGetFileStream(std::bind(&EditorManager::getContentFromOpenedEditor,
                                                 this, std::placeholders::_1,
                                                 std::placeholders::_2, std::placeholders::_3),
                                       std::bind(&EditorManager::getVersionOfOpenedEditor,
                                                 this, std::placeholders::_1));
            reconfigureCppParser(parser, {});
            return parser;
        }
    }
    return nullptr;
}

std::unique_ptr<BaseReformatter> EditorManager::createReformatterForEditor(Editor *)
{
    const QString &astyle = pSettings->environment().AStylePath();
    QStringList args = pSettings->codeFormatter().getArguments();
    return std::make_unique<AStyleReformatter>(astyle,args,
                                               std::bind(&MainWindow::logToolsOutput, pMainWindow, std::placeholders::_1));
}

QTabWidget *EditorManager::leftPageWidget() const
{
    return mLeftPageWidget;
}

Editor* EditorManager::getEditor(int index, QTabWidget* tabsWidget) const {
    QTabWidget* selectedWidget;
    if (tabsWidget == nullptr) {
        selectedWidget = getFocusedPageControl();
    } else {
        selectedWidget = tabsWidget;
    }
    if (!selectedWidget)
        return nullptr;
    if (index == -1) {
        index = selectedWidget->currentIndex();
    }
    if (index<0 || index >= selectedWidget->count()) {
        return nullptr;
    }
    return (Editor*)selectedWidget->widget(index);
}

bool EditorManager::saveEditorForClose(Editor *editor, bool force)
{
    if (force)
        return editor->save(true, false);
    QMessageBox::StandardButton reply = QMessageBox::question(
                editor, QObject::tr("Save"),
                QString(QObject::tr("Save changes to %1?")).arg(editor->filename()),
                QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel);
    if (reply == QMessageBox::Cancel)
        return false;
    if (reply == QMessageBox::Yes)
        return editor->save(false, false);
    editor->setModified(false);
    return true;
}

bool EditorManager::closeEditor(Editor* editor, bool transferFocus, bool force) {
    QMutexLocker locker(&mMutex);
    if (editor == nullptr)
        return false;
    if (force) {
        if (!saveEditorForClose(editor, true))
            return false;
    } else if (editor->modified() && !editor->empty()) {
        if (!saveEditorForClose(editor, false))
            return false;
    }

    beginUpdate();
//    if (transferFocus && (editor->pageControl()->currentWidget()==editor)) {
//        //todo: activate & focus the previous editor
//    }

    if (editor->inProject() && pMainWindow->project()) {
        if (fileExists(pMainWindow->project()->directory())) {
            PProjectUnit unit = pMainWindow->project()->findUnit(editor);
            pMainWindow->project()->closeUnit(unit);
        }
    } else {
        editor->setCppParser(nullptr);
        if (!editor->isNew()) {
            // record the editor layout so reopening from the recent-files
            // menu restores caret/scroll/wrap state
            VisitRecord record;
            record.filename = editor->filename();
            record.caretX = editor->caretCh();
            record.caretY = editor->caretLine();
            record.topLine = editor->topLine();
            record.topSegment = editor->topSegment();
            record.left = editor->leftPos();
            record.wordWrap = editor->wordWrap();
            if (pMainWindow->visitHistoryManager()->addFile(record)) {
                pMainWindow->rebuildOpenedFileHisotryMenu();
            }
        }
        if (!peerOf(editor))
            editor->clearBreakpoints();
        doRemoveEditor(editor);
    }
    updateLayout();
    if (!force && transferFocus) {
        editor = getEditor();
        if (editor) {
            activeEditor(editor,true);
        }
    }
    if (!force) {
        editor = getEditor();
        if (!editor)
            pMainWindow->updateClassBrowserForEditor(nullptr);
    }
    emit editorClosed();
    endUpdate();
    reparseEditor(getEditor());
    return true;
}

bool EditorManager::swapEditor(Editor *editor)
{
    QMutexLocker locker(&mMutex);
    Q_ASSERT(editor!=nullptr);
    beginUpdate();
    auto action = finally([this](){
        endUpdate();
    });
    //remember old index
    QTabWidget* fromPageControl = findPageControlForEditor(editor);
    QTabWidget *targetPage = (fromPageControl == mLeftPageWidget)
            ? mRightPageWidget : mLeftPageWidget;
    // keep the invariant that peer views never live in the same panel
    Editor *peer = peerOf(editor);
    if (peer && findPageControlForEditor(peer) == targetPage)
        return false;
    if (!editor->inProject() && pSettings->codeCompletion().shareParser()) {
        // setCppParser would invalidate file
        editor->setCppParser(nullptr);
    }
    if (fromPageControl == mLeftPageWidget) {
        mLeftPageWidget->removeTab(mLeftPageWidget->indexOf(editor));
        mRightPageWidget->addTab(editor, editor->caption());
        updateEditorTabCaption(editor);
    } else {
        mRightPageWidget->removeTab(mRightPageWidget->indexOf(editor));
        mLeftPageWidget->addTab(editor, editor->caption());
        updateEditorTabCaption(editor);
    }
    if (!editor->inProject() && pSettings->codeCompletion().shareParser()) {
        editor->setCppParser(createParserForEditor(editor));
        editor->reparse();
    }
    updateLayout();
    activeEditor(editor, true);
    return true;
}

void EditorManager::saveAll()
{
    for (int i=0;i<pageCount();i++) {
        Editor * e= (*this)[i];
        if (e->modified())
            e->save();
    }
}

void EditorManager::resetAutoSaveTimer()
{
    Q_ASSERT(mAutoSaveSettings);
    if (!mAutoSaveSettings)
        return;
    if (mAutoSaveSettings->enableAutoSave()) {
        mAutoSaveTimer.stop();
        //minute to milliseconds
        mAutoSaveTimer.start(mAutoSaveSettings->autoSaveInterval()*60*1000);
        onAutoSaveTimeout();
    } else {
        mAutoSaveTimer.stop();
    }
}

void EditorManager::setAutoSaveEnvironment(EditorSettings *settings,
                                           AutoSaveCondition allowed,
                                           AutoSaveCondition hasProject,
                                           AutoSaveClock now)
{
    mAutoSaveSettings = settings;
    mAutoSaveAllowed = allowed;
    mAutoSaveHasProject = hasProject;
    mAutoSaveNow = now;
}

void EditorManager::doAutoSave(Editor *e)
{
    if (!e || !e->canAutoSave())
        return;
    QString filename = e->filename();
    try {
        QFileInfo fileInfo(filename);
        QDir parent = fileInfo.absoluteDir();
        QString baseName = fileInfo.completeBaseName();
        QString suffix = fileInfo.suffix();
        switch(mAutoSaveSettings->autoSaveStrategy()) {
        case assOverwrite:
            e->save();
            return;
        case assAppendUnixTimestamp:
            filename = parent.filePath(
                        QString("%1.%2.%3")
                        .arg(baseName)
                        .arg(mAutoSaveNow().toSecsSinceEpoch())
                        .arg(suffix));
            break;
        case assAppendFormatedTimeStamp: {
            QDateTime time = mAutoSaveNow();
            filename = parent.filePath(
                        QString("%1.%2.%3")
                        .arg(baseName,
                             time.toString("yyyy.MM.dd.hh.mm.ss"),
                             suffix));
        }
        }
        if (e->isNew()) {
            e->saveAs();
        } else {
            e->saveFile(filename);
            e->setCanAutoSave(false);
        }
    } catch (FileError& error) {
        emit autoSaveError(e, filename, error.reason());
    }
}

void EditorManager::onAutoSaveTimeout()
{
    Q_ASSERT(mAutoSaveSettings);
    if (!mAutoSaveSettings || !mAutoSaveAllowed())
        return;
    if (!mAutoSaveSettings->enableAutoSave())
        return;
    mAutoSaveTimer.stop();
    {
        auto action=finally([this]{
            mAutoSaveTimer.start(mAutoSaveSettings->autoSaveInterval()*60*1000);
        });
        int updateCount = 0;
        switch (mAutoSaveSettings->autoSaveTarget()) {
        case astCurrentFile: {
            Editor *e = getEditor();
            doAutoSave(e);
            updateCount++;
        }
            break;
        case astAllOpennedFiles:
            for (int i=0;i<pageCount();i++) {
                Editor *e = (*this)[i];
                doAutoSave(e);
                updateCount++;
            }
            break;
        case astAllProjectFiles:
            if (!mAutoSaveHasProject())
                return;
            for (int i=0;i<pageCount();i++) {
                Editor *e = (*this)[i];
                if (!e->inProject())
                    continue;
                doAutoSave(e);
                updateCount++;
            }
            //todo: auto save project files
            break;
        }
        emit autoSaveFinished(updateCount);
    }
}

bool EditorManager::saveAllForClose(bool force)
{
    for (int i = 0; i < pageCount(); ++i) {
        Editor *editor = (*this)[i];
        if (editor->modified() && !saveEditorForClose(editor, force))
            return false;
    }
    return true;
}

bool EditorManager::saveAllForProject()
{
    for (int i=0;i<pageCount();i++) {
        Editor * e= (*this)[i];
        if (e->modified() && e->inProject()) {
            if (!e->save())
                return false;
        }
    }
    return true;
}

bool EditorManager::projectEditorsModified()
{
    for (int i=0;i<pageCount();i++) {
        Editor * e= (*this)[i];
        if (e->modified() && e->inProject()) {
            return true;
        }
    }
    return false;
}

void EditorManager::clearProjectEditorsModified()
{
    for (int i=0;i<pageCount();i++) {
        Editor * e= (*this)[i];
        if (e->inProject()) {
            e->setModified(false);
        }
    }
}

void EditorManager::beginUpdate() {
    if (mUpdateCount==0) {
        if (mPanel)
            mPanel->setUpdatesEnabled(false);
        for (int i = 0; i < pageCount(); ++i) {
            Editor *e = (*this)[i];
            if (e) {
                mSavedAutoReparseStates.insert(e, e->autoReparseEnabled());
                e->setAutoReparseEnabled(false);
            }
        }
    }
    mUpdateCount++;
}

void EditorManager::endUpdate() {
    mUpdateCount--;
    if (mUpdateCount==0) {
        for (auto it = mSavedAutoReparseStates.constBegin(); it != mSavedAutoReparseStates.constEnd(); ++it) {
            if (it.key() && findPageControlForEditor(it.key()))
                it.key()->setAutoReparseEnabled(it.value());
        }
        mSavedAutoReparseStates.clear();
        if (mPanel) {
            mPanel->setUpdatesEnabled(true);
            mPanel->update();
        }
    }
}

void EditorManager::applySettings()
{
    for (int i=0;i<mLeftPageWidget->count();i++) {
        Editor* e = static_cast<Editor*>(mLeftPageWidget->widget(i));
        e->applySettings();
    }
    for (int i=0;i<mRightPageWidget->count();i++) {
        Editor* e = static_cast<Editor*>(mRightPageWidget->widget(i));
        e->applySettings();
    }
}

void EditorManager::applyColorSchemes(const QString& name)
{
    for (int i=0;i<mLeftPageWidget->count();i++) {
        Editor* e = static_cast<Editor*>(mLeftPageWidget->widget(i));
        e->applyColorScheme(name);
    }
    for (int i=0;i<mRightPageWidget->count();i++) {
        Editor* e = static_cast<Editor*>(mRightPageWidget->widget(i));
        e->applyColorScheme(name);
    }
}

bool EditorManager::isFileOpened(const QString &fullfilepath) const
{
    QFileInfo fileInfo(fullfilepath);
    QString filename = fileInfo.absoluteFilePath();
    for (int i=0;i<mLeftPageWidget->count();i++) {
        Editor* e = static_cast<Editor*>(mLeftPageWidget->widget(i));
        if (e->filename().compare(filename)==0 || e->filename().compare(fullfilepath)==0)
            return true;
    }
    for (int i=0;i<mRightPageWidget->count();i++) {
        Editor* e = static_cast<Editor*>(mRightPageWidget->widget(i));
        if (e->filename().compare(filename)==0 || e->filename().compare(fullfilepath)==0)
            return true;
    }
    return false;
}

bool EditorManager::hasFilename(const QString &filename) const
{
    for (int i=0;i<mLeftPageWidget->count();i++) {
        Editor* e = static_cast<Editor*>(mLeftPageWidget->widget(i));
        QFileInfo fileInfo(e->filename());
        QString name = fileInfo.fileName();
        if (name.compare(filename, PATH_SENSITIVITY)==0 )
            return true;
    }
    for (int i=0;i<mRightPageWidget->count();i++) {
        Editor* e = static_cast<Editor*>(mRightPageWidget->widget(i));
        QFileInfo fileInfo(e->filename());
        QString name = fileInfo.fileName();
        if (name.compare(filename, PATH_SENSITIVITY)==0 )
            return true;
    }
    return false;
}

int EditorManager::pageCount() const
{
    return mLeftPageWidget->count()+mRightPageWidget->count();
}

void EditorManager::selectNextPage()
{
    QTabWidget * pageControl = getFocusedPageControl();
    if (pageControl && pageControl->count()>0) {
        pageControl->setCurrentIndex(
                    (pageControl->currentIndex()+1) % pageControl->count()
                    );
    }
}

void EditorManager::selectPreviousPage()
{
    QTabWidget * pageControl = getFocusedPageControl();
    if (pageControl && pageControl->count()>0) {
        pageControl->setCurrentIndex(
                    (pageControl->currentIndex()+pageControl->count()-1) % pageControl->count()
                    );
    }
}

void EditorManager::showActiveEditorCaret()
{
    Editor *editor = getEditor();
    if (editor)
        editor->showCaret();
}

void EditorManager::activeEditor(Editor *e, bool focus)
{
    if (e==nullptr)
        return;
    QTabWidget * pageControl = findPageControlForEditor(e);
    if (pageControl!=nullptr) {
        pageControl->setCurrentWidget(e);
        if (focus)
            e->setFocus();
    }
}

void EditorManager::activeEditorAndSetCaret(Editor *e, QSynedit::CharPos pos)
{
    if (e) {
        e->setCaretPosition(pos);
        activeEditor(e,true);
    }
}

Editor *EditorManager::operator[](int index)
{
    if (index>=0 && index<mLeftPageWidget->count()) {
        return static_cast<Editor*>(mLeftPageWidget->widget(index));
    }
    index -= mLeftPageWidget->count();
    if (index>=0 && index<mRightPageWidget->count()) {
        return static_cast<Editor*>(mRightPageWidget->widget(index));
    }
    return nullptr;
}

bool EditorManager::closeAll(bool force) {
    if (!saveAllForClose(force))
        return false;
    beginUpdate();
    auto action = finally([this] {
        endUpdate();
        reparseEditor(getEditor());
    });
    while (mLeftPageWidget->count()>0) {
        Editor* e = getEditor(0,mLeftPageWidget);
        if (!closeEditor(e,false,force))
            return false;
    }
    while (mRightPageWidget->count()>0) {
        Editor* e = getEditor(0,mRightPageWidget);
        if (!closeEditor(e,false,force))
            return false;
    }
    return true;
}

bool EditorManager::closeOthers(Editor *editor)
{
    beginUpdate();
    auto action = finally([this] {
        endUpdate();
        reparseEditor(getEditor());
    });
    QList<Editor*> editors;
    for (int i=0;i<mLeftPageWidget->count();i++) {
        editors.append(static_cast<Editor*>(mLeftPageWidget->widget(i)));
    }
    for (int i=0;i<mRightPageWidget->count();i++) {
        editors.append(static_cast<Editor*>(mRightPageWidget->widget(i)));
    }
    for (Editor* e: editors ) {
        if (e!=editor) {
            if (!closeEditor(e,false,false)) {
                return false;
            }
        }
    }
    return true;
}

void EditorManager::forceCloseEditor(Editor *editor)
{
    QMutexLocker locker(&mMutex);
    beginUpdate();
    doRemoveEditor(editor);
    // Force layout update when creating, destroying or moving editors
    updateLayout();
    endUpdate();
    emit editorClosed();
}

Editor* EditorManager::getOpenedEditor(const QString &filename) const
{
    if (filename.isEmpty())
        return nullptr;
    for (int i=0;i<mLeftPageWidget->count();i++) {
        Editor* e = static_cast<Editor*>(mLeftPageWidget->widget(i));
        if (!e)
            continue;
        if (e->filename().compare(filename, PATH_SENSITIVITY)==0) {
            return e;
        }
    }
    for (int i=0;i<mRightPageWidget->count();i++) {
        Editor* e = static_cast<Editor*>(mRightPageWidget->widget(i));
        if (!e)
            continue;
        if (e->filename().compare(filename)==0) {
            return e;
        }
    }
    return nullptr;
}

bool EditorManager::getContentFromOpenedEditor(const QString &filename, QStringList &buffer,
                                               int &version) const
{
    version = 0;
    if(mMutex.tryLock(0)){
        auto action = finally([this](){
            mMutex.unlock();
        });
        if (pMainWindow->isQuitting())
            return false;
        Editor * e= getOpenedEditor(filename);
        if (!e)
            return false;
        buffer = e->content();
        version = e->document()->contentVersion();
        return true;
    } else
        return false;
}

int EditorManager::getVersionOfOpenedEditor(const QString &filename) const
{
    if (!mMutex.tryLock(0))
        return 0;
    auto action = finally([this] {
        mMutex.unlock();
    });
    if (pMainWindow->isQuitting())
        return 0;
    Editor *editor = getOpenedEditor(filename);
    return editor ? editor->document()->contentVersion() : 0;
}

void EditorManager::getVisibleEditors(Editor *&left, Editor *&right) const
{
    switch(mLayout) {
    case LayoutShowType::lstLeft:
        left = getEditor(-1,mLeftPageWidget);
        right = nullptr;
        break;
    case LayoutShowType::lstRight:
        left = nullptr;
        right = getEditor(-1,mRightPageWidget);
        break;
    case LayoutShowType::lstBoth:
        left = getEditor(-1,mLeftPageWidget);
        right = getEditor(-1,mRightPageWidget);
        break;
    }
}

void EditorManager::updateLayout()
{
    if (mRightPageWidget->count() == 0)
        showLayout(LayoutShowType::lstLeft);
    else if (mLeftPageWidget->count() ==0)
        showLayout(LayoutShowType::lstRight);
    else
        showLayout(LayoutShowType::lstBoth);
}

MainWindow *EditorManager::mainWindow()
{
    return pMainWindow;
}

QTabWidget *EditorManager::findPageControlForEditor(Editor *e) const
{
    if (mLeftPageWidget->indexOf(e)!=-1)
        return mLeftPageWidget;
    if (mRightPageWidget->indexOf(e)!=-1)
        return mRightPageWidget;
    return nullptr;
}

void EditorManager::updateEditorBookmarks()
{
    for (int i=0;i<mLeftPageWidget->count();i++) {
        Editor * e = static_cast<Editor*>(mLeftPageWidget->widget(i));
        e->resetBookmarks(pMainWindow->bookmarkModel());
    }
    for (int i=0;i<mRightPageWidget->count();i++) {
        Editor * e = static_cast<Editor*>(mRightPageWidget->widget(i));
        e->resetBookmarks(pMainWindow->bookmarkModel());
    }
}

void EditorManager::updateEditorBreakpoints()
{
    for (int i=0;i<mLeftPageWidget->count();i++) {
        Editor * e = static_cast<Editor*>(mLeftPageWidget->widget(i));
        e->resetBreakpoints(pMainWindow->debugger()->breakpointModel().get());
    }
    for (int i=0;i<mRightPageWidget->count();i++) {
        Editor * e = static_cast<Editor*>(mRightPageWidget->widget(i));
        e->resetBreakpoints(pMainWindow->debugger()->breakpointModel().get());
    }
}

bool EditorManager::debuggerReadyForEvalTip()
{
    return (pMainWindow->debugger()->executing() && !pMainWindow->debugger()->inferiorRunning());
}

bool EditorManager::requestEvalTip(Editor *e, const QString &s)
{
    if (pMainWindow->debugger()->commandRunning())
        return false;
    connect(pMainWindow->debugger(), &Debugger::evalValueReady,
               e, &Editor::onTipEvalValueReady);
    pMainWindow->debugger()->evalExpression(s);
    return true;
}

void EditorManager::onEditorTipEvalValueReady(Editor *e)
{
    disconnect(pMainWindow->debugger(), &Debugger::evalValueReady,
               e, &Editor::onTipEvalValueReady);
}
