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
#ifndef CPPTYPERESOLVER_H
#define CPPTYPERESOLVER_H

#include "statementmodel.h"

using TemplateBindings = QHash<QString, TemplateArgument>;

struct TemplateBindingFrame;
using PTemplateBindingFrame = std::shared_ptr<TemplateBindingFrame>;

enum class ConstraintSatisfaction {
    Satisfied,
    Unsatisfied,
    Unknown
};

struct ClassInstance {
    TypeInfo type;
    PStatement declaration;
    PTemplateBindingFrame bindings;
};

struct TypeNameSegment {
    QString name;
    QVector<TemplateArgument> arguments;
    TypeQualifiers qualifiers = TypeQualifier::None;
    ElaboratedTypeKind elaboratedKind = ElaboratedTypeKind::None;
    bool hasTemplateArguments = false;
    bool templateKeyword = false;
};

struct ParsedTypeName {
    QVector<TypeNameSegment> segments;
    bool globallyQualified = false;
};

struct LookupKey {
    const AbstractStatement *scope = nullptr;
    QString name;
    bool typesOnly = false;
    ElaboratedTypeKind elaboratedKind = ElaboratedTypeKind::None;

    bool operator==(const LookupKey &other) const
    {
        return scope == other.scope && name == other.name && typesOnly == other.typesOnly
                && elaboratedKind == other.elaboratedKind;
    }
};

inline uint qHash(const LookupKey &key, uint seed = 0) noexcept
{
    return qHash(key.name, seed) ^ qHash(reinterpret_cast<quintptr>(key.scope), seed)
            ^ (key.typesOnly ? 1 : 0) ^ static_cast<int>(key.elaboratedKind);
}

struct TemplateBindingFrame {
    const AbstractStatement *owner = nullptr;
    bool complete = true;
    TemplateBindings values;
    QHash<QString, QVector<TemplateArgument>> parameterPacks;
    QHash<QString, ClassInstance> resolvedValues;
    std::shared_ptr<TemplateBindingFrame> parent;
    quint64 revision = 0;
};

inline bool sameBindingFrames(PTemplateBindingFrame left, PTemplateBindingFrame right)
{
    while (left && right) {
        if (left != right || left->revision != right->revision)
            return false;
        left = left->parent;
        right = right->parent;
    }
    return !left && !right;
}

struct ResolvedTypeKey {
    QString type;
    const AbstractStatement *declaration = nullptr;
    const AbstractStatement *context = nullptr;
    PTemplateBindingFrame bindings;

    bool operator==(const ResolvedTypeKey &other) const
    {
        return type == other.type && declaration == other.declaration
                && context == other.context && sameBindingFrames(bindings, other.bindings);
    }
};

inline uint qHash(const ResolvedTypeKey &key, uint seed = 0) noexcept
{
    uint result = qHash(key.type, seed) ^ qHash(reinterpret_cast<quintptr>(key.declaration), seed)
            ^ qHash(reinterpret_cast<quintptr>(key.context), seed);
    for (PTemplateBindingFrame frame = key.bindings; frame; frame = frame->parent) {
        result ^= qHash(reinterpret_cast<quintptr>(frame.get()), seed)
                ^ qHash(frame->revision, seed);
    }
    return result;
}

struct BindingFrameCacheKey {
    const void *declaration = nullptr;
    const void *lexicalParent = nullptr;
    QString instanceText;

    bool operator==(const BindingFrameCacheKey &other) const
    {
        return declaration == other.declaration
                && lexicalParent == other.lexicalParent
                && instanceText == other.instanceText;
    }
};

inline uint qHash(const BindingFrameCacheKey &key, uint seed = 0) noexcept
{
    return qHash(key.instanceText, seed) ^ qHash(reinterpret_cast<quintptr>(key.declaration), seed)
            ^ qHash(reinterpret_cast<quintptr>(key.lexicalParent), seed);
}

struct ResolvingTypeGuardKey {
    QString type;
    const void *context = nullptr;
    const void *owner = nullptr;

    bool operator==(const ResolvingTypeGuardKey &other) const
    {
        return context == other.context && owner == other.owner && type == other.type;
    }
};

inline uint qHash(const ResolvingTypeGuardKey &key, uint seed = 0) noexcept
{
    return qHash(key.type, seed) ^ qHash(reinterpret_cast<quintptr>(key.context), seed)
            ^ qHash(reinterpret_cast<quintptr>(key.owner), seed);
}

struct CallResolution {
    PStatement statement;
    PTemplateBindingFrame bindings;
};

struct RankedFunctionCandidate {
    PStatement statement;
    PTemplateBindingFrame bindings;
};

struct EvalResult {
    TypeInfo type;
    ClassInstance instance;
    EvalStatementKind kind = EvalStatementKind::Literal;
    PStatement baseStatement;
    PStatement statement;
    int statementTokenIndex = -1;
    QVector<TemplateArgument> explicitTemplateArguments;
    CallResolution invocation;

    bool isValid() const {
        return !type.qualifiedName.isEmpty() || kind == EvalStatementKind::Function
                || kind == EvalStatementKind::Label || kind == EvalStatementKind::Preprocessor;
    }
};

struct ExpressionEvalTraceEntry {
    int tokenIndex;
    PStatement statement;
};
using ExpressionEvalTrace = QVector<ExpressionEvalTraceEntry>;

struct MemberEvalResult {
    PStatement statement;
    TypeInfo type;
    ClassInstance instance;
    CallResolution invocation;
};

enum class CacheLevel {
    None = 0,
    ParsedTypeText = 0x1,
    ParsedTypeName = 0x2,
    ParsedTypePattern = 0x4,
    BindingFrame = 0x8,
    ResolvedValue = 0x10,
    SelectedSpecialization = 0x20,
    Declaration = 0x40,
    Member = 0x80,
    ResolvedType = 0x100,
    All = 0x1ff
};
Q_DECLARE_FLAGS(CacheLevels, CacheLevel)
Q_DECLARE_OPERATORS_FOR_FLAGS(CacheLevels)

class CppTypeResolver
{
public:
    struct EvaluationContext {
        EvaluationContext();
        CacheLevels caches = CacheLevel::All;
        bool trivialityIncomplete = false;
        QSet<QString> aliases;
        QSet<ResolvingTypeGuardKey> resolvingTypes;
        QSet<QString> resolvingConstraints;
        std::shared_ptr<QHash<QString, TypeInfo>> parsedTypeTexts =
                std::make_shared<QHash<QString, TypeInfo>>();
        std::shared_ptr<QHash<QString, ParsedTypeName>> parsedTypeNames =
                std::make_shared<QHash<QString, ParsedTypeName>>();
        std::shared_ptr<QHash<QString, ParsedTypeName>> parsedTypePatterns =
                std::make_shared<QHash<QString, ParsedTypeName>>();
        std::shared_ptr<QHash<BindingFrameCacheKey, PTemplateBindingFrame>> bindingFrames =
                std::make_shared<QHash<BindingFrameCacheKey, PTemplateBindingFrame>>();
        std::shared_ptr<QHash<QString, ClassInstance>> selectedSpecializations =
                std::make_shared<QHash<QString, ClassInstance>>();
        std::shared_ptr<QHash<ResolvedTypeKey, ClassInstance>> resolvedTypes =
                std::make_shared<QHash<ResolvedTypeKey, ClassInstance>>();
        std::shared_ptr<QHash<LookupKey, PStatement>> declarationResults =
                std::make_shared<QHash<LookupKey, PStatement>>();
        std::shared_ptr<QHash<LookupKey, PStatement>> memberResults =
                std::make_shared<QHash<LookupKey, PStatement>>();
        int operationCount = 0;
        bool resolutionFailed = false;
        bool allowModelChanges = false;
        bool allowUserDefinedConversions = true;
        bool strictPointerConversions = false;
        ExpressionEvaluationMode expressionMode = ExpressionEvaluationMode::Complete;
        ExpressionEvalTrace *identifierTrace = nullptr;
    };
    using ClassInstance = ::ClassInstance;
    using PTemplateBindingFrame = ::PTemplateBindingFrame;

    explicit CppTypeResolver(const StatementModel &model, EvaluationContext *evaluation = nullptr,
                             const CppParsingOptions &options = {});
    CppTypeResolver(const StatementModel &model, EvaluationContext *evaluation,
                    const CppParsingOptions &options, const ParsedFileInfo *fileInfo);

    TypeInfo resolve(const TypeInfo &type, const TemplateBindings &bindings = {},
                     const PStatement &context = {}, EvaluationContext *evaluation = nullptr) const;
    ClassInstance resolveInstance(const TypeInfo &type, const TemplateBindings &bindings = {},
                                  const PStatement &context = {},
                                  EvaluationContext *evaluation = nullptr) const;
    ClassInstance resolveInContext(const TypeInfo &type, const PTemplateBindingFrame &bindings,
                                   const PStatement &context,
                                   EvaluationContext *evaluation = nullptr) const;
    PStatement findStatement(const QString &qualifiedName, const PStatement &context = {}) const;
    PStatement findElaboratedStatement(
            const QString &qualifiedName, ElaboratedTypeKind kind,
            const PStatement &context = {}) const;
    PStatement memberStatement(const TypeInfo &receiver, const QString &memberName,
                               EvaluationContext *evaluation = nullptr) const;
    PStatement memberStatement(const ClassInstance &receiver, const QString &memberName,
                               EvaluationContext *evaluation = nullptr) const;
    TypeInfo memberType(const TypeInfo &receiver, const QString &memberName,
                        EvaluationContext *evaluation = nullptr) const;
    TypeInfo invokeResult(const TypeInfo &receiver, const QString &memberName,
                          EvaluationContext *evaluation = nullptr) const;
    MemberEvalResult invokeResult(const ClassInstance &receiver, const QString &memberName,
                                  EvaluationContext *evaluation = nullptr) const;
    MemberEvalResult memberAccess(const TypeInfo &receiver, const QString &memberName,
                                  EvaluationContext *evaluation = nullptr) const;
    MemberEvalResult memberAccess(const ClassInstance &receiver, const QString &memberName,
                                  EvaluationContext *evaluation = nullptr) const;
    MemberEvalResult invokeMember(const TypeInfo &receiver, const QString &memberName,
                                  const QVector<TypeInfo> &arguments = {},
                                  EvaluationContext *evaluation = nullptr) const;
    MemberEvalResult invokeMember(const ClassInstance &receiver, const QString &memberName,
                                  const QVector<TypeInfo> &arguments = {},
                                  EvaluationContext *evaluation = nullptr) const;
    MemberEvalResult invokeMember(const ClassInstance &receiver, const QString &memberName,
                                  const QVector<TypeInfo> &arguments,
                                  const QVector<TemplateArgument> &explicitArguments,
                                  EvaluationContext *evaluation) const;
    ConstraintSatisfaction evaluateNoexceptExpression(
            const QString &expression, const PStatement &context = {},
            const PTemplateBindingFrame &bindings = {}, EvaluationContext *evaluation = nullptr) const;
    MemberEvalResult invokeNonMember(const QString &functionName, const PStatement &context,
                                     const QVector<TypeInfo> &arguments,
                                     EvaluationContext *evaluation = nullptr,
                                     const PTemplateBindingFrame &outerBindings = {}) const;
    TypeInfo invokeFunction(const PStatement &function, const QVector<TypeInfo> &arguments,
                            const QVector<TemplateArgument> &explicitArguments = {},
                            EvaluationContext *evaluation = nullptr,
                            ClassInstance *resultInstance = nullptr,
                            const PTemplateBindingFrame &outerBindings = {},
                            CallResolution *invocation = nullptr) const;
    QList<RankedFunctionCandidate> rankFunctionCandidates(
            const QList<PStatement> &candidates, const QVector<TypeInfo> &arguments,
            int minimumArgumentCount, EvaluationContext *evaluation = nullptr,
            const PTemplateBindingFrame &outerBindings = {}) const;
    QList<PStatement> membersOf(const PStatement &scope) const;
    QList<PStatement> resolveMembersOfClass(const PStatement &classStatement,
                                            const PStatement &accessScope) const;

private:
    friend class CppParser;
    friend class CppStatementBuilder;
    friend class TypeOperationRegistry;
    friend class TestCppTypeResolver;
    friend class TestCppParserStandardLibrary;

    struct MemberResolution {
        PStatement statement;
        ClassInstance owner;
        StatementAccessibility accessibility = StatementAccessibility::None;
    };
    enum class SpecializationMatch {
        Match,
        NoMatch,
        Unknown
    };
    enum class ArgumentConversion {
        NoMatch,
        Exact,
        Promotion,
        Conversion,
        UserDefined
    };
    struct MemberEntry {
        PStatement statement;
        StatementAccessibility accessibility;
    };
    using MemberEntryList = QList<MemberEntry>;
    void appendMembers(const PStatement &scope, bool inherited,
                       QSet<const AbstractStatement *> &visited, MemberEntryList &result) const;
    PStatement baseClass(const PStatement &scope, const QString &baseSpecifier,
                         StatementAccessibility &inheritance) const;
    StatementAccessibility applyInheritance(
            StatementAccessibility member, StatementAccessibility inheritance) const;
    bool bindParameterType(const TypeInfo &parameter, const TypeInfo &argument,
                           const QSet<QString> &templateParameters, TemplateBindings &bindings,
                           EvaluationContext &evaluation) const;
    void materializeTemplateArguments(TypeInfo &type, EvaluationContext &evaluation) const;
    void materializeTemplateArgumentPatterns(TypeInfo &type, EvaluationContext &evaluation) const;
    QList<PStatement> functionCandidates(const PStatement &function) const;
    void appendFunctionCandidates(const PStatement &scope, const QString &name,
                                  QSet<const AbstractStatement *> &seen,
                                  QList<PStatement> &result) const;
    TypeInfo invokeFunctionCandidates(
            const QList<PStatement> &functions, const QVector<TypeInfo> &arguments,
            const QVector<TemplateArgument> &explicitArguments,
            EvaluationContext *evaluation, ClassInstance *resultInstance,
            const PTemplateBindingFrame &outerBindings, CallResolution *invocation) const;
    PTemplateBindingFrame matchFunctionCandidate(
            const PStatement &function, const QVector<TypeInfo> &arguments,
            const QVector<TemplateArgument> &explicitArguments,
            EvaluationContext &evaluation, const PTemplateBindingFrame &outerBindings,
            int *matchScore, bool allowPartialArguments) const;
    QList<MemberResolution> memberCandidates(const ClassInstance &instance, const QString &name,
                                             QSet<QString> &visited,
                                             EvaluationContext &evaluation, bool forInvocation) const;
    MemberEvalResult resolveMember(const ClassInstance &receiver, const QString &memberName,
                                   bool call, const QVector<TypeInfo> &arguments,
                                   const QVector<TemplateArgument> &explicitArguments,
                                   EvaluationContext &evaluation) const;
    bool compatibleArgument(const TypeInfo &parameter, const TypeInfo &argument,
                            const PTemplateBindingFrame &bindings, const PStatement &context,
                            EvaluationContext &evaluation, TypeInfo &resolvedParameter) const;
    ArgumentConversion classifyArgumentConversion(
            const TypeInfo &parameter, const TypeInfo &argument,
            const PTemplateBindingFrame &bindings, const PStatement &context,
            EvaluationContext &evaluation, TypeInfo &resolvedParameter) const;
    TypeInfo resolveType(const TypeInfo &type, const PTemplateBindingFrame &bindings,
                         const PStatement &context, EvaluationContext &evaluation) const;
    TypeInfo resolveConditionalResultForDisplay(
            const TypeInfo &type, const PTemplateBindingFrame &bindings,
            const PStatement &context, EvaluationContext &evaluation) const;
    ClassInstance resolveTypeInstance(const TypeInfo &type, const PTemplateBindingFrame &bindings,
                                      const PStatement &context, EvaluationContext &evaluation) const;
    ClassInstance resolveSegments(const TypeInfo &reference, const QVector<TypeNameSegment> &segments,
                                  bool globallyQualified, const PTemplateBindingFrame &bindings,
                                  const PStatement &context, EvaluationContext &evaluation) const;
    bool parseTypeNameSegments(const QString &text, QVector<TypeNameSegment> &segments,
                               bool &globallyQualified, EvaluationContext &evaluation,
                               bool materializeArguments = true) const;
    TypeInfo parseTypeText(const QString &text, EvaluationContext &evaluation,
                           bool materializeArguments = true) const;
    TemplateArgument resolveArgument(const QString &text, TemplateParameterKind kind,
                                     const PTemplateBindingFrame &bindings,
                                     const PStatement &context, EvaluationContext &evaluation) const;
    QString resolveConstantExpression(const QString &text, const PTemplateBindingFrame &bindings,
                                      const PStatement &context, EvaluationContext &evaluation) const;
    ConstraintSatisfaction constraintsSatisfied(const PStatement &statement,
                                                const PTemplateBindingFrame &bindings,
                                                const PStatement &context,
                                                EvaluationContext &evaluation) const;
    ConstraintSatisfaction evaluateConstraint(const QString &text,
                                              const PTemplateBindingFrame &bindings,
                                              const PStatement &context,
                                              EvaluationContext &evaluation) const;
    ConstraintSatisfaction evaluateConstraintAtom(const QString &text,
                                                  const PTemplateBindingFrame &bindings,
                                                  const PStatement &context,
                                                  EvaluationContext &evaluation) const;
    QString evaluateConstantValue(const QString &text, const PTemplateBindingFrame &bindings,
                                  const PStatement &context, EvaluationContext &evaluation) const;
    EvalResult evaluateInvocation(const QVector<TemplateArgument> &arguments, int functionIndex,
                                  const PStatement &context, const PTemplateBindingFrame &bindings,
                                  EvaluationContext &evaluation) const;
    ConstraintSatisfaction evaluateNoexceptCall(
            const EvalResult &evaluated, EvaluationContext &evaluation) const;
    ConstraintSatisfaction evaluateInvocableR(
            const QVector<TemplateArgument> &arguments, const PStatement &context,
            const PTemplateBindingFrame &bindings, EvaluationContext &evaluation) const;
    ConstraintSatisfaction evaluateLogicalTrait(
            const QVector<TemplateArgument> &arguments, bool conjunction,
            const PStatement &context, const PTemplateBindingFrame &bindings,
            EvaluationContext &evaluation) const;
    ConstraintSatisfaction evaluateConstructibleExpression(
            const QString &expression, const PStatement &context,
            const PTemplateBindingFrame &bindings, EvaluationContext &evaluation) const;
    ConstraintSatisfaction evaluateConstructible(
            const TypeInfo &target, const QVector<TypeInfo> &arguments,
            const PStatement &context, const PTemplateBindingFrame &bindings,
            EvaluationContext &evaluation) const;

    struct TrivialityClassParts {
        QVector<std::pair<TypeInfo, bool>> bases;
        QVector<std::pair<TypeInfo, bool>> members;
        bool hasVirtualFunctions = false;
        bool hasVirtualBase = false;
    };
    bool isTrivialityScalarType(const TypeInfo &type, const PStatement &context) const;
    bool isTrivialitySelfType(const TypeInfo &paramType, const PStatement &clsDecl) const;
    PStatement trivialityClassDeclaration(const TypeInfo &type, const PStatement &context,
                                          const PTemplateBindingFrame &outerBindings,
                                          PTemplateBindingFrame &classBindings,
                                          EvaluationContext &evaluation,
                                          TypeInfo *resolvedType = nullptr) const;
    TypeInfo resolveTrivialityMemberParam(const TypeInfo &rawParam, const TypeInfo &selfType,
                                          const PStatement &clsDecl,
                                          const PTemplateBindingFrame &classBindings,
                                          EvaluationContext &evaluation) const;
    bool fillTrivialityClassParts(const PStatement &clsDecl, const PTemplateBindingFrame &classBindings,
                                  const PStatement &context, EvaluationContext &evaluation,
                                  TrivialityClassParts &parts,
                                  QSet<const AbstractStatement *> &baseVisited) const;
    bool isAbstractTrivialityClass(const PStatement &clsDecl, const PStatement &context,
                                   const PTemplateBindingFrame &classBindings,
                                   EvaluationContext &evaluation) const;
    bool isFinalType(const TypeInfo &type, const PStatement &context,
                     const PTemplateBindingFrame &bindings,
                     EvaluationContext &evaluation) const;
    ArgumentConversion parameterConversionForTriviality(
            const TypeInfo &parameter, const TypeInfo &argument,
            const PTemplateBindingFrame &bindings, const PStatement &context,
            EvaluationContext &evaluation) const;
    bool hasTrivialDestructorProperty(const TypeInfo &type, const PStatement &context,
                                      const PTemplateBindingFrame &bindings,
                                      QSet<const AbstractStatement *> &visited,
                                      EvaluationContext &evaluation) const;
    bool hasNonDeletedTrivialDestructor(const TypeInfo &type, const PStatement &context,
                                        const PTemplateBindingFrame &bindings,
                                        EvaluationContext &evaluation) const;
    bool hasTrivialCopyMoveCtorProperty(const TypeInfo &type, bool moveOperation,
                                        const PStatement &context,
                                        const PTemplateBindingFrame &bindings,
                                        QSet<const AbstractStatement *> &visited,
                                        EvaluationContext &evaluation) const;
    bool hasTrivialCopyMoveAssignProperty(const TypeInfo &type, bool moveOperation,
                                          const PStatement &context,
                                          const PTemplateBindingFrame &bindings,
                                          QSet<const AbstractStatement *> &visited,
                                          EvaluationContext &evaluation) const;
    bool hasNonDeletedTrivialDefaultCtor(const TypeInfo &type, bool asNonStaticMember,
                                         const PStatement &context,
                                         const PTemplateBindingFrame &bindings,
                                         QSet<const AbstractStatement *> &visited,
                                         EvaluationContext &evaluation) const;
    bool implicitAssignmentDeleted(const TypeInfo &type, bool moveOperation,
                                   const PStatement &context,
                                   const PTemplateBindingFrame &bindings,
                                   QSet<const AbstractStatement *> &visited,
                                   EvaluationContext &evaluation) const;
    bool typeNeedsUserConversionCall(const TypeInfo &from, const TypeInfo &parameter,
                                     const PStatement &context,
                                     const PTemplateBindingFrame &bindings,
                                     EvaluationContext &evaluation) const;
    bool isTriviallyCopyableType(const TypeInfo &type, const PStatement &context,
                                 const PTemplateBindingFrame &bindings,
                                 EvaluationContext &evaluation) const;
    bool isTriviallyConstructibleType(const TypeInfo &target, const QVector<TypeInfo> &arguments,
                                      const PStatement &context,
                                      const PTemplateBindingFrame &bindings,
                                      EvaluationContext &evaluation) const;
    bool isAssignableType(const TypeInfo &to, const TypeInfo &from,
                         const PStatement &context,
                         const PTemplateBindingFrame &bindings,
                         EvaluationContext &evaluation) const;
    bool isTriviallyAssignableType(const TypeInfo &to, const TypeInfo &from,
                                   const PStatement &context,
                                   const PTemplateBindingFrame &bindings,
                                   EvaluationContext &evaluation) const;
    bool isTriviallyDestructibleType(const TypeInfo &type, const PStatement &context,
                                     const PTemplateBindingFrame &bindings,
                                     EvaluationContext &evaluation) const;
    TypeInfo traitMemberType(const ClassInstance &instance, const QString &memberName,
                             EvaluationContext &evaluation) const;
    const TemplateArgument *findBinding(const PTemplateBindingFrame &bindings,
                                        const QString &name) const;
    const QVector<TemplateArgument> *findParameterPack(const PTemplateBindingFrame &bindings,
                                                       const QString &name) const;
    ClassInstance classInstanceFromResolvedType(const TypeInfo &type,
                                                const PTemplateBindingFrame &bindings,
                                                const PStatement &context,
                                                EvaluationContext &evaluation) const;
    ClassInstance selectSpecialization(const ClassInstance &primary,
                                       EvaluationContext &evaluation) const;
    SpecializationMatch matchSpecialization(const PStatement &specialization,
                                            const QVector<TemplateArgument> &arguments,
                                            const PStatement &context,
                                            TemplateBindings &bindings,
                                            QHash<QString, QVector<TemplateArgument>> &packs,
                                            EvaluationContext &evaluation) const;
    SpecializationMatch matchType(const TypeInfo &pattern, const TypeInfo &actual,
                                  const QSet<QString> &parameters, TemplateBindings &bindings,
                                  QHash<QString, QVector<TemplateArgument>> &packs,
                                  const PStatement &context, EvaluationContext &evaluation) const;
    SpecializationMatch matchArgument(const TemplateArgument &pattern,
                                      const TemplateArgument &actual,
                                      const QSet<QString> &parameters, TemplateBindings &bindings,
                                      QHash<QString, QVector<TemplateArgument>> &packs,
                                      const PStatement &context, EvaluationContext &evaluation) const;
    TypeInfo expandTypePattern(const TypeInfo &type, const PStatement &context,
                               QSet<const AbstractStatement *> &visited,
                               EvaluationContext &evaluation) const;
    TypeInfo substituteTypePattern(const TypeInfo &pattern, const TemplateBindings &bindings,
                                   const QHash<QString, QVector<TemplateArgument>> &packs,
                                   EvaluationContext &evaluation) const;
    MemberResolution findMember(const ClassInstance &instance, const QString &name,
                                EvaluationContext &evaluation) const;
    MemberResolution findMember(const ClassInstance &instance, const QString &name,
                                QSet<QString> &visited, EvaluationContext &evaluation) const;
    MemberResolution findMemberForInvocation(const ClassInstance &instance, const QString &name,
                                             EvaluationContext &evaluation) const;
    void applyReference(TypeInfo &target, const TypeInfo &reference) const;
    PStatement findDeclaration(const QString &qualifiedName, const PStatement &context,
                               bool typesOnly = false,
                               ElaboratedTypeKind elaboratedKind = ElaboratedTypeKind::None) const;
    PStatement findDeclarationWithoutUsing(const QString &qualifiedName,
                                           const PStatement &context, bool typesOnly) const;
    PStatement findDeclarationImpl(const QString &qualifiedName, const PStatement &context,
                                   bool typesOnly, bool includeUsingDirectives,
                                   ElaboratedTypeKind elaboratedKind) const;
    PStatement findInUsingDirectives(const QSet<QString> &usingList,
                                     const PStatement &context, const QStringList &parts,
                                     bool typesOnly) const;
    PStatement findInNamespaceScope(
            const PStatement &scope, const QStringList &parts, bool &firstPartFound,
            bool typesOnly, ElaboratedTypeKind elaboratedKind = ElaboratedTypeKind::None) const;
    PStatement findDeclarationRemainder(const PStatement &statement,
                                        const QStringList &parts, bool typesOnly) const;
    PStatement findMemberDeclaration(const PStatement &scope, const QString &name,
                                     bool typesOnly = false) const;
    PTemplateBindingFrame declarationBindings(const PStatement &declaration,
                                              const TypeInfo &instance,
                                              const PTemplateBindingFrame &outerBindings,
                                              EvaluationContext &evaluation) const;

    bool supportsConstantTrait(const QString &traitName) const;
    bool supportsTypeTrait(const QString &traitName) const;

    const StatementModel &mModel;
    EvaluationContext *mEvaluation;
    CppParsingOptions mOptions;
    const ParsedFileInfo *mFileInfo;
};

#endif // CPPTYPERESOLVER_H
