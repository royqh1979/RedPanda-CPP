#include "test_cpppreprocessor.h"
#include "preprocessor_snapshot.h"
#include "src/parser/cpppreprocessor.h"
#include "qt_utils/utils.h"
#include <QTest>

namespace {
void expectResultSnapshot(const QStringList &actualLines, const QStringList &expectedLines)
{
    PreprocessorTest::expectPreprocessLines(actualLines, expectedLines);
}
}

TestCppPreprocessor::TestCppPreprocessor(QObject *parent):
    QObject{parent}
{

}

void TestCppPreprocessor::test_combine_lines_ending_with_backslash()
{
    QStringList text1 = readFileToLines("resources/preprocessor-backslashes-1.cpp");
    QStringList text2 = readFileToLines("resources/preprocessor-backslashes-1-result.cpp");
    QVERIFY(!text1.isEmpty());
    QVERIFY(!text2.isEmpty());
    CppPreprocessor::combineLinesEndingWithBackslash(text1);
    QCOMPARE(text1,text2);

}

void TestCppPreprocessor::test_replace_comments_with_space_char()
{
    QStringList text1 = readFileToLines("resources/preprocessor-comments-1.cpp");
    QStringList text2 = readFileToLines("resources/preprocessor-comments-1-result.cpp");
    QVERIFY(!text1.isEmpty());
    QVERIFY(!text2.isEmpty());
    CppPreprocessor::replaceCommentsBySpaceChar(text1);
    QCOMPARE(text1,text2);
}

void TestCppPreprocessor::test_macro_replace_1()
{
    CppPreprocessor preprocessor;
    CppPreprocessor::Session preprocessorSession;
    QFileInfo info("resources/preprocessor-macros-1.cpp");
    preprocessor.preprocess(preprocessorSession, info.absoluteFilePath());
    QStringList text1 = filterIncludes(preprocessorSession.result);
    QStringList text2 = readFileToLines("resources/preprocessor-macros-1-result.cpp");
    QVERIFY(!text1.isEmpty());
    QVERIFY(!text2.isEmpty());
    expectResultSnapshot(text1, text2);
}

void TestCppPreprocessor::test_macro_replace_2()
{
    CppPreprocessor preprocessor;
    preprocessor.addHardDefineByLine("#define EMPTY");
    preprocessor.addHardDefineByLine("#define SCAN(x)     x");
    preprocessor.addHardDefineByLine("#define EXAMPLE_()  EXAMPLE");
    preprocessor.addHardDefineByLine("#define EXAMPLE(n)  EXAMPLE_ EMPTY()(n-1) (n)");
    QCOMPARE("EXAMPLE_ ()(5-1) (5)",
             preprocessor.expandMacros("EXAMPLE(5)"));
    QCOMPARE("EXAMPLE_ ()(5-1-1) (5-1) (5)",
             preprocessor.expandMacros("SCAN(EXAMPLE(5))"));
}

void TestCppPreprocessor::test_macro_replace_3()
{
    CppPreprocessor preprocessor;
    preprocessor.addHardDefineByLine("#define TEST 123");
    QCOMPARE("ttt 123 123",
             preprocessor.expandMacros("ttt TEST TEST"));
}

void TestCppPreprocessor::test_macro_replace_4()
{
    CppPreprocessor preprocessor;
    preprocessor.addHardDefineByLine("#define N TEST");
    preprocessor.addHardDefineByLine("#define TEST N");
    QCOMPARE("ttt TEST TEST",
             preprocessor.expandMacros("ttt TEST TEST"));
    QCOMPARE("ttt N N",
             preprocessor.expandMacros("ttt N N"));
}

void TestCppPreprocessor::test_macro_replace_5()
{
    CppPreprocessor preprocessor;
    preprocessor.addHardDefineByLine("#define NNN 123");
    preprocessor.addHardDefineByLine("#define TEST NNN");
    QCOMPARE("ttt 123 123",
             preprocessor.expandMacros("ttt TEST TEST"));
}

void TestCppPreprocessor::test_macro_replace_6()
{
    CppPreprocessor preprocessor;
    CppPreprocessor::Session preprocessorSession;
    QFileInfo info("resources/preprocessor-macros-2.cpp");
    preprocessor.preprocess(preprocessorSession, info.absoluteFilePath());
    QStringList text1 = filterIncludes(preprocessorSession.result);
    QStringList text2 = readFileToLines("resources/preprocessor-macros-2-result.cpp");
    QVERIFY(!text1.isEmpty());
    QVERIFY(!text2.isEmpty());
    expectResultSnapshot(text1, text2);
}

void TestCppPreprocessor::test_macro_replace_7()
{
    CppPreprocessor preprocessor;
    CppPreprocessor::Session preprocessorSession;
    QFileInfo info("resources/preprocessor-macros-3.cpp");
    preprocessor.preprocess(preprocessorSession, info.absoluteFilePath());
    QStringList text1 = filterIncludes(preprocessorSession.result);
    QStringList text2 = readFileToLines("resources/preprocessor-macros-3-result.cpp");
    QVERIFY(!text1.isEmpty());
    QVERIFY(!text2.isEmpty());
    expectResultSnapshot(text1, text2);
}

void TestCppPreprocessor::test_macro_replace_8()
{
    CppPreprocessor preprocessor;
    CppPreprocessor::Session preprocessorSession;
    QFileInfo info("resources/preprocessor-macros-4.cpp");
    preprocessor.preprocess(preprocessorSession, info.absoluteFilePath());
    QStringList text1 = filterIncludes(preprocessorSession.result);
    QStringList text2 = readFileToLines("resources/preprocessor-macros-4-result.cpp");
    QVERIFY(!text1.isEmpty());
    QVERIFY(!text2.isEmpty());
    expectResultSnapshot(text1, text2);
}

void TestCppPreprocessor::test_replace_macros_in_constant_expression_1()
{
    CppPreprocessor preprocessor;
    preprocessor.addHardDefineByLine("#define __cplusplus 201703L");
    preprocessor.addHardDefineByLine("#define __has_builtin(x) 0");
    preprocessor.addHardDefineByLine("#define __GNUC__ 15");
    preprocessor.addHardDefineByLine("#define __GNUC_MINOR__ 3");
    preprocessor.addHardDefineByLine("#define __MINGW_GNUC_PREREQ(major, minor) (__GNUC__ > (major) || (__GNUC__ == (major) && __GNUC_MINOR__ >= (minor)))");
    QVERIFY(preprocessor.evaluateIf("__cplusplus == 201703L"));
    QVERIFY(!preprocessor.evaluateIf("__cplusplus > 201703L"));
    QVERIFY(preprocessor.evaluateIf("defined(__cplusplus)"));
    QVERIFY(preprocessor.evaluateIf("defined __cplusplus"));
    QVERIFY(preprocessor.evaluateIf("defined(__has_builtin)"));
    QVERIFY(preprocessor.evaluateIf("defined(__has_include)"));
    QVERIFY(!preprocessor.evaluateIf("defined(__has_feature)"));
    QVERIFY(!preprocessor.evaluateIf("defined(__building_module)"));
    QVERIFY(!preprocessor.evaluateIf("defined(__cplus)"));
    QVERIFY(!preprocessor.evaluateIf("defined __cplus"));
    QVERIFY(!preprocessor.evaluateIf("__has_builtin(__builtin_is_constant_evaluated)"));
    QVERIFY(!preprocessor.evaluateIf("__has_builtin(__is_trivially_destructible)"));
    QVERIFY(preprocessor.evaluateIf("__has_builtin(__is_aggregate)"));
    QVERIFY(preprocessor.evaluateIf("__has_builtin(__has_unique_object_representations)"));
    QVERIFY(preprocessor.evaluateIf("__has_builtin(__builtin_launder)"));
    CppPreprocessor wrapped;
    wrapped.addHardDefineByLine("#define __GNUC__ 15");
    wrapped.addHardDefineByLine("#define _GLIBCXX_HAS_BUILTIN(B) __has_builtin(B)");
    QVERIFY(wrapped.evaluateIf("_GLIBCXX_HAS_BUILTIN(__is_aggregate)"));
    preprocessor.addHardDefineByLine("#define __clang__ 1");
    QVERIFY(preprocessor.evaluateIf("defined(__has_feature)"));
    QVERIFY(preprocessor.evaluateIf("defined(__building_module)"));
    QVERIFY(preprocessor.evaluateIf(
                "!defined(offsetof) || (__has_feature(modules) && !__building_module(_Builtin_stddef))"));
    QVERIFY(preprocessor.evaluateIf("__has_builtin(__is_trivially_destructible)"));
    QVERIFY(preprocessor.evaluateIf("__has_builtin(__add_lvalue_reference)"));
    QVERIFY(!preprocessor.evaluateIf("__has_builtin(__unknown_builtin)"));
}

void TestCppPreprocessor::test_evaluate_constant_expression_1()
{
    CppPreprocessor preprocessor;
    QCOMPARE(preprocessor.evaluateIf("0(0)"),false);
    QCOMPARE(preprocessor.evaluateIf("1 && !1 && !0    && !0"),false);
    QCOMPARE(preprocessor.evaluateIf("1&& (8* 4) <= 32"), true);
    QCOMPARE(preprocessor.evaluateIf("1&& (8* 4) == 32"), true);
    QCOMPARE(preprocessor.evaluateIf("0 || 1"), true);
    QCOMPARE(preprocessor.evaluateIf("1 || 0"), true);
    QCOMPARE(preprocessor.evaluateIf("1 || 1"), true);
    QCOMPARE(preprocessor.evaluateIf("0 || 0"), false);
    QCOMPARE(preprocessor.evaluateIf("(0 || 1) && 1"), true);
    QCOMPARE(preprocessor.evaluateIf("(1 || 0) && 1"), true);
    QCOMPARE(preprocessor.evaluateIf("(1 || 1) && 1"), true);
    QCOMPARE(preprocessor.evaluateIf("(0 || 0) && 1"), false);
    QCOMPARE(preprocessor.evaluateIf("1 && (0 || 1)"), true);
    QCOMPARE(preprocessor.evaluateIf("1 && (1 || 0)"), true);
    QCOMPARE(preprocessor.evaluateIf("1 && (1 || 1)"), true);
    QCOMPARE(preprocessor.evaluateIf("1 && (0 || 0)"), false);
    QCOMPARE(preprocessor.evaluateIf("0 && 1"), false);
    QCOMPARE(preprocessor.evaluateIf("1 && 0"), false);
    QCOMPARE(preprocessor.evaluateIf("1 && 1"), true);
    QCOMPARE(preprocessor.evaluateIf("0 && 0"), false);
    QCOMPARE(preprocessor.evaluateIf("(0 && 1) || 0"), false);
    QCOMPARE(preprocessor.evaluateIf("(1 && 0) || 0"), false);
    QCOMPARE(preprocessor.evaluateIf("(1 && 1) || 0"), true);
    QCOMPARE(preprocessor.evaluateIf("(0 && 0) || 0"), false);
    QCOMPARE(preprocessor.evaluateIf("0 || (0 && 1)"), false);
    QCOMPARE(preprocessor.evaluateIf("0 || (1 && 0)"), false);
    QCOMPARE(preprocessor.evaluateIf("0 || (1 && 1)"), true);
    QCOMPARE(preprocessor.evaluateIf("0 || (0 && 0)"), false);
    QCOMPARE(preprocessor.evaluateIf("!0"), true);
    QCOMPARE(preprocessor.evaluateIf("!1"), false);
    QCOMPARE(preprocessor.evaluateIf("8*4 == 32"), true);
    QCOMPARE(preprocessor.evaluateIf("8*4 >= 32"), true);
    QCOMPARE(preprocessor.evaluateIf("8*4 <= 32"), true);
    QCOMPARE(preprocessor.evaluateIf("8*4 < 32"), false);
    QCOMPARE(preprocessor.evaluateIf("8*4 > 32"), false);
    QCOMPARE(preprocessor.evaluateIf("8*4 != 32"), false);
    QCOMPARE(preprocessor.evaluateIf("0x10 > 15"), true);
    QCOMPARE(preprocessor.evaluateIf("0x10 == 16"), true);
    QCOMPARE(preprocessor.evaluateIf("0x10 < 17"), true);
    QCOMPARE(preprocessor.evaluateIf("0x10L == 16"), true);
    QCOMPARE(preprocessor.evaluateIf("0x10UL == 16"), true);
    QCOMPARE(preprocessor.evaluateIf("0x10LL == 16"), true);
    QCOMPARE(preprocessor.evaluateIf("0x10ULL == 16"), true);
    QCOMPARE(preprocessor.evaluateIf("010 > 7"), true);
    QCOMPARE(preprocessor.evaluateIf("010 == 8"), true);
    QCOMPARE(preprocessor.evaluateIf("010 < 9"), true);
    QCOMPARE(preprocessor.evaluateIf("010L == 8"), true);
    QCOMPARE(preprocessor.evaluateIf("010UL == 8"), true);
    QCOMPARE(preprocessor.evaluateIf("010LL == 8"), true);
    QCOMPARE(preprocessor.evaluateIf("010ULL == 8"), true);
    QCOMPARE(preprocessor.evaluateIf("(15> (14) || (15== (14) && 3>= (15)))"), true);
    QCOMPARE(preprocessor.evaluateIf("(0 > 3 || (0 == 3 && 0 >= 1)) &&     !1  "), false);
    QCOMPARE(preprocessor.evaluateIf("1?0:1"), false);
    QCOMPARE(preprocessor.evaluateIf("0?0:1"), true);
    QCOMPARE(preprocessor.evaluateIf("1?1:0"), true);
    QCOMPARE(preprocessor.evaluateIf("0?1:0"), false);
    QCOMPARE(preprocessor.evaluateIf("0 && 1 || 1"), true);
    QCOMPARE(preprocessor.evaluateIf("0 && (1 || 1) || 1"), true);
    QCOMPARE(preprocessor.evaluateIf("0 && 1 && 1 || 1"), true);
    QCOMPARE(preprocessor.evaluateIf("1 || 0 && 0"), true);
    QCOMPARE(preprocessor.evaluateIf("0 ? 0 : 1 ? 0 : 1"), false);
    QCOMPARE(preprocessor.evaluateIf("1 ? 1 : 0 ? 0 : 1"), true);

}

void TestCppPreprocessor::test_evaluate_constant_expression_2()
{
    CppPreprocessor preprocessor;
    preprocessor.addHardDefineByLine("#define __cplusplus 202002L");
    preprocessor.addHardDefineByLine("#define __has_builtin(x) 0");
    preprocessor.addHardDefineByLine("#define __GNUC__ 15");
    preprocessor.addHardDefineByLine("#define __GNUC_MINOR__ 3");
    preprocessor.addHardDefineByLine("#define __MINGW_GNUC_PREREQ(major, minor) (__GNUC__ > (major) || (__GNUC__ == (major) && __GNUC_MINOR__ >= (minor)))");
    QCOMPARE(preprocessor.evaluateIf("__MINGW_GNUC_PREREQ(14,15)"), true);
    QCOMPARE(preprocessor.evaluateIf("__MINGW_GNUC_PREREQ(15,2)"), true);
    QCOMPARE(preprocessor.evaluateIf("__MINGW_GNUC_PREREQ(15,3)"), true);
    QCOMPARE(preprocessor.evaluateIf("__MINGW_GNUC_PREREQ(15,4)"), false);
    QCOMPARE(preprocessor.evaluateIf("__MINGW_GNUC_PREREQ(16,0)"), false);
}

void TestCppPreprocessor::test_compare_cpp_version()
{
    CppPreprocessor preprocessor;
    preprocessor.resetForReuse();
    preprocessor.addHardDefineByLine("#define __cplusplus 199711L");
    QCOMPARE(preprocessor.evaluateIf("defined(__cplusplus)"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 201103L"), false);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 201402L"), false);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 201703L"), false);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 202002L"), false);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus > 202002L"), false);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus > 202302L"), false);

    preprocessor.resetForReuse();
    preprocessor.addHardDefineByLine("#define __cplusplus 201103L");
    QCOMPARE(preprocessor.evaluateIf("defined(__cplusplus)"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 201103L"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 201402L"), false);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 201703L"), false);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 202002L"), false);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus > 202002L"), false);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus > 202302L"), false);

    preprocessor.resetForReuse();
    preprocessor.addHardDefineByLine("#define __cplusplus 201402L");
    QCOMPARE(preprocessor.evaluateIf("defined(__cplusplus)"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 201103L"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 201402L"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 201703L"), false);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 202002L"), false);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus > 202002L"), false);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus > 202302L"), false);

    preprocessor.resetForReuse();
    preprocessor.addHardDefineByLine("#define __cplusplus 201703L");
    QCOMPARE(preprocessor.evaluateIf("defined(__cplusplus)"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 201103L"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 201402L"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 201703L"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 202002L"), false);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus > 202002L"), false);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus > 202302L"), false);


    preprocessor.resetForReuse();
    preprocessor.addHardDefineByLine("#define __cplusplus 202002L");
    QCOMPARE(preprocessor.evaluateIf("defined(__cplusplus)"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 201103L"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 201402L"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 201703L"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 202002L"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus > 202002L"), false);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus > 202302L"), false);

    preprocessor.resetForReuse();
    preprocessor.addHardDefineByLine("#define __cplusplus 202302L");
    QCOMPARE(preprocessor.evaluateIf("defined(__cplusplus)"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 201103L"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 201402L"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 201703L"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 202002L"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus > 202002L"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus > 202302L"), false);

    preprocessor.resetForReuse();
    preprocessor.addHardDefineByLine("#define __cplusplus 202400L");
    QCOMPARE(preprocessor.evaluateIf("defined(__cplusplus)"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 201103L"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 201402L"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 201703L"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus >= 202002L"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus > 202002L"), true);
    QCOMPARE(preprocessor.evaluateIf("__cplusplus > 202302L"), true);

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

QStringList TestCppPreprocessor::filterIncludes(const QStringList &text)
{
    QStringList result;
    foreach(const QString& s, text) {
        if (!s.startsWith("#include"))
            result.append(s);
    }
    return result;
}

QStringList TestCppPreprocessor::preprocessContent(CppPreprocessor &p, CppPreprocessor::Session &session, const QStringList &lines)
{
    p.setOnGetFileStream([&lines](const QString&, QStringList& out, int &){
        out = lines;
        return true;
    }, [](const QString &) { return 1; });
    p.preprocess(session, "/virtual/main.cpp");
    return session.result;
}

void TestCppPreprocessor::test_combine_backslash_trailing_space()
{
    // Current behavior is intentionally lenient: a backslash followed by
    // trailing spaces still splices the lines (the C standard requires the
    // backslash to be immediately followed by newline).
    QStringList text{"abc\\  ", "def"};
    CppPreprocessor::combineLinesEndingWithBackslash(text);
    QCOMPARE(text, QStringList({"abcdef", ""}));
}

void TestCppPreprocessor::test_combine_backslash_multiple()
{
    QStringList text{"a\\", "b\\", "c"};
    CppPreprocessor::combineLinesEndingWithBackslash(text);
    QCOMPARE(text, QStringList({"abc", "", ""}));
}

void TestCppPreprocessor::test_combine_backslash_last_line()
{
    // Backslash on the last line: nothing to merge with, line kept as-is.
    QStringList text{"abc\\"};
    CppPreprocessor::combineLinesEndingWithBackslash(text);
    QCOMPARE(text, QStringList({"abc\\"}));
}

void TestCppPreprocessor::test_combine_backslash_in_block_comment()
{
    // Line splicing happens before comment removal, so a block comment
    // split by a line continuation stays intact.
    QStringList text{"/* com\\", "ment */ int x;"};
    CppPreprocessor::combineLinesEndingWithBackslash(text);
    CppPreprocessor::replaceCommentsBySpaceChar(text);
    QCOMPARE(text, QStringList({"  int x;", ""}));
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
    QCOMPARE(p.getDefine(pSession, "X")->value, "1");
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
    QStringList result = preprocessContent(p, pSession, src);
    expectResultSnapshot(result, QStringList({
                 "#include /virtual/main.cpp:-1",
                 "int a;int b;",
                 "",
                 "int c;"}));
    QCOMPARE(result.count(), 1 + src.count());
}

void TestCppPreprocessor::test_comment_markers_inside_string()
{
    // Comment markers inside string literals must not start a comment.
    QStringList text{
        "const char* a = \"http://example\";",
        "const char* b = \"x/*y\";",
        "int c; // trailing"};
    CppPreprocessor::replaceCommentsBySpaceChar(text);
    QCOMPARE(text, QStringList({
                "const char* a = \"http://example\";",
                "const char* b = \"x/*y\";",
                "int c; "}));
}

void TestCppPreprocessor::test_escaped_quote_in_string()
{
    // An escaped quote must not terminate the string literal.
    QStringList text{
        "const char* s = \"a\\\"b\"; // c",
        "int x;"};
    CppPreprocessor::replaceCommentsBySpaceChar(text);
    QCOMPARE(text, QStringList({
                "const char* s = \"a\\\"b\"; ",
                "int x;"}));
}

void TestCppPreprocessor::test_char_literals()
{
    QStringList text{
        "char a = '\\'';",
        "char b = '\\\\';",
        "char c = '\\n';",
        "int d = 'ab'; // x"};
    CppPreprocessor::replaceCommentsBySpaceChar(text);
    QCOMPARE(text, QStringList({
                "char a = '\\'';",
                "char b = '\\\\';",
                "char c = '\\n';",
                "int d = 'ab'; "}));
}

void TestCppPreprocessor::test_quote_inside_comment()
{
    // A quote inside a block comment must not start a string literal.
    QStringList text{"/* \" */ int x; // y"};
    CppPreprocessor::replaceCommentsBySpaceChar(text);
    QCOMPARE(text, QStringList({"  int x; "}));
}

void TestCppPreprocessor::test_raw_string_basic()
{
    // The raw-string state terminates at the closing )delimiter"
    // sequence; comments after the raw string are stripped.
    QStringList text{
        "const char* s = R\"(x)\"; // trailing",
        "int y; // also kept"};
    CppPreprocessor::replaceCommentsBySpaceChar(text);
    QCOMPARE(text, QStringList({
                "const char* s = R\"(x)\"; ",
                "int y; "}));
}

void TestCppPreprocessor::test_raw_string_delimiter()
{
    // A custom delimiter is honored: the string only terminates at
    // )delim", so ')' alone does not close it.
    QStringList text{
        "const char* s = R\"delim(a ) still)delim\"; // c",
        "int y;"};
    CppPreprocessor::replaceCommentsBySpaceChar(text);
    QCOMPARE(text, QStringList({
                "const char* s = R\"delim(a ) still)delim\"; ",
                "int y;"}));
}

void TestCppPreprocessor::test_raw_string_with_comment_markers()
{
    // Comment-looking text inside a raw string is not a comment.
    // (Passes today, though only because the raw-string state never
    // terminates - see test_raw_string_basic.)
    QStringList text{
        "const char* s = R\"(a // not a comment)\";"};
    CppPreprocessor::replaceCommentsBySpaceChar(text);
    QCOMPARE(text, QStringList({
                "const char* s = R\"(a // not a comment)\";"}));
}

void TestCppPreprocessor::test_raw_string_multiline()
{
    // The raw-string state spans lines and terminates at the closing
    // sequence; comments after it are stripped.
    QStringList text{
        "const char* s = R\"(multi",
        "line)\";",
        "int z; // c"};
    CppPreprocessor::replaceCommentsBySpaceChar(text);
    QCOMPARE(text, QStringList({
                "const char* s = R\"(multi",
                "line)\";",
                "int z; "}));
}

void TestCppPreprocessor::test_raw_string_after_identifier()
{
    // A bare R"..." starts a raw string; an 'R' inside an identifier
    // (COLORR) does not, and the regular string after it is handled
    // normally (its comment is stripped).
    QStringList text{
        "const char* a = R\"(x)\";",
        "const char* b = COLORR\"(y)\"; // c"};
    CppPreprocessor::replaceCommentsBySpaceChar(text);
    QCOMPARE(text, QStringList({
                "const char* a = R\"(x)\";",
                "const char* b = COLORR\"(y)\"; "}));
}

void TestCppPreprocessor::test_macro_not_expanded_in_string()
{
    CppPreprocessor p;
    p.addHardDefineByLine("#define X 1");
    QCOMPARE(p.expandMacros("const char* s = \"X\";"),
             "const char* s = \"X\";");
    QCOMPARE(p.expandMacros("char c = 'X';"),
             "char c = 'X';");
    QCOMPARE(p.expandMacros("int a = X;"),
             "int a = 1;");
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
    // PINNED: the argument is trimmed but internal whitespace runs are
    // not collapsed (the C standard requires each whitespace sequence to
    // become a single space).
    CppPreprocessor p;
    p.addHardDefineByLine("#define S(x) #x");
    QCOMPARE(p.expandMacros("S(a  b)"), "\"a  b\"");
}

void TestCppPreprocessor::test_stringize_escaping()
{
    // The stringize operator escapes backslashes and quotes in the
    // argument's spelling. An unterminated quote in the argument list is
    // ill-formed input (real compilers reject it); the macro is then
    // deliberately left unexpanded.
    CppPreprocessor p;
    p.addHardDefineByLine("#define S(x) #x");
    QCOMPARE(p.expandMacros("S(a\"b)"), "S(a\"b)");
    QCOMPARE(p.expandMacros("S(a\\b)"), "\"a\\\\b\"");
    QCOMPARE(p.expandMacros("S(\"q\")"), "\"\\\"q\\\"\"");
}

void TestCppPreprocessor::test_token_paste_edges()
{
    // PINNED: '##' at the start/end of the macro body degenerates to
    // plain argument substitution.
    CppPreprocessor p;
    p.addHardDefineByLine("#define P(a) ##a");
    p.addHardDefineByLine("#define Q(a) a##");
    QCOMPARE(p.expandMacros("P(x)"), "x");
    QCOMPARE(p.expandMacros("Q(x)"), "x");
}

void TestCppPreprocessor::test_token_paste_chain()
{
    // Consecutive '##' operators chain the arguments together.
    CppPreprocessor p;
    p.addHardDefineByLine("#define CAT3(a,b,c) a##b##c");
    QCOMPARE(p.expandMacros("CAT3(x,y,z)"), "xyz");
}

void TestCppPreprocessor::test_named_args_with_varargs()
{
    // Named parameters and __VA_ARGS__ can be mixed.
    CppPreprocessor p;
    p.addHardDefineByLine("#define LOG(fmt, ...) printf(fmt, __VA_ARGS__)");
    QCOMPARE(p.expandMacros("LOG(\"%d\", 1)"), "printf(\"%d\", 1)");
}

void TestCppPreprocessor::test_args_comma_in_parens()
{
    // Commas inside parentheses do not split macro arguments.
    CppPreprocessor p;
    p.addHardDefineByLine("#define F(a,b) a+b");
    QCOMPARE(p.expandMacros("F((1,2),3)"), "(1,2)+3");
}

void TestCppPreprocessor::test_args_comma_in_braces_and_brackets()
{
    CppPreprocessor p;
    p.addHardDefineByLine("#define SECOND(a,b) b");
    QCOMPARE(p.expandMacros("SECOND({1,2})"), "2}");
    QCOMPARE(p.expandMacros("SECOND([1,2])"), "2]");
    QCOMPARE(p.expandMacros("SECOND((1,2),3)"), "3");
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
    QCOMPARE(p.expandMacros("F(std::pair<int,int>, 3)"), "F(std::pair<int,int>, 3)");
    QCOMPARE(p.expandMacros("F(1)"), "F(1)");
    QCOMPARE(p.expandMacros("F(1,2)"), "1+2");
}

void TestCppPreprocessor::test_zero_param_macro()
{
    // A zero-parameter macro invoked with empty parentheses expands;
    // non-empty parentheses are a mismatch and stay unexpanded.
    CppPreprocessor p;
    p.addHardDefineByLine("#define Z() 42");
    QCOMPARE(p.expandMacros("Z()"), "42");
    QCOMPARE(p.expandMacros("Z(1)"), "Z(1)");
}

void TestCppPreprocessor::test_empty_args()
{
    CppPreprocessor p;
    p.addHardDefineByLine("#define F(a,b) a+b");
    QCOMPARE(p.expandMacros("F(,)"), "+");
}

void TestCppPreprocessor::test_empty_varargs()
{
    // The space before '#' is kept (stringize). Variadic arguments may be empty.
    CppPreprocessor p;
    p.addHardDefineByLine("#define OUTER(...) WORD #__VA_ARGS__");
    QCOMPARE(p.expandMacros("OUTER()"), "WORD \"\"");
    QCOMPARE(p.expandMacros("OUTER(x)"), "WORD \"x\"");
}

void TestCppPreprocessor::test_chain_rescan_object_to_function()
{
    // An object-like macro expanding to a function-like macro name is
    // rescanned (ISO 6.10.3.4) and the function-like macro is expanded.
    CppPreprocessor p;
    p.addHardDefineByLine("#define A B");
    p.addHardDefineByLine("#define B(x) x+1");
    QCOMPARE(p.expandMacros("A(5)"), "5+1");
}

void TestCppPreprocessor::test_mutual_recursion_function_macros()
{
    // Mutual recursion is terminated by the ignore-set (there is no
    // depth limit; MAX_DEFINE_EXPAND_DEPTH is unused).
    CppPreprocessor p;
    p.addHardDefineByLine("#define F(x) G(x)");
    p.addHardDefineByLine("#define G(x) F(x)");
    QCOMPARE(p.expandMacros("F(1)"), "F(1)");
}

void TestCppPreprocessor::test_redefine_overwrites()
{
    CppPreprocessor p;
    p.addHardDefineByLine("#define X 1");
    p.addHardDefineByLine("#define X 2");
    QCOMPARE(p.expandMacros("X"), "2");
}

void TestCppPreprocessor::test_empty_body_macro()
{
    // An empty-body object macro expands to nothing; the surrounding
    // spaces are both kept.
    CppPreprocessor p;
    p.addHardDefineByLine("#define E");
    QCOMPARE(p.expandMacros("a E b"), "a  b");
    QCOMPARE(p.expandMacros("E"), "");
}

void TestCppPreprocessor::test_macro_word_boundaries()
{
    // Macros only expand as whole identifiers.
    CppPreprocessor p;
    p.addHardDefineByLine("#define N 12");
    QCOMPARE(p.expandMacros("x N y"), "x 12 y");
    QCOMPARE(p.expandMacros("NxN"), "NxN");
    QCOMPARE(p.expandMacros("N12"), "N12");
    QCOMPARE(p.expandMacros("N N"), "12 12");
}

void TestCppPreprocessor::test_if_undefined_identifier()
{
    // Per the C++ standard, identifiers left over after macro expansion
    // evaluate to 0 (and true/false to 1/0). They were once kept
    // verbatim, breaking evaluation (e.g. "UNDEFINED == 0" was false).
    CppPreprocessor p;
    QCOMPARE(p.evaluateIf("UNDEFINED"), false);
    QCOMPARE(p.evaluateIf("UNDEFINED == 0"), true);
    QCOMPARE(p.evaluateIf("UNDEFINED == 1"), false);
    QCOMPARE(p.evaluateIf("!defined(UNDEFINED)"), true);
    QCOMPARE(p.evaluateIf("true"), true);
    QCOMPARE(p.evaluateIf("false"), false);
}

void TestCppPreprocessor::test_nested_branches()
{
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    QStringList result = preprocessContent(p, pSession, {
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
    QVERIFY(fileInfo->isLineVisible(3));
    QVERIFY(!fileInfo->isLineVisible(6));
    QVERIFY(!fileInfo->isLineVisible(7));
    // Regression: the visibility restore point was once recorded one
    // line early after #else/#elif, so the last content line of a false
    // branch was reported visible (the branch map is what the editor
    // uses to gray out inactive code).
    QVERIFY(fileInfo->isLineVisible(8));
    QVERIFY(fileInfo->isLineVisible(9));
    QVERIFY(fileInfo->isLineVisible(15));
}

void TestCppPreprocessor::test_define_in_false_branch()
{
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    QStringList result = preprocessContent(p, pSession, {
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
    QVERIFY(!p.getDefine(pSession, "X"));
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
    QVERIFY(p.getDefine(pSession, "WIN"));
    QVERIFY(!p.getDefine(pSession, "LOSE2"));
    QVERIFY(!p.getDefine(pSession, "LOSE3"));
    QVERIFY(!p.getDefine(pSession, "LOSE4"));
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
    QCOMPARE(p.evaluateIf("1 and 1"), true);
    QCOMPARE(p.evaluateIf("1 and 0"), false);
    QCOMPARE(p.evaluateIf("0 or 1"), true);
    QCOMPARE(p.evaluateIf("0 or 0"), false);
    // the full set of C++ alternative tokens (iso646 keywords)
    QCOMPARE(p.evaluateIf("not 0"), true);
    QCOMPARE(p.evaluateIf("not 1"), false);
    QCOMPARE(p.evaluateIf("(3 bitand 1) == 1"), true);
    QCOMPARE(p.evaluateIf("(2 bitor 1) == 3"), true);
    QCOMPARE(p.evaluateIf("compl 0 == -1"), true);
    QCOMPARE(p.evaluateIf("(3 xor 1) == 2"), true);
    QCOMPARE(p.evaluateIf("1 not_eq 0"), true);
    QCOMPARE(p.evaluateIf("not defined(SOMETHING)"), true);
}

void TestCppPreprocessor::test_char_constant_in_if()
{
    // Character constants in #if expressions evaluate to their code
    // point (they were once unsupported and always evaluated false),
    // and identifiers inside them are not macro-expanded.
    CppPreprocessor p;
    QCOMPARE(p.evaluateIf("'a' == 97"), true);
    QCOMPARE(p.evaluateIf("'a'"), true);
    QCOMPARE(p.evaluateIf("'z' != 'a'"), true);
    QCOMPARE(p.evaluateIf("'a' == 'a'"), true);
    QCOMPARE(p.evaluateIf("'\\n' == 10"), true);
    QCOMPARE(p.evaluateIf("'a' == \"a\""), false);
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
    QCOMPARE(p.evaluateIf("__cplusplus >= 202302L"), true);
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

void TestCppPreprocessor::test_elifdef_elifndef_unsupported()
{
    // PINNED (suspect, phase 0.5 review): when the compiler predates
    // C++23, the #elifdef/#elifndef handlers do nothing at all - the
    // branch stack is left untouched, so the enclosing #if branch stays
    // in effect and a following #else matches that #if instead.
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    p.addHardDefineByLine("#define __cplusplus 202002L");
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
                 "",
                 "",
                 "int d;",
                 "",
                 "int e;"}));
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
    QVERIFY(!p.getDefine(pSession, "X"));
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
    QVERIFY(p.getDefine(pSession, "X"));
}

void TestCppPreprocessor::test_unicode_and_dollar_macros()
{
    CppPreprocessor p;
    p.addHardDefineByLine("#define $VALUE 7");
    p.addHardDefineByLine("#define 中文(参数) 参数 + $VALUE");
    QCOMPARE(p.expandMacros("中文(1)"), "1 + 7");
    const QString deseret = QString::fromUcs4(U"\U00010400");
    p.addHardDefineByLine("#define " + deseret + "(参数) 参数 + $VALUE");
    QCOMPARE(p.expandMacros(deseret + "(2)"), "2 + 7");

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
        p.preprocess(pSession, absPath);
        QStringList result = pSession.result;
        for (QString& line : result)
            line.replace(absPath, "<PATH>");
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
    const QStringList result = preprocessContent(p, session, codeLines);
    return PreprocessorTest::fromLegacyResult(result);
}

void TestCppPreprocessor::expectMacroCodeTokens(const QStringList &defineLines,
                                                const QString &codeLine,
                                                const QStringList &expectedTokens)
{
    const auto snapshot = runMacroPipeline(defineLines, {codeLine});
    QCOMPARE(PreprocessorTest::codeTokenTexts(snapshot.tokens), expectedTokens);
    QCOMPARE(snapshot.layout.lines.size(), 2);
}

void TestCppPreprocessor::test_token_comment_markers_in_literals()
{
    CppPreprocessor p;
    CppPreprocessor::Session pSession;
    const QStringList result = preprocessContent(p, pSession, {
        "const char* a = \"http://example\";",
        "const char* b = \"x/*y\";",
        "const char* c = \"a\\\"b\"; // c",
        "char d = '\\'';",
        "char e = '\\\\';",
        "char f = '\\n';",
        "/* quote \" inside */ int x;"
    });
    const QStringList tokens = PreprocessorTest::codeTokenTexts(
                PreprocessorTest::fromLegacyResult(result).tokens);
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
    const QStringList result = preprocessContent(p, pSession, {
        "const char* a = R\"(x)\";",
        "const char* b = R\"delim(a ) still)delim\";",
        "const char* c = LR\"(u)\" + uR\"(v)\" + UR\"(w)\" + u8R\"(z)\";",
        "const char* d = R\"(multi",
        "line)\";"
    });
    const PreprocessorTest::TokenSnapshot allTokens =
            PreprocessorTest::fromLegacyResult(result).tokens;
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
    QCOMPARE(layoutSnap.layout.lines.value(1), QStringLiteral("  int\t x  =  12 + 1;  "));

    const auto multi = runMacroPipeline({"#define F(x) x+1"},
                                        {"int a = F(", "2);", "int b;"});
    QCOMPARE(multi.layout.lines, QStringList({
        "#include /virtual/main.cpp:-1", "int a = 2+1;", "", "int b;"}));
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
    expectMacroCodeTokens({"#define S(x) #x"}, "S(a  b)", {"\"a  b\""});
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
    QVERIFY(p.evaluateIf("defined(X)"));
    QVERIFY(!p.evaluateIf("defined(Y)"));
    QVERIFY(p.evaluateIf("defined X"));
    QVERIFY(!p.evaluateIf("UNDEFINED"));
    QVERIFY(p.evaluateIf("UNDEFINED == 0"));
    QVERIFY(p.evaluateIf("true"));
    QVERIFY(!p.evaluateIf("false"));
    QVERIFY(p.evaluateIf("X && MIN(1,2)"));
    QVERIFY(p.evaluateIf("1 and 1"));
    QVERIFY(!p.evaluateIf("1 and 0"));
}

void TestCppPreprocessor::test_stringize_comment_separator()
{
    expectMacroCodeTokens({"#define S(x) #x"}, "S(a/* c */b)", {"\"a b\""});
    expectMacroCodeTokens({"#define S(x) #x"}, "S(a /* c */ b)", {"\"a   b\""});
}
