#include <QTest>
#include <QFileSystemWatcher>
#include <QDir>
#include <QFile>
#include "test_cpprefactor.h"
#include "src/editor/editor.h"
#include "src/syntaxermanager.h"
#include "src/iconsmanager.h"
#include <qsynedit/formatter/cppformatter.h>
#include <qsynedit/syntaxer/cpp.h>
#include <qt_utils/charsetinfo.h>

void TestCppRefactor::initTestCase()
{
    mSettings = std::make_unique<Settings>("test-refactor.ini");
    pSettings = mSettings.get();
    pSettings->dirs().load();
    pSettings->ui().load();
    mColorManager = std::make_unique<ColorManager>(&pSettings->dirs());
    mIconsManager = std::make_shared<IconsManager>(&pSettings->dirs(), "en_US");
}

void TestCppRefactor::cleanupTestCase()
{
    mProject.reset();
    mIconsManager.reset();
    mColorManager.reset();
    mSettings.reset();
    pSettings = nullptr;
}

void TestCppRefactor::init()
{
    mMainFile = QDir::current().absoluteFilePath("tmp/refactor.cpp");
    mFiles.clear();
    mVersionedContents.clear();
    mContentVersions.clear();
    mProject.reset();
    mParser = std::make_shared<CppParser>();
    mParser->setOnGetFileStream([this](const QString &fileName, QStringList &buffer,
                                      int &streamVersion) {
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        streamVersion = contentVersion(fileName);
        return true;
    }, [this](const QString &fileName) {
        return contentVersion(fileName);
    });
}

int TestCppRefactor::contentVersion(const QString &fileName)
{
    QStringList content = mFiles.value(fileName);
    if (!mVersionedContents.contains(fileName)) {
        mVersionedContents.insert(fileName, content);
        mContentVersions.insert(fileName, 1);
    } else if (mVersionedContents.value(fileName) != content) {
        mVersionedContents[fileName] = content;
        ++mContentVersions[fileName];
    }
    return mContentVersions.value(fileName);
}

std::shared_ptr<Editor> TestCppRefactor::makeEditor(const QString &fileName)
{
    auto editor = std::make_shared<Editor>();
    editor->setEditorSettings(&pSettings->editor());
    editor->setColorManager(mColorManager.get());
    editor->setFilename(fileName);
    editor->setSyntaxer(std::make_shared<QSynedit::CppSyntaxer>());
    editor->setFormatter(std::make_shared<QSynedit::CppFormatter>());
    editor->applySettings();
    editor->setFileType(FileType::CppSource);
    editor->loadContent(mFiles.value(fileName));
    editor->setCppParser(mParser);
    if (mProject)
        editor->setInProjectQueryFunc([](const Editor *) { return true; });
    return editor;
}

void TestCppRefactor::setProjectFiles(const QStringList &fileNames)
{
    mProject = Project::load("test.dev", nullptr, mIconsManager.get(),
                             new QFileSystemWatcher);
    QVERIFY(QDir().mkpath("tmp"));
    for (const QString &fileName : fileNames) {
        QFile output(fileName);
        QVERIFY(output.open(QIODevice::WriteOnly | QIODevice::Truncate));
        output.write(mFiles.value(fileName).join('\n').toUtf8());
        output.close();
        mProject->addUnit(fileName, mProject->rootNode());
        mParser->addProjectFile(fileName);
    }
}

void TestCppRefactor::test_find_occurrences_current_file()
{
    mFiles[mMainFile] = QStringList{
        "int value;",
        "int other;",
        "int read(){return value;}",
        "// value",
        "const char *s=\"value\";",
        "value=other;",
    };
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    SymbolReferenceResults results;
    QVERIFY(refactor.findOccurrences(editor.get(), {4, 0}, results));
    QCOMPARE(results.count(), 3);
    QCOMPARE(results.files.size(), 1);
    QCOMPARE(results.files.at(0).references.at(0).line, 0);
    QCOMPARE(results.files.at(0).references.at(1).line, 2);
    QCOMPARE(results.files.at(0).references.at(2).line, 5);
}

void TestCppRefactor::test_find_occurrences_excludes_inactive_preprocessor_lines()
{
    mFiles[mMainFile] = QStringList{
        "int value;",
        "#if 0",
        "int hidden(){return value;}",
        "#else",
        "int active(){return value;}",
        "#endif",
        "int read(){return value;}",
    };
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    SymbolReferenceResults results;
    QVERIFY(refactor.findOccurrences(editor.get(), {4, 0}, results));
    QCOMPARE(results.count(), 3);
    QCOMPARE(results.files.at(0).references.at(0).line, 0);
    QCOMPARE(results.files.at(0).references.at(1).line, 4);
    QCOMPARE(results.files.at(0).references.at(2).line, 6);
}

void TestCppRefactor::test_find_occurrences_same_line_distinct_declarations()
{
    mFiles[mMainFile] = QStringList{
        "int first; int second;",
        "int use(){return first+second;}",
    };
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    SymbolReferenceResults firstResults;
    QVERIFY(refactor.findOccurrences(editor.get(), {4, 0}, firstResults));
    QCOMPARE(firstResults.count(), 2);
    SymbolReferenceResults secondResults;
    QVERIFY(refactor.findOccurrences(editor.get(), {15, 0}, secondResults));
    QCOMPARE(secondResults.count(), 2);
    QVERIFY(firstResults.files.at(0).references.at(0).ch
            != secondResults.files.at(0).references.at(0).ch);
}

void TestCppRefactor::test_find_occurrences_project_unsaved_content()
{
    QString header = QDir::current().absoluteFilePath("tmp/refactor.h");
    mFiles[header] = QStringList{"int value;"};
    mFiles[mMainFile] = QStringList{"#include \"refactor.h\"", "int use(){return value;}"};
    setProjectFiles({mMainFile, header});
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    editor->loadContent(QStringList{"#include \"refactor.h\"", "int use(){return value+1;}"});
    CppRefactor refactor(mProject, [this](const QString &fileName, QStringList &buffer) {
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    });
    mFiles[mMainFile] = QStringList{"#include \"refactor.h\"", "int use(){return value+1;}"};

    SymbolReferenceResults projectResults;
    QVERIFY(refactor.findOccurrences(editor.get(), "value", "",
                                     SymbolReferenceScope::WholeProject, projectResults));
    QCOMPARE(projectResults.count(), 2);
    QCOMPARE(projectResults.files.size(), 2);

    SymbolReferenceResults currentResults;
    QVERIFY(refactor.findOccurrences(editor.get(), "value", "",
                                     SymbolReferenceScope::CurrentFile, currentResults));
    QCOMPARE(currentResults.count(), 1);
    QCOMPARE(currentResults.files.at(0).fileName, mMainFile);
}

void TestCppRefactor::test_find_occurrences_project_shared_occurrences()
{
    QString header = QDir::current().absoluteFilePath("tmp/shared.h");
    QString a = QDir::current().absoluteFilePath("tmp/a.cpp");
    QString b = QDir::current().absoluteFilePath("tmp/b.cpp");
    mFiles[header] = QStringList{
        "int shared;",
        "void f(int);",
        "inline void inlineFunction() {}",
        "class C { public: void member(); };",
    };
    mFiles[a] = QStringList{
        "#include \"shared.h\"",
        "void f(int) {}",
        "void C::member() {}",
        "void a(){shared=1; f(1); inlineFunction(); C c; c.member();}",
    };
    mFiles[b] = QStringList{
        "#include \"shared.h\"",
        "void b(){shared=2; f(2); inlineFunction(); C c; c.member();}",
    };
    mMainFile = a;
    setProjectFiles({header, a, b});
    CppParser::parseFileBlocking(mParser, a, "");
    auto editor = makeEditor(a);
    CppRefactor refactor(mProject, [this](const QString &fileName, QStringList &buffer) {
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    });
    QVERIFY(mParser->findStatement("shared"));
    PStatement initialScope = mParser->findScopeStatement(a, 3);
    QVERIFY(initialScope);
    QCOMPARE(initialScope->fullName, "a");
    QVERIFY(mParser->findStatementOf(a, QStringList{"shared"}, 3));
    QVERIFY(mParser->findStatementOf(
                a, QStringList{"inlineFunction", "(", ")"}, 3));
    const QVector<QPair<QSynedit::CharPos, int>> cases{
        {{9, 3}, 3},
        {{19, 3}, 4},
        {{25, 3}, 3},
        {{43, 3}, 4},
        {{50, 3}, 4},
    };
    for (const auto &testCase : cases) {
        SymbolReferenceResults results;
        QVERIFY2(refactor.findOccurrences(editor.get(), testCase.first, results),
                 QString("ch=%1").arg(testCase.first.ch).toLocal8Bit());
        QVERIFY2(results.count() == testCase.second,
                 QString("ch=%1 actual=%2 expected=%3")
                 .arg(testCase.first.ch).arg(results.count()).arg(testCase.second)
                 .toLocal8Bit());
        QCOMPARE(results.scope, SymbolReferenceScope::WholeProject);
    }
}

void TestCppRefactor::test_find_occurrences_project_repeated_external_declarations()
{
    QString a = QDir::current().absoluteFilePath("tmp/a.cpp");
    QString b = QDir::current().absoluteFilePath("tmp/b.cpp");
    QString definition = QDir::current().absoluteFilePath("tmp/definition.cpp");
    mFiles[a] = QStringList{"void f();", "void a(){f();}"};
    mFiles[b] = QStringList{"void f();", "void b(){f();}"};
    mFiles[definition] = QStringList{"void f() {}"};
    mMainFile = a;
    setProjectFiles({a, b, definition});
    CppParser::parseFileBlocking(mParser, a, "");
    auto editor = makeEditor(a);
    CppRefactor refactor(mProject, [this](const QString &fileName, QStringList &buffer) {
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    });
    SymbolReferenceResults results;
    QVERIFY(refactor.findOccurrences(editor.get(), {5, 0}, results));
    QCOMPARE(results.count(), 5);
    QCOMPARE(results.files.size(), 3);
}

void TestCppRefactor::test_find_occurrences_project_overloads_and_scopes()
{
    QString header = QDir::current().absoluteFilePath("tmp/overloads.h");
    QString a = QDir::current().absoluteFilePath("tmp/a.cpp");
    QString b = QDir::current().absoluteFilePath("tmp/b.cpp");
    mFiles[header] = QStringList{
        "void f(int);",
        "void f(double);",
        "namespace A {void f(int);}",
        "struct C {void f(int);};",
    };
    mFiles[a] = QStringList{
        "#include \"overloads.h\"",
        "void f(int) {}",
        "void a(){f(1); f(1.0); A::f(1); C c; c.f(1);}",
    };
    mFiles[b] = QStringList{
        "#include \"overloads.h\"",
        "void b(){f(3); f(3.0); A::f(3); C c; c.f(3);}",
    };
    mMainFile = a;
    setProjectFiles({header, a, b});
    CppParser::parseFileBlocking(mParser, a, "");
    auto editor = makeEditor(a);
    CppRefactor refactor(mProject, [this](const QString &fileName, QStringList &buffer) {
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    });
    SymbolReferenceResults results;
    QVERIFY(refactor.findOccurrences(editor.get(), {5, 1}, results));
    QCOMPARE(results.count(), 4);
}

void TestCppRefactor::test_find_occurrences_project_kind_and_linkage()
{
    QString a = QDir::current().absoluteFilePath("tmp/a.cpp");
    QString b = QDir::current().absoluteFilePath("tmp/b.cpp");
    mFiles[a] = QStringList{
        "static int value;",
        "namespace {int hidden;}",
        "void f(){int local; local=value+hidden;}",
    };
    mFiles[b] = mFiles[a];
    mMainFile = a;
    setProjectFiles({a, b});
    CppParser::parseFileBlocking(mParser, a, "");
    auto editor = makeEditor(a);
    CppRefactor refactor(mProject, [this](const QString &fileName, QStringList &buffer) {
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    });
    for (const QSynedit::CharPos &pos : {QSynedit::CharPos{11, 0},
                                        QSynedit::CharPos{15, 1},
                                        QSynedit::CharPos{13, 2}}) {
        SymbolReferenceResults results;
        QVERIFY(refactor.findOccurrences(editor.get(), pos, results));
        QCOMPARE(results.count(), 2);
        QCOMPARE(results.files.size(), 1);
        QCOMPARE(results.files.constFirst().fileName, a);
    }

    init();
    a = QDir::current().absoluteFilePath("tmp/a.cpp");
    b = QDir::current().absoluteFilePath("tmp/b.cpp");
    mFiles[a] = QStringList{"static int item;", "int use(){return item;}"};
    mFiles[b] = QStringList{"class item {};"};
    mMainFile = a;
    setProjectFiles({a, b});
    CppParser::parseFileBlocking(mParser, a, "");
    editor = makeEditor(a);
    CppRefactor kindRefactor(mProject, [this](const QString &fileName, QStringList &buffer) {
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    });
    SymbolReferenceResults results;
    QVERIFY(kindRefactor.findOccurrences(editor.get(), {11, 0}, results));
    QCOMPARE(results.count(), 2);
    QCOMPARE(results.files.size(), 1);
    QCOMPARE(results.files.constFirst().fileName, a);
}

void TestCppRefactor::test_find_occurrences_project_local_extern_and_const()
{
    QString a = QDir::current().absoluteFilePath("tmp/a.cpp");
    QString b = QDir::current().absoluteFilePath("tmp/b.cpp");
    mFiles[a] = QStringList{
        "void a(){extern int external; external=1;}",
        "const int internal=1;",
        "int readA(){return internal;}",
    };
    mFiles[b] = QStringList{
        "int external;",
        "void b(){extern int external; external=2;}",
        "const int internal=2;",
        "int readB(){return internal;}",
    };
    mMainFile = a;
    setProjectFiles({a, b});
    CppParser::parseFileBlocking(mParser, a, "");
    auto editor = makeEditor(a);
    CppRefactor refactor(mProject, [this](const QString &fileName, QStringList &buffer) {
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    });
    PStatement external = mParser->findStatementOf(a, QStringList{"external"}, 0);
    QVERIFY(external);
    QCOMPARE(external->kind, StatementKind::Variable);
    QCOMPARE(external->scope, StatementScope::Global);
    QCOMPARE(external->fullName, "external");
    QCOMPARE(external, mParser->findStatement("external"));
    QVERIFY(std::dynamic_pointer_cast<Statement>(external)
            ->declSpecifierProperties.testFlag(DeclSpecifierProperty::Extern));
    SymbolReferenceResults externalResults;
    QVERIFY(refactor.findOccurrences(editor.get(), {20, 0}, externalResults));
    QCOMPARE(externalResults.count(), 5);
    QCOMPARE(externalResults.files.size(), 2);

    SymbolReferenceResults internalResults;
    QVERIFY(refactor.findOccurrences(editor.get(), {10, 1}, internalResults));
    QCOMPARE(internalResults.count(), 2);
    QCOMPARE(internalResults.files.size(), 1);
    QCOMPARE(internalResults.files.constFirst().fileName, a);
}

void TestCppRefactor::test_same_name_isolation_across_scopes()
{
    mFiles[mMainFile] = QStringList{
        "namespace A { int value; }",
        "namespace A { int read(){return value;} }",
        "namespace B { int value; }",
        "namespace B { int read(){return value;} }",
        "int value;",
        "int readGlobal(){return value;}",
        "struct C { int value; int read(){return value;} };",
        "void f(){int value; value=1;}",
        "void g(){int value; value=2;}",
    };
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;

    const QVector<QPair<QSynedit::CharPos, int>> cases{
        {{18, 0}, 2},
        {{18, 2}, 2},
        {{4, 4}, 2},
        {{15, 6}, 2},
        {{13, 7}, 2},
        {{13, 8}, 2},
    };
    for (const auto &testCase : cases) {
        SymbolReferenceResults results;
        QVERIFY(refactor.findOccurrences(editor.get(), testCase.first, results));
        QCOMPARE(results.count(), testCase.second);
    }

    QCOMPARE(refactor.renameSymbol(editor.get(), {18, 0}, "renamed"),
             RenameResult::Success);
    QCOMPARE(editor->content(), QStringList({
                 "namespace A { int renamed; }",
                 "namespace A { int read(){return renamed;} }",
                 "namespace B { int value; }",
                 "namespace B { int read(){return value;} }",
                 "int value;",
                 "int readGlobal(){return value;}",
                 "struct C { int value; int read(){return value;} };",
                 "void f(){int value; value=1;}",
                 "void g(){int value; value=2;}"}));
}

void TestCppRefactor::test_rename_rejects_project_external_declaration()
{
    QString external = QDir::current().absoluteFilePath("tmp/refactor_external.h");
    mFiles[mMainFile] = QStringList{"#include \"refactor_external.h\"",
                                    "int value;", "int use(){return value;}"};
    mFiles[external] = QStringList{"extern int value;"};
    setProjectFiles({mMainFile});
    QFile output(external);
    QVERIFY(output.open(QIODevice::WriteOnly | QIODevice::Truncate));
    output.write("extern int value;\n");
    output.close();
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor(mProject, [this](const QString &fileName, QStringList &buffer) {
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    });
    bool couldUndo = editor->canUndo();
    QCOMPARE(refactor.renameSymbol(editor.get(), {4, 1}, "other"),
             RenameResult::OutsideAllowedScope);
    QCOMPARE(editor->content(), mFiles.value(mMainFile));
    QCOMPARE(editor->canUndo(), couldUndo);
}

void TestCppRefactor::test_rename_rejects_project_external_reference()
{
    QString external = QDir::current().absoluteFilePath("tmp/refactor_external_reference.h");
    mFiles[mMainFile] = QStringList{
        "void f();", "#include \"refactor_external_reference.h\"", "void f() {}"};
    mFiles[external] = QStringList{"inline void use(){f();}"};
    setProjectFiles({mMainFile});
    QFile output(external);
    QVERIFY(output.open(QIODevice::WriteOnly | QIODevice::Truncate));
    output.write("inline void use(){f();}\n");
    output.close();
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor(mProject, [this](const QString &fileName, QStringList &buffer) {
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    });
    QCOMPARE(refactor.renameSymbol(editor.get(), {5, 2}, "renamed"),
             RenameResult::OutsideAllowedScope);
    QCOMPARE(editor->content(), mFiles.value(mMainFile));
    QFile input(external);
    QVERIFY(input.open(QIODevice::ReadOnly));
    QCOMPARE(QString::fromUtf8(input.readAll()).trimmed(), "inline void use(){f();}");
}

void TestCppRefactor::test_rename_same_class_defined_in_multiple_tus()
{
    QString other = QDir::current().absoluteFilePath("tmp/other.cpp");
    mFiles[mMainFile] = QStringList{"class Foo {};", "Foo value;"};
    mFiles[other] = QStringList{"class Foo {};", "Foo other;"};
    setProjectFiles({mMainFile, other});
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor(mProject, [this](const QString &fileName, QStringList &buffer) {
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    });

    QCOMPARE(refactor.renameSymbol(editor.get(), {6, 0}, "Bar"), RenameResult::Success);
    QCOMPARE(editor->content(), QStringList({"class Bar {};", "Bar value;"}));
    QFile input(other);
    QVERIFY(input.open(QIODevice::ReadOnly));
    QCOMPARE(QString::fromUtf8(input.readAll()).replace("\r\n", "\n").trimmed().split('\n'),
             QStringList({"class Bar {};", "Bar other;"}));
}

void TestCppRefactor::test_rename_project_open_editor_undo_and_stale()
{
    QString header = QDir::current().absoluteFilePath("tmp/open_rename.h");
    QString other = QDir::current().absoluteFilePath("tmp/open_other.cpp");
    mFiles[header] = QStringList{"void f();"};
    mFiles[mMainFile] = QStringList{
        "#include \"open_rename.h\"", "void f() {}", "void a(){f();}"};
    mFiles[other] = QStringList{"#include \"open_rename.h\"", "void b(){f();}"};
    setProjectFiles({header, mMainFile, other});
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    auto otherEditor = makeEditor(other);
    otherEditor->loadContent(QStringList{
        "#include \"open_rename.h\"", "void b(){f();}", "// unsaved"});
    QStringList unsavedContent = otherEditor->content();

    CppRefactor::ContentProvider contentProvider = [&](const QString &fileName,
                                                       QStringList &buffer) {
        if (fileName == other)
            buffer = otherEditor->content();
        else if (mFiles.contains(fileName))
            buffer = mFiles.value(fileName);
        else
            return false;
        return true;
    };
    CppRefactor::EditorProvider editorProvider = [&](const QString &fileName) -> Editor * {
        if (fileName == other)
            return otherEditor.get();
        if (fileName == mMainFile)
            return editor.get();
        return nullptr;
    };
    CppRefactor refactor(mProject, contentProvider, editorProvider);
    SymbolReferenceResults results;
    QCOMPARE(refactor.prepareRename(editor.get(), {5, 1}, "renamed", std::nullopt, results),
             RenameResult::Success);
    QCOMPARE(refactor.applyRename(editor.get(), results, "renamed"), RenameResult::Success);
    QCOMPARE(editor->content(), QStringList({
                 "#include \"open_rename.h\"", "void renamed() {}", "void a(){renamed();}"}));
    QCOMPARE(otherEditor->content(), QStringList({
                 "#include \"open_rename.h\"", "void b(){renamed();}", "// unsaved"}));
    QVERIFY(otherEditor->canUndo());
    otherEditor->undo();
    QCOMPARE(otherEditor->content(), unsavedContent);
    otherEditor->redo();
    QCOMPARE(otherEditor->content(), QStringList({
                 "#include \"open_rename.h\"", "void b(){renamed();}", "// unsaved"}));

    mFiles[mMainFile] = editor->content();
    mFiles[header] = QStringList{"void renamed();"};
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    QCOMPARE(refactor.prepareRename(editor.get(), {5, 1}, "final", std::nullopt, results),
             RenameResult::Success);
    otherEditor->loadContent(QStringList{"// changed"});
    QCOMPARE(refactor.applyRename(editor.get(), results, "final"),
             RenameResult::ContentChanged);
    QCOMPARE(editor->content(), QStringList({
                 "#include \"open_rename.h\"", "void renamed() {}", "void a(){renamed();}"}));
    QCOMPARE(otherEditor->content(), QStringList{"// changed"});
    QFile input(header);
    QVERIFY(input.open(QIODevice::ReadOnly));
    QCOMPARE(QString::fromUtf8(input.readAll()).trimmed(), "void renamed();");
}

void TestCppRefactor::test_rename_project_after_tu_macro_replay_mismatch()
{
    QString config = QDir::current().absoluteFilePath("tmp/replay_config.h");
    QString a = QDir::current().absoluteFilePath("tmp/replay_a.cpp");
    QString b = QDir::current().absoluteFilePath("tmp/replay_b.cpp");
    QString definition = QDir::current().absoluteFilePath("tmp/replay_definition.cpp");
    mFiles[config] = QStringList{
        "#ifdef USE_OTHER",
        "#define DECLARED_SYMBOL other",
        "#else",
        "#define DECLARED_SYMBOL value",
        "#endif"
    };
    mFiles[a] = QStringList{
        "#include <replay_config.h>", "extern int value;", "void a(){value=1;}"};
    mFiles[b] = QStringList{
        "#define USE_OTHER 1", "#include <replay_config.h>",
        "extern int other;", "void b(){other=2;}"};
    mFiles[definition] = QStringList{"int value = 0;", "int other = 0;"};
    mMainFile = a;
    setProjectFiles({a, b, definition});
    QFile configOutput(config);
    QVERIFY(configOutput.open(QIODevice::WriteOnly | QIODevice::Truncate));
    configOutput.write(mFiles.value(config).join('\n').toUtf8());
    configOutput.close();
    mParser->addIncludePath(QDir::current().absoluteFilePath("tmp"));
    CppParser::parseFileBlocking(mParser, a, "");

    auto editor = makeEditor(a);
    auto otherEditor = makeEditor(b);
    auto definitionEditor = makeEditor(definition);
    QList<std::shared_ptr<Editor>> editors{editor, otherEditor, definitionEditor};
    CppRefactor::ContentProvider contentProvider = [&](const QString &fileName,
                                                       QStringList &buffer) {
        for (const auto &item : editors) {
            if (item->filename() == fileName) {
                buffer = item->content();
                return true;
            }
        }
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    };
    CppRefactor::EditorProvider editorProvider = [&](const QString &fileName) -> Editor * {
        for (const auto &item : editors) {
            if (item->filename() == fileName)
                return item.get();
        }
        return nullptr;
    };
    CppRefactor refactor(mProject, contentProvider, editorProvider);
    SymbolReferenceResults results;
    QCOMPARE(refactor.prepareRename(editor.get(), {9, 2}, "renamed", std::nullopt, results),
             RenameResult::Success);
    QCOMPARE(results.count(), 3);
    QCOMPARE(results.files.size(), 2);
    QCOMPARE(refactor.applyRename(editor.get(), results, "renamed"), RenameResult::Success);

    QHash<QString, QStringList> expected{
        {a, {"#include <replay_config.h>", "extern int renamed;", "void a(){renamed=1;}"}},
        {definition, {"int renamed = 0;", "int other = 0;"}}
    };
    QCOMPARE(editor->content(), expected.value(a));
    QCOMPARE(definitionEditor->content(), expected.value(definition));
    QCOMPARE(otherEditor->content(), mFiles.value(b));
    for (const auto &item : {editor, definitionEditor}) {
        QVERIFY(item->canUndo());
        item->undo();
        QCOMPARE(item->content(), mFiles.value(item->filename()));
        item->redo();
        QCOMPARE(item->content(), expected.value(item->filename()));
    }
}

void TestCppRefactor::test_rename_project_after_partial_occurrence_replay()
{
    QString repeated = QDir::current().absoluteFilePath("tmp/repeat_project.h");
    QString a = QDir::current().absoluteFilePath("tmp/partial_a.cpp");
    QString b = QDir::current().absoluteFilePath("tmp/partial_b.cpp");
    QString definition = QDir::current().absoluteFilePath("tmp/partial_definition.cpp");
    mFiles[repeated] = QStringList{"#define REPLAY_VALUE 1"};
    mFiles[a] = QStringList{
        "#include <repeat_project.h>", "#include <repeat_project.h>",
        "extern int value;", "void a(){value=1;}"};
    mFiles[b] = QStringList{
        "#include <repeat_project.h>", "void b(){value=2;}"};
    mFiles[definition] = QStringList{"int value = 0;"};
    mMainFile = a;
    setProjectFiles({a, b, definition});
    QFile repeatedOutput(repeated);
    QVERIFY(repeatedOutput.open(QIODevice::WriteOnly | QIODevice::Truncate));
    repeatedOutput.write(mFiles.value(repeated).join('\n').toUtf8());
    repeatedOutput.close();
    mParser->addIncludePath(QDir::current().absoluteFilePath("tmp"));
    CppParser::parseFileBlocking(mParser, a, "");

    mFiles[a] = QStringList{
        "#include <repeat_project.h>", "extern int value;", "void a(){value=1;}"};
    auto editor = makeEditor(a);
    auto otherEditor = makeEditor(b);
    auto definitionEditor = makeEditor(definition);
    QList<std::shared_ptr<Editor>> editors{editor, otherEditor, definitionEditor};
    CppRefactor::ContentProvider contentProvider = [&](const QString &fileName,
                                                       QStringList &buffer) {
        for (const auto &item : editors) {
            if (item->filename() == fileName) {
                buffer = item->content();
                return true;
            }
        }
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    };
    CppRefactor::EditorProvider editorProvider = [&](const QString &fileName) -> Editor * {
        for (const auto &item : editors) {
            if (item->filename() == fileName)
                return item.get();
        }
        return nullptr;
    };
    CppRefactor refactor(mProject, contentProvider, editorProvider);
    SymbolReferenceResults results;
    QCOMPARE(refactor.prepareRename(editor.get(), {9, 2}, "renamed", std::nullopt, results),
             RenameResult::Success);
    QCOMPARE(results.count(), 4);
    QCOMPARE(results.files.size(), 3);
    QCOMPARE(refactor.applyRename(editor.get(), results, "renamed"), RenameResult::Success);

    QHash<QString, QStringList> expected{
        {a, {"#include <repeat_project.h>", "extern int renamed;", "void a(){renamed=1;}"}},
        {b, {"#include <repeat_project.h>", "void b(){renamed=2;}"}},
        {definition, {"int renamed = 0;"}}
    };
    for (const auto &item : {editor, otherEditor, definitionEditor}) {
        QCOMPARE(item->content(), expected.value(item->filename()));
        QVERIFY(item->canUndo());
        item->undo();
        QCOMPARE(item->content(), mFiles.value(item->filename()));
        item->redo();
        QCOMPARE(item->content(), expected.value(item->filename()));
    }
}

void TestCppRefactor::test_rename_project_after_include_order_replay_mismatch()
{
    QString first = QDir::current().absoluteFilePath("tmp/order_first.h");
    QString second = QDir::current().absoluteFilePath("tmp/order_second.h");
    QString a = QDir::current().absoluteFilePath("tmp/order_a.cpp");
    QString b = QDir::current().absoluteFilePath("tmp/order_b.cpp");
    QString definition = QDir::current().absoluteFilePath("tmp/order_definition.cpp");
    mFiles[first] = QStringList{"#define FIRST_SEEN 1"};
    mFiles[second] = QStringList{
        "#ifdef FIRST_SEEN",
        "#define ORDERED_SYMBOL value",
        "#else",
        "#define ORDERED_SYMBOL other",
        "#endif"
    };
    mFiles[a] = QStringList{
        "#include <order_first.h>", "#include <order_second.h>",
        "extern int value;", "void a(){value=1;}"};
    mFiles[b] = QStringList{
        "#include <order_second.h>", "#include <order_first.h>",
        "extern int other;", "void b(){other=2;}"};
    mFiles[definition] = QStringList{"int value = 0;", "int other = 0;"};
    mMainFile = a;
    setProjectFiles({a, b, definition});
    for (const QString &header : {first, second}) {
        QFile output(header);
        QVERIFY(output.open(QIODevice::WriteOnly | QIODevice::Truncate));
        output.write(mFiles.value(header).join('\n').toUtf8());
        output.close();
    }
    mParser->addIncludePath(QDir::current().absoluteFilePath("tmp"));
    CppParser::parseFileBlocking(mParser, a, "");

    auto editor = makeEditor(a);
    auto otherEditor = makeEditor(b);
    auto definitionEditor = makeEditor(definition);
    QList<std::shared_ptr<Editor>> editors{editor, otherEditor, definitionEditor};
    CppRefactor::ContentProvider contentProvider = [&](const QString &fileName,
                                                       QStringList &buffer) {
        for (const auto &item : editors) {
            if (item->filename() == fileName) {
                buffer = item->content();
                return true;
            }
        }
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    };
    CppRefactor::EditorProvider editorProvider = [&](const QString &fileName) -> Editor * {
        for (const auto &item : editors) {
            if (item->filename() == fileName)
                return item.get();
        }
        return nullptr;
    };
    CppRefactor refactor(mProject, contentProvider, editorProvider);
    SymbolReferenceResults results;
    QCOMPARE(refactor.prepareRename(editor.get(), {9, 3}, "renamed", std::nullopt, results),
             RenameResult::Success);
    QCOMPARE(results.count(), 3);
    QCOMPARE(results.files.size(), 2);
    QCOMPARE(refactor.applyRename(editor.get(), results, "renamed"), RenameResult::Success);

    QHash<QString, QStringList> expected{
        {a, {"#include <order_first.h>", "#include <order_second.h>",
             "extern int renamed;", "void a(){renamed=1;}"}},
        {definition, {"int renamed = 0;", "int other = 0;"}}
    };
    QCOMPARE(editor->content(), expected.value(a));
    QCOMPARE(definitionEditor->content(), expected.value(definition));
    QCOMPARE(otherEditor->content(), mFiles.value(b));
    for (const auto &item : {editor, definitionEditor}) {
        QVERIFY(item->canUndo());
        item->undo();
        QCOMPARE(item->content(), mFiles.value(item->filename()));
        item->redo();
        QCOMPARE(item->content(), expected.value(item->filename()));
    }
}

void TestCppRefactor::test_rename_class_constructor_destructor()
{
    mFiles[mMainFile] = QStringList{
        "class Foo {public: Foo(); ~Foo();};",
        "Foo::Foo() {}",
        "Foo::~Foo() {}",
        "Foo value;",
    };
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    QCOMPARE(refactor.renameSymbol(editor.get(), {6, 0}, "Bar"), RenameResult::Success);
    QCOMPARE(editor->content(), QStringList({
                 "class Bar {public: Bar(); ~Bar();};",
                 "Bar::Bar() {}",
                 "Bar::~Bar() {}",
                 "Bar value;"}));
}

void TestCppRefactor::test_rename_elaborated_struct_type()
{
    mFiles[mMainFile] = QStringList{
        "struct Node {",
        "    int xxx;",
        "    struct Node *next;",
        "};",
        "int main() {",
        "    struct Node zzz;",
        "    return zzz.xxx;",
        "}",
    };
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;

    QCOMPARE(refactor.renameSymbol(editor.get(), {7, 0}, "Entity"), RenameResult::Success);
    QCOMPARE(editor->content(), QStringList({
                 "struct Entity {",
                 "    int xxx;",
                 "    struct Entity *next;",
                 "};",
                 "int main() {",
                 "    struct Entity zzz;",
                 "    return zzz.xxx;",
                 "}",
             }));
}

void TestCppRefactor::test_rename_cpp_named_struct_typedef_project()
{
    QString header = QDir::current().absoluteFilePath("tmp/named_struct_typedef.h");
    QString a = QDir::current().absoluteFilePath("tmp/named_struct_a.cpp");
    QString b = QDir::current().absoluteFilePath("tmp/named_struct_b.cpp");
    mFiles[header] = QStringList{
        "typedef struct Node {",
        "    int xxx;",
        "    struct Node *next;",
        "} Node, *PNode;",
        "typedef struct Node Other;",
        "using Alias = Node;",
    };
    mFiles[a] = QStringList{
        "#include \"named_struct_typedef.h\"",
        "void a(){Node yyy; struct Node zzz; PNode p=&yyy; Other other; Alias alias;}",
    };
    mFiles[b] = QStringList{
        "#include \"named_struct_typedef.h\"",
        "void b(){Node yyy; struct Node zzz; PNode p=&yyy; Other other; Alias alias;}",
    };
    setProjectFiles({header, a, b});
    CppParser::parseFileBlocking(mParser, header, "");
    auto editor = makeEditor(header);
    CppRefactor refactor(mProject, [this](const QString &fileName, QStringList &buffer) {
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    });
    const QStringList original = editor->content();
    const QStringList renamed{
        "typedef struct Entity {",
        "    int xxx;",
        "    struct Entity *next;",
        "} Entity, *PNode;",
        "typedef struct Entity Other;",
        "using Alias = Entity;",
    };
    QCOMPARE(refactor.renameSymbol(editor.get(), {2, 3}, "Entity"), RenameResult::Success);
    QCOMPARE(editor->content(), renamed);
    for (const QString &path : {a, b}) {
        QFile input(path);
        QVERIFY(input.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(input.readAll()).replace("\r\n", "\n").trimmed().split('\n'),
                 QStringList({"#include \"named_struct_typedef.h\"",
                              path == a
                              ? "void a(){Entity yyy; struct Entity zzz; PNode p=&yyy; Other other; Alias alias;}"
                              : "void b(){Entity yyy; struct Entity zzz; PNode p=&yyy; Other other; Alias alias;}"}));
    }
    editor->undo();
    QCOMPARE(editor->content(), original);
    editor->redo();
    QCOMPARE(editor->content(), renamed);
}

void TestCppRefactor::test_rename_c_struct_tag_preserves_typedef()
{
    mMainFile = QDir::current().absoluteFilePath("tmp/rename_c_tag.c");
    mFiles[mMainFile] = QStringList{
        "typedef struct Node { int xxx; } Node, *PNode;",
        "Node value;",
        "struct Node other;",
        "PNode pointer;",
    };
    mParser->setLanguage(ParserLanguage::C);
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    int tagPos = mFiles[mMainFile][0].indexOf("Node");
    QCOMPARE(refactor.renameSymbol(editor.get(), {tagPos, 0}, "Entity"), RenameResult::Success);
    QCOMPARE(editor->content(), QStringList({
                 "typedef struct Entity { int xxx; } Node, *PNode;",
                 "Node value;",
                 "struct Entity other;",
                 "PNode pointer;",
             }));
}

void TestCppRefactor::test_rename_c_typedef_preserves_struct_tag()
{
    mMainFile = QDir::current().absoluteFilePath("tmp/rename_c_alias.c");
    mFiles[mMainFile] = QStringList{
        "typedef struct Node { int xxx; } Node, *PNode;",
        "Node value;",
        "struct Node other;",
        "PNode pointer;",
    };
    mParser->setLanguage(ParserLanguage::C);
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    int aliasPos = mFiles[mMainFile][0].indexOf("} Node") + 2;
    QCOMPARE(refactor.renameSymbol(editor.get(), {aliasPos, 0}, "ValueNode"), RenameResult::Success);
    QCOMPARE(editor->content(), QStringList({
                 "typedef struct Node { int xxx; } ValueNode, *PNode;",
                 "ValueNode value;",
                 "struct Node other;",
                 "PNode pointer;",
             }));
}

void TestCppRefactor::test_rename_anonymous_typedef_pointer_alias()
{
    mFiles[mMainFile] = QStringList{
        "typedef struct { int value; } *node;",
        "node pointer;",
    };
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    int aliasPos = mFiles[mMainFile][0].lastIndexOf("node");
    QCOMPARE(refactor.renameSymbol(editor.get(), {aliasPos, 0}, "NodePtr"), RenameResult::Success);
    QCOMPARE(editor->content(), QStringList({
                 "typedef struct { int value; } *NodePtr;",
                 "NodePtr pointer;",
             }));
}

void TestCppRefactor::test_rename_overload_subset()
{
    mFiles[mMainFile] = QStringList{
        "void f(int) {}",
        "void f(double) {}",
        "void call(){f(1);f(1.0);}",
    };
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    QVector<PStatement> overloads = refactor.overloadsOf(editor.get(), {5, 0});
    QCOMPARE(overloads.size(), 2);
    QVector<PStatement> selected;
    for (const PStatement &overload : overloads) {
        if (overload->definition.range.start.line == 0)
            selected.append(overload);
    }
    QCOMPARE(selected.size(), 1);
    QCOMPARE(refactor.renameSymbol(editor.get(), {5, 0}, "h", selected),
             RenameResult::Success);
    QCOMPARE(editor->content(), QStringList({
                 "void h(int) {}",
                 "void f(double) {}",
                 "void call(){h(1);f(1.0);}"}));

    mFiles[mMainFile] = QStringList{"void f(int) {}", "void f(double) {}"};
    editor->loadContent(mFiles.value(mMainFile));
    QCOMPARE(refactor.renameSymbol(editor.get(), {5, 0}, "h", QVector<PStatement>{}),
             RenameResult::NoSelection);
    QCOMPARE(editor->content(), mFiles.value(mMainFile));
}

void TestCppRefactor::test_rename_overload_name_conflict_uses_signature()
{
    mFiles[mMainFile] = QStringList{
        "void f(int) {}",
        "void g(double) {}",
        "void call(){f(1);g(1.0);}",
    };
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    QCOMPARE(refactor.renameSymbol(editor.get(), {5, 0}, "g"), RenameResult::Success);
    QCOMPARE(editor->content(), QStringList({
                 "void g(int) {}",
                 "void g(double) {}",
                 "void call(){g(1);g(1.0);}"}));

    mFiles[mMainFile] = QStringList{"void f(int) {}", "void g(int) {}"};
    editor->loadContent(mFiles.value(mMainFile));
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    QCOMPARE(refactor.renameSymbol(editor.get(), {5, 0}, "g"),
             RenameResult::NameConflict);
    QCOMPARE(editor->content(), mFiles.value(mMainFile));
}

void TestCppRefactor::test_rename_name_conflict_checks_all_targets()
{
    mFiles[mMainFile] = QStringList{
        "struct Base {virtual void f(int) {}};",
        "struct Derived:Base {void f(int) override {} void g(int) {}};",
    };
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    QCOMPARE(refactor.renameSymbol(editor.get(), {26, 0}, "g"),
             RenameResult::NameConflict);
    QCOMPARE(editor->content(), mFiles.value(mMainFile));

    mFiles[mMainFile] = QStringList{"class Foo {};", "class Bar {};"};
    editor->loadContent(mFiles.value(mMainFile));
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    QCOMPARE(refactor.renameSymbol(editor.get(), {6, 0}, "Bar"),
             RenameResult::NameConflict);
    QCOMPARE(editor->content(), mFiles.value(mMainFile));

    mFiles[mMainFile] = QStringList{"class Foo {public: void Bar();};"};
    editor->loadContent(mFiles.value(mMainFile));
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    QCOMPARE(refactor.renameSymbol(editor.get(), {6, 0}, "Bar"),
             RenameResult::NameConflict);
    QCOMPARE(editor->content(), mFiles.value(mMainFile));

    mFiles[mMainFile] = QStringList{"void f(){int value; int other; value=other;}"};
    editor->loadContent(mFiles.value(mMainFile));
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    QCOMPARE(refactor.renameSymbol(editor.get(), {13, 0}, "other"),
             RenameResult::NameConflict);
    QCOMPARE(editor->content(), mFiles.value(mMainFile));
}

void TestCppRefactor::test_rename_overrides_both_directions()
{
    mFiles[mMainFile] = QStringList{
        "struct Base {virtual void f(int) {} virtual void f(double) {}};",
        "struct Derived:Base {void f(int) override {} void f(double) override {}};",
    };
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    QVector<PStatement> selected;
    for (const PStatement &overload : refactor.overloadsOf(editor.get(), {26, 0})) {
        auto normal = std::dynamic_pointer_cast<FunctionStatement>(overload);
        if (normal->parameters.size() == 1 && normal->parameters.first().type
                && normal->parameters.first().type->qualifiedName == "int")
            selected.append(overload);
    }
    QCOMPARE(selected.size(), 1);
    QCOMPARE(refactor.renameSymbol(editor.get(), {26, 0}, "h", selected),
             RenameResult::Success);
    QCOMPARE(editor->content(), QStringList({
                 "struct Base {virtual void h(int) {} virtual void f(double) {}};",
                 "struct Derived:Base {void h(int) override {} void f(double) override {}};"}));

    init();
    mFiles[mMainFile] = QStringList{
        "struct Base {virtual void f(int) {} virtual void f(double) {}};",
        "struct Derived:Base {void f(int) override {} void f(double) override {}};",
    };
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    editor = makeEditor(mMainFile);
    selected.clear();
    for (const PStatement &overload : refactor.overloadsOf(editor.get(), {26, 1})) {
        auto normal = std::dynamic_pointer_cast<FunctionStatement>(overload);
        if (normal->parameters.size() == 1 && normal->parameters.first().type
                && normal->parameters.first().type->qualifiedName == "int")
            selected.append(overload);
    }
    QCOMPARE(selected.size(), 1);
    QCOMPARE(refactor.renameSymbol(editor.get(), {26, 1}, "h", selected),
             RenameResult::Success);
    QCOMPARE(editor->content(), QStringList({
                 "struct Base {virtual void h(int) {} virtual void f(double) {}};",
                 "struct Derived:Base {void h(int) override {} void f(double) override {}};"}));
}

void TestCppRefactor::test_rename_template_specializations()
{
    mFiles[mMainFile] = QStringList{
        "template<class T> class Foo {public: Foo(); ~Foo();};",
        "template<class T> Foo<T>::Foo() {}",
        "template<class T> Foo<T>::~Foo() {}",
        "template<> class Foo<int> {public: Foo(); ~Foo();};",
        "Foo<int>::Foo() {}",
        "Foo<int>::~Foo() {}",
    };
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    QCOMPARE(refactor.renameSymbol(editor.get(), {25, 0}, "Bar"), RenameResult::Success);
    QCOMPARE(editor->content(), QStringList({
                 "template<class T> class Bar {public: Bar(); ~Bar();};",
                 "template<class T> Bar<T>::Bar() {}",
                 "template<class T> Bar<T>::~Bar() {}",
                 "template<> class Bar<int> {public: Bar(); ~Bar();};",
                 "Bar<int>::Bar() {}",
                 "Bar<int>::~Bar() {}"}));
}

void TestCppRefactor::test_rename_partial_template_specialization()
{
    mFiles[mMainFile] = QStringList{
        "template<class T> class Foo {};",
        "template<class T> class Foo<T*> {};",
    };
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    QCOMPARE(refactor.renameSymbol(editor.get(), {25, 0}, "Bar"),
             RenameResult::Success);
    QCOMPARE(editor->content(), QStringList({
                 "template<class T> class Bar {};",
                 "template<class T> class Bar<T*> {};"}));
}

void TestCppRefactor::test_rename_visibility_and_using_declaration()
{
    mFiles[mMainFile] = QStringList{
        "struct Base {public:void f(int) {} protected:void f(double) {} private:void f(char) {}};",
        "struct Derived:Base {using Base::f;};",
    };
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    QCOMPARE(refactor.renameSymbol(editor.get(), {26, 0}, "g"), RenameResult::Success);
    QCOMPARE(editor->content(), QStringList({
                 "struct Base {public:void g(int) {} protected:void g(double) {} private:void g(char) {}};",
                 "struct Derived:Base {using Base::g;};"}));
}

void TestCppRefactor::test_rename_namespace_alias_and_enum()
{
    mFiles[mMainFile] = QStringList{
        "namespace N {enum class E {A};}",
        "namespace M=N;",
        "using N::E;",
        "E value=E::A;",
    };
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    QCOMPARE(refactor.renameSymbol(editor.get(), {10, 0}, "O"), RenameResult::Success);
    QCOMPARE(editor->content(), QStringList({
                 "namespace O {enum class E {A};}",
                 "namespace M=O;",
                 "using O::E;",
                 "E value=E::A;"}));
}

void TestCppRefactor::test_rename_type_alias_preserves_target()
{
    QString header = QDir::current().absoluteFilePath("tmp/rename_type_alias.h");
    QString a = QDir::current().absoluteFilePath("tmp/rename_alias_a.cpp");
    QString b = QDir::current().absoluteFilePath("tmp/rename_alias_b.cpp");
    mFiles[header] = QStringList{
        "namespace N { struct String { void append(); }; }",
        "using Alias = N::String;"
    };
    mFiles[a] = QStringList{"#include \"rename_type_alias.h\"", "void a(){Alias value; value.append();}"};
    mFiles[b] = QStringList{"#include \"rename_type_alias.h\"", "void b(){Alias value; value.append();}"};
    setProjectFiles({header, a, b});
    CppParser::parseFileBlocking(mParser, header, "");
    auto editor = makeEditor(header);
    CppRefactor refactor(mProject, [this](const QString &fileName, QStringList &buffer) {
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    });

    int aliasPos = mFiles[header][1].indexOf("Alias");
    QCOMPARE(refactor.renameSymbol(editor.get(), {aliasPos, 1}, "Text"), RenameResult::Success);
    QCOMPARE(editor->content(), QStringList({
        "namespace N { struct String { void append(); }; }",
        "using Text = N::String;"
    }));
    for (const QString &path : {a, b}) {
        QFile input(path);
        QVERIFY(input.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromUtf8(input.readAll()).replace("\r\n", "\n").trimmed().split('\n'),
                 QStringList({"#include \"rename_type_alias.h\"",
                              path == a ? "void a(){Text value; value.append();}"
                                        : "void b(){Text value; value.append();}"}));
    }
}

void TestCppRefactor::test_rename_member_through_alias_preserves_alias()
{
    QString header = QDir::current().absoluteFilePath("tmp/rename_member_alias.h");
    QString a = QDir::current().absoluteFilePath("tmp/rename_member_a.cpp");
    QString b = QDir::current().absoluteFilePath("tmp/rename_member_b.cpp");
    mFiles[header] = QStringList{
        "namespace N { struct String { void append(); }; }",
        "using Alias = N::String;"
    };
    mFiles[a] = QStringList{"#include \"rename_member_alias.h\"", "void a(){Alias value; value.append();}"};
    mFiles[b] = QStringList{"#include \"rename_member_alias.h\"", "void b(){Alias value; value.append();}"};
    setProjectFiles({header, a, b});
    CppParser::parseFileBlocking(mParser, a, "");
    auto editor = makeEditor(a);
    CppRefactor refactor(mProject, [this](const QString &fileName, QStringList &buffer) {
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    });

    int memberPos = mFiles[a][1].indexOf("append");
    SymbolReferenceResults results;
    QCOMPARE(refactor.prepareRename(editor.get(), {memberPos, 1}, "appendText",
                                    std::nullopt, results),
             RenameResult::Success);
    QStringList resultFiles;
    for (const SymbolReferenceFile &file : results.files)
        resultFiles.append(QFileInfo(file.fileName).fileName());
    QCOMPARE(resultFiles.size(), 3);
    QVERIFY(resultFiles.contains(QFileInfo(a).fileName()));
    QVERIFY(resultFiles.contains(QFileInfo(b).fileName()));
    QVERIFY(resultFiles.contains(QFileInfo(header).fileName()));
    QCOMPARE(refactor.applyRename(editor.get(), results, "appendText"),
             RenameResult::Success);
    QCOMPARE(editor->content(), QStringList({
        "#include \"rename_member_alias.h\"", "void a(){Alias value; value.appendText();}"}));
    QFile headerInput(header);
    QVERIFY(headerInput.open(QIODevice::ReadOnly));
    QCOMPARE(QString::fromUtf8(headerInput.readAll()).replace("\r\n", "\n").trimmed().split('\n'),
             QStringList({"namespace N { struct String { void appendText(); }; }",
                          "using Alias = N::String;"}));
    QFile input(b);
    QVERIFY(input.open(QIODevice::ReadOnly));
    QCOMPARE(QString::fromUtf8(input.readAll()).replace("\r\n", "\n").trimmed().split('\n'),
             QStringList({"#include \"rename_member_alias.h\"",
                          "void b(){Alias value; value.appendText();}"}));
}

void TestCppRefactor::test_rename_local_lambda_and_structured_binding()
{
    mFiles[mMainFile] = QStringList{
        "int value;",
        "struct Pair {int a,b;};",
        "Pair pair;",
        "void f(){auto [x,y]=pair; int value=1; auto l=[&value]{return value+x;};}",
    };
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    QCOMPARE(refactor.renameSymbol(editor.get(), {34, 3}, "local"), RenameResult::Success);
    QCOMPARE(editor->content().at(0), "int value;");
    QCOMPARE(editor->content().at(3),
             "void f(){auto [x,y]=pair; int local=1; auto l=[&local]{return local+x;};}");
}

void TestCppRefactor::test_rename_undefined_local_conflict_and_scope()
{
    mFiles[mMainFile] = QStringList{"void f(){int existing; foo=existing;}"};
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    QCOMPARE(refactor.renameUndefinedLocalVariable(editor.get(), {23, 0}, "existing"),
             RenameResult::NameConflict);
    QCOMPARE(editor->content(), mFiles.value(mMainFile));
    QCOMPARE(refactor.renameUndefinedLocalVariable(editor.get(), {23, 0}, "bar"),
             RenameResult::Success);
    QCOMPARE(editor->content(), QStringList{"void f(){int existing; bar=existing;}"});
}

void TestCppRefactor::test_rename_invalid_and_cross_file()
{
    QString header = QDir::current().absoluteFilePath("tmp/refactor.h");
    mFiles[mMainFile] = QStringList{
        "class Foo {};", "#include \"refactor.h\"", "Foo value;", "Bar value;"};
    mFiles[header] = QStringList{"class Bar {};"};
    QVERIFY(QDir().mkpath("tmp"));
    QFile output(header);
    QVERIFY(output.open(QIODevice::WriteOnly));
    output.write("class Bar {};\n");
    output.close();
    mParser->addProjectFile(header);
    CppParser::parseFileBlocking(mParser, header, "");
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    QCOMPARE(refactor.renameSymbol(nullptr, {0, 0}, "Other"), RenameResult::InvalidInput);
    QCOMPARE(refactor.renameSymbol(editor.get(), {6, 0}, "bad-name"), RenameResult::InvalidInput);
    QCOMPARE(refactor.renameSymbol(editor.get(), {0, 0}, "Other"), RenameResult::InvalidInput);
    QCOMPARE(static_cast<int>(refactor.renameSymbol(editor.get(), {0, 3}, "Other")),
             static_cast<int>(RenameResult::OutsideAllowedScope));
    QCOMPARE(editor->content(), mFiles.value(mMainFile));
}

void TestCppRefactor::test_rename_prepare_apply_and_stale_content()
{
    mFiles[mMainFile] = QStringList{"int value;", "int use(){return value;}"};
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    SymbolReferenceResults results;
    QCOMPARE(refactor.prepareRename(editor.get(), {4, 0}, "other", std::nullopt, results),
             RenameResult::Success);
    QCOMPARE(results.count(), 2);
    QCOMPARE(editor->content(), mFiles.value(mMainFile));
    QCOMPARE(refactor.applyRename(editor.get(), results, "other"), RenameResult::Success);
    QCOMPARE(editor->content(), QStringList({"int other;", "int use(){return other;}"}));

    editor->loadContent(mFiles.value(mMainFile));
    QCOMPARE(refactor.prepareRename(editor.get(), {4, 0}, "other", std::nullopt, results),
             RenameResult::Success);
    editor->loadContent(QStringList{"int changed;", "int use(){return value;}"});
    QCOMPARE(refactor.applyRename(editor.get(), results, "other"),
             RenameResult::ContentChanged);
    QCOMPARE(editor->content(), QStringList({"int changed;", "int use(){return value;}"}));
}

void TestCppRefactor::test_rename_dollar_and_unicode_identifier()
{
    const QString oldName = "$" + QString::fromUcs4(U"\U00010400") + "value";
    mFiles[mMainFile] = QStringList{"int " + oldName + ";", "int use(){return " + oldName + ";}"};
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    const QString newName = "$" + QString::fromUcs4(U"\U00010401") + "新值";
    QCOMPARE(refactor.renameSymbol(editor.get(), {4, 0}, "bad©"), RenameResult::InvalidInput);
    QCOMPARE(refactor.renameSymbol(editor.get(), {4, 0}, newName), RenameResult::Success);
    QCOMPARE(editor->content(), QStringList({"int " + newName + ";", "int use(){return " + newName + ";}"}));
}

void TestCppRefactor::test_rename_undo_redo()
{
    mFiles[mMainFile] = QStringList{"int value;", "int use(){return value;}"};
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    QCOMPARE(refactor.renameSymbol(editor.get(), {4, 0}, "other"), RenameResult::Success);
    QCOMPARE(editor->content(), QStringList({"int other;", "int use(){return other;}"}));
    editor->undo();
    QCOMPARE(editor->content(), mFiles.value(mMainFile));
    editor->redo();
    QCOMPARE(editor->content(), QStringList({"int other;", "int use(){return other;}"}));
}

void TestCppRefactor::test_find_occurrences_comments_strings_and_adjacent_tokens()
{
    mFiles[mMainFile] = QStringList{
        "int target;",                                   // 0
        "/* start",                                      // 1
        "   target inside multiline comment",            // 2
        "*/",                                            // 3
        "const char *s = \"target\";",                   // 4
        "const char *raw = R\"(target)\";",              // 5
        "int target2 = 1; int mytarget = 2;",            // 6
        "void use() { target = target2; /* target */ target++; }", // 7
    };
    mParser->addProjectFile(mMainFile);
    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    SymbolReferenceResults results;
    QVERIFY(refactor.findOccurrences(editor.get(), {4, 0}, results));

    QCOMPARE(results.files.size(), 1);
    const QVector<SymbolReference> &refs = results.files.at(0).references;
    const QVector<QPair<qsizetype, qsizetype>> expectedPositions{
        {0, mFiles[mMainFile].at(0).indexOf("target")},
        {7, mFiles[mMainFile].at(7).indexOf("target")},
        {7, mFiles[mMainFile].at(7).lastIndexOf("target")},
    };
    QCOMPARE(refs.size(), expectedPositions.size());
    for (int i = 0; i < expectedPositions.size(); ++i) {
        QCOMPARE((QPair<qsizetype, qsizetype>(refs.at(i).line, refs.at(i).ch)), expectedPositions.at(i));
        QCOMPARE(refs.at(i).length, 6);
        QCOMPARE(refs.at(i).fileName, mMainFile);
        QCOMPARE(refs.at(i).lineText, mFiles[mMainFile].at(refs.at(i).line));
    }
}

void TestCppRefactor::test_find_occurrences_project_macro_branch_and_shared_header()
{
    QString header = QDir::current().absoluteFilePath("tmp/refactor_branch.h");
    QString a = QDir::current().absoluteFilePath("tmp/branch_a.cpp");
    QString b = QDir::current().absoluteFilePath("tmp/branch_b.cpp");
    mFiles[header] = QStringList{
        "int sharedTarget(int);",                                           // 0
        "#ifdef ENABLE_X",                                                  // 1
        "inline int headerWrapX() { return sharedTarget(1); }",             // 2
        "#else",                                                            // 3
        "inline int headerWrapY() { return sharedTarget(2); }",             // 4
        "#endif",                                                           // 5
        "class Holder { public: int sharedTarget; };",                      // 6
        "inline int headerField(Holder &h) { return h.sharedTarget + sharedTarget(3); }", // 7
    };
    mFiles[a] = QStringList{
        "#define ENABLE_X 1",                                              // 0
        "#include \"refactor_branch.h\"",                                   // 1
        "int callA() { return sharedTarget(10) + headerWrapX(); }",         // 2
    };
    mFiles[b] = QStringList{
        "#include \"refactor_branch.h\"",                                   // 0
        "int callB() { return sharedTarget(20) + headerWrapY(); }",         // 1
    };
    mMainFile = a;
    setProjectFiles({header, a, b});
    CppParser::parseFileBlocking(mParser, a, "");
    auto editor = makeEditor(a);
    CppRefactor refactor(mProject, [this](const QString &fileName, QStringList &buffer) {
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    });

    SymbolReferenceResults results;
    const int targetCol = mFiles[a].at(2).indexOf("sharedTarget") + 2;
    QVERIFY(refactor.findOccurrences(editor.get(), {targetCol, 2}, results));

    QCOMPARE(results.files.size(), 3);
    QMap<QString, const SymbolReferenceFile *> byFile;
    for (const SymbolReferenceFile &f : results.files) {
        QVERIFY(!byFile.contains(f.fileName));
        byFile.insert(f.fileName, &f);
    }
    QVERIFY(byFile.contains(a) && byFile.contains(header) && byFile.contains(b));

    const auto refPair = [](const SymbolReference &r) {
        return QPair<qsizetype, qsizetype>(r.line, r.ch);
    };
    const QVector<SymbolReference> &aRefs = byFile.value(a)->references;
    QCOMPARE(aRefs.size(), 1);
    QCOMPARE(refPair(aRefs.at(0)), (QPair<qsizetype, qsizetype>{2, mFiles[a].at(2).indexOf("sharedTarget")}));

    const QVector<SymbolReference> &hRefs = byFile.value(header)->references;
    const QSet<QPair<qsizetype, qsizetype>> expectedHeaderPositions{
        {0, mFiles[header].at(0).indexOf("sharedTarget")},
        {2, mFiles[header].at(2).indexOf("sharedTarget")},
        {7, mFiles[header].at(7).lastIndexOf("sharedTarget")},
        {4, mFiles[header].at(4).indexOf("sharedTarget")},
    };
    QSet<QPair<qsizetype, qsizetype>> actualHeaderPositions;
    for (const SymbolReference &r : hRefs) {
        actualHeaderPositions.insert(refPair(r));
        QCOMPARE(r.lineText.mid(r.ch, r.length), QStringLiteral("sharedTarget"));
        QCOMPARE(r.lineText, mFiles[header].at(r.line));
    }
    QCOMPARE(actualHeaderPositions.size(), hRefs.size());
    QCOMPARE(actualHeaderPositions, expectedHeaderPositions);

    const QVector<SymbolReference> &bRefs = byFile.value(b)->references;
    QCOMPARE(bRefs.size(), 1);
    QCOMPARE(refPair(bRefs.at(0)), (QPair<qsizetype, qsizetype>{1, mFiles[b].at(1).indexOf("sharedTarget")}));
    QCOMPARE(results.count(), 6);
}

void TestCppRefactor::test_find_occurrences_project_dense_references_dedup_order()
{
    QString header = QDir::current().absoluteFilePath("tmp/dense_counter.h");
    QString a = QDir::current().absoluteFilePath("tmp/dense_a.cpp");
    QString b = QDir::current().absoluteFilePath("tmp/dense_b.cpp");
    QStringList headerLines{
        "int globalCounter;",
        "inline int bumpCounter() {",
    };
    for (int i = 0; i < 60; ++i)
        headerLines << QStringLiteral("  globalCounter = globalCounter + 1;");
    headerLines << "  return globalCounter;" << "}";

    mFiles[header] = headerLines;
    mFiles[a] = QStringList{
        "#include \"dense_counter.h\"",
        "int aUse() { globalCounter = 1; return globalCounter; }",
    };
    mFiles[b] = QStringList{
        "#include \"dense_counter.h\"",
        "int bUse() { globalCounter = 2; return globalCounter; }",
    };
    mMainFile = a;
    setProjectFiles({header, a, b});
    CppParser::parseFileBlocking(mParser, a, "");
    auto editor = makeEditor(a);
    CppRefactor refactor(mProject, [this](const QString &fileName, QStringList &buffer) {
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    });

    SymbolReferenceResults byKeyword;
    QVERIFY(refactor.findOccurrences(editor.get(), QStringLiteral("globalCounter"), QString(),
                                     SymbolReferenceScope::WholeProject, byKeyword));

    QCOMPARE(byKeyword.files.size(), 3);
    QSet<QString> filesFound;
    for (const SymbolReferenceFile &f : byKeyword.files)
        filesFound.insert(f.fileName);
    QCOMPARE(filesFound, QSet<QString>({header, a, b}));

    for (const SymbolReferenceFile &f : byKeyword.files) {
        QSet<QString> uniquePos;
        for (const SymbolReference &r : f.references) {
            uniquePos.insert(QString::number(r.line) + ":" + QString::number(r.ch)
                             + ":" + QString::number(r.length));
            QCOMPARE(r.length, QStringLiteral("globalCounter").size());
            QCOMPARE(r.lineText.mid(r.ch, r.length), QStringLiteral("globalCounter"));
        }
        // no duplicate positions within each merged file
        QCOMPARE(uniquePos.size(), f.references.size());
    }

    const SymbolReferenceFile &headerFile = [&]() -> const SymbolReferenceFile & {
        for (const SymbolReferenceFile &f : byKeyword.files)
            if (f.fileName == header)
                return f;
        return byKeyword.files.first();
    }();
    // 1 declaration + 60*2 assignments + 1 return = 122, all strictly ascending in discovery order from TU a
    QCOMPARE(headerFile.references.size(), 122);
    for (int i = 1; i < headerFile.references.size(); ++i) {
        const SymbolReference &prev = headerFile.references.at(i - 1);
        const SymbolReference &cur = headerFile.references.at(i);
        QVERIFY(prev.line < cur.line || (prev.line == cur.line && prev.ch < cur.ch));
    }
}

void TestCppRefactor::test_find_occurrences_project_disk_without_provider()
{
    QString header = QDir::current().absoluteFilePath("tmp/disk_shared.h");
    QString a = QDir::current().absoluteFilePath("tmp/disk_a.cpp");
    QString b = QDir::current().absoluteFilePath("tmp/disk_b.cpp");
    mFiles[header] = QStringList{
        "// 中文注释 diskCounter",                  // 0
        "int diskCounter;",                         // 1
        "inline int diskBump() { return diskCounter; }", // 2
    };
    mFiles[a] = QStringList{
        "#include \"disk_shared.h\"",
        "int da() { return diskCounter + 1; }",
    };
    mFiles[b] = QStringList{
        "#include \"disk_shared.h\"",
        "int db() { return diskCounter + 2; }",
    };
    mMainFile = a;
    setProjectFiles({header, a, b});
    // rewrite files on disk with CRLF endings to verify \r stripping and UTF-8 decoding
    for (const QString &fileName : QStringList{header, a, b}) {
        QFile out(fileName);
        QVERIFY(out.open(QIODevice::WriteOnly | QIODevice::Truncate));
        out.write(mFiles.value(fileName).join("\r\n").toUtf8());
        out.close();
    }
    CppParser::parseFileBlocking(mParser, a, "");
    auto editor = makeEditor(a);
    editor->loadContent(mFiles.value(a));

    // No contentProvider: unopened header and b.cpp must be decoded from disk.
    CppRefactor refactor(mProject);
    SymbolReferenceResults results;
    QVERIFY(refactor.findOccurrences(editor.get(), QStringLiteral("diskCounter"), QString(),
                                     SymbolReferenceScope::WholeProject, results));

    QCOMPARE(results.files.size(), 3);
    QMap<QString, const SymbolReferenceFile *> byFile;
    for (const SymbolReferenceFile &f : results.files) {
        QVERIFY(!byFile.contains(f.fileName));
        byFile.insert(f.fileName, &f);
    }
    QVERIFY(byFile.contains(a) && byFile.contains(header) && byFile.contains(b));

    const SymbolReferenceFile *hf = byFile.value(header);
    // line 0 comment excluded, lines 1 and 2 matched
    QCOMPARE(hf->references.size(), 2);
    const SymbolReference &hDecl = hf->references.at(0);
    const SymbolReference &hUse = hf->references.at(1);
    QCOMPARE(hDecl.line, 1);
    QCOMPARE(hUse.line, 2);
    QCOMPARE(hDecl.ch, 4);
    QCOMPARE(hUse.ch, mFiles[header].at(2).indexOf("diskCounter"));
    QVERIFY(!hDecl.lineText.contains(QLatin1Char('\r')));
    QVERIFY(hDecl.lineText == mFiles[header].at(1));

    QCOMPARE(byFile.value(a)->references.size(), 1);
    QCOMPARE(byFile.value(b)->references.size(), 1);
    QCOMPARE(byFile.value(a)->references.at(0).line, 1);
    QCOMPARE(byFile.value(b)->references.at(0).line, 1);
}

void TestCppRefactor::test_rename_unopened_files_preserves_encoding_and_newlines()
{
    QString bomFile = QDir::current().absoluteFilePath("tmp/enc_bom.cpp");
    QString lfFile = QDir::current().absoluteFilePath("tmp/enc_lf.cpp");
    QString gbkFile = QDir::current().absoluteFilePath("tmp/enc_gbk.cpp");
    QString u16File = QDir::current().absoluteFilePath("tmp/enc_u16.cpp");
    QString provFile = QDir::current().absoluteFilePath("tmp/enc_prov.cpp");

    TextEncoder gbkEnc("GBK");
    const bool hasGbk = gbkEnc.isValid();

    mFiles[mMainFile] = QStringList{"int sharedVal;", "int mainUse() { return sharedVal; }"};
    mFiles[bomFile] = QStringList{QString::fromUtf8("// 中文BOM"), "int bUse() { return sharedVal; }"};
    mFiles[lfFile] = QStringList{QString::fromUtf8("// 中文LF"), "int lUse() { return sharedVal; }"};
    mFiles[u16File] = QStringList{QString::fromUtf8("// 中文U16"), "int uUse() { return sharedVal; }"};
    mFiles[provFile] = QStringList{"int pUse() { return sharedVal; }"};
    QStringList projectFiles{mMainFile, bomFile, lfFile, u16File, provFile};
    if (hasGbk) {
        mFiles[gbkFile] = QStringList{QString::fromUtf8("// 中文GBK"), "int gUse() { return sharedVal; }"};
        projectFiles.append(gbkFile);
    } else {
        qWarning() << "skip GBK rename check: GBK text converter is unavailable";
    }
    setProjectFiles(projectFiles);

    auto writeBytes = [](const QString &p, const QByteArray &b) {
        QFile f(p);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(f.write(b), qint64(b.size()));
    };
    const QByteArray utf8Bom("\xEF\xBB\xBF", 3);
    writeBytes(bomFile, utf8Bom + mFiles[bomFile].join("\r\n").toUtf8());
    writeBytes(lfFile, mFiles[lfFile].join("\n").toUtf8());
    if (hasGbk) {
        const auto gbkEncoded = gbkEnc.encode(mFiles[gbkFile].join("\n"));
        QVERIFY(gbkEncoded.first);
        writeBytes(gbkFile, gbkEncoded.second);
        for (const PProjectUnit &unit : mProject->unitList()) {
            if (unit->fileName() == gbkFile)
                unit->setEncoding("GBK");
        }
    }
    const QByteArray u16Bom("\xFF\xFE", 2);
    TextEncoder u16Enc = TextEncoder::encoderForUtf16LE();
    writeBytes(u16File, u16Bom + u16Enc.encodeUnchecked(mFiles[u16File].join("\r\n")));
    writeBytes(provFile, (mFiles[provFile].join("\n") + "\n").toUtf8());

    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor(mProject, [this, provFile](const QString &fileName, QStringList &buffer) {
        if (fileName != provFile)
            return false;
        buffer = mFiles.value(fileName);
        return true;
    });

    const QString newName = QStringLiteral("renamedVal");
    SymbolReferenceResults prepResults;
    QCOMPARE(refactor.prepareRename(editor.get(), {4, 0}, newName, std::nullopt, prepResults),
             RenameResult::Success);
    QMap<QString, const SymbolReferenceFile *> refByFile;
    for (const SymbolReferenceFile &f : prepResults.files)
        refByFile.insert(f.fileName, &f);
    QVERIFY(refByFile.value(bomFile) && refByFile.value(lfFile)
            && refByFile.value(u16File) && refByFile.value(provFile));
    QCOMPARE(refByFile.value(bomFile)->encoding, QByteArray(ENCODING_UTF8_BOM));
    QCOMPARE(refByFile.value(bomFile)->newlineType, NewlineType::Windows);
    QCOMPARE(refByFile.value(lfFile)->encoding, QByteArray(ENCODING_UTF8));
    QCOMPARE(refByFile.value(lfFile)->newlineType, NewlineType::Unix);
    if (hasGbk) {
        QVERIFY(refByFile.value(gbkFile));
        QCOMPARE(refByFile.value(gbkFile)->encoding, QByteArray("GBK"));
        QCOMPARE(refByFile.value(gbkFile)->newlineType, NewlineType::Unix);
    }
    QCOMPARE(refByFile.value(u16File)->encoding, QByteArray(ENCODING_UTF16_BOM));
    QCOMPARE(refByFile.value(u16File)->newlineType, NewlineType::Windows);
    QCOMPARE(refByFile.value(provFile)->newlineType, NewlineType::Unix);
    QCOMPARE(refactor.applyRename(editor.get(), prepResults, newName), RenameResult::Success);

    auto readRaw = [](const QString &p) {
        QFile f(p);
        f.open(QIODevice::ReadOnly);
        return f.readAll();
    };

    const QByteArray bomRaw = readRaw(bomFile);
    QVERIFY(bomRaw.startsWith(utf8Bom));
    QCOMPARE(bomRaw.count('\n'), bomRaw.count("\r\n"));
    QVERIFY(bomRaw.count("\r\n") >= 1);
    const QString bomText = QString::fromUtf8(bomRaw.mid(3));
    QVERIFY(bomText.contains(newName));
    QVERIFY(bomText.contains(QString::fromUtf8("中文BOM")));
    QVERIFY(!bomText.contains(QStringLiteral("sharedVal")));

    const QByteArray lfRaw = readRaw(lfFile);
    QVERIFY(!lfRaw.startsWith(utf8Bom));
    QVERIFY(!lfRaw.contains('\r'));
    QVERIFY(lfRaw.count('\n') >= 1);
    const QString lfText = QString::fromUtf8(lfRaw);
    QVERIFY(lfText.contains(newName));
    QVERIFY(lfText.contains(QString::fromUtf8("中文LF")));

    if (hasGbk) {
        const QByteArray gbkRaw = readRaw(gbkFile);
        TextDecoder gbkDec("GBK");
        const auto gbkDecoded = gbkDec.decode(gbkRaw);
        QVERIFY(gbkDecoded.first);
        QVERIFY(gbkDecoded.second.contains(newName));
        QVERIFY(gbkDecoded.second.contains(QString::fromUtf8("中文GBK")));
        QVERIFY(!gbkDecoded.second.contains(QStringLiteral("sharedVal")));
        QVERIFY(!gbkRaw.contains('\r'));
        QVERIFY(gbkRaw.count('\n') >= 1);
        QVERIFY(gbkRaw != gbkDecoded.second.toUtf8());
    }

    const QByteArray u16Raw = readRaw(u16File);
    QVERIFY(u16Raw.startsWith(u16Bom));
    const QString u16Text = QString::fromUtf16(
                reinterpret_cast<const char16_t *>(u16Raw.constData() + 2),
                (u16Raw.size() - 2) / 2);
    QVERIFY(u16Text.contains(newName));
    QVERIFY(u16Text.contains(QString::fromUtf8("中文U16")));
    QCOMPARE(u16Text.count(QLatin1Char('\n')), u16Text.count(QStringLiteral("\r\n")));
    QVERIFY(u16Text.count(QLatin1Char('\n')) >= 1);

    // provider-supplied lines for an unopened file must also use the file's LF newline type
    const QByteArray provRaw = readRaw(provFile);
    QVERIFY(!provRaw.contains('\r'));
    QVERIFY(provRaw.count('\n') >= 1);
    QVERIFY(QString::fromUtf8(provRaw).contains(newName));

    for (const SymbolReferenceFile &f : prepResults.files) {
        QVERIFY(!f.encoding.isEmpty());
        QVERIFY(f.encoding != QByteArray(ENCODING_AUTO_DETECT));
    }
}

void TestCppRefactor::test_rename_unopened_legacy_encoding_and_project_default()
{
    const QByteArray sysEnc = pCharsetInfoManager->getDefaultSystemEncoding();
    QByteArray legacyName = sysEnc.compare("GBK", Qt::CaseInsensitive) == 0
                ? QByteArray("Big5") : QByteArray("GBK");
    TextEncoder legacyEncoder(legacyName);
    if (!legacyEncoder.isValid() || sysEnc.compare(legacyName, Qt::CaseInsensitive) == 0) {
        legacyName = sysEnc.compare("Big5", Qt::CaseInsensitive) == 0
                    ? QByteArray("GBK") : QByteArray("Big5");
        legacyEncoder = TextEncoder(legacyName);
    }
    if (!legacyEncoder.isValid() || sysEnc.compare(legacyName, Qt::CaseInsensitive) == 0) {
        qWarning() << "skip non-default legacy codec check: suitable codec unavailable";
        return;
    }

    QString legacyFile = QDir::current().absoluteFilePath("tmp/enc_proj_default.cpp");
    QString bomFile = QDir::current().absoluteFilePath("tmp/enc_bom_hint.cpp");
    const QString commentLine = QString::fromUtf8("// 中文");
    mFiles[mMainFile] = QStringList{"int sharedVal;", "int mainUse() { return sharedVal; }"};
    mFiles[legacyFile] = QStringList{commentLine, "int lUse() { return sharedVal; }"};
    mFiles[bomFile] = QStringList{QString::fromUtf8("// 中文BOM"), "int bUse() { return sharedVal; }"};
    setProjectFiles({mMainFile, legacyFile, bomFile});

    const auto legacyEncoded = legacyEncoder.encode(mFiles[legacyFile].join("\n"));
    QVERIFY(legacyEncoded.first);
    QVERIFY(!TextDecoder(ENCODING_UTF8).decode(legacyEncoded.second).first);
    const QByteArray commentBytes = legacyEncoder.encodeUnchecked(commentLine);

    QFile f(legacyFile);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(f.write(legacyEncoded.second), qint64(legacyEncoded.second.size()));
    f.close();

    const QByteArray utf8Bom("\xEF\xBB\xBF", 3);
    QFile fb(bomFile);
    QVERIFY(fb.open(QIODevice::WriteOnly | QIODevice::Truncate));
    const QByteArray bomRaw = utf8Bom + mFiles[bomFile].join("\r\n").toUtf8();
    QCOMPARE(fb.write(bomRaw), qint64(bomRaw.size()));
    fb.close();

    mProject->options().encoding = legacyName;
    bool sawLegacyUnit = false;
    bool sawBomUnit = false;
    for (const PProjectUnit &unit : mProject->unitList()) {
        if (unit->fileName() == legacyFile) {
            unit->setEncoding(ENCODING_PROJECT);
            sawLegacyUnit = true;
        } else if (unit->fileName() == bomFile) {
            // BOM must win even when unit encoding hint differs from BOM
            unit->setEncoding(legacyName);
            sawBomUnit = true;
        }
    }
    QVERIFY(sawLegacyUnit && sawBomUnit);

    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor(mProject);
    const QString newName = QStringLiteral("renamedVal");
    SymbolReferenceResults prepResults;
    QCOMPARE(refactor.prepareRename(editor.get(), {4, 0}, newName, std::nullopt, prepResults),
             RenameResult::Success);

    QMap<QString, const SymbolReferenceFile *> refByFile;
    for (const SymbolReferenceFile &file : prepResults.files) {
        QVERIFY(!file.encoding.isEmpty());
        QVERIFY(file.encoding != QByteArray(ENCODING_AUTO_DETECT));
        refByFile.insert(file.fileName, &file);
    }
    QVERIFY(refByFile.value(legacyFile) && refByFile.value(bomFile));
    QCOMPARE(refByFile.value(legacyFile)->encoding, legacyName);
    QCOMPARE(refByFile.value(legacyFile)->newlineType, NewlineType::Unix);
    QCOMPARE(refByFile.value(bomFile)->encoding, QByteArray(ENCODING_UTF8_BOM));
    QCOMPARE(refByFile.value(bomFile)->newlineType, NewlineType::Windows);

    QCOMPARE(refactor.applyRename(editor.get(), prepResults, newName), RenameResult::Success);

    QFile outL(legacyFile);
    QVERIFY(outL.open(QIODevice::ReadOnly));
    const QByteArray gotL = outL.readAll();
    TextDecoder legacyDec(legacyName);
    const auto decL = legacyDec.decode(gotL);
    QVERIFY(decL.first);
    QVERIFY(decL.second.contains(newName));
    QVERIFY(decL.second.contains(commentLine));
    QVERIFY(gotL.contains(commentBytes));
    QVERIFY(!gotL.contains('\r'));

    QFile outB(bomFile);
    QVERIFY(outB.open(QIODevice::ReadOnly));
    const QByteArray gotB = outB.readAll();
    QVERIFY(gotB.startsWith(utf8Bom));
    QCOMPARE(gotB.count('\n'), gotB.count("\r\n"));
    QVERIFY(QString::fromUtf8(gotB.mid(3)).contains(newName));
    QVERIFY(QString::fromUtf8(gotB.mid(3)).contains(QString::fromUtf8("中文BOM")));
}

void TestCppRefactor::test_rename_fails_on_undetermined_file_encoding()
{
    QString badFile = QDir::current().absoluteFilePath("tmp/enc_bad.cpp");
    mFiles[mMainFile] = QStringList{"int sharedVal;", "int mainUse() { return sharedVal; }"};
    mFiles[badFile] = QStringList{"// placeholder", "int badUse() { return sharedVal; }"};
    setProjectFiles({mMainFile, badFile});

    const QByteArray badRaw = QByteArrayLiteral("// \xFF\xFF\xFF\nint badUse() { return sharedVal; }\n");
    QFile f(badFile);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(f.write(badRaw), qint64(badRaw.size()));
    f.close();

    mProject->options().encoding = ENCODING_AUTO_DETECT;
    bool configured = false;
    for (const PProjectUnit &unit : mProject->unitList()) {
        if (unit->fileName() == badFile) {
            unit->setEncoding(ENCODING_PROJECT);
            configured = true;
        }
    }
    QVERIFY(configured);

    CppParser::parseFileBlocking(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor(mProject);

    SymbolReferenceResults findResults;
    QVERIFY(!refactor.findOccurrences(editor.get(), "sharedVal", "",
                                      SymbolReferenceScope::WholeProject, findResults));

    const QString newName = QStringLiteral("renamedVal");
    SymbolReferenceResults prepResults;
    QCOMPARE(refactor.prepareRename(editor.get(), {4, 0}, newName, std::nullopt, prepResults),
             RenameResult::EncodingError);
    QCOMPARE(refactor.applyRename(editor.get(), prepResults, newName), RenameResult::SymbolNotFound);

    QFile in(badFile);
    QVERIFY(in.open(QIODevice::ReadOnly));
    QCOMPARE(in.readAll(), badRaw);
    QFile inMain(mMainFile);
    QVERIFY(inMain.open(QIODevice::ReadOnly));
    QVERIFY(QString::fromUtf8(inMain.readAll()).contains(QStringLiteral("sharedVal")));
}
