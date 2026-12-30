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
#include "cppstatementbuilder.h"

#include <algorithm>
#include <limits>
#include <QDebug>
#include <QElapsedTimer>
#include <qsynedit/cppidentifier.h>
#include "cppdeclarationparser.h"

namespace {
struct MergeDeclarationProfile {
    bool enabled = qEnvironmentVariableIsSet("REDPANDA_PARSER_PROFILE");
    qint64 elapsedNs = 0;
    ~MergeDeclarationProfile() {
        if (enabled)
            qWarning() << "MERGE_DECLARATION_PROFILE ms" << elapsedNs / 1000000.0;
    }
};

MergeDeclarationProfile mergeDeclarationProfile;

struct MergeDeclarationProfileScope {
    explicit MergeDeclarationProfileScope() {
        if (mergeDeclarationProfile.enabled)
            timer.start();
    }
    ~MergeDeclarationProfileScope() {
        if (mergeDeclarationProfile.enabled)
            mergeDeclarationProfile.elapsedNs += timer.nsecsElapsed();
    }
    QElapsedTimer timer;
};

struct StatementBuilderProfile {
    bool enabled = qEnvironmentVariableIsSet("REDPANDA_PARSER_PROFILE");
    qint64 createStatementNs = 0;
    qint64 autoTypeNs = 0;
    ~StatementBuilderProfile()
    {
        if (!enabled)
            return;
        qWarning() << "STATEMENT_BUILDER_PROFILE createStatementMs" << createStatementNs / 1000000.0
                   << "autoTypeMs" << autoTypeNs / 1000000.0;
    }
};

StatementBuilderProfile statementBuilderProfile;

struct StatementBuilderProfileScope {
    explicit StatementBuilderProfileScope(qint64 &target) : target(target) {
        if (statementBuilderProfile.enabled)
            timer.start();
    }
    ~StatementBuilderProfileScope() {
        if (statementBuilderProfile.enabled)
            target += timer.nsecsElapsed();
    }
    qint64 &target;
    QElapsedTimer timer;
};

bool isFunction(const DeclaratorInfo &declarator)
{
    return !declarator.derivations.isEmpty()
            && declarator.derivations.first().kind == TypeDerivationKind::Function;
}

bool sameRequiresClause(const QString &left, const QString &right)
{
    if (left == right)
        return true;
    CppTokenizer leftTokenizer;
    CppTokenizer rightTokenizer;
    leftTokenizer.tokenize({left});
    rightTokenizer.tokenize({right});
    if (leftTokenizer.tokenCount() != rightTokenizer.tokenCount())
        return false;
    for (int i = 0; i < leftTokenizer.tokenCount(); ++i) {
        if (leftTokenizer[i].text != rightTokenizer[i].text)
            return false;
    }
    return true;
}

bool isDeductionGuide(const DeclarationInfo &declaration, const DeclaratorInfo &declarator)
{
    return isFunction(declarator)
            && declaration.specifiers.type.qualifiedName.isEmpty()
            && !declarator.derivations.first().trailingReturnType.isEmpty();
}


QString renderParameterList(const TypeDerivation &function, bool includeNames)
{
    QString result = QLatin1String("(");
    bool first = true;
    for (const ParameterInfo &parameter : function.parameters) {
        if (!first)
            result += QLatin1Char(',');
        first = false;
        result += parameter.toString(includeNames);
        if (includeNames && !parameter.defaultArgumentText.isEmpty()) {
            result += QLatin1String(" = ");
            result += parameter.defaultArgumentText;
        }
    }
    if (function.functionProperties.testFlag(FunctionProperty::Variadic)) {
        if (!first)
            result += QLatin1Char(',');
        result += QLatin1String("...");
    }
    result += QLatin1Char(')');
    return result;
}

QString renderParameters(const TypeDerivation &function, bool includeNames)
{
    QString result = renderParameterList(function, includeNames);
    if (function.qualifiers.testFlag(TypeQualifier::Const))
        result += " const";
    if (function.qualifiers.testFlag(TypeQualifier::Volatile))
        result += " volatile";
    if (function.refQualifier == ReferenceQualifier::Lvalue)
        result += " &";
    else if (function.refQualifier == ReferenceQualifier::Rvalue)
        result += " &&";
    return result;
}

QString replaceIdentifiers(const QString &text, const QHash<QString, QString> &replacements)
{
    CppTokenizer tokenizer;
    tokenizer.tokenize({text});
    QString result;
    auto identifierPart = [](QChar ch) {
        return isCppIdPartChar(ch) || ch == '@';
    };
    for (const CppTokenizer::Token &token : tokenizer.tokens()) {
        QString tokenText = token.text;
        if (token.kind == CppTokenizer::TokenKind::Identifier) {
            auto replacement = replacements.constFind(tokenText);
            if (replacement != replacements.constEnd())
                tokenText = replacement.value();
        }
        if (!result.isEmpty() && !tokenText.isEmpty()
                && identifierPart(result.back()) && identifierPart(tokenText.front())) {
            result += ' ';
        }
        result += tokenText;
    }
    return result;
}

QString renderNormalizedParameters(const TypeDerivation &function,
                                   const QVector<TemplateParameterInfo> &templateParameters)
{
    QString rendered = renderParameters(function, false);
    if (templateParameters.isEmpty())
        return rendered;

    QHash<QString, QString> normalizedNames;
    for (int i = 0; i < templateParameters.count(); ++i) {
        const TemplateParameterInfo &parameter = templateParameters[i];
        if (parameter.name.isEmpty())
            continue;
        QString prefix;
        switch (parameter.kind) {
        case TemplateParameterKind::Type:
            prefix = "@T";
            break;
        case TemplateParameterKind::NonType:
            prefix = "@N";
            break;
        case TemplateParameterKind::TemplateTemplate:
            prefix = "@TT";
            break;
        }
        normalizedNames.insert(parameter.name, prefix + QString::number(i));
    }
    return replaceIdentifiers(rendered, normalizedNames);
}

QString withoutTemplateArguments(QString name)
{
    int angle = name.indexOf('<');
    if (angle >= 0)
        name.truncate(angle);
    return name;
}

PStatement resolveInlineAlias(const PStatement &statement)
{
    if (!statement || statement->kind != StatementKind::InlineAlias)
        return statement;
    return static_cast<InlineAliasStatement *>(statement.get())->target.lock();
}

QString className(const DeclaratorInfo &declarator, const StatementBuildContext &context)
{
    PStatement parent = context.parentScope;
    if (parent && parent->kind == StatementKind::Class)
        return withoutTemplateArguments(parent->command);
    QString qualifier = withoutTemplateArguments(declarator.qualifier);
    int separator = qualifier.lastIndexOf("::");
    if (separator >= 0)
        qualifier = qualifier.mid(separator + 2);
    return qualifier;
}

class IntegerConstantExpression
{
public:
    IntegerConstantExpression(const QVector<CppTokenizer::Token> &tokens,
                              const QHash<QString, qlonglong> &values)
        : mTokens(tokens), mValues(values) { }

    qlonglong evaluate(bool &ok)
    {
        mIndex = 0;
        ok = true;
        qlonglong result = bitOr(ok);
        return ok && mIndex == mTokens.count() ? result : 0;
    }

private:
    qlonglong primary(bool &ok)
    {
        if (mIndex >= mTokens.count()) {
            ok = false;
            return 0;
        }
        const CppTokenizer::Token &token = mTokens[mIndex++];
        if (token.text == "(") {
            qlonglong result = bitOr(ok);
            if (mIndex >= mTokens.count() || mTokens[mIndex++].text != ")")
                ok = false;
            return result;
        }
        if (token.kind == CppTokenizer::TokenKind::IntegerLiteral) {
            bool converted = false;
            qlonglong result = token.text.toLongLong(&converted, 0);
            ok = converted;
            return result;
        }
        if (token.kind == CppTokenizer::TokenKind::CharacterLiteral) {
            const QString &text = token.text;
            int quote = text.indexOf('\'');
            if (quote >= 0 && quote + 1 < text.count()) {
                QChar ch = text[quote + 1];
                if (ch == '\\' && quote + 2 < text.count())
                    ch = text[quote + 2];
                return ch.unicode();
            }
        }
        if (token.kind == CppTokenizer::TokenKind::Identifier && mValues.contains(token.text))
            return mValues.value(token.text);
        ok = false;
        return 0;
    }

    qlonglong unary(bool &ok)
    {
        if (mIndex < mTokens.count() && (mTokens[mIndex].text == "+"
                                         || mTokens[mIndex].text == "-"
                                         || mTokens[mIndex].text == "~")) {
            QString operation = mTokens[mIndex++].text;
            qlonglong result = unary(ok);
            if (operation == "-")
                result = -result;
            else if (operation == "~")
                result = ~result;
            return result;
        }
        return primary(ok);
    }

    qlonglong multiply(bool &ok)
    {
        qlonglong result = unary(ok);
        while (ok && mIndex < mTokens.count()) {
            QString operation = mTokens[mIndex].text;
            if (operation != "*" && operation != "/" && operation != "%")
                break;
            ++mIndex;
            qlonglong right = unary(ok);
            if (!ok)
                return 0;
            if (operation != "*" && (right == 0
                    || (result == std::numeric_limits<qlonglong>::min() && right == -1))) {
                ok = false;
                return 0;
            }
            if (operation == "*")
                result *= right;
            else if (operation == "/")
                result /= right;
            else
                result %= right;
        }
        return result;
    }

    qlonglong add(bool &ok)
    {
        qlonglong result = multiply(ok);
        while (ok && mIndex < mTokens.count()) {
            QString operation = mTokens[mIndex].text;
            if (operation != "+" && operation != "-")
                break;
            ++mIndex;
            qlonglong right = multiply(ok);
            result = operation == "+" ? result + right : result - right;
        }
        return result;
    }

    qlonglong shift(bool &ok)
    {
        qlonglong result = add(ok);
        while (ok && mIndex < mTokens.count()) {
            QString operation = mTokens[mIndex].text;
            if (operation != "<<" && operation != ">>")
                break;
            ++mIndex;
            qlonglong right = add(ok);
            result = operation == "<<" ? result << right : result >> right;
        }
        return result;
    }

    qlonglong bitAnd(bool &ok)
    {
        qlonglong result = shift(ok);
        while (ok && mIndex < mTokens.count() && mTokens[mIndex].text == "&") {
            ++mIndex;
            result &= shift(ok);
        }
        return result;
    }

    qlonglong bitXor(bool &ok)
    {
        qlonglong result = bitAnd(ok);
        while (ok && mIndex < mTokens.count() && mTokens[mIndex].text == "^") {
            ++mIndex;
            result ^= bitAnd(ok);
        }
        return result;
    }

    qlonglong bitOr(bool &ok)
    {
        qlonglong result = bitXor(ok);
        while (ok && mIndex < mTokens.count() && mTokens[mIndex].text == "|") {
            ++mIndex;
            result |= bitXor(ok);
        }
        return result;
    }

    const QVector<CppTokenizer::Token> &mTokens;
    const QHash<QString, qlonglong> &mValues;
    int mIndex = 0;
};

qlonglong evaluateIntegerConstant(const QString &text, const QHash<QString, qlonglong> &values,
                                  bool &ok)
{
    CppTokenizer tokenizer;
    tokenizer.tokenize({text});
    IntegerConstantExpression parser(tokenizer.tokens(), values);
    return parser.evaluate(ok);
}
}

CppStatementBuilder::CppStatementBuilder(StatementModel &model, const CppTokenizer &tokenizer,
                                         const CppParsingOptions &options)
    : mModel(model), mTokenizer(&tokenizer), mOptions(options),
      mTypeResolver(model, nullptr, options), mTypeOperations(mTypeResolver),
      mExpressionEvaluator(model, mTypeResolver, mTypeOperations)
{
}

CppStatementBuilder::CppStatementBuilder(StatementModel &model, const QVector<PreprocessedToken> &tokens,
                                         const CppParsingOptions &options)
    : mModel(model), mSessionTokens(&tokens), mOptions(options),
      mTypeResolver(model, nullptr, options), mTypeOperations(mTypeResolver),
      mExpressionEvaluator(model, mTypeResolver, mTypeOperations)
{
}

QList<PStatement> CppStatementBuilder::doFindDeclarationRemainder(
        const PStatement &statement, const QStringList &parts) const
{
    QList<PStatement> result;
    if (!statement || parts.isEmpty())
        return result;
    PStatement target = resolveInlineAlias(statement);
    if (target != statement)
        return target ? doFindDeclarationRemainder(target, parts) : result;
    if (parts.count() == 1) {
        const StatementMap &children = mModel.childrenStatements(statement->parentScope);
        const auto range = children.equal_range(statement->command);
        for (auto it = range.first; it != range.second; ++it) {
            PStatement resolved = resolveInlineAlias(it.value());
            if (resolved)
                result.append(resolved);
        }
        return result;
    }
    if (statement->kind != StatementKind::Namespace
            && statement->kind != StatementKind::Class
            && statement->kind != StatementKind::EnumType
            && statement->kind != StatementKind::EnumClassType) {
        return result;
    }

    QList<PStatement> current{statement};
    for (int i = 1; !current.isEmpty() && i < parts.count(); ++i) {
        QList<PStatement> next;
        for (const PStatement &scope : current) {
            const StatementMap &children = mModel.childrenStatements(scope);
            const auto range = children.equal_range(parts[i]);
            for (auto it = range.first; it != range.second; ++it) {
                PStatement resolved = resolveInlineAlias(it.value());
                if (resolved)
                    next.append(resolved);
            }
        }
        current = next;
    }
    return current;
}

QList<PStatement> CppStatementBuilder::doFindStatements(const QString &qualifiedName) const
{
    QString name = qualifiedName;
    if (name.startsWith("::"))
        name.remove(0, 2);
    const QStringList parts = splitQualifiedName(name);
    if (parts.isEmpty())
        return {};

    QList<PStatement> result;
    const StatementMap &globalChildren = mModel.childrenStatements();
    const auto range = globalChildren.equal_range(parts.first());
    for (auto it = range.first; it != range.second; ++it) {
        const PStatement &candidate = it.value();
        if (!candidate)
            continue;
        if (parts.count() == 1) {
            const QList<PStatement> matches = doFindDeclarationRemainder(candidate, parts);
            for (const PStatement &match : matches) {
                if (!result.contains(match))
                    result.append(match);
            }
        } else {
            result += doFindDeclarationRemainder(candidate, parts);
        }
    }
    return result;
}

PStatement CppStatementBuilder::doFindDeclarationToMerge(
        const PStatement &candidate, const StatementBuildContext &context) const
{
    QList<PStatement> candidates;
    if (context.scope == StatementScope::Local) {
        const StatementMap &children = mModel.childrenStatements(context.parentScope);
        const auto range = children.equal_range(candidate->command);
        for (auto it = range.first; it != range.second; ++it) {
            if (it.value())
                candidates.append(it.value());
        }
    } else {
        candidates = doFindStatements(candidate->fullName);
    }

    for (const PStatement &existing : candidates) {
        if (existing->fullName != candidate->fullName || existing->kind != candidate->kind)
            continue;
        if (existing->declSpecifierProperties.testFlag(DeclSpecifierProperty::Friend)
                != candidate->declSpecifierProperties.testFlag(DeclSpecifierProperty::Friend))
            continue;
        if (candidate->kind != StatementKind::Namespace
                && candidate->kind != StatementKind::InlineAlias) {
            const auto *existingNormal = static_cast<const Statement *>(existing.get());
            const auto *candidateNormal = static_cast<const Statement *>(candidate.get());
            const auto *existingFn = isFunctionStatement(existing)
                    ? static_cast<const FunctionStatement *>(existing.get()) : nullptr;
            const auto *candidateFn = isFunctionStatement(candidate)
                    ? static_cast<const FunctionStatement *>(candidate.get()) : nullptr;
            if (existingNormal->normalizedArgs != candidateNormal->normalizedArgs
                    || !sameRequiresClause(existingNormal->templateRequiresClause,
                                           candidateNormal->templateRequiresClause)
                    || (existingFn && candidateFn
                        && !sameRequiresClause(existingFn->requiresClause,
                                               candidateFn->requiresClause))) {
                continue;
            }
        }
        bool sameAncestor = existing->definition.boundaryAncestor == context.boundaryAncestor
                || existing->declarations.contains(context.boundaryAncestor);
        bool declarationPair = statementHasDefinition(existing) != statementHasDefinition(candidate);
        if (sameAncestor || declarationPair)
            return existing;
    }
    return nullptr;
}

PStatement CppStatementBuilder::mergeDeclaration(const PStatement &candidate,
                                                 const StatementBuildContext &context) const
{
    MergeDeclarationProfileScope profileScope;
    PStatement existing = doFindDeclarationToMerge(candidate, context);
    if (!existing)
        return nullptr;

    bool hadDefinition = statementHasDefinition(existing);
    if (statementHasDefinition(candidate)) {
        existing->definition = candidate->definition;
        setStatementHasDefinition(existing, true);
    }
    auto *existingStatement = static_cast<Statement *>(existing.get());
    auto *candidateStatement = static_cast<Statement *>(candidate.get());
    if (statementHasDefinition(candidate)) {
        existingStatement->typeInfo = candidateStatement->typeInfo;
        existingStatement->args = candidateStatement->args;
        existingStatement->normalizedArgs = candidateStatement->normalizedArgs;
        if (isFunctionStatement(existing) && isFunctionStatement(candidate)) {
            auto *existingFn = static_cast<FunctionStatement *>(existing.get());
            const auto *candidateFn = static_cast<const FunctionStatement *>(candidate.get());
            existingFn->parameters = candidateFn->parameters;
            existingFn->noexceptKind = candidateFn->noexceptKind;
            existingFn->noexceptExpression = candidateFn->noexceptExpression;
        }
    }
    if (isFunctionStatement(existing) && isFunctionStatement(candidate)) {
        auto *existingFn = static_cast<FunctionStatement *>(existing.get());
        const auto *candidateFn = static_cast<const FunctionStatement *>(candidate.get());
        if (!candidateFn->trailingReturnType.isEmpty())
            existingFn->trailingReturnType = candidateFn->trailingReturnType;
    }
    if (existing->kind == StatementKind::Class && candidate->kind == StatementKind::Class) {
        const auto &candidateBases = static_cast<const ClassStatement *>(candidate.get())->baseClasses;
        if (!candidateBases.isEmpty())
            static_cast<ClassStatement *>(existing.get())->baseClasses = candidateBases;
    }
    if (candidateStatement->properties.testFlag(StatementProperty::PureVirtual))
        existingStatement->properties.setFlag(StatementProperty::PureVirtual);
    if (candidateStatement->properties.testFlag(StatementProperty::Virtual))
        existingStatement->properties.setFlag(StatementProperty::Virtual);
    if (candidateStatement->properties.testFlag(StatementProperty::Override))
        existingStatement->properties.setFlag(StatementProperty::Override);
    if (candidateStatement->properties.testFlag(StatementProperty::Final))
        existingStatement->properties.setFlag(StatementProperty::Final);
    if (candidateStatement->properties.testFlag(StatementProperty::HasDefaultInitializer))
        existingStatement->properties.setFlag(StatementProperty::HasDefaultInitializer);

    bool useCandidate = statementHasDefinition(candidate) || !hadDefinition;
    QVector<TemplateParameterInfo> merged = useCandidate
            ? candidateStatement->templateParameters : existingStatement->templateParameters;
    QVector<QString> inherited(merged.count());
    int count = qMin(qMin(existingStatement->templateParameters.count(),
                          candidateStatement->templateParameters.count()), merged.count());
    QHash<QString, QString> previousNames;
    QHash<QString, QString> candidateNames;
    for (int j = 0; j < count; ++j) {
        const QString &newName = merged[j].name;
        const QString &oldPrevName = existingStatement->templateParameters[j].name;
        if (!oldPrevName.isEmpty() && !newName.isEmpty() && oldPrevName != newName)
            previousNames.insert(oldPrevName, newName);
        const QString &oldCandName = candidateStatement->templateParameters[j].name;
        if (!oldCandName.isEmpty() && !newName.isEmpty() && oldCandName != newName)
            candidateNames.insert(oldCandName, newName);
    }
    for (int i = 0; i < count; ++i) {
        if (merged[i].name.isEmpty()) {
            if (!existingStatement->templateParameters[i].name.isEmpty())
                merged[i].name = existingStatement->templateParameters[i].name;
            else
                merged[i].name = candidateStatement->templateParameters[i].name;
        }
        QString previousDefault;
        if (i < existingStatement->inheritedDefaultArgumentTexts.count()
                && !existingStatement->inheritedDefaultArgumentTexts[i].isEmpty()) {
            previousDefault = existingStatement->inheritedDefaultArgumentTexts[i];
        } else {
            previousDefault = existingStatement->templateParameters[i].defaultArgumentText;
        }
        if (!merged[i].defaultArgumentText.isEmpty())
            continue;
        if (!previousDefault.isEmpty())
            inherited[i] = replaceIdentifiers(previousDefault, previousNames);
        if (inherited[i].isEmpty() && i < candidateStatement->templateParameters.count())
            inherited[i] = replaceIdentifiers(
                        candidateStatement->templateParameters[i].defaultArgumentText, candidateNames);
        if (!merged[i].type)
            merged[i].type = existingStatement->templateParameters[i].type;
    }
    existingStatement->templateParameters = merged;
    if (existingStatement->functionTemplateParameterCount < 0)
        existingStatement->functionTemplateParameterCount = candidateStatement->functionTemplateParameterCount;
    else if (candidateStatement->functionTemplateParameterCount >= 0) {
        existingStatement->functionTemplateParameterCount = qMin(
                    existingStatement->functionTemplateParameterCount,
                    candidateStatement->functionTemplateParameterCount);
    }
    existingStatement->inheritedDefaultArgumentTexts = inherited;
    if (!candidateStatement->templateRequiresClause.isEmpty())
        existingStatement->templateRequiresClause = candidateStatement->templateRequiresClause;
    if (isFunctionStatement(existing) && isFunctionStatement(candidate)) {
        const auto *candidateFn = static_cast<const FunctionStatement *>(candidate.get());
        if (!candidateFn->requiresClause.isEmpty())
            static_cast<FunctionStatement *>(existing.get())->requiresClause = candidateFn->requiresClause;
    }
    existingStatement->declSpecifierProperties |= candidateStatement->declSpecifierProperties;
    if (!statementHasDefinition(candidate)) {
        for (const StatementOccurrence &occurrence : candidate->declarations) {
            mModel.addDeclaration(existing, occurrence.fileName, occurrence.range,
                                  occurrence.boundaryAncestor, occurrence.declSpecifierProperties);
        }
    }
    return existing;
}

QList<std::weak_ptr<AbstractStatement>> CppStatementBuilder::build(
        const DeclarationInfo &declaration, const StatementBuildContext &context)
{
    QList<std::weak_ptr<AbstractStatement>> result;
    if (declaration.kind == DeclarationKind::Expression) {
        buildLambdas(declaration.expressionLambdas, context);
        return result;
    }
    if (declaration.kind == DeclarationKind::Label) {
        for (const DeclaratorInfo &declarator : declaration.declarators) {
            PStatement statement = createStatement(declaration, declarator, context,
                                                   StatementKind::Label);
            mModel.add(statement);
            if (context.fileInfo)
                context.fileInfo->addStatement(statement);
            result.append(statement);
        }
        return result;
    }
    if (declaration.kind == DeclarationKind::Using)
        return buildUsing(declaration, context);
    if (declaration.kind == DeclarationKind::Namespace)
        return buildNamespace(declaration, context);
    if (declaration.kind == DeclarationKind::Block) {
        PStatement block = createBlock(declaration, context);
        mModel.add(block);
        result.append(block);
        StatementBuildContext childContext = context;
        if (context.fileInfo) {
            context.fileInfo->addStatement(block);
            childContext.parentScopeIndex = context.fileInfo->addScope(
                        declaration.range, block, context.parentScopeIndex);
        }
        childContext.parentScope = block;
        childContext.scope = StatementScope::Local;
        childContext.accessibility = StatementAccessibility::None;
        if (declaration.rangeExpressionTokens.isValid()
                && declaration.rangeExpressionTokens.start < declaration.rangeExpressionTokens.end) {
            for (const DeclaratorInfo &declarator : declaration.declarators) {
                PStatement variable = createStatement(declaration, declarator, childContext,
                                                      StatementKind::Variable);
                mModel.add(variable);
                if (context.fileInfo)
                    context.fileInfo->addStatement(variable);
            }
        }
        for (const DeclarationInfo &child : declaration.children)
            build(child, childContext);
        return result;
    }

    if (declaration.kind == DeclarationKind::Alias && mOptions.isCPlusPlus()
            && declaration.declarators.count() == 1
            && declaration.specifiers.type.derivations.isEmpty()
            && declaration.specifiers.type.qualifiers == TypeQualifiers()) {
        const DeclaratorInfo &declarator = declaration.declarators.first();
        DeclarationInfo redeclaration;
        redeclaration.fileName = declaration.fileName;
        redeclaration.range = declaration.range;
        redeclaration.accessibility = declaration.accessibility;
        redeclaration.specifiers.properties = declaration.specifiers.properties;
        QString targetName;
        const QString &typeName = declaration.specifiers.type.qualifiedName;
        if (typeName.startsWith("struct ")) {
            redeclaration.kind = DeclarationKind::Class;
            redeclaration.classKey = ClassKey::Struct;
            targetName = typeName.mid(7);
        } else if (typeName.startsWith("class ")) {
            redeclaration.kind = DeclarationKind::Class;
            redeclaration.classKey = ClassKey::Class;
            targetName = typeName.mid(6);
        } else if (typeName.startsWith("union ")) {
            redeclaration.kind = DeclarationKind::Class;
            redeclaration.classKey = ClassKey::Union;
            targetName = typeName.mid(6);
        } else if (typeName.startsWith("enum class ")) {
            redeclaration.kind = DeclarationKind::Enum;
            redeclaration.enumScoped = true;
            targetName = typeName.mid(11);
        } else if (typeName.startsWith("enum struct ")) {
            redeclaration.kind = DeclarationKind::Enum;
            redeclaration.enumScoped = true;
            targetName = typeName.mid(12);
        } else if (typeName.startsWith("enum ")) {
            redeclaration.kind = DeclarationKind::Enum;
            targetName = typeName.mid(5);
        }
        if (!targetName.isEmpty() && targetName == declarator.name) {
            DeclaratorInfo targetDeclarator;
            targetDeclarator.name = targetName;
            targetDeclarator.position = declarator.position;
            targetDeclarator.namePosition = declarator.namePosition;
            redeclaration.declarators.append(targetDeclarator);
            return build(redeclaration, context);
        }
    }

    int firstVariable = 0;
    if (declaration.kind == DeclarationKind::Class
            || declaration.kind == DeclarationKind::Enum
            || declaration.kind == DeclarationKind::Namespace
            || declaration.kind == DeclarationKind::NamespaceAlias
            || declaration.kind == DeclarationKind::Alias)
        firstVariable = declaration.declarators.isEmpty() ? 0 : 1;

    for (int i = 0; i < declaration.declarators.count(); ++i) {
        const DeclaratorInfo &declarator = declaration.declarators[i];
        if (isDeductionGuide(declaration, declarator)) {
            collectDeductionGuide(declaration, declarator, context);
            continue;
        }
        if (i >= firstVariable && firstVariable > 0 && mOptions.isCPlusPlus()
                && (declaration.kind == DeclarationKind::Class
                    || declaration.kind == DeclarationKind::Enum)
                && !declaration.declarators.first().name.isEmpty()
                && declarator.name == declaration.declarators.first().name
                && declarator.derivations.isEmpty()) {
            continue;
        }
        StatementKind kind;
        if (i < firstVariable) {
            switch (declaration.kind) {
            case DeclarationKind::Class:
                kind = StatementKind::Class;
                break;
            case DeclarationKind::Enum:
                kind = declaration.enumScoped ? StatementKind::EnumClassType
                                              : StatementKind::EnumType;
                break;
            case DeclarationKind::Namespace:
                kind = StatementKind::Namespace;
                break;
            case DeclarationKind::NamespaceAlias:
                kind = StatementKind::NamespaceAlias;
                break;
            case DeclarationKind::Alias:
                kind = StatementKind::Alias;
                break;
            default:
                continue;
            }
        } else {
            kind = declaratorKind(declaration, declarator, context);
        }

        StatementBuildContext declarationContext = context;
        if (isFunction(declarator) && !declarator.qualifier.isEmpty()) {
            QString qualifiedClassName = declarator.qualifier;
            PStatement lexicalParent = context.parentScope;
            if (!declarator.globallyQualified && lexicalParent
                    && lexicalParent->kind == StatementKind::Namespace
                    && !lexicalParent->fullName.isEmpty()) {
                QString prefix = lexicalParent->fullName + "::";
                if (!qualifiedClassName.startsWith(prefix))
                    qualifiedClassName = prefix + qualifiedClassName;
            }
            QList<PStatement> classCandidates = doFindStatements(qualifiedClassName);
            if (classCandidates.isEmpty())
                classCandidates = doFindStatements(withoutTemplateArguments(qualifiedClassName));
            QString expectedClassName = className(declarator, declarationContext);
            for (const PStatement &candidate : classCandidates) {
                if (candidate->kind == StatementKind::Class
                        && withoutTemplateArguments(candidate->command) == expectedClassName) {
                    declarationContext.parentScope = candidate;
                    break;
                }
            }
        }
        bool externalLocalDeclaration = context.scope == StatementScope::Local
                && declaration.specifiers.properties.testFlag(DeclSpecifierProperty::Extern)
                && (isFunction(declarator) || kind == StatementKind::Variable);
        if (externalLocalDeclaration) {
            declarationContext.scope = StatementScope::Global;
            declarationContext.accessibility = StatementAccessibility::None;
            PStatement parent = context.parentScope;
            while (parent && parent->kind != StatementKind::Namespace)
                parent = parent->parentScope.lock();
            declarationContext.parentScope = parent;
        }
        PStatement statement = createStatement(declaration, declarator, declarationContext, kind);
        if (i >= firstVariable && firstVariable > 0
                && (declaration.kind == DeclarationKind::Class
                    || declaration.kind == DeclarationKind::Enum)) {
            PStatement actualType = result.isEmpty() ? PStatement() : result.first().lock();
            auto *normal = static_cast<Statement *>(statement.get());
            normal->typeInfo.qualifiedName = actualType
                    ? actualType->fullName : declaration.declarators.first().name;
            normal->typeInfo.declaration = actualType;
        }
        PStatement merged = mergeDeclaration(
                    statement, externalLocalDeclaration ? declarationContext : context);
        if (merged) {
            statement = merged;
        } else {
            mModel.add(statement);
            createInlineAliases(statement, declarationContext);
        }
        int bodyScopeIndex = -1;
        if (context.fileInfo) {
            context.fileInfo->addStatement(statement);
            if (kind == StatementKind::Class && declaration.bodyRange.isValid()) {
                bodyScopeIndex = context.fileInfo->addScope(
                            declaration.bodyRange, statement, context.parentScopeIndex);
            } else if (isFunction(declarator)) {
                const SourceRange &paramRange = declarator.derivations.first().parameterRange;
                SourceRange scopeRange;
                if (declaration.bodyRange.isValid()) {
                    scopeRange = SourceRange{
                        paramRange.isValid() ? paramRange.start : declaration.bodyRange.start,
                        declaration.bodyRange.end};
                } else if (paramRange.isValid()) {
                    scopeRange = paramRange;
                }
                if (scopeRange.isValid())
                    bodyScopeIndex = context.fileInfo->addScope(
                                scopeRange, statement, context.parentScopeIndex);
            }
        }
        result.append(statement);

        if (i == 0 && (kind == StatementKind::Class || kind == StatementKind::Namespace))
            buildChildren(declaration, context, statement, bodyScopeIndex);
        if (i == 0 && (isEnumDeclarationKind(kind))) {
            QHash<QString, qlonglong> enumeratorValues;
            qlonglong nextEnumeratorValue = 0;
            for (const EnumeratorInfo &enumerator : declaration.enumerators) {
                qlonglong numericValue = nextEnumeratorValue;
                bool validValue = true;
                if (!enumerator.value.isEmpty())
                    numericValue = evaluateIntegerConstant(
                                enumerator.value, enumeratorValues, validValue);
                enumeratorValues.insert(enumerator.name, numericValue);
                nextEnumeratorValue = numericValue + 1;
                auto addEnumerator = [&](const PStatement &parent) {
                    auto enumStatement = StatementFactory::createEnum(
                                parent, enumerator.name,
                                parent && !parent->fullName.isEmpty()
                                ? parent->fullName + "::" + enumerator.name : enumerator.name);
                    enumStatement->scope = context.scope;
                    enumStatement->accessibility = accessibility(declaration, context);
                    enumStatement->definition = StatementOccurrence{
                        context.fileName, enumerator.range, context.boundaryAncestor,
                        declaration.specifiers.properties};
                    setStatementHasDefinition(enumStatement, true);
                    enumStatement->typeInfo.qualifiedName = statement->fullName;
                    enumStatement->value = validValue ? QString::number(numericValue) : enumerator.value;
                    enumStatement->properties.setFlag(StatementProperty::InProject, context.inProject);
                    enumStatement->properties.setFlag(StatementProperty::InSystemHeader,
                                                      context.inSystemHeader);
                    mModel.add(enumStatement);
                    StatementBuildContext enumeratorContext = context;
                    enumeratorContext.parentScope = parent;
                    createInlineAliases(enumStatement, enumeratorContext);
                    if (context.fileInfo)
                        context.fileInfo->addStatement(enumStatement);
                };
                if (declaration.enumScoped) {
                    addEnumerator(statement);
                } else {
                    addEnumerator(context.parentScope);
                    addEnumerator(statement);
                }
            }
        }
        if (isFunction(declarator) && isScopeStatement(statement)) {
            const TypeDerivation &function = declarator.derivations.first();
            const StatementMap &scopeChildren = static_cast<const ScopeStatement *>(statement.get())->children;
            for (const ParameterInfo &parameter : function.parameters) {
                if (!parameter.name.isEmpty()) {
                    if (merged && scopeChildren.contains(parameter.name))
                        continue;
                    PStatement parameterStatement = createParameter(parameter, context, statement);
                    mModel.add(parameterStatement);
                    if (context.fileInfo)
                        context.fileInfo->addStatement(parameterStatement);
                }
            }
            if (declaration.bodyRange.isValid()) {
                if (!scopeChildren.contains("__func__")) {
                    QString functionName = statement->command;
                    if (statement->kind == StatementKind::OverloadedOperator)
                        functionName = "operator" + functionName;
                    else if (statement->kind == StatementKind::LiteralOperator)
                        functionName = "operator\"\"" + functionName;
                    else if (statement->kind == StatementKind::Lambda)
                        functionName = "operator()";
                    auto funcVariable = StatementFactory::createLocalVariable(
                                statement, "__func__", statement->fullName + "::__func__");
                    funcVariable->scope = StatementScope::Local;
                    funcVariable->definition = statement->definition;
                    setStatementHasDefinition(funcVariable, true);
                    funcVariable->properties.setFlag(StatementProperty::Static, true);
                    funcVariable->properties.setFlag(StatementProperty::InProject, context.inProject);
                    funcVariable->properties.setFlag(StatementProperty::InSystemHeader,
                                                     context.inSystemHeader);
                    funcVariable->typeInfo.qualifiedName = "char";
                    funcVariable->typeInfo.qualifiers = TypeQualifier::Const;
                    funcVariable->typeInfo.derivations.append(TypeDerivation::array("[]"));
                    funcVariable->value = "\"" + functionName + "\"";
                    mModel.add(funcVariable);
                    if (context.fileInfo)
                        context.fileInfo->addStatement(funcVariable);
                }
                buildChildren(declaration, context, statement, bodyScopeIndex);
            }
        }
    }
    return result;
}

PStatement CppStatementBuilder::createStatement(const DeclarationInfo &declaration,
                                                const DeclaratorInfo &declarator,
                                                const StatementBuildContext &context,
                                                StatementKind kind)
{
    StatementBuilderProfileScope profileScope(statementBuilderProfile.createStatementNs);
    auto statement = StatementFactory::create(
                kind, context.parentScope, declarator.name, fullName(declarator, context));
    if (isConstructorOrDestructorKind(kind)) {
        PStatement parent = context.parentScope;
        bool validParent = parent && parent->kind == StatementKind::Class
                && withoutTemplateArguments(parent->command) == className(declarator, context);
        Q_ASSERT(validParent);
        Q_ASSERT(!parent || statement->fullName != parent->fullName);
    }
    statement->scope = context.scope;
    statement->accessibility = accessibility(declaration, context);
    statement->properties.setFlag(StatementProperty::Static,
                                  declaration.specifiers.properties.testFlag(DeclSpecifierProperty::Static));
    statement->properties.setFlag(StatementProperty::Virtual,
                                  declaration.specifiers.properties.testFlag(DeclSpecifierProperty::Virtual));
    statement->properties.setFlag(StatementProperty::Constexpr,
                                  declaration.specifiers.properties.testFlag(DeclSpecifierProperty::Constexpr));
    statement->properties.setFlag(StatementProperty::InProject, context.inProject);
    statement->properties.setFlag(StatementProperty::InSystemHeader, context.inSystemHeader);
    statement->properties.setFlag(StatementProperty::PureVirtual, declarator.pureVirtual);
    statement->properties.setFlag(StatementProperty::HasDefaultInitializer,
                                  kind == StatementKind::Variable
                                  && !statement->properties.testFlag(StatementProperty::Static)
                                  && declarator.initializerPosition.isValid()
                                  && context.parentScope
                                  && context.parentScope->kind == StatementKind::Class);

    if (kind == StatementKind::Namespace) {
        statement->declSpecifierProperties = declaration.specifiers.properties;
        if (declaration.bodyRange.isValid()
                || declarator.definitionKind != DeclaratorDefinitionKind::None) {
            statement->definition = StatementOccurrence{
                context.fileName, declaration.range, context.boundaryAncestor,
                declaration.specifiers.properties};
            setStatementHasDefinition(statement, true);
        }
        return statement;
    }

    auto *normalStatement = static_cast<Statement *>(statement.get());
    auto *fnStatement = isFunctionStatement(statement)
            ? static_cast<FunctionStatement *>(statement.get()) : nullptr;
    if (kind == StatementKind::Class)
        static_cast<ClassStatement *>(statement.get())->classKey = declaration.classKey;
    normalStatement->templateKind = declaration.templateKind;
    normalStatement->templateRequiresClause = declaration.templateRequiresClause;
    if (declaration.templateKind == TemplateDeclarationKind::PartialSpecialization
            || declaration.templateKind == TemplateDeclarationKind::ExplicitSpecialization) {
        normalStatement->templatePattern = std::make_shared<TypeInfo>(declarator.templatePattern);
    }
    normalStatement->templateParameters = declaration.templateParameters;
    int outerTemplateParameterCount = 0;
    if (!declarator.qualifier.isEmpty()) {
        for (PStatement scope = context.parentScope;
             scope && scope->kind != StatementKind::Namespace; scope = scope->parentScope.lock()) {
            if (scope->kind == StatementKind::InlineAlias)
                break;
            const auto *normalScope = static_cast<const Statement *>(scope.get());
            outerTemplateParameterCount += normalScope->templateParameters.count();
        }
    }
    normalStatement->functionTemplateParameterCount = qMax(
                0, declaration.templateParameters.count() - outerTemplateParameterCount);
    normalStatement->declSpecifierProperties = declaration.specifiers.properties;
    if (fnStatement)
        fnStatement->definitionKind = declarator.definitionKind;
    if (kind == StatementKind::Class) {
        static_cast<ClassStatement *>(statement.get())->baseClasses = declaration.baseClasses;
        statement->properties.setFlag(
                    StatementProperty::Final,
                    declaration.specifiers.properties.testFlag(DeclSpecifierProperty::Final));
    }
    normalStatement->typeInfo = declaration.specifiers.type;
    normalStatement->typeInfo.derivations += declarator.derivations;
    if (isFunction(declarator)) {
        const TypeDerivation function = declarator.derivations.first();
        normalStatement->args = renderParameterList(function, true);
        normalStatement->normalizedArgs = function.normalizedArgs.isEmpty()
                ? renderNormalizedParameters(function, declaration.templateParameters)
                : function.normalizedArgs;
        if (fnStatement) {
            normalStatement->typeInfo.derivations.removeFirst();
            fnStatement->requiresClause = function.requiresClause;
            fnStatement->noexceptKind = function.noexceptKind;
            fnStatement->noexceptExpression = function.noexceptExpression;
            fnStatement->trailingReturnType = function.trailingReturnType;
            fnStatement->parameters = function.parameters;
        } else if (kind == StatementKind::Typedef) {
            statement->properties.setFlag(StatementProperty::FunctionType);
        }
        statement->properties.setFlag(StatementProperty::Override,
                                      function.functionProperties.testFlag(FunctionProperty::Override));
        statement->properties.setFlag(StatementProperty::Final,
                                      function.functionProperties.testFlag(FunctionProperty::Final));
        statement->properties.setFlag(StatementProperty::Variadic,
                                      function.functionProperties.testFlag(FunctionProperty::Variadic));
        statement->properties.setFlag(StatementProperty::Const,
                                      function.qualifiers.testFlag(TypeQualifier::Const));
        statement->properties.setFlag(StatementProperty::Volatile,
                                      function.qualifiers.testFlag(TypeQualifier::Volatile));
        statement->properties.setFlag(StatementProperty::LvalueReference,
                                      function.refQualifier == ReferenceQualifier::Lvalue);
        statement->properties.setFlag(StatementProperty::RvalueReference,
                                      function.refQualifier == ReferenceQualifier::Rvalue);
        if (!function.trailingReturnType.isEmpty()
                && normalStatement->typeInfo.qualifiedName == "auto") {
            normalStatement->typeInfo.qualifiedName = function.trailingReturnType;
            normalStatement->typeInfo.qualifiedNameText = function.trailingReturnType;
        }
    } else {
        for (const TypeDerivation &derivation : declarator.derivations) {
            if (derivation.kind == TypeDerivationKind::Function) {
                bool empty = derivation.parameters.isEmpty()
                        && !derivation.functionProperties.testFlag(FunctionProperty::Variadic);
                normalStatement->args += empty ? "( )" : renderParameterList(derivation, true);
                normalStatement->normalizedArgs += empty
                        ? "( )" : derivation.normalizedArgs.isEmpty()
                          ? renderNormalizedParameters(derivation, declaration.templateParameters)
                          : derivation.normalizedArgs;
                statement->properties.setFlag(StatementProperty::FunctionPointer);
                statement->properties.setFlag(StatementProperty::Variadic,
                                              derivation.functionProperties.testFlag(FunctionProperty::Variadic));
            } else if (derivation.kind == TypeDerivationKind::Array) {
                normalStatement->args += derivation.text;
            }
        }
    }

    buildLambdas(declarator.lambdas, context);

    if (declaration.specifiers.type.qualifiedName == "auto"
            && !declaration.structuredBinding
            && (kind == StatementKind::Variable || kind == StatementKind::GlobalVariable
                || kind == StatementKind::LocalVariable)) {
        bool rangeFor = declaration.rangeExpressionTokens.isValid();
        TokenRange expressionTokens = rangeFor
                ? declaration.rangeExpressionTokens : declarator.initializerTokens;
        if (expressionTokens.isValid() && expressionTokens.start < expressionTokens.end) {
            StatementBuilderProfileScope autoProfileScope(statementBuilderProfile.autoTypeNs);
            PStatement evaluationContext = context.parentScope;
            if (rangeFor && evaluationContext)
                evaluationContext = evaluationContext->parentScope.lock();
            CppTypeResolver::EvaluationContext evaluation;
            EvalResult evaluated = evaluateTokens(expressionTokens, evaluationContext, evaluation);
            if (evaluated.isValid()) {
                TypeInfo initializerType = evaluated.type;
                if (rangeFor) {
                    bool reference = !declarator.derivations.isEmpty()
                            && (declarator.derivations.first().kind == TypeDerivationKind::LvalueReference
                                || declarator.derivations.first().kind == TypeDerivationKind::RvalueReference);
                    initializerType = reference ? mTypeOperations.rangeReference(initializerType,
                                                                                 &evaluation)
                                                : mTypeOperations.rangeValue(initializerType,
                                                                             &evaluation);
                }
                normalStatement->typeInfo = deduceAutoType(initializerType, declarator,
                                                     declaration.specifiers);
            }
        }
    } else if (declaration.structuredBinding && kind == StatementKind::Variable) {
        TypeInfo bindingType = deduceStructuredBindingType(declaration, declarator,
                                                           context.parentScope);
        if (!bindingType.qualifiedName.isEmpty())
            normalStatement->typeInfo = bindingType;
    }

    bool braceOrParenInit = false;
    if (declarator.initializerTokens.isValid()
            && declarator.initializerTokens.start < declarator.initializerTokens.end) {
        const int startIndex = declarator.initializerTokens.start;
        if (mSessionTokens && startIndex < mSessionTokens->size()) {
            const QStringView firstText = mSessionTokens->at(startIndex).text;
            braceOrParenInit = firstText == QLatin1String("{") || firstText == QLatin1String("(");
        } else if (!mSessionTokens && mTokenizer
                   && startIndex < mTokenizer->tokenCount()) {
            const QString &firstText = mTokenizer->tokens().at(startIndex).text;
            braceOrParenInit = firstText == QLatin1String("{") || firstText == QLatin1String("(");
        }
    }
    if (!declaration.structuredBinding && braceOrParenInit
            && (kind == StatementKind::Variable || kind == StatementKind::GlobalVariable
                || kind == StatementKind::LocalVariable)
            && declarator.derivations.isEmpty()
            && declaration.specifiers.type.templateArguments.isEmpty()
            && !declaration.specifiers.type.qualifiedName.isEmpty()
            && declaration.specifiers.type.qualifiedName != QLatin1String("auto")) {
        PStatement cls = mTypeResolver.findStatement(
                    declaration.specifiers.type.qualifiedName, context.parentScope);
        if (cls && cls->kind == StatementKind::Class
                && !static_cast<const Statement *>(cls.get())->templateParameters.isEmpty()) {
            TypeInfo deduced = deduceClassTemplateType(
                        cls, declarator.initializerTokens, context.parentScope);
            if (!deduced.qualifiedName.isEmpty())
                normalStatement->typeInfo = deduced;
        }
    }

    bool variable = kind == StatementKind::Variable || kind == StatementKind::GlobalVariable
            || kind == StatementKind::LocalVariable;
    bool declarationOnly = variable && !declarator.initializerPosition.isValid()
            && (declaration.specifiers.properties.testFlag(DeclSpecifierProperty::Extern)
                || (context.scope == StatementScope::ClassLocal && statementIsStatic(statement)
                    && !declaration.specifiers.properties.testFlag(
                        DeclSpecifierProperty::Inline)));
    bool hasBodyDefinition = isFunction(declarator) || kind == StatementKind::Class
            || kind == StatementKind::Namespace || isEnumDeclarationKind(kind);
    if (hasBodyDefinition && !declaration.bodyRange.isValid()
            && declarator.definitionKind != DeclaratorDefinitionKind::Defaulted)
        declarationOnly = true;
    SourceRange occurrenceRange = declaration.range;
    if (declaration.specifiers.properties.testFlag(DeclSpecifierProperty::Typedef)
            && (kind == StatementKind::Class || isEnumDeclarationKind(kind)) && declaration.typeStart.isValid()) {
        occurrenceRange.start = declaration.typeStart;
    }
    if (!declarationOnly) {
        statement->definition = StatementOccurrence{
            context.fileName, occurrenceRange, context.boundaryAncestor,
            declaration.specifiers.properties};
        setStatementHasDefinition(statement, true);
    } else {
        mModel.addDeclaration(statement, context.fileName, occurrenceRange,
                              context.boundaryAncestor, declaration.specifiers.properties);
    }
    if (variable && (declaration.templateKind != TemplateDeclarationKind::None
                     || statementIsStatic(statement))
            && (declaration.specifiers.properties.testFlag(DeclSpecifierProperty::Constexpr)
                || declaration.specifiers.type.qualifiers.testFlag(TypeQualifier::Const))) {
        normalStatement->value = declarator.initializerText;
    }
    if (kind == StatementKind::Alias || kind == StatementKind::NamespaceAlias)
        normalStatement->value = declaration.specifiers.type.toString();
    if (kind == StatementKind::OverloadedOperator || kind == StatementKind::LiteralOperator)
        statement->properties.setFlag(StatementProperty::OperatorOverloading);
    applyVirtualProperties(statement, context);
    return statement;
}

namespace {

bool isVirtualPropertyCandidate(const PStatement &statement)
{
    if (!statement)
        return false;
    if (statement->kind != StatementKind::Function
            && statement->kind != StatementKind::OverloadedOperator
            && statement->kind != StatementKind::Destructor)
        return false;
    if (statementIsStatic(statement)
            || statement->declSpecifierProperties.testFlag(DeclSpecifierProperty::Static)
            || statement->declSpecifierProperties.testFlag(DeclSpecifierProperty::Friend))
        return false;
    const auto *normal = static_cast<const Statement *>(statement.get());
    return normal->functionTemplateParameterCount <= 0;
}

} // namespace

bool CppStatementBuilder::overridesBaseVirtual(
        const PStatement &clsScope, const PStatement &function,
        QSet<const AbstractStatement *> &visited) const
{
    if (!clsScope || clsScope->kind != StatementKind::Class)
        return false;
    const QStringList &bases = static_cast<const ClassStatement *>(clsScope.get())->baseClasses;
    for (const QString &baseText : bases) {
        StatementAccessibility inheritance = StatementAccessibility::None;
        PStatement base = mTypeResolver.baseClass(clsScope, baseText, inheritance);
        if (!base || visited.contains(base.get()))
            continue;
        visited.insert(base.get());
        const StatementMap &baseChildren = mModel.childrenStatements(base);
        if (function->kind == StatementKind::Destructor) {
            for (auto it = baseChildren.constBegin(); it != baseChildren.constEnd(); ++it) {
                const PStatement &candidate = it.value();
                if (candidate && candidate->kind == StatementKind::Destructor
                        && candidate->properties.testFlag(StatementProperty::Virtual))
                    return true;
            }
        } else {
            const auto range = baseChildren.equal_range(function->command);
            for (auto it = range.first; it != range.second; ++it) {
                const PStatement &candidate = it.value();
                if (isVirtualPropertyCandidate(candidate)
                        && candidate->properties.testFlag(StatementProperty::Virtual)
                        && isSameVirtualSignature(candidate, function))
                    return true;
            }
        }
        if (overridesBaseVirtual(base, function, visited))
            return true;
    }
    return false;
}

void CppStatementBuilder::applyVirtualProperties(
        const PStatement &statement, const StatementBuildContext &context) const
{
    if (!isVirtualPropertyCandidate(statement)) {
        statement->properties.setFlag(StatementProperty::Virtual, false);
        statement->properties.setFlag(StatementProperty::Override, false);
        return;
    }
    const bool explicitVirtual = statement->properties.testFlag(StatementProperty::Virtual)
            || statement->properties.testFlag(StatementProperty::Override)
            || statement->properties.testFlag(StatementProperty::PureVirtual)
            || statement->properties.testFlag(StatementProperty::Final);
    bool overridesBase = false;
    PStatement parentClass = context.parentScope;
    if (parentClass && parentClass->kind == StatementKind::Class
            && !static_cast<const ClassStatement *>(parentClass.get())->baseClasses.isEmpty()) {
        QSet<const AbstractStatement *> visited;
        overridesBase = overridesBaseVirtual(parentClass, statement, visited);
    }
    statement->properties.setFlag(StatementProperty::Virtual, explicitVirtual || overridesBase);
    statement->properties.setFlag(
                StatementProperty::Override,
                statement->properties.testFlag(StatementProperty::Override) || overridesBase);
}

PStatement CppStatementBuilder::createParameter(const ParameterInfo &parameter,
                                                const StatementBuildContext &context,
                                                const PStatement &function)
{
    auto statement = StatementFactory::createParameter(
                function, parameter.name, function->fullName + "::" + parameter.name);
    statement->scope = StatementScope::Local;
    SourcePosition nameEnd = parameter.position;
    if (parameter.position.isValid() && !parameter.name.isEmpty())
        nameEnd.column += parameter.name.length() - 1;
    statement->definition = StatementOccurrence{
        context.fileName, SourceRange{parameter.position, nameEnd},
        context.boundaryAncestor, {}};
    setStatementHasDefinition(statement, true);
    if (parameter.type)
        static_cast<Statement *>(statement.get())->typeInfo = *parameter.type;
    statement->properties.setFlag(StatementProperty::InProject, context.inProject);
    statement->properties.setFlag(StatementProperty::InSystemHeader, context.inSystemHeader);
    return statement;
}

StatementKind CppStatementBuilder::declaratorKind(
        const DeclarationInfo &declaration, const DeclaratorInfo &declarator,
        const StatementBuildContext &context) const
{
    if (declaration.specifiers.properties.testFlag(DeclSpecifierProperty::Typedef))
        return StatementKind::Typedef;
    if (!isFunction(declarator))
        return StatementKind::Variable;
    if (declarator.name.startsWith("operator")) {
        return declarator.name.contains("\"\"")
                ? StatementKind::LiteralOperator : StatementKind::OverloadedOperator;
    }
    if (declarator.name.startsWith('~'))
        return StatementKind::Destructor;
    if (!declarator.name.isEmpty() && declarator.name == className(declarator, context))
        return StatementKind::Constructor;
    return StatementKind::Function;
}

StatementAccessibility CppStatementBuilder::accessibility(
        const DeclarationInfo &declaration, const StatementBuildContext &context) const
{
    switch (declaration.accessibility) {
    case DeclarationAccessibility::Public:
        return StatementAccessibility::Public;
    case DeclarationAccessibility::Protected:
        return StatementAccessibility::Protected;
    case DeclarationAccessibility::Private:
        return StatementAccessibility::Private;
    case DeclarationAccessibility::Default:
        return context.accessibility;
    }
    return StatementAccessibility::None;
}

QString CppStatementBuilder::fullName(const DeclaratorInfo &declarator,
                                      const StatementBuildContext &context) const
{
    PStatement parent = context.parentScope;
    if (parent && parent->kind == StatementKind::Class && !declarator.qualifier.isEmpty())
        return parent->fullName + "::" + declarator.name;
    QString name;
    if (!declarator.qualifier.isEmpty())
        name = declarator.qualifier + "::";
    name += declarator.name;
    if (!declarator.globallyQualified && parent && !parent->fullName.isEmpty()) {
        QString prefix = parent->fullName + "::";
        return name.startsWith(prefix) ? name : prefix + name;
    }
    return name;
}

void CppStatementBuilder::createInlineAliases(const PStatement &statement,
                                              const StatementBuildContext &context)
{
    PStatement target = statement;
    if (target && target->kind == StatementKind::InlineAlias) {
        target = static_cast<InlineAliasStatement *>(target.get())->target.lock();
        if (!target)
            return;
    }
    PStatement scope = context.parentScope;
    while (scope && scope->kind == StatementKind::Namespace) {
        bool transparent = scope->command.isEmpty()
                || scope->declSpecifierProperties.testFlag(DeclSpecifierProperty::Inline);
        if (!transparent)
            break;
        PStatement parent = scope->parentScope.lock();
        QString fullName = !parent || parent->fullName.isEmpty()
                ? target->command : parent->fullName + "::" + target->command;
        auto alias = StatementFactory::createInlineAlias(
                    parent, target->command, fullName, target);
        alias->scope = target->scope;
        alias->accessibility = target->accessibility;
        alias->declarations = target->declarations;
        for (auto &occurrence : alias->declarations)
            occurrence.boundaryAncestor = context.boundaryAncestor;
        alias->definition = target->definition;
        alias->definition.boundaryAncestor = context.boundaryAncestor;
        alias->properties = target->properties;
        mModel.add(alias);
        if (context.fileInfo)
            context.fileInfo->addStatement(alias);
        scope = parent;
    }
}

void CppStatementBuilder::createInlineAliasesForChildren(
        const PStatement &nameSpace, const StatementBuildContext &context)
{
    StatementBuildContext childContext = context;
    childContext.parentScope = nameSpace;
    for (const PStatement &child : mModel.childrenStatements(nameSpace)) {
        if (child)
            createInlineAliases(child, childContext);
    }
}

void CppStatementBuilder::buildChildren(const DeclarationInfo &declaration,
                                        const StatementBuildContext &context,
                                        const PStatement &parent, int parentScopeIndex)
{
    StatementBuildContext childContext = context;
    childContext.parentScope = parent;
    childContext.parentScopeIndex = parentScopeIndex;
    if (parent->kind == StatementKind::Class)
        childContext.scope = StatementScope::ClassLocal;
    else if (parent->kind == StatementKind::Namespace)
        childContext.scope = StatementScope::Global;
    else
        childContext.scope = StatementScope::Local;
    childContext.accessibility = parent->kind == StatementKind::Class
            ? parent->accessibility : StatementAccessibility::None;
    for (const DeclarationInfo &child : declaration.children) {
        StatementBuildContext actualContext = childContext;
        if (!child.fileName.isEmpty())
            actualContext.fileName = child.fileName;
        if (actualContext.fileName != context.fileName) {
            actualContext.fileInfo = nullptr;
            actualContext.parentScopeIndex = -1;
        }
        build(child, actualContext);
    }
}


QList<std::weak_ptr<AbstractStatement>> CppStatementBuilder::buildNamespace(
        const DeclarationInfo &declaration, const StatementBuildContext &context)
{
    QList<std::weak_ptr<AbstractStatement>> result;
    if (declaration.declarators.isEmpty())
        return result;
    StatementBuildContext current = context;
    QStringList parts = declaration.declarators.first().name.split(
                "::", Qt::SkipEmptyParts);
    if (parts.isEmpty())
        parts.append("");
    for (const QString &part : parts) {
        DeclaratorInfo declarator = declaration.declarators.first();
        declarator.name = part;
        declarator.qualifier.clear();
        declarator.globallyQualified = false;
        PStatement statement;
        if (!part.isEmpty()) {
            const StatementMap &children = mModel.childrenStatements(current.parentScope);
            const auto range = children.equal_range(part);
            for (auto it = range.first; it != range.second; ++it) {
                const PStatement &candidate = it.value();
                if (candidate && candidate->kind == StatementKind::Namespace) {
                    statement = candidate;
                    break;
                }
            }
        }
        bool isNew = !statement;
        if (isNew) {
            statement = createStatement(declaration, declarator, current,
                                        StatementKind::Namespace);
            mModel.add(statement);
        }
        bool becameInline = declaration.specifiers.properties.testFlag(DeclSpecifierProperty::Inline)
                && !statement->declSpecifierProperties.testFlag(DeclSpecifierProperty::Inline);
        mModel.addNamespaceDeclaration(
                    statement, current.fileName, declaration.range, current.boundaryAncestor,
                    declaration.specifiers.properties.testFlag(DeclSpecifierProperty::Inline));
        if (becameInline)
            createInlineAliasesForChildren(statement, current);
        if (isNew)
            createInlineAliases(statement, current);
        if (current.fileInfo)
            current.fileInfo->addStatement(statement);
        current.parentScope = statement;
        current.scope = StatementScope::Global;
        result.clear();
        result.append(statement);
    }
    if (!result.empty()) {
        PStatement statement = result.first().lock();
        int scopeIndex = -1;
        if (context.fileInfo && declaration.bodyRange.isValid())
            scopeIndex = context.fileInfo->addScope(
                        declaration.bodyRange, statement, context.parentScopeIndex);
        buildChildren(declaration, current, statement, scopeIndex);
    }
    return result;
}

QList<std::weak_ptr<AbstractStatement>> CppStatementBuilder::buildUsing(
        const DeclarationInfo &declaration, const StatementBuildContext &context)
{
    QList<std::weak_ptr<AbstractStatement>> result;
    if (declaration.declarators.isEmpty())
        return result;
    const QString &target = declaration.declarators.first().name;
    if (declaration.usingKind == UsingDeclarationKind::Namespace
            || declaration.usingKind == UsingDeclarationKind::Enum) {
        if (isScopeStatement(context.parentScope)) {
            static_cast<ScopeStatement *>(context.parentScope.get())->usingList.insert(target);
        } else if (context.fileInfo)
            context.fileInfo->addUsing(target);
        return result;
    }

    PStatement alias = createStatement(declaration, declaration.declarators.first(), context,
                                       StatementKind::Alias);
    int separator = target.lastIndexOf("::");
    alias->command = separator >= 0 ? target.mid(separator + 2) : target;
    alias->fullName = context.parentScope && !context.parentScope->fullName.isEmpty()
            ? context.parentScope->fullName + "::" + alias->command : alias->command;
    auto *aliasStmt = static_cast<Statement *>(alias.get());
    aliasStmt->value = target;
    PStatement targetStatement = mTypeResolver.findStatement(target, context.parentScope);
    if (targetStatement) {
        if (targetStatement->kind == StatementKind::Class
                || isEnumDeclarationKind(targetStatement->kind)
                || targetStatement->kind == StatementKind::Typedef
                || targetStatement->kind == StatementKind::Alias
                || targetStatement->kind == StatementKind::Namespace) {
            aliasStmt->typeInfo.qualifiedName = targetStatement->fullName;
            aliasStmt->typeInfo.declaration = targetStatement;
        } else if (targetStatement->kind != StatementKind::InlineAlias) {
            aliasStmt->typeInfo = static_cast<const Statement *>(targetStatement.get())->typeInfo;
        }
    } else {
        aliasStmt->typeInfo.qualifiedName = target;
    }
    mModel.add(alias);
    createInlineAliases(alias, context);
    if (context.fileInfo)
        context.fileInfo->addStatement(alias);
    result.append(alias);
    return result;
}

PStatement CppStatementBuilder::createBlock(const DeclarationInfo &declaration,
                                            const StatementBuildContext &context)
{
    auto statement = StatementFactory::createBlock(
                context.parentScope, "block",
                context.parentScope && !context.parentScope->fullName.isEmpty()
                ? context.parentScope->fullName + "::block" : "block");
    statement->scope = StatementScope::Local;
    mModel.addDeclaration(statement, context.fileName, declaration.range,
                          context.boundaryAncestor, {});
    statement->properties.setFlag(StatementProperty::DummyStatement);
    statement->properties.setFlag(StatementProperty::InProject, context.inProject);
    statement->properties.setFlag(StatementProperty::InSystemHeader, context.inSystemHeader);
    return statement;
}

void CppStatementBuilder::buildLambdas(const QVector<std::shared_ptr<LambdaInfo>> &lambdas,
                                       const StatementBuildContext &context)
{
    for (const std::shared_ptr<LambdaInfo> &info : lambdas) {
        if (!info || !info->body)
            continue;
        auto lambda = StatementFactory::createLambda(
                    context.parentScope, info->command,
                    context.parentScope && !context.parentScope->fullName.isEmpty()
                    ? context.parentScope->fullName + "::" + info->command : info->command);
        lambda->scope = context.scope;
        lambda->definition = StatementOccurrence{
            context.fileName, info->range, context.boundaryAncestor, {}};
        setStatementHasDefinition(lambda, true);
        lambda->properties.setFlag(StatementProperty::DummyStatement);
        lambda->properties.setFlag(StatementProperty::InProject, context.inProject);
        lambda->properties.setFlag(StatementProperty::InSystemHeader, context.inSystemHeader);
        mModel.add(lambda);
        if (context.fileInfo)
            context.fileInfo->addStatement(lambda);

        auto call = StatementFactory::createOverloadedOperator(
                    lambda, "operator()", lambda->fullName + "::operator()");
        call->scope = StatementScope::ClassLocal;
        call->accessibility = StatementAccessibility::Public;
        call->definition = StatementOccurrence{
            context.fileName, info->range, context.boundaryAncestor, {}};
        setStatementHasDefinition(call, true);
        call->properties.setFlag(StatementProperty::OperatorOverloading);
        call->properties.setFlag(StatementProperty::Const, !info->isMutable);
        call->properties.setFlag(StatementProperty::InProject, context.inProject);
        call->properties.setFlag(StatementProperty::InSystemHeader, context.inSystemHeader);
        auto *callFn = static_cast<FunctionStatement *>(call.get());
        callFn->noexceptKind = info->noexceptKind;
        callFn->noexceptExpression = info->noexceptExpression;
        call->typeInfo = info->returnType;
        call->typeInfo.qualifiedName = info->hasTrailingReturnType
                ? info->returnType.qualifiedName : "auto";
        TypeDerivation function = TypeDerivation::function(info->parameters);
        function.qualifiers.setFlag(TypeQualifier::Const, !info->isMutable);
        callFn->parameters = info->parameters;
        call->args = renderParameterList(function, true);
        callFn->normalizedArgs = renderNormalizedParameters(function, {});
        mModel.add(call);
        if (context.fileInfo)
            context.fileInfo->addStatement(call);

        for (const ParameterInfo &parameter : info->parameters) {
            if (parameter.name.isEmpty())
                continue;
            PStatement parameterStatement = createParameter(parameter, context, call);
            mModel.add(parameterStatement);
            if (context.fileInfo)
                context.fileInfo->addStatement(parameterStatement);
        }
        int scopeIndex = -1;
        if (context.fileInfo && info->body->bodyRange.isValid()) {
            const SourceRange scopeRange{
                info->parameterRange.isValid() ? info->parameterRange.start : info->body->bodyRange.start,
                info->body->bodyRange.end};
            scopeIndex = context.fileInfo->addScope(
                        scopeRange, call, context.parentScopeIndex);
        }
        buildChildren(*info->body, context, call, scopeIndex);

        if (!info->hasTrailingReturnType) {
            if (info->returnExpression.isEmpty()) {
                call->typeInfo.qualifiedName = "void";
            } else {
                CppTokenizer returnTokenizer;
                returnTokenizer.setTokens(info->returnExpression);
                EvalResult returned = mExpressionEvaluator.evaluate(returnTokenizer, call);
                if (returned.isValid())
                    call->typeInfo = returned.type;
            }
        }
    }
}

EvalResult CppStatementBuilder::evaluateTokens(
        const TokenRange &expressionTokens, const PStatement &evaluationContext,
        CppTypeResolver::EvaluationContext &evaluation) const
{
    if (!expressionTokens.isValid() || expressionTokens.start >= expressionTokens.end)
        return {};
    if (mSessionTokens) {
        const int sliceStart = expressionTokens.start;
        const int sliceEnd = qMin(expressionTokens.end, mSessionTokens->size());
        CppTokenizer::TokenList slice;
        slice.reserve(qMax(0, sliceEnd - sliceStart));
        for (int i = sliceStart; i < sliceEnd; ++i) {
            const PreprocessedToken &u = mSessionTokens->at(i);
            CppTokenizer::Token t;
            t.kind = u.kind;
            t.text = u.text.toString();
            t.position = u.position;
            t.fileName = u.fileName;
            t.matchingBracketIndex = (u.matchingBracketIndex >= sliceStart && u.matchingBracketIndex < sliceEnd)
                    ? (u.matchingBracketIndex - sliceStart) : -1;
            slice.append(std::move(t));
        }
        return mExpressionEvaluator.evaluate(slice, {0, (int)slice.size()},
                                             evaluationContext, &evaluation);
    }
    return mExpressionEvaluator.evaluate(*mTokenizer, expressionTokens,
                                         evaluationContext, &evaluation);
}

TypeInfo CppStatementBuilder::deduceStructuredBindingType(
        const DeclarationInfo &declaration, const DeclaratorInfo &declarator,
        const PStatement &contextScope) const
{
    CppTypeResolver::EvaluationContext evaluation;
    const bool rangeFor = declaration.rangeExpressionTokens.isValid();
    PStatement rangeEvalScope = contextScope;
    if (rangeFor && rangeEvalScope)
        rangeEvalScope = rangeEvalScope->parentScope.lock();
    const TokenRange &tokens = rangeFor ? declaration.rangeExpressionTokens
                                        : declarator.initializerTokens;
    EvalResult initEval = evaluateTokens(tokens, rangeFor ? rangeEvalScope : contextScope, evaluation);
    if (!initEval.isValid())
        return {};

    auto stripReferences = [](TypeInfo type) {
        while (!type.derivations.isEmpty()
               && (type.derivations.first().kind == TypeDerivationKind::LvalueReference
                   || type.derivations.first().kind == TypeDerivationKind::RvalueReference)) {
            type.derivations.removeFirst();
        }
        return type;
    };

    TypeInfo baseType = stripReferences(initEval.type);
    if (rangeFor) {
        if (!baseType.derivations.isEmpty()
                && baseType.derivations.first().kind == TypeDerivationKind::Array) {
            baseType.derivations.removeFirst();
        } else {
            baseType = stripReferences(mTypeOperations.rangeValue(baseType, &evaluation));
        }
    }

    const int index = declarator.structuredBindingIndex;
    if (index < 0 || baseType.qualifiedName.isEmpty())
        return {};

    TypeInfo elementType;
    if (!baseType.derivations.isEmpty()
            && baseType.derivations.first().kind == TypeDerivationKind::Array) {
        elementType = baseType;
        elementType.derivations.removeFirst();
    } else {
        elementType = mTypeOperations.tupleElement(baseType, index, &evaluation);
        if (elementType.qualifiedName.isEmpty()) {
            ClassInstance instance = mTypeResolver.resolveInstance(
                        baseType, {}, contextScope, &evaluation);
            if (!instance.declaration || instance.declaration->kind != StatementKind::Class)
                return {};
            QVector<PStatement> members;
            const StatementMap &children = mModel.childrenStatements(instance.declaration);
            for (auto it = children.constBegin(); it != children.constEnd(); ++it) {
                const PStatement &child = it.value();
                if (child && child->kind == StatementKind::Variable && !statementIsStatic(child))
                    members.append(child);
            }
            std::sort(members.begin(), members.end(), [](const PStatement &a, const PStatement &b) {
                if (!(a->definition.range.start == b->definition.range.start))
                    return a->definition.range.start < b->definition.range.start;
                return a->command < b->command;
            });
            if (index >= members.count())
                return {};
            elementType = mTypeResolver.memberType(baseType, members[index]->command, &evaluation);
            if (elementType.qualifiedName.isEmpty())
                return {};
        }
    }

    elementType = stripReferences(elementType);
    elementType.qualifiers |= declaration.specifiers.type.qualifiers;
    for (int i = declarator.derivations.count() - 1; i >= 0; --i)
        elementType.derivations.prepend(declarator.derivations[i]);
    return elementType;
}

void CppStatementBuilder::collectDeductionGuide(
        const DeclarationInfo &declaration, const DeclaratorInfo &declarator,
        const StatementBuildContext &context)
{
    if (!isFunction(declarator) || declarator.derivations.first().trailingReturnType.isEmpty())
        return;
    const QString guideClassName = declarator.qualifier.isEmpty()
            ? declarator.name : declarator.qualifier + "::" + declarator.name;
    PStatement cls = mTypeResolver.findStatement(guideClassName, context.parentScope);
    if (!cls || cls->kind != StatementKind::Class)
        return;
    auto *clsStmt = static_cast<ClassStatement *>(cls.get());
    const SourcePosition pos = declaration.range.start.isValid()
            ? declaration.range.start : declarator.position;
    for (int i = clsStmt->deductionGuides.size() - 1; i >= 0; --i) {
        const DeductionGuideInfo &old = clsStmt->deductionGuides.at(i);
        if (old.fileName == context.fileName && old.position == pos)
            clsStmt->deductionGuides.remove(i);
    }
    DeductionGuideInfo info;
    info.templateParameters = declaration.templateParameters;
    info.parameters = declarator.derivations.first().parameters;
    info.trailingReturnType = declarator.derivations.first().trailingReturnType;
    info.fileName = context.fileName;
    info.boundaryAncestor = context.boundaryAncestor;
    info.position = pos;
    clsStmt->deductionGuides.append(std::move(info));
}

TypeInfo CppStatementBuilder::deduceClassTemplateType(
        const PStatement &classStatement, const TokenRange &initializerTokens,
        const PStatement &contextScope) const
{
    const auto *classStmt = static_cast<const Statement *>(classStatement.get());
    CppTypeResolver::EvaluationContext evaluation;
    QVector<TypeInfo> arguments = evaluateInitializerArgumentTypes(
                initializerTokens, contextScope, evaluation);
    if (arguments.isEmpty())
        return {};

    QList<PStatement> guideCandidates;
    PStatement namespaceScope = classStatement->parentScope.lock();
    const QString classBaseName = withoutTemplateArguments(classStatement->fullName);
    TypeInfo implicitReturn;
    implicitReturn.qualifiedName = classBaseName;
    implicitReturn.qualifiedNameText = classBaseName;
    implicitReturn.declaration = classStatement;
    for (const TemplateParameterInfo &tp : classStmt->templateParameters) {
        if (tp.kind == TemplateParameterKind::Type) {
            TypeInfo paramType;
            paramType.qualifiedName = tp.name;
            paramType.qualifiedNameText = tp.name;
            implicitReturn.templateArguments.append(TemplateArgument::fromType(paramType));
        } else {
            implicitReturn.templateArguments.append(TemplateArgument::fromConstant(tp.name));
        }
    }

    const StatementMap &children = mModel.childrenStatements(classStatement);
    for (auto it = children.constBegin(); it != children.constEnd(); ++it) {
        const PStatement &child = it.value();
        if (!child || child->kind != StatementKind::Constructor || !isFunctionStatement(child))
            continue;
        const auto *ctorFn = static_cast<const FunctionStatement *>(child.get());
        const auto *ctorBase = static_cast<const Statement *>(child.get());
        const int ctorOwnCount = qBound(0, ctorBase->functionTemplateParameterCount,
                                        int(ctorBase->templateParameters.count()));
        PStatement guide = StatementFactory::create(StatementKind::Function, namespaceScope,
                                                    classStatement->command,
                                                    classStatement->fullName);
        auto *guideFn = static_cast<FunctionStatement *>(guide.get());
        auto *guideBase = static_cast<Statement *>(guide.get());
        guideBase->templateParameters = classStmt->templateParameters;
        if (ctorOwnCount > 0) {
            guideBase->templateParameters += ctorBase->templateParameters.mid(
                        ctorBase->templateParameters.count() - ctorOwnCount);
        }
        guideBase->functionTemplateParameterCount = ctorOwnCount;
        guideBase->inheritedDefaultArgumentTexts = classStmt->inheritedDefaultArgumentTexts;
        guideBase->normalizedArgs = ctorBase->normalizedArgs;
        guideBase->typeInfo = implicitReturn;
        guideFn->parameters = ctorFn->parameters;
        guideCandidates.append(guide);
    }

    const auto *cls = static_cast<const ClassStatement *>(classStatement.get());
    for (const DeductionGuideInfo &g : cls->deductionGuides) {
        PStatement guide = StatementFactory::create(StatementKind::Function, namespaceScope,
                                                    classStatement->command,
                                                    classStatement->fullName);
        auto *guideFn = static_cast<FunctionStatement *>(guide.get());
        auto *guideBase = static_cast<Statement *>(guide.get());
        guideBase->templateParameters = g.templateParameters;
        guideBase->functionTemplateParameterCount = int(g.templateParameters.count());
        guideFn->parameters = g.parameters;
        guideFn->trailingReturnType = g.trailingReturnType;
        guideCandidates.append(guide);
    }

    return mTypeOperations.deducedClassTemplateType(guideCandidates, arguments,
                                                    &evaluation);
}

QVector<TypeInfo> CppStatementBuilder::evaluateInitializerArgumentTypes(
        const TokenRange &tokens, const PStatement &contextScope,
        CppTypeResolver::EvaluationContext &evaluation) const
{
    QVector<TypeInfo> result;
    CppTokenizer::TokenList slice;
    const int begin = tokens.start;
    const int end = mSessionTokens ? qMin(tokens.end, mSessionTokens->size())
                                   : qMin(tokens.end, mTokenizer ? mTokenizer->tokenCount() : 0);
    if (begin < 0 || end <= begin)
        return result;
    slice.reserve(end - begin);
    if (mSessionTokens) {
        for (int i = begin; i < end; ++i) {
            const PreprocessedToken &u = mSessionTokens->at(i);
            CppTokenizer::Token t;
            t.kind = u.kind;
            t.text = u.text.toString();
            t.position = u.position;
            t.fileName = u.fileName;
            t.matchingBracketIndex = (u.matchingBracketIndex >= begin && u.matchingBracketIndex < end)
                    ? (u.matchingBracketIndex - begin) : -1;
            slice.append(std::move(t));
        }
    } else if (mTokenizer) {
        const CppTokenizer::TokenList &all = mTokenizer->tokens();
        for (int i = begin; i < end; ++i) {
            CppTokenizer::Token t = all.at(i);
            t.matchingBracketIndex = (t.matchingBracketIndex >= begin && t.matchingBracketIndex < end)
                    ? (t.matchingBracketIndex - begin) : -1;
            slice.append(std::move(t));
        }
    }
    if (slice.isEmpty())
        return result;

    int innerStart = 0;
    int innerEnd = slice.size();
    if ((slice.first().text == QLatin1String("{") || slice.first().text == QLatin1String("("))
            && slice.first().matchingBracketIndex == slice.size() - 1) {
        innerStart = 1;
        innerEnd = slice.size() - 1;
    }
    if (innerStart >= innerEnd)
        return result;

    bool ok = true;
    int argStart = innerStart;
    int angleDepth = 0;
    for (int i = innerStart; i < innerEnd && ok; ++i) {
        const QString &txt = slice[i].text;
        if (txt == QLatin1String("(") || txt == QLatin1String("[") || txt == QLatin1String("{")) {
            const int close = slice[i].matchingBracketIndex;
            if (close >= i && close < innerEnd) {
                i = close;
                continue;
            }
        }
        if (txt == QLatin1String("<")) {
            ++angleDepth;
        } else if (txt == QLatin1String(">")) {
            angleDepth = qMax(0, angleDepth - 1);
        } else if (txt == QLatin1String(",") && angleDepth == 0) {
            if (argStart >= i) {
                ok = false;
                break;
            }
            EvalResult r = mExpressionEvaluator.evaluate(slice, {argStart, i},
                                                         contextScope, &evaluation);
            if (!r.isValid()) {
                ok = false;
                break;
            }
            result.append(r.type);
            argStart = i + 1;
        }
    }
    if (ok && argStart < innerEnd) {
        EvalResult r = mExpressionEvaluator.evaluate(slice, {argStart, innerEnd},
                                                     contextScope, &evaluation);
        if (r.isValid())
            result.append(r.type);
        else
            ok = false;
    } else if (ok && argStart == innerEnd) {
        ok = false;
    }
    if (!ok)
        result.clear();
    return result;
}

TypeInfo CppStatementBuilder::deduceAutoType(TypeInfo initializerType,
                                             const DeclaratorInfo &declarator,
                                             const DeclSpecifierInfo &specifiers) const
{
    if (declarator.derivations.isEmpty()) {
        while (!initializerType.derivations.isEmpty()
                && (initializerType.derivations.first().kind == TypeDerivationKind::LvalueReference
                    || initializerType.derivations.first().kind == TypeDerivationKind::RvalueReference))
            initializerType.derivations.removeFirst();
        initializerType.qualifiers = TypeQualifier::None;
    }
    QVector<TypeDerivation> additions = declarator.derivations;
    if (!initializerType.derivations.isEmpty() && !additions.isEmpty()
            && (initializerType.derivations.first().kind == TypeDerivationKind::LvalueReference
                || initializerType.derivations.first().kind == TypeDerivationKind::RvalueReference)
            && (additions.first().kind == TypeDerivationKind::LvalueReference
                || additions.first().kind == TypeDerivationKind::RvalueReference)) {
        bool rvalue = initializerType.derivations.first().kind == TypeDerivationKind::RvalueReference
                && additions.first().kind == TypeDerivationKind::RvalueReference;
        initializerType.derivations.first().kind = rvalue
                ? TypeDerivationKind::RvalueReference : TypeDerivationKind::LvalueReference;
        additions.removeFirst();
    }
    initializerType.derivations += additions;
    initializerType.qualifiers |= specifiers.type.qualifiers;
    return initializerType;
}
