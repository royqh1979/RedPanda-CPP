#include <QElapsedTimer>
#include <QMimeData>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QTest>
#include <atomic>
#include <qt_utils/utils.h>
#include <qsynedit/syntaxer/textfile.h>
#include "src/editor/editor.h"
#include "src/colorscheme.h"
#include "src/parser/cppparser.h"
#include "src/parser/parserutils.h"
#include "src/settings/codecompletionsettings.h"
#include "src/symbolusagemanager.h"
#include "src/settings/dirsettings.h"
#include "src/settings/editorsettings.h"
#include "test_editor_general.h"
#include "test_parser_utils.h"
#ifdef REDPANDA_PARSER_STDLIB_TEST
#include "src/editor/cppexpressionextractor.h"
#endif

void TestEditorGeneral::test_syntax_check_target_editor()
{
    QCOMPARE(mEditor->syntaxCheckTargetEditor(), mEditor.get());

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    auto writeLines = [](const QString &path, const QStringList &lines) {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return false;
        file.write(lines.join('\n').toUtf8());
        file.close();
        return true;
    };
    QString contextFile = tmp.filePath("main.cpp");
    QString intermediateFile = tmp.filePath("context.h");
    QString actualFile = tmp.filePath("actual.tcc");
    QVERIFY(writeLines(contextFile, {"#include \"context.h\""}));
    QVERIFY(writeLines(intermediateFile, {"#include \"actual.tcc\""}));
    QVERIFY(writeLines(actualFile, {"int value;"}));

    PCppParser parser = std::make_shared<CppParser>();
    parseFileBlockingForTest(parser, actualFile, contextFile);
    QVERIFY(parser->isFileParsedInContext(actualFile, contextFile));

    auto contextEditor = std::make_shared<Editor>();
    contextEditor->setFilename(contextFile);
    auto contextProvider = [contextEditor](const QString &fileName) -> Editor * {
        return fileName == contextEditor->filename() ? contextEditor.get() : nullptr;
    };
    mEditor->setFilename(actualFile);
    mEditor->setContextFile(contextFile, false);
    mEditor->setGetOpennedFunc(contextProvider);

    mEditor->setModified(true);
    QCOMPARE(mEditor->syntaxCheckTargetEditor(), mEditor.get());
    mEditor->setModified(false);

    mEditor->setCppParser(std::make_shared<CppParser>());
    QCOMPARE(mEditor->syntaxCheckTargetEditor(), contextEditor.get());

    mEditor->setCppParser(parser);
    QCOMPARE(mEditor->syntaxCheckTargetEditor(), contextEditor.get());

    mEditor->setGetOpennedFunc([](const QString &) -> Editor * { return nullptr; });
    QCOMPARE(mEditor->syntaxCheckTargetEditor(), mEditor.get());

    mEditor->setFilename(tmp.filePath("not-included.tcc"));
    mEditor->setGetOpennedFunc(contextProvider);
    QCOMPARE(mEditor->syntaxCheckTargetEditor(), mEditor.get());

    PCppParser parsingParser = std::make_shared<CppParser>();
    auto entered = std::make_shared<QSemaphore>();
    auto release = std::make_shared<QSemaphore>();
    auto blockFirstRead = std::make_shared<std::atomic_bool>(true);
    parsingParser->setOnGetFileStream([=](const QString &, QStringList &, int &) {
        if (blockFirstRead->exchange(false)) {
            entered->release();
            release->acquire();
        }
        return false;
    }, [](const QString &) { return 1; });
    CppParser::parseFileNonBlocking(parsingParser, actualFile, contextFile);
    entered->acquire();
    {
        auto releaseAction = finally([release] {
            release->release();
        });
        mEditor->setCppParser(parsingParser);
        QCOMPARE(mEditor->syntaxCheckTargetEditor(), contextEditor.get());
    }
    QTRY_VERIFY(!parsingParser->parsing());
}

void TestEditorGeneral::test_hard_define_statement_visibility_and_hint()
{
    PCppParser parser = std::make_shared<CppParser>();
    parser->addHardDefineByLine("#define __cplusplus 201703L");
    parser->parseHardDefines();
    parser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{"int value = __cplusplus;"};
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(parser, "main.cpp", "");
    PStatement statement = parser->findStatementOf("main.cpp", QStringList{"__cplusplus"}, 0, 0);
    QVERIFY(statement);
    QCOMPARE(statement->kind, StatementKind::Preprocessor);

    mEditor->setFilename("main.cpp");
    mEditor->setCppParser(parser);
    QString hint = mEditor->getParserHint({"__cplusplus"}, {0, 12});
    QVERIFY(!hint.isEmpty());
}

void TestEditorGeneral::test_predefined_func_hint()
{
    PCppParser parser = std::make_shared<CppParser>();
    parser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{"void alpha() {", "}", "void declarationOnly();"};
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(parser, "main.cpp", "");
    mEditor->setFilename("main.cpp");
    mEditor->setCppParser(parser);
    QString hint = mEditor->getParserHint({"__func__"}, {0, 1});
    QVERIFY(hint.contains("\"alpha\""));
    QVERIFY(hint.contains("const char"));
}

void TestEditorGeneral::test_hide_stops_parsing_and_allows_reparse_after_show()
{
    CodeCompletionSettings completionSettings(mSettingsPersistor.get());
    completionSettings.setEnabled(true);
    mEditor->setCodeCompletionSettings(&completionSettings);
    mEditor->applySettings();
    mEditor->setFilename("text.cpp");
    mEditor->setContextFile("", false);

    PCppParser parser = std::make_shared<CppParser>();
    auto entered = std::make_shared<QSemaphore>();
    auto release = std::make_shared<QSemaphore>();
    auto readCount = std::make_shared<std::atomic_int>(0);
    parser->setOnGetFileStream([=](const QString &, QStringList &buffer, int &) {
        if (readCount->fetch_add(1) == 0) {
            entered->release();
            release->acquire();
        }
        buffer = QStringList{"int value;"};
        return true;
    }, [](const QString &) { return 1; });
    mEditor->setCppParser(parser);

    mEditor->show();
    mEditor->reparse();
    QVERIFY(entered->tryAcquire(1, 5000));
    mEditor->hide();
    release->release();
    QTRY_VERIFY(!parser->parsing());
    QCOMPARE(parser->statementList().count(), 0);
    QVERIFY(!parser->findFileInfo("text.cpp"));

    mEditor->show();
    mEditor->reparse();
    QTRY_COMPARE(readCount->load(), 2);
    QTRY_VERIFY(!parser->parsing());
    QVERIFY(parser->findStatement("value"));
    mEditor->hide();
}


void TestEditorGeneral::test_auto_backup_lifecycle()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString filename = tmp.filePath("document.cpp");
    mEditor->setFilename(filename);
    mEditor->loadContent("int original;");
    mEditor->setIsNew(false);
    mEditorSettings->setEnableEditTempBackup(true);
    mEditor->setAutoBackupEnabled(true);
    mEditor->initAutoBackup();

    QVERIFY(mEditor->mBackupFile != nullptr);
    QVERIFY(mEditor->mBackupFile->isOpen());
    QVERIFY(mEditor->mAutoBackupTimer.isActive());
    QString backupName = mEditor->mBackupFile->fileName();
    QVERIFY(backupName.startsWith(filename + "."));
    QVERIFY(backupName.endsWith(".editbackup"));
    QFile backup(backupName);
    QVERIFY(backup.open(QIODevice::ReadOnly));
    QCOMPARE(QString::fromUtf8(backup.readAll()), QString("int original;"));
    backup.close();

    mEditor->setAutoBackupEnabled(true);
    mEditor->selectAll();
    mEditor->setSelText("int changed;");
    mEditor->saveAutoBackup();
    QVERIFY(backup.open(QIODevice::ReadOnly));
    QCOMPARE(QString::fromUtf8(backup.readAll()), QString("int changed;"));
    backup.close();

    mEditor->save();
    QVERIFY(mEditor->mBackupFile == nullptr);
    QVERIFY(!QFile::exists(backupName));
    QVERIFY(!mEditor->mAutoBackupTimer.isActive());
}

void TestEditorGeneral::test_auto_backup_disabled_and_read_only()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    mEditor->setFilename(tmp.filePath("document.cpp"));
    mEditor->loadContent("int value;");

    mEditor->setAutoBackupEnabled(false);
    mEditorSettings->setEnableEditTempBackup(false);
    mEditor->initAutoBackup();
    QVERIFY(mEditor->mBackupFile == nullptr);
    QVERIFY(!mEditor->mAutoBackupTimer.isActive());

    mEditorSettings->setEnableEditTempBackup(true);
    mEditor->setReadOnly(true);
    mEditor->initAutoBackup();
    QVERIFY(mEditor->mBackupFile == nullptr);
    QVERIFY(!mEditor->mAutoBackupTimer.isActive());

    mEditor->setReadOnly(false);
    mEditor->setAutoBackupEnabled(true);
    mEditor->initAutoBackup();
    QVERIFY(mEditor->mBackupFile != nullptr);
    QVERIFY(mEditor->mAutoBackupTimer.isActive());
    mEditor->cleanAutoBackup();
}

void TestEditorGeneral::test_auto_backup_throttles_recent_changes()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString filename = tmp.filePath("document.cpp");
    mEditor->setFilename(filename);
    mEditor->loadContent("int original;");
    mEditorSettings->setEnableEditTempBackup(true);
    mEditor->setAutoBackupEnabled(true);
    mEditor->initAutoBackup();
    QVERIFY(mEditor->mBackupFile != nullptr);
    QString backupName = mEditor->mBackupFile->fileName();
    mEditor->setAutoBackupEnabled(true);

    mEditor->selectAll();
    mEditor->setSelText("int recentChange;");
    mEditor->onAutoBackupTimer();

    QFile backup(backupName);
    QVERIFY(backup.open(QIODevice::ReadOnly));
    QCOMPARE(QString::fromUtf8(backup.readAll()), QString("int original;"));
    backup.close();
    mEditor->cleanAutoBackup();
    QVERIFY(!QFile::exists(backupName));
}

void TestEditorGeneral::test_copy_mime_data_selection()
{
    mEditor->setFilename("sample.cpp");
    mEditorSettings->setCopyHTMLUseEditorColor(true);
    mEditorSettings->setCopyHTMLWithLineNumber(true);
    mEditorSettings->setCopyHTMLRecalcLineNumber(true);
    mEditorSettings->setGutterLineNumbersStartZero(false);
    mEditor->loadContent("int value;\n// next");
    mEditor->setSelBeginEnd({4, 0}, {7, 1});

    std::unique_ptr<QMimeData> mimeData = mEditor->createCopyMimeData();
    QVERIFY(mimeData);
    QCOMPARE(mimeData->text(), mEditor->selText());
    QVERIFY(mimeData->hasFormat("text/html"));
    QString html = QString::fromUtf8(mimeData->data("text/html"));
    QVERIFY(html.contains("<!--StartFragment-->"));
    QVERIFY(html.contains("<!--EndFragment-->"));
    QVERIFY(html.contains("value"));
    QVERIFY(html.contains("next"));
    QVERIFY(html.contains("<span>1</span>"));
    QVERIFY(!html.contains("<title>"));
}

void TestEditorGeneral::test_copy_mime_data_plain_text()
{
    mEditor->setFileType(FileType::Text, false);
    QVERIFY(!mEditor->parser());
    mEditor->loadContent("plain <&>");
    mEditor->setSelBeginEnd({0, 0}, {9, 0});

    std::unique_ptr<QMimeData> mimeData = mEditor->createCopyMimeData();
    QVERIFY(mimeData);
    QCOMPARE(mimeData->text(), "plain <&>");
    QVERIFY(!mimeData->hasFormat("text/html"));
}

void TestEditorGeneral::test_export_files()
{
    mEditor->setFilename("input.cpp");
    mEditor->loadContent("int first;\nint second;");
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QString htmlPath = directory.filePath("output.html");
    QString rtfPath = directory.filePath("output.rtf");
    mEditorSettings->setCopyRTFUseEditorColor(false);
    mEditorSettings->setCopyRTFBackgroundColor(QColor(240, 235, 220));
    mEditor->exportAsHTML(htmlPath);
    mEditor->exportAsRTF(rtfPath);

    QFile htmlFile(htmlPath);
    QVERIFY(htmlFile.open(QIODevice::ReadOnly));
    QByteArray html = htmlFile.readAll();
    QVERIFY(html.contains("int"));
    QVERIFY(html.contains("second"));
    QVERIFY(html.contains("<title>output.html</title>"));

    QFile rtfFile(rtfPath);
    QVERIFY(rtfFile.open(QIODevice::ReadOnly));
    QByteArray rtf = rtfFile.readAll();
    QVERIFY(rtf.startsWith("{\\rtf1\\ansi"));
    QVERIFY(rtf.contains("second"));
    QVERIFY(rtf.contains("{\\title output.rtf}"));
    QVERIFY(rtf.contains("\\red240\\green235\\blue220;"));
}

void TestEditorGeneral::test_export_semantic_highlight()
{
    mEditor = std::make_shared<Editor>();
    mEditor->setEditorSettings(mEditorSettings.get());
    mEditor->setColorManager(mColorManager.get());
    mEditor->setFileType(FileType::CppSource, false);
    QStringList lines{
        "struct Entry { int value; };",
        "Entry entry;",
        "int getValue() { return 1; }",
        "int read() { return entry.value + getValue(); }"
    };
    PCppParser parser = std::make_shared<CppParser>();
    parser->setOnGetFileStream([lines](const QString &, QStringList &buffer, int &) {
        buffer = lines;
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(parser, "main.cpp", "");
    mEditor->setFilename("main.cpp");
    mEditor->loadContent(lines);
    mEditor->setCppParser(parser);

    auto setStatementColor = [this](StatementKind kind, const QColor &color) {
        PColorSchemeItem item = std::make_shared<ColorSchemeItem>();
        item->setForeground(color);
        mEditor->mStatementColors->insert(kind, item);
    };
    setStatementColor(StatementKind::Class, QColor(1, 2, 3));
    setStatementColor(StatementKind::GlobalVariable, QColor(4, 5, 6));
    setStatementColor(StatementKind::Function, QColor(7, 8, 9));
    setStatementColor(StatementKind::Variable, QColor(10, 11, 12));
    mEditor->mCurrentHighlightedWord = "entry";
    mEditor->mCurrentHighlighWordForeground = QColor(250, 251, 252);
    mEditor->mCurrentHighlighWordBackground = QColor(253, 254, 255);
    mEditorSettings->setCopyHTMLUseEditorColor(true);
    mEditorSettings->setCopyHTMLWithLineNumber(false);
    mEditor->selectAll();

    std::unique_ptr<QMimeData> mimeData = mEditor->createCopyMimeData();
    QString html = QString::fromUtf8(mimeData->data("text/html"));
    for (const QColor &color : {QColor(1, 2, 3), QColor(4, 5, 6),
                                QColor(7, 8, 9), QColor(10, 11, 12)}) {
        QVERIFY2(html.contains(color.name()), qPrintable(color.name()));
    }
    QVERIFY(!html.contains(QColor(250, 251, 252).name()));
    QVERIFY(!html.contains("background-color: #fdfeff"));

    auto exportStatementColors = std::make_shared<QHash<StatementKind, PColorSchemeItem> >();
    PColorSchemeItem exportGlobalColor = std::make_shared<ColorSchemeItem>();
    exportGlobalColor->setForeground(QColor(13, 14, 15));
    exportStatementColors->insert(StatementKind::GlobalVariable, exportGlobalColor);
    QSynedit::PSyntaxer exportSyntaxer = mEditor->syntaxer()->createInstance();
    QSynedit::PaintHighlightToken token{};
    token.ch = 6;
    token.text = "entry";
    token.attr = exportSyntaxer->identifierAttribute();
    token.tokenType = QSynedit::TokenType::Identifier;
    token.foreground = token.attr->foreground();
    token.background = token.attr->background();
    token.style = token.attr->styles();
    PStatement statement = parser->findStatement("entry");
    QVERIFY(statement);
    mEditor->prepareHighlightToken(1, 6, token, &statement, exportSyntaxer,
                                   exportStatementColors, false);
    QCOMPARE(token.foreground, QColor(13, 14, 15));
}

void TestEditorGeneral::test_completion_after_member_operator()
{
    initializeParserGlobals();
    mEditor = std::make_shared<Editor>();
    mEditor->setEditorSettings(mEditorSettings.get());
    mEditor->setColorManager(mColorManager.get());
    mEditor->setFileType(FileType::CppSource, false);
    QStringList parsedLines{
        "namespace std {",
        "int cout;",
        "int endl;",
        "}",
        "void f() { std::cout;",
        "}"
    };
    QStringList editorLines = parsedLines;
    editorLines[4] = "void f() { std:";
    PCppParser parser = std::make_shared<CppParser>();
    parser->setOnGetFileStream([parsedLines](const QString &, QStringList &buffer, int &) {
        buffer = parsedLines;
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(parser, "main.cpp", "");
    mEditor->setFilename("main.cpp");
    mEditor->loadContent(editorLines);
    mEditor->setCaretPos({(int)mEditor->lineText(4).length(), 4});
    mEditor->setCppParser(parser);
    CodeCompletionSettings completionSettings(mSettingsPersistor.get());
    completionSettings.setEnabled(true);
    mEditor->setCodeCompletionSettings(&completionSettings);
    mEditor->mCodeCompletionEnabled = true;
    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setShowEditorCaretFunc([] {});
    mEditor->setCompletionPopup(&popup);
    QVERIFY(parser->findStatement("std"));

    QVERIFY(mEditor->handleCodeCompletion(':'));

    QVERIFY(mEditor->lineText(4).endsWith("std::"));
    QVERIFY(parser->findStatement("std"));
    QString memberOperator;
    QStringList memberExpression;
    QStringList ownerExpression = mEditor->getOwnerExpressionAndMemberAtPositionForCompletion(
                {mEditor->caretCh() - 1, 4}, memberOperator, memberExpression);
    QCOMPARE(ownerExpression, QStringList{"std"});
    QCOMPARE(memberOperator, QString("::"));
    QVERIFY(memberExpression.isEmpty());
    QVERIFY(popup.selectedStatement());
    QVERIFY(popup.isVisible());
    mEditor->setCompletionPopup(nullptr);
    mEditor->setCodeCompletionSettings(nullptr);
}

void TestEditorGeneral::test_completion_after_using_includes_namespaces()
{
    initializeParserGlobals();
    QStringList parsedLines{
        "namespace std { int cout; }",
        "namespace n1 {}",
        "using std::cout;"
    };
    QStringList editorLines = parsedLines;
    editorLines[2] = "using ";
    PCppParser parser = std::make_shared<CppParser>();
    parser->setOnGetFileStream([parsedLines](const QString &, QStringList &buffer, int &) {
        buffer = parsedLines;
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(parser, "main.cpp", "");
    struct UsingCase {
        QString input;
        QStringList required;
    };
    const QVector<UsingCase> cases{{"s", {"std"}}, {"n", {"namespace", "n1"}}};
    for (const auto &test : cases) {
        mEditor = std::make_shared<Editor>();
        mEditor->setEditorSettings(mEditorSettings.get());
        mEditor->setColorManager(mColorManager.get());
        mEditor->setFileType(FileType::CppSource, false);
        mEditor->setFilename("main.cpp");
        mEditor->loadContent(editorLines);
        mEditor->setCaretPos({(int)mEditor->lineText(2).length(), 2});
        mEditor->setCppParser(parser);
        CodeCompletionSettings completionSettings(mSettingsPersistor.get());
        completionSettings.setEnabled(true);
        completionSettings.setShowCompletionWhileInput(true);
        completionSettings.setMinCharRequired(1);
        mEditor->setCodeCompletionSettings(&completionSettings);
        mEditor->mCodeCompletionEnabled = true;
        CodeCompletionPopup popup(mColorManager.get(), nullptr);
        popup.setShowEditorCaretFunc([] {});
        mEditor->setCompletionPopup(&popup);

        QChar ch = test.input.at(0);
        QKeyEvent event(QEvent::KeyPress, ch.unicode(), Qt::NoModifier, ch);
        mEditor->keyPressEvent(&event);

        QVERIFY(popup.isVisible());
        QListView *view = popup.findChild<QListView *>();
        QVERIFY(view);
        CodeCompletionListModel *model = qobject_cast<CodeCompletionListModel *>(view->model());
        QVERIFY(model);
        QSet<QString> names;
        for (int i = 0; i < model->rowCount({}); ++i) {
            PStatement statement = model->statement(model->index(i, 0));
            if (statement)
                names.insert(statement->command);
        }
        for (const QString &required : test.required)
            QVERIFY2(names.contains(required), qPrintable(test.input + ": " + required));
        mEditor->setCompletionPopup(nullptr);
        mEditor->setCodeCompletionSettings(nullptr);
    }
}

void TestEditorGeneral::test_completion_using_declaration_member_operator()
{
    initializeParserGlobals();
    QStringList parsedLines{
        "namespace std { int cout; inline namespace literals {} }",
        "using std::cout;"
    };
    QStringList editorLines = parsedLines;
    editorLines[1] = "using std:";
    PCppParser parser = std::make_shared<CppParser>();
    parser->setOnGetFileStream([parsedLines](const QString &, QStringList &buffer, int &) {
        buffer = parsedLines;
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(parser, "main.cpp", "");
    mEditor = std::make_shared<Editor>();
    mEditor->setEditorSettings(mEditorSettings.get());
    mEditor->setColorManager(mColorManager.get());
    mEditor->setFileType(FileType::CppSource, false);
    mEditor->setFilename("main.cpp");
    mEditor->loadContent(editorLines);
    mEditor->setCaretPos({(int)mEditor->lineText(1).length(), 1});
    mEditor->setCppParser(parser);
    CodeCompletionSettings completionSettings(mSettingsPersistor.get());
    completionSettings.setEnabled(true);
    mEditor->setCodeCompletionSettings(&completionSettings);
    mEditor->mCodeCompletionEnabled = true;
    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setShowEditorCaretFunc([] {});
    mEditor->setCompletionPopup(&popup);

    QVERIFY(mEditor->handleCodeCompletion(':'));

    QVERIFY(popup.isVisible());
    QListView *view = popup.findChild<QListView *>();
    QVERIFY(view);
    CodeCompletionListModel *model = qobject_cast<CodeCompletionListModel *>(view->model());
    QVERIFY(model);
    QSet<QString> names;
    for (int i = 0; i < model->rowCount({}); ++i) {
        PStatement statement = model->statement(model->index(i, 0));
        if (statement)
            names.insert(statement->command);
    }
    QCOMPARE(names, QSet<QString>({"cout", "literals"}));
    mEditor->setCompletionPopup(nullptr);
    mEditor->setCodeCompletionSettings(nullptr);
}

void TestEditorGeneral::test_completion_using_namespace_member_operator()
{
    initializeParserGlobals();
    mEditor = std::make_shared<Editor>();
    mEditor->setEditorSettings(mEditorSettings.get());
    mEditor->setColorManager(mColorManager.get());
    mEditor->setFileType(FileType::CppSource, false);
    QStringList parsedLines{
        "namespace std {",
        "  inline namespace literals {",
        "    inline namespace string_literals {}",
        "  }",
        "  class basic_string {};",
        "  int cout;",
        "}",
        "using namespace std::literals;"
    };
    QStringList editorLines = parsedLines;
    editorLines[7] = "using namespace std:";
    PCppParser parser = std::make_shared<CppParser>();
    parser->setOnGetFileStream([parsedLines](const QString &, QStringList &buffer, int &) {
        buffer = parsedLines;
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(parser, "main.cpp", "");
    mEditor->setFilename("main.cpp");
    mEditor->loadContent(editorLines);
    mEditor->setCaretPos({(int)mEditor->lineText(7).length(), 7});
    mEditor->setCppParser(parser);
    CodeCompletionSettings completionSettings(mSettingsPersistor.get());
    completionSettings.setEnabled(true);
    mEditor->setCodeCompletionSettings(&completionSettings);
    mEditor->mCodeCompletionEnabled = true;
    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setShowEditorCaretFunc([] {});
    mEditor->setCompletionPopup(&popup);

    QVERIFY(mEditor->handleCodeCompletion(':'));

    QCOMPARE(mEditor->lineText(7), QString("using namespace std::"));
    QVERIFY(popup.isVisible());
    QListView *view = popup.findChild<QListView *>();
    QVERIFY(view);
    CodeCompletionListModel *model = qobject_cast<CodeCompletionListModel *>(view->model());
    QVERIFY(model);
    QSet<QString> names;
    for (int i = 0; i < model->rowCount({}); ++i) {
        PStatement statement = model->statement(model->index(i, 0));
        if (statement)
            names.insert(statement->command);
    }
    QCOMPARE(names, QSet<QString>({"literals", "string_literals"}));
    mEditor->setCompletionPopup(nullptr);
    mEditor->setCodeCompletionSettings(nullptr);
}

void TestEditorGeneral::test_completion_context_analysis()
{
    initializeParserGlobals();
    mEditor->setFileType(FileType::CppSource, false);
    mEditor->setFilename("main.cpp");
    auto check = [this](const QString &source, Editor::CompletionContextKind expected,
            const QString &expectedPrefix = {}) {
        QStringList lines = source.split('\n');
        PCppParser parser = std::make_shared<CppParser>();
        parser->setOnGetFileStream([lines](const QString &, QStringList &buffer, int &) {
            buffer = lines;
            return true;
        }, [](const QString &) { return 1; });
        parseFileBlockingForTest(parser, "main.cpp", "");
        mEditor->setCppParser(parser);
        mEditor->loadContent(lines);
        int line = lines.size() - 1;
        mEditor->setCaretPos({(int)lines[line].size(), line});
        Editor::CompletionContext context = mEditor->completionContextAt(mEditor->caretPos());
        QVERIFY2(context.kind == expected,
                 qPrintable(QString("%1 (actual %2, expected %3)")
                            .arg(source).arg(int(context.kind)).arg(int(expected))));
        if (!expectedPrefix.isEmpty())
            QCOMPARE(context.prefix, expectedPrefix);
    };

    check("#include <st", Editor::CompletionContextKind::HeaderName);
    check("#include \"st", Editor::CompletionContextKind::HeaderName);
    check("#if", Editor::CompletionContextKind::PreprocessorDirective);
    check("#ifdef __c", Editor::CompletionContextKind::MacroName);
    check("const s", Editor::CompletionContextKind::TypeName, "const");
    check("typedef s", Editor::CompletionContextKind::TypeName, "typedef");
    check("using n", Editor::CompletionContextKind::UsingName, "using");
    check("goto re", Editor::CompletionContextKind::LabelName);
    check("using namespace st", Editor::CompletionContextKind::NamespaceName);
    check("namespace st", Editor::CompletionContextKind::NamespaceName);
    check("using namespace std::", Editor::CompletionContextKind::NamespaceName);
    check("object.me", Editor::CompletionContextKind::MemberName);
    check("pointer->me", Editor::CompletionContextKind::MemberName);
    check("std::st", Editor::CompletionContextKind::MemberName);
    check("return va", Editor::CompletionContextKind::Expression);
    check("foo(va", Editor::CompletionContextKind::Expression);
    check("int va", Editor::CompletionContextKind::FunctionDefinitionName);
    check("std::list va", Editor::CompletionContextKind::FunctionDefinitionName);
    check("\"abc", Editor::CompletionContextKind::InStringLiteral);
    check("'a", Editor::CompletionContextKind::InCharacterLiteral);
    check("// comment", Editor::CompletionContextKind::InComment);
    check("/** @par", Editor::CompletionContextKind::DocumentationTag);
    check("\"foo\"_s", Editor::CompletionContextKind::LiteralOperatorName);
    check("'a'_s", Editor::CompletionContextKind::LiteralOperatorName);
    check("123_s", Editor::CompletionContextKind::LiteralOperatorName);
    check("\"foo\" s", Editor::CompletionContextKind::Expression);
}

void TestEditorGeneral::test_completion_literal_operator_suffix()
{
    initializeParserGlobals();
    QStringList parsedLines{
        "int operator\"\"_test(const char*, unsigned long);"
    };
    QStringList editorLines{"\"foo\"_"};
    PCppParser parser = std::make_shared<CppParser>();
    parser->setOnGetFileStream([parsedLines](const QString &, QStringList &buffer, int &) {
        buffer = parsedLines;
        return true;
    }, [](const QString &) { return 1; });
    parser->addProjectFile("main.cpp");
    parseFileBlockingForTest(parser, "main.cpp", "");
    QVERIFY(!parser->listLiteralOperators("main.cpp", 0).isEmpty());
    mEditor = std::make_shared<Editor>();
    mEditor->setEditorSettings(mEditorSettings.get());
    mEditor->setColorManager(mColorManager.get());
    mEditor->setFileType(FileType::CppSource, false);
    mEditor->setFilename("main.cpp");
    mEditor->loadContent(editorLines);
    mEditor->setCaretPos({(int)mEditor->lineText(0).length(), 0});
    mEditor->setCppParser(parser);
    CodeCompletionSettings completionSettings(mSettingsPersistor.get());
    completionSettings.setEnabled(true);
    completionSettings.setShowCompletionWhileInput(true);
    completionSettings.setMinCharRequired(1);
    mEditor->setCodeCompletionSettings(&completionSettings);
    mEditor->mCodeCompletionEnabled = true;
    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setShowEditorCaretFunc([] {});
    mEditor->setCompletionPopup(&popup);

    QKeyEvent event(QEvent::KeyPress, Qt::Key_T, Qt::NoModifier, "t");
    mEditor->keyPressEvent(&event);

    QVERIFY(popup.isVisible());
    QVERIFY(popup.selectedStatement());
    QCOMPARE(popup.selectedStatement()->command, QString("operator\"\"_test"));
    mEditor->setCompletionPopup(nullptr);
    mEditor->setCodeCompletionSettings(nullptr);
}

void TestEditorGeneral::test_completion_after_type_is_suppressed()
{
    initializeParserGlobals();
    struct CompletionCase {
        QStringList parsedLines;
        int line;
    };
    const QVector<CompletionCase> cases{
        {{"struct Value {};",
          "using ValueAlias = Value;",
          "void f() {",
          "    ValueAlias value;",
          "}"}, 3},
        {{"namespace std { struct basic_string {}; using string = basic_string; }",
          "void f() {",
          "    std::string value;",
          "}"}, 2},
        {{"namespace std {",
          "  struct basic_string {}; using string = basic_string;",
          "  template<typename T> struct list {};",
          "}",
          "void f() {",
          "    std::list<std::string> value;",
          "}"}, 5},
        {{"namespace std { template<typename T> struct list {}; }",
          "void f() {",
          "    std::list<int> value;",
          "}"}, 2},
        {{"namespace std { template<typename T> struct list {}; }",
          "void f() {",
          "    std::list value;",
          "}"}, 2},
        {{"struct Value {};",
          "using ValueAlias = Value;",
          "void f(ValueAlias value) {}"}, 2},
        {{"namespace std { template<typename T> struct list {}; }",
          "void f() {",
          "  for (std::list<int> value; ; ) {}",
          "}"}, 2},
        {{"void f() {",
          "  int first, value;",
          "}"}, 1},
        {{"struct Value {};",
          "void f() {",
          "  const Value *value;",
          "}"}, 2},
        {{"struct Value {};",
          "using ValueAlias = Value;",
          "void f(ValueAlias value);"}, 2},
        {{"struct Value {};",
          "using ValueAlias = Value;",
          "void f(ValueAlias first, ValueAlias value) {}"}, 2},
        {{"struct Value {};",
          "using ValueAlias = Value;",
          "struct S { void f(ValueAlias value); };"}, 2},
        {{"struct Value {};",
          "using ValueAlias = Value;",
          "auto f(ValueAlias value) -> void {}"}, 2},
        {{"struct Value {};",
          "using ValueAlias = Value;",
          "auto lam = [](ValueAlias value) {};"}, 2}
    };
    for (const CompletionCase &test : cases) {
        for (bool useIme : {false, true}) {
            QStringList editorLines = test.parsedLines;
            int variableStart = editorLines[test.line].lastIndexOf("value");
            QVERIFY(variableStart >= 0);
            editorLines[test.line].truncate(variableStart);
            PCppParser parser = std::make_shared<CppParser>();
            parser->setOnGetFileStream([lines = test.parsedLines](const QString &, QStringList &buffer, int &) {
                buffer = lines;
                return true;
            }, [](const QString &) { return 1; });
            parseFileBlockingForTest(parser, "main.cpp", "");

            mEditor = std::make_shared<Editor>();
            mEditor->setEditorSettings(mEditorSettings.get());
            mEditor->setColorManager(mColorManager.get());
            mEditor->setFileType(FileType::CppSource, false);
            mEditor->setFilename("main.cpp");
            mEditor->loadContent(editorLines);
            mEditor->setCaretPos({(int)mEditor->lineText(test.line).length(), test.line});
            mEditor->setCppParser(parser);
            CodeCompletionSettings completionSettings(mSettingsPersistor.get());
            completionSettings.setEnabled(true);
            completionSettings.setShowCompletionWhileInput(true);
            completionSettings.setMinCharRequired(1);
            mEditor->setCodeCompletionSettings(&completionSettings);
            mEditor->mCodeCompletionEnabled = true;
            CodeCompletionPopup popup(mColorManager.get(), nullptr);
            popup.setShowEditorCaretFunc([] {});
            mEditor->setCompletionPopup(&popup);

            if (useIme) {
                QInputMethodEvent event;
                event.setCommitString("v");
                mEditor->inputMethodEvent(&event);
            } else {
                QKeyEvent event(QEvent::KeyPress, Qt::Key_V, Qt::NoModifier, "v");
                mEditor->keyPressEvent(&event);
            }

            QCOMPARE(mEditor->lineText(test.line), editorLines[test.line] + "v");
            QVERIFY2(!popup.isVisible(), qPrintable(test.parsedLines[test.line]));
            mEditor->setCompletionPopup(nullptr);
            mEditor->setCodeCompletionSettings(nullptr);
        }
    }
}

void TestEditorGeneral::test_parser_hint_resolved_call_signature()
{
    initializeParserGlobals();
    QStringList lines{
        "struct string { string(const char*); };",
        "template<typename T> struct list {",
        "  typedef T value_type;",
        "  typedef unsigned long size_type;",
        "  using using_type = T;",
        "  private: typedef T hidden_type;",
        "  public:",
        "  void remove(const value_type& value);",
        "  size_type size();",
        "  void select(using_type value);",
        "  void hidden(const hidden_type& value);",
        "  void assign(const list<T>& other);",
        "};",
        "typedef string PublicString;",
        "struct Over {",
        "  void choose(int value);",
        "  void choose(const string& value);",
        "  void choosePublic(const PublicString& value);",
        "};",
        "list<string> lst;",
        "Over over;",
        "void f() {",
        "  lst.remove(\"lala\");",
        "  lst.size();",
        "  lst.select(\"x\");",
        "  lst.hidden(\"x\");",
        "  lst.assign(lst);",
        "  over.choose(\"lala\");",
        "  over.choosePublic(\"lala\");",
        "}"
    };
    PCppParser parser = std::make_shared<CppParser>();
    parser->setOnGetFileStream([lines](const QString &, QStringList &buffer, int &) {
        buffer = lines;
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(parser, "main.cpp", "");
    mEditor->setFileType(FileType::CppSource, false);
    mEditor->setFilename("main.cpp");
    mEditor->loadContent(lines);
    mEditor->setCppParser(parser);

    auto check = [&](const QString &source, const QString &expression,
                     const QString &expected) {
        int line = lines.indexOf(source);
        QVERIFY(line >= 0);
        QStringList tokens = expression.split(' ', Qt::SkipEmptyParts);
        QString hint = mEditor->getParserHint(tokens, {(int)source.indexOf(tokens.last()) + 2, line});
        QVERIFY2(hint.contains(expected), qPrintable(hint));
    };
    check("  lst.remove(\"lala\");", "lst . remove",
          "void list::remove(const string &value)");
    check("  lst.size();", "lst . size", "unsigned long list::size()");
    check("  lst.select(\"x\");", "lst . select",
          "void list::select(using_type value)");
    check("  lst.hidden(\"x\");", "lst . hidden",
          "void list::hidden(const string &value)");
    check("  lst.assign(lst);", "lst . assign",
          "void list::assign(const list<string> &other)");
    check("  over.choose(\"lala\");", "over . choose",
          "void Over::choose(const string &value)");
    check("  over.choosePublic(\"lala\");", "over . choosePublic",
          "void Over::choosePublic(const PublicString &value)");
}

void TestEditorGeneral::test_completion_of_cplusplus_macro_after_ifdef()
{
    PCppParser parser = std::make_shared<CppParser>();
    parser->addHardDefineByLine("#define __cplusplus 201703L");
    parser->parseHardDefines();
    mEditor->setFilename("main.cpp");
    mEditor->setFileType(FileType::CppSource, false);
    mEditor->loadContent("#ifdef _");
    mEditor->setCaretPos({(int)mEditor->lineText(0).length(), 0});
    mEditor->setCppParser(parser);
    CodeCompletionSettings completionSettings(mSettingsPersistor.get());
    completionSettings.setEnabled(true);
    completionSettings.setShowCompletionWhileInput(true);
    completionSettings.setMinCharRequired(1);
    mEditor->setCodeCompletionSettings(&completionSettings);
    mEditor->mCodeCompletionEnabled = true;
    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setShowEditorCaretFunc([] {});
    mEditor->setCompletionPopup(&popup);

    QKeyEvent event(QEvent::KeyPress, Qt::Key_Underscore, Qt::NoModifier, "_");
    mEditor->keyPressEvent(&event);

    QCOMPARE(mEditor->lineText(0), QString("#ifdef __"));
    QVERIFY(popup.isVisible());
    QVERIFY(popup.selectedStatement());
    QCOMPARE(popup.selectedStatement()->command, QString("__cplusplus"));
    mEditor->setCompletionPopup(nullptr);
    mEditor->setCodeCompletionSettings(nullptr);
}

#ifdef REDPANDA_PARSER_STDLIB_TEST
void TestEditorGeneral::test_parser_hint_standard_library_remove()
{
    QTemporaryDir temporaryDir;
    QVERIFY(temporaryDir.isValid());
    QString filename = temporaryDir.filePath("main.cpp");
    QStringList lines{
        "#include <bits/stdc++.h>",
        "std::list<std::string> lst;",
        "int main() {",
        "    lst.remove(\"lala\");",
        "    lst.size();",
        "}"
    };
    QFile file(filename);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(file.write(lines.join('\n').toUtf8()), qint64(lines.join('\n').toUtf8().size()));
    file.close();

    PCppParser parser = std::make_shared<CppParser>();
    QString bitsStdcpp;
    QVERIFY(configureStandardLibraryParser(parser, bitsStdcpp));
    parseFileBlockingForTest(parser, filename, "");
    mEditor->setFileType(FileType::CppSource, false);
    mEditor->setFilename(filename);
    mEditor->loadContent(lines);
    mEditor->setCppParser(parser);

    int removeLine = lines.indexOf("    lst.remove(\"lala\");");
    QString hint = mEditor->getParserHint({"lst", ".", "remove"},
                                          {(int)lines[removeLine].indexOf("remove") + 2, removeLine});
    QVERIFY2(hint.contains("void std::list::remove(const std::string &__value)"),
             qPrintable(hint));
    QVERIFY2(!hint.contains("value_type"), qPrintable(hint));
    QVERIFY2(!hint.contains("__cxx11"), qPrintable(hint));
    QVERIFY2(!hint.contains("basic_string"), qPrintable(hint));

    int sizeLine = lines.indexOf("    lst.size();");
    QString sizeHint = mEditor->getParserHint({"lst", ".", "size"},
                                              {(int)lines[sizeLine].indexOf("size") + 2, sizeLine});
    QVERIFY2(sizeHint.contains("long long unsigned int std::list::size() const"),
             qPrintable(sizeHint));
    QVERIFY2(!sizeHint.contains("size_type"), qPrintable(sizeHint));
}

void TestEditorGeneral::test_parser_hint_standard_library_nested_return_type()
{
    QTemporaryDir temporaryDir;
    QVERIFY(temporaryDir.isValid());
    const QString main = temporaryDir.filePath("main.cpp");
    QFile mainFile(main);
    QVERIFY(mainFile.open(QIODevice::WriteOnly));
    QCOMPARE(mainFile.write("#include <list>"), qint64(15));
    mainFile.close();

    PCppParser parser = std::make_shared<CppParser>();
    QString bitsStdcpp;
    QVERIFY(configureStandardLibraryParser(parser, bitsStdcpp));
    parseFileBlockingForTest(parser, main, "");
    const QString listTcc = parser->getHeaderFileName(main, "<bits/list.tcc>");
    QFile file(listTcc);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QStringList lines = QString::fromUtf8(file.readAll()).split('\n');
    const int line = lines.indexOf("    typename list<_Tp, _Alloc>::__remove_return_type");
    QVERIFY(line >= 0);

    mEditor->setFileType(FileType::CppSource, false);
    mEditor->setFilename(listTcc);
    mEditor->loadContent(lines);
    mEditor->setCppParser(parser);
    const QSynedit::CharPos pos{(int)lines[line].indexOf("__remove_return_type") + 2, line};
    const QStringList expression = CppExpressionExtractor::extract(
                mEditor.get(), mEditor->syntaxer(), pos);
    QCOMPARE(expression, (QStringList{"list", "<", "_Tp", ",", "_Alloc", ">", "::",
                                      "__remove_return_type"}));
    const QString hint = mEditor->getParserHint(expression, pos);
    QVERIFY2(hint.contains("__remove_return_type"), qPrintable(hint));
    QVERIFY2(hint.contains("stl_list.h("), qPrintable(hint));

    PStatement statement = parser->findStatementOf(listTcc, expression, line, 0);
    QVERIFY(statement);
    StatementOccurrence declaration = statementDeclarationForNavigation(statement, listTcc);
    QVERIFY(declaration.range.start.isValid());
    QCOMPARE(QFileInfo(declaration.fileName).fileName(), QString("stl_list.h"));
}

void TestEditorGeneral::test_completion_confirm_abort_from_standard_library()
{
    QTemporaryDir temporaryDir;
    QVERIFY(temporaryDir.isValid());
    QString filename = temporaryDir.filePath("main.cpp");
    QStringList lines{
        "#include <bits/stdc++.h>",
        "",
        "int main() {",
        "    std::unordered_map<std::"
    };
    QFile file(filename);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(file.write(lines.join('\n').toUtf8()), qint64(lines.join('\n').toUtf8().size()));
    file.close();

    PCppParser parser = std::make_shared<CppParser>();
    QString bitsStdcpp;
    QVERIFY(configureStandardLibraryParser(parser, bitsStdcpp));
    parseFileBlockingForTest(parser, filename, "");

    mEditor->setFilename(filename);
    mEditor->setFileType(FileType::CppSource, false);
    mEditor->loadContent(lines);
    mEditor->setCaretPos({(int)mEditor->lineText(3).length(), 3});
    mEditor->setCppParser(parser);
    CodeCompletionSettings completionSettings(mSettingsPersistor.get());
    completionSettings.load();
    completionSettings.setEnabled(true);
    completionSettings.setRecordUsage(false);
    completionSettings.setAppendFunc(true);
    completionSettings.setHideSymbolsStartsWithUnderLine(false);
    completionSettings.setHideSymbolsStartsWithTwoUnderLine(false);
    mEditor->setCodeCompletionSettings(&completionSettings);
    mEditor->mCodeCompletionEnabled = true;
    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setShowEditorCaretFunc([] {});
    mEditor->setCompletionPopup(&popup);

    popup.setKeypressedCallback([this](QKeyEvent *event) {
        return mEditor->onCompletionKeyPressed(event);
    });
    popup.setParser(parser);
    popup.setCurrentScope(parser->findScopeStatement(filename, 3, 0));
    popup.prepareSearch("", {"std"}, "::", {}, filename, 3,
                        CodeCompletionType::Normal, {});
    popup.search("", false, mEditorSettings->colorScheme());
    QListView *view = popup.findChild<QListView *>();
    QVERIFY(view);
    QVERIFY(popup.isVisible());
    QTest::keyClick(view, 'a');
    QTest::keyClick(view, 'b');
    QVERIFY(popup.selectedStatement());
    QCOMPARE(popup.selectedStatement()->command, QString("abort"));

    QTest::keyClick(view, Qt::Key_Return);

    QCOMPARE(mEditor->lineText(3), QString("    std::unordered_map<std::abort()"));
    QCOMPARE(mEditor->caretPos(), (QSynedit::CharPos{(int)mEditor->lineText(3).length(), 3}));
    QVERIFY(!popup.isVisible());
    mEditor->setCompletionPopup(nullptr);
    mEditor->setCodeCompletionSettings(nullptr);
}

void TestEditorGeneral::test_parser_hint_unqualified_std_remove_data()
{
    QTest::addColumn<QStringList>("directives");
    QTest::newRow("using-declarations") << QStringList{"using std::string;", "using std::list;"};
    QTest::newRow("using-directive") << QStringList{"using namespace std;"};
}

void TestEditorGeneral::test_parser_hint_unqualified_std_remove()
{
    QFETCH(QStringList, directives);
    QTemporaryDir temporaryDir;
    QVERIFY(temporaryDir.isValid());
    QString filename = temporaryDir.filePath("main.cpp");
    QStringList lines{"#include <string>", "#include <list>"};
    lines += directives;
    lines += {
        "",
        "int main() {",
        "    string sss;",
        "    list<string> lst;",
        "    lst.remove(\"lala\");",
        "}"
    };
    QFile file(filename);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(file.write(lines.join('\n').toUtf8()), qint64(lines.join('\n').toUtf8().size()));
    file.close();

    PCppParser parser = std::make_shared<CppParser>();
    QString bitsStdcpp;
    QVERIFY(configureStandardLibraryParser(parser, bitsStdcpp));
    parseFileBlockingForTest(parser, filename, "");
    mEditor->setFileType(FileType::CppSource, false);
    mEditor->setFilename(filename);
    mEditor->loadContent(lines);
    mEditor->setCppParser(parser);

    int removeLine = lines.indexOf("    lst.remove(\"lala\");");
    QString hint = mEditor->getParserHint({"lst", ".", "remove"},
                                          {(int)lines[removeLine].indexOf("remove") + 2, removeLine});
    QVERIFY2(hint.contains("void std::list::remove(const std::string &__value)"),
             qPrintable(hint));
    QVERIFY2(!hint.contains("basic_string"), qPrintable(hint));
    QVERIFY2(!hint.contains("__cxx11"), qPrintable(hint));
}

void TestEditorGeneral::test_completion_using_string_member()
{
    QTemporaryDir temporaryDir;
    QVERIFY(temporaryDir.isValid());
    QString filename = temporaryDir.filePath("main.cpp");
    QStringList lines{
        "#include <string>",
        "",
        "using std::string;",
        "",
        "int main() {",
        "    string sss;",
        "    sss.",
        "}"
    };
    QFile file(filename);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(file.write(lines.join('\n').toUtf8()), qint64(lines.join('\n').toUtf8().size()));
    file.close();

    PCppParser parser = std::make_shared<CppParser>();
    QString bitsStdcpp;
    QVERIFY(configureStandardLibraryParser(parser, bitsStdcpp));
    parseFileBlockingForTest(parser, filename, "");
    PStatement variable = parser->findStatementOf(filename, "sss", 6, 0);
    PStatement imported = parser->findStatement("string");
    PStatement stringAlias = parser->findStatement("std::string");
    QVERIFY(variable && imported && stringAlias);
    QCOMPARE(imported->kind, StatementKind::Alias);
    QCOMPARE(std::dynamic_pointer_cast<Statement>(imported)->typeInfo.declaration.lock(),
             stringAlias);
    QStringList ownerExpression{"sss", "."};
    EvalResult owner = parser->evalExpression(
                filename, ownerExpression, parser->findScopeStatement(filename, 6, 0));
    QVERIFY(owner.isValid());
    QCOMPARE(owner.type.declaration.lock(), parser->findStatement("std::basic_string"));
    mEditor->setFilename(filename);
    mEditor->setFileType(FileType::CppSource, false);
    mEditor->loadContent(lines);
    mEditor->setCaretPos({(int)mEditor->lineText(6).length(), 6});
    mEditor->setCppParser(parser);

    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setShowEditorCaretFunc([] {});
    popup.setParser(parser);
    popup.setCurrentScope(parser->findScopeStatement(filename, 6, 0));
    popup.prepareSearch("", {"sss"}, ".", {}, filename, 6,
                        CodeCompletionType::Normal, {});
    popup.search("", false, mEditorSettings->colorScheme());
    QListView *view = popup.findChild<QListView *>();
    QVERIFY(view);
    CodeCompletionListModel *model = qobject_cast<CodeCompletionListModel *>(view->model());
    QVERIFY(model);
    QSet<QString> names;
    for (int i = 0; i < model->rowCount({}); ++i) {
        PStatement statement = model->statement(model->index(i, 0));
        if (statement)
            names.insert(statement->command);
    }
    QVERIFY2(names.contains("size"), qPrintable(QStringList(names.values()).join(",")));
    QVERIFY2(names.contains("append"), qPrintable(QStringList(names.values()).join(",")));
}

void TestEditorGeneral::test_completion_confirm_const_noarg_function()
{
    QTemporaryDir temporaryDir;
    QVERIFY(temporaryDir.isValid());
    QString filename = temporaryDir.filePath("main.cpp");
    QStringList lines{
        "#include <queue>",
        "#include <string>",
        "using namespace std;",
        "queue<string> que;",
        "int main() {",
        "    que.ba",
        "}"
    };
    QFile file(filename);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(file.write(lines.join('\n').toUtf8()), qint64(lines.join('\n').toUtf8().size()));
    file.close();

    PCppParser parser = std::make_shared<CppParser>();
    QString bitsStdcpp;
    QVERIFY(configureStandardLibraryParser(parser, bitsStdcpp));
    parseFileBlockingForTest(parser, filename, "");

    mEditor->setFilename(filename);
    mEditor->setFileType(FileType::CppSource, false);
    mEditor->loadContent(lines);
    mEditor->setCaretPos({(int)mEditor->lineText(5).length(), 5});
    mEditor->setCppParser(parser);
    CodeCompletionSettings completionSettings(mSettingsPersistor.get());
    completionSettings.load();
    completionSettings.setEnabled(true);
    completionSettings.setRecordUsage(false);
    completionSettings.setAppendFunc(true);
    mEditor->setCodeCompletionSettings(&completionSettings);
    mEditor->mCodeCompletionEnabled = true;
    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setShowEditorCaretFunc([] {});
    mEditor->setCompletionPopup(&popup);

    popup.setKeypressedCallback([this](QKeyEvent *event) {
        return mEditor->onCompletionKeyPressed(event);
    });
    popup.setParser(parser);
    popup.setCurrentScope(parser->findScopeStatement(filename, 5, 0));
    popup.prepareSearch("", {"que"}, ".", {}, filename, 5,
                        CodeCompletionType::Normal, {});
    popup.search("ba", false, mEditorSettings->colorScheme());
    QListView *view = popup.findChild<QListView *>();
    QVERIFY(view);
    QVERIFY(popup.selectedStatement());
    QCOMPARE(popup.selectedStatement()->command, QString("back"));
    QCOMPARE(std::dynamic_pointer_cast<Statement>(popup.selectedStatement())->args,
             QString("()"));

    QTest::keyClick(view, Qt::Key_Return);

    QCOMPARE(mEditor->lineText(5), QString("    que.back()"));
    QCOMPARE(mEditor->caretPos(), (QSynedit::CharPos{(int)mEditor->lineText(5).length(), 5}));
    QVERIFY(!popup.isVisible());
    mEditor->setCompletionPopup(nullptr);
    mEditor->setCodeCompletionSettings(nullptr);
}
#endif


void TestEditorGeneral::test_completion_usage_count_increments_persistent_value()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString filename = tmp.filePath(QStringLiteral("usage_count_reparse.cpp"));
    const QStringList lines{
        "void targetSymbol(int v);",
        "void testFunc() { targetSymbol(1); }"
    };
    PCppParser parser = std::make_shared<CppParser>();
    parser->setOnGetFileStream([lines](const QString &, QStringList &buffer, int &) {
        buffer = lines;
        return true;
    }, [](const QString &) { return 1; });
    parser->addProjectFile(filename);
    parseFileBlockingForTest(parser, filename, "");

    mEditor->setFilename(filename);
    mEditor->setFileType(FileType::CppSource, false);
    mEditor->loadContent(lines);
    mEditor->setCaretPos({10, 1});
    mEditor->setCppParser(parser);

    CodeCompletionSettings completionSettings(mSettingsPersistor.get());
    completionSettings.load();
    completionSettings.setEnabled(true);
    completionSettings.setRecordUsage(true);
    mEditor->setCodeCompletionSettings(&completionSettings);
    mEditor->mCodeCompletionEnabled = true;
    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setShowEditorCaretFunc([] {});
    popup.setParser(parser);
    mEditor->setCompletionPopup(&popup);

    const QString fullName = QStringLiteral("targetSymbol");
    SettingsPersistor persistor(tmp.filePath(QStringLiteral("cfg.ini")));
    DirSettings dirSettings(&persistor);
    SymbolUsageManager usageManager(&dirSettings);
    usageManager.updateUsage(fullName, 10);

    mEditor->setSymbolUsageManager(&usageManager);
    connect(mEditor.get(), &Editor::symbolChoosed, &usageManager, &SymbolUsageManager::updateUsage);

    // Custom keywords are added as Keyword statements with fullName == command == keyword
    QSet<QString> customKeywords{fullName};
    popup.prepareSearch(fullName, {}, QString(), {}, filename, 0,
                        CodeCompletionType::KeywordsOnly, customKeywords);
    popup.search(fullName, false, mEditorSettings->colorScheme());
    QVERIFY(popup.selectedStatement());
    QCOMPARE(popup.selectedStatement()->fullName, fullName);

    // First selection must read persistent count 10 and emit 11 (old code emitted 1 from AST usageCount=0)
    mEditor->completionInsert(false);
    QCOMPARE(usageManager.usageCount(fullName), 11);

    // Simulate new AST state from reparse: fresh parser and fresh popup candidates with same fullName
    PCppParser parser2 = std::make_shared<CppParser>();
    parser2->setOnGetFileStream([lines](const QString &, QStringList &buffer, int &) {
        buffer = lines;
        return true;
    }, [](const QString &) { return 1; });
    parser2->addProjectFile(filename);
    parseFileBlockingForTest(parser2, filename, "");
    mEditor->setCppParser(parser2);
    popup.setParser(parser2);
    popup.prepareSearch(fullName, {}, QString(), {}, filename, 0,
                        CodeCompletionType::KeywordsOnly, customKeywords);
    popup.search(fullName, false, mEditorSettings->colorScheme());
    QVERIFY(popup.selectedStatement());

    mEditor->completionInsert(false);
    QCOMPARE(usageManager.usageCount(fullName), 12);

    // Persist to JSON in QTemporaryDir and reload from a fresh manager
    usageManager.save();
    SymbolUsageManager reloaded(&dirSettings);
    reloaded.load();
    QCOMPARE(reloaded.usageCount(fullName), 12);

    mEditor->setCompletionPopup(nullptr);
    mEditor->setCodeCompletionSettings(nullptr);
}


void TestEditorGeneral::test_semantic_export_profile()
{
    if (!qEnvironmentVariableIsSet("REDPANDA_EXPORT_PROFILE"))
        QSKIP("Set REDPANDA_EXPORT_PROFILE=1 to profile semantic exports");

    int repeat = qEnvironmentVariableIntValue("REDPANDA_EXPORT_PROFILE_REPEAT");
    if (repeat <= 0)
        repeat = 3;
    QString fileName = QFINDTESTDATA("../../libs/qsynedit/test/resources/miniaudio.h");
    QVERIFY(!fileName.isEmpty());
    PCppParser parser = std::make_shared<CppParser>();
    parseFileBlockingForTest(parser, fileName, "");
    mEditor->setFilename(fileName);
    QByteArray encoding;
    mEditor->loadFromFile(fileName, ENCODING_AUTO_DETECT, encoding);
    mEditor->setCppParser(parser);
    mEditorSettings->setCopyHTMLUseEditorColor(true);
    mEditorSettings->setCopyRTFUseEditorColor(true);
    mEditorSettings->setCopyHTMLWithLineNumber(false);
    mEditor->selectAll();

    QTemporaryDir directory("R:/exporter-profile-XXXXXX");
    QVERIFY(directory.isValid());
    QString rtfPath = directory.filePath("output.rtf");
    for (bool cold : {true, false}) {
        qint64 htmlNs = 0;
        qint64 rtfNs = 0;
        qint64 htmlSize = 0;
        qint64 rtfSize = 0;
        for (int i = 0; i < repeat; ++i) {
            if (cold)
                mEditor->mIdCache.clear();
            QElapsedTimer timer;
            timer.start();
            std::unique_ptr<QMimeData> mimeData = mEditor->createCopyMimeData();
            htmlNs += timer.nsecsElapsed();
            htmlSize = mimeData->data("text/html").size();
            QVERIFY(htmlSize > 0);

            if (cold)
                mEditor->mIdCache.clear();
            timer.restart();
            mEditor->exportAsRTF(rtfPath);
            rtfNs += timer.nsecsElapsed();
            rtfSize = QFileInfo(rtfPath).size();
            QVERIFY(rtfSize > 0);
        }
        qInfo().noquote() << QStringLiteral("EXPORT_PROFILE format=html cache=%1 lines=%2 bytes=%3 avg_ms=%4")
                                 .arg(cold ? "cold" : "warm")
                                 .arg(mEditor->document()->count())
                                 .arg(htmlSize)
                                 .arg(htmlNs / 1000000.0 / repeat, 0, 'f', 3);
        qInfo().noquote() << QStringLiteral("EXPORT_PROFILE format=rtf cache=%1 lines=%2 bytes=%3 avg_ms=%4")
                                 .arg(cold ? "cold" : "warm")
                                 .arg(mEditor->document()->count())
                                 .arg(rtfSize)
                                 .arg(rtfNs / 1000000.0 / repeat, 0, 'f', 3);
    }
}


void TestEditorGeneral::test_load_file_skips_duplicate_reparse()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString filename = tmp.filePath("main.cpp");
    QFile file(filename);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write("int value;");
    file.close();

    CodeCompletionSettings completionSettings(mSettingsPersistor.get());
    completionSettings.setEnabled(true);
    mEditor->setCodeCompletionSettings(&completionSettings);
    mEditor->applySettings();
    mEditor->setFilename(filename);
    mEditor->setContextFile("", false);
    PCppParser parser = std::make_shared<CppParser>();
    auto readCount = std::make_shared<std::atomic_int>(0);
    parser->setOnGetFileStream([readCount](const QString &, QStringList &, int &) {
        ++*readCount;
        return false;
    }, [](const QString &) { return 1; });
    mEditor->setCppParser(parser);

    mEditor->loadFile(filename, false);
    QCoreApplication::processEvents();
    QCOMPARE(readCount->load(), 0);

    mEditor->reparse();
    QTRY_COMPARE(readCount->load(), 1);
    QTRY_VERIFY(!parser->parsing());
    QVERIFY(parser->findStatement("value"));
}

void TestEditorGeneral::test_blank_line_indent_guide_settings()
{
    using QSynedit::BlankLineIndentGuideMode;
    QTemporaryDir temporaryDir;
    QVERIFY(temporaryDir.isValid());
    const QString iniPath = temporaryDir.filePath("editor.ini");

    {
        SettingsPersistor persistor(iniPath);
        EditorSettings settings(&persistor);
        settings.load();
        QCOMPARE(settings.blankLineIndentGuideMode(), BlankLineIndentGuideMode::FollowNonBlankLineStart);
    }

    const QList<BlankLineIndentGuideMode> modes{
        BlankLineIndentGuideMode::PreviousNonBlank,
        BlankLineIndentGuideMode::FollowNonBlankLineStart,
        BlankLineIndentGuideMode::OwnIndent,
        BlankLineIndentGuideMode::Hide
    };
    for (BlankLineIndentGuideMode mode : modes) {
        {
            SettingsPersistor persistor(iniPath);
            EditorSettings settings(&persistor);
            settings.setBlankLineIndentGuideMode(mode);
            settings.save();
        }
        {
            SettingsPersistor persistor(iniPath);
            EditorSettings settings(&persistor);
            settings.load();
            QCOMPARE(settings.blankLineIndentGuideMode(), mode);

            mEditorSettings->setBlankLineIndentGuideMode(mode);
            mEditor->applySettings();
            QCOMPARE(mEditor->codeFolding().blankLineIndentGuideMode, mode);
        }
    }
    mEditorSettings->setBlankLineIndentGuideMode(BlankLineIndentGuideMode::FollowNonBlankLineStart);
    mEditor->applySettings();
}

void TestEditorGeneral::test_default_indent_style_settings()
{
    using QSynedit::IndentStyleType;
    QTemporaryDir temporaryDir;
    QVERIFY(temporaryDir.isValid());

    // 1. Default is Tab, width 4; roundtrip persistence and width clamping
    const QString iniPath = temporaryDir.filePath("editor.ini");
    {
        SettingsPersistor persistor(iniPath);
        EditorSettings settings(&persistor);
        settings.load();
        QCOMPARE(settings.defaultIndentType(), IndentStyleType::Tab);
        QCOMPARE(settings.defaultIndentWidth(), 4);

        settings.setDefaultIndentType(IndentStyleType::Spaces);
        settings.setDefaultIndentWidth(3);
        settings.save();
    }
    {
        SettingsPersistor persistor(iniPath);
        EditorSettings settings(&persistor);
        settings.load();
        QCOMPARE(settings.defaultIndentType(), IndentStyleType::Spaces);
        QCOMPARE(settings.defaultIndentWidth(), 3);

        settings.setDefaultIndentWidth(0);
        QCOMPARE(settings.defaultIndentWidth(), 1);
        settings.setDefaultIndentWidth(99);
        QCOMPARE(settings.defaultIndentWidth(), 16);
    }

    // 2. Legacy tab_to_spaces migration when new key is absent; new key takes precedence
    const QString legacyIni = temporaryDir.filePath("legacy.ini");
    {
        SettingsPersistor persistor(legacyIni);
        persistor.beginGroup(SETTING_EDITOR);
        persistor.saveValue("tab_to_spaces", true);
        persistor.endGroup();
        persistor.sync();
    }
    {
        SettingsPersistor persistor(legacyIni);
        EditorSettings settings(&persistor);
        settings.load();
        QCOMPARE(settings.defaultIndentType(), IndentStyleType::Spaces);
        QCOMPARE(settings.defaultIndentWidth(), 4);

        // Saving writes new key; legacy true is then ignored even if left on disk
        settings.setDefaultIndentType(IndentStyleType::Tab);
        settings.save();
    }
    {
        SettingsPersistor persistor(legacyIni);
        EditorSettings settings(&persistor);
        settings.load();
        QCOMPARE(settings.defaultIndentType(), IndentStyleType::Tab);
    }

    // 3. Editor::applySettings never clobbers document indent style; tabSize follows tab_width
    mEditor->setIndentStyle(IndentStyleType::Spaces, 3);
    mEditorSettings->setDefaultIndentType(IndentStyleType::Tab);
    mEditorSettings->setDefaultIndentWidth(4);
    mEditorSettings->setTabWidth(8);
    mEditor->applySettings();
    QCOMPARE(mEditor->indentType(), IndentStyleType::Spaces);
    QCOMPARE(mEditor->indentWidth(), 3);
    QCOMPARE(mEditor->tabSize(), 8);

    // 4. Opening a 3-space disk file via loadFromFile auto-detects Spaces(3) without marking modified
    const QString cppPath = temporaryDir.filePath("sp3.cpp");
    {
        QFile f(cppPath);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write("void f() {\n   int a = 1;\n      a++;\n   if (a) {\n      a += 2;\n   }\n}\n");
        f.close();
    }
    QByteArray realEncoding;
    mEditor->loadFromFile(cppPath, ENCODING_AUTO_DETECT, realEncoding);
    QCOMPARE(mEditor->indentType(), IndentStyleType::Spaces);
    QCOMPARE(mEditor->indentWidth(), 3);
    QVERIFY(!mEditor->modified());

    // 5. convertIndentation on Editor converts text and marks modified, single undo restores
    const QStringList before = mEditor->content();
    mEditor->convertIndentation(IndentStyleType::Spaces, 4);
    QCOMPARE(mEditor->indentWidth(), 4);
    QCOMPARE(mEditor->lineText(1), QString(4, ' ') + "int a = 1;");
    QVERIFY(mEditor->modified());
    mEditor->undo();
    QCOMPARE(mEditor->content(), before);

    // Restore shared fixture defaults so later tests are unaffected
    mEditor->setIndentStyle(IndentStyleType::Tab, 4);
    mEditorSettings->setDefaultIndentType(IndentStyleType::Tab);
    mEditorSettings->setDefaultIndentWidth(4);
    mEditorSettings->setTabWidth(4);
    mEditor->applySettings();
    mEditor->loadContent(QString());
    mEditor->setModified(false);
}

void TestEditorGeneral::cleanup()
{
    cleanupParser();
}
