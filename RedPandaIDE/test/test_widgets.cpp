/*
 * Copyright (C) 2026 Roy Qu (royqh1979@gmail.com)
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
#include "test_widgets.h"
#include "src/editor/cppexpressionextractor.h"
#include "src/symbolusagemanager.h"
#include "src/settings/dirsettings.h"
#include "src/settings/basesettings.h"

#include <QElapsedTimer>
#include <QJsonObject>
#include <QListView>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTextDocumentFragment>
#include <QTreeView>
#include "test_parser_utils.h"
#include "src/colorscheme.h"
#include "src/refactor/cpprefactor.h"
#include "src/editor/editor.h"
#include "src/editormanager.h"
#include "src/mainwindow.h"
#include "src/project.h"
#include "src/settings.h"
#include "src/settingsdialog/editorcolorschemewidget.h"
#include "src/settingsdialog/codeformatterwidget.h"
#include "src/settingsdialog/autoformatwidget.h"
#include <QPlainTextEdit>
#include <QClipboard>
#include <QGuiApplication>
#include "src/settings/codeformattersettings.h"
#include "src/settings/editorsettings.h"
#include "src/utils.h"
#include <QCheckBox>
#include <QComboBox>
#include <QTabWidget>
#include <QGroupBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QSettings>
#include <QSpinBox>
#include "src/widgets/classbrowser.h"
#include "src/widgets/codecompletionpopup.h"
#include "src/widgets/linenumbertexteditor.h"
#include "src/widgets/functiontooltipwidget.h"
#include "src/widgets/searchresultview.h"
#include <qsynedit/formatter/cppindenter.h>
#include <qsynedit/syntaxer/cpp.h>

IconsManager *MainWindow::iconsManager() const
{
    return nullptr;
}

void MainWindow::updateEditorColorSchemes()
{
}

void MainWindow::updateEditorSettings()
{
}

std::shared_ptr<Project> MainWindow::project()
{
    return nullptr;
}

EditorManager *MainWindow::editorManager() const
{
    return nullptr;
}

bool MainWindow::isClosingAll() const
{
    return false;
}

bool MainWindow::isQuitting() const
{
    return false;
}

bool MainWindow::closingProject() const
{
    return false;
}

void MainWindow::onTodoParseStarted()
{
}

void MainWindow::onTodoParsingFile(const QString &)
{
}

void MainWindow::onTodoFound(const QString &, int, int, const QString &)
{
}

void MainWindow::onTodoParseFinished()
{
}

SearchResultModel *MainWindow::searchResultModel()
{
    return nullptr;
}

QList<PProjectUnit> Project::unitList()
{
    return {};
}

bool Project::inProject(const QString &) const
{
    return false;
}

ProjectOptions &Project::options()
{
    static ProjectOptions options;
    return options;
}

bool EditorManager::getContentFromOpenedEditor(const QString &, QStringList &, int &version) const
{
    version = 0;
    return false;
}

Editor *EditorManager::getOpenedEditor(const QString &) const
{
    return nullptr;
}

PSearchResults SearchResultModel::addSearchResults(const QString &, const QString &,
                                                   SearchFileScope)
{
    return {};
}

void SearchResultModel::addResultToSearchResults(PSearchResults, PSearchResultTreeItem)
{
}

const QString &ProjectUnit::fileName() const
{
    static const QString empty;
    return empty;
}

const QByteArray &ProjectUnit::encoding() const
{
    static const QByteArray empty;
    return empty;
}

namespace {
QSet<QString> completionNames(CodeCompletionPopup &popup, const QString &typeName,
                              const QString &fileName,
                              CodeCompletionType type = CodeCompletionType::Normal,
                              const QString &preWord = {}, const QString &searchText = {},
                              const QSet<QString> &customKeywords = {}, int line = 0,
                              const QString &memberOperator = ".",
                              const QStringList &memberExpression = {"a"})
{
    popup.setShowEditorCaretFunc([] {});
    popup.setKeypressedCallback([](QKeyEvent *) { return false; });
    popup.setCurrentScope(popup.parser()->findScopeStatement(fileName, line, 0));
    if (type == CodeCompletionType::Normal || type == CodeCompletionType::Namespaces) {
        if (typeName.isEmpty()) {
            popup.prepareSearch(preWord, {}, "", {searchText}, fileName, line, type, customKeywords);
        } else {
            popup.prepareSearch(preWord, {typeName}, memberOperator, memberExpression,
                                fileName, line, type, customKeywords);
        }
    } else {
        popup.prepareSearch(preWord, {}, "", {typeName}, fileName, line, type, customKeywords);
    }
    popup.search(searchText, false, "default");
    QListView *view = popup.findChild<QListView *>();
    if (!view)
        return {};
    CodeCompletionListModel *model = qobject_cast<CodeCompletionListModel *>(view->model());
    if (!model)
        return {};
    QSet<QString> result;
    for (int i = 0; i < model->rowCount({}); ++i) {
        PStatement statement = model->statement(model->index(i, 0));
        if (statement)
            result.insert(statement->command);
    }
    return result;
}

QModelIndex findNode(QAbstractItemModel &model, const QModelIndex &parent,
                     const QString &command)
{
    for (int i = 0; i < model.rowCount(parent); ++i) {
        QModelIndex index = model.index(i, 0, parent);
        ClassBrowserNode *node = static_cast<ClassBrowserNode *>(index.internalPointer());
        if (node && node->statement && node->statement->command == command)
            return index;
    }
    return {};
}

QStringList childCommandList(QAbstractItemModel &model, const QModelIndex &parent)
{
    QStringList result;
    for (int i = 0; i < model.rowCount(parent); ++i) {
        ClassBrowserNode *node = static_cast<ClassBrowserNode *>(
                    model.index(i, 0, parent).internalPointer());
        if (node && node->statement)
            result.append(node->statement->command);
    }
    return result;
}

QSet<QString> childCommands(QAbstractItemModel &model, const QModelIndex &parent)
{
    const QStringList commands = childCommandList(model, parent);
    return QSet<QString>(commands.begin(), commands.end());
}
}

TestWidgets::TestWidgets(QObject *parent) : QObject(parent)
{
}

TestWidgets::~TestWidgets() = default;

void TestWidgets::initTestCase()
{
    mSettings = std::make_unique<Settings>("test-widgets.ini");
    pSettings = mSettings.get();
    pSettings->dirs().load();
    pSettings->ui().load();
    pSettings->editor().load();
    pSettings->codeCompletion().load();
    mColorManager = std::make_unique<ColorManager>(&pSettings->dirs());
}

void TestWidgets::cleanupTestCase()
{
    mColorManager.reset();
    mSettings.reset();
    pSettings = nullptr;
}

void TestWidgets::init()
{
    mMainFile = "/tmp/widgets.cpp";
    mMainContent = QStringList{
        "struct Base {",
        "  Base();",
        "  int publicValue;",
        "  virtual void action();",
        "  void action(int);",
        "protected:",
        "  int protectedValue;",
        "private:",
        "  int privateValue;",
        "};",
        "class Derived : Base { public: void action() override; };",
        "struct PublicDerived : Base {};",
        "Derived d;",
        "PublicDerived p;",
        "class Foo {",
        "public:",
        "  Foo();",
        "};",
        "Foo::Foo() {}",
        "int declaredOnly();",
        "int definedFunction() { return 1; }",
        "namespace TestNamespace { int value; }",
        "#define TEST_MACRO 1",
        "int operator\"\"_test(const char*, unsigned long);",
        "void labelFunction() { retry: ; }",
        "void notLabels() { bool flag = true; flag ? retry : retry; "
        "switch (flag) { case true: break; default: break; } }"
    };
    mParser = std::make_shared<CppParser>();
    mParser->setOnGetFileStream([this](const QString &, QStringList &buffer, int &) {
        buffer = mMainContent;
        return true;
    }, [](const QString &) { return 1; });
    mParser->addProjectFile(mMainFile);
    parseFileBlockingForTest(mParser, mMainFile, "");
}

namespace {
std::unique_ptr<Editor> makeBlankTestEditor(EditorSettings *ed, CodeCompletionSettings *cc,
                                            ColorManager *cm)
{
    auto editor = std::make_unique<Editor>();
    editor->setEditorSettings(ed);
    editor->setCodeCompletionSettings(cc);
    editor->setColorManager(cm);
    editor->setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor->setIndenter(std::make_shared<QSynedit::CppIndenter>());
    editor->applySettings();
    editor->setFileType(FileType::CppSource, false);
    editor->setIndentStyle(QSynedit::IndentStyleType::Spaces, 4);
    editor->setTabSize(4);
    editor->setAutoReparseEnabled(false);
    return editor;
}
}

void TestWidgets::test_enter_auto_format_ignores_blank_line_options()
{
    const CodeFormat::FormatOptions oldFmt = pSettings->codeFormatter().formatOptions();
    auto restore = finally([&] {
        pSettings->codeFormatter().setFormatOptions(oldFmt);
    });
    Q_UNUSED(restore);

    // Aggressive Allman (preserveBraces=false) + compress all blanks + Remove all category gaps:
    // Enter line auto-format must ignore ALL of these.
    CodeFormat::FormatOptions opt = CodeFormat::FormatOptions::presetAllman();
    opt.indentFromEditor = true;
    opt.compressBlankLines = true;
    opt.maxBlankLines = 1;
    opt.afterDefBlank.fill(CodeFormat::AfterDefBlankMode::Remove);
    pSettings->codeFormatter().setFormatOptions(opt);

    auto editor = makeBlankTestEditor(&pSettings->editor(), &pSettings->codeCompletion(), mColorManager.get());
    const QStringList orig{QStringLiteral("void f(){"), QString(), QString(), QString(),
                           QStringLiteral("    int a=1;"), QStringLiteral("int nextLine=2;"),
                           QStringLiteral("}")};
    editor->loadContent(orig);
    editor->setIndentStyle(QSynedit::IndentStyleType::Spaces, 4);
    editor->setTabSize(4);
    editor->setAutoReparseEnabled(false);
    editor->setCaretPos(QSynedit::CharPos{editor->lineText(4).size(), 4});
    editor->processCommand(QSynedit::EditCommand::LineBreak);

    QCOMPARE(editor->lineCount(), orig.size() + 1);
    QCOMPARE(editor->lineText(4), QStringLiteral("    int a = 1;"));
    QStringList rest = editor->content();
    rest.removeAt(5); // skip the new line created by Enter itself
    const QStringList expectedOrig{QStringLiteral("void f(){"), QString(), QString(), QString(),
                                   QStringLiteral("    int a = 1;"), QStringLiteral("int nextLine=2;"),
                                   QStringLiteral("}")};
    QCOMPARE(rest, expectedOrig); // all 3 blank lines above preserved, all other lines exact

    // Now all categories Ensure (try to add blank lines after function): Enter still adds none.
    opt.afterDefBlank.fill(CodeFormat::AfterDefBlankMode::Ensure);
    pSettings->codeFormatter().setFormatOptions(opt);
    const QStringList orig2{QStringLiteral("void g(){"), QStringLiteral("}"), QStringLiteral("int after=0;")};
    editor->loadContent(orig2);
    editor->setAutoReparseEnabled(false);
    editor->setCaretPos(QSynedit::CharPos{editor->lineText(1).size(), 1});
    editor->processCommand(QSynedit::EditCommand::LineBreak);
    QCOMPARE(editor->lineCount(), 4);
    QStringList rest2 = editor->content();
    rest2.removeAt(2); // skip the Enter-created line (new caret line index 2)
    QCOMPARE(rest2, orig2);
}

void TestWidgets::test_paste_applies_blank_line_options_and_undo()
{
    QClipboard *clip = QGuiApplication::clipboard();
    QVERIFY(clip != nullptr);
    const QString oldClip = clip->text();
    const CodeFormat::FormatOptions oldFmt = pSettings->codeFormatter().formatOptions();
    auto restore = finally([&] {
        clip->setText(oldClip);
        pSettings->codeFormatter().setFormatOptions(oldFmt);
    });
    Q_UNUSED(restore);

    // Ensure triggers paste's AutoFormat path in QSynEdit (action = AutoFormat, onPaste = true).
    QSynedit::InputFormatOptions pol = pSettings->editor().inputFormatOptions();
    pol.onPaste = true;
    pol.pasteAction = QSynedit::InputFormatAction::AutoFormat;
    const bool oldMaster = pSettings->editor().autoIndent();
    pSettings->editor().setAutoIndent(true);
    pSettings->editor().setInputFormatOptions(pol);
    auto restorePol = finally([&] {
        pSettings->editor().setAutoIndent(oldMaster);
        pSettings->editor().setInputFormatOptions(pol);
    });
    Q_UNUSED(restorePol);

    CodeFormat::FormatOptions opt = CodeFormat::FormatOptions::defaults();
    opt.indentFromEditor = true;
    opt.compressBlankLines = true;
    opt.maxBlankLines = 1;
    opt.afterDefBlank.fill(CodeFormat::AfterDefBlankMode::Keep);
    opt.afterDefBlank[size_t(CodeFormat::DefBlankCategory::Function)] = CodeFormat::AfterDefBlankMode::Ensure;
    pSettings->codeFormatter().setFormatOptions(opt);

    auto editor = makeBlankTestEditor(&pSettings->editor(), &pSettings->codeCompletion(), mColorManager.get());
    editor->loadContent(QStringList{QString()});
    editor->setCaretPos(QSynedit::CharPos{0, 0});
    editor->setAutoReparseEnabled(false);

    // f1, f2 functions adjacent (Ensure adds blank), variables a and b separated by 3 blanks (cap to 1).
    clip->setText(QStringLiteral("int f1(){return 1;}\nint f2(){return 2;}\nint a=1;\n\n\n\nint b=2;"));
    editor->pasteFromClipboard();

    const QStringList out = editor->content();
    const QString joined = out.join(QLatin1Char('\n'));
    QVERIFY2(!joined.contains(QStringLiteral("int a=1;")), qPrintable(joined));
    QVERIFY2(joined.contains(QStringLiteral("int a = 1;")), qPrintable(joined));
    QVERIFY2(joined.contains(QStringLiteral("int b = 2;")), qPrintable(joined));

    // Count empty-only lines: expect exactly 3 (after f1, after f2, between a and b), no double empty lines.
    int emptyCount = 0;
    for (int i = 0; i < out.size(); ++i) {
        if (out[i].trimmed().isEmpty()) {
            ++emptyCount;
            if (i + 1 < out.size())
                QVERIFY2(!out[i + 1].trimmed().isEmpty(), qPrintable(joined));
        }
    }
    QCOMPARE(emptyCount, 3);

    // One undo reverts paste + formatting together.
    editor->undo();
    QCOMPARE(editor->content(), QStringList{QString()});
}

void TestWidgets::test_blank_lines_settings_and_widget()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString iniPath = tmp.filePath("fmt_blank.ini");
    {
        SettingsPersistor p1(iniPath);
        CodeFormatterSettings s1(&p1);
        s1.load();
        QVERIFY(!s1.formatOptions().compressBlankLines);
        QCOMPARE(s1.formatOptions().maxBlankLines, 1);
        for (int i = 0; i < int(CodeFormat::DefBlankCategory::Count); ++i)
            QCOMPARE(int(s1.formatOptions().afterDefBlank[size_t(i)]), int(CodeFormat::AfterDefBlankMode::Keep));

        CodeFormat::FormatOptions opt = s1.formatOptions();
        opt.compressBlankLines = true;
        opt.maxBlankLines = 3;
        for (int i = 0; i < int(CodeFormat::DefBlankCategory::Count); ++i)
            opt.afterDefBlank[size_t(i)] = static_cast<CodeFormat::AfterDefBlankMode>((i % 3));
        s1.setFormatOptions(opt);
        s1.save();
    }
    {
        SettingsPersistor p2(iniPath);
        CodeFormatterSettings s2(&p2);
        s2.load();
        const CodeFormat::FormatOptions got = s2.formatOptions();
        QVERIFY(got.compressBlankLines);
        QCOMPARE(got.maxBlankLines, 3);
        for (int i = 0; i < int(CodeFormat::DefBlankCategory::Count); ++i)
            QCOMPARE(int(got.afterDefBlank[size_t(i)]), i % 3);
    }

    const CodeFormat::FormatOptions oldFmt = pSettings->codeFormatter().formatOptions();
    auto restore = finally([&] {
        pSettings->codeFormatter().setFormatOptions(oldFmt);
        pSettings->codeFormatter().save();
    });
    Q_UNUSED(restore);

    CodeFormat::FormatOptions start = oldFmt;
    start.compressBlankLines = false;
    start.afterDefBlank.fill(CodeFormat::AfterDefBlankMode::Keep);
    pSettings->codeFormatter().setFormatOptions(start);

    CodeFormatterWidget w(mColorManager.get(), QStringLiteral("General"),
                          QStringLiteral("Code Formatter"), nullptr);
    w.load();
    auto *tabs = w.findChild<QTabWidget *>(QStringLiteral("tabWidget"));
    QVERIFY(tabs && tabs->count() == 4);
    tabs->setCurrentIndex(3);
    auto *chk = w.findChild<QCheckBox *>(QStringLiteral("chkCompressBlankLines"));
    auto *spin = w.findChild<QSpinBox *>(QStringLiteral("spinMaxBlankLines"));
    auto *demo = w.findChild<Editor *>(QStringLiteral("editDemo"));
    auto *grpAfter = w.findChild<QGroupBox *>(QStringLiteral("grpAfterDefs"));
    QVERIFY(chk && spin && demo && grpAfter);
    const QList<QComboBox *> combos = grpAfter->findChildren<QComboBox *>();
    QCOMPARE(combos.size(), int(CodeFormat::DefBlankCategory::Count));
    QVERIFY(demo->readOnly());
    QVERIFY(demo->syntaxer() && demo->syntaxer()->language() == QSynedit::ProgrammingLanguage::CPP);

    QVERIFY(!chk->isChecked());
    QVERIFY(!spin->isEnabled());
    chk->setChecked(true);
    QVERIFY(spin->isEnabled());
    spin->setValue(2);
    for (int i = 0; i < combos.size(); ++i)
        combos[i]->setCurrentIndex(combos[i]->findData(i % 3));
    w.save();

    const CodeFormat::FormatOptions saved = pSettings->codeFormatter().formatOptions();
    QVERIFY(saved.compressBlankLines);
    QCOMPARE(saved.maxBlankLines, 2);
    for (int i = 0; i < int(CodeFormat::DefBlankCategory::Count); ++i)
        QCOMPARE(int(saved.afterDefBlank[size_t(i)]), i % 3);

    QSettings ini(QStringLiteral("test-widgets.ini"), QSettings::IniFormat);
    QVERIFY(ini.value(QStringLiteral("CodeFormatter/format_compress_blank_lines")).toBool());
    QCOMPARE(ini.value(QStringLiteral("CodeFormatter/format_max_blank_lines")).toInt(), 2);
    QCOMPARE(ini.value(QStringLiteral("CodeFormatter/format_after_blank_type")).toInt(), 1);

    for (int i = 0; i < combos.size(); ++i)
        combos[i]->setCurrentIndex(combos[i]->findData(int(CodeFormat::AfterDefBlankMode::Keep)));
    spin->setValue(1);
    QTest::qWait(300);
    const QString preview = demo->content().join(QLatin1Char('\n'));
    QVERIFY(!preview.isEmpty());
    QVERIFY2(!preview.contains(QStringLiteral("\n\n\n")), qPrintable(preview));
}


void TestWidgets::test_formatter_option_pages_coverage()
{
    const CodeFormat::FormatOptions oldFmt = pSettings->codeFormatter().formatOptions();
    const QSynedit::IndentStyleType oldDefType = pSettings->editor().defaultIndentType();
    const int oldDefWidth = pSettings->editor().defaultIndentWidth();
    auto restore = finally([&] {
        pSettings->codeFormatter().setFormatOptions(oldFmt);
        pSettings->codeFormatter().save();
        pSettings->editor().setDefaultIndentType(oldDefType);
        pSettings->editor().setDefaultIndentWidth(oldDefWidth);
        pSettings->editor().save();
    });
    Q_UNUSED(restore);

    CodeFormat::FormatOptions base = CodeFormat::FormatOptions::defaults();
    pSettings->codeFormatter().setFormatOptions(base);
    pSettings->editor().setDefaultIndentType(QSynedit::IndentStyleType::Spaces);
    pSettings->editor().setDefaultIndentWidth(4);

    CodeFormatterWidget w(mColorManager.get(), QStringLiteral("General"),
                          QStringLiteral("Code Formatter"), nullptr);
    w.load();

    // Single shared syntax-highlighted preview and a top preset row above four tabs.
    const QList<Editor *> demos = w.findChildren<Editor *>();
    QCOMPARE(demos.size(), 1);
    QVERIFY(demos.at(0)->readOnly());
    QVERIFY(demos.at(0)->syntaxer() && demos.at(0)->syntaxer()->language() == QSynedit::ProgrammingLanguage::CPP);
    QVERIFY(!demos.at(0)->content().isEmpty());
    auto *tabs = w.findChild<QTabWidget *>(QStringLiteral("tabWidget"));
    QVERIFY(tabs && tabs->count() == 4);
    QFormLayout *presetForm = w.findChild<QFormLayout *>(QStringLiteral("formPreset"));
    QVERIFY(presetForm != nullptr);
    auto *row0Label = qobject_cast<QLabel *>(presetForm->itemAt(0, QFormLayout::LabelRole)->widget());
    QVERIFY(row0Label && row0Label->text() == QStringLiteral("Style preset"));

    auto *presetCombo = w.findChild<QComboBox *>(QStringLiteral("cbPreset"));
    auto *ptrCombo = w.findChild<QComboBox *>(QStringLiteral("cbPointerAlign"));
    auto *inParenCombo = w.findChild<QComboBox *>(QStringLiteral("cbSpaceInsideParens"));
    auto *initBraceCombo = w.findChild<QComboBox *>(QStringLiteral("cbSpaceBeforeInitBrace"));
    auto *binOpCombo = w.findChild<QComboBox *>(QStringLiteral("cbSpaceAroundBinaryOps"));
    auto *commaCombo = w.findChild<QComboBox *>(QStringLiteral("cbSpaceAfterComma"));
    auto *reflowCombo = w.findChild<QComboBox *>(QStringLiteral("cbReflowMode"));
    auto *colSpin = w.findChild<QSpinBox *>(QStringLiteral("spinColumnLimit"));
    auto *parserCheck = w.findChild<QCheckBox *>(QStringLiteral("chkUseParserSemantics"));
    QVERIFY(presetCombo && ptrCombo && inParenCombo && initBraceCombo && binOpCombo
            && commaCombo && reflowCombo && colSpin && parserCheck);

    // Non-style option (parser semantic hints) must NOT turn preset into Custom.
    parserCheck->setChecked(false);
    QCOMPARE(presetCombo->currentData().toString(), QStringLiteral("Red Panda"));

    // Style option edits mark preset Custom immediately.
    ptrCombo->setCurrentIndex(2); // RightStar int *p
    QCOMPARE(presetCombo->currentData().toString(), QStringLiteral("Custom"));
    inParenCombo->setCurrentIndex(inParenCombo->findData(int(CodeFormat::SpaceMode::Space)));
    initBraceCombo->setCurrentIndex(initBraceCombo->findData(int(CodeFormat::SpaceMode::Space)));
    binOpCombo->setCurrentIndex(binOpCombo->findData(int(CodeFormat::SpaceMode::Keep)));
    commaCombo->setCurrentIndex(commaCombo->findData(int(CodeFormat::SpaceMode::NoSpace)));
    reflowCombo->setCurrentIndex(reflowCombo->findData(int(CodeFormat::ReflowMode::ReflowToColumnLimit)));
    QVERIFY(colSpin->isEnabled());
    colSpin->setValue(77);
    w.save();

    CodeFormat::FormatOptions got = pSettings->codeFormatter().formatOptions();
    QCOMPARE(got.pointerAlignment, CodeFormat::PointerAlign::RightStar);
    QCOMPARE(got.spaceInsideParens, CodeFormat::SpaceMode::Space);
    QCOMPARE(got.spaceBeforeInitListBrace, CodeFormat::SpaceMode::Space);
    QCOMPARE(got.spaceAroundBinaryOps, CodeFormat::SpaceMode::Keep);
    QCOMPARE(got.spaceAfterComma, CodeFormat::SpaceMode::NoSpace);
    QCOMPARE(got.reflowMode, CodeFormat::ReflowMode::ReflowToColumnLimit);
    QCOMPARE(got.columnLimit, 77);
    QVERIFY(!got.useParserSemantics);
    QCOMPARE(got.presetName, QStringLiteral("Custom"));

    // Selecting a preset immediately updates ALL tabs' widgets in memory before any save,
    // and switching tabs does not reload/clobber that state.
    presetCombo->setCurrentIndex(presetCombo->findText(QStringLiteral("Allman")));
    QVERIFY(!w.findChild<QCheckBox *>(QStringLiteral("chkPreserveBraces"))->isChecked());
    auto *typeWrap = w.findChild<QComboBox *>(QStringLiteral("cbWrapType"));
    auto *nsWrap = w.findChild<QComboBox *>(QStringLiteral("cbWrapNamespace"));
    QVERIFY(typeWrap && nsWrap);
    QCOMPARE(typeWrap->currentData().toInt(), int(CodeFormat::BraceWrap::Break));
    QCOMPARE(w.findChild<QCheckBox *>(QStringLiteral("chkIndentClasses"))->isChecked(), true);

    tabs->setCurrentIndex(1);
    tabs->setCurrentIndex(2);
    tabs->setCurrentIndex(0);
    QCOMPARE(typeWrap->currentData().toInt(), int(CodeFormat::BraceWrap::Break));
    QCOMPARE(presetCombo->currentData().toString(), QStringLiteral("Allman"));

    w.save();
    got = pSettings->codeFormatter().formatOptions();
    QCOMPARE(got.presetName, QStringLiteral("Allman"));
    QCOMPARE(got.braceWrap.function, CodeFormat::BraceWrap::Break);
    QVERIFY(!got.preserveBraces);
    QVERIFY(!got.useParserSemantics); // preserved by preset
    QCOMPARE(got.spaceInsideParens, CodeFormat::SpaceMode::NoSpace); // preset reset to preset value

    // Follow-document-indent checkbox belongs to Editor > Auto Format, not this page.
    QVERIFY(w.findChild<QCheckBox *>(QStringLiteral("chkIndentFromEditor")) == nullptr);
    // Label for Tabs/Spaces width must not call it "Default".
    const QStringList labelTexts = [&]() {
        QStringList out;
        const QList<QLabel *> labels = w.findChildren<QLabel *>();
        for (QLabel *l : labels)
            out.append(l->text());
        return out;
    }();
    QVERIFY(labelTexts.contains(QStringLiteral("Indent style")));
    for (const QString &t : labelTexts)
        QVERIFY(!t.contains(QStringLiteral("Default indent")));

    // Preset preserves loaded indentFromEditor (managed in Auto Format page) and blank-line rules.
    CodeFormat::FormatOptions llvmBase = pSettings->codeFormatter().formatOptions();
    llvmBase.indentFromEditor = false;
    llvmBase.compressBlankLines = true;
    llvmBase.maxBlankLines = 3;
    pSettings->codeFormatter().setFormatOptions(llvmBase);
    w.load();
    QVERIFY(w.findChild<QCheckBox *>(QStringLiteral("chkCompressBlankLines"))->isChecked());
    presetCombo->setCurrentIndex(presetCombo->findText(QStringLiteral("LLVM")));
    QCOMPARE(ptrCombo->currentData().toInt(), int(CodeFormat::PointerAlign::RightStar));
    QCOMPARE(w.findChild<QCheckBox *>(QStringLiteral("chkIndentSwitchCase"))->isChecked(), false);
    QCOMPARE(w.findChild<QCheckBox *>(QStringLiteral("chkIndentNamespaces"))->isChecked(), false);
    QCOMPARE(w.findChild<QCheckBox *>(QStringLiteral("chkCompressBlankLines"))->isChecked(), true);
    QCOMPARE(w.findChild<QSpinBox *>(QStringLiteral("spinMaxBlankLines"))->value(), 3);
    w.save();
    QVERIFY(!pSettings->codeFormatter().formatOptions().indentFromEditor);

    // Mixed (class != enum) shows sentinel; editing a non-wrap Braces field keeps Mixed untouched
    // and marks preset Custom; picking explicit Attach/Break unifies class_ and enum_.
    CodeFormat::FormatOptions mixOpt = pSettings->codeFormatter().formatOptions();
    mixOpt.braceWrap.class_ = CodeFormat::BraceWrap::Attach;
    mixOpt.braceWrap.enum_ = CodeFormat::BraceWrap::Break;
    mixOpt.braceWrap.namespace_ = CodeFormat::BraceWrap::Attach;
    mixOpt.braceWrap.function = CodeFormat::BraceWrap::Break;
    pSettings->codeFormatter().setFormatOptions(mixOpt);
    w.load();
    QCOMPARE(typeWrap->currentData().toInt(), -1);
    auto *shortFnCombo = w.findChild<QComboBox *>(QStringLiteral("cbShortFunctionRule"));
    QVERIFY(shortFnCombo != nullptr);
    const int oldFnRule = shortFnCombo->currentData().toInt();
    shortFnCombo->setCurrentIndex(oldFnRule == 0 ? 2 : 0);
    QCOMPARE(presetCombo->currentData().toString(), QStringLiteral("Custom"));
    w.save();
    got = pSettings->codeFormatter().formatOptions();
    QCOMPARE(got.braceWrap.class_, CodeFormat::BraceWrap::Attach);
    QCOMPARE(got.braceWrap.enum_, CodeFormat::BraceWrap::Break);
    QCOMPARE(int(got.shortFunctionRule), shortFnCombo->currentData().toInt());

    typeWrap->setCurrentIndex(typeWrap->findData(int(CodeFormat::BraceWrap::Break)));
    nsWrap->setCurrentIndex(nsWrap->findData(int(CodeFormat::BraceWrap::Break)));
    w.save();
    got = pSettings->codeFormatter().formatOptions();
    QCOMPARE(got.braceWrap.class_, CodeFormat::BraceWrap::Break);
    QCOMPARE(got.braceWrap.enum_, CodeFormat::BraceWrap::Break);
    QCOMPARE(got.braceWrap.namespace_, CodeFormat::BraceWrap::Break);

    // Indentation tab edits save atomically with shared indent and leave Braces/indentFromEditor intact.
    w.findChild<QCheckBox *>(QStringLiteral("chkUseTabs"))->setChecked(false);
    w.findChild<QSpinBox *>(QStringLiteral("spinIndentWidth"))->setValue(3);
    w.findChild<QCheckBox *>(QStringLiteral("chkIndentNamespaces"))->setChecked(true);
    w.findChild<QCheckBox *>(QStringLiteral("chkIndentClasses"))->setChecked(false);
    w.findChild<QCheckBox *>(QStringLiteral("chkIndentSwitchCase"))->setChecked(false);
    w.findChild<QComboBox *>(QStringLiteral("cbIndentPreprocessor"))->setCurrentIndex(
            w.findChild<QComboBox *>(QStringLiteral("cbIndentPreprocessor"))->findData(int(CodeFormat::PreprocessorIndentMode::BeforeHash)));
    w.findChild<QSpinBox *>(QStringLiteral("spinAccessModifierIndent"))->setValue(4);
    w.findChild<QComboBox *>(QStringLiteral("cbSpaceInsideInitBrace"))->setCurrentIndex(
            w.findChild<QComboBox *>(QStringLiteral("cbSpaceInsideInitBrace"))->findData(int(CodeFormat::SpaceMode::Space)));
    w.findChild<QCheckBox *>(QStringLiteral("chkBreakBeforeBinaryOperators"))->setChecked(true);
    w.findChild<QCheckBox *>(QStringLiteral("chkAlignAfterOpenBracket"))->setChecked(false);
    w.save();

    got = pSettings->codeFormatter().formatOptions();
    QVERIFY(!got.indentFromEditor);
    QVERIFY(got.indentNamespaces);
    QVERIFY(!got.indentClasses);
    QVERIFY(!got.indentSwitchCase);
    QCOMPARE(got.preprocessorIndent, CodeFormat::PreprocessorIndentMode::BeforeHash);
    QCOMPARE(got.accessModifierIndent, 4);
    QCOMPARE(got.spaceInsideInitBrace, CodeFormat::SpaceMode::Space);
    QVERIFY(got.breakBeforeBinaryOperators);
    QVERIFY(!got.alignAfterOpenBracket);
    QCOMPARE(pSettings->editor().defaultIndentType(), QSynedit::IndentStyleType::Spaces);
    QCOMPARE(pSettings->editor().defaultIndentWidth(), 3);
    QCOMPARE(got.braceWrap.class_, CodeFormat::BraceWrap::Break);
    QCOMPARE(got.braceWrap.namespace_, CodeFormat::BraceWrap::Break);
}

void TestWidgets::test_reformat_shares_default_indent_options()
{
    const QSynedit::IndentStyleType oldType = pSettings->editor().defaultIndentType();
    const int oldWidth = pSettings->editor().defaultIndentWidth();
    const int oldTabWidth = pSettings->editor().tabWidth();
    const CodeFormat::FormatOptions oldFmt = pSettings->codeFormatter().formatOptions();
    auto restore = finally([&] {
        pSettings->editor().setDefaultIndentType(oldType);
        pSettings->editor().setDefaultIndentWidth(oldWidth);
        pSettings->editor().setTabWidth(oldTabWidth);
        pSettings->codeFormatter().setFormatOptions(oldFmt);
        pSettings->codeFormatter().save();
        pSettings->editor().save();
    });
    Q_UNUSED(restore);

    CodeFormat::FormatOptions fmt = CodeFormat::FormatOptions::defaults();
    fmt.indentFromEditor = false;

    Editor editor;
    editor.setEditorSettings(&pSettings->editor());
    editor.setCodeCompletionSettings(&pSettings->codeCompletion());
    editor.setColorManager(mColorManager.get());
    editor.setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor.setIndenter(std::make_shared<QSynedit::CppIndenter>());
    editor.applySettings();
    editor.setFileType(FileType::CppSource, false);

    const QStringList src{QStringLiteral("void f(){"), QStringLiteral("int a=1;"), QStringLiteral("}")};

    pSettings->editor().setDefaultIndentType(QSynedit::IndentStyleType::Spaces);
    pSettings->editor().setDefaultIndentWidth(3);
    pSettings->editor().setTabWidth(4);
    pSettings->codeFormatter().setFormatOptions(fmt);
    editor.loadContent(src);
    editor.setIndentStyle(QSynedit::IndentStyleType::Spaces, 7);
    editor.reformat(false);
    QCOMPARE(editor.lineText(1), QStringLiteral("   int a = 1;"));

    fmt.indentFromEditor = true;
    pSettings->codeFormatter().setFormatOptions(fmt);
    editor.loadContent(src);
    editor.setIndentStyle(QSynedit::IndentStyleType::Spaces, 7);
    editor.reformat(false);
    QCOMPARE(editor.lineText(1), QStringLiteral("       int a = 1;"));

    fmt.indentFromEditor = false;
    pSettings->codeFormatter().setFormatOptions(fmt);
    pSettings->editor().setDefaultIndentType(QSynedit::IndentStyleType::Tab);
    pSettings->editor().setDefaultIndentWidth(2);
    editor.loadContent(src);
    editor.setIndentStyle(QSynedit::IndentStyleType::Spaces, 7);
    editor.reformat(false);
    QCOMPARE(editor.lineText(1), QStringLiteral("\tint a = 1;"));

    {
        CodeFormatterWidget w(mColorManager.get(), QStringLiteral("General"),
                              QStringLiteral("Code Formatter"), nullptr);
        w.load();
        auto *chkTabs = w.findChild<QCheckBox *>(QStringLiteral("chkUseTabs"));
        auto *spWidth = w.findChild<QSpinBox *>(QStringLiteral("spinIndentWidth"));
        QVERIFY(chkTabs && spWidth);
        QVERIFY(chkTabs->isChecked());
        QCOMPARE(spWidth->value(), 2);
        QVERIFY(!spWidth->isEnabled());

        chkTabs->setChecked(false);
        QVERIFY(spWidth->isEnabled());
        spWidth->setValue(5);
        w.save();

        QCOMPARE(pSettings->editor().defaultIndentType(), QSynedit::IndentStyleType::Spaces);
        QCOMPARE(pSettings->editor().defaultIndentWidth(), 5);

        pSettings->editor().setDefaultIndentWidth(6);
        w.load();
        QCOMPARE(spWidth->value(), 6);
        w.save();
    }

    QSettings ini(QStringLiteral("test-widgets.ini"), QSettings::IniFormat);
    QCOMPARE(ini.value(QStringLiteral("Editor/default_indent_width")).toInt(), 6);
    QVERIFY(!ini.contains(QStringLiteral("CodeFormatter/format_indent_width")));
    QVERIFY(!ini.contains(QStringLiteral("CodeFormatter/format_use_tabs")));
}


void TestWidgets::test_space_mode_settings_persistence()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString iniPath = tmp.filePath("space_modes.ini");

    // Legacy bool keys migrate to Space / NoSpace when new mode keys absent.
    {
        QSettings ini(iniPath, QSettings::IniFormat);
        ini.beginGroup(QStringLiteral("CodeFormatter"));
        ini.setValue(QStringLiteral("format_space_before_paren"), true);
        ini.setValue(QStringLiteral("format_space_in_parens"), true);
        ini.setValue(QStringLiteral("format_space_before_init"), false);
        ini.setValue(QStringLiteral("format_indent_access"), true);
        ini.setValue(QStringLiteral("format_indent_pp"), true);
        ini.setValue(QStringLiteral("format_keep_one_line_blocks"), false);
        ini.setValue(QStringLiteral("format_keep_one_line_stmts"), false);
        ini.setValue(QStringLiteral("format_version"), 1);
        ini.endGroup();
    }
    {
        SettingsPersistor sp(iniPath);
        CodeFormatterSettings cs(&sp);
        cs.load();
        const CodeFormat::FormatOptions o = cs.formatOptions();
        QCOMPARE(o.spaceBeforeParenControl, CodeFormat::SpaceMode::Space);
        QCOMPARE(o.spaceInsideParens, CodeFormat::SpaceMode::Space);
        QCOMPARE(o.spaceBeforeInitListBrace, CodeFormat::SpaceMode::NoSpace);
        QVERIFY(o.accessModifierIndent > 0); // legacy format_indent_access=true migrated
        QCOMPARE(o.preprocessorIndent, CodeFormat::PreprocessorIndentMode::BeforeHash);
        QCOMPARE(o.shortBlockRule, CodeFormat::ShortLineRule::Expand);
        QCOMPARE(o.shortStatementRule, CodeFormat::ShortStatementRule::Expand);
    }

    // New SpaceMode keys round-trip and take precedence over legacy keys.
    {
        SettingsPersistor sp(iniPath);
        CodeFormatterSettings cs(&sp);
        cs.load();
        CodeFormat::FormatOptions o = cs.formatOptions();
        o.spaceBeforeParenControl = CodeFormat::SpaceMode::Keep;
        o.spaceInsideParens = CodeFormat::SpaceMode::NoSpace;
        o.spaceBeforeInitListBrace = CodeFormat::SpaceMode::Keep;
        o.spaceAroundBinaryOps = CodeFormat::SpaceMode::NoSpace;
        o.spaceAfterComma = CodeFormat::SpaceMode::Keep;
        o.spaceInsideInitBrace = CodeFormat::SpaceMode::Space;
        o.accessModifierIndent = 1;
        o.preprocessorIndent = CodeFormat::PreprocessorIndentMode::FlushLeft;
        o.breakBeforeBinaryOperators = true;
        o.shortBlockRule = CodeFormat::ShortLineRule::Merge;
        o.shortFunctionRule = CodeFormat::ShortLineRule::Expand;
        o.shortStatementRule = CodeFormat::ShortStatementRule::MergeIfNoElse;
        o.ctorInitBreak = CodeFormat::CtorInitBreak::BeforeComma;
        o.breakAfterReturnType = true;
        o.accessBlankBefore = CodeFormat::AccessBlankBefore::BeforeEachExceptFirst;
        o.alignConsecutiveAssignments = true;
        cs.setFormatOptions(o);
        cs.save();
    }
    {
        SettingsPersistor sp(iniPath);
        CodeFormatterSettings cs(&sp);
        cs.load();
        const CodeFormat::FormatOptions o = cs.formatOptions();
        QCOMPARE(o.spaceBeforeParenControl, CodeFormat::SpaceMode::Keep);
        QCOMPARE(o.spaceInsideParens, CodeFormat::SpaceMode::NoSpace);
        QCOMPARE(o.spaceBeforeInitListBrace, CodeFormat::SpaceMode::Keep);
        QCOMPARE(o.spaceAroundBinaryOps, CodeFormat::SpaceMode::NoSpace);
        QCOMPARE(o.spaceAfterComma, CodeFormat::SpaceMode::Keep);
        QCOMPARE(o.spaceInsideInitBrace, CodeFormat::SpaceMode::Space);
        QCOMPARE(o.accessModifierIndent, 1);
        QCOMPARE(o.preprocessorIndent, CodeFormat::PreprocessorIndentMode::FlushLeft);
        QVERIFY(o.breakBeforeBinaryOperators);
        QCOMPARE(o.shortBlockRule, CodeFormat::ShortLineRule::Merge);
        QCOMPARE(o.shortFunctionRule, CodeFormat::ShortLineRule::Expand);
        QCOMPARE(o.shortStatementRule, CodeFormat::ShortStatementRule::MergeIfNoElse);
        QCOMPARE(o.ctorInitBreak, CodeFormat::CtorInitBreak::BeforeComma);
        QVERIFY(o.breakAfterReturnType);
        QCOMPARE(o.accessBlankBefore, CodeFormat::AccessBlankBefore::BeforeEachExceptFirst);
        QVERIFY(o.alignConsecutiveAssignments);
    }
}

void TestWidgets::test_input_format_options_widget()
{
    const bool oldAutoIndent = pSettings->editor().autoIndent();
    const QSynedit::InputFormatOptions oldPol = pSettings->editor().inputFormatOptions();
    const CodeFormat::FormatOptions oldFmt = pSettings->codeFormatter().formatOptions();
    auto restore = finally([&] {
        pSettings->editor().setAutoIndent(oldAutoIndent);
        pSettings->editor().setInputFormatOptions(oldPol);
        pSettings->editor().save();
        pSettings->codeFormatter().setFormatOptions(oldFmt);
        pSettings->codeFormatter().save();
    });
    Q_UNUSED(restore);
    pSettings->editor().setAutoIndent(true);

    AutoFormatWidget w(nullptr, QStringLiteral("Auto Format"), QStringLiteral("Editor"), nullptr);
    w.load();
    // No duplicate master Auto indent checkbox on this page anymore.
    QVERIFY(w.findChild<QCheckBox *>(QStringLiteral("chkAutoIndent")) == nullptr);
    auto *followChk = w.findChild<QCheckBox *>(QStringLiteral("chkIndentFromEditor"));
    QVERIFY(followChk != nullptr);
    QCOMPARE(followChk->isChecked(), oldFmt.indentFromEditor);

    const char *checkNames[] = {"chkOnEnter", "chkOnPaste", "chkOnDrop",
                                "chkOnBraceHash", "chkOnColon", "chkOnStar"};
    const char *comboNames[] = {"cbEnterAction", "cbPasteAction", "cbDropAction",
                               "cbBraceHashAction", "cbColonAction", "cbStarAction"};
    for (int i = 0; i < 6; ++i) {
        auto *cb = w.findChild<QCheckBox *>(QString::fromLatin1(checkNames[i]));
        auto *combo = w.findChild<QComboBox *>(QString::fromLatin1(comboNames[i]));
        QVERIFY(cb && combo);
        QVERIFY(cb->isChecked()); // default all 6 scenarios enabled
        const int defAct = (i < 2) ? int(QSynedit::InputFormatAction::AutoFormat)
                                   : int(QSynedit::InputFormatAction::AutoIndent);
        QCOMPARE(combo->currentData().toInt(), defAct);
        QVERIFY(combo->isEnabled());
        cb->setChecked(false);
        QVERIFY(!combo->isEnabled());
    }

    // Set distinct actions and mixed enable states; save must not touch master autoIndent.
    for (int i = 0; i < 6; ++i) {
        auto *cb = w.findChild<QCheckBox *>(QString::fromLatin1(checkNames[i]));
        auto *combo = w.findChild<QComboBox *>(QString::fromLatin1(comboNames[i]));
        cb->setChecked(i % 2 == 0);
        const int targetAct = (i % 3);
        combo->setCurrentIndex(combo->findData(targetAct));
    }
    w.save();

    const QSynedit::InputFormatOptions saved = pSettings->editor().inputFormatOptions();
    QCOMPARE(saved.onEnter, true);
    QCOMPARE(saved.onPaste, false);
    QCOMPARE(int(saved.enterAction), 0);
    QCOMPARE(int(saved.pasteAction), 1);
    QCOMPARE(int(saved.dropAction), 2);
    QCOMPARE(int(saved.braceHashAction), 0);
    QCOMPARE(int(saved.colonAction), 1);
    QCOMPARE(int(saved.starAction), 2);
    QVERIFY(pSettings->editor().autoIndent());
    // Toggle Follow document indent style here; must persist to CodeFormatter/format_indent_from_editor
    // without clobbering other CodeFormatter fields.
    CodeFormat::FormatOptions fmtBefore = pSettings->codeFormatter().formatOptions();
    fmtBefore.spaceInsideParens = CodeFormat::SpaceMode::NoSpace;
    fmtBefore.braceWrap.namespace_ = CodeFormat::BraceWrap::Break;
    pSettings->codeFormatter().setFormatOptions(fmtBefore);
    followChk->setChecked(!fmtBefore.indentFromEditor);
    w.save();
    const CodeFormat::FormatOptions fmtAfter = pSettings->codeFormatter().formatOptions();
    QCOMPARE(fmtAfter.indentFromEditor, !fmtBefore.indentFromEditor);
    QCOMPARE(fmtAfter.spaceInsideParens, fmtBefore.spaceInsideParens);
    QCOMPARE(fmtAfter.braceWrap.namespace_, fmtBefore.braceWrap.namespace_);
    QVERIFY(QSettings(QStringLiteral("test-widgets.ini"), QSettings::IniFormat)
            .value(QStringLiteral("CodeFormatter/format_indent_from_editor")).toBool() == (!fmtBefore.indentFromEditor));

    QSettings ini(QStringLiteral("test-widgets.ini"), QSettings::IniFormat);
    for (int i = 0; i < 6; ++i) {
        const bool expOn = (i % 2 == 0);
        // verify at least two representative keys + all via direct keys array
    }
    const char *suffixes[] = {"enter", "paste", "drop", "brace_hash", "colon", "star"};
    for (int i = 0; i < 6; ++i) {
        QCOMPARE(ini.value(QStringLiteral("Editor/input_format_on_") + QString::fromLatin1(suffixes[i])).toBool(),
                 i % 2 == 0);
        QCOMPARE(ini.value(QStringLiteral("Editor/input_format_") + QString::fromLatin1(suffixes[i])
                           + QStringLiteral("_action")).toInt(), i % 3);
    }

    // Reload widget shows per-row enabled matching saved checks.
    w.load();
    for (int i = 0; i < 6; ++i) {
        auto *cb = w.findChild<QCheckBox *>(QString::fromLatin1(checkNames[i]));
        auto *combo = w.findChild<QComboBox *>(QString::fromLatin1(comboNames[i]));
        QCOMPARE(cb->isChecked(), i % 2 == 0);
        QCOMPARE(combo->isEnabled(), i % 2 == 0);
    }
}

void TestWidgets::test_code_completion_inherited_access()
{
    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setParser(mParser);
    int globalLine = mMainContent.count() - 1;
    QSet<QString> derivedNames = completionNames(popup, "d", mMainFile, CodeCompletionType::Normal,
                                                 "", "", {}, globalLine);
    QSet<QString> publicNames = completionNames(popup, "p", mMainFile, CodeCompletionType::Normal,
                                                "", "", {}, globalLine);
    QCOMPARE(derivedNames, QSet<QString>{"action"});
    QCOMPARE(publicNames, QSet<QString>({"action", "publicValue"}));
}

void TestWidgets::test_code_completion_complex_keyword()
{
    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setParser(mParser);
    QCOMPARE(completionNames(popup, "", mMainFile, CodeCompletionType::ComplexKeyword, "long"),
             QSet<QString>({"long", "double", "int"}));
}

void TestWidgets::test_code_completion_labels()
{
    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setParser(mParser);
    int line = mMainContent.indexOf("void labelFunction() { retry: ; }");
    QVERIFY(line >= 0);
    QCOMPARE(completionNames(popup, "", mMainFile, CodeCompletionType::Labels,
                             "", "retry", {}, line),
             QSet<QString>{"retry"});
    CodeCompletionPopup negativePopup(mColorManager.get(), nullptr);
    negativePopup.setParser(mParser);
    int negativeLine = mMainContent.indexOf(
                "void notLabels() { bool flag = true; flag ? retry : retry; "
                "switch (flag) { case true: break; default: break; } }");
    QVERIFY(negativeLine >= 0);
    QCOMPARE(completionNames(negativePopup, "", mMainFile, CodeCompletionType::Labels,
                             "", "retry", {}, negativeLine),
             QSet<QString>{});
}

void TestWidgets::test_code_completion_function_without_definition()
{
    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setParser(mParser);
    QVERIFY(mParser->findStatement("declaredOnly"));
    int line = mMainContent.indexOf("int declaredOnly();");
    QVERIFY(line >= 0);
    QCOMPARE(completionNames(popup, "int", mMainFile,
                             CodeCompletionType::FunctionWithoutDefinition,
                             "", "declaredOnly", {}, line),
             QSet<QString>{"declaredOnly"});
}

void TestWidgets::test_code_completion_namespaces()
{
    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setParser(mParser);
    PStatement namespaceStatement = mParser->findStatement("TestNamespace");
    QVERIFY(namespaceStatement);
    QCOMPARE(statementDeclarationForNavigation(namespaceStatement, mMainFile).fileName, mMainFile);
    PStatementList namespaces = mParser->findNamespace("TestNamespace");
    QVERIFY(namespaces && !namespaces->isEmpty());
    int line = mMainContent.indexOf("namespace TestNamespace { int value; }");
    QVERIFY(line >= 0);
    QCOMPARE(completionNames(popup, "", mMainFile, CodeCompletionType::Namespaces,
                             "", "TestNamespace", {}, line),
             QSet<QString>{"TestNamespace"});
}

void TestWidgets::test_code_completion_namespaces_respect_scope()
{
    mMainContent = QStringList{
        "namespace std {",
        "  inline namespace literals {",
        "    inline namespace string_literals {}",
        "  }",
        "  class basic_string {};",
        "  int value;",
        "}",
        "namespace Outer {",
        "  namespace Inner {}",
        "  int value;",
        "}",
        ""
    };
    mParser = std::make_shared<CppParser>();
    mParser->setOnGetFileStream([this](const QString &, QStringList &buffer, int &) {
        buffer = mMainContent;
        return true;
    }, [](const QString &) { return 1; });
    mParser->addProjectFile(mMainFile);
    parseFileBlockingForTest(mParser, mMainFile, "");
    int globalLine = mMainContent.count() - 1;

    CodeCompletionPopup globalPopup(mColorManager.get(), nullptr);
    globalPopup.setParser(mParser);
    QCOMPARE(completionNames(globalPopup, "", mMainFile, CodeCompletionType::Namespaces,
                             {}, {}, {}, globalLine),
             QSet<QString>({"std", "Outer"}));
    globalPopup.hide();

    CodeCompletionPopup nestedPopup(mColorManager.get(), nullptr);
    nestedPopup.setParser(mParser);
    int nestedLine = mMainContent.lastIndexOf("  int value;");
    QVERIFY(nestedLine >= 0);
    QCOMPARE(completionNames(nestedPopup, "", mMainFile, CodeCompletionType::Namespaces,
                             {}, {}, {}, nestedLine),
             QSet<QString>({"std", "Outer", "Inner"}));
    nestedPopup.hide();

    CodeCompletionPopup qualifiedPopup(mColorManager.get(), nullptr);
    qualifiedPopup.setParser(mParser);
    QCOMPARE(completionNames(qualifiedPopup, "std", mMainFile, CodeCompletionType::Namespaces,
                             {}, {}, {}, globalLine, "::", {}),
             QSet<QString>({"literals", "string_literals"}));
    qualifiedPopup.hide();
}

void TestWidgets::test_code_completion_inline_namespaces()
{
    mMainContent = QStringList{
        "namespace std {",
        "  inline namespace __cxx11 {",
        "    class basic_string {};",
        "    using string = basic_string;",
        "  }",
        "}"
    };
    mParser = std::make_shared<CppParser>();
    mParser->setOnGetFileStream([this](const QString &, QStringList &buffer, int &) {
        buffer = mMainContent;
        return true;
    }, [](const QString &) { return 1; });
    mParser->addProjectFile(mMainFile);
    parseFileBlockingForTest(mParser, mMainFile, "");
    PStatement namespaceStatement = mParser->findStatement("std");
    QVERIFY(namespaceStatement);
    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setParser(mParser);
    QSet<QString> names = completionNames(popup, "std", mMainFile, CodeCompletionType::Normal,
                                          {}, {}, {}, mMainContent.count(), "::", {});
    QVERIFY(names.contains("basic_string"));
    QVERIFY(names.contains("string"));
}

#ifdef REDPANDA_PARSER_STDLIB_TEST
void TestWidgets::test_code_completion_standard_library_string()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString main = tmp.filePath("main.cpp");
    QFile file(main);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write("#include <string>\n");
    file.close();
    QString bitsStdcpp;
    mParser = std::make_shared<CppParser>();
    QVERIFY(configureStandardLibraryParser(mParser, bitsStdcpp));
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");
    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setParser(mParser);
    QSet<QString> names = completionNames(popup, "std", main, CodeCompletionType::Normal,
                                          {}, {}, {}, 1000000, "::", {});
    QVERIFY(names.contains("basic_string"));
    QVERIFY(names.contains("string"));
    QVERIFY(!names.contains(""));
    popup.hide();

    CodeCompletionPopup namespacePopup(mColorManager.get(), nullptr);
    namespacePopup.setParser(mParser);
    QSet<QString> globalNamespaces = completionNames(
                namespacePopup, "", main, CodeCompletionType::Namespaces,
                {}, {}, {}, 1);
    QVERIFY(globalNamespaces.contains("std"));
    QVERIFY(!globalNamespaces.contains("literals"));
    QVERIFY(!globalNamespaces.contains("string_literals"));
    QVERIFY(!globalNamespaces.contains("__cxx11"));
    namespacePopup.hide();

    CodeCompletionPopup qualifiedNamespacePopup(mColorManager.get(), nullptr);
    qualifiedNamespacePopup.setParser(mParser);
    QSet<QString> stdNamespaces = completionNames(
                qualifiedNamespacePopup, "std", main, CodeCompletionType::Namespaces,
                {}, {}, {}, 1, "::", {});
    QVERIFY(stdNamespaces.contains("literals"));
    QVERIFY(stdNamespaces.contains("string_literals"));
    QVERIFY(!stdNamespaces.contains("basic_string"));
    QVERIFY(!stdNamespaces.contains("string"));
    qualifiedNamespacePopup.hide();
}

void TestWidgets::test_code_completion_standard_library_vector_subscript()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString main = tmp.filePath("main.cpp");
    QFile file(main);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write("#include <bits/stdc++.h>\n\n"
               "int main() {\n"
               "    std::vector<std::string> lst;\n"
               "    std::string s;\n"
               "    lst[0].\n"
               "}\n");
    file.close();
    QString bitsStdcpp;
    mParser = std::make_shared<CppParser>();
    QVERIFY(configureStandardLibraryParser(mParser, bitsStdcpp));
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");

    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setParser(mParser);
    popup.setShowEditorCaretFunc([] {});
    popup.setKeypressedCallback([](QKeyEvent *) { return false; });
    popup.setCurrentScope(mParser->findScopeStatement(main, 5, 0));
    popup.prepareSearch("", {"lst", "[", "0", "]"}, ".", {}, main, 5,
                        CodeCompletionType::Normal, {});
    popup.search("", false, "default");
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
    QVERIFY(names.contains("size"));
    QVERIFY(names.contains("empty"));
}

void TestWidgets::test_code_completion_standard_library_make_shared()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString main = tmp.filePath("main.cpp");
    QFile file(main);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write("#include <bits/stdc++.h>\n\n"
               "int main() {\n"
               "    std::vector<std::string> lst;\n"
               "    auto p = std::make_shared<std::string>();\n"
               "    p->\n"
               "}\n");
    file.close();
    QString bitsStdcpp;
    mParser = std::make_shared<CppParser>();
    QVERIFY(configureStandardLibraryParser(mParser, bitsStdcpp));
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");

    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setParser(mParser);
    QSet<QString> names = completionNames(popup, "p", main, CodeCompletionType::Normal,
                                          {}, {}, {}, 5, "->", {});
    QVERIFY(names.contains("size"));
    QVERIFY(names.contains("empty"));
    QVERIFY(names.contains("append"));
}

void TestWidgets::test_code_completion_standard_library_using_namespace()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString main = tmp.filePath("main.cpp");
    QFile file(main);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write("#include <queue>\n"
               "#include <string>\n"
               "using namespace std;\n"
               "queue<string> que;\n"
               "int main() {\n"
               "    que.\n"
               "}\n");
    file.close();
    QString bitsStdcpp;
    mParser = std::make_shared<CppParser>();
    QVERIFY(configureStandardLibraryParser(mParser, bitsStdcpp));
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");

    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setParser(mParser);
    QSet<QString> names = completionNames(popup, "que", main, CodeCompletionType::Normal,
                                          {}, {}, {}, 5, ".", {});
    QVERIFY(names.contains("front"));
    QVERIFY(names.contains("back"));
    QVERIFY(names.contains("push"));
    QVERIFY(names.contains("pop"));
}

void TestWidgets::test_goto_standard_library_string()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString main = tmp.filePath("main.cpp");
    QStringList content{"#include <string>", "std::string value;"};
    QFile file(main);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(content.join('\n').toUtf8());
    file.close();
    QString bitsStdcpp;
    mParser = std::make_shared<CppParser>();
    QVERIFY(configureStandardLibraryParser(mParser, bitsStdcpp));
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");
    PStatement stringAlias = mParser->findStatementOf(main, {"std", "::", "string"}, 1, 0);
    QVERIFY(stringAlias);
    QVERIFY(statementHasDefinition(stringAlias));

    QString targetFile;
    QSynedit::CharPos target{-1, -1};
    QObject context;
    Editor editor;
    editor.setEditorSettings(&pSettings->editor());
    editor.setColorManager(mColorManager.get());
    editor.setFilename(main);
    editor.setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor.setIndenter(std::make_shared<QSynedit::CppIndenter>());
    editor.applySettings();
    editor.setFileType(FileType::CppSource);
    editor.loadContent(content);
    editor.setCppParser(mParser);
    connect(&editor, &Editor::openFileRequested, &context,
            [&targetFile, &target](const QString &fileName, FileType, const QString &,
                                   const QSynedit::CharPos &caretPos) {
        targetFile = fileName;
        target = caretPos;
    });
    editor.gotoDefinition({5, 1});
    QCOMPARE(targetFile, stringAlias->definition.fileName);
    QCOMPARE(target.line, stringAlias->definition.range.start.line);
}

void TestWidgets::test_goto_standard_library_conditional_alias()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString main = tmp.filePath("main.cpp");
    QFile mainFile(main);
    QVERIFY(mainFile.open(QIODevice::WriteOnly));
    mainFile.write("#include <string>\nstd::string value;");
    mainFile.close();
    QString bitsStdcpp;
    mParser = std::make_shared<CppParser>();
    QVERIFY(configureStandardLibraryParser(mParser, bitsStdcpp));
    parseFileBlockingForTest(mParser, main, "");
    PStatement basicString = mParser->findStatement("std::basic_string");
    PStatement alias = mParser->findStatement("std::basic_string::_If_sv");
    QVERIFY(basicString && alias);

    const QString header = basicString->definition.fileName;
    QFile file(header);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QStringList content = QString::fromUtf8(file.readAll()).split('\n');
    int declarationLine = -1;
    int useLine = -1;
    for (int i = 0; i < content.count(); ++i) {
        if (declarationLine < 0 && content[i].contains("using _If_sv"))
            declarationLine = i;
        if (useLine < 0 && content[i].contains("_If_sv<_Tp, basic_string&>")
                && i + 1 < content.count()
                && content[i + 1].contains("append(const _Tp& __svt)")) {
            useLine = i;
        }
    }
    QVERIFY(declarationLine >= 0 && useLine >= 0);

    Editor editor;
    editor.setEditorSettings(&pSettings->editor());
    editor.setColorManager(mColorManager.get());
    editor.setFilename(header);
    editor.setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor.setIndenter(std::make_shared<QSynedit::CppIndenter>());
    editor.applySettings();
    editor.setFileType(FileType::CppSource);
    editor.loadContent(content);
    editor.setCppParser(mParser);
    QString targetFile;
    QSynedit::CharPos target{-1, -1};
    QObject context;
    connect(&editor, &Editor::openFileRequested, &context,
            [&targetFile, &target](const QString &fileName, FileType, const QString &,
                                   const QSynedit::CharPos &caretPos) {
        targetFile = fileName;
        target = caretPos;
    });

    const QSynedit::CharPos usePos{(int)content[useLine].indexOf("_If_sv") + 2, useLine};
    const QStringList expression = CppExpressionExtractor::extract(
                &editor, editor.syntaxer(), usePos);
    const QString hint = editor.getParserHint(expression, usePos);
    QVERIFY(hint.contains("_If_sv"));
    editor.gotoDeclaration(usePos);
    QCOMPARE(targetFile, alias->definition.fileName);
    QCOMPARE(target.line, alias->definition.range.start.line);
    QCOMPARE(target.ch, alias->definition.range.start.column);
    targetFile.clear();
    target = {-1, -1};
    editor.gotoDefinition(usePos);
    QCOMPARE(targetFile, alias->definition.fileName);
    QCOMPARE(target.line, alias->definition.range.start.line);
    QCOMPARE(target.ch, alias->definition.range.start.column);
}

void TestWidgets::test_class_browser_standard_library_header_context()
{
    QString bitsStdcpp;
    mParser = std::make_shared<CppParser>();
    QVERIFY(configureStandardLibraryParser(mParser, bitsStdcpp));
    QDir includeDir = QFileInfo(bitsStdcpp).dir();
    QVERIFY(includeDir.cdUp());
    if (!QFileInfo::exists(includeDir.filePath("string")))
        QVERIFY(includeDir.cdUp());
    QString stringFile = includeDir.filePath("string");
    QString basicStringTcc = includeDir.filePath("bits/basic_string.tcc");
    if (!QFileInfo::exists(stringFile) || !QFileInfo::exists(basicStringTcc))
        QSKIP("This test requires the libstdc++ basic_string.tcc layout");

    parseFileBlockingForTest(mParser, basicStringTcc, stringFile);

    PParsedFileInfo fileInfo = mParser->findFileInfo(basicStringTcc);
    QVERIFY(fileInfo);
    QVERIFY(!fileInfo->statements().isEmpty());
    QVERIFY(!mParser->hasReplayRecord(basicStringTcc));
    ClassBrowserModel model;
    model.setParser(mParser);
    model.setCurrentFile(basicStringTcc);
    model.fillStatements();
    QVERIFY(findNode(model, {}, "std").isValid());
}

void TestWidgets::test_class_browser_standard_library_ostream_context()
{
    QString bitsStdcpp;
    mParser = std::make_shared<CppParser>();
    QVERIFY(configureStandardLibraryParser(mParser, bitsStdcpp));
    QDir includeDir = QFileInfo(bitsStdcpp).dir();
    QVERIFY(includeDir.cdUp());
    if (!QFileInfo::exists(includeDir.filePath("ostream")))
        QVERIFY(includeDir.cdUp());
    QString ostreamTcc = includeDir.filePath("bits/ostream.tcc");
    if (!QFileInfo::exists(ostreamTcc))
        QSKIP("This test requires the libstdc++ ostream.tcc layout");

    parseFileBlockingForTest(mParser, ostreamTcc, bitsStdcpp);

    ClassBrowserModel model;
    model.setParser(mParser);
    model.setCurrentFile(ostreamTcc);
    model.fillStatements();
    QModelIndex stdNode = findNode(model, {}, "std");
    QVERIFY(stdNode.isValid());
    QVERIFY(findNode(model, stdNode, "basic_ostream").isValid());
    QVERIFY(!findNode(model, stdNode, "vector").isValid());
}

void TestWidgets::test_class_browser_refresh_profile()
{
    if (!qEnvironmentVariableIsSet("REDPANDA_CLASS_BROWSER_PROFILE"))
        QSKIP("Set REDPANDA_CLASS_BROWSER_PROFILE=1 to profile class browser refresh");
    QString bitsStdcpp;
    mParser = std::make_shared<CppParser>();
    QVERIFY(configureStandardLibraryParser(mParser, bitsStdcpp));
    QString fileName = QFileInfo(QString::fromUtf8(__FILE__)).dir().filePath(
                "../../libs/qsynedit/test/resources/miniaudio.h");
    QVERIFY(QFileInfo::exists(fileName));
    parseFileBlockingForTest(mParser, fileName, "");

    ClassBrowserModel model;
    model.setParser(mParser);
    model.setCurrentFile(fileName);
    model.fillStatements();
    std::function<int(const QModelIndex &)> countNodes = [&](const QModelIndex &parent) {
        int result = model.rowCount(parent);
        for (int row = 0; row < model.rowCount(parent); ++row)
            result += countNodes(model.index(row, 0, parent));
        return result;
    };
    int nodeCount = countNodes({});
    int repeat = qEnvironmentVariableIntValue("REDPANDA_CLASS_BROWSER_PROFILE_REPEAT");
    if (repeat <= 0)
        repeat = 5;
    qint64 total = 0;
    for (int i = 0; i < repeat; ++i) {
        QElapsedTimer timer;
        timer.start();
        model.fillStatements();
        total += timer.elapsed();
    }
    qWarning().nospace() << "CLASS_BROWSER_REFRESH_PROFILE nodes=" << nodeCount
                         << " repeat=" << repeat << " totalMs=" << total
                         << " averageMs=" << (double(total) / repeat);
}

void TestWidgets::test_standard_library_template_consumers()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString main = tmp.filePath("main.cpp");
    QStringList content{
        "#include <bits/stdc++.h>",
        "",
        "int main() {",
        "    std::vector<std::string> lst;",
        "    auto unique = std::make_unique<std::string>(\"unique\");",
        "    auto it = lst.begin();",
        "    it->size();",
        "    auto found = std::find_if(lst.begin(), lst.end(), [](const std::string &s) { return s.empty(); });",
        "    found->size();",
        "    std::list<std::string> strings;",
        "    strings.remove(\"x\");",
        "    strings.begin();",
        "    std::map<int, std::string> mapping;",
        "    mapping.at(0);",
        "}"
    };
    QFile file(main);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(content.join('\n').toUtf8());
    file.close();
    QString bitsStdcpp;
    mParser = std::make_shared<CppParser>();
    QVERIFY(configureStandardLibraryParser(mParser, bitsStdcpp));
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");

    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setParser(mParser);
    popup.setShowEditorCaretFunc([] {});
    popup.setKeypressedCallback([](QKeyEvent *) { return false; });
    popup.setCurrentScope(mParser->findScopeStatement(main, 6, 0));
    popup.prepareSearch("", {"it"}, "->", {}, main, 6, CodeCompletionType::Normal, {});
    popup.search("", false, "default");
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
    QVERIFY(names.contains("size"));
    QVERIFY(names.contains("empty"));

    QString targetFile;
    QSynedit::CharPos target{-1, -1};
    QObject context;
    Editor editor;
    editor.setEditorSettings(&pSettings->editor());
    editor.setColorManager(mColorManager.get());
    editor.setFilename(main);
    editor.setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor.setIndenter(std::make_shared<QSynedit::CppIndenter>());
    editor.applySettings();
    editor.setFileType(FileType::CppSource);
    editor.loadContent(content);
    editor.setCppParser(mParser);
    connect(&editor, &Editor::openFileRequested, &context,
            [&targetFile, &target](const QString &fileName, FileType, const QString &,
                                   const QSynedit::CharPos &caretPos) {
        targetFile = fileName;
        target = caretPos;
    });

    QSynedit::CharPos sizePos{(int)content[6].indexOf("size"), 6};
    QCOMPARE(CppExpressionExtractor::extract(&editor, editor.syntaxer(), sizePos), QStringList({"it", "->", "size"}));
    PStatement size = mParser->findStatement("std::basic_string::size");
    QVERIFY(size);
    editor.gotoDefinition(sizePos);
    QCOMPARE(targetFile, size->definition.fileName);
    QCOMPARE(target.line, size->definition.range.start.line);
    target = {-1, -1};
    targetFile.clear();
    editor.gotoDeclaration(sizePos);
    StatementOccurrence declaration = statementDeclarationForNavigation(size, main);
    QCOMPARE(targetFile, declaration.fileName);
    QCOMPARE(target.line, declaration.range.start.line);
    QString hint = editor.getParserHint({"it", "->", "size"}, sizePos);
    QVERIFY(hint.contains("size"));

    FunctionTooltipWidget tooltip;
    editor.setFunctionTooltip(&tooltip);
    editor.setCaretPos({(int)content[7].indexOf("lst.begin"), 7});
    QVERIFY(QMetaObject::invokeMethod(&editor, "onFunctionTipsTimer", Qt::DirectConnection));
    QVERIFY(tooltip.tipCount() > 0);
    QLabel *label = tooltip.findChild<QLabel *>();
    QVERIFY(label);
    QVERIFY(label->text().contains("find_if"));

    editor.setCaretPos({(int)content[6].indexOf(")"), 6});
    QVERIFY(QMetaObject::invokeMethod(&editor, "onFunctionTipsTimer", Qt::DirectConnection));
    QVERIFY(tooltip.tipCount() > 0);
    QVERIFY(label->text().contains("size"));

    int removeLine = content.indexOf("    strings.remove(\"x\");");
    PStatement removeScope = mParser->findScopeStatement(main, removeLine, 0);
    QVector<TypeInfo> removeArguments;
    QVERIFY(mParser->evalArgumentList(main, "(\"x\")", removeScope, removeArguments));
    QList<PStatement> removeCandidates = mParser->getListOfFunctions(
                main, "strings.remove", removeLine, 0);
    QStringList receiverExpression{"strings"};
    EvalResult receiver = mParser->evalExpression(main, receiverExpression, removeScope);
    QList<RankedFunctionCandidate> removeMatches = mParser->matchFunctionOverloads(
                removeCandidates, removeArguments, 1, receiver.instance.bindings);
    QVERIFY(!removeMatches.isEmpty());
    for (const RankedFunctionCandidate &match : removeMatches) {
        EvalResult call;
        call.invocation = {match.statement, match.bindings};
        CppParser::FunctionCallDisplay display = mParser->functionCallDisplay(call);
        QCOMPARE(display.fullName, QString("std::list::remove"));
        QCOMPARE(display.returnType, QString("void"));
        QCOMPARE(display.parameters.join(", "), QString("const std::string &__value"));
    }
    QList<RankedFunctionCandidate> emptyMatches = mParser->matchFunctionOverloads(
                removeCandidates, {}, 0, receiver.instance.bindings);
    QVERIFY(!emptyMatches.isEmpty());
    for (const RankedFunctionCandidate &match : emptyMatches) {
        EvalResult call;
        call.invocation = {match.statement, match.bindings};
        CppParser::FunctionCallDisplay display = mParser->functionCallDisplay(call);
        QCOMPARE(display.parameters.join(", "), QString("const std::string &__value"));
    }

    int beginLine = content.indexOf("    strings.begin();");
    QList<RankedFunctionCandidate> beginMatches = mParser->matchFunctionOverloads(
                mParser->getListOfFunctions(main, "strings.begin", beginLine, 0), {}, 0,
                receiver.instance.bindings);
    QVERIFY(!beginMatches.isEmpty());
    QVector<EvalResult> beginCalls;
    for (const RankedFunctionCandidate &match : beginMatches) {
        EvalResult call;
        call.invocation = {match.statement, match.bindings};
        beginCalls.append(call);
    }
    const auto beginDisplays = mParser->functionCallDisplays(beginCalls);
    QCOMPARE(beginDisplays.count(), beginMatches.count());
    QSet<QString> returnTypes;
    for (const auto &display : beginDisplays) {
        QCOMPARE(display.fullName, QString("std::list::begin"));
        returnTypes.insert(display.returnType);
    }
    QVERIFY((returnTypes == QSet<QString>{"iterator", "const_iterator"}));

    int atLine = content.indexOf("    mapping.at(0);");
    PStatement atScope = mParser->findScopeStatement(main, atLine, 0);
    QVector<TypeInfo> atArguments;
    QVERIFY(mParser->evalArgumentList(main, "(0)", atScope, atArguments));
    QStringList atReceiverExpression{"mapping"};
    EvalResult atReceiver = mParser->evalExpression(main, atReceiverExpression, atScope);
    QList<RankedFunctionCandidate> atMatches = mParser->matchFunctionOverloads(
                mParser->getListOfFunctions(main, "mapping.at", atLine, 0), atArguments, 1,
                atReceiver.instance.bindings);
    QVERIFY(!atMatches.isEmpty());
    for (const RankedFunctionCandidate &match : atMatches) {
        EvalResult call;
        call.invocation = {match.statement, match.bindings};
        CppParser::FunctionCallDisplay display = mParser->functionCallDisplay(call);
        QCOMPARE(display.fullName, QString("std::map::at"));
        QVERIFY(display.returnType.contains("std::string"));
        QVERIFY(!display.returnType.contains("_Tp"));
    }
}
#endif

void TestWidgets::test_code_completion_types()
{
    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setParser(mParser);
    QVERIFY(mParser->findStatement("Foo"));
    int line = mMainContent.indexOf("class Foo {");
    QVERIFY(line >= 0);
    QCOMPARE(completionNames(popup, "", mMainFile, CodeCompletionType::Types,
                             "", "Foo", {}, line),
             QSet<QString>{"Foo"});
}

void TestWidgets::test_code_completion_macros()
{
    mParser->addHardDefineByLine("#define HARD_TEST_MACRO 9");
    mParser->parseHardDefines();
    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setParser(mParser);
    PStatement macro = mParser->findStatement("TEST_MACRO");
    QVERIFY(macro);
    QCOMPARE(macro->kind, StatementKind::Preprocessor);
    QCOMPARE(std::dynamic_pointer_cast<Statement>(macro)->value, "1");
    QCOMPARE(macro->definition.fileName, mMainFile);
    int line = mMainContent.indexOf("#define TEST_MACRO 1");
    QVERIFY(line >= 0);
    QCOMPARE(macro->definition.range.start.line, line);
    QCOMPARE(completionNames(popup, "", mMainFile, CodeCompletionType::Macros,
                             "", "TEST_MACRO", {}, line),
             QSet<QString>({"TEST_MACRO", "HARD_TEST_MACRO"}));
    PStatement hardMacro = mParser->findStatement("HARD_TEST_MACRO");
    QVERIFY(hardMacro);
    QCOMPARE(completionNames(popup, "", mMainFile, CodeCompletionType::Macros,
                             "", "HARD_TEST_MACRO", {}, line),
             QSet<QString>{"HARD_TEST_MACRO"});
}

void TestWidgets::test_code_completion_normal_includes_macros()
{
    mParser->addHardDefineByLine("#define HARD_TEST_MACRO 9");
    mParser->parseHardDefines();
    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setParser(mParser);
    int line = mMainContent.indexOf("#define TEST_MACRO 1");
    QVERIFY(line >= 0);
    QCOMPARE(completionNames(popup, "", mMainFile, CodeCompletionType::Normal,
                             "", "TEST_MACRO", {}, line),
             QSet<QString>({"TEST_MACRO", "HARD_TEST_MACRO"}));
    QCOMPARE(completionNames(popup, "", mMainFile, CodeCompletionType::Normal,
                             "", "HARD_TEST_MACRO", {}, line),
             QSet<QString>{"HARD_TEST_MACRO"});
}

void TestWidgets::test_code_completion_keywords_only()
{
    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setParser(mParser);
    QCOMPARE(completionNames(popup, "", mMainFile, CodeCompletionType::KeywordsOnly,
                             "", "", {"custom_keyword"}),
             QSet<QString>{"custom_keyword"});
}

void TestWidgets::test_code_completion_skips_snippets_without_prefix()
{
    PCodeSnippet valid = std::make_shared<CodeSnippet>();
    valid->prefix = "loop";
    valid->code = "for(;;){}";
    PCodeSnippet menuOnly = std::make_shared<CodeSnippet>();
    menuOnly->code = "<DATETIME>";
    PCodeSnippet empty = std::make_shared<CodeSnippet>();
    empty->prefix = "empty";

    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setParser(mParser);
    popup.setShowEditorCaretFunc([] {});
    popup.setKeypressedCallback([](QKeyEvent *) { return false; });
    popup.setShowKeywords(false);
    popup.setCodeSnippets({valid, menuOnly, empty});
    popup.prepareSearch("", {}, "", {QString()}, "snippets.cpp", 0,
                        CodeCompletionType::Normal, {});

    QCOMPARE(popup.mFullCompletionStatementList.count(), 1);
    QCOMPARE(popup.mFullCompletionStatementList.first()->command, QString("loop"));
}

void TestWidgets::test_code_completion_operator_overloads_are_excluded()
{
    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setParser(mParser);
    QVERIFY(mParser->findStatement("operator\"\"_test"));
    int line = mMainContent.indexOf("int operator\"\"_test(const char*, unsigned long);");
    QVERIFY(line >= 0);
    QCOMPARE(completionNames(popup, "", mMainFile, CodeCompletionType::Normal,
                             "", "operator\"\"_test", {}, line),
             QSet<QString>{});
    QCOMPARE(completionNames(popup, "", mMainFile, CodeCompletionType::LiteralOperators,
                             "", "operator\"\"_test", {}, line),
             QSet<QString>{"operator\"\"_test"});
}

void TestWidgets::test_class_browser_reopened_namespace_single_node()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "namespace N { int first; }",
            "namespace N { int second; }"
        };
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(mParser, "classbrowser.cpp", "");

    ClassBrowserModel model;
    model.setParser(mParser);
    model.setCurrentFile("classbrowser.cpp");
    model.fillStatements();
    QModelIndex root;
    QCOMPARE(model.rowCount(root), 1);
    QModelIndex n = findNode(model, root, "N");
    QVERIFY(n.isValid());
    QCOMPARE(childCommands(model, n), QSet<QString>({"first", "second"}));
}

void TestWidgets::test_class_browser_current_file_limits_reopened_namespace()
{
    const QString contextFile = "context.cpp";
    const QString currentFile = "current.tcc";
    mParser->setOnGetFileStream([contextFile](const QString &fileName, QStringList &buffer, int &) {
        if (fileName == contextFile)
            buffer = QStringList{"namespace N { int other; }"};
        else
            buffer = QStringList{"namespace N { int current; }"};
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(mParser, currentFile, contextFile);

    ClassBrowserModel model;
    model.setParser(mParser);
    model.setCurrentFile(currentFile);
    model.fillStatements();
    QModelIndex n = findNode(model, {}, "N");
    QVERIFY(n.isValid());
    QCOMPARE(childCommands(model, n), QSet<QString>({"current"}));
}

void TestWidgets::test_class_browser_current_file_out_of_line_member()
{
    const QString contextFile = "context.h";
    const QString currentFile = "current.cpp";
    mParser->setOnGetFileStream([contextFile](const QString &fileName, QStringList &buffer, int &) {
        if (fileName == contextFile) {
            buffer = QStringList{
                "class A {",
                "public:",
                "    void f();",
                "    void g();",
                "};"
            };
        } else {
            buffer = QStringList{"void A::f() {}"};
        }
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(mParser, currentFile, contextFile);

    ClassBrowserModel model;
    model.setParser(mParser);
    model.setCurrentFile(currentFile);
    model.fillStatements();
    QModelIndex a = findNode(model, {}, "A");
    QVERIFY(a.isValid());
    QCOMPARE(childCommands(model, a), QSet<QString>({"f"}));
}

void TestWidgets::test_class_browser_inline_namespace_aliases()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "namespace N { inline namespace V {",
            "  struct C { int member; };",
            "  int value;",
            "} }"
        };
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(mParser, "classbrowser.cpp", "");

    ClassBrowserModel model;
    model.setParser(mParser);
    model.setCurrentFile("classbrowser.cpp");
    model.fillStatements();
    QModelIndex n = findNode(model, {}, "N");
    QVERIFY(n.isValid());
    QCOMPARE(childCommands(model, n), QSet<QString>({"C", "V", "value"}));
    QModelIndex alias = findNode(model, n, "C");
    QVERIFY(alias.isValid());
    auto node = static_cast<ClassBrowserNode *>(alias.internalPointer());
    QVERIFY(node && node->statement);
    QCOMPARE(node->statement->kind, StatementKind::InlineAlias);
    QVERIFY(mParser->membersOfStatement(node->statement).isEmpty());
    QCOMPARE(model.data(alias, Qt::DisplayRole).toString(), "C");
}

void TestWidgets::test_class_browser_direct_members()
{
    ClassBrowserModel model;
    model.setParser(mParser);
    model.setCurrentFile(mMainFile);
    model.fillStatements();
    QModelIndex base = findNode(model, {}, "Base");
    QVERIFY(base.isValid());
    QVERIFY(findNode(model, base, "publicValue").isValid());
    QModelIndex derived = findNode(model, {}, "Derived");
    QVERIFY(derived.isValid());
    QCOMPARE(childCommands(model, derived), QSet<QString>({"action"}));
    QVERIFY(!findNode(model, derived, "publicValue").isValid());
}

void TestWidgets::test_class_browser_model_index_for_current_file_statement()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString headerFile = tmp.filePath("external.h");
    const QString sourceFile = tmp.filePath("main.cpp");
    QFile header(headerFile);
    QVERIFY(header.open(QIODevice::WriteOnly));
    QVERIFY(header.write("struct External { int value; };\n") > 0);
    header.close();
    QFile source(sourceFile);
    QVERIFY(source.open(QIODevice::WriteOnly));
    QVERIFY(source.write("#include \"external.h\"\n"
                         "namespace N {\n"
                         "struct Current { int member; };\n"
                         "}\n") > 0);
    source.close();

    mParser = std::make_shared<CppParser>();
    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(sourceFile);
    parseFileBlockingForTest(mParser, sourceFile, "");
    ClassBrowserModel model;
    model.setParser(mParser);
    model.setCurrentFile(sourceFile);
    model.fillStatements();

    PStatement currentClass = mParser->findStatementOf(sourceFile, "Current", 2, 0);
    QVERIFY(currentClass);
    QCOMPARE(statementDeclarationForNavigation(currentClass, sourceFile).fileName,
             sourceFile);
    PStatement member;
    for (const PStatement &child : mParser->membersOfStatement(currentClass)) {
        if (child->command == "member") {
            member = child;
            break;
        }
    }
    QVERIFY(member);
    QModelIndex memberIndex = model.modelIndexForStatement(member);
    QVERIFY(memberIndex.isValid());
    QModelIndex currentIndex = findNode(model, findNode(model, {}, "N"), "Current");
    QVERIFY(currentIndex.isValid());
    QCOMPARE(memberIndex, findNode(model, currentIndex, "member"));

    QTreeView view;
    view.setModel(&model);
    for (QModelIndex parent = memberIndex.parent();
         parent.isValid(); parent = parent.parent())
        view.expand(parent);
    view.setCurrentIndex(memberIndex);
    QCOMPARE(view.currentIndex(), memberIndex);
    QVERIFY(view.isExpanded(memberIndex.parent()));
    QVERIFY(view.isExpanded(memberIndex.parent().parent()));

    PStatement externalClass = mParser->findStatementOf(sourceFile, "External", 0, 0);
    QVERIFY(externalClass);
    QCOMPARE(statementDeclarationForNavigation(externalClass, sourceFile).fileName,
             headerFile);
    QVERIFY(!model.modelIndexForStatement(externalClass).isValid());
    QVERIFY(!model.modelIndexForStatement(PStatement()).isValid());
}

void TestWidgets::test_class_browser_incremental_refresh_preserves_view_state()
{
    const QString fileName = "incremental.cpp";
    QStringList content{
        "namespace N {",
        "struct A { int kept; int removed; };",
        "int oldGlobal;",
        "}"
    };
    auto contentVersion = std::make_shared<int>(1);
    mParser->setOnGetFileStream([&content, contentVersion](const QString &, QStringList &buffer,
                                                           int &streamVersion) {
        buffer = content;
        streamVersion = *contentVersion;
        return true;
    }, [contentVersion](const QString &) {
        return *contentVersion;
    });
    parseFileBlockingForTest(mParser, fileName, "");

    ClassBrowserModel model;
    model.setParser(mParser);
    model.setCurrentFile(fileName);
    model.fillStatements();
    QTreeView view;
    view.setModel(&model);
    QModelIndex n = findNode(model, {}, "N");
    QModelIndex a = findNode(model, n, "A");
    QModelIndex kept = findNode(model, a, "kept");
    QVERIFY(n.isValid() && a.isValid() && kept.isValid());
    view.expand(n);
    view.expand(a);
    view.setCurrentIndex(kept);
    auto nNode = static_cast<ClassBrowserNode *>(n.internalPointer());
    auto aNode = static_cast<ClassBrowserNode *>(a.internalPointer());
    auto keptNode = static_cast<ClassBrowserNode *>(kept.internalPointer());
    QString nKey = model.generateStatementKey(nNode->statement);
    QString aKey = model.generateStatementKey(aNode->statement);
    QCOMPARE(model.modelIndexForStatement(nKey).internalPointer(), nNode);
    QCOMPARE(model.modelIndexForStatement(aKey).internalPointer(), aNode);

    QSignalSpy resetSpy(&model, &QAbstractItemModel::modelAboutToBeReset);
    int dataChangeCount = 0;
    connect(&model, &QAbstractItemModel::dataChanged, &view,
            [&] { ++dataChangeCount; });
    bool disabledDuringRefresh = false;
    connect(&model, &ClassBrowserModel::refreshStarted, &view, [&] {
        disabledDuringRefresh = true;
        view.setEnabled(false);
        QVERIFY(model.rowCount({}) > 0);
    });
    connect(&model, &ClassBrowserModel::refreshEnd, &view, [&] {
        view.setEnabled(true);
    });

    parseFileBlockingForTest(mParser, fileName, "");
    QCOMPARE(resetSpy.count(), 0);
    QModelIndex unchangedN = findNode(model, {}, "N");
    QModelIndex unchangedA = findNode(model, unchangedN, "A");
    QModelIndex unchangedKept = findNode(model, unchangedA, "kept");
    QVERIFY(unchangedN.isValid() && unchangedA.isValid() && unchangedKept.isValid());
    QCOMPARE(unchangedN.internalPointer(), nNode);
    QCOMPARE(unchangedA.internalPointer(), aNode);
    QCOMPARE(unchangedKept.internalPointer(), keptNode);
    QVERIFY(view.isExpanded(unchangedN));
    QVERIFY(view.isExpanded(unchangedA));
    QCOMPARE(view.currentIndex().internalPointer(), keptNode);

    content = QStringList{
        "namespace N {",
        "struct A { int kept; int added; };",
        "int newGlobal;",
        "}"
    };
    ++*contentVersion;
    parseFileBlockingForTest(mParser, fileName, "");

    QVERIFY(disabledDuringRefresh);
    QVERIFY(view.isEnabled());
    QCOMPARE(resetSpy.count(), 0);
    QVERIFY(dataChangeCount > 0);
    QModelIndex newN = findNode(model, {}, "N");
    QModelIndex newA = findNode(model, newN, "A");
    QModelIndex newKept = findNode(model, newA, "kept");
    QVERIFY(newN.isValid() && newA.isValid() && newKept.isValid());
    QCOMPARE(model.generateStatementKey(nNode->statement), nKey);
    QCOMPARE(model.generateStatementKey(aNode->statement), aKey);
    QCOMPARE(newN.internalPointer(), nNode);
    QCOMPARE(newA.internalPointer(), aNode);
    QCOMPARE(newKept.internalPointer(), keptNode);
    QVERIFY(view.isExpanded(newN));
    QVERIFY(view.isExpanded(newA));
    QCOMPARE(view.currentIndex().internalPointer(), keptNode);
    ClassBrowserModel freshModel;
    freshModel.setParser(mParser);
    freshModel.setCurrentFile(fileName);
    freshModel.fillStatements();
    QModelIndex freshA = findNode(freshModel, findNode(freshModel, {}, "N"), "A");
    QCOMPARE(childCommands(model, newA), childCommands(freshModel, freshA));
    QVERIFY(findNode(model, newA, "added").isValid());
    QVERIFY(!findNode(model, newA, "removed").isValid());
    QVERIFY(findNode(model, newN, "newGlobal").isValid());
    QVERIFY(!findNode(model, newN, "oldGlobal").isValid());
}

void TestWidgets::test_goto_class_declaration_and_definition()
{
    Editor editor;
    editor.setEditorSettings(&pSettings->editor());
    editor.setColorManager(mColorManager.get());
    editor.setFilename(mMainFile);
    editor.setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor.setIndenter(std::make_shared<QSynedit::CppIndenter>());
    editor.applySettings();
    editor.setFileType(FileType::CppSource);
    editor.loadContent(mMainContent);
    editor.setCppParser(mParser);
    QCOMPARE(editor.fileType(), FileType::CppSource);
    QCOMPARE(editor.document()->syntaxerLanguage(), QSynedit::ProgrammingLanguage::CPP);
    QCOMPARE(editor.syntaxer()->language(), QSynedit::ProgrammingLanguage::CPP);
    QCOMPARE(editor.document()->count(), mMainContent.count());
    PStatement classStatement = mParser->findStatementOf(mMainFile, QStringList{"Foo"}, 0, 0);
    QVERIFY(classStatement);
    StatementOccurrence declaration = statementDeclarationForNavigation(classStatement, mMainFile);
    QSynedit::CharPos classPos{6, declaration.range.start.line};
    QCOMPARE(CppExpressionExtractor::extract(&editor, editor.syntaxer(), classPos),
             QStringList({"class", "Foo"}));
    QSynedit::CharPos target{-1, -1};
    connect(&editor, &Editor::openFileRequested,
            [&target](const QString &, FileType, const QString &,
                      const QSynedit::CharPos &caretPos) {
        target = caretPos;
    });
    editor.gotoDefinition(classPos);
    QCOMPARE(target.line, classStatement->definition.range.start.line);
    QCOMPARE(target.ch, classStatement->definition.range.start.column);
    target = {-1, -1};
    editor.gotoDeclaration(classPos);
    QCOMPARE(target.line, declaration.range.start.line);
    QCOMPARE(target.ch, declaration.range.start.column);
}

void TestWidgets::test_goto_constructor_declaration_and_definition()
{
    Editor editor;
    editor.setEditorSettings(&pSettings->editor());
    editor.setColorManager(mColorManager.get());
    editor.setFilename(mMainFile);
    editor.setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor.setIndenter(std::make_shared<QSynedit::CppIndenter>());
    editor.applySettings();
    editor.setFileType(FileType::CppSource);
    editor.loadContent(mMainContent);
    editor.setCppParser(mParser);
    PStatement classStatement = mParser->findStatementOf(mMainFile, QStringList{"Foo"}, 0, 0);
    QVERIFY(classStatement);
    PStatement constructorStatement;
    for (const std::weak_ptr<AbstractStatement> &weak : std::dynamic_pointer_cast<ScopeStatement>(classStatement)->children.values("Foo")) {
        PStatement candidate = weak.lock();
        if (candidate && candidate->kind == StatementKind::Constructor) {
            constructorStatement = candidate;
            break;
        }
    }
    QVERIFY(constructorStatement);
    StatementOccurrence declaration = statementDeclarationForNavigation(constructorStatement, mMainFile);
    QSynedit::CharPos constructorPos{2, declaration.range.start.line};
    QCOMPARE(CppExpressionExtractor::extract(&editor, editor.syntaxer(), constructorPos), QStringList{"Foo"});
    PStatement resolved = mParser->findStatementOf(
                mMainFile, QStringList{"Foo"}, constructorPos.line, 0);
    QVERIFY(resolved);
    QCOMPARE(resolved->kind, StatementKind::Constructor);
    QCOMPARE(editor.resolveClassOrConstructorAt(resolved, constructorPos), constructorStatement);
    QSynedit::CharPos target{-1, -1};
    connect(&editor, &Editor::openFileRequested,
            [&target](const QString &, FileType, const QString &,
                      const QSynedit::CharPos &caretPos) {
        target = caretPos;
    });
    editor.gotoDefinition(constructorPos);
    QCOMPARE(target.line, constructorStatement->definition.range.start.line);
    QCOMPARE(target.ch, constructorStatement->definition.range.start.column);
    target = {-1, -1};
    QSynedit::CharPos definitionPos{5, constructorStatement->definition.range.start.line};
    editor.gotoDeclaration(definitionPos);
    QCOMPARE(target.line, declaration.range.start.line);
    QCOMPARE(target.ch, declaration.range.start.column);
    QString hint = editor.getParserHint({"Foo"}, constructorPos);
    QVERIFY(hint.contains("constructor"));
}

void TestWidgets::test_goto_statement_definitions()
{
    mMainContent = QStringList{
        "extern int external;",
        "int global;",
        "typedef int IntAlias;",
        "using DoubleAlias = double;",
        "enum Color { red, green };",
        "namespace LongName { int value; }",
        "namespace Short = LongName;",
        "class Forward;",
        "struct Defaulted { Defaulted() = default; };",
        "void deleted();",
        "void deleted() = delete;",
        "void declared();",
        "void withParam(int param) {",
        "    int local = param;",
        "    return local;",
        "}",
        "void labelFunction() {",
        "    retry: ;",
        "    goto retry;",
        "}",
        "#define MACRO_VALUE 1",
        "int use() { return global + red + MACRO_VALUE; }",
        "IntAlias aliasValue;",
        "DoubleAlias doubleValue;",
        "int namespaceValue = Short::value;",
        "Forward *forwardValue;",
        "int useExternal() { return external; }",
        "int useDeclared() { return declared(); }",
        "int useDeleted() { return deleted(); }"
    };
    mParser = std::make_shared<CppParser>();
    mParser->setOnGetFileStream([this](const QString &, QStringList &buffer, int &) {
        buffer = mMainContent;
        return true;
    }, [](const QString &) { return 1; });
    mParser->addProjectFile(mMainFile);
    parseFileBlockingForTest(mParser, mMainFile, "");

    PStatement deleted = mParser->findStatement("deleted");
    QVERIFY(deleted);
    QVERIFY(!statementHasDefinition(deleted));
    QVERIFY(!deleted->declarations.isEmpty());
    for (const char *name : {"global", "IntAlias", "DoubleAlias", "red", "Short",
                             "Defaulted::Defaulted"}) {
        PStatement statement = mParser->findStatement(QString::fromLatin1(name));
        QVERIFY2(statement, name);
        QVERIFY2(statementHasDefinition(statement), name);
    }
    for (int line : {13, 14, 18}) {
        QString name = line == 13 ? "param" : line == 14 ? "local" : "retry";
        PStatement statement = mParser->findStatementOf(mMainFile, QStringList{name}, line, 0);
        QVERIFY2(statement, name.toUtf8().constData());
        QVERIFY(statementHasDefinition(statement));
    }
    for (const char *name : {"external", "declared", "Forward"}) {
        PStatement statement = mParser->findStatement(QString::fromLatin1(name));
        QVERIFY2(statement, name);
        QVERIFY2(!statementHasDefinition(statement), name);
    }

    QSynedit::CharPos target{-1, -1};
    QObject context;
    Editor editor;
    editor.setEditorSettings(&pSettings->editor());
    editor.setColorManager(mColorManager.get());
    editor.setFilename(mMainFile);
    editor.setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor.setIndenter(std::make_shared<QSynedit::CppIndenter>());
    editor.applySettings();
    editor.setFileType(FileType::CppSource);
    editor.loadContent(mMainContent);
    editor.setCppParser(mParser);
    connect(&editor, &Editor::openFileRequested, &context,
            [&target](const QString &, FileType, const QString &,
                      const QSynedit::CharPos &caretPos) {
        target = caretPos;
    });

    auto positionOf = [&](const QString &lineText,
                          const QString &identifier) -> QSynedit::CharPos {
        int line = mMainContent.indexOf(lineText);
        if (line < 0)
            return {-1, -1};
        int ch = lineText.indexOf(identifier);
        if (ch < 0)
            return {-1, -1};
        return QSynedit::CharPos{ch, line};
    };
    auto checkGoto = [&](bool definition, const QString &lineText,
                         const QString &identifier, const QString &expectedLineText) {
        target = {-1, -1};
        QSynedit::CharPos pos = positionOf(lineText, identifier);
        QVERIFY2(pos.line >= 0, lineText.toUtf8().constData());
        if (definition)
            editor.gotoDefinition(pos);
        else
            editor.gotoDeclaration(pos);
        int expectedLine = expectedLineText.isEmpty()
                ? -1 : mMainContent.indexOf(expectedLineText);
        QCOMPARE(target.line, expectedLine);
    };

    const QString useLine = "int use() { return global + red + MACRO_VALUE; }";
    checkGoto(true, useLine, "global", "int global;");
    checkGoto(false, useLine, "global", "int global;");
    checkGoto(true, useLine, "red", "enum Color { red, green };");
    checkGoto(true, useLine, "MACRO_VALUE", "#define MACRO_VALUE 1");
    checkGoto(true, "IntAlias aliasValue;", "IntAlias", "typedef int IntAlias;");
    checkGoto(true, "DoubleAlias doubleValue;", "DoubleAlias", "using DoubleAlias = double;");
    checkGoto(true, "int namespaceValue = Short::value;", "Short",
              "namespace Short = LongName;");
    checkGoto(true, "    int local = param;", "param", "void withParam(int param) {");
    checkGoto(true, "    return local;", "local", "    int local = param;");
    checkGoto(true, "    goto retry;", "retry", "    retry: ;");
    checkGoto(true, "struct Defaulted { Defaulted() = default; };", "Defaulted()",
              "struct Defaulted { Defaulted() = default; };");
    checkGoto(true, "int useExternal() { return external; }", "external", "");
    checkGoto(false, "int useExternal() { return external; }", "external",
              "extern int external;");
    checkGoto(true, "int useDeclared() { return declared(); }", "declared", "");
    checkGoto(false, "int useDeclared() { return declared(); }", "declared",
              "void declared();");
    checkGoto(true, "int useDeleted() { return deleted(); }", "deleted", "");
    checkGoto(true, "Forward *forwardValue;", "Forward", "");
    checkGoto(false, "Forward *forwardValue;", "Forward", "class Forward;");
}

void TestWidgets::test_goto_definition_prefers_current_file()
{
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
    const QString declarationFile = tmp.filePath("declaration.h");
    const QString definitionFile = tmp.filePath("definition.h");
    QVERIFY(writeLines(declarationFile, {"extern int value;"}));
    QVERIFY(writeLines(definitionFile, {"int value;"}));
    mMainFile = tmp.filePath("main.cpp");
    for (bool definitionInCurrentFile : {true, false}) {
        mMainContent = QStringList{
            definitionInCurrentFile ? "#include \"declaration.h\"" : "#include \"definition.h\"",
            definitionInCurrentFile ? "int value;" : "extern int value;",
            "int readValue() { return value; }"
        };
        QVERIFY(writeLines(mMainFile, mMainContent));
        mParser = std::make_shared<CppParser>();
        mParser->addIncludePath(tmp.path());
        mParser->addProjectFile(mMainFile);
        parseFileBlockingForTest(mParser, mMainFile, "");

        PStatement value = mParser->findStatementOf(mMainFile, "value", 2, 0);
        QVERIFY(value);
        QVERIFY(statementHasDefinition(value));
        QString expectedFile = definitionInCurrentFile ? mMainFile : definitionFile;
        int expectedLine = definitionInCurrentFile ? 1 : 0;
        QCOMPARE(value->definition.fileName, expectedFile);
        QCOMPARE(value->definition.range.start.line, expectedLine);

        Editor editor;
        editor.setEditorSettings(&pSettings->editor());
        editor.setColorManager(mColorManager.get());
        editor.setFilename(mMainFile);
        editor.setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
        editor.setIndenter(std::make_shared<QSynedit::CppIndenter>());
        editor.applySettings();
        editor.setFileType(FileType::CppSource);
        editor.loadContent(mMainContent);
        editor.setCppParser(mParser);
        QString targetFile;
        QSynedit::CharPos target{-1, -1};
        QObject context;
        connect(&editor, &Editor::openFileRequested, &context,
                [&targetFile, &target](const QString &fileName, FileType, const QString &,
                                       const QSynedit::CharPos &caretPos) {
            targetFile = fileName;
            target = caretPos;
        });
        editor.gotoDefinition({(int)mMainContent[2].lastIndexOf("value"), 2});
        QCOMPARE(targetFile, expectedFile);
        QCOMPARE(target.line, expectedLine);
    }
}

void TestWidgets::test_ctrl_hover_uses_pointing_hand_cursor()
{
    Editor editor;
    editor.setEditorSettings(&pSettings->editor());
    editor.setColorManager(mColorManager.get());
    editor.setFilename(mMainFile);
    editor.setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor.setIndenter(std::make_shared<QSynedit::CppIndenter>());
    editor.applySettings();
    editor.setFileType(FileType::CppSource);
    editor.loadContent(mMainContent);
    editor.setCppParser(mParser);
    QTest::qWait(50);
    QTRY_VERIFY_WITH_TIMEOUT(!mParser->parsing(), 10000);
    PStatement classStatement = mParser->findStatement("Foo");
    QVERIFY(classStatement);
    QSynedit::CharPos classPos{6, statementDeclarationForNavigation(classStatement, mMainFile).range.start.line};
    QPoint point = editor.displayCoordToPixels(editor.bufferToDisplayPos(classPos))
            + QPoint(editor.spaceWidth() / 2, 2);
    QMouseEvent event(QEvent::MouseMove, point, Qt::NoButton, Qt::NoButton,
                      Qt::ControlModifier);
    QApplication::sendEvent(editor.viewport(), &event);
    QCOMPARE(editor.viewport()->cursor().shape(), Qt::PointingHandCursor);
}

void TestWidgets::test_function_tip_class()
{
    Editor editor;
    editor.setEditorSettings(&pSettings->editor());
    editor.setColorManager(mColorManager.get());
    editor.setFilename(mMainFile);
    editor.setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor.setIndenter(std::make_shared<QSynedit::CppIndenter>());
    editor.applySettings();
    editor.setFileType(FileType::CppSource);
    editor.loadContent(mMainContent);
    editor.setCppParser(mParser);
    PStatement classStatement = mParser->findStatementOf(mMainFile, QStringList{"Foo"}, 0, 0);
    QVERIFY(classStatement);
    QSynedit::CharPos classPos{6, statementDeclarationForNavigation(classStatement, mMainFile).range.start.line};
    QString hint = editor.getParserHint({"Foo"}, classPos);
    QVERIFY(hint.trimmed().startsWith("Foo"));
    QVERIFY(!hint.contains("constructor"));
}

void TestWidgets::test_function_tip_filters_and_ranks_overloads()
{
    const QString fileName = "/tmp/function_tip_overloads.cpp";
    const QStringList content{
        "struct First {};",
        "template<typename T, typename U> struct Pair {};",
        "template<typename T> T make();",
        "void select(First first, int value);",
        "void select(Pair<int, int> pair, int value);",
        "void select(const char *text, int value);",
        "void select(int first, int value = 42);",
        "void select(double first, double value);",
        "void select(First first);",
        "const char *text;",
        "int number;",
        "void test() {",
        "    select(text, 0);",
        "    select(number, 0);",
        "    select(make<Pair<int, int>>(), 0);",
        "    select(unknown, 0);",
        "}"
    };
    PCppParser parser = std::make_shared<CppParser>();
    parser->setOnGetFileStream([&content](const QString &, QStringList &buffer, int &) {
        buffer = content;
        return true;
    }, [](const QString &) { return 1; });
    parser->addProjectFile(fileName);
    parseFileBlockingForTest(parser, fileName, "");

    PStatement scope = parser->findScopeStatement(fileName, 12, 0);
    QVector<TypeInfo> evaluatedArguments;
    QVERIFY(parser->evalArgumentList(fileName, "()", scope, evaluatedArguments));
    QVERIFY(evaluatedArguments.isEmpty());
    QVERIFY(parser->evalArgumentList(
                fileName, "(make<Pair<int, int>>(), 0)", scope, evaluatedArguments));
    QCOMPARE(evaluatedArguments.count(), 2);
    QCOMPARE(evaluatedArguments[0].qualifiedName, "Pair");
    QCOMPARE(evaluatedArguments[0].templateArguments.count(), 2);
    QCOMPARE(evaluatedArguments[1].qualifiedName, "int");
    QVERIFY(!parser->evalArgumentList(fileName, "(unknown, 0)", scope, evaluatedArguments));
    QVERIFY(evaluatedArguments.isEmpty());

    Editor editor;
    editor.setEditorSettings(&pSettings->editor());
    editor.setColorManager(mColorManager.get());
    editor.setFilename(fileName);
    editor.setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor.setIndenter(std::make_shared<QSynedit::CppIndenter>());
    editor.applySettings();
    editor.setFileType(FileType::CppSource);
    editor.loadContent(content);
    editor.setCppParser(parser);
    FunctionTooltipWidget tooltip;
    editor.setFunctionTooltip(&tooltip);
    QLabel *label = tooltip.findChild<QLabel *>();
    QVERIFY(label);

    int line = content.indexOf("    select(text, 0);");
    QVERIFY(line >= 0);
    editor.setCaretPos({(int)content[line].indexOf('(') + 1, line});
    QVERIFY(QMetaObject::invokeMethod(&editor, "onFunctionTipsTimer", Qt::DirectConnection));
    QCOMPARE(tooltip.tipCount(), 6);

    tooltip.show();
    editor.setCaretPos({(int)content[line].indexOf(','), line});
    QVERIFY(QMetaObject::invokeMethod(&editor, "onFunctionTipsTimer", Qt::DirectConnection));
    QCOMPARE(tooltip.tipCount(), 1);
    QVERIFY(label->text().contains("const char"));
    QCOMPARE(tooltip.paramIndex(), 0);

    editor.setCaretPos({(int)content[line].indexOf(',') + 1, line});
    QVERIFY(QMetaObject::invokeMethod(&editor, "onFunctionTipsTimer", Qt::DirectConnection));
    QCOMPARE(tooltip.tipCount(), 1);
    QVERIFY(label->text().contains("const char"));

    line = content.indexOf("    select(number, 0);");
    QVERIFY(line >= 0);
    editor.setCaretPos({(int)content[line].indexOf(',') + 1, line});
    QVERIFY(QMetaObject::invokeMethod(&editor, "onFunctionTipsTimer", Qt::DirectConnection));
    QCOMPARE(tooltip.tipCount(), 2);
    QVERIFY(label->text().contains("int"));
    QVERIFY(label->text().contains("value = 42"));
    QVERIFY(!label->text().contains("double"));
    tooltip.nextTip();
    QVERIFY(label->text().contains("double"));

    line = content.indexOf("    select(make<Pair<int, int>>(), 0);");
    QVERIFY(line >= 0);
    editor.setCaretPos({(int)content[line].lastIndexOf(',') + 1, line});
    QVERIFY(QMetaObject::invokeMethod(&editor, "onFunctionTipsTimer", Qt::DirectConnection));
    QCOMPARE(tooltip.tipCount(), 1);
    QVERIFY(label->text().contains("Pair"));
    QCOMPARE(tooltip.paramIndex(), 1);

    line = content.indexOf("    select(unknown, 0);");
    QVERIFY(line >= 0);
    editor.setCaretPos({(int)content[line].indexOf(',') + 1, line});
    QVERIFY(QMetaObject::invokeMethod(&editor, "onFunctionTipsTimer", Qt::DirectConnection));
    QCOMPARE(tooltip.tipCount(), 6);
}

void TestWidgets::test_completion_match_sort_and_ranges()
{
    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setIgnoreCase(true);
    popup.setRecordUsage(false);
    popup.setSortByScope(false);

    auto addCmd = [&](const QString &cmd) {
        popup.mFullCompletionStatementList.append(
                    StatementFactory::create(StatementKind::Function, PStatement(), cmd, QStringLiteral("ns::") + cmd));
    };
    addCmd(QStringLiteral("acorn"));
    addCmd(QStringLiteral("a_card"));
    addCmd(QStringLiteral("xac"));
    addCmd(QStringLiteral("zzzzzz"));

    popup.filterList(QStringLiteral("ac"));
    popup.mModel->notifyUpdated();

    QCOMPARE(popup.mCompletionStatementList.size(), 3);
    // Scores for filter "ac": acorn (span 2, firstLen 2, totalPos 1) first;
    // xac (span 2, firstLen 2, totalPos 3) second; a_card (span 3) third
    QCOMPARE(popup.mCompletionStatementList[0]->command, QStringLiteral("acorn"));
    QCOMPARE(popup.mCompletionStatementList[1]->command, QStringLiteral("xac"));
    QCOMPARE(popup.mCompletionStatementList[2]->command, QStringLiteral("a_card"));

    QCOMPARE(popup.mMatchRowOffsets.size(), 4);
    QCOMPARE(popup.mMatchRowOffsets.first(), 0);
    QCOMPARE(popup.mMatchRowOffsets.last(), popup.mMatchRanges.size());

    auto rowRanges = [&](int row) {
        QVector<MatchRange> out;
        for (int i = popup.mMatchRowOffsets.at(row); i < popup.mMatchRowOffsets.at(row + 1); ++i)
            out.append(popup.mMatchRanges.at(i));
        return out;
    };
    const QVector<MatchRange> r0 = rowRanges(0);
    QCOMPARE(r0.size(), 1);
    QCOMPARE(r0[0].start, quint16(0));
    QCOMPARE(r0[0].end, quint16(2));
    const QVector<MatchRange> r2 = rowRanges(2);
    QCOMPARE(r2.size(), 2);
    QCOMPARE(r2[0].start, quint16(0));
    QCOMPARE(r2[0].end, quint16(1));
    QCOMPARE(r2[1].start, quint16(2));
    QCOMPARE(r2[1].end, quint16(3));

    // empty filter phrase returns all candidates with empty highlight slices
    popup.filterList(QString());
    QCOMPARE(popup.mCompletionStatementList.size(), popup.mFullCompletionStatementList.size());
    QCOMPARE(popup.mMatchRowOffsets.size(), popup.mCompletionStatementList.size() + 1);
    QVERIFY(rowRanges(0).isEmpty());
}

void TestWidgets::test_completion_usage_sorting_uses_persistent_counts()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    SettingsPersistor persistor(tmp.filePath(QStringLiteral("cfg.ini")));
    DirSettings dirSettings(&persistor);
    SymbolUsageManager usageManager(&dirSettings);
    usageManager.updateUsage(QStringLiteral("nsA::foo"), 2);
    usageManager.updateUsage(QStringLiteral("nsB::foo"), 15);

    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setSymbolUsageManager(&usageManager);
    popup.setRecordUsage(true);
    popup.setSortByScope(false);
    popup.setIgnoreCase(true);

    for (const QString &fn : {QStringLiteral("nsA::foo"), QStringLiteral("nsB::foo"), QStringLiteral("nsC::foo")}) {
        popup.mFullCompletionStatementList.append(
                    StatementFactory::create(StatementKind::Function, PStatement(), QStringLiteral("foo"), fn));
    }

    popup.filterList(QStringLiteral("foo"));
    QCOMPARE(popup.mCompletionStatementList.size(), 3);
    QCOMPARE(popup.mCompletionStatementList[0]->fullName, QStringLiteral("nsB::foo"));

    // mRecordUsage=true with no SymbolUsageManager attached must still sort safely without crash
    CodeCompletionPopup noManagerPopup(mColorManager.get(), nullptr);
    noManagerPopup.setRecordUsage(true);
    noManagerPopup.setIgnoreCase(true);
    for (const QString &fn : {QStringLiteral("nsA::foo"), QStringLiteral("nsB::foo")}) {
        noManagerPopup.mFullCompletionStatementList.append(
                    StatementFactory::create(StatementKind::Function, PStatement(), QStringLiteral("foo"), fn));
    }
    noManagerPopup.filterList(QStringLiteral("foo"));
    QCOMPARE(noManagerPopup.mCompletionStatementList.size(), 2);
    QCOMPARE(popup.mCompletionStatementList[1]->fullName, QStringLiteral("nsA::foo"));
    QCOMPARE(popup.mCompletionStatementList[2]->fullName, QStringLiteral("nsC::foo"));
}

void TestWidgets::test_function_tip_function_pointer_and_typedef()
{
    const QString fileName = QStringLiteral("fnptr_tip.cpp");
    const QStringList content{
        "typedef int (*FnP)(int a, double b);",
        "typedef void FnSig(int a, double b);",
        "int (*rawFp)(int a, double b);",
        "FnP namedFp;",
        "FnSig *sigFp;",
        "void testFn() {",
        "    rawFp(1, 2.0);",
        "    namedFp(1, 2.0);",
        "    sigFp(1, 2.0);",
        "}"
    };
    PCppParser parser = std::make_shared<CppParser>();
    parser->setOnGetFileStream([&content](const QString &, QStringList &buffer, int &) {
        buffer = content;
        return true;
    }, [](const QString &) { return 1; });
    parser->addProjectFile(fileName);
    parseFileBlockingForTest(parser, fileName, "");

    Editor editor;
    editor.setEditorSettings(&pSettings->editor());
    editor.setColorManager(mColorManager.get());
    editor.setFilename(fileName);
    editor.setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor.setIndenter(std::make_shared<QSynedit::CppIndenter>());
    editor.applySettings();
    editor.setFileType(FileType::CppSource);
    editor.loadContent(content);
    editor.setCppParser(parser);
    FunctionTooltipWidget tooltip;
    editor.setFunctionTooltip(&tooltip);
    QLabel *label = tooltip.findChild<QLabel *>();
    QVERIFY(label);

    for (const char *callee : {"rawFp", "namedFp", "sigFp"}) {
        const QString lineText = QString::fromLatin1("    ") + callee + "(1, 2.0);";
        const int line = content.indexOf(lineText);
        QVERIFY(line >= 0);
        // first argument position
        editor.setCaretPos({(int)lineText.indexOf('(') + 1, line});
        QVERIFY(QMetaObject::invokeMethod(&editor, "onFunctionTipsTimer", Qt::DirectConnection));
        QCOMPARE(tooltip.tipCount(), 1);
        const QString plain = QTextDocumentFragment::fromHtml(label->text()).toPlainText();
        QVERIFY2(plain.contains("int a") && plain.contains("double b"),
                 qPrintable(QString(callee) + " tip: " + plain));

        // second argument position after comma
        editor.setCaretPos({(int)lineText.indexOf(',') + 1, line});
        QVERIFY(QMetaObject::invokeMethod(&editor, "onFunctionTipsTimer", Qt::DirectConnection));
        QCOMPARE(tooltip.tipCount(), 1);
        QCOMPARE(tooltip.paramIndex(), 1);
    }
}

void TestWidgets::test_function_tip_const_noarg_function()
{
    FunctionTooltipWidget tooltip;
    tooltip.addTip("back", "std::queue::back", "const_reference", {}, "const");
    tooltip.updateTip();
    QLabel *label = tooltip.findChild<QLabel *>();
    QVERIFY(label);
    QCOMPARE(label->text(), QString("const_reference back() const"));

    FunctionTooltipWidget variadicTooltip;
    variadicTooltip.addTip("log", "log", "void",
                           {"const char *format", "..."}, {});
    variadicTooltip.updateTip();
    QLabel *variadicLabel = variadicTooltip.findChild<QLabel *>();
    QVERIFY(variadicLabel);
    QCOMPARE(variadicLabel->text(), QString("void log( const char *format, ...)"));
}

void TestWidgets::test_function_tip_escapes_cpp_types()
{
    FunctionTooltipWidget tooltip;
    tooltip.addTip("append", "std::basic_string::append",
                   "basic_string<char, std::char_traits<char>, std::allocator<char>> &",
                   {"const std::pair<int, std::string> &value"}, "const");
    tooltip.updateTip();
    QLabel *label = tooltip.findChild<QLabel *>();
    QVERIFY(label);
    QCOMPARE(QTextDocumentFragment::fromHtml(label->text()).toPlainText(),
             QString("basic_string<char, std::char_traits<char>, std::allocator<char>> & "
                     "append( const std::pair<int, std::string> &value) const"));
}

void TestWidgets::test_rename_class_and_constructor()
{
    Editor editor;
    editor.setEditorSettings(&pSettings->editor());
    editor.setColorManager(mColorManager.get());
    editor.setFilename(mMainFile);
    editor.setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor.setIndenter(std::make_shared<QSynedit::CppIndenter>());
    editor.applySettings();
    editor.setFileType(FileType::CppSource);
    editor.loadContent(mMainContent);
    editor.setCppParser(mParser);
    PStatement classStatement = mParser->findStatementOf(mMainFile, QStringList{"Foo"}, 0, 0);
    QVERIFY(classStatement);
    QSynedit::CharPos classPos{6, statementDeclarationForNavigation(classStatement, mMainFile).range.start.line};
    QStringList expectedContent = mMainContent;
    for (QString &lineText : expectedContent)
        lineText.replace("Foo", "Bar");
    CppRefactor refactor;
    refactor.renameSymbol(&editor, classPos, "Bar");
    QCOMPARE(editor.content(), expectedContent);
}


void TestWidgets::test_rename_from_constructor()
{
    Editor editor;
    editor.setEditorSettings(&pSettings->editor());
    editor.setColorManager(mColorManager.get());
    editor.setFilename(mMainFile);
    editor.setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor.setIndenter(std::make_shared<QSynedit::CppIndenter>());
    editor.applySettings();
    editor.setFileType(FileType::CppSource);
    editor.loadContent(mMainContent);
    editor.setCppParser(mParser);
    PStatement classStatement = mParser->findStatementOf(mMainFile, QStringList{"Foo"}, 0, 0);
    QVERIFY(classStatement);
    PStatement constructorStatement = std::dynamic_pointer_cast<ScopeStatement>(classStatement)->children.value("Foo");
    QVERIFY(constructorStatement);
    QSynedit::CharPos constructorPos{2, statementDeclarationForNavigation(constructorStatement, mMainFile).range.start.line};
    QStringList expectedContent = mMainContent;
    for (QString &lineText : expectedContent)
        lineText.replace("Foo", "Bar");
    CppRefactor refactor;
    refactor.renameSymbol(&editor, constructorPos, "Bar");
    QCOMPARE(editor.content(), expectedContent);
}

void TestWidgets::test_format_specifier_color_scheme_fallback()
{
    QVERIFY(mColorManager->getDefine(SYNS_AttrStringFormatSpecifiers));
    QJsonObject number{
        {"foreground", "#ff112233"},
        {"bold", true}
    };
    PColorScheme scheme = ColorScheme::fromJson({{SYNS_AttrNumber, number}});
    QVERIFY(scheme);
    PColorSchemeItem item = scheme->items().value(SYNS_AttrStringFormatSpecifiers);
    QVERIFY(item);
    QCOMPARE(item->foreground(), QColor("#112233"));
    QVERIFY(item->bold());

    QJsonObject custom{
        {"foreground", "#ff445566"},
        {"italic", true}
    };
    scheme = ColorScheme::fromJson({{SYNS_AttrNumber, number},
                                   {SYNS_AttrStringFormatSpecifiers, custom}});
    item = scheme->items().value(SYNS_AttrStringFormatSpecifiers);
    QVERIFY(item);
    QCOMPARE(item->foreground(), QColor("#445566"));
    QVERIFY(item->italic());
}

void TestWidgets::test_editor_color_scheme_demo_parser_is_self_contained()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString iostream = tmp.filePath("iostream");
    const QString conio = tmp.filePath("conio.h");
    for (const QString &path : {iostream, conio}) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(path == iostream ? "int iostream_value;" : "int conio_value;");
        file.close();
    }

    const int previousDefault = pSettings->compilerSets().defaultIndex();
    const CompilerSetList previousSets = pSettings->compilerSets().clearSets();
    auto restoreCompilerSets = finally([this, previousDefault, previousSets] {
        pSettings->compilerSets().clearSets();
        for (const PCompilerSet &set : previousSets)
            pSettings->compilerSets().addSet(set);
        pSettings->compilerSets().setDefaultIndex(previousDefault);
    });
    PCompilerSet compilerSet = pSettings->compilerSets().addSet();
    compilerSet->CppIncludeDirs().append(tmp.path());
    pSettings->compilerSets().setDefaultIndex(0);

    EditorColorSchemeWidget widget(mColorManager.get(), "Color", "Editor", nullptr);
    Editor *demo = widget.findChild<Editor *>("editDemo");
    QVERIFY(demo);
    const PCppParser &parser = demo->parser();
    QVERIFY(parser);
    QVERIFY(parser->includePaths().isEmpty());

    // addIncludePath is configuration-only and must run after resetForReuse, never on a
    // cached active parser. Seed a completed no-path parse to cover the race explicitly.
    parseFileBlockingForTest(parser, demo->filename(), "");
    QVERIFY(parser->includePaths().isEmpty());

    parser->resetForReuse();
    QVERIFY(parser->includePaths().isEmpty());
    parser->addIncludePath(tmp.path());
    parseFileBlockingForTest(parser, demo->filename(), "");
    QVERIFY(parser->findStatement("iostream_value"));
    QVERIFY(parser->findStatement("conio_value"));
}

void TestWidgets::test_class_browser_current_file_change_clears_immediately()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{"struct A { int member; };"};
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(mParser, "first.cpp", "");
    ClassBrowserModel model;
    model.setParser(mParser);
    model.setCurrentFile("first.cpp");
    model.fillStatements();
    QVERIFY(model.rowCount({}) > 0);

    model.setCurrentFile("second.cpp");
    QCOMPARE(model.currentFile(), QString("second.cpp"));
    QCOMPARE(model.rowCount({}), 0);
}

void TestWidgets::test_class_browser_does_not_own_parser()
{
    PCppParser parser = std::make_shared<CppParser>();
    std::weak_ptr<CppParser> weakParser = parser;
    ClassBrowserModel model;
    model.setParser(parser);
    QCOMPARE(model.parser(), parser);

    parser.reset();

    QVERIFY(weakParser.expired());
    QVERIFY(!model.parser());
    model.fillStatements();
    QCOMPARE(model.rowCount({}), 0);
}

void TestWidgets::test_class_browser_anonymous_typedef_type()
{
    const QString fileName = "anonymous_typedef.cpp";
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{"typedef struct { int xxx; } Test;"};
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(mParser, fileName, "");

    ClassBrowserModel model;
    model.setParser(mParser);
    model.setCurrentFile(fileName);
    model.fillStatements();
    QModelIndex type;
    for (int row = 0; row < model.rowCount({}); ++row) {
        QModelIndex candidate = model.index(row, 0, {});
        auto node = static_cast<ClassBrowserNode *>(candidate.internalPointer());
        if (node && node->statement
                && node->statement->command.startsWith("__RED_PANDA_IDE__")
                && node->statement->kind == StatementKind::Class) {
            type = candidate;
            break;
        }
    }
    QVERIFY(type.isValid());
    QCOMPARE(model.data(type, Qt::DisplayRole).toString(), QString("anonymous"));
    QVERIFY(findNode(model, type, "xxx").isValid());
}

void TestWidgets::test_class_browser_anonymous_type_sorting()
{
    const QString fileName = "anonymous_sorting.cpp";
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "struct ZNamed {};",
            "struct { int first; } firstValue;",
            "class { int second; } secondValue;",
            "union { int third; } thirdValue;",
            "struct ANamed {};",
            "enum { fourth } fourthValue;",
            "enum NamedEnum { enumValue };",
            "enum class { fifth } fifthValue;",
            "enum class NamedScopedEnum { scopedValue };",
            "struct { int sixth; } sixthValue; struct { int seventh; } seventhValue;"
        };
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(mParser, fileName, "");

    ClassBrowserModel model;
    model.setParser(mParser);
    model.setCurrentFile(fileName);
    bool oldSortAlpha = pSettings->ui().classBrowserSortAlpha();
    bool oldSortType = pSettings->ui().classBrowserSortType();
    auto restoreSettings = finally([oldSortAlpha, oldSortType] {
        pSettings->ui().setClassBrowserSortAlpha(oldSortAlpha);
        pSettings->ui().setClassBrowserSortType(oldSortType);
    });
    pSettings->ui().setClassBrowserSortType(true);
    for (bool sortAlpha : {true, false}) {
        pSettings->ui().setClassBrowserSortAlpha(sortAlpha);
        model.fillStatements();
        QHash<StatementKind, QList<PStatement>> groups;
        for (int row = 0; row < model.rowCount({}); ++row) {
            QModelIndex index = model.index(row, 0, {});
            auto node = static_cast<ClassBrowserNode *>(index.internalPointer());
            QVERIFY(node && node->statement);
            StatementKind kind = node->statement->kind;
            if (kind == StatementKind::Class || kind == StatementKind::EnumType
                    || kind == StatementKind::EnumClassType)
                groups[kind].append(node->statement);
            if (row > 0) {
                auto previous = static_cast<ClassBrowserNode *>(
                            model.index(row - 1, 0, {}).internalPointer());
                QVERIFY(previous->statement->kind <= kind);
            }
        }

        struct ExpectedGroup {
            StatementKind kind;
            QList<int> lines;
            int anonymousCount;
        };
        QVector<ExpectedGroup> expectedGroups;
        if (sortAlpha) {
            expectedGroups = {
                {StatementKind::Class, {1, 2, 3, 9, 9, 4, 0}, 5},
                {StatementKind::EnumType, {5, 6}, 1},
                {StatementKind::EnumClassType, {7, 8}, 1}
            };
        } else {
            expectedGroups = {
                {StatementKind::Class, {0, 1, 2, 3, 4, 9, 9}, 0},
                {StatementKind::EnumType, {5, 6}, 0},
                {StatementKind::EnumClassType, {7, 8}, 0}
            };
        }
        for (const auto &expected : expectedGroups) {
            const QList<PStatement> statements = groups.value(expected.kind);
            QCOMPARE(statements.count(), expected.lines.count());
            for (int i = 0; i < expected.lines.count(); ++i) {
                SourcePosition position = statementDefinitionForNavigation(
                            statements[i]).range.start;
                QCOMPARE(position.line, expected.lines[i]);
                if (sortAlpha) {
                    QCOMPARE(statements[i]->command.startsWith("__RED_PANDA_IDE__"),
                             i < expected.anonymousCount);
                }
                if (i > 0 && (!sortAlpha || i < expected.anonymousCount)) {
                    SourcePosition previous = statementDefinitionForNavigation(
                                statements[i - 1]).range.start;
                    QVERIFY(previous == position || previous < position);
                }
            }
        }
    }

    pSettings->ui().setClassBrowserSortType(false);
    pSettings->ui().setClassBrowserSortAlpha(true);
    model.fillStatements();
    int anonymousCount = 0;
    bool namedSeen = false;
    for (int row = 0; row < model.rowCount({}); ++row) {
        auto node = static_cast<ClassBrowserNode *>(
                    model.index(row, 0, {}).internalPointer());
        QVERIFY(node && node->statement);
        if (node->statement->command.startsWith("__RED_PANDA_IDE__")) {
            QVERIFY(!namedSeen);
            ++anonymousCount;
        } else {
            namedSeen = true;
        }
    }
    QCOMPARE(anonymousCount, 7);
}

void TestWidgets::test_class_browser_sort_key_priority()
{
    const QString fileName = "sort_key_priority.cpp";
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "struct Zebra {};",
            "struct Alpha {};",
            "void Beta() {}",
            "struct Beta {};",
            "void Beta(int value) {}",
            "struct SameLine {}; struct Aardvark {};",
            "typedef enum tagDeviceState { dsIdle } DeviceState;"
        };
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(mParser, fileName, "");

    bool oldSortAlpha = pSettings->ui().classBrowserSortAlpha();
    bool oldSortType = pSettings->ui().classBrowserSortType();
    auto restoreSettings = finally([oldSortAlpha, oldSortType] {
        pSettings->ui().setClassBrowserSortAlpha(oldSortAlpha);
        pSettings->ui().setClassBrowserSortType(oldSortType);
    });
    ClassBrowserModel model;
    model.setParser(mParser);
    model.setCurrentFile(fileName);

    auto key = [](const char *name, StatementKind kind, int line, int ch = 0) {
        return QString("%1#%2@%3:%4").arg(name).arg(static_cast<int>(kind))
                .arg(line).arg(ch);
    };
    const QString zebra = key("Zebra", StatementKind::Class, 0);
    const QString alpha = key("Alpha", StatementKind::Class, 1);
    const QString betaFunction = key("Beta", StatementKind::Function, 2);
    const QString betaClass = key("Beta", StatementKind::Class, 3);
    const QString betaFunctionInt = key("Beta", StatementKind::Function, 4);
    const QString sameLine = key("SameLine", StatementKind::Class, 5);
    const QString aardvark = key("Aardvark", StatementKind::Class, 5, 20);
    const QString deviceState = key("DeviceState", StatementKind::Typedef, 6);
    const QString tagDeviceState = key("tagDeviceState", StatementKind::EnumType, 6, 8);

    auto actualKeys = [&] {
        QStringList result;
        for (int row = 0; row < model.rowCount({}); ++row) {
            auto node = static_cast<ClassBrowserNode *>(
                        model.index(row, 0, {}).internalPointer());
            Q_ASSERT(node && node->statement);
            SourcePosition position = statementDeclarationForNavigation(
                        node->statement, fileName).range.start;
            result.append(key(node->statement->command.toUtf8().constData(),
                              node->statement->kind, position.line, position.column));
        }
        return result;
    };
    const struct {
        bool sortAlpha;
        bool sortType;
        QStringList expected;
    } cases[] = {
        {false, false, {zebra, alpha, betaFunction, betaClass, betaFunctionInt,
                        sameLine, aardvark, deviceState, tagDeviceState}},
        {true, false, {aardvark, alpha, betaFunction, betaClass, betaFunctionInt,
                       deviceState, sameLine, tagDeviceState, zebra}},
        {false, true, {zebra, alpha, betaClass, sameLine, aardvark,
                       tagDeviceState, deviceState, betaFunction, betaFunctionInt}},
        {true, true, {aardvark, alpha, betaClass, sameLine, zebra,
                      tagDeviceState, deviceState, betaFunction, betaFunctionInt}},
    };
    for (const auto &testCase : cases) {
        pSettings->ui().setClassBrowserSortAlpha(testCase.sortAlpha);
        pSettings->ui().setClassBrowserSortType(testCase.sortType);
        model.fillStatements();
        QStringList actual = actualKeys();
        QCOMPARE(actual, testCase.expected);
        model.fillStatements();
        QCOMPARE(actualKeys(), actual);
    }
}

void TestWidgets::test_class_browser_sort_uses_current_file_positions()
{
    const QString contextFile = "sort_context.h";
    const QString currentFile = "sort_current.cpp";
    mParser->setOnGetFileStream([contextFile](const QString &fileName, QStringList &buffer, int &) {
        if (fileName == contextFile) {
            buffer = QStringList{
                "class B { public: void b(); };",
                "class A {",
                "public:",
                "    void a();",
                "",
                "    void z();",
                "};"
            };
        } else {
            buffer = QStringList{
                "void A::z() {}",
                "void A::a() {}",
                "void B::b() {}",
                "struct Local {};"
            };
        }
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(mParser, currentFile, contextFile);

    bool oldSortAlpha = pSettings->ui().classBrowserSortAlpha();
    bool oldSortType = pSettings->ui().classBrowserSortType();
    auto restoreSettings = finally([oldSortAlpha, oldSortType] {
        pSettings->ui().setClassBrowserSortAlpha(oldSortAlpha);
        pSettings->ui().setClassBrowserSortType(oldSortType);
    });
    pSettings->ui().setClassBrowserSortAlpha(false);
    pSettings->ui().setClassBrowserSortType(false);
    ClassBrowserModel model;
    model.setParser(mParser);
    model.setCurrentFile(currentFile);
    model.fillStatements();

    QCOMPARE(childCommandList(model, {}), (QStringList{"A", "B", "Local"}));
    QCOMPARE(childCommandList(model, findNode(model, {}, "A")), (QStringList{"z", "a"}));
    QCOMPARE(childCommandList(model, findNode(model, {}, "B")), (QStringList{"b"}));
}

void TestWidgets::test_class_browser_macros_sort_first()
{
    const QString fileName = "macro_sorting.cpp";
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "namespace N {}",
            "#define VALUE 1",
            "struct S {};"
        };
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(mParser, fileName, "");

    bool oldSortAlpha = pSettings->ui().classBrowserSortAlpha();
    bool oldSortType = pSettings->ui().classBrowserSortType();
    auto restoreSettings = finally([oldSortAlpha, oldSortType] {
        pSettings->ui().setClassBrowserSortAlpha(oldSortAlpha);
        pSettings->ui().setClassBrowserSortType(oldSortType);
    });
    pSettings->ui().setClassBrowserSortAlpha(true);
    pSettings->ui().setClassBrowserSortType(true);
    ClassBrowserModel model;
    model.setParser(mParser);
    model.setCurrentFile(fileName);
    model.fillStatements();
    QVERIFY(model.rowCount({}) >= 3);
    auto first = static_cast<ClassBrowserNode *>(model.index(0, 0, {}).internalPointer());
    QVERIFY(first && first->statement);
    QCOMPARE(first->statement->kind, StatementKind::Preprocessor);
    QCOMPARE(first->statement->command, QString("VALUE"));
}

void TestWidgets::test_anonymous_type_lookup_completion_and_eval()
{
    const QString fileName = "anonymous_lookup.cpp";
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "typedef struct { int xxx; } Test;",
            "struct { int yyy; } value;",
            "enum { red } color;",
            "Test test;",
            "int use() { return test.xxx + value.yyy; }"
        };
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(mParser, fileName, "");

    PStatement alias = mParser->findStatement("Test");
    PStatement variable = mParser->findStatement("value");
    PStatement color = mParser->findStatement("color");
    PStatement red = mParser->findStatement("red");
    QVERIFY(alias && variable && color);
    QVERIFY(red && red->kind == StatementKind::Enum);
    QString aliasTypeName = std::dynamic_pointer_cast<Statement>(alias)->typeInfo.qualifiedName;
    QString variableTypeName = std::dynamic_pointer_cast<Statement>(variable)->typeInfo.qualifiedName;
    QString enumTypeName = std::dynamic_pointer_cast<Statement>(color)->typeInfo.qualifiedName;
    PStatement aliasType = mParser->findStatement(aliasTypeName);
    PStatement variableType = mParser->findStatement(variableTypeName);
    PStatement enumType = mParser->findStatement(enumTypeName);
    QVERIFY(aliasType && aliasType->kind == StatementKind::Class);
    QVERIFY(variableType && variableType->kind == StatementKind::Class);
    QVERIFY(enumType && enumType->kind == StatementKind::EnumType);

    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setParser(mParser);
    QVERIFY(completionNames(popup, "test", fileName).contains("xxx"));
    QVERIFY(completionNames(popup, "value", fileName).contains("yyy"));
    QVERIFY(completionNames(popup, "", fileName, CodeCompletionType::Normal,
                            "", "red", {}, 4).contains("red"));

    PStatement scope = mParser->findScopeStatement(fileName, 4, 14);
    QVERIFY(scope);
    QStringList aliasMemberExpression{"test", ".", "xxx"};
    QStringList variableMemberExpression{"value", ".", "yyy"};
    QStringList colorExpression{"color"};
    QCOMPARE(mParser->evalExpression(fileName, aliasMemberExpression, scope).type.toString(), "int");
    QCOMPARE(mParser->evalExpression(fileName, variableMemberExpression, scope).type.toString(), "int");
    QCOMPARE(mParser->evalExpression(fileName, colorExpression, scope).type.declaration.lock(),
             enumType);

    parseFileBlockingForTest(mParser, fileName, "");
    PStatement reparsedAlias = mParser->findStatement("Test");
    QVERIFY(reparsedAlias);
    QCOMPARE(std::dynamic_pointer_cast<Statement>(reparsedAlias)->typeInfo.qualifiedName,
             aliasTypeName);
}

void TestWidgets::test_elaborated_struct_member_completion()
{
    const QString fileName = "elaborated_struct.cpp";
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "struct Node {",
            "    int xxx;",
            "    struct Node *next;",
            "};",
            "int main() {",
            "    struct Node zzz;",
            "    zzz.",
            "}"
        };
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(mParser, fileName, "");

    PStatement node = mParser->findStatement("Node");
    QVERIFY(node && node->kind == StatementKind::Class);
    QVERIFY(mParser->findStatement("Node::xxx"));
    QVERIFY(mParser->findStatement("Node::next"));
    QVERIFY(mParser->findStatementOf(fileName, "zzz", 6, 0));

    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setParser(mParser);
    QCOMPARE(completionNames(popup, "zzz", fileName, CodeCompletionType::Normal,
                             {}, {}, {}, 6),
             QSet<QString>({"xxx", "next"}));

    PStatement scope = mParser->findScopeStatement(fileName, 6, 0);
    QStringList expression{"zzz", ".", "next"};
    EvalResult evaluated = mParser->evalExpression(fileName, expression, scope);
    QVERIFY(evaluated.isValid());
    QCOMPARE(evaluated.type.declaration.lock(), node);
    QCOMPARE(evaluated.type.derivations.count(), 1);
    QCOMPARE(evaluated.type.derivations.first().kind, TypeDerivationKind::Pointer);

    ClassBrowserModel model;
    model.setParser(mParser);
    model.setCurrentFile(fileName);
    model.fillStatements();
    QModelIndex nodeIndex = findNode(model, {}, "Node");
    QVERIFY(nodeIndex.isValid());
    QCOMPARE(childCommands(model, nodeIndex), QSet<QString>({"xxx", "next"}));
}

void TestWidgets::test_named_struct_typedef_lookup_completion_and_class_browser()
{
    const QString fileName = "named_struct_typedef.cpp";
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "typedef struct Node {",
            "    int xxx;",
            "    struct Node *next;",
            "} Node, *PNode;",
            "int main() {",
            "    Node yyy;",
            "    struct Node zzz;",
            "    PNode pointer = &yyy;",
            "}"
        };
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(mParser, fileName, "");

    PStatement node = mParser->findStatement("Node");
    QVERIFY(node && node->kind == StatementKind::Class);
    QVERIFY(mParser->findStatement("Node::xxx"));
    QVERIFY(mParser->findStatement("Node::next"));
    QVERIFY(mParser->findStatement("PNode"));
    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setParser(mParser);
    for (const QString &receiver : {QString("yyy"), QString("zzz")}) {
        QCOMPARE(completionNames(popup, receiver, fileName, CodeCompletionType::Normal,
                                 {}, {}, {}, 7),
                 QSet<QString>({"xxx", "next"}));
    }
    QCOMPARE(completionNames(popup, "pointer", fileName, CodeCompletionType::Normal,
                             {}, {}, {}, 7, "->", {"a"}),
             QSet<QString>({"xxx", "next"}));

    ClassBrowserModel model;
    model.setParser(mParser);
    model.setCurrentFile(fileName);
    model.fillStatements();
    QModelIndex nodeIndex = findNode(model, {}, "Node");
    QVERIFY(nodeIndex.isValid());
    QCOMPARE(childCommands(model, nodeIndex), QSet<QString>({"xxx", "next"}));
}

void TestWidgets::test_unscoped_enum_completion_and_class_browser()
{
    const QString fileName = "enum_completion.cpp";
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "enum Color { red, green, blue };",
            "enum class Scoped { value };",
            "namespace N { enum Nested { nestedValue }; }",
            "struct ZOrdered { int alpha; };"
        };
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(mParser, fileName, "");

    CodeCompletionPopup popup(mColorManager.get(), nullptr);
    popup.setParser(mParser);
    QSet<QString> members = completionNames(popup, "Color", fileName,
            CodeCompletionType::Normal, "", "", {}, 0, "::", {"Color"});
    QVERIFY(members.contains("red") && members.contains("green") && members.contains("blue"));
    QVERIFY(completionNames(popup, "", fileName, CodeCompletionType::Normal,
                            "", "red").contains("red"));

    ClassBrowserModel model;
    model.setParser(mParser);
    model.setCurrentFile(fileName);
    model.fillStatements();
    QCOMPARE(model.rowCount({}), 4);
    QVERIFY(!findNode(model, {}, "red").isValid());
    QModelIndex color = findNode(model, {}, "Color");
    QVERIFY(color.isValid());
    QCOMPARE(model.rowCount(color), 3);
    QCOMPARE(childCommands(model, color), QSet<QString>({"red", "green", "blue"}));
    PStatement redStatement = mParser->findStatementOf(fileName, "red", 0, 0);
    QVERIFY(redStatement && redStatement->kind == StatementKind::Enum);
    QCOMPARE(model.modelIndexForStatement(redStatement), findNode(model, color, "red"));
    QModelIndex scoped = findNode(model, {}, "Scoped");
    QVERIFY(scoped.isValid());
    QCOMPARE(model.rowCount(scoped), 1);
    QCOMPARE(childCommands(model, scoped), QSet<QString>({"value"}));
    PStatement scopedValue = mParser->findStatementOf(
                fileName, QStringList{"Scoped", "::", "value"}, 0, 0);
    QVERIFY(scopedValue && scopedValue->kind == StatementKind::Enum);
    QCOMPARE(model.modelIndexForStatement(scopedValue), findNode(model, scoped, "value"));

    PStatement nestedType = mParser->findStatement("N::Nested");
    QVERIFY(nestedType);
    PStatement nestedValue = mParser->findStatementOf(
                fileName, QStringList{"N", "::", "Nested", "::", "nestedValue"}, 0, 0);
    QVERIFY(nestedValue && nestedValue->kind == StatementKind::Enum);
    QCOMPARE(std::dynamic_pointer_cast<Statement>(nestedValue)->typeInfo.qualifiedName,
             nestedType->fullName);
    QModelIndex nested = findNode(model, findNode(model, {}, "N"), "Nested");
    QVERIFY(nested.isValid());
    QCOMPARE(model.modelIndexForStatement(nestedValue),
             findNode(model, nested, "nestedValue"));

    QModelIndex ordered = findNode(model, {}, "ZOrdered");
    QVERIFY(ordered.isValid());
    QCOMPARE(model.rowCount(ordered), 1);
    QCOMPARE(childCommands(model, ordered), QSet<QString>({"alpha"}));
}

void TestWidgets::test_find_in_files_options_persistence()
{
    QTemporaryDir temporaryDir;
    QVERIFY(temporaryDir.isValid());
    QString filename = temporaryDir.filePath("ui.ini");
    {
        SettingsPersistor persistor(filename);
        UISettings settings(&persistor);
        settings.load();
        QVERIFY(!settings.findInFilesMatchCase());
        QVERIFY(!settings.findInFilesWholeWord());
        QVERIFY(!settings.findInFilesUseRegex());
        settings.setFindInFilesMatchCase(true);
        settings.setFindInFilesWholeWord(true);
        settings.setFindInFilesUseRegex(true);
        settings.save();
    }
    {
        SettingsPersistor persistor(filename);
        UISettings settings(&persistor);
        settings.load();
        QVERIFY(settings.findInFilesMatchCase());
        QVERIFY(settings.findInFilesWholeWord());
        QVERIFY(settings.findInFilesUseRegex());
        settings.setFindInFilesMatchCase(false);
        settings.setFindInFilesWholeWord(false);
        settings.setFindInFilesUseRegex(false);
        settings.save();
    }
    {
        SettingsPersistor persistor(filename);
        UISettings settings(&persistor);
        settings.load();
        QVERIFY(!settings.findInFilesMatchCase());
        QVERIFY(!settings.findInFilesWholeWord());
        QVERIFY(!settings.findInFilesUseRegex());
    }
}

void TestWidgets::test_line_number_text_editor_mismatch_format()
{
    LineNumberTextEditor editor;
    editor.setPlainText("first\nsecond\nthird");
    QColor errorColor(180, 20, 30);
    editor.highlightLine(1, errorColor);

    QTextCursor cursor(editor.document()->findBlockByLineNumber(1));
    cursor.select(QTextCursor::LineUnderCursor);
    QTextCharFormat format = cursor.charFormat();
    QCOMPARE(format.foreground().color(), errorColor);
    QCOMPARE(format.underlineColor(), errorColor);
    QCOMPARE(format.underlineStyle(), QTextCharFormat::WaveUnderline);
    QVERIFY(!format.hasProperty(QTextFormat::TextOutline));
    QCOMPARE(editor.mHighlightedLine, 1);
    QCOMPARE(editor.mHighlightedLineColor, errorColor);

    QTextCursor otherCursor(editor.document()->findBlockByLineNumber(0));
    otherCursor.select(QTextCursor::LineUnderCursor);
    QVERIFY(otherCursor.charFormat().underlineStyle() != QTextCharFormat::WaveUnderline);

    editor.clearFormat();
    QCOMPARE(editor.mHighlightedLine, -1);
    cursor.select(QTextCursor::LineUnderCursor);
    QCOMPARE(cursor.charFormat().underlineStyle(), QTextCharFormat::NoUnderline);

    editor.highlightLineNumber(0, errorColor);
    QCOMPARE(editor.mHighlightedLine, 0);
    editor.clearLineNumberHighlight();
    QCOMPARE(editor.mHighlightedLine, -1);
    QVERIFY(!editor.toPlainText().isEmpty());

    editor.highlightLineNumber(0, errorColor);
    editor.clearAll();
    QCOMPARE(editor.mHighlightedLine, -1);
    QVERIFY(editor.toPlainText().isEmpty());
}
