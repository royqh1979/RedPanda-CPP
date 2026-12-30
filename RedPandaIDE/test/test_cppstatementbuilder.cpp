#include <QTest>
#include <typeinfo>
#include <type_traits>
#include "test_cppstatementbuilder.h"

void TestCppStatementBuilder::test_statement_factory_initializes_statements()
{
    PStatement parent = StatementFactory::createNamespace(PStatement(), "Parent", "Parent");
    const QList<std::pair<StatementKind, PStatement>> statements = {
        {StatementKind::Unknown, StatementFactory::createUnknown(parent, "value", "Parent::value")},
        {StatementKind::Namespace, StatementFactory::createNamespace(parent, "value", "Parent::value")},
        {StatementKind::NamespaceAlias, StatementFactory::createNamespaceAlias(parent, "value", "Parent::value")},
        {StatementKind::Class, StatementFactory::createClass(parent, "value", "Parent::value")},
        {StatementKind::Preprocessor, StatementFactory::createPreprocessor(parent, "value", "Parent::value")},
        {StatementKind::EnumType, StatementFactory::createEnumType(parent, "value", "Parent::value")},
        {StatementKind::EnumClassType, StatementFactory::createEnumClassType(parent, "value", "Parent::value")},
        {StatementKind::Typedef, StatementFactory::createTypedef(parent, "value", "Parent::value")},
        {StatementKind::Constructor, StatementFactory::createConstructor(parent, "value", "Parent::value")},
        {StatementKind::Destructor, StatementFactory::createDestructor(parent, "value", "Parent::value")},
        {StatementKind::Function, StatementFactory::createFunction(parent, "value", "Parent::value")},
        {StatementKind::OverloadedOperator, StatementFactory::createOverloadedOperator(parent, "value", "Parent::value")},
        {StatementKind::LiteralOperator, StatementFactory::createLiteralOperator(parent, "value", "Parent::value")},
        {StatementKind::Variable, StatementFactory::createVariable(parent, "value", "Parent::value")},
        {StatementKind::GlobalVariable, StatementFactory::createGlobalVariable(parent, "value", "Parent::value")},
        {StatementKind::LocalVariable, StatementFactory::createLocalVariable(parent, "value", "Parent::value")},
        {StatementKind::Enum, StatementFactory::createEnum(parent, "value", "Parent::value")},
        {StatementKind::Operator, StatementFactory::createOperator(parent, "value", "Parent::value")},
        {StatementKind::Parameter, StatementFactory::createParameter(parent, "value", "Parent::value")},
        {StatementKind::Block, StatementFactory::createBlock(parent, "value", "Parent::value")},
        {StatementKind::Lambda, StatementFactory::createLambda(parent, "value", "Parent::value")},
        {StatementKind::Label, StatementFactory::createLabel(parent, "value", "Parent::value")},
        {StatementKind::UserCodeSnippet, StatementFactory::createUserCodeSnippet(parent, "value", "Parent::value")},
        {StatementKind::Keyword, StatementFactory::createKeyword(parent, "value", "Parent::value")},
        {StatementKind::KeywordType, StatementFactory::createKeywordType(parent, "value", "Parent::value")},
        {StatementKind::Alias, StatementFactory::createAlias(parent, "value", "Parent::value")}
    };
    for (const auto &entry : statements) {
        const PStatement &statement = entry.second;
        QVERIFY(statement);
        QCOMPARE(statement->kind, entry.first);
        QCOMPARE(statement->parentScope.lock(), parent);
        QCOMPARE(statement->command, "value");
        QCOMPARE(statement->fullName, "Parent::value");
        QCOMPARE(statement->scope, StatementScope::Global);
        QCOMPARE(statement->accessibility, StatementAccessibility::None);
        if (entry.first == StatementKind::Namespace)
            QVERIFY(std::dynamic_pointer_cast<NamespaceStatement>(statement));
        else
            QVERIFY(std::dynamic_pointer_cast<Statement>(statement));
    }

    PStatement genericNamespace = StatementFactory::create(
                StatementKind::Namespace, parent, "Child", "Parent::Child");
    QVERIFY(std::dynamic_pointer_cast<NamespaceStatement>(genericNamespace));
    PStatement target = StatementFactory::createClass(parent, "Actual", "Parent::Actual");
    auto alias = StatementFactory::createInlineAlias(
                parent, "Actual", "Parent::Alias", target);
    QCOMPARE(alias->kind, StatementKind::InlineAlias);
    QCOMPARE(alias->target.lock(), target);
    QVERIFY(std::dynamic_pointer_cast<InlineAliasStatement>(alias));
}

void TestCppStatementBuilder::test_scope_range_queries()
{
    CppScopes scopes;
    auto outer = StatementFactory::createUnknown(PStatement(), QString(), QString());
    auto first = StatementFactory::createUnknown(PStatement(), QString(), QString());
    auto second = StatementFactory::createUnknown(PStatement(), QString(), QString());
    scopes.addScope({{0, 0}, {10, 0}}, outer);
    scopes.addScope({{2, 0}, {4, 0}}, first, 0);
    scopes.addScope({{6, 0}, {8, 0}}, second, 0);

    QCOMPARE(scopes.findScopeAt({3, 0}), first);
    QCOMPARE(scopes.findScopeAt({5, 0}), outer);
    QCOMPARE(scopes.findScopeAt({6, 0}), second);
    QVERIFY(!scopes.findScopeAt({11, 0}));
}

void TestCppStatementBuilder::test_scope_queries_same_line()
{
    CppScopes scopes;
    auto outer = StatementFactory::createUnknown(PStatement(), QString(), QString());
    auto first = StatementFactory::createUnknown(PStatement(), QString(), QString());
    auto second = StatementFactory::createUnknown(PStatement(), QString(), QString());
    scopes.addScope({{0, 0}, {0, 100}}, outer);
    scopes.addScope({{0, 10}, {0, 20}}, first, 0);
    scopes.addScope({{0, 30}, {0, 40}}, second, 0);

    QCOMPARE(scopes.findScopeAt({0, 15}), first);
    QCOMPARE(scopes.findScopeAt({0, 25}), outer);
    QCOMPARE(scopes.findScopeAt({0, 35}), second);
    QCOMPARE(scopes.findScopeAt({0, 99}), outer);
    QVERIFY(!scopes.findScopeAt({0, 101}));
}

void TestCppStatementBuilder::test_declaration_source_ranges()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText("int f() { int value; }", declarations));
    QCOMPARE(declarations.count(), 1);
    QCOMPARE(declarations[0].declarators[0].position, (SourcePosition{0, 4}));
    QCOMPARE(declarations[0].range.start, (SourcePosition{0, 0}));
    QCOMPARE(declarations[0].range.end, (SourcePosition{0, 21}));
    QCOMPARE(declarations[0].bodyRange.start, (SourcePosition{0, 8}));
    QCOMPARE(declarations[0].bodyRange.end, (SourcePosition{0, 21}));

    declarations.clear();
    QVERIFY(parseSyntaxText("int main(){ int value;", declarations));
    QCOMPARE(declarations[0].bodyRange.start, (SourcePosition{0, 10}));
    QCOMPARE(declarations[0].bodyRange.end, (SourcePosition{0, 21}));
    QCOMPARE(declarations[0].range.end, (SourcePosition{0, 21}));
}


void TestCppStatementBuilder::test_statement_builder_expands_declarators_and_types()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText("int a = 1, *p, f(double value), (*pf)(char);", declarations));
    QCOMPARE(declarations.count(), 1);

    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/main.cpp";
    builder.build(declarations.first(), context);

    QCOMPARE(model.count(), 5);
    const StatementMap &globals = model.childrenStatements();
    PStatement a = findStatement(globals, "a");
    PStatement p = findStatement(globals, "p");
    PStatement f = findStatement(globals, "f");
    PStatement pf = findStatement(globals, "pf");
    QVERIFY(a && p && f && pf);
    QCOMPARE(a->kind, StatementKind::Variable);
    QCOMPARE(statementType(a), "int");
    QCOMPARE(statementType(p), "int *");
    QCOMPARE(f->kind, StatementKind::Function);
    QCOMPARE(statementType(f), "int");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(f)->args, "(double value)");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(f)->normalizedArgs, "(double)");
    QVERIFY(pf->properties.testFlag(StatementProperty::FunctionPointer));
    QCOMPARE(std::dynamic_pointer_cast<Statement>(pf)->typeInfo.toString(), "int (*)(char)");
    QCOMPARE(statementType(pf), "int");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(pf)->args, "(char)");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(pf)->normalizedArgs, "(char)");

    PStatement parameter = findStatement(std::dynamic_pointer_cast<ScopeStatement>(f)->children, "value");
    QVERIFY(parameter);
    QCOMPARE(parameter->kind, StatementKind::Parameter);
    QCOMPARE(statementType(parameter), "double");
    QCOMPARE(parameter->fullName, "f::value");
}

void TestCppStatementBuilder::test_statement_builder_builds_elaborated_class_declarations()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "struct Node {\n"
                "  int xxx;\n"
                "  struct Node *next;\n"
                "};\n"
                "struct Node value;\n"
                "struct Node *pointer;", declarations));
    QCOMPARE(declarations.count(), 3);

    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/elaborated_class.cpp";
    for (const DeclarationInfo &declaration : declarations)
        builder.build(declaration, context);

    const StatementMap &globals = model.childrenStatements();
    PStatement node = findStatement(globals, "Node");
    PStatement value = findStatement(globals, "value");
    PStatement pointer = findStatement(globals, "pointer");
    QVERIFY(node && value && pointer);
    QCOMPARE(node->kind, StatementKind::Class);
    auto nodeStatement = std::dynamic_pointer_cast<ScopeStatement>(node);
    QVERIFY(findStatement(nodeStatement->children, "xxx"));
    PStatement next = findStatement(nodeStatement->children, "next");
    QVERIFY(next);
    QCOMPARE(statementType(next), "struct Node *");
    QCOMPARE(value->kind, StatementKind::Variable);
    QCOMPARE(statementType(value), "struct Node");
    QCOMPARE(statementType(pointer), "struct Node *");

    CppTypeResolver resolver(model);
    QCOMPARE(resolver.resolve(std::dynamic_pointer_cast<Statement>(value)->typeInfo).declaration.lock(),
             node);
    QCOMPARE(resolver.resolve(std::dynamic_pointer_cast<Statement>(pointer)->typeInfo).declaration.lock(),
             node);
}

void TestCppStatementBuilder::test_statement_builder_cpp_named_typedef_redeclarations()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "typedef struct Node { int xxx; struct Node *next; } Node, *PNode;\n"
                "struct Forward;\n"
                "typedef struct Forward Forward;\n"
                "typedef union U { int value; } U;\n"
                "typedef enum E { A } E;\n"
                "class UsingNode {};\n"
                "using UsingNode = struct UsingNode;\n"
                "using Standalone = struct Standalone;\n"
                "Standalone *standalonePointer;\n"
                "struct Standalone { int value; };\n"
                "using UnknownAlias = MissingType;", declarations));
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/cpp_named_typedef.cpp";
    for (const DeclarationInfo &declaration : declarations)
        builder.build(declaration, context);

    const StatementMap &globals = model.childrenStatements();
    QCOMPARE(globals.values("Node").count(), 1);
    QCOMPARE(globals.values("Forward").count(), 1);
    QCOMPARE(globals.values("U").count(), 1);
    QCOMPARE(globals.values("E").count(), 1);
    QCOMPARE(globals.values("UsingNode").count(), 1);
    PStatement node = findStatement(globals, "Node");
    PStatement forward = findStatement(globals, "Forward");
    PStatement u = findStatement(globals, "U");
    PStatement e = findStatement(globals, "E");
    PStatement usingNode = findStatement(globals, "UsingNode");
    QVERIFY(node && forward && u && e && usingNode);
    QCOMPARE(node->kind, StatementKind::Class);
    QCOMPARE(forward->kind, StatementKind::Class);
    QCOMPARE(u->kind, StatementKind::Class);
    QCOMPARE(e->kind, StatementKind::EnumType);
    QCOMPARE(usingNode->kind, StatementKind::Class);
    QVERIFY(findStatement(std::dynamic_pointer_cast<ScopeStatement>(node)->children, "xxx"));
    QVERIFY(findStatement(std::dynamic_pointer_cast<ScopeStatement>(node)->children, "next"));

    QCOMPARE(globals.values("Standalone").count(), 1);
    PStatement standalone = findStatement(globals, "Standalone");
    QVERIFY(standalone && standalone->kind == StatementKind::Class);
    QVERIFY(statementHasDefinition(standalone));
    QCOMPARE(standalone->declarations.count(), 1);
    QVERIFY(findStatement(globals, "standalonePointer"));
    PStatement unknownAlias = findStatement(globals, "UnknownAlias");
    QVERIFY(unknownAlias && unknownAlias->kind == StatementKind::Alias);
    QCOMPARE(std::dynamic_pointer_cast<Statement>(unknownAlias)->typeInfo.qualifiedName,
             "MissingType");

    PStatement pnode = findStatement(globals, "PNode");
    QVERIFY(pnode && pnode->kind == StatementKind::Typedef);
    auto pnodeType = std::dynamic_pointer_cast<Statement>(pnode)->typeInfo;
    QCOMPARE(pnodeType.qualifiedName, "Node");
    QCOMPARE(pnodeType.derivations.count(), 1);
    QCOMPARE(pnodeType.derivations.first().kind, TypeDerivationKind::Pointer);
    CppTypeResolver resolver(model);
    QCOMPARE(resolver.resolve(pnodeType).declaration.lock(), node);
}

void TestCppStatementBuilder::test_statement_builder_c_named_typedef_identities()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "typedef struct Node { int xxx; } Node, *PNode;\n"
                "typedef struct Link *Link;", declarations));
    StatementModel model;
    CppParsingOptions options;
    options.language = ParserLanguage::C;
    CppStatementBuilder builder(model, mTokenizer, options);
    StatementBuildContext context;
    context.fileName = "/tmp/c_named_typedef.c";
    for (const DeclarationInfo &declaration : declarations)
        builder.build(declaration, context);

    const StatementMap &globals = model.childrenStatements();
    QCOMPARE(globals.values("Node").count(), 2);
    QCOMPARE(globals.values("Link").count(), 2);
    PStatement nodeClass;
    PStatement nodeAlias;
    PStatement linkClass;
    PStatement linkAlias;
    for (const std::weak_ptr<AbstractStatement> &weak : globals.values("Node")) {
        PStatement statement = weak.lock();
        if (statement && statement->kind == StatementKind::Class)
            nodeClass = statement;
        else if (statement && statement->kind == StatementKind::Typedef)
            nodeAlias = statement;
    }
    for (const std::weak_ptr<AbstractStatement> &weak : globals.values("Link")) {
        PStatement statement = weak.lock();
        if (statement && statement->kind == StatementKind::Class)
            linkClass = statement;
        else if (statement && statement->kind == StatementKind::Typedef)
            linkAlias = statement;
    }
    QVERIFY(nodeClass && nodeAlias && linkClass && linkAlias);
    PStatement pnode = findStatement(globals, "PNode");
    QVERIFY(pnode && pnode->kind == StatementKind::Typedef);
    CppTypeResolver resolver(model, nullptr, options);
    QCOMPARE(std::dynamic_pointer_cast<Statement>(nodeAlias)->typeInfo.declaration.lock(), nodeClass);
    QCOMPARE(std::dynamic_pointer_cast<Statement>(nodeAlias)->typeInfo.qualifiedName,
             nodeClass->fullName);
    QCOMPARE(resolver.findStatement("Node"), nodeAlias);
    QCOMPARE(resolver.resolve(std::dynamic_pointer_cast<Statement>(nodeAlias)->typeInfo).declaration.lock(),
             nodeClass);
    TypeInfo linkType = resolver.resolve(std::dynamic_pointer_cast<Statement>(linkAlias)->typeInfo);
    QCOMPARE(linkType.declaration.lock(), linkClass);
    QCOMPARE(linkType.derivations.count(), 1);
    QCOMPARE(linkType.derivations.first().kind, TypeDerivationKind::Pointer);
}

void TestCppStatementBuilder::test_statement_builder_typedef_type_source_ranges()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "typedef struct tagNode { int value; } Node;\n"
                "typedef union tagValue { int value; } Value;\n"
                "typedef enum tagDeviceState {\n"
                "   dsIdle = 0,\n"
                "   dsRunning,\n"
                "   dsPaused,\n"
                "   dsError,\n"
                "   dsMax\n"
                "} DeviceState;", declarations));
    QCOMPARE(declarations.count(), 3);

    StatementModel model;
    CppParsingOptions options;
    options.language = ParserLanguage::C;
    CppStatementBuilder builder(model, mTokenizer, options);
    StatementBuildContext context;
    context.fileName = "/tmp/typedef_ranges.c";
    for (const DeclarationInfo &declaration : declarations)
        builder.build(declaration, context);

    const StatementMap &globals = model.childrenStatements();
    auto findByKind = [&](const QString &name, StatementKind kind) {
        for (const std::weak_ptr<AbstractStatement> &weak : globals.values(name)) {
            PStatement statement = weak.lock();
            if (statement && statement->kind == kind)
                return statement;
        }
        return PStatement();
    };
    const struct {
        const char *tag;
        const char *alias;
        StatementKind kind;
        int line;
    } cases[] = {
        {"tagNode", "Node", StatementKind::Class, 0},
        {"tagValue", "Value", StatementKind::Class, 1},
        {"tagDeviceState", "DeviceState", StatementKind::EnumType, 2},
    };
    for (const auto &testCase : cases) {
        PStatement type = findByKind(testCase.tag, testCase.kind);
        PStatement alias = findByKind(testCase.alias, StatementKind::Typedef);
        QVERIFY2(type, testCase.tag);
        QVERIFY2(alias, testCase.alias);
        QVERIFY(statementHasDefinition(type));
        QVERIFY(statementHasDefinition(alias));
        QCOMPARE(type->definition.range.start, (SourcePosition{testCase.line, 8}));
        QCOMPARE(alias->definition.range.start, (SourcePosition{testCase.line, 0}));
    }

    declarations.clear();
    QVERIFY(parseSyntaxText(
                "typedef class tagCppNode { int value; } CppNode;\n"
                "typedef enum class tagScopedState { idle } ScopedState;", declarations));
    StatementModel cppModel;
    CppStatementBuilder cppBuilder(cppModel, mTokenizer);
    for (const DeclarationInfo &declaration : declarations)
        cppBuilder.build(declaration, context);
    PStatement cppType = findStatement(cppModel.childrenStatements(), "tagCppNode");
    PStatement cppAlias = findStatement(cppModel.childrenStatements(), "CppNode");
    QVERIFY(cppType && cppType->kind == StatementKind::Class);
    QVERIFY(cppAlias && cppAlias->kind == StatementKind::Typedef);
    QCOMPARE(cppType->definition.range.start, (SourcePosition{0, 8}));
    QCOMPARE(cppAlias->definition.range.start, (SourcePosition{0, 0}));
    PStatement scopedType = findStatement(cppModel.childrenStatements(), "tagScopedState");
    PStatement scopedAlias = findStatement(cppModel.childrenStatements(), "ScopedState");
    QVERIFY(scopedType && scopedType->kind == StatementKind::EnumClassType);
    QVERIFY(scopedAlias && scopedAlias->kind == StatementKind::Typedef);
    QCOMPARE(scopedType->definition.range.start, (SourcePosition{1, 8}));
    QCOMPARE(scopedAlias->definition.range.start, (SourcePosition{1, 0}));
}

void TestCppStatementBuilder::test_statement_builder_anonymous_typedef_derivations()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "typedef struct { int value; } *node;\n"
                "typedef struct { int other; } Value, *Ptr, Array[2];\n"
                "typedef union { int unionValue; } *UnionPtr;\n"
                "typedef enum { AnonymousEnumerator } *EnumPtr;", declarations));
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/anonymous_typedef_derivations.cpp";
    for (const DeclarationInfo &declaration : declarations)
        builder.build(declaration, context);

    const StatementMap &globals = model.childrenStatements();
    PStatement node = findStatement(globals, "node");
    PStatement value = findStatement(globals, "Value");
    PStatement ptr = findStatement(globals, "Ptr");
    PStatement array = findStatement(globals, "Array");
    QVERIFY(node && value && ptr && array);
    auto nodeType = std::dynamic_pointer_cast<Statement>(node)->typeInfo;
    auto valueType = std::dynamic_pointer_cast<Statement>(value)->typeInfo;
    auto ptrType = std::dynamic_pointer_cast<Statement>(ptr)->typeInfo;
    auto arrayType = std::dynamic_pointer_cast<Statement>(array)->typeInfo;
    QVERIFY(nodeType.qualifiedName.startsWith("__RED_PANDA_IDE__"));
    QVERIFY(valueType.qualifiedName.startsWith("__RED_PANDA_IDE__"));
    QCOMPARE(nodeType.derivations.first().kind, TypeDerivationKind::Pointer);
    QVERIFY(valueType.derivations.isEmpty());
    QCOMPARE(ptrType.derivations.first().kind, TypeDerivationKind::Pointer);
    QCOMPARE(arrayType.derivations.first().kind, TypeDerivationKind::Array);
    QCOMPARE(valueType.qualifiedName, ptrType.qualifiedName);
    QCOMPARE(valueType.qualifiedName, arrayType.qualifiedName);
    QVERIFY(nodeType.qualifiedName != valueType.qualifiedName);

    PStatement unionPtr = findStatement(globals, "UnionPtr");
    PStatement enumPtr = findStatement(globals, "EnumPtr");
    QVERIFY(unionPtr && enumPtr);
    auto unionType = std::dynamic_pointer_cast<Statement>(unionPtr)->typeInfo;
    auto enumType = std::dynamic_pointer_cast<Statement>(enumPtr)->typeInfo;
    QCOMPARE(unionType.derivations.first().kind, TypeDerivationKind::Pointer);
    QCOMPARE(enumType.derivations.first().kind, TypeDerivationKind::Pointer);
    PStatement unionDeclaration = unionType.declaration.lock();
    PStatement enumDeclaration = enumType.declaration.lock();
    QVERIFY(unionDeclaration && enumDeclaration);
    QCOMPARE(unionDeclaration->kind, StatementKind::Class);
    QCOMPARE(std::dynamic_pointer_cast<ClassStatement>(unionDeclaration)->classKey, ClassKey::Union);
    QCOMPARE(enumDeclaration->kind, StatementKind::EnumType);
}

void TestCppStatementBuilder::test_statement_builder_names_anonymous_typedef_type()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText("typedef struct { int xxx; } Test;", declarations));
    QCOMPARE(declarations.count(), 1);
    QCOMPARE(declarations.first().kind, DeclarationKind::Class);
    QCOMPARE(declarations.first().declarators.count(), 2);

    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/main.cpp";
    builder.build(declarations.first(), context);

    const StatementMap &globals = model.childrenStatements();
    PStatement alias = findStatement(globals, "Test");
    QVERIFY(alias);
    QCOMPARE(alias->kind, StatementKind::Typedef);
    QString typeName = std::dynamic_pointer_cast<Statement>(alias)->typeInfo.qualifiedName;
    QVERIFY(typeName.startsWith("__RED_PANDA_IDE__"));
    PStatement type = findStatement(globals, typeName);
    QVERIFY(type);
    QCOMPARE(type->kind, StatementKind::Class);
    QVERIFY(findStatement(std::dynamic_pointer_cast<ScopeStatement>(type)->children, "xxx"));
    CppTypeResolver resolver(model);
    QCOMPARE(resolver.resolve(std::dynamic_pointer_cast<Statement>(alias)->typeInfo).declaration.lock(),
             type);
}

void TestCppStatementBuilder::test_statement_builder_distinguishes_anonymous_typedef_types()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "typedef struct { int first; } First;\n"
                "typedef struct { int second; } Second;", declarations));
    QCOMPARE(declarations.count(), 2);
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/main.cpp";
    for (const DeclarationInfo &declaration : declarations)
        builder.build(declaration, context);

    const StatementMap &globals = model.childrenStatements();
    PStatement firstAlias = findStatement(globals, "First");
    PStatement secondAlias = findStatement(globals, "Second");
    QVERIFY(firstAlias && secondAlias);
    QString firstTypeName = std::dynamic_pointer_cast<Statement>(firstAlias)->typeInfo.qualifiedName;
    QString secondTypeName = std::dynamic_pointer_cast<Statement>(secondAlias)->typeInfo.qualifiedName;
    QVERIFY(firstTypeName != secondTypeName);
    PStatement firstType = findStatement(globals, firstTypeName);
    PStatement secondType = findStatement(globals, secondTypeName);
    QVERIFY(firstType && secondType);
    QVERIFY(firstType != secondType);
    QVERIFY(findStatement(std::dynamic_pointer_cast<ScopeStatement>(firstType)->children, "first"));
    QVERIFY(!findStatement(std::dynamic_pointer_cast<ScopeStatement>(firstType)->children, "second"));
    QVERIFY(findStatement(std::dynamic_pointer_cast<ScopeStatement>(secondType)->children, "second"));
    QVERIFY(!findStatement(std::dynamic_pointer_cast<ScopeStatement>(secondType)->children, "first"));
    CppTypeResolver resolver(model);
    QCOMPARE(resolver.resolve(std::dynamic_pointer_cast<Statement>(firstAlias)->typeInfo).declaration.lock(),
             firstType);
    QCOMPARE(resolver.resolve(std::dynamic_pointer_cast<Statement>(secondAlias)->typeInfo).declaration.lock(),
             secondType);
}

void TestCppStatementBuilder::test_statement_builder_names_anonymous_variable_type()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText("struct { int xxx; } test;", declarations));
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/main.cpp";
    builder.build(declarations.first(), context);

    const StatementMap &globals = model.childrenStatements();
    PStatement variable = findStatement(globals, "test");
    QVERIFY(variable);
    QCOMPARE(variable->kind, StatementKind::Variable);
    QString typeName = std::dynamic_pointer_cast<Statement>(variable)->typeInfo.qualifiedName;
    QVERIFY(typeName.startsWith("__RED_PANDA_IDE__"));
    QVERIFY(typeName != "test");
    PStatement type = findStatement(globals, typeName);
    QVERIFY(type);
    QCOMPARE(type->kind, StatementKind::Class);
    QVERIFY(findStatement(std::dynamic_pointer_cast<ScopeStatement>(type)->children, "xxx"));
    CppTypeResolver resolver(model);
    QCOMPARE(resolver.resolve(std::dynamic_pointer_cast<Statement>(variable)->typeInfo).declaration.lock(),
             type);
}

void TestCppStatementBuilder::test_statement_builder_names_anonymous_enum_types()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText("typedef enum { A } E;\nenum { B } e;", declarations));
    QCOMPARE(declarations.count(), 2);
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/main.cpp";
    for (const DeclarationInfo &declaration : declarations)
        builder.build(declaration, context);

    const StatementMap &globals = model.childrenStatements();
    PStatement alias = findStatement(globals, "E");
    PStatement variable = findStatement(globals, "e");
    QVERIFY(alias && variable);
    QCOMPARE(alias->kind, StatementKind::Typedef);
    QCOMPARE(variable->kind, StatementKind::Variable);
    QString aliasTypeName = std::dynamic_pointer_cast<Statement>(alias)->typeInfo.qualifiedName;
    QString variableTypeName = std::dynamic_pointer_cast<Statement>(variable)->typeInfo.qualifiedName;
    QVERIFY(aliasTypeName.startsWith("__RED_PANDA_IDE__"));
    QVERIFY(variableTypeName.startsWith("__RED_PANDA_IDE__"));
    QVERIFY(aliasTypeName != variableTypeName);
    PStatement aliasType = findStatement(globals, aliasTypeName);
    PStatement variableType = findStatement(globals, variableTypeName);
    QVERIFY(aliasType && variableType);
    QCOMPARE(aliasType->kind, StatementKind::EnumType);
    QCOMPARE(variableType->kind, StatementKind::EnumType);
    QVERIFY(findStatement(std::dynamic_pointer_cast<ScopeStatement>(aliasType)->children, "A"));
    QVERIFY(findStatement(std::dynamic_pointer_cast<ScopeStatement>(variableType)->children, "B"));
}

void TestCppStatementBuilder::test_statement_builder_preserves_function_and_access_properties()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "class C {\n"
                "public:\n"
                "  int overload();\n"
                "  int overload() const;\n"
                "  int noParams(void);\n"
                "  int qualifiers() const volatile &;\n"
                "  int rvalue() &&;\n"
                "  static int count;\n"
                "protected:\n"
                "  void protectedMethod();\n"
                "private:\n"
                "  void privateMethod();\n"
                "};\n"
                "extern int external;\n"
                "static int internal;\n", declarations));

    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/main.cpp";
    for (const DeclarationInfo &declaration : declarations)
        builder.build(declaration, context);

    PStatement c = findStatement(model.childrenStatements(), "C");
    QVERIFY(c);
    const auto overloads = std::dynamic_pointer_cast<ScopeStatement>(c)->children.values("overload");
    QCOMPARE(overloads.count(), 2);
    PStatement constOverload;
    PStatement nonConstOverload;
    for (const std::weak_ptr<AbstractStatement> &weak : overloads) {
        PStatement overload = weak.lock();
        QVERIFY(overload);
        if (overload->properties.testFlag(StatementProperty::Const))
            constOverload = overload;
        else
            nonConstOverload = overload;
    }
    QVERIFY(constOverload && nonConstOverload);
    QVERIFY(!statementHasParameters(constOverload));
    QVERIFY(statementFunctionParameters(constOverload).isEmpty());
    QCOMPARE(std::dynamic_pointer_cast<Statement>(constOverload)->args, "()");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(constOverload)->normalizedArgs, "() const");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(nonConstOverload)->args, "()");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(nonConstOverload)->normalizedArgs, "()");

    PStatement noParams = findStatement(std::dynamic_pointer_cast<ScopeStatement>(c)->children, "noParams");
    QVERIFY(noParams);
    QVERIFY(!statementHasParameters(noParams));
    QCOMPARE(std::dynamic_pointer_cast<Statement>(noParams)->args, "(void)");

    PStatement qualifiers = findStatement(std::dynamic_pointer_cast<ScopeStatement>(c)->children, "qualifiers");
    QVERIFY(qualifiers);
    QVERIFY(qualifiers->properties.testFlag(StatementProperty::Const));
    QVERIFY(qualifiers->properties.testFlag(StatementProperty::Volatile));
    QVERIFY(qualifiers->properties.testFlag(StatementProperty::LvalueReference));
    QVERIFY(!qualifiers->properties.testFlag(StatementProperty::RvalueReference));
    QCOMPARE(std::dynamic_pointer_cast<Statement>(qualifiers)->args, "()");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(qualifiers)->normalizedArgs, "() const volatile &");
    QCOMPARE(statementFunctionSuffix(qualifiers), QString(" const volatile &"));
    PStatement rvalue = findStatement(std::dynamic_pointer_cast<ScopeStatement>(c)->children, "rvalue");
    QVERIFY(rvalue);
    QVERIFY(rvalue->properties.testFlag(StatementProperty::RvalueReference));
    QVERIFY(!rvalue->properties.testFlag(StatementProperty::LvalueReference));

    PStatement count = findStatement(std::dynamic_pointer_cast<ScopeStatement>(c)->children, "count");
    QVERIFY(count && statementIsStatic(count));
    QVERIFY(count->declSpecifierProperties.testFlag(DeclSpecifierProperty::Static));
    QCOMPARE(findStatement(std::dynamic_pointer_cast<ScopeStatement>(c)->children, "protectedMethod")->accessibility,
             StatementAccessibility::Protected);
    QCOMPARE(findStatement(std::dynamic_pointer_cast<ScopeStatement>(c)->children, "privateMethod")->accessibility,
             StatementAccessibility::Private);
    PStatement external = findStatement(model.childrenStatements(), "external");
    QVERIFY(external);
    QVERIFY(std::dynamic_pointer_cast<Statement>(external)->declSpecifierProperties.testFlag(DeclSpecifierProperty::Extern));
    PStatement internal = findStatement(model.childrenStatements(), "internal");
    QVERIFY(internal && statementIsStatic(internal));
    QVERIFY(std::dynamic_pointer_cast<Statement>(internal)->declSpecifierProperties.testFlag(DeclSpecifierProperty::Static));
}

void TestCppStatementBuilder::test_statement_builder_preserves_scopes_positions_and_ancestors()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "namespace N {\n"
                "  class C {\n"
                "  public:\n"
                "    C(int value);\n"
                "    int method() const { return 1; }\n"
                "    static int count;\n"
                "  };\n"
                "}\n", declarations));

    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/include.h";
    context.boundaryAncestor = "/tmp/main.cpp";
    context.inSystemHeader = true;
    builder.build(declarations.first(), context);

    PStatement n = findStatement(model.childrenStatements(), "N");
    QVERIFY(n);
    PStatement c = findStatement(model.childrenStatements(n), "C");
    QVERIFY(c);
    QCOMPARE(c->fullName, "N::C");
    QCOMPARE(c->scope, StatementScope::Global);
    QCOMPARE(c->definition.range.start, (SourcePosition{1, 2}));
    QVERIFY(statementHasDefinition(c));

    PStatement constructor = findStatement(std::dynamic_pointer_cast<ScopeStatement>(c)->children, "C");
    QVERIFY(constructor);
    QCOMPARE(constructor->kind, StatementKind::Constructor);
    QCOMPARE(constructor->accessibility, StatementAccessibility::Public);
    PStatement parameter = findStatement(std::dynamic_pointer_cast<ScopeStatement>(constructor)->children, "value");
    QVERIFY(parameter);
    QCOMPARE(parameter->definition.range.start.line, 3);

    PStatement method = findStatement(std::dynamic_pointer_cast<ScopeStatement>(c)->children, "method");
    QVERIFY(method);
    QCOMPARE(method->kind, StatementKind::Function);
    QCOMPARE(method->fullName, "N::C::method");
    QCOMPARE(method->definition.range.start, (SourcePosition{4, 4}));
    QCOMPARE(method->definition.fileName, "/tmp/include.h");
    QCOMPARE(method->definition.boundaryAncestor, "/tmp/main.cpp");
    QVERIFY(method->declarations.isEmpty());
    QVERIFY(statementInSystemHeader(method));

    PStatement count = findStatement(std::dynamic_pointer_cast<ScopeStatement>(c)->children, "count");
    QVERIFY(count);
    QCOMPARE(count->kind, StatementKind::Variable);
    QCOMPARE(count->scope, StatementScope::ClassLocal);
    QVERIFY(statementIsStatic(count));

    std::weak_ptr<AbstractStatement> countReference = count;
    model.clear();
    QVERIFY(std::dynamic_pointer_cast<ScopeStatement>(c)->children.isEmpty());
    count.reset();
    QVERIFY(countReference.expired());
}

void TestCppStatementBuilder::test_statement_builder_assigns_out_of_line_special_members_to_class()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "namespace N {\n"
                "  template<typename T> class C {\n"
                "  public:\n"
                "    C();\n"
                "    ~C();\n"
                "    int operator()(int value) const;\n"
                "  };\n"
                "  template<typename T> C<T>::C() {}\n"
                "  template<typename T> C<T>::~C() {}\n"
                "  template<typename T> int C<T>::operator()(int value) const { return value; }\n"
                "}\n", declarations));
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/main.cpp";
    for (const DeclarationInfo &declaration : declarations)
        builder.build(declaration, context);

    PStatement n = findStatement(model.childrenStatements(), "N");
    QVERIFY(n);
    PStatement c = findStatement(model.childrenStatements(n), "C");
    QVERIFY(c);
    QCOMPARE(c->kind, StatementKind::Class);
    QCOMPARE(model.childrenStatements(n).values("C").count(), 1);
    PStatement constructor = findStatement(std::dynamic_pointer_cast<ScopeStatement>(c)->children, "C");
    PStatement destructor = findStatement(std::dynamic_pointer_cast<ScopeStatement>(c)->children, "~C");
    QVERIFY(constructor && destructor);
    QCOMPARE(std::dynamic_pointer_cast<ScopeStatement>(c)->children.values("C").count(), 1);
    QCOMPARE(std::dynamic_pointer_cast<ScopeStatement>(c)->children.values("~C").count(), 1);
    QVERIFY(statementHasDefinition(constructor));
    QVERIFY(statementHasDefinition(destructor));
    QCOMPARE(constructor->parentScope.lock(), c);
    QCOMPARE(destructor->parentScope.lock(), c);
    QCOMPARE(constructor->fullName, "N::C::C");
    QCOMPARE(destructor->fullName, "N::C::~C");
    QVERIFY(constructor->fullName != c->fullName);
    QVERIFY(destructor->fullName != c->fullName);
    PStatement callOperator = findStatement(std::dynamic_pointer_cast<ScopeStatement>(c)->children, "operator()");
    QVERIFY(callOperator);
    QCOMPARE(callOperator->kind, StatementKind::OverloadedOperator);
    QVERIFY(statementHasDefinition(callOperator));
    QCOMPARE(callOperator->parentScope.lock(), c);
    QCOMPARE(callOperator->fullName, "N::C::operator()");
    CppTypeResolver resolver(model);
    DeclarationInfo variable;
    QVERIFY(parseDeclarationText("C<int> value;", variable));
    QCOMPARE(resolver.resolve(variable.specifiers.type, {}, c).declaration.lock(), c);

    declarations.clear();
    QVERIFY(parseSyntaxText(
                "namespace N {\n"
                "  inline namespace V {\n"
                "    template<typename T> class InlineC { public: InlineC(); };\n"
                "  }\n"
                "}\n"
                "template<typename T> N::InlineC<T>::InlineC() {}\n",
                declarations));
    StatementModel inlineModel;
    CppStatementBuilder inlineBuilder(inlineModel, mTokenizer);
    for (const DeclarationInfo &declaration : declarations)
        inlineBuilder.build(declaration, context);

    n = findStatement(inlineModel.childrenStatements(), "N");
    QVERIFY(n);
    PStatement v = findStatement(inlineModel.childrenStatements(n), "V");
    QVERIFY(v);
    c = findStatement(inlineModel.childrenStatements(v), "InlineC");
    QVERIFY(c);
    constructor = findStatement(inlineModel.childrenStatements(c), "InlineC");
    QVERIFY(constructor);
    QCOMPARE(constructor->parentScope.lock(), c);
    QCOMPARE(constructor->fullName, "N::V::InlineC::InlineC");
    QVERIFY(statementHasDefinition(constructor));
    QCOMPARE(inlineModel.childrenStatements(c).values("InlineC").count(), 1);
}


void TestCppStatementBuilder::test_statement_builder_merges_forward_class_with_definition()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "template<typename T> class Base { public: using value_type = T; };\n"
                "template<typename T, typename U = T> class C;\n"
                "template<typename T, typename U> class C : Base<U> {};\n", declarations));
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/main.cpp";
    for (const DeclarationInfo &declaration : declarations)
        builder.build(declaration, context);

    PStatement c = findStatement(model.childrenStatements(), "C");
    QVERIFY(c);
    QCOMPARE(std::dynamic_pointer_cast<ClassStatement>(c)->baseClasses, QStringList{"Base<U>"});
    QCOMPARE(std::dynamic_pointer_cast<Statement>(c)->templateParameters.count(), 2);
    QVERIFY(std::dynamic_pointer_cast<Statement>(c)->templateParameters[1].defaultArgumentText.isEmpty());
    QCOMPARE(std::dynamic_pointer_cast<Statement>(c)->inheritedDefaultArgumentTexts[1], "T");
    CppTypeResolver resolver(model);
    DeclarationInfo variable;
    QVERIFY(parseDeclarationText("C<std::string> value;", variable));
    QCOMPARE(resolver.memberType(variable.specifiers.type, "value_type").toString(),
             "std::string");
}


void TestCppStatementBuilder::test_statement_model_owns_statements_and_weak_indexes()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText("int value;", declarations));
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/main.cpp";
    QList<std::weak_ptr<AbstractStatement>> built = builder.build(declarations.first(), context);
    QCOMPARE(built.count(), 1);
    QVERIFY(!built.first().expired());

    PStatement value = built.first().lock();
    ParsedFileInfo fileInfo(context.fileName);
    fileInfo.addStatement(value);
    CppScopes scopes;
    scopes.addScope({{0, 0}, {0, 9}}, value);
    QCOMPARE(fileInfo.statements().value("value").lock(), value);
    QCOMPARE(scopes.findScopeAt({0, 5}), value);

    fileInfo.removeStatement(value);
    model.deleteStatement(value);
    QVERIFY(!findStatement(model.childrenStatements(), "value"));
    QCOMPARE(model.count(), 0);
    value.reset();
    QVERIFY(built.first().expired());
    QVERIFY(!scopes.findScopeAt({0, 5}));
}


void TestCppStatementBuilder::test_statement_model_deletes_owned_subtree()
{
    StatementModel model;
    PStatement owner = StatementFactory::createClass(PStatement(), "Owner", "Owner");
    PStatement member = StatementFactory::createLocalVariable(owner, "member", "Owner::member");
    model.add(owner);
    model.add(member);
    std::weak_ptr<AbstractStatement> weakMember = member;
    QCOMPARE(model.count(), 2);

    model.deleteStatement(owner);
    QCOMPARE(model.count(), 0);
    owner.reset();
    member.reset();
    QVERIFY(weakMember.expired());
}


void TestCppStatementBuilder::test_statement_builder_preserves_array_suffixes()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText("int values[2];", declarations));
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/main.cpp";
    builder.build(declarations.first(), context);

    PStatement values = findStatement(model.childrenStatements(), "values");
    QVERIFY(values);
    QCOMPARE(std::dynamic_pointer_cast<Statement>(values)->args, "[2]");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(values)->typeInfo.derivations.count(), 1);
    QCOMPARE(std::dynamic_pointer_cast<Statement>(values)->typeInfo.derivations.first().kind, TypeDerivationKind::Array);
}


void TestCppStatementBuilder::test_statement_builder_registers_nested_body_scopes()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText("namespace N { class C { int method() { return 1; } }; }", declarations));
    QCOMPARE(declarations.count(), 1);
    const DeclarationInfo &namespaceDeclaration = declarations.first();
    QCOMPARE(namespaceDeclaration.children.count(), 1);
    const DeclarationInfo &classDeclaration = namespaceDeclaration.children.first();
    QCOMPARE(classDeclaration.children.count(), 1);
    const DeclarationInfo &methodDeclaration = classDeclaration.children.first();

    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    ParsedFileInfo fileInfo("/tmp/main.cpp");
    StatementBuildContext context;
    context.fileName = fileInfo.fileName();
    context.fileInfo = &fileInfo;
    builder.build(namespaceDeclaration, context);

    PStatement n = findStatement(model.childrenStatements(), "N");
    QVERIFY(n);
    PStatement c = findStatement(model.childrenStatements(n), "C");
    QVERIFY(c);
    PStatement method = findStatement(std::dynamic_pointer_cast<ScopeStatement>(c)->children, "method");
    QVERIFY(method);
    QCOMPARE(fileInfo.statements().value("N::C::method").lock(), method);
    QCOMPARE(fileInfo.findScopeAt(namespaceDeclaration.bodyRange.start), n);
    QCOMPARE(fileInfo.findScopeAt(classDeclaration.bodyRange.start), c);
    QCOMPARE(fileInfo.findScopeAt(methodDeclaration.range.start), c);
    QCOMPARE(fileInfo.findScopeAt(methodDeclaration.bodyRange.start), method);
    QCOMPARE(fileInfo.findScopeAt(methodDeclaration.bodyRange.end), method);
    QCOMPARE(fileInfo.findScopeAt(classDeclaration.bodyRange.end), c);
    QVERIFY(!fileInfo.findScopeAt({namespaceDeclaration.bodyRange.end.line,
                                   namespaceDeclaration.bodyRange.end.column + 1}));
}

void TestCppStatementBuilder::test_statement_builder_scope_uses_recovered_file_end()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText("int main(){ int value;", declarations));
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    ParsedFileInfo fileInfo("/tmp/main.cpp");
    StatementBuildContext context;
    context.fileName = fileInfo.fileName();
    context.fileInfo = &fileInfo;
    builder.build(declarations.first(), context);

    PStatement main = findStatement(model.childrenStatements(), "main");
    QVERIFY(main);
    QVERIFY(statementHasDefinition(main));
    QCOMPARE(fileInfo.findScopeAt(declarations.first().bodyRange.start), main);
    QCOMPARE(fileInfo.findScopeAt(declarations.first().bodyRange.end), main);
}

void TestCppStatementBuilder::test_statement_builder_distinguishes_class_body_from_variable()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText("struct S {} value;", declarations));
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/main.cpp";
    builder.build(declarations.first(), context);

    PStatement s = findStatement(model.childrenStatements(), "S");
    PStatement value = findStatement(model.childrenStatements(), "value");
    QVERIFY(s && value);
    QVERIFY(statementHasDefinition(s));
    QVERIFY(statementHasDefinition(value));
    QVERIFY(value->declarations.isEmpty());
    QVERIFY(value->definition.range.isValid());
    QCOMPARE(statementType(value), "S");

    declarations.clear();
    QVERIFY(parseSyntaxText(
                "void f() { struct Local { ~Local() {} } value(this); }",
                declarations));
    StatementModel localModel;
    CppStatementBuilder localBuilder(localModel, mTokenizer);
    localBuilder.build(declarations.first(), context);

    PStatement function = findStatement(localModel.childrenStatements(), "f");
    QVERIFY(function);
    PStatement local = findStatement(localModel.childrenStatements(function), "Local");
    value = findStatement(localModel.childrenStatements(function), "value");
    QVERIFY(local && value);
    QCOMPARE(value->kind, StatementKind::Variable);
    QCOMPARE(value->parentScope.lock(), function);
    PStatement destructor = findStatement(localModel.childrenStatements(local), "~Local");
    QVERIFY(destructor);
    QCOMPARE(destructor->parentScope.lock(), local);
    QCOMPARE(localModel.childrenStatements(local).values("~Local").count(), 1);
}


void TestCppStatementBuilder::test_statement_builder_class_trailing_initializer_preserves_body_scope()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "void f() {\n"
                "    struct Restore {\n"
                "        int target;\n"
                "        ~Restore() { target = 0; }\n"
                "    } restore{42};\n"
                "}", declarations));
    QCOMPARE(declarations.count(), 1);

    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    ParsedFileInfo fileInfo("/tmp/class_trailing_initializer.cpp");
    StatementBuildContext context;
    context.fileName = fileInfo.fileName();
    context.fileInfo = &fileInfo;
    builder.build(declarations.first(), context);

    PStatement function = findStatement(model.childrenStatements(), "f");
    QVERIFY(function);
    PStatement restore = findStatement(model.childrenStatements(function), "Restore");
    QVERIFY(restore && restore->kind == StatementKind::Class);
    PStatement destructor = findStatement(model.childrenStatements(restore), "~Restore");
    QVERIFY(destructor);
    QCOMPARE(fileInfo.findScopeAt({2, 8}), restore);
    QCOMPARE(fileInfo.findScopeAt({3, 25}), destructor);
}

void TestCppStatementBuilder::test_function_scopes_auto_loops_catch_and_using()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "namespace std {\n"
                "  class string { public: unsigned long size(); };\n"
                "  class exception { public: const char* what() const; };\n"
                "  template<typename T> class iterator {\n"
                "  public:\n"
                "    iterator<T> operator++();\n"
                "    iterator<T> operator++(int);\n"
                "    T* operator*();\n"
                "    T* operator->();\n"
                "  };\n"
                "  template<typename T> class vector {\n"
                "  public:\n"
                "    using value_type = T;\n"
                "    T& front();\n"
                "    iterator<T> begin();\n"
                "    iterator<T> end();\n"
                "  };\n"
                "}\n"
                "std::vector<std::string> lst;\n"
                "void iterate() {\n"
                "  auto it = lst.begin();\n"
                "  while (++it != lst.end()) {\n"
                "    it->size();\n"
                "  }\n"
                "  for (auto x : lst) {\n"
                "    x.size();\n"
                "  }\n"
                "  for (auto i = lst.begin(); i != lst.end(); ++i) {\n"
                "    i->size();\n"
                "  }\n"
                "  auto ratio = 10 / 2.0;\n"
                "  auto flag = (1 < 2) && true;\n"
                "  auto bits = (1 << 2) | 4;\n"
                "  auto conditional = true ? 10 : 2.0; auto conditionalReverse = true ? 2.0 : 10;\n"
                "  auto floating = 1.0f; auto unsignedValue = 1U;\n"
                "  try { ratio = 1; }\n"
                "  catch (const std::exception &error) {\n"
                "    error.what();\n"
                "  }\n"
                "}\n"
                "void localUsing() {\n"
                "  using namespace std;\n"
                "  auto text = string();\n"
                "  using std::string;\n"
                "  auto text2 = string();\n"
                "}\n", declarations));
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    ParsedFileInfo fileInfo("/tmp/main.cpp");
    StatementBuildContext context;
    context.fileName = fileInfo.fileName();
    context.fileInfo = &fileInfo;
    for (const DeclarationInfo &declaration : declarations)
        builder.build(declaration, context);
    CppTypeResolver resolver(model);
    TypeOperationRegistry operations(resolver);
    CppExpressionEvaluator evaluator(model, resolver, operations);
    auto evaluate = [&](const QString &text, const PStatement &scope) {
        CppTokenizer expression;
        expression.tokenize({text});
        return evaluator.evaluate(expression, scope);
    };
    auto findBlock = [&](const PStatement &function, int line) {
        const auto blocks = std::dynamic_pointer_cast<ScopeStatement>(function)->children.values("block");
        for (const std::weak_ptr<AbstractStatement> &weakBlock : blocks) {
            PStatement block = weakBlock.lock();
            if (block && statementDeclarationForNavigation(block, QString()).range.start.line == line)
                return block;
        }
        return PStatement();
    };

    PStatement iterate = findStatement(model.childrenStatements(), "iterate");
    QVERIFY(iterate);
    PStatement it = findStatement(std::dynamic_pointer_cast<ScopeStatement>(iterate)->children, "it");
    QVERIFY(it);
    QCOMPARE(statementType(it), "std::iterator<std::string>");
    QCOMPARE(statementType(findStatement(std::dynamic_pointer_cast<ScopeStatement>(iterate)->children, "ratio")), "double");
    QCOMPARE(statementType(findStatement(std::dynamic_pointer_cast<ScopeStatement>(iterate)->children, "flag")), "bool");
    QCOMPARE(statementType(findStatement(std::dynamic_pointer_cast<ScopeStatement>(iterate)->children, "bits")), "int");
    QCOMPARE(statementType(findStatement(std::dynamic_pointer_cast<ScopeStatement>(iterate)->children, "conditional")), "double");
    QCOMPARE(statementType(findStatement(std::dynamic_pointer_cast<ScopeStatement>(iterate)->children, "conditionalReverse")), "double");
    QCOMPARE(statementType(findStatement(std::dynamic_pointer_cast<ScopeStatement>(iterate)->children, "floating")), "float");
    QCOMPARE(statementType(findStatement(std::dynamic_pointer_cast<ScopeStatement>(iterate)->children, "unsignedValue")), "unsigned int");

    PStatement whileBlock = findBlock(iterate, 21);
    QVERIFY(whileBlock);
    QCOMPARE(evaluate("++it != lst.end()", whileBlock).type.toString(), "bool");
    QCOMPARE(evaluate("it->size()", whileBlock).type.toString(), "unsigned long");
    QCOMPARE(fileInfo.findScopeAt({22, 2}), whileBlock);

    PStatement rangeFor = findBlock(iterate, 24);
    QVERIFY(rangeFor);
    PStatement x = findStatement(std::dynamic_pointer_cast<ScopeStatement>(rangeFor)->children, "x");
    QVERIFY(x);
    QCOMPARE(statementType(x), "std::string");
    QCOMPARE(x->scope, StatementScope::Local);
    QCOMPARE(x->kind, StatementKind::Variable);
    QCOMPARE(getKindOfStatement(x), StatementKind::LocalVariable);
    QCOMPARE(evaluate("x.size()", rangeFor).type.toString(), "unsigned long");
    QVERIFY(!evaluate("x.size()", iterate).isValid());
    QCOMPARE(fileInfo.findScopeAt({25, 2}), rangeFor);

    PStatement classicFor = findBlock(iterate, 27);
    QVERIFY(classicFor);
    PStatement i = findStatement(std::dynamic_pointer_cast<ScopeStatement>(classicFor)->children, "i");
    QVERIFY(i);
    QCOMPARE(i->kind, StatementKind::Variable);
    QCOMPARE(getKindOfStatement(i), getKindOfStatement(x));
    QCOMPARE(statementType(i), "std::iterator<std::string>");
    QCOMPARE(evaluate("i->size()", classicFor).type.toString(), "unsigned long");
    QVERIFY(!evaluate("i->size()", iterate).isValid());

    PStatement catchBlock = findBlock(iterate, 36);
    QVERIFY(catchBlock);
    PStatement error = findStatement(std::dynamic_pointer_cast<ScopeStatement>(catchBlock)->children, "error");
    QVERIFY(error);
    QCOMPARE(statementType(error), "const std::exception &");
    QCOMPARE(evaluate("error.what()", catchBlock).type.toString(), "const char *");
    QVERIFY(!evaluate("error.what()", iterate).isValid());
    QCOMPARE(fileInfo.findScopeAt({37, 2}), catchBlock);

    PStatement localUsing = findStatement(model.childrenStatements(), "localUsing");
    QVERIFY(localUsing);
    QCOMPARE(statementType(findStatement(std::dynamic_pointer_cast<ScopeStatement>(localUsing)->children, "text")), "std::string");
    QCOMPARE(statementType(findStatement(std::dynamic_pointer_cast<ScopeStatement>(localUsing)->children, "text2")), "std::string");
}


void TestCppStatementBuilder::test_auto_inference_nested_templates_and_multiple_declarators()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "template<typename T> struct Box { using value_type = T; };\n"
                "template<typename T> Box<T> makeBox();\n"
                "auto nested = makeBox<Box<int>>();\n"
                "auto first = 1, second = 2.0;\n"
                "auto callback = [](int value) { return value; };",
                declarations));
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/main.cpp";
    for (const DeclarationInfo &declaration : declarations)
        builder.build(declaration, context);

    PStatement nested = findStatement(model.childrenStatements(), "nested");
    QVERIFY(nested);
    QCOMPARE(statementType(nested), "Box<Box<int>>");
    QCOMPARE(statementType(findStatement(model.childrenStatements(), "first")), "int");
    QCOMPARE(statementType(findStatement(model.childrenStatements(), "second")), "double");

    PStatement callback = findStatement(model.childrenStatements(), "callback");
    QVERIFY(callback);
    PStatement lambda = std::dynamic_pointer_cast<Statement>(callback)->typeInfo.declaration.lock();
    QVERIFY(lambda);
    QCOMPARE(lambda->kind, StatementKind::Lambda);
    PStatement call = findStatement(std::dynamic_pointer_cast<ScopeStatement>(lambda)->children,
                                   "operator()");
    QVERIFY(call);
    QCOMPARE(statementType(call), "int");
}


void TestCppStatementBuilder::test_lambda_inference_preserves_source_position()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "auto callback = [](int value) { return value * 2.0; };\n"
                "auto mutableCallback = [](int value) mutable { return value; };",
                declarations));
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/main.cpp";
    for (const DeclarationInfo &declaration : declarations)
        builder.build(declaration, context);

    PStatement callback = findStatement(model.childrenStatements(), "callback");
    QVERIFY(callback);
    PStatement lambda = std::dynamic_pointer_cast<Statement>(callback)->typeInfo.declaration.lock();
    QVERIFY(lambda);
    QCOMPARE(lambda->kind, StatementKind::Lambda);
    QCOMPARE(lambda->definition.fileName, "/tmp/main.cpp");
    QCOMPARE(lambda->definition.range.start, (SourcePosition{0, 16}));
    PStatement call = findStatement(std::dynamic_pointer_cast<ScopeStatement>(lambda)->children, "operator()");
    QVERIFY(call);
    QCOMPARE(statementType(call), "double");
    QVERIFY(call->properties.testFlag(StatementProperty::Const));
    QCOMPARE(std::dynamic_pointer_cast<ScopeStatement>(call)->normalizedArgs, "(int) const");
    PStatement value = findStatement(std::dynamic_pointer_cast<ScopeStatement>(call)->children, "value");
    QVERIFY(value);
    QCOMPARE(statementType(value), "int");
    PStatement mutableCallback = findStatement(model.childrenStatements(), "mutableCallback");
    QVERIFY(mutableCallback);
    PStatement mutableLambda = std::dynamic_pointer_cast<Statement>(mutableCallback)->typeInfo.declaration.lock();
    QVERIFY(mutableLambda);
    PStatement mutableCall = findStatement(std::dynamic_pointer_cast<ScopeStatement>(mutableLambda)->children, "operator()");
    QVERIFY(mutableCall);
    QVERIFY(!mutableCall->properties.testFlag(StatementProperty::Const));
    QCOMPARE(std::dynamic_pointer_cast<Statement>(mutableCall)->normalizedArgs, "(int)");

    CppTypeResolver resolver(model);
    TypeInfo intType;
    intType.qualifiedName = "int";
    MemberEvalResult directCall = resolver.invokeMember(
                std::dynamic_pointer_cast<Statement>(callback)->typeInfo, "operator()", {intType});
    QVERIFY(directCall.statement);
    QCOMPARE(directCall.type.toString(), "double");
    TypeOperationRegistry operations(resolver);
    CppExpressionEvaluator evaluator(model, resolver, operations);
    CppTokenizer expression;
    expression.tokenize({"callback(2)"});
    QCOMPARE(evaluator.evaluate(expression).type.toString(), "double");

    std::weak_ptr<AbstractStatement> lambdaReference = lambda;
    lambda.reset();
    model.clear();
    QVERIFY(lambdaReference.expired());
}


void TestCppStatementBuilder::test_lambda_scope_registration_precedes_body()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "void run(){ auto callback=[](int value){ if(value){int local=value;} int after=value; }; }",
                declarations));
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    ParsedFileInfo fileInfo("/tmp/lambda_scope.cpp");
    StatementBuildContext context;
    context.fileName = fileInfo.fileName();
    context.fileInfo = &fileInfo;
    builder.build(declarations.first(), context);

    PStatement run = findStatement(model.childrenStatements(), "run");
    QVERIFY(run);
    PStatement callback = findStatement(std::dynamic_pointer_cast<ScopeStatement>(run)->children,
                                        "callback");
    QVERIFY(callback);
    PStatement lambda = std::dynamic_pointer_cast<Statement>(callback)->typeInfo.declaration.lock();
    QVERIFY(lambda);
    PStatement call = findStatement(std::dynamic_pointer_cast<ScopeStatement>(lambda)->children,
                                    "operator()");
    QVERIFY(call);
    PStatement after = findStatement(std::dynamic_pointer_cast<ScopeStatement>(call)->children,
                                     "after");
    QVERIFY(after);
    QCOMPARE(fileInfo.findScopeAt(after->definition.range.start), call);
}

void TestCppStatementBuilder::test_normalized_template_function_signatures()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "namespace N {\n"
                "  template<typename T, int Size, template<typename> class Container>\n"
                "  void f(Container<T> values, T (&items)[Size]);\n"
                "  template<typename U, int Length, template<typename> class Sequence>\n"
                "  void f(Sequence<U> values, U (&items)[Length]);\n"
                "  template<typename T> void f(T value);\n"
                "  template<typename T, int Size, template<typename> class Container>\n"
                "  void f(Container<T> values, T (&items)[Size], int extra);\n"
                "}\n", declarations));
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/main.cpp";
    for (const DeclarationInfo &declaration : declarations)
        builder.build(declaration, context);
    CppTypeResolver resolver(model);
    PStatement nameSpace = resolver.findStatement("N");
    QVERIFY(nameSpace);
    const auto overloads = model.childrenStatements(nameSpace).values("f");
    QCOMPARE(overloads.count(), 3);
    PStatement merged;
    int mergedCount = 0;
    for (const std::weak_ptr<AbstractStatement> &weak : overloads) {
        PStatement statement = weak.lock();
        if (statement && std::dynamic_pointer_cast<FunctionStatement>(statement)->parameters.count() == 2) {
            merged = statement;
            ++mergedCount;
        }
    }
    QCOMPARE(mergedCount, 1);
    QVERIFY(merged);
    QCOMPARE(std::dynamic_pointer_cast<Statement>(merged)->normalizedArgs, "(@TT2<@T0>,@T0(&)[@N1])");
}


void TestCppStatementBuilder::test_nested_namespace_declaration()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText("namespace A::B::C { int value; }", declarations));
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/main.cpp";
    builder.build(declarations.first(), context);
    CppTypeResolver resolver(model);

    PStatement a = resolver.findStatement("A");
    QVERIFY(a);
    PStatement b = resolver.findStatement("A::B");
    QVERIFY(b);
    PStatement c = resolver.findStatement("A::B::C");
    QVERIFY(c);
    QCOMPARE(a->kind, StatementKind::Namespace);
    QCOMPARE(b->parentScope.lock(), a);
    QCOMPARE(c->parentScope.lock(), b);
    QVERIFY(resolver.findStatement("A::B::C::value"));
}


void TestCppStatementBuilder::test_template_forward_declaration_with_default_arguments()
{
    for (bool inlineFirst : {false, true}) {
        StatementModel model;
        CppStatementBuilder builder(model, mTokenizer);
        QVector<DeclarationInfo> declarations;
        PStatement inlineNamespace;
        auto build = [&](const QString &text, const QString &fileName,
                         PStatement *built = nullptr) {
            declarations.clear();
            QVERIFY(parseSyntaxText(text, declarations));
            StatementBuildContext context;
            context.fileName = fileName;
            context.boundaryAncestor = fileName;
            QList<std::weak_ptr<AbstractStatement>> result = builder.build(declarations.first(), context);
            if (built && !result.isEmpty())
                *built = result.first().lock();
        };
        auto buildInline = [&] {
            build("namespace std {\n"
                  "inline namespace __cxx11 __attribute__((__abi_tag__(\"cxx11\"))) {}\n"
                  "}\n", "/tmp/c++config.h", &inlineNamespace);
        };
        auto buildMembers = [&] {
            build("namespace std {\n"
                  "namespace __cxx11 {\n"
                  "template<typename _CharT, typename _Traits = char_traits<_CharT>,\n"
                  "         typename _Alloc = allocator<_CharT> >\n"
                  "class basic_string;\n"
                  "template<typename T = int> class SimpleDefault;\n"
                  "template<typename T = std::pair<int, std::string>> class NestedClosing;\n"
                  "template<int N = 1 < 2> class Comparison;\n"
                  "template<int N = foo(1, 2)> class CallDefault;\n"
                  "}\n"
                  "typedef basic_string<char> string;\n"
                  "}\n", "/tmp/stringfwd.h");
        };
        if (inlineFirst) {
            buildInline();
            buildMembers();
        } else {
            buildMembers();
            buildInline();
        }
        CppTypeResolver resolver(model);

        PStatement string = resolver.findStatement("std::basic_string");
        QVERIFY(string);
        QCOMPARE(std::dynamic_pointer_cast<Statement>(string)->templateParameters.count(), 3);
        QCOMPARE(statementDeclarationForNavigation(string, QString()).range.start.line, 2);
        auto inlineParent = std::dynamic_pointer_cast<NamespaceStatement>(string->parentScope.lock());
        QVERIFY(inlineParent->declSpecifierProperties.testFlag(DeclSpecifierProperty::Inline));
        QCOMPARE(inlineParent->declarations.count(), 2);
        int inlineOccurrences = 0;
        for (const StatementOccurrence &occurrence : inlineParent->declarations)
            inlineOccurrences += occurrence.declSpecifierProperties.testFlag(DeclSpecifierProperty::Inline) ? 1 : 0;
        QCOMPARE(inlineOccurrences, 1);
        QCOMPARE(std::dynamic_pointer_cast<Statement>(string)->templateParameters[1].defaultArgumentText, "char_traits<_CharT>");
        QCOMPARE(std::dynamic_pointer_cast<Statement>(string)->templateParameters[2].defaultArgumentText, "allocator<_CharT>");
        QVERIFY(resolver.findStatement("std::string"));

        PStatement simpleDefault = resolver.findStatement("std::SimpleDefault");
        QVERIFY(simpleDefault);
        QCOMPARE(std::dynamic_pointer_cast<Statement>(simpleDefault)->templateParameters[0].defaultArgumentText, "int");
        PStatement nestedClosing = resolver.findStatement("std::NestedClosing");
        QVERIFY(nestedClosing);
        QCOMPARE(std::dynamic_pointer_cast<Statement>(nestedClosing)->templateParameters[0].defaultArgumentText,
                 "std::pair<int,std::string>");
        PStatement comparison = resolver.findStatement("std::Comparison");
        QVERIFY(comparison);
        QCOMPARE(std::dynamic_pointer_cast<Statement>(comparison)->templateParameters[0].defaultArgumentText, "1<2");
        QVERIFY(std::dynamic_pointer_cast<Statement>(comparison)->templateParameters[0].type);
        QCOMPARE(std::dynamic_pointer_cast<Statement>(comparison)->templateParameters[0].type->qualifiedName, "int");
        PStatement callDefault = resolver.findStatement("std::CallDefault");
        QVERIFY(callDefault);
        QCOMPARE(std::dynamic_pointer_cast<Statement>(callDefault)->templateParameters[0].defaultArgumentText, "foo(1,2)");

        inlineNamespace.reset();
        model.forEachStatement([&](const PStatement &statement) {
            if (!inlineNamespace && statement->kind == StatementKind::Namespace
                    && statement->fullName == "std::__cxx11"
                    && std::dynamic_pointer_cast<NamespaceStatement>(statement)->declSpecifierProperties.testFlag(DeclSpecifierProperty::Inline)) {
                inlineNamespace = statement;
            }
        });
        QVERIFY(inlineNamespace);
        model.removeNamespaceDeclarations(inlineNamespace, "/tmp/c++config.h");
        QCOMPARE(std::dynamic_pointer_cast<NamespaceStatement>(inlineNamespace)->declarations.count(), 1);
        QVERIFY(resolver.findStatement("std::basic_string"));
        QVERIFY(resolver.findStatement("std::__cxx11::basic_string"));
    }

    CppTokenizer relocated;
    relocated.tokenize({"template<typename T, typename D = default_delete<T>> class unique_ptr;"});
    relocated.rebaseTokenPositions("/tmp/relocated.h", {10, 0});
    QVector<PreprocessedToken> tokenViews = toTokenList(relocated.tokens());
    TokenCursor cursor(tokenViews);
    CppDeclarationParser parser(cursor);
    DeclarationInfo declaration;
    QVERIFY(parser.parseDeclaration(declaration));
    QCOMPARE(declaration.templateParameters[1].defaultArgumentText, "default_delete<T>");
}


void TestCppStatementBuilder::test_scope_recovery_preserves_following_declarations()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "namespace N { class C { int value; public: constexpr C() : value() { } }; }\n"
                "int after;", declarations));
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/recovery.cpp";
    for (const DeclarationInfo &declaration : declarations)
        builder.build(declaration, context);
    CppTypeResolver resolver(model);

    QVERIFY(resolver.findStatement("N::C"));
    QVERIFY(resolver.findStatement("after"));
}


void TestCppStatementBuilder::test_integer_constant_expression_invalid_division()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "enum class E { divisionByZero = 1 / 0, moduloByZero = 1 % 0,"
                " overflow = (-9223372036854775807 - 1) / -1,"
                " unknownDivisor = 1 / unknown, unknownModulo = 1 % unknown, valid = 3 };",
                declarations));
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/enum.cpp";
    builder.build(declarations.first(), context);
    CppTypeResolver resolver(model);

    QVERIFY(resolver.findStatement("E::divisionByZero"));
    QVERIFY(resolver.findStatement("E::moduloByZero"));
    QVERIFY(resolver.findStatement("E::overflow"));
    QVERIFY(resolver.findStatement("E::unknownDivisor"));
    QVERIFY(resolver.findStatement("E::unknownModulo"));
    PStatement valid = resolver.findStatement("E::valid");
    QVERIFY(valid);
    QCOMPARE(std::dynamic_pointer_cast<Statement>(valid)->value, QString("3"));
}


void TestCppStatementBuilder::test_deduction_guides_are_consumed_without_statements()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "namespace std { inline namespace __cxx11 {\n"
                "template<typename T> class basic_string { public: unsigned long size(); };\n"
                "template<typename InputIterator, typename Allocator>\n"
                "basic_string(InputIterator, InputIterator, Allocator) -> basic_string<InputIterator>;\n"
                "template<typename T, typename Allocator>\n"
                "basic_string(basic_string_view<T>, const Allocator&) -> basic_string<T>;\n"
                "} }\n"
                "auto make_value(int) -> int;", declarations));
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/guides.cpp";
    for (const DeclarationInfo &declaration : declarations)
        builder.build(declaration, context);
    CppTypeResolver resolver(model);

    PStatement basicString = resolver.findStatement("std::basic_string");
    QVERIFY(basicString);
    QCOMPARE(basicString->kind, StatementKind::Class);
    QVERIFY(statementHasDefinition(basicString));
    QVERIFY(resolver.findStatement("std::basic_string::size"));
    QVERIFY(resolver.findStatement("make_value"));
    int entries = 0;
    model.forEachStatement([&](const PStatement &statement) {
        if (statement->fullName == "std::__cxx11::basic_string") {
            ++entries;
            QCOMPARE(statement->kind, StatementKind::Class);
        }
    });
    QCOMPARE(entries, 1);
}

void TestCppStatementBuilder::test_unscoped_enumerators_have_outer_and_enum_scope()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "enum Color { red, green = 4, blue };\n"
                "enum class Scoped { value };\n", declarations));
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/enum_scopes.cpp";
    for (const DeclarationInfo &declaration : declarations)
        builder.build(declaration, context);
    CppTypeResolver resolver(model);
    PStatement color = resolver.findStatement("Color");
    QVERIFY(color);
    TypeInfo colorType;
    colorType.qualifiedName = colorType.qualifiedNameText = color->fullName;
    colorType.declaration = color;
    for (const QString &name : {QString("red"), QString("green"), QString("blue")}) {
        PStatement outer = resolver.findStatement(name);
        PStatement member = resolver.findStatement("Color::" + name);
        QVERIFY(outer && member);
        QVERIFY(outer != member);
        QCOMPARE(outer->kind, StatementKind::Enum);
        QCOMPARE(member->kind, StatementKind::Enum);
        QCOMPARE(member->parentScope.lock(), color);
        QCOMPARE(outer->definition.range, member->definition.range);
        QCOMPARE(std::dynamic_pointer_cast<Statement>(outer)->value,
                 std::dynamic_pointer_cast<Statement>(member)->value);
        QCOMPARE(resolver.memberStatement(colorType, name), member);
    }
    QCOMPARE(std::dynamic_pointer_cast<Statement>(resolver.findStatement("Color::green"))->value,
             "4");
    QCOMPARE(std::dynamic_pointer_cast<Statement>(resolver.findStatement("blue"))->value, "5");
    QVERIFY(resolver.findStatement("Scoped::value"));
    QVERIFY(!resolver.findStatement("value"));
}

void TestCppStatementBuilder::test_range_for_variable_kind_matches_local_variable()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "int values[3] = {1, 2, 3};\n"
                "void f() {\n"
                "  int ordinary = 0;\n"
                "  for (int v : values) { (void)v; }\n"
                "  for (const auto &ref : values) { (void)ref; }\n"
                "  for (int k = 0; int v2 : values) { (void)v2; }\n"
                "}\n",
                declarations, CppVersion::Cpp20));
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer, {CppCompilerType::GCC, CppVersion::Cpp20});
    StatementBuildContext context;
    context.fileName = "/tmp/range_for_kind.cpp";
    for (const DeclarationInfo &declaration : declarations)
        builder.build(declaration, context);

    PStatement fn = findStatement(model.childrenStatements(), "f");
    QVERIFY(fn);

    auto findDeep = [&](auto &&self, const PStatement &scope, const QString &name) -> PStatement {
        if (!isScopeStatement(scope))
            return PStatement();
        for (const PStatement &child : static_cast<const ScopeStatement *>(scope.get())->children) {
            if (child->command == name)
                return child;
            PStatement found = self(self, child, name);
            if (found)
                return found;
        }
        return PStatement();
    };
    auto checkLocal = [&](const QString &name) {
        PStatement node = findDeep(findDeep, fn, name);
        QVERIFY2(node != nullptr, qPrintable(QStringLiteral("missing loop variable ") + name));
        if (!node)
            return;
        QCOMPARE(node->scope, StatementScope::Local);
        QCOMPARE(node->kind, StatementKind::Variable);
        QCOMPARE(getKindOfStatement(node), StatementKind::LocalVariable);
    };
    checkLocal(QStringLiteral("ordinary"));
    checkLocal(QStringLiteral("v"));
    checkLocal(QStringLiteral("ref"));
    checkLocal(QStringLiteral("v2")); // C++20 init-statement range-for branch (rangeExpressionTokens second site)
    PStatement v = findDeep(findDeep, fn, QStringLiteral("v"));
    PStatement ref = findDeep(findDeep, fn, QStringLiteral("ref"));
    QVERIFY(v && ref);
    QCOMPARE(statementType(v), QStringLiteral("int"));
    QVERIFY(!static_cast<Statement *>(ref.get())->typeInfo.derivations.isEmpty());
}

void TestCppStatementBuilder::test_statement_kind_and_family_contract()
{
    const QList<StatementKind> allKinds = {
        StatementKind::Preprocessor, StatementKind::Unknown, StatementKind::Namespace,
        StatementKind::NamespaceAlias, StatementKind::Class, StatementKind::EnumType,
        StatementKind::EnumClassType, StatementKind::Typedef, StatementKind::Constructor,
        StatementKind::Destructor, StatementKind::Function, StatementKind::OverloadedOperator,
        StatementKind::LiteralOperator, StatementKind::Variable, StatementKind::GlobalVariable,
        StatementKind::LocalVariable, StatementKind::Enum, StatementKind::Operator,
        StatementKind::Parameter, StatementKind::Block, StatementKind::Lambda,
        StatementKind::Label, StatementKind::UserCodeSnippet, StatementKind::Keyword,
        StatementKind::KeywordType, StatementKind::Alias, StatementKind::InlineAlias
    };
    QCOMPARE(allKinds.size(), 27);
    QSet<int> uniqueValues;
    for (int i = 0; i < allKinds.size(); ++i) {
        uniqueValues.insert(int(allKinds[i]));
        QCOMPARE(int(allKinds[i]), i); // integer snapshot: exact values and declaration order frozen
    }
    QCOMPARE(uniqueValues.size(), allKinds.size());
    QCOMPARE(int(StatementKind::Preprocessor), 0);
    QCOMPARE(int(StatementKind::Class), 4);
    QCOMPARE(int(StatementKind::Function), 10);
    QCOMPARE(int(StatementKind::Variable), 13);
    QCOMPARE(int(StatementKind::Parameter), 18);
    QCOMPARE(int(StatementKind::InlineAlias), 26);

    const QSet<int> scopeSet = {int(StatementKind::Class), int(StatementKind::Namespace),
                                int(StatementKind::EnumType), int(StatementKind::EnumClassType)};
    QSet<int> completionSet = scopeSet;
    completionSet.insert(int(StatementKind::Typedef));
    completionSet.insert(int(StatementKind::Preprocessor));
    const QSet<int> ctorDtorSet = {int(StatementKind::Constructor), int(StatementKind::Destructor)};
    const QSet<int> enumDeclSet = {int(StatementKind::EnumType), int(StatementKind::EnumClassType)};
    const QSet<int> aliasTypedefSet = {int(StatementKind::Alias), int(StatementKind::Typedef)};

    // family bits: pairwise distinct single bits, FamilyMask matches parent mask | self bit
    const QList<quint32> bits = {
        AbstractStatement::FamilyBit, InlineAliasStatement::FamilyBit, Statement::FamilyBit,
        DeclaratorStatement::FamilyBit, ScopeStatement::FamilyBit, NamespaceStatement::FamilyBit,
        ClassStatement::FamilyBit, EnumScopeStatement::FamilyBit, FunctionStatement::FamilyBit,
        BodyScopeStatement::FamilyBit
    };
    QSet<quint32> uniqueBits;
    for (quint32 bit : bits) {
        QVERIFY(bit != 0);
        QVERIFY((bit & (bit - 1)) == 0);
        QVERIFY(!uniqueBits.contains(bit));
        uniqueBits.insert(bit);
    }
    QCOMPARE(InlineAliasStatement::FamilyMask, AbstractStatement::FamilyMask | CM_InlineAlias);
    QCOMPARE(Statement::FamilyMask, AbstractStatement::FamilyMask | CM_Statement);
    QCOMPARE(DeclaratorStatement::FamilyMask, Statement::FamilyMask | CM_Declarator);
    QCOMPARE(ScopeStatement::FamilyMask, Statement::FamilyMask | CM_Scope);
    QCOMPARE(NamespaceStatement::FamilyMask, ScopeStatement::FamilyMask | CM_Namespace);
    QCOMPARE(ClassStatement::FamilyMask, ScopeStatement::FamilyMask | CM_Class);
    QCOMPARE(EnumScopeStatement::FamilyMask, ScopeStatement::FamilyMask | CM_EnumScope);
    QCOMPARE(FunctionStatement::FamilyMask, ScopeStatement::FamilyMask | CM_Function);
    QCOMPARE(BodyScopeStatement::FamilyMask, ScopeStatement::FamilyMask | CM_BodyScope);

    QSet<int> scopeFamilyKinds = {int(StatementKind::Namespace), int(StatementKind::Class),
        int(StatementKind::EnumType), int(StatementKind::EnumClassType), int(StatementKind::Function),
        int(StatementKind::Constructor), int(StatementKind::Destructor),
        int(StatementKind::OverloadedOperator), int(StatementKind::LiteralOperator),
        int(StatementKind::Block), int(StatementKind::Lambda)};
    QSet<int> functionFamilyKinds = {int(StatementKind::Function), int(StatementKind::Constructor),
        int(StatementKind::Destructor), int(StatementKind::OverloadedOperator),
        int(StatementKind::LiteralOperator)};

    auto checkRttiFamily = [](auto tagPtr, const PStatement &s) {
        using T = std::remove_pointer_t<decltype(tagPtr)>;
        bool bitSet = (s->familyMask & T::FamilyBit) != 0;
        auto dyn = std::dynamic_pointer_cast<T>(s);
        QCOMPARE(bitSet, dyn != nullptr);
        if (bitSet) {
            T *raw = static_cast<T *>(s.get());
            QCOMPARE(raw, dyn.get());
            QVERIFY(static_cast<AbstractStatement *>(raw) == s.get());
        }
    };

    StatementModel model;
    auto expectedLeafType = [](StatementKind k) -> const std::type_info * {
        switch (k) {
        case StatementKind::Namespace: return &typeid(NamespaceStatement);
        case StatementKind::InlineAlias: return &typeid(InlineAliasStatement);
        case StatementKind::Class: return &typeid(ClassStatement);
        case StatementKind::EnumType:
        case StatementKind::EnumClassType: return &typeid(EnumScopeStatement);
        case StatementKind::Function:
        case StatementKind::Constructor:
        case StatementKind::Destructor:
        case StatementKind::OverloadedOperator:
        case StatementKind::LiteralOperator: return &typeid(FunctionStatement);
        case StatementKind::Block:
        case StatementKind::Lambda: return &typeid(BodyScopeStatement);
        default: return &typeid(DeclaratorStatement);
        }
    };

    for (StatementKind k : allKinds) {
        QCOMPARE(isTypeScopeKind(k), scopeSet.contains(int(k)));
        QCOMPARE(isCompletionTypeKind(k), completionSet.contains(int(k)));
        QCOMPARE(isConstructorOrDestructorKind(k), ctorDtorSet.contains(int(k)));
        QCOMPARE(isEnumDeclarationKind(k), enumDeclSet.contains(int(k)));
        QCOMPARE(isAliasOrTypedefKind(k), aliasTypedefSet.contains(int(k)));

        const PStatement s = StatementFactory::create(k, PStatement(), QStringLiteral("sym"), QStringLiteral("ns::sym"));
        QVERIFY(s);
        QCOMPARE(s->kind, k);
        QVERIFY(typeid(*s) == *expectedLeafType(k));
        const bool isNs = k == StatementKind::Namespace;
        const bool isInline = k == StatementKind::InlineAlias;
        QCOMPARE((s->familyMask & CM_Statement) != 0, !isInline);

        checkRttiFamily(static_cast<AbstractStatement *>(nullptr), s);
        checkRttiFamily(static_cast<InlineAliasStatement *>(nullptr), s);
        checkRttiFamily(static_cast<Statement *>(nullptr), s);
        checkRttiFamily(static_cast<DeclaratorStatement *>(nullptr), s);
        checkRttiFamily(static_cast<ScopeStatement *>(nullptr), s);
        checkRttiFamily(static_cast<NamespaceStatement *>(nullptr), s);
        checkRttiFamily(static_cast<ClassStatement *>(nullptr), s);
        checkRttiFamily(static_cast<EnumScopeStatement *>(nullptr), s);
        checkRttiFamily(static_cast<FunctionStatement *>(nullptr), s);
        checkRttiFamily(static_cast<BodyScopeStatement *>(nullptr), s);

        QCOMPARE(isScopeStatement(s), scopeFamilyKinds.contains(int(k)));
        QCOMPARE(isFunctionStatement(s), functionFamilyKinds.contains(int(k)));
        QVERIFY(isScopeStatement(s) == ((s->familyMask & CM_Scope) != 0));
        QVERIFY(isFunctionStatement(s) == ((s->familyMask & CM_Function) != 0));

        // CM_Statement bit iff C++ type inherits Statement (Namespace yes, InlineAlias no)
        QCOMPARE((s->familyMask & CM_Statement) != 0, !isInline);
        if (isNs) {
            QVERIFY(!isFunctionStatement(s));
            QVERIFY(isScopeStatement(s));
            auto *nsRaw = static_cast<NamespaceStatement *>(s.get());
            QCOMPARE(nsRaw->command, QStringLiteral("sym"));
            QVERIFY(nsRaw->children.isEmpty());
        } else if (isInline) {
            QVERIFY(!(s->familyMask & CM_Statement));
            QVERIFY(!(s->familyMask & CM_Scope));
            QCOMPARE(s->command, QStringLiteral("sym"));
        } else {
            // exact C++ Statement subobject access after kind guard
            auto *stRaw = static_cast<Statement *>(s.get());
            QCOMPARE(stRaw->command, QStringLiteral("sym"));
            QVERIFY(stRaw->templateParameters.isEmpty());
            model.add(s);
        }
    }

    QVERIFY(!isScopeStatement(PStatement()));
    QVERIFY(!isFunctionStatement(PStatement()));
    QCOMPARE(model.count(), 25); // all except Namespace and InlineAlias are added via model.add
    QCOMPARE(model.childrenStatements().size(), model.count());

    const PStatement target = StatementFactory::create(StatementKind::Function, PStatement(), QStringLiteral("t"), QStringLiteral("t"));
    const auto alias = StatementFactory::createInlineAlias(PStatement(), QStringLiteral("a"), QStringLiteral("ns::a"), target);
    QVERIFY(alias);
    QCOMPARE(alias->kind, StatementKind::InlineAlias);
    QVERIFY(typeid(*alias) == typeid(InlineAliasStatement));
    QCOMPARE(alias->target.lock(), target);
    checkRttiFamily(static_cast<InlineAliasStatement *>(nullptr), alias);
    QVERIFY(!isScopeStatement(alias));
    QVERIFY(!isFunctionStatement(alias));

    // non-Scope nodes safely return an empty const children map without dereferencing null
    PStatement varNode = StatementFactory::createVariable(PStatement(), QStringLiteral("v"), QStringLiteral("v"));
    PStatement labelNode = StatementFactory::createLabel(PStatement(), QStringLiteral("l"), QStringLiteral("l"));
    QVERIFY(model.childrenStatements(varNode).isEmpty());
    QVERIFY(model.childrenStatements(labelNode).isEmpty());
    QVERIFY(model.childrenStatements(PStatement(alias)).isEmpty());
    QCOMPARE(&model.childrenStatements(PStatement()), &model.childrenStatements());
    QVERIFY(&model.childrenStatements(varNode) == &model.childrenStatements(labelNode));
}

void TestCppStatementBuilder::test_statement_builder_function_typedef_and_pointer_fields()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "typedef void FType(int a, double b);\n"
                "typedef int (*FPtr)(char c);\n"
                "typedef int ArrT[3];\n"
                "int (*gVar)(long x);\n"
                "int fn(int a, double b = 0) noexcept;\n"
                "template<typename T> requires (sizeof(T) > 2) struct Big;\n",
                declarations, CppVersion::Cpp20));
    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer, {CppCompilerType::GCC, CppVersion::Cpp20});
    StatementBuildContext context;
    context.fileName = "/tmp/family_fields.cpp";
    for (const DeclarationInfo &declaration : declarations)
        builder.build(declaration, context);

    PStatement ftype = findStatement(model.childrenStatements(), "FType");
    PStatement fptr = findStatement(model.childrenStatements(), "FPtr");
    PStatement gvar = findStatement(model.childrenStatements(), "gVar");
    PStatement fn = findStatement(model.childrenStatements(), "fn");
    QVERIFY(ftype && fptr && gvar && fn);

    // function typedef: non-Scope leaf, FunctionType flag (not FunctionPointer), Function derivation kept
    QCOMPARE(ftype->kind, StatementKind::Typedef);
    QCOMPARE(typeid(*ftype), typeid(DeclaratorStatement));
    QVERIFY(!isScopeStatement(ftype));
    QVERIFY(!isFunctionStatement(ftype));
    QVERIFY(ftype->properties.testFlag(StatementProperty::FunctionType));
    QVERIFY(!ftype->properties.testFlag(StatementProperty::FunctionPointer));
    auto *ftypeStmt = static_cast<Statement *>(ftype.get());
    QVERIFY(ftypeStmt->args.startsWith('('));
    QCOMPARE(ftypeStmt->normalizedArgs, QStringLiteral("(int,double)"));
    QVERIFY(!ftypeStmt->typeInfo.qualifiedName.isEmpty());
    QVERIFY(!ftypeStmt->typeInfo.derivations.isEmpty());
    QCOMPARE(ftypeStmt->typeInfo.derivations.first().kind, TypeDerivationKind::Function);
    QCOMPARE(ftypeStmt->typeInfo.derivations.first().parameters.size(), 2);
    QCOMPARE(statementType(ftype), QStringLiteral("void"));
    QVERIFY(model.childrenStatements(ftype).isEmpty());
    // pointer typedef carries FunctionPointer, not FunctionType
    QVERIFY(!fptr->properties.testFlag(StatementProperty::FunctionType));

    // function pointer typedef & variable keep suffix args and normalizedArgs on Statement
    auto *fptrStmt = static_cast<Statement *>(fptr.get());
    QCOMPARE(fptr->kind, StatementKind::Typedef);
    QVERIFY(fptr->properties.testFlag(StatementProperty::FunctionPointer));
    QCOMPARE(fptrStmt->normalizedArgs, QStringLiteral("(char)"));
    QVERIFY(!fptrStmt->args.isEmpty());

    auto *gvarStmt = static_cast<Statement *>(gvar.get());
    QCOMPARE(gvar->kind, StatementKind::Variable);
    QVERIFY(gvar->properties.testFlag(StatementProperty::FunctionPointer));
    QCOMPARE(gvarStmt->normalizedArgs, QStringLiteral("(long)"));

    // callable FunctionStatement owns parameters vector and function fields
    QVERIFY(isFunctionStatement(fn));
    auto *fnStmt = static_cast<FunctionStatement *>(fn.get());
    QCOMPARE(fnStmt->parameters.size(), 2);
    QCOMPARE(fnStmt->parameters[0].name, QStringLiteral("a"));
    QCOMPARE(fnStmt->normalizedArgs, QStringLiteral("(int,double)"));
    QCOMPARE(fnStmt->noexceptKind, NoexceptKind::Always);
    QVERIFY(isScopeStatement(fn));
}

namespace {

PStatement findInStatementMap(const StatementMap &map, const QString &name)
{
    const auto values = map.values(name);
    for (const PStatement &s : values) {
        if (s)
            return s;
    }
    return nullptr;
}

template <typename Pred>
PStatement findMatchingStatement(const StatementModel &model, Pred pred)
{
    PStatement result;
    model.forEachStatement([&](const PStatement &s) {
        if (!result && s && pred(s))
            result = s;
    });
    return result;
}

QString describeScope(const PStatement &s)
{
    if (!s)
        return QStringLiteral("<global>");
    return QStringLiteral("kind=%1 name=%2 parent=%3")
            .arg(static_cast<int>(s->kind)).arg(s->command)
            .arg(s->parentScope.lock() ? s->parentScope.lock()->command : QString());
}

void checkScopeAt(const ParsedFileInfo &info, int line, int col, const PStatement &expected, const QString &tag)
{
    const PStatement actual = info.findScopeAt(SourcePosition{line, col});
    QVERIFY2(actual == expected,
             qPrintable(QStringLiteral("%1 at (%2,%3): expected %4, got %5")
                        .arg(tag).arg(line).arg(col).arg(describeScope(expected), describeScope(actual))));
}

struct ScopeModelFixture {
    CppTokenizer tokenizer;
    QVector<PreprocessedToken> tokenViews;
    StatementModel model;
    ParsedFileInfo fileInfo;
    QVector<DeclarationInfo> declarations;
    QList<std::weak_ptr<AbstractStatement>> built;

    explicit ScopeModelFixture(const QString &name = QStringLiteral("/tmp/scope_matrix.cpp"))
        : fileInfo(name) {}

    bool parseAndBuild(const QString &text, int cppVersion = CppVersion::Cpp17)
    {
        declarations.clear();
        tokenizer.tokenize(text.split('\n'));
        tokenViews = toTokenList(tokenizer.tokens());
        TokenCursor cursor(tokenViews);
        int synthId = 0;
        CppSyntaxParser parser(cursor, {CppCompilerType::GCC, cppVersion},
                               [&synthId] { return QStringLiteral("__syn_%1").arg(++synthId); });
        while (!cursor.atEnd()) {
            if (cursor.current().kind == CppTokenizer::TokenKind::Preprocessor
                    || cursor.current().kind == CppTokenizer::TokenKind::FileBoundary) {
                cursor.advance();
                continue;
            }
            const int before = cursor.index();
            DeclarationInfo declaration;
            if (!parser.parseDeclaration(declaration))
                return false;
            declarations.append(declaration);
            if (cursor.index() == before)
                return false;
        }

        StatementBuildContext context;
        context.fileName = fileInfo.fileName();
        context.fileInfo = &fileInfo;
        context.inProject = true;
        CppStatementBuilder builder(model, tokenizer);
        for (const DeclarationInfo &d : declarations)
            built.append(builder.build(d, context));
        return true;
    }

    PStatement globalNamed(const QString &name) const
    {
        return findInStatementMap(model.childrenStatements(), name);
    }

    PStatement childNamed(const PStatement &parent, const QString &name) const
    {
        return parent ? findInStatementMap(model.childrenStatements(parent), name) : PStatement();
    }
};

void checkCppScopesInvariants(const CppScopes &scopes, const QStringList &lines, const QString &caseName)
{
    const QVector<CppScope> &entries = scopes.entries();
    for (int i = 0; i < entries.size(); ++i) {
        const CppScope &e = entries.at(i);
        const int parent = e.parentIndex;
        if (parent >= 0) {
            QVERIFY2(parent < entries.size() && parent != i, qPrintable(caseName + " bad parentIndex"));
            const SourceRange &pr = entries.at(parent).range;
            QVERIFY2(pr.contains(e.range.start) && pr.contains(e.range.end),
                     qPrintable(QStringLiteral("%1 child not contained in parent at scope %2")
                                .arg(caseName).arg(i)));
        }
        for (int j = i + 1; j < entries.size(); ++j) {
            const CppScope &o = entries.at(j);
            int p = o.parentIndex;
            bool isAncestor = false;
            int guard = 0;
            while (p >= 0 && guard++ <= entries.size()) {
                if (p == i) {
                    isAncestor = true;
                    break;
                }
                p = entries.at(p).parentIndex;
            }
            p = e.parentIndex;
            guard = 0;
            while (p >= 0 && guard++ <= entries.size()) {
                if (p == j) {
                    isAncestor = true;
                    break;
                }
                p = entries.at(p).parentIndex;
            }
            if (isAncestor)
                continue;
            QVERIFY2(!e.range.contains(o.range.start) && !e.range.contains(o.range.end)
                     && !o.range.contains(e.range.start) && !o.range.contains(e.range.end),
                     qPrintable(QStringLiteral("%1 sibling scope overlap at %2 and %3").arg(caseName).arg(i).arg(j)));
        }
    }

    for (int line = 0; line < lines.size(); ++line) {
        const QString &text = lines.at(line);
        for (int col = 0; col <= text.size(); ++col) {
            const SourcePosition pos{line, col};
            PStatement expected;
            int bestDepth = -1;
            for (const CppScope &e : entries) {
                if (!e.range.contains(pos))
                    continue;
                int depth = 0;
                int p = e.parentIndex;
                int guard = 0;
                while (p >= 0 && guard++ <= entries.size()) {
                    ++depth;
                    p = entries.at(p).parentIndex;
                }
                PStatement stmt = e.statement.lock();
                if (!stmt)
                    continue;
                if (depth > bestDepth) {
                    bestDepth = depth;
                    expected = stmt;
                }
            }
            const PStatement actual = scopes.findScopeAt(pos);
            QVERIFY2(actual == expected,
                     qPrintable(QStringLiteral("%1 pos(%2,%3) expected %4 got %5")
                                .arg(caseName).arg(line).arg(col).arg(describeScope(expected), describeScope(actual))));
        }
    }
}

} // namespace

void TestCppStatementBuilder::test_scope_ranges_contract_and_prototype_blocks()
{
    const QStringList protoInner{
        QStringLiteral("void f(int p);"),
        QStringLiteral("auto f(int p) -> int;"),
        QStringLiteral("int* f(int p);"),
    };
    for (const QString &protoLine : protoInner) {
        const QString text = QStringLiteral("void outer() {\n  ") + protoLine
                + QStringLiteral(" { int standalone = 1; }\n  int afterBlock = 2;\n}\n");
        ScopeModelFixture fx;
        QVERIFY2(fx.parseAndBuild(text), qPrintable(text));
        QCOMPARE(fx.declarations.count(), 1);
        const DeclarationInfo &outerDecl = fx.declarations.first();
        QCOMPARE(outerDecl.kind, DeclarationKind::Simple);
        QVERIFY(outerDecl.children.size() >= 2);
        const DeclarationInfo *proto = nullptr;
        const DeclarationInfo *blk = nullptr;
        for (const DeclarationInfo &c : outerDecl.children) {
            if (c.kind == DeclarationKind::Block) {
                if (!blk)
                    blk = &c;
            } else if (!proto) {
                proto = &c;
            }
        }
        QVERIFY(proto && blk);
        QVERIFY(!proto->bodyRange.isValid());
        QVERIFY2(proto->children.isEmpty(), qPrintable(text + " prototype swallowed block children"));
        const QStringList lines = text.split('\n');
        const int semiCol = lines.at(1).indexOf(QLatin1Char(';'));
        QCOMPARE(proto->range.start.line, 1);
        QCOMPARE(proto->range.end, (SourcePosition{1, semiCol}));

        const int openBraceCol = lines.at(1).indexOf(QLatin1Char('{'));
        const int closeBraceCol = lines.at(1).indexOf(QLatin1Char('}'));
        QCOMPARE(blk->bodyRange.start, (SourcePosition{1, openBraceCol}));
        QCOMPARE(blk->bodyRange.end, (SourcePosition{1, closeBraceCol}));
        QCOMPARE(blk->range.end, (SourcePosition{1, closeBraceCol}));

        PStatement outerFn = fx.globalNamed(QStringLiteral("outer"));
        QVERIFY(outerFn);
        PStatement standalone = findMatchingStatement(fx.model, [](const PStatement &s) {
            return s->command == QLatin1String("standalone");
        });
        QVERIFY(standalone);
        QVERIFY(standalone->parentScope.lock() != outerFn);
        QVERIFY(standalone->parentScope.lock()->kind == StatementKind::Block);

        const int parenOpenCol = protoLine.indexOf(QLatin1Char('(')) + 2;
        const int parenCloseCol = protoLine.indexOf(QLatin1Char(')')) + 2;
        PStatement protoFn = fx.childNamed(outerFn, QStringLiteral("f"));
        QVERIFY(protoFn && !statementHasDefinition(protoFn));
        checkScopeAt(fx.fileInfo, 1, parenOpenCol, protoFn, QStringLiteral("prototype openParen"));
        checkScopeAt(fx.fileInfo, 1, parenCloseCol, protoFn, QStringLiteral("prototype closeParen"));
        checkScopeAt(fx.fileInfo, 1, parenCloseCol + 1, outerFn, QStringLiteral("prototype after closeParen"));
        checkScopeAt(fx.fileInfo, 1, semiCol, outerFn, QStringLiteral("prototype semicolon"));

        const int varPos = lines.at(1).indexOf(QStringLiteral("standalone"));
        const PStatement standaloneScope = fx.fileInfo.findScopeAt(SourcePosition{1, varPos});
        QVERIFY(standaloneScope);
        QCOMPARE(standaloneScope->kind, StatementKind::Block);
        QCOMPARE(standaloneScope, standalone->parentScope.lock());
        checkScopeAt(fx.fileInfo, 1, openBraceCol, standaloneScope, QStringLiteral("standalone block open"));
        checkScopeAt(fx.fileInfo, 1, varPos, standaloneScope, QStringLiteral("standalone var pos"));
        checkScopeAt(fx.fileInfo, 1, closeBraceCol, standaloneScope, QStringLiteral("standalone close brace"));
        checkScopeAt(fx.fileInfo, 1, closeBraceCol + 1, outerFn, QStringLiteral("after standalone block"));
        checkScopeAt(fx.fileInfo, 2, lines.at(2).indexOf(QStringLiteral("afterBlock")), outerFn, QStringLiteral("outer afterBlock"));
    }

    {
        const QString text = QStringLiteral("int* f(int a, int b = sizeof(a)) { return nullptr; }");
        ScopeModelFixture fx;
        QVERIFY(fx.parseAndBuild(text));
        QCOMPARE(fx.declarations.count(), 1);
        const DeclarationInfo &d = fx.declarations.first();
        const int openParenCol = text.indexOf(QLatin1Char('('));
        const int openBraceCol = text.indexOf(QLatin1Char('{'));
        const int closeBraceCol = text.indexOf(QLatin1Char('}'));
        QCOMPARE(d.range.start, (SourcePosition{0, 0}));
        QCOMPARE(d.bodyRange.start, (SourcePosition{0, openBraceCol}));
        QCOMPARE(d.bodyRange.end, (SourcePosition{0, closeBraceCol}));
        QCOMPARE(d.range.end, (SourcePosition{0, closeBraceCol}));
        PStatement fn = fx.globalNamed(QStringLiteral("f"));
        QVERIFY(fn && statementHasDefinition(fn));
        checkScopeAt(fx.fileInfo, 0, openParenCol, fn, QStringLiteral("def openParen"));
        checkScopeAt(fx.fileInfo, 0, text.indexOf(QStringLiteral("a,")), fn, QStringLiteral("param a"));
        checkScopeAt(fx.fileInfo, 0, text.indexOf(QStringLiteral("b =")), fn, QStringLiteral("param b"));
        checkScopeAt(fx.fileInfo, 0, text.indexOf(QStringLiteral("a)"), text.indexOf(QStringLiteral("sizeof"))), fn, QStringLiteral("default arg a"));
        checkScopeAt(fx.fileInfo, 0, text.indexOf(QStringLiteral("return")), fn, QStringLiteral("body return"));
        checkScopeAt(fx.fileInfo, 0, closeBraceCol, fn, QStringLiteral("def close brace"));
        checkScopeAt(fx.fileInfo, 0, closeBraceCol + 1, nullptr, QStringLiteral("after def close brace"));
        checkScopeAt(fx.fileInfo, 0, text.indexOf(QStringLiteral("f(")), nullptr, QStringLiteral("fn name before param openParen"));
    }

    {
        const QString text = QStringLiteral("auto f(int x) -> decltype(x) { return x; }");
        ScopeModelFixture fx;
        QVERIFY(fx.parseAndBuild(text));
        PStatement fn = fx.globalNamed(QStringLiteral("f"));
        QVERIFY(fn);
        checkScopeAt(fx.fileInfo, 0, text.indexOf(QStringLiteral("x)")), fn, QStringLiteral("trailing return param x"));
        checkScopeAt(fx.fileInfo, 0, text.indexOf(QStringLiteral("x)"), text.indexOf(QStringLiteral("decltype"))), fn, QStringLiteral("trailing return type x"));
    }

    {
        const QString text = QStringLiteral("struct S { int m; } trailingVar;");
        ScopeModelFixture fx;
        QVERIFY(fx.parseAndBuild(text));
        QCOMPARE(fx.declarations.count(), 1);
        const DeclarationInfo &d = fx.declarations.first();
        const int openBraceCol = text.indexOf(QLatin1Char('{'));
        const int closeBraceCol = text.indexOf(QLatin1Char('}'));
        const int lastSemiCol = text.lastIndexOf(QLatin1Char(';'));
        QCOMPARE(d.bodyRange.start, (SourcePosition{0, openBraceCol}));
        QCOMPARE(d.bodyRange.end, (SourcePosition{0, closeBraceCol}));
        QCOMPARE(d.range.end, (SourcePosition{0, lastSemiCol}));
        PStatement s = fx.globalNamed(QStringLiteral("S"));
        QVERIFY(s);
        checkScopeAt(fx.fileInfo, 0, openBraceCol, s, QStringLiteral("class open brace"));
        checkScopeAt(fx.fileInfo, 0, text.indexOf(QStringLiteral("m;")), s, QStringLiteral("class field m"));
        checkScopeAt(fx.fileInfo, 0, closeBraceCol, s, QStringLiteral("class close brace"));
        checkScopeAt(fx.fileInfo, 0, text.indexOf(QStringLiteral("trailingVar")), nullptr, QStringLiteral("trailing var outside class body"));
    }

    {
        const QString text = QStringLiteral("void host() { auto fn = [](int qp) { int local = qp; return local; }; int after = 1; }");
        ScopeModelFixture fx;
        QVERIFY(fx.parseAndBuild(text));
        PStatement call = findMatchingStatement(fx.model, [](const PStatement &s) {
            return s->command == QLatin1String("operator()");
        });
        PStatement host = fx.globalNamed(QStringLiteral("host"));
        QVERIFY(call && host);
        const int paramQ = text.indexOf(QStringLiteral("qp)"));
        const int bodyQ = text.lastIndexOf(QStringLiteral("qp;"));
        const int lambdaClose = text.indexOf(QLatin1Char('}'));
        checkScopeAt(fx.fileInfo, 0, paramQ, call, QStringLiteral("lambda param q"));
        checkScopeAt(fx.fileInfo, 0, bodyQ, call, QStringLiteral("lambda body q"));
        checkScopeAt(fx.fileInfo, 0, lambdaClose, call, QStringLiteral("lambda close brace"));
        checkScopeAt(fx.fileInfo, 0, text.indexOf(QStringLiteral("fn =")), host, QStringLiteral("lambda outer var fn"));
        checkScopeAt(fx.fileInfo, 0, text.indexOf(QStringLiteral("after")), host, QStringLiteral("var after lambda"));
    }
}

void TestCppStatementBuilder::test_scope_lookup_position_matrix()
{
    {
        const QString line = QStringLiteral("void alpha(int ap) { int x = 1; } void beta(int bp) { int y = 2; }");
        ScopeModelFixture fx;
        QVERIFY(fx.parseAndBuild(line));
        PStatement alpha = fx.globalNamed(QStringLiteral("alpha"));
        PStatement beta = fx.globalNamed(QStringLiteral("beta"));
        QVERIFY(alpha && beta);
        const int alphaEnd = line.indexOf(QLatin1Char('}'));
        const int betaStartParen = line.indexOf(QLatin1Char('('), line.indexOf(QStringLiteral("beta")));
        const int betaEnd = line.lastIndexOf(QLatin1Char('}'));
        checkScopeAt(fx.fileInfo, 0, line.indexOf(QStringLiteral("ap)")), alpha, QStringLiteral("alpha param"));
        checkScopeAt(fx.fileInfo, 0, line.indexOf(QStringLiteral("x =")), alpha, QStringLiteral("alpha body"));
        checkScopeAt(fx.fileInfo, 0, alphaEnd, alpha, QStringLiteral("alpha close brace"));
        checkScopeAt(fx.fileInfo, 0, alphaEnd + 1, nullptr, QStringLiteral("gap after alpha"));
        checkScopeAt(fx.fileInfo, 0, line.indexOf(QStringLiteral("void"), 1), nullptr, QStringLiteral("beta void keyword gap"));
        checkScopeAt(fx.fileInfo, 0, betaStartParen, beta, QStringLiteral("beta open paren"));
        checkScopeAt(fx.fileInfo, 0, line.indexOf(QStringLiteral("bp)")), beta, QStringLiteral("beta param"));
        checkScopeAt(fx.fileInfo, 0, line.indexOf(QStringLiteral("y =")), beta, QStringLiteral("beta body"));
        checkScopeAt(fx.fileInfo, 0, betaEnd, beta, QStringLiteral("beta close brace"));
        checkScopeAt(fx.fileInfo, 0, betaEnd + 1, nullptr, QStringLiteral("after beta end"));
    }

    {
        const QString text = QStringLiteral("namespace NS { struct C { int field; int method(int mp) { return mp; } int proto(int pp); }; }");
        ScopeModelFixture fx;
        QVERIFY(fx.parseAndBuild(text));
        PStatement ns = fx.globalNamed(QStringLiteral("NS"));
        PStatement c = fx.childNamed(ns, QStringLiteral("C"));
        QVERIFY(ns && c);
        PStatement method = fx.childNamed(c, QStringLiteral("method"));
        PStatement proto = fx.childNamed(c, QStringLiteral("proto"));
        QVERIFY(method && proto);

        const int nsOpen = text.indexOf(QLatin1Char('{'));
        const int classOpen = text.indexOf(QLatin1Char('{'), nsOpen + 1);
        const int methodOpenParen = text.indexOf(QLatin1Char('('), text.indexOf(QStringLiteral("method")));
        const int protoCloseParen = text.indexOf(QLatin1Char(')'), text.indexOf(QStringLiteral("proto")));

        checkScopeAt(fx.fileInfo, 0, nsOpen, ns, QStringLiteral("ns body open"));
        checkScopeAt(fx.fileInfo, 0, text.indexOf(QStringLiteral("C {")), ns, QStringLiteral("class name inside ns"));
        checkScopeAt(fx.fileInfo, 0, classOpen, c, QStringLiteral("class body open"));
        checkScopeAt(fx.fileInfo, 0, text.indexOf(QStringLiteral("field")), c, QStringLiteral("class field"));
        checkScopeAt(fx.fileInfo, 0, text.indexOf(QStringLiteral("method")), c, QStringLiteral("method name before param list"));
        checkScopeAt(fx.fileInfo, 0, methodOpenParen, method, QStringLiteral("method open paren"));
        checkScopeAt(fx.fileInfo, 0, text.indexOf(QStringLiteral("mp)")), method, QStringLiteral("method param"));
        checkScopeAt(fx.fileInfo, 0, text.indexOf(QStringLiteral("mp;"), text.indexOf(QStringLiteral("method"))), method, QStringLiteral("method body use"));
        checkScopeAt(fx.fileInfo, 0, protoCloseParen, proto, QStringLiteral("proto close paren"));
        checkScopeAt(fx.fileInfo, 0, protoCloseParen + 1, c, QStringLiteral("proto after closeParen belongs to class"));
    }

    {
        const QString text = QStringLiteral("namespace A::B { int v; } namespace R { int r1; } namespace R { int r2; }");
        ScopeModelFixture fx;
        QVERIFY(fx.parseAndBuild(text));
        PStatement b = findMatchingStatement(fx.model, [](const PStatement &s) {
            return s->kind == StatementKind::Namespace && s->command == QLatin1String("B");
        });
        PStatement r = fx.globalNamed(QStringLiteral("R"));
        QVERIFY(b && r);
        const int nsOpen1 = text.indexOf(QLatin1Char('{'));
        const int nsClose1 = text.indexOf(QLatin1Char('}'));
        const int rOpen1 = text.indexOf(QLatin1Char('{'), text.indexOf(QStringLiteral("namespace R")));
        const int rOpen2 = text.indexOf(QLatin1Char('{'), rOpen1 + 1);
        const int rClose1 = text.indexOf(QLatin1Char('}'), rOpen1);
        checkScopeAt(fx.fileInfo, 0, text.indexOf(QStringLiteral("v;")), b, QStringLiteral("A::B inner scope"));
        checkScopeAt(fx.fileInfo, 0, nsOpen1, b, QStringLiteral("A::B open brace"));
        checkScopeAt(fx.fileInfo, 0, nsClose1 + 1, nullptr, QStringLiteral("gap after first ns"));
        checkScopeAt(fx.fileInfo, 0, rOpen1, r, QStringLiteral("R first reopen"));
        checkScopeAt(fx.fileInfo, 0, rOpen2, r, QStringLiteral("R second reopen"));
        checkScopeAt(fx.fileInfo, 0, rClose1 + 1, nullptr, QStringLiteral("gap between reopened R"));
        checkScopeAt(fx.fileInfo, 0, text.size(), nullptr, QStringLiteral("EOL after all"));
    }

    {
        const QString text = QStringLiteral("void f(){ int v=0; { int v=1; use(v); } use(v); }");
        ScopeModelFixture fx;
        QVERIFY(fx.parseAndBuild(text));
        PStatement f = fx.globalNamed(QStringLiteral("f"));
        QVERIFY(f);
        PStatement innerBlock = findMatchingStatement(fx.model, [&](const PStatement &s) {
            return s->kind == StatementKind::Block && s->parentScope.lock() == f;
        });
        QVERIFY(innerBlock);
        const int outerOpen = text.indexOf(QLatin1Char('{'));
        const int innerOpen = text.indexOf(QLatin1Char('{'), outerOpen + 1);
        const int innerClose = text.indexOf(QLatin1Char('}'), innerOpen + 1);
        const int innerUse = text.indexOf(QStringLiteral("use"), innerOpen);
        const int outerUse = text.indexOf(QStringLiteral("use"), innerClose);
        checkScopeAt(fx.fileInfo, 0, innerUse, innerBlock, QStringLiteral("inner shadow block use"));
        checkScopeAt(fx.fileInfo, 0, innerOpen, innerBlock, QStringLiteral("inner block open"));
        checkScopeAt(fx.fileInfo, 0, innerClose, innerBlock, QStringLiteral("inner block close"));
        checkScopeAt(fx.fileInfo, 0, innerClose + 1, f, QStringLiteral("after inner block"));
        checkScopeAt(fx.fileInfo, 0, outerUse, f, QStringLiteral("outer use token"));
        checkScopeAt(fx.fileInfo, 0, text.lastIndexOf(QLatin1Char('}')), f, QStringLiteral("outer fn close"));
        checkScopeAt(fx.fileInfo, 0, text.lastIndexOf(QLatin1Char('}')) + 1, nullptr, QStringLiteral("after outer fn"));
    }
}

void TestCppStatementBuilder::test_scope_control_bodies_brace_variants()
{
    const QStringList thenBodies{QStringLiteral("{ use(iv); }"), QStringLiteral("use(iv);")};
    const QStringList elseBodies{QString(), QStringLiteral("{ useElse(iv); }"), QStringLiteral("useElse(iv);")};
    for (const QString &thenBody : thenBodies) {
        for (const QString &elseBody : elseBodies) {
            QString text = QStringLiteral("void f(bool cond) {\n");
            text += QStringLiteral("  if (int iv = 1; cond) ") + thenBody;
            if (!elseBody.isEmpty())
                text += QStringLiteral(" else ") + elseBody;
            text += QStringLiteral("\n  int afterIf = 0;\n}\n");
            ScopeModelFixture fx;
            QVERIFY2(fx.parseAndBuild(text), qPrintable(text));
            PStatement fn = fx.globalNamed(QStringLiteral("f"));
            QVERIFY(fn);
            const QStringList lines = text.split('\n');
            const int headerLine = 1;
            const int ivHeaderCol = lines.at(headerLine).indexOf(QStringLiteral("iv ="));
            const PStatement ifScope = fx.fileInfo.findScopeAt(SourcePosition{headerLine, ivHeaderCol});
            QVERIFY2(ifScope && ifScope->kind == StatementKind::Block, qPrintable(text));
            QCOMPARE(ifScope->parentScope.lock(), fn);

            checkScopeAt(fx.fileInfo, headerLine, ivHeaderCol, ifScope, QStringLiteral("if init var"));
            const int condCol = lines.at(headerLine).indexOf(QStringLiteral("cond)"));
            checkScopeAt(fx.fileInfo, headerLine, condCol, ifScope, QStringLiteral("if condition"));

            const int thenUse = lines.at(headerLine).indexOf(QStringLiteral("iv"), condCol + 1);
            if (elseBody.isEmpty()) {
                checkScopeAt(fx.fileInfo, headerLine, thenUse, ifScope, QStringLiteral("if-only then body"));
            } else {
                const int elsePos = lines.at(headerLine).indexOf(QStringLiteral("else"));
                const int elseUseIv = lines.at(headerLine).indexOf(QStringLiteral("iv"), elsePos);
                if (elseBody.startsWith(QLatin1Char('{'))) {
                    const PStatement elseScope = fx.fileInfo.findScopeAt(SourcePosition{headerLine, elseUseIv});
                    QVERIFY2(elseScope && elseScope->kind == StatementKind::Block && elseScope != ifScope,
                             qPrintable(QStringLiteral("brace else scope should be child Block: ") + text));
                    QCOMPARE(elseScope->parentScope.lock(), ifScope);
                    checkScopeAt(fx.fileInfo, headerLine, elseUseIv, elseScope, QStringLiteral("brace else body iv"));
                } else {
                    checkScopeAt(fx.fileInfo, headerLine, elseUseIv, ifScope, QStringLiteral("non-brace else body in if scope"));
                }
                checkScopeAt(fx.fileInfo, headerLine, thenUse, ifScope, QStringLiteral("if then body iv"));
            }
            const int afterCol = lines.at(2).indexOf(QStringLiteral("afterIf"));
            checkScopeAt(fx.fileInfo, 2, afterCol, fn, QStringLiteral("statement after if"));
        }
    }

    {
        const QString line = QStringLiteral("void f(){ int sum=0; for(int fi=0; fi<3; ++fi) sum+=fi; int tail = sum; }");
        ScopeModelFixture fx;
        QVERIFY(fx.parseAndBuild(line));
        PStatement fn = fx.globalNamed(QStringLiteral("f"));
        const int fiCol = line.indexOf(QStringLiteral("fi="));
        const PStatement loopScope = fx.fileInfo.findScopeAt(SourcePosition{0, fiCol});
        QVERIFY(loopScope && loopScope->kind == StatementKind::Block);
        QCOMPARE(loopScope->parentScope.lock(), fn);
        checkScopeAt(fx.fileInfo, 0, line.indexOf(QStringLiteral("fi<")), loopScope, QStringLiteral("for cond fi"));
        const int bodySum = line.indexOf(QStringLiteral("sum+="), line.indexOf(QStringLiteral("for")));
        checkScopeAt(fx.fileInfo, 0, bodySum, loopScope, QStringLiteral("for non-brace body"));
        checkScopeAt(fx.fileInfo, 0, line.indexOf(QStringLiteral("tail")), fn, QStringLiteral("same-line after non-brace for"));
    }

    {
        const QString text = QStringLiteral("void f(int c) {\n"
                                            "  switch (int sv = c; sv) {\n"
                                            "    case 1: { int cs = 1; use(sv); break; }\n"
                                            "    default: use(sv); break;\n"
                                            "  }\n"
                                            "  int afterSw = 0;\n"
                                            "}\n");
        ScopeModelFixture fx;
        QVERIFY(fx.parseAndBuild(text));
        PStatement fn = fx.globalNamed(QStringLiteral("f"));
        const QStringList lines = text.split('\n');
        const int svHeader = lines.at(1).indexOf(QStringLiteral("sv"));
        const PStatement swScope = fx.fileInfo.findScopeAt(SourcePosition{1, svHeader});
        QVERIFY(swScope && swScope->kind == StatementKind::Block);
        QCOMPARE(swScope->parentScope.lock(), fn);
        checkScopeAt(fx.fileInfo, 3, lines.at(3).indexOf(QStringLiteral("sv")), swScope, QStringLiteral("switch default body sv"));
        const int caseUseSv = lines.at(2).indexOf(QStringLiteral("sv"));
        const PStatement caseScope = fx.fileInfo.findScopeAt(SourcePosition{2, caseUseSv});
        QVERIFY(caseScope && caseScope->kind == StatementKind::Block);
        PStatement anc = caseScope;
        bool reachesSwitch = false;
        while (anc) {
            if (anc == swScope) {
                reachesSwitch = true;
                break;
            }
            anc = anc->parentScope.lock();
        }
        QVERIFY2(reachesSwitch, qPrintable(text));
        checkScopeAt(fx.fileInfo, 5, lines.at(5).indexOf(QStringLiteral("afterSw")), fn, QStringLiteral("after switch"));
    }

    {
        const QString text = QStringLiteral("struct E {};\n"
                                            "void f() {\n"
                                            "  try { call(); } catch (const E &ep) { use(ep); } catch (...) { use(1); }\n"
                                            "  int afterTry = 0;\n"
                                            "}\n");
        ScopeModelFixture fx;
        QVERIFY(fx.parseAndBuild(text));
        PStatement fn = fx.globalNamed(QStringLiteral("f"));
        const QStringList lines = text.split('\n');
        const QString &line = lines.at(2);
        const int epHeader = line.indexOf(QStringLiteral("ep)"));
        const PStatement catchScope = fx.fileInfo.findScopeAt(SourcePosition{2, epHeader});
        QVERIFY(catchScope && catchScope->kind == StatementKind::Block);
        QCOMPARE(catchScope->parentScope.lock(), fn);
        checkScopeAt(fx.fileInfo, 2, line.lastIndexOf(QStringLiteral("ep")), catchScope, QStringLiteral("catch body ep"));
        checkScopeAt(fx.fileInfo, 3, lines.at(3).indexOf(QStringLiteral("afterTry")), fn, QStringLiteral("after try/catch"));
    }

}

void TestCppStatementBuilder::test_cpp_scopes_invariants_and_nonmonotonic_handles()
{
    {
        CppScopes scopes;
        auto rootB = StatementFactory::createUnknown(PStatement(), QStringLiteral("rootB"), QStringLiteral("rootB"));
        auto rootA = StatementFactory::createUnknown(PStatement(), QStringLiteral("rootA"), QStringLiteral("rootA"));
        auto childB = StatementFactory::createUnknown(PStatement(), QStringLiteral("childB"), QStringLiteral("childB"));
        const int handleB = scopes.addScope({{20, 0}, {40, 100}}, rootB);
        const int handleA = scopes.addScope({{0, 0}, {15, 100}}, rootA);
        scopes.addScope({{25, 0}, {28, 50}}, childB, handleB);
        QCOMPARE(scopes.findScopeAt({26, 10}), childB);
        QCOMPARE(scopes.findScopeAt({22, 10}), rootB);
        QCOMPARE(scopes.findScopeAt({5, 10}), rootA);
        for (const CppScope &entry : scopes.entries()) {
            if (entry.statement.lock() == childB) {
                QVERIFY(entry.parentIndex >= 0);
                QCOMPARE(scopes.entries().at(entry.parentIndex).statement.lock(), rootB);
            }
        }
        Q_UNUSED(handleA);
    }

    {
        CppScopes scopes;
        auto outer = StatementFactory::createUnknown(PStatement(), QStringLiteral("outer"), QStringLiteral("outer"));
        PStatement inner = StatementFactory::createUnknown(PStatement(), QStringLiteral("inner"), QStringLiteral("inner"));
        const int outerHandle = scopes.addScope({{0, 0}, {20, 100}}, outer);
        scopes.addScope({{2, 0}, {8, 50}}, inner, outerHandle);
        QCOMPARE(scopes.findScopeAt({5, 10}), inner);
        inner.reset();
        QCOMPARE(scopes.findScopeAt({5, 10}), outer);
    }

    const QString rich = QStringLiteral(
        "namespace N1 { namespace N2 { struct Box { int member; int run(int arg) { return arg + member; } int proto(int p); }; } }\n"
        "namespace N1::Inline { int value = 1; }\n"
        "namespace N1::Inline { int more = 2; }\n"
        "namespace { int hidden = 3; }\n"
        "template<typename T> auto fn2(T x) -> decltype(x) { if (int c = 1; c > 0) { x += c; } else { int e = 2; x += e; } return x; }\n"
        "void loops(int n) {\n"
        "  for (int i = 0; i < n; ++i) { int b = i; n += b; }\n"
        "  int arr[2] = {1, 2}; for (auto item : arr) n += item;\n"
        "  while (int w = n) { n = w - 1; }\n"
        "  switch (int sc = n; sc) { case 1: n = 2; break; default: n = 0; }\n"
        "}\n"
        "void catches() { try { loops(1); } catch (const N1::N2::Box &b) { } catch (...) { } }\n"
        "void lamTest() { auto l = [](int q) { auto inner = [&q]() { return q; }; return inner(); }; int tail = 0; }\n");
    ScopeModelFixture fx;
    QVERIFY2(fx.parseAndBuild(rich, CppVersion::Cpp20), "rich fixture parse failed");
    checkCppScopesInvariants(fx.fileInfo.scopes(), rich.split('\n'), QStringLiteral("rich parsed scopes"));

    int paramCount = 0;
    fx.model.forEachStatement([&](const PStatement &s) {
        if (s && s->kind == StatementKind::Parameter && !s->command.isEmpty()) {
            ++paramCount;
            const int line = s->definition.range.start.line;
            const int col = s->definition.range.start.column;
            checkScopeAt(fx.fileInfo, line, col, s->parentScope.lock(), QStringLiteral("parameter parentScope invariant"));
        }
    });
    QVERIFY(paramCount >= 5);
}

void TestCppStatementBuilder::test_scope_parameter_positions_and_shadowing()
{
    ScopeModelFixture fx;
    QVERIFY(fx.parseAndBuild(
                "void outer(int shared) {\n"
                "  int local = shared;\n"
                "  {\n"
                "    int shared = 2;\n"
                "    use(shared);\n"
                "  }\n"
                "  use(shared);\n"
                "  void innerProto(int sharedP);\n"
                "}\n", CppVersion::Cpp20));
    PStatement fn = fx.globalNamed(QStringLiteral("outer"));
    QVERIFY(fn);
    const QStringList lines{
        QString(), QString(), QString(),
        QStringLiteral("    int shared = 2;"),
        QStringLiteral("    use(shared);"),
        QStringLiteral("  }"),
        QStringLiteral("  use(shared);"),
        QStringLiteral("  void innerProto(int sharedP);")
    };
    const int innerDeclCol = lines.at(3).indexOf(QStringLiteral("shared ="));
    const PStatement innerBlock = fx.fileInfo.findScopeAt(SourcePosition{3, innerDeclCol});
    QVERIFY(innerBlock && innerBlock != fn);
    checkScopeAt(fx.fileInfo, 4, lines.at(4).indexOf(QStringLiteral("shared)")), innerBlock, QStringLiteral("inner shadow use"));
    checkScopeAt(fx.fileInfo, 5, lines.at(5).indexOf(QLatin1Char('}')), innerBlock, QStringLiteral("inner block close"));
    checkScopeAt(fx.fileInfo, 6, lines.at(6).indexOf(QStringLiteral("shared)")), fn, QStringLiteral("outer shared use after inner"));
    const int protoParamCol = lines.at(7).indexOf(QStringLiteral("sharedP"));
    checkScopeAt(fx.fileInfo, 7, protoParamCol, fx.childNamed(fn, QStringLiteral("innerProto")), QStringLiteral("block-local prototype param"));
}

void TestCppStatementBuilder::test_scope_large_sibling_and_nested_blocks()
{
    {
        CppScopes scopes;
        QVector<PStatement> roots(1000);
        QVector<int> handles(1000, -1);
        for (int i = 999; i >= 0; --i) {
            roots[i] = StatementFactory::createUnknown(PStatement(), QStringLiteral("r%1").arg(i), QStringLiteral("r%1").arg(i));
            handles[i] = scopes.addScope({{i * 3, 0}, {i * 3 + 2, 50}}, roots[i]);
        }
        QVector<PStatement> children(1000);
        for (int i = 0; i < 1000; i += 7) {
            children[i] = StatementFactory::createUnknown(PStatement(), QStringLiteral("c%1").arg(i), QStringLiteral("c%1").arg(i));
            scopes.addScope({{i * 3 + 1, 0}, {i * 3 + 1, 20}}, children[i], handles[i]);
        }
        for (int i = 0; i < 1000; i += 7) {
            const int line = i * 3 + 1;
            PStatement hit = scopes.findScopeAt(SourcePosition{line, 10});
            QVERIFY2(hit == children[i], qPrintable(QStringLiteral("i=%1 got %2").arg(i).arg(describeScope(hit))));
            for (const CppScope &e : scopes.entries()) {
                if (e.statement.lock() == hit) {
                    QCOMPARE(scopes.entries().at(e.parentIndex).statement.lock(), roots[i]);
                    break;
                }
            }
        }
        for (int i = 0; i < 1000; ++i) {
            const int line = i * 3;
            PStatement rootHit = scopes.findScopeAt(SourcePosition{line, 0});
            QVERIFY(rootHit == roots[i]);
        }
    }

    {
        QStringList lines{QStringLiteral("void many() {")};
        for (int i = 0; i < 2000; ++i) {
            lines.append(QStringLiteral("  { int v") + QString::number(i) + QStringLiteral(" = ") + QString::number(i) + QStringLiteral("; }"));
        }
        lines.append(QStringLiteral("}"));
        ScopeModelFixture fx;
        QVERIFY(fx.parseAndBuild(lines.join('\n')));
        PStatement fn = fx.globalNamed(QStringLiteral("many"));
        QVERIFY(fn);
        const QStringList parsedLines = lines;
        for (int i = 0; i < 2000; i += 13) {
            const int col = parsedLines.at(i + 1).indexOf(QStringLiteral("v") + QString::number(i));
            const PStatement scope = fx.fileInfo.findScopeAt(SourcePosition{i + 1, col});
            QVERIFY2(scope && scope->kind == StatementKind::Block && scope != fn, qPrintable(QString::number(i)));
            PStatement var = findInStatementMap(fx.model.childrenStatements(scope), QStringLiteral("v") + QString::number(i));
            QVERIFY2(var && var->parentScope.lock() == scope, qPrintable(QString::number(i)));
        }
    }

    {
        const int depth = 300;
        QString text = QStringLiteral("void deep() {");
        for (int i = 0; i < depth; ++i)
            text += QLatin1Char('{');
        text += QStringLiteral("int bottom = 1;");
        for (int i = 0; i < depth; ++i)
            text += QLatin1Char('}');
        text += QStringLiteral("}");
        ScopeModelFixture fx;
        QVERIFY(fx.parseAndBuild(text));
        const int bottomCol = text.indexOf(QStringLiteral("bottom"));
        const PStatement bottomScope = fx.fileInfo.findScopeAt(SourcePosition{0, bottomCol});
        QVERIFY(bottomScope && bottomScope->kind == StatementKind::Block);
        const PStatement bottomVar = findInStatementMap(fx.model.childrenStatements(bottomScope), QStringLiteral("bottom"));
        QVERIFY2(bottomVar, "bottom variable not in innermost block scope");
        PStatement outerOfBottom = bottomScope->parentScope.lock();
        QVERIFY(outerOfBottom && outerOfBottom->kind == StatementKind::Block);
    }
}


void TestCppStatementBuilder::test_virtual_override_and_final_properties()
{
    QVector<DeclarationInfo> declarations;
    QVERIFY(parseSyntaxText(
                "struct Base {\n"
                "    virtual void a();\n"
                "    virtual void pure() = 0;\n"
                "    void pureNoKw() = 0;\n"
                "    virtual void cov() = 0;\n"
                "    virtual void cvm() const;\n"
                "    virtual void refm() &;\n"
                "    virtual void volm() volatile;\n"
                "    virtual void ov(int);\n"
                "    virtual void ta(int);\n"
                "    void hid();\n"
                "    static void st();\n"
                "};\n"
                "struct Derived : Base {\n"
                "    void a();\n"
                "    void pure() override;\n"
                "    void pureNoKw() = 0;\n"
                "    Derived* cov() override;\n"
                "    void cvm();\n"
                "    void refm() &&;\n"
                "    void volm();\n"
                "    void ov(double);\n"
                "    template<typename T> void ta(T);\n"
                "    void hid();\n"
                "    static void st();\n"
                "    friend void a();\n"
                "};\n"
                "template<typename T> struct TmplDerived : Base {\n"
                "    void a() override;\n"
                "};\n"
                "struct CovBase { virtual CovBase* make(); };\n"
                "struct CovDerived : CovBase { CovDerived* make() override; };\n"
                "struct DBase { virtual ~DBase(); };\n"
                "struct DMid : DBase { ~DMid() = default; };\n"
                "struct DLeaf : DMid { ~DLeaf() override; };\n"
                "struct DNonVirt { ~DNonVirt() = default; };\n"
                "struct FinalBase { virtual void g(); virtual void h(); };\n"
                "struct FinalDerived : FinalBase { void g() final; void h() override final; };\n"
                "struct PlainFinal final { int x; };\n"
                "struct PlainBase { int b; };\n"
                "struct DerivedFinal final : PlainBase { int y; };\n"
                "struct FwdFinal;\n"
                "struct FwdFinal final { int v; };\n"
                "struct MergeV : Base { void a() override; };\n"
                "void MergeV::a() {}\n"
                "struct MergeDef { void f() = default; void g() = delete; };\n"
                "struct DelVirtBase { virtual void v(); };\n"
                "struct DelVirtDerived : DelVirtBase { void v() override = delete; };\n"
                "struct MergeDelFwd { void h() = delete; void h2() = default; };\n",
                declarations));

    StatementModel model;
    CppStatementBuilder builder(model, mTokenizer);
    StatementBuildContext context;
    context.fileName = "/tmp/virtual_final_props.cpp";
    for (const DeclarationInfo &declaration : declarations)
        builder.build(declaration, context);

    auto member = [&model](const PStatement &scope, const QString &name,
                           bool friendFn = false) -> PStatement {
        for (const PStatement &child : model.childrenStatements(scope).values(name)) {
            if (child && bool(child->declSpecifierProperties.testFlag(
                            DeclSpecifierProperty::Friend)) == friendFn)
                return child;
        }
        return nullptr;
    };
    auto hasProp = [](const PStatement &st, StatementProperty flag) {
        return st && st->properties.testFlag(flag);
    };
    auto checkVirtual = [&](const PStatement &scope, const QString &name,
                            bool isVirtual, bool isOverride) {
        PStatement st = member(scope, name);
        QVERIFY2(st, qPrintable("missing member " + name));
        QVERIFY2(hasProp(st, StatementProperty::Virtual) == isVirtual,
                 qPrintable(name + " Virtual mismatch"));
        QVERIFY2(hasProp(st, StatementProperty::Override) == isOverride,
                 qPrintable(name + " Override mismatch"));
        QVERIFY2(!hasProp(st, StatementProperty::Final), qPrintable(name + " unexpected Final"));
    };

    PStatement base = findStatement(model.childrenStatements(), "Base");
    PStatement derived = findStatement(model.childrenStatements(), "Derived");
    QVERIFY(base && derived);
    checkVirtual(base, "a", true, false);
    checkVirtual(base, "pure", true, false);
    checkVirtual(base, "pureNoKw", true, false);
    QVERIFY(hasProp(member(base, "pureNoKw"), StatementProperty::PureVirtual));
    checkVirtual(base, "hid", false, false);

    checkVirtual(derived, "a", true, true);
    checkVirtual(derived, "pure", true, true);
    checkVirtual(derived, "pureNoKw", true, true);
    checkVirtual(derived, "cov", true, true);
    checkVirtual(derived, "cvm", false, false);
    checkVirtual(derived, "refm", false, false);
    checkVirtual(derived, "volm", false, false);
    checkVirtual(derived, "ov", false, false);
    checkVirtual(derived, "ta", false, false);
    checkVirtual(derived, "hid", false, false);
    checkVirtual(derived, "st", false, false);
    PStatement friendA = member(derived, "a", true);
    QVERIFY(friendA);
    QVERIFY(!hasProp(friendA, StatementProperty::Virtual));
    QVERIFY(!hasProp(friendA, StatementProperty::Override));

    const QList<PStatement> tmplDeriveds = model.childrenStatements().values("TmplDerived");
    QVERIFY(!tmplDeriveds.isEmpty());
    PStatement tmplDerived = tmplDeriveds.first();
    QVERIFY(tmplDerived->kind == StatementKind::Class);
    checkVirtual(tmplDerived, "a", true, true);

    PStatement covDerived = findStatement(model.childrenStatements(), "CovDerived");
    QVERIFY(covDerived);
    checkVirtual(covDerived, "make", true, true);

    PStatement dMid = findStatement(model.childrenStatements(), "DMid");
    PStatement dLeaf = findStatement(model.childrenStatements(), "DLeaf");
    PStatement dNonVirt = findStatement(model.childrenStatements(), "DNonVirt");
    QVERIFY(dMid && dLeaf && dNonVirt);
    auto dtorOf = [&model](const PStatement &scope) -> PStatement {
        const StatementMap &children = model.childrenStatements(scope);
        for (auto it = children.constBegin(); it != children.constEnd(); ++it) {
            if (it.value() && it.value()->kind == StatementKind::Destructor)
                return it.value();
        }
        return nullptr;
    };
    PStatement dMidDtor = dtorOf(dMid);
    PStatement dLeafDtor = dtorOf(dLeaf);
    PStatement dNonVirtDtor = dtorOf(dNonVirt);
    QVERIFY(dMidDtor && dLeafDtor && dNonVirtDtor);
    QVERIFY(hasProp(dMidDtor, StatementProperty::Virtual));
    QVERIFY(hasProp(dMidDtor, StatementProperty::Override));
    QVERIFY(!hasProp(dMidDtor, StatementProperty::Final));
    QVERIFY(hasProp(dLeafDtor, StatementProperty::Virtual));
    QVERIFY(hasProp(dLeafDtor, StatementProperty::Override));
    QVERIFY(!hasProp(dNonVirtDtor, StatementProperty::Virtual));
    QVERIFY(!hasProp(dNonVirtDtor, StatementProperty::Override));

    PStatement finalDerived = findStatement(model.childrenStatements(), "FinalDerived");
    QVERIFY(finalDerived);
    for (const QString &fnName : {QStringLiteral("g"), QStringLiteral("h")}) {
        PStatement fn = member(finalDerived, fnName);
        QVERIFY(fn);
        QVERIFY(hasProp(fn, StatementProperty::Final));
        QVERIFY(hasProp(fn, StatementProperty::Virtual));
        QVERIFY(hasProp(fn, StatementProperty::Override));
    }

    PStatement plainFinal = findStatement(model.childrenStatements(), "PlainFinal");
    PStatement derivedFinal = findStatement(model.childrenStatements(), "DerivedFinal");
    PStatement fwdFinal = findStatement(model.childrenStatements(), "FwdFinal");
    QVERIFY(plainFinal && derivedFinal && fwdFinal);
    QVERIFY(hasProp(plainFinal, StatementProperty::Final));
    QVERIFY(hasProp(derivedFinal, StatementProperty::Final));
    QVERIFY(hasProp(fwdFinal, StatementProperty::Final));
    QCOMPARE(static_cast<ClassStatement *>(derivedFinal.get())->baseClasses, QStringList{"PlainBase"});
    QVERIFY(!hasProp(base, StatementProperty::Final));
    QVERIFY(!hasProp(derived, StatementProperty::Final));

    PStatement mergeV = findStatement(model.childrenStatements(), "MergeV");
    QVERIFY(mergeV);
    QCOMPARE(model.childrenStatements(mergeV).values("a").size(), 1);
    checkVirtual(mergeV, "a", true, true);

    PStatement mergeDef = findStatement(model.childrenStatements(), "MergeDef");
    QVERIFY(mergeDef);
    PStatement mf = member(mergeDef, "f");
    PStatement mg = member(mergeDef, "g");
    QVERIFY(mf && mg);
    QCOMPARE(model.childrenStatements(mergeDef).values("f").size(), 1);
    auto fnKind = [](const PStatement &st) {
        return std::dynamic_pointer_cast<FunctionStatement>(st)->definitionKind;
    };
    QCOMPARE(fnKind(mf), DeclaratorDefinitionKind::Defaulted);
    QCOMPARE(fnKind(mg), DeclaratorDefinitionKind::Deleted);

    PStatement delVirtDerived = findStatement(model.childrenStatements(), "DelVirtDerived");
    QVERIFY(delVirtDerived);
    PStatement delV = member(delVirtDerived, "v");
    QVERIFY(delV);
    QCOMPARE(fnKind(delV), DeclaratorDefinitionKind::Deleted);
    QVERIFY(hasProp(delV, StatementProperty::Virtual));
    QVERIFY(hasProp(delV, StatementProperty::Override));

    PStatement mergeDelFwd = findStatement(model.childrenStatements(), "MergeDelFwd");
    QVERIFY(mergeDelFwd);
    PStatement mh = member(mergeDelFwd, "h");
    PStatement mh2 = member(mergeDelFwd, "h2");
    QVERIFY(mh && mh2);
    QCOMPARE(fnKind(mh), DeclaratorDefinitionKind::Deleted);
    QCOMPARE(fnKind(mh2), DeclaratorDefinitionKind::Defaulted);
}
