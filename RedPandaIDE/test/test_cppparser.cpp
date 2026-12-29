#include <QTest>
#include <atomic>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QDir>
#include <qt_utils/utils.h>
#include "test_cppparser.h"
#include "src/parser/cpptyperesolver.h"

void TestCppParser::test_parse_var()
{
    mParser->setOnGetFileStream([](const QString& filename, QStringList& buffer, int &){
        buffer=QStringList({
                               "int xxx=10;"
                           });
           return true;
                                }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser,"text.cpp","");
    QCOMPARE(mParser->statementList().count(),1);
    PStatement statement = mParser->findStatement("xxx");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"xxx");
    QCOMPARE(statement->kind,StatementKind::Variable);

}

void TestCppParser::test_global_variable_reference_scope()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "int ttt;",
            "",
            "int main() {",
            "    return ttt;",
            "}"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    QCOMPARE(mParser->statementList().count(), 3);
    QVERIFY(!mParser->findStatement("main::ttt"));
    PStatement declaration = mParser->findStatement("ttt");
    QVERIFY(declaration);
    QVERIFY(statementHasDefinition(declaration));
    QCOMPARE(declaration->definition.fileName, "text.cpp");
    QVERIFY(declaration->declarations.isEmpty());
    PStatement reference = mParser->findStatementOf("text.cpp", QStringList{"ttt"}, 3, 0);
    QVERIFY(reference);
    QCOMPARE(reference, declaration);
    QCOMPARE(reference->scope, StatementScope::Global);
    QCOMPARE(getKindOfStatement(reference), StatementKind::GlobalVariable);
}

void TestCppParser::test_include_visibility()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QString header = dir.filePath("project.h");
    QString main = dir.filePath("main.cpp");
    QVERIFY(writeLines(header, {"class Bar {};"}));
    QVERIFY(writeLines(main, {"#include \"project.h\"", "Bar value;"}));
    CppParser::parseFileBlocking(mParser, main, "");

    QVERIFY(mParser->getIncludedFiles(main).contains(header));
    PStatement statement = mParser->findStatementOf(main, QStringList{"Bar"}, 1, 0);
    QVERIFY(statement);
    QCOMPARE(statement->fullName, "Bar");
    QCOMPARE(statementDefinitionForNavigation(statement).fileName, header);
    QCOMPARE(statementDefinitionForNavigation(statement).range.start.line, 0);
    QCOMPARE(statementDefinitionForNavigation(statement).range.start.column, 0);
}

void TestCppParser::test_class_forward_declaration_merges_with_definition()
{
    for (bool forwardFirst : {true, false}) {
        init_parser();
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QString declaration = dir.filePath("declare.h");
        QString otherDeclaration = dir.filePath("declare_other.h");
        QString definition = dir.filePath("define.h");
        QString main = dir.filePath("main.cpp");
        QVERIFY(writeLines(declaration, {"class Foo;"}));
        QVERIFY(writeLines(otherDeclaration, {"class Foo;"}));
        QVERIFY(writeLines(definition, {"class Foo {};"}));
        QStringList includes = forwardFirst
                ? QStringList{"#include \"declare.h\"", "#include \"declare_other.h\"",
                              "#include \"define.h\""}
                : QStringList{"#include \"define.h\"", "#include \"declare.h\"",
                              "#include \"declare_other.h\""};
        QVERIFY(writeLines(main, includes));
        CppParser::parseFileBlocking(mParser, main, "");

        QCOMPARE(mParser->statementList().childrenStatements().values("Foo").size(), 1);
        PStatement statement = mParser->findStatement("Foo");
        QVERIFY(statement && statementHasDefinition(statement));
        QCOMPARE(statement->definition.fileName, definition);
        QCOMPARE(statement->declarations.count(), 2);
        QCOMPARE(mParser->findTypeDefinitionOf(main, "Foo", {}), statement);
    }
}

void TestCppParser::test_include_global_variable_reference()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QString header = dir.filePath("project.h");
    QString main = dir.filePath("main.cpp");
    QVERIFY(writeLines(header, {"int shared;"}));
    QVERIFY(writeLines(main, {"#include \"project.h\"", "void f(){shared=1;}"}));
    CppParser::parseFileBlocking(mParser, main, "");

    PStatement statement = mParser->findStatementOf(main, QStringList{"shared"}, 1, 0);
    QVERIFY(statement);
    QCOMPARE(statement->fullName, "shared");
    QCOMPARE(statementDefinitionForNavigation(statement).fileName, header);
}

void TestCppParser::test_include_inline_function_call()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QString header = dir.filePath("project.h");
    QString main = dir.filePath("main.cpp");
    QVERIFY(writeLines(header, {"inline void inlineFunction() {}"}));
    QVERIFY(writeLines(main, {"#include \"project.h\"", "void f(){inlineFunction();}"}));
    CppParser::parseFileBlocking(mParser, main, "");

    PStatement declaration = mParser->findStatement("inlineFunction");
    QVERIFY(declaration);
    QCOMPARE(std::dynamic_pointer_cast<Statement>(declaration)->typeInfo.qualifiedName,
             "void");
    QVERIFY(!mParser->findStatement("f::inlineFunction"));
    QVERIFY(mParser->findStatementOf(main, QStringList{"inlineFunction"}, 1, 0));
    CppTypeResolver resolver(mParser->statementList(), nullptr, CppParsingOptions{});
    CallResolution invocation;
    CppTypeResolver::EvaluationContext evaluation;
    TypeInfo returnType = resolver.invokeFunction(
                declaration, {}, {}, &evaluation, nullptr, {}, &invocation);
    QVERIFY(invocation.statement);
    QCOMPARE(returnType.qualifiedName, "void");
    QStringList call{"inlineFunction", "(", ")"};
    ExpressionEvalTrace trace;
    EvalResult eval = mParser->evalExpression(
                main, call, mParser->findScopeStatement(main, 1, 0), &trace);
    QCOMPARE(trace.size(), 1);
    QVERIFY(trace.constFirst().statement);
    QVERIFY(eval.statement);
    QCOMPARE(eval.statement->fullName, "inlineFunction");
    PStatement statement = mParser->findStatementOf(
                main, QStringList{"inlineFunction", "(", ")"}, 1, 0);
    QVERIFY(statement);
    QCOMPARE(statement->fullName, "inlineFunction");
    QCOMPARE(statementDefinitionForNavigation(statement).fileName, header);
}

void TestCppParser::test_local_extern_variable_uses_external_statement()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{"int external;", "void f(){extern int external; external=1;}"};
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    PStatement external = mParser->findStatement("external");
    QVERIFY(external);
    PStatement localDeclaration = mParser->findStatementOf(
                "text.cpp", QStringList{"external"}, 1, 0);
    QCOMPARE(localDeclaration, external);
    QCOMPARE(localDeclaration->scope, StatementScope::Global);
    QVERIFY(localDeclaration->declarations.contains("text.cpp"));
    QVERIFY(!mParser->findStatement("f::external"));
}

void TestCppParser::test_static_extern_variable_definitions()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "int global=1;",
            "static int internal=2;",
            "extern int declaration;",
            "extern int defined=3;",
            "struct C {static int member; inline static int inlineMember;};",
            "void f(){static int local=4; extern int declaration;}",
            "extern int braceDefined{};",
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    PStatement global = mParser->findStatement("global");
    QVERIFY(global && statementHasDefinition(global));
    QCOMPARE(global->scope, StatementScope::Global);
    QVERIFY(!statementIsStatic(global));
    QVERIFY(!std::dynamic_pointer_cast<Statement>(global)
             ->declSpecifierProperties.testFlag(DeclSpecifierProperty::Extern));

    PStatement internal = mParser->findStatement("internal");
    QVERIFY(internal && statementHasDefinition(internal));
    QCOMPARE(internal->scope, StatementScope::Global);
    QVERIFY(statementIsStatic(internal));

    PStatement declaration = mParser->findStatement("declaration");
    QVERIFY(declaration && !statementHasDefinition(declaration));
    QVERIFY(std::dynamic_pointer_cast<Statement>(declaration)
            ->declSpecifierProperties.testFlag(DeclSpecifierProperty::Extern));
    QCOMPARE(mParser->findStatementOf("text.cpp", QStringList{"declaration"}, 5, 0),
             declaration);

    PStatement defined = mParser->findStatement("defined");
    QVERIFY(defined && statementHasDefinition(defined));
    QVERIFY(std::dynamic_pointer_cast<Statement>(defined)
            ->declSpecifierProperties.testFlag(DeclSpecifierProperty::Extern));
    QVERIFY(!statementIsStatic(defined));
    PStatement braceDefined = mParser->findStatement("braceDefined");
    QVERIFY(braceDefined && statementHasDefinition(braceDefined));
    QVERIFY(std::dynamic_pointer_cast<Statement>(braceDefined)
            ->declSpecifierProperties.testFlag(DeclSpecifierProperty::Extern));

    PStatement member = mParser->findStatement("C::member");
    QVERIFY(member && !statementHasDefinition(member));
    QCOMPARE(member->scope, StatementScope::ClassLocal);
    QVERIFY(statementIsStatic(member));
    PStatement inlineMember = mParser->findStatement("C::inlineMember");
    QVERIFY(inlineMember && statementHasDefinition(inlineMember));
    QCOMPARE(inlineMember->scope, StatementScope::ClassLocal);
    QVERIFY(statementIsStatic(inlineMember));

    PStatement local = mParser->findStatementOf("text.cpp", QStringList{"local"}, 5, 10);
    QVERIFY(local);
    QVERIFY(statementHasDefinition(local));
    QCOMPARE(local->scope, StatementScope::Local);
    QVERIFY(statementIsStatic(local));
}

void TestCppParser::test_static_extern_function_definitions()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "void global() {}",
            "static void internal() {}",
            "extern void declaration();",
            "extern void defined() {}",
            "struct C {static void member();};",
            "void caller(){extern void declaration();}",
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    PStatement global = mParser->findStatement("global");
    QVERIFY(global && statementHasDefinition(global));
    QCOMPARE(global->scope, StatementScope::Global);
    QVERIFY(!statementIsStatic(global));

    PStatement internal = mParser->findStatement("internal");
    QVERIFY(internal && statementHasDefinition(internal));
    QVERIFY(statementIsStatic(internal));

    PStatement declaration = mParser->findStatement("declaration");
    QVERIFY(declaration && !statementHasDefinition(declaration));
    QVERIFY(std::dynamic_pointer_cast<Statement>(declaration)
            ->declSpecifierProperties.testFlag(DeclSpecifierProperty::Extern));
    QCOMPARE(mParser->findStatementOf("text.cpp", QStringList{"declaration"}, 5, 0),
             declaration);

    PStatement defined = mParser->findStatement("defined");
    QVERIFY(defined && statementHasDefinition(defined));
    QVERIFY(std::dynamic_pointer_cast<Statement>(defined)
            ->declSpecifierProperties.testFlag(DeclSpecifierProperty::Extern));
    QVERIFY(!statementIsStatic(defined));

    PStatement member = mParser->findStatement("C::member");
    QVERIFY(member && !statementHasDefinition(member));
    QCOMPARE(member->scope, StatementScope::ClassLocal);
    QVERIFY(statementIsStatic(member));
}

void TestCppParser::test_extern_variable_declaration_definition_order()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "extern int first;",
            "int first=1;",
            "int second=2;",
            "extern int second;",
            "extern int repeated;",
            "extern int repeated;",
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    for (const QString &name : {QString("first"), QString("second")}) {
        PStatement statement = mParser->findStatement(name);
        QVERIFY(statement && statementHasDefinition(statement));
        QCOMPARE(mParser->statementList().childrenStatements().values(name).size(), 1);
        QCOMPARE(statement->declarations.count(), 1);
        QVERIFY(std::dynamic_pointer_cast<Statement>(statement)
                ->declSpecifierProperties.testFlag(DeclSpecifierProperty::Extern));
    }
    QCOMPARE(mParser->findStatement("first")->definition.range.start.line, 1);
    QCOMPARE(mParser->findStatement("second")->definition.range.start.line, 2);

    PStatement repeated = mParser->findStatement("repeated");
    QVERIFY(repeated && !statementHasDefinition(repeated));
    QCOMPARE(mParser->statementList().childrenStatements().values("repeated").size(), 1);
    QCOMPARE(repeated->declarations.count(), 2);
}

void TestCppParser::test_extern_function_declaration_definition_order()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "extern void first();",
            "void first() {}",
            "void second() {}",
            "extern void second();",
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    for (const QString &name : {QString("first"), QString("second")}) {
        PStatement statement = mParser->findStatement(name);
        QVERIFY(statement && statementHasDefinition(statement));
        QCOMPARE(mParser->statementList().childrenStatements().values(name).size(), 1);
        QCOMPARE(statement->declarations.count(), 1);
        QVERIFY(std::dynamic_pointer_cast<Statement>(statement)
                ->declSpecifierProperties.testFlag(DeclSpecifierProperty::Extern));
    }
    QCOMPARE(mParser->findStatement("first")->definition.range.start.line, 1);
    QCOMPARE(mParser->findStatement("second")->definition.range.start.line, 2);
}

void TestCppParser::test_unresolved_member_function_reference()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "template<class T> using Result = typename T::type;",
            "struct C {",
            "    template<class T> Result<T> append();",
            "};",
            "C c;",
            "int main() {",
            "    c.append;",
            "}"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    PStatement reference = mParser->findStatementOf(
                "text.cpp", QStringList{"c", ".", "append"}, 6, 0);
    QVERIFY(reference);
    QCOMPARE(reference->command, "append");
    QCOMPARE(reference->kind, StatementKind::Function);
    QCOMPARE(reference->parentScope.lock(), mParser->findStatement("C"));
}

void TestCppParser::test_nested_template_member_definition()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "template<typename T> struct C {",
            "    template<typename U> C<T>& f(U);",
            "};",
            "template<typename T>",
            "template<typename U>",
            "C<T>&",
            "C<T>::",
            "f(U) { return *this; }"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    PStatement function = mParser->findStatement("C::f");
    QVERIFY(function);
    QCOMPARE(function->kind, StatementKind::Function);
    QCOMPARE(function->parentScope.lock(), mParser->findStatement("C"));
    QVERIFY(statementHasDefinition(function));
    QCOMPARE(std::dynamic_pointer_cast<Statement>(function)->templateParameters.count(), 2);
    QVERIFY(!mParser->findStatement("C<T>"));
}

void TestCppParser::test_nested_return_type_navigation()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString header = dir.filePath("C.h");
    const QString implementation = dir.filePath("C.tcc");
    QVERIFY(writeLines(header, {
        "template<typename T> class C {",
        "    using result_type = T;",
        "    void f();",
        "};",
        "#include \"C.tcc\""
    }));
    QVERIFY(writeLines(implementation, {
        "template<typename T>",
        "typename C<T>::result_type",
        "C<T>::f() { return {}; }"
    }));
    CppParser::parseFileBlocking(mParser, implementation, header);

    PStatement expected = mParser->findStatement("C::result_type");
    QVERIFY(expected);
    QStringList expression{"C", "<", "T", ">", "::", "result_type"};
    EvalResult result = mParser->evalExpression(
                implementation, expression, mParser->findScopeStatement(implementation, 1, 0));
    QCOMPARE(result.statement, expected);
    QCOMPARE(mParser->findStatementOf(implementation, expression, 1, 0), expected);
}

void TestCppParser::test_extern_template_class_declaration()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "template<typename T> struct C {};",
            "extern template class C<int>;",
            "int after;"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    PStatement specialization = mParser->findStatement("C<int>");
    QVERIFY(specialization);
    QCOMPARE(specialization->kind, StatementKind::Class);
    QVERIFY(mParser->findStatement("after"));
    mParser->statementList().forEachStatement([&](const PStatement &statement) {
        QVERIFY2(!statement->command.isEmpty() || statement->kind != StatementKind::Variable,
                 QString("empty variable at line %1")
                 .arg(statement->definition.range.start.line).toUtf8().constData());
    });
}

void TestCppParser::test_forward_declaration_prefers_definition_for_eval()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "class C;",
            "class C {",
            "public:",
            "    constexpr explicit operator bool() const noexcept { return true; }",
            "    constexpr const int& value() const& { return x; }",
            "    constexpr int& value() & { return x; }",
            "    int x;",
            "};",
            "C c;",
            "template<class T> class Box;",
            "template<class T> class Box { public: int value(); };",
            "Box<int> box;",
            "int main() {",
            "    c.value();",
            "    box.value();",
            "}"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    PStatement reference = mParser->findStatementOf(
                "text.cpp", QStringList{"c", ".", "value", "(", ")"}, 13, 0);
    QVERIFY(reference);
    QCOMPARE(reference->command, "value");
    QCOMPARE(reference->kind, StatementKind::Function);
    QCOMPARE(statementDeclarationForNavigation(reference, QString()).range.start.line, 5);
    PStatement templateReference = mParser->findStatementOf(
                "text.cpp", QStringList{"box", ".", "value", "(", ")"}, 14, 0);
    QVERIFY(templateReference);
    QCOMPARE(templateReference->command, "value");
    QCOMPARE(statementDeclarationForNavigation(templateReference, QString()).range.start.line, 10);
}

void TestCppParser::test_file_using_namespace_type_lookup()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "namespace std {",
            "struct string { unsigned long size() const; };",
            "template<typename T> struct queue { T& front(); };",
            "};",
            "using namespace std;",
            "queue<string> que;",
            "void global() {",
            "    que.front().size();",
            "}",
            "void local() {",
            "    using namespace std;",
            "    queue<string> localQue;",
            "    localQue.front().size();",
            "}"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    PStatement queue = mParser->findStatement("std::queue");
    PStatement stringSize = mParser->findStatement("std::string::size");
    QVERIFY(queue);
    QVERIFY(stringSize);
    auto check = [&](const QString &variable, int line) {
        PStatement scope = mParser->findScopeStatement("text.cpp", line, 0);
        QVERIFY(scope);
        QStringList receiverExpression{variable, "."};
        EvalResult receiver = mParser->evalExpression("text.cpp", receiverExpression, scope);
        QVERIFY2(receiver.isValid(), receiver.type.toString().toUtf8().constData());
        QCOMPARE(receiver.type.declaration.lock(), queue);
        QCOMPARE(mParser->findStatementOf(
                     "text.cpp", {variable, ".", "front", "(", ")", ".", "size"}, line, 0),
                 stringSize);
    };
    check("que", 7);
    check("localQue", 12);
}

void TestCppParser::test_base_member_return_uses_declaration_bindings()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "template<class K, class V> struct Pair { using type = V; };",
            "template<class K, class V> struct Base {",
            "    using value_type = V;",
            "    using iterator = Pair<K, value_type>;",
            "    iterator find();",
            "};",
            "template<class K, class V> struct Derived : Base<K, V> {};",
            "Derived<int, std::string> d;",
            "int main() {",
            "    d.find();",
            "}"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    PStatement scope = mParser->findScopeStatement("text.cpp", 9, 0);
    QVERIFY(scope);
    QStringList expression{"d", ".", "find", "(", ")"};
    EvalResult result = mParser->evalExpression("text.cpp", expression, scope);
    QVERIFY(result.isValid());
    PStatement declaration = result.type.declaration.lock();
    QVERIFY(declaration);
    QCOMPARE(declaration->fullName, "Pair");
    QCOMPARE(result.statement->command, "find");
}

void TestCppParser::test_derived_member_hides_base_overloads()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "struct Base { int value(int); long value(double); };",
            "struct Derived : Base { short value(int); };",
            "Derived object;",
            "void test() {}"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");
    PStatement scope = mParser->findScopeStatement("text.cpp", 3, 12);
    QVERIFY(scope);
    QStringList expression{"object", ".", "value", "(", "1.0", ")"};
    EvalResult result = mParser->evalExpression("text.cpp", expression, scope);
    QVERIFY(result.isValid());
    QCOMPARE(result.type.qualifiedName, "short");
    QVERIFY(result.invocation.statement);
    QCOMPARE(result.invocation.statement->parentScope.lock()->fullName, "Derived");
}

void TestCppParser::test_member_overload_resolution()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "struct Implicit { Implicit(const char *); };",
            "struct Explicit { explicit Explicit(const char *); };",
            "struct Other { Other(const char *); };",
            "struct Overloads {",
            "    int convert(Implicit);",
            "    template<class T> long convert(T);",
            "    int ambiguous(Implicit);",
            "    int ambiguous(Other);",
            "    int explicitOnly(Explicit);",
            "    int value();",
            "    long value() const;",
            "    int rvalueOnly() &&;",
            "};",
            "Overloads object;",
            "const Overloads constObject;",
            "int main() {",
            "    object.convert(\"x\");",
            "    object.ambiguous(\"x\");",
            "    object.explicitOnly(\"x\");",
            "    object.value();",
            "    constObject.value();",
            "}"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    PStatement scope = mParser->findScopeStatement("text.cpp", 15, 16);
    QVERIFY(scope);
    auto evaluate = [&](QStringList expression) {
        return mParser->evalExpression("text.cpp", expression, scope);
    };
    EvalResult conversion = evaluate({"object", ".", "convert", "(", "\"x\"", ")"});
    QVERIFY(conversion.isValid());
    QCOMPARE(conversion.type.qualifiedName, "long");
    EvalResult value = evaluate({"object", ".", "value", "(", ")"});
    QVERIFY(value.isValid());
    QCOMPARE(value.type.qualifiedName, "int");
    EvalResult constValue = evaluate({"constObject", ".", "value", "(", ")"});
    QVERIFY(constValue.isValid());
    QCOMPARE(constValue.type.qualifiedName, "long");
    QVERIFY(!evaluate({"object", ".", "explicitOnly", "(", "\"x\"", ")"}).isValid());
    QVERIFY(!evaluate({"object", ".", "ambiguous", "(", "\"x\"", ")"}).isValid());
    QVERIFY(!evaluate({"object", ".", "rvalueOnly", "(", ")"}).isValid());
}

void TestCppParser::test_conversion_overload_resolution()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "struct Implicit { Implicit(int); };",
            "struct Explicit { explicit Explicit(int); };",
            "struct Twice { Twice(Implicit); };",
            "struct IntConversion { operator int() const; };",
            "struct ExplicitConversion { explicit operator double() const; };",
            "struct NoConversion {};",
            "short shortValue;",
            "float floatValue;",
            "IntConversion convertible;",
            "ExplicitConversion explicitConvertible;",
            "NoConversion noConversion;",
            "int promoted(int);",
            "long promoted(long);",
            "double floatPromoted(double);",
            "long floatPromoted(int);",
            "int implicitOnly(Implicit);",
            "int explicitOnly(Explicit);",
            "int twiceOnly(Twice);",
            "int conversionOperator(int);",
            "int explicitConversionOperator(double);",
            "int standardOverUser(double);",
            "long standardOverUser(Implicit);",
            "void test() {}"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");
    PStatement scope = mParser->findScopeStatement("text.cpp", 22, 12);
    QVERIFY(scope);
    PStatement shortStatement = mParser->findStatementOf("text.cpp", "shortValue", 22, 12);
    QVERIFY(shortStatement);
    QCOMPARE(shortStatement->command, "shortValue");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(shortStatement)->typeInfo.qualifiedName, "short");
    auto evaluate = [&](const QString &name, const QString &argument) {
        QStringList expression{name, "(", argument, ")"};
        return mParser->evalExpression("text.cpp", expression, scope);
    };

    QCOMPARE(evaluate("promoted", "shortValue").type.qualifiedName, "int");
    QCOMPARE(evaluate("floatPromoted", "floatValue").type.qualifiedName, "double");
    QVERIFY(evaluate("implicitOnly", "1").isValid());
    QVERIFY(!evaluate("explicitOnly", "1").isValid());
    QVERIFY(!evaluate("twiceOnly", "1").isValid());
    QCOMPARE(evaluate("conversionOperator", "convertible").type.qualifiedName, "int");
    QVERIFY(!evaluate("conversionOperator", "noConversion").isValid());
    QVERIFY(!evaluate("explicitConversionOperator", "explicitConvertible").isValid());
    QCOMPARE(evaluate("standardOverUser", "1").type.qualifiedName, "int");
}

void TestCppParser::test_trailing_return_member_template()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "struct Tree { template<typename T> int _M_find_tr(const T&); };",
            "struct Map {",
            "    Tree _M_t;",
            "    template<typename K> auto find(const K& x) -> decltype(_M_t._M_find_tr(x)) { return _M_t._M_find_tr(x); }",
            "};",
            "Map mapping;",
            "void test() {}"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");
    PStatement scope = mParser->findScopeStatement("text.cpp", 6, 12);
    QVERIFY(scope);
    QStringList expression{"mapping", ".", "find", "(", "\"x\"", ")"};
    EvalResult result = mParser->evalExpression("text.cpp", expression, scope);
    QVERIFY(result.isValid());
    QCOMPARE(result.type.qualifiedName, "int");
    QVERIFY(result.invocation.statement);
    QVERIFY(std::dynamic_pointer_cast<FunctionStatement>(result.invocation.statement)->trailingReturnType.contains(
        "_M_find_tr"));
}

void TestCppParser::test_find_statement_of_overload_resolution()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "void f(int);",
            "void f(double);",
            "void f(int) {}",
            "void f(double) {}",
            "void call(){f(1);f(1.0);}",
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    PStatement integer = mParser->findStatementOf(
                "text.cpp", {"f", "(", "1", ")"}, 4, 0);
    QVERIFY(integer);
    QCOMPARE(statementDefinitionForNavigation(integer).range.start.line, 2);
    QCOMPARE(statementDefinitionForNavigation(integer).range.start.column, 0);
    QCOMPARE(statementDeclarationForNavigation(integer, "text.cpp").range.start.line, 0);
    QCOMPARE(statementDeclarationForNavigation(integer, "text.cpp").range.start.column, 0);

    PStatement real = mParser->findStatementOf(
                "text.cpp", {"f", "(", "1.0", ")"}, 4, 0);
    QVERIFY(real);
    QCOMPARE(statementDefinitionForNavigation(real).range.start.line, 3);
    QCOMPARE(statementDefinitionForNavigation(real).range.start.column, 0);
    QCOMPARE(statementDeclarationForNavigation(real, "text.cpp").range.start.line, 1);
    QCOMPARE(statementDeclarationForNavigation(real, "text.cpp").range.start.column, 0);
}

void TestCppParser::test_find_statement_of_template_specialization()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "template<class T> struct Foo {int primary;};",
            "template<class T> struct Foo<T*> {int partial;};",
            "template<> struct Foo<int*> {int full;};",
            "Foo<char> primary;",
            "Foo<char*> partial;",
            "Foo<int*> full;",
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    const QVector<QPair<QStringList, int>> cases{
        {{"Foo", "<", "char", ">"}, 0},
        {{"Foo", "<", "char", "*", ">"}, 1},
        {{"Foo", "<", "int", "*", ">"}, 2},
    };
    for (int i = 0; i < cases.size(); ++i) {
        PStatement statement = mParser->findStatementOf(
                    "text.cpp", cases.at(i).first, i + 3, 0);
        QVERIFY2(statement, qPrintable(QString("template case %1").arg(i)));
        StatementOccurrence definition = statementDefinitionForNavigation(statement);
        QCOMPARE(definition.range.start.line, cases.at(i).second);
        QCOMPARE(definition.range.start.column, 0);
        StatementOccurrence declaration = statementDeclarationForNavigation(
                    statement, "text.cpp");
        QCOMPARE(declaration.range.start.line, cases.at(i).second);
        QCOMPARE(declaration.range.start.column, 0);
    }
}

void TestCppParser::test_alias_statement_identity()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "struct Target { void member(); };",
            "using Alias = Target;",
            "template<typename T> struct C {",
            "    template<typename U> using Dependent = typename U::type;",
            "};",
            "Alias value;",
            "void f() { value.member(); }"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    PStatement alias = mParser->findStatement("Alias");
    PStatement dependent = mParser->findStatement("C::Dependent");
    PStatement member = mParser->findStatement("Target::member");
    QVERIFY(alias && dependent && member);
    QCOMPARE(mParser->prettyPrintStatement(alias, "text.cpp", 4),
             QString("using Alias = Target"));
    QCOMPARE(mParser->findStatementOf("text.cpp", QStringList{"Alias"}, 4, 0), alias);
    QCOMPARE(mParser->findStatementOf("text.cpp", QStringList{"Dependent"}, 3, 0), dependent);
    QCOMPARE(mParser->findStatementOf("text.cpp", QStringList{"Alias", "::", "member"}, 5, 0),
             member);

    QStringList expression{"Dependent"};
    EvalResult result = mParser->evalExpression(
                "text.cpp", expression, mParser->findScopeStatement("text.cpp", 3, 0));
    QVERIFY(!result.isValid());
    QCOMPARE(result.statement, dependent);
}

void TestCppParser::test_overload_statement_identity_trace()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "struct C { void select(int); long select(double); };",
            "C value;",
            "int overloaded(int);",
            "long overloaded(double);",
            "void f() {",
            "    value.select(1.0);",
            "    overloaded(1.0);",
            "}"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");
    PStatement scope = mParser->findScopeStatement("text.cpp", 5, 0);
    QVERIFY(scope);

    auto check = [&](const QString &argument, const QString &returnType) {
        QStringList expression{"overloaded", "(", argument, ")"};
        PStatement selected = mParser->findStatementOf("text.cpp", expression, 6, 0);
        QVERIFY(selected);
        QCOMPARE(statementType(selected), returnType);
        ExpressionEvalTrace trace;
        mParser->evalExpression("text.cpp", expression, scope, &trace);
        QCOMPARE(trace.size(), 1);
        QCOMPARE(trace.first().statement, selected);
    };
    check("1", "int");
    check("1.0", "long");

    QStringList nested{"overloaded", "(", "overloaded", "(", "1", ")", ")"};
    PStatement selected = mParser->findStatementOf(
                "text.cpp", QStringList{"overloaded", "(", "1", ")"}, 6, 0);
    QVERIFY(selected);
    ExpressionEvalTrace trace;
    mParser->evalExpression("text.cpp", nested, scope, &trace);
    QCOMPARE(trace.size(), 2);
    QCOMPARE(trace[0].tokenIndex, 0);
    QCOMPARE(trace[1].tokenIndex, 2);
    QCOMPARE(trace[0].statement, selected);
    QCOMPARE(trace[1].statement, selected);
}

void TestCppParser::test_expression_identifier_trace()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "struct Object { int value; int get(); };",
            "Object object;",
            "Object *pointer;",
            "namespace outer { int value; } int globalValue;",
            "Object make(Object value) { return value; }",
            "template<class T> struct Box { T value; };",
            "Box<int> box;",
            "int main() {",
            "    object.get();",
            "    pointer->value;",
            "    outer::value;",
            "}"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    PStatement scope = mParser->findScopeStatement("text.cpp", 8, 0);
    QVERIFY(scope);
    auto check = [&](QStringList expression, const QVector<int> &expectedIndexes,
                     const QVector<int> &expectedStarts = {}) {
        ExpressionEvalTrace trace;
        mParser->evalExpression("text.cpp", expression, scope, &trace);
        QCOMPARE(trace.size(), expectedIndexes.size());
        for (int i = 0; i < trace.size(); ++i) {
            QCOMPARE(trace[i].tokenIndex, expectedIndexes[i]);
            int start = expectedStarts.isEmpty() ? 0 : expectedStarts[i];
            PStatement expected = mParser->findStatementOf(
                        "text.cpp", expression.mid(start, trace[i].tokenIndex - start + 1), 8, 0);
            if (trace[i].statement != expected) {
                qDebug() << "trace mismatch" << expression << trace[i].tokenIndex
                         << (trace[i].statement ? trace[i].statement->fullName : QString())
                         << (expected ? expected->fullName : QString());
            }
            QCOMPARE(trace[i].statement, expected);
        }
        CppTokenizer tokenizer;
        tokenizer.tokenize({expression.join(' ')});
        ExpressionEvalTrace directTrace;
        mParser->evalExpression("text.cpp", tokenizer.tokens(), scope, &directTrace);
        QCOMPARE(directTrace.size(), trace.size());
        for (int i = 0; i < directTrace.size(); ++i) {
            QCOMPARE(directTrace[i].tokenIndex, trace[i].tokenIndex);
            QCOMPARE(directTrace[i].statement, trace[i].statement);
        }
    };
    check({"object", ".", "get"}, {0, 2});
    check({"pointer", "->", "value"}, {0, 2});
    check({"outer", "::", "value"}, {0, 2});
    check({"::", "globalValue"}, {1});
    check({"make", "(", "object", ")", ".", "get"}, {0, 2, 5}, {0, 2, 0});
    check({"Box", "<", "int", ">", "::", "value"}, {0, 5});
    check({"object", ".", "missing"}, {0, 2});
}

void TestCppParser::test_semantic_statement_identity_eval()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "struct Object { int select(int); long select(double); };",
            "Object make();",
            "Object object;",
            "void f() {",
            "    object.select(1);",
            "    make().select();",
            "}"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");
    PStatement scope = mParser->findScopeStatement("text.cpp", 4, 0);
    QVERIFY(scope);

    auto compareTraces = [](const ExpressionEvalTrace &identity,
                            const ExpressionEvalTrace &complete) {
        QCOMPARE(identity.size(), complete.size());
        for (int i = 0; i < identity.size(); ++i) {
            QCOMPARE(identity[i].tokenIndex, complete[i].tokenIndex);
            QCOMPARE(identity[i].statement, complete[i].statement);
        }
    };
    auto checkTerminal = [&](QStringList expression) {
        ExpressionEvalTrace completeTrace;
        EvalResult complete = mParser->evalExpression(
                    "text.cpp", expression, scope, &completeTrace);
        ExpressionEvalTrace identityTrace;
        EvalResult identity = mParser->evalExpression(
                    "text.cpp", expression, scope, &identityTrace,
                    ExpressionEvaluationMode::StatementIdentity);
        QVERIFY(complete.statement);
        QVERIFY(!complete.type.qualifiedName.isEmpty());
        QCOMPARE(identity.statement, complete.statement);
        QVERIFY(identity.type.qualifiedName.isEmpty());
        compareTraces(identityTrace, completeTrace);
    };
    checkTerminal({"object", ".", "select"});
    checkTerminal({"make", "(", ")", ".", "select"});

    QStringList call{"object", ".", "select", "(", "1", ")"};
    ExpressionEvalTrace trace;
    EvalResult result = mParser->evalExpression(
                "text.cpp", call, scope, &trace,
                ExpressionEvaluationMode::StatementIdentity);
    QCOMPARE(result.type.toString(), QString("int"));
    QCOMPARE(trace.size(), 2);
    QCOMPARE(trace[1].statement, result.invocation.statement);
}

void TestCppParser::test_parse_vars()
{
    mParser->setOnGetFileStream(nullptr, nullptr);
    QFileInfo file("resources/vars.cpp");
    QVERIFY(file.exists());
    CppParser::parseFileBlocking(mParser,file.absoluteFilePath(),"");
    PStatement statement;
    statement = mParser->findStatement("a1");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"a1");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"int");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("a2");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"a2");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"const int");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("a3");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"a3");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"static const int");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("a4");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"a4");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"extern const int");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("a5");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"a5");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"static const int");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"[4]");

    statement = mParser->findStatement("a6");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"a6");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"static const int *");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("a7");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"a7");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"static const int &");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("a8");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"a8");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"static const int **");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("a8");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"a8");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"static const int **");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("a9");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"a9");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"static const int");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("a10");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"a10");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"static const int *");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("a11");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"a11");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"static const int &");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("b1");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"b1");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"unsigned int");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("b2");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"b2");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"const unsigned int");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("b3");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"b3");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"static const unsigned int");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("b4");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"b4");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"extern const unsigned int");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("b5");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"b5");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"static unsigned int");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"[4]");

    statement = mParser->findStatement("b6");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"b6");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"static unsigned int *");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("b7");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"b7");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"static unsigned int *const");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("b8");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"b8");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"static unsigned int **");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("s1");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"s1");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"std::string");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("s2");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"s2");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"const std::string");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("s3");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"s3");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"static const std::string");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("s4");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"s4");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"static const std::string");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("s5");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"s5");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"static const std::string");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"[4]");

    statement = mParser->findStatement("s6");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"s6");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"static const std::string *");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("s7");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"s7");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"static const std::string &");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("f1");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"f1");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"static const struct FILE *");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("f2");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"f2");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QCOMPARE(statementType(statement),"static const struct FILE");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");

    statement = mParser->findStatement("ff1");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"ff1");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QVERIFY(statement->properties & StatementProperty::FunctionPointer);
    QCOMPARE(statementType(statement),"int");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"( )");

    statement = mParser->findStatement("ff2");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"ff2");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QVERIFY(statement->properties & StatementProperty::FunctionPointer);
    QCOMPARE(statementType(statement),"static const int");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"( )");

    statement = mParser->findStatement("ff3");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"ff3");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QVERIFY(statement->properties & StatementProperty::FunctionPointer);
    QCOMPARE(statementType(statement),"static const std::string");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"( )");

    //TODO:: ff4 ff5

    statement = mParser->findStatement("ff6");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"ff6");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QVERIFY(statement->properties & StatementProperty::FunctionPointer);
    QCOMPARE(statementType(statement),"int *");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"( )");

    statement = mParser->findStatement("aa1");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"aa1");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QVERIFY(!(statement->properties & StatementProperty::FunctionPointer));
    QCOMPARE(statementType(statement),"int (*)");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"[5]");

    statement = mParser->findStatement("aa2");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->fullName,"aa2");
    QCOMPARE(statement->kind,StatementKind::Variable);
    QVERIFY(!(statement->properties & StatementProperty::FunctionPointer));
    QCOMPARE(statementType(statement),"static const std::string (*)");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"[5]");

}

void TestCppParser::test_struct()
{
    mParser->setOnGetFileStream(nullptr, nullptr);
    QFileInfo file("resources/struct.cpp");
    QVERIFY(file.exists());
    CppParser::parseFileBlocking(mParser,file.absoluteFilePath(),"");
    PStatement statement;
    statement = mParser->findStatement("TTT");
    QVERIFY(statement!=nullptr);
    QCOMPARE(statement->command, "TTT");
    QCOMPARE(statement->kind, StatementKind::Class);
    PStatement child;
    child = std::dynamic_pointer_cast<ScopeStatement>(statement)->children.value("xxx");
    QCOMPARE(child->command,"xxx");
    QCOMPARE(child->kind,StatementKind::Variable);
    QCOMPARE(child->fullName,"TTT::xxx");
    QCOMPARE(statementType(child), "int");
    QCOMPARE(child->accessibility, StatementAccessibility::Public);
    child = std::dynamic_pointer_cast<ScopeStatement>(statement)->children.value("yyy");
    QCOMPARE(child->command,"yyy");
    QCOMPARE(child->kind,StatementKind::Variable);
    QCOMPARE(child->fullName,"TTT::yyy");
    QCOMPARE(statementType(child), "short");
    QCOMPARE(child->accessibility, StatementAccessibility::Public);
    child = std::dynamic_pointer_cast<ScopeStatement>(statement)->children.value("zzz");
    QCOMPARE(child->command,"zzz");
    QCOMPARE(child->kind,StatementKind::Variable);
    QCOMPARE(child->fullName,"TTT::zzz");
    QCOMPARE(statementType(child), "double");
    QCOMPARE(child->accessibility, StatementAccessibility::Public);

    QCOMPARE(std::dynamic_pointer_cast<ScopeStatement>(statement)->children.count(),4);
    child = std::dynamic_pointer_cast<ScopeStatement>(statement)->children.value("ppp");
    QCOMPARE(child->command,"ppp");
    QCOMPARE(child->kind,StatementKind::Variable);
    QCOMPARE(child->fullName,"TTT::ppp");
    QCOMPARE(statementType(child), "int");
    QCOMPARE(child->accessibility, StatementAccessibility::Private);

}

void TestCppParser::test_resolve_members_of_class_access_scope()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "class Base {",
            "public: int publicValue;",
            "protected: int protectedValue;",
            "private: int privateValue;",
            "};",
            "class Derived : private Base { public: void action(); };",
            "struct PublicDerived : Base { void action(); };",
            "struct ProtectedDerived : protected Base { void action(); };"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");
    PStatement base = mParser->findStatement("Base");
    PStatement derived = mParser->findStatement("Derived");
    PStatement publicDerived = mParser->findStatement("PublicDerived");
    PStatement protectedDerived = mParser->findStatement("ProtectedDerived");
    QVERIFY(base && derived && publicDerived && protectedDerived);
    auto names = [](const StatementList &statements) {
        QSet<QString> result;
        for (const PStatement &statement : statements)
            result.insert(statement->command);
        return result;
    };

    QCOMPARE(names(mParser->resolveMembersOfClass(derived, {})),
             QSet<QString>{"action"});
    QCOMPARE(names(mParser->resolveMembersOfClass(derived, derived)),
             QSet<QString>({"action", "publicValue", "protectedValue"}));
    QCOMPARE(names(mParser->resolveMembersOfClass(derived, base)),
             QSet<QString>({"action", "publicValue", "protectedValue", "privateValue"}));
    QCOMPARE(names(mParser->resolveMembersOfClass(publicDerived, {})),
             QSet<QString>({"action", "publicValue"}));
    QCOMPARE(names(mParser->resolveMembersOfClass(protectedDerived, {})),
             QSet<QString>{"action"});
    QCOMPARE(names(mParser->resolveMembersOfClass(protectedDerived, protectedDerived)),
             QSet<QString>({"action", "publicValue", "protectedValue"}));
}

void TestCppParser::test_deleted_function_statements()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "struct atomic_flag {",
            "    atomic_flag() noexcept = default;",
            "    ~atomic_flag() noexcept = default;",
            "    atomic_flag(const atomic_flag&) = delete;",
            "    atomic_flag& operator=(const atomic_flag&) = delete;",
            "    atomic_flag& operator=(const atomic_flag&) volatile = delete;",
            "};"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "deleted.cpp", "");

    PStatement atomicFlag = mParser->findStatement("atomic_flag");
    QVERIFY(atomicFlag);
    PStatement assignment = std::dynamic_pointer_cast<ScopeStatement>(atomicFlag)->children.value(
                "operator=");
    QVERIFY(assignment);
    QCOMPARE(assignment->kind, StatementKind::OverloadedOperator);
    QCOMPARE(std::dynamic_pointer_cast<FunctionStatement>(assignment)->definitionKind,
             DeclaratorDefinitionKind::Deleted);
    QVERIFY(!statementHasDefinition(assignment));
    QVERIFY(!assignment->declarations.isEmpty());
}

void TestCppParser::test_macro_generated_declaration_location()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString header = dir.filePath("macro_defs.h");
    const QString mainFile = dir.filePath("main.cpp");
    QVERIFY(writeLines(header, {
        "#pragma once",
        "#define MAKE_ITEM() int macro_item = 9;",
        "#define ITEM_TYPE long"
    }));
    QVERIFY(writeLines(mainFile, {
        "#include \"macro_defs.h\"",
        "int before;",
        "MAKE_ITEM()",
        "ITEM_TYPE typed_item;"
    }));
    CppParser::parseFileBlocking(mParser, mainFile, "");

    PStatement macroItem = mParser->findStatement("macro_item");
    QVERIFY(macroItem);
    QCOMPARE(macroItem->definition.fileName, mainFile);
    QCOMPARE(macroItem->definition.range.start.line, 2);
    QCOMPARE(macroItem->definition.range.start.column, 0);
    QCOMPARE(macroItem->definition.range.end, (SourcePosition{2, 18}));
    QVERIFY(macroItem->definition.boundaryAncestor.isEmpty());

    PStatement typedItem = mParser->findStatement("typed_item");
    QVERIFY(typedItem);
    QCOMPARE(typedItem->definition.fileName, mainFile);
    QCOMPARE(typedItem->definition.range.start.line, 3);
    QCOMPARE(typedItem->definition.range.end, (SourcePosition{3, 15}));
    QVERIFY(typedItem->definition.boundaryAncestor.isEmpty());

    // Source define statement stays at its own spelling location in the header
    PStatement defineStatement = mParser->findStatement("MAKE_ITEM");
    QVERIFY(defineStatement);
    QCOMPARE(defineStatement->kind, StatementKind::Preprocessor);
    QCOMPARE(defineStatement->definition.fileName, header);
    QCOMPARE(defineStatement->definition.range.start.line, 1);
    QCOMPARE(defineStatement->definition.range.end.line, 1);
    QCOMPARE(defineStatement->definition.range.end.column, 38);
}

void TestCppParser::test_macro_location_in_system_header_ancestor()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVERIFY(QDir(dir.path()).mkpath("sys"));
    const QString sysDir = dir.filePath("sys");
    const QString sysHeader = sysDir + "/sys_macro_defs.h";
    const QString mainFile = dir.filePath("main.cpp");
    QVERIFY(writeLines(sysHeader, {
        "#pragma once",
        "#define MAKE_SYS() int sys_macro_item = 1;",
        "MAKE_SYS()"
    }));
    QVERIFY(writeLines(mainFile, {
        "#include <sys_macro_defs.h>",
        "int main_root;"
    }));
    mParser->addIncludePath(sysDir);
    CppParser::parseFileBlocking(mParser, mainFile, "");

    PStatement sysItem = mParser->findStatement("sys_macro_item");
    QVERIFY(sysItem);
    QCOMPARE(sysItem->definition.fileName, sysHeader);
    QCOMPARE(sysItem->definition.range.start, (SourcePosition{2, 0}));
    QCOMPARE(sysItem->definition.range.end, (SourcePosition{2, 22}));
    QCOMPARE(sysItem->definition.boundaryAncestor, sysHeader);
    QVERIFY(statementInSystemHeader(sysItem));

    PStatement sysDefine = mParser->findStatement("MAKE_SYS");
    QVERIFY(sysDefine);
    QCOMPARE(sysDefine->kind, StatementKind::Preprocessor);
    QCOMPARE(sysDefine->definition.fileName, sysHeader);
    QCOMPARE(sysDefine->definition.range.start, (SourcePosition{1, 0}));
    QCOMPARE(sysDefine->definition.range.end.line, 1);
    QCOMPARE(sysDefine->definition.range.end.column, 41);
    QCOMPARE(sysDefine->definition.boundaryAncestor, sysHeader);

    PStatement mainRoot = mParser->findStatement("main_root");
    QVERIFY(mainRoot);
    QVERIFY(mainRoot->definition.boundaryAncestor.isEmpty());
}

void TestCppParser::test_preprocessor_statements()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "template<typename T> inline T killDependency(T value) { T result(value); return result; }",
            "#define OBJECT_MACRO 7",
            "#define FUNCTION_MACRO(x) ((x)+1)",
            "#define ATOMIC_VAR_INIT(_VI) { _VI }",
            "#define ATOMIC_FLAG_INIT { 0 }",
            "int value;"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "macros.cpp", "");

    PStatement object = mParser->findStatement("OBJECT_MACRO");
    QVERIFY(object);
    QCOMPARE(object->kind, StatementKind::Preprocessor);
    QCOMPARE(std::dynamic_pointer_cast<Statement>(object)->args, "");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(object)->value, "7");
    QCOMPARE(object->definition.fileName, "macros.cpp");
    QCOMPARE(object->definition.range.start.line, 1);
    QVERIFY(statementHasDefinition(object));

    PStatement function = mParser->findStatement("FUNCTION_MACRO");
    QVERIFY(function);
    QCOMPARE(function->kind, StatementKind::Preprocessor);
    QCOMPARE(std::dynamic_pointer_cast<Statement>(function)->args, "(x)");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(function)->value, "((x)+1)");
    QCOMPARE(function->definition.fileName, "macros.cpp");
    QCOMPARE(function->definition.range.start.line, 2);
    QVERIFY(statementHasDefinition(function));

    PStatement atomicVar = mParser->findStatement("ATOMIC_VAR_INIT");
    QVERIFY(atomicVar);
    QCOMPARE(atomicVar->kind, StatementKind::Preprocessor);
    QCOMPARE(std::dynamic_pointer_cast<Statement>(atomicVar)->value, "{ _VI }");
    PStatement atomicFlag = mParser->findStatement("ATOMIC_FLAG_INIT");
    QVERIFY(atomicFlag);
    QCOMPARE(atomicFlag->kind, StatementKind::Preprocessor);
    QCOMPARE(std::dynamic_pointer_cast<Statement>(atomicFlag)->value, "{ 0 }");
}

void TestCppParser::test_scoped_preprocessor_statements()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "namespace N {",
            "#define NAMESPACE_MACRO 1",
            "}",
            "class C {",
            "#define CLASS_MACRO 2",
            "};",
            "void f() {",
            "#define FUNCTION_BODY_MACRO 3",
            "}"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "scoped_macros.cpp", "");

    for (const QString &name : {"NAMESPACE_MACRO", "CLASS_MACRO", "FUNCTION_BODY_MACRO"}) {
        PStatement statement = mParser->findStatement(name);
        QVERIFY2(statement, qPrintable(name));
        QCOMPARE(statement->kind, StatementKind::Preprocessor);
        QCOMPARE(statement->fullName, name);
    }
}

void TestCppParser::test_preprocessor_condition_with_unknown_special_macros()
{
    mParser->addHardDefineByLine("#define __clang__ 1");
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "#if !defined(offsetof) || \\",
            "    (__has_feature(modules) && !__building_module(_Builtin_stddef))",
            "#define offsetof(t, d) __builtin_offsetof(t, d)",
            "#endif"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "offsetof.h", "");

    PStatement statement = mParser->findStatement("offsetof");
    QVERIFY(statement);
    QCOMPARE(statement->kind, StatementKind::Preprocessor);
    QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->value,
             "__builtin_offsetof(t, d)");
}

void TestCppParser::test_label_statements()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "void f() { retry: ; }",
            "void g() { bool flag = true; flag ? retry : retry; "
            "switch (flag) { case true: break; default: break; } }"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "labels.cpp", "");

    PStatement function = mParser->findStatement("f");
    QVERIFY(function);
    PStatement label = std::dynamic_pointer_cast<ScopeStatement>(function)->children.value("retry");
    QVERIFY(label);
    QCOMPARE(label->kind, StatementKind::Label);
    QCOMPARE(label->fullName, "f::retry");
    QCOMPARE(label->definition.range.start.line, 0);
    QCOMPARE(label->definition.fileName, "labels.cpp");

    PStatement notLabels = mParser->findStatement("g");
    QVERIFY(notLabels);
    for (const std::weak_ptr<AbstractStatement> &weak : std::dynamic_pointer_cast<ScopeStatement>(notLabels)->children) {
        PStatement child = weak.lock();
        QVERIFY(!child || child->kind != StatementKind::Label);
    }
}

void TestCppParser::test_hard_define_statements()
{
    mParser->addHardDefineByLine("#define HARD_MACRO(x) ((x)+1)");
    mParser->parseHardDefines();
    PStatement macro = mParser->findStatement("HARD_MACRO");
    QVERIFY(macro);
    QCOMPARE(macro->kind, StatementKind::Preprocessor);
    QCOMPARE(std::dynamic_pointer_cast<Statement>(macro)->args, "(x)");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(macro)->value, "((x)+1)");
    QVERIFY(statementDeclarationForNavigation(macro, QString()).fileName.isEmpty());
    QVERIFY(!statementDefinitionForNavigation(macro).range.isValid());
    QVERIFY(statementHasDefinition(macro));
    QCOMPARE(mParser->statementList().count(), 1);
}

void TestCppParser::test_predefined_func_variable()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "void alpha() {}",
            "struct C { void beta() {} };",
            "void declarationOnly();"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    PStatement alphaFunc = mParser->findStatementOf("text.cpp", QStringList{"__func__"}, 0, 13);
    QVERIFY(alphaFunc);
    QCOMPARE(alphaFunc->kind, StatementKind::LocalVariable);
    QCOMPARE(alphaFunc->fullName, "alpha::__func__");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(alphaFunc)->value, "\"alpha\"");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(alphaFunc)->typeInfo.qualifiedName, "char");
    QVERIFY(std::dynamic_pointer_cast<Statement>(alphaFunc)->typeInfo.qualifiers.testFlag(TypeQualifier::Const));
    QCOMPARE(std::dynamic_pointer_cast<Statement>(alphaFunc)->typeInfo.derivations.count(), 1);
    QCOMPARE(std::dynamic_pointer_cast<Statement>(alphaFunc)->typeInfo.derivations.first().kind,
             TypeDerivationKind::Array);
    QVERIFY(statementHasDefinition(alphaFunc));
    PStatement alpha = mParser->findStatement("alpha");
    QVERIFY(alpha);
    QCOMPARE(alphaFunc->definition.fileName, alpha->definition.fileName);
    QCOMPARE(alphaFunc->definition.range, alpha->definition.range);

    PStatement betaFunc = mParser->findStatementOf("text.cpp", QStringList{"__func__"}, 1, 23);
    QVERIFY(betaFunc);
    QCOMPARE(betaFunc->fullName, "C::beta::__func__");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(betaFunc)->value, "\"beta\"");
    QVERIFY(!mParser->findStatementOf("text.cpp", QStringList{"__func__"}, 2, 0));
    QVERIFY(!mParser->findStatementOf("text.cpp", QStringList{"__func__"}, 3, 0));
    QVERIFY(!mParser->findStatement("__func__"));
}

void TestCppParser::test_structured_bindings()
{
    mParser->setOnGetFileStream(nullptr, nullptr);
    QFileInfo file("resources/structured-bindings.cpp");
    QVERIFY(file.exists());
    CppParser::parseFileBlocking(mParser,file.absoluteFilePath(),"");
    const QMap<QString, QString> expectedTypes{
        {QStringLiteral("a"), QStringLiteral("int")},
        {QStringLiteral("b"), QStringLiteral("short")},
        {QStringLiteral("c"), QStringLiteral("double")},
        {QStringLiteral("d"), QStringLiteral("int")},
        {QStringLiteral("e"), QStringLiteral("short")},
        {QStringLiteral("g"), QStringLiteral("double")},
    };
    for (const QString &name : QStringList{"a", "b", "c", "d", "e", "g"}) {
        PStatement statement = mParser->findStatement(name);
        QVERIFY(statement!=nullptr);
        QCOMPARE(statement->fullName,name);
        QCOMPARE(statement->kind,StatementKind::Variable);
        QCOMPARE(statementType(statement), expectedTypes.value(name));
        QCOMPARE(std::dynamic_pointer_cast<Statement>(statement)->args,"");
    }
}

void TestCppParser::test_find_statement_of_inline_namespace()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "namespace std {",
            "  inline namespace __cxx11 {",
            "    class basic_string {};",
            "    using string = basic_string;",
            "    int inlineValue;",
            "  }",
            "  basic_string value;",
            "}",
            "std::string text;",
            "namespace std { namespace literals {",
            "  inline namespace string_view_literals { void f(); }",
            "} }",
            "namespace { int anonymousValue; }"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    PStatement stdNamespace = mParser->findStatementOf("text.cpp", QStringList{"std"}, 0, 0);
    QVERIFY(stdNamespace);
    QCOMPARE(stdNamespace->fullName, "std");
    PStatement inlineNamespace = mParser->findStatement("std::__cxx11");
    QVERIFY(inlineNamespace);
    QCOMPARE(inlineNamespace->fullName, "std::__cxx11");
    PStatement basicString = mParser->findStatement("std::basic_string");
    QVERIFY(basicString);
    QCOMPARE(basicString->fullName, "std::__cxx11::basic_string");
    QVERIFY(!mParser->findStatement("basic_string"));
    QCOMPARE(mParser->findStatementOf("text.cpp", {"std", "::", "basic_string"}, 0, 0),
             basicString);
    QCOMPARE(mParser->findStatementOf("text.cpp", QStringList{"basic_string"}, 5, 0),
             basicString);
    PStatement value = mParser->findStatementOf("text.cpp", QStringList{"value"}, 5, 0);
    QVERIFY(value);
    QCOMPARE(getKindOfStatement(value), StatementKind::GlobalVariable);
    PStatement inlineValue = mParser->findStatement("std::inlineValue");
    QVERIFY(inlineValue);
    QCOMPARE(inlineValue->fullName, "std::__cxx11::inlineValue");
    PStatement stringAlias = mParser->findStatement("std::string");
    QVERIFY(stringAlias);
    QCOMPARE(stringAlias->fullName, "std::__cxx11::string");
    QCOMPARE(mParser->findStatementOf("text.cpp", {"std", "::", "string"}, 0, 0),
             stringAlias);
    QVERIFY(statementHasDefinition(stringAlias));
    PStatement literalFunction = mParser->findStatement("std::literals::f");
    QVERIFY(literalFunction);
    QCOMPARE(literalFunction->fullName, "std::literals::string_view_literals::f");
    PStatement anonymousValue = mParser->findStatement("anonymousValue");
    QVERIFY(anonymousValue);
    QCOMPARE(anonymousValue->fullName, "anonymousValue");
}

void TestCppParser::test_nested_namespace_scope_parentage()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "namespace A {",
            "namespace B {",
            "namespace C {",
            "namespace D {",
            "class X {};",
            "}",
            "int cValue;",
            "}",
            "int bValue;",
            "}",
            "int aValue;",
            "}",
            "int global;"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    const QStringList expectedScopes{
        "A", "A::B", "A::B::C", "A::B::C::D", "A::B::C::D::X",
        "A::B::C::D", "A::B::C", "A::B::C", "A::B", "A::B",
        "A", "A", ""
    };
    for (int line = 0; line < expectedScopes.count(); ++line) {
        const int chs[] = {16, 16, 16, 16, 9, 0, 16, 0, 16, 0, 16, 0, 0};
        PStatement scope = mParser->findScopeStatement("text.cpp", line, chs[line]);
        QCOMPARE(scope ? scope->fullName : QString(), expectedScopes[line]);
    }
}

void TestCppParser::test_variable_template_specialization_name()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "namespace Detail { struct Identity {}; }",
            "template<typename A, typename B> struct is_same;",
            "template<typename T> struct HashTable {",
            "    using key_type = T;",
            "    template<typename Arg, typename DArg = key_type, typename = Detail::Identity>",
            "    static constexpr bool is_key = false;",
            "    template<typename Arg>",
            "    static constexpr bool is_key<Arg, key_type, Detail::Identity> = is_same<Arg, key_type>::value;",
            "};"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");
    PStatement specialization;
    mParser->statementList().forEachStatement([&](const PStatement &statement) {
        if (statement->fullName == "HashTable::is_key<Arg,key_type,Detail::Identity>")
            specialization = statement;
    });

    PStatement keyType = mParser->findStatement("HashTable::key_type");
    QVERIFY(keyType);
    QCOMPARE(keyType->kind, StatementKind::Alias);
    PStatement primary = mParser->findStatement("HashTable::is_key");
    QVERIFY(primary);
    QCOMPARE(primary->kind, StatementKind::Variable);
    QVERIFY(specialization);
    QCOMPARE(specialization->kind, StatementKind::Variable);
}

void TestCppParser::test_member_alias_template_specialization()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "namespace std {",
            "    template<bool> struct __conditional {",
            "        template<typename T, typename> using type = T;",
            "    };",
            "    template<> struct __conditional<false> {",
            "        template<typename, typename U> using type = U;",
            "    };",
            "    template<bool C, typename I, typename E>",
            "    using __conditional_t = typename __conditional<C>::template type<I, E>;",
            "}",
            "struct Value {};"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    PStatement value = mParser->findStatement("Value");
    QVERIFY(value);
    QCOMPARE(mParser->findTypeDefinitionOf(
                 "text.cpp", "std::__conditional_t<false,int,Value>", {}), value);
}

void TestCppParser::test_unknown_non_type_default_preserves_alias_resolution()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "template<typename...> struct And {};",
            "template<bool> struct BoolConstant {};",
            "template<typename T> using CacheDefault = BoolConstant<!And<T>::value>;",
            "template<bool> struct Traits {};",
            "template<typename T, typename TTraits = Traits<CacheDefault<T>::value>>",
            "struct HashTable : And<T> { using key_type = T; };",
            "template<typename T> using Unordered = HashTable<T>;",
            "struct Value {};"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    PStatement value = mParser->findStatement("Value");
    QVERIFY(value);
    QCOMPARE(mParser->findTypeDefinitionOf("text.cpp", "Unordered<Value>::key_type", {}), value);
}

void TestCppParser::test_using_declaration_function_overload_set()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "struct Result {};",
            "namespace std { template<typename T> Result remove(T, T); }",
            "int remove(const char *);",
            "namespace std { using ::remove; }",
            "auto value = std::remove(1, 2);"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    QStringList expression{"std", "::", "remove", "(", "1", ",", "2", ")"};
    EvalResult result = mParser->evalExpression("text.cpp", expression, {});
    QVERIFY(result.isValid());
    QCOMPARE(result.type.declaration.lock(), mParser->findStatement("Result"));
}

void TestCppParser::test_using_declaration_preserves_alias_display()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "namespace impl {",
            "struct String {};",
            "template<typename T> struct List {",
            "  typedef T value_type;",
            "  void remove(const value_type &value);",
            "};",
            "}",
            "using impl::String;",
            "using impl::List;",
            "List<String> lst;",
            "void f() {",
            "  lst.remove(String());",
            "}"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    QStringList expression{"lst", ".", "remove", "(", "String", "(", ")", ")"};
    PStatement scope = mParser->findScopeStatement("text.cpp", 11, 0);
    EvalResult result = mParser->evalExpression("text.cpp", expression, scope);
    QVERIFY(result.isValid());
    QVERIFY(result.invocation.statement);
    QCOMPARE(result.invocation.statement->fullName, QString("impl::List::remove"));
    PStatement stringAlias = mParser->findStatement("impl::String");
    PStatement visibleAlias = mParser->findStatement("String");
    QVERIFY(stringAlias && visibleAlias && visibleAlias != stringAlias);
    bool foundValue = false;
    for (auto frame = result.invocation.bindings; frame; frame = frame->parent) {
        auto argument = frame->values.constFind("T");
        if (argument == frame->values.constEnd())
            continue;
        foundValue = true;
        QVERIFY(argument.value().type);
        QCOMPARE(argument.value().type->declaration.lock(), stringAlias);
        QCOMPARE(argument.value().type->aliasDeclaration.lock(), visibleAlias);
    }
    QVERIFY(foundValue);
    QVERIFY(mParser->prettyPrintCall(result).contains("const String &value"));
}

void TestCppParser::test_overload_rejects_unrelated_class_specialization()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "namespace std {",
            "    template<typename T> struct iterator {};",
            "    template<typename T> struct deque_iterator {};",
            "    template<typename II, typename OI> OI copy(II, II, OI);",
            "    template<typename T> deque_iterator<T> copy(deque_iterator<T>, deque_iterator<T>, deque_iterator<T>);",
            "}",
            "std::iterator<int> it;",
            "std::deque_iterator<int> dequeIt;",
            "auto result = std::copy(it, it, it);",
            "auto dequeResult = std::copy(dequeIt, dequeIt, dequeIt);"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    for (const QString &name : {QString("it"), QString("dequeIt")}) {
        QStringList expression{"std", "::", "copy", "(", name, ",", name, ",", name, ")"};
        EvalResult result = mParser->evalExpression("text.cpp", expression, {});
        QVERIFY(result.isValid());
        PStatement expected = mParser->findStatement(
                    name == "dequeIt" ? "std::deque_iterator" : "std::iterator");
        QCOMPARE(result.type.declaration.lock(), expected);
        QCOMPARE(result.type.templateArguments.count(), 1);
        QVERIFY(result.type.templateArguments.first().type);
        QCOMPARE(result.type.templateArguments.first().type->qualifiedName, QString("int"));
    }
}

void TestCppParser::test_empty_template_argument_list()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "template<typename...> using __void_t = void;"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    CppTypeResolver resolver(mParser->statementList());
    TypeInfo type;
    type.qualifiedName = "__void_t";
    type.qualifiedNameText = "__void_t<>";
    TypeInfo resolved = resolver.resolve(type, {}, mParser->findStatement("std"));
    QCOMPARE(resolved.qualifiedName, QString("void"));
}

void TestCppParser::test_const_template_parameter_substitution()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "template<typename T> struct Pair {};",
            "template<typename T> struct Map { using value_type = Pair<const T>; };"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    CppTypeResolver resolver(mParser->statementList());
    TypeInfo type;
    type.qualifiedName = "Map<int>::value_type";
    type.qualifiedNameText = "Map<int>::value_type";
    TypeInfo resolved = resolver.resolve(type);
    QCOMPARE(resolved.qualifiedName, QString("Pair"));
    QCOMPARE(resolved.templateArguments.count(), 1);
    QVERIFY(resolved.templateArguments.first().type);
    QCOMPARE(resolved.templateArguments.first().type->qualifiedName, QString("int"));
    QCOMPARE(resolved.templateArguments.first().type->toString(), QString("const int"));
}

void TestCppParser::test_auto_reference_collapsing()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "struct Value {};",
            "Value &get();",
            "auto &value = get();",
            "auto &&other = get();"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    for (const QString &name : {QString("value"), QString("other")}) {
        PStatement statement = mParser->findStatementOf("text.cpp", name, 3, 0);
        QVERIFY(statement);
        const TypeInfo &type = std::dynamic_pointer_cast<Statement>(statement)->typeInfo;
        QVERIFY(!type.derivations.isEmpty());
        QCOMPARE(type.derivations.first().kind, TypeDerivationKind::LvalueReference);
    }
}

void TestCppParser::test_void_t_detection_failure()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "template<typename...> using __void_t = void;",
            "template<typename T, typename = __void_t<>> struct Traits { };",
            "template<typename T> struct Traits<T, __void_t<typename T::missing>> { using type = int; };"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    CppTypeResolver resolver(mParser->statementList());
    TypeInfo type;
    type.qualifiedName = "Traits<int>";
    type.qualifiedNameText = "Traits<int>";
    TypeInfo resolved = resolver.resolve(type);
    QCOMPARE(resolved.qualifiedName, QString("Traits"));
    QCOMPARE(resolved.declaration.lock(), mParser->findStatement("Traits"));
}

void TestCppParser::test_standard_type_traits_require_cpp11()
{
    struct Result {
        PStatement resolved;
        PStatement value;
    };
    auto resolveTrait = [&](int cppVersion) {
        init_parser();
        const QString fileName = QString("text-%1.cpp").arg(cppVersion);
        mParser->addHardDefineByLine(QString("#define __cplusplus %1L").arg(cppVersion));
        mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
            buffer = QStringList{
                "namespace std { template<typename T> struct add_lvalue_reference {}; }",
                "struct Value {};"
            };
            return true;
        }, [](const QString &) { return 1; });
        CppParser::parseFileBlocking(mParser, fileName, "");
        return Result{
            mParser->findTypeDefinitionOf(
                        fileName, "std::add_lvalue_reference<Value>::type", {}),
            mParser->findStatement("Value")
        };
    };

    Result cpp98 = resolveTrait(199711);
    QVERIFY(cpp98.value);
    QVERIFY(!cpp98.resolved);
    for (int cppVersion : {CppVersion::Cpp11, CppVersion::Cpp17, CppVersion::Cpp20}) {
        Result result = resolveTrait(cppVersion);
        QVERIFY(result.value);
        QCOMPARE(result.resolved, result.value);
    }
}

void TestCppParser::test_member_declaration_definition_in_namespace()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString declaration = tmp.filePath("declare.h");
    QString definition = tmp.filePath("define.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeLines(declaration, {"namespace N { class C { public: int method(); }; }"}));
    QVERIFY(writeLines(definition, {"namespace N { int C::method() { return 1; } }"}));
    QVERIFY(writeLines(main, {"#include \"declare.h\"", "#include \"define.h\""}));

    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(main);
    CppParser::parseFileBlocking(mParser, main, "");
    PStatement statement = mParser->findStatement("N::C::method");
    QVERIFY(statement);
    QVERIFY(statementHasDefinition(statement));
    QCOMPARE(statement->declarations.value(declaration).boundaryAncestor, declaration);
    QCOMPARE(statement->definition.boundaryAncestor, definition);

    mParser->invalidateFileAndDependents(definition);
    statement = mParser->findStatement("N::C::method");
    QVERIFY(statement);
    QVERIFY(!statementHasDefinition(statement));

    CppParser::parseFileBlocking(mParser, main, "");
    statement = mParser->findStatement("N::C::method");
    QVERIFY(statement);
    QVERIFY(statementHasDefinition(statement));

    mParser->invalidateFileAndDependents(declaration);
    QVERIFY(!mParser->findStatement("N::C::method"));

    CppParser::parseFileBlocking(mParser, main, "");
    statement = mParser->findStatement("N::C::method");
    QVERIFY(statement);
    QVERIFY(statementHasDefinition(statement));
    QCOMPARE(statement->declarations.value(declaration).fileName, declaration);
    QCOMPARE(statement->declarations.value(declaration).boundaryAncestor, declaration);
    QCOMPARE(statement->definition.fileName, definition);
    QCOMPARE(statement->definition.boundaryAncestor, definition);
    PStatement parent = statement->parentScope.lock();
    QVERIFY(parent);
    QCOMPARE(parent->fullName, QString("N::C"));
    bool memberIndexed = false;
    for (const std::weak_ptr<AbstractStatement> &weak : std::dynamic_pointer_cast<ScopeStatement>(parent)->children.values("method")) {
        if (weak.lock() == statement) {
            memberIndexed = true;
            break;
        }
    }
    QVERIFY(memberIndexed);
}

void TestCppParser::test_overloaded_declaration_definition_merge()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString declaration = tmp.filePath("declare.h");
    QString otherDeclaration = tmp.filePath("declare_other.h");
    QString definition = tmp.filePath("define.h");
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeLines(declaration, {"namespace N { int f(int); }"}));
    QVERIFY(writeLines(otherDeclaration, {"namespace N { int f(double); }"}));
    QVERIFY(writeLines(definition, {"namespace N { int f(double value) { return int(value); } }"}));
    QVERIFY(writeLines(main, {"#include \"declare.h\"", "#include \"declare_other.h\"",
                              "#include \"define.h\""}));

    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(main);
    CppParser::parseFileBlocking(mParser, main, "");
    PStatementList namespaces = mParser->findNamespace("N");
    QVERIFY(namespaces && namespaces->count() == 1);
    auto nameSpace = std::dynamic_pointer_cast<NamespaceStatement>(namespaces->first());
    QVERIFY(nameSpace);
    QCOMPARE(nameSpace->declarations.count(), 3);
    auto overloadedFunctions = [&]() {
        QList<PStatement> result;
        for (const PStatement &nameSpace : *namespaces) {
            for (const PStatement &statement : mParser->membersOfStatement(nameSpace)) {
                if (statement->fullName == "N::f")
                    result.append(statement);
            }
        }
        return result;
    };
    PStatement intDeclaration;
    PStatement doubleDefinition;
    for (const PStatement &statement : overloadedFunctions()) {
        if (std::dynamic_pointer_cast<Statement>(statement)->normalizedArgs == "(int)")
            intDeclaration = statement;
        else if (std::dynamic_pointer_cast<Statement>(statement)->normalizedArgs == "(double)")
            doubleDefinition = statement;
    }
    QVERIFY(intDeclaration);
    QVERIFY(doubleDefinition);
    QVERIFY(intDeclaration != doubleDefinition);
    QVERIFY(!statementHasDefinition(intDeclaration));
    QVERIFY(statementHasDefinition(doubleDefinition));
    QCOMPARE(doubleDefinition->declarations.value(otherDeclaration).boundaryAncestor, otherDeclaration);
    QCOMPARE(doubleDefinition->definition.boundaryAncestor, definition);
    QCOMPARE(doubleDefinition->definition.fileName, definition);

    mParser->invalidateFileAndDependents(definition);
    QVERIFY(!statementHasDefinition(doubleDefinition));
    QVERIFY(!statementHasDefinition(intDeclaration));
    QCOMPARE(overloadedFunctions().count(), 2);
}

void TestCppParser::test_statement_declaration_navigation_selection()
{
    StatementModel model;
    PStatement statement = StatementFactory::createVariable({}, "value", "value");
    model.addDeclaration(statement, "other.h", SourceRange{{10, 0}, {10, 1}},
                         "current.tcc", {});
    model.addDeclaration(statement, "current.tcc", SourceRange{{20, 0}, {20, 1}},
                         "context.h", {});
    StatementOccurrence selected = statementDeclarationForNavigation(statement, "current.tcc");
    QCOMPARE(selected.fileName, "current.tcc");
    QCOMPARE(selected.range.start.line, 20);

    PStatement contextStatement = StatementFactory::createVariable({}, "contextValue", "contextValue");
    model.addDeclaration(contextStatement, "inner.h", SourceRange{{30, 0}, {30, 1}},
                         "context.h", {});
    selected = statementDeclarationForNavigation(contextStatement, "context.h");
    QCOMPARE(selected.fileName, "inner.h");
    QCOMPARE(selected.range.start.line, 30);

    PStatement definitionStatement = StatementFactory::createVariable({}, "definedValue", "definedValue");
    definitionStatement->definition = StatementOccurrence{
        "definition.cpp", SourceRange{{40, 0}, {40, 1}}, QString(), {}};
    setStatementHasDefinition(definitionStatement, true);
    selected = statementDeclarationForNavigation(definitionStatement, "current.tcc");
    QCOMPARE(selected.fileName, "definition.cpp");
    QCOMPARE(selected.range.start.line, 40);
}

void TestCppParser::test_local_declarations_in_disjoint_blocks_remain_distinct()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{"void f() {", "  { int value; }", "  { int value; }", "}"};
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "main.cpp", "");
    PStatement function = mParser->findStatement("f");
    QVERIFY(function);
    QList<PStatement> variables;
    for (const std::weak_ptr<AbstractStatement> &weakBlock : std::dynamic_pointer_cast<ScopeStatement>(function)->children) {
        PStatement block = weakBlock.lock();
        if (!block || block->kind != StatementKind::Block)
            continue;
        for (const std::weak_ptr<AbstractStatement> &weak : std::dynamic_pointer_cast<ScopeStatement>(block)->children.values("value")) {
            if (PStatement variable = weak.lock())
                variables.append(variable);
        }
    }
    QCOMPARE(variables.count(), 2);
    QVERIFY(variables[0]->parentScope.lock() != variables[1]->parentScope.lock());
}

void TestCppParser::test_namespace_index_inline_filter_and_invalidation()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{"namespace std { int value; }",
                             "namespace std { inline namespace __cxx11 { int inlineValue; } }"};
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "main.cpp", "");
    QCOMPARE(mParser->findNamespace("std")->count(), 1);
    QCOMPARE(mParser->findNamespace("std", true)->count(), 1);
    QVERIFY(mParser->findStatement("std::inlineValue"));
    QCOMPARE(mParser->findNamespace("std::__cxx11")->count(), 1);
    mParser->invalidateFileAndDependents("main.cpp");
    QVERIFY(mParser->findNamespace("std")->isEmpty());
    QVERIFY(mParser->findNamespace("std", true)->isEmpty());
    QVERIFY(mParser->findNamespace("std::__cxx11")->isEmpty());
}

void TestCppParser::test_namespace_index_does_not_promote_inline_descendants()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{"namespace outer { namespace regular { } }",
                             "namespace outer::regular { inline namespace abi { int value; } }",
                             "namespace outer::regular { int reopened; }"};
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "main.cpp", "");
    QCOMPARE(mParser->findNamespace("outer")->count(), 1);
    QCOMPARE(mParser->findNamespace("outer", true)->count(), 1);
    QCOMPARE(mParser->findNamespace("outer::regular")->count(), 1);
    QCOMPARE(mParser->findNamespace("outer::regular", true)->count(), 1);
    QVERIFY(mParser->findStatement("outer::regular::value"));
    QVERIFY(mParser->findStatement("outer::regular::reopened"));
    QVERIFY(!mParser->findStatement("outer::value"));
    mParser->invalidateFileAndDependents("main.cpp");
    QVERIFY(mParser->findNamespace("outer", true)->isEmpty());
    QVERIFY(mParser->findNamespace("outer::regular", true)->isEmpty());
}

void TestCppParser::test_reopened_namespaces_share_unique_entity()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "namespace A::B { int first; }",
            "namespace A { namespace B { int second; } }",
            "namespace A::B::C::D { int deep; }"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    PStatement a = mParser->findStatement("A");
    PStatement b = mParser->findStatement("A::B");
    PStatement c = mParser->findStatement("A::B::C");
    PStatement d = mParser->findStatement("A::B::C::D");
    QVERIFY(a && b && c && d);
    QCOMPARE(b->parentScope.lock(), a);
    QCOMPARE(c->parentScope.lock(), b);
    QCOMPARE(d->parentScope.lock(), c);
    QCOMPARE(mParser->findNamespace("A")->count(), 1);
    QCOMPARE(mParser->findNamespace("A::B")->count(), 1);
    auto namespaceA = std::dynamic_pointer_cast<NamespaceStatement>(a);
    auto namespaceB = std::dynamic_pointer_cast<NamespaceStatement>(b);
    QCOMPARE(namespaceA->declarations.count(), 3);
    QCOMPARE(namespaceB->declarations.count(), 3);
    QSet<int> namespaceBLines;
    for (const StatementOccurrence &occurrence : namespaceB->declarations) {
        QCOMPARE(occurrence.fileName, "text.cpp");
        namespaceBLines.insert(occurrence.range.start.line);
    }
    QCOMPARE(namespaceBLines, QSet<int>({0, 1, 2}));
    QVERIFY(mParser->findStatement("A::B::first"));
    QVERIFY(mParser->findStatement("A::B::second"));
    QVERIFY(mParser->findStatement("A::B::C::D::deep"));
}

void TestCppParser::test_namespace_occurrence_invalidation_across_roots()
{
    mParser->setOnGetFileStream([](const QString &fileName, QStringList &buffer, int &) {
        if (fileName == "a.cpp")
            buffer = QStringList{"namespace N::Deep { int fromA; }"};
        else if (fileName == "b.cpp")
            buffer = QStringList{"namespace N { namespace Deep { int fromB; } }"};
        else
            return false;
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "a.cpp", "");
    CppParser::parseFileBlocking(mParser, "b.cpp", "");

    PStatement n = mParser->findStatement("N");
    PStatement deep = mParser->findStatement("N::Deep");
    QVERIFY(n && deep);
    auto namespaceN = std::dynamic_pointer_cast<NamespaceStatement>(n);
    auto namespaceDeep = std::dynamic_pointer_cast<NamespaceStatement>(deep);
    QCOMPARE(namespaceN->declarations.count(), 2);
    QCOMPARE(namespaceDeep->declarations.count(), 2);
    QVERIFY(namespaceN->declarations.contains("a.cpp"));
    QVERIFY(namespaceN->declarations.contains("b.cpp"));
    QVERIFY(mParser->findStatement("N::Deep::fromA"));
    QVERIFY(mParser->findStatement("N::Deep::fromB"));

    mParser->invalidateFileAndDependents("a.cpp");
    QVERIFY(!mParser->findStatement("N::Deep::fromA"));
    QVERIFY(mParser->findStatement("N::Deep::fromB"));
    QCOMPARE(mParser->findStatement("N"), n);
    QCOMPARE(mParser->findStatement("N::Deep"), deep);
    QCOMPARE(namespaceDeep->declarations.count(), 1);
    QVERIFY(namespaceDeep->declarations.contains("b.cpp"));
    QCOMPARE(namespaceDeep->declarations.value("b.cpp").fileName, "b.cpp");
    QCOMPARE(namespaceDeep->declarations.value("b.cpp").range.start.line, 0);

    mParser->invalidateFileAndDependents("b.cpp");
    QVERIFY(!mParser->findStatement("N"));
    QVERIFY(!mParser->findStatement("N::Deep"));
}

void TestCppParser::test_anonymous_namespaces_remain_distinct()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "namespace { int first; }",
            "namespace { int second; }"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    const auto anonymous = mParser->statementList().childrenStatements().values("");
    QCOMPARE(anonymous.count(), 2);
    PStatement firstScope = mParser->findScopeStatement("text.cpp", 0, 16);
    PStatement secondScope = mParser->findScopeStatement("text.cpp", 1, 16);
    QVERIFY(firstScope && secondScope);
    QVERIFY(firstScope != secondScope);
    QVERIFY(mParser->findStatement("first"));
    QVERIFY(mParser->findStatement("second"));
}

void TestCppParser::test_inline_namespace_occurrence_invalidation()
{
    mParser->setOnGetFileStream([](const QString &fileName, QStringList &buffer, int &) {
        if (fileName == "plain.cpp")
            buffer = QStringList{"namespace N { namespace V { int plain; } }"};
        else if (fileName == "inline.cpp")
            buffer = QStringList{"namespace N { inline namespace V { int visible; } }"};
        else
            return false;
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "plain.cpp", "");
    CppParser::parseFileBlocking(mParser, "inline.cpp", "");

    PStatement v = mParser->findStatement("N::V");
    QVERIFY(v);
    QCOMPARE(std::dynamic_pointer_cast<NamespaceStatement>(v)->declarations.count(), 2);
    QVERIFY(mParser->findStatement("N::visible"));
    QVERIFY(mParser->findStatement("N::plain"));

    mParser->invalidateFileAndDependents("inline.cpp");
    QVERIFY(!mParser->findStatement("N::visible"));
    QVERIFY(mParser->findStatement("N::V::plain"));
    QCOMPARE(mParser->findStatement("N::V"), v);
    auto namespaceV = std::dynamic_pointer_cast<NamespaceStatement>(v);
    QCOMPARE(namespaceV->declarations.count(), 1);
    QVERIFY(namespaceV->declarations.contains("plain.cpp"));
    QVERIFY(!namespaceV->declSpecifierProperties.testFlag(DeclSpecifierProperty::Inline));
    QCOMPARE(mParser->findNamespace("N", true)->count(), 1);

    CppParser::parseFileBlocking(mParser, "inline.cpp", "");
    QCOMPARE(mParser->findStatement("N::V"), v);
    QCOMPARE(namespaceV->declarations.count(), 2);
    QVERIFY(namespaceV->declSpecifierProperties.testFlag(DeclSpecifierProperty::Inline));
    QVERIFY(mParser->findStatement("N::visible"));
}

void TestCppParser::test_inline_namespace_overloads()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "namespace N { inline namespace V {",
            "  void f(int);",
            "  void f(double);",
            "} }"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");

    PStatement n = mParser->findStatement("N");
    QVERIFY(n);
    const auto aliases = mParser->statementList().childrenStatements(n).values("f");
    QCOMPARE(aliases.count(), 2);
    QSet<const AbstractStatement *> targets;
    for (const std::weak_ptr<AbstractStatement> &weak : aliases) {
        PStatement statement = weak.lock();
        QVERIFY(statement && statement->kind == StatementKind::InlineAlias);
        PStatement target = std::dynamic_pointer_cast<InlineAliasStatement>(statement)->target.lock();
        QVERIFY(target);
        targets.insert(target.get());
    }
    QCOMPARE(targets.count(), 2);
    int visibleOverloads = 0;
    for (const PStatement &statement : mParser->membersOfStatement(n)) {
        if (statement->command == "f")
            ++visibleOverloads;
    }
    QCOMPARE(visibleOverloads, 2);

    CppParser::parseFileBlocking(mParser, "text.cpp", "");
    n = mParser->findStatement("N");
    QVERIFY(n);
    QCOMPARE(mParser->statementList().childrenStatements(n).values("f").count(), 2);
}

void TestCppParser::test_stop_parsing_clears_results_before_finish()
{
    mParser->addHardDefineByLine("#define __STOP_TEST__ 1");
    auto entered = std::make_shared<QSemaphore>();
    auto release = std::make_shared<QSemaphore>();
    auto blockFirstRead = std::make_shared<std::atomic_bool>(true);
    mParser->setOnGetFileStream([=](const QString &, QStringList &buffer, int &) {
        if (blockFirstRead->exchange(false)) {
            entered->release();
            release->acquire();
        }
        buffer = QStringList{"int value;"};
        return true;
    }, [](const QString &) { return 1; });
    QObject context;
    int statementCountAtFinish = -1;
    bool hasFileInfoAtFinish = false;
    connect(mParser.get(), &CppParser::parseFinished, &context, [&] {
        statementCountAtFinish = mParser->statementList().count();
        hasFileInfoAtFinish = static_cast<bool>(mParser->findFileInfo("text.cpp"));
    }, Qt::DirectConnection);

    CppParser::parseFileNonBlocking(mParser, "text.cpp", "");
    QVERIFY(entered->tryAcquire(1, 5000));
    mParser->stopParsing();
    release->release();
    QTRY_VERIFY(!mParser->parsing());

    QCOMPARE(statementCountAtFinish, 1);
    QVERIFY(!hasFileInfoAtFinish);
    QVERIFY(!mParser->findStatement("value"));
    QVERIFY(mParser->findStatement("__STOP_TEST__"));
    QVERIFY(!mParser->findFileInfo("text.cpp"));
}

void TestCppParser::test_application_exit_stops_parsing_without_cleanup()
{
    for (bool stopLocally : {false, true}) {
        init_parser();
        auto entered = std::make_shared<QSemaphore>();
        auto release = std::make_shared<QSemaphore>();
        auto blockFirstRead = std::make_shared<std::atomic_bool>(true);
        mParser->setOnGetFileStream([=](const QString &, QStringList &buffer, int &) {
            if (blockFirstRead->exchange(false)) {
                entered->release();
                release->acquire();
            }
            buffer = QStringList{"int value;"};
            return true;
        }, [](const QString &) { return 1; });
        QObject context;
        int statementCountAtFinish = -1;
        PParsedFileInfo fileInfoAtFinish;
        connect(mParser.get(), &CppParser::parseFinished, &context, [&] {
            statementCountAtFinish = mParser->statementList().count();
            fileInfoAtFinish = mParser->findFileInfo("text.cpp");
        }, Qt::DirectConnection);

        CppParser::parseFileNonBlocking(mParser, "text.cpp", "");
        QVERIFY(entered->tryAcquire(1, 5000));
        CppParser::prepareForApplicationExit();
        auto restoreExitState = finally([] {
            CppParser::resetApplicationExitFlagForTest();
        });
        if (stopLocally)
            mParser->stopParsing();
        release->release();
        QTRY_VERIFY(!mParser->parsing());

        QCOMPARE(statementCountAtFinish, 0);
        QVERIFY(fileInfoAtFinish);
        std::weak_ptr<ParsedFileInfo> fileInfo = fileInfoAtFinish;
        mParser.reset();
        QVERIFY(!fileInfo.expired());
    }
}

void TestCppParser::test_normal_destructor_releases_resources()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{"int value;"};
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");
    std::weak_ptr<AbstractStatement> statement = mParser->findStatement("value");
    std::weak_ptr<ParsedFileInfo> fileInfo = mParser->findFileInfo("text.cpp");
    QVERIFY(!statement.expired());
    QVERIFY(!fileInfo.expired());

    mParser.reset();

    QVERIFY(statement.expired());
    QVERIFY(fileInfo.expired());
}

void TestCppParser::test_application_exit_destructor_abandons_resources()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{"int value;"};
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "text.cpp", "");
    std::weak_ptr<AbstractStatement> statement = mParser->findStatement("value");
    std::weak_ptr<ParsedFileInfo> fileInfo = mParser->findFileInfo("text.cpp");

    CppParser::prepareForApplicationExit();
    int statementCount = mParser->statementList().count();
    bool hasFileInfo = static_cast<bool>(mParser->findFileInfo("text.cpp"));
    mParser.reset();
    CppParser::resetApplicationExitFlagForTest();

    QCOMPARE(statementCount, 1);
    QVERIFY(hasFileInfo);
    QVERIFY(!statement.expired());
    QVERIFY(!fileInfo.expired());
}


void TestCppParser::test_parse_checks_root_and_changes()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeLines(main, {"int first;"}));
    CppParser::parseFileBlocking(mParser, main, "");
    PStatement first = mParser->findStatement("first");
    QVERIFY(first);
    QCOMPARE(mParser->preprocessorEventCountsForTest(main).scan, 1);

    CppParser::parseFileBlocking(mParser, main, "");
    QCOMPARE(mParser->findStatement("first"), first);
    QCOMPARE(mParser->preprocessorEventCountsForTest(main).scan, 1);

    QVERIFY(writeLines(main, {"int second;"}));
    CppParser::parseFileBlocking(mParser, main, "");
    QVERIFY(mParser->findStatement("second"));
    QVERIFY(!mParser->findStatement("first"));
    QCOMPARE(mParser->preprocessorEventCountsForTest(main).scan, 2);
}

void TestCppParser::test_context_file_info_controls_header_coverage()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString main = tmp.filePath("main.cpp");
    QString header = tmp.filePath("header.h");
    QVERIFY(writeLines(header, {"int header_value;"}));
    QVERIFY(mParser->isFileParsedInContext(header, main));

    QVERIFY(writeLines(main, {"int context_value;"}));
    CppParser::parseFileBlocking(mParser, main, "");
    QVERIFY(!mParser->isFileParsedInContext(header, main));

    QVERIFY(writeLines(main, {"#include \"header.h\"", "int context_value;"}));
    CppParser::parseFileBlocking(mParser, main, "");
    QVERIFY(mParser->isFileParsedInContext(header, main));
}

void TestCppParser::test_queued_parse_skips_completed_root()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString main = tmp.filePath("main.cpp");
    QVERIFY(writeLines(main, {"int value;"}));
    auto entered = std::make_shared<QSemaphore>();
    auto release = std::make_shared<QSemaphore>();
    auto readCount = std::make_shared<std::atomic_int>(0);
    mParser->setOnGetFileStream([=](const QString &, QStringList &, int &) {
        if (readCount->fetch_add(1) == 0) {
            entered->release();
            release->acquire();
        }
        return false;
    }, [](const QString &) { return 1; });

    CppParser::parseFileNonBlocking(mParser, main, "");
    QVERIFY(entered->tryAcquire(1, 5000));
    CppParser::parseFileNonBlocking(mParser, main, "");
    release->release();
    QTRY_VERIFY(!mParser->parsing());
    QCOMPARE(readCount->load(), 1);
    QCOMPARE(mParser->preprocessorEventCountsForTest(main).scan, 1);
    QVERIFY(mParser->findStatement("value"));
}


void TestCppParser::test_project_parse_checks_all_files()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QString main = tmp.filePath("main.cpp");
    QString header = tmp.filePath("header.h");
    QVERIFY(writeLines(main, {"#include \"header.h\"", "int main_value;"}));
    QVERIFY(writeLines(header, {"int before;"}));
    mParser->addIncludePath(tmp.path());
    mParser->addProjectFile(main);
    CppParser::parseFileBlocking(mParser, main, "");
    PStatement before = mParser->findStatement("before");
    QVERIFY(before);
    QCOMPARE(mParser->preprocessorEventCountsForTest(main).scan, 1);

    CppParser::parseFileBlocking(mParser, main, "");
    QCOMPARE(mParser->findStatement("before"), before);
    QCOMPARE(mParser->preprocessorEventCountsForTest(main).scan, 1);

    QVERIFY(writeLines(header, {"int after;"}));
    CppParser::parseFileBlocking(mParser, main, "");
    QVERIFY(mParser->findStatement("after"));
    QVERIFY(!mParser->findStatement("before"));
    QCOMPARE(mParser->preprocessorEventCountsForTest(main).scan, 2);
}


void TestCppParser::test_parse_uses_content_versions()
{
    auto content = std::make_shared<QStringList>(QStringList{"int first;"});
    auto version = std::make_shared<int>(1);
    mParser->setOnGetFileStream([content, version](const QString &, QStringList &buffer,
                                int &streamVersion) {
        buffer = *content;
        streamVersion = *version;
        return true;
    }, [version](const QString &) {
        return *version;
    });
    CppParser::parseFileBlocking(mParser, "editor.cpp", "");
    PStatement first = mParser->findStatement("first");
    QVERIFY(first);
    QCOMPARE(mParser->preprocessorEventCountsForTest("editor.cpp").scan, 1);

    CppParser::parseFileBlocking(mParser, "editor.cpp", "");
    QCOMPARE(mParser->findStatement("first"), first);
    QCOMPARE(mParser->preprocessorEventCountsForTest("editor.cpp").scan, 1);

    *content = QStringList{"int second;"};
    ++*version;
    CppParser::parseFileBlocking(mParser, "editor.cpp", "");
    QVERIFY(mParser->findStatement("second"));
    QVERIFY(!mParser->findStatement("first"));
    QCOMPARE(mParser->preprocessorEventCountsForTest("editor.cpp").scan, 2);
}


void TestCppParser::test_lambda_function_argument_scope()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "struct Ui { void panel(); };",
            "struct Stack { int next(); };",
            "struct Window { void run(void (*)(Ui &)); };",
            "void test() {",
            "    Window win;",
            "    win.run([&](Ui &ui) {",
            "        ui.panel();",
            "        Stack col;",
            "        col.next();",
            "    });",
            "}"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "main.cpp", "");

    PStatement ui = mParser->findStatementOf("main.cpp", "ui", 6, 0);
    QVERIFY(ui);
    QCOMPARE(ui->kind, StatementKind::Parameter);
    QCOMPARE(std::dynamic_pointer_cast<Statement>(ui)->typeInfo.toString(), QString("Ui &"));
    QVERIFY(statementHasDefinition(ui));
    QCOMPARE(ui->definition.range.start.line, 5);

    PStatement col = mParser->findStatementOf("main.cpp", "col", 8, 0);
    QVERIFY(col);
    QCOMPARE(col->kind, StatementKind::Variable);
    QCOMPARE(col->scope, StatementScope::Local);
    QCOMPARE(std::dynamic_pointer_cast<Statement>(col)->typeInfo.toString(), QString("Stack"));
    QVERIFY(statementHasDefinition(col));
    QCOMPARE(col->definition.range.start.line, 7);

    PStatement scope = mParser->findScopeStatement("main.cpp", 6, 0);
    QVERIFY(scope);
    QCOMPARE(scope->kind, StatementKind::OverloadedOperator);
    QVERIFY(mParser->findStatementOf("main.cpp", QStringList{"ui", ".", "panel"}, 6, 0));
    QVERIFY(mParser->findStatementOf("main.cpp", QStringList{"col", ".", "next"}, 8, 0));
}


void TestCppParser::test_nested_lambda_function_argument_scope()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "struct Ui { void panel(); };",
            "struct Stack { int next(); };",
            "struct Window { void run(void (*)(Ui &)); };",
            "void test() {",
            "    Window win;",
            "    win.run([&](Ui &outer) {",
            "        win.run([&](Ui &inner) {",
            "            outer.panel();",
            "            inner.panel();",
            "            Stack col;",
            "            col.next();",
            "        });",
            "    });",
            "}"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "main.cpp", "");

    PStatement outer = mParser->findStatementOf("main.cpp", "outer", 7, 0);
    QVERIFY(outer);
    QCOMPARE(outer->kind, StatementKind::Parameter);
    QCOMPARE(outer->definition.range.start.line, 5);

    PStatement inner = mParser->findStatementOf("main.cpp", "inner", 8, 0);
    QVERIFY(inner);
    QCOMPARE(inner->kind, StatementKind::Parameter);
    QCOMPARE(inner->definition.range.start.line, 6);
    QVERIFY(inner != outer);

    PStatement col = mParser->findStatementOf("main.cpp", "col", 11, 0);
    QVERIFY(col);
    QCOMPARE(col->kind, StatementKind::Variable);
    QCOMPARE(col->scope, StatementScope::Local);
    QCOMPARE(col->definition.range.start.line, 9);
    QVERIFY(mParser->findStatementOf("main.cpp", QStringList{"outer", ".", "panel"}, 7, 0));
    QVERIFY(mParser->findStatementOf("main.cpp", QStringList{"inner", ".", "panel"}, 8, 0));
    QVERIFY(mParser->findStatementOf("main.cpp", QStringList{"col", ".", "next"}, 11, 0));
}

void TestCppParser::test_lambda_evaluation_reuses_parse_statement()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "template<typename T> T identity(T value) { return value; }",
            "void test() {",
            "    auto result = identity(  [](const int &value) { return value; });",
            "    auto other = identity(  [](const int &value) { return value + 1; });",
            "    result(1);",
            "}"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "main.cpp", "");

    QVector<PStatement> lambdas;
    mParser->statementList().forEachStatement([&](const PStatement &statement) {
        if (statement->kind == StatementKind::Lambda)
            lambdas.append(statement);
    });
    QCOMPARE(lambdas.count(), 2);
    QVERIFY(lambdas.first()->command != lambdas.last()->command);
    PStatement result = mParser->findStatementOf("main.cpp", "result", 2, 0);
    QVERIFY(result);
    PStatement resultType = std::dynamic_pointer_cast<Statement>(result)->typeInfo.declaration.lock();
    QVERIFY(lambdas.contains(resultType));
    PStatement other = mParser->findStatementOf("main.cpp", "other", 3, 0);
    QVERIFY(other);
    QVERIFY(std::dynamic_pointer_cast<Statement>(other)->typeInfo.declaration.lock()
            != resultType);

    int statementCount = mParser->statementList().count();
    PStatement scope = mParser->findScopeStatement("main.cpp", 4, 0);
    QVERIFY(scope);
    QStringList expression{"result", "(", "1", ")"};
    EvalResult evaluated = mParser->evalExpression("main.cpp", expression, scope);
    QCOMPARE(evaluated.type.qualifiedName, "int");
    QCOMPARE(mParser->statementList().count(), statementCount);
}

void TestCppParser::test_parallel_lambda_arguments()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "template<typename F, typename G> int run(F first, G second) {",
            "    return first() + second();",
            "}",
            "void test() {",
            "    auto result = run([]() { return 1; }, []() { return 2; });",
            "}"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "main.cpp", "");

    QVector<PStatement> lambdas;
    mParser->statementList().forEachStatement([&](const PStatement &statement) {
        if (statement->kind == StatementKind::Lambda)
            lambdas.append(statement);
    });
    QCOMPARE(lambdas.count(), 2);
    QVERIFY(lambdas.first()->command != lambdas.last()->command);
    QCOMPARE(lambdas.first()->definition.range.start.line, 4);
    QCOMPARE(lambdas.last()->definition.range.start.line, 4);
    QVERIFY(lambdas.first()->definition.range.start.column
            != lambdas.last()->definition.range.start.column);
    PStatement result = mParser->findStatementOf("main.cpp", "result", 4, 0);
    QVERIFY(result);
    QCOMPARE(std::dynamic_pointer_cast<Statement>(result)->typeInfo.qualifiedName, "int");
}

void TestCppParser::test_qualified_name_lookup_preserves_template_scope()
{
    mParser->setOnGetFileStream([](const QString &, QStringList &buffer, int &) {
        buffer = QStringList{
            "namespace N {",
            "struct Inner {};",
            "template<typename T> struct Box {};",
            "template<> struct Box<N::Inner> {};",
            "}"
        };
        return true;
    }, [](const QString &) { return 1; });
    CppParser::parseFileBlocking(mParser, "main.cpp", "");

    QVERIFY(mParser->findStatement("N::Box"));
    PStatement specialization = mParser->findStatement("N::Box<N::Inner>");
    QVERIFY(specialization);
    QVERIFY(statementHasDefinition(specialization));
    QCOMPARE(specialization->definition.fileName, "main.cpp");
}

void TestCppParser::test_qualified_name_splitter()
{
    QCOMPARE(splitQualifiedName("N::value"), QStringList({"N", "value"}));
    QCOMPARE(splitQualifiedName("N::Box<N::Inner>"),
             QStringList({"N", "Box<N::Inner>"}));
    QCOMPARE(splitQualifiedName("N::Box<std::pair<A::B, C::D>>"),
             QStringList({"N", "Box<std::pair<A::B, C::D>>"}));
    QCOMPARE(splitQualifiedName("N::Box<decltype(N::make())>"),
             QStringList({"N", "Box<decltype(N::make())>"}));
    QCOMPARE(splitQualifiedName("N::operator<<"),
             QStringList({"N", "operator<<"}));
    QCOMPARE(splitQualifiedName("N::operator()"),
             QStringList({"N", "operator()"}));
    QCOMPARE(splitQualifiedName("N::operator\"\"_test"),
             QStringList({"N", "operator\"\"_test"}));
}

void TestCppParser::test_unterminated_condition_does_not_run_past_header_boundary()
{
    mParser->setOnGetFileStream([](const QString &fileName, QStringList &buffer, int &) {
        if (fileName == "boundary.h") {
            buffer = QStringList{
                "#pragma once",
                "inline void header_fn() {",
                "    if (flag < 1 {",
                "    }",
                "}"
            };
            return true;
        }
        if (fileName == "main.cpp") {
            buffer = QStringList{
                "#include \"boundary.h\"",
                "struct AfterBrokenCondition { int member_after; };",
                "int global_after_broken_condition;"
            };
            return true;
        }
        return false;
    }, [](const QString &) { return 1; });

    CppParser::parseFileBlocking(mParser, "main.cpp", "");
    QVERIFY(mParser->findStatement("AfterBrokenCondition"));
    QVERIFY(mParser->findStatement("global_after_broken_condition"));
}

void TestCppParser::test_function_pointer_call_display()
{
    const QString fileName = QStringLiteral("fnptr_display.cpp");
    const QStringList lines{
        "typedef int (*FnP)(int a, double b);",
        "int (*fp)(int a, double b);",
        "FnP fp3;",
        "int normalFn(int a, double b);",
        "void testCall() {",
        "    fp(1, 2.0);",
        "    fp3(1, 2.0);",
        "    normalFn(1, 2.0);",
        "}"
    };
    PCppParser parser = std::make_shared<CppParser>();
    parser->setOnGetFileStream([&lines](const QString &, QStringList &buffer, int &) {
        buffer = lines;
        return true;
    }, [](const QString &) { return 1; });
    parser->addProjectFile(fileName);
    CppParser::parseFileBlocking(parser, fileName, "");
    PStatement scope = parser->findScopeStatement(fileName, 5, 0);
    QVERIFY(scope);

    auto displayFor = [&](const QString &expr) {
        CppTokenizer tk;
        tk.tokenize({expr});
        CppTokenizer::TokenList toks = tk.tokens();
        EvalResult r = parser->evalExpression(fileName, toks, scope);
        const auto displays = parser->functionCallDisplays({r});
        return displays.isEmpty() ? CppParser::FunctionCallDisplay() : displays.first();
    };

    for (const QString &expr : {QStringLiteral("fp(1, 2.0)"), QStringLiteral("fp3(1, 2.0)")}) {
        CppParser::FunctionCallDisplay d = displayFor(expr);
        QVERIFY2(!d.fullName.isEmpty(), qPrintable("empty display for " + expr));
        QCOMPARE(d.returnType, QStringLiteral("int"));
        QCOMPARE(d.parameters, QStringList({QStringLiteral("int a"), QStringLiteral("double b")}));
    }

    // ordinary function display contract unchanged
    CppParser::FunctionCallDisplay normal = displayFor("normalFn(1, 2.0)");
    QCOMPARE(normal.returnType, QStringLiteral("int"));
    QCOMPARE(normal.parameters, QStringList({QStringLiteral("int a"), QStringLiteral("double b")}));
}

void TestCppParser::test_cpp17_switch_init_and_structured_binding_scope()
{
    const QString fileName = QStringLiteral("cpp17_sb_scope.cpp");
    const QStringList content{
        "struct PairS { int a; double b; };",          // 0
        "PairS getPair();",                            // 1
        "PairS *getPairPtr();",                        // 2
        "int getV();",                                 // 3
        "void testFunc() {",                           // 4
        "  if (int iv = getV(); iv > 0) { (void)iv; }", // 5
        "  switch (int sv = getV(); sv) {",            // 6
        "  case 1: break;",                            // 7
        "  }",                                         // 8
        "  (void)sv;",                                 // 9
        "  PairS p;",                                  // 10
        "  auto [a0, b0] = p;",                        // 11
        "  auto& [a1, b1] = p;",                       // 12
        "  const auto& [a2, b2] = p;",                 // 13
        "  auto&& [a3, b3] = getPair();",              // 14
        "  if (auto [ix, iy] = getPair(); ix > 0) { (void)ix; }", // 15
        "  PairS arrP[2];",                            // 16
        "  for (auto [lk, lv] : arrP) { (void)lk; (void)lv; }",   // 17
        "  for (auto& [rk, rv] : arrP) { (void)rk; (void)rv; }",  // 18
        "  for (const auto& [ck, cv] : arrP) { (void)ck; (void)cv; }", // 19
        "}"
    };
    PCppParser parser = std::make_shared<CppParser>();
    parser->setOnGetFileStream([&content](const QString &, QStringList &buffer, int &) {
        buffer = content;
        return true;
    }, [](const QString &) { return 1; });
    parser->addProjectFile(fileName);
    CppParser::parseFileBlocking(parser, fileName, "");

    auto evalAt = [&](const QString &expr, int line) {
        CppTokenizer tk;
        tk.tokenize({expr});
        CppTokenizer::TokenList toks = tk.tokens();
        return parser->evalExpression(fileName, toks, parser->findScopeStatement(fileName, line, 8));
    };

    // switch init-statement variable lives in switch scope, visible inside case body, not after switch
    PStatement sv = parser->findStatementOf(fileName, QStringLiteral("sv"), 6, 16);
    QVERIFY2(sv != nullptr, "switch init variable sv missing");
    QCOMPARE(sv->kind, StatementKind::Variable);
    QCOMPARE(sv->scope, StatementScope::Local);
    QCOMPARE(statementType(sv), QStringLiteral("int"));
    QVERIFY(evalAt("sv", 7).isValid());
    QVERIFY(!evalAt("sv", 9).isValid());

    // existing if init-statement contract intact
    QVERIFY(parser->findStatementOf(fileName, QStringLiteral("iv"), 5, 8));
    QVERIFY(evalAt("iv", 5).isValid());

    // all cv/ref structured bindings create both binding names
    for (int line = 11; line <= 14; ++line) {
        QStringList names;
        if (line == 11) names = QStringList({QStringLiteral("a0"), QStringLiteral("b0")});
        if (line == 12) names = QStringList({QStringLiteral("a1"), QStringLiteral("b1")});
        if (line == 13) names = QStringList({QStringLiteral("a2"), QStringLiteral("b2")});
        if (line == 14) names = QStringList({QStringLiteral("a3"), QStringLiteral("b3")});
        for (const QString &n : names) {
            PStatement s = parser->findStatementOf(fileName, n, line, 0);
            QVERIFY2(s != nullptr, qPrintable(QStringLiteral("missing structured binding ") + n));
            QCOMPARE(s->kind, StatementKind::Variable);
            QCOMPARE(s->scope, StatementScope::Local);
        }
    }
    QCOMPARE(statementType(parser->findStatementOf(fileName, QStringLiteral("a3"), 14, 0)),
             QStringLiteral("int &&"));
    QCOMPARE(statementType(parser->findStatementOf(fileName, QStringLiteral("b3"), 14, 0)),
             QStringLiteral("double &&"));

    // if-condition structured bindings visible inside if body
    QVERIFY(parser->findStatementOf(fileName, QStringLiteral("ix"), 15, 8));
    QVERIFY(parser->findStatementOf(fileName, QStringLiteral("iy"), 15, 8));
    QVERIFY(evalAt("ix", 15).isValid());

    // range-for structured bindings visible inside loop body and not outside
    const QStringList loopNames = {QStringLiteral("lk"), QStringLiteral("lv"), QStringLiteral("rk"),
                                   QStringLiteral("rv"), QStringLiteral("ck"), QStringLiteral("cv")};
    for (int i = 0; i < loopNames.size(); ++i) {
        const QString &n = loopNames[i];
        const int line = 17 + (i / 2);
        PStatement s = parser->findStatementOf(fileName, n, line, 8);
        QVERIFY2(s != nullptr, qPrintable(QStringLiteral("missing range-for binding ") + n));
        QCOMPARE(s->kind, StatementKind::Variable);
        QCOMPARE(s->scope, StatementScope::Local);
        QVERIFY2(evalAt(n, line).isValid(), qPrintable(n + " not visible inside its loop body"));
        QVERIFY2(!evalAt(n, 20).isValid(),
                 qPrintable(n + " leaked outside its loop body"));
    }
}

void TestCppParser::test_cpp17_structured_binding_types()
{
    const QString fileName = QStringLiteral("cpp17_sb_types.cpp");
    const QStringList content{
        "namespace std {",                                                             // 0
        "template<typename T> struct vector { using value_type = T; };",               // 1
        "template<typename T1, typename T2> struct pair { T1 first; T2 second; };",    // 2
        "template<typename A, typename B, typename C> struct tuple { A a; B b; C c; };", // 3
        "template<typename T, int N> struct array { T data[N]; };",                    // 4
        "}",                                                                           // 5
        "struct Point { int x; double y; };",                                          // 6
        "struct Ord { double zeta; int alpha; };",                                     // 7
        "struct WithConst { const int m; long n; };",                                  // 8
        "template<typename T> struct TmplAgg { T item; long other; };",                // 9
        "void testSbTypes() {",                                                        // 10
        "  int arr[3];",                                                               // 11
        "  auto [a0, a1] = arr;",                                                      // 12
        "  Point p;",                                                                  // 13
        "  auto [x, y] = p;",                                                          // 14
        "  Ord o;",                                                                    // 15
        "  auto [z, al] = o;",                                                         // 16
        "  const auto [cx, cy] = p;",                                                  // 17
        "  auto& [rx, ry] = p;",                                                       // 18
        "  const auto& [crx, cry] = p;",                                               // 19
        "  WithConst wc;",                                                             // 20
        "  auto [cm, cn] = wc;",                                                       // 21
        "  TmplAgg<short> ta;",                                                        // 22
        "  auto [ti, tn] = ta;",                                                       // 23
        "  std::pair<int, double> pr;",                                                // 24
        "  auto [pk, pv] = pr;",                                                       // 25
        "  std::tuple<int, double, char> tp;",                                         // 26
        "  auto [t0, t1, t2] = tp;",                                                   // 27
        "  std::array<long, 3> ar;",                                                   // 28
        "  auto [e0, e1, e2] = ar;",                                                   // 29
        "  Point arrP[2];",                                                            // 30
        "  for (auto [k, v] : arrP) { (void)k; }",                                     // 31
        "  for (auto& [rk2, rv2] : arrP) { (void)rk2; }",                              // 32
        "  for (const auto& [ck2, cv2] : arrP) { (void)ck2; }",                        // 33
        "  std::vector<Point> vp;",                                                    // 34
        "  for (auto [vk, vv] : vp) { (void)vk; }",                                    // 35
        "}"                                                                            // 36
    };
    PCppParser parser = std::make_shared<CppParser>();
    parser->setOnGetFileStream([&content](const QString &, QStringList &buffer, int &) {
        buffer = content;
        return true;
    }, [](const QString &) { return 1; });
    parser->addProjectFile(fileName);
    CppParser::parseFileBlocking(parser, fileName, "");

    auto checkType = [&](int line, const QString &name, const QString &expected) {
        PStatement s = parser->findStatementOf(fileName, name, line, 8);
        QVERIFY2(s != nullptr, qPrintable(QStringLiteral("missing binding ") + name));
        QCOMPARE(statementType(s), expected);
    };

    checkType(12, QStringLiteral("a0"), QStringLiteral("int"));
    checkType(12, QStringLiteral("a1"), QStringLiteral("int"));
    checkType(14, QStringLiteral("x"), QStringLiteral("int"));
    checkType(14, QStringLiteral("y"), QStringLiteral("double"));
    // member source order (zeta before alpha), not alphabetical children order
    checkType(16, QStringLiteral("z"), QStringLiteral("double"));
    checkType(16, QStringLiteral("al"), QStringLiteral("int"));
    checkType(17, QStringLiteral("cx"), QStringLiteral("const int"));
    checkType(17, QStringLiteral("cy"), QStringLiteral("const double"));
    checkType(18, QStringLiteral("rx"), QStringLiteral("int &"));
    checkType(18, QStringLiteral("ry"), QStringLiteral("double &"));
    checkType(19, QStringLiteral("crx"), QStringLiteral("const int &"));
    checkType(19, QStringLiteral("cry"), QStringLiteral("const double &"));
    checkType(21, QStringLiteral("cm"), QStringLiteral("const int"));
    checkType(21, QStringLiteral("cn"), QStringLiteral("long"));
    // template argument substitution in aggregate members
    checkType(23, QStringLiteral("ti"), QStringLiteral("short"));
    checkType(23, QStringLiteral("tn"), QStringLiteral("long"));
    checkType(25, QStringLiteral("pk"), QStringLiteral("int"));
    checkType(25, QStringLiteral("pv"), QStringLiteral("double"));
    checkType(27, QStringLiteral("t0"), QStringLiteral("int"));
    checkType(27, QStringLiteral("t1"), QStringLiteral("double"));
    checkType(27, QStringLiteral("t2"), QStringLiteral("char"));
    checkType(29, QStringLiteral("e0"), QStringLiteral("long"));
    checkType(29, QStringLiteral("e1"), QStringLiteral("long"));
    checkType(29, QStringLiteral("e2"), QStringLiteral("long"));
    checkType(31, QStringLiteral("k"), QStringLiteral("int"));
    checkType(31, QStringLiteral("v"), QStringLiteral("double"));
    checkType(32, QStringLiteral("rk2"), QStringLiteral("int &"));
    checkType(32, QStringLiteral("rv2"), QStringLiteral("double &"));
    checkType(33, QStringLiteral("ck2"), QStringLiteral("const int &"));
    checkType(33, QStringLiteral("cv2"), QStringLiteral("const double &"));
    checkType(35, QStringLiteral("vk"), QStringLiteral("int"));
    checkType(35, QStringLiteral("vv"), QStringLiteral("double"));

    auto evalAt = [&](const QString &expr, int line) {
        CppTokenizer tk;
        tk.tokenize({expr});
        CppTokenizer::TokenList toks = tk.tokens();
        return parser->evalExpression(fileName, toks, parser->findScopeStatement(fileName, line, 8));
    };
    EvalResult yEval = evalAt(QStringLiteral("y"), 14);
    QVERIFY(yEval.isValid());
    QCOMPARE(yEval.type.qualifiedName, QStringLiteral("double"));
    EvalResult vEval = evalAt(QStringLiteral("vv"), 35);
    QVERIFY(vEval.isValid());
    QCOMPARE(vEval.type.qualifiedName, QStringLiteral("double"));
    EvalResult rxEval = evalAt(QStringLiteral("rx"), 18);
    QVERIFY(rxEval.isValid());
    QCOMPARE(rxEval.type.qualifiedName, QStringLiteral("int"));
    EvalResult cryEval = evalAt(QStringLiteral("cry"), 19);
    QVERIFY(cryEval.isValid());
    QCOMPARE(cryEval.type.qualifiedName, QStringLiteral("double"));
}

void TestCppParser::test_cpp17_ctad()
{
    const QString fileName = QStringLiteral("cpp17_ctad.cpp");
    QStringList content{
        "namespace std {",                                                             // 0
        "template<typename T> struct vector { using value_type = T; vector(T); vector(T, T); };", // 1
        "template<typename T1, typename T2> struct pair { pair(T1, T2); };",           // 2
        "}",                                                                           // 3
        "template<typename T> struct Box { T v; Box(T); };",                           // 4
        "Box<int> makeIntBox();",                                                      // 5
        "template<typename A, typename B> struct Duo { Duo(A, B); };",                 // 6
        "template<typename T, typename U> struct PairEx { PairEx(T, U); };",           // 7
        "template<typename T> PairEx(T) -> PairEx<T, int>;",                           // 8
        "void testCtad() {",                                                           // 9
        "  Box b1{42};",                                                               // 10
        "  Box b2(7);",                                                                // 11
        "  Box b3 = Box<int>(9);",                                                     // 12
        "  std::vector v{1};",                                                         // 13
        "  std::pair p{1, 2.5};",                                                      // 14
        "  Duo d{1, 2.5};",                                                            // 15
        "  PairEx ex1{7};",                                                            // 16
        "  PairEx ex2{1, 2.5};",                                                       // 17
        "}",                                                                           // 18
        "template<typename T, typename U> struct NoBind { NoBind(T); };",              // 19
        "void testCtadNoBind() {",                                                     // 20
        "  NoBind nb{1};",                                                             // 21
        "}"                                                                            // 22
    };
    PCppParser parser = std::make_shared<CppParser>();
    parser->setOnGetFileStream([&content](const QString &, QStringList &buffer, int &) {
        buffer = content;
        return true;
    }, [](const QString &) { return 1; });
    parser->addProjectFile(fileName);
    CppParser::parseFileBlocking(parser, fileName, "");

    auto typeOfAt = [&](const QString &name, int line, TypeInfo &out) {
        PStatement s = parser->findStatementOf(fileName, name, line, 0);
        QVERIFY2(s != nullptr, qPrintable(QStringLiteral("missing CTAD variable ") + name));
        QCOMPARE(s->kind, StatementKind::Variable);
        out = static_cast<const Statement *>(s.get())->typeInfo;
    };
    auto checkCtad = [&](int line, const QString &name, const QString &expectedBase,
                         const QStringList &expectedArgs) {
        TypeInfo info;
        typeOfAt(name, line, info);
        QCOMPARE(info.qualifiedName, expectedBase);
        QCOMPARE(info.templateArguments.count(), expectedArgs.size());
        for (int i = 0; i < expectedArgs.size(); ++i) {
            const TemplateArgument &arg = info.templateArguments[i];
            QVERIFY2(arg.kind == TemplateArgumentKind::Type && arg.type,
                     qPrintable(name + QStringLiteral(" arg not type")));
            QCOMPARE(arg.type->qualifiedName, expectedArgs[i]);
        }
    };

    checkCtad(10, QStringLiteral("b1"), QStringLiteral("Box"), QStringList{QStringLiteral("int")});
    checkCtad(11, QStringLiteral("b2"), QStringLiteral("Box"), QStringList{QStringLiteral("int")});
    TypeInfo b3Info;
    typeOfAt(QStringLiteral("b3"), 12, b3Info);
    QCOMPARE(b3Info.qualifiedName, QStringLiteral("Box"));
    checkCtad(13, QStringLiteral("v"), QStringLiteral("std::vector"), QStringList{QStringLiteral("int")});
    checkCtad(14, QStringLiteral("p"), QStringLiteral("std::pair"),
              QStringList({QStringLiteral("int"), QStringLiteral("double")}));
    checkCtad(15, QStringLiteral("d"), QStringLiteral("Duo"),
              QStringList({QStringLiteral("int"), QStringLiteral("double")}));
    // explicit guide with one parameter matches 1-arg init; ctor guide matches 2-arg init
    checkCtad(16, QStringLiteral("ex1"), QStringLiteral("PairEx"),
              QStringList({QStringLiteral("int"), QStringLiteral("int")}));
    checkCtad(17, QStringLiteral("ex2"), QStringLiteral("PairEx"),
              QStringList({QStringLiteral("int"), QStringLiteral("double")}));

    // downstream member type of deduced CTAD variable resolves
    CppTokenizer tk;
    tk.tokenize({"b1.v"});
    EvalResult memberEval = parser->evalExpression(
                fileName, tk.tokens(), parser->findScopeStatement(fileName, 10, 0));
    QVERIFY(memberEval.isValid());
    QCOMPARE(memberEval.type.qualifiedName, QStringLiteral("int"));

    // reparsing with a modified guide replaces old guide instead of duplicating
    content[8] = QStringLiteral("template<typename T> PairEx(T) -> PairEx<T, short>;");
    parser->invalidateSingleFileForTest(fileName);
    CppParser::parseFileBlocking(parser, fileName, "");
    checkCtad(16, QStringLiteral("ex1"), QStringLiteral("PairEx"),
              QStringList({QStringLiteral("int"), QStringLiteral("short")}));
    checkCtad(17, QStringLiteral("ex2"), QStringLiteral("PairEx"),
              QStringList({QStringLiteral("int"), QStringLiteral("double")}));

    // U is never bound by the sole 1-arg ctor guide: must keep bare class name with no unbound args
    TypeInfo nbInfo;
    typeOfAt(QStringLiteral("nb"), 21, nbInfo);
    QCOMPARE(nbInfo.qualifiedName, QStringLiteral("NoBind"));
    QVERIFY(nbInfo.templateArguments.isEmpty());
}

void TestCppParser::test_cpp17_if_constexpr()
{
    const QString fileName = QStringLiteral("cpp17_if_constexpr.cpp");
    const QStringList content{
        "bool flagCond();",                                          // 0
        "void testIfC() {",                                          // 1
        "  if constexpr (int ic = 1; ic > 0) {",                     // 2
        "    (void)ic;",                                             // 3
        "  }",                                                       // 4
        "  (void)ic;",                                               // 5
        "  if constexpr (flagCond()) {",                             // 6
        "    int innerNoInit = 2;",                                  // 7
        "  }",                                                       // 8
        "  if constexpr (sizeof(int) > 1) {",                        // 9
        "    int szCondVar = 3;",                                    // 10
        "  }",                                                       // 11
        "}",                                                         // 12
        "int afterIfCSentinel = 0;"                                  // 13
    };
    PCppParser parser = std::make_shared<CppParser>();
    parser->setOnGetFileStream([&content](const QString &, QStringList &buffer, int &) {
        buffer = content;
        return true;
    }, [](const QString &) { return 1; });
    parser->addProjectFile(fileName);
    CppParser::parseFileBlocking(parser, fileName, "");

    auto evalAt = [&](const QString &expr, int line) {
        CppTokenizer tk;
        tk.tokenize({expr});
        CppTokenizer::TokenList toks = tk.tokens();
        return parser->evalExpression(fileName, toks, parser->findScopeStatement(fileName, line, 0));
    };

    // init-statement variable of if constexpr lives in its control block scope
    PStatement ic = parser->findStatementOf(fileName, QStringLiteral("ic"), 3, 0);
    QVERIFY2(ic != nullptr, "if constexpr init variable ic missing");
    QCOMPARE(ic->kind, StatementKind::Variable);
    QCOMPARE(statementType(ic), QStringLiteral("int"));
    QVERIFY(evalAt(QStringLiteral("ic"), 3).isValid());
    QVERIFY(!evalAt(QStringLiteral("ic"), 5).isValid());

    // if constexpr without init (call condition and sizeof condition) still builds bodies and locals
    QVERIFY(parser->findStatementOf(fileName, QStringLiteral("innerNoInit"), 7, 0) != nullptr);
    QVERIFY(evalAt(QStringLiteral("innerNoInit"), 7).isValid());
    QVERIFY(!evalAt(QStringLiteral("innerNoInit"), 9).isValid());
    QVERIFY(parser->findStatementOf(fileName, QStringLiteral("szCondVar"), 10, 0) != nullptr);
    QVERIFY(evalAt(QStringLiteral("szCondVar"), 10).isValid());

    PStatement sentinel = parser->findStatementOf(fileName, QStringLiteral("afterIfCSentinel"), 13, 0);
    QVERIFY(sentinel != nullptr);
    QCOMPARE(statementType(sentinel), QStringLiteral("int"));
}

void TestCppParser::test_find_scope_statement_cross_file_and_boundaries()
{
    mParser->setLanguage(ParserLanguage::CPlusPlus);
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString header = dir.filePath("header.h");
    const QString main = dir.filePath("main.cpp");
    const QStringList headerLines{
        "namespace NS {",
        "class Widget {",
        "public:",
        "    int work(int hp) { return hp; }",
        "    int proto(int pp);",
        "};",
        "}",
        "int globalH = 0;"
    };
    const QStringList mainLines{
        "#include \"header.h\"",
        "namespace NS {",
        "int extra = globalH;",
        "}",
        "void localFn(int mp) {",
        "    if (mp > 0) { int innerV = mp; } else { int elseV = mp; }",
        "    int tailV = mp;",
        "}",
        "int outsideV = 0;"
    };
    QVERIFY(writeLines(header, headerLines));
    QVERIFY(writeLines(main, mainLines));
    mParser->addProjectFile(main);
    CppParser::parseFileBlocking(mParser, main, "");

    PStatement work = mParser->findStatement(QStringLiteral("NS::Widget::work"));
    PStatement proto = mParser->findStatement(QStringLiteral("NS::Widget::proto"));
    PStatement localFn = mParser->findStatement(QStringLiteral("localFn"));
    QVERIFY2(work && proto && localFn, qPrintable(QStringLiteral("work=%1 proto=%2 localFn=%3")
                                                .arg(bool(work)).arg(bool(proto)).arg(bool(localFn))));

    QVERIFY(mParser->findScopeStatement(header, 3, headerLines.at(3).indexOf(QStringLiteral("hp)"))) == work);
    QVERIFY(mParser->findScopeStatement(header, 3, headerLines.at(3).indexOf(QStringLiteral("return"))) == work);
    QVERIFY(mParser->findScopeStatement(header, 4, headerLines.at(4).indexOf(QStringLiteral("pp)"))) == proto);
    QVERIFY(!mParser->findScopeStatement(header, 7, headerLines.at(7).indexOf(QStringLiteral("globalH"))));
    QVERIFY(!mParser->findScopeStatement(main, 0, 0));

    const PStatement nsScope = mParser->findScopeStatement(main, 2, mainLines.at(2).indexOf(QStringLiteral("extra")));
    QVERIFY(nsScope && nsScope->kind == StatementKind::Namespace && nsScope->command == QLatin1String("NS"));

    QVERIFY(mParser->findScopeStatement(main, 4, mainLines.at(4).indexOf(QStringLiteral("mp)"))) == localFn);
    QVERIFY(!mParser->findScopeStatement(main, 8, mainLines.at(8).indexOf(QStringLiteral("outsideV"))));

    const int line5 = 5;
    const int elseUseMp = mainLines.at(line5).indexOf(QStringLiteral("mp"), mainLines.at(line5).indexOf(QStringLiteral("else")));
    const PStatement elseScope = mParser->findScopeStatement(main, line5, elseUseMp);
    QVERIFY(elseScope && elseScope->kind == StatementKind::Block && elseScope != localFn);
    const int ifUseMp = mainLines.at(line5).indexOf(QStringLiteral("mp"));
    const PStatement ifScope = mParser->findScopeStatement(main, line5, ifUseMp);
    QVERIFY(ifScope && ifScope != localFn);

    PStatement foundParam = mParser->findStatementOf(main, QStringLiteral("mp"), 4, mainLines.at(4).indexOf(QStringLiteral("mp)")));
    QVERIFY(foundParam && foundParam->kind == StatementKind::Parameter);
    PStatement bodyParam = mParser->findStatementOf(main, QStringLiteral("mp"), 6, mainLines.at(6).indexOf(QStringLiteral("mp")));
    QCOMPARE(bodyParam, foundParam);
    PStatement elseParam = mParser->findStatementOf(main, QStringLiteral("mp"), line5, elseUseMp);
    QCOMPARE(elseParam, foundParam);
}
