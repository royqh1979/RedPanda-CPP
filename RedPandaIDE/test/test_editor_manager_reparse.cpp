#include <QCoreApplication>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include "test_editor_manager_reparse.h"
#include "src/editormanager.h"
#include "src/settings.h"
#include "src/settings/codecompletionsettings.h"
#include "src/settings/editorsettings.h"
#include <qsynedit/syntaxer/cpp.h>
#include <qsynedit/syntaxer/textfile.h>
#include "src/settings/basesettings.h"
#include <QClipboard>
#include <QGuiApplication>
#include <qsynedit/formatter/cppindenter.h>

extern QVector<CppParser *> g_reconfiguredParsersForTest;

namespace {
bool writeTestSource(const QString &path, const QStringList &lines)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    file.write(lines.join('\n').toUtf8());
    file.close();
    return true;
}
}

void TestEditorManagerReparse::init()
{
    pSettings->editor().load();
    mSavedStubShareParser = pSettings->codeCompletion().shareParser();
    mSavedStubCompletionEnabled = pSettings->codeCompletion().enabled();
    pSettings->codeCompletion().setEnabled(true);
    mCompletionSettings = new CodeCompletionSettings(mSettingsPersistor.get());
    mCompletionSettings->setEnabled(true);
    if (mSplitter.count() == 0) {
        mSplitter.addWidget(new QWidget(&mSplitter));
        mSplitter.addWidget(new QWidget(&mSplitter));
    }
    mManager = new EditorManager(&mLeftTabs, &mRightTabs, &mSplitter, &mPanel);
}

void TestEditorManagerReparse::cleanup()
{
    mLeftTabs.hide();
    mRightTabs.hide();
    QVector<PCppParser> parsers;
    auto detachAndCollect = [&parsers](QTabWidget &tabs) {
        for (int i = 0; i < tabs.count(); ++i) {
            Editor *e = qobject_cast<Editor *>(tabs.widget(i));
            if (e && e->parser()) {
                parsers.append(e->parser());
                e->setCppParser(nullptr);
            }
        }
    };
    detachAndCollect(mLeftTabs);
    detachAndCollect(mRightTabs);
    cleanupParser();
    for (const PCppParser &p : parsers) {
        if (p) {
            p->stopParsing();
            p->resetForReuse();
            p->setOnGetFileStream(nullptr, nullptr);
        }
    }
    auto clearTabs = [](QTabWidget &tabs) {
        while (tabs.count() > 0) {
            QWidget *widget = tabs.widget(0);
            tabs.removeTab(0);
            delete widget;
        }
    };
    clearTabs(mLeftTabs);
    clearTabs(mRightTabs);
    delete mManager;
    mManager = nullptr;
    delete mCompletionSettings;
    mCompletionSettings = nullptr;
    pSettings->codeCompletion().setShareParser(mSavedStubShareParser);
    pSettings->codeCompletion().setEnabled(mSavedStubCompletionEnabled);
}

Editor *TestEditorManagerReparse::addEditor(const QString &fileName, const QStringList &content,
                                            QTabWidget *page, const PCppParser &parser)
{
    Editor *editor = new Editor(page);
    editor->setEditorSettings(mEditorSettings.get());
    editor->setCodeCompletionSettings(mCompletionSettings);
    editor->setColorManager(mColorManager.get());
    editor->setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor->setIndenter(std::make_shared<QSynedit::CppIndenter>());
    editor->applySettings();
    editor->setFilename(fileName);
    editor->setFileType(FileType::CppSource, false);
    editor->setInProjectQueryFunc([](const Editor *) { return false; });
    editor->loadContent(content);
    editor->setCppParser(parser);
    page->addTab(editor, editor->caption());
    return editor;
}

void TestEditorManagerReparse::showAndWait(Editor *editor, const PCppParser &parser,
                                           QSignalSpy &finished, int expectedCount,
                                           const QString &symbol)
{
    editor->show();
    mManager->reparseEditor(editor);
    QTRY_COMPARE(finished.count(), expectedCount);
    QVERIFY(parser->findStatementOf(editor->filename(), symbol, 0, 0));
}

void TestEditorManagerReparse::test_shared_parser_switches_editors()
{
    PCppParser parser = mManager->sharedParser(ParserLanguage::CPlusPlus, &mLeftTabs);
    QSignalSpy finished(parser.get(), &CppParser::parseFinished);
    Editor *a = addEditor("shared-a.cpp", {"int a_value;"}, &mLeftTabs, parser);
    Editor *b = addEditor("shared-b.cpp", {"int b_value;"}, &mLeftTabs, parser);
    QCOMPARE(a->parser(), b->parser());

    showAndWait(a, parser, finished, 1, "a_value");
    a->hide();
    showAndWait(b, parser, finished, 2, "b_value");
    QVERIFY(!parser->findStatementOf(b->filename(), "a_value", 0, 0));
    b->hide();
    showAndWait(a, parser, finished, 3, "a_value");
    QVERIFY(!parser->findStatementOf(a->filename(), "b_value", 0, 0));
    a->hide();
}

void TestEditorManagerReparse::test_split_panels_use_their_own_parsers()
{
    PCppParser leftParser = mManager->sharedParser(ParserLanguage::CPlusPlus, &mLeftTabs);
    PCppParser rightParser = mManager->sharedParser(ParserLanguage::CPlusPlus, &mRightTabs);
    QVERIFY(leftParser != rightParser);
    QSignalSpy leftFinished(leftParser.get(), &CppParser::parseFinished);
    QSignalSpy rightFinished(rightParser.get(), &CppParser::parseFinished);
    Editor *left = addEditor("left.cpp", {"int left_value;"}, &mLeftTabs, leftParser);
    Editor *right = addEditor("right.cpp", {"int right_value;"}, &mRightTabs, rightParser);

    showAndWait(left, leftParser, leftFinished, 1, "left_value");
    QCOMPARE(rightFinished.count(), 0);
    left->hide();
    showAndWait(right, rightParser, rightFinished, 1, "right_value");
    QCOMPARE(leftFinished.count(), 1);
    right->hide();
    showAndWait(left, leftParser, leftFinished, 2, "left_value");
    QCOMPARE(rightFinished.count(), 1);
    left->hide();
}

void TestEditorManagerReparse::test_batch_update_reparses_only_final_editor()
{
    PCppParser parser = mManager->sharedParser(ParserLanguage::CPlusPlus, &mLeftTabs);
    QSignalSpy finished(parser.get(), &CppParser::parseFinished);
    Editor *first = addEditor("batch-first.cpp", {"int first_value;"}, &mLeftTabs, parser);
    Editor *last = addEditor("batch-last.cpp", {"int last_value;"}, &mLeftTabs, parser);

    mManager->beginUpdate();
    first->show();
    first->hide();
    last->show();
    QCoreApplication::processEvents();
    QCOMPARE(finished.count(), 0);
    mLeftTabs.setCurrentWidget(last);
    mManager->endUpdate();
    mManager->reparseEditor(mManager->getEditor());

    QTRY_COMPARE(finished.count(), 1);
    QVERIFY(parser->findStatementOf(last->filename(), "last_value", 0, 0));
    QVERIFY(!parser->findStatementOf(last->filename(), "first_value", 0, 0));
    last->hide();
}

void TestEditorManagerReparse::test_auto_reparse_switch_blocks_all_reparse_paths()
{
    PCppParser parser = std::make_shared<CppParser>();
    std::unique_ptr<Editor> editor = std::make_unique<Editor>();
    editor->setEditorSettings(mEditorSettings.get());
    editor->setCodeCompletionSettings(mCompletionSettings);
    editor->setColorManager(mColorManager.get());
    editor->setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor->setIndenter(std::make_shared<QSynedit::CppIndenter>());
    editor->applySettings();
    editor->setFilename("auto_switch.cpp");
    parser->setOnGetFileStream([ed = editor.get()](const QString &file, QStringList &buffer, int &version) {
        if (file != ed->filename())
            return false;
        buffer = ed->content();
        version = ed->document()->contentVersion();
        return true;
    }, [](const QString &) { return 0; });
    editor->setCppParser(parser);

    const bool oldParseTodos = mEditorSettings->parseTodos();
    mEditorSettings->setParseTodos(true);
    auto restoreSettings = finally([&] { mEditorSettings->setParseTodos(oldParseTodos); });

    QSignalSpy started(parser.get(), &CppParser::parseStarted);
    QSignalSpy syntaxSpy(editor.get(), &Editor::syntaxCheckRequested);
    QSignalSpy todoSpy(editor.get(), &Editor::parseTodoRequested);
    editor->setAutoReparseEnabled(false);
    editor->replaceContent("int v1;\nint v2;\n");
    editor->reparse();
    editor->refreshAnalysis();
    editor->reparseTodo();
    editor->checkSyntaxInBack();
    editor->setContextFile("context.c", true);
    editor->setFileType(FileType::CSource, true);
    editor->setCaretPos(QSynedit::CharPos{0, 1});
    editor->setContextFile(QString(), false);
    editor->setFileType(FileType::CppSource, false);
    QThread::msleep(60);
    QCoreApplication::processEvents();
    QCOMPARE(started.count(), 0);
    QCOMPARE(syntaxSpy.count(), 0);
    QCOMPARE(todoSpy.count(), 0);

    editor->setAutoReparseEnabled(true);
    editor->reparse();
    QTRY_COMPARE(started.count(), 1);
    QTRY_VERIFY(!parser->parsing());
    editor->setCppParser(nullptr);
}

namespace {
std::unique_ptr<CppParser> makeEditorParser(Editor *editor)
{
    auto parser = std::make_unique<CppParser>();
    parser->setOnGetFileStream([editor](const QString &file, QStringList &buffer, int &version) {
        if (file != editor->filename())
            return false;
        buffer = editor->content();
        version = editor->document()->contentVersion();
        return true;
    }, [](const QString &) { return 0; });
    return parser;
}

void loadAndParseBaseline(Editor *editor, CppParser *parser, const QStringList &lines)
{
    editor->loadContent(lines);
    QSignalSpy finished(parser, &CppParser::parseFinished);
    editor->reparse();
    QTRY_COMPARE(finished.count(), 1);
    QTRY_VERIFY(!parser->parsing());
    QTest::qWait(20);
    QTRY_VERIFY(!parser->parsing());
}
}

void TestEditorManagerReparse::test_reformat_and_save_reparse_once_without_switch()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = tmp.filePath("reformat.cpp");
    QVERIFY(writeTestSource(path, {"int a;"}));

    Editor editor;
    editor.setEditorSettings(mEditorSettings.get());
    editor.setCodeCompletionSettings(mCompletionSettings);
    editor.setColorManager(mColorManager.get());
    editor.setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor.setIndenter(std::make_shared<QSynedit::CppIndenter>());
    editor.applySettings();
    editor.setFilename(path);
    editor.setFileType(FileType::CppSource, false);
    PCppParser parser = makeEditorParser(&editor);
    editor.setCppParser(parser);
    loadAndParseBaseline(&editor, parser.get(), {"int a=1;"});

    const bool oldAutoFormat = mEditorSettings->autoFormatWhenSaved();
    mEditorSettings->setAutoFormatWhenSaved(false);
    auto restoreSettings = finally([&] {
        mEditorSettings->setAutoFormatWhenSaved(oldAutoFormat);
    });
    QSignalSpy started(parser.get(), &CppParser::parseStarted);
    int expectedReparses = 0;

    // doReparse=false on a single-line whitespace-only format does not force reparse
    // and must not toggle autoReparse off/on.
    editor.reformat(false);
    QVERIFY(editor.content().join('\n').contains("int a = 1;"));
    QThread::msleep(60);
    QCoreApplication::processEvents();
    QCOMPARE(started.count(), expectedReparses);
    QVERIFY(editor.autoReparseEnabled());

    editor.reformat(true);
    ++expectedReparses;
    QTRY_COMPARE(started.count(), expectedReparses);
    QTRY_VERIFY(!parser->parsing());
    QThread::msleep(40);
    QCoreApplication::processEvents();
    QCOMPARE(started.count(), expectedReparses);

    editor.setAutoReparseEnabled(false);
    editor.reformat(true);
    QThread::msleep(60);
    QCoreApplication::processEvents();
    QCOMPARE(started.count(), expectedReparses);
    QVERIFY(!editor.autoReparseEnabled());
    editor.setAutoReparseEnabled(true);

    loadAndParseBaseline(&editor, parser.get(), {"int a=1;"});
    started.clear();
    QSignalSpy syntaxSpy(&editor, &Editor::syntaxCheckRequested);
    editor.reformat(true);
    QTRY_COMPARE(started.count(), 1);
    QTRY_VERIFY(!parser->parsing());
    QThread::msleep(40);
    QCoreApplication::processEvents();
    QCOMPARE(started.count(), 1);
    QCOMPARE(syntaxSpy.count(), 1);
    QVERIFY(editor.autoReparseEnabled());

    // Reformatting already-formatted text must not rewrite the document.
    const int versionBeforeNoop = editor.document()->contentVersion();
    editor.reformat(false);
    QCOMPARE(editor.document()->contentVersion(), versionBeforeNoop);

    mEditorSettings->setAutoFormatWhenSaved(true);
    loadAndParseBaseline(&editor, parser.get(), {"int a=1;"});
    started.clear();
    editor.save(true, false);
    QVERIFY(editor.content().join('\n').contains("int a = 1;"));
    QThread::msleep(60);
    QCoreApplication::processEvents();
    QCOMPARE(started.count(), 0);
    QVERIFY(editor.autoReparseEnabled());

    loadAndParseBaseline(&editor, parser.get(), {"int a=2;"});
    started.clear();
    editor.show();
    editor.save(true, true);
    QTRY_COMPARE(started.count(), 1);
    QTRY_VERIFY(!parser->parsing());
    QThread::msleep(40);
    QCoreApplication::processEvents();
    QCOMPARE(started.count(), 1);
    editor.hide();
    editor.setCppParser(nullptr);
}

namespace {
QStringList nonSpaceTokensForText(const QString &text)
{
    QStringList tokens;
    QSynedit::CppSyntaxer syn;
    const QStringList lines = text.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
    for (int i = 0; i < lines.size(); ++i) {
        syn.setLine(i, lines.at(i), size_t(i) + 1);
        while (!syn.eol()) {
            int pos = 0, len = 0;
            syn.currentCacheTokenMeta(pos, len);
            if (len > 0 && syn.getTokenType() != QSynedit::TokenType::Space)
                tokens.append(lines.at(i).mid(pos, len));
            syn.next();
        }
    }
    return tokens;
}
}

void TestEditorManagerReparse::test_reformat_with_missing_header_and_syntax_errors()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = tmp.filePath("broken_reformat.cpp");
    const QStringList lines{
        QStringLiteral("#include \"definitely_missing_header_987654.h\""),
        QStringLiteral("int a=1;"),
        QStringLiteral("void broken( {"),
        QStringLiteral("int x=(2+3;"),
        QStringLiteral("}}"),
        QStringLiteral("int y=4;"),
    };
    QVERIFY(writeTestSource(path, lines));

    Editor editor;
    editor.setEditorSettings(mEditorSettings.get());
    editor.setCodeCompletionSettings(mCompletionSettings);
    editor.setColorManager(mColorManager.get());
    editor.setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor.setIndenter(std::make_shared<QSynedit::CppIndenter>());
    editor.applySettings();
    editor.setFilename(path);
    editor.setFileType(FileType::CppSource, false);
    PCppParser parser = makeEditorParser(&editor);
    editor.setCppParser(parser);

    // After parsing a file with a missing include and syntax errors: parser snapshot
    // hints path must be best-effort and never block or corrupt tokens.
    loadAndParseBaseline(&editor, parser.get(), lines);
    const QStringList tokensBefore = nonSpaceTokensForText(editor.text());
    editor.reformat(true);
    QTRY_VERIFY(!parser->parsing());
    QString formattedWithParser = editor.text();
    QVERIFY(formattedWithParser.contains(QStringLiteral("int y = 4;")));
    QCOMPARE(nonSpaceTokensForText(formattedWithParser), tokensBefore);

    // Full-content replacement produces a single undo entry restoring exact text.
    editor.setAutoReparseEnabled(false);
    editor.undo();
    QCOMPARE(editor.content(), lines);
    editor.setAutoReparseEnabled(true);

    // With no parser available at all, reformat still falls back to token FSM.
    editor.setCppParser(nullptr);
    editor.reformat(false);
    QVERIFY(editor.text().contains(QStringLiteral("int a = 1;")));
    QCOMPARE(nonSpaceTokensForText(editor.text()), tokensBefore);
}


namespace {
std::shared_ptr<Editor> makePlainReformatEditor(EditorSettings *edSettings,
                                                CodeCompletionSettings *ccSettings,
                                                ColorManager *cm)
{
    auto editor = std::make_shared<Editor>();
    editor->setEditorSettings(edSettings);
    editor->setCodeCompletionSettings(ccSettings);
    editor->setColorManager(cm);
    editor->setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor->setIndenter(std::make_shared<QSynedit::CppIndenter>());
    editor->applySettings();
    editor->setFilename(QStringLiteral("format_input.cpp"));
    editor->setFileType(FileType::CppSource, false);
    editor->setIndentStyle(QSynedit::IndentStyleType::Spaces, 4);
    editor->setTabSize(4);
    editor->setAutoReparseEnabled(false);
    return editor;
}
}

void TestEditorManagerReparse::test_reformat_selection_only_formats_selected_lines()
{
    auto editor = makePlainReformatEditor(mEditorSettings.get(), mCompletionSettings, mColorManager.get());
    const QStringList original{QStringLiteral("int a=1;"), QStringLiteral("int b=2;"),
                               QStringLiteral("int c=3;"), QStringLiteral("int d=4;")};
    editor->loadContent(original);

    // Selection spanning lines 1..2 formats only those two lines.
    editor->setSelBeginEnd(QSynedit::CharPos{0, 1}, QSynedit::CharPos{7, 2});
    editor->reformatSelection(false);
    const QStringList expected1{QStringLiteral("int a=1;"), QStringLiteral("int b = 2;"),
                                QStringLiteral("int c = 3;"), QStringLiteral("int d=4;")};
    QCOMPARE(editor->content(), expected1);

    // Single undo reverts all selection-format line edits together.
    editor->undo();
    QCOMPARE(editor->content(), original);

    // Selection ending at column 0 of line 2 excludes line 2.
    editor->setSelBeginEnd(QSynedit::CharPos{0, 1}, QSynedit::CharPos{0, 2});
    editor->reformatSelection(false);
    QCOMPARE(editor->content().at(1), QStringLiteral("int b = 2;"));
    QCOMPARE(editor->content().at(2), QStringLiteral("int c=3;"));
    QCOMPARE(editor->content().at(0), QStringLiteral("int a=1;"));

    // No selection -> explicit selection format is a no-op; plain reformat formats whole file.
    editor->loadContent(original);
    editor->setCaretPos(QSynedit::CharPos{2, 0});
    editor->reformatSelection(false);
    QCOMPARE(editor->content(), original);
    editor->reformat(false);
    QCOMPARE(editor->content().at(0), QStringLiteral("int a = 1;"));
    QCOMPARE(editor->content().at(3), QStringLiteral("int d = 4;"));
}

void TestEditorManagerReparse::test_auto_format_line_on_enter_and_policy()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    SettingsPersistor freshPersistor(tmp.filePath("fresh.ini"));
    EditorSettings freshEd(&freshPersistor);
    freshEd.load();
    QVERIFY(freshEd.autoIndent());
    const QSynedit::InputFormatOptions defPol = freshEd.inputFormatOptions();
    QVERIFY(defPol.onEnter);
    QVERIFY(defPol.onPaste);
    QCOMPARE(defPol.action, QSynedit::InputFormatAction::AutoFormat);

    const bool oldAutoIndent = mEditorSettings->autoIndent();
    const QSynedit::InputFormatOptions oldPol = mEditorSettings->inputFormatOptions();
    auto restore = finally([&] {
        mEditorSettings->setAutoIndent(oldAutoIndent);
        mEditorSettings->setInputFormatOptions(oldPol);
    });
    Q_UNUSED(restore);

    mEditorSettings->setAutoIndent(true);
    QSynedit::InputFormatOptions pol = defPol;
    mEditorSettings->setInputFormatOptions(pol);

    {
        auto editor = makePlainReformatEditor(mEditorSettings.get(), mCompletionSettings, mColorManager.get());
        // applySettings must push EditorSettings input format policy to QSynEdit.
        QCOMPARE(editor->inputFormatOptions().action, QSynedit::InputFormatAction::AutoFormat);
        const QStringList orig{QStringLiteral("void f(){"), QStringLiteral("    int a=1;"), QStringLiteral("}")};
        editor->loadContent(orig);
        editor->setIndentStyle(QSynedit::IndentStyleType::Spaces, 4);
        editor->setTabSize(4);
        editor->setAutoReparseEnabled(false);
        editor->setCaretPos(QSynedit::CharPos{editor->lineText(1).size(), 1});
        editor->processCommand(QSynedit::EditCommand::LineBreak);

        QCOMPARE(editor->lineCount(), 4); // exactly +1 line from Enter, no extra split
        QCOMPARE(editor->lineText(1), QStringLiteral("    int a = 1;"));
        QCOMPARE(editor->caretPos().line, 2);

        // Formatting merges into Enter's undo block: one undo restores exact original text.
        editor->undo();
        QCOMPARE(editor->content(), orig);
    }

    // Live autoReparse with real parser attached: Enter format completes and parser settles.
    {
        auto editor = makePlainReformatEditor(mEditorSettings.get(), mCompletionSettings, mColorManager.get());
        editor->setInputFormatOptions(defPol);
        PCppParser parser = std::make_shared<CppParser>();
        const std::weak_ptr<Editor> weakEd = editor;
        parser->setOnGetFileStream([weakEd](const QString &file, QStringList &buffer, int &version) {
            auto e = weakEd.lock();
            if (!e || file != e->filename())
                return false;
            buffer = e->content();
            version = e->document()->contentVersion();
            return true;
        }, [](const QString &) { return 0; });
        editor->setCppParser(parser);
        editor->setAutoReparseEnabled(true);
        loadAndParseBaseline(editor.get(), parser.get(), {QStringLiteral("int a=1;")});
        editor->setCaretPos(QSynedit::CharPos{editor->lineText(0).size(), 0});
        editor->processCommand(QSynedit::EditCommand::LineBreak);
        QCOMPARE(editor->lineText(0), QStringLiteral("int a = 1;"));
        QTRY_VERIFY(!parser->parsing());
        editor->setAutoReparseEnabled(false);
        editor->setCppParser(nullptr);
        parser->stopParsing();
        parser->resetForReuse();
        parser->setOnGetFileStream(nullptr, nullptr);
    }

    // Action AutoIndent: Enter indents new line via CppIndenter but leaves inline spaces unchanged.
    pol.action = QSynedit::InputFormatAction::AutoIndent;
    mEditorSettings->setInputFormatOptions(pol);
    {
        auto editor = makePlainReformatEditor(mEditorSettings.get(), mCompletionSettings, mColorManager.get());
        editor->setInputFormatOptions(pol);
        editor->loadContent({QStringLiteral("void f(){"), QStringLiteral("int a=1;"), QStringLiteral("}")});
        editor->setAutoReparseEnabled(false);
        editor->setCaretPos(QSynedit::CharPos{editor->lineText(1).size(), 1});
        editor->processCommand(QSynedit::EditCommand::LineBreak);
        QCOMPARE(editor->lineText(1), QStringLiteral("int a=1;"));
        QCOMPARE(editor->lineCount(), 4);
    }

    // Action KeepUnchanged and unchecked onEnter trigger: no line formatting on Enter.
    for (int mode = 0; mode < 2; ++mode) {
        QSynedit::InputFormatOptions p2 = defPol;
        p2.action = (mode == 0) ? QSynedit::InputFormatAction::KeepUnchanged
                                : QSynedit::InputFormatAction::AutoFormat;
        p2.onEnter = (mode == 0);
        auto editor = makePlainReformatEditor(mEditorSettings.get(), mCompletionSettings, mColorManager.get());
        editor->setInputFormatOptions(p2);
        editor->loadContent({QStringLiteral("int a=1;"), QStringLiteral("int b=2;")});
        editor->setAutoReparseEnabled(false);
        editor->setCaretPos(QSynedit::CharPos{editor->lineText(0).size(), 0});
        editor->processCommand(QSynedit::EditCommand::LineBreak);
        QCOMPARE(editor->lineText(0), QStringLiteral("int a=1;"));
    }

    // Master autoIndent off: no auto format on Enter either.
    {
        auto editor = makePlainReformatEditor(mEditorSettings.get(), mCompletionSettings, mColorManager.get());
        editor->setInputFormatOptions(defPol);
        editor->setAutoIndent(false);
        editor->loadContent({QStringLiteral("int a=1;")});
        editor->setAutoReparseEnabled(false);
        editor->setCaretPos(QSynedit::CharPos{editor->lineText(0).size(), 0});
        editor->processCommand(QSynedit::EditCommand::LineBreak);
        QCOMPARE(editor->lineText(0), QStringLiteral("int a=1;"));
    }

    // Non-CPP syntaxer is not formatted by Enter.
    {
        auto editor = makePlainReformatEditor(mEditorSettings.get(), mCompletionSettings, mColorManager.get());
        editor->setInputFormatOptions(defPol);
        editor->setSyntaxer(std::make_shared<QSynedit::TextSyntaxer>());
        editor->setIndenter(QSynedit::PIndenter());
        editor->loadContent({QStringLiteral("int a=1;")});
        editor->setAutoReparseEnabled(false);
        editor->setCaretPos(QSynedit::CharPos{editor->lineText(0).size(), 0});
        editor->processCommand(QSynedit::EditCommand::LineBreak);
        QCOMPARE(editor->lineText(0), QStringLiteral("int a=1;"));
    }
}

void TestEditorManagerReparse::test_auto_format_on_paste_and_policy()
{
    QClipboard *clip = QGuiApplication::clipboard();
    QVERIFY(clip != nullptr);
    const QString oldClipText = clip->text();
    const bool oldAutoIndent = mEditorSettings->autoIndent();
    const QSynedit::InputFormatOptions oldPol = mEditorSettings->inputFormatOptions();
    auto restore = finally([&] {
        clip->setText(oldClipText);
        mEditorSettings->setAutoIndent(oldAutoIndent);
        mEditorSettings->setInputFormatOptions(oldPol);
    });
    Q_UNUSED(restore);

    mEditorSettings->setAutoIndent(true);
    QSynedit::InputFormatOptions pol = mEditorSettings->inputFormatOptions();
    pol.onPaste = true;
    pol.action = QSynedit::InputFormatAction::AutoFormat;

    const QStringList orig{QStringLiteral("void f(){"), QString(), QStringLiteral("}")};

    // Default AutoFormat paste: pasted lines are formatted, caret mapped into formatted span,
    // and one undo reverts both paste and format.
    {
        auto editor = makePlainReformatEditor(mEditorSettings.get(), mCompletionSettings, mColorManager.get());
        editor->setInputFormatOptions(pol);
        editor->loadContent(orig);
        editor->setIndentStyle(QSynedit::IndentStyleType::Spaces, 4);
        editor->setTabSize(4);
        editor->setAutoReparseEnabled(false);
        editor->setCaretPos(QSynedit::CharPos{0, 1});
        clip->setText(QStringLiteral("int x=1;\nint y=2;"));
        editor->pasteFromClipboard();

        QCOMPARE(editor->lineCount(), 4);
        QCOMPARE(editor->lineText(1), QStringLiteral("    int x = 1;"));
        QCOMPARE(editor->lineText(2), QStringLiteral("    int y = 2;"));
        QCOMPARE(editor->caretPos().line, 2);
        editor->undo();
        QCOMPARE(editor->content(), orig);
    }

    // KeepUnchanged, unchecked onPaste, and master autoIndent off -> verbatim paste.
    for (int mode = 0; mode < 3; ++mode) {
        QSynedit::InputFormatOptions p2 = pol;
        p2.action = (mode == 0) ? QSynedit::InputFormatAction::KeepUnchanged
                                : QSynedit::InputFormatAction::AutoFormat;
        p2.onPaste = (mode != 1);
        auto editor = makePlainReformatEditor(mEditorSettings.get(), mCompletionSettings, mColorManager.get());
        editor->setInputFormatOptions(p2);
        if (mode == 2)
            editor->setAutoIndent(false);
        editor->loadContent(orig);
        editor->setAutoReparseEnabled(false);
        editor->setCaretPos(QSynedit::CharPos{0, 1});
        clip->setText(QStringLiteral("int x=1;\nint y=2;"));
        editor->pasteFromClipboard();
        const QString joined = editor->content().join(QLatin1Char('\n'));
        QVERIFY2(joined.contains(QStringLiteral("int x=1;\nint y=2;")), qPrintable(joined));
    }
}

void TestEditorManagerReparse::test_multi_line_modified_auto_reparse_frequency()
{
    Editor editor;
    editor.setEditorSettings(mEditorSettings.get());
    editor.setCodeCompletionSettings(mCompletionSettings);
    editor.setColorManager(mColorManager.get());
    editor.setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor.setIndenter(std::make_shared<QSynedit::CppIndenter>());
    editor.applySettings();
    editor.setFilename("multi_line_flag.cpp");
    editor.setFileType(FileType::CppSource, false);
    PCppParser parser = makeEditorParser(&editor);
    editor.setCppParser(parser);
    loadAndParseBaseline(&editor, parser.get(), {"int a;", "int b;", "int c;"});

    QSignalSpy started(parser.get(), &CppParser::parseStarted);
    editor.processCommand(QSynedit::EditCommand::Input, QChar('x'));
    QThread::msleep(80);
    QCoreApplication::processEvents();
    QCOMPARE(started.count(), 0);

    editor.beginEditing();
    editor.replaceLine(0, "int m1;");
    editor.replaceLine(1, "int m2;");
    editor.endEditing();
    QTRY_COMPARE(started.count(), 1);
    QTRY_VERIFY(!parser->parsing());
    QThread::msleep(50);
    QCoreApplication::processEvents();
    QCOMPARE(started.count(), 1);

    editor.setSelBeginEnd(QSynedit::CharPos{0, 0}, QSynedit::CharPos{0, 2});
    editor.toggleComment();
    QTRY_COMPARE(started.count(), 2);
    QTRY_VERIFY(!parser->parsing());
    QThread::msleep(50);
    QCoreApplication::processEvents();
    QCOMPARE(started.count(), 2);

    editor.setAutoReparseEnabled(false);
    editor.beginEditing();
    editor.replaceLine(0, "int s1;");
    editor.replaceLine(1, "int s2;");
    editor.endEditing();
    editor.setCaretPos(QSynedit::CharPos{0, 2});
    QThread::msleep(60);
    QCoreApplication::processEvents();
    QCOMPARE(started.count(), 2);
    editor.setAutoReparseEnabled(true);
    editor.setCppParser(nullptr);
}

void TestEditorManagerReparse::test_trim_trailing_spaces_no_reparse()
{
    Editor editor;
    editor.setEditorSettings(mEditorSettings.get());
    editor.setCodeCompletionSettings(mCompletionSettings);
    editor.setColorManager(mColorManager.get());
    editor.setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor.setIndenter(std::make_shared<QSynedit::CppIndenter>());
    editor.applySettings();
    editor.setFilename("trim_spaces.cpp");
    editor.setFileType(FileType::CppSource, false);
    PCppParser parser = makeEditorParser(&editor);
    editor.setCppParser(parser);
    loadAndParseBaseline(&editor, parser.get(), {"int a;   ", "int b;   ", "int c;  "});

    QSignalSpy started(parser.get(), &CppParser::parseStarted);
    editor.trimTrailingSpaces();
    QThread::msleep(80);
    QCoreApplication::processEvents();
    QCOMPARE(started.count(), 0);
    QCOMPARE(editor.content(), QStringList({"int a;", "int b;", "int c;"}));
    QVERIFY(editor.autoReparseEnabled());
    editor.setCppParser(nullptr);
}

void TestEditorManagerReparse::test_begin_update_restores_saved_auto_reparse_states()
{
    PCppParser parserA = std::make_shared<CppParser>();
    PCppParser parserB = std::make_shared<CppParser>();
    Editor *first = addEditor("state-a.cpp", {"int a;"}, &mLeftTabs, parserA);
    Editor *second = addEditor("state-b.cpp", {"int b;"}, &mLeftTabs, parserB);
    first->setAutoReparseEnabled(false);

    mManager->beginUpdate();
    QVERIFY(!first->autoReparseEnabled());
    QVERIFY(!second->autoReparseEnabled());

    Editor *created = mManager->newEditor("created_in_batch.cpp", "UTF-8",
                                          FileType::CppSource, QString(), true, &mLeftTabs);
    QVERIFY(created);
    QVERIFY(!created->autoReparseEnabled());

    mManager->beginUpdate();
    mManager->endUpdate();
    QVERIFY(!second->autoReparseEnabled());
    QVERIFY(!created->autoReparseEnabled());

    mManager->endUpdate();
    QVERIFY(!first->autoReparseEnabled());
    QVERIFY(second->autoReparseEnabled());
    QVERIFY(created->autoReparseEnabled());
}

void TestEditorManagerReparse::test_new_editor_default_indent_style()
{
    using QSynedit::IndentStyleType;
    const IndentStyleType savedType = pSettings->editor().defaultIndentType();
    const int savedWidth = pSettings->editor().defaultIndentWidth();

    pSettings->editor().setDefaultIndentType(IndentStyleType::Spaces);
    pSettings->editor().setDefaultIndentWidth(3);
    Editor *newFileEditor = mManager->newEditor("indent_default_new_file.cpp", "UTF-8",
                                                FileType::CppSource, QString(), true, &mLeftTabs);
    QVERIFY(newFileEditor != nullptr);
    QCOMPARE(newFileEditor->indentType(), IndentStyleType::Spaces);
    QCOMPARE(newFileEditor->indentWidth(), 3);

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString diskPath = tmp.filePath("sp4.cpp");
    QVERIFY(writeTestSource(diskPath, {"void f() {", "    int a = 1;", "        a++;", "}"}));
    Editor *loadedEditor = mManager->newEditor(diskPath, "UTF-8",
                                               FileType::CppSource, QString(), false, &mLeftTabs);
    QVERIFY(loadedEditor != nullptr);
    QCOMPARE(loadedEditor->indentType(), IndentStyleType::Spaces);
    QCOMPARE(loadedEditor->indentWidth(), 4);
    QVERIFY(!loadedEditor->modified());

    pSettings->editor().setDefaultIndentType(IndentStyleType::Tab);
    pSettings->editor().setDefaultIndentWidth(4);
    Editor *tabDefaultEditor = mManager->newEditor("indent_tab_new_file.cpp", "UTF-8",
                                                   FileType::CppSource, QString(), true, &mLeftTabs);
    QVERIFY(tabDefaultEditor != nullptr);
    QCOMPARE(tabDefaultEditor->indentType(), IndentStyleType::Tab);

    pSettings->editor().setDefaultIndentType(savedType);
    pSettings->editor().setDefaultIndentWidth(savedWidth);
}

void TestEditorManagerReparse::test_new_editor_assigns_panel_shared_parser()
{
    pSettings->codeCompletion().setShareParser(true);
    Editor *left = mManager->newEditor("left_shared.cpp", "UTF-8",
                                       FileType::CppSource, QString(), true, &mLeftTabs);
    Editor *right = mManager->newEditor("right_shared.cpp", "UTF-8",
                                        FileType::CppSource, QString(), true, &mRightTabs);
    QVERIFY(left && left->parser());
    QVERIFY(right && right->parser());
    QCOMPARE(left->parser(), mManager->sharedParser(ParserLanguage::CPlusPlus, mManager->leftPageWidget()));
    QCOMPARE(right->parser(), mManager->sharedParser(ParserLanguage::CPlusPlus, mManager->rightPageWidget()));
    QVERIFY(left->parser() != right->parser());
}

void TestEditorManagerReparse::test_open_files_parses_only_final_editor_once()
{
    pSettings->codeCompletion().setShareParser(true);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString f1 = tmp.filePath("open1.cpp");
    const QString f2 = tmp.filePath("open2.cpp");
    const QString f3 = tmp.filePath("open3.cpp");
    QVERIFY(writeTestSource(f1, {"int open_f1_sym;"}));
    QVERIFY(writeTestSource(f2, {"int open_f2_sym;"}));
    QVERIFY(writeTestSource(f3, {"int open_f3_sym;"}));

    PCppParser shared = mManager->sharedParser(ParserLanguage::CPlusPlus, mManager->leftPageWidget());
    QSignalSpy started(shared.get(), &CppParser::parseStarted);

    mManager->openFiles({f1, f2, f3});

    QCOMPARE(mManager->pageCount(), 3);
    QCOMPARE(mLeftTabs.count(), 3);
    Editor *active = mManager->getEditor();
    QVERIFY(active);
    QCOMPARE(active->filename(), f3);
    QCOMPARE(mLeftTabs.currentWidget(), active);
    QTRY_COMPARE(started.count(), 1);
    QTRY_VERIFY(!shared->parsing());
    QCOMPARE(started.count(), 1);
    QVERIFY(shared->findStatement("open_f3_sym"));
    for (int i = 0; i < mManager->pageCount(); ++i)
        QVERIFY((*mManager)[i]->autoReparseEnabled());
}

void TestEditorManagerReparse::test_open_files_requests_layout_focus_and_parse_once()
{
    pSettings->codeCompletion().setShareParser(true);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QStringList files;
    for (int i = 1; i <= 3; ++i) {
        const QString f = tmp.filePath(QString("lay%1.cpp").arg(i));
        QStringList lines;
        for (int k = 0; k < 12; ++k)
            lines << QString("int lay%1_sym_%2;").arg(i).arg(k);
        QVERIFY(writeTestSource(f, lines));
        files.append(f);
    }

    mLeftTabs.resize(800, 600);
    mLeftTabs.show();
    QCoreApplication::processEvents();
    PCppParser shared = mManager->sharedParser(ParserLanguage::CPlusPlus, mManager->leftPageWidget());
    QSignalSpy started(shared.get(), &CppParser::parseStarted);

    QList<EditorOpenRequest> requests;
    for (int i = 0; i < 3; ++i) {
        EditorOpenRequest req;
        req.filename = files[i];
        req.applyLayout = true;
        req.caretY = i + 1;
        req.caretX = 3;
        req.wordWrap = (i == 1) ? 1 : 0;
        req.focused = (i == 1);
        requests.append(req);
    }

    mManager->openFiles(requests);

    QCOMPARE(mManager->pageCount(), 3);
    Editor *active = mManager->getEditor();
    QVERIFY(active);
    QCOMPARE(active->filename(), files[1]);
    QCOMPARE(mLeftTabs.currentWidget(), active);
    QTRY_COMPARE(started.count(), 1);
    QTRY_VERIFY(!shared->parsing());
    QThread::msleep(40);
    QCoreApplication::processEvents();
    QCOMPARE(started.count(), 1);
    QVERIFY(shared->findStatement("lay2_sym_0"));
    QVERIFY(!shared->findStatement("lay3_sym_0"));
    for (int i = 0; i < 3; ++i) {
        Editor *e = mManager->getOpenedEditor(files[i]);
        QVERIFY(e);
        QCOMPARE(e->caretLine(), i + 1);
        QCOMPARE(e->caretCh(), 3);
        QCOMPARE(e->wordWrap(), i == 1);
        QVERIFY(e->autoReparseEnabled());
    }
}

void TestEditorManagerReparse::test_open_files_requests_already_open_and_default_target()
{
    pSettings->codeCompletion().setShareParser(true);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString fa = tmp.filePath("ctx_a.cpp");
    const QString fb = tmp.filePath("ctx_b.cpp");
    QStringList linesA;
    QStringList linesB;
    for (int k = 0; k < 8; ++k) {
        linesA << QString("int ctx_a_sym_%1;").arg(k);
        linesB << QString("int ctx_b_sym_%1;").arg(k);
    }
    QVERIFY(writeTestSource(fa, linesA));
    QVERIFY(writeTestSource(fb, linesB));

    mLeftTabs.show();
    QCoreApplication::processEvents();
    PCppParser shared = mManager->sharedParser(ParserLanguage::CPlusPlus, mManager->leftPageWidget());
    QSignalSpy done(shared.get(), &CppParser::parseFinished);
    mManager->openFile(fa, true, FileType::None, QStringLiteral("ctx.cpp"));
    QTRY_COMPARE(done.count(), 1);
    QTRY_VERIFY(!shared->parsing());

    Editor *ea = mManager->getOpenedEditor(fa);
    QVERIFY(ea);
    QCOMPARE(ea->contextFile(), QStringLiteral("ctx.cpp"));
    const int oldCaretCh = ea->caretCh();

    EditorOpenRequest ra;
    ra.filename = fa;
    ra.contextFile = QStringLiteral("other_ctx.cpp");
    EditorOpenRequest rb;
    rb.filename = fb;
    rb.applyLayout = true;
    rb.caretY = 0;
    rb.caretX = 5;

    QSignalSpy started(shared.get(), &CppParser::parseStarted);
    mManager->openFiles(QList<EditorOpenRequest>{ra, rb});

    Editor *active = mManager->getEditor();
    QVERIFY(active);
    QCOMPARE(active->filename(), fb);
    QTRY_COMPARE(started.count(), 1);
    QTRY_VERIFY(!shared->parsing());
    QCOMPARE(started.count(), 1);
    QCOMPARE(ea->contextFile(), QStringLiteral("ctx.cpp"));
    QCOMPARE(ea->caretCh(), oldCaretCh);
    QVERIFY(shared->findStatement("ctx_b_sym_0"));
}

void TestEditorManagerReparse::test_open_files_requests_split_panels_readonly_and_parse_once()
{
    pSettings->codeCompletion().setShareParser(true);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QStringList files;
    const QStringList tags = {"l1", "l2", "r1", "r2"};
    for (const QString &tag : tags) {
        const QString f = tmp.filePath(tag + ".cpp");
        QStringList lines;
        for (int k = 0; k < 10; ++k)
            lines << QString("int sp_%1_sym_%2;").arg(tag).arg(k);
        QVERIFY(writeTestSource(f, lines));
        files.append(f);
    }

    mLeftTabs.resize(500, 600);
    mRightTabs.resize(500, 600);
    mLeftTabs.show();
    mRightTabs.show();
    QCoreApplication::processEvents();
    PCppParser leftShared = mManager->sharedParser(ParserLanguage::CPlusPlus, mManager->leftPageWidget());
    PCppParser rightShared = mManager->sharedParser(ParserLanguage::CPlusPlus, mManager->rightPageWidget());
    QVERIFY(leftShared != rightShared);
    QSignalSpy leftStarted(leftShared.get(), &CppParser::parseStarted);
    QSignalSpy rightStarted(rightShared.get(), &CppParser::parseStarted);

    QList<EditorOpenRequest> requests;
    for (int i = 0; i < 4; ++i) {
        EditorOpenRequest req;
        req.filename = files[i];
        req.page = i < 2 ? mManager->leftPageWidget() : mManager->rightPageWidget();
        req.encoding = "UTF-8";
        req.readOnly = (i == 2) ? 1 : 0;
        req.applyLayout = true;
        req.caretY = 2 + i;
        req.caretX = 2;
        req.wordWrap = (i == 0) ? 1 : 0;
        req.focused = (i == 3);
        requests.append(req);
    }

    mManager->openFiles(requests, true);

    QCOMPARE(mLeftTabs.count(), 2);
    QCOMPARE(mRightTabs.count(), 2);
    Editor *focused = mManager->getEditor();
    QVERIFY(focused);
    QCOMPARE(focused->filename(), files[3]);
    QCOMPARE(mRightTabs.currentWidget(), focused);
    Editor *leftCurrent = qobject_cast<Editor *>(mLeftTabs.currentWidget());
    QVERIFY(leftCurrent);
    QCOMPARE(leftCurrent->filename(), files[0]);

    QTRY_COMPARE(leftStarted.count(), 1);
    QTRY_COMPARE(rightStarted.count(), 1);
    QTRY_VERIFY(!leftShared->parsing());
    QTRY_VERIFY(!rightShared->parsing());
    QThread::msleep(50);
    QCoreApplication::processEvents();
    QCOMPARE(leftStarted.count(), 1);
    QCOMPARE(rightStarted.count(), 1);
    QVERIFY(leftShared->findStatement("sp_l1_sym_0"));
    QVERIFY(!leftShared->findStatement("sp_l2_sym_0"));
    QVERIFY(rightShared->findStatement("sp_r2_sym_0"));
    QVERIFY(!rightShared->findStatement("sp_r1_sym_0"));

    for (int i = 0; i < 4; ++i) {
        Editor *e = mManager->getOpenedEditor(files[i]);
        QVERIFY(e);
        QCOMPARE(e->readOnly(), i == 2);
        QCOMPARE(e->caretLine(), 2 + i);
        QCOMPARE(e->caretCh(), 2);
        QCOMPARE(e->wordWrap(), i == 0);
        QVERIFY(e->autoReparseEnabled());
    }
}

void TestEditorManagerReparse::test_open_file_activation_and_single_file_reparse_counts()
{
    pSettings->codeCompletion().setShareParser(true);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString fa = tmp.filePath("act_a.cpp");
    const QString fb = tmp.filePath("act_b.cpp");
    QVERIFY(writeTestSource(fa, {"int act_a_sym;"}));
    QVERIFY(writeTestSource(fb, {"int act_b_sym;"}));

    mLeftTabs.show();
    QCoreApplication::processEvents();

    PCppParser shared = mManager->sharedParser(ParserLanguage::CPlusPlus, mManager->leftPageWidget());
    QSignalSpy started(shared.get(), &CppParser::parseStarted);

    Editor *a = mManager->openFile(fa, true, FileType::None);
    QVERIFY(a);
    QTRY_COMPARE(started.count(), 1);
    QTRY_VERIFY(!shared->parsing());
    QCOMPARE(started.count(), 1);
    QVERIFY(shared->findStatement("act_a_sym"));

    mManager->openFile(fa, true, FileType::None);
    QThread::msleep(50);
    QCoreApplication::processEvents();
    QCOMPARE(started.count(), 1);

    Editor *b = mManager->openFile(fb, false, FileType::None);
    QVERIFY(b);
    QThread::msleep(50);
    QCoreApplication::processEvents();
    QCOMPARE(started.count(), 1);
    QCOMPARE(mLeftTabs.currentWidget(), a);

    mManager->openFile(fb, true, FileType::None);
    QTRY_COMPARE(started.count(), 2);
    QTRY_VERIFY(!shared->parsing());
    QCOMPARE(started.count(), 2);
    QVERIFY(shared->findStatement("act_b_sym"));
    QCOMPARE(mLeftTabs.currentWidget(), b);
}

void TestEditorManagerReparse::test_set_file_type_swaps_parser_via_manager_once()
{
    pSettings->codeCompletion().setShareParser(false);
    pSettings->codeCompletion().setEnabled(true);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = tmp.filePath("typeswitch.cpp");
    QVERIFY(writeTestSource(path, {"int ts_sym_0;", "int ts_sym_1;"}));

    mLeftTabs.show();
    QCoreApplication::processEvents();
    g_reconfiguredParsersForTest.clear();
    Editor *e = mManager->newEditor(path, "UTF-8", FileType::CppSource, QString(), true, &mLeftTabs);
    QVERIFY(e && e->parser());
    QCOMPARE(g_reconfiguredParsersForTest.size(), 1);
    QVERIFY(!e->parser()->sharedByFiles());

    e->setFileType(FileType::Text, true);
    QVERIFY(!e->parser());

    pSettings->codeCompletion().setShareParser(true);
    PCppParser pool = mManager->sharedParser(ParserLanguage::CPlusPlus, mManager->leftPageWidget());
    QSignalSpy started(pool.get(), &CppParser::parseStarted);
    e->setFileType(FileType::CppSource, true);
    QCOMPARE(e->parser(), pool);
    QTRY_COMPARE(started.count(), 1);
    QTRY_VERIFY(!pool->parsing());
    QThread::msleep(30);
    QCoreApplication::processEvents();
    QCOMPARE(started.count(), 1);
}

void TestEditorManagerReparse::test_update_parser_for_editor_only_on_change()
{
    pSettings->codeCompletion().setShareParser(true);
    pSettings->codeCompletion().setEnabled(true);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString fMain = tmp.filePath("uf_main.cpp");
    const QString fCtx = tmp.filePath("uf_ctx.cpp");
    QVERIFY(writeTestSource(fMain, {"int uf_main_sym;"}));
    QVERIFY(writeTestSource(fCtx, {"int uf_ctx_sym;"}));

    mLeftTabs.show();
    mRightTabs.show();
    QCoreApplication::processEvents();
    Editor *e = mManager->newEditor(fMain, "UTF-8", FileType::CppSource, QString(), true, &mLeftTabs);
    Editor *ctxE = mManager->newEditor(fCtx, "UTF-8", FileType::CppSource, QString(), true, &mRightTabs);
    QVERIFY(e && ctxE && e->parser() && ctxE->parser());
    PCppParser p0 = e->parser();
    PCppParser pCtx = ctxE->parser();
    QVERIFY(p0 != pCtx);
    QThread::msleep(60);
    QCoreApplication::processEvents();
    QTRY_VERIFY(!p0->parsing());
    QTRY_VERIFY(!pCtx->parsing());

    e->setContextFile(ctxE->filename(), false);
    QSignalSpy ctxStarted(pCtx.get(), &CppParser::parseStarted);
    QSignalSpy oldStarted(p0.get(), &CppParser::parseStarted);

    mManager->updateParserForEditor(e);
    QCOMPARE(e->parser(), pCtx);
    QTRY_COMPARE(ctxStarted.count(), 1);
    QTRY_VERIFY(!pCtx->parsing());
    QCOMPARE(oldStarted.count(), 0);

    mManager->updateParserForEditor(e);
    QThread::msleep(40);
    QCoreApplication::processEvents();
    QCOMPARE(ctxStarted.count(), 1);
}

void TestEditorManagerReparse::test_refresh_non_project_parsers_reset_and_show_reparse()
{
    pSettings->codeCompletion().setShareParser(false);
    pSettings->codeCompletion().setEnabled(true);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QStringList files;
    for (int i = 1; i <= 3; ++i) {
        const QString f = tmp.filePath(QString("nonproj%1.cpp").arg(i));
        QVERIFY(writeTestSource(f, {QString("int np_%1_sym;").arg(i)}));
        files.append(f);
    }

    mLeftTabs.resize(800, 600);
    mLeftTabs.show();
    QCoreApplication::processEvents();

    Editor *a = mManager->newEditor(files[0], "UTF-8", FileType::CppSource, QString(), true, &mLeftTabs);
    Editor *b = mManager->newEditor(files[1], "UTF-8", FileType::CppSource, QString(), true, &mLeftTabs);
    Editor *c = mManager->newEditor(files[2], "UTF-8", FileType::CppSource, QString(), true, &mLeftTabs);
    QVERIFY(a && b && c);
    mLeftTabs.setCurrentWidget(a);
    QCoreApplication::processEvents();
    QVERIFY(a->isVisible());
    QVERIFY(!b->isVisible() && !c->isVisible());
    QVERIFY(!a->inProject() && !b->inProject() && !c->inProject());

    PCppParser pa = a->parser();
    PCppParser pb = b->parser();
    PCppParser pc = c->parser();
    QVERIFY(pa && pb && pc && pa != pb && pb != pc);

    PCppParser poolShared = mManager->sharedParser(ParserLanguage::CPlusPlus, mManager->leftPageWidget());
    QSignalSpy sharedStarted(poolShared.get(), &CppParser::parseStarted);
    QSignalSpy aStarted(pa.get(), &CppParser::parseStarted);
    QSignalSpy bStarted(pb.get(), &CppParser::parseStarted);
    QSignalSpy cStarted(pc.get(), &CppParser::parseStarted);

    g_reconfiguredParsersForTest.clear();
    pSettings->codeCompletion().setShareParser(true);
    mManager->refreshNonProjectParsers();

    auto reconfigCount = [](CppParser *p) {
        int count = 0;
        for (CppParser *recorded : g_reconfiguredParsersForTest)
            if (recorded == p)
                ++count;
        return count;
    };
    QCOMPARE(reconfigCount(pa.get()), 1);
    QCOMPARE(reconfigCount(pb.get()), 1);
    QCOMPARE(reconfigCount(pc.get()), 1);
    QCOMPARE(reconfigCount(poolShared.get()), 1);
    QSet<CppParser *> uniqueReset;
    for (CppParser *recorded : g_reconfiguredParsersForTest)
        uniqueReset.insert(recorded);
    QCOMPARE(uniqueReset.size(), g_reconfiguredParsersForTest.size());

    QCOMPARE(a->parser(), poolShared);
    QCOMPARE(b->parser(), poolShared);
    QCOMPARE(c->parser(), poolShared);
    QCOMPARE(aStarted.count(), 0);
    QCOMPARE(bStarted.count(), 0);
    QCOMPARE(cStarted.count(), 0);
    QTRY_COMPARE(sharedStarted.count(), 1);
    QTRY_VERIFY(!poolShared->parsing());

    mLeftTabs.setCurrentWidget(b);
    QCoreApplication::processEvents();
    QTRY_COMPARE(sharedStarted.count(), 2);
    QTRY_VERIFY(!poolShared->parsing());
    QThread::msleep(40);
    QCoreApplication::processEvents();
    QCOMPARE(sharedStarted.count(), 2);

    QVERIFY(a->autoReparseEnabled() && b->autoReparseEnabled() && c->autoReparseEnabled());
}

void TestEditorManagerReparse::test_open_file_hidden_panel_parses_when_shown()
{
    pSettings->codeCompletion().setShareParser(true);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString fa = tmp.filePath("hidden_a.cpp");
    QVERIFY(writeTestSource(fa, {"int hidden_a_sym;"}));

    mLeftTabs.hide();
    PCppParser shared = mManager->sharedParser(ParserLanguage::CPlusPlus, mManager->leftPageWidget());
    QSignalSpy started(shared.get(), &CppParser::parseStarted);

    Editor *a = mManager->openFile(fa, true, FileType::None);
    QVERIFY(a);
    QThread::msleep(60);
    QCoreApplication::processEvents();
    QCOMPARE(started.count(), 0);

    mLeftTabs.show();
    QCoreApplication::processEvents();
    QTRY_COMPARE(started.count(), 1);
    QTRY_VERIFY(!shared->parsing());
    QCOMPARE(started.count(), 1);
    QVERIFY(shared->findStatement("hidden_a_sym"));
}

void TestEditorManagerReparse::test_refresh_analysis_respects_individual_toggles()
{
    const bool oldParseTodos = mEditorSettings->parseTodos();
    mEditorSettings->setParseTodos(true);

    Editor editor;
    editor.setEditorSettings(mEditorSettings.get());
    editor.setCodeCompletionSettings(mCompletionSettings);
    editor.setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor.setIndenter(std::make_shared<QSynedit::CppIndenter>());
    editor.applySettings();
    editor.setFilename("refresh_triple.cpp");
    PCppParser parser = std::make_shared<CppParser>();
    parser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{"int triple_value;"};
        return true;
    }, [](const QString &) { return 1; });
    editor.setCppParser(parser);

    QSignalSpy parseSpy(parser.get(), &CppParser::parseStarted);
    QSignalSpy syntaxSpy(&editor, &Editor::syntaxCheckRequested);
    QSignalSpy todoSpy(&editor, &Editor::parseTodoRequested);

    editor.refreshAnalysis();
    QTRY_COMPARE(parseSpy.count(), 1);
    QTRY_VERIFY(!parser->parsing());
    QCOMPARE(syntaxSpy.count(), 1);
    QCOMPARE(todoSpy.count(), 1);

    mEditorSettings->setParseTodos(false);
    editor.setReadOnly(true);
    parseSpy.clear();
    syntaxSpy.clear();
    todoSpy.clear();
    editor.refreshAnalysis();
    QTRY_COMPARE(parseSpy.count(), 1);
    QTRY_VERIFY(!parser->parsing());
    QCOMPARE(syntaxSpy.count(), 0);
    QCOMPARE(todoSpy.count(), 0);

    editor.setCppParser(nullptr);
    mEditorSettings->setParseTodos(oldParseTodos);
}
