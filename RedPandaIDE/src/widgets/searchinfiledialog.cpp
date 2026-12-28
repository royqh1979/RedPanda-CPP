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
#include "searchinfiledialog.h"
#include "ui_searchinfiledialog.h"
#include <QTabBar>
#include <QMessageBox>
#include <QDebug>
#include <QProgressDialog>
#include <QElapsedTimer>
#include <QCompleter>
#include <QFileDialog>
#include <QButtonGroup>
#include "../editor/editor.h"
#include "../mainwindow.h"
#include "../editormanager.h"
#include "../project.h"
#include "../settings.h"
#include "../systemconsts.h"

SearchInFileDialog::SearchInFileDialog(QWidget *parent) :
    QDialog(parent),
    ui(new Ui::SearchInFileDialog)
{
    setWindowFlag(Qt::WindowContextHelpButtonHint,false);
    ui->setupUi(this);
    ui->cbFind->completer()->setCaseSensitivity(Qt::CaseSensitive);
    ui->chkCaseSensetive->setChecked(pSettings->ui().findInFilesMatchCase());
    ui->chkWholeWord->setChecked(pSettings->ui().findInFilesWholeWord());
    ui->chkRegExp->setChecked(pSettings->ui().findInFilesUseRegex());
    connect(ui->chkCaseSensetive, &QCheckBox::toggled, this, [this](bool checked) {
        pSettings->ui().setFindInFilesMatchCase(checked);
        pSettings->ui().save();
    });
    connect(ui->chkWholeWord, &QCheckBox::toggled, this, [this](bool checked) {
        pSettings->ui().setFindInFilesWholeWord(checked);
        pSettings->ui().save();
    });
    connect(ui->chkRegExp, &QCheckBox::toggled, this, [this](bool checked) {
        pSettings->ui().setFindInFilesUseRegex(checked);
        pSettings->ui().save();
    });
    connect(ui->rbCurrentFile, &QRadioButton::toggled,
            this, &SearchInFileDialog::onSearchTypeChanged);
    connect(ui->rbProject, &QRadioButton::toggled,
            this, &SearchInFileDialog::onSearchTypeChanged);
    connect(ui->rbOpenFiles, &QRadioButton::toggled,
            this, &SearchInFileDialog::onSearchTypeChanged);
    connect(ui->rbFolder, &QRadioButton::toggled,
            this, &SearchInFileDialog::onSearchTypeChanged);
    onSearchTypeChanged(true);
}

SearchInFileDialog::~SearchInFileDialog()
{
    delete ui;
}


void SearchInFileDialog::findInFiles(const QString &text)
{
    //Call show() first, to ensure cbFind has the default width.
    show();

    setComboTextAndHistory(ui->cbFind,text,mSearchKeys);
    ui->cbFind->setFocus();
    activateWindow();
}

void SearchInFileDialog::findInFiles(const QString &keyword,
                                     SearchFileScope scope,
                                     QSynedit::SearchOptions options,
                                     bool useRegex,
                                     const QString& folder, const QString& filters,
                                     bool searchSubfolders)
{
    setComboTextAndHistory(ui->cbFind,keyword,mSearchKeys);
    ui->cbFind->setFocus();

    switch(scope) {
    case SearchFileScope::currentFile:
        ui->rbCurrentFile->setChecked(true);
        break;
    case SearchFileScope::openedFiles:
        ui->rbOpenFiles->setChecked(true);
        break;
    case SearchFileScope::wholeProject:
        ui->rbProject->setChecked(true);
        ui->txtFilters->setText(filters);
        break;
    case SearchFileScope::Folder:
        ui->txtFolder->setText(folder);
        ui->txtFilters->setText(filters);
        ui->chkSearchSubFolders->setChecked(searchSubfolders);
        ui->rbFolder->setChecked(true);
        break;
    }
    // Apply options
    ui->chkRegExp->setChecked(useRegex);
    ui->chkCaseSensetive->setChecked(options.testFlag(QSynedit::ssoMatchCase));
    ui->chkWholeWord->setChecked(options.testFlag(QSynedit::ssoWholeWord));
    show();
    activateWindow();
}

void SearchInFileDialog::on_cbFind_currentTextChanged(const QString &value)
{
    ui->btnExecute->setEnabled(!value.isEmpty());
    ui->btnReplace->setEnabled(!value.isEmpty());
}

void SearchInFileDialog::on_btnCancel_clicked()
{
    this->close();
}

void SearchInFileDialog::on_btnExecute_clicked()
{
    doSearch(false);
}

void SearchInFileDialog::doSearch(bool replace)
{
    updateComboHistory(mSearchKeys, ui->cbFind->currentText());

    QSynedit::SearchOptions searchOptions = QSynedit::ssoNone;

    // Apply options
    bool useRegex = (ui->chkRegExp->isChecked());
    if (ui->chkCaseSensetive->isChecked()) {
        searchOptions.setFlag(QSynedit::ssoMatchCase);
    }
    if (ui->chkWholeWord->isChecked()) {
        searchOptions.setFlag(QSynedit::ssoWholeWord);
    }
    close();

    if (ui->txtFilters->text().trimmed().isEmpty())
        ui->txtFilters->setText("*.*");

    // int findCount=0;
    int fileSearched = 0;
    int fileHitted = 0;
    QString keyword = ui->cbFind->currentText();
    if (ui->rbOpenFiles->isChecked()) {
        PSearchResults results = pMainWindow->searchResultModel()->addSearchResults(
                    keyword,
                    searchOptions,
                    useRegex,
                    SearchFileScope::openedFiles
                    );
        // loop through editors, add results to message control
        for (int i=0;i<pMainWindow->editorManager()->pageCount();i++) {
            Editor * e=pMainWindow->editorManager()->operator[](i);
            if (e!=nullptr) {
                fileSearched++;
                PSearchResultTreeItem parentItem = batchFindInEditor(
                            e,
                            e->filename(),
                            keyword,searchOptions,useRegex);
                int t = parentItem->results.size();
                //findCount+=t;
                if (t>0) {
                    fileHitted++;
                    pMainWindow->searchResultModel()->addResultToSearchResults(results,parentItem);
                }
            }
        }
    } else if (ui->rbFolder->isChecked()) {
        PSearchResults results = pMainWindow->searchResultModel()->addSearchResults(
                    keyword,
                    searchOptions,
                    useRegex,
                    SearchFileScope::Folder,
                    ui->txtFolder->text(),
                    ui->txtFilters->text(),
                    ui->chkSearchSubFolders->isChecked()
                    );
        if (ui->txtFilters->text().trimmed().isEmpty()) {
            ui->txtFilters->setText("*.*");
        }
        QDir rootDir(ui->txtFolder->text());
        // loop through editors, add results to message control
        QProgressDialog progressDlg(
                    tr("Calculating files for searching..."),
                    tr("Abort"),
                    0,
                    1,
                    pMainWindow);

        progressDlg.setWindowModality(Qt::WindowModal);
        progressDlg.show();
        QCoreApplication::processEvents();
        QElapsedTimer progressTimer;
        progressTimer.start();
        SearchProgressThrottle progressThrottle(60);
        FileSearchRequest request{
            rootDir.path(), ui->txtFilters->text().split(";"),
            ui->chkSearchSubFolders->isChecked()};
        QList<QFileInfo> files = mFileSearchEngine.collectFiles(
                    request,
                    [&progressDlg, &progressTimer, &progressThrottle](int completed, int) {
            if (!progressThrottle.shouldUpdateAt(progressTimer.elapsed()))
                return;
            progressDlg.setLabelText(
                        SearchInFileDialog::tr(
                            "Calculating files for searching (%1)...").arg(completed));
            QCoreApplication::processEvents();
        },
                    [&progressDlg] {
            return progressDlg.wasCanceled();
        });
        progressDlg.setMaximum(files.count());
        int i=0;
        foreach (const QFileInfo &info, files) {
            QString curFilename =  info.absoluteFilePath();
            i++;
            if (progressThrottle.shouldUpdateAt(progressTimer.elapsed())) {
                progressDlg.setLabelText(tr("Searching %1/%2...").arg(i).arg(files.count())+"<br/>"+curFilename);
                progressDlg.setValue(i);
            }
            if (progressDlg.wasCanceled())
                break;
            Editor * e = pMainWindow->editorManager()->getOpenedEditor(curFilename);
            if (e) {
                fileSearched++;
                PSearchResultTreeItem parentItem = batchFindInEditor(
                            e,
                            e->filename(),
                            keyword,searchOptions,useRegex);
                int t = parentItem->results.size();
                //findCount+=t;
                if (t>0) {
                    fileHitted++;
                    pMainWindow->searchResultModel()->addResultToSearchResults(results,parentItem);
                }
            } else if (fileExists(curFilename)) {
                fileSearched++;
                PSearchResultTreeItem parentItem = batchFindInFile(
                            curFilename,
                            keyword,searchOptions,useRegex);
                int t = parentItem->results.size();
                //findCount+=t;
                if (t>0) {
                    fileHitted++;
                    pMainWindow->searchResultModel()->addResultToSearchResults(results,parentItem);
                }
            }
        }
    } else if (ui->rbCurrentFile->isChecked()) {
        PSearchResults results = pMainWindow->searchResultModel()->addSearchResults(
                    keyword,
                    searchOptions,
                    useRegex,
                    SearchFileScope::currentFile
                    );
        Editor * e= pMainWindow->editorManager()->getEditor();
        if (e!=nullptr) {
            fileSearched++;
            PSearchResultTreeItem parentItem = batchFindInEditor(
                        e,
                        e->filename(),
                        keyword,searchOptions,useRegex);
            int t = parentItem->results.size();
            //findCount+=t;
            if (t>0) {
                fileHitted++;
                pMainWindow->searchResultModel()->addResultToSearchResults(results,parentItem);
            }
        }
    } else if (ui->rbProject->isChecked()) {
        if (!pMainWindow->project())
            return;
        PSearchResults results = pMainWindow->searchResultModel()->addSearchResults(
                    keyword,
                    searchOptions,
                    useRegex,
                    SearchFileScope::wholeProject
                    );
        results->setFilters(ui->txtFilters->text());
        QByteArray projectEncoding = pMainWindow->project()->options().encoding;
        QProgressDialog progressDlg(
                    tr("Searching..."),
                    tr("Abort"),
                    0,
                    pMainWindow->project()->unitList().count(),
                    pMainWindow);

        progressDlg.setWindowModality(Qt::WindowModal);
        progressDlg.show();
        QElapsedTimer progressTimer;
        progressTimer.start();
        SearchProgressThrottle progressThrottle(60);
        int i=0;
        foreach (PProjectUnit unit, pMainWindow->project()->unitList()) {
            i++;
            if (progressThrottle.shouldUpdateAt(progressTimer.elapsed())) {
                progressDlg.setLabelText(tr("Searching...")+"<br/>"+unit->fileName());
                progressDlg.setValue(i);
            }
            if (progressDlg.wasCanceled())
                break;
            QFileInfo info{unit->fileName()};
            if (!QDir::match(ui->txtFilters->text(), info.fileName())) {
                qDebug()<<info.fileName();
                continue;
            }
            Editor * e = pMainWindow->project()->unitEditor(unit);
            QString curFilename =  unit->fileName();
            if (e) {
                fileSearched++;
                PSearchResultTreeItem parentItem = batchFindInEditor(
                            e,
                            e->filename(),
                            keyword,searchOptions,useRegex);
                int t = parentItem->results.size();
                //findCount+=t;
                if (t>0) {
                    fileHitted++;
                    pMainWindow->searchResultModel()->addResultToSearchResults(results,parentItem);
                }
            } else if (fileExists(curFilename)) {
                QByteArray encoding=unit->encoding();
                if (encoding==ENCODING_PROJECT)
                    encoding = projectEncoding;
                fileSearched++;
                PSearchResultTreeItem parentItem = batchFindInFile(
                            curFilename,
                            keyword,searchOptions,useRegex,encoding);
                int t = parentItem->results.size();
                //findCount+=t;
                if (t>0) {
                    fileHitted++;
                    pMainWindow->searchResultModel()->addResultToSearchResults(results,parentItem);
                }
            }
        }
    }
    pMainWindow->showSearchPanel(replace);

}

static void appendSearchMatches(
        const PSearchResultTreeItem &parentItem,
        const QVector<FileSearchMatch> &matches)
{
    for (const FileSearchMatch &match : matches) {
        PSearchResultTreeItem item = std::make_shared<SearchResultTreeItem>();
        item->filename = match.fileName;
        item->line = match.line;
        item->start = match.ch;
        item->len = match.length;
        item->parent = parentItem.get();
        item->matchedText = match.lineText.mid(match.ch, match.length);
        item->text = match.lineText;
        item->text.replace('\t',' ');
        parentItem->results.append(item);
    }
}

std::shared_ptr<SearchResultTreeItem> SearchInFileDialog::batchFindInEditor(
        Editor *editor, const QString& filename, const QString &keyword,
        QSynedit::SearchOptions searchOptions, bool useRegex)
{
    PSearchResultTreeItem parentItem = std::make_shared<SearchResultTreeItem>();
    parentItem->filename = filename;
    parentItem->parent = nullptr;
    QByteArray editorEncoding = editor->editorEncoding();
    if (editorEncoding.isEmpty() || editorEncoding == ENCODING_AUTO_DETECT
            || editorEncoding == ENCODING_PROJECT)
        editorEncoding = editor->fileEncoding();
    if (editorEncoding.isEmpty() || editorEncoding == ENCODING_AUTO_DETECT
            || editorEncoding == ENCODING_PROJECT)
        editorEncoding = ENCODING_UTF8;
    parentItem->encoding = editorEncoding;
    parentItem->newlineType = editor->getNewlineType();
    QSynedit::SearchQuery query{
        keyword, useRegex,
        searchOptions.testFlag(QSynedit::ssoMatchCase),
        searchOptions.testFlag(QSynedit::ssoWholeWord)};
    FileSearchCallbacks callbacks;
    callbacks.onBatch = [parentItem](const QVector<FileSearchMatch> &matches) {
        appendSearchMatches(parentItem, matches);
    };
    mFileSearchEngine.searchText(filename, editor->content(), query, callbacks);
    return parentItem;
}

std::shared_ptr<SearchResultTreeItem> SearchInFileDialog::batchFindInFile(
        const QString &filename, const QString &keyword,
        QSynedit::SearchOptions searchOptions, bool useRegex,
        const QByteArray &encoding)
{
    PSearchResultTreeItem parentItem = std::make_shared<SearchResultTreeItem>();
    parentItem->filename = filename;
    parentItem->parent = nullptr;
    QSynedit::SearchQuery query{
        keyword, useRegex,
        searchOptions.testFlag(QSynedit::ssoMatchCase),
        searchOptions.testFlag(QSynedit::ssoWholeWord)};
    FileSearchCallbacks callbacks;
    callbacks.onBatch = [parentItem](const QVector<FileSearchMatch> &matches) {
        appendSearchMatches(parentItem, matches);
    };
    QByteArray realEncoding;
    NewlineType newlineType = NewlineType::Windows;
    mFileSearchEngine.searchFile(filename, query, callbacks, encoding, &realEncoding, &newlineType);
    if (realEncoding.isEmpty() || realEncoding == ENCODING_AUTO_DETECT
            || realEncoding == ENCODING_PROJECT)
        realEncoding = ENCODING_UTF8;
    parentItem->encoding = realEncoding;
    parentItem->newlineType = newlineType;
    return parentItem;
}

void SearchInFileDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    ui->rbProject->setEnabled(pMainWindow->project()!=nullptr);
    if (ui->rbProject->isChecked() && !ui->rbProject->isEnabled())
        ui->rbCurrentFile->setChecked(true);
    if (pSettings->environment().language()=="zh_CN") {
        ui->txtRegExpHelp->setText(
                    QString("<html><head/><body><p><a href=\"%1\"><span style=\" text-decoration: underline; color:#0000ff;\">(?)</span></a></p></body></html>")
                    .arg("https://www.runoob.com/regexp/regexp-tutorial.html"));
    } else {
        ui->txtRegExpHelp->setText(
                    QString("<html><head/><body><p><a href=\"%1\"><span style=\" text-decoration: underline; color:#0000ff;\">(?)</span></a></p></body></html>")
                    .arg("https://docs.microsoft.com/en-us/dotnet/standard/base-types/regular-expression-language-quick-reference"));
    }
}

void SearchInFileDialog::on_btnReplace_clicked()
{
    doSearch(true);
}


void SearchInFileDialog::onSearchTypeChanged(bool checked)
{
    if (!checked)
        return;
//    ui->lblFilters->setVisible(checked);
    ui->txtFilters->setEnabled(ui->rbFolder->isChecked()
                               || ui->rbProject->isChecked());
//    ui->lblFolder->setVisible(checked);
    ui->txtFolder->setEnabled(ui->rbFolder->isChecked());
    ui->btnChangeFolder->setEnabled(ui->rbFolder->isChecked());
    ui->chkSearchSubFolders->setEnabled(ui->rbFolder->isChecked());
    if (ui->rbFolder->isChecked()) {
        if (!directoryExists(ui->txtFolder->text()))
            ui->txtFolder->setText(pSettings->environment().currentFolder());
    }
}


void SearchInFileDialog::on_btnChangeFolder_clicked()
{
    QString folder = QFileDialog::getExistingDirectory(this,tr("Choose Folder"),
                                                       ui->txtFolder->text());
    if (directoryExists(folder))
        ui->txtFolder->setText(folder);
}
