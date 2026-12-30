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
#include "cpptyperesolver.h"
#include "cppdeclarationparser.h"
#include "cpptokencursor.h"
#include "preprocessedtoken.h"
#include "cppexpressionevaluator.h"
#include <qsynedit/cppidentifier.h>

#include <QDebug>
#include <QElapsedTimer>
#include <QStack>
#include <algorithm>
#include <limits>

namespace {
struct ResolverProfileScope;

struct ResolverProfile {
    bool enabled = qEnvironmentVariableIsSet("REDPANDA_PARSER_PROFILE");
    const bool traceEnabled = qEnvironmentVariableIsSet("REDPANDA_PARSER_TRACE");
    qint64 resolveTypeNs = 0;
    qint64 parseSegmentsNs = 0;
    qint64 classInstanceNs = 0;
    qint64 specializationNs = 0;
    qint64 memberLookupNs = 0;
    qint64 declarationLookupNs = 0;
    qint64 parseTypeTextNs = 0;
    qint64 resolveTypeCalls = 0;
    qint64 parseSegmentsCalls = 0;
    qint64 classInstanceCalls = 0;
    qint64 specializationCalls = 0;
    qint64 memberLookupCalls = 0;
    qint64 declarationLookupCalls = 0;
    qint64 parseTypeTextCalls = 0;
    qint64 keyTextNs = 0;
    qint64 keyTextCalls = 0;
    qint64 segmentsNs = 0;
    qint64 segmentsCalls = 0;
    qint64 bindingsNs = 0;
    qint64 bindingsCalls = 0;
    qint64 materializeNs = 0;
    qint64 materializeCalls = 0;
    qint64 namespaceLookupNs = 0;
    qint64 namespaceLookupCalls = 0;
    qint64 declarationRemainderNs = 0;
    qint64 declarationRemainderCalls = 0;
    qint64 memberDeclarationNs = 0;
    qint64 memberDeclarationCalls = 0;
    qint64 memberDfsNs = 0;
    qint64 memberDfsCalls = 0;
    qint64 memberCacheNs = 0;
    qint64 memberCacheCalls = 0;
    QHash<QString, qint64> declarationTrace;
    QHash<QString, qint64> memberDeclarationTrace;
    QHash<QString, qint64> resolveTypeTrace;
    QHash<QString, qint64> tokenizeOriginTrace;
    QHash<QString, qint64> specializationTrace;
    QHash<QString, qint64> bindingTrace;
    QHash<QString, qint64> argumentTrace;
    QHash<QString, qint64> functionTrace;
    QHash<QString, qint64> memberTrace;
    QHash<QString, qint64> resolveOriginTrace;
    QHash<QString, qint64> syntaxAttemptTrace;
    QHash<QString, qint64> specializationAttemptTrace;
    QHash<const char *, qint64> selfNs;
    ResolverProfileScope *activeScope = nullptr;
    QStringList resolveOriginStack;
    void reset()
    {
        resolveTypeNs = parseSegmentsNs = classInstanceNs = specializationNs = 0;
        memberLookupNs = declarationLookupNs = parseTypeTextNs = 0;
        resolveTypeCalls = parseSegmentsCalls = classInstanceCalls = specializationCalls = 0;
        memberLookupCalls = declarationLookupCalls = parseTypeTextCalls = 0;
        keyTextNs = keyTextCalls = segmentsNs = segmentsCalls = 0;
        bindingsNs = bindingsCalls = materializeNs = materializeCalls = 0;
        namespaceLookupNs = namespaceLookupCalls = 0;
        declarationRemainderNs = declarationRemainderCalls = 0;
        memberDeclarationNs = memberDeclarationCalls = 0;
        memberDfsNs = memberDfsCalls = 0;
        memberCacheNs = memberCacheCalls = 0;
        declarationTrace.clear();
        memberDeclarationTrace.clear();
        resolveTypeTrace.clear();
        tokenizeOriginTrace.clear();
        specializationTrace.clear();
        bindingTrace.clear();
        argumentTrace.clear();
        functionTrace.clear();
        memberTrace.clear();
        resolveOriginTrace.clear();
        syntaxAttemptTrace.clear();
        specializationAttemptTrace.clear();
        selfNs.clear();
        activeScope = nullptr;
        resolveOriginStack.clear();
    }
    ~ResolverProfile()
    {
        if (enabled) {
            qWarning() << "RESOLVER_PROFILE resolveType" << resolveTypeNs / 1000000.0 << resolveTypeCalls
                       << "parseSegments" << parseSegmentsNs / 1000000.0 << parseSegmentsCalls
                       << "classInstance" << classInstanceNs / 1000000.0 << classInstanceCalls
                       << "specialization" << specializationNs / 1000000.0 << specializationCalls
                       << "memberLookup" << memberLookupNs / 1000000.0 << memberLookupCalls
                       << "declarationLookup" << declarationLookupNs / 1000000.0 << declarationLookupCalls
                       << "parseTypeText" << parseTypeTextNs / 1000000.0 << parseTypeTextCalls
                       << "keyText" << keyTextNs / 1000000.0 << keyTextCalls
                       << "segments" << segmentsNs / 1000000.0 << segmentsCalls
                       << "bindings" << bindingsNs / 1000000.0 << bindingsCalls
                       << "materialize" << materializeNs / 1000000.0 << materializeCalls;
            qWarning() << "RESOLVER_DETAIL namespaceLookup" << namespaceLookupNs / 1000000.0
                       << namespaceLookupCalls << "declarationRemainder"
                       << declarationRemainderNs / 1000000.0 << declarationRemainderCalls
                       << "memberDeclaration" << memberDeclarationNs / 1000000.0
                       << memberDeclarationCalls << "memberDfs"
                       << memberDfsNs / 1000000.0 << memberDfsCalls
                       << "memberCache" << memberCacheNs / 1000000.0 << memberCacheCalls;
            for (auto it = selfNs.constBegin(); it != selfNs.constEnd(); ++it)
                qWarning().noquote() << "RESOLVER_SELF" << it.key() << it.value() / 1000000.0;
        }
        for (auto it = declarationTrace.constBegin(); it != declarationTrace.constEnd(); ++it)
            qWarning().noquote() << "FIND_DECLARATION" << it.value()
                                 << it.key().toUtf8().toBase64();
        for (auto it = memberDeclarationTrace.constBegin(); it != memberDeclarationTrace.constEnd(); ++it)
            qWarning().noquote() << "MEMBER_DECLARATION" << it.value()
                                 << it.key().toUtf8().toBase64();
        for (auto it = resolveTypeTrace.constBegin(); it != resolveTypeTrace.constEnd(); ++it)
            qWarning().noquote() << "RESOLVE_TYPE" << it.value()
                                 << it.key().toUtf8().toBase64();
        for (auto it = tokenizeOriginTrace.constBegin(); it != tokenizeOriginTrace.constEnd(); ++it)
            qWarning().noquote() << "TOKENIZE_ORIGIN" << it.value() << it.key();
        for (auto it = specializationTrace.constBegin(); it != specializationTrace.constEnd(); ++it)
            qWarning().noquote() << "SELECT_SPECIALIZATION" << it.value()
                                 << it.key().toUtf8().toBase64();
        auto outputTrace = [](const char *label, const QHash<QString, qint64> &trace) {
            for (auto it = trace.constBegin(); it != trace.constEnd(); ++it)
                qWarning().noquote() << label << it.value() << it.key().toUtf8().toBase64();
        };
        outputTrace("DECLARATION_BINDINGS", bindingTrace);
        outputTrace("RESOLVE_ARGUMENT", argumentTrace);
        outputTrace("FUNCTION_CANDIDATE", functionTrace);
        outputTrace("MEMBER_CANDIDATES", memberTrace);
        outputTrace("RESOLVE_ORIGIN", resolveOriginTrace);
        outputTrace("SYNTAX_ATTEMPT", syntaxAttemptTrace);
        outputTrace("SPECIALIZATION_ATTEMPT", specializationAttemptTrace);
    }
};

ResolverProfile resolverProfile;

QString lookupKeyText(const LookupKey &key)
{
    return QString::number(reinterpret_cast<quintptr>(key.scope), 16) + "|" + key.name + "|"
            + (key.typesOnly ? "types" : "all");
}

QString substituteIdentifier(QString text, const QString &name, const QString &replacement)
{
    CppTokenizer tokenizer;
    tokenizer.tokenize({text});
    for (int i = tokenizer.tokenCount() - 1; i >= 0; --i) {
        const auto &token = tokenizer[i];
        if (token.kind == CppTokenizer::TokenKind::Identifier && token.text == name)
            text.replace(token.position.column, name.size(), replacement);
    }
    return text;
}

void traceEvent(QHash<QString, qint64> &trace, const QString &key)
{
    if (resolverProfile.traceEnabled)
        ++trace[key];
}

void traceSyntaxAttempt(const QString &operation, const QString &text, bool cacheHit)
{
    if (resolverProfile.traceEnabled) {
        QString origin = resolverProfile.resolveOriginStack.isEmpty()
                ? "external" : resolverProfile.resolveOriginStack.join(">");
        QString key = origin + "|" + operation + "|" + (cacheHit ? "hit" : "miss") + "|" + text;
        ++resolverProfile.syntaxAttemptTrace[key];
    }
}

void traceTokenizeOrigin(const QString &origin)
{
    if (resolverProfile.traceEnabled)
        ++resolverProfile.tokenizeOriginTrace[origin];
}

void traceSpecialization(const QString &name)
{
    if (resolverProfile.traceEnabled)
        ++resolverProfile.specializationTrace[name];
}

void traceDeclaration(const QString &name, const PStatement &context, bool typesOnly)
{
    if (resolverProfile.traceEnabled) {
        QString key = (context ? context->fullName : QString()) + "|" + name
                + "|" + (typesOnly ? "types" : "all");
        ++resolverProfile.declarationTrace[key];
    }
}

void traceResolveType(const QString &text, const PStatement &context,
                      const PTemplateBindingFrame &bindings)
{
    if (resolverProfile.traceEnabled) {
        QString origin = resolverProfile.resolveOriginStack.isEmpty()
                ? "external" : resolverProfile.resolveOriginStack.join(">");
        QString key = (context ? context->fullName : QString()) + "|"
                + (bindings && bindings->owner ? bindings->owner->fullName : QString()) + "|"
                + origin + "|" + text;
        ++resolverProfile.resolveTypeTrace[key];
        ++resolverProfile.resolveOriginTrace[origin];
    }
}

struct ResolveOriginScope {
    explicit ResolveOriginScope(const char *name)
        : active(resolverProfile.traceEnabled)
    {
        if (active)
            resolverProfile.resolveOriginStack.append(QLatin1String(name));
    }
    template<typename NameFunc>
    explicit ResolveOriginScope(NameFunc &&makeName)
        : active(resolverProfile.traceEnabled)
    {
        if (active)
            resolverProfile.resolveOriginStack.append(makeName());
    }
    ~ResolveOriginScope()
    {
        if (active)
            resolverProfile.resolveOriginStack.removeLast();
    }
    bool active;
};

struct ResolverProfileScope {
    ResolverProfileScope(qint64 &elapsed, qint64 &calls, const char *label)
        : elapsed(elapsed), calls(calls), label(label)
    {
        if (resolverProfile.enabled) {
            ++calls;
            parent = resolverProfile.activeScope;
            resolverProfile.activeScope = this;
            timer.start();
        }
    }
    ~ResolverProfileScope()
    {
        if (resolverProfile.enabled) {
            qint64 own = timer.nsecsElapsed();
            elapsed += own;
            resolverProfile.selfNs[label] += own - childNs;
            if (parent)
                parent->childNs += own;
            resolverProfile.activeScope = parent;
        }
    }
    qint64 &elapsed;
    qint64 &calls;
    const char *label;
    ResolverProfileScope *parent = nullptr;
    qint64 childNs = 0;
    QElapsedTimer timer;
};

QString profiledTypeString(const TypeInfo &type)
{
    ResolverProfileScope profileScope(resolverProfile.keyTextNs, resolverProfile.keyTextCalls,
                                      "typeToString");
    return type.toString();
}

bool isBuiltinTypeName(const QString &name)
{
    static const QSet<QString> names{
        "void", "bool", "char", "signed char", "unsigned char", "wchar_t", "char8_t",
        "char16_t", "char32_t", "short", "short int", "signed short", "signed short int",
        "unsigned short", "unsigned short int", "int", "signed", "signed int", "unsigned",
        "unsigned int", "long", "long int", "signed long", "signed long int", "unsigned long",
        "unsigned long int", "long long", "long long int", "signed long long",
        "signed long long int", "unsigned long long", "unsigned long long int", "float",
        "double", "long double", "__int128", "signed __int128", "unsigned __int128",
        "__int128 signed", "__int128 unsigned", "__float128"
    };
    if (names.contains(name))
        return true;
    QString simplified = name.simplified();
    if (simplified.startsWith("__complex__ "))
        simplified = simplified.mid(12) + " _Complex";
    else if (simplified.startsWith("_Complex "))
        simplified = simplified.mid(9) + " _Complex";
    else if (simplified.endsWith(" __complex__"))
        simplified = simplified.left(simplified.size() - 12) + " _Complex";
    if (simplified.endsWith(" _Complex"))
        return isBuiltinTypeName(simplified.left(simplified.size() - 9));
    return names.contains(simplified);
}

bool isBuiltinType(const TypeInfo &type)
{
    return type.templateArguments.isEmpty() && isBuiltinTypeName(type.qualifiedName);
}

TypeInfo applyTypeBuiltin(const QString &name, TypeInfo result)
{
    auto removeTopReference = [](TypeInfo &type) {
        if (!type.derivations.isEmpty()
                && (type.derivations.first().kind == TypeDerivationKind::LvalueReference
                    || type.derivations.first().kind == TypeDerivationKind::RvalueReference)) {
            type.derivations.removeFirst();
        }
    };
    auto clearCv = [](TypeInfo &type) {
        if (!type.derivations.isEmpty()) {
            const TypeDerivationKind outer = type.derivations.first().kind;
            if (outer == TypeDerivationKind::Pointer || outer == TypeDerivationKind::MemberPointer) {
                type.derivations.first().qualifiers &=
                        ~(TypeQualifier::Const | TypeQualifier::Volatile);
                type.qualifiedNameText = type.qualifiedName;
                return;
            }
            if (outer == TypeDerivationKind::LvalueReference
                    || outer == TypeDerivationKind::RvalueReference)
                return;
        }
        type.qualifiers &= ~(TypeQualifier::Const | TypeQualifier::Volatile);
        while (type.qualifiedName.startsWith("const ")
               || type.qualifiedName.startsWith("volatile ")) {
            type.qualifiedName.remove(0, type.qualifiedName.startsWith("const ") ? 6 : 9);
        }
        while (type.qualifiedName.endsWith(" const")
               || type.qualifiedName.endsWith(" volatile")) {
            type.qualifiedName.chop(type.qualifiedName.endsWith(" const") ? 6 : 9);
        }
        type.qualifiedNameText = type.qualifiedName;
    };
    if (name == "add_lvalue_reference" || name == "__add_lvalue_reference"
            || name == "add_rvalue_reference" || name == "__add_rvalue_reference") {
        if (result.derivations.isEmpty()
                && (result.qualifiedName == "void" || result.qualifiedName == "const void"
                    || result.qualifiedName == "volatile void"
                    || result.qualifiedName == "const volatile void")) {
            result.qualifiedNameText = result.qualifiedName;
            return result;
        }
        const bool addingLvalue = name == "add_lvalue_reference" || name == "__add_lvalue_reference";
        bool hasRef = !result.derivations.isEmpty()
                && (result.derivations.first().kind == TypeDerivationKind::LvalueReference
                    || result.derivations.first().kind == TypeDerivationKind::RvalueReference);
        bool existingLvalue = hasRef
                && result.derivations.first().kind == TypeDerivationKind::LvalueReference;
        removeTopReference(result);
        result.derivations.prepend(existingLvalue || addingLvalue
                                   ? TypeDerivation::lvalueReference()
                                   : TypeDerivation::rvalueReference());
    } else if (name == "add_pointer" || name == "__add_pointer") {
        removeTopReference(result);
        result.derivations.prepend(TypeDerivation::pointer());
    } else if (name == "remove_reference" || name == "__remove_reference_t"
               || name == "__remove_reference") {
        removeTopReference(result);
    } else if (name == "remove_cv" || name == "__remove_cv" || name == "__remove_cv_t") {
        clearCv(result);
    } else if (name == "__remove_cvref") {
        removeTopReference(result);
        clearCv(result);
    } else if ((name == "remove_extent" || name == "__remove_extent")
               && !result.derivations.isEmpty()
               && result.derivations.first().kind == TypeDerivationKind::Array) {
        result.derivations.removeFirst();
    } else if (name == "__remove_all_extents") {
        while (!result.derivations.isEmpty()
               && result.derivations.first().kind == TypeDerivationKind::Array) {
            result.derivations.removeFirst();
        }
    } else if (name == "__remove_pointer"
               && !result.derivations.isEmpty()
               && result.derivations.first().kind == TypeDerivationKind::Pointer) {
        result.derivations.removeFirst();
    } else if (name == "__decay") {
        removeTopReference(result);
        if (!result.derivations.isEmpty()
                && result.derivations.first().kind == TypeDerivationKind::Array) {
            result.derivations.removeFirst();
            result.derivations.prepend(TypeDerivation::pointer());
        } else if (!result.derivations.isEmpty()
                   && result.derivations.first().kind == TypeDerivationKind::Function) {
            result.derivations.prepend(TypeDerivation::pointer());
        } else {
            clearCv(result);
        }
    }
    result.qualifiedNameText = result.qualifiedName;
    return result;
}

const QStringList &typeBuiltinsForCompiler(CppCompilerType compilerType)
{
    static const QStringList gcc{
        "__add_lvalue_reference", "__add_rvalue_reference", "__add_pointer",
        "__remove_extent", "__remove_reference", "__remove_cv", "__remove_cvref",
        "__remove_pointer", "__remove_all_extents", "__decay"
    };
    static const QStringList clang{
        "__add_lvalue_reference", "__add_rvalue_reference", "__add_pointer",
        "__remove_extent", "__remove_reference_t", "__remove_cv", "__remove_cv_t"
    };
    return compilerType == CppCompilerType::Clang ? clang : gcc;
}

const QStringList &constantBuiltinsForCompiler(CppCompilerType compilerType)
{
    static const QStringList gcc{
        "__is_array(", "__is_constructible(", "__is_pointer(", "__is_reference(",
        "__is_const(", "__is_volatile(", "__is_function(", "__is_object(", "__is_convertible(",
        "__array_rank(", "__is_member_pointer(", "__is_member_object_pointer(",
        "__is_member_function_pointer("
    };
    static const QStringList clang{
        "__is_array(", "__is_constructible(", "__is_trivially_destructible(",
        "__is_trivially_constructible(", "__is_trivially_assignable(", "__is_trivially_copyable("
    };
    return compilerType == CppCompilerType::Clang ? clang : gcc;
}

const QSet<QString> &constantTraitsForCompiler(CppCompilerType compilerType)
{
    static const QSet<QString> gcc{
        "integral_constant", "is_array", "is_void", "is_reference", "is_final",
        "is_lvalue_reference", "is_rvalue_reference", "is_convertible",
        "is_trivially_destructible", "is_trivially_constructible",
        "is_trivially_default_constructible", "is_trivially_copy_constructible",
        "is_trivially_move_constructible", "is_trivially_assignable",
        "is_trivially_copy_assignable", "is_trivially_move_assignable", "is_trivially_copyable",
        "is_assignable", "is_copy_assignable", "is_move_assignable",
        "__is_nothrow_invocable", "is_nothrow_invocable", "__and_", "__or_", "__not_",
        "__is_fast_hash", "__all"
    };
    static const QSet<QString> clang{
        "integral_constant", "is_array", "is_void", "is_reference", "is_final",
        "is_lvalue_reference", "is_rvalue_reference", "is_convertible", "__has_iterator_typedefs",
        "is_trivially_destructible", "is_trivially_constructible",
        "is_trivially_default_constructible", "is_trivially_copy_constructible",
        "is_trivially_move_constructible", "is_trivially_assignable",
        "is_trivially_copy_assignable", "is_trivially_move_assignable", "is_trivially_copyable",
        "is_copy_constructible", "is_move_constructible", "is_default_constructible",
        "__is_nothrow_invocable", "is_nothrow_invocable", "__and_", "__or_", "__not_",
        "__is_fast_hash", "__all"
    };
    return compilerType == CppCompilerType::Clang ? clang : gcc;
}

const QSet<QString> &typeTraitsForCompiler(CppCompilerType compilerType)
{
    static const QSet<QString> gcc{
        "add_lvalue_reference", "add_rvalue_reference", "add_pointer",
        "remove_extent", "remove_reference", "remove_cv"
    };
    static const QSet<QString> clang{
        "add_lvalue_reference", "add_rvalue_reference", "add_pointer",
        "remove_extent", "remove_reference", "remove_cv"
    };
    return compilerType == CppCompilerType::Clang ? clang : gcc;
}

bool isAlias(const PStatement &statement)
{
    return statement && (statement->kind == StatementKind::Alias
                         || statement->kind == StatementKind::InlineAlias
                         || statement->kind == StatementKind::Typedef);
}

void inheritDisplayAliases(const TypeInfo &source, TypeInfo &target)
{
    if (!target.aliasDeclaration.lock())
        target.aliasDeclaration = source.aliasDeclaration.lock();
    int count = qMin(source.templateArguments.count(), target.templateArguments.count());
    for (int i = 0; i < count; ++i) {
        if (source.templateArguments[i].kind == TemplateArgumentKind::Type
                && target.templateArguments[i].kind == TemplateArgumentKind::Type
                && source.templateArguments[i].type && target.templateArguments[i].type) {
            inheritDisplayAliases(*source.templateArguments[i].type,
                                  *target.templateArguments[i].type);
        }
    }
}

bool isTypeDeclaration(const PStatement &statement)
{
    if (!statement)
        return false;
    switch (statement->kind) {
    case StatementKind::Namespace:
    case StatementKind::NamespaceAlias:
    case StatementKind::Class:
    case StatementKind::EnumType:
    case StatementKind::EnumClassType:
    case StatementKind::Typedef:
    case StatementKind::Alias:
    case StatementKind::InlineAlias:
        return true;
    default:
        return false;
    }
}

PStatement matchElaboratedDeclaration(
        const PStatement &statement, ElaboratedTypeKind kind)
{
    if (kind == ElaboratedTypeKind::None)
        return statement;
    if (!statement)
        return {};
    if (kind == ElaboratedTypeKind::Enum) {
        return isEnumDeclarationKind(statement->kind) ? statement : PStatement();
    }
    if (statement->kind != StatementKind::Class)
        return {};
    ClassKey classKey = static_cast<const ClassStatement *>(statement.get())->classKey;
    if (kind == ElaboratedTypeKind::Union)
        return classKey == ClassKey::Union ? statement : PStatement();
    return classKey != ClassKey::Union ? statement : PStatement();
}

bool isInvocable(const PStatement &statement)
{
    if (!statement)
        return false;
    switch (statement->kind) {
    case StatementKind::Function:
    case StatementKind::Constructor:
    case StatementKind::OverloadedOperator:
    case StatementKind::LiteralOperator:
        return true;
    default:
        return false;
    }
}

bool dependsOnTemplateParameters(const TypeInfo &type, const QSet<QString> &parameters)
{
    const QStringList nameSegments = splitQualifiedName(type.qualifiedNameText);
    if (nameSegments.count() == 1) {
        QString firstName = type.qualifiedName;
        for (const QString &keyword : {QString("typename"), QString("class"), QString("struct"),
                                       QString("union"), QString("enum")}) {
            if (firstName.startsWith(keyword + ' '))
                firstName = firstName.mid(keyword.length()).trimmed();
        }
        if (parameters.contains(firstName))
            return true;
    }
    const bool deducibleTemplate = !nameSegments.isEmpty()
            && nameSegments.last().contains('<');
    if (deducibleTemplate) {
        const QString &segment = nameSegments.last();
        CppTokenizer tokenizer;
        tokenizer.tokenize({segment.mid(segment.indexOf('<'))});
        for (const CppTokenizer::Token &token : tokenizer.tokens()) {
            if (token.kind == CppTokenizer::TokenKind::Identifier
                    && parameters.contains(token.text)) {
                return true;
            }
        }
    }
    if (type.qualifiedNameText.isEmpty() || deducibleTemplate) {
        for (const TemplateArgument &argument : type.templateArguments) {
            if (argument.kind == TemplateArgumentKind::Type && argument.type) {
                if (dependsOnTemplateParameters(*argument.type, parameters))
                    return true;
            } else if (argument.kind == TemplateArgumentKind::NonType
                       && parameters.contains(argument.constantExpression.trimmed())) {
                return true;
            }
        }
    }
    for (const TypeDerivation &derivation : type.derivations) {
        if (derivation.kind == TypeDerivationKind::MemberPointer
                && parameters.contains(derivation.memberClass)) {
            return true;
        }
        if (derivation.kind == TypeDerivationKind::Array
                && parameters.contains(derivation.text.trimmed())) {
            return true;
        }
        if (derivation.kind == TypeDerivationKind::Function) {
            for (const ParameterInfo &parameter : derivation.parameters) {
                if (parameter.type
                        && dependsOnTemplateParameters(*parameter.type, parameters)) {
                    return true;
                }
            }
        }
    }
    return false;
}

TypeInfo invocableReturnType(const PStatement &statement)
{
    if (!isFunctionStatement(statement))
        return {};
    const auto *normal = static_cast<const FunctionStatement *>(statement.get());
    if (statement->kind == StatementKind::Constructor) {
        PStatement parent = statement->parentScope.lock();
        if (!parent)
            return {};
        TypeInfo result;
        result.qualifiedName = parent->fullName;
        result.declaration = parent;
        return result;
    }
    TypeInfo result = normal->typeInfo;
    if (result.qualifiedName == "auto" && !normal->trailingReturnType.isEmpty()) {
        result.qualifiedName = normal->trailingReturnType;
        result.qualifiedNameText = normal->trailingReturnType;
        result.declaration.reset();
    }
    return result;
}

PStatement invocableReturnContext(const PStatement &statement)
{
    return isFunctionStatement(statement)
            && !static_cast<const FunctionStatement *>(statement.get())->trailingReturnType.isEmpty()
            ? statement : (statement ? statement->parentScope.lock() : PStatement());
}

template <typename T>
struct ResolutionGuard {
    ResolutionGuard(QSet<T> &active, const T &key) : active(active), key(key) {
        active.insert(key);
    }
    ~ResolutionGuard() {
        active.remove(key);
    }
    QSet<T> &active;
    T key;
};

void appendConstraintToken(QString &target, const QString &text)
{
    if (!target.isEmpty() && !text.isEmpty()
            && isCppIdPartChar(target.back())
            && isCppIdPartChar(text.front())) {
        target += ' ';
    }
    target += text;
}

ConstraintSatisfaction constraintAnd(ConstraintSatisfaction left, ConstraintSatisfaction right)
{
    if (left == ConstraintSatisfaction::Unsatisfied || right == ConstraintSatisfaction::Unsatisfied)
        return ConstraintSatisfaction::Unsatisfied;
    if (left == ConstraintSatisfaction::Satisfied && right == ConstraintSatisfaction::Satisfied)
        return ConstraintSatisfaction::Satisfied;
    return ConstraintSatisfaction::Unknown;
}

ConstraintSatisfaction constraintOr(ConstraintSatisfaction left, ConstraintSatisfaction right)
{
    if (left == ConstraintSatisfaction::Satisfied || right == ConstraintSatisfaction::Satisfied)
        return ConstraintSatisfaction::Satisfied;
    if (left == ConstraintSatisfaction::Unsatisfied && right == ConstraintSatisfaction::Unsatisfied)
        return ConstraintSatisfaction::Unsatisfied;
    return ConstraintSatisfaction::Unknown;
}

class ConstraintParser {
public:
    using AtomEvaluator = std::function<ConstraintSatisfaction(const QString &)>;

    ConstraintParser(const QString &text, const AtomEvaluator &evaluateAtom)
        : mEvaluateAtom(evaluateAtom)
    {
        mTokenizer.tokenize(text.split('\n'));
    }

    ConstraintSatisfaction evaluate()
    {
        ConstraintSatisfaction result = parseOr();
        return mIndex == mTokenizer.tokenCount() ? result : ConstraintSatisfaction::Unknown;
    }

private:
    ConstraintSatisfaction parseOr()
    {
        ConstraintSatisfaction result = parseAnd();
        while (consume("||"))
            result = constraintOr(result, parseAnd());
        return result;
    }

    ConstraintSatisfaction parseAnd()
    {
        ConstraintSatisfaction result = parseUnary();
        while (consume("&&"))
            result = constraintAnd(result, parseUnary());
        return result;
    }

    ConstraintSatisfaction parseUnary()
    {
        if (consume("!")) {
            ConstraintSatisfaction result = parseUnary();
            if (result == ConstraintSatisfaction::Satisfied)
                return ConstraintSatisfaction::Unsatisfied;
            if (result == ConstraintSatisfaction::Unsatisfied)
                return ConstraintSatisfaction::Satisfied;
            return ConstraintSatisfaction::Unknown;
        }
        return parsePrimary();
    }

    ConstraintSatisfaction parsePrimary()
    {
        if (consume("(")) {
            ConstraintSatisfaction result = parseOr();
            return consume(")") ? result : ConstraintSatisfaction::Unknown;
        }
        if (consume("true"))
            return ConstraintSatisfaction::Satisfied;
        if (consume("false"))
            return ConstraintSatisfaction::Unsatisfied;

        QString atom;
        int angleLevel = 0;
        while (mIndex < mTokenizer.tokenCount()) {
            const CppTokenizer::Token &token = mTokenizer[mIndex];
            const QString &text = token.text;
            if (angleLevel == 0 && (text == ")" || text == "&&" || text == "||"))
                break;
            if (token.matchingBracketIndex > mIndex) {
                int end = qMin(token.matchingBracketIndex, mTokenizer.tokenCount() - 1);
                while (mIndex <= end) {
                    appendConstraintToken(atom, mTokenizer[mIndex].text);
                    ++mIndex;
                }
                continue;
            }
            if (text == "<") {
                ++angleLevel;
            } else if (text == ">") {
                angleLevel = qMax(0, angleLevel - 1);
            } else if (text == ">>") {
                angleLevel = qMax(0, angleLevel - 2);
            }
            appendConstraintToken(atom, text);
            ++mIndex;
        }
        return atom.isEmpty() ? ConstraintSatisfaction::Unknown : mEvaluateAtom(atom);
    }

    bool consume(const QString &text)
    {
        if (mIndex >= mTokenizer.tokenCount() || mTokenizer[mIndex].text != text)
            return false;
        ++mIndex;
        return true;
    }

    CppTokenizer mTokenizer;
    AtomEvaluator mEvaluateAtom;
    int mIndex = 0;
};

}

CppTypeResolver::EvaluationContext::EvaluationContext()
{
    const QByteArray disabledEnv = qgetenv("REDPANDA_PARSER_DISABLE_CACHES");
    if (disabledEnv.isEmpty())
        return;
    const QByteArrayList disabled = disabledEnv.split(',');
    for (QByteArray name : disabled) {
        name = name.trimmed();
        if (name == "all")
            caches = CacheLevel::None;
        else if (name == "type-text")
            caches.setFlag(CacheLevel::ParsedTypeText, false);
        else if (name == "type-name")
            caches.setFlag(CacheLevel::ParsedTypeName, false);
        else if (name == "type-pattern")
            caches.setFlag(CacheLevel::ParsedTypePattern, false);
        else if (name == "binding-frame")
            caches.setFlag(CacheLevel::BindingFrame, false);
        else if (name == "resolved-value")
            caches.setFlag(CacheLevel::ResolvedValue, false);
        else if (name == "specialization")
            caches.setFlag(CacheLevel::SelectedSpecialization, false);
        else if (name == "declaration")
            caches.setFlag(CacheLevel::Declaration, false);
        else if (name == "member")
            caches.setFlag(CacheLevel::Member, false);
        else if (name == "resolved-type")
            caches.setFlag(CacheLevel::ResolvedType, false);
    }
}

CppTypeResolver::CppTypeResolver(const StatementModel &model, EvaluationContext *evaluation,
                                 const CppParsingOptions &options)
    : CppTypeResolver(model, evaluation, options, nullptr)
{
}

CppTypeResolver::CppTypeResolver(const StatementModel &model, EvaluationContext *evaluation,
                                 const CppParsingOptions &options,
                                 const ParsedFileInfo *fileInfo)
    : mModel(model), mEvaluation(evaluation), mOptions(options), mFileInfo(fileInfo)
{
}

bool CppTypeResolver::supportsConstantTrait(const QString &traitName) const
{
    return mOptions.supportsCppStandard(CppVersion::Cpp11)
            && constantTraitsForCompiler(mOptions.compilerType).contains(traitName);
}

bool CppTypeResolver::supportsTypeTrait(const QString &traitName) const
{
    return mOptions.supportsCppStandard(CppVersion::Cpp11)
            && typeTraitsForCompiler(mOptions.compilerType).contains(traitName);
}

TypeInfo CppTypeResolver::resolve(const TypeInfo &type, const TemplateBindings &bindings,
                                  const PStatement &context,
                                  EvaluationContext *evaluationContext) const
{
    PTemplateBindingFrame frame;
    if (!bindings.isEmpty()) {
        frame = std::make_shared<TemplateBindingFrame>();
        frame->values = bindings;
    }
    std::optional<EvaluationContext> localEvaluation;
    if (!evaluationContext)
        localEvaluation.emplace();
    EvaluationContext &evaluation = evaluationContext ? *evaluationContext : *localEvaluation;
    TypeInfo result = resolveType(type, frame, context, evaluation);
    return evaluation.resolutionFailed ? TypeInfo() : result;
}

ClassInstance CppTypeResolver::resolveInstance(
        const TypeInfo &type, const TemplateBindings &bindings, const PStatement &context,
        EvaluationContext *evaluationContext) const
{
    PTemplateBindingFrame frame;
    if (!bindings.isEmpty()) {
        frame = std::make_shared<TemplateBindingFrame>();
        frame->values = bindings;
    }
    std::optional<EvaluationContext> localEvaluation;
    if (!evaluationContext)
        localEvaluation.emplace();
    EvaluationContext &evaluation = evaluationContext ? *evaluationContext : *localEvaluation;
    ClassInstance result = resolveTypeInstance(type, frame, context, evaluation);
    return evaluation.resolutionFailed ? ClassInstance() : result;
}

ClassInstance CppTypeResolver::resolveInContext(
        const TypeInfo &type, const PTemplateBindingFrame &bindings, const PStatement &context,
        EvaluationContext *evaluationContext) const
{
    std::optional<EvaluationContext> localEvaluation;
    if (!evaluationContext)
        localEvaluation.emplace();
    EvaluationContext &evaluation = evaluationContext ? *evaluationContext : *localEvaluation;
    ClassInstance result = resolveTypeInstance(type, bindings, context, evaluation);
    return evaluation.resolutionFailed ? ClassInstance() : result;
}

TypeInfo CppTypeResolver::resolveConditionalResultForDisplay(
        const TypeInfo &type, const PTemplateBindingFrame &bindings,
        const PStatement &context, EvaluationContext &evaluation) const
{
    PStatement declaration = type.aliasDeclaration.lock();
    if (!declaration)
        declaration = type.declaration.lock();
    if (!declaration)
        declaration = findDeclaration(type.qualifiedName, context, true);
    if (!declaration || declaration->kind != StatementKind::Alias
            || declaration->accessibility != StatementAccessibility::Private) {
        return {};
    }
    TypeInfo target = static_cast<const Statement *>(declaration.get())->typeInfo;
    if (target.templateArguments.isEmpty() && !target.qualifiedNameText.isEmpty())
        target = parseTypeText(target.qualifiedNameText, evaluation);
    PStatement targetDeclaration = target.declaration.lock();
    if (!targetDeclaration)
        targetDeclaration = findDeclaration(target.qualifiedName,
                                            declaration->parentScope.lock(), true);
    if (!targetDeclaration
            || (targetDeclaration->fullName != "std::enable_if_t"
                && targetDeclaration->fullName != "std::__enable_if_t")
            || target.templateArguments.count() != 2
            || target.templateArguments[1].kind != TemplateArgumentKind::Type
            || !target.templateArguments[1].type) {
        return {};
    }
    PTemplateBindingFrame localBindings = declarationBindings(
                declaration, type, bindings, evaluation);
    if (!localBindings)
        return {};
    return resolveType(*target.templateArguments[1].type, localBindings,
                       declaration->parentScope.lock(), evaluation);
}

PStatement CppTypeResolver::findStatement(const QString &qualifiedName,
                                          const PStatement &context) const
{
    return findDeclaration(qualifiedName, context);
}

PStatement CppTypeResolver::findElaboratedStatement(
        const QString &qualifiedName, ElaboratedTypeKind kind,
        const PStatement &context) const
{
    return findDeclaration(qualifiedName, context, true, kind);
}

PStatement CppTypeResolver::memberStatement(const TypeInfo &receiver,
                                            const QString &memberName,
                                            EvaluationContext *evaluationContext) const
{
    std::optional<EvaluationContext> localEvaluation;
    if (!evaluationContext)
        localEvaluation.emplace();
    EvaluationContext &evaluation = evaluationContext ? *evaluationContext : *localEvaluation;
    ClassInstance instance = resolveTypeInstance(receiver, {}, {}, evaluation);
    return findMember(instance, memberName, evaluation).statement;
}

PStatement CppTypeResolver::memberStatement(const ClassInstance &receiver,
                                            const QString &memberName,
                                            EvaluationContext *evaluationContext) const
{
    std::optional<EvaluationContext> localEvaluation;
    if (!evaluationContext)
        localEvaluation.emplace();
    EvaluationContext &evaluation = evaluationContext ? *evaluationContext : *localEvaluation;
    return findMember(receiver, memberName, evaluation).statement;
}

TypeInfo CppTypeResolver::memberType(const TypeInfo &receiver, const QString &memberName,
                                     EvaluationContext *evaluationContext) const
{
    std::optional<EvaluationContext> localEvaluation;
    if (!evaluationContext)
        localEvaluation.emplace();
    EvaluationContext &evaluation = evaluationContext ? *evaluationContext : *localEvaluation;
    ClassInstance instance = resolveTypeInstance(receiver, {}, {}, evaluation);
    TypeInfo trait = traitMemberType(instance, memberName, evaluation);
    if (!trait.qualifiedName.isEmpty())
        return trait;
    MemberResolution member = findMember(instance, memberName, evaluation);
    if (!member.statement)
        return {};
    return resolveType(static_cast<const Statement *>(member.statement.get())->typeInfo, member.owner.bindings,
                       member.statement->parentScope.lock(), evaluation);
}

TypeInfo CppTypeResolver::invokeResult(const TypeInfo &receiver, const QString &memberName,
                                       EvaluationContext *evaluationContext) const
{
    std::optional<EvaluationContext> localEvaluation;
    if (!evaluationContext)
        localEvaluation.emplace();
    EvaluationContext &evaluation = evaluationContext ? *evaluationContext : *localEvaluation;
    return invokeResult(resolveTypeInstance(receiver, {}, {}, evaluation), memberName,
                        evaluationContext).type;
}

MemberEvalResult CppTypeResolver::invokeResult(const ClassInstance &receiver,
                                               const QString &memberName,
                                               EvaluationContext *evaluationContext) const
{
    std::optional<EvaluationContext> localEvaluation;
    if (!evaluationContext)
        localEvaluation.emplace();
    EvaluationContext &evaluation = evaluationContext ? *evaluationContext : *localEvaluation;
    ResolveOriginScope originScope("invokeResult");
    MemberResolution member = findMemberForInvocation(receiver, memberName, evaluation);
    if (!isInvocable(member.statement))
        return {};
    ClassInstance result = resolveTypeInstance(static_cast<const Statement *>(member.statement.get())->typeInfo, member.owner.bindings,
                                               member.statement->parentScope.lock(), evaluation);
    return {member.statement, result.type, result, {member.statement, member.owner.bindings}};
}

MemberEvalResult CppTypeResolver::memberAccess(
        const TypeInfo &receiver, const QString &memberName,
        EvaluationContext *evaluationContext) const
{
    std::optional<EvaluationContext> localEvaluation;
    if (!evaluationContext)
        localEvaluation.emplace();
    EvaluationContext &evaluation = evaluationContext ? *evaluationContext : *localEvaluation;
    return memberAccess(resolveInstance(receiver, {}, {}, &evaluation), memberName, &evaluation);
}

MemberEvalResult CppTypeResolver::memberAccess(
        const ClassInstance &receiver, const QString &memberName,
        EvaluationContext *evaluationContext) const
{
    std::optional<EvaluationContext> localEvaluation;
    if (!evaluationContext)
        localEvaluation.emplace();
    EvaluationContext &evaluation = evaluationContext ? *evaluationContext : *localEvaluation;
    return resolveMember(receiver, memberName, false, {}, {}, evaluation);
}

MemberEvalResult CppTypeResolver::invokeMember(
        const TypeInfo &receiver, const QString &memberName, const QVector<TypeInfo> &arguments,
        EvaluationContext *evaluationContext) const
{
    std::optional<EvaluationContext> localEvaluation;
    if (!evaluationContext)
        localEvaluation.emplace();
    EvaluationContext &evaluation = evaluationContext ? *evaluationContext : *localEvaluation;
    return invokeMember(resolveInstance(receiver, {}, {}, &evaluation), memberName,
                        arguments, &evaluation);
}

MemberEvalResult CppTypeResolver::invokeMember(
        const ClassInstance &receiver, const QString &memberName, const QVector<TypeInfo> &arguments,
        EvaluationContext *evaluationContext) const
{
    std::optional<EvaluationContext> localEvaluation;
    if (!evaluationContext)
        localEvaluation.emplace();
    EvaluationContext &evaluation = evaluationContext ? *evaluationContext : *localEvaluation;
    return resolveMember(receiver, memberName, true, arguments, {}, evaluation);
}

MemberEvalResult CppTypeResolver::invokeMember(
        const ClassInstance &receiver, const QString &memberName, const QVector<TypeInfo> &arguments,
        const QVector<TemplateArgument> &explicitArguments,
        EvaluationContext *evaluationContext) const
{
    std::optional<EvaluationContext> localEvaluation;
    if (!evaluationContext)
        localEvaluation.emplace();
    EvaluationContext &evaluation = evaluationContext ? *evaluationContext : *localEvaluation;
    return resolveMember(receiver, memberName, true, arguments, explicitArguments, evaluation);
}

MemberEvalResult CppTypeResolver::resolveMember(const ClassInstance &receiver,
                                                const QString &memberName, bool call,
                                                const QVector<TypeInfo> &arguments,
                                                const QVector<TemplateArgument> &explicitArguments,
                                                EvaluationContext &evaluation) const
{
    ResolveOriginScope originScope("resolveMember");
    if (call) {
        QSet<QString> visited;
        QList<MemberResolution> candidates = memberCandidates(receiver, memberName,
                                                              visited, evaluation, call);
        struct MatchedCandidate {
            PStatement statement;
            PTemplateBindingFrame bindings;
            int score;
        };
        QVector<MatchedCandidate> matches;
        for (const MemberResolution &member : candidates) {
            if (!isInvocable(member.statement))
                continue;
            ClassInstance owner = member.owner;
            PStatement declaration = member.statement->parentScope.lock();
            if (declaration && declaration != owner.declaration) {
                owner.declaration = declaration;
                owner.type.declaration = declaration;
                owner.type.qualifiedName = declaration->fullName;
                owner.bindings = declarationBindings(declaration, owner.type,
                                                     owner.bindings->parent, evaluation);
                if (!owner.bindings->complete)
                    continue;
            }
            int score = 0;
            PTemplateBindingFrame currentBindings = matchFunctionCandidate(
                        member.statement, arguments, explicitArguments, evaluation, owner.bindings,
                        &score, false);
            if (currentBindings)
                matches.append({member.statement, currentBindings, score});
        }
        auto equivalentDeclaration = [&](const MatchedCandidate &left, const MatchedCandidate &right) {
            if (left.statement == right.statement)
                return true;
            if (left.statement->command != right.statement->command)
                return false;
            if (!isFunctionStatement(left.statement) || !isFunctionStatement(right.statement))
                return false;
            const auto *leftNormal = static_cast<const FunctionStatement *>(left.statement.get());
            const auto *rightNormal = static_cast<const FunctionStatement *>(right.statement.get());
            const StatementProperties qualifiers = StatementProperty::Const | StatementProperty::Volatile
                    | StatementProperty::LvalueReference | StatementProperty::RvalueReference;
            if ((left.statement->properties & qualifiers) != (right.statement->properties & qualifiers)
                    || leftNormal->parameters.count() != rightNormal->parameters.count()) {
                return false;
            }
            for (int i = 0; i < leftNormal->parameters.count(); ++i) {
                const PTypeInfo &leftType = leftNormal->parameters[i].type;
                const PTypeInfo &rightType = rightNormal->parameters[i].type;
                if (!leftType || !rightType)
                    return leftType == rightType;
                TypeInfo resolvedLeft = resolveType(*leftType, left.bindings,
                                                    left.statement->parentScope.lock(), evaluation);
                TypeInfo resolvedRight = resolveType(*rightType, right.bindings,
                                                     right.statement->parentScope.lock(), evaluation);
                if (resolvedLeft.qualifiedName.isEmpty()
                        || resolvedLeft.toString() != resolvedRight.toString()) {
                    return false;
                }
            }
            return true;
        };
        int previousScore = std::numeric_limits<int>::max();
        while (true) {
            int currentScore = std::numeric_limits<int>::min();
            for (const MatchedCandidate &match : matches) {
                if (match.score < previousScore && match.score > currentScore)
                    currentScore = match.score;
            }
            if (currentScore == std::numeric_limits<int>::min())
                break;
            previousScore = currentScore;
            MemberEvalResult result;
            const MatchedCandidate *resultMatch = nullptr;
            bool tied = false;
            for (const MatchedCandidate &match : matches) {
                if (match.score != currentScore)
                    continue;
                ClassInstance resultInstance = resolveTypeInstance(
                            invocableReturnType(match.statement), match.bindings,
                            invocableReturnContext(match.statement), evaluation);
                if (resultInstance.type.qualifiedName.isEmpty())
                    continue;
                if (result.statement) {
                    if (equivalentDeclaration(*resultMatch, match)) {
                        if (!statementHasDefinition(result.statement)
                                && statementHasDefinition(match.statement)) {
                            result = {match.statement, resultInstance.type, resultInstance,
                                      {match.statement, match.bindings}};
                            resultMatch = &match;
                        }
                        continue;
                    }
                    tied = true;
                } else {
                    result = {match.statement, resultInstance.type, resultInstance,
                              {match.statement, match.bindings}};
                    resultMatch = &match;
                }
            }
            if (tied)
                return {};
            if (result.statement)
                return result;
        }
        return {};
    }
    MemberResolution member = findMember(receiver, memberName, evaluation);
    auto makeResult = [&](const TypeInfo &type) {
        PStatement context = member.statement ? member.statement->parentScope.lock()
                                              : receiver.declaration;
        ClassInstance resultInstance = classInstanceFromResolvedType(
                    type, member.owner.bindings, context, evaluation);
        if (resultInstance.type.qualifiedName.isEmpty()) {
            resultInstance.type = type;
            resultInstance.declaration = type.declaration.lock();
        }
        return MemberEvalResult{member.statement, type, resultInstance};
    };
    TypeInfo trait = traitMemberType(receiver, memberName, evaluation);
    if (!trait.qualifiedName.isEmpty())
        return makeResult(trait);
    if (!member.statement)
        return {};
    ClassInstance result = resolveTypeInstance(static_cast<const Statement *>(member.statement.get())->typeInfo, member.owner.bindings,
                                               member.statement->parentScope.lock(), evaluation);
    return {member.statement, result.type, result};
}

EvalResult CppTypeResolver::evaluateInvocation(
        const QVector<TemplateArgument> &arguments, int functionIndex, const PStatement &context,
        const PTemplateBindingFrame &bindings, EvaluationContext &evaluation) const
{
    if (functionIndex < 0 || functionIndex >= arguments.count())
        return {};
    for (const TemplateArgument &argument : arguments) {
        if (argument.kind != TemplateArgumentKind::Type || !argument.type)
            return {};
    }
    ClassInstance callable = resolveTypeInstance(
                *arguments[functionIndex].type, bindings, context, evaluation);
    if (callable.declaration
            && (callable.declaration->kind == StatementKind::Class
                || callable.declaration->kind == StatementKind::Lambda)) {
        QVector<TypeInfo> callArguments;
        for (int i = functionIndex + 1; i < arguments.count(); ++i) {
            TypeInfo argument = resolveType(*arguments[i].type, bindings, context, evaluation);
            if (argument.qualifiedName.isEmpty())
                return {};
            callArguments.append(argument);
        }
        MemberEvalResult member = invokeMember(callable, "operator()", callArguments, &evaluation);
        EvalResult result;
        result.type = member.type;
        result.instance = member.instance;
        result.kind = EvalStatementKind::Variable;
        result.baseStatement = member.statement;
        result.statement = member.statement;
        result.invocation = member.invocation;
        result.type.valueCategory = !result.type.derivations.isEmpty()
                && result.type.derivations.first().kind == TypeDerivationKind::LvalueReference
                ? ReferenceQualifier::Lvalue : ReferenceQualifier::Rvalue;
        return result;
    }
    QString expression = "std::declval<"
            + arguments[functionIndex].toString() + ">()(";
    QStringList callArguments;
    for (int i = functionIndex + 1; i < arguments.count(); ++i)
        callArguments.append("std::declval<" + arguments[i].toString() + ">()");
    expression += callArguments.join(",") + ")";
    CppTokenizer tokenizer;
    tokenizer.tokenize({expression});
    TypeOperationRegistry operations(*this);
    CppExpressionEvaluator evaluator(const_cast<StatementModel &>(mModel), *this, operations,
                                     bindings);
    return evaluator.evaluate(tokenizer, context, &evaluation);
}

ConstraintSatisfaction CppTypeResolver::evaluateLogicalTrait(
        const QVector<TemplateArgument> &arguments, bool conjunction, const PStatement &context,
        const PTemplateBindingFrame &bindings, EvaluationContext &evaluation) const
{
    auto evaluateOne = [&](const TemplateArgument &argument) {
        QString text = argument.toString();
        if (argument.kind == TemplateArgumentKind::Type && !text.endsWith("::value"))
            text += "::value";
        QString value = evaluateConstantValue(text, bindings, context, evaluation);
        if (value == "true")
            return ConstraintSatisfaction::Satisfied;
        if (value == "false")
            return ConstraintSatisfaction::Unsatisfied;
        return ConstraintSatisfaction::Unknown;
    };
    bool unknown = false;
    auto combine = [&](ConstraintSatisfaction result) {
        if (result == ConstraintSatisfaction::Unknown) {
            unknown = true;
            return false;
        }
        return conjunction ? result == ConstraintSatisfaction::Unsatisfied
                           : result == ConstraintSatisfaction::Satisfied;
    };
    for (const TemplateArgument &argument : arguments) {
        QString pattern = argument.constantExpression.trimmed();
        if (argument.kind != TemplateArgumentKind::NonType || !pattern.endsWith("...")) {
            if (combine(evaluateOne(argument)))
                return conjunction ? ConstraintSatisfaction::Unsatisfied
                                   : ConstraintSatisfaction::Satisfied;
            continue;
        }
        pattern.chop(3);
        CppTokenizer tokenizer;
        tokenizer.tokenize({pattern});
        QSet<QString> identifiers;
        for (const auto &token : tokenizer.tokens()) {
            if (token.kind == CppTokenizer::TokenKind::Identifier)
                identifiers.insert(token.text);
        }
        bool foundPack = false;
        for (const QString &identifier : identifiers) {
            const QVector<TemplateArgument> *pack = findParameterPack(bindings, identifier);
            if (!pack)
                continue;
            foundPack = true;
            for (const TemplateArgument &packArgument : *pack) {
                QString expanded = substituteIdentifier(pattern, identifier, packArgument.toString());
                ConstraintSatisfaction expandedResult = evaluateOne(
                            TemplateArgument::fromConstant(expanded));
                if (combine(expandedResult))
                    return conjunction ? ConstraintSatisfaction::Unsatisfied
                                       : ConstraintSatisfaction::Satisfied;
            }
            break;
        }
        if (!foundPack)
            unknown = true;
    }
    if (unknown)
        return ConstraintSatisfaction::Unknown;
    return conjunction ? ConstraintSatisfaction::Satisfied : ConstraintSatisfaction::Unsatisfied;
}

ConstraintSatisfaction CppTypeResolver::evaluateInvocableR(
        const QVector<TemplateArgument> &arguments, const PStatement &context,
        const PTemplateBindingFrame &bindings, EvaluationContext &evaluation) const
{
    if (arguments.count() < 2 || arguments.first().kind != TemplateArgumentKind::Type
            || !arguments.first().type) {
        return ConstraintSatisfaction::Unknown;
    }
    EvalResult result = evaluateInvocation(arguments, 1, context, bindings, evaluation);
    if (!result.isValid())
        return ConstraintSatisfaction::Unknown;
    TypeInfo target = resolveType(*arguments.first().type, bindings, context, evaluation);
    if (target.qualifiedName.isEmpty())
        return ConstraintSatisfaction::Unknown;
    if (target.qualifiedName == "void" && target.derivations.isEmpty())
        return ConstraintSatisfaction::Satisfied;
    if (isBuiltinType(target) && !isBuiltinType(result.type))
        return ConstraintSatisfaction::Unsatisfied;
    TypeInfo resolvedTarget;
    return compatibleArgument(target, result.type, bindings, context, evaluation, resolvedTarget)
            ? ConstraintSatisfaction::Satisfied : ConstraintSatisfaction::Unsatisfied;
}

ConstraintSatisfaction CppTypeResolver::evaluateConstructibleExpression(
        const QString &expression, const PStatement &context, const PTemplateBindingFrame &bindings,
        EvaluationContext &evaluation) const
{
    const QString prefix = "__is_constructible(";
    if (!expression.startsWith(prefix) || !expression.endsWith(')'))
        return ConstraintSatisfaction::Unknown;
    QString argumentsText = expression.mid(prefix.size(), expression.size() - prefix.size() - 1);
    CppTokenizer tokenizer;
    tokenizer.tokenize({argumentsText});
    QStringList parts;
    int partStart = 0;
    int angleLevel = 0;
    const auto &tokens = tokenizer.tokens();
    for (int i = 0; i < tokens.count(); ++i) {
        if (tokens[i].matchingBracketIndex > i) {
            i = tokens[i].matchingBracketIndex;
            continue;
        }
        if (tokens[i].text == "<") {
            ++angleLevel;
            continue;
        }
        if (tokens[i].text == ">" || tokens[i].text == ">>") {
            angleLevel = qMax(0, angleLevel - tokens[i].text.size());
            continue;
        }
        if (tokens[i].text != "," || angleLevel != 0)
            continue;
        parts.append(argumentsText.mid(partStart, tokens[i].position.column - partStart));
        partStart = tokens[i].position.column + 1;
    }
    parts.append(argumentsText.mid(partStart));
    if (parts.isEmpty())
        return ConstraintSatisfaction::Unknown;
    TypeInfo target = resolveType(parseTypeText(parts.first().trimmed(), evaluation),
                                  bindings, context, evaluation);
    if (target.qualifiedName.isEmpty())
        return ConstraintSatisfaction::Unknown;
    QVector<TypeInfo> arguments;
    for (int i = 1; i < parts.count(); ++i) {
        TypeInfo argument = resolveType(parseTypeText(parts[i].trimmed(), evaluation),
                                        bindings, context, evaluation);
        if (argument.qualifiedName.isEmpty())
            return ConstraintSatisfaction::Unknown;
        arguments.append(argument);
    }
    return evaluateConstructible(target, arguments, context, bindings, evaluation);
}

ConstraintSatisfaction CppTypeResolver::evaluateConstructible(
        const TypeInfo &target, const QVector<TypeInfo> &arguments, const PStatement &context,
        const PTemplateBindingFrame &bindings, EvaluationContext &evaluation) const
{
    for (const TypeInfo &argument : arguments) {
        if (argument.qualifiedName.isEmpty()
                || (!isBuiltinType(argument) && !argument.declaration.lock()
                    && !findDeclaration(argument.qualifiedName, context, true))) {
            return ConstraintSatisfaction::Unknown;
        }
    }
    if (isBuiltinType(target)) {
        if (target.qualifiedName == "void")
            return ConstraintSatisfaction::Unsatisfied;
        if (arguments.isEmpty())
            return ConstraintSatisfaction::Satisfied;
        if (arguments.count() != 1)
            return ConstraintSatisfaction::Unknown;
        TypeInfo resolvedTarget;
        return compatibleArgument(target, arguments.first(), bindings, context, evaluation,
                                  resolvedTarget)
                ? ConstraintSatisfaction::Satisfied : ConstraintSatisfaction::Unsatisfied;
    }
    PStatement declaration = target.declaration.lock();
    if (!declaration)
        declaration = findDeclaration(target.qualifiedName, context, true);
    if (!declaration || declaration->kind != StatementKind::Class)
        return ConstraintSatisfaction::Unknown;

    QVector<PStatement> constructors;
    for (const PStatement &candidate
         : static_cast<const ClassStatement *>(declaration.get())->children) {
        if (candidate && candidate->kind == StatementKind::Constructor)
            constructors.append(candidate);
    }
    for (const PStatement &constructor : constructors) {
        EvaluationContext candidateEvaluation = evaluation;
        candidateEvaluation.operationCount = 0;
        candidateEvaluation.resolutionFailed = false;
        candidateEvaluation.aliases.clear();
        candidateEvaluation.resolvingTypes.clear();
        candidateEvaluation.resolvingConstraints.clear();
        if (matchFunctionCandidate(constructor, arguments, {}, candidateEvaluation, {}, nullptr,
                                   false))
            return ConstraintSatisfaction::Satisfied;
    }
    if (arguments.count() != 1)
        return constructors.isEmpty() && arguments.isEmpty()
                ? ConstraintSatisfaction::Satisfied : ConstraintSatisfaction::Unsatisfied;

    bool hasUserCopyCtor = false;
    bool hasUserMoveCtor = false;
    for (const PStatement &c : static_cast<const ClassStatement *>(declaration.get())->children) {
        if (!isFunctionStatement(c))
            continue;
        auto *cn = static_cast<FunctionStatement *>(c.get());
        if (c->kind != StatementKind::Constructor || !cn->templateParameters.isEmpty()
                || cn->parameters.isEmpty() || !cn->parameters.first().type)
            continue;
        TypeInfo pt = resolveType(*cn->parameters.first().type, bindings,
                                  declaration->parentScope.lock(), evaluation);
        if (!isTrivialitySelfType(pt, declaration) || pt.derivations.isEmpty())
            continue;
        const TypeDerivationKind refKind = pt.derivations.first().kind;
        if (refKind == TypeDerivationKind::RvalueReference)
            hasUserMoveCtor = true;
        else if (refKind == TypeDerivationKind::LvalueReference)
            hasUserCopyCtor = true;
    }
    if (!hasUserCopyCtor && !hasUserMoveCtor) {
        TypeInfo resolvedTarget;
        if (compatibleArgument(target, arguments.first(), bindings, context, evaluation,
                               resolvedTarget))
            return ConstraintSatisfaction::Satisfied;
    }
    return ConstraintSatisfaction::Unsatisfied;
}

ConstraintSatisfaction CppTypeResolver::evaluateNoexceptExpression(
        const QString &expression, const PStatement &context, const PTemplateBindingFrame &bindings,
        EvaluationContext *evaluationContext) const
{
    QString text = expression.trimmed();
    if (!text.startsWith("noexcept(") || !text.endsWith(')'))
        return ConstraintSatisfaction::Unknown;
    std::optional<EvaluationContext> localEvaluation;
    if (!evaluationContext)
        localEvaluation.emplace();
    EvaluationContext &evaluation = evaluationContext ? *evaluationContext : *localEvaluation;
    CppTokenizer tokenizer;
    tokenizer.tokenize({text.mid(9, text.size() - 10)});
    TypeOperationRegistry operations(*this);
    CppExpressionEvaluator evaluator(const_cast<StatementModel &>(mModel), *this, operations,
                                     bindings);
    EvalResult evaluated = evaluator.evaluate(tokenizer, context, &evaluation);
    return evaluateNoexceptCall(evaluated, evaluation);
}

ConstraintSatisfaction CppTypeResolver::evaluateNoexceptCall(
        const EvalResult &evaluated, EvaluationContext &evaluation) const
{
    if (!evaluated.isValid())
        return ConstraintSatisfaction::Unknown;
    if (evaluated.invocation.statement) {
        if (!isFunctionStatement(evaluated.invocation.statement))
            return ConstraintSatisfaction::Unknown;
        const auto *function = static_cast<const FunctionStatement *>(evaluated.invocation.statement.get());
        switch (function->noexceptKind) {
        case NoexceptKind::None:
            return ConstraintSatisfaction::Unsatisfied;
        case NoexceptKind::Always:
            return ConstraintSatisfaction::Satisfied;
        case NoexceptKind::Expression: {
            QString value = evaluateConstantValue(function->noexceptExpression,
                    evaluated.invocation.bindings, function->parentScope.lock(), evaluation);
            if (value == "true")
                return ConstraintSatisfaction::Satisfied;
            if (value == "false")
                return ConstraintSatisfaction::Unsatisfied;
            return ConstraintSatisfaction::Unknown;
        }
        }
    }
    return evaluated.kind == EvalStatementKind::Literal
            ? ConstraintSatisfaction::Satisfied : ConstraintSatisfaction::Unknown;
}

TypeInfo CppTypeResolver::invokeFunction(
        const PStatement &function, const QVector<TypeInfo> &arguments,
        const QVector<TemplateArgument> &explicitArguments,
        EvaluationContext *evaluationContext, ClassInstance *resultInstance,
        const PTemplateBindingFrame &outerBindings, CallResolution *invocation) const
{
    return invokeFunctionCandidates(functionCandidates(function), arguments, explicitArguments,
                                    evaluationContext, resultInstance, outerBindings, invocation);
}

TypeInfo CppTypeResolver::invokeFunctionCandidates(
        const QList<PStatement> &functions, const QVector<TypeInfo> &arguments,
        const QVector<TemplateArgument> &explicitArguments,
        EvaluationContext *evaluationContext, ClassInstance *resultInstance,
        const PTemplateBindingFrame &outerBindings, CallResolution *invocation) const
{
    std::optional<EvaluationContext> localEvaluation;
    if (!evaluationContext)
        localEvaluation.emplace();
    EvaluationContext &evaluation = evaluationContext ? *evaluationContext : *localEvaluation;
    if (invocation)
        *invocation = {};
    struct MatchedCandidate {
        PStatement statement;
        PTemplateBindingFrame bindings;
        EvaluationContext evaluation;
        int score;
    };
    QVector<MatchedCandidate> matches;
    for (const PStatement &candidate : functions) {
        EvaluationContext candidateEvaluation = evaluation;
        candidateEvaluation.operationCount = 0;
        candidateEvaluation.resolutionFailed = false;
        candidateEvaluation.aliases.clear();
        candidateEvaluation.resolvingTypes.clear();
        candidateEvaluation.resolvingConstraints.clear();
        int score = 0;
        PTemplateBindingFrame currentBindings = matchFunctionCandidate(
                    candidate, arguments, explicitArguments, candidateEvaluation, outerBindings, &score, false);
        if (currentBindings)
            matches.append({candidate, currentBindings, candidateEvaluation, score});
    }
    int previousScore = std::numeric_limits<int>::max();
    while (true) {
        int currentScore = std::numeric_limits<int>::min();
        for (const MatchedCandidate &match : matches) {
            if (match.score < previousScore && match.score > currentScore)
                currentScore = match.score;
        }
        if (currentScore == std::numeric_limits<int>::min())
            break;
        previousScore = currentScore;
        PStatement result;
        ClassInstance instance;
        PTemplateBindingFrame resultBindings;
        bool tied = false;
        for (MatchedCandidate &match : matches) {
            if (match.score != currentScore)
                continue;
            TypeInfo returnType = invocableReturnType(match.statement);
            ClassInstance current;
            if (match.statement->kind == StatementKind::Constructor) {
                current = {returnType, returnType.declaration.lock(), match.bindings};
            } else {
                current = resolveTypeInstance(
                            returnType, match.bindings, invocableReturnContext(match.statement),
                            match.evaluation);
            }
            if (current.type.qualifiedName.isEmpty())
                continue;
            if (result) {
                tied = true;
            } else {
                result = match.statement;
                resultBindings = match.bindings;
                instance = current;
            }
        }
        if (tied)
            return {};
        if (result) {
            if (resultInstance)
                *resultInstance = instance;
            if (invocation)
                *invocation = {result, resultBindings};
            return instance.type;
        }
    }
    if (resultInstance)
        *resultInstance = {};
    return {};
}

MemberEvalResult CppTypeResolver::invokeNonMember(
        const QString &functionName, const PStatement &context,
        const QVector<TypeInfo> &arguments, EvaluationContext *evaluationContext,
        const PTemplateBindingFrame &outerBindings) const
{
    std::optional<EvaluationContext> localEvaluation;
    if (!evaluationContext)
        localEvaluation.emplace();
    EvaluationContext &evaluation = evaluationContext ? *evaluationContext : *localEvaluation;
    QList<PStatement> candidates;
    QSet<const AbstractStatement *> seen;
    for (const PStatement &candidate : functionCandidates(findDeclaration(functionName, context))) {
        if (!seen.contains(candidate.get())) {
            seen.insert(candidate.get());
            candidates.append(candidate);
        }
    }

    QSet<const AbstractStatement *> associatedScopes;
    auto appendAssociatedScope = [&](const PStatement &scope) {
        if (associatedScopes.contains(scope.get()))
            return;
        associatedScopes.insert(scope.get());
        appendFunctionCandidates(scope, functionName, seen, candidates);
    };
    for (const TypeInfo &argument : arguments) {
        PStatement declaration = argument.declaration.lock();
        if (!declaration)
            continue;
        while (declaration) {
            if (declaration->kind == StatementKind::Class
                    || declaration->kind == StatementKind::Namespace) {
                appendAssociatedScope(declaration);
            }
            declaration = declaration->parentScope.lock();
        }
        appendAssociatedScope({});
    }

    ClassInstance instance;
    CallResolution invocation;
    TypeInfo type = invokeFunctionCandidates(candidates, arguments, {}, &evaluation, &instance,
                                             outerBindings, &invocation);
    return {invocation.statement, type, instance, invocation};
}

static bool functionAcceptsArgumentCount(
        const PStatement &function, int argumentCount, bool allowPartialArguments)
{
    if (!isFunctionStatement(function))
        return false;
    const auto *normal = static_cast<const FunctionStatement *>(function.get());
    const int parameterCount = normal->parameters.count();
    bool parameterPack = false;
    for (const TemplateParameterInfo &parameter : normal->templateParameters)
        parameterPack |= parameter.parameterPack;
    for (const ParameterInfo &parameter : normal->parameters)
        parameterPack |= parameter.parameterPack;
    const int parametersEnd = normal->normalizedArgs.lastIndexOf(')');
    const bool variadic = parametersEnd > 0
            && normal->normalizedArgs.left(parametersEnd).trimmed().endsWith("...");
    int requiredCount = parameterCount;
    while (requiredCount > 0
           && !normal->parameters[requiredCount - 1].defaultArgumentText.isEmpty()) {
        --requiredCount;
    }
    if (parameterPack)
        requiredCount = qMin(requiredCount, parameterCount - 1);
    if (allowPartialArguments)
        return argumentCount <= parameterCount || parameterPack || variadic;
    return argumentCount >= requiredCount
            && (argumentCount <= parameterCount || parameterPack || variadic);
}

QList<RankedFunctionCandidate> CppTypeResolver::rankFunctionCandidates(
        const QList<PStatement> &candidates, const QVector<TypeInfo> &arguments,
        int minimumArgumentCount, EvaluationContext *evaluationContext,
        const PTemplateBindingFrame &outerBindings) const
{
    std::optional<EvaluationContext> localEvaluation;
    if (!evaluationContext)
        localEvaluation.emplace();
    EvaluationContext &evaluation = evaluationContext ? *evaluationContext : *localEvaluation;
    struct MatchedCandidate {
        RankedFunctionCandidate candidate;
        int score;
    };
    QVector<MatchedCandidate> matches;
    for (const PStatement &candidate : candidates) {
        if (!functionAcceptsArgumentCount(candidate, minimumArgumentCount, true))
            continue;
        EvaluationContext candidateEvaluation = evaluation;
        candidateEvaluation.operationCount = 0;
        candidateEvaluation.resolutionFailed = false;
        candidateEvaluation.aliases.clear();
        candidateEvaluation.resolvingTypes.clear();
        candidateEvaluation.resolvingConstraints.clear();
        int score = 0;
        PTemplateBindingFrame bindings = matchFunctionCandidate(
                    candidate, arguments, {}, candidateEvaluation, outerBindings, &score, true);
        if (bindings)
            matches.append({{candidate, bindings}, score});
    }
    std::stable_sort(matches.begin(), matches.end(), [](const auto &left, const auto &right) {
        return left.score > right.score;
    });
    QList<RankedFunctionCandidate> result;
    for (const MatchedCandidate &match : matches)
        result.append(match.candidate);
    return result;
}

QList<PStatement> CppTypeResolver::functionCandidates(const PStatement &function) const
{
    QList<PStatement> result;
    if (!function)
        return result;
    QSet<const AbstractStatement *> seen;
    PStatement parent = function->parentScope.lock();
    appendFunctionCandidates(parent, function->command, seen, result);
    if (function->kind == StatementKind::Alias) {
        const Statement &alias = *static_cast<const Statement *>(function.get());
        if (!alias.value.isEmpty()) {
            PStatement target = findStatement(alias.value, parent);
            if (target) {
                appendFunctionCandidates(target->parentScope.lock(), function->command,
                                         seen, result);
            }
        }
    }
    return result;
}

void CppTypeResolver::appendFunctionCandidates(
        const PStatement &scope, const QString &name,
        QSet<const AbstractStatement *> &seen, QList<PStatement> &result) const
{
    const StatementMap &children = mModel.childrenStatements(scope);
    const auto range = children.equal_range(name);
    for (auto it = range.first; it != range.second; ++it) {
        PStatement target = it.value();
        if (target && target->kind == StatementKind::InlineAlias) {
            auto *alias = static_cast<InlineAliasStatement *>(target.get());
            target = alias->target.lock();
        }
        if (isInvocable(target) && !seen.contains(target.get())) {
            seen.insert(target.get());
            result.append(target);
        }
    }
}

PTemplateBindingFrame CppTypeResolver::matchFunctionCandidate(
        const PStatement &function, const QVector<TypeInfo> &arguments,
        const QVector<TemplateArgument> &explicitArguments,
        EvaluationContext &evaluation, const PTemplateBindingFrame &outerBindings,
        int *matchScore, bool allowPartialArguments) const
{
    if (!function)
        return {};
    if (!isFunctionStatement(function))
        return {};
    const auto *normal = static_cast<const FunctionStatement *>(function.get());
    if (normal->definitionKind == DeclaratorDefinitionKind::Deleted) {
        return {};
    }
    traceEvent(resolverProfile.functionTrace, function->fullName + normal->normalizedArgs);
    ResolveOriginScope originScope("matchFunctionCandidate");
    if (!functionAcceptsArgumentCount(function, arguments.count(), allowPartialArguments))
        return {};
    auto frame = std::make_shared<TemplateBindingFrame>();
    frame->owner = function.get();
    frame->parent = outerBindings;
    QSet<QString> templateParameters;
    for (const TemplateParameterInfo &parameter : normal->templateParameters)
        templateParameters.insert(parameter.name);

    int totalParameterCount = normal->templateParameters.count();
    int functionParameterCount = normal->functionTemplateParameterCount;
    if (functionParameterCount < 0 || functionParameterCount > totalParameterCount)
        functionParameterCount = totalParameterCount;
    int firstFunctionParameter = totalParameterCount - functionParameterCount;
    int nextParameterIndex = firstFunctionParameter;
    int explicitArgIndex = 0;
    for (int i = firstFunctionParameter; i < totalParameterCount
             && explicitArgIndex < explicitArguments.count(); ++i) {
        const TemplateParameterInfo &parameter = normal->templateParameters[i];
        if (parameter.parameterPack) {
            QVector<TemplateArgument> pack;
            while (explicitArgIndex < explicitArguments.count()) {
                const TemplateArgument &argument = explicitArguments[explicitArgIndex++];
                if (parameter.kind == TemplateParameterKind::Type) {
                    if (argument.kind != TemplateArgumentKind::Type || !argument.type)
                        return {};
                    TypeInfo actual = resolveType(*argument.type, frame, function->parentScope.lock(),
                                                  evaluation);
                    if (actual.qualifiedName.isEmpty())
                        return {};
                    pack.append(TemplateArgument::fromType(actual));
                } else {
                    QString constant = argument.constantExpression;
                    if (constant.isEmpty() && argument.type)
                        constant = argument.type->qualifiedNameText;
                    QString value = evaluateConstantValue(constant, frame, function->parentScope.lock(),
                                                          evaluation);
                    pack.append(TemplateArgument::fromConstant(value.isEmpty() ? constant : value));
                }
            }
            ++frame->revision;
            frame->parameterPacks.insert(parameter.name, pack);
            nextParameterIndex = i + 1;
            continue;
        }
        const TemplateArgument &argument = explicitArguments[explicitArgIndex++];
        if (parameter.kind == TemplateParameterKind::Type) {
            if (argument.kind != TemplateArgumentKind::Type || !argument.type)
                return {};
            TypeInfo actual = resolveType(*argument.type, frame, function->parentScope.lock(),
                                          evaluation);
            if (actual.qualifiedName.isEmpty())
                return {};
            ++frame->revision;
            frame->values.insert(parameter.name, TemplateArgument::fromType(actual));
        } else {
            QString constant = argument.constantExpression;
            if (constant.isEmpty() && argument.type)
                constant = argument.type->qualifiedNameText;
            QString value = evaluateConstantValue(constant, frame, function->parentScope.lock(),
                                                  evaluation);
            ++frame->revision;
            frame->values.insert(parameter.name, TemplateArgument::fromConstant(
                    value.isEmpty() ? constant : value));
        }
        nextParameterIndex = i + 1;
    }
    if (explicitArgIndex < explicitArguments.count())
        return {};

    int count = qMin(normal->parameters.count(), arguments.count());
    for (int i = count - 1; i >= 0; --i) {
        if (normal->parameters[i].type) {
            if (!bindParameterType(
                        *normal->parameters[i].type,
                        arguments[i], templateParameters, frame->values, evaluation)) {
                return {};
            }
            ++frame->revision;
        }
    }
    for (int i = nextParameterIndex; i < totalParameterCount; ++i) {
        const TemplateParameterInfo &parameter = normal->templateParameters[i];
        if (frame->values.contains(parameter.name))
            continue;
        QString defaultText = parameter.defaultArgumentText;
        if (defaultText.isEmpty() && i < normal->inheritedDefaultArgumentTexts.count())
            defaultText = normal->inheritedDefaultArgumentTexts[i];
        if (defaultText.isEmpty())
            continue;
        TemplateArgument argument = resolveArgument(defaultText, parameter.kind,
                                                    frame, function->parentScope.lock(), evaluation);
        ++frame->revision;
        frame->values.insert(parameter.name, argument);
    }
    QVector<ArgumentConversion> conversions(count);
    for (int i = count - 1; i >= 0; --i) {
        TypeInfo resolvedParameter;
        ArgumentConversion conversion = ArgumentConversion::Exact;
        if (normal->parameters[i].type) {
            conversion = classifyArgumentConversion(
                    *normal->parameters[i].type,
                    arguments[i], frame, function->parentScope.lock(), evaluation, resolvedParameter);
            if (conversion == ArgumentConversion::NoMatch)
                return {};
        }
        conversions[i] = conversion;
    }
    ConstraintSatisfaction satisfaction = constraintsSatisfied(
            function, frame, function->parentScope.lock(), evaluation);
    if (satisfaction == ConstraintSatisfaction::Unsatisfied)
        return {};
    if (matchScore) {
        int score = 0;
        for (int i = 0; i < count; ++i) {
            const TypeInfo &formal = *normal->parameters[i].type;
            const TypeInfo &actual = arguments[i];
            if (!templateParameters.contains(formal.qualifiedName))
                ++score;
            switch (conversions[i]) {
            case ArgumentConversion::Exact:
                score += 16;
                break;
            case ArgumentConversion::Promotion:
                score += 12;
                break;
            case ArgumentConversion::Conversion:
                score += 8;
                break;
            case ArgumentConversion::UserDefined:
                score += 2;
                break;
            case ArgumentConversion::NoMatch:
                break;
            }
            TypeDerivationKind referenceKind = TypeDerivationKind::Pointer;
            if (!formal.derivations.isEmpty()
                    && (formal.derivations.first().kind == TypeDerivationKind::LvalueReference
                        || formal.derivations.first().kind == TypeDerivationKind::RvalueReference)) {
                referenceKind = formal.derivations.first().kind;
            }
            if (referenceKind == TypeDerivationKind::RvalueReference
                    && actual.valueCategory == ReferenceQualifier::Rvalue) {
                score += 4;
            } else if (referenceKind == TypeDerivationKind::LvalueReference
                       && actual.valueCategory == ReferenceQualifier::Lvalue) {
                score += 4;
            } else if (referenceKind == TypeDerivationKind::Pointer) {
                score += 2;
            } else if (referenceKind == TypeDerivationKind::LvalueReference
                       && actual.valueCategory == ReferenceQualifier::Rvalue) {
                score += 2;
            } else {
                score -= 4;
            }
        }
        *matchScore = score;
    }
    for (int i = 0; i < normal->templateParameters.count(); ++i) {
        const TemplateParameterInfo &parameter = normal->templateParameters[i];
        if (parameter.parameterPack && !frame->parameterPacks.contains(parameter.name)) {
            ++frame->revision;
            frame->parameterPacks.insert(parameter.name, QVector<TemplateArgument>());
        }
    }
    return frame;
}

bool CppTypeResolver::compatibleArgument(
        const TypeInfo &parameter, const TypeInfo &argument,
        const PTemplateBindingFrame &bindings, const PStatement &context,
        EvaluationContext &evaluation, TypeInfo &resolvedParameter) const
{
    return classifyArgumentConversion(parameter, argument, bindings, context, evaluation,
                                      resolvedParameter) != ArgumentConversion::NoMatch;
}

CppTypeResolver::ArgumentConversion CppTypeResolver::classifyArgumentConversion(
        const TypeInfo &parameter, const TypeInfo &argument,
        const PTemplateBindingFrame &bindings, const PStatement &context,
        EvaluationContext &evaluation, TypeInfo &resolvedParameter) const
{
    ResolveOriginScope originScope("compatibleArgument");
    ClassInstance formalInstance = resolveTypeInstance(parameter, bindings, context, evaluation);
    const TypeInfo &formal = formalInstance.type;
    resolvedParameter = formal;
    auto withoutReferences = [](TypeInfo type) {
        while (!type.derivations.isEmpty()
               && (type.derivations.first().kind == TypeDerivationKind::LvalueReference
                   || type.derivations.first().kind == TypeDerivationKind::RvalueReference)) {
            type.derivations.removeFirst();
        }
        return type;
    };
    auto pointerLike = [](const TypeInfo &type) {
        for (const TypeDerivation &derivation : type.derivations) {
            if (derivation.kind == TypeDerivationKind::Pointer
                    || derivation.kind == TypeDerivationKind::MemberPointer) {
                return true;
            }
        }
        return false;
    };
    if (formal.toString() == argument.toString())
        return ArgumentConversion::Exact;
    TypeInfo formalValue = withoutReferences(formal);
    TypeInfo argumentValue = withoutReferences(argument);
    if (formalValue.qualifiedName.isEmpty() || argumentValue.qualifiedName.isEmpty())
        return ArgumentConversion::Conversion;

    TypeInfo formalArithmetic = canonicalArithmeticType(formalValue);
    TypeInfo argumentArithmetic = canonicalArithmeticType(argumentValue);
    if (!formalArithmetic.qualifiedName.isEmpty()
            && !argumentArithmetic.qualifiedName.isEmpty()) {
        if (formalArithmetic.qualifiedName == argumentArithmetic.qualifiedName)
            return ArgumentConversion::Exact;
        TypeInfo promoted = promotedArithmeticType(argumentValue);
        if (promoted.qualifiedName == formalArithmetic.qualifiedName)
            return ArgumentConversion::Promotion;
        return ArgumentConversion::Conversion;
    }

    PStatement argumentDeclaration = argumentValue.declaration.lock();
    if (!argumentDeclaration)
        argumentDeclaration = findDeclaration(argumentValue.qualifiedName, context, true);
    const bool formalPointer = pointerLike(formalValue);
    const bool argumentPointer = pointerLike(argumentValue);
    auto qualificationConversion = [](const TypeInfo &target, const TypeInfo &source) {
        auto qualifiersPreserved = [](TypeQualifiers targetQualifiers,
                                      TypeQualifiers sourceQualifiers) {
            return (targetQualifiers | sourceQualifiers) == targetQualifiers;
        };
        if (!qualifiersPreserved(target.qualifiers, source.qualifiers)
                || target.derivations.count() != source.derivations.count()) {
            return false;
        }
        TypeInfo unqualifiedTarget = target;
        TypeInfo unqualifiedSource = source;
        unqualifiedTarget.qualifiers = TypeQualifier::None;
        unqualifiedSource.qualifiers = TypeQualifier::None;
        for (int i = 0; i < target.derivations.count(); ++i) {
            if (!qualifiersPreserved(target.derivations[i].qualifiers,
                                     source.derivations[i].qualifiers)) {
                return false;
            }
            unqualifiedTarget.derivations[i].qualifiers = TypeQualifier::None;
            unqualifiedSource.derivations[i].qualifiers = TypeQualifier::None;
        }
        if (target.qualifiedName == "void")
            return target.derivations.count() == 1;
        return unqualifiedTarget.toString() == unqualifiedSource.toString();
    };
    const bool singlePointerConversion = formalPointer && argumentPointer
            && formalValue.derivations.count() == 1 && argumentValue.derivations.count() == 1
            && formalValue.derivations.first().kind == TypeDerivationKind::Pointer
            && argumentValue.derivations.first().kind == TypeDerivationKind::Pointer;
    if (((!formalPointer && !argumentPointer)
         || (singlePointerConversion && evaluation.strictPointerConversions))
            && formalInstance.declaration && formalInstance.declaration->kind == StatementKind::Class) {
        if (argumentDeclaration == formalInstance.declaration
                && formalValue.toString() == argumentValue.toString()) {
            return ArgumentConversion::Exact;
        }
        if (argumentDeclaration && argumentDeclaration->kind == StatementKind::Class) {
            QSet<const AbstractStatement *> visited;
            QStack<PStatement> pending;
            pending.push(argumentDeclaration);
            while (!pending.isEmpty()) {
                PStatement current = pending.pop();
                if (!current || visited.contains(current.get()))
                    continue;
                if (current == formalInstance.declaration && current != argumentDeclaration)
                    return ArgumentConversion::Conversion;
                visited.insert(current.get());
                if (current->kind != StatementKind::Class)
                    continue;
                for (const QString &baseSpecifier : static_cast<const ClassStatement *>(current.get())->baseClasses) {
                    StatementAccessibility inheritance;
                    if (PStatement base = baseClass(current, baseSpecifier, inheritance))
                        pending.push(base);
                }
            }
        }
    }
    if (formalPointer && argumentPointer) {
        if (formalValue.toString() == argumentValue.toString())
            return ArgumentConversion::Exact;
        if (qualificationConversion(formalValue, argumentValue))
            return ArgumentConversion::Conversion;
        return evaluation.strictPointerConversions
                ? ArgumentConversion::NoMatch : ArgumentConversion::Conversion;
    }
    if (formalPointer && argumentValue.qualifiedName == "std::nullptr_t")
        return ArgumentConversion::Conversion;
    if (formalValue.qualifiedName == argumentValue.qualifiedName
            && formalValue.derivations.count() == argumentValue.derivations.count()) {
        return ArgumentConversion::Exact;
    }
    if (!formalInstance.declaration && !argumentDeclaration
            && formalValue.derivations.isEmpty() && argumentValue.derivations.isEmpty()) {
        return ArgumentConversion::Conversion;
    }
    if (!evaluation.allowUserDefinedConversions)
        return ArgumentConversion::NoMatch;

    if (!formalPointer && formalInstance.declaration
            && formalInstance.declaration->kind == StatementKind::Class) {
        const StatementMap &children =
                static_cast<const ClassStatement *>(formalInstance.declaration.get())->children;
        const auto range = children.equal_range(formalInstance.declaration->command);
        for (auto it = range.first; it != range.second; ++it) {
            const PStatement &constructor = it.value();
            if (!constructor || constructor->kind != StatementKind::Constructor
                    || static_cast<const Statement *>(constructor.get())->declSpecifierProperties.testFlag(
                        DeclSpecifierProperty::Explicit)) {
                continue;
            }
            EvaluationContext candidateEvaluation = evaluation;
            candidateEvaluation.allowUserDefinedConversions = false;
            if (matchFunctionCandidate(constructor, {argument}, {}, candidateEvaluation,
                                       formalInstance.bindings, nullptr, false)) {
                return ArgumentConversion::UserDefined;
            }
        }
    }

    if (argumentDeclaration && argumentDeclaration->kind == StatementKind::Class) {
        for (const PStatement &member : membersOf(argumentDeclaration)) {
            if (!member || member->kind != StatementKind::OverloadedOperator)
                continue;
            const auto *conversion = static_cast<const Statement *>(member.get());
            if (!member->command.startsWith("operator ")
                    || conversion->declSpecifierProperties.testFlag(DeclSpecifierProperty::Explicit)) {
                continue;
            }
            EvaluationContext candidateEvaluation = evaluation;
            candidateEvaluation.allowUserDefinedConversions = false;
            if (!matchFunctionCandidate(member, {}, {}, candidateEvaluation, {}, nullptr, false))
                continue;
            TypeInfo converted;
            if (classifyArgumentConversion(formal, conversion->typeInfo, bindings, context,
                                           candidateEvaluation, converted)
                    != ArgumentConversion::NoMatch) {
                return ArgumentConversion::UserDefined;
            }
        }
    }
    return ArgumentConversion::NoMatch;
}

QList<PStatement> CppTypeResolver::membersOf(const PStatement &scope) const
{
    QList<PStatement> result;
    if (!scope) {
        for (const PStatement &statement : mModel.childrenStatements()) {
            if (statement)
                result.append(statement);
        }
        return result;
    }
    if (scope->kind == StatementKind::InlineAlias) {
        PStatement target = static_cast<InlineAliasStatement *>(scope.get())->target.lock();
        return target ? membersOf(target) : result;
    }
    QSet<const AbstractStatement *> visited;
    MemberEntryList entries;
    appendMembers(scope, false, visited, entries);
    for (const MemberEntry &entry : entries)
        result.append(entry.statement);
    return result;
}

QList<PStatement> CppTypeResolver::resolveMembersOfClass(
        const PStatement &classStatement, const PStatement &accessScope) const
{
    QList<PStatement> result;
    if (!classStatement || classStatement->kind != StatementKind::Class)
        return result;

    auto enclosingClass = [](PStatement scope) {
        while (scope && scope->kind != StatementKind::Class)
            scope = scope->parentScope.lock();
        return scope;
    };
    PStatement accessClass = enclosingClass(accessScope);
    QSet<const AbstractStatement *> visited;
    MemberEntryList entries;
    appendMembers(classStatement, false, visited, entries);
    for (const MemberEntry &entry : entries) {
        PStatement declaringClass = enclosingClass(entry.statement->parentScope.lock());
        bool accessible = entry.accessibility == StatementAccessibility::Public;
        if (accessClass && accessClass == declaringClass) {
            accessible = true;
        } else if (accessClass == classStatement) {
            accessible = entry.statement->accessibility != StatementAccessibility::Private;
        } else if (accessClass && entry.accessibility == StatementAccessibility::Protected) {
            QSet<const AbstractStatement *> basesVisited;
            QStack<PStatement> pending;
            pending.push(accessClass);
            while (!pending.isEmpty() && !accessible) {
                PStatement current = pending.pop();
                if (!current || basesVisited.contains(current.get()))
                    continue;
                basesVisited.insert(current.get());
                if (current->kind != StatementKind::Class)
                    continue;
                for (const QString &baseSpecifier : static_cast<const ClassStatement *>(current.get())->baseClasses) {
                    StatementAccessibility inheritance;
                    PStatement base = baseClass(current, baseSpecifier, inheritance);
                    if (base == classStatement) {
                        accessible = true;
                        break;
                    }
                    if (base)
                        pending.push(base);
                }
            }
        }
        if (accessible)
            result.append(entry.statement);
    }
    return result;
}

namespace {

QString stripBaseAccessModifiers(QString baseName, StatementAccessibility *inheritance)
{
    static const QLatin1String prefixes[] = {
        QLatin1String("public "), QLatin1String("protected "),
        QLatin1String("private "), QLatin1String("virtual ")
    };
    if (!baseName.isEmpty() && (baseName.front().isSpace() || baseName.back().isSpace()))
        baseName = baseName.trimmed();
    for (QLatin1String prefix : prefixes) {
        if (!baseName.startsWith(prefix))
            continue;
        if (inheritance) {
            if (prefix == QLatin1String("public "))
                *inheritance = StatementAccessibility::Public;
            else if (prefix == QLatin1String("protected "))
                *inheritance = StatementAccessibility::Protected;
            else if (prefix == QLatin1String("private "))
                *inheritance = StatementAccessibility::Private;
        }
        baseName = baseName.mid(prefix.size()).trimmed();
    }
    return baseName;
}

} // namespace

PStatement CppTypeResolver::baseClass(const PStatement &scope, const QString &baseSpecifier,
                                      StatementAccessibility &inheritance) const
{
    inheritance = scope && scope->kind == StatementKind::Class
            && static_cast<const ClassStatement *>(scope.get())->classKey == ClassKey::Struct
            ? StatementAccessibility::Public : StatementAccessibility::Private;
    QString baseName = stripBaseAccessModifiers(baseSpecifier, &inheritance);
    int templateStart = baseName.indexOf('<');
    if (templateStart >= 0)
        baseName.truncate(templateStart);
    PStatement declaration = findDeclaration(baseName, scope->parentScope.lock(), true);
    for (int depth = 0; declaration && depth < 8; ++depth) {
        if (declaration->kind == StatementKind::InlineAlias) {
            PStatement target = static_cast<InlineAliasStatement *>(declaration.get())->target.lock();
            if (target) {
                declaration = target;
                continue;
            }
        }
        if (!isAliasOrTypedefKind(declaration->kind)) {
            break;
        }
        if (declaration->kind == StatementKind::Namespace || declaration->kind == StatementKind::InlineAlias)
            break;
        const auto *normal = static_cast<const Statement *>(declaration.get());
        QString targetName = normal->typeInfo.qualifiedName.isEmpty()
                ? normal->value : normal->typeInfo.qualifiedName;
        if (targetName.isEmpty())
            break;
        declaration = findDeclaration(targetName, declaration->parentScope.lock(), true);
    }
    return declaration;
}

StatementAccessibility CppTypeResolver::applyInheritance(
        StatementAccessibility member, StatementAccessibility inheritance) const
{
    if (member == StatementAccessibility::None || inheritance == StatementAccessibility::None)
        return StatementAccessibility::None;
    if (member == StatementAccessibility::Private || inheritance == StatementAccessibility::Private)
        return StatementAccessibility::Private;
    if (member == StatementAccessibility::Protected || inheritance == StatementAccessibility::Protected)
        return StatementAccessibility::Protected;
    return StatementAccessibility::Public;
}

void CppTypeResolver::appendMembers(const PStatement &scope, bool inherited,
                                    QSet<const AbstractStatement *> &visited,
                                    MemberEntryList &result) const
{
    if (!scope || visited.contains(scope.get()))
        return;
    visited.insert(scope.get());
    auto signature = [](const PStatement &statement) {
        QString result = statement->command;
        if (isFunctionStatement(statement))
            result += static_cast<const FunctionStatement *>(statement.get())->normalizedArgs;
        return result;
    };
    QSet<QString> signatures;
    for (const MemberEntry &entry : result)
        signatures.insert(signature(entry.statement));

    for (const PStatement &candidate : mModel.childrenStatements(scope)) {
        PStatement statement = candidate;
        if (statement && statement->kind == StatementKind::InlineAlias)
            statement = static_cast<InlineAliasStatement *>(statement.get())->target.lock();
        if (!statement || (inherited && (isConstructorOrDestructorKind(statement->kind)))) {
            continue;
        }
        if (signatures.contains(signature(statement)))
            continue;
        signatures.insert(signature(statement));
        result.append({statement, statement->accessibility});
    }

    if (scope->kind != StatementKind::Class)
        return;
    for (const QString &baseSpecifier : static_cast<const ClassStatement *>(scope.get())->baseClasses) {
        StatementAccessibility inheritance;
        QList<PStatement> bases;
        if (PStatement base = baseClass(scope, baseSpecifier, inheritance))
            bases.append(base);
        QString baseName = stripBaseAccessModifiers(baseSpecifier, nullptr);
        int templateStart = baseName.indexOf('<');
        if (templateStart >= 0)
            baseName.truncate(templateStart);
        const StatementMap &siblings = mModel.childrenStatements(scope->parentScope.lock());
        const QString templatePrefix = baseName + QLatin1Char('<');
        for (auto it = siblings.lowerBound(templatePrefix);
             it != siblings.end() && it.key().startsWith(templatePrefix); ++it) {
            PStatement candidate = it.value();
            if (candidate && candidate->kind == StatementKind::InlineAlias)
                candidate = static_cast<InlineAliasStatement *>(candidate.get())->target.lock();
            if (candidate && candidate->kind == StatementKind::Class
                    && !bases.contains(candidate)) {
                bases.append(candidate);
            }
        }
        for (const PStatement &base : bases) {
            MemberEntryList baseMembers;
            appendMembers(base, true, visited, baseMembers);
            for (MemberEntry entry : baseMembers) {
                if (signatures.contains(signature(entry.statement)))
                    continue;
                entry.accessibility = applyInheritance(entry.accessibility, inheritance);
                signatures.insert(signature(entry.statement));
                result.append(entry);
            }
        }
    }
    if (scope->kind == StatementKind::Class) {
        const StatementMap &siblings = mModel.childrenStatements(scope->parentScope.lock());
        for (auto it = siblings.lowerBound(scope->command + "<");
             it != siblings.end() && it.key().startsWith(scope->command + "<"); ++it) {
            PStatement candidate = it.value();
            if (candidate && candidate->kind == StatementKind::InlineAlias)
                candidate = static_cast<InlineAliasStatement *>(candidate.get())->target.lock();
            if (candidate && candidate->kind == StatementKind::Class && candidate != scope)
                appendMembers(candidate, inherited, visited, result);
        }
    }
}

bool CppTypeResolver::bindParameterType(const TypeInfo &parameter, const TypeInfo &argument,
                                        const QSet<QString> &templateParameters,
                                        TemplateBindings &bindings,
                                        EvaluationContext &evaluation) const
{
    TypeInfo formal = parameter;
    TypeInfo actual = argument;
    auto removeReferences = [](TypeInfo &type) {
        while (!type.derivations.isEmpty()
                && (type.derivations.first().kind == TypeDerivationKind::LvalueReference
                    || type.derivations.first().kind == TypeDerivationKind::RvalueReference))
            type.derivations.removeFirst();
    };
    removeReferences(formal);
    removeReferences(actual);
    actual.qualifiers = TypeQualifier::None;

    if (!formal.derivations.isEmpty() && !actual.derivations.isEmpty()
            && formal.derivations.first().kind == actual.derivations.first().kind
            && (formal.derivations.first().kind == TypeDerivationKind::Pointer
                || formal.derivations.first().kind == TypeDerivationKind::Array)) {
        formal.derivations.removeFirst();
        actual.derivations.removeFirst();
        return bindParameterType(formal, actual, templateParameters, bindings, evaluation);
    }
    if (templateParameters.contains(formal.qualifiedName)) {
        TemplateArgument actualArgument = TemplateArgument::fromType(actual);
        auto existing = bindings.constFind(formal.qualifiedName);
        if (existing != bindings.constEnd()) {
            return existing->kind == actualArgument.kind
                    && existing->toString() == actualArgument.toString();
        }
        bindings.insert(formal.qualifiedName, actualArgument);
        return true;
    }
    materializeTemplateArguments(formal, evaluation);
    materializeTemplateArguments(actual, evaluation);
    if (formal.qualifiedName != actual.qualifiedName) {
        PStatement formalDeclaration = formal.declaration.lock();
        PStatement actualDeclaration = actual.declaration.lock();
        if (!formalDeclaration && actualDeclaration) {
            formalDeclaration = findDeclaration(formal.qualifiedName,
                                                actualDeclaration->parentScope.lock(), true);
        }
        if ((!formalDeclaration || formalDeclaration != actualDeclaration)
                && dependsOnTemplateParameters(formal, templateParameters)) {
            return false;
        }
    }
    int count = qMin(formal.templateArguments.count(), actual.templateArguments.count());
    for (int i = 0; i < count; ++i) {
        const TemplateArgument &formalArgument = formal.templateArguments[i];
        const TemplateArgument &actualArgument = actual.templateArguments[i];
        if (formalArgument.kind == TemplateArgumentKind::Type && formalArgument.type
                && actualArgument.kind == TemplateArgumentKind::Type && actualArgument.type
                && !bindParameterType(*formalArgument.type, *actualArgument.type,
                                      templateParameters, bindings, evaluation)) {
            return false;
        }
    }
    return true;
}

TypeInfo CppTypeResolver::resolveType(const TypeInfo &type,
                                      const PTemplateBindingFrame &bindings,
                                      const PStatement &context,
                                      EvaluationContext &evaluation) const
{
    return resolveTypeInstance(type, bindings, context, evaluation).type;
}

namespace {

QString joinExpressionTokens(const QStringList &parts)
{
    QString result;
    for (const QString &part : parts) {
        if (part.isEmpty())
            continue;
        if (!result.isEmpty()) {
            const QChar last = result.back();
            const QChar first = part.front();
            const auto isIdChar = [](QChar c) {
                return (c >= QLatin1Char('a') && c <= QLatin1Char('z'))
                        || (c >= QLatin1Char('A') && c <= QLatin1Char('Z'))
                        || (c >= QLatin1Char('0') && c <= QLatin1Char('9')) || c == QLatin1Char('_');
            };
            if ((isIdChar(last) && isIdChar(first))
                    || ((last == QLatin1Char('<') || last == QLatin1Char('>')) && last == first))
                result += QLatin1Char(' ');
        }
        result += part;
    }
    return result;
}

QString substituteDecltypeInner(const QString &inner, const TemplateBindings &bindings,
                                const QHash<QString, QVector<TemplateArgument>> &packs)
{
    CppTokenizer tokenizer;
    tokenizer.tokenize({inner});
    QStringList outTokens;
    for (int ti = 0; ti < tokenizer.tokenCount(); ++ti) {
        const auto &tok = tokenizer.tokens().at(ti);
        const bool plainIdent = tok.kind == CppTokenizer::TokenKind::Identifier
                && (ti == 0 || (tokenizer.tokens().at(ti - 1).text != QLatin1String("::")
                                && tokenizer.tokens().at(ti - 1).text != QLatin1String(".")
                                && tokenizer.tokens().at(ti - 1).text != QLatin1String("->")));
        if (plainIdent) {
            const bool packDots = ti + 1 < tokenizer.tokenCount()
                    && tokenizer.tokens().at(ti + 1).text == QLatin1String("...");
            auto packIt = packs.constFind(tok.text);
            if (packDots && packIt != packs.constEnd()) {
                QStringList parts;
                for (const TemplateArgument &elem : packIt.value())
                    parts.append(elem.kind == TemplateArgumentKind::Type && elem.type
                            ? elem.type->toString() : elem.constantExpression);
                outTokens.append(parts.join(QStringLiteral(", ")));
                ++ti;
                continue;
            }
            auto bindIt = bindings.constFind(tok.text);
            if (bindIt != bindings.constEnd()) {
                if (bindIt.value().kind == TemplateArgumentKind::Type && bindIt.value().type) {
                    outTokens.append(bindIt.value().type->toString());
                    continue;
                }
                if (bindIt.value().kind == TemplateArgumentKind::NonType) {
                    outTokens.append(bindIt.value().constantExpression);
                    continue;
                }
            }
        }
        outTokens.append(tok.text);
    }
    return joinExpressionTokens(outTokens);
}

} // namespace


CppTypeResolver::ClassInstance CppTypeResolver::resolveTypeInstance(
        const TypeInfo &type, const PTemplateBindingFrame &bindings,
        const PStatement &context, EvaluationContext &evaluation) const
{
    if (qEnvironmentVariableIsSet("REDPANDA_PARSER_PROFILE_RESET_RESOLVER")) {
        resolverProfile.reset();
        qunsetenv("REDPANDA_PARSER_PROFILE_RESET_RESOLVER");
    }
    ResolverProfileScope profileScope(resolverProfile.resolveTypeNs,
                                      resolverProfile.resolveTypeCalls, "resolveType");
    if (++evaluation.operationCount > 4096)
        return {};
    QString text = type.qualifiedNameText;
    if (text.isEmpty() || (type.qualifiedName.contains(' ')
                           && !type.qualifiedName.startsWith("typename "))) {
        text = type.qualifiedName;
    }
    traceResolveType(text, context, bindings);
    if (isBuiltinType(type)) {
        TypeInfo result = type;
        result.declaration.reset();
        return {result, {}, {}};
    }
    QString typeString = profiledTypeString(type);
    bool cacheEnabled = !evaluation.allowModelChanges
            && evaluation.caches.testFlag(CacheLevel::ResolvedType);
    PStatement referenceDeclaration = type.declaration.lock();
    ResolvedTypeKey cacheKey;
    if (cacheEnabled) {
        cacheKey = {typeString, referenceDeclaration.get(), context.get(), bindings};
        auto cached = evaluation.resolvedTypes->constFind(cacheKey);
        traceSyntaxAttempt("resolveType", typeString, cached != evaluation.resolvedTypes->constEnd());
        if (cached != evaluation.resolvedTypes->constEnd())
            return cached.value();
    }
    const ResolvingTypeGuardKey resolutionKey{typeString, context.get(),
                                              bindings && bindings->owner ? bindings->owner : nullptr};
    if (evaluation.resolvingTypes.contains(resolutionKey)) {
        evaluation.resolutionFailed = true;
        return {};
    }
    ResolutionGuard guard(evaluation.resolvingTypes, resolutionKey);
    auto cacheResult = [&](ClassInstance result) {
        if (cacheEnabled && !result.type.qualifiedName.isEmpty()
                && evaluation.operationCount <= 4096 && !evaluation.resolutionFailed) {
            evaluation.resolvedTypes->insert(cacheKey, result);
        }
        return result;
    };

    TypeInfo resolvedType = type;
    for (TypeDerivation &derivation : resolvedType.derivations) {
        QVector<ParameterInfo> resolvedParameters;
        for (const ParameterInfo &parameter : derivation.parameters) {
            if (!parameter.type) {
                resolvedParameters.append(parameter);
                continue;
            }
            const QVector<TemplateArgument> *pack = parameter.parameterPack
                    ? findParameterPack(bindings, parameter.type->qualifiedName) : nullptr;
            if (pack) {
                for (const TemplateArgument &argument : *pack) {
                    if (argument.kind != TemplateArgumentKind::Type || !argument.type)
                        return {};
                    ParameterInfo expanded = parameter;
                    expanded.type = std::make_shared<TypeInfo>(resolveType(
                            *argument.type, bindings, context, evaluation));
                    expanded.parameterPack = false;
                    expanded.name.clear();
                    expanded.defaultArgumentText.clear();
                    resolvedParameters.append(expanded);
                }
                continue;
            }
            ParameterInfo resolved = parameter;
            TypeInfo parameterType = resolveType(*parameter.type, bindings, context, evaluation);
            if (!parameterType.qualifiedName.isEmpty())
                resolved.type = std::make_shared<TypeInfo>(parameterType);
            resolvedParameters.append(resolved);
        }
        derivation.parameters = resolvedParameters;
    }

    static const QLatin1String decltypePrefixes[] = {
        QLatin1String("decltype("), QLatin1String("__typeof("), QLatin1String("__typeof__(")
    };
    QLatin1String decltypePrefix;
    for (QLatin1String prefix : decltypePrefixes) {
        if (text.startsWith(prefix) && text.endsWith(')')) {
            decltypePrefix = prefix;
            break;
        }
    }
    if (!decltypePrefix.isNull()) {
        TemplateBindings mergedBindings;
        QHash<QString, QVector<TemplateArgument>> mergedPacks;
        for (PTemplateBindingFrame frame = bindings; frame; frame = frame->parent) {
            for (auto it = frame->values.constBegin(); it != frame->values.constEnd(); ++it) {
                if (!mergedBindings.contains(it.key()))
                    mergedBindings.insert(it.key(), it.value());
            }
            for (auto it = frame->parameterPacks.constBegin(); it != frame->parameterPacks.constEnd(); ++it) {
                if (!mergedPacks.contains(it.key()))
                    mergedPacks.insert(it.key(), it.value());
            }
        }
        const QString innerExpr = substituteDecltypeInner(
                    text.mid(decltypePrefix.size(), text.size() - decltypePrefix.size() - 1),
                    mergedBindings, mergedPacks);
        CppTokenizer tokenizer;
        tokenizer.tokenize({innerExpr});
        TypeOperationRegistry operations(*this);
        CppExpressionEvaluator evaluator(const_cast<StatementModel &>(mModel), *this, operations,
                                         bindings);
        EvalResult evaluated = evaluator.evaluate(tokenizer, context, &evaluation);
        if (!evaluated.isValid())
            return {};
        evaluated.instance.type = evaluated.type;
        evaluated.instance.type.qualifiers |= type.qualifiers;
        evaluated.instance.type.derivations += type.derivations;
        if (!evaluated.instance.declaration)
            evaluated.instance.declaration = evaluated.type.declaration.lock();
        return cacheResult(evaluated.instance);
    }

    for (const QString &name : typeBuiltinsForCompiler(mOptions.compilerType)) {
        if (text.size() <= name.size() || text.at(name.size()) != QLatin1Char('(')
                || !text.endsWith(')')
                || !tokenTextEquals(QStringView(text).left(name.size()), QStringView(name)))
            continue;
        QString argumentText = text.mid(name.size() + 1, text.size() - name.size() - 2);
        TypeInfo argument = parseTypeText(argumentText, evaluation);
        if (argument.qualifiedName.isEmpty())
            return {};
        TypeInfo result = applyTypeBuiltin(
                    name, resolveType(argument, bindings, context, evaluation));
        if (result.qualifiedName.isEmpty())
            return {};
        result.qualifiers |= type.qualifiers;
        result.derivations += type.derivations;
        ClassInstance instance = classInstanceFromResolvedType(result, bindings, context, evaluation);
        if (instance.type.qualifiedName.isEmpty()) {
            instance.type = result;
            instance.declaration = result.declaration.lock();
        }
        return cacheResult(instance);
    }

    QVector<TypeNameSegment> segments;
    bool globallyQualified = false;
    if (referenceDeclaration && referenceDeclaration->fullName == type.qualifiedName
            && (!type.templateArguments.isEmpty() || !type.qualifiedNameText.contains('<'))) {
        TypeNameSegment segment;
        segment.name = type.qualifiedName;
        segment.arguments = type.templateArguments;
        segment.hasTemplateArguments = !type.templateArguments.isEmpty();
        segments.append(segment);
        globallyQualified = type.qualifiedName.startsWith("::");
    } else if (!parseTypeNameSegments(text, segments, globallyQualified, evaluation)
               || segments.isEmpty()) {
        return {};
    }
    TypeInfo reference = resolvedType;
    if (segments.count() == 1 && segments.first().arguments.isEmpty()) {
        QString name = segments.first().name;
        PTemplateBindingFrame bindingFrame = bindings;
        const TemplateArgument *binding = nullptr;
        ClassInstance result;
        bool hasResolvedValue = false;
        bool resolvedValueCacheEnabled = evaluation.caches.testFlag(CacheLevel::ResolvedValue);
        for (; bindingFrame; bindingFrame = bindingFrame->parent) {
            auto argument = bindingFrame->values.constFind(name);
            if (argument == bindingFrame->values.constEnd())
                continue;
            binding = &argument.value();
            auto resolved = resolvedValueCacheEnabled
                    ? bindingFrame->resolvedValues.constFind(name)
                    : bindingFrame->resolvedValues.constEnd();
            if (resolved != bindingFrame->resolvedValues.constEnd()) {
                result = resolved.value();
                hasResolvedValue = true;
            }
            break;
        }
        if (binding) {
            if (binding->kind != TemplateArgumentKind::Type || !binding->type)
                return {};
            if (binding->type->toString() == typeString)
                return {};
            if (!hasResolvedValue) {
                PStatement bindingDeclaration = binding->type->declaration.lock();
                if (bindingDeclaration && (bindingDeclaration->kind == StatementKind::Class
                                           || bindingDeclaration->kind == StatementKind::Lambda)) {
                    result = classInstanceFromResolvedType(*binding->type, bindings,
                                                           context, evaluation);
                } else {
                    result = resolveTypeInstance(*binding->type, bindings, context, evaluation);
                }
                if (resolvedValueCacheEnabled && !result.type.qualifiedName.isEmpty())
                    bindingFrame->resolvedValues.insert(name, result);
            }
            applyReference(result.type, reference);
            return cacheResult(result);
        }
    }
    if (segments.last().arguments.isEmpty() && !type.templateArguments.isEmpty()) {
        segments.last().arguments = type.templateArguments;
        segments.last().hasTemplateArguments = true;
    }
    return cacheResult(resolveSegments(resolvedType, segments, globallyQualified, bindings, context,
                                       evaluation));
}

CppTypeResolver::ClassInstance CppTypeResolver::resolveSegments(
        const TypeInfo &reference, const QVector<TypeNameSegment> &segments,
        bool globallyQualified, const PTemplateBindingFrame &bindings,
        const PStatement &context, EvaluationContext &evaluation) const
{
    ResolverProfileScope profileScope(resolverProfile.segmentsNs, resolverProfile.segmentsCalls,
                                      "resolveSegments");
    ResolveOriginScope originScope("resolveSegments");
    if (mOptions.compilerType != CppCompilerType::Clang && segments.count() == 1
            && segments.first().name == QLatin1String("__type_pack_element")) {
        QVector<TemplateArgument> expandedArguments;
        for (const TemplateArgument &argument : segments.first().arguments) {
            const QVector<TemplateArgument> *pack = nullptr;
            if (argument.kind == TemplateArgumentKind::Type && argument.type)
                pack = findParameterPack(bindings, argument.type->qualifiedName);
            if (pack)
                expandedArguments += *pack;
            else
                expandedArguments.append(argument);
        }
        if (expandedArguments.count() < 2)
            return {};
        const TemplateArgument &first = expandedArguments.first();
        QString indexExpression = first.kind == TemplateArgumentKind::NonType
                ? first.constantExpression
                : (first.type ? first.type->qualifiedNameText : QString());
        bool ok = false;
        const qlonglong indexValue = evaluateConstantValue(
                    indexExpression, bindings, context, evaluation).toLongLong(&ok, 0);
        if (!ok || indexValue < 0 || indexValue >= expandedArguments.count() - 1)
            return {};
        const TemplateArgument &selected = expandedArguments.at(int(indexValue) + 1);
        if (selected.kind != TemplateArgumentKind::Type || !selected.type)
            return {};
        TypeInfo result = resolveType(*selected.type, bindings, context, evaluation);
        if (result.qualifiedName.isEmpty())
            return {};
        ClassInstance instance = classInstanceFromResolvedType(result, bindings, context, evaluation);
        if (instance.type.qualifiedName.isEmpty()) {
            instance.type = result;
            instance.declaration = result.declaration.lock();
        }
        return instance;
    }
    int index = 0;
    PStatement declaration;
    PTemplateBindingFrame environment = bindings;
    bool substitutedFirstSegment = false;
    if (segments.count() > 1 && segments.first().arguments.isEmpty()) {
        if (const TemplateArgument *binding = findBinding(bindings, segments.first().name)) {
            if (binding->kind != TemplateArgumentKind::Type || !binding->type)
                return {};
            PStatement bindingDeclaration = binding->type->declaration.lock();
            ClassInstance owner;
            if (bindingDeclaration && (bindingDeclaration->kind == StatementKind::Class
                                       || bindingDeclaration->kind == StatementKind::Lambda)) {
                owner = classInstanceFromResolvedType(*binding->type, bindings, context, evaluation);
            } else {
                owner = resolveTypeInstance(*binding->type, bindings, context, evaluation);
            }
            MemberResolution member = findMember(owner, segments[1].name, evaluation);
            if (!member.statement)
                return {};
            declaration = member.statement;
            environment = member.owner.bindings;
            index = 1;
            substitutedFirstSegment = true;
        }
    }
    if (!substitutedFirstSegment) {
        declaration = reference.declaration.lock();
        bool declarationMatches = declaration
                && (declaration->fullName == reference.qualifiedName
                    || (segments.count() == 1 && declaration->command == segments.first().name));
        if (!declarationMatches) {
            declaration = findDeclaration(
                        segments.first().name,
                        globallyQualified ? PStatement() : context, true,
                        segments.first().elaboratedKind);
        } else if (declaration->fullName == reference.qualifiedName) {
            index = segments.count() - 1;
        }
    }
    while (declaration && index < segments.count()) {
        if (++evaluation.operationCount > 4096)
            return {};
        const TypeNameSegment &segment = segments[index];
        TypeInfo instance;
        instance.qualifiedName = declaration->fullName;
        instance.declaration = declaration;
        instance.templateArguments = segment.arguments;
        QVector<TemplateArgument> expandedArguments;
        for (const TemplateArgument &argument : instance.templateArguments) {
            const QVector<TemplateArgument> *pack = nullptr;
            if (argument.kind == TemplateArgumentKind::Type && argument.type)
                pack = findParameterPack(bindings, argument.type->qualifiedName);
            if (pack) {
                expandedArguments += *pack;
                continue;
            }
            if (argument.kind == TemplateArgumentKind::Type && argument.type
                    && argument.constantExpression.trimmed().endsWith("...")) {
                const QString patternText = argument.constantExpression.trimmed().left(
                            argument.constantExpression.trimmed().size() - 3).trimmed();
                CppTokenizer patternTokenizer;
                patternTokenizer.tokenize({patternText});
                QStringList foundPacks;
                for (int ti = 0; ti < patternTokenizer.tokenCount(); ++ti) {
                    const auto &tok = patternTokenizer.tokens().at(ti);
                    if (tok.kind != CppTokenizer::TokenKind::Identifier)
                        continue;
                    if (ti > 0 && patternTokenizer.tokens().at(ti - 1).text == "::")
                        continue;
                    if (!foundPacks.contains(tok.text) && findParameterPack(bindings, tok.text))
                        foundPacks.append(tok.text);
                }
                if (!foundPacks.isEmpty()) {
                    const QVector<TemplateArgument> *firstPack = findParameterPack(
                                bindings, foundPacks.first());
                    const int packSize = firstPack ? firstPack->size() : 0;
                    for (int elemIndex = 0; elemIndex < packSize; ++elemIndex) {
                        QStringList rebuiltTokens;
                        for (int ti = 0; ti < patternTokenizer.tokenCount(); ++ti) {
                            const auto &tok = patternTokenizer.tokens().at(ti);
                            bool replaced = false;
                            if (tok.kind == CppTokenizer::TokenKind::Identifier
                                    && (ti == 0 || patternTokenizer.tokens().at(ti - 1).text != "::")) {
                                const QString elemPackName = tok.text;
                                const QVector<TemplateArgument> *elemPack =
                                        findParameterPack(bindings, elemPackName);
                                if (foundPacks.contains(elemPackName) && elemPack
                                        && elemIndex < elemPack->size()) {
                                    const TemplateArgument &elem = elemPack->at(elemIndex);
                                    rebuiltTokens.append(elem.kind == TemplateArgumentKind::Type && elem.type
                                            ? elem.type->toString() : elem.constantExpression);
                                    replaced = true;
                                }
                            }
                            if (!replaced)
                                rebuiltTokens.append(tok.text);
                        }
                        const QString expandedText = joinExpressionTokens(rebuiltTokens);
                        TypeInfo expandedType = parseTypeText(expandedText, evaluation);
                        if (expandedType.qualifiedName.isEmpty())
                            return {};
                        TemplateArgument expandedArg = TemplateArgument::fromType(expandedType);
                        expandedArg.constantExpression = expandedText;
                        expandedArguments.append(expandedArg);
                    }
                    continue;
                }
            }
            if (argument.kind == TemplateArgumentKind::NonType) {
                QString pattern = argument.constantExpression.trimmed();
                if (pattern.endsWith("...")) {
                    pattern.chop(3);
                    CppTokenizer patternTokenizer;
                    patternTokenizer.tokenize({pattern});
                    QSet<QString> identifiers;
                    for (const auto &token : patternTokenizer.tokens()) {
                        if (token.kind == CppTokenizer::TokenKind::Identifier)
                            identifiers.insert(token.text);
                    }
                    bool foundPack = false;
                    for (const QString &identifier : identifiers) {
                        const QVector<TemplateArgument> *constantPack = findParameterPack(
                                    bindings, identifier);
                        if (!constantPack)
                            continue;
                        foundPack = true;
                        for (const TemplateArgument &packArgument : *constantPack) {
                            QString expanded = substituteIdentifier(
                                        pattern, identifier, packArgument.toString());
                            QString value = evaluateConstantValue(
                                        expanded, bindings, context, evaluation);
                            expandedArguments.append(TemplateArgument::fromConstant(
                                    value.isEmpty() ? expanded : value));
                        }
                        break;
                    }
                    if (foundPack)
                        continue;
                }
            }
            expandedArguments.append(argument);
        }
        instance.templateArguments = expandedArguments;
        const bool hasTemplateParamFields = declaration
                && declaration->kind != StatementKind::Namespace
                && declaration->kind != StatementKind::InlineAlias;
        const auto *normalDeclaration = hasTemplateParamFields
                ? static_cast<const Statement *>(declaration.get()) : nullptr;
        for (int argumentIndex = 0; argumentIndex < instance.templateArguments.count();
             ++argumentIndex) {
            TemplateArgument &argument = instance.templateArguments[argumentIndex];
            if (normalDeclaration && argumentIndex < normalDeclaration->templateParameters.count()
                    && normalDeclaration->templateParameters[argumentIndex].kind
                    == TemplateParameterKind::NonType) {
                if (argument.constantExpression.isEmpty() && argument.type) {
                    argument.constantExpression = argument.type->qualifiedNameText.isEmpty()
                            ? argument.type->qualifiedName : argument.type->qualifiedNameText;
                }
                argument.kind = TemplateArgumentKind::NonType;
                argument.type.reset();
            }
            if (argument.kind == TemplateArgumentKind::NonType) {
                QString value = evaluateConstantValue(
                        argument.constantExpression, bindings, context, evaluation);
                if (!value.isEmpty())
                    argument.constantExpression = value;
                continue;
            }
            if (normalDeclaration && argumentIndex < normalDeclaration->templateParameters.count()
                    && normalDeclaration->templateParameters[argumentIndex].kind
                    == TemplateParameterKind::TemplateTemplate) {
                continue;
            }
            if (argument.kind != TemplateArgumentKind::Type || !argument.type)
                continue;
            const TemplateArgument *binding = findBinding(bindings, argument.type->qualifiedName);
            if (binding && binding->kind == TemplateArgumentKind::NonType) {
                argument.kind = TemplateArgumentKind::NonType;
                argument.constantExpression = binding->constantExpression;
                argument.type.reset();
                continue;
            }
            TypeInfo input = *argument.type;
            argument.type = std::make_shared<TypeInfo>(resolveType(
                    input, bindings, context, evaluation));
            if (argument.type->qualifiedName.isEmpty())
                return {};
        }

        if (isAlias(declaration)) {
            QString aliasKey = QString("%1:%2").arg(reinterpret_cast<quintptr>(declaration.get()),
                                                    0, 16).arg(profiledTypeString(instance));
            if (evaluation.aliases.contains(aliasKey))
                return {};
            evaluation.aliases.insert(aliasKey);
            PTemplateBindingFrame localBindings = declarationBindings(
                    declaration, instance, environment, evaluation);
            if (!localBindings->complete) {
                evaluation.aliases.remove(aliasKey);
                return {};
            }
            ConstraintSatisfaction satisfaction = constraintsSatisfied(
                    declaration, localBindings, declaration->parentScope.lock(), evaluation);
            if (satisfaction == ConstraintSatisfaction::Unsatisfied) {
                evaluation.aliases.remove(aliasKey);
                return {};
            }
            TypeInfo targetType = static_cast<const Statement *>(declaration.get())->typeInfo;
            PStatement targetDeclaration = targetType.declaration.lock();
            if (!instance.templateArguments.isEmpty() && targetType.templateArguments.isEmpty()
                    && targetDeclaration && targetDeclaration->kind == StatementKind::Class
                    && !static_cast<const Statement *>(targetDeclaration.get())->templateParameters.isEmpty()) {
                targetType.templateArguments = instance.templateArguments;
            }
            ClassInstance target = resolveTypeInstance(targetType, localBindings,
                                                       declaration->parentScope.lock(), evaluation);
            evaluation.aliases.remove(aliasKey);
            if (target.type.qualifiedName.isEmpty())
                return {};
            inheritDisplayAliases(targetType, target.type);
            if (!target.type.aliasDeclaration.lock()) {
                const TemplateArgument *binding = findBinding(
                            localBindings, targetType.qualifiedName);
                if (binding && binding->kind == TemplateArgumentKind::Type && binding->type)
                    target.type.aliasDeclaration = binding->type->aliasDeclaration.lock();
            }
            if (!target.type.aliasDeclaration.lock())
                target.type.aliasDeclaration = declaration;
            if (index + 1 == segments.count()) {
                applyReference(target.type, reference);
                return target;
            }
            MemberResolution member = findMember(target, segments[index + 1].name,
                                                 evaluation);
            declaration = member.statement;
            environment = member.owner.bindings;
            ++index;
            continue;
        }

        if (declaration->kind == StatementKind::Class) {
            if (!segment.hasTemplateArguments) {
                for (PStatement scope = context; scope; scope = scope->parentScope.lock()) {
                    if (scope->kind != StatementKind::Class)
                        continue;
                    PStatement primary = scope;
                    if (static_cast<const Statement *>(scope.get())->templateKind
                            != TemplateDeclarationKind::Primary) {
                        primary = findDeclaration(scope->command.section('<', 0, 0),
                                                  scope->parentScope.lock(), true);
                    }
                    if (scope == declaration || primary == declaration) {
                        declaration = scope;
                        instance.declaration = scope;
                        instance.qualifiedName = scope->fullName;
                        break;
                    }
                }
            }
            if (!segment.hasTemplateArguments && !static_cast<const Statement *>(declaration.get())->templateParameters.isEmpty()) {
                PStatement scope = context;
                while (scope && scope != declaration)
                    scope = scope->parentScope.lock();
                if (scope == declaration) {
                    PTemplateBindingFrame current = environment;
                    while (current && current->owner != declaration.get())
                        current = current->parent;
                    if (current) {
                        QVector<TemplateArgument> arguments;
                        static const TypeInfo emptyPattern;
                        const PTypeInfo &patternPtr = static_cast<const Statement *>(declaration.get())->templatePattern;
                        const TypeInfo &pattern = patternPtr ? *patternPtr : emptyPattern;
                        if (!pattern.templateArguments.isEmpty()) {
                            for (const TemplateArgument &argument : pattern.templateArguments) {
                                TemplateArgument resolved = argument;
                                if (argument.kind == TemplateArgumentKind::Type && argument.type) {
                                    resolved = TemplateArgument::fromType(resolveType(
                                            *argument.type, current, declaration, evaluation));
                                } else if (argument.kind == TemplateArgumentKind::NonType) {
                                    QString value = evaluateConstantValue(
                                            argument.constantExpression, current, declaration, evaluation);
                                    resolved = TemplateArgument::fromConstant(
                                            value.isEmpty() ? argument.constantExpression : value);
                                }
                                arguments.append(resolved);
                            }
                        } else {
                            for (const TemplateParameterInfo &parameter : static_cast<const Statement *>(declaration.get())->templateParameters) {
                                auto argument = current->values.constFind(parameter.name);
                                if (argument == current->values.constEnd())
                                    break;
                                arguments.append(argument.value());
                            }
                            if (arguments.count() != static_cast<const Statement *>(declaration.get())->templateParameters.count())
                                arguments.clear();
                        }
                        instance.templateArguments = arguments;
                    }
                }
            }
            TemplateDeclarationKind declarationTemplateKind =
                    static_cast<const Statement *>(declaration.get())->templateKind;
            if (declarationTemplateKind == TemplateDeclarationKind::PartialSpecialization
                    || declarationTemplateKind == TemplateDeclarationKind::ExplicitSpecialization) {
                PStatement primary = findDeclaration(
                            declaration->command.section('<', 0, 0),
                            declaration->parentScope.lock(), true);
                if (primary) {
                    declaration = primary;
                    instance.declaration = primary;
                    instance.qualifiedName = primary->fullName;
                }
            }
            environment = declarationBindings(declaration, instance, environment, evaluation);
            ClassInstance selected = selectSpecialization({instance, declaration, environment},
                                                          evaluation);
            if (!selected.declaration)
                return {};
            declaration = selected.declaration;
            instance = selected.type;
            environment = selected.bindings;
        }
        if (index + 1 == segments.count()) {
            applyReference(instance, reference);
            return {instance, declaration, environment};
        }

        if (declaration->kind == StatementKind::Class && index + 2 == segments.count()) {
            TypeInfo trait = traitMemberType({instance, declaration, environment},
                                             segments[index + 1].name, evaluation);
            if (!trait.qualifiedName.isEmpty()) {
                ClassInstance result = classInstanceFromResolvedType(trait, environment, context,
                                                                     evaluation);
                if (result.type.qualifiedName.isEmpty()) {
                    result.type = trait;
                    result.declaration = trait.declaration.lock();
                }
                applyReference(result.type, reference);
                return result;
            }
        }
        MemberResolution member;
        if (declaration->kind == StatementKind::Class) {
            QSet<QString> visited;
            QList<MemberResolution> candidates = memberCandidates(
                    {instance, declaration, environment}, segments[index + 1].name,
                    visited, evaluation, false);
            if (!candidates.isEmpty())
                member = candidates.first();
        } else if (declaration->kind == StatementKind::Namespace) {
            QStringList qualifiedParts;
            for (int i = 0; i <= index + 1; ++i)
                qualifiedParts.append(segments[i].name);
            member.statement = findDeclaration(qualifiedParts.join("::"), context, true);
            member.owner = {instance, declaration, environment};
        } else if (isEnumDeclarationKind(declaration->kind)) {
            member.statement = findMemberDeclaration(declaration, segments[index + 1].name);
            member.owner = {instance, declaration, environment};
        }
        if (!member.statement && declaration->kind == StatementKind::Class)
            return {};
        declaration = member.statement;
        environment = member.owner.bindings;
        ++index;
    }
    if (evaluation.operationCount > 4096 || evaluation.resolutionFailed)
        return {};
    TypeInfo unresolved = reference;
    unresolved.declaration.reset();
    QStringList names;
    for (const TypeNameSegment &segment : segments)
        names.append(segment.name);
    unresolved.qualifiedName = (globallyQualified ? "::" : "") + names.join("::");
    bool hasOuterArguments = false;
    for (int i = 0; i + 1 < segments.count(); ++i)
        hasOuterArguments |= !segments[i].arguments.isEmpty();
    if (hasOuterArguments) {
        unresolved.templateArguments.clear();
    } else {
        unresolved.templateArguments = segments.last().arguments;
        unresolved.qualifiedNameText.clear();
        for (TemplateArgument &argument : unresolved.templateArguments) {
            if (argument.kind == TemplateArgumentKind::Type && argument.type) {
                argument.type = std::make_shared<TypeInfo>(resolveType(
                        *argument.type, bindings, context, evaluation));
            }
        }
    }
    return {unresolved, {}, {}};
}

bool CppTypeResolver::parseTypeNameSegments(const QString &text,
                                            QVector<TypeNameSegment> &segments,
                                            bool &globallyQualified,
                                            EvaluationContext &evaluation,
                                            bool materializeArguments) const
{
    const auto &cache = materializeArguments ? evaluation.parsedTypeNames
                                             : evaluation.parsedTypePatterns;
    bool cacheEnabled = evaluation.caches.testFlag(materializeArguments
                                                   ? CacheLevel::ParsedTypeName
                                                   : CacheLevel::ParsedTypePattern);
    auto cached = cacheEnabled ? cache->constFind(text) : cache->constEnd();
    traceSyntaxAttempt(materializeArguments ? "parseTypeNameSegments/eager"
                                            : "parseTypeNameSegments/lazy",
                       text, cached != cache->constEnd());
    if (cached != cache->constEnd()) {
        segments = cached->segments;
        globallyQualified = cached->globallyQualified;
        return !segments.isEmpty();
    }
    if (!text.isEmpty() && !text.contains(QLatin1Char('<'))) {
        auto isAsciiIdStart = [](QChar c) {
            return (c >= QLatin1Char('a') && c <= QLatin1Char('z'))
                    || (c >= QLatin1Char('A') && c <= QLatin1Char('Z')) || c == QLatin1Char('_');
        };
        auto isAsciiIdPart = [&](QChar c) {
            return isAsciiIdStart(c) || (c >= QLatin1Char('0') && c <= QLatin1Char('9'));
        };
        const bool isGlobal = text.startsWith(QLatin1String("::"));
        int pos = isGlobal ? 2 : 0;
        QVector<TypeNameSegment> plainSegments;
        bool validPlain = pos < text.size() && isAsciiIdStart(text.at(pos));
        while (validPlain && pos < text.size()) {
            const int partStart = pos;
            ++pos;
            while (pos < text.size() && isAsciiIdPart(text.at(pos)))
                ++pos;
            const QStringView partView(text.constData() + partStart, pos - partStart);
            if (partView == QLatin1String("const") || partView == QLatin1String("volatile")
                    || partView == QLatin1String("typename") || partView == QLatin1String("class")
                    || partView == QLatin1String("struct") || partView == QLatin1String("union")
                    || partView == QLatin1String("enum") || partView == QLatin1String("template")) {
                validPlain = false;
                break;
            }
            TypeNameSegment segment;
            segment.name = partView.toString();
            plainSegments.append(segment);
            if (pos == text.size())
                break;
            if (text.at(pos) != QLatin1Char(':') || pos + 1 >= text.size()
                    || text.at(pos + 1) != QLatin1Char(':')) {
                validPlain = false;
                break;
            }
            pos += 2;
            if (pos >= text.size() || !isAsciiIdStart(text.at(pos))) {
                validPlain = false;
                break;
            }
        }
        if (validPlain) {
            globallyQualified = isGlobal;
            segments = std::move(plainSegments);
            if (cacheEnabled)
                cache->insert(text, {segments, globallyQualified});
            return true;
        }
    }
    ResolverProfileScope profileScope(resolverProfile.parseSegmentsNs,
                                      resolverProfile.parseSegmentsCalls, "parseTypeNameSegments");
    traceTokenizeOrigin("parseTypeNameSegments");
    CppTokenizer tokenizer;
    tokenizer.tokenize({text});
    const CppTokenizer::TokenList &tokens = tokenizer.tokens();
    int index = 0;
    globallyQualified = false;
    ElaboratedTypeKind elaboratedKind = ElaboratedTypeKind::None;
    while (index < tokens.count() && (tokens[index].text == "typename"
                                      || tokens[index].text == "class"
                                      || tokens[index].text == "struct"
                                      || tokens[index].text == "union"
                                      || tokens[index].text == "enum")) {
        if (tokens[index].text == "enum")
            elaboratedKind = ElaboratedTypeKind::Enum;
        else if (elaboratedKind == ElaboratedTypeKind::None) {
            if (tokens[index].text == "class")
                elaboratedKind = ElaboratedTypeKind::Class;
            else if (tokens[index].text == "struct")
                elaboratedKind = ElaboratedTypeKind::Struct;
            else if (tokens[index].text == "union")
                elaboratedKind = ElaboratedTypeKind::Union;
        }
        ++index;
    }
    if (index < tokens.count() && tokens[index].text == "::") {
        globallyQualified = true;
        ++index;
    }

    auto appendText = [](QString &target, const QString &part) {
        if (!target.isEmpty() && !part.isEmpty()
                && isCppIdPartChar(target.back())
                && isCppIdPartChar(part.front())) {
            target += ' ';
        }
        target += part;
    };
    auto parseArgument = [&](const QString &argumentText) {
        const QString trimmed = argumentText.trimmed();
        const bool packExpansion = trimmed.endsWith("...");
        const QString typeText = packExpansion ? trimmed.left(trimmed.size() - 3).trimmed() : trimmed;
        if (packExpansion && (typeText.startsWith('(') || typeText.endsWith("::value")))
            return TemplateArgument::fromConstant(trimmed);
        if (!materializeArguments) {
            TemplateArgument result;
            result.kind = TemplateArgumentKind::Type;
            result.constantExpression = trimmed;
            return result;
        }
        TypeInfo argumentType = parseTypeText(typeText, evaluation);
        if (!argumentType.qualifiedName.isEmpty()) {
            TemplateArgument result = TemplateArgument::fromType(argumentType);
            result.constantExpression = trimmed;
            return result;
        }
        return TemplateArgument::fromConstant(trimmed);
    };

    while (index < tokens.count()) {
        if (tokens[index].kind != CppTokenizer::TokenKind::Identifier
                && tokens[index].kind != CppTokenizer::TokenKind::Operator) {
            return false;
        }
        TypeNameSegment segment;
        while (index < tokens.count()
               && tokens[index].kind == CppTokenizer::TokenKind::Identifier) {
            const QString word = tokens[index++].text;
            if (word == "const")
                segment.qualifiers.setFlag(TypeQualifier::Const);
            else if (word == "volatile")
                segment.qualifiers.setFlag(TypeQualifier::Volatile);
            else
                appendText(segment.name, word);
        }
        if (segment.name == "decltype" && index < tokens.count()
                && tokens[index].text == "(" && tokens[index].matchingBracketIndex > index) {
            int close = tokens[index].matchingBracketIndex;
            for (; index <= close && index < tokens.count(); ++index)
                appendText(segment.name, tokens[index].text);
        }
        if (index < tokens.count() && tokens[index].text == "<") {
            segment.hasTemplateArguments = true;
            ++index;
            int level = 1;
            QString argumentText;
            auto finishArgument = [&]() {
                if (!argumentText.trimmed().isEmpty())
                    segment.arguments.append(parseArgument(argumentText));
                argumentText.clear();
                return true;
            };
            bool closed = false;
            while (index < tokens.count()) {
                const QString &part = tokens[index].text;
                if (tokens[index].matchingBracketIndex > index && part != "<") {
                    int close = tokens[index].matchingBracketIndex;
                    for (; index <= close && index < tokens.count(); ++index)
                        appendText(argumentText, tokens[index].text);
                    continue;
                }
                if (part == "<") {
                    ++level;
                    appendText(argumentText, part);
                    ++index;
                    continue;
                }
                if (part == ">" || part == ">>") {
                    int closingCount = part.length();
                    ++index;
                    while (closingCount-- > 0) {
                        --level;
                        if (level == 0) {
                            if (!finishArgument())
                                return false;
                            closed = true;
                            break;
                        }
                        appendText(argumentText, ">");
                    }
                    if (closed)
                        break;
                    continue;
                }
                if (part == "," && level == 1) {
                    if (!finishArgument())
                        return false;
                    ++index;
                    continue;
                }
                appendText(argumentText, part);
                ++index;
            }
            if (!closed)
                return false;
        }
        if (segments.isEmpty())
            segment.elaboratedKind = elaboratedKind;
        segments.append(segment);
        if (index == tokens.count())
            break;
        if (tokens[index++].text != "::" || index == tokens.count())
            return false;
        if (tokens[index].text == "template") {
            segments.last().templateKeyword = true;
            ++index;
        }
    }
    if (segments.isEmpty())
        return false;
    if (cacheEnabled)
        cache->insert(text, {segments, globallyQualified});
    return true;
}

void CppTypeResolver::materializeTemplateArguments(TypeInfo &type,
                                                   EvaluationContext &evaluation) const
{
    ResolverProfileScope profileScope(resolverProfile.materializeNs,
                                      resolverProfile.materializeCalls, "materialize");
    if (!type.templateArguments.isEmpty() || !type.qualifiedNameText.contains('<'))
        return;
    QVector<TypeNameSegment> segments;
    bool globallyQualified = false;
    if (!parseTypeNameSegments(type.qualifiedNameText, segments, globallyQualified, evaluation))
        return;
    if (!segments.isEmpty() && segments.last().hasTemplateArguments)
        type.templateArguments = segments.last().arguments;
}

void CppTypeResolver::materializeTemplateArgumentPatterns(
        TypeInfo &type, EvaluationContext &evaluation) const
{
    if (!type.templateArguments.isEmpty() || !type.qualifiedNameText.contains('<'))
        return;
    QVector<TypeNameSegment> segments;
    bool globallyQualified = false;
    if (!parseTypeNameSegments(type.qualifiedNameText, segments, globallyQualified, evaluation,
                               false)) {
        return;
    }
    if (!segments.isEmpty() && segments.last().hasTemplateArguments)
        type.templateArguments = segments.last().arguments;
}

TypeInfo CppTypeResolver::parseTypeText(const QString &text, EvaluationContext &evaluation,
                                        bool materializeArguments) const
{
    bool cacheEnabled = evaluation.caches.testFlag(CacheLevel::ParsedTypeText);
    auto cached = cacheEnabled ? evaluation.parsedTypeTexts->constFind(text)
                               : evaluation.parsedTypeTexts->constEnd();
    traceSyntaxAttempt("parseTypeText", text, cached != evaluation.parsedTypeTexts->constEnd());
    if (cached != evaluation.parsedTypeTexts->constEnd())
        return cached.value();
    bool simpleNameCandidate = !text.isEmpty()
            && (isCppIdStartChar(text.front()) || text.front() == ':')
            && (isCppIdPartChar(text.back()) || text.back() == '>')
            && text != "false" && text != "true" && text != "nullptr";
    if (simpleNameCandidate) {
        QVector<TypeNameSegment> segments;
        bool globallyQualified = false;
        if (parseTypeNameSegments(text, segments, globallyQualified, evaluation,
                                  materializeArguments)) {
            bool simpleType = true;
            TypeQualifiers qualifiers = TypeQualifier::None;
            QStringList names;
            for (const TypeNameSegment &segment : segments) {
                qualifiers |= segment.qualifiers;
                simpleType &= !segment.name.isEmpty() && !segment.name.startsWith("decltype")
                        && (!segment.name.contains(' ') || isBuiltinTypeName(segment.name));
                names.append(segment.name);
            }
            if (simpleType) {
                TypeInfo result;
                result.qualifiedName = (globallyQualified ? "::" : "") + names.join("::");
                result.qualifiedNameText = text;
                result.qualifiers = qualifiers;
                if (!segments.isEmpty())
                    result.templateArguments = segments.last().arguments;
                if (cacheEnabled)
                    evaluation.parsedTypeTexts->insert(text, result);
                return result;
            }
        }
    }
    ResolverProfileScope profileScope(resolverProfile.parseTypeTextNs,
                                      resolverProfile.parseTypeTextCalls, "parseTypeText");
    traceTokenizeOrigin("parseTypeText");
    CppTokenizer tokenizer;
    tokenizer.tokenize({text});
    QVector<PreprocessedToken> tokenViews = toTokenList(tokenizer.tokens());
    TokenCursor cursor(tokenViews);
    CppDeclarationParser parser(cursor);
    DeclSpecifierInfo specifiers;
    if (!parser.parseDeclSpecifierSeq(specifiers))
        return {};
    if (cursor.currentText() == QLatin1String("(")) {
        TokenCursor::Checkpoint suffixStart = cursor.checkpoint();
        TypeDerivation function;
        if (parser.parseFunctionSuffix(function) && cursor.atEnd()) {
            specifiers.type.derivations.append(function);
            return specifiers.type;
        }
        cursor.restore(suffixStart);
    }
    DeclaratorInfo declarator;
    if (!parser.parseDeclarator(declarator) || !cursor.atEnd())
        return {};
    TypeInfo result = specifiers.type;
    result.derivations += declarator.derivations;
    if (cacheEnabled && !result.qualifiedName.isEmpty())
        evaluation.parsedTypeTexts->insert(text, result);
    return result;
}

CppTypeResolver::ClassInstance CppTypeResolver::classInstanceFromResolvedType(
        const TypeInfo &type, const PTemplateBindingFrame &bindings,
        const PStatement &context, EvaluationContext &evaluation) const
{
    ResolverProfileScope profileScope(resolverProfile.classInstanceNs,
                                      resolverProfile.classInstanceCalls, "classInstance");
    ClassInstance result;
    result.type = type;
    result.declaration = result.type.declaration.lock();
    if (!result.declaration)
        result.declaration = findDeclaration(result.type.qualifiedName, context, true);
    if (!result.declaration || (result.declaration->kind != StatementKind::Class
                                && result.declaration->kind != StatementKind::Lambda)) {
        return {};
    }
    TemplateDeclarationKind resultTemplateKind = result.declaration->kind == StatementKind::Class
            ? static_cast<const Statement *>(result.declaration.get())->templateKind
            : TemplateDeclarationKind::None;
    if (resultTemplateKind == TemplateDeclarationKind::PartialSpecialization
            || resultTemplateKind == TemplateDeclarationKind::ExplicitSpecialization) {
        QString primaryName = result.declaration->command.section('<', 0, 0);
        PStatement primary = findDeclaration(primaryName, result.declaration->parentScope.lock(),
                                             true);
        if (!primary)
            return {};
        result.declaration = primary;
        result.type.declaration = primary;
        result.type.qualifiedName = primary->fullName;
    }
    result.bindings = declarationBindings(result.declaration, result.type, bindings, evaluation);
    if (!result.bindings->complete)
        return {};
    if (result.declaration->kind == StatementKind::Class)
        return selectSpecialization(result, evaluation);
    return result;
}

CppTypeResolver::ClassInstance CppTypeResolver::selectSpecialization(
        const ClassInstance &primary, EvaluationContext &evaluation) const
{
    ResolverProfileScope profileScope(resolverProfile.specializationNs,
                                      resolverProfile.specializationCalls, "selectSpecialization");
    if (!primary.bindings || !primary.bindings->complete)
        return {};
    if (!primary.declaration || primary.declaration->kind != StatementKind::Class
            || static_cast<const Statement *>(primary.declaration.get())->templateKind != TemplateDeclarationKind::Primary) {
        return primary;
    }
    QString cacheKey = QString::number(reinterpret_cast<quintptr>(primary.declaration.get()), 16) + "|"
            + QString::number(reinterpret_cast<quintptr>(primary.bindings.get()), 16);
    bool cacheEnabled = evaluation.caches.testFlag(CacheLevel::SelectedSpecialization);
    auto cached = cacheEnabled ? evaluation.selectedSpecializations->constFind(cacheKey)
                               : evaluation.selectedSpecializations->constEnd();
    traceSyntaxAttempt("selectSpecialization", cacheKey,
                       cached != evaluation.selectedSpecializations->constEnd());
    if (cached != evaluation.selectedSpecializations->constEnd())
        return cached.value();
    auto cacheResult = [&](const ClassInstance &selected) {
        if (cacheEnabled && selected.declaration
                && evaluation.operationCount <= 4096 && !evaluation.resolutionFailed) {
            evaluation.selectedSpecializations->insert(cacheKey, selected);
        }
        return selected;
    };
    if (resolverProfile.traceEnabled) {
        traceSpecialization(primary.declaration->fullName + "|"
                            + primary.type.toString());
    }
    ClassInstance result = primary;
    const auto &primaryParameters =
            static_cast<const Statement *>(primary.declaration.get())->templateParameters;
    result.type.templateArguments.clear();
    int positionalIndex = 0;
    for (const TemplateParameterInfo &parameter : primaryParameters) {
        if (parameter.parameterPack) {
            if (parameter.name.isEmpty()) {
                while (positionalIndex < primary.type.templateArguments.count())
                    result.type.templateArguments.append(
                                primary.type.templateArguments.at(positionalIndex++));
                continue;
            }
            auto pack = primary.bindings->parameterPacks.constFind(parameter.name);
            if (pack == primary.bindings->parameterPacks.constEnd())
                return {};
            result.type.templateArguments += pack.value();
            positionalIndex += pack.value().count();
            continue;
        }
        if (parameter.name.isEmpty()) {
            if (positionalIndex < primary.type.templateArguments.count()) {
                result.type.templateArguments.append(
                            primary.type.templateArguments.at(positionalIndex));
            } else {
                QString defaultText = parameter.defaultArgumentText;
                if (defaultText.isEmpty()
                        && positionalIndex < static_cast<const Statement *>(primary.declaration.get())->inheritedDefaultArgumentTexts.count())
                    defaultText = static_cast<const Statement *>(primary.declaration.get())->inheritedDefaultArgumentTexts.at(positionalIndex);
                if (defaultText.isEmpty())
                    return {};
                result.type.templateArguments.append(resolveArgument(
                            defaultText, parameter.kind, primary.bindings,
                            primary.declaration->parentScope.lock(), evaluation));
            }
            ++positionalIndex;
            continue;
        }
        auto argument = primary.bindings->values.constFind(parameter.name);
        if (argument == primary.bindings->values.constEnd())
            return {};
        result.type.templateArguments.append(argument.value());
        ++positionalIndex;
    }


    PStatement parent = primary.declaration->parentScope.lock();
    QList<PStatement> scopes;
    scopes.append(parent);
    QString prefix = primary.declaration->command + "<";
    QList<PStatement> partialMatches;
    bool unknown = false;
    for (const PStatement &scope : scopes) {
        const StatementMap &children = mModel.childrenStatements(scope);
        for (auto it = children.lowerBound(prefix);
             it != children.end() && it.key().startsWith(prefix); ++it) {
            PStatement candidate = it.value();
            if (candidate && candidate->kind == StatementKind::InlineAlias) {
                auto *alias = static_cast<InlineAliasStatement *>(candidate.get());
                candidate = alias->target.lock();
            }
            if (!candidate || candidate->kind != StatementKind::Class
                    || (static_cast<const Statement *>(candidate.get())->templateKind != TemplateDeclarationKind::ExplicitSpecialization
                        && static_cast<const Statement *>(candidate.get())->templateKind != TemplateDeclarationKind::PartialSpecialization)) {
                continue;
            }
            TemplateBindings bindings;
            QHash<QString, QVector<TemplateArgument>> packs;
            EvaluationContext candidateEvaluation = evaluation;
            SpecializationMatch match = matchSpecialization(candidate, result.type.templateArguments,
                                                            parent, bindings, packs,
                                                            candidateEvaluation);
            evaluation.operationCount = candidateEvaluation.operationCount;
            if (candidateEvaluation.resolutionFailed && match != SpecializationMatch::NoMatch)
                match = SpecializationMatch::Unknown;
            if (match == SpecializationMatch::Unknown) {
                unknown = true;
                continue;
            }
            if (match != SpecializationMatch::Match)
                continue;
            if (static_cast<const Statement *>(candidate.get())->templateKind == TemplateDeclarationKind::ExplicitSpecialization) {
                auto selectedBindings = std::make_shared<TemplateBindingFrame>();
                selectedBindings->owner = candidate.get();
                selectedBindings->parent = primary.bindings->parent;
                result.declaration = candidate;
                result.bindings = selectedBindings;
                result.type.declaration = candidate;
                return cacheResult(result);
            }
            partialMatches.append(candidate);
            if (partialMatches.count() == 1) {
                auto selectedBindings = std::make_shared<TemplateBindingFrame>();
                selectedBindings->owner = candidate.get();
                selectedBindings->values = bindings;
                selectedBindings->parameterPacks = packs;
                selectedBindings->parent = primary.bindings->parent;
                result.declaration = candidate;
                result.bindings = selectedBindings;
                result.type.declaration = candidate;
            }
        }
    }
    if (unknown || partialMatches.count() > 1)
        return {};
    if (partialMatches.isEmpty()) {
        result.declaration = primary.declaration;
        result.bindings = primary.bindings;
        result.type.declaration = primary.declaration;
    }
    return cacheResult(result);
}

CppTypeResolver::SpecializationMatch CppTypeResolver::matchSpecialization(
        const PStatement &specialization, const QVector<TemplateArgument> &arguments,
        const PStatement &context, TemplateBindings &bindings,
        QHash<QString, QVector<TemplateArgument>> &packs, EvaluationContext &evaluation) const
{
    traceEvent(resolverProfile.specializationAttemptTrace, specialization->command);
    if (!specialization || specialization->kind == StatementKind::Namespace
            || specialization->kind == StatementKind::InlineAlias)
        return SpecializationMatch::Unknown;
    const auto *normalSpec = static_cast<const Statement *>(specialization.get());
    TypeInfo pattern = normalSpec->templatePattern ? *normalSpec->templatePattern : TypeInfo();
    Q_ASSERT(!pattern.qualifiedName.isEmpty());
    if (pattern.qualifiedName.isEmpty())
        return SpecializationMatch::Unknown;
    QVector<TemplateArgument> patArgs = pattern.templateArguments;
    QVector<TypeNameSegment> patSegments;
    bool patGlobal = false;
    if (pattern.qualifiedNameText.contains(QLatin1String("..."))
            && parseTypeNameSegments(pattern.qualifiedNameText, patSegments, patGlobal, evaluation)
            && !patSegments.isEmpty()
            && patSegments.last().arguments.count() == patArgs.count()) {
        patArgs = patSegments.last().arguments;
    }
    int packIndex = -1;
    QString packName;
    TemplateParameterKind packKind = TemplateParameterKind::Type;
    for (int i = 0; i < patArgs.count(); ++i) {
        const TemplateArgument &pa = patArgs.at(i);
        QString candidatePack;
        if (pa.kind == TemplateArgumentKind::NonType) {
            candidatePack = pa.constantExpression.trimmed();
            if (!candidatePack.endsWith("..."))
                continue;
            candidatePack.chop(3);
            candidatePack = candidatePack.trimmed();
        } else if (pa.type && pa.constantExpression.trimmed().endsWith("...")) {
            candidatePack = pa.type->qualifiedName;
        } else {
            continue;
        }
        for (const TemplateParameterInfo &tp : normalSpec->templateParameters) {
            if (tp.parameterPack && tp.name == candidatePack) {
                packIndex = i;
                packName = candidatePack;
                packKind = tp.kind;
                break;
            }
        }
        if (packIndex >= 0)
            break;
    }
    if (packIndex >= 0 && packIndex != patArgs.count() - 1)
        return SpecializationMatch::NoMatch;
    if (packIndex < 0 && patArgs.count() != arguments.count())
        return SpecializationMatch::NoMatch;
    if (packIndex >= 0 && arguments.count() < packIndex)
        return SpecializationMatch::NoMatch;
    QSet<QString> parameters;
    for (const TemplateParameterInfo &parameter : normalSpec->templateParameters)
        parameters.insert(parameter.name);
    SpecializationMatch combined = SpecializationMatch::Match;
    const int fixedCount = packIndex >= 0 ? packIndex : patArgs.count();
    for (int i = 0; i < fixedCount; ++i) {
        SpecializationMatch match = matchArgument(patArgs.at(i), arguments[i],
                                                  parameters, bindings, packs, context, evaluation);
        if (match == SpecializationMatch::NoMatch)
            return match;
        if (match == SpecializationMatch::Unknown)
            combined = match;
    }
    if (packIndex >= 0) {
        QVector<TemplateArgument> captured;
        for (int i = packIndex; i < arguments.count(); ++i) {
            const TemplateArgument &arg = arguments.at(i);
            if ((packKind == TemplateParameterKind::Type && arg.kind != TemplateArgumentKind::Type)
                    || (packKind != TemplateParameterKind::Type
                        && arg.kind != TemplateArgumentKind::NonType))
                return SpecializationMatch::NoMatch;
            captured.append(arg);
        }
        auto existing = packs.constFind(packName);
        if (existing != packs.constEnd()) {
            if (existing->size() != captured.size())
                return SpecializationMatch::NoMatch;
            for (int i = 0; i < captured.size(); ++i) {
                if (existing->at(i).toString() != captured.at(i).toString())
                    return SpecializationMatch::NoMatch;
            }
        } else {
            packs.insert(packName, captured);
        }
    }
    return combined;
}

CppTypeResolver::SpecializationMatch CppTypeResolver::matchArgument(
        const TemplateArgument &pattern, const TemplateArgument &actual,
        const QSet<QString> &parameters, TemplateBindings &bindings,
        QHash<QString, QVector<TemplateArgument>> &packs,
        const PStatement &context, EvaluationContext &evaluation) const
{
    QString patternText = pattern.constantExpression.trimmed();
    if (patternText.isEmpty() && pattern.type) {
        patternText = pattern.type->qualifiedNameText.isEmpty()
                ? pattern.type->qualifiedName : pattern.type->qualifiedNameText;
    }
    if (actual.kind == TemplateArgumentKind::NonType && parameters.contains(patternText)) {
        TemplateArgument captured = TemplateArgument::fromConstant(actual.constantExpression);
        auto existing = bindings.constFind(patternText);
        if (existing != bindings.constEnd()) {
            return existing->constantExpression == captured.constantExpression
                    ? SpecializationMatch::Match : SpecializationMatch::NoMatch;
        }
        bindings.insert(patternText, captured);
        return SpecializationMatch::Match;
    }
    TemplateArgument resolvedPattern = pattern;
    if (actual.kind == TemplateArgumentKind::Type && actual.type
            && pattern.kind == TemplateArgumentKind::Type && !pattern.type
            && !patternText.isEmpty()) {
        TypeInfo patternType = parseTypeText(patternText, evaluation, false);
        if (!patternType.qualifiedName.isEmpty()) {
            resolvedPattern = TemplateArgument::fromType(patternType);
            resolvedPattern.constantExpression = patternText;
        }
    }
    if (resolvedPattern.kind == TemplateArgumentKind::Type
            && actual.kind == TemplateArgumentKind::Type
            && resolvedPattern.type && actual.type) {
        return matchType(*resolvedPattern.type, *actual.type, parameters, bindings, packs, context,
                         evaluation);
    }
    if (actual.kind != TemplateArgumentKind::NonType || patternText.isEmpty())
        return SpecializationMatch::NoMatch;

    QString actualText = actual.constantExpression.trimmed();
    if (patternText == actualText)
        return SpecializationMatch::Match;
    bool patternLiteral = false;
    bool actualLiteral = false;
    qlonglong patternValue = patternText.toLongLong(&patternLiteral, 0);
    qlonglong actualValue = actualText.toLongLong(&actualLiteral, 0);
    if (patternLiteral && actualLiteral)
        return patternValue == actualValue ? SpecializationMatch::Match
                                           : SpecializationMatch::NoMatch;
    if ((patternText == "true" || patternText == "false")
            && (actualText == "true" || actualText == "false")) {
        return SpecializationMatch::NoMatch;
    }
    return SpecializationMatch::Unknown;
}

TypeInfo CppTypeResolver::substituteTypePattern(
        const TypeInfo &pattern, const TemplateBindings &bindings,
        const QHash<QString, QVector<TemplateArgument>> &packs,
        EvaluationContext &evaluation) const
{
    TypeInfo result = pattern;
    materializeTemplateArgumentPatterns(result, evaluation);
    const QString dtprefix = QStringLiteral("decltype(");
    if (result.qualifiedNameText.startsWith(dtprefix) && result.qualifiedNameText.endsWith(')')) {
        const QString inner = result.qualifiedNameText.mid(dtprefix.size(),
                                                           result.qualifiedNameText.size() - dtprefix.size() - 1);
        result.qualifiedName = dtprefix + substituteDecltypeInner(inner, bindings, packs) + ')';
        result.qualifiedNameText = result.qualifiedName;
        return result;
    }
    auto bound = bindings.constFind(result.qualifiedName);
    if (bound != bindings.constEnd()) {
        if (bound->kind != TemplateArgumentKind::Type || !bound->type)
            return {};
        TypeInfo replacement = *bound->type;
        applyReference(replacement, result);
        return replacement;
    }
    auto substituteArgument = [&](TemplateArgument argument,
                                  QVector<TemplateArgument> &out) -> bool {
        if (argument.kind == TemplateArgumentKind::Type && !argument.type
                && !argument.constantExpression.trimmed().isEmpty()) {
            TypeInfo parsed = parseTypeText(argument.constantExpression, evaluation, false);
            if (!parsed.qualifiedName.isEmpty())
                argument.type = std::make_shared<TypeInfo>(parsed);
        }
        QString packName;
        bool packExpansion = false;
        if (argument.kind == TemplateArgumentKind::Type && argument.type) {
            packName = argument.type->qualifiedName;
            packExpansion = argument.constantExpression.trimmed().endsWith("...")
                    || argument.type->qualifiedNameText.trimmed().endsWith("...");
        } else if (argument.kind == TemplateArgumentKind::NonType) {
            packName = argument.constantExpression.trimmed();
            packExpansion = packName.endsWith("...");
            if (packExpansion)
                packName.chop(3);
        }
        auto pack = packs.constFind(packName);
        if (pack != packs.constEnd()) {
            if (!packExpansion)
                return false;
            out += pack.value();
            return true;
        }
        if (argument.kind == TemplateArgumentKind::Type && argument.type) {
            auto nonType = bindings.constFind(argument.type->qualifiedName);
            if (nonType != bindings.constEnd()
                    && nonType->kind == TemplateArgumentKind::NonType) {
                argument.kind = TemplateArgumentKind::NonType;
                argument.constantExpression = nonType->constantExpression;
                argument.type.reset();
                out.append(argument);
                return true;
            }
            TypeInfo nested = substituteTypePattern(*argument.type, bindings, packs, evaluation);
            if (nested.qualifiedName.isEmpty())
                return false;
            argument.type = std::make_shared<TypeInfo>(nested);
            if (!packExpansion)
                argument.constantExpression = nested.toString();
        }
        out.append(argument);
        return true;
    };

    QVector<TypeNameSegment> patternSegments;
    bool patternGlobal = false;
    bool hasOuterSegmentArgs = false;
    if (result.qualifiedNameText.contains(QLatin1Char('<'))
            && parseTypeNameSegments(result.qualifiedNameText, patternSegments,
                                     patternGlobal, evaluation)) {
        for (int si = 0; si + 1 < patternSegments.size(); ++si)
            hasOuterSegmentArgs |= patternSegments[si].hasTemplateArguments;
    }
    if (hasOuterSegmentArgs) {
        QStringList rebuiltSegments;
        for (const TypeNameSegment &seg : patternSegments) {
            QString text = seg.name;
            if (seg.hasTemplateArguments) {
                QVector<TemplateArgument> segArgs;
                for (const TemplateArgument &arg : seg.arguments) {
                    if (!substituteArgument(arg, segArgs))
                        return {};
                }
                QStringList argTexts;
                for (const TemplateArgument &arg : segArgs)
                    argTexts.append(arg.toString());
                text += QLatin1Char('<') + argTexts.join(QLatin1Char(',')) + QLatin1Char('>');
            }
            rebuiltSegments.append(text);
        }
        const bool hasTypenamePrefix = result.qualifiedNameText.trimmed().startsWith(QStringLiteral("typename "))
                || result.qualifiedName.startsWith(QStringLiteral("typename "));
        const QString rebuiltText = (hasTypenamePrefix ? QStringLiteral("typename ") : QString())
                + (patternGlobal ? QStringLiteral("::") : QString())
                + rebuiltSegments.join(QStringLiteral("::"));
        TypeInfo rebuilt = result;
        rebuilt.qualifiedNameText = rebuiltText;
        rebuilt.templateArguments.clear();
        if (patternSegments.last().hasTemplateArguments) {
            QVector<TemplateArgument> lastArgs;
            for (const TemplateArgument &arg : patternSegments.last().arguments) {
                if (!substituteArgument(arg, lastArgs))
                    return {};
            }
            rebuilt.templateArguments = lastArgs;
        }
        for (TypeDerivation &derivation : rebuilt.derivations) {
            for (ParameterInfo &parameter : derivation.parameters) {
                if (!parameter.type)
                    continue;
                TypeInfo nested = substituteTypePattern(*parameter.type, bindings, packs, evaluation);
                if (nested.qualifiedName.isEmpty())
                    return {};
                parameter.type = std::make_shared<TypeInfo>(nested);
            }
        }
        return rebuilt;
    }

    QVector<TemplateArgument> substituted;
    for (TemplateArgument argument : result.templateArguments) {
        if (!substituteArgument(argument, substituted))
            return {};
    }
    result.templateArguments = substituted;
    for (TypeDerivation &derivation : result.derivations) {
        auto member = bindings.constFind(derivation.memberClass);
        if (member != bindings.constEnd() && member->kind == TemplateArgumentKind::Type
                && member->type) {
            derivation.memberClass = member->type->qualifiedName;
        }
        for (ParameterInfo &parameter : derivation.parameters) {
            if (!parameter.type)
                continue;
            TypeInfo nested = substituteTypePattern(*parameter.type, bindings, packs, evaluation);
            if (nested.qualifiedName.isEmpty())
                return {};
            parameter.type = std::make_shared<TypeInfo>(nested);
        }
    }
    if (!result.templateArguments.isEmpty())
        result.qualifiedNameText = result.qualifiedName;
    return result;
}

TypeInfo CppTypeResolver::expandTypePattern(
        const TypeInfo &type, const PStatement &context,
        QSet<const AbstractStatement *> &visited, EvaluationContext &evaluation) const
{
    TypeInfo instance = type;
    materializeTemplateArgumentPatterns(instance, evaluation);
    for (TemplateArgument &argument : instance.templateArguments) {
        if (argument.kind != TemplateArgumentKind::Type || argument.type)
            continue;
        TypeInfo parsed = parseTypeText(argument.constantExpression, evaluation, false);
        if (parsed.qualifiedName.isEmpty())
            return {};
        argument.type = std::make_shared<TypeInfo>(parsed);
    }
    PStatement declaration = instance.declaration.lock();
    if (!declaration || declaration->fullName != instance.qualifiedName)
        declaration = findDeclaration(instance.qualifiedName, context, true);
    if (!declaration)
        return instance;
    if (instance.declaration.lock() != declaration)
        instance.declaration = declaration;
    if (!isAlias(declaration)) {
        if (declaration->kind != StatementKind::Class)
            return instance;
        const auto &parameters = static_cast<const Statement *>(declaration.get())->templateParameters;
        if (instance.templateArguments.count() >= parameters.count())
            return instance;
        TemplateBindings localBindings;
        QHash<QString, QVector<TemplateArgument>> packs;
        int argumentIndex = 0;
        for (const TemplateParameterInfo &parameter : parameters) {
            if (parameter.parameterPack) {
                QVector<TemplateArgument> pack;
                while (argumentIndex < instance.templateArguments.count())
                    pack.append(instance.templateArguments[argumentIndex++]);
                packs.insert(parameter.name, pack);
                continue;
            }
            if (argumentIndex < instance.templateArguments.count()) {
                localBindings.insert(parameter.name, instance.templateArguments[argumentIndex++]);
                continue;
            }
            QString defaultText = parameter.defaultArgumentText;
            if (defaultText.isEmpty()
                    && argumentIndex < static_cast<const Statement *>(declaration.get())->inheritedDefaultArgumentTexts.count()) {
                defaultText = static_cast<const Statement *>(declaration.get())->inheritedDefaultArgumentTexts[argumentIndex];
            }
            if (defaultText.isEmpty())
                return instance;
            TemplateArgument argument;
            if (parameter.kind == TemplateParameterKind::Type) {
                TypeInfo defaultType = parseTypeText(defaultText, evaluation, false);
                defaultType = substituteTypePattern(defaultType, localBindings, packs, evaluation);
                if (defaultType.qualifiedName.isEmpty())
                    return {};
                argument = TemplateArgument::fromType(defaultType);
            } else {
                QString expression = defaultText;
                for (auto it = localBindings.constBegin(); it != localBindings.constEnd(); ++it) {
                    if (it.value().kind == TemplateArgumentKind::NonType)
                        expression = substituteIdentifier(
                                    expression, it.key(), it.value().constantExpression);
                }
                argument = TemplateArgument::fromConstant(expression);
            }
            localBindings.insert(parameter.name, argument);
            instance.templateArguments.append(argument);
            ++argumentIndex;
        }
        return instance;
    }
    if (visited.contains(declaration.get()))
        return {};
    visited.insert(declaration.get());
    struct VisitGuard {
        QSet<const AbstractStatement *> &visited;
        const AbstractStatement *declaration;
        ~VisitGuard() { visited.remove(declaration); }
    } guard{visited, declaration.get()};

    TemplateBindings localBindings;
    QHash<QString, QVector<TemplateArgument>> packs;
    int argumentIndex = 0;
    const auto &parameters = static_cast<const Statement *>(declaration.get())->templateParameters;
    for (const TemplateParameterInfo &parameter : parameters) {
        if (parameter.parameterPack) {
            QVector<TemplateArgument> pack;
            while (argumentIndex < instance.templateArguments.count())
                pack.append(instance.templateArguments[argumentIndex++]);
            packs.insert(parameter.name, pack);
            continue;
        }
        if (argumentIndex < instance.templateArguments.count()) {
            localBindings.insert(parameter.name, instance.templateArguments[argumentIndex++]);
            continue;
        }
        if (parameter.defaultArgumentText.isEmpty())
            return {};
        if (parameter.kind == TemplateParameterKind::Type) {
            TypeInfo defaultType = parseTypeText(
                        parameter.defaultArgumentText, evaluation, false);
            if (defaultType.qualifiedName.isEmpty())
                return {};
            localBindings.insert(parameter.name, TemplateArgument::fromType(defaultType));
        } else {
            localBindings.insert(parameter.name, TemplateArgument::fromConstant(
                    parameter.defaultArgumentText));
        }
    }
    if (argumentIndex != instance.templateArguments.count())
        return {};

    TypeInfo target = static_cast<const Statement *>(declaration.get())->typeInfo;
    materializeTemplateArgumentPatterns(target, evaluation);
    TypeInfo substituted = substituteTypePattern(target, localBindings, packs, evaluation);
    if (substituted.qualifiedName.isEmpty())
        return {};
    TypeInfo expanded = expandTypePattern(
                substituted, declaration->parentScope.lock(), visited, evaluation);
    if (expanded.qualifiedName.isEmpty())
        return {};
    applyReference(expanded, instance);
    return expanded;
}

CppTypeResolver::SpecializationMatch CppTypeResolver::matchType(
        const TypeInfo &pattern, const TypeInfo &actual, const QSet<QString> &parameters,
        TemplateBindings &bindings, QHash<QString, QVector<TemplateArgument>> &packs,
        const PStatement &context, EvaluationContext &evaluation) const
{
    TypeInfo formal = pattern;
    TypeInfo real = actual;
    if (formal.qualifiers.testFlag(TypeQualifier::Const)
            && !real.qualifiers.testFlag(TypeQualifier::Const)) {
        return SpecializationMatch::NoMatch;
    }
    if (formal.qualifiers.testFlag(TypeQualifier::Volatile)
            && !real.qualifiers.testFlag(TypeQualifier::Volatile)) {
        return SpecializationMatch::NoMatch;
    }
    formal.qualifiers = TypeQualifier::None;
    real.qualifiers = TypeQualifier::None;
    while (!formal.derivations.isEmpty()) {
        if (real.derivations.isEmpty())
            return SpecializationMatch::NoMatch;
        const TypeDerivation formalDerivation = formal.derivations.takeFirst();
        const TypeDerivation realDerivation = real.derivations.takeFirst();
        if (formalDerivation.kind != realDerivation.kind
                || (formalDerivation.qualifiers != realDerivation.qualifiers)) {
            return SpecializationMatch::NoMatch;
        }
        if (formalDerivation.kind == TypeDerivationKind::Array
                && !formalDerivation.text.isEmpty() && !realDerivation.text.isEmpty()
                && formalDerivation.text != realDerivation.text) {
            return SpecializationMatch::Unknown;
        }
        if (formalDerivation.kind == TypeDerivationKind::Function) {
            int formalIndex = 0;
            int realIndex = 0;
            while (formalIndex < formalDerivation.parameters.count()) {
                const ParameterInfo &formalParameter = formalDerivation.parameters[formalIndex];
                if (formalParameter.parameterPack && formalParameter.type
                        && parameters.contains(formalParameter.type->qualifiedName)) {
                    QVector<TemplateArgument> captured;
                    for (; realIndex < realDerivation.parameters.count(); ++realIndex) {
                        if (!realDerivation.parameters[realIndex].type)
                            return SpecializationMatch::Unknown;
                        captured.append(TemplateArgument::fromType(
                                *realDerivation.parameters[realIndex].type));
                    }
                    auto existing = packs.constFind(formalParameter.type->qualifiedName);
                    if (existing != packs.constEnd()) {
                        if (existing->count() != captured.count())
                            return SpecializationMatch::NoMatch;
                        for (int i = 0; i < captured.count(); ++i) {
                            if (existing->at(i).toString() != captured[i].toString())
                                return SpecializationMatch::NoMatch;
                        }
                    } else {
                        packs.insert(formalParameter.type->qualifiedName, captured);
                    }
                    ++formalIndex;
                    break;
                }
                if (realIndex >= realDerivation.parameters.count())
                    return SpecializationMatch::NoMatch;
                const ParameterInfo &realParameter = realDerivation.parameters[realIndex];
                if (!formalParameter.type || !realParameter.type)
                    return SpecializationMatch::Unknown;
                SpecializationMatch match = matchType(*formalParameter.type, *realParameter.type,
                                                      parameters, bindings, packs, context,
                                                      evaluation);
                if (match != SpecializationMatch::Match)
                    return match;
                ++formalIndex;
                ++realIndex;
            }
            if (formalIndex != formalDerivation.parameters.count()
                    || realIndex != realDerivation.parameters.count()) {
                return SpecializationMatch::NoMatch;
            }
        }
    }
    if (parameters.contains(formal.qualifiedName)) {
        auto existing = bindings.constFind(formal.qualifiedName);
        TemplateArgument captured = TemplateArgument::fromType(real);
        if (existing != bindings.constEnd()) {
            if (!existing->type)
                return SpecializationMatch::NoMatch;
            return existing->type->toString() == real.toString()
                    ? SpecializationMatch::Match : SpecializationMatch::NoMatch;
        }
        bindings.insert(formal.qualifiedName, captured);
        return SpecializationMatch::Match;
    }
    if (!real.derivations.isEmpty())
        return SpecializationMatch::NoMatch;

    materializeTemplateArgumentPatterns(formal, evaluation);
    materializeTemplateArguments(real, evaluation);
    auto isVoidT = [](const TypeInfo &type) {
        return type.qualifiedName == "__void_t" || type.qualifiedName == "std::void_t"
                || type.qualifiedName == "void_t";
    };
    if ((isVoidT(formal) && (isVoidT(real) || real.qualifiedName == "void"))
            || (isVoidT(real) && formal.qualifiedName == "void")) {
        for (const TypeInfo *type : {&formal, &real}) {
            if (!isVoidT(*type))
                continue;
            for (const TemplateArgument &argument : type->templateArguments) {
                if (argument.kind != TemplateArgumentKind::Type)
                    return SpecializationMatch::NoMatch;
                TypeInfo argumentType = argument.type
                        ? *argument.type : parseTypeText(argument.constantExpression, evaluation);
                if (argumentType.qualifiedName.isEmpty())
                    return SpecializationMatch::NoMatch;
                TypeInfo resolved = resolve(argumentType, bindings, context, &evaluation);
                if (resolved.qualifiedName.isEmpty()
                        || (!isBuiltinType(resolved) && !resolved.declaration.lock())) {
                    return SpecializationMatch::NoMatch;
                }
            }
        }
        TypeInfo voidType;
        voidType.qualifiedName = "void";
        formal = voidType;
        real = voidType;
    }
    if (formal.qualifiedName != real.qualifiedName) {
        PStatement formalDeclaration = findDeclaration(formal.qualifiedName, context, true);
        if (isAlias(formalDeclaration)) {
            QSet<const AbstractStatement *> visited;
            TypeInfo expanded = expandTypePattern(formal, context, visited, evaluation);
            if (expanded.qualifiedName.isEmpty())
                return SpecializationMatch::Unknown;
            if (expanded.qualifiedNameText.trimmed().startsWith("typename")) {
                auto formalBindings = std::make_shared<TemplateBindingFrame>();
                formalBindings->values = bindings;
                ClassInstance resolved = resolveTypeInstance(
                            formal, formalBindings, context, evaluation);
                if (resolved.type.qualifiedName.isEmpty())
                    return SpecializationMatch::Unknown;
                formal = resolved.type;
            } else {
                formal = expanded;
            }
            formalDeclaration = formal.declaration.lock();
            if (!formalDeclaration)
                formalDeclaration = findDeclaration(formal.qualifiedName, context, true);
        }
        PStatement realDeclaration = real.declaration.lock();
        if (isAlias(realDeclaration)) {
            auto actualBindings = std::make_shared<TemplateBindingFrame>();
            actualBindings->values = bindings;
            ClassInstance resolved = resolveTypeInstance(real, actualBindings, context, evaluation);
            real = resolved.type;
            realDeclaration = real.declaration.lock();
        }
        if (isBuiltinType(formal) || isBuiltinType(real)) {
            return isBuiltinType(formal) && isBuiltinType(real)
                    && formal.qualifiedName == real.qualifiedName
                    ? SpecializationMatch::Match : SpecializationMatch::NoMatch;
        }
        if (realDeclaration && realDeclaration->kind == StatementKind::Class) {
            TemplateDeclarationKind kind = static_cast<const Statement *>(realDeclaration.get())->templateKind;
            if (kind == TemplateDeclarationKind::PartialSpecialization
                    || kind == TemplateDeclarationKind::ExplicitSpecialization) {
                realDeclaration = findDeclaration(realDeclaration->command.section('<', 0, 0),
                                                  realDeclaration->parentScope.lock(), true);
            }
        }
        if (!formalDeclaration || !realDeclaration || formalDeclaration != realDeclaration)
            return SpecializationMatch::NoMatch;
    }
    if (formal.templateArguments.count() != real.templateArguments.count())
        return SpecializationMatch::NoMatch;
    SpecializationMatch combined = SpecializationMatch::Match;
    for (int i = 0; i < formal.templateArguments.count(); ++i) {
        SpecializationMatch match = matchArgument(formal.templateArguments[i],
                                                  real.templateArguments[i], parameters,
                                                  bindings, packs, context, evaluation);
        if (match == SpecializationMatch::NoMatch)
            return match;
        if (match == SpecializationMatch::Unknown)
            combined = match;
    }
    return combined;
}

CppTypeResolver::MemberResolution CppTypeResolver::findMember(
        const ClassInstance &instance, const QString &name, EvaluationContext &evaluation) const
{
    QSet<QString> visited;
    return findMember(instance, name, visited, evaluation);
}

CppTypeResolver::MemberResolution CppTypeResolver::findMember(
        const ClassInstance &instance, const QString &name, QSet<QString> &visited,
        EvaluationContext &evaluation) const
{
    const QList<MemberResolution> candidates = memberCandidates(instance, name, visited,
                                                                evaluation, false);
    return candidates.isEmpty() ? MemberResolution{} : candidates.first();
}

CppTypeResolver::MemberResolution CppTypeResolver::findMemberForInvocation(
        const ClassInstance &instance, const QString &name, EvaluationContext &evaluation) const
{
    QSet<QString> visited;
    const QList<MemberResolution> candidates = memberCandidates(instance, name, visited,
                                                                evaluation, true);
    return candidates.isEmpty() ? MemberResolution{} : candidates.first();
}

QList<CppTypeResolver::MemberResolution> CppTypeResolver::memberCandidates(
        const ClassInstance &instance, const QString &name, QSet<QString> &visited,
        EvaluationContext &evaluation, bool forInvocation) const
{
    ResolverProfileScope profileScope(resolverProfile.memberLookupNs,
                                      resolverProfile.memberLookupCalls, "memberCandidates");
    QList<MemberResolution> result;
    if (!instance.declaration
            || (instance.declaration->kind != StatementKind::Class
                && instance.declaration->kind != StatementKind::Lambda
                && instance.declaration->kind != StatementKind::EnumType
                && instance.declaration->kind != StatementKind::EnumClassType)) {
        return result;
    }
    traceEvent(resolverProfile.memberTrace, instance.declaration->fullName + "::" + name);
    QString instanceKey = instance.bindings
            ? QString::number(reinterpret_cast<quintptr>(instance.declaration.get()), 16) + "|"
                + QString::number(reinterpret_cast<quintptr>(instance.bindings.get()), 16)
            : instance.declaration->fullName + "<" + profiledTypeString(instance.type) + ">";
    if (visited.contains(instanceKey))
        return result;
    visited.insert(instanceKey);
    const StatementMap &children = mModel.childrenStatements(instance.declaration);
    const auto candidatesRange = children.equal_range(name);
    auto isNonConstMember = [](const PStatement &statement) {
        if ((statement->kind != StatementKind::Function
             && statement->kind != StatementKind::OverloadedOperator)
                || statementIsStatic(statement)
                || statement->properties.testFlag(StatementProperty::Const)) {
            return false;
        }
        return !statement->declSpecifierProperties.testFlag(
                DeclSpecifierProperty::Friend);
    };
    QList<MemberResolution> constFallback;
    bool hasNonConstMember = false;
    for (auto it = candidatesRange.first; it != candidatesRange.second; ++it) {
        const PStatement &candidate = it.value();
        if (!candidate)
            continue;
        if (forInvocation && candidate->kind == StatementKind::Alias) {
            const QString &target = static_cast<const Statement *>(candidate.get())->value;
            int separator = target.lastIndexOf("::");
            if (separator > 0) {
                TypeInfo ownerType = parseTypeText(target.left(separator), evaluation);
                ClassInstance owner = resolveTypeInstance(ownerType, instance.bindings,
                                                          candidate->parentScope.lock(), evaluation);
                const QList<MemberResolution> aliasedMembers = memberCandidates(
                            owner, target.mid(separator + 2), visited, evaluation, forInvocation);
                if (!aliasedMembers.isEmpty()) {
                    for (MemberResolution member : aliasedMembers) {
                        member.accessibility = candidate->accessibility;
                        result.append(member);
                        hasNonConstMember |= isNonConstMember(member.statement);
                    }
                    continue;
                }
            }
        }
        bool qualifiedMember = (candidate->kind == StatementKind::Function
                                || candidate->kind == StatementKind::OverloadedOperator)
                && !statementIsStatic(candidate);
        if (qualifiedMember
                && candidate->properties.testFlag(StatementProperty::RvalueReference)) {
            continue;
        }
        bool constMember = candidate->properties.testFlag(StatementProperty::Const);
        if (qualifiedMember && instance.type.qualifiers.testFlag(TypeQualifier::Const)
                && !constMember) {
            continue;
        }
        if (qualifiedMember && constMember
                && !instance.type.qualifiers.testFlag(TypeQualifier::Const)) {
            constFallback.append({candidate, instance, candidate->accessibility});
        } else {
            result.append({candidate, instance, candidate->accessibility});
            hasNonConstMember |= isNonConstMember(candidate);
        }
    }
    if (!hasNonConstMember)
        result += constFallback;
    if (!result.isEmpty())
        return result;

    QSet<QString> signatures;
    for (const MemberResolution &member : result)
        signatures.insert(member.statement->command + (isFunctionStatement(member.statement) ? static_cast<const FunctionStatement *>(member.statement.get())->normalizedArgs : QString()));
    for (QString baseText : (instance.declaration->kind == StatementKind::Class ? static_cast<const ClassStatement *>(instance.declaration.get())->baseClasses : QStringList())) {
        StatementAccessibility inheritance = (instance.declaration->kind == StatementKind::Class
                && static_cast<const ClassStatement *>(instance.declaration.get())->classKey == ClassKey::Struct)
                ? StatementAccessibility::Public : StatementAccessibility::Private;
        baseText = stripBaseAccessModifiers(baseText, &inheritance);
        TypeInfo baseType = parseTypeText(baseText, evaluation);
        if (baseType.qualifiedName.isEmpty())
            continue;
        ClassInstance base = resolveTypeInstance(baseType, instance.bindings,
                                           instance.declaration->parentScope.lock(), evaluation);
        const QList<MemberResolution> baseMembers = memberCandidates(
                    base, name, visited, evaluation, forInvocation);
        for (MemberResolution member : baseMembers) {
            QString signature = member.statement->command + (isFunctionStatement(member.statement) ? static_cast<const FunctionStatement *>(member.statement.get())->normalizedArgs : QString());
            if (signatures.contains(signature))
                continue;
            signatures.insert(signature);
            member.accessibility = applyInheritance(member.accessibility, inheritance);
            result.append(member);
        }
    }
    return result;
}

void CppTypeResolver::applyReference(TypeInfo &target, const TypeInfo &reference) const
{
    target.qualifiers |= reference.qualifiers;
    QVector<TypeDerivation> additions = reference.derivations;
    if (!additions.isEmpty()
            && (additions.first().kind == TypeDerivationKind::LvalueReference
                || additions.first().kind == TypeDerivationKind::RvalueReference)
            && !target.derivations.isEmpty()
            && (target.derivations.first().kind == TypeDerivationKind::LvalueReference
                || target.derivations.first().kind == TypeDerivationKind::RvalueReference)) {
        bool rvalue = additions.first().kind == TypeDerivationKind::RvalueReference
                && target.derivations.first().kind == TypeDerivationKind::RvalueReference;
        target.derivations.removeFirst();
        additions.removeFirst();
        target.derivations.prepend(rvalue ? TypeDerivation::rvalueReference()
                                          : TypeDerivation::lvalueReference());
    }
    target.derivations += additions;
}

PStatement CppTypeResolver::findDeclaration(
        const QString &qualifiedName, const PStatement &context, bool typesOnly,
        ElaboratedTypeKind elaboratedKind) const
{
    return findDeclarationImpl(qualifiedName, context, typesOnly, true, elaboratedKind);
}

PStatement CppTypeResolver::findDeclarationWithoutUsing(
        const QString &qualifiedName, const PStatement &context, bool typesOnly) const
{
    return findDeclarationImpl(qualifiedName, context, typesOnly, false,
                               ElaboratedTypeKind::None);
}

PStatement CppTypeResolver::findDeclarationImpl(
        const QString &qualifiedName, const PStatement &context, bool typesOnly,
        bool includeUsingDirectives, ElaboratedTypeKind elaboratedKind) const
{
    ResolverProfileScope profileScope(resolverProfile.declarationLookupNs,
                                      resolverProfile.declarationLookupCalls, "findDeclaration");
    ResolveOriginScope originScope([&] { return "findDeclaration(" + qualifiedName + ")"; });
    traceDeclaration(qualifiedName, context, typesOnly);
    QString name = qualifiedName;
    PStatement initialContext = context;
    if (name.startsWith("::")) {
        name.remove(0, 2);
        initialContext.reset();
    }
    const QStringList parts = splitQualifiedName(name);
    if (parts.isEmpty())
        return nullptr;
    bool cacheEnabled = includeUsingDirectives && mEvaluation
            && !mEvaluation->allowModelChanges
            && mEvaluation->caches.testFlag(CacheLevel::Declaration);
    LookupKey cacheKey{initialContext.get(), name, typesOnly, elaboratedKind};
    if (cacheEnabled) {
        auto cached = mEvaluation->declarationResults->constFind(cacheKey);
        if (resolverProfile.traceEnabled)
            traceSyntaxAttempt("findDeclaration", lookupKeyText(cacheKey),
                               cached != mEvaluation->declarationResults->constEnd());
        if (cached != mEvaluation->declarationResults->constEnd())
            return cached.value();
    }
    auto finish = [&](PStatement result) {
        if (cacheEnabled)
            mEvaluation->declarationResults->insert(cacheKey, result);
        return result;
    };

    PStatement searchScope = initialContext;
    while (searchScope) {
        if (typesOnly && searchScope->kind == StatementKind::Class) {
            const int lt = searchScope->command.indexOf('<');
            const QStringView cmdView = lt >= 0
                    ? QStringView(searchScope->command).left(lt)
                    : QStringView(searchScope->command);
            if (cmdView == parts.first()) {
                return finish(matchElaboratedDeclaration(
                                  findDeclarationRemainder(searchScope, parts, typesOnly),
                                  elaboratedKind));
            }
        }
        if (searchScope->kind == StatementKind::Namespace) {
            bool firstPartFound = false;
            PStatement result = findInNamespaceScope(
                        searchScope, parts, firstPartFound, typesOnly, elaboratedKind);
            if (result || firstPartFound)
                return finish(result);
        } else if (PStatement current = findMemberDeclaration(searchScope, parts.first(), typesOnly)) {
            return finish(matchElaboratedDeclaration(
                              findDeclarationRemainder(current, parts, typesOnly),
                              elaboratedKind));
        }
        if (includeUsingDirectives && elaboratedKind == ElaboratedTypeKind::None) {
            static const QSet<QString> emptyUsingList;
            const QSet<QString> &usingList = isScopeStatement(searchScope)
                    ? static_cast<const ScopeStatement *>(searchScope.get())->usingList
                    : emptyUsingList;
            if (PStatement result = findInUsingDirectives(
                        usingList, searchScope, parts, typesOnly)) {
                return finish(result);
            }
        }
        searchScope = searchScope->parentScope.lock();
    }
    bool firstPartFound = false;
    PStatement result = findInNamespaceScope(
                {}, parts, firstPartFound, typesOnly, elaboratedKind);
    if (result || firstPartFound || !includeUsingDirectives
            || elaboratedKind != ElaboratedTypeKind::None) {
        return finish(result);
    }
    if (mFileInfo)
        result = findInUsingDirectives(mFileInfo->usings(), {}, parts, typesOnly);
    return finish(result);
}

PStatement CppTypeResolver::findInUsingDirectives(
        const QSet<QString> &usingList, const PStatement &context, const QStringList &parts,
        bool typesOnly) const
{
    for (const QString &usingName : usingList) {
        PStatement target = findDeclarationWithoutUsing(usingName, context, true);
        if (!target || (target->kind != StatementKind::Namespace
                        && target->kind != StatementKind::EnumType
                        && target->kind != StatementKind::EnumClassType)) {
            continue;
        }
        bool firstPartFound = false;
        if (PStatement result = findInNamespaceScope(target, parts, firstPartFound, typesOnly))
            return result;
    }
    return {};
}

PStatement CppTypeResolver::findInNamespaceScope(
        const PStatement &scope, const QStringList &parts, bool &firstPartFound,
        bool typesOnly, ElaboratedTypeKind elaboratedKind) const
{
    ResolverProfileScope profileScope(resolverProfile.namespaceLookupNs,
                                      resolverProfile.namespaceLookupCalls, "findInNamespaceScope");
    if (parts.isEmpty())
        return nullptr;
    const StatementMap &children = mModel.childrenStatements(scope);
    const auto range = children.equal_range(parts.first());
    PStatement aliasResult;
    for (auto it = range.first; it != range.second; ++it) {
        PStatement candidate = it.value();
        if (!candidate || (typesOnly && !isTypeDeclaration(candidate)))
            continue;
        if (candidate->kind == StatementKind::InlineAlias) {
            auto *alias = static_cast<InlineAliasStatement *>(candidate.get());
            candidate = alias->target.lock();
            if (!candidate)
                continue;
        }
        if (mOptions.isC() && elaboratedKind == ElaboratedTypeKind::None
                && parts.count() == 1
                && (candidate->kind == StatementKind::Class
                    || isEnumDeclarationKind(candidate->kind))) {
            continue;
        }
        firstPartFound = true;
        PStatement result = matchElaboratedDeclaration(
                    findDeclarationRemainder(candidate, parts, typesOnly), elaboratedKind);
        if (!result)
            continue;
        if (result->kind != StatementKind::Alias)
            return result;
        if (!aliasResult)
            aliasResult = result;
    }
    return aliasResult;
}

PStatement CppTypeResolver::findDeclarationRemainder(const PStatement &statement,
                                                     const QStringList &parts,
                                                     bool typesOnly) const
{
    ResolverProfileScope profileScope(resolverProfile.declarationRemainderNs,
                                      resolverProfile.declarationRemainderCalls,
                                      "findDeclarationRemainder");
    if (statement && statement->kind == StatementKind::InlineAlias) {
        auto *alias = static_cast<InlineAliasStatement *>(statement.get());
        return findDeclarationRemainder(alias->target.lock(), parts, typesOnly);
    }
    if (typesOnly && !isTypeDeclaration(statement))
        return nullptr;
    if (parts.count() > 1 && statement
            && statement->kind != StatementKind::Namespace
            && statement->kind != StatementKind::Class
            && statement->kind != StatementKind::EnumType
            && statement->kind != StatementKind::EnumClassType) {
        return nullptr;
    }
    if (parts.count() == 1)
        return statement;
    QList<PStatement> current{statement};
    for (int i = 1; !current.isEmpty() && i < parts.count(); ++i) {
        QList<PStatement> next;
        QSet<const AbstractStatement *> seen;
        for (const PStatement &scope : current) {
            const StatementMap &children = mModel.childrenStatements(scope);
            const auto range = children.equal_range(parts[i]);
            for (auto it = range.first; it != range.second; ++it) {
                PStatement candidate = it.value();
                if (candidate && candidate->kind == StatementKind::InlineAlias)
                    candidate = static_cast<InlineAliasStatement *>(candidate.get())->target.lock();
                if (!candidate || seen.contains(candidate.get())
                        || (typesOnly && !isTypeDeclaration(candidate)))
                    continue;
                seen.insert(candidate.get());
                next.append(candidate);
            }
            PStatement inherited = findMemberDeclaration(scope, parts[i], typesOnly);
            if (inherited && !seen.contains(inherited.get())) {
                seen.insert(inherited.get());
                next.append(inherited);
            }
        }
        current = next;
    }
    return current.isEmpty() ? PStatement() : current.first();
}

PStatement CppTypeResolver::findMemberDeclaration(const PStatement &scope, const QString &name,
                                                  bool typesOnly) const
{
    ResolverProfileScope profileScope(resolverProfile.memberDeclarationNs,
                                      resolverProfile.memberDeclarationCalls, "findMember");
    if (resolverProfile.traceEnabled) {
        QString origin = resolverProfile.resolveOriginStack.isEmpty()
                ? "external" : resolverProfile.resolveOriginStack.join(">");
        QString key = origin + "|" + QString::number(reinterpret_cast<quintptr>(scope.get()), 16)
                + "|" + (scope ? scope->fullName : QString()) + "|" + name + "|"
                + (typesOnly ? "types" : "all");
        ++resolverProfile.memberDeclarationTrace[key];
    }
    bool cacheEnabled = mEvaluation && !mEvaluation->allowModelChanges
            && mEvaluation->caches.testFlag(CacheLevel::Member);
    LookupKey cacheKey{scope.get(), name, typesOnly};
    if (cacheEnabled) {
        ResolverProfileScope profileScope(resolverProfile.memberCacheNs,
                                          resolverProfile.memberCacheCalls, "memberCache");
        auto cached = mEvaluation->memberResults->constFind(cacheKey);
        if (resolverProfile.traceEnabled)
            traceSyntaxAttempt("findMember", lookupKeyText(cacheKey),
                               cached != mEvaluation->memberResults->constEnd());
        if (cached != mEvaluation->memberResults->constEnd())
            return cached.value();
    }
    auto finish = [&](PStatement result) {
        if (cacheEnabled)
            mEvaluation->memberResults->insert(cacheKey, result);
        return result;
    };
    QSet<const AbstractStatement *> visited;
    QStack<PStatement> pending;
    pending.push(scope);
    while (!pending.isEmpty()) {
        PStatement current = pending.pop();
        if (!current || visited.contains(current.get()))
            continue;
        visited.insert(current.get());
        ResolverProfileScope profileScope(resolverProfile.memberDfsNs,
                                          resolverProfile.memberDfsCalls, "memberDfs");
        const StatementMap &children = mModel.childrenStatements(current);
        const auto range = children.equal_range(name);
        for (auto it = range.second; it != range.first;) {
            --it;
            PStatement candidate = it.value();
            if (candidate && candidate->kind == StatementKind::InlineAlias) {
                auto *alias = static_cast<InlineAliasStatement *>(candidate.get());
                candidate = alias->target.lock();
            }
            if (!candidate || (typesOnly && !isTypeDeclaration(candidate)))
                continue;
            return finish(candidate);
        }
        QList<PStatement> bases;
        if (current->kind == StatementKind::Class) {
            for (QString baseName : static_cast<const ClassStatement *>(current.get())->baseClasses) {
                baseName = stripBaseAccessModifiers(baseName, nullptr);
                int templateStart = baseName.indexOf('<');
                if (templateStart >= 0)
                    baseName.truncate(templateStart);
                if (PStatement base = findDeclaration(baseName, current->parentScope.lock(), typesOnly))
                    bases.append(base);
            }
        }
        for (int i = bases.count() - 1; i >= 0; --i)
            pending.push(bases[i]);
    }
    return finish(nullptr);
}

const TemplateArgument *CppTypeResolver::findBinding(
        const PTemplateBindingFrame &bindings, const QString &name) const
{
    for (PTemplateBindingFrame frame = bindings; frame; frame = frame->parent) {
        auto binding = frame->values.constFind(name);
        if (binding != frame->values.constEnd())
            return &binding.value();
    }
    return nullptr;
}

const QVector<TemplateArgument> *CppTypeResolver::findParameterPack(
        const PTemplateBindingFrame &bindings, const QString &name) const
{
    for (PTemplateBindingFrame frame = bindings; frame; frame = frame->parent) {
        auto pack = frame->parameterPacks.constFind(name);
        if (pack != frame->parameterPacks.constEnd())
            return &pack.value();
    }
    return nullptr;
}

ConstraintSatisfaction CppTypeResolver::constraintsSatisfied(
        const PStatement &statement, const PTemplateBindingFrame &bindings,
        const PStatement &context, EvaluationContext &evaluation) const
{
    if (!mOptions.supportsCppStandard(CppVersion::Cpp20))
        return ConstraintSatisfaction::Satisfied;
    if (!statement || statement->kind == StatementKind::Namespace
            || statement->kind == StatementKind::InlineAlias) {
        return ConstraintSatisfaction::Satisfied;
    }
    const auto *normal = static_cast<const Statement *>(statement.get());
    ConstraintSatisfaction result = ConstraintSatisfaction::Satisfied;
    if (!normal->templateRequiresClause.isEmpty()) {
        result = evaluateConstraint(normal->templateRequiresClause, bindings, context, evaluation);
        if (result == ConstraintSatisfaction::Unsatisfied)
            return result;
    }
    if (isFunctionStatement(statement)) {
        const QString &requiresClause = static_cast<const FunctionStatement *>(statement.get())->requiresClause;
        if (!requiresClause.isEmpty())
            result = constraintAnd(result, evaluateConstraint(requiresClause, bindings,
                                                              context, evaluation));
    }
    return result;
}

ConstraintSatisfaction CppTypeResolver::evaluateConstraint(
        const QString &text, const PTemplateBindingFrame &bindings,
        const PStatement &context, EvaluationContext &evaluation) const
{
    if (++evaluation.operationCount > 4096)
        return ConstraintSatisfaction::Unknown;
    ConstraintParser parser(text, [&](const QString &atom) {
        return evaluateConstraintAtom(atom, bindings, context, evaluation);
    });
    return parser.evaluate();
}

ConstraintSatisfaction CppTypeResolver::evaluateConstraintAtom(
        const QString &text, const PTemplateBindingFrame &bindings,
        const PStatement &context, EvaluationContext &evaluation) const
{
    QString constant = evaluateConstantValue(text, bindings, context, evaluation);
    if (constant == "true")
        return ConstraintSatisfaction::Satisfied;
    if (constant == "false")
        return ConstraintSatisfaction::Unsatisfied;
    bool ok = false;
    qlonglong value = constant.toLongLong(&ok, 0);
    if (ok)
        return value != 0 ? ConstraintSatisfaction::Satisfied : ConstraintSatisfaction::Unsatisfied;
    return ConstraintSatisfaction::Unknown;
}

namespace {

bool isTrivialityRefKind(const TypeInfo &type)
{
    if (type.derivations.isEmpty())
        return false;
    const TypeDerivationKind kind = type.derivations.first().kind;
    return kind == TypeDerivationKind::LvalueReference
            || kind == TypeDerivationKind::RvalueReference;
}

bool isTrivialityLvalueRef(const TypeInfo &type)
{
    return !type.derivations.isEmpty()
            && type.derivations.first().kind == TypeDerivationKind::LvalueReference;
}

bool isTrivialityArray(const TypeInfo &type)
{
    return !type.derivations.isEmpty()
            && type.derivations.first().kind == TypeDerivationKind::Array;
}

bool isTrivialityFunction(const TypeInfo &type)
{
    return !type.derivations.isEmpty()
            && type.derivations.first().kind == TypeDerivationKind::Function;
}

bool isTrivialityPointerLike(const TypeInfo &type)
{
    if (type.derivations.isEmpty())
        return false;
    const TypeDerivationKind kind = type.derivations.first().kind;
    return kind == TypeDerivationKind::Pointer || kind == TypeDerivationKind::MemberPointer;
}

bool isTrivialityVoid(const TypeInfo &type)
{
    return type.derivations.isEmpty() && type.qualifiedName == QLatin1String("void");
}

TypeInfo trivialityStripOuter(const TypeInfo &type)
{
    TypeInfo result = type;
    if (!result.derivations.isEmpty())
        result.derivations.removeFirst();
    return result;
}

bool trivialityTopLevelCv(const TypeInfo &type, TypeQualifier flag)
{
    if (type.derivations.isEmpty())
        return type.qualifiers.testFlag(flag);
    const TypeDerivationKind outer = type.derivations.first().kind;
    if (outer == TypeDerivationKind::LvalueReference
            || outer == TypeDerivationKind::RvalueReference)
        return false;
    if (outer == TypeDerivationKind::Pointer || outer == TypeDerivationKind::MemberPointer)
        return type.derivations.first().qualifiers.testFlag(flag);
    return type.qualifiers.testFlag(flag);
}

struct TrivialityVisitGuard {
    QSet<const AbstractStatement *> &visited;
    const AbstractStatement *key;
    bool inserted = false;
    TrivialityVisitGuard(QSet<const AbstractStatement *> &v, const AbstractStatement *k)
        : visited(v), key(k)
    {
        if (key && !visited.contains(key)) {
            visited.insert(key);
            inserted = true;
        }
    }
    ~TrivialityVisitGuard()
    {
        if (inserted)
            visited.remove(key);
    }
};

QString cleanBaseSpecifierText(const QString &text, bool &isVirtualBase)
{
    QString result = text.trimmed();
    isVirtualBase = false;
    static const QLatin1String prefixes[] = {
        QLatin1String("public "), QLatin1String("protected "),
        QLatin1String("private "), QLatin1String("virtual ")
    };
    bool changed = true;
    while (changed) {
        changed = false;
        for (QLatin1String prefix : prefixes) {
            if (result.startsWith(prefix)) {
                if (prefix == QLatin1String("virtual "))
                    isVirtualBase = true;
                result = result.mid(prefix.size()).trimmed();
                changed = true;
            }
        }
    }
    return result;
}

int classifySpecialCtor(const PStatement &ctor, const TypeInfo &paramType, bool isSelfClass)
{
    if (!ctor || ctor->kind != StatementKind::Constructor
            || !static_cast<const Statement *>(ctor.get())->templateParameters.isEmpty()
            || static_cast<const FunctionStatement *>(ctor.get())->parameters.isEmpty())
        return 0;
    if (!isSelfClass)
        return 0;
    if (paramType.derivations.isEmpty())
        return 0;
    const TypeDerivationKind kind = paramType.derivations.first().kind;
    if (kind == TypeDerivationKind::LvalueReference)
        return 1;
    if (kind == TypeDerivationKind::RvalueReference)
        return 2;
    return 0;
}

} // namespace

bool CppTypeResolver::isTrivialityScalarType(const TypeInfo &type, const PStatement &context) const
{
    if (isTrivialityVoid(type) || isTrivialityFunction(type) || isTrivialityRefKind(type))
        return false;
    if (isTrivialityPointerLike(type))
        return true;
    if (isTrivialityArray(type))
        return false;
    if (type.qualifiedName.endsWith(QLatin1String("nullptr_t")))
        return true;
    if (type.derivations.isEmpty()
            && (isBuiltinTypeName(type.qualifiedName)
                || !canonicalArithmeticType(type).qualifiedName.isEmpty()))
        return true;
    PStatement decl = type.declaration.lock();
    if (!decl)
        decl = findDeclaration(type.qualifiedName, context, true);
    return decl && (isEnumDeclarationKind(decl->kind));
}

bool CppTypeResolver::isTrivialitySelfType(const TypeInfo &paramType,
                                          const PStatement &clsDecl) const
{
    if (!clsDecl || paramType.qualifiedName.isEmpty())
        return false;
    auto primaryOf = [this](PStatement d) -> PStatement {
        if (d && d->kind == StatementKind::Class
                && static_cast<const Statement *>(d.get())->templateKind != TemplateDeclarationKind::Primary) {
            PStatement primary = findDeclaration(d->command.section('<', 0, 0),
                                                 d->parentScope.lock(), true);
            if (primary)
                return primary;
        }
        return d;
    };
    PStatement paramDecl = paramType.declaration.lock();
    if (!paramDecl)
        paramDecl = findDeclaration(paramType.qualifiedName, clsDecl->parentScope.lock(), true);
    PStatement lhs = primaryOf(paramDecl);
    PStatement rhs = primaryOf(clsDecl);
    return lhs && rhs && (lhs == rhs || lhs->fullName == rhs->fullName);
}

PStatement CppTypeResolver::trivialityClassDeclaration(
        const TypeInfo &type, const PStatement &context,
        const PTemplateBindingFrame &outerBindings,
        PTemplateBindingFrame &classBindings, EvaluationContext &evaluation,
        TypeInfo *resolvedType) const
{
    ClassInstance instance = resolveTypeInstance(type, outerBindings, context, evaluation);
    if (instance.type.qualifiedName.isEmpty() || isTrivialityRefKind(instance.type)
            || isTrivialityArray(instance.type) || isTrivialityFunction(instance.type)
            || !instance.declaration || instance.declaration->kind != StatementKind::Class
            || !instance.bindings)
        return {};
    if (resolvedType)
        *resolvedType = instance.type;
    classBindings = instance.bindings;
    return instance.declaration;
}

TypeInfo CppTypeResolver::resolveTrivialityMemberParam(
        const TypeInfo &rawParam, const TypeInfo &selfType,
        const PStatement &clsDecl, const PTemplateBindingFrame &classBindings,
        EvaluationContext &evaluation) const
{
    TypeInfo resolved = resolveType(rawParam, classBindings, clsDecl, evaluation);
    if (resolved.qualifiedName.isEmpty())
        resolved = resolveType(rawParam, classBindings, clsDecl->parentScope.lock(), evaluation);
    if (!resolved.qualifiedName.isEmpty())
        return resolved;
    if (!rawParam.templateArguments.isEmpty()
            || rawParam.qualifiedName.contains(QLatin1String("::"))
            || rawParam.qualifiedName != clsDecl->command.section('<', 0, 0))
        return {};
    TypeInfo self = selfType;
    self.derivations = rawParam.derivations;
    self.qualifiers = rawParam.qualifiers;
    self.qualifiedNameText.clear();
    return self;
}

bool CppTypeResolver::fillTrivialityClassParts(
        const PStatement &clsDecl, const PTemplateBindingFrame &classBindings,
        const PStatement &context, EvaluationContext &evaluation,
        TrivialityClassParts &parts, QSet<const AbstractStatement *> &baseVisited) const
{
    if (!clsDecl || clsDecl->kind != StatementKind::Class)
        return false;
    const auto *cls = static_cast<const ClassStatement *>(clsDecl.get());
    PStatement scopeContext = cls->parentScope.lock();
    const TemplateBindings values = classBindings ? classBindings->values : TemplateBindings();
    const QHash<QString, QVector<TemplateArgument>> packs =
            classBindings ? classBindings->parameterPacks
                          : QHash<QString, QVector<TemplateArgument>>();
    parts.bases.clear();
    parts.members.clear();
    parts.hasVirtualFunctions = false;
    parts.hasVirtualBase = false;

    for (const PStatement &child : cls->children) {
        if (!child || child->kind == StatementKind::Namespace
                || child->kind == StatementKind::InlineAlias)
            continue;
        const auto *member = static_cast<const Statement *>(child.get());
        if (child->kind == StatementKind::Variable) {
            if (statementIsStatic(child)
                    || member->declSpecifierProperties.testFlag(DeclSpecifierProperty::Static)
                    || !member->templateParameters.isEmpty() || child->command.isEmpty())
                continue;
            TypeInfo memberType = substituteTypePattern(member->typeInfo, values, packs, evaluation);
            TypeInfo resolvedMember = resolveType(memberType, classBindings, clsDecl, evaluation);
            if (resolvedMember.qualifiedName.isEmpty())
                resolvedMember = resolveType(memberType, classBindings, scopeContext, evaluation);
            memberType = resolvedMember;
            if (memberType.qualifiedName.isEmpty())
                return false;
            parts.members.append({memberType,
                                  child->properties.testFlag(StatementProperty::HasDefaultInitializer)});
        } else if (child->kind == StatementKind::Function
                   || child->kind == StatementKind::OverloadedOperator
                   || isConstructorOrDestructorKind(child->kind)) {
            if (child->properties.testFlag(StatementProperty::Virtual))
                parts.hasVirtualFunctions = true;
        }
    }

    for (const QString &baseText : cls->baseClasses) {
        bool isVirtualBase = false;
        const QString clean = cleanBaseSpecifierText(baseText, isVirtualBase);
        TypeInfo baseType = parseTypeText(clean, evaluation);
        baseType = substituteTypePattern(baseType, values, packs, evaluation);
        TypeInfo substitutedBase = baseType;
        baseType = resolveType(substitutedBase, classBindings, scopeContext, evaluation);
        if (baseType.qualifiedName.isEmpty())
            baseType = resolveType(substitutedBase, classBindings, clsDecl, evaluation);
        if (baseType.qualifiedName.isEmpty())
            return false;
        parts.bases.append({baseType, isVirtualBase});
        if (isVirtualBase)
            parts.hasVirtualBase = true;
    }

    std::function<bool(const PStatement &)> hierarchyHasVirtualFunction =
            [&](const PStatement &decl) -> bool {
        if (!decl)
            return false;
        QSet<const AbstractStatement *> localVisited;
        std::function<bool(const PStatement &)> walk = [&](const PStatement &d) -> bool {
            if (!d || localVisited.contains(d.get()))
                return false;
            localVisited.insert(d.get());
            const auto *ds = d->kind == StatementKind::Class
                    ? static_cast<const ClassStatement *>(d.get()) : nullptr;
            if (ds) {
                for (const PStatement &c : ds->children) {
                    if (c && (c->kind == StatementKind::Function
                              || c->kind == StatementKind::OverloadedOperator
                              || c->kind == StatementKind::Destructor)
                            && c->properties.testFlag(StatementProperty::Virtual))
                        return true;
                }
                for (const QString &bt : ds->baseClasses) {
                    bool vb = false;
                    TypeInfo btType = parseTypeText(cleanBaseSpecifierText(bt, vb), evaluation);
                    btType = resolveType(btType, classBindings, scopeContext, evaluation);
                    PStatement bDecl = btType.declaration.lock();
                    if (!bDecl && !btType.qualifiedName.isEmpty())
                        bDecl = findDeclaration(btType.qualifiedName, scopeContext, true);
                    if (walk(bDecl))
                        return true;
                }
            }
            return false;
        };
        return walk(decl);
    };
    parts.hasVirtualFunctions = parts.hasVirtualFunctions
            || hierarchyHasVirtualFunction(clsDecl);

    for (const auto &baseEntry : parts.bases) {
        PTemplateBindingFrame baseBindings;
        PStatement baseDecl = trivialityClassDeclaration(
                    baseEntry.first, scopeContext, classBindings, baseBindings, evaluation);
        if (baseDecl && !baseVisited.contains(baseDecl.get())) {
            baseVisited.insert(baseDecl.get());
            TrivialityClassParts baseParts;
            fillTrivialityClassParts(baseDecl, baseBindings, scopeContext, evaluation,
                                     baseParts, baseVisited);
            parts.hasVirtualBase |= baseParts.hasVirtualBase;
            baseVisited.remove(baseDecl.get());
        }
    }
    return true;
}

bool CppTypeResolver::isAbstractTrivialityClass(
        const PStatement &clsDecl, const PStatement &context,
        const PTemplateBindingFrame &classBindings, EvaluationContext &evaluation) const
{
    QSet<const AbstractStatement *> visited;
    std::function<QVector<PStatement>(const PStatement &)> remainingPureSlots =
            [&](const PStatement &decl) -> QVector<PStatement> {
        QVector<PStatement> result;
        if (!decl || visited.contains(decl.get()))
            return result;
        visited.insert(decl.get());
        const auto *cls = decl->kind == StatementKind::Class
                ? static_cast<const ClassStatement *>(decl.get()) : nullptr;
        if (cls) {
            for (const PStatement &c : cls->children) {
                if (c && c->properties.testFlag(StatementProperty::PureVirtual))
                    result.append(c);
            }
            for (const QString &bt : cls->baseClasses) {
                bool vb = false;
                TypeInfo bType = parseTypeText(cleanBaseSpecifierText(bt, vb), evaluation);
                bType = resolveType(bType, classBindings, context, evaluation);
                PStatement bDecl = bType.declaration.lock();
                if (!bDecl && !bType.qualifiedName.isEmpty())
                    bDecl = findDeclaration(bType.qualifiedName, context, true);
                const QVector<PStatement> basePure = remainingPureSlots(bDecl);
                for (const PStatement &slot : basePure) {
                    bool implemented = false;
                    for (const PStatement &candidate : cls->children) {
                        if (candidate
                                && candidate->properties.testFlag(StatementProperty::Virtual)
                                && !candidate->properties.testFlag(StatementProperty::PureVirtual)
                                && isSameVirtualSignature(candidate, slot)) {
                            implemented = true;
                            break;
                        }
                    }
                    if (!implemented)
                        result.append(slot);
                }
            }
        }
        visited.remove(decl.get());
        return result;
    };
    return !remainingPureSlots(clsDecl).isEmpty();
}

bool CppTypeResolver::isFinalType(const TypeInfo &type, const PStatement &context,
                                  const PTemplateBindingFrame &bindings,
                                  EvaluationContext &evaluation) const
{
    TypeInfo resolved = resolveType(type, bindings, context, evaluation);
    if (resolved.qualifiedName.isEmpty())
        return false;
    if (!resolved.derivations.isEmpty()) {
        const TypeDerivationKind outer = resolved.derivations.first().kind;
        if (outer == TypeDerivationKind::Pointer || outer == TypeDerivationKind::MemberPointer
                || outer == TypeDerivationKind::LvalueReference
                || outer == TypeDerivationKind::RvalueReference
                || outer == TypeDerivationKind::Array
                || outer == TypeDerivationKind::Function)
            return false;
    }
    if (resolved.qualifiedName == QLatin1String("void"))
        return false;
    PTemplateBindingFrame classBindings;
    PStatement clsDecl = trivialityClassDeclaration(resolved, context, bindings,
                                                    classBindings, evaluation);
    if (!clsDecl) {
        PStatement decl = resolved.declaration.lock();
        if (!decl)
            decl = findDeclaration(resolved.qualifiedName, context, true);
        while (decl && decl->kind == StatementKind::InlineAlias)
            decl = static_cast<InlineAliasStatement *>(decl.get())->target.lock();
        if (decl && decl->kind == StatementKind::Class)
            clsDecl = decl;
    }
    return clsDecl && clsDecl->properties.testFlag(StatementProperty::Final);
}

bool CppTypeResolver::hasTrivialDestructorProperty(
        const TypeInfo &type, const PStatement &context,
        const PTemplateBindingFrame &bindings, QSet<const AbstractStatement *> &visited,
        EvaluationContext &evaluation) const
{
    if (isTrivialityRefKind(type))
        return true;
    if (isTrivialityArray(type))
        return hasTrivialDestructorProperty(trivialityStripOuter(type), context, bindings,
                                            visited, evaluation);
    if (isTrivialityPointerLike(type) || isTrivialityScalarType(type, context))
        return true;
    if (isTrivialityVoid(type) || isTrivialityFunction(type))
        return false;
    PTemplateBindingFrame classBindings;
    PStatement clsDecl = trivialityClassDeclaration(type, context, bindings, classBindings,
                                                    evaluation);
    if (!clsDecl) {
        evaluation.trivialityIncomplete = true;
        return false;
    }
    if (visited.contains(clsDecl.get()))
        return true;
    TrivialityVisitGuard guard(visited, clsDecl.get());
    const auto *cls = static_cast<const ClassStatement *>(clsDecl.get());
    for (const PStatement &c : cls->children) {
        if (!isFunctionStatement(c))
            continue;
        auto *cn = static_cast<FunctionStatement *>(c.get());
        if (c->kind != StatementKind::Destructor || !cn->templateParameters.isEmpty())
            continue;
        if (cn->definitionKind != DeclaratorDefinitionKind::Defaulted
                && cn->definitionKind != DeclaratorDefinitionKind::Deleted)
            return false;
        if (c->properties.testFlag(StatementProperty::Virtual))
            return false;
    }
    TrivialityClassParts parts;
    QSet<const AbstractStatement *> baseVisited;
    baseVisited.insert(clsDecl.get());
    if (!fillTrivialityClassParts(clsDecl, classBindings, context, evaluation, parts, baseVisited)) {
        evaluation.trivialityIncomplete = true;
        return false;
    }
    for (const auto &base : parts.bases) {
        if (!hasTrivialDestructorProperty(base.first, context, classBindings, visited, evaluation))
            return false;
    }
    for (const auto &member : parts.members) {
        if (!hasTrivialDestructorProperty(member.first, context, classBindings, visited, evaluation))
            return false;
    }
    return true;
}

bool CppTypeResolver::hasNonDeletedTrivialDestructor(
        const TypeInfo &type, const PStatement &context,
        const PTemplateBindingFrame &bindings, EvaluationContext &evaluation) const
{
    QSet<const AbstractStatement *> visited;
    std::function<bool(const TypeInfo &, QSet<const AbstractStatement *>&)> check =
            [&](const TypeInfo &t, QSet<const AbstractStatement *> &seen) -> bool {
        if (isTrivialityRefKind(t))
            return true;
        if (isTrivialityArray(t))
            return check(trivialityStripOuter(t), seen);
        if (isTrivialityVoid(t) || isTrivialityFunction(t))
            return false;
        PTemplateBindingFrame classBindings;
        PStatement clsDecl = trivialityClassDeclaration(t, context, bindings, classBindings,
                                                        evaluation);
        if (!clsDecl) {
            if (isTrivialityScalarType(t, context) || isTrivialityPointerLike(t))
                return true;
            evaluation.trivialityIncomplete = true;
            return false;
        }
        if (seen.contains(clsDecl.get()))
            return true;
        TrivialityVisitGuard guard(seen, clsDecl.get());
        const auto *cls = static_cast<const ClassStatement *>(clsDecl.get());
        for (const PStatement &c : cls->children) {
            if (!isFunctionStatement(c))
                continue;
            auto *cn = static_cast<FunctionStatement *>(c.get());
            if (c->kind == StatementKind::Destructor && cn->templateParameters.isEmpty()
                    && cn->definitionKind == DeclaratorDefinitionKind::Deleted)
                return false;
        }
        TrivialityClassParts parts;
        QSet<const AbstractStatement *> baseVisited;
        baseVisited.insert(clsDecl.get());
        if (!fillTrivialityClassParts(clsDecl, classBindings, context, evaluation, parts, baseVisited)) {
            evaluation.trivialityIncomplete = true;
            return false;
        }
        for (const auto &base : parts.bases) {
            if (!check(base.first, seen))
                return false;
        }
        for (const auto &member : parts.members) {
            if (!check(member.first, seen))
                return false;
        }
        QSet<const AbstractStatement *> propertyVisited;
        return hasTrivialDestructorProperty(t, context, classBindings, propertyVisited, evaluation);
    };
    return check(type, visited);
}

bool CppTypeResolver::hasTrivialCopyMoveCtorProperty(
        const TypeInfo &type, bool moveOperation, const PStatement &context,
        const PTemplateBindingFrame &bindings, QSet<const AbstractStatement *> &visited,
        EvaluationContext &evaluation) const
{
    if (isTrivialityRefKind(type) || isTrivialityPointerLike(type))
        return true;
    if (isTrivialityArray(type))
        return hasTrivialCopyMoveCtorProperty(trivialityStripOuter(type), moveOperation,
                                              context, bindings, visited, evaluation);
    if (isTrivialityScalarType(type, context))
        return true;
    if (isTrivialityVoid(type) || isTrivialityFunction(type))
        return false;
    PTemplateBindingFrame classBindings;
    TypeInfo selfType;
    PStatement clsDecl = trivialityClassDeclaration(type, context, bindings, classBindings,
                                                    evaluation, &selfType);
    if (visited.contains(clsDecl.get()))
        return true;
    if (!clsDecl) {
        evaluation.trivialityIncomplete = true;
        return false;
    }
    TrivialityVisitGuard guard(visited, clsDecl.get());
    TrivialityClassParts parts;
    QSet<const AbstractStatement *> baseVisited;
    baseVisited.insert(clsDecl.get());
    if (!fillTrivialityClassParts(clsDecl, classBindings, context, evaluation, parts, baseVisited)) {
        evaluation.trivialityIncomplete = true;
        return false;
    }
    if (parts.hasVirtualFunctions || parts.hasVirtualBase)
        return false;
    const auto *cls = static_cast<const ClassStatement *>(clsDecl.get());
    bool hasNonTemplateMoveCtor = false;
    bool suppressImplicitMove = false;
    for (const PStatement &c : cls->children) {
        if (!isFunctionStatement(c))
            continue;
        auto *cn = static_cast<FunctionStatement *>(c.get());
        if (!cn->templateParameters.isEmpty())
            continue;
        if (c->kind == StatementKind::Destructor)
            suppressImplicitMove = true;
        if (c->kind == StatementKind::OverloadedOperator && c->command == QLatin1String("operator=")
                && !cn->parameters.isEmpty() && cn->parameters.first().type) {
            TypeInfo rawP = substituteTypePattern(*cn->parameters.first().type,
                                                  classBindings->values,
                                                  classBindings->parameterPacks, evaluation);
            TypeInfo ap = resolveTrivialityMemberParam(rawP, selfType, clsDecl,
                                                       classBindings, evaluation);
            if (ap.qualifiedName.isEmpty()) {
                evaluation.trivialityIncomplete = true;
                suppressImplicitMove = true;
            } else if (isTrivialitySelfType(ap, clsDecl)) {
                suppressImplicitMove = true;
            }
        }
        if (c->kind != StatementKind::Constructor || cn->parameters.isEmpty()
                || !cn->parameters.first().type)
            continue;
        TypeInfo rawParam = substituteTypePattern(
                    *cn->parameters.first().type, classBindings->values,
                    classBindings->parameterPacks, evaluation);
        TypeInfo paramType = resolveTrivialityMemberParam(rawParam, selfType, clsDecl,
                                                         classBindings, evaluation);
        if (paramType.qualifiedName.isEmpty()) {
            evaluation.trivialityIncomplete = true;
            continue;
        }
        const int ctorKind = classifySpecialCtor(c, paramType,
                                                 isTrivialitySelfType(paramType, clsDecl));
        if (ctorKind == 1)
            suppressImplicitMove = true;
        if (ctorKind == 2)
            hasNonTemplateMoveCtor = true;
        if (ctorKind == 0 || (ctorKind == 2) != moveOperation)
            continue;
        if (cn->definitionKind == DeclaratorDefinitionKind::None)
            return false;
    }
    if (moveOperation && !hasNonTemplateMoveCtor && suppressImplicitMove) {
        QSet<const AbstractStatement *> fallbackVisited;
        return hasTrivialCopyMoveCtorProperty(type, false, context, bindings,
                                              fallbackVisited, evaluation);
    }
    for (const auto &base : parts.bases) {
        if (!hasTrivialCopyMoveCtorProperty(base.first, moveOperation, context,
                                            classBindings, visited, evaluation))
            return false;
    }
    for (const auto &member : parts.members) {
        if (!hasTrivialCopyMoveCtorProperty(member.first, moveOperation, context,
                                            classBindings, visited, evaluation))
            return false;
    }
    return true;
}

bool CppTypeResolver::hasTrivialCopyMoveAssignProperty(
        const TypeInfo &type, bool moveOperation, const PStatement &context,
        const PTemplateBindingFrame &bindings, QSet<const AbstractStatement *> &visited,
        EvaluationContext &evaluation) const
{
    if (isTrivialityRefKind(type) || isTrivialityPointerLike(type))
        return true;
    if (isTrivialityArray(type))
        return hasTrivialCopyMoveAssignProperty(trivialityStripOuter(type), moveOperation,
                                                context, bindings, visited, evaluation);
    if (isTrivialityScalarType(type, context))
        return true;
    if (isTrivialityVoid(type) || isTrivialityFunction(type))
        return false;
    PTemplateBindingFrame classBindings;
    TypeInfo selfType;
    PStatement clsDecl = trivialityClassDeclaration(type, context, bindings, classBindings,
                                                    evaluation, &selfType);
    if (visited.contains(clsDecl.get()))
        return true;
    if (!clsDecl) {
        evaluation.trivialityIncomplete = true;
        return false;
    }
    TrivialityVisitGuard guard(visited, clsDecl.get());
    TrivialityClassParts parts;
    QSet<const AbstractStatement *> baseVisited;
    baseVisited.insert(clsDecl.get());
    if (!fillTrivialityClassParts(clsDecl, classBindings, context, evaluation, parts, baseVisited)) {
        evaluation.trivialityIncomplete = true;
        return false;
    }
    if (parts.hasVirtualFunctions || parts.hasVirtualBase)
        return false;
    const auto *cls = static_cast<const ClassStatement *>(clsDecl.get());
    bool hasNonTemplateMoveAssign = false;
    bool suppressImplicitMoveAssign = false;
    for (const PStatement &c : cls->children) {
        if (!isFunctionStatement(c))
            continue;
        auto *cn = static_cast<FunctionStatement *>(c.get());
        if (!cn->templateParameters.isEmpty())
            continue;
        if (isConstructorOrDestructorKind(c->kind)) {
            suppressImplicitMoveAssign = true;
            continue;
        }
        if (c->kind != StatementKind::OverloadedOperator
                || c->command != QLatin1String("operator=")
                || cn->parameters.isEmpty() || !cn->parameters.first().type)
            continue;
        TypeInfo rawParam = substituteTypePattern(
                    *cn->parameters.first().type, classBindings->values,
                    classBindings->parameterPacks, evaluation);
        TypeInfo paramType = resolveTrivialityMemberParam(rawParam, selfType, clsDecl,
                                                         classBindings, evaluation);
        if (paramType.qualifiedName.isEmpty()) {
            if (cn->definitionKind != DeclaratorDefinitionKind::Defaulted)
                return false;
            evaluation.trivialityIncomplete = true;
            continue;
        }
        if (!isTrivialitySelfType(paramType, clsDecl))
            continue;
        const bool isMoveAssign = !paramType.derivations.isEmpty()
                && paramType.derivations.first().kind == TypeDerivationKind::RvalueReference;
        suppressImplicitMoveAssign = true;
        if (isMoveAssign)
            hasNonTemplateMoveAssign = true;
        if (isMoveAssign != moveOperation)
            continue;
        if (cn->definitionKind == DeclaratorDefinitionKind::None)
            return false;
    }
    if (moveOperation && !hasNonTemplateMoveAssign && suppressImplicitMoveAssign) {
        QSet<const AbstractStatement *> fallbackVisited;
        return hasTrivialCopyMoveAssignProperty(type, false, context, bindings,
                                                fallbackVisited, evaluation);
    }
    for (const auto &base : parts.bases) {
        if (!hasTrivialCopyMoveAssignProperty(base.first, moveOperation, context,
                                              classBindings, visited, evaluation))
            return false;
    }
    for (const auto &member : parts.members) {
        if (!hasTrivialCopyMoveAssignProperty(member.first, moveOperation, context,
                                              classBindings, visited, evaluation))
            return false;
    }
    return true;
}

bool CppTypeResolver::hasNonDeletedTrivialDefaultCtor(
        const TypeInfo &type, bool asNonStaticMember, const PStatement &context,
        const PTemplateBindingFrame &bindings, QSet<const AbstractStatement *> &visited,
        EvaluationContext &evaluation) const
{
    if (isTrivialityRefKind(type))
        return false;
    if (isTrivialityArray(type))
        return hasNonDeletedTrivialDefaultCtor(trivialityStripOuter(type), asNonStaticMember,
                                               context, bindings, visited, evaluation);
    if (isTrivialityPointerLike(type))
        return true;
    if (isTrivialityScalarType(type, context)) {
        if (asNonStaticMember && trivialityTopLevelCv(type, TypeQualifier::Const))
            return false;
        return true;
    }
    if (isTrivialityVoid(type) || isTrivialityFunction(type))
        return false;
    PTemplateBindingFrame classBindings;
    PStatement clsDecl = trivialityClassDeclaration(type, context, bindings, classBindings,
                                                    evaluation);
    if (visited.contains(clsDecl.get()))
        return false;
    if (!clsDecl) {
        evaluation.trivialityIncomplete = true;
        return false;
    }
    TrivialityVisitGuard guard(visited, clsDecl.get());
    TrivialityClassParts parts;
    QSet<const AbstractStatement *> baseVisited;
    baseVisited.insert(clsDecl.get());
    if (!fillTrivialityClassParts(clsDecl, classBindings, context, evaluation, parts, baseVisited)) {
        evaluation.trivialityIncomplete = true;
        return false;
    }
    if (parts.hasVirtualFunctions || parts.hasVirtualBase)
        return false;
    for (const auto &member : parts.members) {
        if (member.second)
            return false;
        if (!hasNonDeletedTrivialDefaultCtor(member.first, true, context, classBindings,
                                             visited, evaluation))
            return false;
    }
    for (const auto &base : parts.bases) {
        if (!hasNonDeletedTrivialDefaultCtor(base.first, false, context, classBindings,
                                             visited, evaluation))
            return false;
    }
    const auto *cls = static_cast<const ClassStatement *>(clsDecl.get());
    bool hasUserDeclaredCtor = false;
    bool hasDefaultCtorCandidate = false;
    bool hasDefaultedDefaultCtor = false;
    for (const PStatement &c : cls->children) {
        if (!isFunctionStatement(c))
            continue;
        auto *cn = static_cast<FunctionStatement *>(c.get());
        if (c->kind != StatementKind::Constructor)
            continue;
        hasUserDeclaredCtor = true;
        if (!cn->templateParameters.isEmpty())
            continue;
        bool acceptsZero = true;
        for (const ParameterInfo &p : cn->parameters) {
            if (p.defaultArgumentText.isEmpty()) {
                acceptsZero = false;
                break;
            }
        }
        if (!acceptsZero)
            continue;
        hasDefaultCtorCandidate = true;
        if (cn->definitionKind == DeclaratorDefinitionKind::Defaulted)
            hasDefaultedDefaultCtor = true;
    }
    if (!hasUserDeclaredCtor)
        return true;
    return hasDefaultCtorCandidate && hasDefaultedDefaultCtor;
}

bool CppTypeResolver::implicitAssignmentDeleted(
        const TypeInfo &type, bool moveOperation, const PStatement &context,
        const PTemplateBindingFrame &bindings, QSet<const AbstractStatement *> &visited,
        EvaluationContext &evaluation) const
{
    if (isTrivialityRefKind(type))
        return true;
    if (isTrivialityArray(type))
        return implicitAssignmentDeleted(trivialityStripOuter(type), moveOperation,
                                         context, bindings, visited, evaluation);
    if (isTrivialityPointerLike(type) || isTrivialityScalarType(type, context))
        return trivialityTopLevelCv(type, TypeQualifier::Const);
    if (isTrivialityVoid(type) || isTrivialityFunction(type))
        return true;
    PTemplateBindingFrame classBindings;
    TypeInfo selfType;
    PStatement clsDecl = trivialityClassDeclaration(type, context, bindings, classBindings,
                                                    evaluation, &selfType);
    if (!clsDecl) {
        evaluation.trivialityIncomplete = true;
        return true;
    }
    if (visited.contains(clsDecl.get()))
        return false;
    TrivialityVisitGuard guard(visited, clsDecl.get());
    const auto *cls = static_cast<const ClassStatement *>(clsDecl.get());
    bool hasExplicitCopyOrMove = false;
    bool allMatchingDeleted = true;
    for (const PStatement &c : cls->children) {
        if (!isFunctionStatement(c))
            continue;
        auto *cn = static_cast<FunctionStatement *>(c.get());
        if (c->kind != StatementKind::OverloadedOperator
                || c->command != QLatin1String("operator=")
                || !cn->templateParameters.isEmpty() || cn->parameters.isEmpty()
                || !cn->parameters.first().type)
            continue;
        TypeInfo rawParam = substituteTypePattern(*cn->parameters.first().type,
                                                  classBindings->values,
                                                  classBindings->parameterPacks, evaluation);
        TypeInfo paramType = resolveTrivialityMemberParam(rawParam, selfType, clsDecl,
                                                         classBindings, evaluation);
        if (paramType.qualifiedName.isEmpty()) {
            evaluation.trivialityIncomplete = true;
            continue;
        }
        if (!isTrivialitySelfType(paramType, clsDecl))
            continue;
        const bool isMoveAssign = !paramType.derivations.isEmpty()
                && paramType.derivations.first().kind == TypeDerivationKind::RvalueReference;
        if (isMoveAssign == moveOperation) {
            hasExplicitCopyOrMove = true;
            if (cn->definitionKind != DeclaratorDefinitionKind::Deleted)
                allMatchingDeleted = false;
        }
    }
    if (hasExplicitCopyOrMove)
        return allMatchingDeleted;
    if (moveOperation) {
        bool implicitMoveDeclared = true;
        for (const PStatement &c : cls->children) {
            if (!isFunctionStatement(c))
                continue;
            auto *cn = static_cast<FunctionStatement *>(c.get());
            if (!cn->templateParameters.isEmpty())
                continue;
            if (c->kind == StatementKind::Destructor) {
                implicitMoveDeclared = false;
                break;
            }
            if (c->kind == StatementKind::Constructor && !cn->parameters.isEmpty()
                    && cn->parameters.first().type) {
                TypeInfo cp = substituteTypePattern(*cn->parameters.first().type,
                                                    classBindings->values,
                                                    classBindings->parameterPacks, evaluation);
                cp = resolveType(cp, classBindings, cls->parentScope.lock(), evaluation);
                if (isTrivialitySelfType(cp, clsDecl) && !cp.derivations.isEmpty()
                        && (cp.derivations.first().kind == TypeDerivationKind::LvalueReference
                            || cp.derivations.first().kind == TypeDerivationKind::RvalueReference)) {
                    implicitMoveDeclared = false;
                    break;
                }
            }
        }
        if (!implicitMoveDeclared) {
            QSet<const AbstractStatement *> copyVisited;
            return implicitAssignmentDeleted(type, false, context, bindings, copyVisited, evaluation);
        }
    }
    if (!moveOperation) {
        for (const PStatement &c : cls->children) {
            if (!isFunctionStatement(c))
                continue;
            auto *cn = static_cast<FunctionStatement *>(c.get());
            if (!cn->templateParameters.isEmpty())
                continue;
            if (c->kind == StatementKind::Constructor && !cn->parameters.isEmpty()
                    && cn->parameters.first().type) {
                TypeInfo p = substituteTypePattern(*cn->parameters.first().type,
                                                   classBindings->values,
                                                   classBindings->parameterPacks, evaluation);
                p = resolveType(p, classBindings, cls->parentScope.lock(), evaluation);
                if (!p.derivations.isEmpty()
                        && p.derivations.first().kind == TypeDerivationKind::RvalueReference
                        && isTrivialitySelfType(p, clsDecl))
                    return true;
            }
            if (c->kind == StatementKind::OverloadedOperator
                    && c->command == QLatin1String("operator=")) {
                TypeInfo p = cn->parameters.isEmpty() || !cn->parameters.first().type
                        ? TypeInfo() : resolveType(*cn->parameters.first().type, classBindings,
                                                  cls->parentScope.lock(), evaluation);
                if (isTrivialitySelfType(p, clsDecl) && !p.derivations.isEmpty()
                        && p.derivations.first().kind == TypeDerivationKind::RvalueReference)
                    return true;
            }
        }
    }
    TrivialityClassParts parts;
    QSet<const AbstractStatement *> baseVisited;
    baseVisited.insert(clsDecl.get());
    if (!fillTrivialityClassParts(clsDecl, classBindings, context, evaluation, parts, baseVisited)) {
        evaluation.trivialityIncomplete = true;
        return true;
    }
    for (const auto &base : parts.bases) {
        if (implicitAssignmentDeleted(base.first, moveOperation, context, classBindings,
                                      visited, evaluation))
            return true;
    }
    for (const auto &member : parts.members) {
        if (implicitAssignmentDeleted(member.first, moveOperation, context, classBindings,
                                      visited, evaluation))
            return true;
    }
    return false;
}

CppTypeResolver::ArgumentConversion CppTypeResolver::parameterConversionForTriviality(
        const TypeInfo &parameter, const TypeInfo &argument,
        const PTemplateBindingFrame &bindings, const PStatement &context,
        EvaluationContext &evaluation) const
{
    if (isTrivialityRefKind(parameter)) {
        const bool paramLvalue = isTrivialityLvalueRef(parameter);
        const bool argLvalue = isTrivialityLvalueRef(argument);
        const TypeInfo paramInner = trivialityStripOuter(parameter);
        const TypeInfo argInner = isTrivialityRefKind(argument)
                ? trivialityStripOuter(argument) : argument;
        const bool paramConst = trivialityTopLevelCv(paramInner, TypeQualifier::Const);
        const bool argConst = trivialityTopLevelCv(argInner, TypeQualifier::Const);
        if (paramLvalue && !argLvalue && !paramConst)
            return ArgumentConversion::NoMatch;
        if (!paramLvalue && argLvalue)
            return ArgumentConversion::NoMatch;
        if (argConst && !paramConst)
            return ArgumentConversion::NoMatch;
    }
    EvaluationContext convEval = evaluation;
    convEval.strictPointerConversions = true;
    TypeInfo resolvedParam;
    const ArgumentConversion result = classifyArgumentConversion(parameter, argument, bindings,
                                                                 context, convEval, resolvedParam);
    if (result != ArgumentConversion::NoMatch && resolvedParam.qualifiedName.isEmpty())
        return ArgumentConversion::NoMatch;
    return result;
}

bool CppTypeResolver::typeNeedsUserConversionCall(
        const TypeInfo &from, const TypeInfo &parameter, const PStatement &context,
        const PTemplateBindingFrame &bindings, EvaluationContext &evaluation) const
{
    TypeInfo src = isTrivialityRefKind(from) ? trivialityStripOuter(from) : from;
    TypeInfo dst = isTrivialityRefKind(parameter) ? trivialityStripOuter(parameter) : parameter;
    if (src.qualifiedName == dst.qualifiedName)
        return false;
    if (isTrivialityScalarType(src, context) || isTrivialityPointerLike(src))
        return false;
    PTemplateBindingFrame srcBindings;
    PStatement srcCls = trivialityClassDeclaration(src, context, bindings, srcBindings, evaluation);
    if (!srcCls)
        return false;
    const auto *srcNormal = static_cast<const ClassStatement *>(srcCls.get());
    for (const PStatement &c : srcNormal->children) {
        if (c && c->kind == StatementKind::OverloadedOperator
                && c->command.startsWith(QLatin1String("operator "))
                && !c->command.startsWith(QLatin1String("operator new"))
                && !c->command.startsWith(QLatin1String("operator delete")))
            return true;
    }
    return false;
}

bool CppTypeResolver::isTriviallyCopyableType(
        const TypeInfo &type, const PStatement &context,
        const PTemplateBindingFrame &bindings,         EvaluationContext &evaluation) const
{
    evaluation.trivialityIncomplete = false;
    if (isTrivialityRefKind(type) || isTrivialityVoid(type) || isTrivialityFunction(type))
        return false;
    TypeInfo stripped = type;
    while (isTrivialityArray(stripped))
        stripped = trivialityStripOuter(stripped);
    if (isTrivialityPointerLike(stripped) || isTrivialityScalarType(stripped, context))
        return true;
    QSet<const AbstractStatement *> visited;
    if (!hasTrivialDestructorProperty(stripped, context, bindings, visited, evaluation))
        return false;
    visited.clear();
    if (!hasTrivialCopyMoveCtorProperty(stripped, false, context, bindings, visited, evaluation))
        return false;
    visited.clear();
    if (!hasTrivialCopyMoveCtorProperty(stripped, true, context, bindings, visited, evaluation))
        return false;
    visited.clear();
    if (!hasTrivialCopyMoveAssignProperty(stripped, false, context, bindings, visited, evaluation))
        return false;
    visited.clear();
    if (!hasTrivialCopyMoveAssignProperty(stripped, true, context, bindings, visited, evaluation))
        return false;
    return true;
}

bool CppTypeResolver::isTriviallyConstructibleType(
        const TypeInfo &target, const QVector<TypeInfo> &arguments,
        const PStatement &context, const PTemplateBindingFrame &bindings,
        EvaluationContext &evaluation) const
{
    evaluation.trivialityIncomplete = false;
    if (isTrivialityVoid(target) || isTrivialityFunction(target))
        return false;
    if (arguments.count() > 1)
        return false;
    if (isTrivialityArray(target)) {
        if (arguments.count() == 1)
            return false;
        for (const TypeDerivation &d : target.derivations) {
            if (d.kind != TypeDerivationKind::Array)
                break;
            bool hasDigit = false;
            for (const QChar ch : d.text) {
                if (ch.isDigit()) {
                    hasDigit = true;
                    break;
                }
            }
            if (!hasDigit)
                return false;
        }
        QSet<const AbstractStatement *> visited;
        return hasNonDeletedTrivialDefaultCtor(trivialityStripOuter(target), false, context,
                                               bindings, visited, evaluation);
    }

    TypeInfo resolvedTarget = resolveType(target, bindings, context, evaluation);
    if (resolvedTarget.qualifiedName.isEmpty())
        return false;

    if (isTrivialityRefKind(resolvedTarget)) {
        if (arguments.count() != 1)
            return false;
        TypeInfo resolvedArg = resolveType(arguments.first(), bindings, context, evaluation);
        if (resolvedArg.qualifiedName.isEmpty())
            return false;
        TypeInfo targetInner = trivialityStripOuter(resolvedTarget);
        TypeInfo argInner = isTrivialityRefKind(resolvedArg)
                ? trivialityStripOuter(resolvedArg) : resolvedArg;
        const bool argIsLvalue = isTrivialityLvalueRef(resolvedArg);
        const bool targetIsLvalue = isTrivialityLvalueRef(resolvedTarget);
        const bool targetConst = trivialityTopLevelCv(targetInner, TypeQualifier::Const);
        const bool argConst = trivialityTopLevelCv(argInner, TypeQualifier::Const);
        if (targetIsLvalue && !argIsLvalue && !targetConst)
            return false;
        if (!targetIsLvalue && argIsLvalue)
            return false;
        if (argConst && !targetConst)
            return false;
        TypeInfo resolvedParam;
        EvaluationContext convEval = evaluation;
        convEval.strictPointerConversions = true;
        if (!compatibleArgument(resolvedTarget, resolvedArg, bindings, context, convEval,
                                resolvedParam))
            return false;
        return !typeNeedsUserConversionCall(resolvedArg, resolvedTarget, context, bindings, evaluation);
    }

    if (isTrivialityPointerLike(resolvedTarget) || isTrivialityScalarType(resolvedTarget, context)) {
        if (arguments.isEmpty())
            return true;
        TypeInfo resolvedArg = resolveType(arguments.first(), bindings, context, evaluation);
        if (resolvedArg.qualifiedName.isEmpty())
            return false;
        TypeInfo resolvedParam;
        EvaluationContext convEval = evaluation;
        convEval.strictPointerConversions = true;
        if (!compatibleArgument(resolvedTarget, resolvedArg, bindings, context, convEval,
                                resolvedParam))
            return false;
        return !typeNeedsUserConversionCall(resolvedArg, resolvedTarget, context, bindings, evaluation);
    }

    if (!hasNonDeletedTrivialDestructor(resolvedTarget, context, bindings, evaluation))
        return false;
    PTemplateBindingFrame classBindings;
    TypeInfo selfType = resolvedTarget;
    PStatement clsDecl = trivialityClassDeclaration(resolvedTarget, context, bindings,
                                                    classBindings, evaluation, &selfType);
    if (!clsDecl) {
        evaluation.trivialityIncomplete = true;
        return false;
    }
    if (isAbstractTrivialityClass(clsDecl, context, classBindings, evaluation))
        return false;
    const auto *cls = static_cast<const ClassStatement *>(clsDecl.get());

    if (arguments.isEmpty()) {
        QSet<const AbstractStatement *> visited;
        return hasNonDeletedTrivialDefaultCtor(resolvedTarget, false, context, classBindings,
                                               visited, evaluation);
    }

    const TypeInfo arg = resolveType(arguments.first(), bindings, context, evaluation);
    if (arg.qualifiedName.isEmpty())
        return false;

    struct CtorCandidate {
        TypeInfo param;
        int ctorKind = 0;
        bool deleted = false;
        bool trivialDefaulted = false;
        int score = 0;
    };
    QVector<CtorCandidate> candidates;
    const bool outerIncompleteBeforeCandidates = evaluation.trivialityIncomplete;
    bool candidateListIncomplete = false;
    bool hasExplicitCopy = false;
    bool hasExplicitMove = false;
    bool userDeclaredCopyCtor = false;
    bool userDeclaredMoveCtor = false;
    bool userDeclaredCopyAssign = false;
    bool userDeclaredMoveAssign = false;
    bool hasUserDtor = false;

    for (const PStatement &c : cls->children) {
        if (!isFunctionStatement(c))
            continue;
        auto *cn = static_cast<FunctionStatement *>(c.get());
        if (c->kind == StatementKind::Destructor) {
            hasUserDtor = true;
            continue;
        }
        if (c->kind == StatementKind::OverloadedOperator && c->command == QLatin1String("operator=")) {
            if (cn->templateParameters.isEmpty() && !cn->parameters.isEmpty()
                    && cn->parameters.first().type) {
                TypeInfo rawOpParam = substituteTypePattern(*cn->parameters.first().type,
                                                           classBindings->values,
                                                           classBindings->parameterPacks, evaluation);
                TypeInfo opParam = resolveTrivialityMemberParam(rawOpParam, selfType, clsDecl,
                                                               classBindings, evaluation);
                if (isTrivialitySelfType(opParam, clsDecl)) {
                    if (!opParam.derivations.isEmpty()
                            && opParam.derivations.first().kind == TypeDerivationKind::RvalueReference)
                        userDeclaredMoveAssign = true;
                    else
                        userDeclaredCopyAssign = true;
                }
            }
            continue;
        }
        if (c->kind != StatementKind::Constructor || !cn->templateParameters.isEmpty()
                || cn->parameters.isEmpty() || !cn->parameters.first().type)
            continue;
        TypeInfo rawP = substituteTypePattern(*cn->parameters.first().type,
                                              classBindings->values,
                                              classBindings->parameterPacks, evaluation);
        TypeInfo p = resolveTrivialityMemberParam(rawP, selfType, clsDecl, classBindings, evaluation);
        if (p.qualifiedName.isEmpty()) {
            evaluation.trivialityIncomplete = true;
            candidateListIncomplete = true;
            continue;
        }
        const int kind = classifySpecialCtor(c, p, isTrivialitySelfType(p, clsDecl));
        if (kind == 1) {
            hasExplicitCopy = true;
            userDeclaredCopyCtor = true;
        }
        if (kind == 2) {
            hasExplicitMove = true;
            userDeclaredMoveCtor = true;
        }
        EvaluationContext paramConvEval = evaluation;
        const auto conv = parameterConversionForTriviality(
                    p, arg, classBindings, cls->parentScope.lock(), paramConvEval);
        if (conv == ArgumentConversion::NoMatch)
            continue;
        CtorCandidate cand;
        cand.param = p;
        cand.ctorKind = kind;
        cand.deleted = cn->definitionKind == DeclaratorDefinitionKind::Deleted;
        cand.trivialDefaulted = cn->definitionKind == DeclaratorDefinitionKind::Defaulted;
        cand.score = int(conv) * 8 + (cand.deleted ? 2 : 0);
        candidates.append(cand);
    }

    if (!hasExplicitCopy) {
        TypeInfo copyParam = resolvedTarget;
        copyParam.derivations.prepend(TypeDerivation::lvalueReference());
        copyParam.qualifiers |= TypeQualifier::Const;
        copyParam.qualifiedNameText.clear();
        EvaluationContext convEval = evaluation;
        const auto conv = parameterConversionForTriviality(copyParam, arg, classBindings,
                                                           cls->parentScope.lock(), convEval);
        if (conv != ArgumentConversion::NoMatch) {
            CtorCandidate cand;
            cand.param = copyParam;
            cand.ctorKind = 1;
            cand.deleted = userDeclaredMoveCtor || userDeclaredMoveAssign;
            cand.trivialDefaulted = true;
            cand.score = int(conv) * 8 + 1;
            candidates.append(cand);
        }
    }
    if (!hasExplicitMove && !userDeclaredCopyCtor && !userDeclaredMoveCtor
            && !userDeclaredCopyAssign && !userDeclaredMoveAssign && !hasUserDtor) {
        TypeInfo moveParam = resolvedTarget;
        moveParam.derivations.prepend(TypeDerivation::rvalueReference());
        moveParam.qualifiedNameText.clear();
        EvaluationContext convEval = evaluation;
        const auto conv = parameterConversionForTriviality(moveParam, arg, classBindings,
                                                           cls->parentScope.lock(), convEval);
        if (conv != ArgumentConversion::NoMatch) {
            CtorCandidate cand;
            cand.param = moveParam;
            cand.ctorKind = 2;
            cand.deleted = false;
            cand.trivialDefaulted = true;
            cand.score = int(conv) * 8 + 1;
            candidates.append(cand);
        }
    }

    evaluation.trivialityIncomplete = outerIncompleteBeforeCandidates || candidateListIncomplete;
    int bestIndex = -1;
    int bestScore = 0x7fffffff;
    for (int i = 0; i < candidates.size(); ++i) {
        const CtorCandidate &cand = candidates[i];
        if (cand.score < bestScore) {
            bestScore = cand.score;
            bestIndex = i;
        }
    }
    if (bestIndex < 0)
        return false;
    const CtorCandidate &winner = candidates[bestIndex];
    if (winner.deleted || !winner.trivialDefaulted || winner.ctorKind == 0)
        return false;
    if (typeNeedsUserConversionCall(arg, winner.param, context, classBindings, evaluation))
        return false;
    QSet<const AbstractStatement *> visited;
    return hasTrivialCopyMoveCtorProperty(resolvedTarget, winner.ctorKind == 2, context,
                                          classBindings, visited, evaluation);
}

bool CppTypeResolver::isTriviallyAssignableType(
        const TypeInfo &to, const TypeInfo &from, const PStatement &context,
        const PTemplateBindingFrame &bindings, EvaluationContext &evaluation) const
{
    evaluation.trivialityIncomplete = false;
    if (isTrivialityVoid(to) || isTrivialityFunction(to) || isTrivialityArray(to))
        return false;
    TypeInfo resolvedTo = resolveType(to, bindings, context, evaluation);
    TypeInfo resolvedFrom = resolveType(from, bindings, context, evaluation);
    if (resolvedTo.qualifiedName.isEmpty() || resolvedFrom.qualifiedName.isEmpty())
        return false;

    const bool fromIsLvalue = isTrivialityLvalueRef(resolvedFrom);
    TypeInfo baseTo = isTrivialityRefKind(resolvedTo) ? trivialityStripOuter(resolvedTo) : resolvedTo;
    if (trivialityTopLevelCv(baseTo, TypeQualifier::Const))
        return false;
    baseTo.qualifiers &= ~(TypeQualifier::Const | TypeQualifier::Volatile);
    if (isTrivialityArray(baseTo) || isTrivialityFunction(baseTo))
        return false;

    const bool lhsIsLvalue = isTrivialityLvalueRef(resolvedTo);
    if (isTrivialityPointerLike(baseTo) || isTrivialityScalarType(baseTo, context)) {
        if (!lhsIsLvalue)
            return false;
        TypeInfo targetParam = baseTo;
        targetParam.derivations.prepend(TypeDerivation::lvalueReference());
        TypeInfo resolvedParam;
        EvaluationContext convEval = evaluation;
        convEval.strictPointerConversions = true;
        if (!compatibleArgument(targetParam, resolvedFrom, bindings, context, convEval, resolvedParam))
            return false;
        return !typeNeedsUserConversionCall(resolvedFrom, baseTo, context, bindings, evaluation);
    }

    PTemplateBindingFrame classBindings;
    TypeInfo selfType = baseTo;
    PStatement clsDecl = trivialityClassDeclaration(baseTo, context, bindings, classBindings,
                                                    evaluation, &selfType);
    if (!clsDecl) {
        evaluation.trivialityIncomplete = true;
        return false;
    }
    if (isAbstractTrivialityClass(clsDecl, context, classBindings, evaluation))
        return false;
    const auto *cls = static_cast<const ClassStatement *>(clsDecl.get());

    struct AssignCandidate {
        TypeInfo param;
        bool isMoveKind = false;
        bool deleted = false;
        bool defaulted = false;
        int score = 0;
    };
    QVector<AssignCandidate> candidates;
    const bool outerIncompleteBeforeCandidates = evaluation.trivialityIncomplete;
    bool candidateListIncomplete = false;
    bool hasExplicitCopy = false;
    bool hasExplicitMove = false;
    bool userDeclaredCopyCtor = false;
    bool userDeclaredMoveCtor = false;
    bool hasUserDtor = false;

    for (const PStatement &c : cls->children) {
        if (!isFunctionStatement(c))
            continue;
        auto *cn = static_cast<FunctionStatement *>(c.get());
        if (!cn->templateParameters.isEmpty())
            continue;
        if (c->kind == StatementKind::Destructor) {
            hasUserDtor = true;
            continue;
        }
        if (c->kind == StatementKind::Constructor && !cn->parameters.isEmpty()
                && cn->parameters.first().type) {
            TypeInfo rawCp = substituteTypePattern(*cn->parameters.first().type,
                                                   classBindings->values,
                                                   classBindings->parameterPacks, evaluation);
            TypeInfo cp = resolveTrivialityMemberParam(rawCp, selfType, clsDecl, classBindings,
                                                      evaluation);
            if (isTrivialitySelfType(cp, clsDecl) && !cp.derivations.isEmpty()) {
                if (cp.derivations.first().kind == TypeDerivationKind::RvalueReference)
                    userDeclaredMoveCtor = true;
                else if (cp.derivations.first().kind == TypeDerivationKind::LvalueReference)
                    userDeclaredCopyCtor = true;
            }
            continue;
        }
        if (c->kind != StatementKind::OverloadedOperator
                || c->command != QLatin1String("operator=")
                || cn->parameters.isEmpty() || !cn->parameters.first().type)
            continue;
        TypeInfo rawP = substituteTypePattern(*cn->parameters.first().type,
                                              classBindings->values,
                                              classBindings->parameterPacks, evaluation);
        TypeInfo p = resolveTrivialityMemberParam(rawP, selfType, clsDecl, classBindings, evaluation);
        if (p.qualifiedName.isEmpty()) {
            evaluation.trivialityIncomplete = true;
            candidateListIncomplete = true;
            continue;
        }
        if (!isTrivialitySelfType(p, clsDecl))
            continue;
        const bool isMoveKind = !p.derivations.isEmpty()
                && p.derivations.first().kind == TypeDerivationKind::RvalueReference;
        if (isMoveKind)
            hasExplicitMove = true;
        else
            hasExplicitCopy = true;
        EvaluationContext paramConvEval = evaluation;
        const auto conv = parameterConversionForTriviality(p, resolvedFrom, classBindings,
                                                           cls->parentScope.lock(), paramConvEval);
        if (conv == ArgumentConversion::NoMatch)
            continue;
        AssignCandidate cand;
        cand.param = p;
        cand.isMoveKind = isMoveKind;
        cand.deleted = cn->definitionKind == DeclaratorDefinitionKind::Deleted;
        cand.defaulted = cn->definitionKind == DeclaratorDefinitionKind::Defaulted;
        cand.score = int(conv) * 8 + (isMoveKind && fromIsLvalue ? 2 : 0);
        candidates.append(cand);
    }

    if (!hasExplicitCopy) {
        TypeInfo copyParam = baseTo;
        copyParam.derivations.prepend(TypeDerivation::lvalueReference());
        copyParam.qualifiers |= TypeQualifier::Const;
        copyParam.qualifiedNameText.clear();
        QSet<const AbstractStatement *> delVisited;
                bool deletedByMove = userDeclaredMoveCtor;
        if (!deletedByMove) {
            for (const PStatement &mc : cls->children) {
                if (!isFunctionStatement(mc))
                    continue;
                auto *mcn = static_cast<FunctionStatement *>(mc.get());
                if (!mcn->templateParameters.isEmpty() || mcn->parameters.isEmpty()
                        || !mcn->parameters.first().type)
                    continue;
                if (mc->kind != StatementKind::OverloadedOperator || mc->command != QLatin1String("operator="))
                    continue;
                TypeInfo mp = substituteTypePattern(*mcn->parameters.first().type,
                                                    classBindings->values,
                                                    classBindings->parameterPacks, evaluation);
                mp = resolveType(mp, classBindings, cls->parentScope.lock(), evaluation);
                if (isTrivialitySelfType(mp, clsDecl) && !mp.derivations.isEmpty()
                        && mp.derivations.first().kind == TypeDerivationKind::RvalueReference)
                    deletedByMove = true;
            }
        }
        EvaluationContext convEval = evaluation;
        const auto conv = parameterConversionForTriviality(copyParam, resolvedFrom,
                                                           classBindings,
                                                           cls->parentScope.lock(), convEval);
        if (conv != ArgumentConversion::NoMatch) {
            AssignCandidate cand;
            cand.param = copyParam;
            cand.deleted = deletedByMove || implicitAssignmentDeleted(
                        baseTo, false, context, classBindings, delVisited, evaluation);
            cand.defaulted = !cand.deleted;
            cand.score = int(conv) * 8 + (fromIsLvalue ? 0 : 4);
            candidates.append(cand);
        }
    }
    if (!hasExplicitMove && !hasUserDtor && !hasExplicitCopy
            && !userDeclaredCopyCtor && !userDeclaredMoveCtor) {
        TypeInfo moveParam = baseTo;
        moveParam.derivations.prepend(TypeDerivation::rvalueReference());
        moveParam.qualifiedNameText.clear();
        QSet<const AbstractStatement *> delVisited;
        EvaluationContext convEval = evaluation;
        const auto conv = parameterConversionForTriviality(moveParam, resolvedFrom,
                                                           classBindings,
                                                           cls->parentScope.lock(), convEval);
        if (conv != ArgumentConversion::NoMatch) {
            AssignCandidate cand;
            cand.param = moveParam;
            cand.isMoveKind = true;
            cand.deleted = implicitAssignmentDeleted(baseTo, true, context, classBindings,
                                                     delVisited, evaluation);
            cand.defaulted = !cand.deleted;
            cand.score = int(conv) * 8 + (fromIsLvalue ? 4 : 0);
            candidates.append(cand);
        }
    }

    evaluation.trivialityIncomplete = outerIncompleteBeforeCandidates || candidateListIncomplete;
    int bestIndex = -1;
    int bestScore = 0x7fffffff;
    for (int i = 0; i < candidates.size(); ++i) {
        const AssignCandidate &cand = candidates[i];
        if (cand.score < bestScore) {
            bestScore = cand.score;
            bestIndex = i;
        }
    }
    if (bestIndex < 0)
        return false;
    const AssignCandidate &winner = candidates[bestIndex];
    if (winner.deleted || !winner.defaulted)
        return false;
    if (typeNeedsUserConversionCall(resolvedFrom, winner.param, context, classBindings, evaluation))
        return false;
    QSet<const AbstractStatement *> visited;
    return hasTrivialCopyMoveAssignProperty(baseTo, winner.isMoveKind, context, classBindings,
                                            visited, evaluation);
}

bool CppTypeResolver::isAssignableType(
        const TypeInfo &to, const TypeInfo &from, const PStatement &context,
        const PTemplateBindingFrame &bindings, EvaluationContext &evaluation) const
{
    evaluation.trivialityIncomplete = false;
    if (isTrivialityVoid(to) || isTrivialityFunction(to) || isTrivialityArray(to))
        return false;
    TypeInfo resolvedTo = resolveType(to, bindings, context, evaluation);
    TypeInfo resolvedFrom = resolveType(from, bindings, context, evaluation);
    if (resolvedTo.qualifiedName.isEmpty() || resolvedFrom.qualifiedName.isEmpty())
        return false;

    const bool fromIsLvalue = isTrivialityLvalueRef(resolvedFrom);
    TypeInfo baseTo = isTrivialityRefKind(resolvedTo) ? trivialityStripOuter(resolvedTo) : resolvedTo;
    if (trivialityTopLevelCv(baseTo, TypeQualifier::Const))
        return false;
    baseTo.qualifiers &= ~(TypeQualifier::Const | TypeQualifier::Volatile);
    if (isTrivialityArray(baseTo) || isTrivialityFunction(baseTo))
        return false;

    const bool lhsIsLvalue = isTrivialityLvalueRef(resolvedTo);
    if (isTrivialityPointerLike(baseTo) || isTrivialityScalarType(baseTo, context)) {
        if (!lhsIsLvalue)
            return false;
        TypeInfo targetParam = baseTo;
        targetParam.derivations.prepend(TypeDerivation::lvalueReference());
        TypeInfo resolvedParam;
        EvaluationContext convEval = evaluation;
        convEval.strictPointerConversions = true;
        if (!compatibleArgument(targetParam, resolvedFrom, bindings, context, convEval, resolvedParam))
            return false;
        return true;
    }

    PTemplateBindingFrame classBindings;
    TypeInfo selfType = baseTo;
    PStatement clsDecl = trivialityClassDeclaration(baseTo, context, bindings, classBindings,
                                                    evaluation, &selfType);
    if (!clsDecl) {
        evaluation.trivialityIncomplete = true;
        return false;
    }
    if (isAbstractTrivialityClass(clsDecl, context, classBindings, evaluation))
        return false;
    const auto *cls = static_cast<const ClassStatement *>(clsDecl.get());

    struct AssignCandidate {
        TypeInfo param;
        bool isMoveKind = false;
        bool deleted = false;
        int score = 0;
    };
    QVector<AssignCandidate> candidates;
    const bool outerIncompleteBeforeCandidates = evaluation.trivialityIncomplete;
    bool candidateListIncomplete = false;
    bool hasExplicitCopy = false;
    bool hasExplicitMove = false;
    bool userDeclaredCopyCtor = false;
    bool userDeclaredMoveCtor = false;
    bool hasUserDtor = false;

    for (const PStatement &c : cls->children) {
        if (!isFunctionStatement(c))
            continue;
        auto *cn = static_cast<FunctionStatement *>(c.get());
        if (!cn->templateParameters.isEmpty())
            continue;
        if (c->kind == StatementKind::Destructor) {
            hasUserDtor = true;
            continue;
        }
        if (c->kind == StatementKind::Constructor && !cn->parameters.isEmpty()
                && cn->parameters.first().type) {
            TypeInfo rawCp = substituteTypePattern(*cn->parameters.first().type,
                                                   classBindings->values,
                                                   classBindings->parameterPacks, evaluation);
            TypeInfo cp = resolveTrivialityMemberParam(rawCp, selfType, clsDecl, classBindings,
                                                      evaluation);
            if (isTrivialitySelfType(cp, clsDecl) && !cp.derivations.isEmpty()) {
                if (cp.derivations.first().kind == TypeDerivationKind::RvalueReference)
                    userDeclaredMoveCtor = true;
                else if (cp.derivations.first().kind == TypeDerivationKind::LvalueReference)
                    userDeclaredCopyCtor = true;
            }
            continue;
        }
        if (c->kind != StatementKind::OverloadedOperator
                || c->command != QLatin1String("operator=")
                || cn->parameters.isEmpty() || !cn->parameters.first().type)
            continue;
        TypeInfo rawP = substituteTypePattern(*cn->parameters.first().type,
                                              classBindings->values,
                                              classBindings->parameterPacks, evaluation);
        TypeInfo p = resolveTrivialityMemberParam(rawP, selfType, clsDecl, classBindings, evaluation);
        if (p.qualifiedName.isEmpty()) {
            evaluation.trivialityIncomplete = true;
            candidateListIncomplete = true;
            continue;
        }
        const bool isMoveKind = !p.derivations.isEmpty()
                && p.derivations.first().kind == TypeDerivationKind::RvalueReference;
        if (isTrivialitySelfType(p, clsDecl)) {
            if (isMoveKind)
                hasExplicitMove = true;
            else
                hasExplicitCopy = true;
        }
        EvaluationContext paramConvEval = evaluation;
        const auto conv = parameterConversionForTriviality(p, resolvedFrom, classBindings,
                                                           cls->parentScope.lock(), paramConvEval);
        if (conv == ArgumentConversion::NoMatch)
            continue;
        AssignCandidate cand;
        cand.param = p;
        cand.isMoveKind = isMoveKind;
        cand.deleted = cn->definitionKind == DeclaratorDefinitionKind::Deleted;
        cand.score = int(conv) * 8 + (isMoveKind && fromIsLvalue ? 2 : 0);
        candidates.append(cand);
    }

    if (!hasExplicitCopy) {
        TypeInfo copyParam = baseTo;
        copyParam.derivations.prepend(TypeDerivation::lvalueReference());
        copyParam.qualifiers |= TypeQualifier::Const;
        copyParam.qualifiedNameText.clear();
        QSet<const AbstractStatement *> delVisited;
                bool deletedByMove = userDeclaredMoveCtor;
        if (!deletedByMove) {
            for (const PStatement &mc : cls->children) {
                if (!isFunctionStatement(mc))
                    continue;
                auto *mcn = static_cast<FunctionStatement *>(mc.get());
                if (!mcn->templateParameters.isEmpty() || mcn->parameters.isEmpty()
                        || !mcn->parameters.first().type)
                    continue;
                if (mc->kind != StatementKind::OverloadedOperator || mc->command != QLatin1String("operator="))
                    continue;
                TypeInfo mp = substituteTypePattern(*mcn->parameters.first().type,
                                                    classBindings->values,
                                                    classBindings->parameterPacks, evaluation);
                mp = resolveType(mp, classBindings, cls->parentScope.lock(), evaluation);
                if (isTrivialitySelfType(mp, clsDecl) && !mp.derivations.isEmpty()
                        && mp.derivations.first().kind == TypeDerivationKind::RvalueReference)
                    deletedByMove = true;
            }
        }
        EvaluationContext convEval = evaluation;
        const auto conv = parameterConversionForTriviality(copyParam, resolvedFrom,
                                                           classBindings,
                                                           cls->parentScope.lock(), convEval);
        if (conv != ArgumentConversion::NoMatch) {
            AssignCandidate cand;
            cand.param = copyParam;
            cand.deleted = deletedByMove || implicitAssignmentDeleted(
                        baseTo, false, context, classBindings, delVisited, evaluation);
                cand.score = int(conv) * 8 + (fromIsLvalue ? 0 : 4);
            candidates.append(cand);
        }
    }
    if (!hasExplicitMove && !hasUserDtor && !hasExplicitCopy
            && !userDeclaredCopyCtor && !userDeclaredMoveCtor) {
        TypeInfo moveParam = baseTo;
        moveParam.derivations.prepend(TypeDerivation::rvalueReference());
        moveParam.qualifiedNameText.clear();
        QSet<const AbstractStatement *> delVisited;
        EvaluationContext convEval = evaluation;
        const auto conv = parameterConversionForTriviality(moveParam, resolvedFrom,
                                                           classBindings,
                                                           cls->parentScope.lock(), convEval);
        if (conv != ArgumentConversion::NoMatch) {
            AssignCandidate cand;
            cand.param = moveParam;
            cand.isMoveKind = true;
            cand.deleted = implicitAssignmentDeleted(baseTo, true, context, classBindings,
                                                     delVisited, evaluation);
                cand.score = int(conv) * 8 + (fromIsLvalue ? 4 : 0);
            candidates.append(cand);
        }
    }

    evaluation.trivialityIncomplete = outerIncompleteBeforeCandidates || candidateListIncomplete;
    int bestIndex = -1;
    int bestScore = 0x7fffffff;
    for (int i = 0; i < candidates.size(); ++i) {
        const AssignCandidate &cand = candidates[i];
        if (cand.score < bestScore) {
            bestScore = cand.score;
            bestIndex = i;
        }
    }
    if (bestIndex < 0)
        return false;
    const AssignCandidate &winner = candidates[bestIndex];
    if (winner.deleted)
        return false;
    return true;
}

bool CppTypeResolver::isTriviallyDestructibleType(
        const TypeInfo &type, const PStatement &context,
        const PTemplateBindingFrame &bindings,         EvaluationContext &evaluation) const
{
    evaluation.trivialityIncomplete = false;
    if (isTrivialityVoid(type) || isTrivialityFunction(type))
        return false;
    if (isTrivialityRefKind(type)) {
        TypeInfo base = trivialityStripOuter(type);
        if (isTrivialityVoid(base))
            return false;
        return true;
    }
    if (!hasNonDeletedTrivialDestructor(type, context, bindings, evaluation))
        return false;
    return true;
}


QString CppTypeResolver::evaluateConstantValue(
        const QString &text, const PTemplateBindingFrame &bindings,
        const PStatement &context, EvaluationContext &evaluation) const
{
    const QString trimmedExpr = text.trimmed();
    if (trimmedExpr.startsWith(QLatin1String("sizeof")) && trimmedExpr.contains("...")) {
        CppTokenizer sizePackTokenizer;
        sizePackTokenizer.tokenize({trimmedExpr});
        const auto &spt = sizePackTokenizer.tokens();
        if (spt.size() == 5 && spt.at(0).text == QLatin1String("sizeof")
                && spt.at(1).text == QLatin1String("...")
                && spt.at(2).text == QLatin1String("(")
                && spt.at(3).kind == CppTokenizer::TokenKind::Identifier
                && spt.at(4).text == QLatin1String(")")) {
            const QVector<TemplateArgument> *pk = findParameterPack(bindings, spt.at(3).text);
            if (pk)
                return QString::number(pk->size());
        }
    }
    if (trimmedExpr.contains(QLatin1String("..."))) {
        CppTokenizer packTokenizer;
        packTokenizer.tokenize({trimmedExpr});
        const auto &pt = packTokenizer.tokens();
        int foldBegin = 0;
        int foldEnd = pt.size();
        while (foldBegin < foldEnd && pt.at(foldBegin).text == QLatin1String("(")
               && pt.at(foldBegin).matchingBracketIndex == foldEnd - 1) {
            ++foldBegin;
            --foldEnd;
        }
        if (foldEnd - foldBegin >= 4) {
            QString foldOp;
            int innerStart = -1;
            int innerEnd = -1;
            if (pt.at(foldEnd - 1).text == QLatin1String("...")
                    && (pt.at(foldEnd - 2).text == QLatin1String("&&")
                        || pt.at(foldEnd - 2).text == QLatin1String("||"))) {
                foldOp = pt.at(foldEnd - 2).text;
                innerStart = foldBegin;
                innerEnd = foldEnd - 2;
            } else if (pt.at(foldBegin).text == QLatin1String("...")
                       && (pt.at(foldBegin + 1).text == QLatin1String("&&")
                           || pt.at(foldBegin + 1).text == QLatin1String("||"))) {
                foldOp = pt.at(foldBegin + 1).text;
                innerStart = foldBegin + 2;
                innerEnd = foldEnd;
            }
            if (innerStart >= 0) {
                QSet<QString> foldPacks;
                int packSize = -1;
                bool foldOk = true;
                for (int ti = innerStart; ti < innerEnd; ++ti) {
                    if (pt.at(ti).kind != CppTokenizer::TokenKind::Identifier)
                        continue;
                    if (ti > innerStart && pt.at(ti - 1).text == QLatin1String("::"))
                        continue;
                    const QVector<TemplateArgument> *pk = findParameterPack(bindings, pt.at(ti).text);
                    if (!pk)
                        continue;
                    if (packSize < 0)
                        packSize = pk->size();
                    else if (packSize != pk->size())
                        foldOk = false;
                    foldPacks.insert(pt.at(ti).text);
                }
                if (foldOk && !foldPacks.isEmpty() && packSize >= 0) {
                    if (packSize == 0)
                        return foldOp == QLatin1String("&&") ? QStringLiteral("true")
                                                             : QStringLiteral("false");
                    QStringList terms;
                    for (int ei = 0; ei < packSize; ++ei) {
                        QStringList innerParts;
                        for (int ti = innerStart; ti < innerEnd; ++ti) {
                            const QString packText = pt.at(ti).text;
                            if (foldPacks.contains(packText)
                                    && pt.at(ti).kind == CppTokenizer::TokenKind::Identifier
                                    && (ti == innerStart
                                        || pt.at(ti - 1).text != QLatin1String("::"))) {
                                const QVector<TemplateArgument> &elems =
                                        *findParameterPack(bindings, packText);
                                const TemplateArgument &el = elems.at(ei);
                                innerParts.append(el.kind == TemplateArgumentKind::Type && el.type
                                        ? el.type->toString() : el.constantExpression);
                            } else {
                                innerParts.append(packText);
                            }
                        }
                        terms.append(QStringLiteral("(")
                                     + joinExpressionTokens(innerParts) + QLatin1Char(')'));
                    }
                    return evaluateConstantValue(
                                terms.join(QStringLiteral(" ") + foldOp + QLatin1Char(' ')),
                                bindings, context, evaluation);
                }
            }
        }
        bool hasPackExpand = false;
        for (int ti = 0; ti + 1 < pt.size(); ++ti) {
            if (pt.at(ti).kind == CppTokenizer::TokenKind::Identifier
                    && pt.at(ti + 1).text == QLatin1String("...")
                    && (ti == 0 || pt.at(ti - 1).text != QLatin1String("::"))
                    && findParameterPack(bindings, pt.at(ti).text)) {
                hasPackExpand = true;
                break;
            }
        }
        if (hasPackExpand) {
            QStringList rebuilt;
            for (int ti = 0; ti < pt.size(); ++ti) {
                const auto &tok = pt.at(ti);
                const bool isPackDots = tok.kind == CppTokenizer::TokenKind::Identifier
                        && ti + 1 < pt.size() && pt.at(ti + 1).text == QLatin1String("...")
                        && (ti == 0 || pt.at(ti - 1).text != QLatin1String("::"));
                if (isPackDots) {
                    const QVector<TemplateArgument> *pk = findParameterPack(bindings, tok.text);
                    if (pk) {
                        if (pk->isEmpty()) {
                            if (!rebuilt.isEmpty() && rebuilt.last() == QLatin1String(","))
                                rebuilt.removeLast();
                        } else {
                            for (int ei = 0; ei < pk->size(); ++ei) {
                                if (ei > 0)
                                    rebuilt.append(QStringLiteral(","));
                                const TemplateArgument &el = pk->at(ei);
                                rebuilt.append(el.kind == TemplateArgumentKind::Type && el.type
                                        ? el.type->toString() : el.constantExpression);
                            }
                        }
                        ++ti;
                        continue;
                    }
                }
                rebuilt.append(tok.text);
            }
            const QString expandedText = joinExpressionTokens(rebuilt);
            if (expandedText != trimmedExpr)
                return evaluateConstantValue(expandedText, bindings, context, evaluation);
        }
    }
    if (trimmedExpr.startsWith(QLatin1String("bool(")) && trimmedExpr.endsWith(')')) {
        CppTokenizer castTokenizer;
        castTokenizer.tokenize({trimmedExpr});
        const auto &castTokens = castTokenizer.tokens();
        if (castTokens.size() >= 3 && castTokens.at(0).text == QLatin1String("bool")
                && castTokens.at(1).text == QLatin1String("(")
                && castTokens.at(1).matchingBracketIndex == castTokens.size() - 1) {
            const QString innerValue = evaluateConstantValue(
                        trimmedExpr.mid(5, trimmedExpr.size() - 6), bindings, context, evaluation);
            if (innerValue == QLatin1String("true") || innerValue == QLatin1String("false"))
                return innerValue;
            bool numOk = false;
            const qlonglong num = innerValue.toLongLong(&numOk, 0);
            if (numOk)
                return num != 0 ? QStringLiteral("true") : QStringLiteral("false");
        }
    }
    QString expression = text.trimmed();
    if (expression.startsWith("noexcept(") && expression.endsWith(')')) {
        ConstraintSatisfaction result = evaluateNoexceptExpression(
                    expression, context, bindings, &evaluation);
        if (result == ConstraintSatisfaction::Satisfied)
            return "true";
        if (result == ConstraintSatisfaction::Unsatisfied)
            return "false";
        return {};
    }
    if (expression == "true" || expression == "false")
        return expression;
    QString literal = expression;
    while (literal.endsWith('U') || literal.endsWith('u')
           || literal.endsWith('L') || literal.endsWith('l')) {
        literal.chop(1);
    }
    bool literalOk = false;
    qlonglong literalValue = literal.toLongLong(&literalOk, 0);
    if (literalOk)
        return QString::number(literalValue);

    CppTokenizer tokenizer;
    tokenizer.tokenize({expression});
    if (tokenizer.tokenCount() >= 2 && tokenizer[0].text == "("
            && tokenizer[0].matchingBracketIndex == tokenizer.tokenCount() - 1) {
        expression = expression.mid(1, expression.size() - 2).trimmed();
        tokenizer.tokenize({expression});
    }
    int angleLevel = 0;
    for (int i = 0; i < tokenizer.tokenCount(); ++i) {
        const CppTokenizer::Token &token = tokenizer[i];
        if (token.matchingBracketIndex > i) {
            i = token.matchingBracketIndex;
            continue;
        }
        if (token.text == "<") {
            ++angleLevel;
        } else if (token.text == ">") {
            angleLevel = qMax(0, angleLevel - 1);
        } else if (token.text == ">>") {
            angleLevel = qMax(0, angleLevel - 2);
        } else if (angleLevel == 0 && (token.text == "&&" || token.text == "||")) {
            QString left;
            QString right;
            for (int j = 0; j < i; ++j)
                appendConstraintToken(left, tokenizer[j].text);
            for (int j = i + 1; j < tokenizer.tokenCount(); ++j)
                appendConstraintToken(right, tokenizer[j].text);
            QString leftValue = evaluateConstantValue(left, bindings, context, evaluation);
            QString rightValue = evaluateConstantValue(right, bindings, context, evaluation);
            if (token.text == "&&") {
                if (leftValue == "false" || rightValue == "false")
                    return "false";
                if (leftValue == "true" && rightValue == "true")
                    return "true";
            } else {
                if (leftValue == "true" || rightValue == "true")
                    return "true";
                if (leftValue == "false" && rightValue == "false")
                    return "false";
            }
            return {};
        } else if (angleLevel == 0 && (token.text == "==" || token.text == "!=")) {
            QString left;
            QString right;
            for (int j = 0; j < i; ++j)
                appendConstraintToken(left, tokenizer[j].text);
            for (int j = i + 1; j < tokenizer.tokenCount(); ++j)
                appendConstraintToken(right, tokenizer[j].text);
            QString leftValue = evaluateConstantValue(left, bindings, context, evaluation);
            QString rightValue = evaluateConstantValue(right, bindings, context, evaluation);
            auto integerValue = [](QString value, qlonglong &result) {
                value = value.trimmed();
                if (value == "true" || value == "false") {
                    result = value == "true" ? 1 : 0;
                    return true;
                }
                while (value.endsWith('U') || value.endsWith('u')
                       || value.endsWith('L') || value.endsWith('l')) {
                    value.chop(1);
                }
                bool ok = false;
                result = value.toLongLong(&ok, 0);
                return ok;
            };
            qlonglong leftNumber = 0;
            qlonglong rightNumber = 0;
            if (!integerValue(leftValue, leftNumber) || !integerValue(rightValue, rightNumber))
                return QString();
            bool equal = leftNumber == rightNumber;
            return (token.text == "==") == equal ? QString("true") : QString("false");
        }
    }

    QString constant = resolveConstantExpression(expression, bindings, context, evaluation);
    if (constant == "true" || constant == "false")
        return constant;
    if (expression.endsWith(QLatin1String("::value")) && evaluation.trivialityIncomplete)
        return {};
    QString numeric = constant;
    while (numeric.endsWith('U') || numeric.endsWith('u')
           || numeric.endsWith('L') || numeric.endsWith('l')) {
        numeric.chop(1);
    }
    bool numericOk = false;
    qlonglong numericValue = numeric.toLongLong(&numericOk, 0);
    if (numericOk)
        return QString::number(numericValue);

    const QStringList &constantBuiltins = constantBuiltinsForCompiler(mOptions.compilerType);
    const QString constructibleBuiltin = "__is_constructible(";
    if (constantBuiltins.contains(constructibleBuiltin)
            && expression.startsWith(constructibleBuiltin) && expression.endsWith(')')) {
        ConstraintSatisfaction result = evaluateConstructibleExpression(
                    expression, context, bindings, evaluation);
        if (result == ConstraintSatisfaction::Satisfied)
            return "true";
        if (result == ConstraintSatisfaction::Unsatisfied)
            return "false";
        return {};
    }
    const QString arrayBuiltin = "__is_array(";
    if (constantBuiltins.contains(arrayBuiltin)
            && expression.startsWith(arrayBuiltin) && expression.endsWith(')')) {
        int argumentStart = arrayBuiltin.length();
        TypeInfo argument = parseTypeText(
                expression.mid(argumentStart, expression.length() - argumentStart - 1), evaluation);
        argument = resolveType(argument, bindings, context, evaluation);
        if (argument.qualifiedName.isEmpty())
            return QString();
        for (const TypeDerivation &derivation : argument.derivations) {
            if (derivation.kind == TypeDerivationKind::Array)
                return "true";
        }
        return "false";
    }

    auto splitBuiltinArguments = [](const QString &argumentsText) -> QStringList {
        CppTokenizer argumentsTokenizer;
        argumentsTokenizer.tokenize({argumentsText});
        QStringList argumentParts;
        int partStart = 0;
        int angleLevel = 0;
        const auto &tokens = argumentsTokenizer.tokens();
        for (int i = 0; i < tokens.count(); ++i) {
            if (tokens[i].matchingBracketIndex > i) {
                i = tokens[i].matchingBracketIndex;
                continue;
            }
            if (tokens[i].text == "<") {
                ++angleLevel;
                continue;
            }
            if (tokens[i].text == ">" || tokens[i].text == ">>") {
                angleLevel = qMax(0, angleLevel - tokens[i].text.size());
                continue;
            }
            if (tokens[i].text != "," || angleLevel != 0)
                continue;
            argumentParts.append(argumentsText.mid(partStart, tokens[i].position.column - partStart));
            partStart = tokens[i].position.column + 1;
        }
        argumentParts.append(argumentsText.mid(partStart));
        return argumentParts;
    };

    if (expression.startsWith(QLatin1String("__has_trivial_destructor("))
            && expression.endsWith(')')) {
        const QString prefix = QStringLiteral("__has_trivial_destructor(");
        TypeInfo argument = parseTypeText(
                    expression.mid(prefix.size(), expression.size() - prefix.size() - 1),
                    evaluation);
        argument = resolveType(argument, bindings, context, evaluation);
        if (argument.qualifiedName.isEmpty())
            return {};
        evaluation.trivialityIncomplete = false;
        QSet<const AbstractStatement *> visited;
        return hasTrivialDestructorProperty(argument, context, bindings, visited, evaluation)
                ? QStringLiteral("true") : QStringLiteral("false");
    }
    if ((constantBuiltins.contains(QStringLiteral("__is_trivially_destructible("))
         || expression.startsWith(QLatin1String("__is_trivially_copyable("))
         || expression.startsWith(QLatin1String("__is_trivially_constructible("))
         || expression.startsWith(QLatin1String("__is_trivially_assignable("))
         || expression.startsWith(QLatin1String("__is_assignable(")))
            && expression.endsWith(')')) {
        if (expression.startsWith(QLatin1String("__is_trivially_destructible("))) {
            const QString prefix = QStringLiteral("__is_trivially_destructible(");
            TypeInfo argument = parseTypeText(
                        expression.mid(prefix.size(), expression.size() - prefix.size() - 1),
                        evaluation);
            argument = resolveType(argument, bindings, context, evaluation);
            if (argument.qualifiedName.isEmpty())
                return {};
            const bool trivialDtor = isTriviallyDestructibleType(argument, context,
                                                                    bindings, evaluation);
            return evaluation.trivialityIncomplete
                    ? QString() : (trivialDtor ? QStringLiteral("true") : QStringLiteral("false"));
        }
        if (expression.startsWith(QLatin1String("__is_trivially_copyable("))) {
            const QString prefix = QStringLiteral("__is_trivially_copyable(");
            TypeInfo argument = parseTypeText(
                        expression.mid(prefix.size(), expression.size() - prefix.size() - 1),
                        evaluation);
            argument = resolveType(argument, bindings, context, evaluation);
            if (argument.qualifiedName.isEmpty())
                return {};
            const bool trivialCopy = isTriviallyCopyableType(argument, context, bindings, evaluation);
            return evaluation.trivialityIncomplete
                    ? QString() : (trivialCopy ? QStringLiteral("true") : QStringLiteral("false"));
        }
        if (expression.startsWith(QLatin1String("__is_trivially_constructible("))) {
            const QString prefix = QStringLiteral("__is_trivially_constructible(");
            const QStringList parts = splitBuiltinArguments(
                        expression.mid(prefix.size(), expression.size() - prefix.size() - 1));
            if (parts.isEmpty())
                return {};
            TypeInfo target = resolveType(parseTypeText(parts[0].trimmed(), evaluation),
                                          bindings, context, evaluation);
            if (target.qualifiedName.isEmpty())
                return {};
            QVector<TypeInfo> args;
            for (int i = 1; i < parts.size(); ++i) {
                TypeInfo a = resolveType(parseTypeText(parts[i].trimmed(), evaluation),
                                         bindings, context, evaluation);
                if (a.qualifiedName.isEmpty())
                    return {};
                args.append(a);
            }
            const bool trivialCtor = isTriviallyConstructibleType(target, args, context,
                                                                 bindings, evaluation);
            return evaluation.trivialityIncomplete
                    ? QString() : (trivialCtor ? QStringLiteral("true") : QStringLiteral("false"));
        }
        if (expression.startsWith(QLatin1String("__is_assignable("))) {
            const QString prefix = QStringLiteral("__is_assignable(");
            const QStringList parts = splitBuiltinArguments(
                        expression.mid(prefix.size(), expression.size() - prefix.size() - 1));
            if (parts.count() != 2)
                return {};
            TypeInfo to = resolveType(parseTypeText(parts[0].trimmed(), evaluation),
                                      bindings, context, evaluation);
            TypeInfo from = resolveType(parseTypeText(parts[1].trimmed(), evaluation),
                                        bindings, context, evaluation);
            if (to.qualifiedName.isEmpty() || from.qualifiedName.isEmpty())
                return {};
            return isAssignableType(to, from, context, bindings, evaluation)
                    ? QStringLiteral("true") : QStringLiteral("false");
        }
        if (expression.startsWith(QLatin1String("__is_trivially_assignable("))) {
            const QString prefix = QStringLiteral("__is_trivially_assignable(");
            const QStringList parts = splitBuiltinArguments(
                        expression.mid(prefix.size(), expression.size() - prefix.size() - 1));
            if (parts.count() != 2)
                return {};
            TypeInfo to = resolveType(parseTypeText(parts[0].trimmed(), evaluation),
                                      bindings, context, evaluation);
            TypeInfo from = resolveType(parseTypeText(parts[1].trimmed(), evaluation),
                                        bindings, context, evaluation);
            if (to.qualifiedName.isEmpty() || from.qualifiedName.isEmpty())
                return {};
            const bool trivialAssign = isTriviallyAssignableType(to, from, context, bindings, evaluation);
            return evaluation.trivialityIncomplete
                    ? QString() : (trivialAssign ? QStringLiteral("true") : QStringLiteral("false"));
        }
    }

    static constexpr char isFinalBuiltinPrefix[] = "__is_final(";
    constexpr int isFinalBuiltinPrefixLen = int(sizeof(isFinalBuiltinPrefix)) - 1;
    if (expression.startsWith(QLatin1String(isFinalBuiltinPrefix))
            && expression.endsWith(QLatin1Char(')'))) {
        TypeInfo argument = parseTypeText(
                    expression.mid(isFinalBuiltinPrefixLen,
                                   expression.size() - isFinalBuiltinPrefixLen - 1).trimmed(),
                    evaluation);
        argument = resolveType(argument, bindings, context, evaluation);
        if (argument.qualifiedName.isEmpty())
            return {};
        if (argument.derivations.isEmpty() && !argument.declaration.lock()
                && !isBuiltinType(argument)
                && !findDeclaration(argument.qualifiedName, context, true))
            return {};
        return isFinalType(argument, context, bindings, evaluation)
                ? QStringLiteral("true") : QStringLiteral("false");
    }

    if (mOptions.compilerType != CppCompilerType::Clang) {
        static constexpr char convertiblePrefix[] = "__is_convertible(";
        constexpr int convertibleLen = int(sizeof(convertiblePrefix)) - 1;
        if (expression.startsWith(QLatin1String(convertiblePrefix)) && expression.endsWith(')')) {
            const QStringList parts = splitBuiltinArguments(
                        expression.mid(convertibleLen, expression.size() - convertibleLen - 1));
            if (parts.count() != 2)
                return {};
            TypeInfo source = parseTypeText(parts[0].trimmed(), evaluation);
            TypeInfo target = parseTypeText(parts[1].trimmed(), evaluation);
            source = resolveType(source, bindings, context, evaluation);
            target = resolveType(target, bindings, context, evaluation);
            if (source.qualifiedName.isEmpty() || target.qualifiedName.isEmpty())
                return {};
            TypeInfo resolvedTarget;
            EvaluationContext convertibleEvaluation = evaluation;
            convertibleEvaluation.strictPointerConversions = true;
            const bool ok = compatibleArgument(target, source, {}, context,
                                               convertibleEvaluation, resolvedTarget);
            return ok ? "true" : "false";
        }

        static constexpr char arrayRankPrefix[] = "__array_rank(";
        constexpr int arrayRankLen = int(sizeof(arrayRankPrefix)) - 1;
        if (expression.startsWith(QLatin1String(arrayRankPrefix)) && expression.endsWith(')')) {
            TypeInfo argument = parseTypeText(
                        expression.mid(arrayRankLen, expression.size() - arrayRankLen - 1),
                        evaluation);
            argument = resolveType(argument, bindings, context, evaluation);
            if (argument.qualifiedName.isEmpty())
                return {};
            int rank = 0;
            for (const TypeDerivation &derivation : argument.derivations) {
                if (derivation.kind != TypeDerivationKind::Array)
                    break;
                ++rank;
            }
            return QString::number(rank);
        }

        static const struct {
            const char *prefix;
            int kind;
        } predicateKinds[] = {
            {"__is_pointer(", 0}, {"__is_reference(", 1}, {"__is_const(", 2},
            {"__is_volatile(", 3}, {"__is_function(", 4}, {"__is_object(", 5},
            {"__is_member_pointer(", 6}, {"__is_member_object_pointer(", 7},
            {"__is_member_function_pointer(", 8}
        };
        for (const auto &predicate : predicateKinds) {
            const QLatin1String prefix(predicate.prefix);
            if (!expression.startsWith(prefix) || !expression.endsWith(')'))
                continue;
            TypeInfo argument = parseTypeText(
                        expression.mid(prefix.size(), expression.size() - prefix.size() - 1),
                        evaluation);
            argument = resolveType(argument, bindings, context, evaluation);
            if (argument.qualifiedName.isEmpty())
                return {};
            const bool hasOuter = !argument.derivations.isEmpty();
            const TypeDerivationKind outerKind = hasOuter ? argument.derivations.first().kind
                                                         : TypeDerivationKind::Pointer;
            auto isRefKind = [](TypeDerivationKind k) {
                return k == TypeDerivationKind::LvalueReference
                        || k == TypeDerivationKind::RvalueReference;
            };
            auto topLevelQualifier = [&](TypeQualifier flag) {
                if (!hasOuter)
                    return argument.qualifiers.testFlag(flag);
                if (isRefKind(outerKind))
                    return false;
                if (outerKind == TypeDerivationKind::Pointer
                        || outerKind == TypeDerivationKind::MemberPointer)
                    return argument.derivations.first().qualifiers.testFlag(flag);
                return argument.qualifiers.testFlag(flag);
            };
            bool value = false;
            switch (predicate.kind) {
            case 0:
                value = hasOuter && outerKind == TypeDerivationKind::Pointer;
                break;
            case 1:
                value = hasOuter && isRefKind(outerKind);
                break;
            case 2:
                value = topLevelQualifier(TypeQualifier::Const);
                break;
            case 3:
                value = topLevelQualifier(TypeQualifier::Volatile);
                break;
            case 4:
                value = hasOuter && outerKind == TypeDerivationKind::Function;
                break;
            case 5:
                value = !(hasOuter && (outerKind == TypeDerivationKind::Function || isRefKind(outerKind)))
                        && !(argument.derivations.isEmpty() && argument.qualifiedName == "void");
                break;
            case 6:
                value = hasOuter && outerKind == TypeDerivationKind::MemberPointer;
                break;
            case 7:
                value = hasOuter && outerKind == TypeDerivationKind::MemberPointer
                        && !(argument.derivations.size() > 1
                             && argument.derivations[1].kind == TypeDerivationKind::Function);
                break;
            case 8:
                value = hasOuter && outerKind == TypeDerivationKind::MemberPointer
                        && argument.derivations.size() > 1
                        && argument.derivations[1].kind == TypeDerivationKind::Function;
                break;
            }
            return value ? QStringLiteral("true") : QStringLiteral("false");
        }
    }

    for (const QString &builtin : constantBuiltins) {
        if (!expression.startsWith(builtin) || !expression.endsWith(")"))
            continue;
        QString argumentsText = expression.mid(builtin.size(),
                                               expression.size() - builtin.size() - 1);
        const QStringList argumentParts = splitBuiltinArguments(argumentsText);
        TypeInfo firstArgument;
        QString firstValue;
        for (const QString &part : argumentParts) {
            TypeInfo argument = parseTypeText(part.trimmed(), evaluation);
            argument = resolveType(argument, bindings, context, evaluation);
            if (argument.qualifiedName.isEmpty())
                return {};
            while (!argument.derivations.isEmpty()
                   && (argument.derivations.first().kind == TypeDerivationKind::LvalueReference
                       || argument.derivations.first().kind == TypeDerivationKind::RvalueReference)) {
                argument.derivations.removeFirst();
            }
            argument.qualifiers = TypeQualifier::None;
            if (firstValue.isEmpty())
                firstValue = argument.toString();
            else if (argument.toString() != firstValue)
                return {};
            if (firstArgument.qualifiedName.isEmpty())
                firstArgument = argument;
        }
        PStatement declaration = firstArgument.declaration.lock();
        if (!declaration)
            declaration = findDeclaration(firstArgument.qualifiedName, context, true);
        if (declaration && declaration->kind == StatementKind::Class) {
            for (const PStatement &member
                 : static_cast<const ClassStatement *>(declaration.get())->children) {
                if (!member || member->kind != StatementKind::Destructor)
                    continue;
                if (static_cast<const FunctionStatement *>(member.get())->definitionKind
                            == DeclaratorDefinitionKind::Defaulted
                        && builtin == "__is_trivially_destructible(") {
                    return "true";
                }
                return "false";
            }
            return {};
        }
        if (isBuiltinType(firstArgument)
                || (!firstArgument.derivations.isEmpty()
                    && firstArgument.derivations.first().kind == TypeDerivationKind::Pointer)) {
            return "true";
        }
        return {};
    }

    QString variableExpression = expression;
    bool classValue = variableExpression.endsWith("::value");
    if (classValue)
        variableExpression.truncate(variableExpression.size() - QString("::value").size());
    TypeInfo variableType = parseTypeText(variableExpression, evaluation);
    if (variableType.qualifiedName.isEmpty())
        return QString();
    materializeTemplateArguments(variableType, evaluation);
    QVector<TemplateArgument> expandedArguments;
    bool packExpandedInVar = false;
    for (const TemplateArgument &argument : variableType.templateArguments) {
        if (argument.kind != TemplateArgumentKind::Type || !argument.type) {
            expandedArguments.append(argument);
            continue;
        }
        if (const QVector<TemplateArgument> *pack = findParameterPack(
                    bindings, argument.type->qualifiedName)) {
            packExpandedInVar = true;
            for (const TemplateArgument &element : *pack) {
                if (element.kind != TemplateArgumentKind::Type || !element.type)
                    return QString();
                TypeInfo resolvedElement = resolveType(*element.type, bindings, context, evaluation);
                if (resolvedElement.qualifiedName.isEmpty())
                    return QString();
                TemplateArgument resolvedArg = element;
                resolvedArg.type = std::make_shared<TypeInfo>(resolvedElement);
                expandedArguments.append(resolvedArg);
            }
            continue;
        }
        TypeInfo resolved = resolveType(*argument.type, bindings, context, evaluation);
        if (resolved.qualifiedName.isEmpty())
            return QString();
        TemplateArgument resolvedArg = argument;
        resolvedArg.type = std::make_shared<TypeInfo>(resolved);
        expandedArguments.append(resolvedArg);
    }
    variableType.templateArguments = expandedArguments;
    if (packExpandedInVar)
        variableType.qualifiedNameText.clear();
    PStatement variable;
    PTemplateBindingFrame variableBindings = bindings;
    auto isVariable = [](const PStatement &statement) {
        return statement && (statement->kind == StatementKind::Variable
                             || statement->kind == StatementKind::GlobalVariable
                             || statement->kind == StatementKind::LocalVariable);
    };
    if (classValue) {
        ClassInstance owner = resolveTypeInstance(variableType, bindings, context, evaluation);
        if (owner.declaration && owner.declaration->kind == StatementKind::Class) {
            MemberResolution member = findMember(owner, "value", evaluation);
            if (isVariable(member.statement)) {
                variable = member.statement;
                variableBindings = member.owner.bindings;
            }
        }
    }
    const QString &variableName = variableType.qualifiedNameText.isEmpty()
            ? variableType.qualifiedName : variableType.qualifiedNameText;
    int scopeSeparator = variableName.lastIndexOf("::");
    if (!variable && scopeSeparator >= 0) {
        TypeInfo ownerType = parseTypeText(variableName.left(scopeSeparator), evaluation);
        if (!ownerType.qualifiedName.isEmpty()) {
            ClassInstance owner = resolveTypeInstance(ownerType, bindings, context, evaluation);
            if (owner.declaration) {
                MemberResolution member = findMember(
                        owner, variableName.mid(scopeSeparator + 2), evaluation);
                variable = member.statement;
                variableBindings = member.owner.bindings;
            }
        }
    }
    if (!variable)
        variable = findDeclaration(variableType.qualifiedName, context);
    if (!isVariable(variable))
        return QString();
    if (variable->command == "__is_invocable_r_v" || variable->command == "is_invocable_r_v") {
        ConstraintSatisfaction result = evaluateInvocableR(
                    variableType.templateArguments, context, bindings, evaluation);
        if (result == ConstraintSatisfaction::Satisfied)
            return "true";
        if (result == ConstraintSatisfaction::Unsatisfied)
            return "false";
        return {};
    }
    if (!variable || variable->kind == StatementKind::Namespace
            || variable->kind == StatementKind::InlineAlias)
        return QString();
    const auto *normalVariable = static_cast<const Statement *>(variable.get());
    bool variableTemplate = normalVariable->templateKind != TemplateDeclarationKind::None;
    bool staticConstMember = statementIsStatic(variable)
            && (normalVariable->typeInfo.qualifiers.testFlag(TypeQualifier::Const)
                || normalVariable->declSpecifierProperties.testFlag(DeclSpecifierProperty::Constexpr)
                || variable->properties.testFlag(StatementProperty::Constexpr));
    if (!variableTemplate && !staticConstMember)
        return QString();

    PStatement selected = variable;
    PStatement partialMatch;
    bool unknownMatch = false;
    PStatement parent = variable->parentScope.lock();
    const StatementMap &siblings = mModel.childrenStatements(parent);
    for (auto it = siblings.lowerBound(variable->command);
         it != siblings.end() && it.key().startsWith(variable->command); ++it) {
        PStatement candidate = it.value();
        if (!isVariable(candidate) || candidate == variable)
            continue;
        TemplateDeclarationKind candidateKind =
                static_cast<const Statement *>(candidate.get())->templateKind;
        if (candidateKind != TemplateDeclarationKind::ExplicitSpecialization
                && candidateKind != TemplateDeclarationKind::PartialSpecialization) {
            continue;
        }
        TemplateBindings captured;
        QHash<QString, QVector<TemplateArgument>> packs;
        SpecializationMatch match = matchSpecialization(candidate, variableType.templateArguments,
                                                        context, captured, packs, evaluation);
        if (match == SpecializationMatch::NoMatch)
            continue;
        if (match == SpecializationMatch::Unknown) {
            unknownMatch = true;
            continue;
        }
        if (candidateKind == TemplateDeclarationKind::ExplicitSpecialization) {
            selected = candidate;
            partialMatch.reset();
            unknownMatch = false;
            break;
        }
        if (partialMatch)
            unknownMatch = true;
        else
            partialMatch = candidate;
    }
    if (unknownMatch)
        return QString();
    if (partialMatch)
        selected = partialMatch;

    if (!selected || selected->kind == StatementKind::Namespace
            || selected->kind == StatementKind::InlineAlias)
        return QString();
    const auto *normal = static_cast<const Statement *>(selected.get());
    if (normal->value.isEmpty())
        return QString();
    QString key = QString::number(reinterpret_cast<quintptr>(selected.get()), 16) + "|"
            + profiledTypeString(variableType);
    if (evaluation.resolvingConstraints.contains(key))
        return QString();
    ResolutionGuard guard(evaluation.resolvingConstraints, key);
    PTemplateBindingFrame localBindings = declarationBindings(selected, variableType, variableBindings,
                                                               evaluation);
    if (!localBindings->complete)
        return QString();
    return evaluateConstantValue(normal->value, localBindings, selected->parentScope.lock(), evaluation);
}

QString CppTypeResolver::resolveConstantExpression(
        const QString &text, const PTemplateBindingFrame &bindings,
        const PStatement &context, EvaluationContext &evaluation) const
{
    ResolveOriginScope originScope("resolveConstantExpression");
    QString expression = text.trimmed();
    QSet<QString> substitutedNames;
    while (const TemplateArgument *binding = findBinding(bindings, expression)) {
        if (binding->kind != TemplateArgumentKind::NonType
                || binding->constantExpression.isEmpty()
                || substitutedNames.contains(expression)) {
            break;
        }
        substitutedNames.insert(expression);
        expression = binding->constantExpression.trimmed();
    }
    if (expression == "true" || expression == "false")
        return expression;
    if (expression.startsWith('!')) {
        QString nested = resolveConstantExpression(expression.mid(1), bindings, context, evaluation);
        if (nested == "true")
            return "false";
        if (nested == "false")
            return "true";
        return expression;
    }
    if (!expression.endsWith("::value"))
        return expression;
    expression.truncate(expression.length() - QString("::value").length());
    TypeInfo traitType = parseTypeText(expression, evaluation);
    if (traitType.qualifiedName.isEmpty())
        return text.trimmed();
    QString logicalName = traitType.qualifiedName.section("::", -1);
    QVector<TemplateArgument> logicalArguments = traitType.templateArguments;
    PTemplateBindingFrame logicalBindings = bindings;
    PStatement logicalContext = context;
    QSet<const AbstractStatement *> visitedAliases;
    PStatement logicalDeclaration = findDeclaration(traitType.qualifiedName, context, true);
    while (isAlias(logicalDeclaration) && !visitedAliases.contains(logicalDeclaration.get())) {
        visitedAliases.insert(logicalDeclaration.get());
        const auto *alias = static_cast<const Statement *>(logicalDeclaration.get());
        QString target = alias->value.isEmpty() ? alias->typeInfo.qualifiedName : alias->value;
        if (target.isEmpty())
            break;
        logicalName = target.section('<', 0, 0).section("::", -1);
        TypeInfo targetType = parseTypeText(target, evaluation);
        logicalArguments = targetType.templateArguments;
        for (TemplateArgument &argument : traitType.templateArguments) {
            if (argument.kind == TemplateArgumentKind::Type && argument.type) {
                TypeInfo resolved = resolveType(*argument.type, logicalBindings,
                                                logicalContext, evaluation);
                if (resolved.qualifiedName.isEmpty())
                    return text.trimmed();
                argument.type = std::make_shared<TypeInfo>(resolved);
            } else if (argument.kind == TemplateArgumentKind::NonType) {
                QString value = evaluateConstantValue(
                            argument.constantExpression, logicalBindings, logicalContext, evaluation);
                if (!value.isEmpty())
                    argument.constantExpression = value;
            }
        }
        logicalBindings = declarationBindings(logicalDeclaration, traitType,
                                              logicalBindings, evaluation);
        logicalContext = logicalDeclaration->parentScope.lock();
        traitType = targetType;
        logicalDeclaration = findDeclaration(target.section('<', 0, 0),
                                             logicalContext, true);
    }
    if (logicalName == "__not_") {
        if (logicalArguments.count() != 1)
            return text.trimmed();
        QString value = evaluateConstantValue(
                    logicalArguments.first().toString() + "::value",
                    logicalBindings, logicalContext, evaluation);
        if (value == "true")
            return "false";
        if (value == "false")
            return "true";
        return text.trimmed();
    }
    if (logicalName == "__and_" || logicalName == "__or_" || logicalName == "__all") {
        if (!supportsConstantTrait(logicalName))
            return text.trimmed();
        ConstraintSatisfaction result = evaluateLogicalTrait(
                    logicalArguments, logicalName != "__or_", logicalContext,
                    logicalBindings, evaluation);
        if (result == ConstraintSatisfaction::Satisfied)
            return "true";
        if (result == ConstraintSatisfaction::Unsatisfied)
            return "false";
        return text.trimmed();
    }
    EvaluationContext traitEvaluation = evaluation;
    ClassInstance trait = resolveTypeInstance(
                traitType, logicalBindings, logicalContext, traitEvaluation);
    if (!trait.declaration || trait.type.templateArguments.isEmpty()
            || trait.type.templateArguments.first().kind != TemplateArgumentKind::Type
            || !trait.type.templateArguments.first().type) {
        return text.trimmed();
    }
    const TypeInfo &argument = *trait.type.templateArguments.first().type;
    const QString traitName = trait.declaration->command.section('<', 0, 0);
    if (!supportsConstantTrait(traitName))
        return text.trimmed();
    if (traitName == "__has_iterator_typedefs") {
        static const QStringList members{
            "value_type", "difference_type", "pointer", "reference", "iterator_category"
        };
        for (const QString &member : members) {
            if (!memberStatement(argument, member, &traitEvaluation))
                return "false";
        }
        return "true";
    }
    if (traitName == "__is_fast_hash") {
        MemberResolution value = findMember(trait, "value", evaluation);
        if (value.statement && (value.statement->kind == StatementKind::Variable
                                || value.statement->kind == StatementKind::GlobalVariable
                                || value.statement->kind == StatementKind::LocalVariable)) {
            const auto *normal = static_cast<const Statement *>(value.statement.get());
            if (!normal->value.isEmpty())
                return evaluateConstantValue(normal->value, value.owner.bindings,
                                             value.statement->parentScope.lock(), evaluation);
        }
        return text.trimmed();
    }
    if (traitName == "__is_nothrow_invocable" || traitName == "is_nothrow_invocable") {
        EvalResult evaluated = evaluateInvocation(
                    trait.type.templateArguments, 0, logicalContext, logicalBindings, evaluation);
        ConstraintSatisfaction result = evaluateNoexceptCall(evaluated, evaluation);
        if (result == ConstraintSatisfaction::Satisfied)
            return "true";
        if (result == ConstraintSatisfaction::Unsatisfied)
            return "false";
        return text.trimmed();
    }
    if (traitName == "integral_constant"
            && trait.type.templateArguments.count() == 2
            && trait.type.templateArguments[1].kind == TemplateArgumentKind::NonType) {
        return trait.type.templateArguments[1].constantExpression;
    }
    if (traitName == "is_array") {
        for (const TypeDerivation &derivation : argument.derivations) {
            if (derivation.kind == TypeDerivationKind::Array)
                return "true";
        }
        return "false";
    }
    if (traitName == "is_void")
        return argument.qualifiedName == "void" && argument.derivations.isEmpty()
                ? "true" : "false";
    if (traitName == "is_final")
        return isFinalType(argument, logicalContext, logicalBindings, evaluation)
                ? QStringLiteral("true") : QStringLiteral("false");
    if (traitName == "is_reference" || traitName == "is_lvalue_reference"
            || traitName == "is_rvalue_reference") {
        bool lvalue = !argument.derivations.isEmpty()
                && argument.derivations.first().kind == TypeDerivationKind::LvalueReference;
        bool rvalue = !argument.derivations.isEmpty()
                && argument.derivations.first().kind == TypeDerivationKind::RvalueReference;
        bool result = traitName == "is_lvalue_reference" ? lvalue
                : traitName == "is_rvalue_reference" ? rvalue : lvalue || rvalue;
        return result ? "true" : "false";
    }
    if (traitName == "is_copy_constructible" || traitName == "is_move_constructible"
            || traitName == "is_default_constructible") {
        QVector<TypeInfo> arguments;
        if (traitName != "is_default_constructible") {
            TypeInfo source = argument;
            if (traitName == "is_copy_constructible") {
                source.qualifiers |= TypeQualifier::Const;
                source = applyTypeBuiltin("__add_lvalue_reference", source);
            } else {
                source = applyTypeBuiltin("__add_rvalue_reference", source);
            }
            arguments.append(source);
        }
        ConstraintSatisfaction result = evaluateConstructible(
                    argument, arguments, logicalContext, logicalBindings, evaluation);
        if (result == ConstraintSatisfaction::Satisfied)
            return "true";
        if (result == ConstraintSatisfaction::Unsatisfied)
            return "false";
        return text.trimmed();
    }
    if (traitName == "is_convertible" && trait.type.templateArguments.count() == 2
            && trait.type.templateArguments[0].kind == TemplateArgumentKind::Type
            && trait.type.templateArguments[1].kind == TemplateArgumentKind::Type
            && trait.type.templateArguments[0].type && trait.type.templateArguments[1].type) {
        TypeInfo target = resolveType(*trait.type.templateArguments[1].type,
                                      logicalBindings, logicalContext, evaluation);
        TypeInfo source = resolveType(*trait.type.templateArguments[0].type,
                                      logicalBindings, logicalContext, evaluation);
        TypeInfo resolvedTarget;
        EvaluationContext convertibleEvaluation = evaluation;
        convertibleEvaluation.strictPointerConversions = true;
        bool convertible = compatibleArgument(target, source, {}, logicalContext,
                                              convertibleEvaluation, resolvedTarget);
        return convertible ? "true" : "false";
    }
    if ((traitName == "is_assignable" || traitName == "is_copy_assignable"
         || traitName == "is_move_assignable")) {
        QVector<TypeInfo> aArgs;
        for (const TemplateArgument &ta : trait.type.templateArguments) {
            if (ta.kind != TemplateArgumentKind::Type || !ta.type)
                return text.trimmed();
            TypeInfo resolved = resolveType(*ta.type, logicalBindings, logicalContext, evaluation);
            if (resolved.qualifiedName.isEmpty())
                return text.trimmed();
            aArgs.append(resolved);
        }
        bool ok = false;
        bool value = false;
        if (traitName == "is_assignable" && aArgs.count() == 2) {
            value = isAssignableType(aArgs[0], aArgs[1], logicalContext, logicalBindings, evaluation);
            ok = true;
        } else if (aArgs.count() == 1) {
            TypeInfo lhs = applyTypeBuiltin("__add_lvalue_reference", aArgs[0]);
            TypeInfo src = aArgs[0];
            if (traitName == "is_copy_assignable")
                src.qualifiers |= TypeQualifier::Const;
            src = applyTypeBuiltin(traitName == "is_copy_assignable" ? "__add_lvalue_reference"
                                                                     : "__add_rvalue_reference", src);
            value = isAssignableType(lhs, src, logicalContext, logicalBindings, evaluation);
            ok = true;
        }
        if (ok)
            return value ? QStringLiteral("true") : QStringLiteral("false");
    }
    if (traitName == "is_trivially_copyable"
            || traitName == "is_trivially_destructible"
            || traitName == "is_trivially_constructible"
            || traitName == "is_trivially_default_constructible"
            || traitName == "is_trivially_copy_constructible"
            || traitName == "is_trivially_move_constructible"
            || traitName == "is_trivially_assignable"
            || traitName == "is_trivially_copy_assignable"
            || traitName == "is_trivially_move_assignable") {
        QVector<TypeInfo> traitArgs;
        for (const TemplateArgument &ta : trait.type.templateArguments) {
            if (ta.kind != TemplateArgumentKind::Type || !ta.type)
                return text.trimmed();
            TypeInfo resolved = resolveType(*ta.type, logicalBindings, logicalContext, evaluation);
            if (resolved.qualifiedName.isEmpty())
                return text.trimmed();
            traitArgs.append(resolved);
        }
        bool ok = false;
        bool value = false;
        if (traitName == "is_trivially_copyable" && traitArgs.count() == 1) {
            value = isTriviallyCopyableType(traitArgs[0], logicalContext, logicalBindings, evaluation);
            ok = true;
        } else if (traitName == "is_trivially_destructible" && traitArgs.count() == 1) {
            value = isTriviallyDestructibleType(traitArgs[0], logicalContext, logicalBindings, evaluation);
            ok = true;
        } else if (traitName == "is_trivially_constructible" && traitArgs.count() >= 1) {
            value = isTriviallyConstructibleType(traitArgs[0], traitArgs.mid(1), logicalContext,
                                                logicalBindings, evaluation);
            ok = true;
        } else if (traitName == "is_trivially_default_constructible" && traitArgs.count() == 1) {
            value = isTriviallyConstructibleType(traitArgs[0], {}, logicalContext,
                                                logicalBindings, evaluation);
            ok = true;
        } else if (traitName == "is_trivially_copy_constructible" && traitArgs.count() == 1) {
            TypeInfo src = traitArgs[0];
            src.qualifiers |= TypeQualifier::Const;
            src = applyTypeBuiltin("__add_lvalue_reference", src);
            value = isTriviallyConstructibleType(traitArgs[0], {src}, logicalContext,
                                                logicalBindings, evaluation);
            ok = true;
        } else if (traitName == "is_trivially_move_constructible" && traitArgs.count() == 1) {
            TypeInfo src = applyTypeBuiltin("__add_rvalue_reference", traitArgs[0]);
            value = isTriviallyConstructibleType(traitArgs[0], {src}, logicalContext,
                                                logicalBindings, evaluation);
            ok = true;
        } else if (traitName == "is_trivially_assignable" && traitArgs.count() == 2) {
            value = isTriviallyAssignableType(traitArgs[0], traitArgs[1], logicalContext,
                                              logicalBindings, evaluation);
            ok = true;
        } else if (traitName == "is_trivially_copy_assignable" && traitArgs.count() == 1) {
            TypeInfo lhs = applyTypeBuiltin("__add_lvalue_reference", traitArgs[0]);
            TypeInfo src = traitArgs[0];
            src.qualifiers |= TypeQualifier::Const;
            src = applyTypeBuiltin("__add_lvalue_reference", src);
            value = isTriviallyAssignableType(lhs, src, logicalContext, logicalBindings, evaluation);
            ok = true;
        } else if (traitName == "is_trivially_move_assignable" && traitArgs.count() == 1) {
            TypeInfo lhs = applyTypeBuiltin("__add_lvalue_reference", traitArgs[0]);
            TypeInfo src = applyTypeBuiltin("__add_rvalue_reference", traitArgs[0]);
            value = isTriviallyAssignableType(lhs, src, logicalContext, logicalBindings, evaluation);
            ok = true;
        }
        if (ok && !evaluation.trivialityIncomplete)
            return value ? QStringLiteral("true") : QStringLiteral("false");
    }
    return text.trimmed();
}

TypeInfo CppTypeResolver::traitMemberType(const ClassInstance &instance,
                                          const QString &memberName,
                                          EvaluationContext &evaluation) const
{
    Q_UNUSED(evaluation);
    if (!instance.declaration || memberName != "type"
            || instance.type.templateArguments.count() != 1) {
        return {};
    }
    const QString &traitName = instance.declaration->command;
    if (!supportsTypeTrait(traitName))
        return {};
    const TemplateArgument &argument = instance.type.templateArguments.first();
    if (argument.kind != TemplateArgumentKind::Type || !argument.type)
        return {};
    return applyTypeBuiltin(traitName, *argument.type);
}

TemplateArgument CppTypeResolver::resolveArgument(
        const QString &text, TemplateParameterKind kind,
        const PTemplateBindingFrame &bindings, const PStatement &context,
        EvaluationContext &evaluation) const
{
    traceEvent(resolverProfile.argumentTrace,
               (bindings && bindings->owner ? bindings->owner->fullName : QString()) + "|" + text);
    ResolveOriginScope originScope("resolveArgument");
    if (kind != TemplateParameterKind::Type) {
        if (const TemplateArgument *binding = findBinding(bindings, text.trimmed()))
            return *binding;
        QString value = evaluateConstantValue(text, bindings, context, evaluation);
        return TemplateArgument::fromConstant(value.isEmpty() ? text.trimmed() : value);
    }

    TypeInfo type = parseTypeText(text, evaluation);
    if (type.qualifiedName.isEmpty())
        return {};
    type = resolveType(type, bindings, context, evaluation);
    if (type.qualifiedName.isEmpty())
        return {};
    return TemplateArgument::fromType(type);
}

CppTypeResolver::PTemplateBindingFrame CppTypeResolver::declarationBindings(
        const PStatement &declaration, const TypeInfo &instance,
        const PTemplateBindingFrame &outerBindings, EvaluationContext &evaluation) const
{
    ResolverProfileScope profileScope(resolverProfile.bindingsNs, resolverProfile.bindingsCalls,
                                      "declarationBindings");
    ResolveOriginScope originScope("declarationBindings");
    if (!declaration) {
        auto result = std::make_shared<TemplateBindingFrame>();
        result->parent = outerBindings;
        return result;
    }
    PStatement declarationScope = declaration->parentScope.lock();
    PTemplateBindingFrame lexicalParent;
    if (declarationScope && declarationScope->kind != StatementKind::Namespace)
        lexicalParent = outerBindings;
    QString instanceText = profiledTypeString(instance);
    const BindingFrameCacheKey cacheKey{declaration.get(), lexicalParent.get(), instanceText};
    bool cacheEnabled = evaluation.caches.testFlag(CacheLevel::BindingFrame);
    auto cached = cacheEnabled ? evaluation.bindingFrames->constFind(cacheKey)
                               : evaluation.bindingFrames->constEnd();
    traceSyntaxAttempt("declarationBindings", instanceText,
                       cached != evaluation.bindingFrames->constEnd());
    if (cached != evaluation.bindingFrames->constEnd())
        return cached.value();
    auto result = std::make_shared<TemplateBindingFrame>();
    result->owner = declaration.get();
    result->parent = lexicalParent;
    traceEvent(resolverProfile.bindingTrace,
               declaration->fullName + "|" + instanceText + "|"
               + (outerBindings && outerBindings->owner ? outerBindings->owner->fullName : QString()));

    TypeInfo materialized = instance;
    materializeTemplateArguments(materialized, evaluation);
    const bool hasTemplateParamFields = declaration
            && declaration->kind != StatementKind::Namespace
            && declaration->kind != StatementKind::InlineAlias;
    const auto *normalDeclaration = hasTemplateParamFields
            ? static_cast<const Statement *>(declaration.get()) : nullptr;
    const int parameterCount = normalDeclaration ? normalDeclaration->templateParameters.count() : 0;
    for (int i = 0; i < parameterCount; ++i) {
        const TemplateParameterInfo &parameter = normalDeclaration->templateParameters[i];
        if (parameter.parameterPack) {
            QVector<TemplateArgument> pack;
            for (int argumentIndex = i; argumentIndex < materialized.templateArguments.count();
                 ++argumentIndex) {
                pack.append(materialized.templateArguments[argumentIndex]);
            }
            ++result->revision;
            if (!parameter.name.isEmpty())
                result->parameterPacks.insert(parameter.name, pack);
            continue;
        }
        TemplateArgument argument;
        if (i < materialized.templateArguments.count()) {
            argument = materialized.templateArguments[i];
        } else {
            QString defaultText = parameter.defaultArgumentText;
            if (defaultText.isEmpty() && i < normalDeclaration->inheritedDefaultArgumentTexts.count())
                defaultText = normalDeclaration->inheritedDefaultArgumentTexts[i];
            if (!defaultText.isEmpty()) {
                argument = resolveArgument(defaultText, parameter.kind, result,
                                           declaration->parentScope.lock(), evaluation);
            } else {
                result->complete = false;
                continue;
            }
        }
        if ((parameter.kind == TemplateParameterKind::Type
             && (argument.kind != TemplateArgumentKind::Type || !argument.type
                 || argument.type->qualifiedName.isEmpty()))
                || (parameter.kind != TemplateParameterKind::Type
                    && argument.constantExpression.isEmpty())) {
            result->complete = false;
            continue;
        }
        ++result->revision;
        if (!parameter.name.isEmpty())
            result->values.insert(parameter.name, argument);
    }
    if (cacheEnabled && result->complete
            && evaluation.operationCount <= 4096 && !evaluation.resolutionFailed) {
        evaluation.bindingFrames->insert(cacheKey, result);
    }
    return result;
}
