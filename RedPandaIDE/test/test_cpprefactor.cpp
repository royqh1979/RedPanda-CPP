#include <QTest>
#include <QSignalSpy>
#include <QFileInfo>
#include "test_parser_utils.h"
#include <QFileSystemWatcher>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include "test_cpprefactor.h"
#include "src/editor/editor.h"
#include "src/syntaxermanager.h"
#include "src/iconsmanager.h"
#include <qsynedit/formatter/cppformatter.h>
#include <qsynedit/syntaxer/cpp.h>
#include <qt_utils/charsetinfo.h>
#include "src/parser/parserutils.h"
#include "src/parser/cpptokenizer.h"

void TestCppRefactor::initTestCase()
{
    mSettings = std::make_unique<Settings>("test-refactor.ini");
    pSettings = mSettings.get();
    pSettings->dirs().load();
    pSettings->ui().load();
    pSettings->editor().load();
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, a, "");
    auto editor = makeEditor(a);
    CppRefactor refactor(mProject, [this](const QString &fileName, QStringList &buffer) {
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    });
    QVERIFY(mParser->findStatement("shared"));
    PStatement initialScope = mParser->findScopeStatement(a, 3, 8);
    QVERIFY(initialScope);
    QCOMPARE(initialScope->fullName, "a");
    QVERIFY(mParser->findStatementOf(a, QStringList{"shared"}, 3, 8));
    QVERIFY(mParser->findStatementOf(
                a, QStringList{"inlineFunction", "(", ")"}, 3, 8));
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
    parseFileBlockingForTest(mParser, a, "");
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
    parseFileBlockingForTest(mParser, a, "");
    auto editor = makeEditor(a);
    CppRefactor refactor(mProject, [this](const QString &fileName, QStringList &buffer) {
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    });
    SymbolReferenceResults results;
    QVERIFY(refactor.findOccurrences(editor.get(), {5, 1}, results));
    QCOMPARE(results.count(), 7);
    QMap<QString, QVector<QPair<int, int>>> byFile;
    for (const SymbolReferenceFile &file : results.files) {
        for (const SymbolReference &r : file.references)
            byFile[file.fileName].append({r.line, r.ch});
    }
    const QString aLine = mFiles.value(a).at(2);
    const QString bLine = mFiles.value(b).at(1);
    for (const QPair<int, int> &p : byFile.value(header)) {
        QVERIFY(p.first == 0 || p.first == 1);
    }
    QCOMPARE(byFile.value(header).size(), 2);
    const QVector<QPair<int, int>> expectedA{
        {1, mFiles.value(a).at(1).indexOf("f")},
        {2, aLine.indexOf("f(1)")},
        {2, aLine.indexOf("f(1.0)")}};
    for (const QPair<int, int> &p : expectedA)
        QVERIFY(byFile.value(a).contains(p));
    QVERIFY(!byFile.value(a).contains({2, aLine.indexOf("A::f") + 3}));
    QVERIFY(!byFile.value(a).contains({2, aLine.indexOf("c.f") + 2}));
    QCOMPARE(byFile.value(a).size(), expectedA.size());
    const QVector<QPair<int, int>> expectedB{
        {1, bLine.indexOf("f(3)")},
        {1, bLine.indexOf("f(3.0)")}};
    for (const QPair<int, int> &p : expectedB)
        QVERIFY(byFile.value(b).contains(p));
    QVERIFY(!byFile.value(b).contains({1, bLine.indexOf("A::f") + 3}));
    QVERIFY(!byFile.value(b).contains({1, bLine.indexOf("c.f") + 2}));
    QCOMPARE(byFile.value(b).size(), expectedB.size());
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
    parseFileBlockingForTest(mParser, a, "");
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
    parseFileBlockingForTest(mParser, a, "");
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
    parseFileBlockingForTest(mParser, a, "");
    auto editor = makeEditor(a);
    CppRefactor refactor(mProject, [this](const QString &fileName, QStringList &buffer) {
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    });
    PStatement external = mParser->findStatementOf(a, QStringList{"external"}, 0, 0);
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, a, "");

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
    parseFileBlockingForTest(mParser, a, "");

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
    parseFileBlockingForTest(mParser, a, "");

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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, header, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    QCOMPARE(refactor.renameSymbol(editor.get(), {5, 0}, "g"), RenameResult::Success);
    QCOMPARE(editor->content(), QStringList({
                 "void g(int) {}",
                 "void g(double) {}",
                 "void call(){g(1);g(1.0);}"}));

    mFiles[mMainFile] = QStringList{"void f(int) {}", "void g(int) {}"};
    editor->loadContent(mFiles.value(mMainFile));
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    QCOMPARE(refactor.renameSymbol(editor.get(), {26, 0}, "g"),
             RenameResult::NameConflict);
    QCOMPARE(editor->content(), mFiles.value(mMainFile));

    mFiles[mMainFile] = QStringList{"class Foo {};", "class Bar {};"};
    editor->loadContent(mFiles.value(mMainFile));
    parseFileBlockingForTest(mParser, mMainFile, "");
    QCOMPARE(refactor.renameSymbol(editor.get(), {6, 0}, "Bar"),
             RenameResult::NameConflict);
    QCOMPARE(editor->content(), mFiles.value(mMainFile));

    mFiles[mMainFile] = QStringList{"class Foo {public: void Bar();};"};
    editor->loadContent(mFiles.value(mMainFile));
    parseFileBlockingForTest(mParser, mMainFile, "");
    QCOMPARE(refactor.renameSymbol(editor.get(), {6, 0}, "Bar"),
             RenameResult::NameConflict);
    QCOMPARE(editor->content(), mFiles.value(mMainFile));

    mFiles[mMainFile] = QStringList{"void f(){int value; int other; value=other;}"};
    editor->loadContent(mFiles.value(mMainFile));
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, header, "");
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
    parseFileBlockingForTest(mParser, a, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    QCOMPARE(refactor.renameSymbol(editor.get(), {34, 3}, "local"), RenameResult::Success);
    QCOMPARE(editor->content().at(0), "int value;");
    QCOMPARE(editor->content().at(3),
             "void f(){auto [x,y]=pair; int local=1; auto l=[&local]{return local+x;};}");
}

void TestCppRefactor::test_rename_unit_unopened_editor_safe()
{
    QVERIFY(QDir().mkpath("tmp"));
    const QString oldFile = QDir::current().absoluteFilePath("tmp/rename_unopened_old.cpp");
    const QString newFile = QDir::current().absoluteFilePath("tmp/rename_unopened_new.cpp");
    QFile::remove(oldFile);
    QFile::remove(newFile);
    {
        QFile out(oldFile);
        QVERIFY(out.open(QIODevice::WriteOnly | QIODevice::Truncate));
        out.write("int rename_unopened_sym;\n");
    }
    mProject = Project::load(QDir::current().absoluteFilePath("tmp/rename_unopened.dev"),
                             nullptr, mIconsManager.get(), new QFileSystemWatcher);
    QVERIFY(mProject);
    PProjectUnit unit = mProject->addUnit(oldFile, mProject->rootNode());
    if (!unit)
        unit = mProject->findUnit(oldFile);
    QVERIFY(unit);
    QVERIFY(mProject->findUnit(oldFile) == unit);
    QVERIFY(!mProject->unitEditor(unit));

    mProject->renameUnit(unit, newFile);

    QVERIFY(QFileInfo::exists(newFile));
    QVERIFY(!QFileInfo::exists(oldFile));
    QVERIFY(!mProject->findUnit(oldFile));
    QVERIFY(mProject->findUnit(newFile));
    QFile input(newFile);
    QVERIFY(input.open(QIODevice::ReadOnly));
    QVERIFY(QString::fromUtf8(input.readAll()).contains("rename_unopened_sym"));
    mProject.reset();
}

void TestCppRefactor::test_rename_switch_suppresses_reparse()
{
    const QString header = QDir::current().absoluteFilePath("tmp/switch_rename.h");
    const QString other = QDir::current().absoluteFilePath("tmp/switch_rename_other.cpp");
    mFiles[header] = QStringList{"void f();"};
    mFiles[mMainFile] = QStringList{
        "#include \"switch_rename.h\"", "void f() {}", "void a(){f();}"};
    mFiles[other] = QStringList{"#include \"switch_rename.h\"", "void b(){f();}"};
    setProjectFiles({header, mMainFile, other});
    parseFileBlockingForTest(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    auto otherEditor = makeEditor(other);
    const bool oldCcEnabled = pSettings->codeCompletion().enabled();
    pSettings->codeCompletion().setEnabled(true);
    auto restoreCcEnabled = finally([&] {
        pSettings->codeCompletion().setEnabled(oldCcEnabled);
    });
    for (const std::shared_ptr<Editor> &ed : {editor, otherEditor}) {
        ed->setCodeCompletionSettings(&pSettings->codeCompletion());
        ed->applySettings();
    }

    CppRefactor::ContentProvider contentProvider = [this](const QString &fileName,
                                                          QStringList &buffer) {
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    };
    CppRefactor::EditorProvider editorProvider = [&](const QString &fileName) -> Editor * {
        if (fileName == mMainFile)
            return editor.get();
        if (fileName == other)
            return otherEditor.get();
        return nullptr;
    };
    CppRefactor refactor(mProject, contentProvider, editorProvider);
    SymbolReferenceResults results;
    QCOMPARE(refactor.prepareRename(editor.get(), {5, 1}, "renamed", std::nullopt, results),
             RenameResult::Success);

    editor->setAutoReparseEnabled(false);
    otherEditor->setAutoReparseEnabled(true);
    QSignalSpy startedSpy(mParser.get(), &CppParser::parseStarted);
    QCOMPARE(refactor.applyRename(editor.get(), results, "renamed"), RenameResult::Success);
    QCOMPARE(startedSpy.count(), 0);
    QCOMPARE(editor->autoReparseEnabled(), false);
    QCOMPARE(otherEditor->autoReparseEnabled(), true);

    const QString localFile = QDir::current().absoluteFilePath("tmp/switch_local.cpp");
    mFiles[localFile] = QStringList{
        "void f(){", "    int existing;", "    foo=existing;", "    foo++;", "}"};
    mParser->addProjectFile(localFile);
    auto localEditor = makeEditor(localFile);
    localEditor->setCodeCompletionSettings(&pSettings->codeCompletion());
    localEditor->applySettings();
    PCppParser localParser = std::make_shared<CppParser>();
    localParser->setOnGetFileStream([localEditor](const QString &file,
                                                 QStringList &buffer, int &version) {
        if (file != localEditor->filename())
            return false;
        buffer = localEditor->content();
        version = localEditor->document()->contentVersion();
        return true;
    }, [localEditor](const QString &file) {
        return file == localEditor->filename()
                ? localEditor->document()->contentVersion() : 0;
    });
    localEditor->setCppParser(localParser);
    parseFileBlockingForTest(localParser, localFile, "");
    QSignalSpy localStartedSpy(localParser.get(), &CppParser::parseStarted);
    localEditor->setAutoReparseEnabled(true);
    QCOMPARE(refactor.renameUndefinedLocalVariable(localEditor.get(), {4, 2}, "bar"),
             RenameResult::Success);
    QThread::msleep(60);
    QCoreApplication::processEvents();
    QCOMPARE(localStartedSpy.count(), 0);
    QVERIFY(localEditor->autoReparseEnabled());

    localEditor->reparse();
    QTRY_COMPARE(localStartedSpy.count(), 1);
    QTRY_VERIFY(!localParser->parsing());

    localEditor->setAutoReparseEnabled(false);
    localStartedSpy.clear();
    QCOMPARE(refactor.renameUndefinedLocalVariable(localEditor.get(), {4, 2}, "baz"),
             RenameResult::Success);
    localEditor->reparse();
    QThread::msleep(60);
    QCoreApplication::processEvents();
    QCOMPARE(localStartedSpy.count(), 0);
    QVERIFY(!localEditor->autoReparseEnabled());
    localEditor->setAutoReparseEnabled(true);
    localEditor->setCppParser(nullptr);
}

void TestCppRefactor::test_rename_undefined_local_conflict_and_scope()
{
    mFiles[mMainFile] = QStringList{"void f(){int existing; foo=existing;}"};
    mParser->addProjectFile(mMainFile);
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, header, "");
    mParser->addProjectFile(mMainFile);
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, mMainFile, "");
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
    parseFileBlockingForTest(mParser, a, "");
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
    parseFileBlockingForTest(mParser, a, "");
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
    parseFileBlockingForTest(mParser, a, "");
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

    parseFileBlockingForTest(mParser, mMainFile, "");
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

    parseFileBlockingForTest(mParser, mMainFile, "");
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

    auto verifyFailure = [&](const QByteArray &raw, const QByteArray &unitEncoding) {
        QFile f(badFile);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(f.write(raw), qint64(raw.size()));
        f.close();

        mProject->options().encoding = ENCODING_AUTO_DETECT;
        bool configured = false;
        for (const PProjectUnit &unit : mProject->unitList()) {
            if (unit->fileName() == badFile) {
                unit->setEncoding(unitEncoding);
                configured = true;
            }
        }
        QVERIFY(configured);

        parseFileBlockingForTest(mParser, mMainFile, "");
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
        QCOMPARE(in.readAll(), raw);
        QFile inMain(mMainFile);
        QVERIFY(inMain.open(QIODevice::ReadOnly));
        QVERIFY(QString::fromUtf8(inMain.readAll()).contains(QStringLiteral("sharedVal")));
    };

    QByteArray binaryBytes = QByteArrayLiteral("// ");
    binaryBytes.append('\0');
    binaryBytes.append(QByteArrayLiteral("\xFF\xFF\nint badUse() { return sharedVal; }\n"));
    verifyFailure(binaryBytes, ENCODING_PROJECT);
    verifyFailure(QByteArrayLiteral("// \xFF\xFF\xFF\nint badUse() { return sharedVal; }\n"), ENCODING_UTF8);
}

static QStringList replaceSpans(QStringList lines, QVector<QVector<int>> spans,
                               const QString &newWord)
{
    std::sort(spans.begin(), spans.end(), [](const QVector<int> &a, const QVector<int> &b) {
        if (a[0] != b[0])
            return a[0] > b[0];
        return a[1] > b[1];
    });
    for (const QVector<int> &s : spans)
        lines[s[0]].replace(s[1], s[2], newWord);
    return lines;
}

static QVector<QVector<int>> sortedSpans(QVector<QVector<int>> spans)
{
    std::sort(spans.begin(), spans.end(), [](const QVector<int> &a, const QVector<int> &b) {
        if (a[0] != b[0])
            return a[0] < b[0];
        return a[1] < b[1];
    });
    return spans;
}

static QVector<QVector<int>> occurrenceSpans(const SymbolReferenceResults &results)
{
    QVector<QVector<int>> spans;
    for (const SymbolReferenceFile &f : results.files) {
        for (const SymbolReference &r : f.references)
            spans.append({r.line, r.ch, r.length});
    }
    return sortedSpans(spans);
}

void TestCppRefactor::test_rename_c_parameter_device_demo()
{
    const QString srcPath = QDir(QStringLiteral(QT_TESTCASE_SOURCEDIR))
            .absoluteFilePath("resources/DeviceManagerDemo.c");
    QFile rf(srcPath);
    QVERIFY(rf.open(QIODevice::ReadOnly));
    QStringList original = QString::fromUtf8(rf.readAll()).split('\n');
    rf.close();
    if (original.last().isEmpty())
        original.removeLast();
    for (QString &l : original)
        if (l.endsWith('\r'))
            l.chop(1);
    QVERIFY(original.size() >= 102);

    const QString fileName = QDir::current().absoluteFilePath("tmp/DeviceManagerDemo.c");
    QFile wf(fileName);
    QVERIFY(wf.open(QIODevice::WriteOnly | QIODevice::Truncate));
    wf.write(original.join("\n").toUtf8());
    wf.close();

    mParser->setLanguage(ParserLanguage::C);
    mParser->addProjectFile(fileName);
    mFiles[fileName] = original;
    parseFileBlockingForTest(mParser, fileName, "");
    auto editor = makeEditor(fileName);
    editor->setFileType(FileType::CSource);

    const int paramLine = 98;
    QVector<int> bodyLines{100, 101, 102, 103, 104, 105};
    const int paramDevCh = original[paramLine].indexOf("dev");
    QVector<QVector<int>> expectedSpans{{paramLine, paramDevCh, 3}};
    for (int l : bodyLines) {
        const int bodyDevCh = original[l].lastIndexOf("dev");
        expectedSpans.append({l, bodyDevCh, 3});
    }
    const QStringList expected = replaceSpans(original, expectedSpans, "dev1");

    auto reload = [&](const QStringList &lines) {
        mFiles[fileName] = lines;
        editor->loadContent(lines);
        parseFileBlockingForTest(mParser, fileName, "");
    };
    auto referencePositions = [](const SymbolReferenceResults &r) {
        QVector<QVector<int>> v;
        for (const SymbolReferenceFile &f : r.files)
            for (const SymbolReference &s : f.references)
                v.append({s.line, s.ch, s.length});
        return sortedSpans(v);
    };

    reload(original);
    CppRefactor refactor;
    SymbolReferenceResults found;
    const int bodyCh = original[101].lastIndexOf("dev");
    QVERIFY(refactor.findOccurrences(editor.get(), {bodyCh, 101}, found));
    QCOMPARE(sortedSpans(expectedSpans), referencePositions(found));

    QVector<QSynedit::CharPos> positions;
    const int paramCh = original[paramLine].indexOf("dev");
    for (int d = 0; d < 3; ++d)
        positions.append({paramCh + d, paramLine});
    for (int d = 0; d < 3; ++d)
        positions.append({bodyCh + d, 101});
    const int line105Ch = original[105].lastIndexOf("dev") + 1;
    positions.append({line105Ch, 105});

    for (const QSynedit::CharPos &pos : positions) {
        reload(original);
        QCOMPARE(refactor.renameSymbol(editor.get(), pos, "dev1"), RenameResult::Success);
        QCOMPARE(editor->content(), expected);
    }

    reload(original);
    SymbolReferenceResults prep;
    QCOMPARE(refactor.prepareRename(editor.get(), {bodyCh, 101}, "dev1", std::nullopt, prep),
             RenameResult::Success);
    QCOMPARE(refactor.applyRename(editor.get(), prep, "dev1"), RenameResult::Success);
    QCOMPARE(editor->content(), expected);
}

void TestCppRefactor::test_rename_parameters_positions_and_multiline()
{
    mMainFile = QDir::current().absoluteFilePath("tmp/multi_params.cpp");
    mFiles[mMainFile] = QStringList{
        "void multi(",                              // 0
        "    int alpha,",                           // 1
        "    int *ptr,",                            // 2
        "    const int &ref,",                      // 3
        "    int (*cb)(int))",                      // 4
        "{",                                        // 5
        "    int v = alpha + *ptr + ref + cb(1);",  // 6
        "    ptr = &v;",                            // 7
        "}",                                        // 8
        "void multi(int other) {",                  // 9
        "    other += 1;",                          // 10
        "}"};                                       // 11
    const QStringList original = mFiles[mMainFile];
    mParser->addProjectFile(mMainFile);
    mParser->setLanguage(ParserLanguage::CPlusPlus);
    parseFileBlockingForTest(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;

    auto checkRename = [&](const QStringList &lines, const QVector<QVector<int>> &spans,
                           const QVector<QSynedit::CharPos> &fromPositions,
                           const QString &newWord) {
        const QStringList expected = replaceSpans(lines, spans, newWord);
        for (const QSynedit::CharPos &pos : fromPositions) {
            mFiles[mMainFile] = lines;
            editor->loadContent(lines);
            parseFileBlockingForTest(mParser, mMainFile, "");
            QCOMPARE(refactor.renameSymbol(editor.get(), pos, newWord), RenameResult::Success);
            QCOMPARE(editor->content(), expected);
            QCOMPARE(editor->content(), expected);
        }
    };

    const int aCh = original[1].indexOf("alpha");
    const int aUse = original[6].indexOf("alpha");
    checkRename(original, {{1, aCh, 5}, {6, aUse, 5}},
                {{aCh, 1}, {aCh + 2, 1}, {aCh + 4, 1}, {aUse, 6}, {aUse + 4, 6}}, "firstArg");

    const int pCh = original[2].indexOf("ptr");
    const int pUse1 = original[6].indexOf("ptr");
    const int pUse2 = original[7].indexOf("ptr");
    checkRename(original, {{2, pCh, 3}, {6, pUse1, 3}, {7, pUse2, 3}},
                {{pCh, 2}, {pCh + 2, 2}, {pUse1, 6}, {pUse2, 7}}, "nextPtr");

    const int rCh = original[3].indexOf("ref");
    const int rUse = original[6].indexOf("ref");
    checkRename(original, {{3, rCh, 3}, {6, rUse, 3}},
                {{rCh, 3}, {rCh + 2, 3}, {rUse, 6}}, "refArg");

    // Overloaded function's other parameter is not affected
    const int oCh = original[9].indexOf("other");
    const int oUse = original[10].indexOf("other");
    checkRename(original, {{9, oCh, 5}, {10, oUse, 5}},
                {{oCh, 9}, {oUse + 3, 10}}, "valueArg");

    // Lambda parameter on the same line as braces
    const QString lamFile = QDir::current().absoluteFilePath("tmp/lambda_params.cpp");
    mFiles[lamFile] = QStringList{
        "auto f = [](int lp, int other) { return lp + other; };"};
    QFile lf(lamFile);
    QVERIFY(lf.open(QIODevice::WriteOnly | QIODevice::Truncate));
    lf.write(mFiles[lamFile].join("\n").toUtf8());
    lf.close();
    mParser->addProjectFile(lamFile);
    parseFileBlockingForTest(mParser, lamFile, "");
    auto lamEditor = makeEditor(lamFile);
    const QString &lamLine = mFiles[lamFile][0];
    const int lp1 = lamLine.indexOf("lp");
    const int lp2 = lamLine.indexOf("lp", lp1 + 2);
    const QVector<QVector<int>> lpSpans{{0, lp1, 2}, {0, lp2, 2}};
    const QStringList lamExpected = replaceSpans(mFiles[lamFile], lpSpans, "p0");
    for (int ch : {lp1, lp1 + 1, lp2}) {
        mFiles[lamFile] = QStringList{
            "auto f = [](int lp, int other) { return lp + other; };"};
        lamEditor->loadContent(mFiles[lamFile]);
        parseFileBlockingForTest(mParser, lamFile, "");
        QCOMPARE(refactor.renameSymbol(lamEditor.get(), {ch, 0}, "p0"), RenameResult::Success);
        QCOMPARE(lamEditor->content(), lamExpected);
    }
}

void TestCppRefactor::test_rename_scopes_same_name_boundaries()
{
    mMainFile = QDir::current().absoluteFilePath("tmp/scopes_same_name.cpp");
    mParser->addProjectFile(mMainFile);
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;

    const QStringList original{
        "int value = 10;",                                                  // 0
        "namespace NS { int value = 20; int readNs() { return value; } }",   // 1
        "struct Box {",                                                     // 2
        "public:",                                                          // 3
        "    int value = 30;",                                              // 4
        "    int get() { return value + this->value; }",                    // 5
        "};",                                                               // 6
        "void worker(int value) {",                                         // 7
        "    value = value + 1;",                                           // 8
        "    { int value = 2; value = 3; }",                                // 9
        "    for (int value = 0; value < 1; ++value) { }",                  // 10
        "}",                                                                // 11
        "int useGlobal() { return value; }"};                               // 12
    mFiles[mMainFile] = original;

    auto check = [&](const QVector<QVector<int>> &spans, const QVector<QSynedit::CharPos> &fromPos,
                     const QString &newWord) {
        const QStringList expected = replaceSpans(original, spans, newWord);
        for (const QSynedit::CharPos &pos : fromPos) {
            mFiles[mMainFile] = original;
            editor->loadContent(original);
            parseFileBlockingForTest(mParser, mMainFile, "");
            QCOMPARE(refactor.renameSymbol(editor.get(), pos, newWord), RenameResult::Success);
            QCOMPARE(editor->content(), expected);
            QCOMPARE(editor->content(), expected);
        }
    };

    const int gCh = original[0].indexOf("value");
    const int gUse = original[12].indexOf("value");
    check({{0, gCh, 5}, {12, gUse, 5}},
          {{gCh, 0}, {gCh + 2, 0}, {gUse, 12}, {gUse + 4, 12}}, "globalV");

    const int nsD = original[1].indexOf("value");
    const int nsU = original[1].lastIndexOf("value");
    check({{1, nsD, 5}, {1, nsU, 5}}, {{nsD, 1}, {nsU, 1}}, "nsV");

    const int mCh = original[4].indexOf("value");
    const int mU1 = original[5].indexOf("value");
    const int mU2 = original[5].lastIndexOf("value");
    check({{4, mCh, 5}, {5, mU1, 5}, {5, mU2, 5}},
          {{mCh, 4}, {mU1, 5}, {mU2, 5}}, "memberV");

    const int pCh = original[7].indexOf("value");
    const int pU1 = original[8].indexOf("value");
    const int pU2 = original[8].lastIndexOf("value");
    check({{7, pCh, 5}, {8, pU1, 5}, {8, pU2, 5}},
          {{pCh, 7}, {pU1, 8}, {pU2, 8}}, "paramV");

    const int inCh = original[9].indexOf("value");
    const int inU = original[9].lastIndexOf("value");
    check({{9, inCh, 5}, {9, inU, 5}}, {{inCh, 9}, {inU, 9}}, "innerV");

    const int fD = original[10].indexOf("value");
    const int fCond = original[10].indexOf("value", fD + 5);
    const int fInc = original[10].lastIndexOf("value");
    check({{10, fD, 5}, {10, fCond, 5}, {10, fInc, 5}},
          {{fD, 10}, {fCond, 10}, {fInc, 10}}, "loopV");
}

void TestCppRefactor::test_rename_brace_line_scope_boundaries()
{
    mMainFile = QDir::current().absoluteFilePath("tmp/brace_line.cpp");
    mParser->addProjectFile(mMainFile);
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;

    // Same physical line contains inner decl, inner use, `}`, and outer use.
    const QStringList original{
        "int dev = 0;",                              // 0
        "void f() {",                                // 1
        "    int dev = 1;",                          // 2
        "    { int dev = 2; dev = 3; } dev = 4;",     // 3
        "    dev = 5;",                              // 4
        "}",                                         // 5
        "int g() { return dev; }"};                  // 6
    mFiles[mMainFile] = original;

    auto check = [&](const QVector<QVector<int>> &spans, const QVector<QSynedit::CharPos> &fromPos,
                     const QString &newWord) {
        const QStringList expected = replaceSpans(original, spans, newWord);
        for (const QSynedit::CharPos &pos : fromPos) {
            mFiles[mMainFile] = original;
            editor->loadContent(original);
            parseFileBlockingForTest(mParser, mMainFile, "");
            QCOMPARE(refactor.renameSymbol(editor.get(), pos, newWord), RenameResult::Success);
            QCOMPARE(editor->content(), expected);
            QCOMPARE(editor->content(), expected);
        }
    };

    const QString &line = original[3];
    const int innerDecl = line.indexOf("dev");
    const int innerUse = line.indexOf("dev", innerDecl + 3);
    const int outerUse = line.lastIndexOf("dev");
    QVERIFY(innerDecl >= 0 && innerUse > innerDecl && outerUse > innerUse);

    // Inner block variable: must not touch outer `dev = 4` on the same line after `}`.
    check({{3, innerDecl, 3}, {3, innerUse, 3}},
          {{innerDecl, 3}, {innerDecl + 1, 3}, {innerUse, 3}}, "inDev");

    // Outer local variable: decl line 2, `dev = 4` after `}` on line 3, `dev = 5` line 4.
    const int outerDecl = original[2].indexOf("dev");
    const int nextLineUse = original[4].indexOf("dev");
    check({{2, outerDecl, 3}, {3, outerUse, 3}, {4, nextLineUse, 3}},
          {{outerDecl, 2}, {outerUse, 3}, {nextLineUse, 4}}, "outDev");

    // Global `dev` declared on line 0, used in `g()` line 6 (same line as `{` and `}`).
    const int gDecl = original[0].indexOf("dev");
    const int gUse = original[6].indexOf("dev");
    check({{0, gDecl, 3}, {6, gUse, 3}}, {{gDecl, 0}, {gUse, 6}}, "glDev");

    // Function with parameter and body all on one line containing `{` and `}`.
    const QStringList oneLiner{
        "void h(int dev) { dev = 2; }",   // 0
        "void other(int dev) { dev++; }"}; // 1
    const int hD = oneLiner[0].indexOf("dev");
    const int hU = oneLiner[0].lastIndexOf("dev");
    for (int ch : {hD, hD + 1, hU}) {
        mFiles[mMainFile] = oneLiner;
        editor->loadContent(oneLiner);
        parseFileBlockingForTest(mParser, mMainFile, "");
        QCOMPARE(refactor.renameSymbol(editor.get(), {ch, 0}, "arg"), RenameResult::Success);
        QCOMPARE(editor->content(), (QStringList{
                 "void h(int arg) { arg = 2; }",
                 "void other(int dev) { dev++; }"}));
    }
}

void TestCppRefactor::test_rename_member_access_and_access_levels()
{
    mMainFile = QDir::current().absoluteFilePath("tmp/access_members.cpp");
    mParser->addProjectFile(mMainFile);
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;

    const QStringList original{
        "int item = 99;",                                                     // 0
        "int useGlobal() { return item; }",                                   // 1
        "class Base {",                                                       // 2
        "public:",                                                            // 3
        "    int item;  ",                                                    // 4
        "    void act(int v) { item = v; this->item = v + 1; }",              // 5
        "protected:",                                                         // 6
        "    int protVal;",                                                   // 7
        "    void protAct() { protVal = 1; this->protVal = 2; }",             // 8
        "private:",                                                           // 9
        "    int privVal;",                                                   // 10
        "    void privAct() { privVal = 3; this->privAct(); }",               // 11
        "    int defaultPriv;",                                               // 12
        "};",                                                                 // 13
        "struct PubStruct { int pubDef; };",                                  // 14
        "class Derived : public Base {",                                      // 15
        "public:",                                                            // 16
        "    void run(Derived *d) {",                                         // 17
        "        protVal = 5; d->protVal = 6; protAct(); d->protAct();",      // 18
        "    }",                                                              // 19
        "};",                                                                 // 20
        "void outside(Base *p, Base &r) {",                                   // 21
        "    p->item = 1; r.item = 2; p->act(3); r.act(4);",                  // 22
        "}"};                                                                 // 23
    mFiles[mMainFile] = original;

    auto check = [&](const QVector<QVector<int>> &spans, const QVector<QSynedit::CharPos> &fromPos,
                     const QString &newWord) {
        const QStringList expected = replaceSpans(original, spans, newWord);
        for (const QSynedit::CharPos &pos : fromPos) {
            mFiles[mMainFile] = original;
            editor->loadContent(original);
            parseFileBlockingForTest(mParser, mMainFile, "");
            QCOMPARE(refactor.renameSymbol(editor.get(), pos, newWord), RenameResult::Success);
            QCOMPARE(editor->content(), expected);
            QCOMPARE(editor->content(), expected);
        }
    };

    const int gD = original[0].indexOf("item");
    const int gU = original[1].indexOf("item");
    check({{0, gD, 4}, {1, gU, 4}}, {{gD, 0}, {gU, 1}}, "globalItem");

    const int fD = original[4].indexOf("item");
    QVector<QVector<int>> itemSpans{{4, fD, 4}};
    QVector<QSynedit::CharPos> itemFrom{{fD, 4}};
    for (int l : {5, 22}) {
        int idx = original[l].indexOf("item");
        while (idx >= 0) {
            itemSpans.append({l, idx, 4});
            itemFrom.append({idx, l});
            itemFrom.append({idx + 2, l});
            idx = original[l].indexOf("item", idx + 4);
        }
    }
    check(itemSpans, itemFrom, "fieldItem");

    // Cursor on receiver object `p` / `r` vs member `item` must select different targets.
    const int pObj = original[22].indexOf("p");
    mFiles[mMainFile] = original;
    editor->loadContent(original);
    parseFileBlockingForTest(mParser, mMainFile, "");
    SymbolReferenceResults pRes;
    QVERIFY(refactor.findOccurrences(editor.get(), {pObj, 22}, pRes));
    QCOMPARE(pRes.targets.size(), 1);
    QVERIFY(pRes.targets.first()->command != QStringLiteral("item"));

    // protected field & method across base and derived scopes
    const int pvD = original[7].indexOf("protVal");
    QVector<QVector<int>> pvSpans{{7, pvD, 7}};
    QVector<QSynedit::CharPos> pvFrom{{pvD, 7}};
    for (int l : {8, 18}) {
        int idx = original[l].indexOf("protVal");
        while (idx >= 0) {
            pvSpans.append({l, idx, 7});
            pvFrom.append({idx, l});
            idx = original[l].indexOf("protVal", idx + 7);
        }
    }
    check(pvSpans, pvFrom, "protField");

    const int pmD = original[8].indexOf("protAct");
    QVector<QVector<int>> pmSpans{{8, pmD, 7}};
    QVector<QSynedit::CharPos> pmFrom{{pmD, 8}};
    for (int l : {18}) {
        int idx = original[l].indexOf("protAct");
        while (idx >= 0) {
            pmSpans.append({l, idx, 7});
            pmFrom.append({idx, l});
            idx = original[l].indexOf("protAct", idx + 7);
        }
    }
    check(pmSpans, pmFrom, "protMethod");

    // private field & private method & default-private member before public label
    const int pvPriv = original[10].indexOf("privVal");
    QVector<QVector<int>> privSpans{{10, pvPriv, 7}};
    QVector<QSynedit::CharPos> privFrom{{pvPriv, 10}};
    int pIdx = original[11].indexOf("privVal");
    while (pIdx >= 0) {
        privSpans.append({11, pIdx, 7});
        privFrom.append({pIdx, 11});
        pIdx = original[11].indexOf("privVal", pIdx + 7);
    }
    check(privSpans, privFrom, "privField");

    const int actD = original[11].indexOf("privAct");
    const int actCall = original[11].lastIndexOf("privAct");
    check({{11, actD, 7}, {11, actCall, 7}}, {{actD, 11}, {actCall, 11}}, "privMethod");

    const int dpCh = original[12].indexOf("defaultPriv");
    check({{12, dpCh, 11}}, {{dpCh, 12}, {dpCh + 5, 12}}, "defPriv");

    const int pubDef = original[14].indexOf("pubDef");
    check({{14, pubDef, 6}}, {{pubDef, 14}}, "structPub");
}

void TestCppRefactor::test_rename_cursor_column_boundaries()
{
    mMainFile = QDir::current().absoluteFilePath("tmp/cursor_bounds.cpp");
    mParser->addProjectFile(mMainFile);
    const QStringList original{
        "int alpha = 1;",           // 0
        "int work() {",             // 1
        "    alpha = alpha + 1;",   // 2
        "    return alpha;",        // 3
        "}"};                       // 4
    mFiles[mMainFile] = original;
    parseFileBlockingForTest(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;

    const int ch0 = original[0].indexOf("alpha");
    const int ch1 = original[2].indexOf("alpha");
    const int ch2 = original[2].lastIndexOf("alpha");
    const int ch3 = original[3].indexOf("alpha");
    const QVector<QVector<int>> spans{
        {0, ch0, 5}, {2, ch1, 5},
        {2, ch2, 5},
        {3, ch3, 5}};
    const QStringList expected = replaceSpans(original, spans, "beta");

    QVector<QSynedit::CharPos> goodPositions;
    for (int d = 0; d <= 5; ++d)
        goodPositions.append({ch0 + d, 0});   // every char inside + right boundary after token
    const int useCh = original[2].indexOf("alpha");
    for (int d = 0; d <= 5; ++d)
        goodPositions.append({useCh + d, 2});

    for (const QSynedit::CharPos &pos : goodPositions) {
        mFiles[mMainFile] = original;
        editor->loadContent(original);
        parseFileBlockingForTest(mParser, mMainFile, "");
        SymbolReferenceResults found;
        QVERIFY2(refactor.findOccurrences(editor.get(), pos, found),
                 qUtf8Printable(QStringLiteral("findOccurrences failed at %1,%2").arg(pos.ch).arg(pos.line)));
        QCOMPARE(occurrenceSpans(found), sortedSpans(spans));
        mFiles[mMainFile] = original;
        editor->loadContent(original);
        parseFileBlockingForTest(mParser, mMainFile, "");
        QCOMPARE(refactor.renameSymbol(editor.get(), pos, "beta"), RenameResult::Success);
        QCOMPARE(editor->content(), expected);
    }

    // Punctuation / brace boundary positions must not corrupt unrelated code or crash.
    for (const QSynedit::CharPos &pos : QVector<QSynedit::CharPos>{{0, 0}, {3, 0}, {5, 0}, {0, 4}, {1, 4}, {0, 1}}) {
        mFiles[mMainFile] = original;
        editor->loadContent(original);
        parseFileBlockingForTest(mParser, mMainFile, "");
        SymbolReferenceResults found;
        const bool ok = refactor.findOccurrences(editor.get(), pos, found);
        if (ok) {
            for (const SymbolReference &r : found.files.value(0).references)
                QVERIFY(!r.lineText.isEmpty() || r.length == 0);
        }
    }
}

void TestCppRefactor::test_rename_overloads_and_ctor_dtor_positions()
{
    mMainFile = QDir::current().absoluteFilePath("tmp/overloads_ctor_dtor.cpp");
    mParser->addProjectFile(mMainFile);
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;

    // 3 overloads: rename subset {int, int,int} leaves {double} untouched; rename all changes all.
    const QStringList ovOrig{
        "void work(int a) {}",             // 0
        "void work(double b) {}",          // 1
        "void work(int a, int b) {}",      // 2
        "void call() {",                   // 3
        "    work(1);",                    // 4
        "    work(1.5);",                  // 5
        "    work(1, 2);",                 // 6
        "}"};                              // 7
    for (const QVector<int> &selectedLines : {QVector<int>{0, 2}, QVector<int>{0, 1, 2}}) {
        mFiles[mMainFile] = ovOrig;
        editor->loadContent(ovOrig);
        parseFileBlockingForTest(mParser, mMainFile, "");
        QVector<PStatement> selected;
        for (const PStatement &s : refactor.overloadsOf(editor.get(), {5, 4})) {
            for (int l : selectedLines) {
                if (s->definition.range.start.line == l)
                    selected.append(s);
            }
        }
        QCOMPARE(selected.size(), selectedLines.size());

        QVector<QVector<int>> spans;
        for (int l : selectedLines) {
            const int ch = ovOrig[l].indexOf("work");
            spans.append({l, ch, 4});
        }
        for (int l : {4, 5, 6}) {
            if (selectedLines.contains(l - 4)) {
                const int workCh = ovOrig[l].indexOf("work");
                spans.append({l, workCh, 4});
            }
        }
        const QStringList expected = replaceSpans(ovOrig, spans, "task");

        mFiles[mMainFile] = ovOrig;
        editor->loadContent(ovOrig);
        parseFileBlockingForTest(mParser, mMainFile, "");
        mFiles[mMainFile] = ovOrig;
        editor->loadContent(ovOrig);
        parseFileBlockingForTest(mParser, mMainFile, "");
        QCOMPARE(refactor.renameSymbol(editor.get(), {5, 4}, "task", selected), RenameResult::Success);
        QCOMPARE(editor->content(), expected);
    }

    const QStringList ctOrig{
        "class Widget {",                   // 0
        "public:",                          // 1
        "    Widget(int x);",               // 2
        "    ~Widget();",                   // 3
        "};",                               // 4
        "Widget::Widget(int x) {}",         // 5
        "Widget::~Widget() {}",             // 6
        "void use() {",                     // 7
        "    Widget w(1);",                 // 8
        "    Widget *p = new Widget(2);",   // 9
        "    p->~Widget();",                // 10
        "}"};                               // 11
    QVector<QVector<int>> ctSpans;
    for (int l : {0, 2, 3, 5, 6, 8, 9, 10}) {
        int idx = ctOrig[l].indexOf("Widget");
        while (idx >= 0) {
            ctSpans.append({l, idx, 6});
            idx = ctOrig[l].indexOf("Widget", idx + 6);
        }
    }
    const QStringList ctExpected = replaceSpans(ctOrig, ctSpans, "Gadget");

    // Class name and constructor initiation must include destructors; destructor initiation is rejected.
    QVector<QSynedit::CharPos> ctFrom;
    for (int l : {0, 2, 5, 8, 9}) {
        int idx = ctOrig[l].indexOf("Widget");
        while (idx >= 0) {
            ctFrom.append({idx, l});
            ctFrom.append({idx + 3, l});
            ctFrom.append({idx + 5, l});
            idx = ctOrig[l].indexOf("Widget", idx + 6);
        }
    }

    for (const QSynedit::CharPos &pos : ctFrom) {
        mFiles[mMainFile] = ctOrig;
        editor->loadContent(ctOrig);
        parseFileBlockingForTest(mParser, mMainFile, "");
        QCOMPARE(refactor.renameSymbol(editor.get(), pos, "Gadget"), RenameResult::Success);
        QCOMPARE(editor->content(), ctExpected);
        QCOMPARE(editor->content(), ctExpected);
    }
}

void TestCppRefactor::test_rename_operator_parameters_and_rejections()
{
    mMainFile = QDir::current().absoluteFilePath("tmp/operator_params.cpp");
    mParser->addProjectFile(mMainFile);
    const QStringList original{
        "struct Vec {",                                                        // 0
        "    int x;",                                                          // 1
        "    Vec operator+(const Vec &rhs) const { return Vec{x + rhs.x}; }",   // 2
        "    bool operator<(const Vec &other) const { return x < other.x; }",  // 3
        "    int operator[](int idx) const { return idx; }",                   // 4
        "};",                                                                  // 5
        "int run(const Vec &a, const Vec &b) {",                               // 6
        "    return (a + b).x + (a < b) + a[0];",                              // 7
        "}"};                                                                  // 8
    mFiles[mMainFile] = original;
    parseFileBlockingForTest(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;

    // Parameters of operator overloads ARE renameable and isolated per operator.
    const int rhsD = original[2].indexOf("rhs");
    const int rhsU = original[2].lastIndexOf("rhs");
    const int othD = original[3].indexOf("other");
    const int othU = original[3].lastIndexOf("other");
    const int idxD = original[4].indexOf("idx");
    const int idxU = original[4].lastIndexOf("idx");

    auto checkRename = [&](const QVector<QVector<int>> &spans,
                           const QVector<QSynedit::CharPos> &fromPos,
                           const QString &newWord) {
        const QStringList expected = replaceSpans(original, spans, newWord);
        for (const QSynedit::CharPos &pos : fromPos) {
            mFiles[mMainFile] = original;
            editor->loadContent(original);
            parseFileBlockingForTest(mParser, mMainFile, "");
            QCOMPARE(refactor.renameSymbol(editor.get(), pos, newWord), RenameResult::Success);
            QCOMPARE(editor->content(), expected);
            QCOMPARE(editor->content(), expected);
        }
    };
    checkRename({{2, rhsD, 3}, {2, rhsU, 3}}, {{rhsD, 2}, {rhsD + 1, 2}, {rhsU, 2}}, "rightVal");
    checkRename({{3, othD, 5}, {3, othU, 5}}, {{othD, 3}, {othU, 3}}, "rhsVal");
    checkRename({{4, idxD, 3}, {4, idxU, 3}}, {{idxD, 4}, {idxU, 4}}, "indexVal");

    // Non-renameable positions must be explicitly rejected without modifying a byte.
    QVector<QSynedit::CharPos> badPositions;
    for (int l : {2, 3, 4}) {
        const int opWord = original[l].indexOf("operator");
        badPositions.append({opWord, l});
        badPositions.append({opWord + 2, l});
    }
    const int plusInDecl = original[2].indexOf("+");
    badPositions.append({plusInDecl, 2});
    const int plusInExpr = original[2].indexOf("+", plusInDecl + 1);
    badPositions.append({plusInExpr, 2});
    badPositions.append({plusInExpr, 7}); // no plus on line 7, fallback rejects out-of-range too

    for (const QSynedit::CharPos &pos : badPositions) {
        mFiles[mMainFile] = original;
        editor->loadContent(original);
        parseFileBlockingForTest(mParser, mMainFile, "");
        SymbolReferenceResults prep;
        RenameResult pr = refactor.prepareRename(editor.get(), pos, "renamed", std::nullopt, prep);
        QVERIFY(refactor.renameSymbol(editor.get(), pos, "renamed") != RenameResult::Success);
        QVERIFY2(pr != RenameResult::Success,
                 qUtf8Printable(QStringLiteral("prepareRename succeeded at %1,%2").arg(pos.ch).arg(pos.line)));
        QCOMPARE(refactor.renameSymbol(editor.get(), pos, "renamed") != RenameResult::Success, true);
        QCOMPARE(editor->content(), original);
    }

    // Keywords, literals and structural punctuation must be rejected as well.
    const QStringList miscFile{
        "int main() {",
        "    int count = 42;",
        "    const char *s = \"text\";",
        "    if (count > 0) { return 1; }",
        "    return 0;",
        "}"};
    const QVector<QPair<int, QString>> miscTokens{
        {0, "int"}, {1, "int"}, {1, "42"}, {2, "text"}, {3, "if"}, {3, "{"}};
    QVector<QSynedit::CharPos> miscPositions;
    for (const auto &entry : miscTokens) {
        const int ch = miscFile[entry.first].indexOf(entry.second);
        miscPositions.append({ch, entry.first});
    }
    for (const QSynedit::CharPos &pos : miscPositions) {
        const int ch = pos.ch;
        const QSynedit::CharPos realPos{ch, pos.line};
        mFiles[mMainFile] = miscFile;
        editor->loadContent(miscFile);
        parseFileBlockingForTest(mParser, mMainFile, "");
        RenameResult mr = refactor.renameSymbol(editor.get(), realPos, "renamed");
        QCOMPARE(mr != RenameResult::Success, true);
        QCOMPARE(editor->content(), miscFile);
    }

    // Invalid replacement names must be rejected with InvalidInput.
    for (const QString &badName : QStringList{QString(), "123abc", "+", "class", "if", "a b", "operator"}) {
        mFiles[mMainFile] = original;
        editor->loadContent(original);
        parseFileBlockingForTest(mParser, mMainFile, "");
        QCOMPARE(refactor.renameSymbol(editor.get(), {rhsD, 2}, badName), RenameResult::InvalidInput);
        QCOMPARE(editor->content(), original);
    }
}

void TestCppRefactor::test_rename_destructor_rejected_and_ctor_class_family()
{
    mMainFile = QDir::current().absoluteFilePath("tmp/dtor_reject.cpp");
    mParser->addProjectFile(mMainFile);
    const QStringList original{
        "class Widget {",                   // 0
        "public:",                          // 1
        "    Widget(int x);",               // 2
        "    ~Widget();",                   // 3
        "    int val;",                     // 4
        "};",                               // 5
        "Widget::Widget(int x) : val(x) {}", // 6
        "Widget::~Widget() {}",             // 7
        "void cleanup(Widget *p) {",        // 8
        "    Widget local(1);",             // 9
        "    p->~Widget();",                // 10
        "}"};                               // 11
    mFiles[mMainFile] = original;
    parseFileBlockingForTest(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;

    // Initiating rename on a destructor declaration or definition is rejected with NotRenameable.
    const int w3 = original[3].indexOf("Widget");
    const int w7 = original[7].lastIndexOf("Widget");
    const QVector<QSynedit::CharPos> dtorPositions{
        {w3, 3}, {w3 + 2, 3}, {w7, 7}, {w7 + 4, 7}};
    for (const QSynedit::CharPos &pos : dtorPositions) {
        mFiles[mMainFile] = original;
        editor->loadContent(original);
        parseFileBlockingForTest(mParser, mMainFile, "");
        SymbolReferenceResults prep;
        RenameResult dpr = refactor.prepareRename(editor.get(), pos, "Gadget", std::nullopt, prep);
        QCOMPARE(dpr, RenameResult::NotRenameable);
        QCOMPARE(refactor.renameSymbol(editor.get(), pos, "Gadget"), RenameResult::NotRenameable);
        QCOMPARE(editor->content(), original);
    }

    // Renaming via class name or constructor also updates all dtors, preserving `~` and member `val`.
    QVector<QVector<int>> cleanSpans;
    for (int l : {0, 2, 3, 6, 7, 8, 9, 10}) {
        int idx = original[l].indexOf("Widget");
        while (idx >= 0) {
            cleanSpans.append({l, idx, 6});
            idx = original[l].indexOf("Widget", idx + 6);
        }
    }
    const QStringList expected = replaceSpans(original, cleanSpans, "Gadget");
    const int fw0 = original[0].indexOf("Widget");
    const int fw2 = original[2].indexOf("Widget");
    const int fw6Ctor = original[6].indexOf("Widget", 6);
    const int fw6Qual = original[6].indexOf("Widget");
    const int fw9 = original[9].indexOf("Widget");
    const QVector<QSynedit::CharPos> familyFrom{
        {fw0, 0},
        {fw2, 2},
        {fw2 + 2, 2},
        {fw6Ctor, 6},     // ctor name after `::`
        {fw6Qual, 6},     // qualifier before `::`
        {fw9, 9}};        // local object type use
    for (const QSynedit::CharPos &pos : familyFrom) {
        mFiles[mMainFile] = original;
        editor->loadContent(original);
        parseFileBlockingForTest(mParser, mMainFile, "");
        QCOMPARE(refactor.renameSymbol(editor.get(), pos, "Gadget"), RenameResult::Success);
        QCOMPARE(editor->content(), expected);
    }
    // Member `val` must never be touched by class family rename.
    QVERIFY(editor->content().at(4).contains(QStringLiteral("int val;")));
}

void TestCppRefactor::test_rename_complex_realistic_scenario()
{
    mMainFile = QDir::current().absoluteFilePath("tmp/complex_scenario.cpp");
    mParser->addProjectFile(mMainFile);
    auto editor = makeEditor(mMainFile);
    QStringList current{
        "namespace shop {",                                                        // 0
        "int count = 100;",                                                        // 1
        "class Item {",                                                            // 2
        "public:",                                                                 // 3
        "    Item(int code) : code(code), count(0) {}",                             // 4
        "    ~Item() {}",                                                          // 5
        "    int price() const { return code * 2; }",                               // 6
        "    void adjust(int count) { this->count = count; }",                      // 7
        "    int value() const { return code; }",                                   // 8
        "protected:",                                                              // 9
        "    int code;",                                                           // 10
        "private:",                                                                // 11
        "    int count;",                                                          // 12
        "};",                                                                      // 13
        "class Special : public Item {",                                           // 14
        "public:",                                                                 // 15
        "    Special(int code) : Item(code) {}",                                    // 16
        "    int run(int count) {",                                                // 17
        "        for (int i = 0; i < count; ++i) { adjust(i); }",                   // 18
        "        { int count = 9; adjust(count); }",                               // 19
        "        return this->count + code + shop::count;",                         // 20
        "    }",                                                                   // 21
        "};",                                                                      // 22
        "int compute(int x) { return x + 1; }",                                    // 23
        "int compute(double x) { return int(x) * 2; }",                            // 24
        "int runAll(Special &s) {",                                                // 25
        "    return compute(1) + compute(1.5) + s.price() + shop::count;",          // 26
        "}",                                                                       // 27
        "}"};                                                                      // 28

    auto applyStep = [&](const QString &fromToken, int refLine, int refOffset,
                         const QVector<QVector<int>> &expectedSpans,
                         const QString &toWord) {
        const int ch = current[refLine].indexOf(fromToken) + refOffset;
        QVERIFY2(ch >= refOffset,
                 qUtf8Printable(QStringLiteral("token %1 missing on line %2").arg(fromToken).arg(refLine + 1)));
        mFiles[mMainFile] = current;
        editor->loadContent(current);
        parseFileBlockingForTest(mParser, mMainFile, "");
        CppRefactor refactor;
        QCOMPARE(refactor.renameSymbol(editor.get(), {ch, refLine}, toWord), RenameResult::Success);
        const QStringList expected = replaceSpans(current, expectedSpans, toWord);
        QCOMPARE(editor->content(), expected);
        current = editor->content();
    };

    // Step 1: class family rename `Item` from ctor position -> updates class, ctors, dtors, base use, keeps member `code`.
    {
        QVector<QVector<int>> spans;
        for (int l : {2, 4, 5, 13, 14, 15, 16}) {
            int idx = current[l].indexOf("Item");
            if (idx >= 0 && current[l].mid(idx, 4) == QStringLiteral("Item"))
                spans.append({l, idx, 4});
        }
        // line 14 `class Special : public Item` contains Item at `public Item`, line 16 `Item(code)` base ctor call
        applyStep("Item", 4, 0, spans, "Product");
    }

    // Step 2: private member `count` on `this->count` line 20 must update Item::count decl + uses (`this->count`, ctor init, adjust) only for member, not params/globals.
    // Instead rename private field via line 12 declaration and assert exact affected spans computed from resolved positions is brittle by hand;
    // use findOccurrences to capture its reference set, then verify every span text is `count` and includes decl line 12 + line 20 `this->count` member part.
    {
        mFiles[mMainFile] = current;
        editor->loadContent(current);
        parseFileBlockingForTest(mParser, mMainFile, "");
        CppRefactor refactor;
        const int declCh = current[12].indexOf("count");
        SymbolReferenceResults found;
        QVERIFY(refactor.findOccurrences(editor.get(), {declCh, 12}, found));
        const QVector<QVector<int>> spans = occurrenceSpans(found);
        bool hasDecl = false, hasLine20Member = false;
        for (const QVector<int> &s : spans) {
            QCOMPARE(current[s[0]].mid(s[1], s[2]), QStringLiteral("count"));
            if (s[0] == 12) hasDecl = true;
            if (s[0] == 20 && s[1] == current[20].indexOf("count")) hasLine20Member = true;
        }
        QVERIFY(hasDecl && hasLine20Member);
        applyStep("count", 12, 0, spans, "itemCount");
    }

    // Step 3: local loop variable `i` on `{`/`}` line 18 -> only `i` decl and `i < count` and `++i` change.
    {
        const QString &l18 = current[18];
        const int iD = l18.indexOf("int i") + 4;
        QVector<QVector<int>> spans;
        int p = l18.indexOf('i', iD);
        while (p >= 0) {
            if ((p == 0 || (!l18.at(p - 1).isLetterOrNumber() && l18.at(p - 1) != '_'))
                    && (p + 1 == l18.size() || (!l18.at(p + 1).isLetterOrNumber() && l18.at(p + 1) != '_'))) {
                spans.append({18, p, 1});
            }
            p = l18.indexOf('i', p + 1);
        }
        QCOMPARE(spans.size(), 4);
        applyStep("int i", 18, 4, spans, "idx");
    }

    // Step 4: overload `compute(int)` only via selectedOverloads -> only line 23 decl and `compute(1)` call change.
    {
        mFiles[mMainFile] = current;
        editor->loadContent(current);
        parseFileBlockingForTest(mParser, mMainFile, "");
        CppRefactor refactor;
        const int computeCh = current[23].indexOf("compute");
        QVector<PStatement> overloads = refactor.overloadsOf(
                    editor.get(), {computeCh, 23});
        QVector<PStatement> selected;
        for (const PStatement &s : overloads)
            if (s->definition.range.start.line == 23)
                selected.append(s);
        QCOMPARE(selected.size(), 1);
        const int dCh = current[23].indexOf("compute");
        const int u1 = current[26].indexOf("compute");
        const QVector<QVector<int>> spans{{23, dCh, 7}, {26, u1, 7}};
        QCOMPARE(refactor.renameSymbol(editor.get(), {dCh, 23}, "computeOne", selected),
                 RenameResult::Success);
        QCOMPARE(editor->content(), replaceSpans(current, spans, "computeOne"));
        current = editor->content();
    }

    // Step 5: global namespace `shop::count` on line 20 and 26 stays separate from member `itemCount`; rename global `count` decl on line 1.
    {
        const int gD = current[1].indexOf("count");
        const int gU20 = current[20].indexOf("count"); // `shop::count` last `count`
        const int lastC20 = current[20].lastIndexOf("count");
        const int lastC26 = current[26].lastIndexOf("count");
        applyStep("count", 1, 0, {{1, gD, 5}, {20, lastC20, 5}, {26, lastC26, 5}}, "maxItems");
    }
}

void TestCppRefactor::test_rename_control_statement_variables()
{
    mMainFile = QDir::current().absoluteFilePath("tmp/control_vars.cpp");
    mParser->addProjectFile(mMainFile);
    auto editor = makeEditor(mMainFile);
    mFiles[mMainFile] = QStringList{"int seed;"}; // ensure initial editor lines non-empty

    auto wordCols = [](const QString &line, const QString &word) {
        QVector<int> cols;
        int from = 0;
        while (true) {
            const int p = line.indexOf(word, from);
            if (p < 0)
                break;
            const bool leftOk = p == 0 || (!line.at(p - 1).isLetterOrNumber() && line.at(p - 1) != '_');
            const int after = p + word.size();
            const bool rightOk = after == line.size()
                    || (!line.at(after).isLetterOrNumber() && line.at(after) != '_');
            if (leftOk && rightOk)
                cols.append(p);
            from = p + word.size();
        }
        return cols;
    };

    auto checkCase = [&](const QString &label, const QStringList &before,
                        const QVector<QVector<int>> &expectedSpans,
                        const QVector<QSynedit::CharPos> &fromPositions,
                        const QString &newWord) {
        const QStringList expected = replaceSpans(before, expectedSpans, newWord);
        const QVector<QVector<int>> wantRefs = sortedSpans(expectedSpans);
        for (const QSynedit::CharPos &pos : fromPositions) {
            mFiles[mMainFile] = before;
            editor->loadContent(before);
            parseFileBlockingForTest(mParser, mMainFile, "");
            CppRefactor refactor;
            SymbolReferenceResults found;
            QVERIFY2(refactor.findOccurrences(editor.get(), pos, found),
                     qUtf8Printable(label + QStringLiteral(" findOccurrences failed")));
            QCOMPARE(occurrenceSpans(found), wantRefs);
            QCOMPARE(refactor.renameSymbol(editor.get(), pos, newWord), RenameResult::Success);
            QCOMPARE(editor->content(), expected);
        }
    };

    // 1. Classic for-init variable shadows outer local; all header/body uses rename, outer untouched.
    {
        const QStringList b{
            "void f() {",
            "    int total = 0;",
            "    for (int total = 0; total < 3; ++total) { total += 1; }",
            "    total = 5;",
            "}"};
        const QVector<int> cols = wordCols(b[2], "total");
        QCOMPARE(cols.size(), 4);
        QVector<QVector<int>> spans;
        for (int c : cols) spans.append({2, c, 5});
        checkCase("for-init", b, spans,
                  {{cols[0], 2}, {cols[0] + 2, 2}, {cols[3], 2}, {cols[1], 2}}, "i");
    }

    // 2. Range-for (foreach) variable and outer parameter sharing the name are isolated both ways.
    {
        const QStringList b{
            "void g(int elem) {",
            "    int arr[1] = {0};",
            "    for (auto &elem : arr) { elem = 2; }",
            "    elem = 3;",
            "}"};
        const QVector<int> loopCols = wordCols(b[2], "elem");
        QCOMPARE(loopCols.size(), 2);
        const QVector<QVector<int>> loopSpans{{2, loopCols[0], 4}, {2, loopCols[1], 4}};
        checkCase("range-for loop var", b, loopSpans,
                  {{loopCols[0], 2}, {loopCols[1], 2}}, "item");

        const int outerDecl = b[0].indexOf("elem");
        const int outerUse = b[3].indexOf("elem");
        checkCase("range-for outer param", b,
                  {{0, outerDecl, 4}, {3, outerUse, 4}},
                  {{outerDecl, 0}, {outerUse, 3}}, "outerArg");
    }

    // 3. switch init-statement variable vs outer variable after switch.
    {
        const QStringList b{
            "void s() {",
            "    int mode = 1;",
            "    switch (int mode = 2; mode) {",
            "    case 1: mode++; break;",
            "    }",
            "    mode = 3;",
            "}"};
        const QVector<int> c2 = wordCols(b[2], "mode");
        const QVector<int> c3 = wordCols(b[3], "mode");
        QCOMPARE(c2.size(), 2);
        QCOMPARE(c3.size(), 1);
        const QVector<QVector<int>> swSpans{{2, c2[0], 4}, {2, c2[1], 4}, {3, c3[0], 4}};
        checkCase("switch-init", b, swSpans,
                  {{c2[0], 2}, {c2[1], 2}, {c3[0], 3}}, "swMode");
        checkCase("switch outer", b, {{1, 8, 4}, {5, 4, 4}},
                  {{8, 1}, {4, 5}}, "outMode");
    }

    // 4. if init-statement variable visible in both then and else branches, not after if.
    {
        const QStringList b{
            "void h() {",
            "    int cond = 0;",
            "    if (int cond = 4; cond > 0) { cond += 1; } else { cond -= 1; }",
            "    cond = 9;",
            "}"};
        const QVector<int> cols = wordCols(b[2], "cond");
        QCOMPARE(cols.size(), 4);
        QVector<QVector<int>> spans;
        for (int c : cols) spans.append({2, c, 4});
        checkCase("if-init", b, spans,
                  {{cols[0], 2}, {cols[2], 2}, {cols[3], 2}}, "flagV");
    }

    // 5. if constexpr init-statement variable.
    {
        const QStringList b{
            "void ic() {",
            "    int cfg = 0;",
            "    if constexpr (int cfg = 1; cfg > 0) { cfg++; }",
            "    cfg = 2;",
            "}"};
        const QVector<int> cols = wordCols(b[2], "cfg");
        QCOMPARE(cols.size(), 3);
        QVector<QVector<int>> spans;
        for (int c : cols) spans.append({2, c, 3});
        checkCase("if-constexpr-init", b, spans,
                  {{cols[0], 2}, {cols[1], 2}, {cols[2], 2}}, "cfgFlag");
    }

    // 6. while condition-declared variable vs outer variable after loop.
    {
        const QStringList b{
            "void wfn() {",
            "    int w = 1;",
            "    while (int w = 2; w) { w--; }",
            "    w = 3;",
            "}"};
        const QVector<int> cols = wordCols(b[2], "w");
        QCOMPARE(cols.size(), 3);
        QVector<QVector<int>> spans;
        for (int c : cols) spans.append({2, c, 1});
        checkCase("while-cond-var", b, spans,
                  {{cols[0], 2}, {cols[2], 2}}, "condW");
    }

    // 7. Catch exception parameters: two catches sharing param name plus local in try are isolated.
    {
        const QStringList b{
            "struct Err { int value; };",
            "void ct() {",
            "    try { int err = 0; } catch (const Err &err) { err.value; } catch (int err) { err++; }",
            "}"};
        const QVector<int> cols = wordCols(b[2], "err");
        QCOMPARE(cols.size(), 5);
        const QVector<QVector<int>> firstCatchSpans{{2, cols[1], 3}, {2, cols[2], 3}};
        checkCase("catch param first", b, firstCatchSpans,
                  {{cols[1], 2}, {cols[1] + 1, 2}, {cols[2], 2}}, "caught");
        const QVector<QVector<int>> secondCatchSpans{{2, cols[3], 3}, {2, cols[4], 3}};
        checkCase("catch param second", b, secondCatchSpans,
                  {{cols[3], 2}, {cols[4], 2}}, "errCode");
    }
}

void TestCppRefactor::test_keyword_cleanup_regressions()
{
    // test-refactor never calls initializeParserGlobals(); keywords must still work via static table.
    for (const QString &kw : {QStringLiteral("class"), QStringLiteral("for"), QStringLiteral("int"),
                              QStringLiteral("if"), QStringLiteral("public"), QStringLiteral("private"),
                              QStringLiteral("protected"), QStringLiteral("struct"),
                              QStringLiteral("namespace"), QStringLiteral("operator"),
                              QStringLiteral("while"), QStringLiteral("switch")}) {
        QVERIFY2(isCppKeyword(kw), qUtf8Printable(kw));
    }
    for (const QString &nonKw : {QStringLiteral("foo"), QStringLiteral("__attribute__"),
                                 QStringLiteral("override"), QStringLiteral("final"),
                                 QString(), QStringLiteral("intx")}) {
        QVERIFY2(!isCppKeyword(nonKw), qUtf8Printable(nonKw));
    }
    const QString extKw = QStringLiteral("__attribute__");
    QCOMPARE(lookupCppKeyword(hashIdentifierText(extKw), extKw), CppKeyword::GnuAttributeAlt);

    // Conversion operator target type reference updates when target type is renamed.
    mMainFile = QDir::current().absoluteFilePath("tmp/conv_op_rename.cpp");
    mParser->addProjectFile(mMainFile);
    const QStringList before{
        "struct Target { int x; };",
        "struct Src {",
        "    operator Target() const { return Target{1}; }",
        "};"};
    mFiles[mMainFile] = before;
    parseFileBlockingForTest(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;
    const int declCh = before[0].indexOf("Target");
    QCOMPARE(refactor.renameSymbol(editor.get(), {declCh, 0}, "Other"), RenameResult::Success);
    const QStringList expected{
        "struct Other { int x; };",
        "struct Src {",
        "    operator Other() const { return Other{1}; }",
        "};"};
    QCOMPARE(editor->content(), expected);
}

void TestCppRefactor::test_rename_scope_boundary_and_prototype_cases()
{
    mParser->setLanguage(ParserLanguage::CPlusPlus);
    mParser->addProjectFile(mMainFile);
    CppRefactor refactor;

    {
        const QStringList lines{
            "void protoFn(int outerP);",
            "{ int localB = 1; int moreB = localB; }",
            "void otherFn() { int outerP = 2; use(outerP); }"
        };
        mFiles[mMainFile] = lines;
        parseFileBlockingForTest(mParser, mMainFile, "");
        auto editor = makeEditor(mMainFile);

        QStringList expectedLocalB = lines;
        expectedLocalB[1].replace("localB", "localB2");
        const int declB = lines.at(1).indexOf("localB");
        const int useB = lines.at(1).lastIndexOf("localB");
        for (int col : {declB, useB}) {
            mFiles[mMainFile] = lines;
            editor->loadContent(lines);
            parseFileBlockingForTest(mParser, mMainFile, "");
            QCOMPARE(refactor.renameSymbol(editor.get(), {col, 1}, "localB2"), RenameResult::Success);
            QCOMPARE(editor->content(), expectedLocalB);
        }

        QStringList expectedOuterP = lines;
        expectedOuterP[2].replace("outerP", "renamedOuterP");
        const int declOuter = lines.at(2).indexOf("outerP");
        const int useOuter = lines.at(2).lastIndexOf("outerP");
        for (int col : {declOuter, useOuter}) {
            mFiles[mMainFile] = lines;
            editor->loadContent(lines);
            parseFileBlockingForTest(mParser, mMainFile, "");
            QCOMPARE(refactor.renameSymbol(editor.get(), {col, 2}, "renamedOuterP"), RenameResult::Success);
            QCOMPARE(editor->content(), expectedOuterP);
        }
    }

    {
        const QStringList lines{
            "void f(bool c) {",
            "  if (int sharedV = 1; sharedV > 0) a(sharedV); else b(sharedV);",
            "  int keepV = 0;",
            "}"
        };
        QStringList expected = lines;
        expected[1].replace("sharedV", "renamedV");
        QVector<int> cols;
        int pos = lines.at(1).indexOf("sharedV");
        while (pos >= 0) {
            cols.append(pos);
            pos = lines.at(1).indexOf("sharedV", pos + 7);
        }
        QCOMPARE(cols.size(), 4);
        for (int col : cols) {
            mFiles[mMainFile] = lines;
            auto editor = makeEditor(mMainFile);
            editor->loadContent(lines);
            parseFileBlockingForTest(mParser, mMainFile, "");
            QCOMPARE(refactor.renameSymbol(editor.get(), {col, 1}, "renamedV"), RenameResult::Success);
            QCOMPARE(editor->content(), expected);
        }
    }

    {
        const QString line = "void g() { int shadow = 1; { int shadow = 2; use(shadow); } use(shadow); }";
        const QStringList lines{line};
        QVector<int> allCols;
        int pos = line.indexOf("shadow");
        while (pos >= 0) {
            allCols.append(pos);
            pos = line.indexOf("shadow", pos + 6);
        }
        QCOMPARE(allCols.size(), 4);
        const QVector<QVector<int>> innerSpans{
            {0, allCols.at(1), 6}, {0, allCols.at(2), 6}};
        const QVector<QVector<int>> outerSpans{
            {0, allCols.at(0), 6}, {0, allCols.at(3), 6}};
        for (const auto &entry : QVector<QPair<QVector<QVector<int>>, QVector<QVector<int>>>>{
                 {innerSpans, outerSpans}, {outerSpans, innerSpans}}) {
            const QString word = entry.first == innerSpans ? "innerS" : "outerS";
            const QStringList expected = replaceSpans(lines, entry.first, word);
            const QVector<int> fromCols = entry.first == innerSpans
                    ? QVector<int>{allCols.at(1), allCols.at(2)}
                    : QVector<int>{allCols.at(0), allCols.at(3)};
            for (int col : fromCols) {
                mFiles[mMainFile] = lines;
                auto editor = makeEditor(mMainFile);
                parseFileBlockingForTest(mParser, mMainFile, "");
                QCOMPARE(refactor.renameSymbol(editor.get(), {col, 0}, word), RenameResult::Success);
                QCOMPARE(editor->content(), expected);
            }
        }
    }
}
namespace {

QStringList sortedRefKeys(const SymbolReferenceResults &results)
{
    QStringList keys;
    for (const SymbolReferenceFile &file : results.files) {
        for (const SymbolReference &r : file.references) {
            keys.append(QString("%1|%2|%3|%4")
                    .arg(file.fileName).arg(r.line).arg(r.ch).arg(r.length));
        }
    }
    std::sort(keys.begin(), keys.end());
    return keys;
}

} // namespace

void TestCppRefactor::test_find_occurrences_class_family_from_dtor_and_ctors()
{
    mMainFile = QDir::current().absoluteFilePath("tmp/find_class_family.cpp");
    mFiles[mMainFile] = QStringList{
        "class Widget {",                   // 0
        "public:",                          // 1
        "    Widget(int x);",               // 2
        "    ~Widget();",                   // 3
        "    int val;",                     // 4
        "};",                               // 5
        "Widget::Widget(int x) : val(x) {}", // 6
        "Widget::~Widget() {}",             // 7
        "void use(Widget *p) {",            // 8
        "    Widget local(1);",             // 9
        "    p->~Widget();",                // 10
        "}"};                               // 11
    mParser->addProjectFile(mMainFile);
    parseFileBlockingForTest(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;

    QStringList expectedKeys;
    for (int l : {0, 2, 3, 6, 7, 8, 9, 10}) {
        int idx = mFiles[mMainFile][l].indexOf("Widget");
        while (idx >= 0) {
            expectedKeys.append(QString("%1|%2|%3|%4")
                    .arg(mMainFile).arg(l).arg(idx).arg(6));
            idx = mFiles[mMainFile][l].indexOf("Widget", idx + 6);
        }
    }
    std::sort(expectedKeys.begin(), expectedKeys.end());

    const QVector<QSynedit::CharPos> fromPositions{
        {mFiles[mMainFile][0].indexOf("Widget"), 0},
        {mFiles[mMainFile][2].indexOf("Widget") + 2, 2},
        {mFiles[mMainFile][3].indexOf("Widget"), 3},
        {mFiles[mMainFile][3].indexOf("~") + 1, 3},
        {mFiles[mMainFile][6].indexOf("Widget"), 6},
        {mFiles[mMainFile][6].lastIndexOf("Widget"), 6},
        {mFiles[mMainFile][7].indexOf("Widget"), 7},
        {mFiles[mMainFile][10].indexOf("Widget"), 10}};
    for (const QSynedit::CharPos &pos : fromPositions) {
        SymbolReferenceResults results;
        QVERIFY2(refactor.findOccurrences(editor.get(), pos, results),
                 qPrintable(QString("find failed at %1,%2").arg(pos.ch).arg(pos.line)));
        QCOMPARE(sortedRefKeys(results), expectedKeys);
    }

    const QSynedit::CharPos dtorPos{mFiles[mMainFile][3].indexOf("Widget"), 3};
    SymbolReferenceResults prep;
    QCOMPARE(refactor.prepareRename(editor.get(), dtorPos, "Gadget", std::nullopt, prep),
             RenameResult::NotRenameable);
}

void TestCppRefactor::test_find_occurrences_nonvirtual_overloads_at_all_sites()
{
    mMainFile = QDir::current().absoluteFilePath("tmp/nonvirtual_overload_find.cpp");
    mFiles[mMainFile] = QStringList{
        "void f(int);",                 // 0
        "void f(double);",              // 1
        "namespace A { void f(int); }", // 2
        "struct C { void f(int); };",   // 3
        "void f(int) {}",               // 4
        "void f(double) {}",            // 5
        "void (*pf)(int) = &f;",        // 6
        "void use() {",                 // 7
        "    f(1);",                    // 8
        "    f(1.0);",                  // 9
        "    A::f(2);",                 // 10
        "    C c; c.f(3);",             // 11
        "}"};                           // 12
    mParser->addProjectFile(mMainFile);
    parseFileBlockingForTest(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;

    QStringList expectedKeys;
    for (int l : {0, 1, 4, 5, 6, 8, 9}) {
        const QString &line = mFiles[mMainFile][l];
        const int idx = l == 6 ? line.lastIndexOf("f") : line.indexOf("f");
        expectedKeys.append(QString("%1|%2|%3|%4").arg(mMainFile).arg(l).arg(idx).arg(1));
    }
    std::sort(expectedKeys.begin(), expectedKeys.end());

    for (int l : {0, 1, 6, 8, 9}) {
        const QString &line = mFiles[mMainFile][l];
        const int ch = l == 6 ? line.lastIndexOf("f") : line.indexOf("f");
        SymbolReferenceResults results;
        QVERIFY2(refactor.findOccurrences(editor.get(), {ch, l}, results),
                 qPrintable(QString("find failed on line %1").arg(l)));
        QCOMPARE(sortedRefKeys(results), expectedKeys);
    }
}

void TestCppRefactor::test_rename_nonvirtual_hiding_isolated()
{
    mMainFile = QDir::current().absoluteFilePath("tmp/nonvirtual_hiding.cpp");
    const QStringList lines{
        "struct B { void f(); };",                   // 0
        "struct D : B { void f(); };",               // 1
        "void B::f() {}",                            // 2
        "void D::f() {}",                            // 3
        "void use(B *b, D *d) { b->f(); d->f(); }"}; // 4
    const int bDeclCh = lines[0].lastIndexOf("f");
    const int bDefCh = lines[2].indexOf("f");
    const int bCallCh = lines[4].indexOf("b->f()") + 3;
    const int dCallCh = lines[4].indexOf("d->f()") + 3;

    mFiles[mMainFile] = lines;
    parseFileBlockingForTest(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;

    const QVector<QVector<int>> bSpans{
        {0, bDeclCh, 1}, {2, bDefCh, 1}, {4, bCallCh, 1}};
    QCOMPARE(refactor.renameSymbol(editor.get(), {bDeclCh, 0}, "renamedB"),
             RenameResult::Success);
    QCOMPARE(editor->content(), replaceSpans(lines, bSpans, "renamedB"));

    mFiles[mMainFile] = lines;
    editor->loadContent(lines);
    parseFileBlockingForTest(mParser, mMainFile, "");
    const QVector<QVector<int>> dSpans{
        {1, lines[1].lastIndexOf("f"), 1}, {3, lines[3].lastIndexOf("f"), 1}, {4, dCallCh, 1}};
    QCOMPARE(refactor.renameSymbol(editor.get(), {dCallCh, 4}, "renamedD"),
             RenameResult::Success);
    QCOMPARE(editor->content(), replaceSpans(lines, dSpans, "renamedD"));
}

void TestCppRefactor::test_internal_linkage_shared_header_across_tus()
{
    const QString header = QDir::current().absoluteFilePath("tmp/il_shared.h");
    const QString a = QDir::current().absoluteFilePath("tmp/il_a.cpp");
    const QString b = QDir::current().absoluteFilePath("tmp/il_b.cpp");
    auto setup = [&]() {
        mFiles[header] = QStringList{
            "static int counter;",
            "static void tick() {}",
            "namespace { int hidden = 0; }",
        };
        mFiles[a] = QStringList{
            "#include \"il_shared.h\"",
            "static int localOnly = 1;",
            "int useA(){ counter++; tick(); hidden++; return localOnly; }",
        };
        mFiles[b] = QStringList{
            "#include \"il_shared.h\"",
            "static int localOnly = 2;",
            "int useB(){ counter++; tick(); hidden++; return localOnly; }",
        };
        mMainFile = a;
        setProjectFiles({header, a, b});
        parseFileBlockingForTest(mParser, a, "");
    };
    auto makeProvider = [this](const QString &fileName, QStringList &buffer) {
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    };

    setup();
    {
        auto editor = makeEditor(a);
        CppRefactor refactor(mProject, makeProvider);
        const QString line = mFiles[a].at(2);
        for (const QString &word : {QString("counter"), QString("tick"), QString("hidden")}) {
            SymbolReferenceResults results;
            QVERIFY(refactor.findOccurrences(editor.get(), {line.indexOf(word), 2}, results));
            QSet<QString> filesWithHits;
            for (const SymbolReferenceFile &file : results.files) {
                if (!file.references.isEmpty())
                    filesWithHits.insert(file.fileName);
            }
            QCOMPARE(filesWithHits, QSet<QString>({header, a, b}));
            QCOMPARE(results.count(), 3);
        }
    }

    for (const QString &word : {QString("counter"), QString("tick"), QString("hidden")}) {
        init();
        setup();
        auto editor = makeEditor(a);
        CppRefactor refactor(mProject, makeProvider);
        const int useCh = mFiles[a].at(2).indexOf(word);
        const QString newName = word + "Renamed";
        QCOMPARE(refactor.renameSymbol(editor.get(), {useCh, 2}, newName),
                 RenameResult::Success);
        QFile hf(header), bf(b);
        QVERIFY(hf.open(QIODevice::ReadOnly));
        QVERIFY(bf.open(QIODevice::ReadOnly));
        const QString hText = QString::fromUtf8(hf.readAll());
        const QString aText = editor->content().join('\n');
        const QString bText = QString::fromUtf8(bf.readAll());
        const QRegularExpression oldWordRegex(
                QString("\\b%1\\b").arg(QRegularExpression::escape(word)));
        QVERIFY(hText.contains(newName));
        QVERIFY(aText.contains(newName));
        QVERIFY(bText.contains(newName));
        QVERIFY(!oldWordRegex.match(hText).hasMatch());
        QVERIFY(!oldWordRegex.match(aText).hasMatch());
        QVERIFY(!oldWordRegex.match(bText).hasMatch());
        QVERIFY(aText.contains("localOnly"));
        QVERIFY(bText.contains("localOnly"));
    }

    init();
    setup();
    auto editor = makeEditor(a);
    CppRefactor refactor(mProject, makeProvider);
    const int localCh = mFiles[a].at(2).indexOf("localOnly");
    SymbolReferenceResults localResults;
    QVERIFY(refactor.findOccurrences(editor.get(), {localCh, 2}, localResults));
    for (const SymbolReferenceFile &file : localResults.files)
        QVERIFY(file.fileName != b || file.references.isEmpty());
    QCOMPARE(refactor.renameSymbol(editor.get(), {localCh, 2}, "onlyA"),
             RenameResult::Success);
    QFile bf(b);
    QVERIFY(bf.open(QIODevice::ReadOnly));
    QVERIFY(QString::fromUtf8(bf.readAll()).contains("localOnly"));
}

void TestCppRefactor::test_refactor_parser_lock_released_on_paths()
{
    mMainFile = QDir::current().absoluteFilePath("tmp/lock_paths.cpp");
    mFiles[mMainFile] = QStringList{
        "void f(int);",
        "void f(double);",
        "void use(){ f(1); }",
    };
    setProjectFiles({mMainFile});
    parseFileBlockingForTest(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor(mProject, [this](const QString &fileName, QStringList &buffer) {
        if (!mFiles.contains(fileName))
            return false;
        buffer = mFiles.value(fileName);
        return true;
    });

    auto verifyUnlocked = [this]() {
        QVERIFY(mParser->freeze());
        mParser->unFreeze();
        const quint64 token = mParser->freezeBlocking();
        QVERIFY(token != 0);
        mParser->unFreezeBlocking(token);
    };

    SymbolReferenceResults results;
    QVERIFY(!refactor.findOccurrences(editor.get(), {-1, 0}, results));
    verifyUnlocked();
    QVERIFY(!refactor.findOccurrences(editor.get(), {1, 0}, results));
    verifyUnlocked();
    QVERIFY(refactor.findOccurrences(editor.get(), {5, 0}, results));
    verifyUnlocked();
    QVERIFY(refactor.findOccurrences(editor.get(), {12, 2}, results));
    verifyUnlocked();
    QVERIFY(refactor.findOccurrences(editor.get(), "f", "", SymbolReferenceScope::WholeProject, results));
    verifyUnlocked();
    QVERIFY(!refactor.overloadsOf(editor.get(), {5, 0}).isEmpty());
    verifyUnlocked();
    QVERIFY(refactor.overloadsOf(editor.get(), {-5, 0}).isEmpty());
    verifyUnlocked();

    SymbolReferenceResults prep;
    QVERIFY(refactor.prepareRename(editor.get(), {0, 0}, "1bad", std::nullopt, prep)
            != RenameResult::Success);
    verifyUnlocked();
    QVERIFY(refactor.prepareRename(editor.get(), {5, 0}, "renamed", std::nullopt, prep)
            == RenameResult::Success);
    verifyUnlocked();

    editor->loadContent(QStringList{"void freshSymbol();", "void use2(){ freshSymbol(); }"});
    mFiles[mMainFile] = editor->content();
    SymbolReferenceResults freshResults;
    QVERIFY(refactor.findOccurrences(editor.get(), {5, 0}, freshResults));
    QCOMPARE(freshResults.count(), 2);
    verifyUnlocked();
}

void TestCppRefactor::test_symbol_at_cursor_and_virtual_chain_modes()
{
    mMainFile = QDir::current().absoluteFilePath("tmp/virtual_chain_find.cpp");
    mFiles[mMainFile] = QStringList{
        "struct Base {",                     // 0
        "    virtual void run(int);",        // 1
        "    virtual void run(double);",     // 2
        "    virtual void pure() = 0;",      // 3
        "    void plain();",                 // 4
        "};",                                // 5
        "struct Mid : Base {",               // 6
        "    void run(int) override;",       // 7
        "    void run(double) override;",    // 8
        "    void pure() override;",         // 9
        "};",                                // 10
        "struct Leaf : Mid {",               // 11
        "    void run(int);",                // 12
        "};",                                // 13
        "void Base::run(int) {}",            // 14
        "void Mid::run(int) {}",             // 15
        "void Leaf::run(int) {}",            // 16
        "void Base::run(double) {}",         // 17
        "void Mid::run(double) {}",          // 18
        "void use(Base *b, Leaf *l) {",      // 19
        "    b->run(1);",                    // 20
        "    b->run(1.0);",                  // 21
        "    l->run(2);",                    // 22
        "}",                                 // 23
        "void localFn() {",                  // 24
        "    missingVar = 1;",               // 25
        "}"};                                // 26
    mParser->addProjectFile(mMainFile);
    parseFileBlockingForTest(mParser, mMainFile, "");
    auto editor = makeEditor(mMainFile);
    CppRefactor refactor;

    const int leafRunCh = mFiles[mMainFile][12].indexOf("run");
    const SymbolCursorInfo leafInfo = refactor.symbolAtCursor(editor.get(), {leafRunCh, 12});
    QVERIFY(!leafInfo.cursorInvalid && leafInfo.found);
    QVERIFY(leafInfo.isVirtual);
    QVERIFY(!leafInfo.isLocalScope);
    QCOMPARE(leafInfo.name, QString("run"));
    QCOMPARE(leafInfo.overloads.size(), 1);

    const SymbolCursorInfo plainInfo = refactor.symbolAtCursor(
                editor.get(), {mFiles[mMainFile][4].indexOf("plain"), 4});
    QVERIFY(plainInfo.found && !plainInfo.isVirtual);
    const SymbolCursorInfo pureInfo = refactor.symbolAtCursor(
                editor.get(), {mFiles[mMainFile][3].indexOf("pure"), 3});
    QVERIFY(pureInfo.found && pureInfo.isVirtual);
    const SymbolCursorInfo kwInfo = refactor.symbolAtCursor(editor.get(), {0, 0});
    QVERIFY(kwInfo.cursorInvalid && !kwInfo.found);
    const SymbolCursorInfo missingInfo = refactor.symbolAtCursor(
                editor.get(), {mFiles[mMainFile][25].indexOf("missingVar"), 25});
    QVERIFY(!missingInfo.cursorInvalid && !missingInfo.found && missingInfo.undefinedLocal);
    QCOMPARE(missingInfo.name, QString("missingVar"));

    auto linesInRefs = [](const SymbolReferenceResults &results) {
        QSet<int> lines;
        for (const SymbolReferenceFile &file : results.files)
            for (const SymbolReference &r : file.references)
                lines.insert(r.line);
        return lines;
    };

    SymbolReferenceResults onlyCurrent;
    QVERIFY(refactor.findOccurrences(editor.get(), {leafRunCh, 12}, onlyCurrent, false));
    const QSet<int> currentLines = linesInRefs(onlyCurrent);
    QVERIFY(currentLines.contains(12));
    QVERIFY(currentLines.contains(16));
    for (int excluded : {1, 2, 7, 8, 14, 15, 17, 18})
        QVERIFY(!currentLines.contains(excluded));

    SymbolReferenceResults fullChain;
    QVERIFY(refactor.findOccurrences(editor.get(), {leafRunCh, 12}, fullChain, true));
    QCOMPARE(fullChain.targets.size(), 3);
    const QSet<int> chainLines = linesInRefs(fullChain);
    for (int expected : {1, 7, 12, 14, 15, 16})
        QVERIFY2(chainLines.contains(expected), qPrintable(QString("missing line %1").arg(expected)));
    for (int excluded : {2, 3, 4, 8, 9, 17, 18})
        QVERIFY(!chainLines.contains(excluded));

    // Stale overload selection from before a reparse maps to current statements.
    const int baseRunCh = mFiles[mMainFile][1].indexOf("run");
    const SymbolCursorInfo baseInfo = refactor.symbolAtCursor(editor.get(), {baseRunCh, 1});
    QCOMPARE(baseInfo.overloads.size(), 2);
    QVector<PStatement> selectedInt;
    for (const PStatement &overload : baseInfo.overloads) {
        auto fn = std::dynamic_pointer_cast<FunctionStatement>(overload);
        if (fn && !fn->parameters.isEmpty() && fn->parameters.first().type
                && fn->parameters.first().type->qualifiedName == "int")
            selectedInt.append(overload);
    }
    QCOMPARE(selectedInt.size(), 1);
    parseFileBlockingForTest(mParser, mMainFile, "");
    SymbolReferenceResults prep;
    QCOMPARE(refactor.prepareRename(editor.get(), {baseRunCh, 1}, "exec",
                                    selectedInt, prep), RenameResult::Success);
    QCOMPARE(refactor.applyRename(editor.get(), prep, "exec"), RenameResult::Success);
    QVERIFY(editor->lineText(1).contains("void exec(int)"));
    QVERIFY(editor->lineText(7).contains("void exec(int) override"));
    QVERIFY(editor->lineText(12).contains("void exec(int)"));
    QVERIFY(editor->lineText(2).contains("void run(double)"));
    QVERIFY(editor->lineText(8).contains("void run(double) override"));

    QVERIFY(mParser->freeze());
    mParser->unFreeze();
    const quint64 token = mParser->freezeBlocking();
    QVERIFY(token != 0);
    mParser->unFreezeBlocking(token);
}
