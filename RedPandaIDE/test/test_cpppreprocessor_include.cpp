#include "test_cpppreprocessor_include.h"
#include "preprocessor_snapshot.h"
#include "src/parser/cpppreprocessor.h"
#include "src/parser/preprocessedtoken.h"
#include "src/parser/macroengine.h"
#include "src/parser/sourcetokencursor.h"
#include "qt_utils/utils.h"
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>

namespace {

bool writeScenarioFile(const QString &path, const QStringList &lines)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    file.write(lines.join('\n').toUtf8());
    file.close();
    return true;
}

void expectLines(const PreprocessorTest::TokenSnapshot &actual,
                 const QStringList &expected)
{
    PreprocessorTest::expectPreprocessLines(
                PreprocessorTest::PreprocessSnapshot{actual}, expected);
}

void expectLines(const PreprocessorTest::TokenSnapshot &actual,
                 const PreprocessorTest::TokenSnapshot &expected)
{
    const QString diff = PreprocessorTest::compareTokenSnapshots(
                PreprocessorTest::toContractView(actual),
                PreprocessorTest::toContractView(expected));
    QVERIFY2(diff.isEmpty(), qPrintable(diff));
}

int countTokens(const PreprocessorTest::TokenSnapshot &tokens, const QStringList &tokenTexts)
{
    return PreprocessorTest::countWholeLineTokens(tokens, tokenTexts);
}

bool hasTokens(const PreprocessorTest::TokenSnapshot &tokens, const QStringList &tokenTexts)
{
    return countTokens(tokens, tokenTexts) > 0;
}

bool hasCodeTokens(const PreprocessorTest::TokenSnapshot &tokens)
{
    return !PreprocessorTest::codeTokenTexts(tokens).isEmpty();
}

void writeRepeatedHeader(const QString &path)
{
    writeScenarioFile(path, {
        "#ifdef REPEAT_ACTIVE",
        "int second_occurrence;",
        "#undef REPEAT_ACTIVE",
        "#else",
        "int first_occurrence;",
        "#define REPEAT_ACTIVE 1",
        "#endif"
    });
}
}

TestCppPreprocessorInclude::TestCppPreprocessorInclude(QObject *parent):
    QObject{parent}
{

}

QString TestCppPreprocessorInclude::scenarioPath(const QString &name)
{
    QFileInfo info(QString("resources/preprocessor/%1").arg(name));
    return info.absoluteFilePath();
}

PreprocessorTest::TokenSnapshot TestCppPreprocessorInclude::runPreprocessTokens(
        CppPreprocessor &p, CppPreprocessor::Session &session, const QString &fileName)
{
    if (!p.preprocess(session, fileName))
        return PreprocessorTest::TokenSnapshot();
    return PreprocessorTest::snapshotFromTokens(session.tokens).tokens;
}

PreprocessorTest::TokenSnapshot TestCppPreprocessorInclude::normalizedTokens(
        const PreprocessorTest::TokenSnapshot &tokens, const QString &scenarioDir)
{
    PreprocessorTest::TokenSnapshot result = tokens;
    for (PreprocessorTest::TokenItem &item : result)
        item.fileName.replace(scenarioDir, "<DIR>");
    return result;
}

QStringList TestCppPreprocessorInclude::readGolden(const QString &fileName)
{
    QStringList lines = readFileToLines(fileName);
    return lines;
}

PreprocessorTest::TokenSnapshot TestCppPreprocessorInclude::expandMacrosInSession(CppPreprocessor::Session &s, const QString &text)
{
    TokenTextArena pool;
    const QStringList lines{text};
    SourceTokenCursor cursor(pool, lines, QString());
    QVector<PreprocessedToken> input;
    while (const PreprocessedToken *t = cursor.nextToken())
        input.append(*t);
    MacroEngine engine(pool, [&s](QStringView name) -> PDefine {
        return s.macroIndex.value(name, PDefine());
    });
    return PreprocessorTest::snapshotFromTokens(engine.expandTokens(std::move(input))).tokens;
}

void TestCppPreprocessorInclude::test_basic_include()
{
    QString dir = scenarioPath("basic_include");
    CppPreprocessor preprocessor;
    CppPreprocessor::Session preprocessorSession;
    PreprocessorTest::TokenSnapshot tokens_preprocessorSession;
    tokens_preprocessorSession = runPreprocessTokens(preprocessor, preprocessorSession, dir + "/main.cpp");
    expectLines(normalizedTokens(tokens_preprocessorSession, dir),
             readGolden(dir + "/main-result.cpp"));
}

PreprocessorTest::TokenSnapshot TestCppPreprocessorInclude::runScenario(
        CppPreprocessor &p, CppPreprocessor::Session &session,
        const QString &dir, const QString &mainFile)
{
    const PreprocessorTest::TokenSnapshot tokens = runPreprocessTokens(p, session, dir + "/" + mainFile);
    return normalizedTokens(tokens, dir);
}

void TestCppPreprocessorInclude::test_nested_include()
{
    QString dir = scenarioPath("nested_include");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    const PreprocessorTest::TokenSnapshot result = runScenario(p, pSession, dir, "main.cpp");
    expectLines(result, QStringList({
                 "#include <DIR>/main.cpp:-1",
                 "int before;",
                 "#include <DIR>/a.h:-1",
                 "int in_a1;",
                 "#include <DIR>/b.h:-1",
                 "int in_b;",
                 "#include <DIR>/a.h:1",
                 "int in_a2;",
                 "#include <DIR>/main.cpp:1",
                 "int after;"}));
    // include relations are recorded transitively
    PParsedFileInfo mainInfo = p.findFileInfo(dir + "/main.cpp");
    QVERIFY(mainInfo);
    QCOMPARE(mainInfo->directIncludes(), QStringList({dir + "/a.h"}));
    QVERIFY(mainInfo->includes().contains(dir + "/a.h"));
    QVERIFY(mainInfo->includes().contains(dir + "/b.h"));
    PParsedFileInfo aInfo = p.findFileInfo(dir + "/a.h");
    QVERIFY(aInfo);
    QCOMPARE(aInfo->directIncludes(), QStringList({dir + "/b.h"}));
    QVERIFY(aInfo->includes().contains(dir + "/b.h"));
}

void TestCppPreprocessorInclude::test_include_guard()
{
    // A header with the classic #ifndef include guard is only processed
    // once; the second #include leaves an empty line in the result.
    // This holds in both include-once modes (in parser mode the guard is
    // detected and the file is removed from the could-repeat set).
    QString dir = scenarioPath("include_guard");
    QStringList expected{
        "#include <DIR>/main.cpp:-1",
        "#include <DIR>/guard.h:-1",
        "",
        "#define GUARD_H",
        "int guarded;",
        "",
        "#include <DIR>/main.cpp:0",
        "",
        "int after;"};
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    expectLines(runScenario(p, pSession, dir, "main.cpp"), expected);
    QVERIFY(pSession.macroIndex.contains(QStringLiteral("GUARD_H")));
    PParsedFileInfo mainInfo = p.findFileInfo(dir + "/main.cpp");
    QVERIFY(mainInfo);
    QCOMPARE(mainInfo->directIncludes(),
             QStringList({dir + "/guard.h", dir + "/guard.h"}));
}

void TestCppPreprocessorInclude::test_nested_include_guard_visibility()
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
    QString main = tmp.filePath("main.cpp");
    QString outer = tmp.filePath("outer.h");
    QString inner = tmp.filePath("inner.h");
    QVERIFY(writeLines(main, {"#include \"outer.h\"", "#include \"inner.h\""}));
    QVERIFY(writeLines(outer, {"#ifndef OUTER_H", "#define OUTER_H",
                               "#include \"inner.h\"", "#endif"}));
    QVERIFY(writeLines(inner, {"#ifndef INNER_H", "#define INNER_H",
                               "int guarded;", "#endif"}));

    CppPreprocessor p;

    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    PParsedFileInfo outerInfo = p.findFileInfo(outer);
    PParsedFileInfo innerInfo = p.findFileInfo(inner);
    QVERIFY(outerInfo && innerInfo);
    QVERIFY(outerInfo->includeProtected());
    QVERIFY(innerInfo->includeProtected());
    QCOMPARE(p.eventCounts(outer).scan, 1);
    QCOMPARE(p.eventCounts(inner).scan, 1);
    QVERIFY(innerInfo->isLineInActiveBranch(2));
}

void TestCppPreprocessorInclude::test_nested_false_guard_does_not_block_outer_guard()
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
    QString main = tmp.filePath("main.cpp");
    QString outer = tmp.filePath("outer.h");
    QString inner = tmp.filePath("inner.h");
    QVERIFY(writeLines(main, {"#define INNER_H", "#include \"outer.h\"",
                              "#include \"outer.h\""}));
    QVERIFY(writeLines(outer, {"#ifndef OUTER_H", "#define OUTER_H",
                               "#include \"inner.h\"", "int outer;", "#endif"}));
    QVERIFY(writeLines(inner, {"#ifndef INNER_H", "#define INNER_H",
                               "int inner;", "#endif"}));

    CppPreprocessor p;

    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    tokens_pSession = runPreprocessTokens(p, pSession, main);

    QCOMPARE(countTokens(tokens_pSession, {"int", "outer", ";"}), 1);
    QCOMPARE(countTokens(tokens_pSession, {"int", "inner", ";"}), 0);
    PParsedFileInfo outerInfo = p.findFileInfo(outer);
    QVERIFY(outerInfo);
    QVERIFY(outerInfo->includeProtected());
    QCOMPARE(p.eventCounts(outer).scan, 1);
    QVERIFY(outerInfo->isLineInActiveBranch(1));
}

void TestCppPreprocessorInclude::test_pragma_once()
{
    QString dir = scenarioPath("pragma_once");
    QStringList expected{
        "#include <DIR>/main.cpp:-1",
        "#include <DIR>/once.h:-1",
        "",
        "int onced;",
        "#include <DIR>/main.cpp:0",
        "",
        "int after;"};
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    expectLines(runScenario(p, pSession, dir, "main.cpp"), expected);
}

void TestCppPreprocessorInclude::test_no_guard()
{
    // An unguarded header is re-scanned on every #include (correct for
    // headers like <cassert> that are meant to be re-includable).
    QString dir = scenarioPath("no_guard");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    expectLines(runScenario(p, pSession, dir, "main.cpp"), QStringList({
                 "#include <DIR>/main.cpp:-1",
                 "#include <DIR>/noguard.h:-1",
                 "int unguarded;",
                 "#include <DIR>/main.cpp:0",
                 "#include <DIR>/noguard.h:-1",
                 "int unguarded;",
                 "#include <DIR>/main.cpp:1",
                 "int after;"}));
}

void TestCppPreprocessorInclude::test_guard_after_comment()
{
    // Comments and blank lines before the guard #ifndef do not disturb
    // the guard detection (only directives clear mFileJustOpenned).
    QString dir = scenarioPath("guard_after_comment");
    QStringList expected{
        "#include <DIR>/main.cpp:-1",
        "#include <DIR>/guard.h:-1",
        " ",
        "",
        "",
        "",
        "#define GUARD_H",
        "int guarded;",
        "",
        "#include <DIR>/main.cpp:0",
        "",
        "int after;"};
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    expectLines(runScenario(p, pSession, dir, "main.cpp"), expected);
}

void TestCppPreprocessorInclude::test_guard_after_define()
{
    // The guard detection requires the guard #ifndef to be the first
    // preprocessor directive in the file; a leading #define clears
    // mFileJustOpenned, so the guard is NOT detected and the file is
    // re-scanned on the second #include. On the re-scan the guard macro
    // from the first scan is still defined, so the guard body is
    // skipped after all; only the pre-guard content (#define SOMETHING)
    // is duplicated.
    QString dir = scenarioPath("guard_after_define");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    expectLines(runScenario(p, pSession, dir, "main.cpp"), QStringList({
                 "#include <DIR>/main.cpp:-1",
                 "#include <DIR>/guard.h:-1",
                 "#define SOMETHING 1",
                 "",
                 "#define GUARD_H",
                 "int guarded;",
                 "",
                 "#include <DIR>/main.cpp:0",
                 "#include <DIR>/guard.h:-1",
                 "#define SOMETHING 1",
                 "",
                 "",
                 "",
                 "",
                 "#include <DIR>/main.cpp:1",
                 "int after;"}));
}

void TestCppPreprocessorInclude::test_guard_after_include()
{
    // An #include before the guard does not disturb the detection
    // (the include directive does not clear mFileJustOpenned).
    QString dir = scenarioPath("guard_after_include");
    QStringList expected{
        "#include <DIR>/main.cpp:-1",
        "#include <DIR>/guard.h:-1",
        "#include <DIR>/base.h:-1",
        "int base;",
        "#include <DIR>/guard.h:0",
        "",
        "#define GUARD_H",
        "int guarded;",
        "",
        "#include <DIR>/main.cpp:0",
        "",
        "int after;"};
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    expectLines(runScenario(p, pSession, dir, "main.cpp"), expected);
}

void TestCppPreprocessorInclude::test_include_via_macro()
{
    // The include operand may be produced by macro expansion.
    QString dir = scenarioPath("include_via_macro");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    expectLines(runScenario(p, pSession, dir, "main.cpp"), QStringList({
                 "#include <DIR>/main.cpp:-1",
                 "#define HEADER \"dep.h\"",
                 "#include <DIR>/dep.h:-1",
                 "int dep;",
                 "#include <DIR>/main.cpp:1",
                 "int after;"}));
}

void TestCppPreprocessorInclude::test_recursive_include()
{
    // An unguarded include cycle is processed like real compilers do:
    // the files are re-entered on the stack, bounded by the nesting
    // depth cap (set low here to keep the test small).
    QString dir = scenarioPath("recursive_include");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.setMaxIncludeNestingDepth(5);
    const PreprocessorTest::TokenSnapshot result = runScenario(p, pSession, dir, "main.cpp");
    const int inA = countTokens(result, {"int", "in_a", ";"});
    const int inB = countTokens(result, {"int", "in_b", ";"});
    const bool sawAfter = hasTokens(result, {"int", "after", ";"});
    // main(1) -> a.h(2) -> b.h(3) -> a.h(4) -> b.h(5): each file is
    // scanned twice before the cap stops the cycle.
    QCOMPARE(inA, 2);
    QCOMPARE(inB, 2);
    QVERIFY(sawAfter);
}

void TestCppPreprocessorInclude::test_unguarded_recursive_include_visibility()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString header = tmp.filePath("repeat.h");
    QString main = tmp.filePath("main.cpp");
    QFile file(header);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write("#ifndef SEEN\n"
               "#define SEEN\n"
               "int outer;\n"
               "#else\n"
               "int inner;\n"
               "#endif\n"
               "#include \"repeat.h\"");
    file.close();
    QFile mainFile(main);
    QVERIFY(mainFile.open(QIODevice::WriteOnly | QIODevice::Truncate));
    mainFile.write("#include \"repeat.h\"");
    mainFile.close();

    CppPreprocessor p;

    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.setMaxIncludeNestingDepth(3);
    tokens_pSession = runPreprocessTokens(p, pSession, main);

    QCOMPARE(countTokens(tokens_pSession, {"int", "outer", ";"}), 1);
    QCOMPARE(countTokens(tokens_pSession, {"int", "inner", ";"}), 1);
    PParsedFileInfo info = p.findFileInfo(header);
    QVERIFY(info);
    QVERIFY(info->isLineInActiveBranch(2));
    QVERIFY(info->isLineInActiveBranch(3));
    QVERIFY(!info->isLineInActiveBranch(5));
}

void TestCppPreprocessorInclude::test_include_nonexistent()
{
    // A missing include file is silently skipped.
    QString dir = scenarioPath("include_nonexistent");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    expectLines(runScenario(p, pSession, dir, "main.cpp"), QStringList({
                 "#include <DIR>/main.cpp:-1",
                 "",
                 "int after;"}));
}

void TestCppPreprocessorInclude::test_include_path_normalization()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString dirA = tmp.filePath(QStringLiteral("incA"));
    const QString dirB = tmp.filePath(QStringLiteral("incB"));
    QVERIFY(QDir().mkpath(dirA));
    QVERIFY(QDir().mkpath(dirB));
    QVERIFY(writeScenarioFile(dirA + QStringLiteral("/n.h"),
            {QStringLiteral("int from_inc_a;"),
             QStringLiteral("#if __has_include_next(<n.h>)"),
             QStringLiteral("#include_next <n.h>"),
             QStringLiteral("#endif")}));
    QVERIFY(writeScenarioFile(dirB + QStringLiteral("/n.h"),
            {QStringLiteral("int from_inc_b;")}));
    const QString mainPath = tmp.filePath(QStringLiteral("main.cpp"));
    QVERIFY(writeScenarioFile(mainPath, {QStringLiteral("#include <n.h>")}));

    CppPreprocessor p;
    // Configure paths with redundant segments, trailing slashes, and a duplicate.
    p.addIncludePath(dirA + QStringLiteral("/./"));
    p.addIncludePath(dirB + QStringLiteral("/"));
    p.addIncludePath(dirB);
    p.addIncludePath(QString());
    QCOMPARE(p.includePathList(), QStringList({QDir(dirA).absolutePath(), QDir(dirB).absolutePath()}));

    CppPreprocessor::Session s;
    QVERIFY(p.preprocess(s, mainPath));
    QStringList code;
    for (const PreprocessedToken &t : s.tokens) {
        if (t.kind == CppTokenizer::TokenKind::Identifier)
            code.append(t.text.toString());
    }
    QCOMPARE(code.count(QStringLiteral("from_inc_a")), 1);
    QCOMPARE(code.count(QStringLiteral("from_inc_b")), 1);
}

void TestCppPreprocessorInclude::test_system_header_dir_boundary()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString incDir = tmp.filePath(QStringLiteral("inc"));
    const QString siblingDir = tmp.filePath(QStringLiteral("inc2"));
    QVERIFY(QDir().mkpath(incDir + QStringLiteral("/sub")));
    QVERIFY(QDir().mkpath(siblingDir));
    const QString directHeader = incDir + QStringLiteral("/a.h");
    const QString nestedHeader = incDir + QStringLiteral("/sub/b.h");
    const QString siblingHeader = siblingDir + QStringLiteral("/c.h");
    QVERIFY(writeScenarioFile(directHeader, {QStringLiteral("int a;")}));
    QVERIFY(writeScenarioFile(nestedHeader, {QStringLiteral("int b;")}));
    QVERIFY(writeScenarioFile(siblingHeader, {QStringLiteral("int c;")}));

    const QSet<QString> includePaths{QDir(incDir).absolutePath()};
    QCOMPARE(isSystemHeaderFile(directHeader, includePaths), true);
    QCOMPARE(isSystemHeaderFile(nestedHeader, includePaths), true);
    QCOMPARE(isSystemHeaderFile(siblingHeader, includePaths), false);
}

void TestCppPreprocessorInclude::test_include_next()
{
    // #include_next continues the search after the directory of the
    // current file in the include path list.
    QString dir = scenarioPath("include_next");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(dir + "/dirA");
    p.addIncludePath(dir + "/dirB");
    const PreprocessorTest::TokenSnapshot actual = runScenario(p, pSession, dir, "main.cpp");
    expectLines(actual, QStringList({
                 "#include <DIR>/main.cpp:-1",
                 "#include <DIR>/dirA/x.h:-1",
                 "",
                 "#include <DIR>/dirB/x.h:-1",
                 "int x_b;",
                 "#include <DIR>/dirA/x.h:1",
                 "",
                 "int x_a;",
                 "#include <DIR>/main.cpp:0",
                 "int after;"}));
}

void TestCppPreprocessorInclude::test_undef_external()
{
    // #undef of a macro defined in another file removes it from the
    // working define set (and is recorded for invalidation restore).
    QString dir = scenarioPath("undef_external");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    expectLines(runScenario(p, pSession, dir, "main.cpp"), QStringList({
                 "#include <DIR>/main.cpp:-1",
                 "#include <DIR>/def.h:-1",
                 "#define X 1",
                 "#include <DIR>/main.cpp:0",
                 "#undef X",
                 "int after;"}));
    QVERIFY(!pSession.macroIndex.contains(QStringLiteral("X")));
}

void TestCppPreprocessorInclude::test_ignored_directives()
{
    // Unsupported directives (#error, #warning, #line, other #pragma)
    // are silently ignored.
    QString dir = scenarioPath("ignored_directives");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    expectLines(runScenario(p, pSession, dir, "main.cpp"), QStringList({
                 "#include <DIR>/main.cpp:-1",
                 "",
                 "",
                 "",
                 "",
                 "",
                 "int after;"}));
}

void TestCppPreprocessorInclude::test_include_order_quote()
{
    // "..." includes search the includer's directory first, then the
    // project include paths, then the compiler include paths.
    QString dir = scenarioPath("include_order");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(dir + "/proj");
    p.addIncludePath(dir + "/sys");
    expectLines(runScenario(p, pSession, dir, "main_quote.cpp"), QStringList({
                 "#include <DIR>/main_quote.cpp:-1",
                 "#include <DIR>/shared.h:-1",
                 "int from_local;",
                 "#include <DIR>/main_quote.cpp:0",
                 "int after;"}));
}

void TestCppPreprocessorInclude::test_include_order_angle()
{
    // <...> includes search the project include paths first, then the
    // compiler include paths.
    QString dir = scenarioPath("include_order");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(dir + "/proj");
    p.addIncludePath(dir + "/sys");
    expectLines(runScenario(p, pSession, dir, "main_angle.cpp"), QStringList({
                 "#include <DIR>/main_angle.cpp:-1",
                 "#include <DIR>/proj/shared.h:-1",
                 "int from_project;",
                 "#include <DIR>/main_angle.cpp:0",
                 "int after;"}));
}

void TestCppPreprocessorInclude::test_include_in_false_branch()
{
    // An #include in a false branch is not processed: no content, no
    // defines, and no file info is recorded for it.
    QString dir = scenarioPath("include_in_false_branch");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    expectLines(runScenario(p, pSession, dir, "main.cpp"), QStringList({
                 "#include <DIR>/main.cpp:-1",
                 "",
                 "",
                 "",
                 "int after;"}));
    QVERIFY(!pSession.macroIndex.contains(QStringLiteral("FROM_A")));
    QVERIFY(!p.findFileInfo(dir + "/a.h"));
}

void TestCppPreprocessorInclude::test_recursive_include_env_sensitive()
{
    // x.h is environment-sensitive and cycles with y.h (x -> y -> x).
    // The cycle is processed like compilers do, bounded by the depth
    // cap; the on-stack re-scan must not invalidate the outer scan's
    // recorded file info (that once crashed the parser).
    QString dir = scenarioPath("env_recursive");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.setMaxIncludeNestingDepth(5);
    const PreprocessorTest::TokenSnapshot result = runScenario(p, pSession, dir, "main.cpp");
    const int inX = countTokens(result, {"int", "in_x", ";"});
    const int inY = countTokens(result, {"int", "in_y", ";"});
    // main(1) -> x.h(2) -> y.h(3) -> x.h(4) -> y.h(5): each scanned twice
    QCOMPARE(inX, 2);
    QCOMPARE(inY, 2);
    QVERIFY(!pSession.macroIndex.contains(QStringLiteral("FROM_X")));
    QVERIFY(p.findFileInfo(dir + "/x.h"));
    QVERIFY(p.findFileInfo(dir + "/y.h"));
    QVERIFY(p.findFileInfo(dir + "/main.cpp"));
}

void TestCppPreprocessorInclude::test_env_sensitive_included_twice()
{
    // Regression: x.h is environment-sensitive, first included via a.h
    // (which makes it transitively included by main), then directly by
    // main. At the second include point it is invalidated for the
    // re-scan - but the "already included" shortcut then dropped it
    // without re-inserting its file info (crashing the parser later).
    QString dir = scenarioPath("env_twice");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    expectLines(runScenario(p, pSession, dir, "main.cpp"), QStringList({
                 "#include <DIR>/main.cpp:-1",
                 "#include <DIR>/a.h:-1",
                 "#include <DIR>/x.h:-1",
                 "",
                 "",
                 "",
                 "int x_content;",
                 "#include <DIR>/a.h:0",
                 "int a_content;",
                 "#include <DIR>/main.cpp:0",
                 "#include <DIR>/x.h:-1",
                 "",
                 "",
                 "",
                 "int x_content;",
                 "#include <DIR>/main.cpp:1",
                 "int after;"}));
    QVERIFY(!pSession.macroIndex.contains(QStringLiteral("FROM_X")));
    QVERIFY(p.findFileInfo(dir + "/x.h"));
    QVERIFY(p.findFileInfo(dir + "/a.h"));
    QVERIFY(p.findFileInfo(dir + "/main.cpp"));
}

void TestCppPreprocessorInclude::test_depth_bounded_iteration()
{
    // Depth-bounded intentional cycles (Boost-iteration style) terminate
    // by branch evaluation and work like real compilers: in parser mode
    // the unguarded file is re-entered on the stack until the pattern
    // converges by itself.
    QString dir = scenarioPath("iter_cycle");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    const PreprocessorTest::TokenSnapshot result = runScenario(p, pSession, dir, "main.cpp");
    const int markerCount = countTokens(result, {"int", "iter_marker", ";"});
    QCOMPARE(markerCount, 4);
    QVERIFY(pSession.macroIndex.contains(QStringLiteral("ITER_DONE")));
    QVERIFY(pSession.macroIndex.contains(QStringLiteral("ITER_1")));
    QVERIFY(pSession.macroIndex.contains(QStringLiteral("ITER_2")));
    QVERIFY(pSession.macroIndex.contains(QStringLiteral("ITER_3")));
}

void TestCppPreprocessorInclude::test_cycle_depth_cap()
{
    // An unconditional include cycle (a user error) is bounded by the
    // nesting depth cap instead of looping forever: real compilers
    // recurse to a limit and error out, we skip the include at the cap.
    QString dir = scenarioPath("true_cycle");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.setMaxIncludeNestingDepth(3);
    const PreprocessorTest::TokenSnapshot result = runScenario(p, pSession, dir, "main.cpp");
    const int sCount = countTokens(result, {"int", "s", ";"});
    const bool sawAfter = hasTokens(result, {"int", "after", ";"});
    // main(1) -> self(2) -> self(3): the cap allows two scans of self.h
    QCOMPARE(sCount, 2);
    QVERIFY(sawAfter);
}

void TestCppPreprocessorInclude::test_has_include()
{
    // __has_include checks whether the file can be found (it once
    // reported whether the root file had already included it).
    QString dir = scenarioPath("has_include");
    {
        // the file exists -> 1 -> the #if branch is taken
        CppPreprocessor p;
        CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
        expectLines(runScenario(p, pSession, dir, "main1.cpp"), QStringList({
                     "#include <DIR>/main1.cpp:-1",
                     "",
                     "int yes;",
                     "",
                     "",
                     ""}));
    }
    {
        // a nonexistent file -> 0 -> the #else branch is taken
        // (even though another file was already included)
        CppPreprocessor p;
        CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
        expectLines(runScenario(p, pSession, dir, "main2.cpp"), QStringList({
                     "#include <DIR>/main2.cpp:-1",
                     "#include <DIR>/a.h:-1",
                     "int ah;",
                     "#include <DIR>/main2.cpp:0",
                     "",
                     "",
                     "",
                     "int no2;",
                     ""}));
    }
}

void TestCppPreprocessorInclude::test_reprocess_same_instance()
{
    QString dir = scenarioPath("basic_include");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    const PreprocessorTest::TokenSnapshot first = runScenario(p, pSession, dir, "main.cpp");
    QVERIFY(!first.isEmpty());
    const PreprocessorTest::TokenSnapshot second = runScenario(p, pSession, dir, "main.cpp");
    expectLines(second, first);
    QVERIFY(!pSession.macroIndex.contains(QStringLiteral("foo"))); // foo is a function, no defines here
}

void TestCppPreprocessorInclude::test_clear_registry()
{
    QString dir = scenarioPath("boundary_replay");
    QString includeDir = dir + "/include";
    QString header = includeDir + "/macro_config.h";
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(includeDir);
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/macro_one.cpp");
    QVERIFY(p.hasReplayRecord(header));
    QVERIFY(p.findFileInfo(header));
    QVERIFY(pSession.macroIndex.contains(QStringLiteral("MACRO_RESULT")));

    p.resetForReuse();
    QVERIFY(!p.hasReplayRecord(header));
    QVERIFY(!p.findFileInfo(header));

    p.addIncludePath(includeDir);
    p.clearEventCounts();
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/macro_one.cpp");
    QVERIFY(pSession.macroIndex.contains(QStringLiteral("MACRO_RESULT")));
    QVERIFY(hasCodeTokens(tokens_pSession));
    QCOMPARE(p.eventCounts(header).scan, 1);
    QCOMPARE(p.eventCounts(header).replay, 0);
}

void TestCppPreprocessorInclude::test_reprocess_after_remove_replay_record()
{
    // The production reparse path invalidates the edited file only;
    // files it includes stay scanned and are replayed (their content
    // lines collapse to empty lines - their parser statements persist).
    QString dir = scenarioPath("basic_include");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(dir);
    p.addProjectFile(dir + "/main.cpp");
    const PreprocessorTest::TokenSnapshot first = runScenario(p, pSession, dir, "main.cpp");
    p.removeReplayRecord(dir + "/main.cpp");
    expectLines(runScenario(p, pSession, dir, "main.cpp"), QStringList({
                 "#include <DIR>/main.cpp:-1",
                 "",
                 "int main() { return foo(); }"}));
    // Invalidating the included header as well forces a full re-scan
    // and reproduces the original result.
    p.removeReplayRecord(dir + "/main.cpp");
    p.removeReplayRecord(dir + "/a.h");
    expectLines(runScenario(p, pSession, dir, "main.cpp"), first);
}

void TestCppPreprocessorInclude::test_hard_define_invalidation_rescans()
{
    QString dir = scenarioPath("replay");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addHardDefineByLine("#define UNG_V 0");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/a3.cpp");
    QCOMPARE(pSession.macroIndex.value(QStringLiteral("UNG_V"))->value, "1");
    p.removeReplayRecord(dir + "/ung.h");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/a3.cpp");
    QCOMPARE(pSession.macroIndex.value(QStringLiteral("UNG_V"))->value, "1");
}

void TestCppPreprocessorInclude::test_undef_invalidation_rescans()
{
    QString dir = scenarioPath("undef_external");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/main.cpp");
    QVERIFY(!pSession.macroIndex.contains(QStringLiteral("X")));
    p.removeReplayRecord(dir + "/main.cpp");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/main.cpp");
    QVERIFY(!pSession.macroIndex.contains(QStringLiteral("X")));
}

void TestCppPreprocessorInclude::test_on_get_file_stream()
{
    // Content provided through the callback wins over the file on disk.
    QString dir = scenarioPath("basic_include");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.setOnGetFileStream([](const QString& name, QStringList& out, int &){
        if (name.endsWith("main.cpp")) {
            out = QStringList{"int custom;"};
            return true;
        }
        return false;
    }, [](const QString &) { return 1; });
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/main.cpp");
    expectLines(normalizedTokens(tokens_pSession, dir), QStringList({
                 "#include <DIR>/main.cpp:-1",
                 "int custom;"}));
    // a.h was never read: the callback content has no #include
    QVERIFY(!p.findFileInfo(dir + "/a.h"));
}

void TestCppPreprocessorInclude::test_unfiltered_file_stream_callback_exhausts_depth_cap()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString main = tmp.filePath("main.cpp");
    const QString iostream = tmp.filePath("iostream");
    const QString conio = tmp.filePath("conio.h");
    for (const QString &path : {main, iostream, conio}) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
    }

    CppPreprocessor p;

    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(tmp.path());
    p.setMaxIncludeNestingDepth(8);
    p.setOnGetFileStream([](const QString &, QStringList &out, int &) {
        out = QStringList{"#include <iostream>", "#include <conio.h>"};
        return true;
    }, [](const QString &) { return 1; });
    tokens_pSession = runPreprocessTokens(p, pSession, main);

    QCOMPARE(p.eventCounts(main).scan, 1);
    QCOMPARE(p.eventCounts(iostream).scan, 127);
    QCOMPARE(p.eventCounts(conio).scan, 127);
}

void TestCppPreprocessorInclude::test_session_file_cache_reuse_and_clear()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString header = tmp.filePath("repeat.h");
    QString main = tmp.filePath("main.cpp");
    QFile headerFile(header);
    QVERIFY(headerFile.open(QIODevice::WriteOnly));
    headerFile.close();
    QFile mainFile(main);
    QVERIFY(mainFile.open(QIODevice::WriteOnly));
    mainFile.write("#include \"repeat.h\"\n#include \"repeat.h\"\n");
    mainFile.close();

    int headerReads = 0;
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.setOnGetFileStream([&](const QString &fileName, QStringList &out, int &) {
        if (!fileName.endsWith("repeat.h"))
            return false;
        ++headerReads;
        out = QStringList{"int cached_value;"};
        return true;
    }, [](const QString &) { return 1; });
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(headerReads, 1);
    QCOMPARE(countTokens(tokens_pSession, {"int", "cached_value", ";"}), 2);

    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(headerReads, 2);
    QCOMPARE(countTokens(tokens_pSession, {"int", "cached_value", ";"}), 2);
}

void TestCppPreprocessorInclude::test_replay_env_dependent()
{
    QString dir = scenarioPath("replay");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(dir);
    p.addProjectFile(dir + "/a.cpp");
    p.addProjectFile(dir + "/b.cpp");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/a.cpp");
    QCOMPARE(pSession.macroIndex.value(QStringLiteral("SPEED"))->value, "100");
    expectLines(normalizedTokens(tokens_pSession, dir), QStringList({
                 "#include <DIR>/a.cpp:-1",
                 "#define USE_FAST",
                 "#include <DIR>/config.h:-1",
                 "",
                 "#define SPEED 100",
                 "",
                 "",
                 "",
                 "#include <DIR>/a.cpp:1",
                 "int speed_a = 100;"}));
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/b.cpp");
    // config.h's conditions reference the environment macro USE_FAST, so
    // it is environment-sensitive and re-scanned at b.cpp's include
    // point (it was once replayed from the defines recorded under
    // a.cpp's environment).
    expectLines(normalizedTokens(tokens_pSession, dir), QStringList({
                 "#include <DIR>/b.cpp:-1",
                 "#undef USE_FAST",
                 "#include <DIR>/config.h:-1",
                 "",
                 "",
                 "",
                 "#define SPEED 1",
                 "",
                 "#include <DIR>/b.cpp:1",
                 "int speed_b = 1;"}));
    QCOMPARE(pSession.macroIndex.value(QStringLiteral("SPEED"))->value, "1");
}

void TestCppPreprocessorInclude::test_replay_env_independent()
{
    // config2.h's condition only depends on hard defines (stable for the
    // whole session), so replaying it is always correct.
    QString dir = scenarioPath("replay");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(dir);
    p.addProjectFile(dir + "/a2.cpp");
    p.addProjectFile(dir + "/b2.cpp");
    p.addHardDefineByLine("#define __cplusplus 202002L");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/a2.cpp");
    QCOMPARE(pSession.macroIndex.value(QStringLiteral("CPP17_OK"))->value, "1");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/b2.cpp");
    QCOMPARE(pSession.macroIndex.value(QStringLiteral("CPP17_OK"))->value, "1");
    expectLines(normalizedTokens(tokens_pSession, dir), QStringList({
                 "#include <DIR>/b2.cpp:-1",
                 "",
                 "int v2b = 1;"}));
}

void TestCppPreprocessorInclude::test_replay_config_macro_stable()
{
    // The libstdc++ pattern: config3.h's condition references CFG_V,
    // a macro provided by another header (cfg_provider.h). As long as
    // the includers see the same macro state, config3.h is replayed
    // (NOT re-scanned at every include point); only an includer that
    // actually changes the state forces a re-scan.
    QString dir = scenarioPath("replay");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(dir);
    p.addProjectFile(dir + "/a4.cpp");
    p.addProjectFile(dir + "/b4.cpp");
    p.addProjectFile(dir + "/b5.cpp");
    // a4.cpp: config3.h is scanned with CFG_V=1
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/a4.cpp");
    expectLines(normalizedTokens(tokens_pSession, dir), QStringList({
                 "#include <DIR>/a4.cpp:-1",
                 "#include <DIR>/cfg_provider.h:-1",
                 "#define CFG_V 1",
                 "#include <DIR>/a4.cpp:0",
                 "#include <DIR>/config3.h:-1",
                 "",
                 "#define CFG_OUT 1",
                 "",
                 "",
                 "",
                 "#include <DIR>/a4.cpp:1",
                 "int va = 1;"}));
    // b4.cpp: same macro state -> replayed, no re-scan
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/b4.cpp");
    expectLines(normalizedTokens(tokens_pSession, dir), QStringList({
                 "#include <DIR>/b4.cpp:-1",
                 "",
                 "",
                 "int vb = 1;"}));
    // b5.cpp: defines CFG_V differently -> state mismatch -> re-scan
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/b5.cpp");
    expectLines(normalizedTokens(tokens_pSession, dir), QStringList({
                 "#include <DIR>/b5.cpp:-1",
                 "#define CFG_V 2",
                 "#include <DIR>/config3.h:-1",
                 "",
                 "",
                 "",
                 "#define CFG_OUT 0",
                 "",
                 "#include <DIR>/b5.cpp:1",
                 "int vb5 = 0;"}));
}

void TestCppPreprocessorInclude::test_replay_event_counts()
{
    QString dir = scenarioPath("replay");
    QString config = dir + "/config3.h";
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(dir);
    p.addProjectFile(dir + "/a4.cpp");
    p.addProjectFile(dir + "/b4.cpp");
    p.addProjectFile(dir + "/b5.cpp");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/a4.cpp");
    CppPreprocessor::EventCounts counts = p.eventCounts(config);
    QCOMPARE(counts.scan, 1);
    QCOMPARE(counts.replay, 0);
    QCOMPARE(counts.invalidate, 0);

    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/b4.cpp");
    counts = p.eventCounts(config);
    QCOMPARE(counts.scan, 1);
    QCOMPARE(counts.replay, 1);
    QCOMPARE(counts.invalidate, 0);

    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/b5.cpp");
    counts = p.eventCounts(config);
    QCOMPARE(counts.scan, 2);
    QCOMPARE(counts.replay, 1);
    QCOMPARE(counts.invalidate, 1);
}

void TestCppPreprocessorInclude::test_replay_miss_reasons_are_observable()
{
    QString dir = scenarioPath("boundary_replay");
    QString includeDir = dir + "/include";
    {
        CppPreprocessor p;
        CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
        p.addIncludePath(includeDir);
        tokens_pSession = runPreprocessTokens(p, pSession, dir + "/macro_one.cpp");
        tokens_pSession = runPreprocessTokens(p, pSession, dir + "/macro_two.cpp");
        QCOMPARE(p.eventCounts(includeDir + "/macro_config.h").scan, 2);
        QCOMPARE(p.eventCounts(includeDir + "/macro_config.h").invalidate, 1);
    }
    {
        CppPreprocessor p;
        CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
        p.addIncludePath(includeDir);
        tokens_pSession = runPreprocessTokens(p, pSession, dir + "/order_ab.cpp");
        tokens_pSession = runPreprocessTokens(p, pSession, dir + "/order_ba.cpp");
        QCOMPARE(p.eventCounts(includeDir + "/plain_a.h").scan, 2);
        QCOMPARE(p.eventCounts(includeDir + "/plain_b.h").scan, 2);
    }
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QString header = tmp.filePath("h.h");
        QString main = tmp.filePath("main.cpp");
        QFile headerFile(header);
        QVERIFY(headerFile.open(QIODevice::WriteOnly));
        headerFile.write("int v1;\n");
        headerFile.close();
        QFile mainFile(main);
        QVERIFY(mainFile.open(QIODevice::WriteOnly));
        mainFile.write("#include \"h.h\"\n");
        mainFile.close();
        CppPreprocessor p;
        CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
        p.addIncludePath(tmp.path());
        p.addProjectFile(main);
        tokens_pSession = runPreprocessTokens(p, pSession, main);
        QVERIFY(headerFile.open(QIODevice::WriteOnly | QIODevice::Truncate));
        headerFile.write("int version_two;\n");
        headerFile.close();
        tokens_pSession = runPreprocessTokens(p, pSession, main);
        QCOMPARE(p.eventCounts(header).scan, 2);
        QCOMPARE(p.eventCounts(header).invalidate, 1);
    }
}

void TestCppPreprocessorInclude::test_metadata_only_open_is_not_counted_as_scan()
{
    QString dir = scenarioPath("boundary_replay");
    QString header = dir + "/include/plain_a.h";
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(dir + "/include");
    p.addProjectFile(dir + "/order_ab.cpp");
    p.setScanOptions(false, true);
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/order_ab.cpp");
    QCOMPARE(p.eventCounts(header).scan, 0);
}

void TestCppPreprocessorInclude::test_replay_same_user_macros()
{
    QString dir = scenarioPath("boundary_replay");
    QString includeDir = dir + "/include";
    QString header = includeDir + "/macro_config.h";
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(includeDir);
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/macro_one.cpp");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/macro_same.cpp");
    CppPreprocessor::EventCounts counts = p.eventCounts(header);
    QCOMPARE(counts.scan, 1);
    QCOMPARE(counts.replay, 1);
    const PreprocessorTest::TokenSnapshot expandedMACRO_RESULT = expandMacrosInSession(pSession, "MACRO_RESULT");
    QCOMPARE(expandedMACRO_RESULT.size(), 1);
    QCOMPARE(expandedMACRO_RESULT.first().kind, CppTokenizer::TokenKind::IntegerLiteral);
    QCOMPARE(expandedMACRO_RESULT.first().text, QStringLiteral("1"));
}

void TestCppPreprocessorInclude::test_user_macro_change_forces_rescan()
{
    QString dir = scenarioPath("boundary_replay");
    QString includeDir = dir + "/include";
    QString header = includeDir + "/macro_config.h";
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(includeDir);
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/macro_one.cpp");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/macro_two.cpp");
    CppPreprocessor::EventCounts counts = p.eventCounts(header);
    QCOMPARE(counts.scan, 2);
    QCOMPARE(counts.replay, 0);
    QCOMPARE(counts.invalidate, 1);
    QVERIFY(hasTokens(normalizedTokens(tokens_pSession, dir), {"int", "macro_result", "=", "2", ";"}));
}

void TestCppPreprocessorInclude::test_replayed_entries_extend_prefix()
{
    QString dir = scenarioPath("boundary_replay");
    QString includeDir = dir + "/include";
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(includeDir);
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/order_ab.cpp");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/order_ab.cpp");
    for (const char *name : {"plain_a.h", "plain_b.h"}) {
        CppPreprocessor::EventCounts counts = p.eventCounts(includeDir + "/" + name);
        QCOMPARE(counts.scan, 1);
        QCOMPARE(counts.replay, 1);
    }
}

void TestCppPreprocessorInclude::test_include_order_change_forces_rescan()
{
    QString dir = scenarioPath("boundary_replay");
    QString includeDir = dir + "/include";
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(includeDir);
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/order_ab.cpp");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/order_ba.cpp");
    for (const char *name : {"plain_a.h", "plain_b.h"}) {
        CppPreprocessor::EventCounts counts = p.eventCounts(includeDir + "/" + name);
        QCOMPARE(counts.scan, 2);
        QCOMPARE(counts.replay, 0);
        QCOMPARE(counts.invalidate, 1);
    }
}

void TestCppPreprocessorInclude::test_invalidated_prefix_entry_invalidates_suffix_record()
{
    QString dir = scenarioPath("boundary_replay");
    QString includeDir = dir + "/include";
    QString root = dir + "/order_ab.cpp";
    QString first = includeDir + "/plain_a.h";
    QString second = includeDir + "/plain_b.h";
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(includeDir);
    tokens_pSession = runPreprocessTokens(p, pSession, root);

    p.invalidateFileAndDependents(pSession, first);
    QCOMPARE(p.eventCounts(first).invalidate, 1);
    QCOMPARE(p.eventCounts(second).invalidate, 1);
    QVERIFY(!p.hasReplayRecord(second));

    tokens_pSession = runPreprocessTokens(p, pSession, root);
    QCOMPARE(p.eventCounts(first).scan, 2);
    QCOMPARE(p.eventCounts(second).scan, 2);
    QCOMPARE(p.eventCounts(first).replay, 0);
    QCOMPARE(p.eventCounts(second).replay, 0);
    QCOMPARE(p.eventCounts(second).invalidate, 1);
    QVERIFY(hasTokens(tokens_pSession, {"int", "plain_a", ";"}));
    QVERIFY(hasTokens(tokens_pSession, {"int", "plain_b", ";"}));
}

void TestCppPreprocessorInclude::test_guarded_noop_then_first_boundary_entry()
{
    QString dir = scenarioPath("boundary_replay");
    QString includeDir = dir + "/include";
    QString header = includeDir + "/guarded.h";
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(includeDir);
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/guard_first.cpp");
    QCOMPARE(p.eventCounts(header).scan, 1);
    QCOMPARE(p.eventCounts(header).skip, 1);
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/guard_second.cpp");
    QCOMPARE(p.eventCounts(header).scan, 2);
    QCOMPARE(p.eventCounts(header).replay, 0);
}

void TestCppPreprocessorInclude::test_user_to_user_include_has_no_boundary_record()
{
    QString dir = scenarioPath("basic_include");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addProjectFile(dir + "/main.cpp");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/main.cpp");
    QString header = dir + "/a.h";
    QVERIFY(p.hasReplayRecord(header));
    QCOMPARE(p.boundaryAncestor(pSession, header, 0), QString());
}

void TestCppPreprocessorInclude::test_system_subtree_belongs_to_boundary_ancestor()
{
    QString dir = scenarioPath("boundary_replay");
    QString includeDir = dir + "/include";
    QString container = includeDir + "/guard_container.h";
    QString guarded = includeDir + "/guarded.h";
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(includeDir);
    p.addProjectFile(dir + "/guard_first.cpp");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/guard_first.cpp");
    QCOMPARE(p.boundaryAncestor(pSession, guarded, 0), container);
    QVERIFY(p.findFileInfo(guarded));
    QVERIFY(!p.hasReplayRecord(guarded));
    QVERIFY(p.findFileInfo(container)->includes().contains(guarded));
    QVERIFY(p.replayRecordForTest(container));
}

void TestCppPreprocessorInclude::test_file_info_and_replay_record_partition()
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
    QString main = tmp.filePath("main.cpp");
    QString root = tmp.filePath("root.h");
    QString inner = tmp.filePath("inner.h");
    QVERIFY(writeLines(main, {"#define USER_MODE 7", "#include \"root.h\""}));
    QVERIFY(writeLines(root, {"#define ROOT_VALUE 1", "#include \"inner.h\""}));
    QVERIFY(writeLines(inner, {"#define INNER_VALUE 2", "#undef ROOT_VALUE"}));

    CppPreprocessor p;

    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(tmp.path());
    p.addProjectFile(main);
    tokens_pSession = runPreprocessTokens(p, pSession, main);

    PParsedFileInfo mainInfo = p.findFileInfo(main);
    PParsedFileInfo rootInfo = p.findFileInfo(root);
    PParsedFileInfo innerInfo = p.findFileInfo(inner);
    QVERIFY(mainInfo && rootInfo && innerInfo);
    QCOMPARE(mainInfo->directIncludes(), QStringList{root});
    QCOMPARE(rootInfo->directIncludes(), QStringList{inner});
    QVERIFY(innerInfo->directIncludes().isEmpty());
    QVERIFY(mainInfo->includes().contains(root));
    QVERIFY(mainInfo->includes().contains(inner));
    QVERIFY(rootInfo->includes().contains(inner));
    QVERIFY(!rootInfo->includes().contains(root));
    QVERIFY(innerInfo->includes().isEmpty());
    QVERIFY(rootInfo->fileSize() > 0);
    QVERIFY(innerInfo->fileSize() > 0);
    QVERIFY(rootInfo->lastModified().isValid());
    QVERIFY(!innerInfo->includeProtected());

    PReplayRecord rootReplay = p.replayRecordForTest(root);
    QVERIFY(rootReplay);
    QVERIFY(!p.replayRecordForTest(inner));
    PReplayOccurrence rootOccurrence = rootReplay->occurrence(0);
    QVERIFY(rootOccurrence);
    QVERIFY(rootOccurrence->hasReplayCondition());
    QVERIFY(rootOccurrence->userMacros().contains("USER_MODE"));
    QVERIFY(rootOccurrence->boundaryPrefix().isEmpty());
    QVERIFY(!rootOccurrence->defines()->contains("ROOT_VALUE"));
    QVERIFY(rootOccurrence->defines()->contains("INNER_VALUE"));
    QVERIFY(rootOccurrence->undefines()->contains("ROOT_VALUE"));

    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(p.eventCounts(root).scan, 1);
    QCOMPARE(p.eventCounts(root).replay, 1);
    QCOMPARE(p.eventCounts(inner).scan, 1);
    const PreprocessorTest::TokenSnapshot expandedINNER_VALUE = expandMacrosInSession(pSession, "INNER_VALUE");
    QCOMPARE(expandedINNER_VALUE.size(), 1);
    QCOMPARE(expandedINNER_VALUE.first().kind, CppTokenizer::TokenKind::IntegerLiteral);
    QCOMPARE(expandedINNER_VALUE.first().text, QStringLiteral("2"));
    QVERIFY(!pSession.macroIndex.contains(QStringLiteral("ROOT_VALUE")));
}

void TestCppPreprocessorInclude::test_nonproject_include_path_file_is_inside_boundary()
{
    QString dir = scenarioPath("boundary_replay");
    QString includeDir = dir + "/include";
    QString header = includeDir + "/plain_a.h";
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(includeDir);
    p.addProjectFile(dir + "/order_ab.cpp");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/order_ab.cpp");
    QCOMPARE(p.boundaryAncestor(pSession, header, 0), header);
}

void TestCppPreprocessorInclude::test_system_header_root_is_boundary_entry()
{
    QString dir = scenarioPath("boundary_replay");
    QString header = dir + "/include/plain_a.h";
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(dir + "/include");
    tokens_pSession = runPreprocessTokens(p, pSession, header);
    QVERIFY(p.hasReplayRecord(header));
    QCOMPARE(p.boundaryAncestor(pSession, header, 0), header);
}

void TestCppPreprocessorInclude::test_guard_must_cover_whole_file()
{
    QString dir = scenarioPath("boundary_replay");
    QString includeDir = dir + "/include";
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(includeDir);
    p.addProjectFile(dir + "/partial_guard.cpp");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/partial_guard.cpp");
    QCOMPARE(countTokens(tokens_pSession, {"int", "guarded_part", ";"}), 1);
    QCOMPARE(countTokens(tokens_pSession, {"int", "unguarded_part", ";"}), 2);
}

void TestCppPreprocessorInclude::test_pragma_once_different_environments()
{
    QString dir = scenarioPath("boundary_replay");
    QString includeDir = dir + "/include";
    QString header = includeDir + "/pragma_env.h";
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(includeDir);
    p.addProjectFile(dir + "/pragma_a.cpp");
    p.addProjectFile(dir + "/pragma_b.cpp");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/pragma_a.cpp");
    QVERIFY(hasTokens(tokens_pSession, {"int", "pragma_int", ";"}));

    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/pragma_b.cpp");
    QVERIFY(hasTokens(tokens_pSession, {"int", "pragma_long", ";"}));
    QCOMPARE(p.eventCounts(header).scan, 2);
}

void TestCppPreprocessorInclude::test_user_macro_undefined_state_forces_rescan()
{
    QString dir = scenarioPath("boundary_replay");
    QString includeDir = dir + "/include";
    QString header = includeDir + "/macro_config.h";
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(includeDir);
    p.addProjectFile(dir + "/macro_one.cpp");
    p.addProjectFile(dir + "/macro_none.cpp");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/macro_one.cpp");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/macro_none.cpp");
    QCOMPARE(p.eventCounts(header).scan, 2);
    QVERIFY(hasTokens(tokens_pSession, {"int", "macro_result", "=", "0", ";"}));
}

void TestCppPreprocessorInclude::test_user_function_macro_signature_forces_rescan()
{
    QString dir = scenarioPath("boundary_replay");
    QString includeDir = dir + "/include";
    QString header = includeDir + "/plain_a.h";
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(includeDir);
    p.addProjectFile(dir + "/function_a.cpp");
    p.addProjectFile(dir + "/function_b.cpp");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/function_a.cpp");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/function_b.cpp");
    QCOMPARE(p.eventCounts(header).scan, 2);
}

void TestCppPreprocessorInclude::test_hard_define_change_resets_parser()
{
    QString dir = scenarioPath("boundary_replay");
    QString includeDir = dir + "/include";
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(includeDir);
    p.addProjectFile(dir + "/macro_none.cpp");
    p.addHardDefineByLine("#define MODE 1");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/macro_none.cpp");
    QVERIFY(hasTokens(tokens_pSession, {"int", "macro_result", "=", "1", ";"}));

    p.resetForReuse();
    p.addIncludePath(includeDir);
    p.addProjectFile(dir + "/macro_none.cpp");
    p.addHardDefineByLine("#define MODE 2");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/macro_none.cpp");
    QVERIFY(hasTokens(tokens_pSession, {"int", "macro_result", "=", "2", ";"}));
}

void TestCppPreprocessorInclude::test_header_internal_define_undef_replays()
{
    QString dir = scenarioPath("boundary_replay");
    QString includeDir = dir + "/include";
    QString header = includeDir + "/internal_define.h";
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(includeDir);
    p.addProjectFile(dir + "/internal_a.cpp");
    p.addProjectFile(dir + "/internal_b.cpp");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/internal_a.cpp");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/internal_b.cpp");
    QCOMPARE(p.eventCounts(header).scan, 1);
    QCOMPARE(p.eventCounts(header).replay, 1);
    const PreprocessorTest::TokenSnapshot expandedINTERNAL_OUT = expandMacrosInSession(pSession, "INTERNAL_OUT");
    QCOMPARE(expandedINTERNAL_OUT.size(), 1);
    QCOMPARE(expandedINTERNAL_OUT.first().kind, CppTokenizer::TokenKind::IntegerLiteral);
    QCOMPARE(expandedINTERNAL_OUT.first().text, QStringLiteral("1"));
}

void TestCppPreprocessorInclude::test_indirect_user_header_macro_change_forces_rescan()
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
    QString provider = tmp.filePath("provider.h");
    QString main = tmp.filePath("main.cpp");
    QString config = tmp.filePath("macro_config.h");
    QVERIFY(writeFile(provider, {"#define MODE 1"}));
    QVERIFY(writeFile(config, {"#ifdef MODE", "#define OUT MODE", "#else",
                               "#define OUT 0", "#endif", "int result = OUT;"}));
    QVERIFY(writeFile(main, {"#include \"provider.h\"", "#include \"macro_config.h\""}));

    CppPreprocessor p;

    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(tmp.path());
    p.addProjectFile(main);
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QVERIFY(hasTokens(tokens_pSession, {"int", "result", "=", "1", ";"}));

    QVERIFY(writeFile(provider, {"#define MODE 2"}));
    p.invalidateFileAndDependents(pSession, provider);
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QVERIFY(hasTokens(tokens_pSession, {"int", "result", "=", "2", ";"}));
    QCOMPARE(p.eventCounts(config).scan, 2);
}

void TestCppPreprocessorInclude::test_system_internal_include_does_not_extend_prefix()
{
    QString dir = scenarioPath("boundary_replay");
    QString includeDir = dir + "/include";
    QString container = includeDir + "/guard_container.h";
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(includeDir);
    p.addProjectFile(dir + "/guard_first.cpp");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/guard_first.cpp");
    QCOMPARE(pSession.boundaryPrefix, QStringList{container});
}

void TestCppPreprocessorInclude::test_system_to_user_include_is_diagnosed()
{
    QString dir = scenarioPath("boundary_replay");
    QString includeDir = dir + "/include";
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(includeDir);
    p.addProjectFile(dir + "/reverse.cpp");
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(
                "Boundary-inside file includes a boundary-outside file:.*"));
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/reverse.cpp");
    QVERIFY(hasTokens(tokens_pSession, {"int", "reverse_user", ";"}));
}

void TestCppPreprocessorInclude::test_touch_conservatively_invalidates()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString header = tmp.filePath("touch.h");
    QString main = tmp.filePath("main.cpp");
    QFile headerFile(header);
    QVERIFY(headerFile.open(QIODevice::WriteOnly));
    headerFile.write("int touched;\n");
    headerFile.close();
    QFile mainFile(main);
    QVERIFY(mainFile.open(QIODevice::WriteOnly));
    mainFile.write("#include \"touch.h\"\n");
    mainFile.close();

    CppPreprocessor p;

    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(tmp.path());
    p.addProjectFile(main);
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QDateTime newTime = QFileInfo(header).lastModified().addSecs(2);
    QVERIFY(headerFile.open(QIODevice::ReadWrite));
    QVERIFY(headerFile.setFileTime(newTime, QFileDevice::FileModificationTime));
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(p.eventCounts(header).scan, 2);
    QVERIFY(hasTokens(tokens_pSession, {"int", "touched", ";"}));
}

void TestCppPreprocessorInclude::test_editor_change_invalidates_without_disk_change()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString header = tmp.filePath("callback.h");
    QString main = tmp.filePath("main.cpp");
    QFile file(header);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();
    file.setFileName(main);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("#include \"callback.h\"\n");
    file.close();

    int version = 1;
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(tmp.path());
    p.addProjectFile(main);
    p.setOnGetFileStream([&](const QString &name, QStringList &out, int &streamVersion) {
        if (name != header)
            return false;
        out = QStringList{QString("int callback_v%1;").arg(version)};
        streamVersion = version;
        return true;
    }, [&](const QString &name) {
        return name == header ? version : 0;
    });
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QVERIFY(hasTokens(tokens_pSession, {"int", "callback_v1", ";"}));

    version = 2;
    p.invalidateFileAndDependents(pSession, header);
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QVERIFY(hasTokens(tokens_pSession, {"int", "callback_v2", ";"}));
    QCOMPARE(p.eventCounts(header).scan, 2);
}

void TestCppPreprocessorInclude::test_depth_cap_without_repeated_file()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    auto writeFile = [](const QString &path, const QString &text) {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return false;
        file.write(text.toUtf8());
        file.close();
        return true;
    };
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeFile(main, "#include \"f0.h\"\n"));
    for (int i = 0; i < 60; i++) {
        QString text = i == 59 ? "int last;\n"
                               : QString("#include \"f%1.h\"\n").arg(i + 1);
        QVERIFY(writeFile(tmp.filePath(QString("f%1.h").arg(i)), text));
    }

    CppPreprocessor p;

    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(tmp.path());
    p.addProjectFile(main);
    p.setMaxIncludeNestingDepth(40);
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(p.eventCounts(tmp.filePath("f39.h")).scan, 0);
    QVERIFY(p.eventCounts(tmp.filePath("f38.h")).scan > 0);
}

void TestCppPreprocessorInclude::test_active_include_stack_is_not_invalidated_mid_scan()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString child = tmp.filePath("child.h");
    QString main = tmp.filePath("main.cpp");
    QFile childFile(child);
    QVERIFY(childFile.open(QIODevice::WriteOnly));
    childFile.close();
    QFile mainFile(main);
    QVERIFY(mainFile.open(QIODevice::WriteOnly));
    mainFile.write("int root_value;\n#include \"child.h\"\n");
    mainFile.close();

    CppPreprocessor p;

    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(tmp.path());
    p.addProjectFile(main);
    bool triggered = false;
    p.setOnGetFileStream([&](const QString &name, QStringList &out, int &) {
        if (name != child)
            return false;
        if (!triggered) {
            triggered = true;
            p.invalidateFileAndDependents(pSession, main);
        }
        out = QStringList{"int child_value;"};
        return true;
    }, [](const QString &) { return 1; });
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QVERIFY(hasTokens(tokens_pSession, {"int", "root_value", ";"}));
    QVERIFY(hasTokens(tokens_pSession, {"int", "child_value", ";"}));
    QVERIFY(p.findFileInfo(main));

    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QVERIFY(hasTokens(tokens_pSession, {"int", "root_value", ";"}));
    QCOMPARE(p.eventCounts(main).scan, 2);
    QCOMPARE(p.eventCounts(child).scan, 1);
    QCOMPARE(p.eventCounts(child).replay, 1);
    QVERIFY(p.findFileInfo(child));
}

void TestCppPreprocessorInclude::test_stack_reentry_uses_current_environment()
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
    QString a = tmp.filePath("a.h");
    QString b = tmp.filePath("b.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeFile(a, {"#ifdef MODE", "int a_mode;", "#else",
                          "int a_default;", "#endif", "#include \"b.h\""}));
    QVERIFY(writeFile(b, {"#undef MODE", "#include \"a.h\""}));
    QVERIFY(writeFile(main, {"#define MODE 1", "#include \"a.h\""}));

    CppPreprocessor p;

    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(tmp.path());
    p.addProjectFile(main);
    p.setMaxIncludeNestingDepth(10);
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(countTokens(tokens_pSession, {"int", "a_mode", ";"}), 1);
    QVERIFY(countTokens(tokens_pSession, {"int", "a_default", ";"}) > 0);
}

void TestCppPreprocessorInclude::test_user_to_system_creates_boundary_record()
{
    QString dir = scenarioPath("boundary_replay");
    QString includeDir = dir + "/include";
    QString header = includeDir + "/plain_a.h";
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(includeDir);
    p.addProjectFile(dir + "/order_ab.cpp");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/order_ab.cpp");
    QVERIFY(p.hasReplayRecord(header));
    QCOMPARE(p.boundaryAncestor(pSession, header, 0), header);
    QCOMPARE(pSession.boundaryPrefix.first(), header);
}

void TestCppPreprocessorInclude::test_protected_include_cycle_stops()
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
    QString a = tmp.filePath("a.h");
    QString b = tmp.filePath("b.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeFile(a, {"#ifndef A_H", "#define A_H", "#include \"b.h\"",
                          "int in_a;", "#endif"}));
    QVERIFY(writeFile(b, {"#pragma once", "#include \"a.h\"", "int in_b;"}));
    QVERIFY(writeFile(main, {"#include \"a.h\""}));

    CppPreprocessor p;

    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(tmp.path());
    p.addProjectFile(main);
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(countTokens(tokens_pSession, {"int", "in_a", ";"}), 1);
    QCOMPARE(countTokens(tokens_pSession, {"int", "in_b", ";"}), 1);
    QCOMPARE(p.eventCounts(a).scan, 1);
    PParsedFileInfo aInfo = p.findFileInfo(a);
    QVERIFY(aInfo);
    QVERIFY(aInfo->isLineInActiveBranch(3));
}

void TestCppPreprocessorInclude::test_replayed_subtree_marks_pragma_once_file_processed()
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
    QString outer = tmp.filePath("outer.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeFile(inner, {"#pragma once", "int inner_value;"}));
    QVERIFY(writeFile(outer, {"#include \"inner.h\"", "int outer_value;"}));
    QVERIFY(writeFile(main, {"#include \"outer.h\"", "#include \"inner.h\""}));

    CppPreprocessor p;

    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(tmp.path());
    p.addProjectFile(main);
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(p.eventCounts(outer).scan, 1);
    QCOMPARE(p.eventCounts(inner).scan, 1);
    QCOMPARE(p.eventCounts(inner).skip, 1);

    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(p.eventCounts(outer).scan, 1);
    QCOMPARE(p.eventCounts(outer).replay, 1);
    QCOMPARE(p.eventCounts(inner).scan, 1);
    QCOMPARE(p.eventCounts(inner).skip, 2);
    QCOMPARE(pSession.boundaryPrefix, QStringList{outer});
    QCOMPARE(countTokens(tokens_pSession, {"int", "inner_value", ";"}), 0);
}

void TestCppPreprocessorInclude::test_repeated_unprotected_boundary_replay_data()
{
    QTest::addColumn<bool>("indirect");
    QTest::newRow("direct") << false;
    QTest::newRow("indirect") << true;
}

void TestCppPreprocessorInclude::test_repeated_unprotected_boundary_replay()
{
    QFETCH(bool, indirect);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString header = tmp.filePath("repeat.h");
    QString main = tmp.filePath("main.cpp");
    writeRepeatedHeader(header);
    if (indirect) {
        QString firstParent = tmp.filePath("b.h");
        QString secondParent = tmp.filePath("c.h");
        QVERIFY(writeScenarioFile(firstParent, {"#include <repeat.h>"}));
        QVERIFY(writeScenarioFile(secondParent, {"#include <repeat.h>"}));
        QVERIFY(writeScenarioFile(main, {"#include \"b.h\"", "#include \"c.h\""}));
    } else {
        QVERIFY(writeScenarioFile(main, {"#include <repeat.h>", "#include <repeat.h>"}));
    }

    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(tmp.path());
    p.addProjectFile(main);
    if (indirect) {
        p.addProjectFile(tmp.filePath("b.h"));
        p.addProjectFile(tmp.filePath("c.h"));
    }
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(countTokens(tokens_pSession, {"int", "first_occurrence", ";"}), 1);
    QCOMPARE(countTokens(tokens_pSession, {"int", "second_occurrence", ";"}), 1);
    QVERIFY(!pSession.macroIndex.contains(QStringLiteral("REPEAT_ACTIVE")));
    QCOMPARE(p.eventCounts(header).scan, 2);

    PReplayRecord record = p.findReplayRecord(header);
    QVERIFY(record);
    QCOMPARE(record->occurrenceCount(), 2);
    PReplayOccurrence first = record->occurrence(0);
    PReplayOccurrence second = record->occurrence(1);
    QVERIFY(first && second);
    QCOMPARE(first->boundaryPrefix(), QStringList());
    QCOMPARE(second->boundaryPrefix(), QStringList({header}));
    QVERIFY(first->defines()->contains("REPEAT_ACTIVE"));
    QVERIFY(!first->undefines()->contains("REPEAT_ACTIVE"));
    QVERIFY(!second->defines()->contains("REPEAT_ACTIVE"));
    QVERIFY(second->undefines()->contains("REPEAT_ACTIVE"));

    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(p.eventCounts(header).scan, 2);
    QCOMPARE(p.eventCounts(header).replay, 2);
    QCOMPARE(p.eventCounts(header).invalidate, 0);
    QCOMPARE(p.findReplayRecord(header), record);
    QCOMPARE(record->occurrenceCount(), 2);
    QCOMPARE(countTokens(tokens_pSession, {"int", "first_occurrence", ";"}), 0);
    QCOMPARE(countTokens(tokens_pSession, {"int", "second_occurrence", ";"}), 0);
    QVERIFY(!pSession.macroIndex.contains(QStringLiteral("REPEAT_ACTIVE")));
}

void TestCppPreprocessorInclude::test_repeated_unprotected_boundary_keeps_occurrence_includes()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString first = tmp.filePath("first.h");
    QString second = tmp.filePath("second.h");
    QString header = tmp.filePath("repeat.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeScenarioFile(first, {"#define FIRST_VALUE 1", "int first_value;"}));
    QVERIFY(writeScenarioFile(second, {"#define SECOND_VALUE 1", "int second_value;"}));
    QVERIFY(writeScenarioFile(header, {
        "#ifdef REPEAT_ACTIVE",
        "#include <second.h>",
        "#undef REPEAT_ACTIVE",
        "#else",
        "#include <first.h>",
        "#define REPEAT_ACTIVE 1",
        "#endif"
    }));
    QVERIFY(writeScenarioFile(main, {"#include <repeat.h>", "#include <repeat.h>"}));

    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(tmp.path());
    p.addProjectFile(main);
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(countTokens(tokens_pSession, {"int", "first_value", ";"}), 1);
    QCOMPARE(countTokens(tokens_pSession, {"int", "second_value", ";"}), 1);

    PReplayRecord record = p.findReplayRecord(header);
    QVERIFY(record);
    QCOMPARE(record->occurrenceCount(), 2);
    QCOMPARE(record->occurrence(0)->includes(), QSet<QString>{first});
    QCOMPARE(record->occurrence(1)->includes(), QSet<QString>{second});
    QVERIFY(record->occurrence(0)->defines()->contains("FIRST_VALUE"));
    QVERIFY(!record->occurrence(0)->defines()->contains("SECOND_VALUE"));
    QVERIFY(record->occurrence(1)->defines()->contains("SECOND_VALUE"));
    QVERIFY(!record->occurrence(1)->defines()->contains("FIRST_VALUE"));

    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(p.eventCounts(header).scan, 2);
    QCOMPARE(p.eventCounts(header).replay, 2);
    QCOMPARE(p.eventCounts(header).invalidate, 0);
    QCOMPARE(p.findReplayRecord(header), record);
    QCOMPARE(record->occurrence(0)->includes(), QSet<QString>{first});
    QCOMPARE(record->occurrence(1)->includes(), QSet<QString>{second});

    p.invalidateFileAndDependents(pSession, second);
    QVERIFY(!p.hasReplayRecord(header));
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(p.eventCounts(header).scan, 4);
    QCOMPARE(countTokens(tokens_pSession, {"int", "first_value", ";"}), 1);
    QCOMPARE(countTokens(tokens_pSession, {"int", "second_value", ";"}), 1);
}

void TestCppPreprocessorInclude::test_new_boundary_record_builds_each_occurrence_without_restart()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString existing = tmp.filePath("existing.h");
    QString added = tmp.filePath("added.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeScenarioFile(existing, {"#define EXISTING_VALUE 1"}));
    QVERIFY(writeScenarioFile(added, {"int added_value;"}));
    QVERIFY(writeScenarioFile(main, {"#include <existing.h>"}));

    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(tmp.path());
    p.addProjectFile(main);
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    PReplayRecord existingRecord = p.findReplayRecord(existing);
    QVERIFY(existingRecord);
    QCOMPARE(existingRecord->occurrenceCount(), 1);

    QVERIFY(writeScenarioFile(main, {
        "#include <existing.h>", "#include <added.h>", "#include <added.h>"
    }));
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(p.eventCounts(existing).scan, 1);
    QCOMPARE(p.eventCounts(existing).replay, 1);
    QCOMPARE(p.eventCounts(existing).invalidate, 0);
    QCOMPARE(p.eventCounts(added).scan, 2);
    QCOMPARE(p.eventCounts(added).replay, 0);
    QCOMPARE(p.findReplayRecord(existing), existingRecord);
    PReplayRecord addedRecord = p.findReplayRecord(added);
    QVERIFY(addedRecord);
    QCOMPARE(addedRecord->occurrenceCount(), 2);
    QCOMPARE(countTokens(tokens_pSession, {"int", "added_value", ";"}), 2);
}

void TestCppPreprocessorInclude::test_replay_mismatch_restarts_once()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString header = tmp.filePath("repeat.h");
    QString main = tmp.filePath("main.cpp");
    writeRepeatedHeader(header);
    QVERIFY(writeScenarioFile(main, {"#include <repeat.h>", "#include <repeat.h>"}));

    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(tmp.path());
    p.addProjectFile(main);
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(p.eventCounts(header).scan, 2);

    QVERIFY(writeScenarioFile(main, {
        "#define EXTERNAL_VALUE 1", "#include <repeat.h>", "#include <repeat.h>"
    }));
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(p.eventCounts(header).scan, 4);
    QCOMPARE(p.eventCounts(header).replay, 0);
    QCOMPARE(p.eventCounts(header).invalidate, 1);
    QCOMPARE(countTokens(tokens_pSession, {"int", "first_occurrence", ";"}), 1);
    QCOMPARE(countTokens(tokens_pSession, {"int", "second_occurrence", ";"}), 1);
    QVERIFY(!pSession.macroIndex.contains(QStringLiteral("REPEAT_ACTIVE")));

    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(p.eventCounts(header).scan, 4);
    QCOMPARE(p.eventCounts(header).replay, 2);
    QCOMPARE(p.eventCounts(header).invalidate, 1);
    QCOMPARE(p.findReplayRecord(header)->occurrenceCount(), 2);
}

void TestCppPreprocessorInclude::test_removed_occurrence_restarts_once()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString header = tmp.filePath("repeat.h");
    QString main = tmp.filePath("main.cpp");
    writeRepeatedHeader(header);
    QVERIFY(writeScenarioFile(main, {"#include <repeat.h>", "#include <repeat.h>"}));

    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(tmp.path());
    p.addProjectFile(main);
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(p.eventCounts(header).scan, 2);

    QVERIFY(writeScenarioFile(main, {"#include <repeat.h>"}));
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(p.eventCounts(header).scan, 3);
    QCOMPARE(p.eventCounts(header).replay, 1);
    QCOMPARE(p.eventCounts(header).invalidate, 1);
    QCOMPARE(countTokens(tokens_pSession, {"int", "first_occurrence", ";"}), 1);
    QCOMPARE(countTokens(tokens_pSession, {"int", "second_occurrence", ";"}), 0);
    QCOMPARE(p.findReplayRecord(header)->occurrenceCount(), 1);

    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(p.eventCounts(header).scan, 3);
    QCOMPARE(p.eventCounts(header).replay, 2);
    QCOMPARE(p.eventCounts(header).invalidate, 1);
}

void TestCppPreprocessorInclude::test_protected_repeat_ignores_later_environment()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString header = tmp.filePath("protected.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeScenarioFile(header, {
        "#pragma once",
        "#ifdef MODE",
        "int protected_mode;",
        "#else",
        "int protected_default;",
        "#endif"
    }));
    QVERIFY(writeScenarioFile(main, {
        "#include <protected.h>",
        "#define MODE 1",
        "#include <protected.h>"
    }));

    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(tmp.path());
    p.addProjectFile(main);
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(countTokens(tokens_pSession, {"int", "protected_default", ";"}), 1);
    QCOMPARE(countTokens(tokens_pSession, {"int", "protected_mode", ";"}), 0);
    QCOMPARE(p.eventCounts(header).scan, 1);
    QCOMPARE(p.eventCounts(header).skip, 1);
    PReplayRecord record = p.findReplayRecord(header);
    QVERIFY(record);
    QCOMPARE(record->occurrenceCount(), 1);

    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QCOMPARE(p.eventCounts(header).scan, 1);
    QCOMPARE(p.eventCounts(header).replay, 1);
    QCOMPARE(p.eventCounts(header).skip, 2);
    QCOMPARE(p.eventCounts(header).invalidate, 0);
    QCOMPARE(p.findReplayRecord(header), record);
    QCOMPARE(record->occurrenceCount(), 1);
}

void TestCppPreprocessorInclude::test_replay_unguarded_cross_reparse()
{
    QString dir = scenarioPath("replay");
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(dir);
    p.addProjectFile(dir + "/a3.cpp");
    p.addProjectFile(dir + "/b3.cpp");
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/a3.cpp");
    expectLines(normalizedTokens(tokens_pSession, dir), QStringList({
                 "#include <DIR>/a3.cpp:-1",
                 "#include <DIR>/ung.h:-1",
                 "int ung;",
                 "#define UNG_V 1",
                 "#include <DIR>/a3.cpp:0",
                 "int a3;"}));
    tokens_pSession = runPreprocessTokens(p, pSession, dir + "/b3.cpp");
    expectLines(normalizedTokens(tokens_pSession, dir), QStringList({
                 "#include <DIR>/b3.cpp:-1",
                 "",
                 "int b3;"}));
    // the replayed define is available
    QVERIFY(pSession.macroIndex.contains(QStringLiteral("UNG_V")));
}

void TestCppPreprocessorInclude::test_subtree_mtime_invalidates_matching_prefix()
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
    QString outer = tmp.filePath("outer.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeFile(inner, {"int inner_v1;"}));
    QVERIFY(writeFile(outer, {"#include \"inner.h\"", "int outer;"}));
    QVERIFY(writeFile(main, {"#include \"outer.h\""}));

    CppPreprocessor p;

    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(tmp.path());
    p.addProjectFile(main);
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QVERIFY(hasTokens(tokens_pSession, {"int", "inner_v1", ";"}));

    QTest::qWait(500);
    QVERIFY(writeFile(inner, {"int inner_v2;"}));
    tokens_pSession = runPreprocessTokens(p, pSession, main);
    QVERIFY(hasTokens(tokens_pSession, {"int", "inner_v2", ";"}));
    QCOMPARE(p.eventCounts(outer).invalidate, 1);
}

void TestCppPreprocessorInclude::test_replay_external_modification()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    auto writeFile = [](const QString& path, const QStringList& lines) {
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly|QIODevice::Truncate))
            return false;
        f.write(lines.join("\n").toUtf8());
        f.close();
        return true;
    };
    QVERIFY(writeFile(tmp.filePath("h.h"), {"#define V 1", "int v1;"}));
    QVERIFY(writeFile(tmp.filePath("a.cpp"), {"#include \"h.h\"", "int a;"}));
    QVERIFY(writeFile(tmp.filePath("b.cpp"), {"#include \"h.h\"", "int b;"}));
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    PreprocessorTest::TokenSnapshot tokens_pSession;
    p.addIncludePath(tmp.path());
    p.addProjectFile(tmp.filePath("a.cpp"));
    p.addProjectFile(tmp.filePath("b.cpp"));
    tokens_pSession = runPreprocessTokens(p, pSession, tmp.filePath("a.cpp"));
    QCOMPARE(pSession.macroIndex.value(QStringLiteral("V"))->value, "1");
    QVERIFY(writeFile(tmp.filePath("h.h"),
                    {"#define V 2", "int v2;", "int v2b;"}));
    tokens_pSession = runPreprocessTokens(p, pSession, tmp.filePath("b.cpp"));
    // The mtime change invalidates the recorded scan of h.h and forces a re-scan.
    QCOMPARE(pSession.macroIndex.value(QStringLiteral("V"))->value, "2");
    const PreprocessorTest::TokenSnapshot bResult = normalizedTokens(tokens_pSession, tmp.path());
    expectLines(bResult, QStringList({
                 "#include <DIR>/b.cpp:-1",
                 "#include <DIR>/h.h:-1",
                 "#define V 2",
                 "int v2;",
                 "int v2b;",
                 "#include <DIR>/b.cpp:0",
                 "int b;"}));
}

void TestCppPreprocessorInclude::test_replay_into_fresh_session()
{
    const QString dir = scenarioPath("boundary_replay");
    const QString includeDir = dir + "/include";
    const QString header = includeDir + "/internal_define.h";
    CppPreprocessor p;
    p.addIncludePath(includeDir);
    p.addProjectFile(dir + "/internal_a.cpp");
    p.addProjectFile(dir + "/internal_b.cpp");

    {
        CppPreprocessor::Session firstSession;
    PreprocessorTest::TokenSnapshot tokens_firstSession;
        tokens_firstSession = runPreprocessTokens(p, firstSession, dir + "/internal_a.cpp");
        QVERIFY(firstSession.macroIndex.contains(QStringLiteral("INTERNAL_OUT")));
    } // first session and all of its state destroyed before the replay

    CppPreprocessor::Session secondSession;
    PreprocessorTest::TokenSnapshot tokens_secondSession;
    tokens_secondSession = runPreprocessTokens(p, secondSession, dir + "/internal_b.cpp");
    QCOMPARE(p.eventCounts(header).scan, 1);
    QCOMPARE(p.eventCounts(header).replay, 1);
    PDefine restored = secondSession.macroIndex.value(QStringLiteral("INTERNAL_OUT"));
    QVERIFY(restored);
    QCOMPARE(restored->value, QStringLiteral("1"));
    QCOMPARE(countTokens(tokens_secondSession, {"int", "replayed", "=", "1", ";"}), 1);
}
