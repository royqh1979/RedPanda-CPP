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
#include "src/symbolusagemanager.h"
#include "editor.h"
#include "cppexpressionextractor.h"
#include "../parser/cppdeclarationparser.h"
#include "../parser/preprocessedtoken.h"
#include "../settings.h"
#include "../settings/codeformattersettings.h"
#include "../formatter/codeformatter.h"

#include <QtCore/QFileInfo>
#include <QFont>
#include <QVariant>
#include <QWheelEvent>
#include <QGuiApplication>
#include <QClipboard>
#include <QPainter>
#include <QToolTip>
#include <QApplication>
#include <QInputDialog>
#include <QPrinter>
#include <QPrintDialog>
#include <QTextDocument>
#include <QScrollBar>
#include <QScreen>
#include <memory>
#include <QFileDialog>
#include <QMessageBox>
#include <QDebug>
#include <QMimeData>
#include <QTemporaryFile>
#include <QFileSystemWatcher>
#include <qsynedit/document.h>
#include <qsynedit/cppidentifier.h>
#include <qsynedit/syntaxer/cpp.h>
#include <qsynedit/syntaxer/gas.h>
#include <qsynedit/syntaxer/nasm.h>
#include <qsynedit/exporter/rtfexporter.h>
#include <qsynedit/exporter/htmlexporter.h>
#include <qsynedit/exporter/qtsupportedhtmlexporter.h>
#include <qsynedit/constants.h>
#include "../systemconsts.h"
#include "../syntaxermanager.h"
#include "../iconsmanager.h"
#include <QDebug>
#include <QProgressDialog>
#include <qt_utils/charsetinfo.h>
#include "../utils/escape.h"
#include "../utils/ui.h"
#include "../widgets/functiontooltipwidget.h"
#include "../widgets/bookmarkmodel.h"
#include "../codesnippetsmanager.h"
#include "../debugger/debuggermodels.h"
#include "../settings/editorsettings.h"
#include "../settings/codecompletionsettings.h"
#include "../colorscheme.h"
#include <QAbstractTextDocumentLayout>

using QSynedit::CharPos;

static QSet<QString> CppTypeQualifiers {
    "const",
    "consteval",
    "constexpr",
    "constinit",
    "extern",
    "static",
    "mutable",
    "volatile",
    "inline"
};

namespace {
struct CompletionToken {
    QString text;
    QSynedit::TokenType type;
    int start;
    int end;
    bool commentRegion;
    bool stringRegion;
    bool characterRegion;
};

QVector<CompletionToken> completionTokens(const QSynedit::QSynEdit *editor,
                                           const QSynedit::PSyntaxer &syntaxer, int line)
{
    QVector<CompletionToken> result;
    auto cppSyntaxer = std::dynamic_pointer_cast<QSynedit::CppSyntaxer>(syntaxer);
    editor->startParseLine(syntaxer.get(), line);
    while (!syntaxer->eol()) {
        int start = syntaxer->getTokenPos();
        QString text = syntaxer->getToken();
        QSynedit::PSyntaxState state = syntaxer->getState();
        bool stringRegion = syntaxer->isStringNotFinished(state);
        bool characterRegion = false;
        if (cppSyntaxer) {
            stringRegion = stringRegion || cppSyntaxer->isRawStringStart(state)
                    || cppSyntaxer->isRawStringNoEscape(state);
            characterRegion = cppSyntaxer->isCharNotFinished(state);
        }
        result.append({text, syntaxer->getTokenType(), start, start + (int)text.size(),
                       syntaxer->isCommentNotFinished(state), stringRegion, characterRegion});
        syntaxer->next();
    }
    return result;
}

int previousCompletionToken(const QVector<CompletionToken> &tokens, int index)
{
    --index;
    while (index >= 0) {
        if (tokens[index].type != QSynedit::TokenType::Space
                && tokens[index].type != QSynedit::TokenType::Comment) {
            return index;
        }
        --index;
    }
    return -1;
}

bool completionTokenClosed(const CompletionToken &token)
{
    if (token.type == QSynedit::TokenType::Number)
        return true;
    if (token.type != QSynedit::TokenType::String
            && token.type != QSynedit::TokenType::Character) {
        return true;
    }
    if (token.text.size() < 2)
        return false;
    QChar quote = token.type == QSynedit::TokenType::String ? QChar('"') : QChar('\'');
    if (!token.text.endsWith(quote))
        return false;
    int backslashes = 0;
    for (int i = token.text.size() - 2; i >= 0 && token.text[i] == '\\'; --i)
        ++backslashes;
    return backslashes % 2 == 0;
}

bool completionTokenEndsLiteral(const CompletionToken &token)
{
    if (token.type == QSynedit::TokenType::Number)
        return true;
    if (token.type != QSynedit::TokenType::String
            && token.type != QSynedit::TokenType::Character) {
        return false;
    }
    if (token.stringRegion || token.characterRegion)
        return false;
    QChar quote = token.type == QSynedit::TokenType::String ? QChar('"') : QChar('\'');
    return token.text.endsWith(quote);
}

bool completionTokenHasLiteralSuffix(const CompletionToken &token)
{
    if (token.type != QSynedit::TokenType::String
            && token.type != QSynedit::TokenType::Character
            && token.type != QSynedit::TokenType::Number) {
        return false;
    }
    int suffixStart = token.text.size();
    while (suffixStart > 0) {
        QChar ch = token.text[suffixStart - 1];
        if (!isCppIdPartChar(ch))
            break;
        --suffixStart;
    }
    if (suffixStart == 0 || suffixStart == token.text.size())
        return false;
    if (token.type == QSynedit::TokenType::Number)
        return true;
    QChar quote = token.type == QSynedit::TokenType::String ? QChar('"') : QChar('\'');
    return token.text[suffixStart - 1] == quote;
}
}

static bool findComplement(const QString &s, const QChar &fromToken, const QChar &toToken, int &curPos, int increment)
{
    int curPosBackup = curPos;
    int level = 0;
    //todo: skip comment, char and strings
    while ((curPos < s.length()) && (curPos >= 0)) {
        if (s[curPos] == fromToken) {
            level++;
        } else if (s[curPos] == toToken) {
            level--;
            if (level == 0)
                return true;
        }
        curPos += increment;
    }
    curPos = curPosBackup;
    return false;
}


Editor::Editor(QWidget *parent):
    QSynEdit{parent},
    mInited{false},
    mSyntaxErrorColor{Qt::red},
    mSyntaxWarningColor{"orange"},
    mLineCount{0},
    mActiveBreakpointLine{-1},
    mCurrentTipType{TipType::None},
    mSaving{false},
    mHoverModifiedLine{-1},
    mWheelAccumulatedDelta{0},
    mCtrlClicking{false},
    mFileType{FileType::None}
{
    setPaintHighlightTokensPreparer(
                [this](int line, QSynedit::PaintHighlightTokenList &tokens) {
        preparePaintHighlightTokens(line, tokens);
    });
    mEditorEncoding = ENCODING_UTF8;
    mFileEncoding = ENCODING_ASCII;
    mIsNew = true;
    mCodeCompletionEnabled = false;

    mCodeSnippetsManager = nullptr;

    mGetOpennedEditorFunc  = nullptr;
    mGetFileStreamFunc = nullptr;
    mCanShowEvalTipFunc = nullptr;
    mRequestEvalTipFunc = nullptr;
    mEvalTipReadyCallback = nullptr;
    mGetMacroVarsFunc = nullptr;
#ifdef ENABLE_SDCC
    mGetCompilerTypeForEditorFunc = nullptr;
#endif
    mFileSystemWatcher = nullptr;

    mColorManager = nullptr;
    mCodeCompletionSettings = nullptr;
    mEditorSettings = nullptr;
    mIconsManager = nullptr;

    mStatementColors = std::make_shared<QHash<StatementKind, std::shared_ptr<ColorSchemeItem> > >();
    mAutoBackupEnabled = false;
    mLastFocusOutTime = 0;
    mInited=false;
    mBackupFile=nullptr;
    mHighlightCharPos1 = CharPos{-1,-1};
    mHighlightCharPos2 = CharPos{-1,-1};
    mModifiedYetNotReparse = false;

    mFunctionTooltip = nullptr;
    mCompletionPopup = nullptr;
    mHeaderCompletionPopup = nullptr;
    //Initialize User Code Template stuff;
    mXOffsetSince =0;
    mTabStopY=-1;
    mTabStopBegin= -1;
    mTabStopEnd= -1;
    //mLineBeforeTabStop="";
    //mLineAfterTabStop = "";

    connect(this,&QSynEdit::statusChanged,this,&Editor::onStatusChanged);

    connect(this,&QSynEdit::gutterClicked,this,&Editor::onGutterClicked);

    setAttribute(Qt::WA_Hover,true);

    setContextMenuPolicy(Qt::CustomContextMenu);

    mCanAutoSave = false;

//    if (mParentPageControl) {
//        //first showEvent triggered here
//        mParentPageControl->addTab(this,"");
//    }

    connect(&mFunctionTipTimer, &QTimer::timeout,
        this, &Editor::onFunctionTipsTimer);
    mAutoBackupTimer.setInterval(1000);
    connect(&mAutoBackupTimer, &QTimer::timeout,
                this, &Editor::onAutoBackupTimer);

    connect(&mTooltipTimer, &QTimer::timeout,
            this, &Editor::onTooltipTimer);

    connect(horizontalScrollBar(), &QScrollBar::valueChanged,
            this, &Editor::onScrollBarValueChanged);
    connect(verticalScrollBar(), &QScrollBar::valueChanged,
            this, &Editor::onScrollBarValueChanged);
    mInited=true;
}

Editor::~Editor() {
    //qDebug()<<"editor "<<mFilename<<" deleted";
    cleanAutoBackup();
}

void Editor::loadFile(QString filename, bool parse) {
    if (filename.isEmpty()) {
        filename=mFilename;
        // save backup
//        for (int i=0;i<100;i++) {
//            QString backfilename = filename+".savebak";
//            if (i>0)
//                backfilename += QString("%1").arg(i);
//            if (fileExists(backfilename)) {
//                if (QMessageBox::question(this,tr("Restore backup"),
//                                          tr("Backup file '%1' detected.").arg(backfilename)
//                                          +"<br />"
//                                          +tr("Error occurred at last save.")
//                                          +"<br />"
//                                          +tr("Do you want to load the backup file?"),
//                                          QMessageBox::Yes | QMessageBox::No)==QMessageBox::Yes)
//                    filename = backfilename;
//                break;
//            }
//        }
    } else {
        filename = QFileInfo(filename).absoluteFilePath();
    }

    //FileError should by catched by the caller of loadFile();
    QByteArray oldEditorEncoding = mEditorEncoding;
    QByteArray oldFileEncoding = mFileEncoding;
    loadFromFile(filename,mEditorEncoding,mFileEncoding);
    if (mEditorEncoding==ENCODING_AUTO_DETECT) {
        if (mFileEncoding==ENCODING_ASCII)
            mEditorEncoding=mEditorSettings->defaultEncoding();
        else
            mEditorEncoding=mFileEncoding;
    }
    if (oldEditorEncoding!=mEditorEncoding)
        emit editorEncodingChanged(this);
    if (oldFileEncoding!=mFileEncoding)
        emit fileEncodingChanged(this);

    applyColorScheme(mEditorSettings->colorScheme());
    mIsNew = false;
    saveAutoBackup();
    setStatusChanged(QSynedit::StatusChange::Custom0);

    if (parse) {
        reparse();
        reparseTodo();
        checkSyntaxInBack();
    }
    if (shouldOpenInReadonly()) {
        setReadOnly(true);
    }
}

void Editor::saveFile(QString filename) {
    Q_ASSERT(mEditorEncoding!=ENCODING_AUTO_DETECT);
    Q_ASSERT(mEditorEncoding!=ENCODING_PROJECT);
    QFile file(filename);
    QByteArray oldFileEncoding = mFileEncoding;
    saveToFile(file, mEditorEncoding, mFileEncoding);
    if (oldFileEncoding != mFileEncoding)
        emit fileEncodingChanged(this);
}

void Editor::convertToEncoding(const QByteArray &encoding)
{
    if (mEditorEncoding == encoding)
        return;
    mEditorEncoding = encoding;
    setModified(true);
    save();
    emit editorEncodingChanged(this);
}

bool Editor::save(bool force, bool doReparse) {
    if (this->mIsNew && !force) {
        return saveAs("", doReparse);
    }    
    const quint64 reparseCountBefore = mReparseRequestCount;
    try {
        if (mEditorSettings->autoFormatWhenSaved()) {
            reformat(false);
        } else if (mEditorSettings->removeTrailingSpacesWhenSaved()) {
            trimTrailingSpaces();
        }
        // must emit fileSaving/fileSaved signal out of saveFile(),
        // to let fileSystemWatcher's addPath/removePath() invoked out of the saveFile().
        // If not, fileSystemWatcher would generate fileChanged signal when saving files.
        if (mFileSystemWatcher)
            mFileSystemWatcher->removePath(mFilename);
        emit fileSaving(this, mFilename);
        saveFile(mFilename);
        emit fileSaved(this, mFilename);
        if (mFileSystemWatcher)
            mFileSystemWatcher->addPath(mFilename);
        setModified(false);
        mIsNew = false;
        cleanAutoBackup();
        setStatusChanged(QSynedit::StatusChange::Custom0);
    } catch (FileError& exception) {
        if (mFileSystemWatcher)
            mFileSystemWatcher->addPath(mFilename);
        QMessageBox::critical(parentWidget(),tr("Save Error"), exception.reason());
        emit fileSaveError(this, mFilename, exception.reason());
        return false;
    }

    if (doReparse && isVisible() && mReparseRequestCount == reparseCountBefore) {
        reparse();
        if (mEditorSettings->syntaxCheckWhenSave())
            checkSyntaxInBack();
        reparseTodo();
    }

    return true;
}

bool Editor::saveAs(const QString &name, bool doCheckSyntax){
    QString newName = name;
    QString oldName = mFilename;
    if (name.isEmpty()) {
        QString selectedFileFilter;
        QString defaultExt;
        defaultExt=QFileInfo(oldName).suffix();
        if (defaultExt.isEmpty()) {
            if (mEditorSettings->defaultFileCpp()) {
                selectedFileFilter = pSystemConsts->defaultCPPFileFilter();
                defaultExt = "cpp";
            } else {
                selectedFileFilter = pSystemConsts->defaultCFileFilter();
                defaultExt = "c";
            }
        } else {
            selectedFileFilter = pSystemConsts->fileFilterFor(defaultExt);
        }
        QFileDialog dialog(this,tr("Save As"),extractFilePath(mFilename),
                           pSystemConsts->defaultFileFilters().join(";;"));
        dialog.selectNameFilter(selectedFileFilter);
        //dialog.setDefaultSuffix(defaultExt);
        dialog.selectFile(mFilename);
        dialog.setFileMode(QFileDialog::AnyFile);
        dialog.setAcceptMode(QFileDialog::AcceptSave);

        if (dialog.exec()!=QFileDialog::Accepted) {
            return false;
        }
        QStringList selectedFiles=dialog.selectedFiles();
        newName = selectedFiles.first();
        QFileInfo fileInfo(newName);
        if (fileInfo.suffix().isEmpty()) {
            QString filter = dialog.selectedNameFilter();
            if (!filter.contains("*.*")) {
                int pos = filter.indexOf("*.");
                if (pos>=0) {
                    QString suffix;
                    pos+=2;
                    while (pos<filter.length()) {
                        if (filter[pos] == ';' || filter[pos] ==' ' || filter[pos] == ')')
                                    break;
                        suffix+=filter[pos];
                        pos++;
                    }
                    newName += "." + suffix;
                }
            }
        }
        QDir::setCurrent(extractFileDir(newName));
    }

    if (mGetOpennedEditorFunc && mGetOpennedEditorFunc(newName)!=nullptr) {
        QMessageBox::critical(parentWidget(),tr("Error"),
                                      tr("File %1 already opened!").arg(newName));
        return false;
    }
    // Update project information

    clearSyntaxIssues();
    if (mCodeCompletionEnabled && mParser && !inProject()) {
        mParser->invalidateFile(mFilename);
    }

    const quint64 reparseCountBefore = mReparseRequestCount;
    if (mEditorSettings->autoFormatWhenSaved()) {
        reformat(false);
    } else if (mEditorSettings->removeTrailingSpacesWhenSaved()) {
        trimTrailingSpaces();
    }
    mFilename = newName;
    setFileType(getFileType(mFilename), false);
    setStatusChanged(QSynedit::StatusChange::Custom0);

    if (mFileSystemWatcher)
        mFileSystemWatcher->removePath(oldName);

    emit fileSaveAsed(this, oldName, newName);

    try {
        // must emit fileSaving/fileSaved signal out of saveFile(),
        // to let fileSystemWatcher's addPath/removePath() invoked out of the saveFile().
        // If not, fileSystemWatcher would generate fileChanged signal when saving files.
        emit fileSaving(this, mFilename);
        saveFile(mFilename);
        emit fileSaved(this, mFilename);
        if (mFileSystemWatcher)
            mFileSystemWatcher->addPath(mFilename);
        mIsNew = false;
        setModified(false);
        setStatusChanged(QSynedit::StatusChange::Custom0);

        if (mReparseRequestCount == reparseCountBefore)
            reparse();
        setReadOnly(shouldOpenInReadonly());
        if (!syntaxer() || syntaxer()->language() != QSynedit::ProgrammingLanguage::CPP) {
            mSyntaxIssues.clear();
        }
        if (doCheckSyntax) {
            if (mEditorSettings->syntaxCheckWhenSave())
                checkSyntaxInBack();
        }
        reparseTodo();
    }  catch (FileError& exception) {
        if (mFileSystemWatcher)
            mFileSystemWatcher->addPath(mFilename);
        QMessageBox::critical(parentWidget(),tr("Save Error"), exception.reason());
        emit fileSaveError(this, mFilename, exception.reason());
        return false;
    }


    cleanAutoBackup();
    return true;
}

void Editor::rename(const QString &newName)
{
    if (mFilename == newName)
        return;
    if (mGetOpennedEditorFunc && mGetOpennedEditorFunc(newName)) {
        return;
    }
    QString oldName = mFilename;


    clearSyntaxIssues();
    if (mCodeCompletionEnabled && mParser && !inProject()) {
        mParser->invalidateFile(oldName);
    }

    mFilename = newName;
    setFileType(getFileType(mFilename));
    if (!syntaxer() || syntaxer()->language() != QSynedit::ProgrammingLanguage::CPP) {
        mSyntaxIssues.clear();
    }
    if (mEditorSettings->syntaxCheckWhenSave())
        checkSyntaxInBack();

    if (mFileSystemWatcher) {
        mFileSystemWatcher->removePath(oldName);
        mFileSystemWatcher->addPath(newName);
    }
    emit fileRenamed(this, oldName, newName);

    cleanAutoBackup();
    initAutoBackup();
    return;
}

void Editor::setFilename(const QString &newName)
{
    mFilename = newName;
}

const QByteArray& Editor::editorEncoding() const noexcept{
    return mEditorEncoding;
}

void Editor::setEditorEncoding(const QByteArray& encoding) noexcept{
    if (encoding.isEmpty())
        return;
    QByteArray newEncoding=encoding;
    Q_ASSERT(encoding!=ENCODING_PROJECT);
    if (mEditorEncoding == newEncoding)
        return;
    mEditorEncoding = newEncoding;
    if (!isNew()) {
        if (modified()) {
            if (QMessageBox::warning(this,tr("Confirm Reload File"),
                           tr("The editing file will be reloaded. <br />All unsaved modifications will be lost. <br />Are you sure to continue?"),
                           QMessageBox::Yes, QMessageBox::No)!=QMessageBox::Yes)
                return;
        }
        try {
            loadFile();
            setModified(false);
        } catch (FileError& e) {
            QMessageBox::critical(nullptr,
                                  tr("Error Load File"),
                                  e.reason());
        }
    }
    emit editorEncodingChanged(this);
}
const QByteArray& Editor::fileEncoding() const noexcept{
    return mFileEncoding;
}
const QString& Editor::filename() const noexcept{
    return mFilename;
}
bool Editor::inProject() const noexcept{
    // derived, never stored: project membership is a property of the FILE;
    // the query is injected by EditorManager at creation, so unmanaged
    // editors (tests) are never in-project
    return mInProjectQueryFunc && mInProjectQueryFunc(this);
}

bool Editor::isNew() const noexcept {
    return mIsNew;
}

void Editor::undoSymbolCompletion(const CharPos &pos)
{
    QSynedit::PTokenAttribute attr;
    QString token;
    QSynedit::PSyntaxState syntaxState;
    QSynedit::TokenType tokenType;

    if (!mEditorSettings->removeSymbolPairs())
        return;
    if (!getTokenAttr(pos, token, attr, syntaxState, &tokenType))
        return;
    if (syntaxer()->isCommentNotFinished(syntaxState))
        return ;
    //convert caret x to string index;

    if (pos.ch<0 || pos.ch+1>=lineText().length())
        return;
    QChar deletedChar = lineText().at(pos.ch);
    QChar nextChar = lineText().at(pos.ch+1);
    if ((tokenType == QSynedit::TokenType::Character) && (deletedChar != '\''))
        return;
//    if (tokenType == QSynedit::TokenType::StringEscapeSequence)
//        return;
    if (tokenType == QSynedit::TokenType::String) {
        if (token=="\\\"")
            return;
        if ((deletedChar!='"') || (nextChar!='"'))
            return;
    }
    if (deletedChar == '\'') {
        if (tokenType != QSynedit::TokenType::Character)
            return;
        if (tokenType == QSynedit::TokenType::Number)
            return;
        if (token == "'\\''")
            return;
    }

    if ((deletedChar == '<') &&
            !(mParser && mParser->isIncludeLine(lineText())))
        return;
    if ( (mEditorSettings->completeBracket() && (deletedChar == '[') && (nextChar == ']')) ||
         (mEditorSettings->completeParenthese() && (deletedChar == '(') && (nextChar == ')')) ||
         (mEditorSettings->completeGlobalInclude() && (deletedChar == '<') && (nextChar == '>')) ||
         (mEditorSettings->completeBrace() && (deletedChar == '{') && (nextChar == '}')) ||
         (mEditorSettings->completeSingleQuote() && (deletedChar == '\'') && (nextChar == '\'')) ||
         (mEditorSettings->completeDoubleQuote() && (deletedChar == '\"') && (nextChar == '\"'))) {
         processCommand(QSynedit::EditCommand::DeleteChar);
    }
}

void Editor::wheelEvent(QWheelEvent *event) {
    if ( (event->modifiers() & Qt::ControlModifier)!=0) {
        int size = mEditorSettings->fontSize();
        int oldSize = size;
        if ( (mWheelAccumulatedDelta>0 &&event->angleDelta().y()<0)
             || (mWheelAccumulatedDelta<0 &&event->angleDelta().y()>0))
            mWheelAccumulatedDelta=0;
        mWheelAccumulatedDelta+=event->angleDelta().y();
        while (mWheelAccumulatedDelta>=120) {
            mWheelAccumulatedDelta-=120;
            size = std::min(99,size+1);
        }
        while (mWheelAccumulatedDelta<=-120) {
            mWheelAccumulatedDelta+=120;
            size = std::max(2,size-1);
        }
        if (size!=oldSize) {
            emit fontSizeChangedByWheel(size);
        }
        event->accept();
        return;
    }
    QSynEdit::wheelEvent(event);
}

void Editor::focusInEvent(QFocusEvent *event)
{
    QSynEdit::focusInEvent(event);
    emit focusInOccured(this);
}

void Editor::focusOutEvent(QFocusEvent *event)
{
    QSynEdit::focusOutEvent(event);
    //if (mMainWindow) mMainWindow->updateClassBrowserForEditor(nullptr);
    if (mFunctionTooltip) mFunctionTooltip->hide();
    mLastFocusOutTime = QDateTime::currentMSecsSinceEpoch();
}

void Editor::keyPressEvent(QKeyEvent *event)
{
    bool handled = false;
    auto action = finally([&,this]{
        if (!handled) {
            QSynEdit::keyPressEvent(event);
        } else {
            event->accept();
        }
    });
    if (event->modifiers() == Qt::ControlModifier
            && event->key() == Qt::Key_Control
            && !completionPopupVisible()
            && !headerCompletionPopupVisible()
            ) {
        //setMouseTracking(true);
        handled=true;
        QMouseEvent mouseEvent{
            QEvent::MouseMove,
                    mapFromGlobal(QCursor::pos()),
                    Qt::NoButton,
                    Qt::NoButton,
                    Qt::ControlModifier};
        mouseMoveEvent(&mouseEvent);
        return;
    }
    if (readOnly())
        return;

    switch (event->key()) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (mTabStopBegin>=0) { // editing user code template
            handled = true;
            mTabStopBegin = -1;
            invalidateLine(caretLine());
            clearUserCodeInTabStops();
        } else if (!selAvail()){ // Completion for docstring
            QString lineContent;
            if (caretCh()>=0)
                lineContent = lineText().mid(0,caretCh()).trimmed();
            QSynedit::PSyntaxState state = calcSyntaxStateAtLine(caretLine(), lineContent);
            if (syntaxer()->isCommentNotFinished(state)) {
                if (lineContent=="/**") { //javadoc style docstring
                    handled = true;
                    QStringList insertStrings;
                    insertStrings.append("");
                    lineContent = lineText().mid(caretCh()).trimmed();
                    if (lineContent=="*/") {
                        PStatement function;
                        if (mParser)
                            function = mParser->findFunctionAt(mFilename,caretLine()+1);
                        if (function) {
                            bool isVoid = (statementType(function) == "void");
                            QStringList params = mParser->getFunctionParameterNames(function);
                            insertStrings.append(QString(" * @brief ")+USER_CODE_IN_INSERT_POS);
                            if (!params.isEmpty())
                                insertStrings.append(" * ");
                            foreach (const QString& param, params) {
                                insertStrings.append(QString(" * @param %1 %2")
                                                    .arg(param, USER_CODE_IN_INSERT_POS));
                            }
                            if (!isVoid) {
                                insertStrings.append(" * ");
                                insertStrings.append(QString(" * @return ")+USER_CODE_IN_INSERT_POS);
                            }
                        } else {
                            insertStrings.append(QString(" * ")+USER_CODE_IN_INSERT_POS);
                        }
                        insertStrings.append("");
                        insertStrings.append("");
                    } else {
                        insertStrings.append(QString(" * ")+USER_CODE_IN_INSERT_POS);
                        insertStrings.append("");
                    }
                    insertCodeSnippet(linesToText(insertStrings));
                } else {
                    lineContent=trimLeft(lineText());
                    if (lineContent.startsWith("* ")) {
                        handled = true;
                        int right = lineText(caretLine()).length()-caretCh();
                        lineContent = lineBreak()+"* ";
                        insertString(lineContent,false);
                        CharPos p = caretPos();
                        p.line++;
                        p.ch = lineText(p.line).length();
                        if (right>0) {
                            p.ch -= right;
                        }
                        setCaretPos(p);
                    }
                }
            }
        }
        return;
    case Qt::Key_Escape: // Update function tip
        if (mTabStopBegin>=0) {
            mTabStopBegin = -1;
            setSelBeginEnd(caretPos(),caretPos());
            invalidateLine(caretLine());
            clearUserCodeInTabStops();
        }
        if (mFunctionTooltip)
            mFunctionTooltip->hide();
        return;
    case Qt::Key_Tab:
        handled = true;
        tab();
        return;
    case Qt::Key_Backtab:
        handled = true;
        shifttab();
        return;
    case Qt::Key_Up:
        if (functionTooltipVisible()) {
            handled = true;
            mFunctionTooltip->previousTip();
        } else {
            clearUserCodeInTabStops();
        }
        return;
    case Qt::Key_Down:
        if (functionTooltipVisible()) {
            handled = true;
            mFunctionTooltip->nextTip();
        } else {
            clearUserCodeInTabStops();
        }
        return;
    case Qt::Key_Delete:
        // remove completed character
        if (!selAvail() && mEditorSettings->removeSymbolPairs()) {
            beginEditing();
            undoSymbolCompletion(caretPos());
            processCommand(QSynedit::EditCommand::DeleteChar);
            endEditing();
            handled = true;
        }
        return;
    case Qt::Key_Backspace:
        // remove completed character
        if (!selAvail() && mEditorSettings->removeSymbolPairs()) {
            beginEditing();
            undoSymbolCompletion(CharPos{caretCh()-1,caretLine()});
            processCommand(QSynedit::EditCommand::DeleteLastChar);
            endEditing();
            handled = true;
        }
        return;
    }

    QString t = event->text();
    if (t.length() != 1) // handled by qsynedit
        return;

    if (activeSelectionMode()==QSynedit::SelectionMode::Column) // handled by qsynedit
        return;

    QChar ch = t[0];
    int idCharPressed=previousIdChars(caretPos());
    if (isIdentStartChar(ch)) {
        idCharPressed++;
        if (mCodeCompletionEnabled
                && mCodeCompletionSettings->showCompletionWhileInput()
                && idCharPressed>=mCodeCompletionSettings->minCharRequired()) {
            if (mParser) {
                processCommand(QSynedit::EditCommand::Input,ch);
                handled=true;
                updateCompletionAt(caretPos());
                return;
            } else {
                //show keywords
                processCommand(QSynedit::EditCommand::Input,ch);
                showCompletion("",false,CodeCompletionType::KeywordsOnly);
                handled=true;
                return;
            }
        }
    } else {
        if (mCodeCompletionEnabled
                && mCodeCompletionSettings->showCompletionWhileInput() ) {
            if (mParser && mParser->isIncludeLine(lineText())
                    && ch.isDigit()) {
                // is a #include line
                processCommand(QSynedit::EditCommand::Input,ch);
                showHeaderCompletion(false);
                handled=true;
                return;
            } else if (syntaxer()->language()==QSynedit::ProgrammingLanguage::CPP) {
                //preprocessor ?
                if ((idCharPressed==0) && (ch=='#') && lineText().isEmpty()) {
                    processCommand(QSynedit::EditCommand::Input,ch);
                    showCompletion("",false,CodeCompletionType::Normal);
                    handled=true;
                    return;
                }
                //javadoc directive?
                if  ((idCharPressed==0) && (ch=='@') &&
                      lineText().trimmed().startsWith('*')) {
                    processCommand(QSynedit::EditCommand::Input,ch);
                    showCompletion("",false,CodeCompletionType::Normal);
                    handled=true;
                    return;
                }
            } else if (syntaxer()->language()==QSynedit::ProgrammingLanguage::LUA) {
                if (ch=='.') {
                    processCommand(QSynedit::EditCommand::Input,ch);
                    showCompletion("",false,CodeCompletionType::KeywordsOnly);
                    handled=true;
                    return;
                }
            } else if (syntaxer()->language()==QSynedit::ProgrammingLanguage::GNU_Assembly) {
                if ((idCharPressed==0) && (ch=='.')) {
                    processCommand(QSynedit::EditCommand::Input,ch);
                    showCompletion("",false,CodeCompletionType::KeywordsOnly);
                    handled=true;
                    return;
                }
                if ((idCharPressed==0) && (ch=='%')
                        && std::dynamic_pointer_cast<const QSynedit::GASSyntaxer>(syntaxer())->prefixRegisterNames()) {
                    processCommand(QSynedit::EditCommand::Input,ch);
                    showCompletion("",false,CodeCompletionType::KeywordsOnly);
                    handled=true;
                    return;
                }
            }
        }
        switch (ch.unicode()) {
        case '"':
        case '\'':
        case ')':
        case '{':
        case '}':
        case '[':
        case ']':
        case '*':
        case ';':
        case ',':
            handled = handleSymbolCompletion(ch);
            return;
        case '(': {
            if (!selAvail()) {
                // QChar nextCh = nextNonSpaceChar(caretLine()-1,caretCh()-1);
                // if (!isIdentChar(nextCh) && nextCh!='('
                //         && nextCh!='"' && nextCh!='\'' ){
                //     handled = handleSymbolCompletion(ch);
                // }
                handled = handleSymbolCompletion(ch);
            } else {
                handled = handleSymbolCompletion(ch);
            }
            return;
        }
        case '<':
        case '>':
            if (mParser && mParser->isIncludeLine(lineText())) {
                handled = handleSymbolCompletion(ch);
                return;
            }
            break;
        }
    }

    // Spawn code completion window if we are allowed to
    if (mCodeCompletionEnabled)
        handled = handleCodeCompletion(ch);
}

void Editor::keyReleaseEvent(QKeyEvent *event)
{
    if (event->modifiers() == Qt::NoModifier
            && event->key() == Qt::Key_Control) {
        //setMouseTracking(false);
        cancelHoverLink();
        updateMouseCursor();
        return;
    }
    QSynedit::QSynEdit::keyReleaseEvent(event);
}

void Editor::mouseMoveEvent(QMouseEvent *event)
{
    if(event->modifiers() == Qt::ControlModifier && event->buttons() == Qt::NoButton) {
        CharPos p;
        TipType reason = getTipType(event->pos(),p);
        if (reason == TipType::Include) {
            QString lineContent = lineText(p.line);
            if (mParser->isIncludeNextLine(lineContent) || mParser->isIncludeLine(lineContent))
                updateHoverLink(p.line);
        } else if (reason == TipType::Identifier) {
            updateHoverLink(p.line);
        } else {
            cancelHoverLink();
        }
        event->accept();
        return;
    }
    QSynedit::QSynEdit::mouseMoveEvent(event);
}

void Editor::onGutterPaint(QPainter &painter, int line, int x, int y)
{
    if(mIconsManager==nullptr)
        return;
    IconsManager::PPixmap icon;

    if (mActiveBreakpointLine == line) {
        icon = mIconsManager->getPixmap(IconsManager::GUTTER_ACTIVEBREAKPOINT);
    } else if (hasBreakpoint(line)) {
        icon = mIconsManager->getPixmap(IconsManager::GUTTER_BREAKPOINT);
    } else {
        PSyntaxIssueList lst = getSyntaxIssuesAtLine(line);
        if (lst) {
            bool hasError=false;
            foreach (const PSyntaxIssue& issue, *lst) {
                if (issue->issueType == CompileIssueType::Error) {
                    hasError = true;
                    break;;
                }
            }
            if (hasError) {
                icon = mIconsManager->getPixmap(IconsManager::GUTTER_SYNTAX_ERROR);
            } else {
                icon = mIconsManager->getPixmap(IconsManager::GUTTER_SYNTAX_WARNING);
            }
        } else if (hasBookmark(line)) {
            icon = mIconsManager->getPixmap(IconsManager::GUTTER_BOOKMARK);
        }
    }
    if (icon) {
        qreal dpr=icon->devicePixelRatioF();
        x = 5/dpr;
        y += (this->textHeight() - icon->height()/dpr) / 2;
        painter.drawPixmap(x,y,*icon);
    }
}

void setIncludeUnderline(const QString& lineText, int startPos,
                  const QChar& quoteEndChar,
                  QSynedit::PConstSyntaxer syntaxer,
                  QColor foreColor,
                  QSynedit::EditingAreaList &areaList
                  ) {
    int pos1=startPos;
    int pos2=lineText.indexOf(quoteEndChar,pos1+1);
    if (pos1>=0 && pos2>=0 && pos1 < pos2 ) {
        QSynedit::PEditingArea p=std::make_shared<QSynedit::EditingArea>();
        p->beginX = pos1+1;
        p->endX = pos2;
        p->type = QSynedit::EditingAreaType::eatUnderLine;
        if (syntaxer) {
            if (quoteEndChar=='\"')
                p->color = syntaxer->stringAttribute()->foreground();
            else
                p->color = syntaxer->identifierAttribute()->foreground();
        } else {
            p->color = foreColor;
        }
        areaList.append(p);
    }
}

void Editor::onGetEditingAreas(int line, QSynedit::EditingAreaList &areaList)
{
    areaList.clear();
    if (mTabStopBegin>=0 && mTabStopY == line) {
        QSynedit::PEditingArea p = std::make_shared<QSynedit::EditingArea>();
        p->type = QSynedit::EditingAreaType::eatRectangleBorder;
//        int spaceCount = leftSpaces(mLineBeforeTabStop);
//        int spaceBefore = mLineBeforeTabStop.length()-TrimLeft(mLineBeforeTabStop).length();
        p->beginX = mTabStopBegin;
        p->endX =  mTabStopEnd;
        p->color = syntaxer()->stringAttribute()->foreground();
        areaList.append(p);
    }
    PSyntaxIssueList lst = getSyntaxIssuesAtLine(line);
    if (lst) {
        for (const PSyntaxIssue& issue: *lst) {
            QSynedit::PEditingArea p=std::make_shared<QSynedit::EditingArea>();
            p->beginX = issue->startChar;
            p->endX = issue->endChar;
            if (issue->issueType == CompileIssueType::Error) {
                p->color = mSyntaxErrorColor;
            } else {
                p->color = mSyntaxWarningColor;
            }
            p->type = QSynedit::EditingAreaType::eatWaveUnderLine;
            areaList.append(p);
        }
    }
    QString lineContent = lineText(line);
    if (mParser && mParser->isIncludeLine(lineContent)) {
        if (line == mHoverModifiedLine) {
            int i=0;
            while (i<lineContent.length() && lineContent[i]!='<' && lineContent[i]!='\"')
                i++;
            if (i<lineContent.length()) {
                if (lineContent[i]=='<') {
                    setIncludeUnderline(lineContent,i,'>',syntaxer(), foregroundColor(), areaList);
                } else {
                    setIncludeUnderline(lineContent,i,'"',syntaxer(), foregroundColor(), areaList);
                }
            }
        }
    }
}

bool Editor::onGetSpecialLineColors(int line, QColor &foreground, QColor &backgroundColor)
{
    if (line == mActiveBreakpointLine &&
        mActiveBreakpointBackgroundColor.isValid()) {
        if (mActiveBreakpointForegroundColor.isValid())
            foreground = mActiveBreakpointForegroundColor;
        backgroundColor = mActiveBreakpointBackgroundColor;
        return true;
    } else if (hasBreakpoint(line) && mBreakpointBackgroundColor.isValid()) {
        if (mBreakpointForegroundColor.isValid())
            foreground = mBreakpointForegroundColor;
        backgroundColor = mBreakpointBackgroundColor;
        return true;
    }
    return false;
}

void Editor::preparePaintHighlightTokens(int line, QSynedit::PaintHighlightTokenList &tokens)
{
    prepareHighlightTokens(line, tokens, syntaxer(), mStatementColors, true);
}

void Editor::prepareHighlightTokens(
        int line, QSynedit::PaintHighlightTokenList &tokens,
        const QSynedit::PConstSyntaxer &highlightSyntaxer,
        const std::shared_ptr<QHash<StatementKind, std::shared_ptr<ColorSchemeItem> > > &statementColors,
        bool includeTransientHighlights)
{
    HighlightLineContext lineContext;
    if (mParser) {
        lineContext.inActiveBranch = mParser->isLineInActiveBranch(mFilename, line);
        lineContext.lineContent = lineText(line);
        lineContext.isIncludeLine = mParser->isIncludeLine(lineContext.lineContent);
        lineContext.cacheKeys.resize(tokens.size());
        for (int i = 0; i < tokens.size(); ++i) {
            if (tokens[i].tokenType == QSynedit::TokenType::Identifier)
                lineContext.cacheKeys[i] = QString("%1 %2 %3").arg(lineSeq(line)).arg(tokens[i].ch).arg(tokens[i].text);
        }
    }
    QVector<PStatement> statements(tokens.size());
    bool useTrace = mParser && !mParser->parsing()
            && highlightSyntaxer->language() == QSynedit::ProgrammingLanguage::CPP
            && lineContext.inActiveBranch && !lineContext.isIncludeLine;
    if (useTrace) {
        QVector<CppExpressionInputToken> input;
        input.reserve(tokens.size());
        for (const QSynedit::PaintHighlightToken &token : tokens)
            input.append({token.text, token.tokenType});
        QVector<CppExpressionUnit> units = CppExpressionExtractor::extractLine(
                    this, highlightSyntaxer, line, input);
        PStatement scope = mParser->findScopeStatement(mFilename, line, lineText(line).size());
        for (CppExpressionUnit &unit : units) {
            bool needsEvaluation = false;
            for (int i = 0; i < unit.expression.size() && !needsEvaluation; ++i) {
                if (unit.tokenTypes[i] != QSynedit::TokenType::Identifier)
                    continue;
                int inputIndex = unit.inputTokenIndexes[i];
                if (inputIndex < 0 || inputIndex >= tokens.size())
                    continue;
                needsEvaluation = !mIdCache.contains(lineContext.cacheKeys[inputIndex]);
            }
            if (!needsEvaluation)
                continue;
            CppTokenizer::TokenList expression;
            expression.reserve(unit.expression.size());
            for (int i = 0; i < unit.expression.size(); ++i) {
                CppTokenizer::Token token;
                token.text = unit.expression[i];
                token.fileName = mFilename;
                int inputIndex = unit.inputTokenIndexes[i];
                if (inputIndex >= 0 && inputIndex < tokens.size())
                    token.position = SourcePosition{line, tokens[inputIndex].ch};
                switch (unit.tokenTypes[i]) {
                case QSynedit::TokenType::Identifier:
                case QSynedit::TokenType::Keyword:
                    token.kind = CppTokenizer::TokenKind::Identifier;
                    break;
                case QSynedit::TokenType::Number:
                    token.kind = CppTokenizer::numberTokenKind(token.text);
                    break;
                case QSynedit::TokenType::String:
                    token.kind = CppTokenizer::TokenKind::StringLiteral;
                    break;
                case QSynedit::TokenType::Character:
                    token.kind = CppTokenizer::TokenKind::CharacterLiteral;
                    break;
                default:
                    token.kind = CppTokenizer::TokenKind::Operator;
                    break;
                }
                expression.append(std::move(token));
            }
            ExpressionEvalTrace trace;
            mParser->evalExpression(mFilename, expression, scope, &trace,
                                    ExpressionEvaluationMode::StatementIdentity);
            for (const ExpressionEvalTraceEntry &entry : trace) {
                if (entry.tokenIndex < 0
                        || entry.tokenIndex >= unit.inputTokenIndexes.size()) {
                    continue;
                }
                int inputIndex = unit.inputTokenIndexes[entry.tokenIndex];
                if (inputIndex >= 0 && inputIndex < tokens.size())
                    statements[inputIndex] = entry.statement;
            }
        }
    }
    for (int i = 0; i < tokens.size(); ++i) {
        prepareHighlightToken(line, tokens[i].ch, tokens[i],
                              useTrace ? &statements[i] : nullptr,
                              highlightSyntaxer, statementColors,
                              includeTransientHighlights, &lineContext, i);
    }
}

void Editor::prepareHighlightToken(
        int line, int ch, QSynedit::PaintHighlightToken &paintToken,
        const PStatement *resolvedStatement,
        const QSynedit::PConstSyntaxer &highlightSyntaxer,
        const std::shared_ptr<QHash<StatementKind, std::shared_ptr<ColorSchemeItem> > > &statementColors,
        bool includeTransientHighlights,
        const HighlightLineContext *lineContext,
        int tokenIndex)
{
    const QString &token = paintToken.text;
    QSynedit::PTokenAttribute attr = paintToken.attr;
    QSynedit::TokenType tokenType = paintToken.tokenType;
    QSynedit::FontStyles &style = paintToken.style;
    QColor &foreground = paintToken.foreground;
    QColor &background = paintToken.background;
    if (token.isEmpty())
        return;

    if (mParser) {
        // ifdef lines
        bool inActiveBranch = lineContext ? lineContext->inActiveBranch
                                          : mParser->isLineInActiveBranch(mFilename, line);
        if (!inActiveBranch) {
            background = highlightSyntaxer->commentAttribute()->background();
            if (tokenType != QSynedit::TokenType::Space)
                foreground = highlightSyntaxer->commentAttribute()->foreground();
            return;
        }
        QString localLineContent = lineContext ? QString() : lineText(line);
        const QString &lineContent = lineContext ? lineContext->lineContent : localLineContent;
        bool includeLine = lineContext ? lineContext->isIncludeLine : mParser->isIncludeLine(lineContent);
        if (includeLine && tokenType != QSynedit::TokenType::Comment) {
            // #include header names (<>)
            int pos1=lineContent.indexOf("<");
            int pos2=lineContent.indexOf(">",pos1);
            if (pos1>=0 && pos2>=0 && pos1<ch && ch<pos2) {
                style = highlightSyntaxer->identifierAttribute()->styles();
                foreground = highlightSyntaxer->identifierAttribute()->foreground();
                background = highlightSyntaxer->identifierAttribute()->background();
            }
            return;
        } else if (mParser && tokenType == QSynedit::TokenType::Identifier) {
            //Syntax color for different identifier types
            CharPos p{ch,line};

            StatementKind kind;
            QString localCacheKey;
            if (!lineContext || tokenIndex < 0 || tokenIndex >= lineContext->cacheKeys.size())
                localCacheKey = QString("%1 %2 %3").arg(lineSeq(line)).arg(ch).arg(token);
            const QString &cacheKey = (lineContext && tokenIndex >= 0 && tokenIndex < lineContext->cacheKeys.size())
                    ? lineContext->cacheKeys[tokenIndex] : localCacheKey;
            auto cached = mIdCache.constFind(cacheKey);
            if (cached != mIdCache.constEnd()) {
                kind = cached.value();
            } else if (mParser->parsing()) {
                kind = StatementKind::Unknown;
            } else {
                PStatement statement;
                if (resolvedStatement) {
                    statement = *resolvedStatement;
                } else {
                    statement = parser()->findStatementOf(
                                filename(), CppExpressionExtractor::extract(this, highlightSyntaxer, p), p.line, p.ch);
                }
                while (statement && statement->kind == StatementKind::Alias)
                    statement = mParser->findAliasedStatement(statement);
                if (statement && statement->kind == StatementKind::Constructor) {
                    QString s=lineText(line);
                    int pos  = ch+token.length();
                    while(pos<s.length() && CppParser::isSpaceChar(s[pos])) {
                        pos++;
                    }
                    if (pos >= s.length() || (s[pos]!='(' && s[pos]!='{')) {
                        statement = statement->parentScope.lock();
                    }
                }
                kind = getKindOfStatement(statement);
                mIdCache.insert(cacheKey,kind);
            }
            if (kind == StatementKind::Unknown) {
                CharPos pBeginPos,pEndPos;
                QString s= getWordAtPosition(this,p, pBeginPos,pEndPos, WordPurpose::wpInformation);
                if ((pEndPos.line>=0)
                  && (pEndPos.ch>=0)
                  && (pEndPos.ch < lineText(pEndPos.line).length())
                  && (lineText(pEndPos.line)[pEndPos.ch] == '(')) {
                    kind = StatementKind::Function;
                } else {
                    kind = StatementKind::Variable;
                }
            }
            PColorSchemeItem item = statementColors->value(kind,PColorSchemeItem());

            if (item) {
                foreground = item->foreground();
                background = item->background();
                style.setFlag(QSynedit::FontStyle::fsBold,item->bold());
                style.setFlag(QSynedit::FontStyle::fsItalic,item->italic());
                style.setFlag(QSynedit::FontStyle::fsUnderline,item->underlined());
                style.setFlag(QSynedit::FontStyle::fsStrikeOut,item->strikeout());
            } else {
                foreground = highlightSyntaxer->identifierAttribute()->foreground();
                background = highlightSyntaxer->identifierAttribute()->background();
            }
            if (includeTransientHighlights && line == mHoverModifiedLine) {
                CharPos mouseCharPos;
                if (pointToCharLine(mapFromGlobal(QCursor::pos()),mouseCharPos)) {
                    if (line==mouseCharPos.line && (ch<=mouseCharPos.ch && mouseCharPos.ch<ch+token.length())) {
                        style.setFlag(QSynedit::FontStyle::fsUnderline);
                    }
                }
            }
        }
    }

    if (attr) {
        if (tokenType == QSynedit::TokenType::Keyword) {
            //C++ type keywords
            if (CppTypeKeywords.contains(token)
                    ||
                    (
                        highlightSyntaxer->language()==QSynedit::ProgrammingLanguage::CPP
                        &&
                        static_cast<const QSynedit::CppSyntaxer*>(highlightSyntaxer.get())->customTypeKeywords().contains(token)
                        )
                )
            {
                PColorSchemeItem item = statementColors->value(StatementKind::KeywordType,PColorSchemeItem());

                if (item) {
                    foreground = item->foreground();
                    background = item->background();
                    style.setFlag(QSynedit::FontStyle::fsBold,item->bold());
                    style.setFlag(QSynedit::FontStyle::fsItalic,item->italic());
                    style.setFlag(QSynedit::FontStyle::fsUnderline,item->underlined());
                    style.setFlag(QSynedit::FontStyle::fsStrikeOut,item->strikeout());
                }
            }
        }
        if (includeTransientHighlights) {
            if (((tokenType == QSynedit::TokenType::Identifier)
                 || (tokenType == QSynedit::TokenType::Keyword)
                 || (tokenType == QSynedit::TokenType::Preprocessor)
                 || (tokenType == QSynedit::TokenType::String)
                 || (tokenType == QSynedit::TokenType::Comment)
                    )
                && (token == mCurrentHighlightedWord)) {
                // occurrencies of the selected identifier
                if (mCurrentHighlighWordForeground.isValid())
                    foreground = mCurrentHighlighWordForeground;
                if (mCurrentHighlighWordBackground.isValid())
                    background = mCurrentHighlighWordBackground;
            } else if (!selAvail() && attr->name() == SYNS_AttrSymbol
                       && mEditorSettings->highlightMathingBraces()) {
                // matching braces
                if ( (line == mHighlightCharPos1.line)
                        && (ch == mHighlightCharPos1.ch)) {
                    if (mCurrentHighlighWordForeground.isValid())
                        foreground = mCurrentHighlighWordForeground;
                    if (mCurrentHighlighWordBackground.isValid())
                        background = mCurrentHighlighWordBackground;
                }
                if ((line == mHighlightCharPos2.line)
                        && (ch == mHighlightCharPos2.ch)) {
                    if (mCurrentHighlighWordForeground.isValid())
                        foreground = mCurrentHighlighWordForeground;
                    if (mCurrentHighlighWordBackground.isValid())
                        background = mCurrentHighlighWordBackground;
                }
            }
        }
    } else if (includeTransientHighlights) {
        // occurrencies of the selected word
        if (token == mCurrentHighlightedWord) {
            if (mCurrentHighlighWordForeground.isValid())
                foreground = mCurrentHighlighWordForeground;
            if (mCurrentHighlighWordBackground.isValid())
                background = mCurrentHighlighWordBackground;
        }
    }
}

bool Editor::event(QEvent *event)
{
    if ((event->type() == QEvent::HoverEnter || event->type() == QEvent::HoverMove)
            && qApp->mouseButtons() == Qt::NoButton
            && mEditorSettings->enableTooltips()
            && !completionPopupVisible()
            && !functionTooltipVisible()
            && !functionTooltipVisible()) {
        cancelHint();
        mTooltipTimer.stop();
        if (mEditorSettings->tipsDelay()>0) {
            mTooltipTimer.setSingleShot(true);
            mTooltipTimer.start(mEditorSettings->tipsDelay());
        } else {
            onTooltipTimer();
        }
        event->ignore();
    } else if (event->type() == QEvent::HoverLeave) {
        cancelHint();
        return true;
    } else if (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease
               || event->type() == QEvent::MouseMove) {
        mTooltipTimer.stop();
        cancelHint();
//        if (!mCurrentWord.isEmpty()) {
//            onTooltipTimer();
//        }
    }
    return QSynEdit::event(event);
}

static bool checkForCtrlClick(QMouseEvent *event, QCursor cursor) {
    return ((event->modifiers() == Qt::ControlModifier)
        && (event->button() == Qt::LeftButton)
            && cursor == Qt::PointingHandCursor);
}
void Editor::mouseReleaseEvent(QMouseEvent *event)
{
    // if ctrl+clicked
    if (mCtrlClicking
        && checkForCtrlClick(event, viewport()->cursor() )) {
        CharPos p;
        if (mParser && pointToCharLine(event->pos(),p)) {
            cancelHoverLink();
            QString lineContent = lineText(p.line);
            if (mParser->isIncludeNextLine(lineContent)) {
                QString filename = mParser->getHeaderFileName(mFilename,lineContent, true);
                openFileInContext(filename, CharPos{0,0});
                return;
            } if (mParser->isIncludeLine(lineContent)) {
                QString filename = mParser->getHeaderFileName(mFilename,lineContent);
                openFileInContext(filename, CharPos{0,0});
                return;
            } else if (mParser) {
                gotoDefinition(p);
                return;
            }
        }
    }
    QSynedit::QSynEdit::mouseReleaseEvent(event);
}

void Editor::mousePressEvent(QMouseEvent *event)
{
    // if ctrl+clicked
    mCtrlClicking = checkForCtrlClick(event, viewport()->cursor());
    QSynedit::QSynEdit::mousePressEvent(event);
}

void Editor::inputMethodEvent(QInputMethodEvent *event)
{
    QSynedit::QSynEdit::inputMethodEvent(event);  
    QString s = event->commitString();
    if (s.isEmpty())
        return;
    if (completionPopupVisible()) {
        onCompletionInputMethod(event);
        return;
    } else {
        if (mCodeCompletionEnabled
                && mCodeCompletionSettings->showCompletionWhileInput()) {
            int idCharPressed= previousIdChars(caretPos());
            idCharPressed += s.length();
            if (idCharPressed>=mCodeCompletionSettings->minCharRequired()) {
                if (mParser) {
                    updateCompletionAt(caretPos());
                    return;
                }
            }
        }
    }
}

void Editor::closeEvent(QCloseEvent *)
{
    if (mHeaderCompletionPopup)
        mHeaderCompletionPopup->hide();
    if (mCompletionPopup)
        mCompletionPopup->hide();
    if (mFunctionTooltip)
        mFunctionTooltip->hide();
    emit closeOccured(this);
}

void Editor::showEvent(QShowEvent */*event*/)
{
    if (mParser) {
        connect(mParser.get(),
                &CppParser::parseFinished,
                this,
                &Editor::onParseFinished);
    }
    emit showOccured(this);
    setHideTime(QDateTime::currentDateTime());
}

void Editor::hideEvent(QHideEvent */*event*/)
{
    if (mParser) {
        disconnect(mParser.get(),
                &CppParser::parseFinished,
                this,
                &Editor::onParseFinished);
        mParser->stopParsing();
    }
    setHideTime(QDateTime::currentDateTime());
}

void Editor::resizeEvent(QResizeEvent *event)
{
    QSynedit::QSynEdit::resizeEvent(event);
    if (mFunctionTooltip) {
        mFunctionTooltip->setMinWidth(width()*3/4);
        mFunctionTooltip->hide();
    }
}

void Editor::copyToClipboard()
{
    switch(mEditorSettings->copyWithFormatAs()) {
    case 1: //HTML
        copyAsHTML();
        break;;
    default:
        QSynedit::QSynEdit::copyToClipboard();
    }
}

void Editor::cutToClipboard()
{
    QSynedit::QSynEdit::cutToClipboard();
}

void Editor::copyAsHTML()
{
    Q_ASSERT(mColorManager!=nullptr);
    if (!selAvail())
        doSelectLine();
    std::unique_ptr<QMimeData> mimeData = createCopyMimeData();
    QGuiApplication::clipboard()->clear();
    QGuiApplication::clipboard()->setMimeData(mimeData.release());
}

std::unique_ptr<QMimeData> Editor::createCopyMimeData()
{
    auto mimeData = std::make_unique<QMimeData>();
    if (syntaxer()->language() != QSynedit::ProgrammingLanguage::Textfile) {
        QSynedit::HTMLExporter exporter(tabSize(), pCharsetInfoManager->getDefaultSystemEncoding());

        exporter.setTitle(QFileInfo(mFilename).fileName());
        if (mEditorSettings->copyHTMLUseEditorColor())
            exporter.setBackgroundColor(backgroundColor());
        else
            exporter.setBackgroundColor(mEditorSettings->copyHTMLBackgroundColor());

        exporter.setUseBackground(true);
        exporter.setFont(font());
        QSynedit::PSyntaxer pSyntaxer = syntaxer()->createInstance();
        bool useEditorColors = mEditorSettings->copyHTMLUseEditorColor();
        QString schemeName = useEditorColors
                ? mEditorSettings->colorScheme()
                : mEditorSettings->copyHTMLColorScheme();
        mColorManager->applySchemeToSyntaxer(pSyntaxer, schemeName);
        exporter.setSyntaxer(pSyntaxer);
        setExporterHighlightHandler(exporter, pSyntaxer, schemeName, useEditorColors);
        exporter.setCreateHTMLFragment(true);

        if (mEditorSettings->copyHTMLWithLineNumber()) {
            exporter.setExportLineNumber(true);
            exporter.setRecalcLineNumber(mEditorSettings->copyHTMLRecalcLineNumber());
            exporter.setLineNumberStartFromZero(mEditorSettings->gutterLineNumbersStartZero());
            if (mEditorSettings->copyHTMLUseEditorColor()) {
                exporter.setLineNumberColor(gutter().textColor());
                exporter.setLineNumberBackgroundColor(gutter().color());
            } else {
                exporter.setLineNumberColor(mEditorSettings->copyHTMLForegroundColor());
                exporter.setLineNumberBackgroundColor(mEditorSettings->copyHTMLBackgroundColor());
            }
        }
        exporter.exportRange(document(),selBegin(),selEnd());
        //sethtml will convert buffer to QString , which will cause encoding trouble
        mimeData->setData(exporter.clipboardFormat(),exporter.buffer());
    }

    mimeData->setText(selText());
    return mimeData;
}

void Editor::setCaretPosition(const CharPos & pos)
{
    this->uncollapseAroundLine(pos.line);
    this->setCaretPosCentered(pos);
}

void Editor::addSyntaxIssues(int line, int startChar, int endChar, CompileIssueType errorType, const QString &hint)
{
    PSyntaxIssue pError;
    CharPos p;
    QString token;
    int start;
    QSynedit::PTokenAttribute attr;
    PSyntaxIssueList lst;
    if ((line<0) || (line>=lineCount()))
        return;
    pError = std::make_shared<SyntaxIssue>();
    p.ch = startChar;
    p.line = line;
    if (startChar >= lineText(line).length()) {
        start = 0;
        token = lineText(line);
    } else if (endChar < 0) {
        if (!getTokenAttr(p,token,start,attr))
            return;
    } else {
        start = startChar;
        token = lineText(line).mid(start,endChar-startChar);
    }
    pError->startChar = start;
    pError->endChar = start + token.length();
    pError->hint = hint;
    pError->token = token;
    pError->issueType = errorType;
    if (mSyntaxIssues.contains(line)) {
        lst = mSyntaxIssues[line];
    } else {
        lst = std::make_shared<SyntaxIssueList>();
        mSyntaxIssues[line] = lst;
    }
    lst->append(pError);
}

void Editor::clearSyntaxIssues()
{
    mSyntaxIssues.clear();
}

void Editor::gotoNextSyntaxIssue()
{
    auto iter = mSyntaxIssues.find(caretLine());
    if (iter==mSyntaxIssues.end())
        return;
    iter++;
    if (iter==mSyntaxIssues.end())
        return;
    CharPos p;
    p.ch = (*iter)->at(0)->startChar;
    p.line = iter.key();
    setCaretPos(p);
}

void Editor::gotoPrevSyntaxIssue()
{
    auto iter = mSyntaxIssues.find(caretLine());
    if (iter==mSyntaxIssues.end())
        return;
    if (iter==mSyntaxIssues.begin())
        return;
    iter--;
    CharPos p;
    p.ch = (*iter)->at(0)->startChar;
    p.line = iter.key();
    setCaretPos(p);

}

bool Editor::hasNextSyntaxIssue() const
{
    auto iter = mSyntaxIssues.find(caretLine());
    if (iter==mSyntaxIssues.end())
        return false;
    iter++;
    if (iter==mSyntaxIssues.end())
        return false;
    return true;
}

bool Editor::hasPrevSyntaxIssue() const
{
    auto iter = mSyntaxIssues.find(caretLine());
    if (iter==mSyntaxIssues.end())
        return true;
    if (iter==mSyntaxIssues.begin())
        return true;
    return false;
}

Editor::PSyntaxIssueList Editor::getSyntaxIssuesAtLine(int line)
{
    if (mSyntaxIssues.contains(line))
        return mSyntaxIssues[line];
    return PSyntaxIssueList();
}

Editor::PSyntaxIssue Editor::getSyntaxIssueAtPosition(const CharPos &pos)
{
    PSyntaxIssueList lst = getSyntaxIssuesAtLine(pos.line);
    if (!lst)
        return PSyntaxIssue();
    foreach (const PSyntaxIssue& issue, *lst) {
        if (issue->startChar<=pos.ch && pos.ch<=issue->endChar)
            return issue;
    }
    return PSyntaxIssue();
}

void Editor::onStatusChanged(QSynedit::StatusChanges changes)
{
    const bool lineCountChanged = (lineCount()!=mLineCount)
            && (lineCount()!=0) && ((mLineCount>0) || (lineCount()>1));
    const bool autoTriggered = mAutoReparseEnabled
            && !changes.testFlag(QSynedit::StatusChange::FileLoaded)
            && !changes.testFlag(QSynedit::StatusChange::ReadOnlyChanged)
            && (changes.testFlag(QSynedit::StatusChange::MultiLineModified)
                || (!changes.testFlag(QSynedit::StatusChange::InsertMode) && lineCountChanged)
                || (mModifiedYetNotReparse && changes.testFlag(QSynedit::StatusChange::CaretY)));
    if (changes.testFlag(QSynedit::StatusChange::Modified)) {
        mModifiedYetNotReparse = true;
        if (!mFilename.isEmpty())
            mCanAutoSave = true;
    }
    mLineCount = lineCount();
    if (autoTriggered) {
        reparse();
        if (mEditorSettings->syntaxCheckWhenLineChanged())
            checkSyntaxInBack();
        reparseTodo();
    }

    if (changes.testFlag(QSynedit::StatusChange::CaretX)
            || changes.testFlag(QSynedit::StatusChange::CaretY)) {
        if (mEditorSettings->highlightMathingBraces()) {
            if (mHighlightCharPos1.isValid())
                invalidateLine(mHighlightCharPos1.line);
            if (mHighlightCharPos2.isValid())
                invalidateLine(mHighlightCharPos2.line);
        }
        mHighlightCharPos1 = CharPos{};
        mHighlightCharPos2 = CharPos{};
        if (mTabStopBegin >=0) {
            if (mTabStopY==caretLine()) {
                if (mLineAfterTabStop.isEmpty()) {
                    if (lineText().startsWith(mLineBeforeTabStop))
                        mTabStopBegin = mLineBeforeTabStop.length();
                    mTabStopEnd = lineText().length();
                } else {
                    if (lineText().startsWith(mLineBeforeTabStop)
                        && lineText().endsWith(mLineAfterTabStop))
                        mTabStopBegin = mLineBeforeTabStop.length();
                    mTabStopEnd = lineText().length()
                            - mLineAfterTabStop.length();
                }
                mXOffsetSince = mTabStopEnd - caretCh();
                if (caretCh() < mTabStopBegin ||
                        caretCh() >  (mTabStopEnd+1)) {
                    mTabStopBegin = -1;
                }
            } else {
                if (mTabStopBegin>=0) {
                    invalidateLine(mTabStopY);
                    mTabStopBegin = -1;
                    clearUserCodeInTabStops();
                }
            }
        } else if (!selAvail() && mEditorSettings->highlightMathingBraces()){
            CharPos pos;
            //are there a brace char under caret?
            if (isBraceChar(charAt(caretPos()))) {
                pos=caretPos();
            } else if (isBraceChar(charAt(CharPos{caretCh()-1,caretLine()}))) {
                pos=CharPos{caretCh()-1,caretLine()};
            }
            if (pos.isValid()) {
                QSynedit::PTokenAttribute attr;
                QString token;
                QSynedit::TokenType tokenType;
                if (getTokenAttr(pos,token,attr,&tokenType)
                        && tokenType == QSynedit::TokenType::Symbol) {
                    CharPos complementCharPos = getMatchingBracket(pos);
                    if (!foldHidesLine(pos.line)
                            && !foldHidesLine(complementCharPos.line)) {
                        mHighlightCharPos1 = pos;
                        mHighlightCharPos2 = complementCharPos;
                        invalidateLine(mHighlightCharPos1.line);
                        invalidateLine(mHighlightCharPos2.line);
                    }
                }
            }
        }
    }

    if (changes.testFlag(QSynedit::StatusChange::CaretX)
            || changes.testFlag(QSynedit::StatusChange::CaretY)) {
        // Update the function tip
        if (mEditorSettings->showFunctionTips()) {
            updateFunctionTip(false);
            mFunctionTipTimer.stop();
            if (mEditorSettings->tipsDelay()>0)
                mFunctionTipTimer.start(500);
            else
                onFunctionTipsTimer();
        }
    }

    if (changes.testFlag(QSynedit::StatusChange::Selection)
            || changes.testFlag(QSynedit::StatusChange::CaretX)
            || changes.testFlag(QSynedit::StatusChange::CaretY)
            ) {
        if (!selAvail() && mEditorSettings->highlightCurrentWord()) {
            QString token;
            QSynedit::PTokenAttribute attri;
            QSynedit::TokenType tokenType;
            if (getTokenAttr(caretPos(), token,attri,&tokenType)
                && (
                    (tokenType==QSynedit::TokenType::Identifier)
                        || (tokenType == QSynedit::TokenType::Keyword)
                        || (tokenType == QSynedit::TokenType::Preprocessor))
                    && !token.isEmpty()
                    && cppIdStartCodePointLen(token, 0) > 0) {
                mCurrentHighlightedWord = token;
            } else {
                mCurrentHighlightedWord = "";
            }
        } else if (selAvail() && selBegin().line == selEnd().line) {
            QString token;
            QSynedit::PTokenAttribute attri;
            int start;
            QSynedit::PSyntaxState state;
            if (getTokenAttr(selBegin(), token,start, attri,state)
                    && selBegin().ch == start
                    && selEnd().ch == start+token.length()
                    ) {
                mCurrentHighlightedWord = token;
            } else {
                mCurrentHighlightedWord = "";
            }
        } else {
            mCurrentHighlightedWord = "";
        }

        if (mOldHighlightedWord != mCurrentHighlightedWord) {
            invalidate();
            mOldHighlightedWord = mCurrentHighlightedWord;
        }
    }

    if (changes.testFlag(QSynedit::StatusChange::ModifyChanged)
        || changes.testFlag(QSynedit::StatusChange::Modified)
        || changes.testFlag(QSynedit::StatusChange::Selection)
        || changes.testFlag(QSynedit::StatusChange::ReadOnlyChanged)) {
        if (!readOnly())
            initAutoBackup();
    }
}

void Editor::onGutterClicked(Qt::MouseButton button, int , int , int line)
{
    if (button == Qt::LeftButton) {
        if (isC_CPP_ASMSourceFile(mFileType)
                || isC_CPPHeaderFile(mFileType))
            toggleBreakpoint(line);
    }
}

void Editor::onTipEvalValueReady(const QString& value)
{
    if (mCurrentWord == mCurrentDebugTipWord) {
        QString newValue;
        if (value.length()>100) {
            newValue = value.left(100) + "...";
        } else {
            newValue = value;
        }
        QToolTip::showText(QCursor::pos(), mCurrentDebugTipWord + " = " + newValue, this);
    }
    Q_ASSERT(mEvalTipReadyCallback!=nullptr);
    mEvalTipReadyCallback(this);
}

void Editor::onFunctionTipsTimer()
{
    mFunctionTipTimer.stop();
    updateFunctionTip(true);
}

void Editor::onAutoBackupTimer()
{
    if (!mAutoBackupEnabled)
        return;
    if (mBackupTime>lastModifyTime())
        return;
    QDateTime current=QDateTime::currentDateTime();
    if (lastModifyTime().secsTo(current) <= 3)
        return;
    saveAutoBackup();
}

void Editor::onTooltipTimer()
{
    if (mHoverModifiedLine != -1)
        return;

    CharPos p;
    QPoint pos = mapFromGlobal(QCursor::pos());
    TipType reason = getTipType(pos,p);
    PSyntaxIssue pError;
    int line ;
    if (reason == TipType::Error) {
        pError = getSyntaxIssueAtPosition(p);
    } else if (pointToLine(pos,line)) {
        //issue tips is prefered
        PSyntaxIssueList issues = getSyntaxIssuesAtLine(line);
        if (issues && !issues->isEmpty()) {
            reason = TipType::Error;
            pError = issues->front();
        }
    }
    if (reason == TipType::Number) {
        if (!QSynedit::isAssemblyLanguage(syntaxer()->language())) {
            reason=TipType::None;
        }
    }


    // Get subject
    CharPos pBeginPos,pEndPos;
    QString s;
    QStringList expression;
    switch (reason) {
    case TipType::Include:
        if (mParser) {
            s = lineText(p.line);
        }
        break;
    case TipType::Identifier:
        if (mCanShowEvalTipFunc && mCanShowEvalTipFunc()) {
            s = getWordAtPosition(this,p, pBeginPos,pEndPos, WordPurpose::wpEvaluation); // debugging
        } else if (!completionPopupVisible()
                 && !headerCompletionPopupVisible()) {
            expression = CppExpressionExtractor::extract(this, syntaxer(), p);
            s = expression.join(""); // information during coding
        }
        break;
    case TipType::Keyword:
        if (QSynedit::isAssemblyLanguage(syntaxer()->language())) {
            if (!completionPopupVisible()
                 && !headerCompletionPopupVisible()) {
                s = tokenAt(p);
            }
        }
        break;
    case TipType::Selection:
        s = selText(); // when a selection is available, always only use that
        break;
    case TipType::Error:
        s = pError->token;
        break;
    case TipType::Number:
        if (!completionPopupVisible()
             && !headerCompletionPopupVisible()) {
            QSynedit::PTokenAttribute attr;
            int start;
            if (getTokenAttr(p,s,start,attr)) {
                QString lineText=this->lineText(p.line);
                int idx=start-2;
                if (idx>=0 && idx<lineText.length() && lineText[idx]=='-')
                    s='-'+s;
            }
        }
        break;
    case TipType::None:
        cancelHint();
        mCurrentWord = "";
        mCurrentTipType = TipType::None;
        return;
    }

    s = s.trimmed();
    // Remove hint
    cancelHint();
    mCurrentWord = s;
    mCurrentTipType = reason;

    // Determine what to do with subject
    QString hint = "";
    switch (reason) {
    case TipType::Include:
        if (mEditorSettings->enableHeaderToolTips()
                && mParser)
            hint = getHeaderFileHint(s, mParser->isIncludeNextLine(s));
        break;
        if (mEditorSettings->enableHeaderToolTips())
            hint = getHeaderFileHint(s, true);
        break;
    case TipType::Identifier:
    case TipType::Selection:
        if (!completionPopupVisible()
                && !headerCompletionPopupVisible()) {
            if (mCanShowEvalTipFunc && mCanShowEvalTipFunc()
                    && (mEditorSettings->enableDebugTooltips())) {
                if (QFileInfo::exists(mFilename)) {
                    showDebugHint(s,p.line);
                }
            } else if (mEditorSettings->enableIdentifierToolTips()) {
                hint = getParserHint(expression, p);
            }
        }
        break;
    case TipType::Number:
        if (QSynedit::isAssemblyLanguage(syntaxer()->language())) {
            bool neg=false;
            qlonglong val;
            bool ok;
            if (s.startsWith("-")) {
                s=s.mid(1);
                neg=true;
            }
            if (s.startsWith("0x")) {
                val=s.toLongLong(&ok,16);
            } else {
                val=s.toLongLong(&ok,10);
            }
            if (ok) {
                if (neg)
                    val = -val;
                hint=tr("hex: %1").arg((qulonglong)val,0,16)
                        +"<br />"
                     +tr("dec: %1").arg(val,0,10);
            }
        }
        break;
    case TipType::Keyword:
        if (mEditorSettings->enableIdentifierToolTips()) {
            if (QSynedit::isAssemblyLanguage(syntaxer()->language())) {
                hint = QSynedit::ASMSyntaxer::Instructions.value(s.toLower(),"");
            }
        }
        break;
    case TipType::Error:
        if (mEditorSettings->enableIssueToolTips())
            hint = getErrorHint(pError);
        break;
    default:
        break;
    }
//        qDebug()<<"hint:"<<hint;
    if (!hint.isEmpty()) {
        //            QApplication* app = dynamic_cast<QApplication *>(QApplication::instance());
        //            if (app->keyboardModifiers().testFlag(Qt::ControlModifier)) {
        if (mFunctionTooltip) mFunctionTooltip->hide();
        QToolTip::showText(mapToGlobal(pos),hint,this);
    }
}

void Editor::onParseFinished()
{
    mIdCache.clear();
    invalidateAllNonTempLineWidth();
    invalidate();
}

void Editor::setCppParser(PCppParser parser)
{
    if (parser == mParser)
        return;
    if (mParser) {
        disconnect(mParser.get(),
                &CppParser::parseFinished,
                this,
                &Editor::onParseFinished);
        mParser->invalidateFile(mFilename);
    }
    mParser = parser;
    if (mParser) {
        connect(mParser.get(),
                &CppParser::parseFinished,
                this,
                &Editor::onParseFinished);
    }
    //todo:
}

bool Editor::completionPopupVisible() const
{
    return mCompletionPopup && mCompletionPopup->isVisible();
}

bool Editor::headerCompletionPopupVisible() const
{
    return mHeaderCompletionPopup && mHeaderCompletionPopup->isVisible();
}

bool Editor::functionTooltipVisible() const
{
    return mFunctionTooltip && mFunctionTooltip->isVisible();
}

bool Editor::isBraceChar(QChar ch) const
{
    switch( ch.unicode()) {
    case '{':
    case '}':
    case '[':
    case ']':
    case '(':
    case ')':
        return true;
    default:
        return false;
    }
}

bool Editor::shouldOpenInReadonly()
{
    if (inProject())
        return false;
    return mEditorSettings->readOnlySytemHeader()
                && mParser && (mParser->isSystemHeaderFile(mFilename) || mParser->isProjectHeaderFile(mFilename));
}

void Editor::resetBookmarks(BookmarkModel *model)
{
    mBookmarkLines=model->bookmarksInFile(mFilename,inProject());
    invalidate();
}

void Editor::resetBreakpoints(BreakpointModel *model)
{
    mBreakpointLines.clear();
    foreach (const PBreakpoint& breakpoint, model->breakpoints(inProject())) {
        if (breakpoint->filename == mFilename) {
            mBreakpointLines.insert(breakpoint->line);
        }
    }
    invalidate();
}

bool Editor::notParsed()
{
    if (!mParser)
        return true;
    return mParser->findFileInfo(mFilename)==nullptr;
}

void Editor::breakLine()
{
    processCommand(QSynedit::EditCommand::LineBreak);
}

void Editor::deleteWord()
{
    processCommand(QSynedit::EditCommand::DeleteWord);
}

void Editor::deleteToWordStart()
{
    processCommand(QSynedit::EditCommand::DeleteWordStart);
}

void Editor::deleteToWordEnd()
{
    processCommand(QSynedit::EditCommand::DeleteWordEnd);
}

void Editor::deleteLine()
{
    processCommand(QSynedit::EditCommand::DeleteLine);
}

void Editor::duplicate()
{
    processCommand(QSynedit::EditCommand::Duplicate);
}

void Editor::deleteToEOL()
{
    processCommand(QSynedit::EditCommand::DeleteEOL);
}

void Editor::deleteToBOL()
{
    processCommand(QSynedit::EditCommand::DeleteBOL);
}

void Editor::gotoBlockStart()
{
    processCommand(QSynedit::EditCommand::BlockStart);
}

void Editor::gotoBlockEnd()
{
    processCommand(QSynedit::EditCommand::BlockEnd);
}

void Editor::showCodeCompletion()
{
    if (!mCodeCompletionEnabled)
        return;

    if (mParser) {
        if (mParser->isIncludeLine(lineText())) {
            // is a #include line
            showHeaderCompletion(false);
        } else {
            updateCompletionAt(caretPos(), true);
        }
    } else {
        showCompletion("",true,CodeCompletionType::KeywordsOnly);
    }
}

QStringList Editor::getOwnerExpressionAndMemberAtPositionForCompletion(
        const CharPos &pos,
        QString &memberOperator,
        QStringList &memberExpression)
{
    QStringList expression = CppExpressionExtractor::extract(this, syntaxer(), pos);
    // *(Deference) and &(Address-of) has low precedence than '.'/'->',
    //  so don't includes them in the owner expression in comletion calculation
    while (!expression.isEmpty() && (expression.front()=='*' || expression.front()=='&'))
        expression.pop_front();
    return getOwnerExpressionAndMember(expression,memberOperator,memberExpression);
}

QString Editor::getWordForCompletionSearch(const CharPos &pos,bool permitTilde)
{
    QString result = "";
    QString s;

    s = lineText(pos.line);
    int len = s.length();

    int wordBegin = pos.ch - 1 ; //BufferCoord::Char starts with 1
    int wordEnd = pos.ch - 1 ;

    while ((wordBegin >= 0) && (wordBegin<len)) {
        if (isIdentChar(s[wordBegin])) {
            wordBegin--;
        } else if (permitTilde && s[wordBegin] == '~') { // allow destructor signs
            wordBegin--;
        } else
            break;
    }
    // Get end result
    return s.mid(wordBegin+1, wordEnd - wordBegin);
}

QChar Editor::getCurrentChar()
{
    return charAt(caretPos());
}

bool Editor::handleSymbolCompletion(QChar key)
{
    if (!mEditorSettings->completeSymbols())
        return false;
    if (!insertMode())
        return false;

    //todo: better methods to detect current caret type
    QuoteStatus status = QuoteStatus::NotQuote;
    if (selAvail()) {
        switch(key.unicode()) {
        case '(':
            if (mEditorSettings->completeParenthese()) {
                return handleParentheseCompletionForSelection();
            }
            break;
        case '[':
            if (mEditorSettings->completeBracket()) {
                return handleBracketCompletionForSelection();
            }
            break;
        case '{':
            if (mEditorSettings->completeBrace()) {
                return handleBraceCompletion(status);
            }
            break;
        case '\'':
            if (mEditorSettings->completeSingleQuote()) {
                return handleSingleQuoteCompletion(status);
            }
            break;
        case '\"':
            if (mEditorSettings->completeDoubleQuote()) {
                return handleDoubleQuoteCompletion(status);
            }
            break;
        }
    } else {
        bool inComment = false;
        bool inNumber = false;
        if (caretCh() <= 0) {
            if (caretLine()>0) {
                QSynedit::PSyntaxer pSyntaxer = syntaxer()->createInstance();
                startParseLine(pSyntaxer.get(), caretLine(), "");
                inComment = pSyntaxer->isCommentNotFinished(pSyntaxer->getState());
            }
        } else {
            CharPos  highlightPos = CharPos{caretCh()-1, caretLine()};
            // Check if that line is highlighted as  comment
            QSynedit::PTokenAttribute attr;
            QString token;
            QSynedit::PSyntaxState syntaxState;
            QSynedit::TokenType tokenType;
            if (getTokenAttr(highlightPos, token, attr, syntaxState, &tokenType)) {
                inComment = syntaxer()->isCommentNotFinished(syntaxState);
                inNumber = tokenType == QSynedit::TokenType::Number;
            }
        }
        if (inComment)
            return false;
        if (inNumber && key == '\'')
            return false;
        status = getQuoteStatus();
        if (status == QuoteStatus::SingleQuoteEscape || status == QuoteStatus::DoubleQuoteEscape)
            return false;
        if (status == QuoteStatus::SingleQuote && key != '\'')
            return false;
        if (status == QuoteStatus::DoubleQuote && key != '\"')
            return false;
        if (status == QuoteStatus::RawStringEnd && key != '\"' && key != ')')
            return false;
        if (status == QuoteStatus::RawString && key != '(')
            return false;
        switch(key.unicode()) {
        case '(':
            if (mEditorSettings->completeParenthese()) {
                return handleParentheseCompletion();
            }
            break;
        case ')':
            if (selAvail())
                return false;
            if (mEditorSettings->completeParenthese() && mEditorSettings->overwriteSymbols()) {
                return handleParentheseSkip(status);
            }
            break;
        case '[':
            if (mEditorSettings->completeBracket()) {
                return handleBracketCompletion();
            }
            break;
        case ']':
            if (selAvail())
                return false;
            if (mEditorSettings->completeBracket() && mEditorSettings->overwriteSymbols()) {
                return handleBracketSkip(status);
            }
            break;
        case '*':
            status = getQuoteStatus();
            if (mEditorSettings->completeComment() && (status == QuoteStatus::NotQuote)) {
                return handleMultilineCommentCompletion(status);
            }
            break;
        case '{':
            if (mEditorSettings->completeBrace()) {
                return handleBraceCompletion(status);
            }
            break;
        case '}':
            if (selAvail())
                return false;
            if (mEditorSettings->completeBrace() && mEditorSettings->overwriteSymbols()) {
                return handleBraceSkip(status);
            }
            break;
        case '\'':
            if (mEditorSettings->completeSingleQuote()) {
                return handleSingleQuoteCompletion(status);
            }
            break;
        case '\"':
            if (mEditorSettings->completeDoubleQuote()) {
                return handleDoubleQuoteCompletion(status);
            }
            break;
        case '<':
            if (selAvail())
                return false;
            if (!mParser || !mParser->isIncludeLine(lineText()))
                return false;
            if (mEditorSettings->completeGlobalInclude()) { // #include <>
                return handleGlobalIncludeCompletion(status);
            }
            break;
        case '>':
            if (selAvail())
                return false;
            if (!mParser || !mParser->isIncludeLine(lineText()))
                return false;
            if (mEditorSettings->completeGlobalInclude() && mEditorSettings->overwriteSymbols()) { // #include <>
                return handleGlobalIncludeSkip(status);
            }
            break;
        case ';':
            if (selAvail())
                return false;
            if (mEditorSettings->overwriteSymbols()) {
                return handleSemiColonSkip(status);
            }
            break;
        case ',':
            if (selAvail())
                return false;
            if (mEditorSettings->overwriteSymbols()) {
                return handlePeriodSkip(status);
            }
            break;
        }
    }

    return false;
}

bool Editor::handleParentheseCompletion()
{
    Q_ASSERT(!selAvail());
    beginEditing();
    setSelText("()");
    int oldCaretX = caretCh();
    setCaretCh(oldCaretX-1);
    endEditing();
    return true;
}

bool Editor::handleParentheseCompletionForSelection()
{
    Q_ASSERT(selAvail());
    QString text=selText();
    beginEditing();
    setSelText('('+text+')');
    endEditing();
    return true;
}

bool Editor::handleParentheseSkip(QuoteStatus status)
{
    Q_ASSERT(lineCount()!=0);
    Q_ASSERT(!selAvail());
    if (getCurrentChar() != ')')
        return false;
    setCaretCh(caretCh()+1);
    return true;
}

bool Editor::handleBracketCompletion()
{
    Q_ASSERT(!selAvail());
    beginEditing();
    setSelText("[]");
    int oldCaretX = caretCh();
    setCaretCh(oldCaretX-1);
    endEditing();
    return true;
}

bool Editor::handleBracketCompletionForSelection()
{
    Q_ASSERT(selAvail());
    QString text=selText();
    beginEditing();
    setSelText('['+text+']');
    endEditing();
    return true;
}

bool Editor::handleBracketSkip(QuoteStatus status)
{
    Q_ASSERT(lineCount()!=0);
    Q_ASSERT(!selAvail());
    if (getCurrentChar() != ']')
        return false;
    setCaretCh(caretCh()+1);
    return true;
}

bool Editor::handleMultilineCommentCompletion(QuoteStatus status)
{
    Q_ASSERT(!selAvail());
    if (status!=QuoteStatus::NotQuote)
        return false;
    if ((caretCh()-1>=0) && ( charAt(CharPos{caretCh()-1,caretLine()}) == '/')) {
        beginEditing();
        setSelText("**/");
        int oldCaretX = caretCh();
        setCaretCh(oldCaretX-2);
        endEditing();
        return true;
    }
    return false;
}

bool Editor::handleBraceCompletion(QuoteStatus status)
{
    bool addSemicolon=false;
    CharPos p;
    if (selAvail())
        p = selBegin();
    else
        p = caretPos();
    QString lineContent = lineText(p.line).left(p.ch).trimmed();
    int i = p.line;
    while ((lineContent.isEmpty()) && (i>=0)) {
        lineContent=lineText(i).trimmed();
        i--;
    }
    if (
        ( ( (lineContent.startsWith("struct") && !lineContent.endsWith(")"))
          || lineContent.startsWith("class")
          || (lineContent.startsWith("union") && !lineContent.endsWith(")"))
          || lineContent.startsWith("typedef")
          || lineContent.startsWith("public")
          || lineContent.startsWith("private")
          || (lineContent.startsWith("enum") && !lineContent.endsWith(")")) )
          && !lineContent.contains(';')
        ) || lineContent.endsWith('=')) {
        addSemicolon = true;
    }

    if (selAvail())
        p = selEnd();
    else
        p = caretPos();
    if (charAt(p) == ';')
        addSemicolon = false;

    beginEditing();
    if (!selAvail()) {
        QString s;
        if (addSemicolon)
            s = "{};";
        else
            s = "{}";
        setSelText(s);
        int oldCaretX = caretCh();
        setCaretCh(oldCaretX-s.length()+1);
    } else {
        QString text = selText();
        CharPos oldSelBegin = selBegin();
        CharPos oldSelEnd = selEnd();
        bool shouldBreakLine = false;
        bool shouldAddEndLine = false;
        QString s1=lineText(oldSelBegin.line).left(oldSelBegin.ch).trimmed();

        if (s1.isEmpty() ) {
            QString s2 = lineText(oldSelEnd.line);
            if (s2.left(oldSelEnd.ch).trimmed().isEmpty()) {
                shouldBreakLine = true;
            } else if (oldSelEnd.ch >= trimRight(s2).length()) {
                shouldBreakLine = true;
            }
            if (shouldBreakLine)
                shouldAddEndLine = !s2.mid(oldSelEnd.ch).trimmed().isEmpty();
        }
        if (shouldBreakLine) {
            text = "{" + lineBreak() + text;
            if (!trimRight(text).endsWith(lineBreak())) {
                text.append(lineBreak());
            }
        } else {
            text = "{"+text+"";
        }
        if (addSemicolon)
            text.append("};");
        else
            text.append("}");
        if (shouldAddEndLine)
            text.append(lineBreak());
        setSelText(text);
    }
    endEditing();
    return true;
}

bool Editor::handleBraceSkip(QuoteStatus status)
{
    Q_ASSERT(lineCount()!=0);
    Q_ASSERT(!selAvail());
    if (getCurrentChar() != '}')
        return false;

    setCaretCh(caretCh()+1);
    return true;
}

bool Editor::handleSemiColonSkip(QuoteStatus status)
{
    Q_ASSERT(!selAvail());
    if (status!=QuoteStatus::NotQuote)
        return false;
    if (getCurrentChar() != ';')
        return false;
    setCaretCh(caretCh()+1);
    return true;
}

bool Editor::handlePeriodSkip(QuoteStatus status)
{
    Q_ASSERT(!selAvail());
    if (status!=QuoteStatus::NotQuote)
        return false;
    if (getCurrentChar() != ',')
        return false;
    setCaretCh(caretCh()+1);
    return true;
}

bool Editor::handleSingleQuoteCompletion(QuoteStatus status)
{
    QChar ch = getCurrentChar();
    if (selAvail()) {
        QString text=selText();
        setSelText('\''+text+'\''); //use setSelText to break group undo
        return true;
    } else if ((ch == '\'') && (status == QuoteStatus::SingleQuote)) {
        setCaretPos( CharPos{caretCh() + 1, caretLine()}); // skip over
        return true;
    } else if (status == QuoteStatus::NotQuote) {
        // insert ''
        beginEditing();
        setSelText("\'\'"); //use setSelText to break group undo
        int oldCaretX = caretCh();
        setCaretCh(oldCaretX-1);
        endEditing();
        return true;
    }
    return false;
}

bool Editor::handleDoubleQuoteCompletion(QuoteStatus status)
{
    QChar ch = getCurrentChar();
    if (selAvail()) {
            QString text=selText();
            setSelText('"'+text+'"'); //use setSelText to break group undo
            return true;
    } else if ((ch == '"') && (status == QuoteStatus::DoubleQuote || status == QuoteStatus::RawStringEnd)
            && !selAvail()) {
        setCaretPos( CharPos{caretCh() + 1, caretLine()}); // skip over
        return true;
    } else if (status == QuoteStatus::NotQuote) {
        // insert ""
        beginEditing();
        setSelText("\"\""); //use setSelText to break group undo
        int oldCaretX = caretCh();
        setCaretCh(oldCaretX-1);
        endEditing();
        return true;
    }
    return false;
}

bool Editor::handleGlobalIncludeCompletion(QuoteStatus status)
{
    if (status != QuoteStatus::NotQuote)
        return false;
    if (selAvail())
        return false;
    beginEditing();
    setSelText("<>");
    int oldCaretX = caretCh();
    setCaretCh(oldCaretX-1);
    endEditing();
    return true;
}

bool Editor::handleGlobalIncludeSkip(QuoteStatus status)
{
    if (status != QuoteStatus::NotQuote)
        return false;
    if (getCurrentChar()!='>')
        return false;
    setCaretPos(CharPos{caretCh()+1, caretLine()}); // skip over
    return true;
}

Editor::LexicalPosition Editor::lexicalPositionAt(const QSynedit::CharPos &pos) const
{
    LexicalPosition result{LexicalRegion::Code, -1, -1, true};
    if (pos.line < 0 || pos.line >= lineCount() || pos.ch <= 0)
        return result;
    QSynedit::PSyntaxer syntaxer = this->syntaxer()->createInstance();
    const QVector<CompletionToken> tokens = completionTokens(this, syntaxer, pos.line);
    int target = pos.ch - 1;
    for (const CompletionToken &token : tokens) {
        if (target < token.start || target >= token.end)
            continue;
        result.tokenStart = token.start;
        result.tokenEnd = token.end;
        result.tokenClosed = completionTokenClosed(token);
        if (token.commentRegion || token.type == QSynedit::TokenType::Comment)
            result.region = LexicalRegion::Comment;
        else if (token.stringRegion)
            result.region = LexicalRegion::StringLiteral;
        else if (token.characterRegion)
            result.region = LexicalRegion::CharacterLiteral;
        else if (token.type == QSynedit::TokenType::Preprocessor)
            result.region = LexicalRegion::Preprocessor;
        else
            result.region = LexicalRegion::Code;
        break;
    }
    return result;
}

Editor::CompletionContext Editor::completionContextAt(const QSynedit::CharPos &pos) const
{
    if (!mParser || pos.line < 0 || pos.line >= lineCount() || pos.ch <= 0)
        return {CompletionContextKind::None, {}};
    if (mParser->isIncludeLine(lineText(pos.line)))
        return {CompletionContextKind::HeaderName, {}};

    LexicalPosition lexical = lexicalPositionAt(pos);
    if (lexical.region == LexicalRegion::Comment) {
        QString text = lineText(pos.line).left(pos.ch);
        int at = text.lastIndexOf('@');
        if (at >= 0) {
            QString suffix = text.mid(at + 1);
            bool identifier = true;
            for (const QChar &ch : suffix)
                identifier = identifier && (isIdentChar(ch) || ch == '@');
            if (identifier)
                return {CompletionContextKind::DocumentationTag, {}};
        }
        return {CompletionContextKind::InComment, {}};
    }
    if (lexical.region == LexicalRegion::StringLiteral)
        return {CompletionContextKind::InStringLiteral, {}};
    if (lexical.region == LexicalRegion::CharacterLiteral)
        return {CompletionContextKind::InCharacterLiteral, {}};

    QSynedit::PSyntaxer syntaxer = this->syntaxer()->createInstance();
    const QVector<CompletionToken> tokens = completionTokens(this, syntaxer, pos.line);
    int target = pos.ch - 1;
    int current = -1;
    for (int i = 0; i < tokens.size(); ++i) {
        if (target >= tokens[i].start && target < tokens[i].end) {
            current = i;
            break;
        }
    }
    if (current < 0)
        return {CompletionContextKind::Expression, {}};
    int previous = previousCompletionToken(tokens, current);
    if (tokens[current].type == QSynedit::TokenType::Space && previous >= 0) {
        current = previous;
        previous = previousCompletionToken(tokens, current);
    }
    if (current < 0)
        return {CompletionContextKind::Expression, {}};

    if (tokens[current].type == QSynedit::TokenType::Preprocessor)
        return {CompletionContextKind::PreprocessorDirective, {}};
    if (completionTokenHasLiteralSuffix(tokens[current]))
        return {CompletionContextKind::LiteralOperatorName, {}};
    if (previous >= 0 && tokens[previous].type == QSynedit::TokenType::Preprocessor
            && (tokens[previous].text == "#ifdef" || tokens[previous].text == "#ifndef"
                || tokens[previous].text == "#undef")) {
        return {CompletionContextKind::MacroName, {}};
    }
    if (previous >= 0) {
        const QString &word = tokens[previous].text;
        if (word == "typedef" || CppTypeQualifiers.contains(word))
            return {CompletionContextKind::TypeName, word};
        if (word == "using")
            return {CompletionContextKind::UsingName, word};
        if (word == "long" || word == "short"
                || word == "signed" || word == "unsigned") {
            return {CompletionContextKind::KeywordContinuation, word};
        }
        if (word == "namespace")
            return {CompletionContextKind::NamespaceName, {}};
        if (word == "goto")
            return {CompletionContextKind::LabelName, {}};
        if ((tokens[previous].type == QSynedit::TokenType::String
             || tokens[previous].type == QSynedit::TokenType::Character
             || tokens[previous].type == QSynedit::TokenType::Number)
                && tokens[previous].end == tokens[current].start
                && completionTokenEndsLiteral(tokens[previous])) {
            return {CompletionContextKind::LiteralOperatorName, {}};
        }
    }

    auto isMemberOperator = [](const QString &text) {
        return text == "." || text == "->" || text == "::";
    };
    int operatorIndex = -1;
    if (isMemberOperator(tokens[current].text))
        operatorIndex = current;
    else if (previous >= 0 && isMemberOperator(tokens[previous].text))
        operatorIndex = previous;
    if (operatorIndex >= 0) {
        if (tokens[operatorIndex].text == "::") {
            int statementStart = 0;
            for (int i = 0; i < operatorIndex; ++i) {
                if (tokens[i].text == ";" || tokens[i].text == "{"
                        || tokens[i].text == "}") {
                    statementStart = i + 1;
                }
            }
            while (statementStart < operatorIndex
                   && (tokens[statementStart].type == QSynedit::TokenType::Space
                       || tokens[statementStart].type == QSynedit::TokenType::Comment)) {
                ++statementStart;
            }
            int second = statementStart + 1;
            while (second < operatorIndex
                   && (tokens[second].type == QSynedit::TokenType::Space
                       || tokens[second].type == QSynedit::TokenType::Comment)) {
                ++second;
            }
            if (second < operatorIndex && tokens[statementStart].text == "using"
                    && tokens[second].text == "namespace") {
                return {CompletionContextKind::NamespaceName, {}};
            }
        }
        return {CompletionContextKind::MemberName, {}};
    }

    if (tokens[current].type == QSynedit::TokenType::Identifier) {
        QSet<int> starts{0};
        for (int i = 0; i < current; ++i) {
            if (tokens[i].text == ";" || tokens[i].text == "{" || tokens[i].text == "}"
                    || tokens[i].text == "(" || tokens[i].text == ","
                    || tokens[i].text == ":") {
                starts.insert(i + 1);
            }
        }
        bool declarator = false;
        for (int start : starts) {
            QString statementText;
            int currentOffset = -1;
            for (int i = start; i <= current; ++i) {
                if (tokens[i].type == QSynedit::TokenType::Space
                        || tokens[i].type == QSynedit::TokenType::Comment) {
                    continue;
                }
                if (!statementText.isEmpty())
                    statementText += ' ';
                if (i == current)
                    currentOffset = statementText.size();
                statementText += tokens[i].text;
            }
            if (currentOffset < 0)
                continue;
            statementText += ';';
            CppTokenizer tokenizer;
            tokenizer.tokenize({statementText});
            QVector<PreprocessedToken> tokenViews = toTokenList(tokenizer.tokens());
            TokenCursor cursor(tokenViews);
            CppDeclarationParser parser(cursor, mParser->parsingOptions());
            DeclarationInfo declaration;
            if (!parser.parseDeclaration(declaration))
                continue;
            for (const DeclaratorInfo &candidate : declaration.declarators) {
                if (candidate.name != tokens[current].text)
                    continue;
                if ((candidate.namePosition.line == 0
                     && candidate.namePosition.column == currentOffset)
                        || !candidate.qualifier.isEmpty()) {
                    declarator = true;
                    break;
                }
            }
            if (declarator)
                break;
        }
        if (declarator) {
            PStatement scope = mParser->findScopeStatement(mFilename, pos.line, pos.ch);
            while (scope && scope->kind == StatementKind::Block)
                scope = scope->parentScope.lock();
            if (!scope || scope->kind == StatementKind::Namespace
                    || scope->kind == StatementKind::Class) {
                return {CompletionContextKind::FunctionDefinitionName, {}};
            }
            return {CompletionContextKind::DeclaratorName, {}};
        }
    }
    return {CompletionContextKind::Expression, {}};
}

void Editor::updateCompletionAt(const QSynedit::CharPos &pos, bool explicitRequest)
{
    if (explicitRequest) {
        showCompletion("", true, CodeCompletionType::Normal);
        return;
    }
    CompletionContext context = completionContextAt(pos);
    switch (context.kind) {
    case CompletionContextKind::HeaderName:
        showHeaderCompletion(false);
        break;
    case CompletionContextKind::PreprocessorDirective:
    case CompletionContextKind::DocumentationTag:
    case CompletionContextKind::Expression:
    case CompletionContextKind::MemberName:
        showCompletion("", false, CodeCompletionType::Normal);
        break;
    case CompletionContextKind::TypeName:
        showCompletion(context.prefix, false, CodeCompletionType::Types);
        break;
    case CompletionContextKind::KeywordContinuation:
        showCompletion(context.prefix, false, CodeCompletionType::ComplexKeyword);
        break;
    case CompletionContextKind::UsingName:
        showCompletion("", false, CodeCompletionType::UsingDeclaration);
        break;
    case CompletionContextKind::NamespaceName:
        showCompletion("", false, CodeCompletionType::Namespaces);
        break;
    case CompletionContextKind::LabelName:
        showCompletion("", false, CodeCompletionType::Labels);
        break;
    case CompletionContextKind::MacroName:
        showCompletion("", false, CodeCompletionType::Macros);
        break;
    case CompletionContextKind::LiteralOperatorName:
        showCompletion("", false, CodeCompletionType::LiteralOperators);
        break;
    case CompletionContextKind::FunctionDefinitionName:
        showCompletion("", false, CodeCompletionType::FunctionWithoutDefinition);
        break;
    case CompletionContextKind::None:
    case CompletionContextKind::InStringLiteral:
    case CompletionContextKind::InCharacterLiteral:
    case CompletionContextKind::InComment:
    case CompletionContextKind::DeclaratorName:
        break;
    }
}

bool Editor::handleCodeCompletion(QChar key)
{
    if (!mCompletionPopup || !mCompletionPopup->isEnabled())
        return false;
    if (mParser) {
        switch(key.unicode()) {
        case '.':
            processCommand(QSynedit::EditCommand::Input, key);
            updateCompletionAt(caretPos());
            return true;
        case '>':
            processCommand(QSynedit::EditCommand::Input, key);
            if ((caretCh() > 1) && (lineText().length() >= 2) &&
                    (lineText()[caretCh() - 2] == '-'))
                updateCompletionAt(caretPos());
            return true;
        case ':':
            processCommand(QSynedit::EditCommand::Input,':');
            //setSelText(key);
            if ((caretCh() > 1) && (lineText().length() >= 2) &&
                    (lineText()[caretCh() - 2] == ':'))
                updateCompletionAt(caretPos());
            return true;
        case '/':
        case '\\':
            processCommand(QSynedit::EditCommand::Input, key);
            if (mParser->isIncludeLine(lineText()))
                updateCompletionAt(caretPos());
            return true;
        default:
            return false;
        }
    }
    return false;
}

ParserLanguage Editor::calcParserLanguage() const
{
#ifdef ENABLE_SDCC
    if (mGetCompilerTypeForEditorFunc && mGetCompilerTypeForEditorFunc(this) == CompilerType::SDCC)
        return ParserLanguage::SDCC;
#endif
    switch(mFileType) {
    case FileType::CppSource:
        return ParserLanguage::CPlusPlus;
    case FileType::CSource:
        return ParserLanguage::C;
    case FileType::CCppHeader:
    {
        FileType contextFileType = getFileType(mContextFile);
        if (contextFileType==FileType::CppSource)
            return ParserLanguage::CPlusPlus;
        else if (contextFileType == FileType::CSource)
            return ParserLanguage::C;
    }
        return (mEditorSettings->defaultFileCpp())?ParserLanguage::CPlusPlus:ParserLanguage::C;
    default:
        return ParserLanguage::None;
    }
}

Editor::QuoteStatus Editor::getQuoteStatus()
{
    if (syntaxer()->language()==QSynedit::ProgrammingLanguage::CPP) {
        std::shared_ptr<const QSynedit::CppSyntaxer> cppSyntaxer = std::dynamic_pointer_cast<const QSynedit::CppSyntaxer>(syntaxer());
        QSynedit::PSyntaxState state;

        //raw string end must be determined with the following '"'
        QString token;
        QSynedit::PTokenAttribute attribute;
        if (getTokenAttr(caretPos(),token,attribute,state)
                && cppSyntaxer->isRawStringEnd(state))
            return QuoteStatus::RawStringEnd;

        QString s = lineText().mid(0,caretCh());
        state = calcSyntaxStateAtLine(caretLine(), s, false);
        if (syntaxer()->isStringNotFinished(state)) {
            if (cppSyntaxer->isStringEscaping(state))
                return QuoteStatus::DoubleQuoteEscape;
            else
                return QuoteStatus::DoubleQuote;
        }
        if (cppSyntaxer->isCharNotFinished(state)) {
            if (cppSyntaxer->isCharEscaping(state))
                return QuoteStatus::SingleQuoteEscape;
            else
                return QuoteStatus::SingleQuote;
        }
        if (cppSyntaxer->isRawStringNoEscape(state))
            return QuoteStatus::RawStringNoEscape;
        if (cppSyntaxer->isRawStringStart(state))
            return QuoteStatus::RawString;
    }
    return QuoteStatus::NotQuote;
}

void Editor::reparse()
{
    if (!mAutoReparseEnabled || !mInited || !mCodeCompletionEnabled || !mParser)
        return;
    Q_ASSERT(syntaxer()->language() == QSynedit::ProgrammingLanguage::CPP);
    mLineCount = lineCount();
    mModifiedYetNotReparse = false;
    ++mReparseRequestCount;
    CppParser::parseFileNonBlocking(mParser, mFilename, mContextFile);
}

void Editor::refreshAnalysis()
{
    reparse();
    checkSyntaxInBack();
    reparseTodo();
}

void Editor::reparseTodo()
{
    if (!mAutoReparseEnabled)
        return;
    if (mEditorSettings->parseTodos())
        emit parseTodoRequested(mFilename, inProject());
}

void Editor::insertString(const QString &value, bool moveCursor)
{
    beginEditing();
    auto action = finally([this]{
        endEditing();
    });

    CharPos oldCursorPos = caretPos();
    setSelText(value);
    if (!moveCursor) {
        setCaretPos(oldCursorPos);
    }
}

void Editor::insertCodeSnippet(const QString &code)
{
    clearUserCodeInTabStops();
    mXOffsetSince = 0;
    mTabStopBegin = -1;
    mTabStopEnd = -1;
    mTabStopY =0;
    mLineBeforeTabStop = "";
    mLineAfterTabStop = "";
    // prevent lots of repaints
    beginEditing();
    auto action = finally([this]{
        endEditing();
    });
    if (selAvail())
        setSelText("");
    QStringList sl = textToLines(parseMacros(code, mGetMacroVarsFunc));
    int lastI=0;
//    int spaceCount = GetLeftSpacing(
//                leftSpaces(lineText()),true).length();
    QStringList newSl;
    for (int i=0;i<sl.count();i++) {
        int lastPos = 0;
        QString s = sl[i];
        if (i>0)
            lastPos = countLeadingWhitespaceChars(s);
        while (true) {
            int insertPos = s.indexOf(USER_CODE_IN_INSERT_POS);
            if (insertPos < 0) // no %INSERT% macro in this line now
                break;
            PTabStop p = std::make_shared<TabStop>();
            s.remove(insertPos, QString(USER_CODE_IN_INSERT_POS).length());
            //insertPos--;
            p->x = insertPos - lastPos;
            p->endX = p->x ;
            p->y = i - lastI;
            lastPos = insertPos;
            lastI = i;
            mUserCodeInTabStops.append(p);
        }
        lastPos = 0;
        if (i>0)
            lastPos = countLeadingWhitespaceChars(s);
        while (true) {
            int insertPos = s.indexOf(USER_CODE_IN_REPL_POS_BEGIN);
            if (insertPos < 0) // no %INSERT% macro in this line now
                break;
            PTabStop p = std::make_shared<TabStop>();
            s.remove(insertPos, QString(USER_CODE_IN_REPL_POS_BEGIN).length());
            //insertPos--;
            p->x = insertPos - lastPos;

            int insertEndPos = insertPos +
                    s.mid(insertPos).indexOf(USER_CODE_IN_REPL_POS_END);
            if (insertEndPos < insertPos) {
                p->endX = s.length();
            } else {
                s.remove(insertEndPos, QString(USER_CODE_IN_REPL_POS_END).length());
                //insertEndPos--;
                p->endX = insertEndPos - lastPos;
            }
            p->y=i-lastI;
            lastPos = insertEndPos;
            lastI = i;
            mUserCodeInTabStops.append(p);
        }
        newSl.append(s);
    }

    CharPos cursorPos = caretPos();
    QString s = linesToText(newSl);
    setSelText(s);
    if (mUserCodeInTabStops.count()>0) {
        setCaretPos(cursorPos); //restore cursor pos before insert
        mTabStopBegin = caretCh();
        mTabStopEnd = caretCh();
        popUserCodeInTabStops();
    }
//    if (!code.isEmpty()) {
//        mLastIdCharPressed = 0;
//    }
}

void Editor::print()
{
    Q_ASSERT(mColorManager!=nullptr);
    QPrinter printer;

    QPrintDialog dialog(&printer, this);
    dialog.setWindowTitle(tr("Print Document"));
    dialog.setOption(QAbstractPrintDialog::PrintCurrentPage,false);
    dialog.setOption(QAbstractPrintDialog::PrintPageRange,false);

    if (selAvail())
        dialog.setOption(QAbstractPrintDialog::PrintSelection,true);

    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    QSynedit::QtSupportedHtmlExporter exporter(tabSize(), pCharsetInfoManager->getDefaultSystemEncoding());

    exporter.setTitle(QFileInfo(mFilename).fileName());
    if (mEditorSettings->copyHTMLUseEditorColor())
        exporter.setBackgroundColor(backgroundColor());
    else
        exporter.setBackgroundColor(mEditorSettings->copyHTMLBackgroundColor());

    exporter.setUseBackground(true);

    exporter.setFont(font());
    QSynedit::PSyntaxer pSyntaxer = syntaxer()->createInstance();
    QString schemeName = mEditorSettings->copyHTMLColorScheme();
    mColorManager->applySchemeToSyntaxer(pSyntaxer, schemeName);
    exporter.setSyntaxer(pSyntaxer);
    setExporterHighlightHandler(exporter, pSyntaxer, schemeName, false);

    if (dialog.testOption(QAbstractPrintDialog::PrintSelection))
        exporter.exportRange(document(),selBegin(),selEnd());
    else
        exporter.exportAll(document());

    QString html = exporter.text();
    QTextDocument doc;

    doc.setHtml(html);
    doc.setDefaultFont(font());
    QPainter painter(&printer);
    if (!painter.isActive()) return;

    // 手动分页绘制，而不是调用 doc.print()
    // 先计算总页数
    QSize pageSize = printer.pageLayout().paintRectPixels(printer.resolution()).size();
    doc.setPageSize(pageSize);
    int pageCount = doc.pageCount();

    QProgressDialog progress(tr("Printing..."), tr("Cancel"), 0, pageCount, this);
    progress.setWindowTitle(tr("Printing..."));
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(500);
    progress.setValue(0);
    progress.show();

    for (int i = 0; i < pageCount; ++i) {
        if (i > 0) printer.newPage();
        progress.setValue(i + 1);
        progress.setLabelText(tr("Printing Page %1 / %2")
                              .arg(i + 1).arg(pageCount));
        QCoreApplication::processEvents();

        if (progress.wasCanceled()) {
            break;
        }
        painter.save();
        painter.translate(0, -i * doc.pageSize().height());
        QRectF clipRect(0, i * doc.pageSize().height(),
                        doc.pageSize().width(), doc.pageSize().height());
        doc.drawContents(&painter, clipRect);
        painter.restore();
    }
    painter.end();
}

void Editor::exportAsRTF(const QString &rtfFilename)
{
    Q_ASSERT(mColorManager!=nullptr);

    QSynedit::RTFExporter exporter(tabSize(), pCharsetInfoManager->getDefaultSystemEncoding());
    exporter.setTitle(extractFileName(rtfFilename));
    if (mEditorSettings->copyRTFUseEditorColor())
        exporter.setBackgroundColor(backgroundColor());
    else
        exporter.setBackgroundColor(mEditorSettings->copyRTFBackgroundColor());
    exporter.setUseBackground(true);
    exporter.setFont(font());
    QSynedit::PSyntaxer pSyntaxer = syntaxer()->createInstance();
    bool useEditorColors = mEditorSettings->copyRTFUseEditorColor();
    QString schemeName = useEditorColors
            ? mEditorSettings->colorScheme()
            : mEditorSettings->copyRTFColorScheme();
    mColorManager->applySchemeToSyntaxer(pSyntaxer, schemeName);
    exporter.setSyntaxer(pSyntaxer);
    setExporterHighlightHandler(exporter, pSyntaxer, schemeName, useEditorColors);
    exporter.exportAll(document());
    exporter.saveToFile(rtfFilename);
}

void Editor::exportAsHTML(const QString &htmlFilename)
{
    Q_ASSERT(mColorManager!=nullptr);

    QSynedit::HTMLExporter exporter(tabSize(), pCharsetInfoManager->getDefaultSystemEncoding());
    exporter.setTitle(extractFileName(htmlFilename));
    if (mEditorSettings->copyHTMLUseEditorColor())
        exporter.setBackgroundColor(backgroundColor());
    else
        exporter.setBackgroundColor(mEditorSettings->copyHTMLBackgroundColor());

    exporter.setUseBackground(true);
    exporter.setFont(font());
    QSynedit::PSyntaxer pSyntaxer = syntaxer()->createInstance();
    bool useEditorColors = mEditorSettings->copyHTMLUseEditorColor();
    QString schemeName = useEditorColors
            ? mEditorSettings->colorScheme()
            : mEditorSettings->copyHTMLColorScheme();
    mColorManager->applySchemeToSyntaxer(pSyntaxer, schemeName);
    exporter.setSyntaxer(pSyntaxer);
    setExporterHighlightHandler(exporter, pSyntaxer, schemeName, useEditorColors);
    if (mEditorSettings->copyHTMLWithLineNumber()) {
        exporter.setExportLineNumber(true);
        exporter.setRecalcLineNumber(false);
        exporter.setLineNumberStartFromZero(mEditorSettings->gutterLineNumbersStartZero());
        if (mEditorSettings->copyHTMLUseEditorColor()) {
            exporter.setLineNumberColor(gutter().textColor());
            exporter.setLineNumberBackgroundColor(gutter().color());
        } else {
            exporter.setLineNumberColor(mEditorSettings->copyHTMLForegroundColor());
            exporter.setLineNumberBackgroundColor(mEditorSettings->copyHTMLBackgroundColor());
        }
    }
    exporter.exportAll(document());
    exporter.saveToFile(htmlFilename);
}

void Editor::showCompletion(const QString& preWord,bool autoComplete, CodeCompletionType type)
{
    if(!mCompletionPopup)
        return;
    if (mFunctionTooltip) mFunctionTooltip->hide();
    if (!mCodeCompletionEnabled)
        return;
    if (type==CodeCompletionType::KeywordsOnly) {
    } else {
        if (!mParser)
            return;
    }

    if (completionPopupVisible()) { // already in search, don't do it again
        Q_ASSERT(false);
        return;
    }

    QString word="";

    QString s;
    QSynedit::PTokenAttribute attr;
    CharPos pBeginPos, pEndPos;
    int start;
    QSynedit::TokenType tokenType;
    if (getTokenAttr(
                CharPos{caretCh() - 1,
                caretLine()}, s,start, attr, &tokenType)) {
        if (tokenType == QSynedit::TokenType::Preprocessor) {//Preprocessor
            word = getWordAtPosition(this,caretPos(),pBeginPos,pEndPos, WordPurpose::wpDirective);
            if (!word.startsWith('#')) {
                word = "";
            }
        } else if (tokenType == QSynedit::TokenType::Comment) { //Comment, javadoc tag
            word = getWordAtPosition(this,caretPos(),pBeginPos,pEndPos, WordPurpose::wpJavadoc);
            if (!word.startsWith('@')) {
                    return;
            }
        } else if (tokenType == QSynedit::TokenType::String
                   || tokenType == QSynedit::TokenType::Character) {
            if (type != CodeCompletionType::LiteralOperators)
                return;
        } else if (type==CodeCompletionType::KeywordsOnly ) {
            if (syntaxer()->language()==QSynedit::ProgrammingLanguage::GNU_Assembly
                    && std::dynamic_pointer_cast<const QSynedit::GASSyntaxer>(syntaxer())->prefixRegisterNames() )
                word = getWordAtPosition(this,caretPos(),pBeginPos,pEndPos, WordPurpose::wpATTASMKeywords);
            else if (fileType() == FileType::NASM && tokenType == QSynedit::TokenType::Preprocessor)
                word = getWordAtPosition(this,caretPos(),pBeginPos,pEndPos, WordPurpose::wpATTASMKeywords);
            else
                word = getWordAtPosition(this,caretPos(),pBeginPos,pEndPos, WordPurpose::wpKeywords);
        } else if (
                   (tokenType != QSynedit::TokenType::Symbol) &&
                   (tokenType != QSynedit::TokenType::Space) &&
                   (tokenType != QSynedit::TokenType::Keyword) &&
                   (tokenType != QSynedit::TokenType::Identifier)
                   ) {
            return;
        }
    }

    // Scan the current function body
    QSet<QString> keywords;

    if (syntaxer()->language() != QSynedit::ProgrammingLanguage::CPP ) {
        if (QSynedit::isAssemblyLanguage(syntaxer()->language())) {
            if (word.startsWith(".")) {
                keywords = syntaxer()->keywords(".");
            } else if (word.startsWith("%")) {
                keywords = syntaxer()->keywords("%");
            } else {
                keywords = syntaxer()->keywords("");
            }
        } else {
            int pos = word.lastIndexOf(".");
            if (pos>=0) {
                QString scopeWord=word.left(pos);
                word = word.mid(pos+1);
                QMap<QString, QSet<QString> > scopedKeywords = syntaxer()->scopedKeywords();
                keywords = scopedKeywords.value(scopeWord, QSet<QString>());
            } else
                keywords = syntaxer()->keywords();
        }
    } else {
        switch(calcParserLanguage()) {
        case ParserLanguage::CPlusPlus:
            keywords = QSynedit::CppSyntaxer::Keywords;
            break;
        case ParserLanguage::C:
            keywords = CKeywords;
            break;
#ifdef ENABLE_SDCC
        case ParserLanguage::SDCC:
            keywords = CKeywords;
            keywords.unite(SDCCKeywords);
            break;
#endif
        case ParserLanguage::None:
            Q_ASSERT(false); // shouldn't happen here
            break;
        }
        if (mEditorSettings->enableCustomCTypeKeywords()) {
            foreach (const QString& keyword, mEditorSettings->customCTypeKeywords()) {
                keywords.insert(keyword);
            }
        }
    }

    if (type == CodeCompletionType::KeywordsOnly && keywords.isEmpty())
        return;

    mCompletionPopup->setRecordUsage(mCodeCompletionSettings->recordUsage());
    mCompletionPopup->setSortByScope(mCodeCompletionSettings->sortByScope());
    mCompletionPopup->setShowKeywords(mCodeCompletionSettings->showKeywords());
    if (type!=CodeCompletionType::Normal) {
        mCompletionPopup->setShowCodeSnippets(false);
    } else {
        mCompletionPopup->setShowCodeSnippets(mCodeCompletionSettings->showCodeIns());
        if (mCodeCompletionSettings->showCodeIns() && mCodeSnippetsManager) {
            mCompletionPopup->setCodeSnippets(mCodeSnippetsManager->snippets());
        }
    }
    mCompletionPopup->setHideSymbolsStartWithUnderline(mCodeCompletionSettings->hideSymbolsStartsWithUnderLine());
    mCompletionPopup->setHideSymbolsStartWithTwoUnderline(mCodeCompletionSettings->hideSymbolsStartsWithTwoUnderLine());
    mCompletionPopup->setIgnoreCase(mCodeCompletionSettings->ignoreCase());
    QSize popSize = calcCompletionPopupSize();
    mCompletionPopup->resize(popSize);

    // Position it at the top of the next line
    QPoint popupPos = mapToGlobal(displayCoordToPixels(displayXY()));
    QSize  desktopSize = screen()->virtualSize();
    if (desktopSize.height() - popupPos.y() < mCompletionPopup->height() && popupPos.y() > mCompletionPopup->height())
        popupPos-=QPoint(0, mCompletionPopup->height()+2);
    else
        popupPos+=QPoint(0,textHeight()+2);

    if (desktopSize.width() -  popupPos.x() < mCompletionPopup->width() ) {
        popupPos.setX(std::max(0, desktopSize.width()-mCompletionPopup->width())-10);
    }

    mCompletionPopup->move(popupPos);

    //Set Font size;
    mCompletionPopup->setFont(font());
    mCompletionPopup->setLineHeightFactor(mEditorSettings->lineSpacing());
    // Redirect key presses to completion box if applicable
    //todo:
    mCompletionPopup->setKeypressedCallback([this](QKeyEvent *event)->bool{
        return onCompletionKeyPressed(event);
    });
    mCompletionPopup->setParser(mParser);
    if (mParser) {
        mCompletionPopup->setCurrentScope(
                    mParser->findScopeStatement(mFilename, caretLine(), caretPos().ch)
                    );
    }
    if (mFunctionTooltip) mFunctionTooltip->hide();
    //mCompletionPopup->show();

    if (word.isEmpty()) {
        //word=getWordAtPosition(this,caretPos(),pBeginPos,pEndPos, WordPurpose::wpCompletion);
        QString memberOperator;
        QStringList memberExpression;
        CharPos pos{caretCh()-1, caretLine()};
        QStringList ownerExpression = getOwnerExpressionAndMemberAtPositionForCompletion(
                    pos,
                    memberOperator,
                    memberExpression);
        word = memberExpression.join("");
        mCompletionPopup->prepareSearch(
                    preWord,
                    ownerExpression,
                    memberOperator,
                    memberExpression,
                    mFilename,
                    caretLine(),
                    type,
                    keywords);
    } else {
        QStringList memberExpression;
        memberExpression.append(word);
        mCompletionPopup->prepareSearch(preWord,
                                        QStringList(),
                                        "",
                                        memberExpression, mFilename, caretLine(),type,keywords);
    }

    // Filter the whole statement list
    if (mCompletionPopup->search(word, autoComplete, mEditorSettings->colorScheme())) { //only one suggestion and it's not input while typing
        completionInsert(mCodeCompletionSettings->appendFunc());
    }
}

void Editor::showHeaderCompletion(bool autoComplete, bool forceShow)
{
    if (!mHeaderCompletionPopup)
        return;
    if (!mCodeCompletionEnabled)
        return;
//    if not devCodeCompletion.Enabled then
//      Exit;

    if (!forceShow && mHeaderCompletionPopup->isVisible()) // already in search, don't do it again
        return;

    CharPos  highlightPos{caretCh()-1, caretLine()};
    // Check if that line is highlighted as  comment
    QSynedit::PTokenAttribute attr;
    QString token;
    QSynedit::PSyntaxState syntaxState;
    QSynedit::TokenType tokenType;
    if (getTokenAttr(highlightPos, token, attr, syntaxState, &tokenType)) {
        if (attr && tokenType==QSynedit::TokenType::Comment)
            return;
    }

    // Position it at the top of the next line
    QPoint p = displayCoordToPixels(displayXY());
    p.setY(p.y() + textHeight() + 2);
    mHeaderCompletionPopup->move(mapToGlobal(p));

    mHeaderCompletionPopup->setIgnoreCase(mCodeCompletionSettings->ignoreCase());

    QSize popSize = calcCompletionPopupSize();
    mHeaderCompletionPopup->resize(popSize);
    //Set Font size;
    mHeaderCompletionPopup->setFont(font());
    mHeaderCompletionPopup->setLineHeightFactor(mEditorSettings->lineSpacing());

    // Redirect key presses to completion box if applicable
    mHeaderCompletionPopup->setKeypressedCallback([this](QKeyEvent* event)->bool{
        return onHeaderCompletionKeyPressed(event);
    });
    mHeaderCompletionPopup->setParser(mParser);

    CharPos pBeginPos,pEndPos;
    QString word = getWordAtPosition(this,caretPos(),pBeginPos,pEndPos,
                                     WordPurpose::wpHeaderCompletionStart);

    if (word.isEmpty())
        return;

    if (!word.startsWith('"') && !word.startsWith('<'))
        return;

    if (word.lastIndexOf('"')>0 || word.lastIndexOf('>')>0)
        return;

    if (mFunctionTooltip) mFunctionTooltip->hide();
    //mHeaderCompletionPopup->show();
    mHeaderCompletionPopup->setSearchLocal(word.startsWith('"'));
    word.remove(0,1);

    mHeaderCompletionPopup->prepareSearch(word, mFilename);

    // Filter the whole statement list
    if (mHeaderCompletionPopup->search(word, autoComplete, mEditorSettings->colorScheme())) //only one suggestion and it's not input while typing
        headerCompletionInsert(); // if only have one suggestion, just use it
}

void Editor::initAutoBackup()
{
    if (!mAutoBackupEnabled || !mEditorSettings->enableEditTempBackup() || readOnly()) {
        cleanAutoBackup();
        return;
    }
    if (mBackupFile)
        return;
    QFileInfo fileInfo(mFilename);
    if (fileInfo.isAbsolute()) {
        mBackupFile=new QFile(getFilePath(
                                extractFileDir(mFilename),
                                extractFileName(mFilename)+QString(".%1.editbackup").arg(QDateTime::currentSecsSinceEpoch())));
        if (mBackupFile->open(QFile::Truncate|QFile::WriteOnly)) {
            saveAutoBackup();
        } else {
            cleanAutoBackup();
        }
    } else {
        mBackupFile=new QFile(
                    getFilePath(QDir::currentPath(),
                        mFilename+QString(".%1.editbackup").arg(QDateTime::currentSecsSinceEpoch())));
        if (!mBackupFile->open(QFile::Truncate|QFile::WriteOnly)) {
            mBackupFile->setParent(nullptr);
            delete mBackupFile;
            mBackupFile=nullptr;
        }
    }
    if (mBackupFile) {
        mAutoBackupTimer.start();
    }
}

void Editor::saveAutoBackup()
{
    if (mBackupFile) {
        mBackupFile->reset();
        mBackupFile->resize(0);
        mBackupTime=QDateTime::currentDateTime();
        mBackupFile->write(text().toUtf8());
        mBackupFile->flush();
        //qDebug()<<mBackupTime<<mBackupFile->size()<<mBackupFile->fileName();
    }
}

void Editor::cleanAutoBackup()
{
    mAutoBackupTimer.stop();
    if (mBackupFile) {
        mBackupFile->close();
        mBackupFile->remove();
        delete mBackupFile;
        mBackupFile=nullptr;
    }
}

bool Editor::testInFunc(const CharPos& pos)
{
    int y=pos.line;
    int x=pos.ch;
    if (syntaxer()->language()!=QSynedit::ProgrammingLanguage::CPP)
        return false;
    QSynedit::PSyntaxer pSyntaxer = syntaxer()->createInstance();
    startParseLine(pSyntaxer.get(), y);
    QSynedit::PSyntaxState state = pSyntaxer->getState();
    while(!pSyntaxer->eol()) {
        int start = pSyntaxer->getTokenPos();
        QString token = pSyntaxer->getToken();
        int end = start + token.length();
        if (end>=x)
            break;
        state = pSyntaxer->getState();
        pSyntaxer->next();
    }
//    qDebug()<<state.parenthesisLevel;
    return state->parenthesisLevel>0;


}

void Editor::setSymbolUsageManager(SymbolUsageManager *manager)
{
    mSymbolUsageManager = manager;
}

void Editor::completionInsert(bool appendFunc)
{
    Q_ASSERT(mCompletionPopup!=nullptr);
    PStatement statement = mCompletionPopup->selectedStatement();
    if (!statement)
        return;

    if (mCodeCompletionSettings->recordUsage()
            && statement->kind != StatementKind::UserCodeSnippet) {
        const int currentCount = mSymbolUsageManager
                ? mSymbolUsageManager->usageCount(statement->fullName) : 0;
        emit symbolChoosed(statement->fullName, currentCount + 1);
    }

    QString funcAddOn = "";

// delete the part of the word that's already been typed ...
    CharPos caret = caretPos();
    CharPos pStart;
    CharPos pEnd;
    if (caret.ch == 0)
        pStart = caret;
    else {
        CharPos p{caret.ch-1,caret.line};
        if (syntaxer()->isIdentChar(charAt(p))) {
            pStart = getTokenBegin(p);
        } else
            pStart = caret;
    }
    if (syntaxer()->isIdentChar(charAt(caret))) {
        pEnd = getTokenEnd(caret);
    } else
        pEnd = caret;
//    if (caret == pStart && caret.ch>0)
//        pStart = getTokenBegin(CharPos{caret.ch-1,caret.line});
    setActiveSelectionMode(QSynedit::SelectionMode::Normal);
    setCaretAndSelection(pStart,pStart,pEnd);

    // if we are inserting a function,
    bool hasParameters = true;
    if (appendFunc) {
        if (statement->kind == StatementKind::Alias) {
            PStatement newStatement = mParser->findAliasedStatement(statement);
            while (newStatement && newStatement->kind==StatementKind::Alias) {
                newStatement = mParser->findAliasedStatement(newStatement);
            }
            if (newStatement)
                statement = newStatement;
        }
        if ( (statement->kind == StatementKind::Function
               && !IOManipulators.contains(statement->fullName))
                || isConstructorOrDestructorKind(statement->kind)
                ||
                (statement->kind == StatementKind::Preprocessor
                  && !static_cast<Statement *>(statement.get())->args.isEmpty())) {
            hasParameters = statementHasParameters(statement);
            CharPos pos = nextNonSpaceChar(pEnd);
            QChar nextCh;
            if (pos.line == pEnd.line)
                nextCh = charAt(nextNonSpaceChar(pEnd));
            if (nextCh=='(') {
                funcAddOn = "";
            } else if (hasParameters && (isIdentChar(nextCh) || nextCh == '"'
                       || nextCh == '\'')) {
                funcAddOn = '(';
            } else {
                funcAddOn = "()";
            }
        }
    }

    // ... by replacing the selection
    if (statement->kind == StatementKind::UserCodeSnippet) { // it's a user code template
        // insertUserCodeIn(Statement->value);
        //first move caret to the begin of the word to be replaced
        insertCodeSnippet(static_cast<Statement *>(statement.get())->value);
    } else {
        if (statement->kind == StatementKind::Keyword
                && !statement->command.isEmpty()
                && cppIdStartCodePointLen(statement->command, 0) == 0
                && statement->command[0] != charAt(pStart)) {
            setSelText(statement->command.mid(1));
        } else
            setSelText(statement->command + funcAddOn);

//        if (!funcAddOn.isEmpty())
//            mLastIdCharPressed = 0;

        // Move caret inside the ()'s, only when the user has something to do there...
        if (!funcAddOn.isEmpty() && hasParameters) {
            setCaretCh(caretCh() - funcAddOn.length()+1);
        } else {
            setCaretCh(caretCh());
        }
    }
    mCompletionPopup->hide();
}

void Editor::headerCompletionInsert()
{
    Q_ASSERT(mHeaderCompletionPopup!=nullptr);
    QString headerName = mHeaderCompletionPopup->selectedFilename(true);
    if (headerName.isEmpty()) {
        mHeaderCompletionPopup->hide();
        return;
    }

    // delete the part of the word that's already been typed ...
    CharPos p = caretPos();
    int posBegin = p.ch;
    int posEnd = p.ch;
    QString lineContent = lineText();
    while ((posBegin>0) &&
           (lineContent[posBegin-1]!='\"'
            && lineContent[posBegin-1]!='<'
            && lineContent[posBegin-1]!='/'
            && lineContent[posBegin-1]!='\\'))
        posBegin--;

    while ((posEnd < lineContent.length()) &&
           (lineContent[posEnd]!='\"'
            && lineContent[posEnd]!='>'
            && lineContent[posEnd]!='/'
            && lineContent[posBegin-1]!='\\'))
        posEnd++;
    setSelBeginEnd(CharPos{posBegin, p.line}, CharPos{posEnd, p.line});
    setSelText(headerName);

    setCaretCh(caretCh());

    if (headerName.endsWith("/") || headerName.endsWith("\\")) {
        showHeaderCompletion(false,true);
    } else {
        mHeaderCompletionPopup->hide();
    }
}

bool Editor::onCompletionKeyPressed(QKeyEvent *event)
{
    Q_ASSERT(mCompletionPopup!=nullptr);
    bool processed = false;
    if (!mCompletionPopup->isEnabled())
        return false;
    QString oldPhrase = mCompletionPopup->memberPhrase();
    WordPurpose purpose = WordPurpose::wpCompletion;
    if (QSynedit::isAssemblyLanguage(syntaxer()->language())) {
        purpose = WordPurpose::wpATTASMKeywords;
    } else if (oldPhrase.startsWith('#')) {
        purpose = WordPurpose::wpDirective;
    } else if (oldPhrase.startsWith('@')) {
        purpose = WordPurpose::wpJavadoc;
    }
    QString phrase;
    CharPos pBeginPos,pEndPos;
    switch (event->key()) {
    case Qt::Key_Shift:
    case Qt::Key_Control:
    case Qt::Key_Meta:
    case Qt::Key_Alt:
        //ignore it
        return true;
    case Qt::Key_Backspace:
        processCommand(QSynedit::EditCommand::DeleteLastChar, QChar()); // Simulate backspace in editor
        if (purpose == WordPurpose::wpCompletion) {
            phrase = getWordForCompletionSearch(caretPos(), mCompletionPopup->memberOperator()=="::");
        } else
            phrase = getWordAtPosition(this,caretPos(),
                                            pBeginPos,pEndPos,
                                            purpose);
        if (phrase.isEmpty()) {
            mCompletionPopup->hide();
        } else {
            mCompletionPopup->search(phrase, false, mEditorSettings->colorScheme());
        }
        return true;
    case Qt::Key_Escape:
        mCompletionPopup->hide();
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Tab:
        completionInsert(mCodeCompletionSettings->appendFunc());
        return true;
    default:
        if (event->text().isEmpty()) {
            //stop completion
            mCompletionPopup->hide();
            keyPressEvent(event);
            return true;
        }
    }
    QChar ch = event->text().front();
    if (isIdentChar(ch)) {
        processCommand(QSynedit::EditCommand::Input, ch);
        if (purpose == WordPurpose::wpCompletion) {
            phrase = getWordForCompletionSearch(caretPos(),mCompletionPopup->memberOperator()=="::");
        } else
            phrase = getWordAtPosition(this,caretPos(),
                                            pBeginPos,pEndPos,
                                            purpose);
        mCompletionPopup->search(phrase, false, mEditorSettings->colorScheme());
        return true;
    } else {
        //stop completion
        mCompletionPopup->hide();
        keyPressEvent(event);
        return true;
    }
    return processed;
}

bool Editor::onHeaderCompletionKeyPressed(QKeyEvent *event)
{
    Q_ASSERT(mHeaderCompletionPopup!=nullptr);
    bool processed = false;
    if (!mHeaderCompletionPopup->isEnabled())
        return false;
    QString phrase;
    CharPos pBeginPos,pEndPos;
    switch (event->key()) {
    case Qt::Key_Backspace:
        processCommand(
                    QSynedit::EditCommand::DeleteLastChar,
                    QChar()); // Simulate backspace in editor
        phrase = getWordAtPosition(this,caretPos(),
                                   pBeginPos,pEndPos,
                                   WordPurpose::wpHeaderCompletion);
        mHeaderCompletionPopup->search(phrase, false, mEditorSettings->colorScheme());
        return true;
    case Qt::Key_Escape:
        mHeaderCompletionPopup->hide();
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Tab:
        headerCompletionInsert();
        //mHeaderCompletionPopup->hide();
        return true;
    case Qt::Key_Shift:
        return false;
    default:
        if (event->text().isEmpty()) {
            //stop completion
            mHeaderCompletionPopup->hide();
            keyPressEvent(event);
            return true;
        }
    }
    QChar ch = event->text().front();

    if (isIdentChar(ch) || ch == '.'
            || ch =='_' || ch=='+') {
        processCommand(QSynedit::EditCommand::Input, ch);
        phrase = getWordAtPosition(this,caretPos(),
                                            pBeginPos,pEndPos,
                                            WordPurpose::wpHeaderCompletion);
        mHeaderCompletionPopup->search(phrase, false, mEditorSettings->colorScheme());
        return true;
    } else {
        //stop completion
        mHeaderCompletionPopup->hide();
        keyPressEvent(event);
        return true;
    }
    return processed;
}

bool Editor::onCompletionInputMethod(QInputMethodEvent *event)
{
    bool processed = false;
    if (!completionPopupVisible())
        return processed;
    QString s=event->commitString();
    if (mCompletionPopup && mParser && !s.isEmpty()) {
        QString phrase = getWordForCompletionSearch(caretPos(),mCompletionPopup->memberOperator()=="::");
        mCompletionPopup->search(phrase, false, mEditorSettings->colorScheme());
        return true;
    }
    return processed;
}

Editor::TipType Editor::getTipType(QPoint point, CharPos& pos)
{
    // Only allow in the text area...
    if (pointToCharLine(point, pos)) {
        //qDebug()<<gutterWidth()<<charWidth()<<point.y()<<point.x()<<pos.line<<pos.ch;
        if (getSyntaxIssueAtPosition(pos)) {
            return TipType::Error;
        }

        QSynedit::PTokenAttribute attr;
        QString s;
        QSynedit::TokenType tokenType;

        // Only allow hand tips in highlighted areas
        if (getTokenAttr(pos,s,attr,&tokenType)) {
            // Only allow Identifiers, Preprocessor directives, and selection
            if (attr) {
                if (dragging()) {
                    // do not allow when dragging selection
                } else if (mParser && mParser->isIncludeLine(lineText(pos.line))) {
                    return TipType::Include;
                } else if (selAvail() && inSelection(pos)) {
                        return TipType::Selection;
                } else if (tokenType == QSynedit::TokenType::Identifier) {
                    return TipType::Identifier;
                } else if (tokenType == QSynedit::TokenType::Number) {
                    return TipType::Number;
                } else if (tokenType == QSynedit::TokenType::Keyword) {
                    return TipType::Keyword;
                }
            }
        }
    }
    return TipType::None;
}

void Editor::cancelHint()
{
    // disable editor hint
    QToolTip::hideText();
    mCurrentWord="";
    mCurrentTipType=TipType::None;
}

QString Editor::getHeaderFileHint(const QString &s, bool fromNext)
{
    QString fileName = mParser->getHeaderFileName(mFilename, s, fromNext);
    if (fileExists(fileName)) {
        return fileName + " - " + tr("Ctrl+click for more info");
    }
    return "";
}

QString Editor::getParserHint(const QStringList& expression, const CharPos& p)
{
    if (!mParser)
        return "";
    // This piece of code changes the parser database, possibly making hints and code completion invalid...
    QString result;
    // Exit early, don't bother creating a stream (which is slow)
    QStringList callExpression = hintCallExpression(expression, p);
    if (callExpression.size() != expression.size()) {
        PStatement scope = mParser->findScopeStatement(mFilename, p.line, p.ch);
        EvalResult callResult = mParser->evalExpression(mFilename, callExpression, scope);
        if (callResult.isValid() && callResult.invocation.statement) {
            PStatement callStatement = resolveClassOrConstructorAt(
                        callResult.invocation.statement, p);
            if (callStatement && (callStatement->kind == StatementKind::Function
                                  || isConstructorOrDestructorKind(callStatement->kind))) {
                result = getHintForFunction(callResult, mFilename, p.line);
                if (!result.isEmpty())
                    return result;
            }
        }
    }
    PStatement statement = mParser->findStatementOf(
                mFilename,expression,
                p.line, p.ch);
    statement = resolveClassOrConstructorAt(statement, p);
    if (!statement)
        return result;
    if (statement->kind == StatementKind::Function
            || isConstructorOrDestructorKind(statement->kind)) {
          result = getHintForFunction(statement,mFilename,p.line);
    } else {
        StatementOccurrence declaration = statementDeclarationForNavigation(statement, mFilename);
        if (declaration.range.start.line >= 0) {
            QFileInfo fileInfo(declaration.fileName);
            result = mParser->prettyPrintStatement(statement,mFilename, p.line) + " - "
                    + QString("%1(%2) ").arg(fileInfo.fileName()).arg(declaration.range.start.line+1)
                    + tr("Ctrl+click for more info");
        } else {  // hard defines
            result = mParser->prettyPrintStatement(statement, mFilename);
        }
    }
    return result;
}

void Editor::showDebugHint(const QString &s, int line)
{
    if (!mParser || !QFileInfo::exists(mFilename))
        return;
    PStatement statement = mParser->findStatementOf(mFilename,s,line, lineText(line).size());
    if (statement) {
        if (statement->kind != StatementKind::Variable
                && statement->kind != StatementKind::GlobalVariable
                && statement->kind != StatementKind::LocalVariable
                && statement->kind != StatementKind::Parameter) {
            return;
        }
    }
    if (mRequestEvalTipFunc && mRequestEvalTipFunc(this,s)) {
        if (mFunctionTooltip) {
            mFunctionTooltip->hide();
        }
        mCurrentDebugTipWord = s;
    }
}

QString Editor::getErrorHint(const PSyntaxIssue& issue)
{
    if (issue) {
        return issue->hint;
    } else {
        return "";
    }
}

QString Editor::getHintForFunction(const PStatement &statement, const QString& filename, int line)
{
    StatementOccurrence declaration = statementDeclarationForNavigation(statement, filename);
    QFileInfo fileInfo(declaration.fileName);
    QString result;
    result = mParser->prettyPrintStatement(statement,filename,line) + " - "
            + QString("%1(%2) ").arg(fileInfo.fileName()).arg(declaration.range.start.line+1)
            + tr("Ctrl+click for more info");
    return result;
}

QString Editor::getHintForFunction(const EvalResult &result, const QString &filename, int line)
{
    PStatement statement = result.invocation.statement;
    if (!statement)
        return {};
    QString formatted = mParser->prettyPrintCall(result);
    if (formatted.isEmpty())
        return {};
    StatementOccurrence declaration = statementDeclarationForNavigation(statement, filename);
    QFileInfo fileInfo(declaration.fileName);
    return formatted + " - "
            + QString("%1(%2) ").arg(fileInfo.fileName()).arg(declaration.range.start.line + 1)
            + tr("Ctrl+click for more info");
}

QStringList Editor::hintCallExpression(const QStringList &expression, const QSynedit::CharPos &pos) const
{
    if (expression.isEmpty() || !validInDoc(pos))
        return expression;
    CharPos open = nextNonSpaceChar(getTokenEnd(pos));
    if (open.line < 0 || open.line >= lineCount() || charAt(open) != '(')
        return expression;

    QStringList result = expression;
    int depth = 0;
    bool inString = false;
    bool inCharacter = false;
    for (int line = open.line; line < lineCount() && line - open.line < 10; ++line) {
        QSynedit::PSyntaxer syntaxer = this->syntaxer()->createInstance();
        startParseLine(syntaxer.get(), line);
        while (!syntaxer->eol()) {
            int start = syntaxer->getTokenPos();
            QString token = syntaxer->getToken();
            QSynedit::TokenType type = syntaxer->getTokenType();
            if (line == open.line && start < open.ch) {
                syntaxer->next();
                continue;
            }
            if (type == QSynedit::TokenType::Space || type == QSynedit::TokenType::Comment) {
                syntaxer->next();
                continue;
            }
            if (type == QSynedit::TokenType::String) {
                if (!inString)
                    result.append("\"\"");
                inString = true;
                syntaxer->next();
                continue;
            }
            inString = false;
            if (type == QSynedit::TokenType::Character) {
                if (!inCharacter)
                    result.append("'0'");
                inCharacter = true;
                syntaxer->next();
                continue;
            }
            inCharacter = false;
            result.append(token);
            if (token == "(")
                ++depth;
            else if (token == ")") {
                --depth;
                if (depth == 0)
                    return result;
            }
            syntaxer->next();
        }
    }
    return expression;
}

void Editor::updateFunctionTip(bool showTip)
{
    if (!mFunctionTooltip)
        return;
    if (completionPopupVisible()) {
        mFunctionTooltip->hide();
        return;
    }
    if (inputMethodOn()) {
        mFunctionTooltip->hide();
        return;
    }

    if (!mParser)
        return;

    bool isFunction = false;
    auto action = finally([&isFunction,this]{
        if (!isFunction)
            mFunctionTooltip->hide();
    });
    const int maxLines=10;
    CharPos caret = caretPos();
    int currentLine = caret.line;
    int currentChar = caret.ch;
    CharPos functionNamePos{-1,-1};
    CharPos functionStartPos{-1,-1};
    bool foundFunctionStart = false;
    int parenthesisLevel = 0;
    int braceLevel = 0;
    int bracketLevel = 0;
    int paramsCount = 1;
    int currentParamPos = 1;
    if (currentLine>=lineCount())
        return;

    QChar ch= charAt(prevNonSpaceChar(caret));
    if (ch!='(' && ch!=',' && !functionTooltipVisible())
        return;

    QSynedit::PTokenAttribute attr;
    QString token;
    QSynedit::PSyntaxState syntaxState;
    QSynedit::TokenType tokenType;
    CharPos pos{caretCh()-1, caretLine()};
    if (getTokenAttr(pos, token, attr, syntaxState, &tokenType)) {
        if (syntaxer()->isStringNotFinished(syntaxState))
            return;
        if (syntaxer()->isCommentNotFinished(syntaxState))
            return;
        if (tokenType == QSynedit::TokenType::Character)
            return;
    }

    while (currentLine>=0) {
        QString line = document()->getLine(currentLine);
        if (currentLine!=caret.line)
            currentChar = line.length();
        QStringList tokens;
        QList<int> positions;
        QSynedit::PSyntaxer pSyntaxer = syntaxer()->createInstance();
        startParseLine(pSyntaxer.get(), currentLine);
        while(!pSyntaxer->eol()) {
            int start = pSyntaxer->getTokenPos();
            QString lineToken = pSyntaxer->getToken();
            QSynedit::PTokenAttribute lineAttr = pSyntaxer->getTokenAttribute();
            if (start>=currentChar)
                break;

            if (pSyntaxer->getTokenType() != QSynedit::TokenType::Comment
                    && pSyntaxer->getTokenType() != QSynedit::TokenType::Space) {
                if (pSyntaxer->getTokenType() == QSynedit::TokenType::String)
                    lineToken="\"\"";
                tokens.append(lineToken);
                positions.append(start);
            }
            pSyntaxer->next();
        }
        if (!foundFunctionStart) {
            for (int i=tokens.length()-1;i>=0;i--) {
                if (braceLevel>0) {
                    if (tokens[i]=="{") {
                        braceLevel--;
                    } else if (tokens[i]=="}") {
                        braceLevel++;
                    }
                } else if (bracketLevel>0) {
                    if (tokens[i]=="[") {
                        bracketLevel--;
                    } else if (tokens[i]=="]") {
                        bracketLevel++;
                    }
                }else if (parenthesisLevel>0){
                    if (tokens[i]==")") {
                        parenthesisLevel++;
                    } else if (tokens[i]=="(") {
                        parenthesisLevel--;
                    }
                } else {
                    if (tokens[i]=="(") {
                        // found start of function
                        foundFunctionStart = true;
                        functionStartPos = {positions[i], currentLine};
                        if (i>0) {
                            functionNamePos.line = currentLine;
                            functionNamePos.ch = positions[i-1];
                        }
                        break;
                    } else if (tokens[i]=="[") {
                        //we are not in a function call
                        return;
                    } else if (tokens[i]=="{") {
                        //we are not in a function call
                        return;
                    } else if (tokens[i]==";") {
                        //we are not in a function call
                        return;
                    } else if (tokens[i]==")") {
                        parenthesisLevel++;
                    } else if (tokens[i]=="}") {
                        braceLevel++;
                    } else if (tokens[i]=="]") {
                        bracketLevel++;
                    } else if (tokens[i]==",") {
                        paramsCount++;
                    }
                }
            }
        } else {
            int i = tokens.length()-1;
            if (i>=0){
                if (!tokens[i].isEmpty() &&
                    cppIdStartCodePointLen(tokens[i], 0) > 0) {
                    functionNamePos.line = currentLine;
                    functionNamePos.ch = positions[i];
                    break;
                }
                // not a valid function
                return;
            }
        }
        if (functionNamePos.ch>=0)
            break;
        currentLine--;
        if (caret.line-currentLine>maxLines)
            break;
    }
    isFunction = functionNamePos.ch>=0;
    currentParamPos = paramsCount-1;
    if (!isFunction)
        return;
    CharPos pWordBegin, pWordEnd;

    QString s = getWordAtPosition(this, functionNamePos, pWordBegin,pWordEnd, WordPurpose::wpInformation);
    int x = pWordBegin.ch-1;
    QString line = lineText(pWordBegin.line);
    bool hasPreviousWord=false;
    while (x>=0) {
        QChar prevCh=line[x];
        if (prevCh == ' ' || prevCh == '\t') {
            x--;
            continue;
        }
        if (isIdentChar(prevCh)) {
            hasPreviousWord = true;
            break;
        }
        hasPreviousWord = false;
        break;
    }

    //handle class initializer
    if (x >= 0 && hasPreviousWord) {
        CharPos prevWordPos = pWordBegin;
        QSynedit::TokenType wordType;
        prevWordPos.ch = pWordBegin.ch;
        QString previousWord = getPreviousWordAtPositionForSuggestion(prevWordPos, wordType);
        if (wordType != QSynedit::TokenType::Identifier)
            return;
        PStatement statement = mParser->findStatementOf(
                    mFilename,
                    previousWord,
                    prevWordPos.line, prevWordPos.ch);
        if (statement) {
            PStatement typeStatement = mParser->findTypeDef(statement,mFilename);
            if (typeStatement && typeStatement->kind == StatementKind::Class) {
                s = previousWord;
                functionNamePos = prevWordPos;
            }
        }
    }
    QStringList functionExpression = CppExpressionExtractor::extract(this, syntaxer(), functionNamePos);
    if (!functionExpression.isEmpty())
        s = functionExpression.join("");

    auto textBetween = [this](const CharPos &start, const CharPos &end) {
        QStringList result;
        for (int line = start.line; line <= end.line; ++line) {
            const QString text = lineText(line);
            const int from = line == start.line ? start.ch : 0;
            const int to = line == end.line ? end.ch : text.length();
            result.append(text.mid(from, to - from));
        }
        return result.join('\n');
    };
    QVector<TypeInfo> argumentTypes;
    bool argumentsEvaluated = false;
    const QString argumentsText = textBetween(
                {functionStartPos.ch + 1, functionStartPos.line}, caret);
    PStatement currentScope = mParser->findScopeStatement(mFilename, functionNamePos.line, functionNamePos.ch);
    if (!argumentsText.trimmed().isEmpty()) {
        const bool nextArgument = ch == ',';
        const QString argumentList = "(" + argumentsText + (nextArgument ? "0)" : ")");
        argumentsEvaluated = mParser->evalArgumentList(
                    mFilename, argumentList, currentScope, argumentTypes);
        if (argumentsEvaluated && !argumentTypes.isEmpty()) {
            if (nextArgument)
                argumentTypes.removeLast();
            paramsCount = argumentTypes.count() + (nextArgument ? 1 : 0);
            currentParamPos = paramsCount - 1;
        } else {
            argumentsEvaluated = false;
        }
    } else {
        argumentsEvaluated = mParser->evalArgumentList(
                    mFilename, "()", currentScope, argumentTypes);
    }

    PTemplateBindingFrame outerBindings;
    if (argumentsEvaluated && functionExpression.count() >= 3) {
        QStringList receiverExpression = functionExpression;
        receiverExpression.removeLast();
        receiverExpression.removeLast();
        EvalResult receiver = mParser->evalExpression(mFilename, receiverExpression, currentScope);
        outerBindings = receiver.instance.bindings;
    }

    if (!mParser->parsing()) {
        mFunctionTooltip->clearTips();
        QList<PStatement> statements = mParser->getListOfFunctions(
                    mFilename, s, functionNamePos.line, functionNamePos.ch);
        if (statements.isEmpty() && !functionExpression.isEmpty()) {
            QStringList fnTokens = functionExpression;
            EvalResult callee = mParser->evalExpression(mFilename, fnTokens, currentScope);
            const int fnIndex = functionCallDerivationIndex(callee.type);
            PStatement calleeStmt = callee.statement ? callee.statement : callee.baseStatement;
            if (fnIndex >= 0 && calleeStmt) {
                TypeInfo retType = callee.type;
                retType.derivations.remove(0, fnIndex + 1);
                EvalResult call;
                call.type = retType;
                call.invocation.statement = calleeStmt;
                call.invocation.bindings = callee.invocation.bindings;
                const QVector<CppParser::FunctionCallDisplay> displays =
                        mParser->functionCallDisplays({call});
                if (!displays.isEmpty() && !displays[0].fullName.isEmpty()) {
                    mFunctionTooltip->addTip(displays[0].name, displays[0].fullName,
                                             displays[0].returnType, displays[0].parameters,
                                             displays[0].suffix);
                }
            }
        }
        auto addStatement = [&](const PStatement &statement) {
            mFunctionTooltip->addTip(
                        statement->command,
                        statement->fullName,
                        statementType(statement),
                        statementFunctionParameters(statement),
                        statementFunctionSuffix(statement));
        };
        if (argumentsEvaluated) {
            const int minimumArgumentCount = argumentTypes.isEmpty() ? 0 : paramsCount;
            const QList<RankedFunctionCandidate> candidates = mParser->matchFunctionOverloads(
                        statements, argumentTypes, minimumArgumentCount, outerBindings);
            QVector<EvalResult> calls;
            calls.reserve(candidates.count());
            for (const RankedFunctionCandidate &candidate : candidates) {
                EvalResult call;
                call.invocation = {candidate.statement, candidate.bindings};
                calls.append(call);
            }
            const QVector<CppParser::FunctionCallDisplay> displays =
                    mParser->functionCallDisplays(calls);
            for (int i = 0; i < candidates.count(); ++i) {
                if (i >= displays.count() || displays[i].fullName.isEmpty()) {
                    addStatement(candidates[i].statement);
                    continue;
                }
                const CppParser::FunctionCallDisplay &display = displays[i];
                mFunctionTooltip->addTip(display.name, display.fullName, display.returnType,
                                         display.parameters, display.suffix);
            }
        } else {
            for (const PStatement &statement : statements)
                addStatement(statement);
        }
    }

    // If we can't find it in our database, hide
    if (mFunctionTooltip->tipCount()<=0) {
        mFunctionTooltip->hide();
        return;
    }
    // Position it at the top of the next line
    QPoint p = displayCoordToPixels(displayXY());
    p+=QPoint(0,textHeight()+2);

    mFunctionTooltip->setFunctioFullName(s);
    mFunctionTooltip->guessFunction(paramsCount-1);
    mFunctionTooltip->setParamIndex(
                currentParamPos
                );
    int w = mFunctionTooltip->width();
    if (w+p.x() > clientWidth())
        p.setX(clientWidth()-w-2);
    mFunctionTooltip->move(mapToGlobal(p));
    cancelHint();
    if (showTip && hasFocus() && !completionPopupVisible() && !headerCompletionPopupVisible())
        mFunctionTooltip->show();
}

void Editor::clearUserCodeInTabStops()
{
    mUserCodeInTabStops.clear();
}

void Editor::popUserCodeInTabStops()
{
    if (mTabStopBegin < 0) {
      clearUserCodeInTabStops();
      return;
    }
    CharPos newCursorPos;
    int tabStopEnd;
    int tabStopBegin;
    if (mUserCodeInTabStops.count() > 0) {
        PTabStop p = mUserCodeInTabStops.front();
        // Update the cursor
        if (p->y ==0) {
            tabStopBegin = mTabStopEnd + p->x;
            tabStopEnd = mTabStopEnd + p->endX;
        } else {
            int n=countLeadingWhitespaceChars(lineText(caretLine()+p->y));
//            qDebug()<<line<<n<<p->x;
            tabStopBegin = n+p->x;
            tabStopEnd = n+p->endX;
        }
        mTabStopY = caretLine() + p->y;
        newCursorPos.line = mTabStopY;
        newCursorPos.ch = tabStopBegin;
        setActiveSelectionMode(QSynedit::SelectionMode::Normal);
        setCaretAndSelection(newCursorPos,newCursorPos,CharPos{tabStopEnd, mTabStopY});

        mTabStopBegin = tabStopBegin;
        mTabStopEnd = tabStopEnd;
        mLineBeforeTabStop = lineText().mid(0, mTabStopBegin) ;
        mLineAfterTabStop = lineText().mid(mTabStopEnd) ;
        mXOffsetSince=0;
        mUserCodeInTabStops.pop_front();
    }
}

void Editor::setExporterHighlightHandler(
        QSynedit::Exporter &exporter, const QSynedit::PSyntaxer &syntaxer,
        const QString &schemeName, bool useEditorColors)
{
    auto exportStatementColors = mStatementColors;
    if (!useEditorColors) {
        exportStatementColors = std::make_shared<QHash<StatementKind, PColorSchemeItem> >();
        mColorManager->updateStatementColors(exportStatementColors, schemeName);
    }
    exporter.setOnFormatTokens(
                [this, syntaxer, exportStatementColors]
                (int line, QSynedit::PaintHighlightTokenList &tokens) {
        prepareHighlightTokens(line, tokens, syntaxer, exportStatementColors, false);
    });
}

void Editor::onScrollBarValueChanged()
{
    if(mFunctionTooltip) mFunctionTooltip->hide();
}

void Editor::updateHoverLink(int line)
{
    viewport()->setCursor(Qt::PointingHandCursor);
    if (mHoverModifiedLine!=line) invalidateLine(mHoverModifiedLine);
    mHoverModifiedLine=line;
    invalidateLine(mHoverModifiedLine);
}

void Editor::cancelHoverLink()
{
    if (mHoverModifiedLine != -1) {
        invalidateLine(mHoverModifiedLine);
        mHoverModifiedLine = -1;
    }
}

QSize Editor::calcCompletionPopupSize()
{
    int screenHeight = screen()->size().height();
    int screenWidth = screen()->size().width();
    int popWidth = std::min(mCodeCompletionSettings->widthInColumns() * charWidth(),
                            screenWidth / 2) + 4;
    int popHeight = std::min(mCodeCompletionSettings->heightInLines() * textHeight(),
                             (screenHeight / 2 - textHeight() * 2)) + 4;
    return QSize{popWidth, popHeight};
}

FileType Editor::fileType() const
{
    return mFileType;
}

void Editor::setFileType(FileType newFileType, bool parse)
{
    if (newFileType == FileType::None)
        newFileType = getFileType(mFilename);
    if (mFileType==newFileType)
        return;
    ParserLanguage oldLanguage = calcParserLanguage();
    QSynedit::PConstSyntaxer oldSyntaxer = syntaxer();
    mFileType = newFileType;
    setSyntaxer(SyntaxerManager::getSyntaxer(mFileType));
    setIndenter(SyntaxerManager::getIndenter(syntaxer()->language()));
    setUseCodeFolding(syntaxer()->supportFolding());
    applyColorScheme(mEditorSettings->colorScheme());
    ParserLanguage newLanguage = calcParserLanguage();
    emit fileTypeChanged(this);
    if (parse && oldLanguage != newLanguage)
        reparse();
    if (parse && syntaxer()->language() != oldSyntaxer->language()) {
        reparseTodo();
        checkSyntaxInBack();
    }
    emit statusChanged(QSynedit::StatusChange::Custom0);
}

void Editor::syncFileTypeFromPeer(FileType newFileType)
{
    if (mFileType == newFileType)
        return;
    mFileType = newFileType;
    // the syntaxer is shared via the document and already switched by the
    // peer; only adopt the view-side consequences
    setIndenter(SyntaxerManager::getIndenter(syntaxer()->language()));
    setUseCodeFolding(syntaxer()->supportFolding());
    applyColorScheme(mEditorSettings->colorScheme());
    emit statusChanged(QSynedit::StatusChange::Custom0);
}

void Editor::syncEncoding(const QByteArray &editorEncoding, const QByteArray &fileEncoding) noexcept
{
    bool editorChanged = (mEditorEncoding != editorEncoding);
    bool fileChanged = (mFileEncoding != fileEncoding);
    if (!editorChanged && !fileChanged)
        return;
    mEditorEncoding = editorEncoding;
    mFileEncoding = fileEncoding;
    if (editorChanged)
        emit editorEncodingChanged(this);
    if (fileChanged)
        emit fileEncodingChanged(this);
}

void Editor::openFileInContext(const QString &filename, const CharPos& caretPos)
{
    emit openFileRequested(filename, getFileType(filename), QString(), caretPos);
}

PStatement Editor::resolveClassOrConstructorAt(const PStatement &statement, const CharPos &pos)
{
    if (statement && statement->kind == StatementKind::Constructor) {
        QString token;
        int start;
        QSynedit::PTokenAttribute attri;
        if (getTokenAttr(pos,token,start,attri)) {
            QString s = lineText(pos.line);
            QString prefix = s.left(start).trimmed();
            if (prefix.endsWith("class") || prefix.endsWith("struct")
                    || prefix.endsWith("union")) {
                return statement->parentScope.lock();
            }
            int nextPos = start+token.length();
            while (nextPos<s.length() && CppParser::isSpaceChar(s[nextPos]))
                nextPos++;
            if (nextPos >= s.length() || (s[nextPos]!='(' && s[nextPos]!='{')) {
                return statement->parentScope.lock();
            }
        }
    }
    return statement;
}

int Editor::previousIdChars(const CharPos &pos)
{
    if (pos.ch == 0)
        return 0;
    QString token;
    QSynedit::PTokenAttribute attr;
    int start;
    QSynedit::TokenType tokenType;
    if (getTokenAttr(CharPos{pos.ch-1, pos.line}, token, start, attr, &tokenType)) {
        if (tokenType == QSynedit::TokenType::Identifier
                || tokenType == QSynedit::TokenType::Keyword)
            return pos.ch - start;
    }
    return 0;
}

IconsManager *Editor::iconsManager() const
{
    return mIconsManager;
}

void Editor::setIconsManager(IconsManager *newIconsManager)
{
    if (mIconsManager!=newIconsManager) {
        mIconsManager = newIconsManager;
        invalidateGutter();
    }
}

ColorManager *Editor::colorManager() const
{
    return mColorManager;
}

void Editor::setColorManager(ColorManager *newColorManager)
{
    mColorManager = newColorManager;
}

void Editor::setInProjectQueryFunc(const InProjectQueryFunc &newInProjectQueryFunc)
{
    mInProjectQueryFunc = newInProjectQueryFunc;
}

bool Editor::codeCompletionEnabled() const
{
    return mCodeCompletionEnabled;
}

const GetMacroVarsFunc &Editor::getMacroVarsFunc() const
{
    return mGetMacroVarsFunc;
}

void Editor::setGetMacroVarsFunc(const GetMacroVarsFunc &newGetMacroVarsFunc)
{
    mGetMacroVarsFunc = newGetMacroVarsFunc;
}


#ifdef ENABLE_SDCC
const GetCompilerTypeForEditorFunc &Editor::getCompilerTypeForEditorFunc() const
{
    return mGetCompilerTypeForEditorFunc;
}

void Editor::setGetCompilerTypeForEditorFunc(const GetCompilerTypeForEditorFunc &newGetCompilerTypeForEditorFunc)
{
    mGetCompilerTypeForEditorFunc = newGetCompilerTypeForEditorFunc;
}
#endif

void Editor::setCodeCompletionSettings(const CodeCompletionSettings *newCodeCompletionSettings)
{
    mCodeCompletionSettings = newCodeCompletionSettings;
}

void Editor::setEditorSettings(const EditorSettings *newEditorSettings)
{
    mEditorSettings = newEditorSettings;
    // the global setting is only the default for newly created editors
    mWordWrap = newEditorSettings->wordWrap();
}

bool Editor::wordWrap() const
{
    return mWordWrap;
}

void Editor::setWordWrap(bool value)
{
    if (mWordWrap == value)
        return;
    mWordWrap = value;
    QSynedit::EditorOptions options = getOptions();
    options.setFlag(QSynedit::EditorOption::WordWrap, value);
    setOptions(options);
}

const CanShowEvalTipFunc &Editor::canShowEvalTipFunc() const
{
    return mCanShowEvalTipFunc;
}

void Editor::setCanShowEvalTipFunc(const CanShowEvalTipFunc &newCanShowEvalTipFunc)
{
    mCanShowEvalTipFunc = newCanShowEvalTipFunc;
}

QFileSystemWatcher *Editor::fileSystemWatcher() const
{
    return mFileSystemWatcher;
}

void Editor::setFileSystemWatcher(QFileSystemWatcher *newFileSystemWatcher)
{
    mFileSystemWatcher = newFileSystemWatcher;
}

CodeSnippetsManager *Editor::codeSnippetsManager() const
{
    return mCodeSnippetsManager;
}

void Editor::setCodeSnippetsManager(CodeSnippetsManager *newCodeSnippetsManager)
{
    mCodeSnippetsManager = newCodeSnippetsManager;
}

const EvalTipReadyCallback &Editor::evalTipReadyCallback() const
{
    return mEvalTipReadyCallback;
}

void Editor::setEvalTipReadyCallback(const EvalTipReadyCallback &newEvalTipReadyCallback)
{
    mEvalTipReadyCallback = newEvalTipReadyCallback;
}

const RequestEvalTipFunc &Editor::requestEvalTipFunc() const
{
    return mRequestEvalTipFunc;
}

void Editor::setRequestEvalTipFunc(const RequestEvalTipFunc &newRequestEvalTipFunc)
{
    mRequestEvalTipFunc = newRequestEvalTipFunc;
}

const GetFileStreamFunc &Editor::getFileStreamCallBack() const
{
    return mGetFileStreamFunc;
}

void Editor::setGetFileStreamCallBack(const GetFileStreamFunc &newGetFileStreamCallBack)
{
    mGetFileStreamFunc = newGetFileStreamCallBack;
}

const GetOpennedEditorFunc &Editor::getOpennedEditorFunc() const
{
    return mGetOpennedEditorFunc;
}

void Editor::setGetOpennedFunc(const GetOpennedEditorFunc &newOpennedEditorProviderCallBack)
{
    mGetOpennedEditorFunc = newOpennedEditorProviderCallBack;
}

CodeCompletionPopup *Editor::completionPopup() const
{
    return mCompletionPopup;
}

void Editor::setCompletionPopup(CodeCompletionPopup *newCompletionPopup)
{
    mCompletionPopup = newCompletionPopup;
}

HeaderCompletionPopup *Editor::headerCompletionPopup() const
{
    return mHeaderCompletionPopup;
}

void Editor::setHeaderCompletionPopup(HeaderCompletionPopup *newHeaderCompletionPopup)
{
    mHeaderCompletionPopup = newHeaderCompletionPopup;
}

FunctionTooltipWidget *Editor::functionTooltip() const
{
    return mFunctionTooltip;
}

void Editor::setFunctionTooltip(FunctionTooltipWidget *newFunctionTooltip)
{
    mFunctionTooltip = newFunctionTooltip;
}

bool Editor::autoBackupEnabled() const
{
    return mAutoBackupEnabled;
}

void Editor::setAutoBackupEnabled(bool newEnableAutoBackup)
{
    mAutoBackupEnabled = newEnableAutoBackup;
    if (mAutoBackupEnabled) {
        initAutoBackup();
    } else {
        cleanAutoBackup();
    }
}

const QString &Editor::contextFile() const
{
    return mContextFile;
}

void Editor::setContextFile(const QString &newContextFile, bool parse)
{
    QString s = newContextFile.trimmed();
    if (mContextFile == s)
        return;
    ParserLanguage oldLanguage = calcParserLanguage();
    mContextFile = s;
    if (parse && oldLanguage!=calcParserLanguage())
        reparse();
}

Editor *Editor::syntaxCheckTargetEditor()
{
    if (modified() || mContextFile.isEmpty() || mContextFile == mFilename
            || !mGetOpennedEditorFunc) {
        return this;
    }
    Editor *contextEditor = mGetOpennedEditorFunc(mContextFile);
    if (!contextEditor)
        return this;
    if (!mParser || !mParser->freeze())
        return contextEditor;
    auto action = finally([this] {
        mParser->unFreeze();
    });
    if (!mParser->hasReplayRecord(mContextFile)
            || mParser->getIncludedFiles(mContextFile).contains(mFilename)) {
        return contextEditor;
    }
    return this;
}

quint64 Editor::lastFocusOutTime() const
{
    return mLastFocusOutTime;
}

bool Editor::canAutoSave() const
{
    return mCanAutoSave;
}

void Editor::setCanAutoSave(bool newCanAutoSave)
{
    mCanAutoSave = newCanAutoSave;
}

const QDateTime &Editor::hideTime() const
{
    return mHideTime;
}

void Editor::setHideTime(const QDateTime &newHideTime)
{
    mHideTime = newHideTime;
}

const std::shared_ptr<QHash<StatementKind, std::shared_ptr<ColorSchemeItem> > > &Editor::statementColors() const
{
    return mStatementColors;
}

void Editor::setStatementColors(const std::shared_ptr<QHash<StatementKind, std::shared_ptr<ColorSchemeItem> > > &newStatementColors)
{
    mStatementColors = newStatementColors;
}

void Editor::gotoDeclaration(const CharPos &pos)
{
    if (!parser())
        return;
    // Exit early, don't bother creating a stream (which is slow)
    QStringList expression = CppExpressionExtractor::extract(this, syntaxer(), pos);

    // Find it's definition
    PStatement statement = parser()->findStatementOf(
                filename(),
                expression,
                pos.line, pos.ch);
    statement = resolveClassOrConstructorAt(statement, pos);

    if (!statement)
        return;
    StatementOccurrence declaration = statementDeclarationForNavigation(statement, mFilename);
    if (!declaration.range.start.isValid())
        return;
    if (declaration.fileName == mFilename && declaration.range.start.line == pos.line) {
        StatementOccurrence definition = statementDefinitionForNavigation(statement);
        if (definition.range.start.isValid())
            openFileInContext(definition.fileName, CharPos{definition.range.start.column, definition.range.start.line});
        else
            openFileInContext(declaration.fileName, CharPos{declaration.range.start.column, declaration.range.start.line});
    } else {
        openFileInContext(declaration.fileName, CharPos{declaration.range.start.column, declaration.range.start.line});
    }
}

void Editor::gotoDefinition(const CharPos &pos)
{
    if (!parser())
        return;
    QStringList expression = CppExpressionExtractor::extract(this, syntaxer(), pos);

    // Find it's definition
    PStatement statement = parser()->findStatementOf(
                filename(),
                expression,
                pos.line, pos.ch);
    statement = resolveClassOrConstructorAt(statement, pos);
    if (!statement)
        return;
    StatementOccurrence definition = statementDefinitionForNavigation(statement);
    if (!definition.range.start.isValid())
        return;
    if (definition.fileName == mFilename && definition.range.start.line == pos.line) {
        StatementOccurrence declaration = statementDeclarationForNavigation(statement, mFilename);
        if (declaration.range.start.isValid())
            openFileInContext(declaration.fileName, CharPos{declaration.range.start.column, declaration.range.start.line});
        else
            openFileInContext(definition.fileName, CharPos{definition.range.start.column, definition.range.start.line});
    } else {
        openFileInContext(definition.fileName, CharPos{definition.range.start.column, definition.range.start.line});
    }
}

QString getWordAtPosition(QSynedit::QSynEdit *editor, const CharPos &p, CharPos &pWordBegin, CharPos &pWordEnd, Editor::WordPurpose purpose)
{
    QString result = "";
    QString s;
    if (!editor->validInDoc(p)) {
        pWordBegin = p;
        pWordEnd = p;
        return "";
    }

    s = editor->lineText(p.line);
    int len = s.length();

    int wordBegin = p.ch - 1;
    int wordEnd = p.ch;

    // Copy forward until end of word
    if (purpose == Editor::WordPurpose::wpEvaluation
            || purpose == Editor::WordPurpose::wpInformation) {
        while (wordEnd < len) {
            if ((purpose == Editor::WordPurpose::wpEvaluation)
                    && (s[wordEnd ] == '[')) {
                if (!findComplement(s, '[', ']', wordEnd, 1))
                    break;
            } else if (editor->isIdentChar(s[wordEnd])) {
                wordEnd++;
            } else
                break;
        }
    }


    // Copy backward until % .
    if (purpose == Editor::WordPurpose::wpATTASMKeywords) {
        while ((wordBegin >= 0) && (wordBegin < len)) {
           if (editor->isIdentChar(s[wordBegin]))
               wordBegin--;
           else if (s[wordBegin] == '%') {
               wordBegin--;
               break;
           } else if (s[wordBegin] == '.') {
                   wordBegin--;
                   break;
           } else
               break;
        }
    }

    if (purpose == Editor::WordPurpose::wpKeywords) {
        while ((wordBegin >= 0) && (wordBegin < len)) {
           if (editor->isIdentChar(s[wordBegin])) {
               wordBegin--;
           } else if (s[wordBegin] == '.') {
               wordBegin--;
           } else
               break;
        }
    }

    // Copy backward until #
    if (purpose == Editor::WordPurpose::wpDirective) {
        while ((wordBegin >= 0) && (wordBegin < len)) {
           if (editor->isIdentChar(s[wordBegin]))
               wordBegin--;
           else if (s[wordBegin] == '#') {
               wordBegin--;
               break;
           } else
               break;
        }
    }

    // Copy backward until @
    if (purpose == Editor::WordPurpose::wpJavadoc) {
        while ((wordBegin >= 0) && (wordBegin < len)) {
           if (editor->isIdentChar(s[wordBegin]))
               wordBegin--;
           else if (s[wordBegin] == '@') {
               wordBegin--;
               break;
           } else
               break;
        }
    }

    // Copy backward until begin of path
    if (purpose == Editor::WordPurpose::wpHeaderCompletion) {
        while ((wordBegin >= 0) && (wordBegin < len)) {
            if (editor->isIdentChar(s[wordBegin])) {
                wordBegin--;
            } else if (s[wordBegin] == '.'
                    || s[wordBegin] == '+') {
                wordBegin--;
            } else if (s[wordBegin] == '/'
                     || s[wordBegin] == '\\') {
                wordBegin--;
                break;
            } else
                break;
        }
    }

    if (purpose == Editor::WordPurpose::wpHeaderCompletionStart) {
        while ((wordBegin >= 0) && (wordBegin < len)) {
            if (s[wordBegin] == '"'
                    || s[wordBegin] == '<') {
                wordBegin--;
                break;
            } else if (s[wordBegin] == '/'
                         || s[wordBegin] == '\\'
                         || s[wordBegin] == '.') {
                    wordBegin--;
            } else  if (editor->isIdentChar(s[wordBegin]))
                wordBegin--;
            else
                break;
        }
    }

//        && ( wordBegin < len)
    // Copy backward until begin of word
    if (purpose == Editor::WordPurpose::wpCompletion
            || purpose == Editor::WordPurpose::wpEvaluation
            || purpose == Editor::WordPurpose::wpInformation) {
        while ((wordBegin >= 0) && (wordBegin<len)) {
            if (s[wordBegin] == ']') {
                if (!findComplement(s, ']', '[', wordBegin, -1))
                    break;
                else
                    wordBegin--; // step over mathing [
            } else if (editor->isIdentChar(s[wordBegin])) {
                wordBegin--;
            } else if (s[wordBegin] == '.'
                       || s[wordBegin] == ':'
                       || s[wordBegin] == '~') { // allow destructor signs
                wordBegin--;
            } else if (
                       (s[wordBegin] == '>')
                       && (wordBegin+2<len)
                       && (s[wordBegin+1]==':')
                       && (s[wordBegin+2]==':')
                       ) { // allow template
                if (!findComplement(s, '>', '<', wordBegin, -1))
                    break;
                else
                    wordBegin--; // step over >
            } else if ((wordBegin-1 >= 0)
                       && (s[wordBegin - 1] == '-')
                       && (s[wordBegin] == '>')) {
                wordBegin-=2;
            } else if ((wordBegin-1 >= 0)
                   && (s[wordBegin - 1] == ':')
                   && (s[wordBegin] == ':')) {
                wordBegin-=2;
            } else if ((wordBegin > 0)
                       && (s[wordBegin] == ')')) {
                if (!findComplement(s, ')', '(', wordBegin, -1))
                    break;
                else
                    wordBegin--; // step over mathing (
            } else
                break;
        }
    }
    wordBegin++;
    // Get end result
    result = s.mid(wordBegin, wordEnd - wordBegin);
    pWordBegin.line = p.line;
    pWordBegin.ch = wordBegin;
    pWordEnd.line = p.line;
    pWordEnd.ch = wordEnd;

    // last line still have part of word
    if (!result.isEmpty()
            && (
                result[0] == '.'
                || result[0] == '-')
            && (purpose == Editor::WordPurpose::wpCompletion
                || purpose == Editor::WordPurpose::wpEvaluation
                || purpose == Editor::WordPurpose::wpInformation)) {
        int i = wordBegin-1;
        int line=p.line;
        while (line>=0) {
            while (i>=0) {
                if (s[i] == ' '
                        || s[i] == '\t')
                    i--;
                else
                    break;
            }
            if (i<0) {
                line--;
                if (line>=0) {
                    s=editor->lineText(line);
                    i=s.length()-1;
                    continue;
                } else
                    break;
            } else {
                CharPos highlightPos;
                CharPos pDummy;
                highlightPos.line = line;
                highlightPos.ch = i;
                result = getWordAtPosition(editor, highlightPos,pWordBegin,pDummy,purpose)+result;
                break;
            }
        }
    }

    // Strip function parameters
    int paramBegin,paramEnd;
    while (true) {
        paramBegin = result.indexOf('(');
        if (paramBegin > 0) {
            paramEnd = paramBegin;
            if ((paramBegin==0)
                    && findComplement(result, '(', ')', paramEnd, 1)
                    && (paramEnd == result.length()-1) ) {
                //remove the enclosing parenthese pair
                result = result.mid(1,result.length()-2);
                continue;
            } else {
                paramEnd = paramBegin;
              if (findComplement(result, '(', ')', paramEnd, 1)) {
                  result.remove(paramBegin, paramEnd - paramBegin + 1);
              } else
                  break;
            }
        } else
            break;
    }

    paramBegin = 0;
    while ((paramBegin < result.length()) && (result[paramBegin] == '*')) {
        paramBegin++;
    }
    result.remove(0,paramBegin);
    return result;
}

QString Editor::getPreviousWordAtPositionForSuggestion(const CharPos &p, QSynedit::TokenType &wordType)
{
    wordType = QSynedit::TokenType::Default;
    QString result;
    if (!validInDoc(p)) {
        return "";
    }
    //we use cpp syntaxer here

    Q_ASSERT(syntaxer()->language() == QSynedit::ProgrammingLanguage::CPP);
    bool inFunc = testInFunc(p);

    int line = p.line;
    int ch = p.ch;
    if (line>=lineCount() || line<0)
        return "";
    QStringList tokenList;
    QList<QSynedit::TokenType> tokenTypeList;
    QSynedit::PSyntaxer pSyntaxer = syntaxer()->createInstance();
    startParseLine(pSyntaxer.get(),line);
    while (!pSyntaxer->eol()) {
        QSynedit::PTokenAttribute attr = pSyntaxer->getTokenAttribute();
        QSynedit::TokenType tokenType = pSyntaxer->getTokenType();
        int start = pSyntaxer->getTokenPos();
        int end = start + pSyntaxer->getTokenLen();
        if (start>=ch ) {
            break;
        }
        QString token = pSyntaxer->getToken();
        if (tokenType != QSynedit::TokenType::Comment
                && tokenType != QSynedit::TokenType::Space) {
            tokenList.append(token);
            tokenTypeList.append(tokenType);
        }
        if (end>=ch) {
            if (tokenType == QSynedit::TokenType::Identifier
                    || tokenType == QSynedit::TokenType::Keyword) {
                tokenList.pop_back();
                tokenTypeList.pop_back();
            }
        }
        pSyntaxer->next();
    }
    if (tokenList.isEmpty())
        return "";

    int bracketLevel=0;
    bool skipNextWord=false;
    int i;
    for (i=tokenList.size()-1;i>=0;i--) {
        if (tokenTypeList[i] == QSynedit::TokenType::Symbol
                && (tokenList[i] == ">"
                    || tokenList[i] == "]")) {
            bracketLevel++;
        } else if (tokenTypeList[i] == QSynedit::TokenType::Symbol
                && (tokenList[i] == "<"
                    || tokenList[i] == "[")) {
                       bracketLevel--;
            if (bracketLevel>0)
               bracketLevel--;
            else
               return "";
        } else if (bracketLevel==0) {
            //Differentiate multiple definition and function parameter define here
            if (tokenTypeList[i] == QSynedit::TokenType::Symbol
                            && (tokenList[i] == ",")) {
                if (inFunc) // in func, dont skip ','
                    break;
                else
                    skipNextWord=true;
            } else if (skipNextWord) {
                skipNextWord = false;
            } else {
                wordType = tokenTypeList[i];
                // if (tokenListType[i] == QSynedit::TokenType::Keyword)
                //     &&(CppTypeQualifiers.contains(tokenList[i])) {
                //     hasTypeQualifier = true;
                //     return "";
                // } else
                return tokenList[i];
            }
        }
    }
    return "";
}


CodeFormat::FormatOptions Editor::effectiveFormatOptions() const
{
    CodeFormat::FormatOptions opt = pSettings ? pSettings->codeFormatter().formatOptions()
                                              : CodeFormat::FormatOptions::defaults();
    if (opt.indentFromEditor) {
        CodeFormat::applyIndentSettings(opt, indentType() == QSynedit::IndentStyleType::Tab,
                                        indentWidth(), tabSize());
    } else if (pSettings) {
        const auto &ed = pSettings->editor();
        CodeFormat::applyIndentSettings(opt, ed.defaultIndentType() == QSynedit::IndentStyleType::Tab,
                                        ed.defaultIndentWidth(), ed.tabWidth());
    }
    return opt;
}

void Editor::reformat(bool doReparse)
{
    reformatImpl(doReparse, false);
}

void Editor::reformatSelection(bool doReparse)
{
    reformatImpl(doReparse, true);
}

void Editor::reformatImpl(bool doReparse, bool selectionOnly)
{
    auto doc = document();
    if (readOnly() || !doc || !syntaxer())
        return;
    if (syntaxer()->language() != QSynedit::ProgrammingLanguage::CPP)
        return;
    if (selectionOnly && !hasSelContent())
        return;

    QVector<CodeFormat::LineTokensInput> lines;
    int versionBefore = 0;
    {
        QSynedit::Document::LockGuard guard(doc.get());
        const int n = doc->count();
        versionBefore = doc->contentVersion();
        lines.reserve(n);
        for (int i = 0; i < n; ++i) {
            const QSynedit::LineTokenSnapshot snap = doc->getLineTokenSnapshot(i);
            CodeFormat::LineTokensInput in;
            in.text = snap.text;
            in.tokens = snap.tokens;
            in.tokensComplete = snap.cacheable;
            lines.append(in);
        }
    }

    CodeFormat::FormatOptions opt = effectiveFormatOptions();

    CodeFormat::SemanticHints hints;
    const CodeFormat::SemanticHints *hintsPtr = nullptr;
    if (opt.useParserSemantics && mParser && !mParser->parsing() && !mModifiedYetNotReparse) {
        hints = CodeFormat::buildParserSemanticHints(mParser, filename(), lines);
        hintsPtr = &hints;
    }

    CodeFormat::FormatRequest req;
    req.lines = lines;
    req.options = opt;
    req.hints = hintsPtr;
    if (hasSelContent()) {
        const QSynedit::CharPos a = std::min(selBegin(), selEnd());
        const QSynedit::CharPos b = std::max(selBegin(), selEnd());
        int l0 = a.line;
        int l1 = b.line;
        if (b.ch == 0 && l1 > l0)
            --l1;
        if (l1 >= l0) {
            req.lineRange.startLine = l0;
            req.lineRange.endLine = l1;
        }
    }

    QVector<CodeFormat::TextReplacement> edits = CodeFormat::formatLines(req);
    const QString newContent = CodeFormat::applyReplacementsToLines(lines, edits);
    if (doc->contentVersion() != versionBefore)
        return;

    QString origJoined;
    for (int i = 0; i < lines.size(); ++i) {
        if (i > 0)
            origJoined.append(QLatin1Char('\n'));
        origJoined.append(lines[i].text);
    }
    const quint64 reparseCountBefore = mReparseRequestCount;
    if (newContent != origJoined)
        replaceContent(newContent);
    if (doReparse && mReparseRequestCount == reparseCountBefore) {
        reparse();
        checkSyntaxInBack();
        reparseTodo();
    }
}

namespace {
qint64 mapOffsetThroughEdits(qint64 p, const QVector<CodeFormat::TextReplacement> &edits,
                             const QVector<qint64> &prefix)
{
    qint64 delta = 0;
    for (const CodeFormat::TextReplacement &r : edits) {
        const qint64 a = prefix[r.from.line] + r.from.ch;
        const qint64 b = prefix[r.to.line] + r.to.ch;
        if (p <= a)
            break;
        if (p >= b) {
            delta += qint64(r.newText.size()) - (b - a);
            continue;
        }
        const qint64 oldSpan = b - a;
        const qint64 newSpan = r.newText.size();
        return a + delta + (oldSpan > 0 ? (p - a) * newSpan / oldSpan : newSpan);
    }
    return p + delta;
}
}

void Editor::autoFormatLineRange(int firstLine, int lastLine, bool singleLineOnly)
{
    auto doc = document();
    if (readOnly() || !doc || !syntaxer())
        return;
    if (syntaxer()->language() != QSynedit::ProgrammingLanguage::CPP)
        return;
    const int docCount = doc->count();
    firstLine = qBound(0, firstLine, docCount - 1);
    lastLine = qBound(firstLine, lastLine, docCount - 1);

    CodeFormat::FormatOptions opt = effectiveFormatOptions();
    if (singleLineOnly) {
        // Enter auto-format may only change indentation and inline spaces of the
        // completed line: never break/join lines or add/remove blank lines.
        opt.preserveBraces = true;
        opt.reflowMode = CodeFormat::ReflowMode::KeepUserBreaks;
        opt.compressBlankLines = false;
        opt.afterDefBlank.fill(CodeFormat::AfterDefBlankMode::Keep);
    }

    // Context window above the target range supplies brace-stack indent context;
    // LineRange restricts all edits to the target span only.
    const int winStart = std::max(0, firstLine - 200);
    const int winEnd = std::min(docCount - 1, lastLine + 1);
    QVector<CodeFormat::LineTokensInput> winLines;
    winLines.reserve(winEnd - winStart + 1);
    {
        QSynedit::Document::LockGuard guard(doc.get());
        for (int l = winStart; l <= winEnd; ++l) {
            const QSynedit::LineTokenSnapshot snap = doc->getLineTokenSnapshot(l);
            CodeFormat::LineTokensInput in;
            in.text = snap.text;
            in.tokens = snap.tokens;
            in.tokensComplete = snap.cacheable;
            winLines.append(in);
        }
    }

    QVector<qint64> origStarts(winLines.size(), 0);
    for (int i = 1; i < winLines.size(); ++i)
        origStarts[i] = origStarts[i - 1] + winLines[i - 1].text.size() + 1;

    const QSynedit::CharPos oldCaret = caretPos();
    qint64 origCaretOff = -1;
    if (oldCaret.line >= winStart && oldCaret.line <= winEnd) {
        const int li = oldCaret.line - winStart;
        origCaretOff = origStarts[li] + std::min(oldCaret.ch, int(winLines[li].text.size()));
    }

    // The newly edited line has not been reparsed yet: evaluate only the ambiguous
    // identifier/qualified-name candidates left of '*'/'&' with the parser's non-blocking
    // evalExpression (skips position-keyed AST ranges which have shifted on Enter).
    CodeFormat::SemanticHints localHints;
    CodeFormat::LineRange targetRange;
    targetRange.startLine = firstLine - winStart;
    targetRange.endLine = lastLine - winStart;
    if (opt.useParserSemantics && mParser && !mParser->parsing())
        CodeFormat::buildExprTypeHints(mParser, filename(), winLines, winStart,
                                       targetRange, localHints);

    CodeFormat::FormatRequest req;
    req.lines = winLines;
    req.lineRange = targetRange;
    req.options = opt;
    req.hints = localHints.identifierIsType.isEmpty() ? nullptr : &localHints;

    const QVector<CodeFormat::TextReplacement> edits = CodeFormat::formatLines(req);
    if (edits.isEmpty())
        return;
    const QString outText = CodeFormat::applyReplacementsToLines(winLines, edits);
    const QStringList outLines = outText.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
    if (singleLineOnly && outLines.size() != winLines.size())
        return;

    QVector<qint64> outStarts(outLines.size(), 0);
    for (int i = 1; i < outLines.size(); ++i)
        outStarts[i] = outStarts[i - 1] + outLines[i - 1].size() + 1;

    const int idxFirst = firstLine - winStart;
    const int idxLast = lastLine - winStart;
    const int followCount = winEnd - lastLine;
    const int lastOutTargetIdx = int(outLines.size()) - followCount - 1;
    if (lastOutTargetIdx < idxFirst)
        return;

    const qint64 startOutOff = outStarts[idxFirst];
    const qint64 endOutOff = outStarts[lastOutTargetIdx] + outLines[lastOutTargetIdx].size();
    const QString outSpan = outText.mid(int(startOutOff), int(endOutOff - startOutOff));

    QString oldSpanText;
    for (int i = idxFirst; i <= idxLast; ++i) {
        if (i > idxFirst)
            oldSpanText.append(QLatin1Char('\n'));
        oldSpanText.append(winLines[i].text);
    }
    if (outSpan == oldSpanText)
        return;

    QSynedit::CharPos mappedCaret = oldCaret;
    if (origCaretOff >= 0) {
        const qint64 mappedOff = mapOffsetThroughEdits(origCaretOff, edits, origStarts);
        int caretLineOut = int(outLines.size()) - 1;
        for (int i = 0; i < outLines.size(); ++i) {
            const qint64 lineEnd = outStarts[i] + outLines[i].size();
            if (mappedOff <= lineEnd || i == outLines.size() - 1) {
                caretLineOut = i;
                break;
            }
        }
        const int newCh = std::min(int(mappedOff - outStarts[caretLineOut]),
                                   int(outLines[caretLineOut].size()));
        mappedCaret = QSynedit::CharPos{std::max(0, newCh), winStart + caretLineOut};
    }

    replaceLineSpan(firstLine, lastLine, outSpan);
    setCaretPos(mappedCaret);
}

void Editor::trimTrailingSpaces()
{
    // Removing line-end spaces moves no tokens, so keep AST and switch states untouched.
    const bool oldAutoReparse = autoReparseEnabled();
    const bool oldModifiedYetNotReparse = mModifiedYetNotReparse;
    setAutoReparseEnabled(false);
    auto restoreState = finally([this, oldAutoReparse, oldModifiedYetNotReparse] {
        mModifiedYetNotReparse = oldModifiedYetNotReparse;
        setAutoReparseEnabled(oldAutoReparse);
    });
    QSynEdit::trimTrailingSpaces();
}

void Editor::checkSyntaxInBack()
{
    if (!mAutoReparseEnabled || !mInited)
        return;
    if (readOnly())
        return;
    emit syntaxCheckRequested(this);
}


const PCppParser &Editor::parser() const
{
    return mParser;
}

void Editor::tab()
{
    if (mUserCodeInTabStops.count()>0) {
        int oldLine = caretLine();
        popUserCodeInTabStops();
        if (oldLine!=caretLine()) {
            invalidateLine(oldLine);
        }
        invalidateLine(caretLine());
        return;
    } else {
        if (mTabStopBegin >= 0) {
            mTabStopBegin = -1;
            setCaretPos(selEnd());
            invalidateLine(caretLine());
            return;
        }
    }
    QSynEdit::tab();
}

void Editor::toggleBreakpoint(int line)
{
    if (hasBreakpoint(line)) {
        mBreakpointLines.remove(line);
        emit breakpointRemoved(this, line);
    } else {
        mBreakpointLines.insert(line);
        emit breakpointAdded(this, line);
    }

    invalidateGutterLine(line);
    invalidateLine(line);
}

void Editor::clearBreakpoints()
{
    emit breakpointsCleared(this);
    mBreakpointLines.clear();
    invalidate();
}

bool Editor::hasBreakpoint(int line)
{
    return mBreakpointLines.contains(line);
}

void Editor::toggleBookmark(int line)
{
    if (hasBookmark(line)) {
        removeBookmark(line);
    } else {
        addBookmark(line);
    }
}

void Editor::addBookmark(int line)
{
    mBookmarkLines.insert(line);
    invalidateGutterLine(line);
}

void Editor::removeBookmark(int line)
{
    mBookmarkLines.remove(line);
    invalidateGutterLine(line);
}

bool Editor::hasBookmark(int line) const
{
    return mBookmarkLines.contains(line);
}

void Editor::clearBookmarks()
{
    mBookmarkLines.clear();
    invalidateGutter();
}

void Editor::removeActiveBreakpoint()
{
    if (mActiveBreakpointLine!=-1) {
        int oldLine = mActiveBreakpointLine;
        mActiveBreakpointLine = -1;
        invalidateGutterLine(oldLine);
        invalidateLine(oldLine);
    }
}

void Editor::setActiveBreakpoint(int line)
{
    if (line != mActiveBreakpointLine) {
        removeActiveBreakpoint();

        // Put the caret at the active breakpoint
        mActiveBreakpointLine = line;

        // Invalidate new active line
        invalidateGutterLine(line);
        invalidateLine(line);
    }
}

void Editor::applySettings()
{
    Q_ASSERT(mEditorSettings!=nullptr);
    beginInternalChanges();
    QSynedit::EditorOptions options = QSynedit::EditorOption::AltSetsColumnMode
            | QSynedit::EditorOption::DragDropEditing | QSynedit::EditorOption::DropFiles
            | QSynedit::EditorOption::RightMouseMovesCursor
            | QSynedit::EditorOption::TabIndent
            | QSynedit::EditorOption::GroupUndo
            | QSynedit::EditorOption::SelectWordByDblClick;

    //options
    options.setFlag(QSynedit::EditorOption::ShowLeadingSpaces, mEditorSettings->showLeadingSpaces());
    options.setFlag(QSynedit::EditorOption::ShowTrailingSpaces, mEditorSettings->showTrailingSpaces());
    options.setFlag(QSynedit::EditorOption::ShowInnerSpaces, mEditorSettings->showInnerSpaces());
    options.setFlag(QSynedit::EditorOption::ShowLineBreaks, mEditorSettings->showLineBreaks());
    // per-editor state, not the global default
    options.setFlag(QSynedit::EditorOption::WordWrap, mWordWrap);

    options.setFlag(QSynedit::EditorOption::AutoIndent,mEditorSettings->autoIndent());

    options.setFlag(QSynedit::EditorOption::KeepCaretX,mEditorSettings->keepCaretX());
    options.setFlag(QSynedit::EditorOption::EnhanceHomeKey,mEditorSettings->enhanceHomeKey());
    options.setFlag(QSynedit::EditorOption::EnhanceEndKey,mEditorSettings->enhanceEndKey());

    options.setFlag(QSynedit::EditorOption::AutoHideScrollbars,mEditorSettings->autoHideScrollbar());
    options.setFlag(QSynedit::EditorOption::ScrollPastEol,mEditorSettings->scrollPastEol());
    options.setFlag(QSynedit::EditorOption::ScrollPastEof,mEditorSettings->scrollPastEof());
    options.setFlag(QSynedit::EditorOption::HalfPageScroll,mEditorSettings->halfPageScroll());
    options.setFlag(QSynedit::EditorOption::InvertMouseScroll, false);

    options.setFlag(QSynedit::EditorOption::ShowRainbowColor,
                    mEditorSettings->rainbowParenthesis()
                    && syntaxer()->supportBraceLevel());
    options.setFlag(QSynedit::EditorOption::ForceMonospace,
                    mEditorSettings->forceFixedFontWidth());
    options.setFlag(QSynedit::EditorOption::LigatureSupport,
                    mEditorSettings->enableLigaturesSupport());
    setOptions(options);

    setTabSize(mEditorSettings->tabWidth());
    setInputFormatOptions(mEditorSettings->inputFormatOptions());
    setInsertCaret(mEditorSettings->caretForInsert());
    setOverwriteCaret(mEditorSettings->caretForOverwrite());
    setCaretUseTextColor(mEditorSettings->caretUseTextColor());
    setCaretColor(mEditorSettings->caretColor());

    codeFolding().indentGuides = mEditorSettings->showIndentLines();
    codeFolding().fillIndents = mEditorSettings->fillIndents();
    codeFolding().blankLineIndentGuideMode = mEditorSettings->blankLineIndentGuideMode();
    codeFolding().rainbowIndentGuides = mEditorSettings->rainbowIndentGuides();
    codeFolding().rainbowIndents = mEditorSettings->rainbowIndents();

    QFont f=QFont();
    f.setFamily(mEditorSettings->fontName());
    f.setFamilies(mEditorSettings->fontFamiliesWithControlFont());
    f.setPixelSize(pointToPixel(mEditorSettings->fontSize()));
    f.setStyleStrategy(QFont::PreferAntialias);
    setFont(f);

    // QFont f=QFont(mEditorSettings->fontName());
    // f.setPixelSize(pointToPixel(mEditorSettings->fontSize()));
    // f.setStyleStrategy(QFont::PreferAntialias);
    // setFont(f);
    // QFont f2=QFont(mEditorSettings->nonAsciiFontName());
    // f2.setPixelSize(pointToPixel(mEditorSettings->fontSize()));
    // f2.setStyleStrategy(QFont::PreferAntialias);
    // setFontForNonAscii(f2);
    setLineSpacingFactor(mEditorSettings->lineSpacing());

    // Set gutter properties
    gutter().setLeftOffset(pointToPixel(mEditorSettings->fontSize()) + mEditorSettings->gutterLeftOffset());
    gutter().setRightOffset(pointToPixel(mEditorSettings->fontSize()) + mEditorSettings->gutterRightOffset());
    gutter().setBorderStyle(QSynedit::GutterBorderStyle::None);
    gutter().setUseFontStyle(mEditorSettings->gutterUseCustomFont());
    if (mEditorSettings->gutterUseCustomFont()) {
        f=QFont(mEditorSettings->gutterFontName());
        f.setPixelSize(pointToPixel(mEditorSettings->gutterFontSize()));
    } else {
        f=QFont(mEditorSettings->fontName());
        f.setPixelSize(pointToPixel(mEditorSettings->fontSize()));
    }
    f.setStyleStrategy(QFont::PreferAntialias);
    gutter().setFont(f);
    gutter().setDigitCount(mEditorSettings->gutterDigitsCount());
    gutter().setVisible(mEditorSettings->gutterVisible());
    gutter().setAutoSize(mEditorSettings->gutterAutoSize());
    gutter().setShowLineNumbers(mEditorSettings->gutterShowLineNumbers());
    gutter().setLeadingZeros(mEditorSettings->gutterAddLeadingZero());
    if (mEditorSettings->gutterLineNumbersStartZero())
        gutter().setLineNumberStart(0);
    else
        gutter().setLineNumberStart(1);
    //font color

    if (mEditorSettings->showRightEdgeLine()) {
        setRightEdge(mEditorSettings->rightEdgeWidth());
        setRightEdgeColor(mEditorSettings->rightEdgeLineColor());
    } else {
        setRightEdge(0);
    }

    if (syntaxer()->language() == QSynedit::ProgrammingLanguage::CPP) {
        QSet<QString> set;
        if (mEditorSettings->enableCustomCTypeKeywords()) {
            foreach(const QString& s, mEditorSettings->customCTypeKeywords())
                set.insert(s);
        }
#ifdef ENABLE_SDCC
        if (mGetCompilerTypeForEditorFunc && mGetCompilerTypeForEditorFunc(this) == CompilerType::SDCC) {
            set.unite(SDCCKeywords);
        }
#endif
        ((QSynedit::CppSyntaxer*)(syntaxer().get()))->setCustomTypeKeywords(set);
    }

    mCodeCompletionEnabled = mCodeCompletionSettings && mCodeCompletionSettings->enabled();

    initAutoBackup();

    setMouseWheelScrollSpeed(mEditorSettings->mouseWheelScrollSpeed());
    setMouseSelectionScrollSpeed(mEditorSettings->mouseSelectionScrollSpeed());

    applyColorScheme(mEditorSettings->colorScheme());
    invalidate();
    endInternalChanges();
}

static QSynedit::PTokenAttribute createRainbowAttribute(ColorManager *colorManager, const QString& attrName, const QString& schemeName, const QString& schemeItemName) {
    PColorSchemeItem item = colorManager->getItem(schemeName,schemeItemName);
    if (item) {
        QSynedit::PTokenAttribute attr = std::make_shared<QSynedit::TokenAttribute>(attrName);
        attr->setForeground(item->foreground());
        attr->setBackground(item->background());
        return attr;
    }
    return QSynedit::PTokenAttribute();
}

void Editor::applyColorScheme(const QString& schemeName)
{
    if (mColorManager==nullptr)
        return;
    QSynedit::EditorOptions options = getOptions();
    options.setFlag(QSynedit::EditorOption::ShowRainbowColor,
                    mEditorSettings->rainbowParenthesis()
                    && syntaxer()->supportBraceLevel());
    setOptions(options);
    codeFolding().rainbowIndentGuides = mEditorSettings->rainbowIndentGuides();
    codeFolding().rainbowIndents = mEditorSettings->rainbowIndents();
    mColorManager->applySchemeToSyntaxer(syntaxer(),schemeName);
    if (mEditorSettings->rainbowParenthesis()) {
        QSynedit::PTokenAttribute attr0 =createRainbowAttribute(mColorManager, SYNS_AttrSymbol,
                                                               schemeName,COLOR_SCHEME_BRACE_1);
        QSynedit::PTokenAttribute attr1 =createRainbowAttribute(mColorManager,SYNS_AttrSymbol,
                                                               schemeName,COLOR_SCHEME_BRACE_2);
        QSynedit::PTokenAttribute attr2 =createRainbowAttribute(mColorManager,SYNS_AttrSymbol,
                                                               schemeName,COLOR_SCHEME_BRACE_3);
        QSynedit::PTokenAttribute attr3 =createRainbowAttribute(mColorManager,SYNS_AttrSymbol,
                                                               schemeName,COLOR_SCHEME_BRACE_4);
        setRainbowAttrs(attr0,attr1,attr2,attr3);
    }
    PColorSchemeItem item = mColorManager->getItem(schemeName,COLOR_SCHEME_ACTIVE_LINE);
    if (item) {
        setActiveLineColor(item->background());
    }
    item = mColorManager->getItem(schemeName,COLOR_SCHEME_GUTTER);
    if (item) {
        gutter().setTextColor(item->foreground());
        gutter().setColor(alphaBlend(palette().color(QPalette::Base), item->background()));
    }
    item = mColorManager->getItem(schemeName,COLOR_SCHEME_GUTTER_ACTIVE_LINE);
    if (item) {
        gutter().setActiveLineTextColor(item->foreground());
    }
    item = mColorManager->getItem(schemeName,COLOR_SCHEME_FOLD_LINE);
    if (item) {
        codeFolding().folderBarLinesColor = item->foreground();
    }
    item = mColorManager->getItem(schemeName,COLOR_SCHEME_INDENT_GUIDE_LINE);
    if (item) {
        codeFolding().indentGuidesColor = item->foreground();
    }
    item = mColorManager->getItem(schemeName,COLOR_SCHEME_ERROR);
    if (item) {
        this->mSyntaxErrorColor = item->foreground();
    }
    item = mColorManager->getItem(schemeName,COLOR_SCHEME_WARNING);
    if (item) {
        this->mSyntaxWarningColor = item->foreground();
    }
    item = mColorManager->getItem(schemeName,COLOR_SCHEME_SELECTION);
    if (item) {
        setSelectedForeground(item->foreground());
        setSelectedBackground(item->background());
    } else {
        this->setForegroundColor(palette().color(QPalette::HighlightedText));
        this->setBackgroundColor(palette().color(QPalette::Highlight));
    }
    item = mColorManager->getItem(schemeName,COLOR_SCHEME_ACTIVE_BREAKPOINT);
    if (item) {
        this->mActiveBreakpointForegroundColor = item->foreground();
        this->mActiveBreakpointBackgroundColor = item->background();
    }
    item = mColorManager->getItem(schemeName,COLOR_SCHEME_BREAKPOINT);
    if (item) {
        this->mBreakpointForegroundColor = item->foreground();
        this->mBreakpointBackgroundColor = item->background();
    }
    item = mColorManager->getItem(schemeName,COLOR_SCHEME_TEXT);
    if (item) {
        this->setForegroundColor(item->foreground());
        this->setBackgroundColor(alphaBlend(palette().color(QPalette::Base), item->background()));
    } else {
        this->setForegroundColor(palette().color(QPalette::Text));
        this->setBackgroundColor(palette().color(QPalette::Base));
    }
    item = mColorManager->getItem(schemeName,COLOR_SCHEME_CURRENT_HIGHLIGHTED_WORD);
    if (item) {
        mCurrentHighlighWordForeground = item->foreground();
        mCurrentHighlighWordBackground = item->background();
    } else {
        mCurrentHighlighWordForeground = selectedForeground();
        mCurrentHighlighWordBackground = selectedBackground();
    }
    invalidateAllNonTempLineWidth();
    invalidate();
}

void Editor::setAutoIndent(bool indent)
{
    QSynedit::EditorOptions opts = getOptions();
    opts.setFlag(QSynedit::EditorOption::AutoIndent,indent);
    setOptions(opts);
}

bool Editor::autoIndent()
{
    QSynedit::EditorOptions opts = getOptions();
    return opts.testFlag(QSynedit::EditorOption::AutoIndent);
}

QString Editor::caption() {
    QString result;
    result = QFileInfo(mFilename).fileName();
    if (this->modified()) {
        result.append("[*]");
    }
    if (this->readOnly()) {
        result.append("["+tr("Readonly")+"]");
    }
    result = result.replace("&","&&");
    return result;
}
