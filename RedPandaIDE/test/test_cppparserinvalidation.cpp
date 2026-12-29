#include <QCoreApplication>
#include "test_parser_utils.h"
#include <QTest>
#include <QTemporaryDir>
#include <QSemaphore>
#include <QThread>
#include <atomic>
#include <thread>
#include "test_cppparserinvalidation.h"

void TestCppParserInvalidation::test_shared_boundary_statement_invalidation()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    auto writeFile = [](const QString &path, const QStringList &lines) {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return false;
        file.write(lines.join('\n').toUtf8());
        file.close();
        return true;
    };
    QString inner = tmp.filePath("inner.h");
    QString a = tmp.filePath("a.h");
    QString b = tmp.filePath("b.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeFile(inner, {"#pragma once", "int shared_value;"}));
    QVERIFY(writeFile(a, {"#include \"inner.h\"", "int a_value;"}));
    QVERIFY(writeFile(b, {"#include \"inner.h\"", "int b_value;"}));
    QVERIFY(writeFile(main, {"#include \"a.h\"", "#include \"b.h\""}));

    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");
    QVERIFY(mParser->findStatement("shared_value"));

    // A stops including the shared header; main and B remain unchanged.
    QVERIFY(writeFile(a, {"int a_value;"}));
    mParser->invalidateFileAndDependents(a);
    parseFileBlockingForTest(mParser, main, "");
    QVERIFY(mParser->findStatement("a_value") != nullptr);
    QVERIFY(mParser->findStatement("b_value") != nullptr);
    QVERIFY(mParser->findStatement("shared_value") != nullptr);
}

void TestCppParserInvalidation::test_shared_boundary_statement_invalidation_only()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    auto writeFile = [](const QString &path, const QStringList &lines) {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return false;
        file.write(lines.join('\n').toUtf8());
        file.close();
        return true;
    };
    QString inner = tmp.filePath("inner.h");
    QString a = tmp.filePath("a.h");
    QString b = tmp.filePath("b.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeFile(inner, {"#pragma once", "int shared_value;"}));
    QVERIFY(writeFile(a, {"#include \"inner.h\"", "int a_value;"}));
    QVERIFY(writeFile(b, {"#include \"inner.h\"", "int b_value;"}));
    QVERIFY(writeFile(main, {"#include \"a.h\"", "#include \"b.h\""}));

    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");
    QVERIFY(mParser->findStatement("shared_value"));

    mParser->invalidateFileAndDependents(a);
    parseFileBlockingForTest(mParser, main, "");
    QVERIFY(mParser->findStatement("a_value") != nullptr);
    QVERIFY(mParser->findStatement("b_value") != nullptr);
    QVERIFY(mParser->findStatement("shared_value") != nullptr);
}

void TestCppParserInvalidation::test_include_return_preserves_boundary_ancestor()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString includeDir = tmp.filePath("include");
    QVERIFY(QDir().mkpath(includeDir));
    QString main = tmp.filePath("main.cpp");
    QString a = includeDir + "/a.h";
    QString b = includeDir + "/b.h";
    QVERIFY(writeLines(main, {"#include <a.h>"}));
    QVERIFY(writeLines(a, {"int before_include;", "#include <b.h>", "int after_include;"}));
    QVERIFY(writeLines(b, {"int nested_value;"}));
    mParser->addIncludePath(includeDir);

    parseFileBlockingForTest(mParser, main, "");
    PStatement before = mParser->findStatement("before_include");
    PStatement nested = mParser->findStatement("nested_value");
    PStatement after = mParser->findStatement("after_include");
    QVERIFY(before && nested && after);
    QCOMPARE(before->definition.boundaryAncestor, a);
    QCOMPARE(nested->definition.boundaryAncestor, a);
    QCOMPARE(after->definition.boundaryAncestor, a);
}

void TestCppParserInvalidation::test_invalidation_preserves_earlier_boundary_record()
{
    QString dir = QFileInfo("resources/preprocessor/boundary_replay").absoluteFilePath();
    QString includeDir = dir + "/include";
    QString root = dir + "/order_ba.cpp";
    QString earlier = includeDir + "/plain_b.h";
    QString changed = includeDir + "/plain_a.h";
    mParser->addIncludePath(includeDir);
    mParser->addProjectFile(root);
    parseFileBlockingForTest(mParser, root, "");
    PStatement before = mParser->findStatement("plain_b");
    QVERIFY(before);

    mParser->invalidateFileAndDependents(changed);
    QVERIFY(mParser->hasReplayRecord(earlier));
    QVERIFY(!mParser->hasReplayRecord(changed));
    parseFileBlockingForTest(mParser, root, "");
    QCOMPARE(mParser->findStatement("plain_b"), before);
}

void TestCppParserInvalidation::test_removed_boundary_include_invalidates_prefix_dependent_record()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString a = tmp.filePath("a.h");
    QString b = tmp.filePath("b.h");
    QString main = tmp.filePath("main.cpp");
    QString other = tmp.filePath("other.cpp");
    QVERIFY(writeLines(a, {"int a_v1;"}));
    QVERIFY(writeLines(b, {"int cached_b;"}));
    QVERIFY(writeLines(main, {"#include \"a.h\"", "#include \"b.h\""}));
    QVERIFY(writeLines(other, {"#include \"a.h\"", "#include \"b.h\""}));

    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(main);
    mParser->addProjectFile(other);
    parseFileBlockingForTest(mParser, main, "");
    QVERIFY(mParser->findStatementOf(main, "cached_b", 0, 0));

    QVERIFY(writeLines(a, {"int a_v2;"}));
    QVERIFY(writeLines(main, {"#include \"a.h\""}));
    mParser->invalidateFileAndDependents(a);
    QCOMPARE(mParser->preprocessorEventCountsForTest(b).invalidate, 1);
    QVERIFY(!mParser->hasReplayRecord(b));
    QVERIFY(!mParser->findFileInfo(b));
    QVERIFY(!mParser->findStatement("cached_b"));

    parseFileBlockingForTest(mParser, main, "");
    QVERIFY(mParser->findStatementOf(main, "a_v2", 0, 0));
    QVERIFY(!mParser->findStatementOf(main, "cached_b", 0, 0));
    QCOMPARE(mParser->preprocessorEventCountsForTest(b).invalidate, 1);

    parseFileBlockingForTest(mParser, other, "");
    QVERIFY(mParser->findStatementOf(other, "cached_b", 0, 0));
    QCOMPARE(mParser->preprocessorEventCountsForTest(a).scan, 2);
    QVERIFY(mParser->preprocessorEventCountsForTest(a).replay > 0);
    QCOMPARE(mParser->preprocessorEventCountsForTest(b).scan, 2);
    QCOMPARE(mParser->preprocessorEventCountsForTest(b).replay, 0);
}

void TestCppParserInvalidation::test_repeated_template_include_preserves_each_context()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString tpl = tmp.filePath("member.tpl");
    QString host = tmp.filePath("host.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeLines(tpl, {"#ifdef MODE", "int tpl_value;", "#else",
                             "int default_value;", "#endif"}));
    QVERIFY(writeLines(host, {"namespace N1 {", "#define MODE 1",
                              "#include \"member.tpl\"", "#undef MODE", "}",
                              "namespace N2 {", "#include \"member.tpl\"", "}"}));
    QVERIFY(writeLines(main, {"#include \"host.h\""}));

    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");
    PStatement first = mParser->findStatement("N1::tpl_value");
    PStatement second = mParser->findStatement("N2::default_value");
    QVERIFY(first);
    QVERIFY(second);
    QCOMPARE(first->definition.fileName, tpl);
    QCOMPARE(second->definition.fileName, tpl);
    QCOMPARE(first->definition.boundaryAncestor, host);
    QCOMPARE(second->definition.boundaryAncestor, host);
}

void TestCppParserInvalidation::test_shared_template_statement_ownership()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString tpl = tmp.filePath("member.tpl");
    QString a = tmp.filePath("a.h");
    QString b = tmp.filePath("b.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeLines(tpl, {"int tpl_value;"}));
    QVERIFY(writeLines(a, {"namespace N1 {", "#include \"member.tpl\"", "}"}));
    QVERIFY(writeLines(b, {"namespace N2 {", "#include \"member.tpl\"", "}"}));
    QVERIFY(writeLines(main, {"#include \"a.h\"", "#include \"b.h\""}));

    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");
    PStatement first = mParser->findStatement("N1::tpl_value");
    PStatement second = mParser->findStatement("N2::tpl_value");
    QVERIFY(first);
    QVERIFY(second);
    QVERIFY(first != second);
    QCOMPARE(first->definition.fileName, tpl);
    QCOMPARE(second->definition.fileName, tpl);
    QCOMPARE(first->definition.boundaryAncestor, a);
    QCOMPARE(second->definition.boundaryAncestor, b);
}

void TestCppParserInvalidation::test_statement_ownership_declaration_definition_invalidation()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString declaration = tmp.filePath("declare.h");
    QString definition = tmp.filePath("define.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeLines(declaration, {"int declared_function();"}));
    QVERIFY(writeLines(definition, {"int declared_function() { return 1; }"}));
    QVERIFY(writeLines(main, {"#include \"declare.h\"", "#include \"define.h\""}));

    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");
    PStatement statement = mParser->findStatement("declared_function");
    QVERIFY(statement);
    QVERIFY(statementHasDefinition(statement));
    QCOMPARE(statement->declarations.count(), 1);
    QVERIFY(statement->declarations.contains(declaration));
    QCOMPARE(statement->declarations.value(declaration).boundaryAncestor, declaration);
    QCOMPARE(statement->definition.boundaryAncestor, definition);

    mParser->invalidateFileAndDependents(definition);
    statement = mParser->findStatement("declared_function");
    QVERIFY(statement);
    QVERIFY(!statementHasDefinition(statement));
    QCOMPARE(statement->declarations.count(), 1);
    QVERIFY(statement->declarations.contains(declaration));
    QVERIFY(!statement->definition.range.isValid());

    parseFileBlockingForTest(mParser, main, "");
    statement = mParser->findStatement("declared_function");
    QVERIFY(statement);
    QVERIFY(statementHasDefinition(statement));
    QCOMPARE(statement->definition.boundaryAncestor, definition);

    mParser->invalidateSingleFileForTest(declaration);
    statement = mParser->findStatement("declared_function");
    QVERIFY(statement);
    QVERIFY(statementHasDefinition(statement));
    QVERIFY(statement->declarations.isEmpty());
    QCOMPARE(statement->definition.fileName, definition);
    QCOMPARE(statement->definition.boundaryAncestor, definition);
}

void TestCppParserInvalidation::test_extern_declaration_invalidation_recomputes_variable_properties()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString declaration = tmp.filePath("declare.h");
    QString definition = tmp.filePath("define.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeLines(declaration, {"extern int value;"}));
    QVERIFY(writeLines(definition, {"int value=1;"}));
    QVERIFY(writeLines(main, {"#include \"declare.h\"", "#include \"define.h\""}));
    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");

    PStatement statement = mParser->findStatement("value");
    QVERIFY(statement && statementHasDefinition(statement));
    QVERIFY(std::dynamic_pointer_cast<Statement>(statement)
            ->declSpecifierProperties.testFlag(DeclSpecifierProperty::Extern));
    mParser->invalidateSingleFileForTest(declaration);
    statement = mParser->findStatement("value");
    QVERIFY(statement && statementHasDefinition(statement));
    QVERIFY(statement->declarations.isEmpty());
    QVERIFY(!std::dynamic_pointer_cast<Statement>(statement)
             ->declSpecifierProperties.testFlag(DeclSpecifierProperty::Extern));

    parseFileBlockingForTest(mParser, main, "");
    statement = mParser->findStatement("value");
    QVERIFY(statement);
    QVERIFY(std::dynamic_pointer_cast<Statement>(statement)
            ->declSpecifierProperties.testFlag(DeclSpecifierProperty::Extern));

    QVERIFY(writeLines(definition, {"extern int value=1;"}));
    mParser->invalidateFileAndDependents(definition);
    parseFileBlockingForTest(mParser, main, "");
    statement = mParser->findStatement("value");
    QVERIFY(statement && statementHasDefinition(statement));
    mParser->invalidateSingleFileForTest(declaration);
    statement = mParser->findStatement("value");
    QVERIFY(statement && statementHasDefinition(statement));
    QVERIFY(std::dynamic_pointer_cast<Statement>(statement)
            ->declSpecifierProperties.testFlag(DeclSpecifierProperty::Extern));
}

void TestCppParserInvalidation::test_static_function_definition_invalidation_does_not_create_extern()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString declaration = tmp.filePath("declare.h");
    QString definition = tmp.filePath("define.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeLines(declaration, {"static void f();"}));
    QVERIFY(writeLines(definition, {"static void f() {}"}));
    QVERIFY(writeLines(main, {"#include \"declare.h\"", "#include \"define.h\""}));
    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");

    PStatement statement = mParser->findStatement("f");
    QVERIFY(statement && statementHasDefinition(statement));
    mParser->invalidateSingleFileForTest(definition);
    statement = mParser->findStatement("f");
    QVERIFY(statement && !statementHasDefinition(statement));
    QVERIFY(statementIsStatic(statement));
    QVERIFY(!std::dynamic_pointer_cast<Statement>(statement)
             ->declSpecifierProperties.testFlag(DeclSpecifierProperty::Extern));
    QCOMPARE(statement->declarations.count(), 1);

    parseFileBlockingForTest(mParser, main, "");
    statement = mParser->findStatement("f");
    QVERIFY(statement && statementHasDefinition(statement));
    QVERIFY(statementIsStatic(statement));
}

void TestCppParserInvalidation::test_last_variable_occurrence_invalidation_removes_statement()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{"int value;"};
        return true;
    }, [](const QString &) { return 1; });
    parseFileBlockingForTest(mParser, "text.cpp", "");
    QVERIFY(mParser->findStatement("value"));
    mParser->invalidateSingleFileForTest("text.cpp");
    QVERIFY(!mParser->findStatement("value"));
}

void TestCppParserInvalidation::test_boundary_invalidation_removes_defines_and_statements()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString header = tmp.filePath("product.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeLines(header, {"#define BOUNDARY_VALUE 1", "int boundary_statement;"}));
    QVERIFY(writeLines(main, {"#include \"product.h\""}));

    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");
    PParsedFileInfo fileInfo = mParser->findFileInfo(header);
    QVERIFY(fileInfo);
    PReplayRecord replayRecord = mParser->findReplayRecord(header);
    QVERIFY(replayRecord);
    QVERIFY(replayRecord->occurrence(0)->defines()->contains("BOUNDARY_VALUE"));
    QVERIFY(fileInfo->statements().contains("boundary_statement"));
    QVERIFY(mParser->findStatement("boundary_statement"));

    mParser->invalidateFileAndDependents(header);
    QVERIFY(!mParser->findFileInfo(header));
    QVERIFY(!mParser->findReplayRecord(header));
    QVERIFY(!mParser->findStatement("boundary_statement"));

    parseFileBlockingForTest(mParser, main, "");
    fileInfo = mParser->findFileInfo(header);
    QVERIFY(fileInfo);
    replayRecord = mParser->findReplayRecord(header);
    QVERIFY(replayRecord);
    QVERIFY(replayRecord->occurrence(0)->defines()->contains("BOUNDARY_VALUE"));
    QVERIFY(fileInfo->statements().contains("boundary_statement"));
    QVERIFY(mParser->findStatement("boundary_statement"));
}

void TestCppParserInvalidation::test_replay_reuses_existing_statements()
{
    QString dir = QFileInfo("resources/preprocessor/boundary_replay").absoluteFilePath();
    QString includeDir = dir + "/include";
    QString root = dir + "/order_ab.cpp";
    mParser->addIncludePath(includeDir);
    mParser->addProjectFile(root);
    parseFileBlockingForTest(mParser, root, "");
    PStatement before = mParser->findStatement("plain_a");
    QVERIFY(before);
    int count = mParser->statementList().count();

    parseFileBlockingForTest(mParser, root, "");
    QCOMPARE(mParser->findStatement("plain_a"), before);
    QCOMPARE(mParser->statementList().count(), count);
}

void TestCppParserInvalidation::test_system_subtree_inheritance_uses_boundary_record()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString base = tmp.filePath("base.h");
    QString boundary = tmp.filePath("boundary.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeLines(base, {"namespace N { struct Base { int inherited_value; }; }"}));
    QVERIFY(writeLines(boundary, {"#include \"base.h\"",
                                  "struct Derived : N::Base {};"}));
    QVERIFY(writeLines(main, {"#include \"boundary.h\""}));

    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");
    QVERIFY(mParser->findFileInfo(base));
    QVERIFY(mParser->findFileInfo(base)->statements().contains("N::Base"));
    QVERIFY(!mParser->findReplayRecord(base));
    QVERIFY(mParser->findStatement("N::Base"));
    QVERIFY(mParser->findStatement("Derived"));
    QVERIFY(mParser->findStatement("Derived::inherited_value"));
}

void TestCppParserInvalidation::test_file_info_for_boundary_children()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString main = tmp.filePath("main.cpp");
    QString root = tmp.filePath("root.h");
    QString inner = tmp.filePath("inner.h");
    QVERIFY(writeLines(main, {"#define USER_MODE 1", "#include \"root.h\""}));
    QVERIFY(writeLines(root, {
        "namespace Root { void rootFunction() {} }",
        "using namespace Root;",
        "#ifdef USER_MODE",
        "int rootVisible;",
        "#else",
        "int rootHidden;",
        "#endif",
        "#include \"inner.h\""
    }));
    QVERIFY(writeLines(inner, {"namespace Inner { void innerFunction() {} }"}));

    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");

    PParsedFileInfo rootInfo = mParser->findFileInfo(root);
    PParsedFileInfo innerInfo = mParser->findFileInfo(inner);
    QVERIFY(rootInfo && innerInfo);
    QVERIFY(rootInfo->statements().contains("Root"));
    QVERIFY(rootInfo->statements().contains("Root::rootFunction"));
    QVERIFY(rootInfo->statements().contains("rootVisible"));
    QVERIFY(!rootInfo->statements().contains("rootHidden"));
    QVERIFY(!rootInfo->statements().contains("Inner"));
    QVERIFY(innerInfo->statements().contains("Inner"));
    QVERIFY(innerInfo->statements().contains("Inner::innerFunction"));
    QVERIFY(!innerInfo->statements().contains("Root"));
    QVERIFY(rootInfo->findScopeAt(SourcePosition{0, 17}));
    QVERIFY(innerInfo->findScopeAt(SourcePosition{0, 17}));
    QVERIFY(rootInfo->usings().contains("Root"));
    QVERIFY(rootInfo->isLineInActiveBranch(3));
    QVERIFY(!rootInfo->isLineInActiveBranch(5));
    QVERIFY(mParser->findReplayRecord(root));
    QVERIFY(!mParser->findReplayRecord(inner));

    parseFileBlockingForTest(mParser, main, "");
    rootInfo = mParser->findFileInfo(root);
    innerInfo = mParser->findFileInfo(inner);
    QVERIFY(rootInfo && innerInfo);
    QVERIFY(rootInfo->findScopeAt(SourcePosition{0, 17}));
    QVERIFY(innerInfo->findScopeAt(SourcePosition{0, 17}));
    QVERIFY(rootInfo->isLineInActiveBranch(3));
    QVERIFY(!rootInfo->isLineInActiveBranch(5));
    QVERIFY(rootInfo->statements().contains("Root::rootFunction"));
    QVERIFY(innerInfo->statements().contains("Inner::innerFunction"));

    mParser->invalidateSingleFileForTest(inner);
    QVERIFY(!mParser->findFileInfo(inner));
    QVERIFY(!mParser->findStatement("Inner"));
    QVERIFY(mParser->findFileInfo(root));
    QVERIFY(mParser->findStatement("Root"));
}

void TestCppParserInvalidation::test_cross_boundary_declaration_definition_file_info()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString main = tmp.filePath("main.cpp");
    QString outside = tmp.filePath("outside.h");
    QString boundary = tmp.filePath("boundary.h");
    QString inner = tmp.filePath("inner.h");
    QVERIFY(writeLines(main, {"#include \"outside.h\"", "#include \"boundary.h\""}));

    struct Role {
        QString fileName;
        QString boundaryAncestor;
    };
    const Role roles[] = {
        {outside, QString()},
        {boundary, boundary},
        {inner, boundary}
    };
    auto affectedFiles = [&](int role) {
        if (role == 0)
            return QSet<QString>{outside};
        if (role == 1)
            return QSet<QString>{boundary, inner};
        return QSet<QString>{boundary, inner};
    };

    for (int declarationRole = 0; declarationRole < 3; ++declarationRole) {
        for (int definitionRole = 0; definitionRole < 3; ++definitionRole) {
            qInfo() << "cross boundary case" << declarationRole << definitionRole;
            for (int role = 0; role < 3; ++role) {
                QStringList lines;
                if (role == declarationRole)
                    lines.append("int cross();");
                if (role == definitionRole)
                    lines.append("int cross() { return 1; }");
                if (lines.isEmpty())
                    lines.append(QString("int marker_%1;").arg(role));
                if (role == 1)
                    lines.append("#include \"inner.h\"");
                QVERIFY(writeLines(roles[role].fileName, lines));
            }

            mParser = std::make_shared<CppParser>();
            mParser->addIncludePath(tmp.path());
            mParser->addProjectFile(main);
            mParser->addProjectFile(outside);
            parseFileBlockingForTest(mParser, main, "");

            auto hasOccurrence = [](const PStatement &statement, const Role &role) -> bool {
                for (const StatementOccurrence &occurrence : statement->declarations) {
                    if (occurrence.fileName == role.fileName)
                        return occurrence.boundaryAncestor == role.boundaryAncestor;
                }
                return false;
            };
            auto verify = [&]() {
                PStatement cross = mParser->findStatement("cross");
                QVERIFY(cross);
                QVERIFY(statementHasDefinition(cross));
                QCOMPARE(cross->declarations.count(), 1);
                QVERIFY(hasOccurrence(cross, roles[declarationRole]));
                QCOMPARE(cross->definition.fileName, roles[definitionRole].fileName);
                QCOMPARE(cross->definition.boundaryAncestor,
                         roles[definitionRole].boundaryAncestor);
                for (int role = 0; role < 3; ++role) {
                    PParsedFileInfo info = mParser->findFileInfo(roles[role].fileName);
                    QVERIFY(info);
                    QCOMPARE(info->statements().contains("cross"),
                             role == declarationRole || role == definitionRole);
                }
                QVERIFY(mParser->findReplayRecord(outside));
                QVERIFY(mParser->findReplayRecord(boundary));
                QVERIFY(!mParser->findReplayRecord(inner));
            };
            qInfo() << "verify initial";
            verify();

            parseFileBlockingForTest(mParser, main, "");
            qInfo() << "verify stable reparse";
            verify();

            mParser->invalidateFileAndDependents(roles[declarationRole].fileName);
            PStatement cross = mParser->findStatement("cross");
            if (affectedFiles(declarationRole).contains(roles[definitionRole].fileName)) {
                QVERIFY(!cross);
            } else {
                QVERIFY(cross);
                QVERIFY(statementHasDefinition(cross));
                QVERIFY(cross->declarations.isEmpty());
                QCOMPARE(cross->definition.fileName, roles[definitionRole].fileName);
                QVERIFY(cross->definition.range.start.isValid());
                PParsedFileInfo definitionInfo = mParser->findFileInfo(
                            roles[definitionRole].fileName);
                QVERIFY(definitionInfo);
                QVERIFY(definitionInfo->statements().contains("cross"));
            }
            QVERIFY(!mParser->findFileInfo(roles[declarationRole].fileName));
            parseFileBlockingForTest(mParser, main, "");
            qInfo() << "verify declaration recovery";
            verify();

            mParser->invalidateFileAndDependents(roles[definitionRole].fileName);
            cross = mParser->findStatement("cross");
            if (affectedFiles(definitionRole).contains(roles[declarationRole].fileName)) {
                QVERIFY(!cross);
            } else {
                QVERIFY(cross);
                QVERIFY(!statementHasDefinition(cross));
                QCOMPARE(cross->declarations.count(), 1);
                QVERIFY(hasOccurrence(cross, roles[declarationRole]));
                QVERIFY(!cross->definition.range.isValid());
                QVERIFY(cross->definition.fileName.isEmpty());
                QVERIFY(cross->definition.boundaryAncestor.isEmpty());
                PParsedFileInfo declarationInfo = mParser->findFileInfo(
                            roles[declarationRole].fileName);
                QVERIFY(declarationInfo);
                QVERIFY(declarationInfo->statements().contains("cross"));
            }
            QVERIFY(!mParser->findFileInfo(roles[definitionRole].fileName));
            parseFileBlockingForTest(mParser, main, "");
            qInfo() << "verify definition recovery";
            verify();
        }
    }
}

void TestCppParserInvalidation::test_user_header_change_invalidates_dependent_roots()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString leaf = tmp.filePath("leaf.h");
    QString middle = tmp.filePath("middle.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeLines(leaf, {"int leaf_old;"}));
    QVERIFY(writeLines(middle, {"#include \"leaf.h\"", "int middle_value;"}));
    QVERIFY(writeLines(main, {"#include \"middle.h\"", "int main_value;"}));

    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(main);
    mParser->addProjectFile(middle);
    mParser->addProjectFile(leaf);
    parseFileBlockingForTest(mParser, main, "");
    QVERIFY(mParser->findStatement("leaf_old"));

    QVERIFY(writeLines(leaf, {"int leaf_new;"}));
    mParser->invalidateFileAndDependents(leaf);
    QVERIFY(!mParser->findStatement("leaf_old"));
    parseFileBlockingForTest(mParser, main, "");
    QVERIFY(mParser->findStatement("leaf_new"));
    QVERIFY(mParser->findStatement("middle_value"));
    QVERIFY(mParser->findStatement("main_value"));
}

void TestCppParserInvalidation::test_shared_internal_header_change_invalidates_boundary_ancestors()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString inner = tmp.filePath("inner.h");
    QString a = tmp.filePath("a.h");
    QString b = tmp.filePath("b.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeLines(inner, {"#pragma once", "int shared_old;"}));
    QVERIFY(writeLines(a, {"#include \"inner.h\"", "int a_value;"}));
    QVERIFY(writeLines(b, {"#include \"inner.h\"", "int b_value;"}));
    QVERIFY(writeLines(main, {"#include \"a.h\"", "#include \"b.h\""}));

    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");
    QVERIFY(mParser->findStatement("shared_old"));
    int oldCount = mParser->statementList().count();

    QVERIFY(writeLines(inner, {"#pragma once", "int shared_new;"}));
    mParser->invalidateFileAndDependents(inner);
    QVERIFY(!mParser->findStatement("shared_old"));
    parseFileBlockingForTest(mParser, main, "");
    QVERIFY(mParser->findStatement("shared_new"));
    QVERIFY(mParser->findStatement("a_value"));
    QVERIFY(mParser->findStatement("b_value"));
    QCOMPARE(mParser->statementList().count(), oldCount);
}

void TestCppParserInvalidation::test_root_switch_with_macro_change_removes_stale_statements()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString header = tmp.filePath("config.h");
    QString a = tmp.filePath("a.cpp");
    QString b = tmp.filePath("b.cpp");
    QVERIFY(writeLines(header, {"#ifdef MODE", "int mode_enabled;", "#else",
                                "int mode_disabled;", "#endif"}));
    QVERIFY(writeLines(a, {"#define MODE 1", "#include \"config.h\""}));
    QVERIFY(writeLines(b, {"#include \"config.h\""}));

    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(a);
    mParser->addProjectFile(b);
    parseFileBlockingForTest(mParser, a, "");
    QVERIFY(mParser->findStatement("mode_enabled"));

    parseFileBlockingForTest(mParser, b, "");
    QVERIFY(mParser->findStatementOf(b, "mode_disabled", 0, 0));
    QVERIFY(!mParser->findStatementOf(b, "mode_enabled", 0, 0));
    QVERIFY(!mParser->findStatement("mode_enabled"));

    parseFileBlockingForTest(mParser, a, "");
    QVERIFY(mParser->findStatementOf(a, "mode_enabled", 0, 0));
    QVERIFY(!mParser->findStatementOf(a, "mode_disabled", 0, 0));
    QVERIFY(!mParser->findStatement("mode_disabled"));
}

void TestCppParserInvalidation::test_root_switch_with_include_order_change_removes_stale_statements()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString first = tmp.filePath("first.h");
    QString second = tmp.filePath("second.h");
    QString ab = tmp.filePath("ab.cpp");
    QString ba = tmp.filePath("ba.cpp");
    QVERIFY(writeLines(first, {"#define FROM_FIRST 1", "int first_value;"}));
    QVERIFY(writeLines(second, {"#ifdef FROM_FIRST", "int second_after_first;", "#else",
                                "int second_alone;", "#endif"}));
    QVERIFY(writeLines(ab, {"#include \"first.h\"", "#include \"second.h\""}));
    QVERIFY(writeLines(ba, {"#include \"second.h\"", "#include \"first.h\""}));

    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(ab);
    mParser->addProjectFile(ba);
    parseFileBlockingForTest(mParser, ab, "");
    QVERIFY(mParser->findStatement("second_after_first"));

    parseFileBlockingForTest(mParser, ba, "");
    QVERIFY(mParser->findStatementOf(ba, "second_alone", 0, 0));
    QVERIFY(!mParser->findStatementOf(ba, "second_after_first", 0, 0));
    QVERIFY(!mParser->findStatement("second_after_first"));

    parseFileBlockingForTest(mParser, ab, "");
    QVERIFY(mParser->findStatementOf(ab, "second_after_first", 0, 0));
    QVERIFY(!mParser->findStatementOf(ab, "second_alone", 0, 0));
    QVERIFY(!mParser->findStatement("second_alone"));
}

void TestCppParserInvalidation::test_internal_header_disk_change_removes_stale_statements()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString inner = tmp.filePath("inner.h");
    QString outer = tmp.filePath("outer.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeLines(inner, {"int inner_old;"}));
    QVERIFY(writeLines(outer, {"#include \"inner.h\"", "int outer_value;"}));
    QVERIFY(writeLines(main, {"#include \"outer.h\""}));

    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");
    QVERIFY(mParser->findStatement("inner_old"));

    QVERIFY(writeLines(inner, {"int inner_new;", "int inner_new_extra;"}));
    parseFileBlockingForTest(mParser, main, "");
    QCOMPARE(mParser->preprocessorEventCountsForTest(outer).scan, 2);
    QVERIFY(mParser->findStatement("inner_new"));
    QVERIFY(mParser->findStatement("inner_new_extra"));
    QVERIFY(!mParser->findStatement("inner_old"));
    QVERIFY(mParser->findStatement("outer_value"));
}

void TestCppParserInvalidation::test_bits_stdcpp_not_rescanned_when_switching_roots()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString a = tmp.filePath("a.cpp");
    QString b = tmp.filePath("b.cpp");
    QVERIFY(writeLines(a, {"#include <bits/stdc++.h>", "int root_a;"}));
    QVERIFY(writeLines(b, {"#include <bits/stdc++.h>", "int root_b;"}));
    QString includeDir = QFileInfo("resources/preprocessor/boundary_replay/include").absoluteFilePath();
    QString bitsStdcpp = includeDir + "/bits/stdc++.h";
    mParser->addIncludePath(includeDir);

    parseFileBlockingForTest(mParser, a, "");
    QCOMPARE(mParser->preprocessorEventCountsForTest(bitsStdcpp).scan, 1);
    int statementCount = mParser->statementList().count();

    for (int i = 0; i < 2; ++i) {
        parseFileBlockingForTest(mParser, b, "");
        QCOMPARE(mParser->preprocessorEventCountsForTest(bitsStdcpp).scan, 1);
        parseFileBlockingForTest(mParser, a, "");
        QCOMPARE(mParser->preprocessorEventCountsForTest(bitsStdcpp).scan, 1);
    }
    QVERIFY(mParser->preprocessorEventCountsForTest(bitsStdcpp).replay >= 4);
    QCOMPARE(mParser->statementList().count(), statementCount + 1);
}

void TestCppParserInvalidation::test_reset_parser_clears_registry_and_statements()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString header = tmp.filePath("value.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeLines(header, {"int header_value;"}));
    QVERIFY(writeLines(main, {"#include \"value.h\"", "namespace MainNamespace {}", "int main_value;"}));
    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");
    QVERIFY(mParser->findStatement("header_value"));
    QCOMPARE(mParser->findNamespace("MainNamespace")->count(), 1);

    mParser->resetForReuse();
    QCOMPARE(mParser->statementList().count(), 0);
    QVERIFY(!mParser->hasReplayRecord(main));
    QVERIFY(!mParser->hasReplayRecord(header));
    QVERIFY(!mParser->findFileInfo(main));
    QVERIFY(!mParser->findFileInfo(header));
    QVERIFY(mParser->findNamespace("MainNamespace")->isEmpty());
    QVERIFY(mParser->projectFiles().isEmpty());

    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");
    QVERIFY(mParser->findStatement("header_value"));
    QVERIFY(mParser->findStatement("main_value"));
}

void TestCppParserInvalidation::test_auto_invalidation_preserves_definition_after_declaration_change()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString declaration = tmp.filePath("declaration.h");
    QString definition = tmp.filePath("definition.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeLines(declaration, {"int declared_function();"}));
    QVERIFY(writeLines(definition, {"int declared_function() { return 1; }"}));
    QVERIFY(writeLines(main, {"#include \"declaration.h\"", "#include \"definition.h\""}));
    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");
    PStatement statement = mParser->findStatement("declared_function");
    QVERIFY(statement && statementHasDefinition(statement));

    QVERIFY(writeLines(declaration, {"int declared_function();", "int declaration_marker;"}));
    parseFileBlockingForTest(mParser, main, "");
    statement = mParser->findStatement("declared_function");
    QVERIFY(statement && statementHasDefinition(statement));
    QCOMPARE(statement->declarations.value(declaration).boundaryAncestor, declaration);
    QCOMPARE(statement->definition.boundaryAncestor, definition);
    QVERIFY(mParser->findStatement("declaration_marker"));
    QCOMPARE(mParser->preprocessorEventCountsForTest(declaration).scan, 2);
    QCOMPARE(mParser->preprocessorEventCountsForTest(definition).scan, 2);
    QCOMPARE(mParser->preprocessorEventCountsForTest(definition).replay, 0);
}


void TestCppParserInvalidation::test_replay_applies_undefines_before_following_boundary()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString a = tmp.filePath("a.h");
    QString b = tmp.filePath("b.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeLines(a, {"#pragma once", "#undef TEMP", "int a_value;"}));
    QVERIFY(writeLines(b, {"#pragma once", "#ifdef TEMP", "int stale_value;",
                           "#else", "int fresh_value;", "#endif"}));
    QVERIFY(writeLines(main, {"#define TEMP 1", "#include \"a.h\"", "#include \"b.h\""}));

    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");
    PStatement fresh = mParser->findStatement("fresh_value");
    QVERIFY(fresh);
    QVERIFY(!mParser->findStatement("stale_value"));
    int statementCount = mParser->statementList().count();
    QString other = tmp.filePath("other.cpp");
    QVERIFY(writeLines(other, {"// unrelated translation unit"}));

    parseFileBlockingForTest(mParser, other, "");
    parseFileBlockingForTest(mParser, main, "");
    QCOMPARE(mParser->findStatement("fresh_value"), fresh);
    QVERIFY(!mParser->findStatement("stale_value"));
    QCOMPARE(mParser->statementList().count(), statementCount);
    QCOMPARE(mParser->preprocessorEventCountsForTest(a).scan, 1);
    QVERIFY(mParser->preprocessorEventCountsForTest(a).replay > 0);
    QCOMPARE(mParser->preprocessorEventCountsForTest(b).scan, 1);
    QVERIFY(mParser->preprocessorEventCountsForTest(b).replay > 0);
}


void TestCppParserInvalidation::test_replay_redefine_after_undef_replaces_undef_record()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString inner = tmp.filePath("inner.h");
    QString a = tmp.filePath("a.h");
    QString b = tmp.filePath("b.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeLines(inner, {"#undef TEMP"}));
    QVERIFY(writeLines(a, {"#pragma once", "#define TEMP 8", "#include \"inner.h\"",
                           "#define TEMP 8", "int a_value;"}));
    QVERIFY(writeLines(b, {"#pragma once", "#if TEMP == 8", "int fresh_value;",
                           "#else", "int stale_value;", "#endif"}));
    QVERIFY(writeLines(main, {"#include \"a.h\"", "#include \"b.h\""}));

    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");
    PStatement fresh = mParser->findStatement("fresh_value");
    QVERIFY(fresh);
    QVERIFY(!mParser->findStatement("stale_value"));
    int statementCount = mParser->statementList().count();
    QString other = tmp.filePath("other.cpp");
    QVERIFY(writeLines(other, {"// unrelated translation unit"}));

    parseFileBlockingForTest(mParser, other, "");
    parseFileBlockingForTest(mParser, main, "");
    QCOMPARE(mParser->findStatement("fresh_value"), fresh);
    QVERIFY(!mParser->findStatement("stale_value"));
    QCOMPARE(mParser->statementList().count(), statementCount);
    QCOMPARE(mParser->preprocessorEventCountsForTest(a).scan, 1);
    QVERIFY(mParser->preprocessorEventCountsForTest(a).replay > 0);
    QCOMPARE(mParser->preprocessorEventCountsForTest(b).scan, 1);
    QVERIFY(mParser->preprocessorEventCountsForTest(b).replay > 0);
}


void TestCppParserInvalidation::test_user_header_reparse_does_not_duplicate_statements()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString header = tmp.filePath("user.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeLines(header, {"int user_value;"}));
    QVERIFY(writeLines(main, {"#include \"user.h\"", "int root_value;"}));
    mParser->addProjectFile(main);
    parseFileBlockingForTest(mParser, main, "");
    QVERIFY(mParser->findStatement("user_value"));
    int statementCount = mParser->statementList().count();

    parseFileBlockingForTest(mParser, main, "");
    QVERIFY(mParser->findStatement("user_value"));
    QCOMPARE(mParser->statementList().count(), statementCount);
}

void TestCppParserInvalidation::test_parse_switches_unchanged_translation_units()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString a = tmp.filePath("a.cpp");
    QString b = tmp.filePath("b.cpp");
    QVERIFY(writeLines(a, {"int a_value;"}));
    QVERIFY(writeLines(b, {"int b_value;"}));
    mParser->addProjectFile(a);
    mParser->addProjectFile(b);

    parseFileBlockingForTest(mParser, a, "");
    parseFileBlockingForTest(mParser, b, "");
    parseFileBlockingForTest(mParser, a, "");

    QCOMPARE(mParser->preprocessorEventCountsForTest(a).scan, 2);
    QCOMPARE(mParser->preprocessorEventCountsForTest(b).scan, 1);
    QVERIFY(mParser->findStatementOf(a, "a_value", 0, 0));
    QVERIFY(!mParser->findStatementOf(a, "b_value", 0, 0));
}

void TestCppParserInvalidation::test_parse_restores_project_header_macro_context()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString header = tmp.filePath("config.h");
    QString a = tmp.filePath("a.cpp");
    QString b = tmp.filePath("b.cpp");
    QVERIFY(writeLines(header, {"#ifdef MODE", "int mode_enabled;", "#else",
                                "int mode_disabled;", "#endif"}));
    QVERIFY(writeLines(a, {"#define MODE 1", "#include \"config.h\""}));
    QVERIFY(writeLines(b, {"#include \"config.h\""}));
    mParser->addProjectFile(header);
    mParser->addProjectFile(a);
    mParser->addProjectFile(b);

    parseFileBlockingForTest(mParser, a, "");
    QVERIFY(mParser->findStatement("mode_enabled"));

    mParser->invalidateFileAndDependents(a);
    parseFileBlockingForTest(mParser, b, "");
    QVERIFY(mParser->findStatementOf(b, "mode_disabled", 0, 0));
    QVERIFY(!mParser->findStatement("mode_enabled"));

    parseFileBlockingForTest(mParser, a, "");
    QVERIFY(mParser->findStatementOf(a, "mode_enabled", 1, 0));
    QVERIFY(!mParser->findStatement("mode_disabled"));
}

void TestCppParserInvalidation::test_project_header_switch_does_not_duplicate_statements()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString header = tmp.filePath("shared.h");
    QString a = tmp.filePath("a.cpp");
    QString b = tmp.filePath("b.cpp");
    QVERIFY(writeLines(header, {"#pragma once",
                                "enum class Kind { first, second };",
                                "inline int compute(int value) {",
                                "    int result = value;",
                                "    return result;",
                                "}"}));
    QVERIFY(writeLines(a, {"#include \"shared.h\"", "int a_value;"}));
    QVERIFY(writeLines(b, {"#include \"shared.h\"", "int b_value;"}));
    mParser->addProjectFile(header);
    mParser->addProjectFile(a);
    mParser->addProjectFile(b);

    auto enumeratorCount = [this] {
        int count = 0;
        mParser->statementList().forEachStatement([&](const PStatement &statement) {
            if (statement->fullName == "Kind::first")
                ++count;
        });
        return count;
    };

    parseFileBlockingForTest(mParser, a, "");
    QCOMPARE(enumeratorCount(), 1);
    parseFileBlockingForTest(mParser, b, "");
    QCOMPARE(enumeratorCount(), 1);
    int statementCount = mParser->statementList().count();

    parseFileBlockingForTest(mParser, a, "");
    QCOMPARE(enumeratorCount(), 1);
    QCOMPARE(mParser->statementList().count(), statementCount);
}

void TestCppParserInvalidation::test_close_root_invalidates_its_old_include_closure()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString inner = tmp.filePath("inner.h");
    QString shared = tmp.filePath("shared.h");
    QString a = tmp.filePath("a.cpp");
    QString b = tmp.filePath("b.cpp");
    QVERIFY(writeLines(inner, {"int inner_value;"}));
    QVERIFY(writeLines(shared, {"#include \"inner.h\"", "int shared_value;"}));
    QVERIFY(writeLines(a, {"#include \"shared.h\"", "int a_value;"}));
    QVERIFY(writeLines(b, {"#include \"shared.h\"", "int b_value;"}));
    for (const QString &file : {inner, shared, a, b})
        mParser->addProjectFile(file);

    parseFileBlockingForTest(mParser, a, "");
    parseFileBlockingForTest(mParser, b, "");
    QVERIFY(mParser->findStatement("a_value"));
    QVERIFY(mParser->findStatement("b_value"));

    mParser->invalidateFile(a);
    QVERIFY(!mParser->findFileInfo(a));
    QVERIFY(!mParser->findFileInfo(shared));
    QVERIFY(!mParser->findFileInfo(inner));
    QVERIFY(mParser->findFileInfo(b));
    QVERIFY(!mParser->findStatement("a_value"));
    QVERIFY(!mParser->findStatement("shared_value"));

    parseFileBlockingForTest(mParser, b, "");
    QVERIFY(mParser->findStatement("shared_value"));
    QVERIFY(mParser->findStatement("inner_value"));
    QVERIFY(mParser->findStatement("b_value"));
}

namespace {

struct ParseThreadJoinGuard {
    std::shared_ptr<QSemaphore> release;
    std::thread &worker;
    CppParser *parser;
    ~ParseThreadJoinGuard() {
        release->release(4);
        if (worker.joinable())
            worker.join();
        for (int i = 0; i < 500 && parser->parsing(); ++i)
            QThread::msleep(10);
    }
};

} // namespace

void TestCppParserInvalidation::test_member_parse_file_blocking_waits_for_busy_parser()
{
    auto entered = std::make_shared<QSemaphore>();
    auto release = std::make_shared<QSemaphore>();
    auto blockFirstRead = std::make_shared<std::atomic_bool>(true);
    mParser->setOnGetFileStream([=](const QString &filename, QStringList &buffer, int &) {
        if (blockFirstRead->exchange(false)) {
            entered->release();
            release->acquire();
        }
        if (filename == "target.cpp")
            buffer = QStringList{"int blocking_done_value;"};
        else
            buffer = QStringList{"int slow_value;"};
        return true;
    }, [](const QString &) { return 1; });

    CppParser::parseFileNonBlocking(mParser, "slow.cpp", "");
    QVERIFY(entered->tryAcquire(1, 5000));
    QVERIFY(mParser->parsing());

    std::thread worker;
    auto doneFlag = std::make_shared<std::atomic_bool>(false);
    auto okFlag = std::make_shared<std::atomic_bool>(false);
    ParseThreadJoinGuard guard{release, worker, mParser.get()};

    PCppParser parser = mParser;
    worker = std::thread([parser, doneFlag, okFlag] {
        const quint64 token = parser->freezeBlocking();
        Q_ASSERT(token != 0);
        if (token == 0) {
            doneFlag->store(true);
            return;
        }
        okFlag->store(parser->parseFileBlocking(token, "target.cpp", "", true));
        parser->unFreezeBlocking(token);
        doneFlag->store(true);
    });

    QThread::msleep(50);
    QVERIFY(!doneFlag->load());

    release->release();
    QTRY_VERIFY_WITH_TIMEOUT(doneFlag->load(), 10000);
    worker.join();
    QVERIFY(okFlag->load());
    QTRY_VERIFY_WITH_TIMEOUT(!mParser->parsing(), 5000);
    QVERIFY(mParser->findStatement("blocking_done_value"));
}

void TestCppParserInvalidation::test_member_parse_file_blocking_with_queued_nonblocking()
{
    auto entered = std::make_shared<QSemaphore>();
    auto release = std::make_shared<QSemaphore>();
    auto blockFirstRead = std::make_shared<std::atomic_bool>(true);
    mParser->setOnGetFileStream([=](const QString &filename, QStringList &buffer, int &) {
        if (blockFirstRead->exchange(false)) {
            entered->release();
            release->acquire();
        }
        if (filename == "queued_nonblock.cpp")
            buffer = QStringList{"int queued_nonblock_value;"};
        else if (filename == "blocking_target.cpp")
            buffer = QStringList{"int blocking_target_value;"};
        else
            buffer = QStringList{"int slow_root_value;"};
        return true;
    }, [](const QString &) { return 1; });

    CppParser::parseFileNonBlocking(mParser, "slow.cpp", "");
    QVERIFY(entered->tryAcquire(1, 5000));
    QVERIFY(mParser->parsing());

    CppParser::parseFileNonBlocking(mParser, "queued_nonblock.cpp", "");
    QTRY_VERIFY_WITH_TIMEOUT(mParser->hasPendingParseFileCommandForTest(), 5000);

    std::thread worker;
    auto doneFlag = std::make_shared<std::atomic_bool>(false);
    auto okFlag = std::make_shared<std::atomic_bool>(false);
    ParseThreadJoinGuard guard{release, worker, mParser.get()};

    PCppParser parser = mParser;
    worker = std::thread([parser, doneFlag, okFlag] {
        const quint64 token = parser->freezeBlocking();
        Q_ASSERT(token != 0);
        if (token == 0) {
            doneFlag->store(true);
            return;
        }
        okFlag->store(parser->parseFileBlocking(token, "blocking_target.cpp", "", true));
        parser->unFreezeBlocking(token);
        doneFlag->store(true);
    });

    QThread::msleep(50);
    QVERIFY(!doneFlag->load());

    release->release();
    QTRY_VERIFY_WITH_TIMEOUT(doneFlag->load(), 10000);
    worker.join();
    QVERIFY(okFlag->load());
    QTRY_VERIFY_WITH_TIMEOUT(!mParser->parsing(), 5000);
    QVERIFY(mParser->findStatement("blocking_target_value"));
}

void TestCppParserInvalidation::test_static_parse_file_blocking_does_not_drop_to_pending()
{
    auto helperInRead = std::make_shared<QSemaphore>();
    auto releaseHelper = std::make_shared<QSemaphore>();
    auto targetReads = std::make_shared<std::atomic_int>(0);
    auto allowHook = std::make_shared<std::atomic_bool>(true);
    auto hookFired = std::make_shared<std::atomic_bool>(false);
    const QThread *mainThread = QThread::currentThread();

    mParser->setOnGetFileStream([=](const QString &filename, QStringList &buffer, int &) {
        if (filename == "helper.cpp") {
            helperInRead->release();
            releaseHelper->acquire();
            buffer = QStringList{"int helper_value;"};
        } else if (filename == "target.cpp") {
            targetReads->fetch_add(1);
            buffer = QStringList{"int blocking_target_value;"};
        } else {
            buffer = QStringList{"int other_value;"};
        }
        return true;
    }, [](const QString &) { return 1; });

    mParser->setAfterParsingReadHookForTest([=]() {
        if (!allowHook->load() || QThread::currentThread() != mainThread)
            return;
        if (hookFired->exchange(true))
            return;
        // Caller just observed mParsing == false; a competing parse now claims mParsing
        // and holds it before parseFileBlocking's next step.
        CppParser::parseFileNonBlocking(mParser, "helper.cpp", "");
        helperInRead->tryAcquire(1, 5000);
    });
    struct HookCleanup {
        CppParser *parser;
        std::shared_ptr<QSemaphore> release;
        std::shared_ptr<std::atomic_bool> allowHook;
        ~HookCleanup() {
            allowHook->store(false);
            release->release(4);
            for (int i = 0; i < 500 && parser->parsing(); ++i)
                QThread::msleep(10);
            parser->setAfterParsingReadHookForTest({});
        }
    } cleanup{mParser.get(), releaseHelper, allowHook};

    parseFileBlockingForTest(mParser, "target.cpp", "", false);
    allowHook->store(false);

    // While the competing helper still holds mParsing (and is parked in its stream
    // read), a truly synchronous call must already have read target.cpp itself.
    QCOMPARE(targetReads->load(), 1);
    QVERIFY(mParser->findStatement("blocking_target_value"));

    releaseHelper->release();
    QTRY_VERIFY_WITH_TIMEOUT(!mParser->parsing(), 5000);
}

void TestCppParserInvalidation::test_parse_file_blocking_priority_over_new_nonblocking()
{
    auto holderInRead = std::make_shared<QSemaphore>();
    auto releaseHolder = std::make_shared<QSemaphore>();
    auto blockerParked = std::make_shared<QSemaphore>();
    auto resumeBlocker = std::make_shared<QSemaphore>();
    auto challengerReads = std::make_shared<std::atomic_int>(0);
    auto targetReads = std::make_shared<std::atomic_int>(0);
    std::atomic<bool> blockerParkedOnce{false};

    mParser->setOnGetFileStream([=](const QString &filename, QStringList &buffer, int &) {
        if (filename == "holder.cpp") {
            holderInRead->release();
            releaseHolder->acquire();
            buffer = QStringList{"int holder_value;"};
        } else if (filename == "challenger.cpp") {
            challengerReads->fetch_add(1);
            buffer = QStringList{"int challenger_value;"};
        } else if (filename == "priority_target.cpp") {
            targetReads->fetch_add(1);
            buffer = QStringList{"int priority_target_value;"};
        } else {
            buffer = QStringList{"int other_value;"};
        }
        return true;
    }, [](const QString &) { return 1; });

    struct StarveCleanup {
        CppParser *parser;
        std::shared_ptr<QSemaphore> releaseHolder;
        std::shared_ptr<QSemaphore> resumeBlocker;
        ~StarveCleanup() {
            releaseHolder->release(4);
            resumeBlocker->release(4);
            for (int i = 0; i < 500 && parser->parsing(); ++i)
                QThread::msleep(10);
            parser->setBlockingWaitHookForTest({});
        }
    } cleanup{mParser.get(), releaseHolder, resumeBlocker};

    std::thread blocker;
    auto blockerDone = std::make_shared<std::atomic_bool>(false);
    auto blockerOk = std::make_shared<std::atomic_bool>(false);
    struct ThreadGuard {
        std::shared_ptr<QSemaphore> releaseHolder;
        std::shared_ptr<QSemaphore> resumeBlocker;
        std::thread &t;
        ~ThreadGuard() {
            releaseHolder->release(4);
            resumeBlocker->release(4);
            if (t.joinable())
                t.join();
        }
    } tguard{releaseHolder, resumeBlocker, blocker};

    // Holder parse occupies mParsing until released.
    CppParser::parseFileNonBlocking(mParser, "holder.cpp", "");
    QVERIFY(holderInRead->tryAcquire(1, 5000));

    PCppParser parser = mParser;
    mParser->setBlockingWaitHookForTest([blockerParked, resumeBlocker, &blockerParkedOnce]() {
        bool expected = false;
        if (blockerParkedOnce.compare_exchange_strong(expected, true)) {
            blockerParked->release();
            resumeBlocker->acquire();
        }
    });

    auto blockerToken = std::make_shared<std::atomic<quintptr>>(0);
    blocker = std::thread([parser, blockerDone, blockerOk, blockerToken] {
        const quint64 token = parser->freezeBlocking();
        blockerToken->store(token);
        Q_ASSERT(token != 0);
        if (token == 0) {
            blockerDone->store(true);
            return;
        }
        blockerOk->store(parser->parseFileBlocking(token, "priority_target.cpp", "", false));
        parser->unFreezeBlocking(token);
        blockerDone->store(true);
    });

    QVERIFY(blockerParked->tryAcquire(1, 5000));
    QCOMPARE(mParser->blockingWaiterCountForTest(), 1);

    // Finish the current parse completely while blocker is parked outside locks.
    releaseHolder->release();
    QTRY_VERIFY_WITH_TIMEOUT(!mParser->parsing(), 5000);
    QCOMPARE(mParser->blockingWaiterCountForTest(), 1);

    // A nonblocking request arriving while a blocking request waits must not start parsing.
    CppParser::parseFileNonBlocking(mParser, "challenger.cpp", "");
    QThread::msleep(50);
    QCOMPARE(challengerReads->load(), 0);
    QVERIFY(blockerToken->load() != 0);

    resumeBlocker->release();
    QTRY_VERIFY_WITH_TIMEOUT(blockerDone->load(), 10000);
    blocker.join();
    QVERIFY(blockerOk->load());
    QVERIFY(targetReads->load() == 1);
}

void TestCppParserInvalidation::test_nonblocking_overwrites_pending_and_lets_running_parse_finish()
{
    for (const QString &name : {QString("running.cpp"), QString("old_pending.cpp"),
                                QString("new_pending.cpp")})
        mParser->addProjectFile(name);

    auto runningEntered = std::make_shared<QSemaphore>();
    auto releaseRunning = std::make_shared<QSemaphore>();
    auto oldPendingReads = std::make_shared<std::atomic_int>(0);
    auto newPendingReads = std::make_shared<std::atomic_int>(0);
    struct ReleaseGuard {
        std::shared_ptr<QSemaphore> release;
        CppParser *parser;
        ~ReleaseGuard() {
            release->release(4);
            for (int i = 0; i < 500 && parser->parsing(); ++i)
                QThread::msleep(10);
        }
    } guard{releaseRunning, mParser.get()};

    mParser->setOnGetFileStream([runningEntered, releaseRunning, oldPendingReads, newPendingReads](const QString &filename, QStringList &buffer, int &) {
        if (filename == "running.cpp") {
            runningEntered->release();
            releaseRunning->acquire();
            buffer = QStringList{"int running_value;"};
            return true;
        }
        if (filename == "old_pending.cpp") {
            oldPendingReads->fetch_add(1);
            buffer = QStringList{"int old_pending_value;"};
            return true;
        }
        if (filename == "new_pending.cpp") {
            newPendingReads->fetch_add(1);
            buffer = QStringList{"int new_pending_value;"};
            return true;
        }
        return false;
    }, [](const QString &) { return 1; });

    CppParser::parseFileNonBlocking(mParser, "running.cpp", "");
    QVERIFY(runningEntered->tryAcquire(1, 5000));
    CppParser::parseFileNonBlocking(mParser, "old_pending.cpp", "");
    CppParser::parseFileNonBlocking(mParser, "new_pending.cpp", "");
    QVERIFY(mParser->hasPendingParseFileCommandForTest());

    QThread::msleep(50);
    QVERIFY(mParser->parsing());
    QCOMPARE(oldPendingReads->load(), 0);
    QCOMPARE(newPendingReads->load(), 0);

    releaseRunning->release();
    QTRY_VERIFY_WITH_TIMEOUT(!mParser->parsing() && !mParser->hasPendingParseFileCommandForTest(), 5000);
    QThread::msleep(100);
    QCoreApplication::processEvents();

    QCOMPARE(oldPendingReads->load(), 0);
    QCOMPARE(newPendingReads->load(), 1);
    QVERIFY(mParser->findStatement("running_value"));
    QVERIFY(mParser->findStatement("new_pending_value"));
    QVERIFY(!mParser->findStatement("old_pending_value"));
}

void TestCppParserInvalidation::test_blocking_token_protects_results_and_validates_credential()
{
    auto ignoredReads = std::make_shared<std::atomic_int>(0);
    mParser->setOnGetFileStream([ignoredReads](const QString &filename, QStringList &buffer, int &) {
        if (filename == "frozen.cpp") {
            buffer = QStringList{"int frozen_value;"};
            return true;
        }
        if (filename == "ignored_nonblock.cpp") {
            ignoredReads->fetch_add(1);
            buffer = QStringList{"int ignored_value;"};
            return true;
        }
        if (filename == "wrong_token.cpp") {
            ignoredReads->fetch_add(1);
            buffer = QStringList{"int wrong_token_value;"};
            return true;
        }
        return false;
    }, [](const QString &) { return 1; });

    QVERIFY(mParser->freeze());
    QCOMPARE(mParser->freezeBlocking(), quint64(0));
    mParser->unFreeze();

    const quint64 token = mParser->freezeBlocking();
    QVERIFY(token != 0);
    QCOMPARE(mParser->freezeBlocking(), quint64(0));

    QVERIFY(!mParser->parseFileBlocking(0, "wrong_token.cpp", "", false));
    QVERIFY(!mParser->parseFileBlocking(token + 1, "wrong_token.cpp", "", false));

    mParser->unFreezeBlocking(0);
    mParser->unFreezeBlocking(token + 1);

    for (int i = 0; i < 5; ++i)
        CppParser::parseFileNonBlocking(mParser, "ignored_nonblock.cpp", "");
    QVERIFY(!mParser->hasPendingParseFileCommandForTest());

    QVERIFY(mParser->parseFileBlocking(token, "frozen.cpp", "", false));
    QVERIFY(mParser->findStatement("frozen_value"));

    QThread::msleep(50);
    QCoreApplication::processEvents();
    QCOMPARE(ignoredReads->load(), 0);
    QVERIFY(mParser->findStatement("frozen_value"));

    mParser->unFreezeBlocking(token);
    QThread::msleep(50);
    QCoreApplication::processEvents();
    QCOMPARE(ignoredReads->load(), 0);

    const quint64 reacquired = mParser->freezeBlocking();
    QVERIFY(reacquired != 0);
    QVERIFY(reacquired != token);
    mParser->unFreezeBlocking(reacquired);
}

void TestCppParserInvalidation::test_parse_file_blocking_discards_old_pending_nonblocking()
{
    for (const QString &name : {QString("holder.cpp"), QString("queued_old.cpp"),
                                QString("blocking_target.cpp")})
        mParser->addProjectFile(name);

    auto holderEntered = std::make_shared<QSemaphore>();
    auto releaseHolder = std::make_shared<QSemaphore>();
    auto queuedOldReads = std::make_shared<std::atomic_int>(0);
    mParser->setOnGetFileStream([holderEntered, releaseHolder, queuedOldReads](const QString &filename, QStringList &buffer, int &) {
        if (filename == "holder.cpp") {
            holderEntered->release();
            releaseHolder->acquire();
            buffer = QStringList{"int holder_value;"};
            return true;
        }
        if (filename == "queued_old.cpp") {
            queuedOldReads->fetch_add(1);
            buffer = QStringList{"int queued_old_value;"};
            return true;
        }
        if (filename == "blocking_target.cpp") {
            buffer = QStringList{"int blocking_value;"};
            return true;
        }
        return false;
    }, [](const QString &) { return 1; });

    CppParser::parseFileNonBlocking(mParser, "holder.cpp", "");
    QVERIFY(holderEntered->tryAcquire(1, 5000));
    CppParser::parseFileNonBlocking(mParser, "queued_old.cpp", "");
    QTRY_VERIFY_WITH_TIMEOUT(mParser->hasPendingParseFileCommandForTest(), 2000);

    PCppParser parser = mParser;
    std::thread worker;
    auto blockerDone = std::make_shared<std::atomic_bool>(false);
    auto blockerOk = std::make_shared<std::atomic_bool>(false);
    ParseThreadJoinGuard guard{releaseHolder, worker, mParser.get()};
    worker = std::thread([parser, blockerDone, blockerOk] {
        const quint64 token = parser->freezeBlocking();
        Q_ASSERT(token != 0);
        if (token == 0) {
            blockerDone->store(true);
            return;
        }
        blockerOk->store(parser->parseFileBlocking(token, "blocking_target.cpp", "", false));
        parser->unFreezeBlocking(token);
        blockerDone->store(true);
    });

    QTRY_VERIFY_WITH_TIMEOUT(mParser->blockingWaiterCountForTest() == 1, 5000);
    releaseHolder->release();
    QTRY_VERIFY_WITH_TIMEOUT(blockerDone->load(), 5000);
    worker.join();

    QVERIFY(blockerOk->load());
    QThread::msleep(100);
    QCoreApplication::processEvents();
    QCOMPARE(queuedOldReads->load(), 0);
    QVERIFY(!mParser->hasPendingParseFileCommandForTest());
    QVERIFY(!mParser->parsing());
    QVERIFY(mParser->findStatement("blocking_value"));
}

void TestCppParserInvalidation::test_nonblocking_worker_serializes_requests_without_concurrency()
{
    auto activeInRead = std::make_shared<std::atomic_int>(0);
    auto maxConcurrentInRead = std::make_shared<std::atomic_int>(0);
    mParser->setOnGetFileStream([activeInRead, maxConcurrentInRead](const QString &filename, QStringList &buffer, int &) {
        const int current = activeInRead->fetch_add(1) + 1;
        int prevMax = maxConcurrentInRead->load();
        while (current > prevMax && !maxConcurrentInRead->compare_exchange_weak(prevMax, current)) {
        }
        QThread::msleep(2);
        activeInRead->fetch_sub(1);
        buffer = QStringList{"int " + filename + "_value;"};
        return true;
    }, [](const QString &) { return 1; });

    for (int i = 0; i < 30; ++i)
        CppParser::parseFileNonBlocking(mParser, QString("burst_%1.cpp").arg(i), "");

    QTRY_VERIFY_WITH_TIMEOUT(!mParser->parsing() && !mParser->hasPendingParseFileCommandForTest(), 10000);
    QThread::msleep(100);
    QCoreApplication::processEvents();
    QVERIFY(!mParser->parsing());
    QVERIFY(!mParser->hasPendingParseFileCommandForTest());
    QCOMPARE(maxConcurrentInRead->load(), 1);
}
