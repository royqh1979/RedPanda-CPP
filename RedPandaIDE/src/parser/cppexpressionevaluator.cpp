#include <optional>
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
#include "cppexpressionevaluator.h"
#include "preprocessedtoken.h"

#include "cppdeclarationparser.h"
#include <qsynedit/cppidentifier.h>

namespace {
PStatement findInMap(const StatementMap &statements, const QString &name)
{
    const auto range = statements.equal_range(name);
    for (auto it = range.first; it != range.second; ++it) {
        if (it.value())
            return it.value();
    }
    return nullptr;
}

bool isFunction(const PStatement &statement)
{
    if (!statement)
        return false;
    switch (statement->kind) {
    case StatementKind::Function:
    case StatementKind::OverloadedOperator:
    case StatementKind::LiteralOperator:
        return true;
    default:
        return false;
    }
}

PStatement findFunctionInMap(const StatementMap &statements, const QString &name)
{
    const auto range = statements.equal_range(name);
    for (auto it = range.first; it != range.second; ++it) {
        const PStatement &statement = it.value();
        PStatement target = statement;
        if (statement && statement->kind == StatementKind::InlineAlias)
            target = static_cast<InlineAliasStatement *>(statement.get())->target.lock();
        if (isFunction(target))
            return statement;
    }
    return {};
}

TypeInfo primitiveType(const QString &name)
{
    TypeInfo result;
    result.qualifiedName = name;
    return result;
}

void appendExpressionToken(QString &target, const QString &text)
{
    if (!target.isEmpty() && !text.isEmpty()
            && isCppIdPartChar(target.back())
            && isCppIdPartChar(text.front()))
        target += ' ';
    target += text;
}

bool hasPointer(const TypeInfo &type)
{
    for (const TypeDerivation &derivation : type.derivations) {
        if (derivation.kind == TypeDerivationKind::Pointer)
            return true;
    }
    return false;
}

bool isArithmeticType(const TypeInfo &type)
{
    return arithmeticCategory(type) != ArithmeticCategory::None;
}

TypeInfo integerLiteralType(const QString &literal)
{
    QString suffix;
    for (int i = literal.count() - 1; i >= 0 && literal[i].isLetter(); --i)
        suffix.prepend(literal[i].toLower());
    if (suffix == "ull" || suffix == "llu")
        return primitiveType("unsigned long long");
    if (suffix == "ll")
        return primitiveType("long long");
    if (suffix == "ul" || suffix == "lu")
        return primitiveType("unsigned long");
    if (suffix == "l")
        return primitiveType("long");
    if (suffix == "u")
        return primitiveType("unsigned int");
    return primitiveType("int");
}

TypeInfo floatingLiteralType(const QString &literal)
{
    if (literal.endsWith('f') || literal.endsWith('F'))
        return primitiveType("float");
    if (literal.endsWith('l') || literal.endsWith('L'))
        return primitiveType("long double");
    return primitiveType("double");
}

void recordIdentifierTrace(CppTypeResolver::EvaluationContext *evaluation,
                           int tokenIndex, EvalResult &result)
{
    if (!evaluation || !evaluation->identifierTrace)
        return;
    result.statementTokenIndex = tokenIndex;
    evaluation->identifierTrace->append({tokenIndex, result.statement});
}

void updateInvocationTrace(CppTypeResolver::EvaluationContext *evaluation,
                           const EvalResult &result)
{
    if (!evaluation || !evaluation->identifierTrace || result.statementTokenIndex < 0
            || !result.invocation.statement) {
        return;
    }
    for (ExpressionEvalTraceEntry &entry : *evaluation->identifierTrace) {
        if (entry.tokenIndex == result.statementTokenIndex)
            entry.statement = result.invocation.statement;
    }
}
}

CppExpressionEvaluator::CppExpressionEvaluator(StatementModel &model,
                                               const CppTypeResolver &resolver,
                                               const TypeOperationRegistry &operations,
                                               const PTemplateBindingFrame &bindings)
    : mModel(model), mResolver(resolver), mOperations(operations), mBindings(bindings)
{
}

EvalResult CppExpressionEvaluator::evaluate(
        const CppTokenizer &tokenizer, const PStatement &context,
        CppTypeResolver::EvaluationContext *evaluation, ExpressionEvalTrace *trace) const
{
    return evaluate(tokenizer, {0, tokenizer.tokenCount()}, context, evaluation, trace);
}

EvalResult CppExpressionEvaluator::evaluate(
        const CppTokenizer &tokenizer, const TokenRange &range, const PStatement &context,
        CppTypeResolver::EvaluationContext *evaluation, ExpressionEvalTrace *trace) const
{
    return evaluate(tokenizer.tokens(), range, context, evaluation, trace);
}

EvalResult CppExpressionEvaluator::evaluate(
        const CppTokenizer::TokenList &tokens, const TokenRange &range, const PStatement &context,
        CppTypeResolver::EvaluationContext *evaluation, ExpressionEvalTrace *trace) const
{
    if (!range.isValid() || range.end > tokens.count())
        return {};
    std::optional<CppTypeResolver::EvaluationContext> localEvaluation;
    if (!evaluation) {
        localEvaluation.emplace();
        evaluation = &*localEvaluation;
    }
    evaluation->identifierTrace = trace;
    int index = range.start;
    int end = range.end;
    EvalResult result = evaluateBinary(tokens, index, end, context, 1, evaluation);
    return index == end && (result.isValid() || result.statement)
            ? result : EvalResult();
}

EvalResult CppExpressionEvaluator::evaluateBinary(
        const TokenList &tokens, int &index, int end, const PStatement &context,
        int minimumPrecedence, CppTypeResolver::EvaluationContext *evaluation) const
{
    EvalResult left = evaluateUnary(tokens, index, end, context, evaluation);
    while (index < end && left.isValid()) {
        QString operatorName = tokens[index].text;
        int precedence = binaryPrecedence(operatorName);
        if (precedence < minimumPrecedence)
            break;
        ++index;
        if (operatorName == "?") {
            EvalResult whenTrue = evaluateBinary(tokens, index, end, context, 1, evaluation);
            if (!whenTrue.isValid() || index >= end || tokens[index].text != ":")
                return {};
            ++index;
            EvalResult whenFalse = evaluateBinary(tokens, index, end, context, precedence, evaluation);
            if (!whenFalse.isValid())
                return {};
            left = applyBinary(left, whenFalse, operatorName, context, evaluation);
            if (isArithmeticType(whenTrue.type) && isArithmeticType(whenFalse.type)) {
                left.type = usualArithmeticType(whenTrue.type, whenFalse.type);
                left.instance = {};
            }
            continue;
        }
        EvalResult right = evaluateBinary(tokens, index, end, context,
                                          precedence + (isRightAssociative(operatorName) ? 0 : 1),
                                          evaluation);
        if (!right.isValid())
            return {};
        left = applyBinary(left, right, operatorName, context, evaluation);
    }
    return left;
}

EvalResult CppExpressionEvaluator::evaluateUnary(
        const TokenList &tokens, int &index, int end, const PStatement &context,
        CppTypeResolver::EvaluationContext *evaluation) const
{
    if (index >= end)
        return {};
    QString unaryOperator = tokens[index].text;
    if (unaryOperator == "const" || unaryOperator == "volatile") {
        ++index;
        EvalResult result = evaluateUnary(tokens, index, end, context, evaluation);
        if (result.kind == EvalStatementKind::Type) {
            result.type.qualifiers.setFlag(unaryOperator == "const"
                                           ? TypeQualifier::Const : TypeQualifier::Volatile);
            result.instance.type = result.type;
        }
        return result;
    }
    if (unaryOperator == "noexcept") {
        int start = index;
        ++index;
        if (index >= end || tokens[index].text != "(")
            return {};
        int close = tokens[index].matchingBracketIndex;
        if (close <= index || close >= end)
            return {};
        QString expression;
        for (int i = start; i <= close; ++i)
            appendExpressionToken(expression, tokens[i].text);
        ConstraintSatisfaction result = mResolver.evaluateNoexceptExpression(
                    expression, context, mBindings, evaluation);
        if (result == ConstraintSatisfaction::Unknown)
            return {};
        index = close + 1;
        EvalResult evaluated;
        evaluated.type = primitiveType("bool");
        evaluated.kind = EvalStatementKind::Literal;
        return evaluated;
    }
    static const QSet<QString> sizeOperators{"sizeof", "alignof", "__alignof", "__alignof__"};
    if (sizeOperators.contains(unaryOperator)) {
        ++index;
        if (index < end && tokens[index].text == "(") {
            int close = tokens[index].matchingBracketIndex;
            int typeIndex = index + 1;
            EvalResult type = evaluateBinary(tokens, typeIndex, end, context, 1, evaluation);
            if (close > index && type.isValid() && type.kind == EvalStatementKind::Type
                    && typeIndex == close) {
                index = close + 1;
                EvalResult result;
                result.type = primitiveType("std::size_t");
                result.kind = EvalStatementKind::Variable;
                return result;
            }
        }
        EvalResult result = evaluateUnary(tokens, index, end, context, evaluation);
        if (!result.isValid())
            return result;
        result.type = primitiveType("std::size_t");
        result.instance = {};
        result.kind = EvalStatementKind::Variable;
        return result;
    }
    if (unaryOperator == "new" || unaryOperator == "delete") {
        ++index;
        EvalResult result = evaluateUnary(tokens, index, end, context, evaluation);
        if (!result.isValid())
            return result;
        if (unaryOperator == "new") {
            result.type.derivations.prepend(TypeDerivation::pointer());
            result.instance.type = result.type;
            result.kind = EvalStatementKind::Variable;
        } else if (unaryOperator == "delete") {
            result.type = primitiveType("void");
            result.instance = {};
        }
        result.kind = EvalStatementKind::Variable;
        return result;
    }
    if (unaryOperator == "static_cast" || unaryOperator == "const_cast"
            || unaryOperator == "reinterpret_cast" || unaryOperator == "dynamic_cast") {
        ++index;
        QVector<TemplateArgument> templateArguments;
        if (!readTemplateArguments(tokens, index, end, templateArguments)
                || templateArguments.count() != 1
                || templateArguments.first().kind != TemplateArgumentKind::Type
                || !templateArguments.first().type) {
            return {};
        }
        if (index >= end || tokens[index].text != "(")
            return {};
        ++index;
        EvalResult result = evaluateBinary(tokens, index, end, context, 1, evaluation);
        if (!result.isValid() || index >= end || tokens[index].text != ")")
            return {};
        ++index;
        result.type = mResolver.resolve(*templateArguments.first().type, {}, context, evaluation);
        result.instance = mResolver.resolveInstance(result.type, {}, context, evaluation);
        result.kind = EvalStatementKind::Variable;
        return evaluatePostfixTail(result, tokens, index, end, context, evaluation);
    }
    if (unaryOperator == "(") {
        int close = tokens[index].matchingBracketIndex;
        if (close > index && close < end) {
            int typeIndex = index + 1;
            EvalResult type = evaluateBinary(tokens, typeIndex, end, context, 1, evaluation);
            if (type.isValid() && type.kind == EvalStatementKind::Type && typeIndex == close) {
                index = close + 1;
                EvalResult result = evaluateUnary(tokens, index, end, context, evaluation);
                if (result.isValid()) {
                    result.type = type.type;
                    result.instance = mResolver.resolveInstance(result.type, {}, {}, evaluation);
                    result.kind = EvalStatementKind::Variable;
                    return evaluatePostfixTail(result, tokens, index, end, context, evaluation);
                }
            }
        }
    }
    static const QSet<QString> unaryOperators{"*", "&", "++", "--", "+", "-", "!", "~"};
    if (unaryOperators.contains(unaryOperator)) {
        ++index;
        EvalResult result = evaluateUnary(tokens, index, end, context, evaluation);
        if (!result.isValid())
            return result;
        if (unaryOperator == "*") {
            result = dereference(result, evaluation);
        } else if (unaryOperator == "&") {
            result.type = addressOf(result.type, evaluation);
            result.instance.type = result.type;
        } else if (unaryOperator == "++" || unaryOperator == "--") {
            result = applyIncrement(result, "operator" + unaryOperator, evaluation);
        } else {
            MemberEvalResult overloaded = mResolver.invokeResult(
                        memberReceiver(result, false, evaluation), "operator" + unaryOperator,
                        evaluation);
            if (!overloaded.type.qualifiedName.isEmpty()) {
                result.statement = overloaded.statement;
                result.type = overloaded.type;
                result.instance = overloaded.instance;
            } else if (unaryOperator == "!") {
                result.type = primitiveType("bool");
                result.instance = {};
            } else {
                result.type = removeReferences(result.type);
                result.instance.type = result.type;
            }
        }
        return result;
    }
    return evaluatePostfix(tokens, index, end, context, evaluation);
}

EvalResult CppExpressionEvaluator::evaluatePostfix(
        const TokenList &tokens, int &index, int end, const PStatement &context,
        CppTypeResolver::EvaluationContext *evaluation) const
{
    return evaluatePostfixTail(evaluatePrimary(tokens, index, end, context, evaluation),
                               tokens, index, end, context, evaluation);
}

EvalResult CppExpressionEvaluator::evaluatePostfixTail(
        EvalResult result, const TokenList &tokens, int &index, int end, const PStatement &context,
        CppTypeResolver::EvaluationContext *evaluation) const
{
    while (index < end
           && (result.isValid()
               || (result.statement && tokens[index].text == "<"))) {
        const QString operation = tokens[index].text;
        if (operation == "<") {
            int start = index;
            QVector<TemplateArgument> arguments;
            if (readTemplateArguments(tokens, index, end, arguments)) {
                if (result.kind == EvalStatementKind::Function) {
                    result.explicitTemplateArguments = arguments;
                    continue;
                }
                TypeInfo explicitResult = mOperations.explicitTemplateResult(result, arguments,
                                                                             evaluation);
                if (!explicitResult.qualifiedName.isEmpty()) {
                    bool typeResult = result.kind == EvalStatementKind::Type;
                    result.type = explicitResult;
                    result.instance = mResolver.resolveInstance(explicitResult, {}, {}, evaluation);
                    result.statement = result.instance.declaration;
                    result.kind = typeResult ? EvalStatementKind::Type : EvalStatementKind::Variable;
                    continue;
                }
                if (result.kind == EvalStatementKind::Type && result.statement) {
                    result.type = {};
                    result.instance = {};
                    continue;
                }
            }
            index = start;
        }
        if (result.kind == EvalStatementKind::Type
                && (operation == "const" || operation == "volatile")) {
            result.type.qualifiers.setFlag(operation == "const"
                                           ? TypeQualifier::Const : TypeQualifier::Volatile);
            result.instance.type = result.type;
            ++index;
            continue;
        }
        if (result.kind == EvalStatementKind::Type
                && (operation == "*" || operation == "&" || operation == "&&")) {
            if (operation == "*")
                result.type.derivations.append(TypeDerivation::pointer());
            else if (operation == "&")
                result.type.derivations.append(TypeDerivation::lvalueReference());
            else
                result.type.derivations.append(TypeDerivation::rvalueReference());
            result.instance.type = result.type;
            ++index;
            continue;
        }
        if (operation == "::") {
            if (result.kind != EvalStatementKind::Type && result.kind != EvalStatementKind::Namespace)
                return {};
            ++index;
            if (index >= end)
                return {};
            PStatement scope = result.type.declaration.lock();
            if (!scope)
                scope = mResolver.findStatement(result.type.qualifiedName);
            int memberIndex = index;
            QString memberName = tokens[index++].text;
            PStatement member;
            if (index < end && tokens[index].text == "(")
                member = findDirectFunction(scope, memberName);
            if (!member)
                member = findDirectStatement(scope, memberName);
            if (!member)
                return {};
            result = createResult(member, evaluation);
            recordIdentifierTrace(evaluation, memberIndex, result);
            continue;
        }
        if (operation == "." || operation == "->") {
            bool arrow = operation == "->";
            ++index;
            ClassInstance receiver = memberReceiver(result, arrow, evaluation);
            if (index >= end) {
                if (receiver.type.qualifiedName.isEmpty())
                    return {};
                result.type = receiver.type;
                result.instance = receiver;
                result.statement.reset();
                result.kind = EvalStatementKind::Variable;
                continue;
            }
            int memberIndex = index;
            QString memberName = tokens[index++].text;
            QVector<TemplateArgument> explicitArguments;
            if (index < end && tokens[index].text == "<") {
                int templateStart = index;
                if (!readTemplateArguments(tokens, index, end, explicitArguments)
                        || index >= end || tokens[index].text != "(") {
                    index = templateStart;
                    explicitArguments.clear();
                }
            }
            bool call = index < end && tokens[index].text == "(";
            QVector<TypeInfo> arguments;
            bool argumentsValid = !call || evaluateArguments(tokens, index, end, context, arguments, evaluation);
            if (!argumentsValid)
                return {};
            MemberEvalResult member;
            if (evaluation->expressionMode == ExpressionEvaluationMode::StatementIdentity
                    && !call && index == end) {
                member.statement = mResolver.memberStatement(receiver, memberName, evaluation);
            } else if (call) {
                member = mResolver.invokeMember(receiver, memberName, arguments, explicitArguments,
                                                evaluation);
                if (explicitArguments.isEmpty() && member.type.qualifiedName.isEmpty()) {
                    MemberEvalResult field = mResolver.memberAccess(receiver, memberName, evaluation);
                    if (functionCallDerivationIndex(field.type) >= 0) {
                        TypeInfo calledType = mOperations.invokeResult(
                                    field.type, arguments, evaluation, &member.invocation);
                        if (!calledType.qualifiedName.isEmpty()) {
                            member.statement = field.statement;
                            member.type = calledType;
                            member.invocation.statement = field.statement;
                            member.instance = mResolver.resolveInstance(
                                        calledType, {}, {}, evaluation);
                        }
                    }
                }
            } else {
                member = mResolver.memberAccess(receiver, memberName, evaluation);
            }
            result.statement = member.statement;
            result.type = member.type;
            result.instance = member.instance;
            result.invocation = member.invocation;
            result.kind = !call && isFunction(result.statement)
                    ? EvalStatementKind::Function : EvalStatementKind::Variable;
            if (result.kind == EvalStatementKind::Function)
                result.baseStatement = result.statement;
            recordIdentifierTrace(evaluation, memberIndex, result);
            continue;
        }
        if (operation == "[") {
            index = skipBalanced(tokens, index, end);
            if (result.kind == EvalStatementKind::Type) {
                result.type.derivations.append(TypeDerivation::array("[]"));
                result.instance.type = result.type;
            } else {
                result.type = removeReferences(result.type);
                result.instance.type = removeReferences(result.instance.type);
                if (!result.type.derivations.isEmpty()
                        && (result.type.derivations.first().kind == TypeDerivationKind::Array
                            || result.type.derivations.first().kind == TypeDerivationKind::Pointer)) {
                    result.type.derivations.removeFirst();
                    result.type.derivations.prepend(TypeDerivation::lvalueReference());
                    result.instance.type = result.type;
                } else {
                    MemberEvalResult element = mResolver.invokeResult(
                                memberReceiver(result, false, evaluation), "operator[]", evaluation);
                    result.statement = element.statement;
                    result.type = element.type;
                    result.instance = element.instance;
                }
                result.kind = EvalStatementKind::Variable;
            }
            continue;
        }
        if (operation == "(") {
            if (result.kind == EvalStatementKind::Type) {
                QVector<TypeInfo> arguments;
                if (!evaluateArguments(tokens, index, end, context, arguments, evaluation))
                    return {};
                PStatement classStatement = result.type.declaration.lock();
                PStatement constructor;
                if (classStatement && classStatement->kind == StatementKind::Class) {
                    const StatementMap &children =
                            static_cast<ScopeStatement *>(classStatement.get())->children;
                    const auto range = children.equal_range(classStatement->command);
                    for (auto it = range.first; it != range.second; ++it) {
                        const PStatement &candidate = it.value();
                        if (candidate && candidate->kind == StatementKind::Constructor) {
                            constructor = candidate;
                            break;
                        }
                    }
                }
                if (constructor) {
                    const TypeInfo constructedType = result.type;
                    TypeInfo selected = mResolver.invokeFunction(
                                constructor, arguments, {}, evaluation, nullptr, mBindings,
                                &result.invocation);
                    if (selected.qualifiedName.isEmpty())
                        return {};
                    result.type = constructedType;
                } else {
                    if (!arguments.isEmpty())
                        return {};
                    result.instance = mResolver.resolveInstance(result.type, {}, {}, evaluation);
                }
            } else if (result.kind == EvalStatementKind::Function) {
                QVector<TypeInfo> arguments;
                if (!evaluateArguments(tokens, index, end, context, arguments, evaluation))
                    return {};
                ClassInstance called;
                result.type = mResolver.invokeFunction(result.baseStatement, arguments,
                                                       result.explicitTemplateArguments, evaluation,
                                                       &called, mBindings, &result.invocation);
                result.instance = called;
                updateInvocationTrace(evaluation, result);
            } else {
                const PStatement calleeStatement = result.statement
                        ? result.statement : result.baseStatement;
                const bool functionPointerCall = functionCallDerivationIndex(result.type) >= 0;
                QVector<TypeInfo> arguments;
                if (!evaluateArguments(tokens, index, end, context, arguments, evaluation))
                    return {};
                result.type = mOperations.invokeResult(result.type, arguments, evaluation,
                                                       &result.invocation);
                if (functionPointerCall && !result.invocation.statement
                        && !result.type.qualifiedName.isEmpty()) {
                    result.invocation.statement = calleeStatement;
                }
                result.instance = mResolver.resolveInstance(result.type, {}, {}, evaluation);
            }
            result.kind = EvalStatementKind::Variable;
            result.type.valueCategory = !result.type.derivations.isEmpty()
                    && result.type.derivations.first().kind == TypeDerivationKind::LvalueReference
                    ? ReferenceQualifier::Lvalue : ReferenceQualifier::Rvalue;
            continue;
        }
        if (operation == "{") {
            if (result.kind != EvalStatementKind::Type)
                return {};
            index = skipBalanced(tokens, index, end);
            result.kind = EvalStatementKind::Variable;
            continue;
        }
        if (operation == "++" || operation == "--") {
            ++index;
            result = applyIncrement(result, "operator" + operation, evaluation);
            continue;
        }
        break;
    }
    return result;
}

EvalResult CppExpressionEvaluator::evaluatePrimary(
        const TokenList &tokens, int &index, int end, const PStatement &context,
        CppTypeResolver::EvaluationContext *evaluation) const
{
    if (index >= end)
        return {};
    const CppTokenizer::Token &initial = tokens[index++];
    if (initial.text == "[") {
        --index;
        return evaluateLambda(tokens, index, end, context, evaluation);
    }
    if (initial.text == "(") {
        EvalResult result = evaluateBinary(tokens, index, end, context, 1, evaluation);
        if (index >= end || tokens[index].text != ")")
            return {};
        ++index;
        return result;
    }
    if (initial.text == "::") {
        if (index >= end)
            return {};
        int memberIndex = index;
        EvalResult result = createResult(findDirectStatement({}, tokens[index++].text), evaluation);
        recordIdentifierTrace(evaluation, memberIndex, result);
        return result;
    }
    if (initial.text == "this") {
        PStatement enclosingClass = context;
        while (enclosingClass && enclosingClass->kind != StatementKind::Class)
            enclosingClass = enclosingClass->parentScope.lock();
        if (!enclosingClass)
            return {};
        EvalResult result = createResult(enclosingClass, evaluation);
        result.type.derivations.prepend(TypeDerivation::pointer());
        result.instance.type = result.type;
        result.kind = EvalStatementKind::Variable;
        return result;
    }

    static const QSet<QString> builtinTypes{
        "auto", "void", "bool", "char", "wchar_t", "char8_t", "char16_t", "char32_t",
        "short", "int", "long", "signed", "unsigned", "float", "double", "_Complex"
    };
    if (builtinTypes.contains(initial.text)) {
        EvalResult result;
        result.type = primitiveType(initial.text);
        result.kind = EvalStatementKind::Type;
        return result;
    }

    EvalResult result;
    switch (initial.kind) {
    case CppTokenizer::TokenKind::IntegerLiteral:
        result.type = integerLiteralType(initial.text);
        result.kind = EvalStatementKind::Literal;
        break;
    case CppTokenizer::TokenKind::FloatingLiteral:
        result.type = floatingLiteralType(initial.text);
        result.kind = EvalStatementKind::Literal;
        break;
    case CppTokenizer::TokenKind::StringLiteral:
        result.type = primitiveType("char");
        result.type.derivations.append(TypeDerivation::pointer());
        result.kind = EvalStatementKind::Literal;
        break;
    case CppTokenizer::TokenKind::CharacterLiteral:
        result.type = primitiveType("char");
        result.kind = EvalStatementKind::Literal;
        break;
    case CppTokenizer::TokenKind::Identifier:
        if (initial.text == "true" || initial.text == "false") {
            result.type = primitiveType("bool");
            result.kind = EvalStatementKind::Literal;
        } else if (initial.text == "nullptr") {
            result.type = primitiveType("std::nullptr_t");
            result.kind = EvalStatementKind::Literal;
        } else {
            PStatement statement;
            if (index < end && tokens[index].text == "(")
                statement = findVisibleFunction(initial.text, context);
            if (!statement)
                statement = findVisibleStatement(initial.text, context);
            result = createResult(statement, evaluation);
            recordIdentifierTrace(evaluation, index - 1, result);
        }
        break;
    default:
        break;
    }
    if (result.kind == EvalStatementKind::Literal)
        result.type.valueCategory = ReferenceQualifier::Rvalue;
    else if (result.kind == EvalStatementKind::Variable)
        result.type.valueCategory = ReferenceQualifier::Lvalue;
    return result;
}

EvalResult CppExpressionEvaluator::evaluateLambda(
        const TokenList &tokens, int &index, int end, const PStatement &context,
        CppTypeResolver::EvaluationContext *evaluation) const
{
    Q_UNUSED(evaluation);
    if (index >= end || tokens[index].text != "[")
        return {};
    const CppTokenizer::Token &startToken = tokens[index];
    int captureEnd = startToken.matchingBracketIndex;
    if (captureEnd <= index || captureEnd >= end)
        return {};
    index = captureEnd + 1;

    QString fileName = startToken.fileName;
    if (fileName.isEmpty() && context)
        fileName = statementDeclarationForNavigation(context, QString()).fileName;
    PStatement existing;
    for (const PStatement &statement : mModel.childrenStatements(context)) {
        if (statement && statement->kind == StatementKind::Lambda
                && statementHasDefinition(statement)
                && (fileName.isEmpty() || statement->definition.fileName == fileName)
                && statement->definition.range.start == startToken.position) {
            existing = statement;
            break;
        }
    }

    while (index < end && tokens[index].text != "{") {
        if (tokens[index].matchingBracketIndex > index)
            index = tokens[index].matchingBracketIndex + 1;
        else
            ++index;
    }
    if (index < end) {
        int bodyEnd = tokens[index].matchingBracketIndex;
        index = bodyEnd > index && bodyEnd < end ? bodyEnd + 1 : end;
    }
    if (!existing)
        return {};

    EvalResult result;
    result.type.qualifiedName = existing->fullName;
    result.type.declaration = existing;
    result.baseStatement = existing;
    result.kind = EvalStatementKind::Variable;
    return result;
}

TypeInfo CppExpressionEvaluator::parseTypeText(const QString &text) const
{
    CppTokenizer tokenizer;
    tokenizer.tokenize({text});
    QVector<PreprocessedToken> tokenViews = toTokenList(tokenizer.tokens());
    TokenCursor cursor(tokenViews);
    CppDeclarationParser parser(cursor);
    DeclSpecifierInfo specifiers;
    if (!parser.parseDeclSpecifierSeq(specifiers))
        return {};
    DeclaratorInfo declarator;
    if (!parser.parseDeclarator(declarator))
        return {};
    TypeInfo result = specifiers.type;
    result.derivations += declarator.derivations;
    return result;
}

EvalResult CppExpressionEvaluator::createResult(
        const PStatement &statement, CppTypeResolver::EvaluationContext *evaluation) const
{
    if (!statement)
        return {};
    EvalResult result;
    result.baseStatement = statement;
    result.statement = statement;
    switch (statement->kind) {
    case StatementKind::Namespace:
        result.type.qualifiedName = statement->fullName;
        result.type.declaration = statement;
        result.kind = EvalStatementKind::Namespace;
        break;
    case StatementKind::NamespaceAlias:
        result.type = static_cast<const Statement *>(statement.get())->typeInfo;
        result.type.declaration = mResolver.findStatement(result.type.qualifiedName);
        result.kind = EvalStatementKind::Namespace;
        break;
    case StatementKind::InlineAlias:
        return createResult(static_cast<InlineAliasStatement *>(statement.get())->target.lock(),
                            evaluation);
    case StatementKind::Class:
    case StatementKind::EnumType:
    case StatementKind::EnumClassType:
        result.type.qualifiedName = statement->fullName;
        result.type.declaration = statement;
        result.kind = EvalStatementKind::Type;
        break;
    case StatementKind::Typedef:
    case StatementKind::Alias:
        if (statement->kind == StatementKind::Alias) {
            const Statement &alias = *static_cast<const Statement *>(statement.get());
            if (!alias.value.isEmpty()) {
                PStatement target = mResolver.findStatement(alias.value, statement->parentScope.lock());
                if (target && isFunction(target)) {
                    EvalResult aliased = createResult(target, evaluation);
                    aliased.baseStatement = statement;
                    return aliased;
                }
            }
        }
        result.type.qualifiedName = statement->fullName;
        result.type.declaration = statement;
        result.instance = mResolver.resolveInstance(result.type, {}, statement->parentScope.lock(),
                                                    evaluation);
        result.type = result.instance.type;
        result.kind = EvalStatementKind::Type;
        break;
    case StatementKind::Constructor: {
        PStatement parent = statement->parentScope.lock();
        if (!parent)
            return {};
        EvalResult parentResult = createResult(parent, evaluation);
        parentResult.baseStatement = statement;
        parentResult.statement = statement;
        return parentResult;
    }
    case StatementKind::Function:
    case StatementKind::OverloadedOperator:
    case StatementKind::LiteralOperator:
        result.type = static_cast<const Statement *>(statement.get())->typeInfo;
        result.kind = EvalStatementKind::Function;
        break;
    case StatementKind::Lambda:
        result.type.qualifiedName = statement->fullName;
        result.type.declaration = statement;
        result.kind = EvalStatementKind::Variable;
        break;
    case StatementKind::Variable:
    case StatementKind::GlobalVariable:
    case StatementKind::LocalVariable:
    case StatementKind::Parameter:
    case StatementKind::Enum:
        result.instance = mResolver.resolveInstance(static_cast<const Statement *>(statement.get())->typeInfo, {},
                                                    statement->parentScope.lock(), evaluation);
        result.type = result.instance.type;
        result.kind = EvalStatementKind::Variable;
        break;
    case StatementKind::Label:
        result.kind = EvalStatementKind::Label;
        break;
    case StatementKind::Preprocessor:
        result.kind = EvalStatementKind::Preprocessor;
        break;
    default:
        return {};
    }
    if (result.kind == EvalStatementKind::Variable)
        result.type.valueCategory = ReferenceQualifier::Lvalue;
    return result;
}

bool CppExpressionEvaluator::readTemplateArguments(
        const TokenList &tokens, int &index, int end, QVector<TemplateArgument> &arguments) const
{
    if (index >= end || tokens[index].text != "<")
        return false;
    int currentIndex = index + 1;
    int level = 1;
    QString expression;
    auto finishArgument = [&]() {
        QString text = expression.trimmed();
        if (text.isEmpty())
            return false;
        TypeInfo type = parseTypeText(text);
        if (!type.qualifiedName.isEmpty()) {
            TemplateArgument argument = TemplateArgument::fromType(type);
            argument.constantExpression = text;
            arguments.append(argument);
        } else {
            arguments.append(TemplateArgument::fromConstant(text));
        }
        expression.clear();
        return true;
    };
    while (currentIndex < end) {
        const QString &text = tokens[currentIndex].text;
        if (tokens[currentIndex].matchingBracketIndex > currentIndex && text != "<") {
            int close = tokens[currentIndex].matchingBracketIndex;
            for (; currentIndex <= close && currentIndex < end; ++currentIndex)
                appendExpressionToken(expression, tokens[currentIndex].text);
            continue;
        }
        if (text == "<") {
            ++level;
            appendExpressionToken(expression, text);
            ++currentIndex;
            continue;
        }
        if (text == ">" || text == ">>") {
            int closingCount = text.length();
            ++currentIndex;
            while (closingCount-- > 0) {
                --level;
                if (level == 0) {
                    if (arguments.isEmpty() && expression.trimmed().isEmpty()) {
                        index = currentIndex;
                        return true;
                    }
                    if (!finishArgument())
                        return false;
                    index = currentIndex;
                    return true;
                }
                appendExpressionToken(expression, ">");
            }
            continue;
        }
        if (text == "," && level == 1) {
            if (!finishArgument())
                return false;
            ++currentIndex;
            continue;
        }
        appendExpressionToken(expression, text);
        ++currentIndex;
    }
    return false;
}

bool CppExpressionEvaluator::evaluateArgumentList(
        const CppTokenizer &tokenizer, const PStatement &context, QVector<TypeInfo> &arguments,
        CppTypeResolver::EvaluationContext *evaluationContext) const
{
    std::optional<CppTypeResolver::EvaluationContext> localEvaluation;
    if (!evaluationContext)
        localEvaluation.emplace();
    CppTypeResolver::EvaluationContext &evaluation = evaluationContext
            ? *evaluationContext : *localEvaluation;
    arguments.clear();
    int index = 0;
    const bool result = evaluateArguments(tokenizer.tokens(), index, tokenizer.tokenCount(),
                                          context, arguments, &evaluation)
            && index == tokenizer.tokenCount();
    if (!result)
        arguments.clear();
    return result;
}

bool CppExpressionEvaluator::evaluateArguments(
        const TokenList &tokens, int &index, int end, const PStatement &context,
        QVector<TypeInfo> &arguments, CppTypeResolver::EvaluationContext *evaluation) const
{
    if (index >= end || tokens[index].text != "(")
        return false;
    ++index;
    if (index < end && tokens[index].text == ")") {
        ++index;
        return true;
    }
    while (index < end) {
        if (tokens[index].text == "{" && tokens[index].matchingBracketIndex == index + 1) {
            index += 2;
            arguments.append(TypeInfo{});
        } else {
            EvalResult argument = evaluateBinary(tokens, index, end, context, 2, evaluation);
            if (!argument.isValid())
                return false;
            if (argument.kind == EvalStatementKind::Function) {
                PStatement fnStmt = argument.statement ? argument.statement : argument.baseStatement;
                if (isFunctionStatement(fnStmt)) {
                    const auto *fn = static_cast<const FunctionStatement *>(fnStmt.get());
                    QVector<TypeDerivation> derivations;
                    derivations.append(TypeDerivation::pointer());
                    derivations.append(TypeDerivation::function(fn->parameters));
                    derivations += argument.type.derivations;
                    argument.type.derivations = derivations;
                }
            }
            arguments.append(argument.type);
        }
        if (index < end && tokens[index].text == ",") {
            ++index;
            continue;
        }
        if (index < end && tokens[index].text == ")") {
            ++index;
            return true;
        }
        return false;
    }
    return false;
}

EvalResult CppExpressionEvaluator::applyBinary(
        const EvalResult &left, const EvalResult &right, const QString &operatorName,
        const PStatement &context, CppTypeResolver::EvaluationContext *evaluation) const
{
    EvalResult result = left;
    MemberEvalResult overloaded = mResolver.invokeMember(
                memberReceiver(left, false, evaluation), "operator" + operatorName, {right.type},
                evaluation);
    if (!overloaded.type.qualifiedName.isEmpty()) {
        result.statement = overloaded.statement;
        result.type = overloaded.type;
        result.instance = overloaded.instance;
        result.kind = EvalStatementKind::Variable;
        return result;
    }
    if (left.type.declaration.lock() || right.type.declaration.lock()) {
        overloaded = mResolver.invokeNonMember(
                    "operator" + operatorName, context, {left.type, right.type},
                    evaluation, mBindings);
        if (!overloaded.type.qualifiedName.isEmpty()) {
            result.statement = overloaded.statement;
            result.type = overloaded.type;
            result.instance = overloaded.instance;
            result.invocation = overloaded.invocation;
            result.kind = EvalStatementKind::Variable;
            return result;
        }
    }
    if (operatorName == "|") {
        TypeInfo piped = mOperations.pipeResult(left.type, right.type, evaluation);
        if (!piped.qualifiedName.isEmpty()) {
            result.type = piped;
            result.instance = mResolver.resolveInstance(piped, {}, {}, evaluation);
            result.kind = EvalStatementKind::Variable;
            return result;
        }
    }
    if (operatorName == "," || operatorName == "?") {
        result = right;
        result.baseStatement = left.baseStatement;
        return result;
    }
    if (operatorName == ".*" || operatorName == "->*") {
        result.type = removeReferences(right.type);
        if (!result.type.derivations.isEmpty()
                && result.type.derivations.first().kind == TypeDerivationKind::MemberPointer)
            result.type.derivations.removeFirst();
        else
            return {};
        result.instance = mResolver.resolveInstance(result.type, {}, {}, evaluation);
        result.kind = EvalStatementKind::Variable;
        return result;
    }
    static const QSet<QString> booleanOperators{
        "==", "!=", "<", "<=", ">", ">=", "<=>", "&&", "||"
    };
    if (booleanOperators.contains(operatorName)) {
        result.type = primitiveType("bool");
        result.instance = {};
        result.kind = EvalStatementKind::Literal;
        return result;
    }
    static const QSet<QString> arithmeticOperators{"+", "-", "*", "/", "%"};
    if (operatorName == "-" && hasPointer(left.type) && hasPointer(right.type)) {
        result.type = primitiveType("std::ptrdiff_t");
        result.instance = {};
    } else if (arithmeticOperators.contains(operatorName) && !hasPointer(left.type) && !hasPointer(right.type)) {
        result.type = usualArithmeticType(removeReferences(left.type), removeReferences(right.type));
        result.instance = {};
    } else if ((operatorName == "+" || operatorName == "-")
               && !hasPointer(left.type) && hasPointer(right.type)) {
        result.type = right.type;
        result.instance = right.instance;
    } else {
        result.type = removeReferences(left.type);
        result.instance.type = result.type;
    }
    result.kind = EvalStatementKind::Variable;
    return result;
}

PStatement CppExpressionEvaluator::findVisibleStatement(const QString &name,
                                                        const PStatement &context) const
{
    PStatement scope = context;
    while (scope) {
        if (PStatement result = findDirectStatement(scope, name))
            return result;
        static const QSet<QString> emptyUsingList;
        const QSet<QString> *usingList = isScopeStatement(scope)
                ? &static_cast<const ScopeStatement *>(scope.get())->usingList
                : &emptyUsingList;
        for (const QString &usingName : *usingList) {
            PStatement target = mResolver.findStatement(usingName, scope);
            if (target && (target->kind == StatementKind::Namespace
                           || isEnumDeclarationKind(target->kind))) {
                if (PStatement result = findDirectStatement(target, name))
                    return result;
            }
        }
        scope = scope->parentScope.lock();
    }
    if (PStatement result = findDirectStatement({}, name))
        return result;
    return mResolver.findStatement(name);
}

PStatement CppExpressionEvaluator::findVisibleFunction(const QString &name,
                                                       const PStatement &context) const
{
    PStatement scope = context;
    while (scope) {
        if (PStatement result = findDirectFunction(scope, name))
            return result;
        static const QSet<QString> emptyUsingList;
        const QSet<QString> *usingList = isScopeStatement(scope)
                ? &static_cast<const ScopeStatement *>(scope.get())->usingList
                : &emptyUsingList;
        for (const QString &usingName : *usingList) {
            PStatement target = mResolver.findStatement(usingName, scope);
            if (target && (target->kind == StatementKind::Namespace
                           || isEnumDeclarationKind(target->kind))) {
                if (PStatement result = findDirectFunction(target, name))
                    return result;
            }
        }
        scope = scope->parentScope.lock();
    }
    if (PStatement result = findDirectFunction({}, name))
        return result;
    PStatement result = mResolver.findStatement(name);
    return result && isFunction(result) ? result : PStatement();
}

PStatement CppExpressionEvaluator::findDirectStatement(const PStatement &scope,
                                                       const QString &name) const
{
    if (PStatement direct = findInMap(mModel.childrenStatements(scope), name))
        return direct;
    if (scope && scope->kind == StatementKind::Class) {
        for (const PStatement &member : mResolver.resolveMembersOfClass(scope, scope)) {
            if (member && member->command == name)
                return member;
        }
    }
    return nullptr;
}

PStatement CppExpressionEvaluator::findDirectFunction(const PStatement &scope,
                                                      const QString &name) const
{
    if (PStatement direct = findFunctionInMap(mModel.childrenStatements(scope), name))
        return direct;
    if (scope && scope->kind == StatementKind::Class) {
        for (const PStatement &member : mResolver.resolveMembersOfClass(scope, scope)) {
            if (member && member->command == name && isFunction(member))
                return member;
        }
    }
    return {};
}

ClassInstance CppExpressionEvaluator::memberReceiver(
        const EvalResult &result, bool arrow, CppTypeResolver::EvaluationContext *evaluation) const
{
    ClassInstance current = result.instance;
    current.type = removeReferences(result.type);
    if (!arrow) {
        if (!current.declaration)
            return mResolver.resolveInstance(current.type, {}, {}, evaluation);
        return current;
    }
    PTemplateBindingFrame operatorBindings;
    PStatement operatorContext;
    for (int depth = 0; depth < 8; ++depth) {
        if (!current.type.derivations.isEmpty()
                && current.type.derivations.first().kind == TypeDerivationKind::Pointer) {
            current.type.derivations.removeFirst();
            return mResolver.resolveInContext(current.type, operatorBindings, operatorContext, evaluation);
        }
        operatorBindings = current.bindings;
        MemberEvalResult member = mResolver.invokeMember(current, "operator->", {}, evaluation);
        if (member.type.qualifiedName.isEmpty())
            return {};
        operatorContext = member.statement ? member.statement->parentScope.lock() : PStatement();
        current = member.instance;
        current.type = removeReferences(member.type);
    }
    return {};
}

EvalResult CppExpressionEvaluator::dereference(
        EvalResult result, CppTypeResolver::EvaluationContext *evaluation) const
{
    result.type = removeReferences(result.type);
    result.instance.type = removeReferences(result.instance.type);
    if (!result.type.derivations.isEmpty()
            && result.type.derivations.first().kind == TypeDerivationKind::Pointer) {
        result.type.derivations.removeFirst();
        result.type.derivations.prepend(TypeDerivation::lvalueReference());
        result.instance.type = result.type;
        return result;
    }
    MemberEvalResult overloaded = mResolver.invokeResult(
                memberReceiver(result, false, evaluation), "operator*", evaluation);
    result.statement = overloaded.statement;
    result.type = overloaded.type;
    result.instance = overloaded.instance;
    return result;
}

TypeInfo CppExpressionEvaluator::addressOf(
        TypeInfo type, CppTypeResolver::EvaluationContext *evaluation) const
{
    Q_UNUSED(evaluation);
    type = removeReferences(type);
    type.derivations.prepend(TypeDerivation::pointer());
    return type;
}

EvalResult CppExpressionEvaluator::applyIncrement(
        EvalResult result, const QString &operatorName,
        CppTypeResolver::EvaluationContext *evaluation) const
{
    MemberEvalResult overloaded = mResolver.invokeResult(
                memberReceiver(result, false, evaluation), operatorName, evaluation);
    if (!overloaded.type.qualifiedName.isEmpty()) {
        result.statement = overloaded.statement;
        result.type = overloaded.type;
        result.instance = overloaded.instance;
    }
    return result;
}

TypeInfo CppExpressionEvaluator::removeReferences(TypeInfo type) const
{
    while (!type.derivations.isEmpty()
            && (type.derivations.first().kind == TypeDerivationKind::LvalueReference
                || type.derivations.first().kind == TypeDerivationKind::RvalueReference))
        type.derivations.removeFirst();
    return type;
}

int CppExpressionEvaluator::binaryPrecedence(const QString &operatorName) const
{
    if (operatorName == ",")
        return 1;
    static const QSet<QString> assignments{
        "=", "+=", "-=", "*=", "/=", "%=", "<<=", ">>=", "&=", "^=", "|="
    };
    if (assignments.contains(operatorName))
        return 2;
    if (operatorName == "?")
        return 3;
    if (operatorName == "||")
        return 4;
    if (operatorName == "&&")
        return 5;
    if (operatorName == "|")
        return 6;
    if (operatorName == "^")
        return 7;
    if (operatorName == "&")
        return 8;
    if (operatorName == "==" || operatorName == "!=")
        return 9;
    if (operatorName == "<" || operatorName == "<=" || operatorName == ">"
            || operatorName == ">=" || operatorName == "<=>")
        return 10;
    if (operatorName == "<<" || operatorName == ">>")
        return 11;
    if (operatorName == "+" || operatorName == "-")
        return 12;
    if (operatorName == "*" || operatorName == "/" || operatorName == "%")
        return 13;
    if (operatorName == ".*" || operatorName == "->*")
        return 14;
    return 0;
}

bool CppExpressionEvaluator::isRightAssociative(const QString &operatorName) const
{
    return binaryPrecedence(operatorName) == 2;
}

int CppExpressionEvaluator::skipBalanced(const TokenList &tokens, int index, int end) const
{
    if (index < 0 || index >= end)
        return end;
    int target = tokens[index].matchingBracketIndex;
    return target > index && target < end ? target + 1 : index + 1;
}
