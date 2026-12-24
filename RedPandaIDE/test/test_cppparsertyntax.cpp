#include <QTest>
#include <QTemporaryDir>
#include "test_cppparsertyntax.h"

void TestCppParserSyntax::test_identifier_syntax()
{
    parseSyntaxResource(mParser, "identifiers.cpp");
    auto check = [&](const QString &name, StatementKind kind) {
        PStatement statement = mParser->findStatement(name);
        QVERIFY2(statement, qPrintable(name));
        QCOMPARE(statement->kind, kind);
    };
    check("$tagState", StatementKind::EnumType);
    check("$State", StatementKind::Typedef);
    check("$idle", StatementKind::Enum);
    check("变量", StatementKind::Enum);
    check("$value", StatementKind::Variable);
    check("变量值", StatementKind::Variable);
    check("$get$value", StatementKind::Function);
    check(QString::fromUcs4(U"\U00010400") + "value", StatementKind::Variable);
    QVERIFY(mParser->findStatement(QString::fromUtf8("a\xCC\x81")));
    QVERIFY(mParser->findStatement(QString(QChar(0x2118)) + "value"));
    QVERIFY(mParser->findStatement(QString::fromUtf8("a\xC2\xB7value")));
}

void TestCppParserSyntax::test_cppreference_declarator_syntax()
{
    parseSyntaxResource(mParser, "declarators.cpp");
    PStatement statement = mParser->findStatement("a");
    QVERIFY(statement);
    QCOMPARE(statement->kind, StatementKind::Variable);
    QCOMPARE(statementType(statement), "int");

    statement = mParser->findStatement("p");
    QVERIFY(statement);
    QCOMPARE(statementType(statement), "int *");

    QVERIFY(mParser->findStatement("f"));
    statement = mParser->findStatement("pf");
    QVERIFY(statement);
    QVERIFY(statement->properties & StatementProperty::FunctionPointer);

    for (const char *name : {"S::f", "S::g", "complex_parameters", "complex_defaults",
                             "unnamed_parameters", "fpif", "trailing_noexcept",
                             "printf_like", "variadic_template"}) {
        QVERIFY2(mParser->findStatement(QString::fromLatin1(name)), name);
    }
}

void TestCppParserSyntax::test_cppreference_function_syntax()
{
    parseSyntaxResource(mParser, "functions.cpp");
    PStatement f1 = mParser->findStatement("f1");
    QVERIFY(f1);
    QCOMPARE(statementDeclarationForNavigation(f1, QString()).range.start.line, 9);
    QCOMPARE(f1->definition.range.start.line, 31);
    for (const char *name : {"f0", "f1", "fp03", "fp11", "main", "f2"}) {
        QVERIFY2(mParser->findStatement(QString::fromLatin1(name)), name);
    }
    PStatement deleted = mParser->findStatement("bar");
    QVERIFY(deleted);
    QVERIFY(!statementHasDefinition(deleted));
    QVERIFY(!deleted->declarations.isEmpty());
    QCOMPARE(mParser->findStatement("f0")->kind, StatementKind::Function);
    QCOMPARE(mParser->findStatement("fp03")->kind, StatementKind::Function);
    QCOMPARE(mParser->findStatement("fp11")->kind, StatementKind::Function);
}

void TestCppParserSyntax::test_cppreference_class_syntax()
{
    parseSyntaxResource(mParser, "classes.cpp");
    PStatement d1 = mParser->findStatement("S::d1");
    QVERIFY(d1);
    QCOMPARE(d1->definition.range.start.line, 7);
    for (const char *name : {
             "S::d1", "S::a", "S::d2", "S::f1", "S::d3", "S::d4", "S::f2",
             "S::NORTH", "S::NestedS", "S::NestedS::s", "S::d5", "S::d6",
             "S::value_type", "S::pointer_type", "M::M", "M::operator()",
             "Base::d", "Derived::d", "MemberTemplates::f",
             "MemberTemplates::NestedS", "MemberTemplates::NestedS::s",
             "ElaboratedNode::value", "ElaboratedNode::next", "elaboratedValue",
             "TypedefNode", "TypedefNode::value", "TypedefNode::next", "PTypedefNode",
             "ForwardTypedef", "TypedefUnion", "TypedefUnion::value",
             "TypedefEnum", "TypedefEnumerator", "UsingElaboratedNode",
             "UsingElaboratedNode::value"}) {
        QVERIFY2(mParser->findStatement(QString::fromLatin1(name)), name);
    }
}

void TestCppParserSyntax::test_cppreference_template_syntax()
{
    parseSyntaxResource(mParser, "templates.cpp");
    for (const char *name : {"vec::vector", "A", "A::f", "A<MyClass>", "Ptr",
                             "S::f", "S::NestedS", "S::NestedS::s", "f", "X", "T5"}) {
        QVERIFY2(mParser->findStatement(QString::fromLatin1(name)), name);
    }
}

void TestCppParserSyntax::test_cppreference_enum_syntax()
{
    parseSyntaxResource(mParser, "enums.cpp");
    for (const char *name : {"smallenum", "color", "red", "yellow", "green", "blue",
                             "altitude", "altitude::high", "altitude::low", "d", "e", "f",
                             "E11", "E11::x", "E11::y", "E98::x", "N98::x", "S98::x",
                             "cxx20::long_long_long_name", "cxx20::using_enum_demo"}) {
        QVERIFY2(mParser->findStatement(QString::fromLatin1(name)), name);
    }
    QCOMPARE(std::dynamic_pointer_cast<Statement>(mParser->findStatement("green"))->value, "20");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(mParser->findStatement("blue"))->value, "21");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(mParser->findStatement("d"))->value, "0");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(mParser->findStatement("e"))->value, "1");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(mParser->findStatement("f"))->value, "3");
}

void TestCppParserSyntax::test_cppreference_namespace_syntax()
{
    parseSyntaxResource(mParser, "namespaces.cpp");
    for (const char *name : {"Q::V", "Q::V::C", "Q::V::C::m", "Q::V::f", "Q::V::h",
                             "A::B::C", "A::B::C::nested_value", "Lib::Lib_1",
                             "Lib::Lib_1::A", "Lib::Lib_1::g", "Lib::A<MyClass>",
                             "unnamed_value"}) {
        QVERIFY2(mParser->findStatement(QString::fromLatin1(name)), name);
    }
}

void TestCppParserSyntax::test_cppreference_lambda_syntax()
{
    QString file = parseSyntaxResource(mParser, "lambdas.cpp");
    QVERIFY(mParser->findStatement("main"));
    QCOMPARE(mParser->findStatementOf(file, "x", 5)->definition.range.start.line, 5);
    for (const char *name : {"x", "simple", "func1", "func2",
                             "nth_fibonacci", "generic", "y"}) {
        QVERIFY2(mParser->findStatementOf(file, QString::fromLatin1(name), 5), name);
    }
    QCOMPARE(mParser->findStatementOf(file, "func1", 5)->kind, StatementKind::Variable);
    QCOMPARE(mParser->findStatementOf(file, "generic", 5)->kind, StatementKind::Variable);
}

void TestCppParserSyntax::test_cppreference_structured_binding_syntax()
{
    QString file = parseSyntaxResource(mParser, "structured_bindings.cpp");
    QVERIFY(mParser->findStatement("main"));
    QVERIFY(mParser->findStatementOf(file, "myset", 6));
    QCOMPARE(mParser->findStatementOf(file, "myset", 6)->definition.range.start.line, 6);
    QVERIFY(mParser->findStatementOf(file, "iter", 8));
    QVERIFY(mParser->findStatementOf(file, "success", 8));
    QVERIFY(mParser->findStatementOf(file, "BitFields", 12));
    for (const char *name : {"b", "d", "p", "q"}) {
        QVERIFY2(mParser->findStatementOf(file, QString::fromLatin1(name), 18), name);
    }
    QVERIFY(mParser->findStatementOf(file, "s", 26));
}

void TestCppParserSyntax::test_cppreference_range_for_syntax()
{
    QString file = parseSyntaxResource(mParser, "range_for.cpp");
    QVERIFY(mParser->findStatement("main"));
    QVERIFY(mParser->findStatementOf(file, "v", 5));
    QVERIFY(mParser->findStatementOf(file, "cv", 11));
    QVERIFY(mParser->findStatementOf(file, "a", 16));
    QVERIFY(mParser->findStatementOf(file, "i", 7));
    QVERIFY(mParser->findStatementOf(file, "n", 14));
    QVERIFY(mParser->findStatementOf(file, "elem_t", 23));
    QCOMPARE(std::dynamic_pointer_cast<Statement>(mParser->findStatementOf(file, "v", 5))->typeInfo.qualifiedNameText,
             "std::vector<int>");
    QCOMPARE(statementType(mParser->findStatementOf(file, "v", 5)), "std::vector<int>");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(mParser->findStatementOf(file, "a", 16))->args, "[]");
}

void TestCppParserSyntax::test_gnu_attributes_before_function_declarations()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString file = tmp.filePath("attributes.cpp");
    QVERIFY(writeLines(file, {
        "__attribute__((__format__(__gnu_printf__,1,2))) __attribute__((__nonnull__(1)))",
        "int global_print(const char *__restrict format, ...);",
        "extern \"C++\" {",
        "__attribute__((__format__(__gnu_printf__,1,2))) __attribute__((__nonnull__(1)))",
        "int block_print(const char *format, ...);",
        "}",
        "extern \"C\" {",
        "__attribute__((__format__(__gnu_printf__,1,2))) __attribute__((__nonnull__(1)))",
        "int c_print(const char *__restrict__ format, ...);",
        "}"
    }));
    CppParser::parseFileBlocking(mParser, file, "");

    for (const char *name : {"global_print", "block_print", "c_print"}) {
        PStatement statement = mParser->findStatement(QString::fromLatin1(name));
        QVERIFY2(statement, name);
        QCOMPARE(statement->kind, StatementKind::Function);
        QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,
                 "(const char *format,...)");
        QVERIFY(statement->properties.testFlag(StatementProperty::Variadic));
        QVERIFY(statementHasParameters(statement));
        QCOMPARE(statementFunctionParameters(statement),
                 QStringList({"const char *format", "..."}));
    }
}

void TestCppParserSyntax::test_gnu_declaration_extensions_data()
{
    QTest::addColumn<QString>("declaration");
    QTest::addColumn<QString>("symbol");
    QTest::addColumn<QString>("expectedType");
    QTest::addColumn<int>("expectedKind");
    QTest::addColumn<bool>("expectedInline");
    QTest::addColumn<bool>("expectedVolatile");
    QTest::addColumn<bool>("clangOnly");

    QTest::newRow("inline-long")
            << "__inline__ int function();" << "function" << "int"
            << static_cast<int>(StatementKind::Function) << true << false << false;
    QTest::newRow("inline-short")
            << "__inline int function();" << "function" << "int"
            << static_cast<int>(StatementKind::Function) << true << false << false;
    QTest::newRow("volatile")
            << "__volatile__ int value;" << "value" << "volatile int"
            << static_cast<int>(StatementKind::Variable) << false << true << false;
    QTest::newRow("decltype-standard-control")
            << "decltype(1) inferred;" << "inferred" << "int"
            << static_cast<int>(StatementKind::Variable) << false << false << false;
    QTest::newRow("typeof")
            << "__typeof__(1) inferred;" << "inferred" << "int"
            << static_cast<int>(StatementKind::Variable) << false << false << false;
    QTest::newRow("typeof-short")
            << "__typeof(1) inferred;" << "inferred" << "int"
            << static_cast<int>(StatementKind::Variable) << false << false << false;
    QTest::newRow("declspec")
            << "__declspec(noinline) int function();" << "function" << "int"
            << static_cast<int>(StatementKind::Function) << false << false << false;
    QTest::newRow("cdecl")
            << "__cdecl int function();" << "function" << "int"
            << static_cast<int>(StatementKind::Function) << false << false << false;
    QTest::newRow("stdcall")
            << "__stdcall int function();" << "function" << "int"
            << static_cast<int>(StatementKind::Function) << false << false << false;
    QTest::newRow("thiscall")
            << "__thiscall int function();" << "function" << "int"
            << static_cast<int>(StatementKind::Function) << false << false << false;
    QTest::newRow("fastcall")
            << "__fastcall int function();" << "function" << "int"
            << static_cast<int>(StatementKind::Function) << false << false << false;
    QTest::newRow("vectorcall")
            << "__vectorcall int function();" << "function" << "int"
            << static_cast<int>(StatementKind::Function) << false << false << true;
    QTest::newRow("forceinline")
            << "__forceinline int function();" << "function" << "int"
            << static_cast<int>(StatementKind::Function) << true << false << true;
    QTest::newRow("ptr64")
            << "int *__ptr64 value;" << "value" << "int *"
            << static_cast<int>(StatementKind::Variable) << false << false << true;
    QTest::newRow("unaligned")
            << "__unaligned int value;" << "value" << "int"
            << static_cast<int>(StatementKind::Variable) << false << false << true;
    QTest::newRow("asm-label")
            << "int function() __asm__(\"label\");" << "function" << "int"
            << static_cast<int>(StatementKind::Function) << false << false << false;
}

void TestCppParserSyntax::test_gnu_declaration_extensions()
{
    QFETCH(QString, declaration);
    QFETCH(QString, symbol);
    QFETCH(QString, expectedType);
    QFETCH(int, expectedKind);
    QFETCH(bool, expectedInline);
    QFETCH(bool, expectedVolatile);
    QFETCH(bool, clangOnly);

    for (CppCompilerType compilerType : {CppCompilerType::GCC, CppCompilerType::Clang}) {
        init_parser();
        if (compilerType == CppCompilerType::Clang)
            mParser->addHardDefineByLine("#define __clang__ 1");
        QCOMPARE(mParser->parsingOptions().compilerType, compilerType);
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QString file = tmp.filePath("extension.cpp");
        QVERIFY(writeLines(file, {declaration}));
        CppParser::parseFileBlocking(mParser, file, "");

        PStatement statement = mParser->findStatement(symbol);
        if (compilerType == CppCompilerType::GCC && clangOnly) {
            if (!statement)
                continue;
            auto normal = std::dynamic_pointer_cast<Statement>(statement);
            QVERIFY(normal);
            QVERIFY(statementType(statement) != expectedType);
            if (expectedInline)
                QVERIFY(!normal->declSpecifierProperties.testFlag(DeclSpecifierProperty::Inline));
            if (expectedVolatile)
                QVERIFY(!normal->typeInfo.qualifiers.testFlag(TypeQualifier::Volatile));
            continue;
        }
        QVERIFY(statement);
        QCOMPARE(static_cast<int>(statement->kind), expectedKind);
        if (declaration.contains("decltype") || declaration.contains("__typeof")) {
            CppTokenizer tokenizer;
            tokenizer.tokenize({symbol});
            EvalResult result = mParser->evalExpression(file, tokenizer.tokens(), nullptr);
            QVERIFY(result.isValid());
            QCOMPARE(result.type.toString(), expectedType);
        } else {
            QCOMPARE(statementType(statement), expectedType);
        }
        auto normal = std::dynamic_pointer_cast<Statement>(statement);
        QCOMPARE(normal->declSpecifierProperties.testFlag(DeclSpecifierProperty::Inline),
                 expectedInline);
        QCOMPARE(normal->typeInfo.qualifiers.testFlag(TypeQualifier::Volatile),
                 expectedVolatile);
        if (declaration.contains("__asm__"))
            QVERIFY(!mParser->findStatement("__asm__"));
    }
}

void TestCppParserSyntax::test_gnu_alignof_expressions_data()
{
    QTest::addColumn<QString>("expression");
    QTest::newRow("standard-control") << "alignof(int)";
    QTest::newRow("gnu-long") << "__alignof__(int)";
    QTest::newRow("gnu-short") << "__alignof(int)";
}

void TestCppParserSyntax::test_gnu_alignof_expressions()
{
    QFETCH(QString, expression);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString file = tmp.filePath("alignof.cpp");
    QVERIFY(writeLines(file, {"int value;"}));
    CppParser::parseFileBlocking(mParser, file, "");

    CppTokenizer tokenizer;
    tokenizer.tokenize({expression});
    EvalResult result = mParser->evalExpression(file, tokenizer.tokens(), nullptr);
    QVERIFY(result.isValid());
    QCOMPARE(result.type.qualifiedName, "std::size_t");
}

void TestCppParserSyntax::test_gnu_builtin_type_expressions_data()
{
    QTest::addColumn<QString>("declaration");
    QTest::addColumn<QString>("expression");
    QTest::addColumn<QString>("expectedType");
    QTest::newRow("int128") << "__int128 value;" << "value + 1" << "__int128";
    QTest::newRow("signed-int128") << "signed __int128 value;" << "value + 1" << "__int128";
    QTest::newRow("signed-int128-reversed")
            << "__int128 signed value;" << "value + 1" << "__int128";
    QTest::newRow("unsigned-int128") << "unsigned __int128 value;" << "value + 1"
                                     << "unsigned __int128";
    QTest::newRow("unsigned-int128-reversed")
            << "__int128 unsigned value;" << "value + 1" << "unsigned __int128";
    QTest::newRow("float128") << "__float128 value;" << "value + 1.0" << "__float128";
    QTest::newRow("float128-long-double")
            << "__float128 value; long double other;" << "value + other" << "__float128";
    QTest::newRow("complex-gnu") << "__complex__ double value;" << "value + 1.0"
                                  << "double _Complex";
    QTest::newRow("complex-gnu-reversed") << "double __complex__ value;" << "value + 1.0"
                                           << "double _Complex";
    QTest::newRow("complex-standard-control") << "_Complex double value;" << "value + 1.0"
                                                << "double _Complex";
    QTest::newRow("complex-mixed-real")
            << "__complex__ double value; long double other;" << "value + other"
            << "long double _Complex";
    QTest::newRow("complex-integer-floating")
            << "__complex__ int value; float other;" << "value + other" << "float _Complex";
}

void TestCppParserSyntax::test_gnu_builtin_type_expressions()
{
    QFETCH(QString, declaration);
    QFETCH(QString, expression);
    QFETCH(QString, expectedType);
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString file = tmp.filePath("builtin_type.cpp");
    QVERIFY(writeLines(file, {declaration}));
    CppParser::parseFileBlocking(mParser, file, "");
    QVERIFY(mParser->findStatement("value"));

    CppTokenizer tokenizer;
    tokenizer.tokenize({expression});
    EvalResult result = mParser->evalExpression(file, tokenizer.tokens(), nullptr);
    QVERIFY(result.isValid());
    QCOMPARE(result.type.toString(), expectedType);
}

void TestCppParserSyntax::test_cppreference_ranges_syntax()
{
    QString file = parseSyntaxResource(mParser, "ranges.cpp");
    QVERIFY(mParser->findStatement("filter_example"));
    QVERIFY(mParser->findStatement("join_example"));
    QVERIFY(mParser->findStatementOf(file, "even", 9));
    QVERIFY(mParser->findStatementOf(file, "square", 9));
    QVERIFY(mParser->findStatementOf(file, "i", 12));
    QVERIFY(mParser->findStatementOf(file, "bits", 22));
    QVERIFY(mParser->findStatementOf(file, "c", 23));
    QVERIFY(mParser->findStatementOf(file, "vv", 25));
    QVERIFY(mParser->findStatementOf(file, "value", 26));
}
