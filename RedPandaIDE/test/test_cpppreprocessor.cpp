#include "test_cpppreprocessor.h"
#include "preprocessor_snapshot.h"
#include "src/parser/cpppreprocessor.h"
#include "src/parser/preprocessedtoken.h"
#include "src/parser/macroengine.h"
#include "src/parser/sourcetokencursor.h"
#include "src/parser/conditionevaluator.h"
#include "qt_utils/utils.h"
#include <QTest>

namespace {
void expectResultSnapshot(const PreprocessorTest::PreprocessSnapshot &actual,
                          const QStringList &expectedLines)
{
    PreprocessorTest::expectPreprocessLines(actual, expectedLines);
}


void expectExpandedTokens(const PreprocessorTest::TokenSnapshot &actual, const QString &expectedExpr)
{
    TokenTextArena pool;
    const QStringList lines{expectedExpr};
    SourceTokenCursor cursor(pool, lines, QString());
    QVector<PreprocessedToken> expectedTokens;
    while (const PreprocessedToken *t = cursor.nextToken())
        expectedTokens.append(*t);
    const PreprocessorTest::TokenSnapshot expected = PreprocessorTest::snapshotFromTokens(expectedTokens).tokens;
    QCOMPARE(actual.size(), expected.size());
    for (int i = 0; i < actual.size(); ++i) {
        QCOMPARE(actual.at(i).kind, expected.at(i).kind);
        QCOMPARE(actual.at(i).text, expected.at(i).text);
    }
}

}

PreprocessorTest::TokenSnapshot TestCppPreprocessor::expandMacros(CppPreprocessor &p, const QString &text)
{
    CppPreprocessor::Session s;
    for (const PDefine &d : p.hardDefines())
        s.macroIndex.insert(d->name, d);
    TokenTextArena pool;
    const QStringList lines{text};
    SourceTokenCursor cursor(pool, lines, QString());
    QVector<PreprocessedToken> input;
    while (const PreprocessedToken *t = cursor.nextToken())
        input.append(*t);
    MacroEngine engine(pool, [&s](QStringView name) -> PDefine {
        return s.macroIndex.value(name, PDefine());
    });
    engine.setCompilerType(p.parsingOptions().compilerType);
    return PreprocessorTest::snapshotFromTokens(engine.expandTokens(std::move(input))).tokens;
}

bool TestCppPreprocessor::evalCondition(CppPreprocessor &p, const QString &expr)
{
    CppPreprocessor::Session s;
    for (const PDefine &d : p.hardDefines())
        s.macroIndex.insert(d->name, d);
    TokenTextArena pool;
    const QStringList lines{expr};
    SourceTokenCursor cursor(pool, lines, QString());
    QVector<PreprocessedToken> input;
    while (const PreprocessedToken *t = cursor.nextToken())
        input.append(*t);
    MacroEngine engine(pool, [&s](QStringView name) -> PDefine {
        return s.macroIndex.value(name, PDefine());
    });
    engine.setCompilerType(p.parsingOptions().compilerType);
    ConditionTokenCursor condCursor(engine, input);
    ConditionEvaluator ev(condCursor);
    qlonglong value = 0;
    return ev.evaluate(value) && ev.atEnd() && value != 0;
}

TestCppPreprocessor::TestCppPreprocessor(QObject *parent):
    QObject{parent}
{

}

void TestCppPreprocessor::test_macro_replace_1()
{
    CppPreprocessor preprocessor;
    CppPreprocessor::Session preprocessorSession;
    QFileInfo info("resources/preprocessor-macros-1.cpp");
    const bool batch_ok = preprocessor.preprocess(preprocessorSession, info.absoluteFilePath());
    QVERIFY(batch_ok);
    QStringList expectedLines;
    for (const QString &line : readFileToLines("resources/preprocessor-macros-1-result.cpp")) {
        if (!line.startsWith("#include"))
            expectedLines.append(line);
    }
    expectedLines.prepend(QStringLiteral("#include ") + info.absoluteFilePath() + QStringLiteral(":-1"));
    QVERIFY(!expectedLines.isEmpty());
    expectResultSnapshot(PreprocessorTest::snapshotFromTokens(preprocessorSession.tokens), expectedLines);
}

void TestCppPreprocessor::test_macro_replace_2()
{
    CppPreprocessor preprocessor;
    preprocessor.addHardDefineByLine("#define EMPTY");
    preprocessor.addHardDefineByLine("#define SCAN(x)     x");
    preprocessor.addHardDefineByLine("#define EXAMPLE_()  EXAMPLE");
    preprocessor.addHardDefineByLine("#define EXAMPLE(n)  EXAMPLE_ EMPTY()(n-1) (n)");
    expectExpandedTokens(expandMacros(preprocessor, "EXAMPLE(5)"), "EXAMPLE_ ()(5-1) (5)");
    expectExpandedTokens(expandMacros(preprocessor, "SCAN(EXAMPLE(5))"), "EXAMPLE_ ()(5-1-1) (5-1) (5)");
}

void TestCppPreprocessor::test_macro_replace_3()
{
    CppPreprocessor preprocessor;
    preprocessor.addHardDefineByLine("#define TEST 123");
    expectExpandedTokens(expandMacros(preprocessor, "ttt TEST TEST"), "ttt 123 123");
}

void TestCppPreprocessor::test_macro_replace_4()
{
    CppPreprocessor preprocessor;
    preprocessor.addHardDefineByLine("#define N TEST");
    preprocessor.addHardDefineByLine("#define TEST N");
    expectExpandedTokens(expandMacros(preprocessor, "ttt TEST TEST"), "ttt TEST TEST");
    expectExpandedTokens(expandMacros(preprocessor, "ttt N N"), "ttt N N");
}

void TestCppPreprocessor::test_macro_replace_5()
{
    CppPreprocessor preprocessor;
    preprocessor.addHardDefineByLine("#define NNN 123");
    preprocessor.addHardDefineByLine("#define TEST NNN");
    expectExpandedTokens(expandMacros(preprocessor, "ttt TEST TEST"), "ttt 123 123");
}

void TestCppPreprocessor::test_macro_replace_6()
{
    CppPreprocessor preprocessor;
    CppPreprocessor::Session preprocessorSession;
    QFileInfo info("resources/preprocessor-macros-2.cpp");
    const bool batch_ok = preprocessor.preprocess(preprocessorSession, info.absoluteFilePath());
    QVERIFY(batch_ok);
    QStringList expectedLines;
    for (const QString &line : readFileToLines("resources/preprocessor-macros-2-result.cpp")) {
        if (!line.startsWith("#include"))
            expectedLines.append(line);
    }
    expectedLines.prepend(QStringLiteral("#include ") + info.absoluteFilePath() + QStringLiteral(":-1"));
    QVERIFY(!expectedLines.isEmpty());
    expectResultSnapshot(PreprocessorTest::snapshotFromTokens(preprocessorSession.tokens), expectedLines);
}

void TestCppPreprocessor::test_macro_replace_7()
{
    CppPreprocessor preprocessor;
    CppPreprocessor::Session preprocessorSession;
    QFileInfo info("resources/preprocessor-macros-3.cpp");
    const bool batch_ok = preprocessor.preprocess(preprocessorSession, info.absoluteFilePath());
    QVERIFY(batch_ok);
    QStringList expectedLines;
    for (const QString &line : readFileToLines("resources/preprocessor-macros-3-result.cpp")) {
        if (!line.startsWith("#include"))
            expectedLines.append(line);
    }
    expectedLines.prepend(QStringLiteral("#include ") + info.absoluteFilePath() + QStringLiteral(":-1"));
    QVERIFY(!expectedLines.isEmpty());
    expectResultSnapshot(PreprocessorTest::snapshotFromTokens(preprocessorSession.tokens), expectedLines);
}

void TestCppPreprocessor::test_macro_replace_8()
{
    CppPreprocessor preprocessor;
    CppPreprocessor::Session preprocessorSession;
    QFileInfo info("resources/preprocessor-macros-4.cpp");
    const bool batch_ok = preprocessor.preprocess(preprocessorSession, info.absoluteFilePath());
    QVERIFY(batch_ok);
    QStringList expectedLines;
    for (const QString &line : readFileToLines("resources/preprocessor-macros-4-result.cpp")) {
        if (!line.startsWith("#include"))
            expectedLines.append(line);
    }
    expectedLines.prepend(QStringLiteral("#include ") + info.absoluteFilePath() + QStringLiteral(":-1"));
    QVERIFY(!expectedLines.isEmpty());
    expectResultSnapshot(PreprocessorTest::snapshotFromTokens(preprocessorSession.tokens), expectedLines);
}

void TestCppPreprocessor::test_replace_macros_in_constant_expression_1()
{
    CppPreprocessor preprocessor;
    preprocessor.addHardDefineByLine("#define __cplusplus 201703L");
    preprocessor.addHardDefineByLine("#define __has_builtin(x) 0");
    preprocessor.addHardDefineByLine("#define __GNUC__ 15");
    preprocessor.addHardDefineByLine("#define __GNUC_MINOR__ 3");
    preprocessor.addHardDefineByLine("#define __MINGW_GNUC_PREREQ(major, minor) (__GNUC__ > (major) || (__GNUC__ == (major) && __GNUC_MINOR__ >= (minor)))");
    QVERIFY(evalCondition(preprocessor, "__cplusplus == 201703L"));
    QVERIFY(!evalCondition(preprocessor, "__cplusplus > 201703L"));
    QVERIFY(evalCondition(preprocessor, "defined(__cplusplus)"));
    QVERIFY(evalCondition(preprocessor, "defined __cplusplus"));
    QVERIFY(evalCondition(preprocessor, "defined(__has_builtin)"));
    QVERIFY(evalCondition(preprocessor, "defined(__has_include)"));
    QVERIFY(!evalCondition(preprocessor, "defined(__has_feature)"));
    QVERIFY(!evalCondition(preprocessor, "defined(__building_module)"));
    QVERIFY(!evalCondition(preprocessor, "defined(__cplus)"));
    QVERIFY(!evalCondition(preprocessor, "defined __cplus"));
    QVERIFY(!evalCondition(preprocessor, "__has_builtin(__builtin_is_constant_evaluated)"));
    QVERIFY(!evalCondition(preprocessor, "__has_builtin(__is_trivially_destructible)"));
    QVERIFY(evalCondition(preprocessor, "__has_builtin(__is_aggregate)"));
    QVERIFY(evalCondition(preprocessor, "__has_builtin(__has_unique_object_representations)"));
    QVERIFY(evalCondition(preprocessor, "__has_builtin(__builtin_launder)"));
    for (const char *typeBuiltin : {
             "__add_lvalue_reference", "__add_rvalue_reference", "__add_pointer",
             "__remove_extent", "__remove_reference", "__remove_cv", "__remove_cvref",
             "__remove_pointer", "__remove_all_extents"}) {
        QVERIFY(evalCondition(preprocessor, QString("__has_builtin(%1)").arg(typeBuiltin)));
    }
    for (const char *valueBuiltin : {
             "__is_pointer", "__is_reference", "__is_const", "__is_volatile",
             "__is_function", "__is_object", "__is_convertible", "__decay", "__array_rank",
             "__is_member_pointer", "__is_member_object_pointer", "__is_member_function_pointer",
             "__type_pack_element", "__is_final"}) {
        QVERIFY(evalCondition(preprocessor, QString("__has_builtin(%1)").arg(valueBuiltin)));
    }
    CppPreprocessor wrapped;
    wrapped.addHardDefineByLine("#define __GNUC__ 15");
    wrapped.addHardDefineByLine("#define _GLIBCXX_HAS_BUILTIN(B) __has_builtin(B)");
    QVERIFY(evalCondition(wrapped, "_GLIBCXX_HAS_BUILTIN(__is_aggregate)"));
    preprocessor.addHardDefineByLine("#define __clang__ 1");
    QVERIFY(evalCondition(preprocessor, "defined(__has_feature)"));
    QVERIFY(evalCondition(preprocessor, "defined(__building_module)"));
    QVERIFY(evalCondition(preprocessor,
                "!defined(offsetof) || (__has_feature(modules) && !__building_module(_Builtin_stddef))"));
    QVERIFY(evalCondition(preprocessor, "__has_builtin(__is_trivially_destructible)"));
    QVERIFY(evalCondition(preprocessor, "__has_builtin(__add_lvalue_reference)"));
    QVERIFY(evalCondition(preprocessor, "__has_builtin(__is_final)"));
    QVERIFY(!evalCondition(preprocessor, "__has_builtin(__unknown_builtin)"));
}

void TestCppPreprocessor::test_evaluate_constant_expression_1()
{
    CppPreprocessor preprocessor;
    QCOMPARE(evalCondition(preprocessor, "0(0)"),false);
    QCOMPARE(evalCondition(preprocessor, "1 && !1 && !0    && !0"),false);
    QCOMPARE(evalCondition(preprocessor, "1&& (8* 4) <= 32"), true);
    QCOMPARE(evalCondition(preprocessor, "1&& (8* 4) == 32"), true);
    QCOMPARE(evalCondition(preprocessor, "0 || 1"), true);
    QCOMPARE(evalCondition(preprocessor, "1 || 0"), true);
    QCOMPARE(evalCondition(preprocessor, "1 || 1"), true);
    QCOMPARE(evalCondition(preprocessor, "0 || 0"), false);
    QCOMPARE(evalCondition(preprocessor, "(0 || 1) && 1"), true);
    QCOMPARE(evalCondition(preprocessor, "(1 || 0) && 1"), true);
    QCOMPARE(evalCondition(preprocessor, "(1 || 1) && 1"), true);
    QCOMPARE(evalCondition(preprocessor, "(0 || 0) && 1"), false);
    QCOMPARE(evalCondition(preprocessor, "1 && (0 || 1)"), true);
    QCOMPARE(evalCondition(preprocessor, "1 && (1 || 0)"), true);
    QCOMPARE(evalCondition(preprocessor, "1 && (1 || 1)"), true);
    QCOMPARE(evalCondition(preprocessor, "1 && (0 || 0)"), false);
    QCOMPARE(evalCondition(preprocessor, "0 && 1"), false);
    QCOMPARE(evalCondition(preprocessor, "1 && 0"), false);
    QCOMPARE(evalCondition(preprocessor, "1 && 1"), true);
    QCOMPARE(evalCondition(preprocessor, "0 && 0"), false);
    QCOMPARE(evalCondition(preprocessor, "(0 && 1) || 0"), false);
    QCOMPARE(evalCondition(preprocessor, "(1 && 0) || 0"), false);
    QCOMPARE(evalCondition(preprocessor, "(1 && 1) || 0"), true);
    QCOMPARE(evalCondition(preprocessor, "(0 && 0) || 0"), false);
    QCOMPARE(evalCondition(preprocessor, "0 || (0 && 1)"), false);
    QCOMPARE(evalCondition(preprocessor, "0 || (1 && 0)"), false);
    QCOMPARE(evalCondition(preprocessor, "0 || (1 && 1)"), true);
    QCOMPARE(evalCondition(preprocessor, "0 || (0 && 0)"), false);
    QCOMPARE(evalCondition(preprocessor, "!0"), true);
    QCOMPARE(evalCondition(preprocessor, "!1"), false);
    QCOMPARE(evalCondition(preprocessor, "8*4 == 32"), true);
    QCOMPARE(evalCondition(preprocessor, "8*4 >= 32"), true);
    QCOMPARE(evalCondition(preprocessor, "8*4 <= 32"), true);
    QCOMPARE(evalCondition(preprocessor, "8*4 < 32"), false);
    QCOMPARE(evalCondition(preprocessor, "8*4 > 32"), false);
    QCOMPARE(evalCondition(preprocessor, "8*4 != 32"), false);
    QCOMPARE(evalCondition(preprocessor, "0x10 > 15"), true);
    QCOMPARE(evalCondition(preprocessor, "0x10 == 16"), true);
    QCOMPARE(evalCondition(preprocessor, "0x10 < 17"), true);
    QCOMPARE(evalCondition(preprocessor, "0x10L == 16"), true);
    QCOMPARE(evalCondition(preprocessor, "0x10UL == 16"), true);
    QCOMPARE(evalCondition(preprocessor, "0x10LL == 16"), true);
    QCOMPARE(evalCondition(preprocessor, "0x10ULL == 16"), true);
    QCOMPARE(evalCondition(preprocessor, "010 > 7"), true);
    QCOMPARE(evalCondition(preprocessor, "010 == 8"), true);
    QCOMPARE(evalCondition(preprocessor, "010 < 9"), true);
    QCOMPARE(evalCondition(preprocessor, "010L == 8"), true);
    QCOMPARE(evalCondition(preprocessor, "010UL == 8"), true);
    QCOMPARE(evalCondition(preprocessor, "010LL == 8"), true);
    QCOMPARE(evalCondition(preprocessor, "010ULL == 8"), true);
    QCOMPARE(evalCondition(preprocessor, "(15> (14) || (15== (14) && 3>= (15)))"), true);
    QCOMPARE(evalCondition(preprocessor, "(0 > 3 || (0 == 3 && 0 >= 1)) &&     !1  "), false);
    QCOMPARE(evalCondition(preprocessor, "1?0:1"), false);
    QCOMPARE(evalCondition(preprocessor, "0?0:1"), true);
    QCOMPARE(evalCondition(preprocessor, "1?1:0"), true);
    QCOMPARE(evalCondition(preprocessor, "0?1:0"), false);
    QCOMPARE(evalCondition(preprocessor, "0 && 1 || 1"), true);
    QCOMPARE(evalCondition(preprocessor, "0 && (1 || 1) || 1"), true);
    QCOMPARE(evalCondition(preprocessor, "0 && 1 && 1 || 1"), true);
    QCOMPARE(evalCondition(preprocessor, "1 || 0 && 0"), true);
    QCOMPARE(evalCondition(preprocessor, "0 ? 0 : 1 ? 0 : 1"), false);
    QCOMPARE(evalCondition(preprocessor, "1 ? 1 : 0 ? 0 : 1"), true);

}

void TestCppPreprocessor::test_evaluate_constant_expression_2()
{
    CppPreprocessor preprocessor;
    preprocessor.addHardDefineByLine("#define __cplusplus 202002L");
    preprocessor.addHardDefineByLine("#define __has_builtin(x) 0");
    preprocessor.addHardDefineByLine("#define __GNUC__ 15");
    preprocessor.addHardDefineByLine("#define __GNUC_MINOR__ 3");
    preprocessor.addHardDefineByLine("#define __MINGW_GNUC_PREREQ(major, minor) (__GNUC__ > (major) || (__GNUC__ == (major) && __GNUC_MINOR__ >= (minor)))");
    QCOMPARE(evalCondition(preprocessor, "__MINGW_GNUC_PREREQ(14,15)"), true);
    QCOMPARE(evalCondition(preprocessor, "__MINGW_GNUC_PREREQ(15,2)"), true);
    QCOMPARE(evalCondition(preprocessor, "__MINGW_GNUC_PREREQ(15,3)"), true);
    QCOMPARE(evalCondition(preprocessor, "__MINGW_GNUC_PREREQ(15,4)"), false);
    QCOMPARE(evalCondition(preprocessor, "__MINGW_GNUC_PREREQ(16,0)"), false);
}

void TestCppPreprocessor::test_compare_cpp_version()
{
    CppPreprocessor preprocessor;
    preprocessor.resetForReuse();
    preprocessor.addHardDefineByLine("#define __cplusplus 199711L");
    QCOMPARE(evalCondition(preprocessor, "defined(__cplusplus)"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 201103L"), false);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 201402L"), false);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 201703L"), false);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 202002L"), false);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus > 202002L"), false);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus > 202302L"), false);

    preprocessor.resetForReuse();
    preprocessor.addHardDefineByLine("#define __cplusplus 201103L");
    QCOMPARE(evalCondition(preprocessor, "defined(__cplusplus)"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 201103L"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 201402L"), false);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 201703L"), false);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 202002L"), false);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus > 202002L"), false);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus > 202302L"), false);

    preprocessor.resetForReuse();
    preprocessor.addHardDefineByLine("#define __cplusplus 201402L");
    QCOMPARE(evalCondition(preprocessor, "defined(__cplusplus)"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 201103L"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 201402L"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 201703L"), false);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 202002L"), false);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus > 202002L"), false);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus > 202302L"), false);

    preprocessor.resetForReuse();
    preprocessor.addHardDefineByLine("#define __cplusplus 201703L");
    QCOMPARE(evalCondition(preprocessor, "defined(__cplusplus)"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 201103L"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 201402L"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 201703L"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 202002L"), false);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus > 202002L"), false);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus > 202302L"), false);


    preprocessor.resetForReuse();
    preprocessor.addHardDefineByLine("#define __cplusplus 202002L");
    QCOMPARE(evalCondition(preprocessor, "defined(__cplusplus)"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 201103L"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 201402L"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 201703L"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 202002L"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus > 202002L"), false);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus > 202302L"), false);

    preprocessor.resetForReuse();
    preprocessor.addHardDefineByLine("#define __cplusplus 202302L");
    QCOMPARE(evalCondition(preprocessor, "defined(__cplusplus)"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 201103L"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 201402L"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 201703L"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 202002L"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus > 202002L"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus > 202302L"), false);

    preprocessor.resetForReuse();
    preprocessor.addHardDefineByLine("#define __cplusplus 202400L");
    QCOMPARE(evalCondition(preprocessor, "defined(__cplusplus)"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 201103L"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 201402L"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 201703L"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus >= 202002L"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus > 202002L"), true);
    QCOMPARE(evalCondition(preprocessor, "__cplusplus > 202302L"), true);

}

void TestCppPreprocessor::test_cpp_version_value()
{
    CppPreprocessor preprocessor;
    for (int version : {199711, 201103, 201402, 201703, 202002, 202302, 202400}) {
        preprocessor.resetForReuse();
        QCOMPARE(preprocessor.parsingOptions().cppVersion, CppVersion::Cpp17);
        preprocessor.addHardDefineByLine(QString("#define __cplusplus %1L").arg(version));
        QCOMPARE(preprocessor.parsingOptions().cppVersion, version);
    }
}

void TestCppPreprocessor::test_c_version_value()
{
    CppPreprocessor preprocessor;
    for (int version : {199901, 201112, 201710, 202311, 202400}) {
        preprocessor.resetForReuse();
        QCOMPARE(preprocessor.parsingOptions().cVersion, CVersion::Unknown);
        preprocessor.addHardDefineByLine(QString("#define __STDC_VERSION__ %1L").arg(version));
        QCOMPARE(preprocessor.parsingOptions().cVersion, version);
    }
}

void TestCppPreprocessor::test_parsing_options()
{
    CppParsingOptions options;
    QVERIFY(options.isCPlusPlus());
    QVERIFY(!options.isC());
    QVERIFY(options.supportsCppStandard(CppVersion::Cpp11));
    QVERIFY(options.supportsCppStandard(CppVersion::Cpp17));
    QVERIFY(!options.supportsCppStandard(CppVersion::Cpp20));
    QVERIFY(!options.supportsCStandard(199901));
    QCOMPARE(options.compilerType, CppCompilerType::GCC);

    options.language = ParserLanguage::C;
    options.cVersion = CVersion::C11;
    options.cppVersion = CppVersion::Cpp23;
    QVERIFY(options.isC());
    QVERIFY(!options.isCPlusPlus());
    QVERIFY(options.supportsCStandard(CVersion::C99));
    QVERIFY(options.supportsCStandard(CVersion::C11));
    QVERIFY(!options.supportsCStandard(CVersion::C17));
    QVERIFY(!options.supportsCppStandard(CppVersion::Cpp11));

    options.language = ParserLanguage::None;
    QVERIFY(!options.isC());
    QVERIFY(!options.isCPlusPlus());
    QVERIFY(!options.supportsCStandard(CVersion::C99));
    QVERIFY(!options.supportsCppStandard(CppVersion::Cpp11));
#ifdef ENABLE_SDCC
    options.language = ParserLanguage::SDCC;
    QVERIFY(options.isC());
    QVERIFY(options.supportsCStandard(CVersion::C11));
#endif

    CppPreprocessor preprocessor;
    preprocessor.setLanguage(ParserLanguage::C);
    preprocessor.addHardDefineByLine("#define __STDC_VERSION__ 201710L");
    preprocessor.addHardDefineByLine("#define __cplusplus 202002L");
    preprocessor.addHardDefineByLine("#define __clang__ 1");
    options = preprocessor.parsingOptions();
    QCOMPARE(options.language, ParserLanguage::C);
    QCOMPARE(options.compilerType, CppCompilerType::Clang);
    QCOMPARE(options.cVersion, CVersion::C17);
    QCOMPARE(options.cppVersion, CppVersion::Cpp20);
    QVERIFY(options.supportsCStandard(CVersion::C17));
    QVERIFY(!options.supportsCppStandard(CppVersion::Cpp20));

    preprocessor.resetForReuse();
    options = preprocessor.parsingOptions();
    QCOMPARE(options.language, ParserLanguage::C);
    QCOMPARE(options.compilerType, CppCompilerType::GCC);
    QCOMPARE(options.cVersion, CVersion::Unknown);
    QCOMPARE(options.cppVersion, CppVersion::Cpp17);
}


PreprocessorTest::PreprocessSnapshot TestCppPreprocessor::preprocessContent(
        CppPreprocessor &p, CppPreprocessor::Session &session, const QStringList &lines)
{
    p.setOnGetFileStream([&lines](const QString&, QStringList& out, int &){
        out = lines;
        return true;
    }, [](const QString &) { return 1; });
    const bool batch_ok = p.preprocess(session, "/virtual/main.cpp");
    return batch_ok ? PreprocessorTest::snapshotFromTokens(session.tokens)
                 : PreprocessorTest::PreprocessSnapshot();
}

void TestCppPreprocessor::test_backslash_in_directive_name()
{
    // Line splicing happens before directive parsing, so even the directive
    // name may be split across lines.
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    expectResultSnapshot(preprocessContent(p, pSession, {"#def\\", "ine X 1", "X"}),
             QStringList({
                 "#include /virtual/main.cpp:-1",
                 "#define X 1",
                 "",
                 "1"}));
    QCOMPARE(pSession.macroIndex.value(QStringLiteral("X"))->value, "1");
}

void TestCppPreprocessor::test_backslash_in_string()
{
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    expectResultSnapshot(preprocessContent(p, pSession, {"const char* s = \"ab\\", "c\";"}),
             QStringList({
                 "#include /virtual/main.cpp:-1",
                 "const char* s = \"abc\";",
                 ""}));
}

void TestCppPreprocessor::test_backslash_result_line_alignment()
{
    // Spliced-away lines become empty lines so that result lines stay
    // aligned with the physical source lines.
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    QStringList src{"int a;\\", "int b;", "int c;"};
    const PreprocessorTest::PreprocessSnapshot result = preprocessContent(p, pSession, src);
    expectResultSnapshot(result, QStringList({
                 "#include /virtual/main.cpp:-1",
                 "int a;int b;",
                 "",
                 "int c;"}));
    QCOMPARE(PreprocessorTest::codeTokenTexts(result.tokens),
             QStringList({"int", "a", ";", "int", "b", ";", "int", "c", ";"}));
}

void TestCppPreprocessor::test_macro_not_expanded_in_string()
{
    CppPreprocessor p;
    p.addHardDefineByLine("#define X 1");
    expectExpandedTokens(expandMacros(p, "const char* s = \"X\";"), "const char* s = \"X\";");
    expectExpandedTokens(expandMacros(p, "char c = 'X';"), "char c = 'X';");
    expectExpandedTokens(expandMacros(p, "int a = X;"), "int a = 1;");
}

void TestCppPreprocessor::test_raw_string_pipeline_canary()
{
    // Regression canary: comments after a raw string were once not
    // stripped, and expandMacros (which knows strings but not comments)
    // then expanded macro names inside the surviving comment.
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    p.addHardDefineByLine("#define X 1");
    expectResultSnapshot(preprocessContent(p, pSession, {
                 "const char* s = R\"(raw)\"; // X",
                 "int a = X;"}),
             QStringList({
                 "#include /virtual/main.cpp:-1",
                 "const char* s = R\"(raw)\"; ",
                 "int a = 1;"}));
}

void TestCppPreprocessor::test_raw_string_macro_not_expanded()
{
    // Macro names inside a raw string are not expanded - including
    // delimited raw strings with embedded quotes (which once fooled the
    // regular-string tracking in expandMacros).
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    p.addHardDefineByLine("#define X 1");
    expectResultSnapshot(preprocessContent(p, pSession, {
                 "const char* s = R\"delim(a \"X\" b)delim\";"}),
             QStringList({
                 "#include /virtual/main.cpp:-1",
                 "const char* s = R\"delim(a \"X\" b)delim\";"}));
}

void TestCppPreprocessor::test_stringize_with_spaces()
{
    // Stringize collapses each whitespace sequence to one space and trims ends (C standard).
    // become a single space).
    CppPreprocessor p;
    p.addHardDefineByLine("#define S(x) #x");
    expectExpandedTokens(expandMacros(p, "S(a  b)"), "\"a b\"");
}

void TestCppPreprocessor::test_stringize_escaping()
{
    // The stringize operator escapes backslashes and quotes in the
    // argument's spelling. An unterminated quote in the argument list is
    // ill-formed input (real compilers reject it); the macro is then
    // deliberately left unexpanded.
    CppPreprocessor p;
    p.addHardDefineByLine("#define S(x) #x");
    expectExpandedTokens(expandMacros(p, "S(a\"b)"), "S(a\"b)");
    expectExpandedTokens(expandMacros(p, "S(a\\b)"), "\"a\\\\b\"");
    expectExpandedTokens(expandMacros(p, "S(\"q\")"), "\"\\\"q\\\"\"");
}

void TestCppPreprocessor::test_token_paste_edges_rejected_like_gcc()
{
    // GCC rejects #define bodies with ## at either end, leaves prior definitions
    // intact, and does not expand uses of the rejected macro. Code token lists below
    // match GCC 15.3 -E output.
    {
        CppPreprocessor p;
        CppPreprocessor::Session session;
        const PreprocessorTest::PreprocessSnapshot snap = preprocessContent(p, session, {
            "#define P(a) ##a", "#define Q(a) a##",
            "int x = P(1);", "int y = Q(2);"
        });
        QCOMPARE(PreprocessorTest::codeTokenTexts(snap.tokens),
                 QStringList({"int", "x", "=", "P", "(", "1", ")", ";",
                              "int", "y", "=", "Q", "(", "2", ")", ";"}));
        QVERIFY(!session.macroIndex.contains(QStringLiteral("P")));
        QVERIFY(!session.macroIndex.contains(QStringLiteral("Q")));
    }
    {
        CppPreprocessor p;
        CppPreprocessor::Session session;
        const PreprocessorTest::PreprocessSnapshot snap = preprocessContent(p, session, {
            "#define A ##x", "#define B y##", "A B"
        });
        QCOMPARE(PreprocessorTest::codeTokenTexts(snap.tokens),
                 QStringList({"A", "B"}));
        QVERIFY(!session.macroIndex.contains(QStringLiteral("A")));
        QVERIFY(!session.macroIndex.contains(QStringLiteral("B")));
    }
    {
        CppPreprocessor p;
        CppPreprocessor::Session session;
        const PreprocessorTest::PreprocessSnapshot snap = preprocessContent(p, session, {
            "#define P 5", "#define P(a) ##a", "P P(1);"
        });
        QCOMPARE(PreprocessorTest::codeTokenTexts(snap.tokens),
                 QStringList({"5", "5", "(", "1", ")", ";"}));
        const PDefine prev = session.macroIndex.value(QStringLiteral("P"));
        QVERIFY(prev != nullptr);
        QVERIFY(prev->args.isEmpty());
        QCOMPARE(prev->value, QStringLiteral("5"));
    }
    {
        CppPreprocessor p;
        CppPreprocessor::Session session;
        const PreprocessorTest::PreprocessSnapshot snap = preprocessContent(p, session, {
            "#define CAT(a,b) a##b", "CAT(x,y)"
        });
        QCOMPARE(PreprocessorTest::codeTokenTexts(snap.tokens),
                 QStringList({"xy"}));
    }
}
void TestCppPreprocessor::test_token_paste_chain()
{
    // Consecutive '##' operators chain the arguments together.
    CppPreprocessor p;
    p.addHardDefineByLine("#define CAT3(a,b,c) a##b##c");
    expectExpandedTokens(expandMacros(p, "CAT3(x,y,z)"), "xyz");
}

void TestCppPreprocessor::test_named_args_with_varargs()
{
    // Named parameters and __VA_ARGS__ can be mixed.
    CppPreprocessor p;
    p.addHardDefineByLine("#define LOG(fmt, ...) printf(fmt, __VA_ARGS__)");
    expectExpandedTokens(expandMacros(p, "LOG(\"%d\", 1)"), "printf(\"%d\", 1)");
}

void TestCppPreprocessor::test_args_comma_in_parens()
{
    // Commas inside parentheses do not split macro arguments.
    CppPreprocessor p;
    p.addHardDefineByLine("#define F(a,b) a+b");
    expectExpandedTokens(expandMacros(p, "F((1,2),3)"), "(1,2)+3");
}

void TestCppPreprocessor::test_args_comma_in_braces_and_brackets()
{
    CppPreprocessor p;
    p.addHardDefineByLine("#define SECOND(a,b) b");
    expectExpandedTokens(expandMacros(p, "SECOND({1,2})"), "2}");
    expectExpandedTokens(expandMacros(p, "SECOND([1,2])"), "2]");
    expectExpandedTokens(expandMacros(p, "SECOND((1,2),3)"), "3");
}

void TestCppPreprocessor::test_args_comma_in_template_angle()
{
    // Consistent with real compilers, an invocation whose argument count
    // does not match the parameter list is ill-formed and left
    // unexpanded (angle brackets do not group macro arguments, so the
    // call below has 3 arguments for 2 parameters; extra arguments were
    // once silently dropped, producing garbage).
    CppPreprocessor p;
    p.addHardDefineByLine("#define F(a,b) a+b");
    expectExpandedTokens(expandMacros(p, "F(std::pair<int,int>, 3)"), "F(std::pair<int,int>, 3)");
    expectExpandedTokens(expandMacros(p, "F(1)"), "F(1)");
    expectExpandedTokens(expandMacros(p, "F(1,2)"), "1+2");
}

void TestCppPreprocessor::test_zero_param_macro()
{
    // A zero-parameter macro invoked with empty parentheses expands;
    // non-empty parentheses are a mismatch and stay unexpanded.
    CppPreprocessor p;
    p.addHardDefineByLine("#define Z() 42");
    expectExpandedTokens(expandMacros(p, "Z()"), "42");
    expectExpandedTokens(expandMacros(p, "Z(1)"), "Z(1)");
}

void TestCppPreprocessor::test_empty_args()
{
    CppPreprocessor p;
    p.addHardDefineByLine("#define F(a,b) a+b");
    expectExpandedTokens(expandMacros(p, "F(,)"), "+");
}

void TestCppPreprocessor::test_empty_varargs()
{
    // The space before '#' is kept (stringize). Variadic arguments may be empty.
    CppPreprocessor p;
    p.addHardDefineByLine("#define OUTER(...) WORD #__VA_ARGS__");
    expectExpandedTokens(expandMacros(p, "OUTER()"), "WORD \"\"");
    expectExpandedTokens(expandMacros(p, "OUTER(x)"), "WORD \"x\"");
}

void TestCppPreprocessor::test_chain_rescan_object_to_function()
{
    // An object-like macro expanding to a function-like macro name is
    // rescanned (ISO 6.10.3.4) and the function-like macro is expanded.
    CppPreprocessor p;
    p.addHardDefineByLine("#define A B");
    p.addHardDefineByLine("#define B(x) x+1");
    expectExpandedTokens(expandMacros(p, "A(5)"), "5+1");
}

void TestCppPreprocessor::test_mutual_recursion_function_macros()
{
    // Mutual recursion is terminated by the ignore-set (there is no
    // depth limit; MAX_DEFINE_EXPAND_DEPTH is unused).
    CppPreprocessor p;
    p.addHardDefineByLine("#define F(x) G(x)");
    p.addHardDefineByLine("#define G(x) F(x)");
    expectExpandedTokens(expandMacros(p, "F(1)"), "F(1)");
}

void TestCppPreprocessor::test_redefine_overwrites()
{
    CppPreprocessor p;
    p.addHardDefineByLine("#define X 1");
    p.addHardDefineByLine("#define X 2");
    expectExpandedTokens(expandMacros(p, "X"), "2");
}

void TestCppPreprocessor::test_empty_body_macro()
{
    // An empty-body object macro expands to nothing; the surrounding
    // spaces are both kept.
    CppPreprocessor p;
    p.addHardDefineByLine("#define E");
    expectExpandedTokens(expandMacros(p, "a E b"), "a  b");
    expectExpandedTokens(expandMacros(p, "E"), "");
}

void TestCppPreprocessor::test_macro_word_boundaries()
{
    // Macros only expand as whole identifiers.
    CppPreprocessor p;
    p.addHardDefineByLine("#define N 12");
    expectExpandedTokens(expandMacros(p, "x N y"), "x 12 y");
    expectExpandedTokens(expandMacros(p, "NxN"), "NxN");
    expectExpandedTokens(expandMacros(p, "N12"), "N12");
    expectExpandedTokens(expandMacros(p, "N N"), "12 12");
}

void TestCppPreprocessor::test_if_undefined_identifier()
{
    // Per the C++ standard, identifiers left over after macro expansion
    // evaluate to 0 (and true/false to 1/0). They were once kept
    // verbatim, breaking evaluation (e.g. "UNDEFINED == 0" was false).
    CppPreprocessor p;
    QCOMPARE(evalCondition(p, "UNDEFINED"), false);
    QCOMPARE(evalCondition(p, "UNDEFINED == 0"), true);
    QCOMPARE(evalCondition(p, "UNDEFINED == 1"), false);
    QCOMPARE(evalCondition(p, "!defined(UNDEFINED)"), true);
    QCOMPARE(evalCondition(p, "true"), true);
    QCOMPARE(evalCondition(p, "false"), false);
}

void TestCppPreprocessor::test_nested_branches()
{
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    const PreprocessorTest::PreprocessSnapshot result = preprocessContent(p, pSession, {
        "#define A 1",        // 1
        "#if A",              // 2
        "int l3;",            // 3
        "#ifndef B",          // 4
        "int l5;",            // 5
        "#if A == 2",         // 6
        "int l7;",            // 7
        "#else",              // 8
        "int l9;",            // 9
        "#endif",             // 10
        "int l11;",           // 11
        "#endif",             // 12
        "int l13;",           // 13
        "#endif",             // 14
        "int l15;"});         // 15
    expectResultSnapshot(result, QStringList({
                 "#include /virtual/main.cpp:-1",
                 "#define A 1",
                 "",
                 "int l3;",
                 "",
                 "int l5;",
                 "",
                 "",
                 "",
                 "int l9;",
                 "",
                 "int l11;",
                 "",
                 "int l13;",
                 "",
                 "int l15;"}));
    PParsedFileInfo fileInfo = p.findFileInfo("/virtual/main.cpp");
    QVERIFY(fileInfo);
    QVERIFY(fileInfo->isLineInActiveBranch(3));
    QVERIFY(!fileInfo->isLineInActiveBranch(6));
    QVERIFY(!fileInfo->isLineInActiveBranch(7));
    // Regression: the visibility restore point was once recorded one
    // line early after #else/#elif, so the last content line of a false
    // branch was reported visible (the branch map is what the editor
    // uses to gray out inactive code).
    QVERIFY(fileInfo->isLineInActiveBranch(8));
    QVERIFY(fileInfo->isLineInActiveBranch(9));
    QVERIFY(fileInfo->isLineInActiveBranch(15));
}

void TestCppPreprocessor::test_define_in_false_branch()
{
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    const PreprocessorTest::PreprocessSnapshot result = preprocessContent(p, pSession, {
        "#if 0",
        "#define X 1",
        "#endif",
        "#ifdef X",
        "int yes;",
        "#else",
        "int no;",
        "#endif"});
    expectResultSnapshot(result, QStringList({
                 "#include /virtual/main.cpp:-1",
                 "",
                 "",
                 "",
                 "",
                 "",
                 "",
                 "int no;",
                 ""}));
    QVERIFY(!pSession.macroIndex.contains(QStringLiteral("X")));
}

void TestCppPreprocessor::test_elif_chain()
{
    // Once a branch has been taken, later #elif conditions are not
    // evaluated at all.
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    preprocessContent(p, pSession, {
        "#define A 1",
        "#if A == 1",
        "#define WIN 1",
        "#elif A == 2",
        "#define LOSE2 1",
        "#elif A == 1",
        "#define LOSE3 1",
        "#else",
        "#define LOSE4 1",
        "#endif"});
    QVERIFY(pSession.macroIndex.contains(QStringLiteral("WIN")));
    QVERIFY(!pSession.macroIndex.contains(QStringLiteral("LOSE2")));
    QVERIFY(!pSession.macroIndex.contains(QStringLiteral("LOSE3")));
    QVERIFY(!pSession.macroIndex.contains(QStringLiteral("LOSE4")));
}

void TestCppPreprocessor::test_multiline_macro_call_in_true_branch()
{
    // A function-like macro call spanning lines consumes the following
    // lines; the consumed lines become empty lines in the result to keep
    // the line alignment.
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    expectResultSnapshot(preprocessContent(p, pSession, {
                 "#define F(x) x+1",
                 "int a = F(",
                 "2);",
                 "int b;"}),
             QStringList({
                 "#include /virtual/main.cpp:-1",
                 "#define F(x) x+1",
                 "int a = 2+1;",
                 "",
                 "int b;"}));
}

void TestCppPreprocessor::test_multiline_macro_call_in_false_branch()
{
    // In a false branch no macro expansion happens, so the multi-line
    // call does not disturb anything either.
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    expectResultSnapshot(preprocessContent(p, pSession, {
                 "#if 0",
                 "int a = F(",
                 "2);",
                 "#endif",
                 "int b;"}),
             QStringList({
                 "#include /virtual/main.cpp:-1",
                 "",
                 "",
                 "",
                 "",
                 "int b;"}));
}

void TestCppPreprocessor::test_unbalanced_directives()
{
    // PINNED (robustness): unbalanced directives must not crash; an
    // unmatched #endif is a no-op, and a stray #else at top level makes
    // the following lines invisible.
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    expectResultSnapshot(preprocessContent(p, pSession, {
                 "int a;",
                 "#endif",
                 "int b;",
                 "#else",
                 "int c;"}),
             QStringList({
                 "#include /virtual/main.cpp:-1",
                 "int a;",
                 "",
                 "int b;",
                 "",
                 ""}));
}

void TestCppPreprocessor::test_and_or_keywords()
{
    CppPreprocessor p;
    QCOMPARE(evalCondition(p, "1 and 1"), true);
    QCOMPARE(evalCondition(p, "1 and 0"), false);
    QCOMPARE(evalCondition(p, "0 or 1"), true);
    QCOMPARE(evalCondition(p, "0 or 0"), false);
    // the full set of C++ alternative tokens (iso646 keywords)
    QCOMPARE(evalCondition(p, "not 0"), true);
    QCOMPARE(evalCondition(p, "not 1"), false);
    QCOMPARE(evalCondition(p, "(3 bitand 1) == 1"), true);
    QCOMPARE(evalCondition(p, "(2 bitor 1) == 3"), true);
    QCOMPARE(evalCondition(p, "compl 0 == -1"), true);
    QCOMPARE(evalCondition(p, "(3 xor 1) == 2"), true);
    QCOMPARE(evalCondition(p, "1 not_eq 0"), true);
    QCOMPARE(evalCondition(p, "not defined(SOMETHING)"), true);
}

void TestCppPreprocessor::test_char_constant_in_if()
{
    // Character constants in #if expressions evaluate to their code
    // point (they were once unsupported and always evaluated false),
    // and identifiers inside them are not macro-expanded.
    CppPreprocessor p;
    QCOMPARE(evalCondition(p, "'a' == 97"), true);
    QCOMPARE(evalCondition(p, "'a'"), true);
    QCOMPARE(evalCondition(p, "'z' != 'a'"), true);
    QCOMPARE(evalCondition(p, "'a' == 'a'"), true);
    QCOMPARE(evalCondition(p, "'\\n' == 10"), true);
    QCOMPARE(evalCondition(p, "'a' == \"a\""), false);
}

void TestCppPreprocessor::test_elifdef_elifndef_supported()
{
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    p.addHardDefineByLine("#define __cplusplus 202302");
    expectResultSnapshot(preprocessContent(p, pSession, {
                 "#ifdef CPU",
                 "int a;",
                 "#elifdef GPU",
                 "int b;",
                 "#elifndef RAM",
                 "int c;",
                 "#else",
                 "int d;",
                 "#endif",
                 "int e;"}),
             QStringList({
                 "#include /virtual/main.cpp:-1",
                 "",
                 "",
                 "",
                 "",
                 "",
                 "int c;",
                 "",
                 "",
                 "",
                 "int e;"}));
}

void TestCppPreprocessor::test_elifdef_cpp23_detection()
{
    // Regression test: real-world __cplusplus values carry an integer
    // suffix (202302L); the C++23 detection must handle it (it once ran
    // QString::toLong on the whole value and never detected C++23).
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    p.addHardDefineByLine("#define __cplusplus 202302L");
    QCOMPARE(evalCondition(p, "__cplusplus >= 202302L"), true);
    expectResultSnapshot(preprocessContent(p, pSession, {
                 "#ifdef CPU",
                 "int a;",
                 "#elifdef GPU",
                 "int b;",
                 "#elifndef RAM",
                 "int c;",
                 "#else",
                 "int d;",
                 "#endif",
                 "int e;"}),
             QStringList({
                 "#include /virtual/main.cpp:-1",
                 "",
                 "",
                 "",
                 "",
                 "",
                 "int c;",
                 "",
                 "",
                 "",
                 "int e;"}));
}

void TestCppPreprocessor::test_elifdef_elifndef_pre_cpp23_ignored_like_gcc()
{
    // GCC in pre-C++23 mode diagnoses #elifdef/#elifndef as invalid directives and
    // leaves the enclosing #if branch stack untouched; the enclosing #else still
    // matches the original #if. Token output below matches GCC 15.3 -E results.
    {
        CppPreprocessor p;
        p.addHardDefineByLine("#define __cplusplus 202002L");
        CppPreprocessor::Session session;
        const PreprocessorTest::PreprocessSnapshot snap = preprocessContent(p, session, {
            "#ifdef CPU", "int a;", "#elifdef GPU", "int b;",
            "#elifndef RAM", "int c;", "#else", "int d;", "#endif", "int e;"
        });
        QCOMPARE(PreprocessorTest::codeTokenTexts(snap.tokens),
                 QStringList({"int", "d", ";", "int", "e", ";"}));
    }
    {
        CppPreprocessor p;
        p.addHardDefineByLine("#define __cplusplus 202002L");
        CppPreprocessor::Session session;
        const PreprocessorTest::PreprocessSnapshot snap = preprocessContent(p, session, {
            "#define CPU 1", "#ifdef CPU", "int a;", "#elifdef GPU", "int b;",
            "#elifndef RAM", "int c;", "#else", "int d;", "#endif", "int e;"
        });
        QCOMPARE(PreprocessorTest::codeTokenTexts(snap.tokens),
                 QStringList({"int", "a", ";", "int", "b", ";", "int", "c", ";", "int", "e", ";"}));
    }
    {
        CppPreprocessor p;
        p.addHardDefineByLine("#define __cplusplus 202002L");
        CppPreprocessor::Session session;
        const PreprocessorTest::PreprocessSnapshot snap = preprocessContent(p, session, {
            "#if 0", "int a;", "#elifdef GPU", "int b;",
            "#elifndef RAM", "int c;", "#else", "int d;", "#endif", "int e;"
        });
        QCOMPARE(PreprocessorTest::codeTokenTexts(snap.tokens),
                 QStringList({"int", "d", ";", "int", "e", ";"}));
    }
    {
        CppPreprocessor p;
        p.addHardDefineByLine("#define __cplusplus 202302L");
        CppPreprocessor::Session session;
        const PreprocessorTest::PreprocessSnapshot snap = preprocessContent(p, session, {
            "#ifdef CPU", "int a;", "#elifdef GPU", "int b;",
            "#elifndef RAM", "int c;", "#else", "int d;", "#endif", "int e;"
        });
        QCOMPARE(PreprocessorTest::codeTokenTexts(snap.tokens),
                 QStringList({"int", "c", ";", "int", "e", ";"}));
    }
}
void TestCppPreprocessor::test_undef_local()
{
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    expectResultSnapshot(preprocessContent(p, pSession, {
                 "#define X 1",
                 "#undef X",
                 "int after;"}),
             QStringList({
                 "#include /virtual/main.cpp:-1",
                 "#define X 1",
                 "#undef X",
                 "int after;"}));
    QVERIFY(!pSession.macroIndex.contains(QStringLiteral("X")));
}

void TestCppPreprocessor::test_leading_space_directive()
{
    // Whitespace before '#' is allowed (C standard); such lines are
    // directives, not ordinary text. They were once passed through
    // macro expansion as plain text and the directive never happened.
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    expectResultSnapshot(preprocessContent(p, pSession, {
                 "  #define X 1",
                 "\t#if X",
                 "int a;",
                 "  #endif",
                 "int after;"}),
             QStringList({
                 "#include /virtual/main.cpp:-1",
                 "#define X 1",
                 "",
                 "int a;",
                 "",
                 "int after;"}));
    QVERIFY(pSession.macroIndex.contains(QStringLiteral("X")));
}

void TestCppPreprocessor::test_unicode_and_dollar_macros()
{
    CppPreprocessor p;
    p.addHardDefineByLine("#define $VALUE 7");
    p.addHardDefineByLine("#define 中文(参数) 参数 + $VALUE");
    expectExpandedTokens(expandMacros(p, "中文(1)"), "1 + 7");
    const QString deseret = QString::fromUcs4(U"\U00010400");
    p.addHardDefineByLine("#define " + deseret + "(参数) 参数 + $VALUE");
    expectExpandedTokens(expandMacros(p, deseret + "(2)"), "2 + 7");

    CppPreprocessor::Session pSession;
    expectResultSnapshot(preprocessContent(p, pSession, {
                 "#if $VALUE",
                 "int $ok;",
                 "#endif"}),
             QStringList({
                 "#include /virtual/main.cpp:-1",
                 "",
                 "int $ok;",
                 ""}));
}

void TestCppPreprocessor::test_conditional1_resource()
{
    // The resource file documents the expected #elifdef/#elifndef
    // behavior in both modes (see the comments in conditional1.cpp);
    // the two golden files pin the C++23-supported mode and the
    // degraded legacy mode. The legacy mode is what real compilers
    // currently get: the 'L'-suffixed __cplusplus value defeats the
    // C++23 detection (see test_elifdef_cpp23_detection).
    QFileInfo info("resources/conditional1.cpp");
    QString absPath = info.absoluteFilePath();
    auto run = [&](const QString& cplusplusDefine, const QString& goldenName) {
        CppPreprocessor p;
        CppPreprocessor::Session pSession;
        p.addHardDefineByLine(cplusplusDefine);
        const bool batch_ok = p.preprocess(pSession, absPath);
        QVERIFY(batch_ok);
        PreprocessorTest::PreprocessSnapshot result = PreprocessorTest::snapshotFromTokens(pSession.tokens);
        for (PreprocessorTest::TokenItem &t : result.tokens)
            t.fileName.replace(absPath, "<PATH>");
        expectResultSnapshot(result, readFileToLines(goldenName));
    };
    run("#define __cplusplus 202302", "resources/conditional1-result-cpp23.cpp");
    run("#define __cplusplus 202002L", "resources/conditional1-result-legacy.cpp");
}

PreprocessorTest::PreprocessSnapshot TestCppPreprocessor::runMacroPipeline(
        const QStringList &defineLines, const QStringList &codeLines)
{
    CppPreprocessor p;
    for (const QString &line : defineLines)
        p.addHardDefineByLine(line);
    CppPreprocessor::Session session;
    return preprocessContent(p, session, codeLines);
}

void TestCppPreprocessor::expectMacroCodeTokens(const QStringList &defineLines,
                                                const QString &codeLine,
                                                const QStringList &expectedTokens)
{
    const auto snapshot = runMacroPipeline(defineLines, {codeLine});
    QCOMPARE(PreprocessorTest::codeTokenTexts(snapshot.tokens), expectedTokens);
    QVERIFY(!snapshot.tokens.isEmpty());
}

void TestCppPreprocessor::test_token_comment_markers_in_literals()
{
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    const PreprocessorTest::PreprocessSnapshot result = preprocessContent(p, pSession, {
        "const char* a = \"http://example\";",
        "const char* b = \"x/*y\";",
        "const char* c = \"a\\\"b\"; // c",
        "char d = '\\'';",
        "char e = '\\\\';",
        "char f = '\\n';",
        "/* quote \" inside */ int x;"
    });
    const QStringList tokens = PreprocessorTest::codeTokenTexts(
                result.tokens);
    QVERIFY(tokens.contains(QStringLiteral("\"http://example\"")));
    QVERIFY(tokens.contains(QStringLiteral("\"x/*y\"")));
    QVERIFY(tokens.contains(QStringLiteral("\"a\\\"b\"")));
    QVERIFY(tokens.contains(QStringLiteral("'\\''")));
    QVERIFY(tokens.contains(QStringLiteral("'\\\\'")));
    QVERIFY(tokens.contains(QStringLiteral("'\\n'")));
    QVERIFY(tokens.contains(QStringLiteral("int")));
    QVERIFY(tokens.contains(QStringLiteral("x")));
}

void TestCppPreprocessor::test_token_raw_strings_single_token()
{
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    const PreprocessorTest::PreprocessSnapshot result = preprocessContent(p, pSession, {
        "const char* a = R\"(x)\";",
        "const char* b = R\"delim(a ) still)delim\";",
        "const char* c = LR\"(u)\" + uR\"(v)\" + UR\"(w)\" + u8R\"(z)\";",
        "const char* d = R\"(multi",
        "line)\";"
    });
    const PreprocessorTest::TokenSnapshot allTokens =
            result.tokens;
    const QStringList tokens = PreprocessorTest::codeTokenTexts(allTokens);
    QVERIFY(tokens.contains(QStringLiteral("R\"(x)\"")));
    QVERIFY(tokens.contains(QStringLiteral("R\"delim(a ) still)delim\"")));
    QVERIFY(tokens.contains(QStringLiteral("LR\"(u)\"")));
    QVERIFY(tokens.contains(QStringLiteral("uR\"(v)\"")));
    QVERIFY(tokens.contains(QStringLiteral("UR\"(w)\"")));
    QVERIFY(tokens.contains(QStringLiteral("u8R\"(z)\"")));
    QVERIFY(tokens.contains(QStringLiteral("R\"(multi\nline)\"")));

    for (const auto &t : allTokens) {
        if (t.text == QLatin1String("R\"(x)\""))
            QCOMPARE(t.kind, CppTokenizer::TokenKind::StringLiteral);
    }
}

void TestCppPreprocessor::test_token_line_splicing()
{
    CppPreprocessor p;
    CppPreprocessor::Session s1;
    expectResultSnapshot(preprocessContent(p, s1, {"int abc\\  ", "def;"}),
                         QStringList({
                             "#include /virtual/main.cpp:-1",
                             "int abcdef;",
                             ""}));
    CppPreprocessor p2;
    CppPreprocessor::Session s2;
    expectResultSnapshot(preprocessContent(p2, s2, {"int a\\", "b\\", "c;"}),
                         QStringList({
                             "#include /virtual/main.cpp:-1",
                             "int abc;",
                             "",
                             ""}));

    CppPreprocessor p3;
    CppPreprocessor::Session s3;
    expectResultSnapshot(preprocessContent(p3, s3, {"/* com\\", "ment */ int x;"}),
                         QStringList({
                             "#include /virtual/main.cpp:-1",
                             "  int x;",
                             ""}));
}

void TestCppPreprocessor::test_macro_engine_contract_basics()
{
    expectMacroCodeTokens({"#define N 12"}, "x N y", {"x", "12", "y"});
    expectMacroCodeTokens({"#define N 12"}, "NxN N12", {"NxN", "N12"});
    expectMacroCodeTokens({"#define E"}, "a E b", {"a", "b"});
    expectMacroCodeTokens({"#define F(x) x+1"}, "int a = F(2);", {"int", "a", "=", "2", "+", "1", ";"});
    expectMacroCodeTokens({"#define X 1", "#define X 2"}, "X", {"2"});

    const auto macroInString = runMacroPipeline({"#define X 1"},
        {"const char* s = \"X\"; char c = 'X'; int a = X;"});
    const QStringList msTokens = PreprocessorTest::codeTokenTexts(macroInString.tokens);
    QVERIFY(msTokens.contains(QStringLiteral("\"X\"")));
    QVERIFY(msTokens.contains(QStringLiteral("'X'")));
    QVERIFY(msTokens.contains("a"));
    QCOMPARE(msTokens.count("X"), 0);

    const auto layoutSnap = runMacroPipeline({"#define N 12"},
                                             {"  int\t x  =  N + 1;  "});
    PreprocessorTest::expectPreprocessLines(layoutSnap, {
        QStringLiteral("#include /virtual/main.cpp:-1"),
        QStringLiteral("  int x = 12 + 1;")
    });

    const auto multi = runMacroPipeline({"#define F(x) x+1"},
                                        {"int a = F(", "2);", "int b;"});
    PreprocessorTest::expectPreprocessLines(multi, QStringList({
        "#include /virtual/main.cpp:-1", "int a = 2+1;", "int b;"}));
    QCOMPARE(PreprocessorTest::codeTokenTexts(multi.tokens),
             QStringList({"int", "a", "=", "2", "+", "1", ";", "int", "b", ";"}));
}

void TestCppPreprocessor::test_macro_engine_contract_rescan_and_recursion()
{
    expectMacroCodeTokens({"#define A B", "#define B(x) x+1"}, "A(5)", {"5", "+", "1"});
    expectMacroCodeTokens({"#define F(x) G(x)", "#define G(x) F(x)"}, "F(1)", {"F", "(", "1", ")"});
    expectMacroCodeTokens({"#define N TEST", "#define TEST N"}, "ttt TEST TEST", {"ttt", "TEST", "TEST"});
    expectMacroCodeTokens({"#define N TEST", "#define TEST N"}, "ttt N N", {"ttt", "N", "N"});
    expectMacroCodeTokens({"#define NNN 123", "#define TEST NNN"}, "ttt TEST TEST", {"ttt", "123", "123"});
    expectMacroCodeTokens({"#define F(x) x+1", "#define G(x) x*2"}, "F(G(2))", {"2", "*", "2", "+", "1"});
    expectMacroCodeTokens({"#define F(x) x+x", "#define G(x) x*2"},
                          "F(G(2))", {"2", "*", "2", "+", "2", "*", "2"});
    expectMacroCodeTokens({"#define E(x) x+x"}, "E()", {"+"});
    expectMacroCodeTokens({"#define M(...) f(__VA_ARGS__, __VA_ARGS__)", "#define G(x) x*2"},
                          "M(G(1),2)", {"f", "(", "1", "*", "2", ",", "2", ",", "1", "*", "2", ",", "2", ")"});

    expectMacroCodeTokens({"#define A X", "#define G(x) x*2", "#define S(x) #x + x"},
                          "S(G(2))", {"\"G(2)\"", "+", "2", "*", "2"});
    expectMacroCodeTokens({"#define A X", "#define P(a,b) a##b"}, "P(A,y)", {"Ay"});
    expectMacroCodeTokens({"#define A X", "#define P(a,b) a##b"}, "P(x,A)", {"xA"});
    expectMacroCodeTokens({"#define A X", "#define C(a,b,c) a##b##c"}, "C(A,b,A)", {"AbA"});
    expectMacroCodeTokens({"#define A X", "#define CAT(a,b) CAT_IMPL(a,b)", "#define CAT_IMPL(a,b) a##b"},
                          "CAT(A,y)", {"Xy"});
    expectMacroCodeTokens({"#define A X", "#define Ay joined", "#define P(a,b) a##b"},
                          "P(A,y)", {"joined"});

    const auto example = runMacroPipeline(
        {"#define EMPTY", "#define SCAN(x) x", "#define EXAMPLE_() EXAMPLE",
         "#define EXAMPLE(n) EXAMPLE_ EMPTY()(n-1) (n)"},
        {"EXAMPLE(5)", "SCAN(EXAMPLE(5))"});
    QCOMPARE(PreprocessorTest::codeTokenTexts(example.tokens), QStringList({
        "EXAMPLE_", "(", ")", "(", "5", "-", "1", ")", "(", "5", ")",
        "EXAMPLE_", "(", ")", "(", "5", "-", "1", "-", "1", ")", "(", "5", "-", "1", ")", "(", "5", ")"
    }));
}

void TestCppPreprocessor::test_macro_engine_contract_stringize_paste()
{
    expectMacroCodeTokens({"#define S(x) #x"}, "S(abc)", {"\"abc\""});
    expectMacroCodeTokens({"#define S(x) #x"}, "S(a  b)", {"\"a b\""});
    expectMacroCodeTokens({"#define S(x) #x"}, "S(a\\b)", {"\"a\\\\b\""});
    expectMacroCodeTokens({"#define S(x) #x"}, "S(\"q\")", {"\"\\\"q\\\"\""});
    expectMacroCodeTokens({"#define S(x) #x"}, "S(a\"b)", {"S", "(", "a", "\"b)"});

    expectMacroCodeTokens({"#define P(a,b) a##b"}, "P(x,y)", {"xy"});
    expectMacroCodeTokens({"#define F(name,a) int fun_##name() { return a; }"},
                          "F(abcd, 12)",
                          {"int", "fun_abcd", "(", ")", "{", "return", "12", ";", "}"});
    expectMacroCodeTokens({"#define C(a,b,c) a##b##c"}, "C(x,y,z)", {"xyz"});
    expectMacroCodeTokens({"#define P(a) ##a", "#define Q(a) a##"}, "P(x) Q(x)", {"x", "x"});

    expectMacroCodeTokens({"#define MOD(a,b) a%b"}, "MOD(7,3)", {"7", "%", "3"});
    expectMacroCodeTokens(
        {"#define M11(p0,p1,p2,p3,p4,p5,p6,p7,p8,p9,p10) p10"},
        "M11(0,1,2,3,4,5,6,7,8,9,ten)", {"ten"});
    expectMacroCodeTokens({"#define F( a , b ) a-b"}, "F(3,2)", {"3", "-", "2"});
}

void TestCppPreprocessor::test_macro_engine_contract_varargs_and_args()
{
    expectMacroCodeTokens({"#define M(...) f(__VA_ARGS__)", "#define L(fmt, ...) printf(fmt, __VA_ARGS__)"},
                          "M(1,2,3) L(\"%d\", 1)",
                          {"f", "(", "1", ",", "2", ",", "3", ")",
                           "printf", "(", "\"%d\"", ",", "1", ")"});
    expectMacroCodeTokens({"#define LOG(fmt, ...) printf(fmt, ##__VA_ARGS__)"},
                          "LOG(\"x\") LOG(\"x\", 1, 2)",
                          {"printf", "(", "\"x\"", ")",
                           "printf", "(", "\"x\"", ",", "1", ",", "2", ")"});
    expectMacroCodeTokens({"#define M(fmt, ...) printf(fmt __VA_OPT__(, __VA_ARGS__))"},
                          "M(\"x\") M(\"x\", 7)",
                          {"printf", "(", "\"x\"", ")",
                           "printf", "(", "\"x\"", ",", "7", ")"});
    expectMacroCodeTokens({"#define V(...) __VA_OPT__(call(__VA_ARGS__))"},
                          "V() V(1, 2)",
                          {"call", "(", "1", ",", "2", ")"});
    expectMacroCodeTokens({"#define F(a,b) a+b"}, "F((1,2),3)", {"(", "1", ",", "2", ")", "+", "3"});
    expectMacroCodeTokens({"#define SECOND(a,b) b"}, "SECOND({1,2})", {"2", "}"});
    expectMacroCodeTokens({"#define SECOND(a,b) b"}, "SECOND([1,2])", {"2", "]"});
    expectMacroCodeTokens({"#define LOG(fmt, ...) printf(fmt, __VA_ARGS__)"},
                          "LOG(\"%d\", 1)", {"printf", "(", "\"%d\"", ",", "1", ")"});
    expectMacroCodeTokens({"#define F(a,b) a+b"},
                          "F(std::pair<int,int>, 3)",
                          {"F", "(", "std", "::", "pair", "<", "int", ",", "int", ">", ",", "3", ")"});
    expectMacroCodeTokens({"#define F(a,b) a+b"}, "F(1) F(1,2)", {"F", "(", "1", ")", "1", "+", "2"});
    expectMacroCodeTokens({"#define Z() 42"}, "Z() Z(1)", {"42", "Z", "(", "1", ")"});
    expectMacroCodeTokens({"#define F(x) x"}, "F(", {"F", "("});
    expectMacroCodeTokens({"#define F(x) x+1"}, "F F + 1", {"F", "F", "+", "1"});
    expectMacroCodeTokens({"#define F(a,b) a+b"}, "F(,)", {"+"});
    expectMacroCodeTokens({"#define OUTER(...) WORD #__VA_ARGS__"},
                          "OUTER() OUTER(x)",
                          {"WORD", "\"\"", "WORD", "\"x\""});
}

void TestCppPreprocessor::test_macro_engine_condition_contract()
{
    CppPreprocessor p;
    p.addHardDefineByLine("#define X 1");
    p.addHardDefineByLine("#define MIN(a,b) ((a)<(b)?(a):(b))");
    QVERIFY(evalCondition(p, "defined(X)"));
    QVERIFY(!evalCondition(p, "defined(Y)"));
    QVERIFY(evalCondition(p, "defined X"));
    QVERIFY(!evalCondition(p, "UNDEFINED"));
    QVERIFY(evalCondition(p, "UNDEFINED == 0"));
    QVERIFY(evalCondition(p, "true"));
    QVERIFY(!evalCondition(p, "false"));
    QVERIFY(evalCondition(p, "X && MIN(1,2)"));
    QVERIFY(evalCondition(p, "1 and 1"));
    QVERIFY(!evalCondition(p, "1 and 0"));
}

void TestCppPreprocessor::test_stringize_comment_separator()
{
    expectMacroCodeTokens({"#define S(x) #x"}, "S(a/* c */b)", {"\"a b\""});
    expectMacroCodeTokens({"#define S(x) #x"}, "S(a /* c */ b)", {"\"a b\""});
}
