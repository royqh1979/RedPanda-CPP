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
#ifndef EDITORMANAGER_H
#define EDITORMANAGER_H

#include <QTabWidget>
#include <QSplitter>
#include <QWidget>
#include <QRecursiveMutex>
#include <QDateTime>
#include <QTimer>
#include <functional>
#include "utils.h"
#include "editor/editor.h"
#include "reformatter/astyleformatter.h"

class MainWindow;
class Project;

struct EditorOpenRequest {
    QString filename;
    QByteArray encoding;
    QTabWidget *page = nullptr;
    FileType fileType = FileType::None;
    QString contextFile;
    int readOnly = -1;
    bool applyLayout = false;
    int caretX = 0;
    int caretY = 0;
    int topLine = 0;
    int topSegment = 0;
    int left = 0;
    int wordWrap = -1;
    bool focused = false;
};
class EditorManager : public QObject
{
    Q_OBJECT
public:
    enum class LayoutShowType{
        lstLeft,
        lstRight,
        lstBoth
    };

    explicit EditorManager(QTabWidget* leftPageWidget,
                        QTabWidget* rightPageWidget,
                        QSplitter* splitter,
                        QWidget* panel, QObject* parent = nullptr);

    Editor* newEditor(const QString& filename, const QByteArray& encoding,
                      FileType fileType, const QString& contextFile,
                     bool newFile,
                     QTabWidget* page=nullptr);

    Editor* openFile(QString filename, bool activate=true, FileType fileType=FileType::None,
                     const QString &contextFile = QString(),
                     const QByteArray &encoding = QByteArray(), QTabWidget *page = nullptr);
    void openFiles(const QStringList &files);
    void openFiles(const QList<EditorOpenRequest> &requests, bool restoreSplitVisibleTabs = false);

    Editor* getEditor(int index=-1, QTabWidget* tabsWidget=nullptr) const;

    // true if the editor is managed (currently in a panel) and its file
    // belongs to the open project; injected into Editor::inProject
    bool isProjectFile(const Editor *e) const;

    bool closeEditor(Editor* editor, bool transferFocus=true, bool force=false);

    bool swapEditor(Editor* editor);
    // create a second, fully peer view of the editor in the other panel,
    // sharing the same QSynedit::Document; returns nullptr if the editor
    // already has a peer view
    Editor* splitEditor(Editor* editor);
    // the other view sharing the editor's document (always lives in the
    // other panel); nullptr if there is none
    Editor* peerOf(const Editor *editor) const;
    void activeEditor(Editor *e, bool focus);
    void activeEditorAndSetCaret(Editor *e, QSynedit::CharPos pos);

    void saveAll();
    bool saveAllForClose(bool force);
    bool saveAllForProject();

    bool projectEditorsModified();
    void clearProjectEditorsModified();

    bool closeAll(bool force = false);
    bool closeOthers(Editor* editor);

    void forceCloseEditor(Editor* editor);

    Editor* getOpenedEditor(const QString &filename) const;

    bool getContentFromOpenedEditor(const QString& filename, QStringList& buffer, int &version) const;
    int getVersionOfOpenedEditor(const QString &filename) const;

    void getVisibleEditors(Editor*& left, Editor*& right) const;
    void updateLayout();

    MainWindow * mainWindow();


    QTabWidget *findPageControlForEditor(Editor *e) const;

    void updateEditorBookmarks();
    void updateEditorBreakpoints();

    bool debuggerReadyForEvalTip();
    bool requestEvalTip(Editor *e, const QString& s);
    void onEditorTipEvalValueReady(Editor *e);

    void beginUpdate();
    void endUpdate();
    void applySettings();
    void applyColorSchemes(const QString& name);
    bool isFileOpened(const QString& fullfilepath) const;
    bool hasFilename(const QString& filename) const;
    int pageCount() const;
    void selectNextPage();
    void selectPreviousPage();
    void showActiveEditorCaret();

    Editor* operator[](int index);

    QTabWidget *leftPageWidget() const;

    QTabWidget *rightPageWidget() const;

    PCppParser sharedParser(ParserLanguage language, const QTabWidget *widget);
    void resetSharedParsers();

    PCppParser createParserForEditor(Editor *editor);

    std::unique_ptr<BaseReformatter> createReformatterForEditor(Editor *);

    using AutoSaveCondition = std::function<bool()>;
    using AutoSaveClock = std::function<QDateTime()>;
    void resetAutoSaveTimer();
    void setAutoSaveEnvironment(EditorSettings *settings,
                                AutoSaveCondition allowed,
                                AutoSaveCondition hasProject,
                                AutoSaveClock now);

signals:
    void editorClosed();
    void editorOpenned();
    void autoSaveFinished(int count);
    void autoSaveError(Editor *editor, const QString &filename, const QString &reason);
private:
    void doAutoSave(Editor *editor);
    PCppParser sharedParser(QHash<ParserLanguage,std::weak_ptr<CppParser>> & sharedParsers, ParserLanguage language);
    void resetSharedParsers(QHash<ParserLanguage,std::weak_ptr<CppParser>> & sharedParsers);

    QTabWidget* getNewEditorPageControl() const;
    QTabWidget* getFocusedPageControl() const;
    void showLayout(LayoutShowType layout);
    bool saveEditorForClose(Editor *editor, bool force);
    void reparseEditor(Editor *editor);
    void doRemoveEditor(Editor* e);
    // breakpoint/bookmark/caret-list shifting must run only once per shared
    // document: exactly one view of a peer pair is connected to the
    // structural-change signals (linesInserted/linesDeleted/lineMoved)
    void connectStructuralSignals(Editor *e);
    void disconnectStructuralSignals(Editor *e);
#ifdef ENABLE_SDCC
    CompilerType getCompilerTypeForEditor(const Editor *e) const;
#endif
private slots:
    void updateEditorTabCaption(Editor* e);
    void onBreakpointAdded(const Editor* e, int line);
    void onBreakpointRemoved(const Editor* e, int line);
    void onBreakpointsCleared(const Editor* e);
    void onEditorShown(Editor *e);
    void onFileSaving(Editor *e, const QString& filename);
    void onFileSaved(Editor *e, const QString& filename);
    void onFileRenamed(Editor *e, const QString &oldFilename, const QString &newFilename);
    void onFileSaveAsed(Editor *e, const QString &oldFilename, const QString &newFilename);
    void onFileSaveError(Editor *e, const QString& filename, const QString& reason);
    void onEditorLinesInserted(int startLine, int count);
    void onEditorLinesRemoved(int startLine, int count);
    void onEditorLineMoved(int fromLine, int toLine);
    void onEditorStatusChanged(QSynedit::StatusChanges changes);
    void onEditorFontSizeChangedByWheel(int newSize);
    void onEditorFileEncodingChanged(Editor *e);
    void onEditorEncodingChanged(Editor *e);
    void onEditorFileTypeChanged(Editor *e);
    void onAutoSaveTimeout();
private:
    friend class TestEditorManagerAutoSave;
    friend class TestEditorManagerReparse;
    LayoutShowType mLayout;
    QTabWidget *mLeftPageWidget;
    QTabWidget *mRightPageWidget;
    QSplitter *mSplitter;
    QWidget *mPanel;
    int mUpdateCount;
    QHash<Editor *, bool> mSavedAutoReparseStates;
    QHash<const QSynedit::Document*, Editor*> mStructuralWired;
    QHash<ParserLanguage,std::weak_ptr<CppParser>> mSharedParsers;
    QHash<ParserLanguage,std::weak_ptr<CppParser>> mSharedParsersForRight;
    QHash<ParserLanguage,std::weak_ptr<CppParser>> mSharedParsersForLeft;
    mutable QRecursiveMutex mMutex;
    QTimer mAutoSaveTimer;
    EditorSettings *mAutoSaveSettings;
    AutoSaveCondition mAutoSaveAllowed;
    AutoSaveCondition mAutoSaveHasProject;
    AutoSaveClock mAutoSaveNow;
};

#endif // EDITORLIST_H
