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
#include "cppdeclarationparser.h"
#include <qt_utils/stringviewhashmap.h>

#include <algorithm>
#include <cstring>
#include <QDebug>
#include <QElapsedTimer>
#include <QVarLengthArray>
#include <qsynedit/cppidentifier.h>
#include "cppsyntaxparser.h"

#ifdef REDPANDA_PARSER_DECLARATION_PROFILE
#include <QDebug>
#include <QElapsedTimer>
#endif

namespace {
#ifdef REDPANDA_PARSER_DECLARATION_PROFILE
struct DeclarationProfile {
    bool enabled = qEnvironmentVariableIsSet("REDPANDA_PARSER_PROFILE");
    qint64 simpleMs = 0;
    qint64 specifiersMs = 0;
    qint64 declaratorMs = 0;
    qint64 parameterMs = 0;
    qint64 constructorCheckMs = 0;
    qint64 typeNameMs = 0;
    qint64 templateArgumentsMs = 0;
    qint64 templateTextMs = 0;
    qint64 simpleSelfNs = 0;
    qint64 specifiersSelfNs = 0;
    qint64 declaratorSelfNs = 0;
    qint64 parameterSelfNs = 0;
    qint64 constructorCheckSelfNs = 0;
    qint64 typeNameSelfNs = 0;
    qint64 templateArgumentsSelfNs = 0;
    qint64 templateTextSelfNs = 0;
    qint64 constructorCheckCalls = 0;
    qint64 templateTextCalls = 0;
    qint64 templateTextTokens = 0;
    qint64 simpleCalls = 0;
    qint64 simpleFailures = 0;
    qint64 failedTemplateTextTokens = 0;
    ~DeclarationProfile()
    {
        if (!enabled)
            return;
        qWarning() << "DECLARATION_PROFILE" << simpleMs / 1000000.0
                   << specifiersMs / 1000000.0 << declaratorMs / 1000000.0
                   << parameterMs / 1000000.0
                   << "constructorCheck" << constructorCheckMs / 1000000.0
                   << "typeName" << typeNameMs / 1000000.0
                   << "templateArguments" << templateArgumentsMs / 1000000.0
                   << "templateText" << templateTextMs / 1000000.0
                   << "calls" << templateTextCalls << "tokens" << templateTextTokens
                   << "simpleCalls" << simpleCalls << "simpleFailures" << simpleFailures
                   << "failedTemplateTokens" << failedTemplateTextTokens;
        qWarning() << "DECLARATION_SELF"
                   << "simple" << simpleSelfNs / 1000000.0
                   << "specifiers" << specifiersSelfNs / 1000000.0
                   << "declarator" << declaratorSelfNs / 1000000.0
                   << "parameter" << parameterSelfNs / 1000000.0
                   << "constructorCheck" << constructorCheckSelfNs / 1000000.0
                   << "constructorCheckCalls" << constructorCheckCalls
                   << "typeName" << typeNameSelfNs / 1000000.0
                   << "templateArguments" << templateArgumentsSelfNs / 1000000.0
                   << "templateText" << templateTextSelfNs / 1000000.0;
    };
};

DeclarationProfile declarationProfile;

struct DeclarationProfileScope;
QVector<DeclarationProfileScope *> declarationProfileScopeStack;

struct DeclarationProfileScope {
    DeclarationProfileScope(qint64 &target, qint64 &selfTarget)
        : target(target), selfTarget(selfTarget),
          parent(declarationProfileScopeStack.isEmpty()
                         ? nullptr : declarationProfileScopeStack.last()) {
        if (declarationProfile.enabled) {
            declarationProfileScopeStack.append(this);
            timer.start();
        }
    }
    ~DeclarationProfileScope() {
        if (declarationProfile.enabled) {
            qint64 elapsed = timer.nsecsElapsed();
            target += elapsed;
            selfTarget += elapsed - childNs;
            if (parent)
                parent->childNs += elapsed;
            if (declarationProfileScopeStack.last() != this) {
                qWarning() << "DECLARATION_SCOPE_MISMATCH" << &target;
            } else {
                declarationProfileScopeStack.removeLast();
            }
        }
    }
    qint64 &target;
    qint64 &selfTarget;
    DeclarationProfileScope *parent;
    qint64 childNs = 0;
    QElapsedTimer timer;
};
#else
struct DeclarationProfileDisabled {
    qint64 simpleMs = 0;
    qint64 specifiersMs = 0;
    qint64 declaratorMs = 0;
    qint64 parameterMs = 0;
    qint64 constructorCheckMs = 0;
    qint64 typeNameMs = 0;
    qint64 templateArgumentsMs = 0;
    qint64 templateTextMs = 0;
    qint64 simpleSelfNs = 0;
    qint64 specifiersSelfNs = 0;
    qint64 declaratorSelfNs = 0;
    qint64 parameterSelfNs = 0;
    qint64 constructorCheckSelfNs = 0;
    qint64 typeNameSelfNs = 0;
    qint64 templateArgumentsSelfNs = 0;
    qint64 templateTextSelfNs = 0;
};

DeclarationProfileDisabled declarationProfile;

struct DeclarationProfileScope {
    DeclarationProfileScope(qint64 &, qint64 &) {}
};
#endif

void appendTokenImpl(QString &target, QStringView text)
{
    if (!target.isEmpty() && !text.isEmpty()
            && isCppIdPartChar(target.back())
            && isCppIdPartChar(text.front()))
        target += QLatin1Char(' ');
    target.append(text);
}

void appendToken(QString &target, const QString &text)
{
    appendTokenImpl(target, QStringView(text));
}

void appendToken(QString &target, QStringView text)
{
    appendTokenImpl(target, text);
}

void appendTypeDerivation(TypeInfo &type, const DeclaratorInfo &declarator)
{
    type.derivations += declarator.derivations;
}

struct Latin1Keywords {
    QVector<QLatin1String> items;

    bool contains(QStringView text) const
    {
        int lo = 0, hi = items.size();
        while (lo < hi) {
            const int mid = lo + (hi - lo) / 2;
            const QLatin1String kw = items.at(mid);
            const int cmp = compareTokenText(text, kw);
            if (cmp == 0)
                return true;
            if (cmp < 0)
                hi = mid;
            else
                lo = mid + 1;
        }
        return false;
    }
};

Latin1Keywords makeKeywords(std::initializer_list<const char *> init)
{
    QVector<QLatin1String> v;
    v.reserve(static_cast<int>(init.size()));
    for (const char *s : init)
        v.append(QLatin1String(s));
    std::sort(v.begin(), v.end(), [](QLatin1String a, QLatin1String b) {
        return std::strcmp(a.latin1(), b.latin1()) < 0;
    });
    return Latin1Keywords{std::move(v)};
}

bool isClangTypeBuiltin(QStringView text)
{
    static const Latin1Keywords names = makeKeywords({
        "__add_lvalue_reference", "__add_rvalue_reference", "__add_pointer",
        "__remove_extent", "__remove_reference_t", "__remove_cv", "__remove_cv_t"
    });
    return names.contains(text);
}

bool isTypeBuiltin(QStringView text, CppCompilerType compilerType)
{
    static const Latin1Keywords gccNames = makeKeywords({
        "__add_lvalue_reference", "__add_rvalue_reference", "__add_pointer",
        "__decay", "__remove_all_extents", "__remove_cv", "__remove_cvref", "__remove_extent",
        "__remove_pointer", "__remove_reference"
    });
    if (isClangTypeBuiltin(text))
        return true;
    return compilerType == CppCompilerType::GCC && gccNames.contains(text);
}

bool supportsDeclarationName(CppCompilerType compilerType, QStringView text,
                             const Latin1Keywords &standard, const Latin1Keywords &gcc,
                             const Latin1Keywords &clang)
{
    if (standard.contains(text))
        return true;
    return compilerType == CppCompilerType::GCC ? gcc.contains(text) : clang.contains(text);
}

bool isNonDeclarationStartCppKeyword(CppKeyword kw)
{
    switch (kw) {
    case CppKeyword::PragmaKeyword:
    case CppKeyword::GnuAttribute:
    case CppKeyword::GnuAttributeAlt:
    case CppKeyword::GnuAsm:
    case CppKeyword::Alignas:
    case CppKeyword::Alignof:
    case CppKeyword::And:
    case CppKeyword::AndEq:
    case CppKeyword::Asm:
    case CppKeyword::AtomicCancel:
    case CppKeyword::AtomicCommit:
    case CppKeyword::AtomicNoexcept:
    case CppKeyword::Bitand:
    case CppKeyword::Bitor:
    case CppKeyword::Break:
    case CppKeyword::Case:
    case CppKeyword::Catch:
    case CppKeyword::Compl:
    case CppKeyword::Concept:
    case CppKeyword::ConstCast:
    case CppKeyword::Continue:
    case CppKeyword::CoAwait:
    case CppKeyword::CoReturn:
    case CppKeyword::CoYield:
    case CppKeyword::Default:
    case CppKeyword::Delete:
    case CppKeyword::Do:
    case CppKeyword::DynamicCast:
    case CppKeyword::Else:
    case CppKeyword::False:
    case CppKeyword::For:
    case CppKeyword::Goto:
    case CppKeyword::If:
    case CppKeyword::New:
    case CppKeyword::Noexcept:
    case CppKeyword::Not:
    case CppKeyword::NotEq:
    case CppKeyword::Nullptr:
    case CppKeyword::Or:
    case CppKeyword::OrEq:
    case CppKeyword::Private:
    case CppKeyword::Protected:
    case CppKeyword::Public:
    case CppKeyword::Reflexpr:
    case CppKeyword::ReinterpretCast:
    case CppKeyword::Requires:
    case CppKeyword::Return:
    case CppKeyword::Sizeof:
    case CppKeyword::StaticAssert:
    case CppKeyword::StaticCast:
    case CppKeyword::Switch:
    case CppKeyword::This:
    case CppKeyword::Throw:
    case CppKeyword::True:
    case CppKeyword::Try:
    case CppKeyword::Typeid:
    case CppKeyword::While:
    case CppKeyword::Xor:
    case CppKeyword::XorEq:
        return true;
    default:
        return false;
    }
}

}

CppDeclarationParser::CppDeclarationParser(
        TokenCursor &cursor, const CppParsingOptions &options,
        SyntheticNameGenerator syntheticNameGenerator,
        QStringViewHashMap<QString> *stringPool)
    : mCursor(cursor), mSyntheticNameGenerator(std::move(syntheticNameGenerator)), mOptions(options),
      mStringPool(stringPool)
{
    if (!mSyntheticNameGenerator) {
        mSyntheticNameGenerator = [this] {
            return QString("__RED_PANDA_IDE__%1").arg(++mSyntheticId);
        };
    }
}

void CppDeclarationParser::appendTemplateParameters(const QVector<TemplateParameterInfo> &parameters)
{
    for (const TemplateParameterInfo &parameter : parameters) {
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
        mTemplateParameters.append({parameter.name, prefix + QString::number(mTemplateParameters.count())});
    }
}

void CppDeclarationParser::restoreTemplateParameters(int checkpoint)
{
    Q_ASSERT(checkpoint >= 0 && checkpoint <= mTemplateParameters.count());
    if (checkpoint < 0 || checkpoint > mTemplateParameters.count())
        return;
    mTemplateParameters.remove(checkpoint, mTemplateParameters.count() - checkpoint);
}

QString CppDeclarationParser::normalizedTemplateParameter(QStringView name) const
{
    for (int i = mTemplateParameters.count() - 1; i >= 0; --i) {
        if (mTemplateParameters[i].original == name)
            return mTemplateParameters[i].encoded;
    }
    return QString();
}

bool CppDeclarationParser::parseDeclaration(DeclarationInfo &result)
{
    result = DeclarationInfo();
    if (!parseTemplatePrefix(result))
        return false;
    return parseSimpleDeclaration(result);
}

bool CppDeclarationParser::parseSimpleDeclaration(DeclarationInfo &result)
{
    DeclarationProfileScope profileScope(declarationProfile.simpleMs,
                                         declarationProfile.simpleSelfNs);
#ifdef REDPANDA_PARSER_DECLARATION_PROFILE
    ++declarationProfile.simpleCalls;
    qint64 templateTextTokensAtStart = declarationProfile.templateTextTokens;
#endif
    int checkpoint = templateParameterCheckpoint();
    appendTemplateParameters(result.templateParameters);
    struct TemplateParameterScope {
        CppDeclarationParser *parser;
        int checkpoint;
        ~TemplateParameterScope() { parser->restoreTemplateParameters(checkpoint); }
    } templateParameterScope{this, checkpoint};
    TokenCursor::Checkpoint start = mCursor.checkpoint();
    if (isNonDeclarationStartCppKeyword(mCursor.current().keyword)) {
#ifdef REDPANDA_PARSER_DECLARATION_PROFILE
        ++declarationProfile.simpleFailures;
#endif
        return false;
    }
    auto outOfClassConstructor = [this] {
        if (mCursor.peek(-1).text != QLatin1String("::"))
            return false;
        if (mCursor.peek(-2).text != QLatin1String(">"))
            return mCursor.peek(-2).text == mCursor.currentText();
        int open = mCursor.peek(-2).matchingBracketIndex;
        if (open < 0)
            return false;
        TokenCursor::Checkpoint current = mCursor.checkpoint();
        TokenCursor::Checkpoint opening = current;
        opening.index = open;
        mCursor.restore(opening);
        QString className = mCursor.peek(-1).text.toString();
        mCursor.restore(current);
        return className == mCursor.currentText();
    };
    bool deductionGuide = mCursor.peek().text == QLatin1String("(")
            && mCursor.peek().matchingBracketIndex > mCursor.index()
            && mCursor.peek(mCursor.peek().matchingBracketIndex - mCursor.index() + 1).text == QLatin1String("->");
    bool withoutSpecifiers = tokenTextEquals(mCursor.currentText(), QLatin1String("~"))
            || tokenTextEquals(mCursor.currentText(), QLatin1String("operator"))
            || (mCursor.current().kind == CppTokenizer::TokenKind::Identifier
                && !tokenTextEquals(mCursor.currentText(), QLatin1String("explicit"))
                && !tokenTextEquals(mCursor.currentText(), QLatin1String("decltype"))
                && !isBuiltinType(mCursor.currentText())
                && !isTypeBuiltin(mCursor.currentText(), mOptions.compilerType)
                && mCursor.peek().text == QLatin1String("(")
                && (deductionGuide || (!mClassName.isEmpty()
                     && mCursor.currentText() == mClassName)
                    || outOfClassConstructor()));
    if (!withoutSpecifiers && !parseDeclSpecifierSeq(result.specifiers, true)) {
#ifdef REDPANDA_PARSER_DECLARATION_PROFILE
        ++declarationProfile.simpleFailures;
        declarationProfile.failedTemplateTextTokens +=
                declarationProfile.templateTextTokens - templateTextTokensAtStart;
#endif
        mCursor.restore(start);
        return false;
    }
    if (atStructuredBindingList())
        return parseStructuredBinding(result);

    if (!parseInitDeclaratorList(result)) {
#ifdef REDPANDA_PARSER_DECLARATION_PROFILE
        ++declarationProfile.simpleFailures;
        declarationProfile.failedTemplateTextTokens +=
                declarationProfile.templateTextTokens - templateTextTokensAtStart;
#endif
        mCursor.restore(start);
        result = DeclarationInfo();
        return false;
    }
    mCursor.consume(";");
    if (result.templateKind == TemplateDeclarationKind::Primary) {
        for (const DeclaratorInfo &declarator : result.declarators) {
            if (declarator.name.contains('<') && declarator.name.endsWith('>')) {
                result.templateKind = TemplateDeclarationKind::PartialSpecialization;
                break;
            }
        }
    }
    return true;
}

bool CppDeclarationParser::parseInitDeclaratorList(DeclarationInfo &result)
{
    int initialDeclaratorCount = result.declarators.count();
    while (!mCursor.atEnd()) {
        DeclaratorInfo declarator;
        if (!parseDeclarator(declarator))
            return false;
        result.declarators.append(declarator);

        if (mCursor.consume("=")) {
            bool function = !declarator.derivations.isEmpty()
                    && declarator.derivations.first().kind == TypeDerivationKind::Function;
            bool explicitDefinition = false;
            if (function && mCursor.consume("default")) {
                result.declarators.last().definitionKind = DeclaratorDefinitionKind::Defaulted;
                explicitDefinition = true;
            } else if (function && mCursor.consume("delete")) {
                result.declarators.last().definitionKind = DeclaratorDefinitionKind::Deleted;
                explicitDefinition = true;
            } else if (function && mCursor.currentText() == QLatin1String("0")) {
                TokenCursor::Checkpoint next = mCursor.checkpoint();
                mCursor.advance();
                if (tokenTextEquals(mCursor.currentText(), QLatin1String(";"))
                        || tokenTextEquals(mCursor.currentText(), QLatin1String(","))) {
                    result.declarators.last().pureVirtual = true;
                    explicitDefinition = true;
                } else {
                    mCursor.restore(next);
                }
            }
            if (!explicitDefinition) {
                result.declarators.last().initializerPosition = mCursor.current().position;
                bool constantVariable = (result.templateKind != TemplateDeclarationKind::None
                                         || result.specifiers.properties.testFlag(DeclSpecifierProperty::Static))
                        && (result.specifiers.properties.testFlag(DeclSpecifierProperty::Constexpr)
                            || result.specifiers.type.qualifiers.testFlag(TypeQualifier::Const));
                int initializerStartIndex = mCursor.index();
                if (result.specifiers.type.qualifiedName == QLatin1String("auto") || constantVariable) {
                    result.declarators.last().initializerText = readUntilDelimiter(
                                {",", ";"}, &result.declarators.last());
                    result.declarators.last().initializerTokens = {
                        initializerStartIndex, mCursor.index()};
                } else {
                    skipExpression({",", ";"}, &result.declarators.last());
                    result.declarators.last().initializerTokens = {
                        initializerStartIndex, mCursor.index()};
                }
            }
        }
        if (!mCursor.atEnd() && tokenTextEquals(mCursor.currentText(), QLatin1String("{"))) {
            bool function = !declarator.derivations.isEmpty()
                    && declarator.derivations.first().kind == TypeDerivationKind::Function;
            if (!function) {
                result.declarators.last().initializerPosition = mCursor.current().position;
                int initializerStartIndex = mCursor.index();
                skipBalancedToken();
                result.declarators.last().initializerTokens = {
                    initializerStartIndex, mCursor.index()};
            }
        }
        if (!mCursor.atEnd() && tokenTextEquals(mCursor.currentText(), QLatin1String("("))) {
            bool function = !declarator.derivations.isEmpty()
                    && declarator.derivations.first().kind == TypeDerivationKind::Function;
            if (!function) {
                int initializerStartIndex = mCursor.index();
                skipBalancedToken();
                result.declarators.last().initializerTokens = {
                    initializerStartIndex, mCursor.index()};
            }
        }
        if (mCursor.consume(":")) {
            bool function = !declarator.derivations.isEmpty()
                    && declarator.derivations.first().kind == TypeDerivationKind::Function;
            if (function)
                skipExpression({"{"}, nullptr);
            else
                skipExpression({",", ";"}, nullptr);
        }
        if (mCursor.consume(","))
            continue;
        break;
    }
    return result.declarators.count() > initialDeclaratorCount;
}

bool CppDeclarationParser::atStructuredBindingList() const
{
    if (tokenTextEquals(mCursor.currentText(), QLatin1String("[")))
        return true;
    return (tokenTextEquals(mCursor.currentText(), QLatin1String("&"))
            || tokenTextEquals(mCursor.currentText(), QLatin1String("&&")))
            && mCursor.peek(1).text == QLatin1String("[");
}

bool CppDeclarationParser::parseStructuredBinding(DeclarationInfo &result)
{
    TokenCursor::Checkpoint start = mCursor.checkpoint();
    QVector<TypeDerivation> prefix;
    if (mCursor.consume("&")) {
        prefix.append(TypeDerivation::lvalueReference());
    } else if (mCursor.consume("&&")) {
        prefix.append(TypeDerivation::rvalueReference());
    }
    if (!mCursor.consume("[")) {
        mCursor.restore(start);
        return false;
    }
    result.structuredBinding = true;
    while (!mCursor.atEnd() && !tokenTextEquals(mCursor.currentText(), QLatin1String("]"))) {
        if (mCursor.current().kind != CppTokenizer::TokenKind::Identifier) {
            mCursor.restore(start);
            return false;
        }
        DeclaratorInfo declarator;
        declarator.name = internText(mCursor.currentText());
        declarator.position = mCursor.current().position;
        declarator.derivations = prefix;
        declarator.structuredBindingIndex = result.declarators.count();
        result.declarators.append(declarator);
        mCursor.advance();
        if (mCursor.consume(","))
            continue;
        if (!tokenTextEquals(mCursor.currentText(), QLatin1String("]"))) {
            mCursor.restore(start);
            return false;
        }
    }
    if (!mCursor.consume("]")) {
        mCursor.restore(start);
        return false;
    }
    if (mCursor.consume("=")) {
        SourcePosition initializerPosition = mCursor.current().position;
        TokenCursor::Checkpoint initializerStart = mCursor.checkpoint();
        QString initializer = readUntilDelimiter({";"}, nullptr);
        TokenRange initializerTokens{initializerStart.index, mCursor.index()};
        for (DeclaratorInfo &declarator : result.declarators) {
            declarator.initializerText = initializer;
            declarator.initializerTokens = initializerTokens;
            declarator.initializerPosition = initializerPosition;
        }
    }
    mCursor.consume(";");
    return !result.declarators.isEmpty();
}

bool CppDeclarationParser::parseTemplatePrefix(DeclarationInfo &result)
{
    TokenCursor::Checkpoint start = mCursor.checkpoint();
    mCursor.consume("export");
    while (mCursor.consume("template")) {
        if (!mCursor.consume("<")) {
            mCursor.restore(start);
            return false;
        }
        result.templateKind = TemplateDeclarationKind::Primary;
        if (mCursor.consume(">")) {
            result.templateKind = TemplateDeclarationKind::ExplicitSpecialization;
        } else {
            while (!mCursor.atEnd()) {
                TemplateParameterInfo parameter;
                if (mCursor.consume("template")) {
                    parameter.kind = TemplateParameterKind::TemplateTemplate;
                    if (tokenTextEquals(mCursor.currentText(), QLatin1String("<")))
                        readBalancedToken("<", ">", false);
                    if (!mCursor.consume("class"))
                        mCursor.consume("typename");
                } else if (mCursor.consume("class") || mCursor.consume("typename")) {
                    parameter.kind = TemplateParameterKind::Type;
                } else {
                    parameter.kind = TemplateParameterKind::NonType;
                    DeclSpecifierInfo specifiers;
                    if (!parseDeclSpecifierSeq(specifiers)) {
                        mCursor.restore(start);
                        return false;
                    }
                    if (mCursor.consume("..."))
                        parameter.parameterPack = true;
                    DeclaratorInfo declarator;
                    if (!parseDeclarator(declarator)) {
                        mCursor.restore(start);
                        return false;
                    }
                    parameter.name = declarator.name;
                    parameter.type = std::make_shared<TypeInfo>(specifiers.type);
                    appendTypeDerivation(*parameter.type, declarator);
                }
                if (mCursor.consume("..."))
                    parameter.parameterPack = true;
                if (parameter.name.isEmpty() && !mCursor.atEnd()
                        && mCursor.current().kind == CppTokenizer::TokenKind::Identifier) {
                    parameter.name = internText(mCursor.currentText());
                    mCursor.advance();
                }
                if (mCursor.consume("=")) {
                    TokenCursor::Checkpoint defaultStart = mCursor.checkpoint();
                    skipTemplateDefaultArgument(parameter.kind == TemplateParameterKind::NonType);
                    parameter.defaultArgumentText = readConsumedText(defaultStart);
                }
                result.templateParameters.append(parameter);

                if (mCursor.consume(","))
                    continue;
                if (tokenTextEquals(mCursor.currentText(), QLatin1String(">")) || tokenTextEquals(mCursor.currentText(), QLatin1String(">>"))) {
                    mCursor.consumeGreater();
                    break;
                }
                mCursor.restore(start);
                return false;
            }
        }
        if (mCursor.consume("requires")) {
            TokenCursor::Checkpoint requiresStart = mCursor.checkpoint();
            skipTemplateRequiresClause();
            if (mOptions.supportsCppStandard(CppVersion::Cpp20))
                result.templateRequiresClause = readConsumedText(requiresStart);
        }
    }
    return true;
}

void CppDeclarationParser::setCurrentClassName(const QString &className)
{
    mClassName = className.section("::", -1);
    int templateStart = mClassName.indexOf('<');
    if (templateStart >= 0)
        mClassName.truncate(templateStart);
}

bool CppDeclarationParser::skipTemplateArguments()
{
    if (mCursor.atEnd() || !tokenTextEquals(mCursor.currentText(), QLatin1String("<")))
        return false;
    int level = 0;
    while (!mCursor.atEnd()) {
        const QStringView text = mCursor.currentText();
        if (mCursor.current().kind == CppTokenizer::TokenKind::FileBoundary || text == QLatin1String(";"))
            return false;
        // A non-negative matchingBracketIndex before the current index marks a closing
        // token such as ')', ']' or '}'. Opening tokens such as '(' use the branch below.
        if (mCursor.current().matchingBracketIndex >= 0
                && mCursor.current().matchingBracketIndex < mCursor.index()) {
            return false;
        }
        if (mCursor.current().matchingBracketIndex > mCursor.index()) {
            skipBalancedToken();
            continue;
        }
        if (mCursor.current().kind == CppTokenizer::TokenKind::Operator) {
            if (text == QLatin1String("<")) {
                ++level;
                mCursor.advance();
                continue;
            }
            if (text == QLatin1String(">") || text == QLatin1String(">>")) {
                mCursor.consumeGreater();
                if (--level == 0)
                    return true;
                continue;
            }
        }
        mCursor.advance();
    }
    return false;
}

bool CppDeclarationParser::isConstructorDeclaration()
{
    DeclarationProfileScope profileScope(declarationProfile.constructorCheckMs,
                                         declarationProfile.constructorCheckSelfNs);
#ifdef REDPANDA_PARSER_DECLARATION_PROFILE
    ++declarationProfile.constructorCheckCalls;
#endif
    TokenCursor::Checkpoint checkpoint = mCursor.checkpoint();
    QStringView previousPart;
    QStringView lastPart;
    int partCount = 0;
    bool hasOperator = false;
    mCursor.consume("::");
    while (tokenTextEquals(mCursor.currentText(), QLatin1String("~"))
           || mCursor.current().kind == CppTokenizer::TokenKind::Identifier) {
        mCursor.consume("~");
        if (mCursor.current().kind != CppTokenizer::TokenKind::Identifier) {
            mCursor.restore(checkpoint);
            return false;
        }
        if (tokenTextEquals(mCursor.currentText(), QLatin1String("operator")))
            hasOperator = true;
        previousPart = lastPart;
        lastPart = mCursor.currentText();
        ++partCount;
        mCursor.advance();
        if (tokenTextEquals(mCursor.currentText(), QLatin1String("<")) && !skipTemplateArguments()) {
            mCursor.restore(checkpoint);
            return false;
        }
        if (!mCursor.consume("::"))
            break;
    }
    if (hasOperator) {
        mCursor.restore(checkpoint);
        return true;
    }
    if (!tokenTextEquals(mCursor.currentText(), QLatin1String("("))) {
        mCursor.restore(checkpoint);
        return false;
    }
    mCursor.restore(checkpoint);
    if (partCount == 0)
        return false;
    if (!mClassName.isEmpty())
        return lastPart == mClassName;
    return partCount >= 2 && lastPart == previousPart;
}

namespace {

bool isBuiltinCppKeyword(CppKeyword kw)
{
    switch (kw) {
    case CppKeyword::Auto: case CppKeyword::Void: case CppKeyword::Bool:
    case CppKeyword::Char: case CppKeyword::WcharT: case CppKeyword::Char8T:
    case CppKeyword::Char16T: case CppKeyword::Char32T: case CppKeyword::Short:
    case CppKeyword::Int: case CppKeyword::Long: case CppKeyword::Signed:
    case CppKeyword::Unsigned: case CppKeyword::Float: case CppKeyword::Double:
    case CppKeyword::ComplexExt: case CppKeyword::GnuComplexAlt:
    case CppKeyword::GnuInt128: case CppKeyword::GnuFloat128:
        return true;
    default:
        return false;
    }
}

bool isTypeSpecifierCppKeyword(CppKeyword kw)
{
    switch (kw) {
    case CppKeyword::Struct: case CppKeyword::Class: case CppKeyword::Union:
    case CppKeyword::Enum: case CppKeyword::Decltype: case CppKeyword::Typename:
    case CppKeyword::GnuTypeof: case CppKeyword::GnuTypeofAlt:
        return true;
    default:
        return false;
    }
}

} // namespace

bool CppDeclarationParser::parseDeclSpecifierSeq(DeclSpecifierInfo &result, bool allowConstructor)
{
    DeclarationProfileScope profileScope(declarationProfile.specifiersMs,
                                         declarationProfile.specifiersSelfNs);
    TokenCursor::Checkpoint start = mCursor.checkpoint();
    result = DeclSpecifierInfo();
    bool hasType = false;
    bool constructor = false;
    while (!mCursor.atEnd()) {
        constructor = allowConstructor && !hasType
                && !result.properties.testFlag(DeclSpecifierProperty::Typedef)
                && isConstructorDeclaration();
        if (constructor)
            break;
        const QStringView text = mCursor.currentText();
        DeclSpecifierProperty property = DeclSpecifierProperty::None;
        switch (mCursor.current().keyword) {
        case CppKeyword::Static: property = DeclSpecifierProperty::Static; break;
        case CppKeyword::Extern: property = DeclSpecifierProperty::Extern; break;
        case CppKeyword::Register: property = DeclSpecifierProperty::Register; break;
        case CppKeyword::ThreadLocal: property = DeclSpecifierProperty::ThreadLocal; break;
        case CppKeyword::Mutable: property = DeclSpecifierProperty::Mutable; break;
        case CppKeyword::Inline:
        case CppKeyword::GnuInline:
        case CppKeyword::GnuInlineAlt:
            property = DeclSpecifierProperty::Inline; break;
        case CppKeyword::ForceInlineMs:
            if (mOptions.compilerType == CppCompilerType::Clang)
                property = DeclSpecifierProperty::Inline;
            break;
        case CppKeyword::Virtual: property = DeclSpecifierProperty::Virtual; break;
        case CppKeyword::Friend: property = DeclSpecifierProperty::Friend; break;
        case CppKeyword::Constexpr: property = DeclSpecifierProperty::Constexpr; break;
        case CppKeyword::Consteval: property = DeclSpecifierProperty::Consteval; break;
        case CppKeyword::Constinit: property = DeclSpecifierProperty::Constinit; break;
        case CppKeyword::Explicit: property = DeclSpecifierProperty::Explicit; break;
        case CppKeyword::Typedef: property = DeclSpecifierProperty::Typedef; break;
        default: break;
        }
        if (property != DeclSpecifierProperty::None) {
            result.properties.setFlag(property);
            mCursor.advance();
            if (property == DeclSpecifierProperty::Explicit && tokenTextEquals(mCursor.currentText(), QLatin1String("(")))
                skipBalancedToken();
            continue;
        }
        switch (mCursor.current().keyword) {
        case CppKeyword::Const:
            result.type.qualifiers.setFlag(TypeQualifier::Const);
            mCursor.advance();
            continue;
        case CppKeyword::Volatile:
        case CppKeyword::GnuVolatile:
            result.type.qualifiers.setFlag(TypeQualifier::Volatile);
            mCursor.advance();
            continue;
        case CppKeyword::MsCdecl:
        case CppKeyword::MsStdcall:
        case CppKeyword::MsThiscall:
        case CppKeyword::MsFastcall:
            mCursor.advance();
            continue;
        case CppKeyword::MsVectorcall:
        case CppKeyword::MsUnaligned:
            if (mOptions.compilerType == CppCompilerType::Clang) {
                mCursor.advance();
                continue;
            }
            break;
        default: break;
        }

        const CppKeyword kw = mCursor.current().keyword;
        const bool builtinKw = isBuiltinCppKeyword(kw);
        const bool typeWord = builtinKw || isTypeSpecifierCppKeyword(kw)
                || (mCursor.current().kind == CppTokenizer::TokenKind::Identifier
                    && !isNonDeclarationStartCppKeyword(kw));
        if (!typeWord || (hasType && !builtinKw))
            break;

        TypeInfo part;
        if (!parseTypeName(part)) {
            mCursor.restore(start);
            return false;
        }
        if (hasType && isBuiltinType(part.qualifiedName)) {
            result.type.qualifiedName += " " + part.qualifiedName;
        } else {
            TypeQualifiers qualifiers = result.type.qualifiers;
            result.type = part;
            result.type.qualifiers |= qualifiers;
        }
        hasType = true;
    }
    if (!hasType && !constructor) {
        mCursor.restore(start);
        return false;
    }
    return true;
}

bool CppDeclarationParser::parseDeclarator(DeclaratorInfo &result)
{
    DeclarationProfileScope profileScope(declarationProfile.declaratorMs,
                                         declarationProfile.declaratorSelfNs);
    TokenCursor::Checkpoint start = mCursor.checkpoint();
    result = DeclaratorInfo();
    result.position = mCursor.current().position;
    QVector<TypeDerivation> prefix;

    while (!mCursor.atEnd()) {
        TypeDerivation derivation;
        if (mCursor.consume("*")) {
            derivation = TypeDerivation::pointer();
        } else if (mCursor.consume("&&")) {
            derivation = TypeDerivation::rvalueReference();
        } else if (mCursor.consume("&")) {
            derivation = TypeDerivation::lvalueReference();
        } else {
            break;
        }
        while (consumePointerQualifier(derivation)) {
        }
        prefix.append(derivation);
    }

    if (!mCursor.atEnd()
            && mCursor.current().kind == CppTokenizer::TokenKind::Identifier) {
        TokenCursor::Checkpoint memberStart = mCursor.checkpoint();
        QString memberClass = parseQualifiedNameText();
        if (memberClass.endsWith("::") && mCursor.consume("*")) {
            memberClass.chop(2);
            TypeDerivation derivation = TypeDerivation::memberPointer(memberClass);
            while (consumePointerQualifier(derivation)) {
            }
            prefix.append(derivation);
        } else {
            mCursor.restore(memberStart);
        }
    }

    result.parameterPack = mCursor.consume("...");
    if (mCursor.consume("(")) {
        if (!parseDeclarator(result)) {
            mCursor.restore(start);
            return false;
        }
        if (!mCursor.consume(")")) {
            mCursor.restore(start);
            return false;
        }
    } else if (!mCursor.atEnd()) {
        if (tokenTextEquals(mCursor.currentText(), QLatin1String("operator"))) {
            result.namePosition = mCursor.current().position;
            result.name = parseOperatorName();
        } else if (mCursor.consume("~")) {
            result.namePosition = mCursor.current().position;
            result.name = "~" + parseQualifiedNameText();
        } else if (mCursor.current().kind == CppTokenizer::TokenKind::Identifier
                   || isBuiltinType(mCursor.currentText())) {
            TokenCursor::Checkpoint nameStart = mCursor.checkpoint();
            result.namePosition = mCursor.current().position;
            QString qualified = parseQualifiedNameText();
            TokenCursor::Checkpoint nameEnd = mCursor.checkpoint();
            int last = -1;
            int templateDepth = 0;
            for (int i = qualified.length() - 1; i > 0; --i) {
                if (qualified.at(i) == '>') {
                    ++templateDepth;
                } else if (qualified.at(i) == '<') {
                    templateDepth = qMax(0, templateDepth - 1);
                } else if (qualified.at(i) == ':' && qualified.at(i - 1) == ':'
                           && templateDepth == 0) {
                    last = i - 1;
                    break;
                }
            }
            if (last >= 0) {
                result.qualifier = qualified.left(last);
                result.name = internText(QStringView(qualified).mid(last + 2));
            } else {
                result.name = qualified;
            }
            result.globallyQualified = qualified.startsWith("::");
            if (result.globallyQualified) {
                result.qualifier.remove(0, 2);
                if (result.name.startsWith("::"))
                    result.name.remove(0, 2);
            }
            parseTemplatePattern(result, nameStart, nameEnd);
        }
    }
    if (result.name == QLatin1String("operator")) {
        if (tokenTextEquals(mCursor.currentText(), QLatin1String("(")))
            result.name += readBalancedToken("(", ")");
        else if (tokenTextEquals(mCursor.currentText(), QLatin1String("[")))
            result.name += readBalancedToken("[", "]");
        else if (!mCursor.atEnd()) {
            appendToken(result.name, mCursor.currentText());
            mCursor.advance();
        }
    }

    while (!mCursor.atEnd()) {
        if (tokenTextEquals(mCursor.currentText(), QLatin1String("["))) {
            result.derivations.append(TypeDerivation::array(readBalancedToken("[", "]")));
            continue;
        }
        if (tokenTextEquals(mCursor.currentText(), QLatin1String("("))) {
            TypeDerivation function;
            if (!parseFunctionSuffix(function))
                break;
            result.derivations.append(function);
            continue;
        }
        break;
    }

    std::reverse(prefix.begin(), prefix.end());
    result.derivations += prefix;
    if (result.name.isEmpty() && result.qualifier.isEmpty()
            && result.derivations.isEmpty()
            && (mCursor.atEnd() || isDeclarationDelimiter(mCursor.currentText())))
        return true;
    if (result.name.isEmpty() && result.derivations.isEmpty()) {
        mCursor.restore(start);
        return false;
    }
    return true;
}

bool CppDeclarationParser::parseFunctionSuffix(TypeDerivation &function)
{
    TokenCursor::Checkpoint suffixStart = mCursor.checkpoint();
    const SourcePosition openParenPos = mCursor.current().position;
    function = TypeDerivation::function();
    mCursor.advance();
    bool valid = true;
    if (!mCursor.consume(")")) {
        while (!mCursor.atEnd()) {
            if (mCursor.consume("...")) {
                function.functionProperties.setFlag(FunctionProperty::Variadic);
            } else {
                ParameterInfo parameter;
                if (!parseParameter(parameter)) {
                    valid = false;
                    break;
                }
                function.parameters.append(parameter);
            }
            if (mCursor.consume("=")) {
                TokenCursor::Checkpoint defaultStart = mCursor.checkpoint();
                skipExpression({",", ")"}, nullptr);
                function.parameters.last().defaultArgumentText = readConsumedText(defaultStart);
            }
            if (mCursor.consume(")"))
                break;
            if (!mCursor.consume(",")) {
                valid = false;
                break;
            }
        }
    }
    if (!valid) {
        mCursor.restore(suffixStart);
        return false;
    }
    function.parameterRange = SourceRange{openParenPos, mCursor.peek(-1).position};

    while (!mCursor.atEnd()) {
        const CppKeyword kw = mCursor.current().keyword;
        if (kw == CppKeyword::Const) {
            function.qualifiers.setFlag(TypeQualifier::Const);
            mCursor.advance();
        } else if (kw == CppKeyword::Volatile) {
            function.qualifiers.setFlag(TypeQualifier::Volatile);
            mCursor.advance();
        } else if (kw == CppKeyword::Noexcept) {
            mCursor.advance();
            readNoexcept(function.noexceptKind, function.noexceptExpression);
        } else if (mCursor.consume("&&"))
            function.refQualifier = ReferenceQualifier::Rvalue;
        else if (mCursor.consume("&"))
            function.refQualifier = ReferenceQualifier::Lvalue;
        else if (mCursor.consume("override")) {
            function.functionProperties.setFlag(FunctionProperty::Override);
        } else if (mCursor.consume("final")) {
            function.functionProperties.setFlag(FunctionProperty::Final);
        } else {
            break;
        }
    }
    if (mCursor.consume("->"))
        applyTrailingReturn(function);
    if (mCursor.consume("requires")) {
        TokenCursor::Checkpoint requiresStart = mCursor.checkpoint();
        skipRequiresClause();
        if (mOptions.supportsCppStandard(CppVersion::Cpp20))
            function.requiresClause = readConsumedText(requiresStart);
    }
    QStringList parameters;
    for (ParameterInfo &parameter : function.parameters) {
        parameters.append(parameter.normalizationChanged
                          ? parameter.normalizedText : parameter.toString(false));
        parameter.normalizedText.clear();
    }
    if (function.functionProperties.testFlag(FunctionProperty::Variadic))
        parameters.append("...");
    function.normalizedArgs = "(" + parameters.join(",") + ")";
    if (function.qualifiers.testFlag(TypeQualifier::Const))
        function.normalizedArgs += " const";
    if (function.qualifiers.testFlag(TypeQualifier::Volatile))
        function.normalizedArgs += " volatile";
    if (function.refQualifier == ReferenceQualifier::Lvalue)
        function.normalizedArgs += " &";
    else if (function.refQualifier == ReferenceQualifier::Rvalue)
        function.normalizedArgs += " &&";
    return true;
}

bool CppDeclarationParser::parseParameter(ParameterInfo &result)
{
    DeclarationProfileScope profileScope(declarationProfile.parameterMs,
                                         declarationProfile.parameterSelfNs);
    TokenCursor::Checkpoint start = mCursor.checkpoint();
    DeclSpecifierInfo specifiers;
    if (!parseDeclSpecifierSeq(specifiers))
        return false;
    DeclaratorInfo declarator;
    if (!parseDeclarator(declarator))
        return false;
    result = ParameterInfo();
    if (!mTemplateParameters.isEmpty())
        result.normalizedText = normalizeParameterText(start, mCursor.checkpoint(), declarator.namePosition,
                                                       result.normalizationChanged);
    result.type = std::make_shared<TypeInfo>(specifiers.type);
    appendTypeDerivation(*result.type, declarator);
    result.name = declarator.name;
    result.parameterPack = declarator.parameterPack;
    result.position = declarator.namePosition;
    return true;
}

bool CppDeclarationParser::parseTypeName(TypeInfo &result)
{
    DeclarationProfileScope profileScope(declarationProfile.typeNameMs,
                                         declarationProfile.typeNameSelfNs);
    TokenCursor::Checkpoint start = mCursor.checkpoint();
    result = TypeInfo();
    QString prefix;
    switch (mCursor.current().keyword) {
    case CppKeyword::Struct: prefix = QLatin1String("struct"); mCursor.advance(); break;
    case CppKeyword::Class: prefix = QLatin1String("class"); mCursor.advance(); break;
    case CppKeyword::Union: prefix = QLatin1String("union"); mCursor.advance(); break;
    case CppKeyword::Enum:
        prefix = QLatin1String("enum");
        mCursor.advance();
        if (mCursor.current().keyword == CppKeyword::Class) {
            prefix.append(QLatin1String(" class"));
            mCursor.advance();
        } else if (mCursor.current().keyword == CppKeyword::Struct) {
            prefix.append(QLatin1String(" struct"));
            mCursor.advance();
        }
        break;
    case CppKeyword::Typename: prefix = QLatin1String("typename"); mCursor.advance(); break;
    default: break;
    }

    const CppKeyword decltypeKw = mCursor.current().keyword;
    if (decltypeKw == CppKeyword::Decltype || decltypeKw == CppKeyword::GnuTypeof
            || decltypeKw == CppKeyword::GnuTypeofAlt) {
        mCursor.advance();
        result.qualifiedName = "decltype";
        if (tokenTextEquals(mCursor.currentText(), QLatin1String("(")))
            result.qualifiedName += readBalancedToken("(", ")");
        while (mCursor.consume("::"))
            result.qualifiedName += "::" + parseQualifiedNameText();
        if (!prefix.isEmpty())
            result.qualifiedName = prefix + " " + result.qualifiedName;
        result.qualifiedNameText = readConsumedText(start);
        return true;
    }

    QString name;
    if (mCursor.consume("::"))
        name = "::";
    while (!mCursor.atEnd()) {
        const QStringView text = mCursor.currentText();
        if (mCursor.current().kind != CppTokenizer::TokenKind::Identifier
                && !isBuiltinType(text))
            break;
        name += text;
        mCursor.advance();
        if (tokenTextEquals(mCursor.currentText(), QLatin1String("(")) && isTypeBuiltin(name, mOptions.compilerType))
            name += readBalancedToken("(", ")");
        if (tokenTextEquals(mCursor.currentText(), QLatin1String("<"))) {
            if (readBalancedToken("<", ">", false).isEmpty()) {
                mCursor.restore(start);
                return false;
            }
        }
        if (mCursor.consume("::")) {
            name += "::";
            mCursor.consume("template");
        } else {
            break;
        }
    }
    if (name.isEmpty()) {
        mCursor.restore(start);
        return false;
    }
    result.qualifiedName = name;
    result.qualifiedNameText = readConsumedText(start);
    if (!prefix.isEmpty())
        result.qualifiedName = prefix + " " + result.qualifiedName;
    return !result.qualifiedName.isEmpty();
}

bool CppDeclarationParser::parseTemplateArguments(TypeInfo &result)
{
    DeclarationProfileScope profileScope(declarationProfile.templateArgumentsMs,
                                         declarationProfile.templateArgumentsSelfNs);
    TokenCursor::Checkpoint start = mCursor.checkpoint();
    if (!mCursor.consume("<"))
        return false;

    auto appendArgument = [this, &result](TokenCursor::Checkpoint argStart,
                                         TokenCursor::Checkpoint argEnd) {
        TokenCursor cursor = mCursor.subCursor(argStart, argEnd);
        CppDeclarationParser parser(cursor, mOptions);
        DeclSpecifierInfo specifiers;
        if (parser.parseDeclSpecifierSeq(specifiers)) {
            if (tokenTextEquals(cursor.currentText(), QLatin1String("("))) {
                TypeDerivation function;
                if (parser.parseFunctionSuffix(function) && cursor.atEnd()) {
                    specifiers.type.derivations.append(function);
                    result.templateArguments.append(TemplateArgument::fromType(specifiers.type));
                    return;
                }
            }
            DeclaratorInfo declarator;
            if (parser.parseDeclarator(declarator) && cursor.atEnd()) {
                TypeInfo type = specifiers.type;
                appendTypeDerivation(type, declarator);
                result.templateArguments.append(TemplateArgument::fromType(type));
                return;
            }
        }
        TokenCursor textCursor = mCursor.subCursor(argStart, argEnd);
        QString text;
        while (!textCursor.atEnd()) {
            appendToken(text, textCursor.currentText());
            textCursor.advance();
        }
        text = text.trimmed();
        if (!text.isEmpty())
            result.templateArguments.append(TemplateArgument::fromConstant(text));
    };

    TokenCursor::Checkpoint argStart = mCursor.checkpoint();
    int level = 1;
    while (!mCursor.atEnd()) {
        const QStringView text = mCursor.currentText();
        if (mCursor.current().matchingBracketIndex > mCursor.index()) {
            readBalancedToken(
                    text == QLatin1String("(") ? "(" : text == QLatin1String("[") ? "[" : "{",
                    text == QLatin1String("(") ? ")" : text == QLatin1String("[") ? "]" : "}", false);
            continue;
        }
        if (mCursor.current().kind == CppTokenizer::TokenKind::Operator) {
            if (text == QLatin1String("<")) {
                ++level;
                mCursor.advance();
                continue;
            }
            if (text == QLatin1String(">") || text == QLatin1String(">>")) {
                const TokenCursor::Checkpoint beforeGreater = mCursor.checkpoint();
                mCursor.consumeGreater();
                --level;
                if (level == 0) {
                    appendArgument(argStart, beforeGreater);
                    return true;
                }
                continue;
            }
        }
        if (text == QLatin1String(",") && level == 1) {
            appendArgument(argStart, mCursor.checkpoint());
            mCursor.advance();
            argStart = mCursor.checkpoint();
            continue;
        }
        mCursor.advance();
    }
    mCursor.restore(start);
    return false;
}

QString CppDeclarationParser::parseOperatorName()
{
    QString result = "operator";
    mCursor.advance();
    if (mCursor.atEnd())
        return result;
    if (tokenTextEquals(mCursor.currentText(), QLatin1String("(")))
        result += readBalancedToken("(", ")");
    else if (tokenTextEquals(mCursor.currentText(), QLatin1String("[")))
        result += readBalancedToken("[", "]");
    else {
        appendToken(result, mCursor.currentText());
        mCursor.advance();
        if ((result == QLatin1String("operator new") || result == QLatin1String("operator delete"))
                && tokenTextEquals(mCursor.currentText(), QLatin1String("["))) {
            result += readBalancedToken("[", "]");
        }
        if (result == QLatin1String("operator new") || result == QLatin1String("operator delete"))
            return result;
        while (!mCursor.atEnd()) {
            if (mCursor.current().kind != CppTokenizer::TokenKind::Identifier
                    && !tokenTextEquals(mCursor.currentText(), QLatin1String("::")) && !tokenTextEquals(mCursor.currentText(), QLatin1String("*"))
                    && !tokenTextEquals(mCursor.currentText(), QLatin1String("&")) && !tokenTextEquals(mCursor.currentText(), QLatin1String("&&"))) {
                break;
            }
            appendToken(result, mCursor.currentText());
            mCursor.advance();
            if (tokenTextEquals(mCursor.currentText(), QLatin1String("<")))
                result += readBalancedToken("<", ">");
        }
    }
    return result;
}

bool CppDeclarationParser::parseTemplatePattern(
        DeclaratorInfo &result, const TokenCursor::Checkpoint &nameStart,
        const TokenCursor::Checkpoint &nameEnd)
{
    if (!result.name.contains('<') || !result.name.endsWith('>'))
        return false;
    TypeInfo pattern;
    pattern.qualifiedName = result.name.section('<', 0, 0);
    pattern.qualifiedNameText = result.name;
    mCursor.restore(nameStart);
    while (!mCursor.atEnd() && !tokenTextEquals(mCursor.currentText(), QLatin1String("<")))
        mCursor.advance();
    bool success = tokenTextEquals(mCursor.currentText(), QLatin1String("<")) && parseTemplateArguments(pattern);
    mCursor.restore(nameEnd);
    if (success)
        result.templatePattern = pattern;
    return success;
}

QString CppDeclarationParser::internText(QStringView text) const
{
    if (!mStringPool || text.isEmpty())
        return text.toString();
    const quint32 h = QStringViewHashMap<QString>::hashKey(text);
    if (const QString *found = mStringPool->valuePtr(text, h))
        return *found;
    const QString key = text.toString();
    mStringPool->insert(key, key);
    return key;
}

QString CppDeclarationParser::parseQualifiedNameText()
{
    // Only bare single-token names are direct view-to-string conversions;
    // composite names with "::" or "<...>" still build their text directly.
    if (mStringPool && !mCursor.atEnd()) {
        const QStringView headText = mCursor.currentText();
        if (mCursor.current().kind == CppTokenizer::TokenKind::Identifier || isBuiltinType(headText)) {
            const PreprocessedToken &next = mCursor.peek(1);
            if (!tokenTextEquals(next.text, QLatin1String("<"))
                    && !tokenTextEquals(next.text, QLatin1String("::"))) {
                mCursor.advance();
                return internText(headText);
            }
        }
    }
    QString result;
    if (mCursor.consume("::"))
        result = "::";
    while (!mCursor.atEnd()) {
        if (mCursor.consume("~"))
            result += "~";
        const QStringView text = mCursor.currentText();
        if (mCursor.current().kind != CppTokenizer::TokenKind::Identifier
                && !isBuiltinType(text))
            break;
        result += text;
        mCursor.advance();
        if (tokenTextEquals(mCursor.currentText(), QLatin1String("<")))
            result += readBalancedToken("<", ">");
        if (mCursor.consume("::"))
            result += "::";
        else
            break;
    }
    return result;
}

QString CppDeclarationParser::normalizeParameterText(const TokenCursor::Checkpoint &start,
                                                      const TokenCursor::Checkpoint &end,
                                                      const SourcePosition &namePosition,
                                                      bool &changed)
{
    changed = false;
    QString result;
    auto isMemberAccess = [](QStringView text) {
        return text == QLatin1String(".") || text == QLatin1String("->") || text == QLatin1String("::");
    };
    mCursor.restore(start);
    bool first = true;
    while (mCursor.index() < end.index
           || (mCursor.index() == end.index && mCursor.gtHalfConsumed() < end.gtHalfConsumed)) {
        if (mCursor.current().position == namePosition) {
            mCursor.advance();
            first = false;
            continue;
        }
        QStringView text = mCursor.currentText();
        if (text == QLatin1String(">") || text == QLatin1String(">>")) {
            appendToken(result, QLatin1String(">"));
            mCursor.consumeGreater();
            first = false;
            continue;
        }
        QString encoded;
        if (mCursor.current().kind == CppTokenizer::TokenKind::Identifier) {
            encoded = normalizedTemplateParameter(text);
            if (!encoded.isEmpty()) {
                bool preserve = false;
                bool uncertain = false;
                if (!first) {
                    QStringView previous = mCursor.peek(-1).text;
                    preserve = isMemberAccess(previous) || previous == QLatin1String("~");
                    uncertain = previous == QLatin1String("operator");
                    if (previous == QLatin1String("template")) {
                        QStringView previousPrevious = mCursor.peek(-2).text;
                        if (isMemberAccess(previousPrevious) || previousPrevious == QLatin1String("~"))
                            preserve = true;
                        else
                            uncertain = true;
                    }
                    if (uncertain) {
                        qWarning().noquote() << QString(
                                "Cannot normalize template parameter '%1' in %2 at %3:%4 (previous token '%5')")
                                .arg(text.toString(), mCursor.current().fileName)
                                .arg(mCursor.current().position.line).arg(mCursor.current().position.column)
                                .arg(previous.toString());
                    }
                }
                if (!uncertain && !preserve) {
                    text = encoded;
                    changed = true;
                }
            }
        }
        appendToken(result, text);
        mCursor.advance();
        first = false;
    }
    mCursor.restore(end);
    return result;
}

QString CppDeclarationParser::readConsumedText(const TokenCursor::Checkpoint &start)
{
    const TokenCursor::Checkpoint end = mCursor.checkpoint();
    QString result;
    int i = start.index;
    int gt = start.gtHalfConsumed;
    while (i < end.index || (i == end.index && gt < end.gtHalfConsumed)) {
        if (gt > 0) {
            appendToken(result, QLatin1String(">"));
            ++i;
            gt = 0;
            continue;
        }
        const QStringView text = mCursor.tokenAt(i).text;
        if (text == QLatin1String(">>")) {
            if (i == end.index)
                appendToken(result, QLatin1String(">"));
            else
                appendToken(result, text);
        } else {
            appendToken(result, text);
        }
        ++i;
    }
    return result;
}

QString CppDeclarationParser::readBalancedToken(const char *opening, const char *closing,
                                                bool buildText)
{
    if (mCursor.atEnd() || mCursor.currentText() != QLatin1String(opening))
        return QString();

    if (QLatin1String(opening) == QLatin1String("<")) {
        DeclarationProfileScope profileScope(declarationProfile.templateTextMs,
                                             declarationProfile.templateTextSelfNs);
#ifdef REDPANDA_PARSER_DECLARATION_PROFILE
        ++declarationProfile.templateTextCalls;
#endif
        TokenCursor::Checkpoint start = mCursor.checkpoint();
        QString result;
        int level = 0;
        while (!mCursor.atEnd()) {
#ifdef REDPANDA_PARSER_DECLARATION_PROFILE
            ++declarationProfile.templateTextTokens;
#endif
            const QStringView text = mCursor.currentText();
            if (mCursor.current().kind == CppTokenizer::TokenKind::FileBoundary || text == QLatin1String(";"))
                break;
            // A non-negative matchingBracketIndex before the current index marks a closing
            // token such as ')', ']' or '}'. Opening tokens such as '(' use the branch below.
            if (mCursor.current().matchingBracketIndex >= 0
                    && mCursor.current().matchingBracketIndex < mCursor.index()) {
                break;
            }
            if (mCursor.current().matchingBracketIndex > mCursor.index()) {
                result += readBalancedToken(
                        text == QLatin1String("(") ? "(" : text == QLatin1String("[") ? "[" : "{",
                        text == QLatin1String("(") ? ")" : text == QLatin1String("[") ? "]" : "}",
                        buildText);
                continue;
            }
            if (mCursor.current().kind == CppTokenizer::TokenKind::Operator) {
                if (text == QLatin1String("<")) {
                    ++level;
                    if (buildText)
                        appendToken(result, text);
                    mCursor.advance();
                    continue;
                }
                if (text == QLatin1String(">") || text == QLatin1String(">>")) {
                    mCursor.consumeGreater();
                    --level;
                    if (buildText)
                        appendToken(result, QLatin1String(closing));
                    if (level == 0)
                        return buildText ? result : QStringLiteral("<");
                    continue;
                }
            }
            if (buildText)
                appendToken(result, text);
            mCursor.advance();
        }
        mCursor.restore(start);
        return QString();
    }

    TokenCursor::MatchScope status = mCursor.matchScope();
    int target = mCursor.current().matchingBracketIndex;
    if (status == TokenCursor::MatchScope::CrossFile) {
        QString result;
        while (!mCursor.atEnd()
               && mCursor.current().kind != CppTokenizer::TokenKind::FileBoundary) {
            if (buildText)
                appendToken(result, mCursor.currentText());
            mCursor.advance();
        }
        return result;
    }

    QString result;
    while (!mCursor.atEnd() && mCursor.index() < target) {
        if (buildText)
            appendToken(result, mCursor.currentText());
        mCursor.advance();
    }
    if (!mCursor.atEnd()
            && mCursor.current().kind != CppTokenizer::TokenKind::FileBoundary) {
        if (buildText)
            appendToken(result, mCursor.currentText());
        mCursor.advance();
    }
    return result;
}

namespace {

bool containsExprDelimiter(std::initializer_list<const char *> delimiters, QStringView text)
{
    for (const char *d : delimiters) {
        if (tokenTextEquals(text, QLatin1String(d)))
            return true;
    }
    return false;
}

} // namespace

QString CppDeclarationParser::readUntilDelimiter(std::initializer_list<const char *> delimiters,
                                                  DeclaratorInfo *declarator)
{
    TokenCursor::Checkpoint start = mCursor.checkpoint();
    skipExpression(delimiters, declarator);
    if (declarator)
        declarator->initializerTokens = {start.index, mCursor.index()};
    return readConsumedText(start);
}

void CppDeclarationParser::parseExpression(DeclarationInfo &result, std::initializer_list<const char *> delimiters)
{
    DeclaratorInfo expression;
    skipExpression(delimiters, &expression);
    result.expressionLambdas = expression.lambdas;
}

void CppDeclarationParser::skipBalancedToken()
{
    mCursor.skipToMatch();
    if (!mCursor.atEnd()
            && mCursor.current().kind != CppTokenizer::TokenKind::FileBoundary) {
        mCursor.advance();
    }
}

namespace {
CppTokenizer::Token toCppToken(const PreprocessedToken &t)
{
    CppTokenizer::Token result;
    result.kind = t.kind;
    result.text = t.text.toString();
    result.position = t.position;
    result.fileName = t.fileName;
    result.matchingBracketIndex = t.matchingBracketIndex;
    return result;
}

CppTokenizer::TokenList readLambdaReturnExpression(TokenCursor cursor)
{
    int bodyEnd = cursor.current().matchingBracketIndex;
    if (bodyEnd <= cursor.index())
        return {};
    cursor.advance();
    while (!cursor.atEnd() && cursor.index() < bodyEnd) {
        if (tokenTextEquals(cursor.currentText(), QLatin1String("return"))) {
            cursor.advance();
            CppTokenizer::TokenList result;
            while (!cursor.atEnd() && cursor.index() < bodyEnd
                   && !tokenTextEquals(cursor.currentText(), QLatin1String(";"))) {
                int expressionEnd = cursor.current().matchingBracketIndex;
                if (expressionEnd > cursor.index()) {
                    while (!cursor.atEnd() && cursor.index() <= expressionEnd) {
                        result.append(toCppToken(cursor.current()));
                        cursor.advance();
                    }
                } else {
                    result.append(toCppToken(cursor.current()));
                    cursor.advance();
                }
            }
            return result;
        }
        if (cursor.current().matchingBracketIndex > cursor.index()) {
            cursor.skipToMatch();
            if (!cursor.atEnd())
                cursor.advance();
        } else {
            cursor.advance();
        }
    }
    return {};
}
}

bool CppDeclarationParser::parseLambda(LambdaInfo &result)
{
    TokenCursor::Checkpoint start = mCursor.checkpoint();
    result = LambdaInfo();
    result.command = mSyntheticNameGenerator() + "_lambda";
    result.range.start = mCursor.current().position;
    if (!tokenTextEquals(mCursor.currentText(), QLatin1String("["))
            || mCursor.current().matchingBracketIndex <= mCursor.index()) {
        return false;
    }
    skipBalancedToken();

    if (tokenTextEquals(mCursor.currentText(), QLatin1String("("))) {
        const SourcePosition openParenPos = mCursor.current().position;
        mCursor.advance();
        if (!mCursor.consume(")")) {
            while (!mCursor.atEnd()) {
                ParameterInfo parameter;
                if (!parseParameter(parameter)) {
                    mCursor.restore(start);
                    return false;
                }
                result.parameters.append(parameter);
                if (mCursor.consume("="))
                    skipExpression({",", ")"}, nullptr);
                if (mCursor.consume(")"))
                    break;
                if (!mCursor.consume(",")) {
                    mCursor.restore(start);
                    return false;
                }
            }
        }
        result.parameterRange = SourceRange{openParenPos, mCursor.peek(-1).position};
    }

    while (!mCursor.atEnd()) {
        if (mCursor.consume("mutable")) {
            result.isMutable = true;
        } else if (mCursor.consume("constexpr") || mCursor.consume("consteval")) {
        } else if (mCursor.consume("noexcept")) {
            readNoexcept(result.noexceptKind, result.noexceptExpression);
        } else {
            break;
        }
    }
    if (mCursor.consume("->")) {
        DeclSpecifierInfo specifiers;
        if (!parseDeclSpecifierSeq(specifiers)) {
            mCursor.restore(start);
            return false;
        }
        result.returnType = specifiers.type;
        if (!tokenTextEquals(mCursor.currentText(), QLatin1String("{"))) {
            DeclaratorInfo abstractDeclarator;
            if (!parseDeclarator(abstractDeclarator)) {
                mCursor.restore(start);
                return false;
            }
            appendTypeDerivation(result.returnType, abstractDeclarator);
        }
        result.hasTrailingReturnType = true;
    }
    if (!tokenTextEquals(mCursor.currentText(), QLatin1String("{"))) {
        mCursor.restore(start);
        return false;
    }

    TokenCursor bodyCursor = mCursor;
    auto body = std::make_shared<DeclarationInfo>();
    body->fileName = mCursor.current().fileName;
    CppSyntaxParser bodyParser(mCursor, mOptions, mSyntheticNameGenerator);
    if (!bodyParser.parseBlock(*body)) {
        mCursor.restore(start);
        return false;
    }
    result.body = body;
    result.returnExpression = readLambdaReturnExpression(bodyCursor);
    result.range.end = mCursor.peek(-1).position;
    return true;
}

void CppDeclarationParser::skipExpression(std::initializer_list<const char *> delimiters,
                                          DeclaratorInfo *declarator)
{
    while (!mCursor.atEnd() && !containsExprDelimiter(delimiters, mCursor.currentText())) {
        if (declarator && tokenTextEquals(mCursor.currentText(), QLatin1String("["))) {
            auto lambda = std::make_shared<LambdaInfo>();
            if (parseLambda(*lambda)) {
                declarator->lambdas.append(lambda);
                continue;
            }
        }
        if (tokenTextEquals(mCursor.currentText(), QLatin1String("(")) && mCursor.current().matchingBracketIndex > mCursor.index()) {
            mCursor.advance();
            skipExpression({")"}, declarator);
            if (tokenTextEquals(mCursor.currentText(), QLatin1String(")")))
                mCursor.advance();
            continue;
        }
        if (mCursor.current().matchingBracketIndex > mCursor.index()) {
            skipBalancedToken();
            continue;
        }
        if (tokenTextEquals(mCursor.currentText(), QLatin1String("<"))
                && mCursor.peek(-1).kind == CppTokenizer::TokenKind::Identifier) {
            TokenCursor::Checkpoint templateStart = mCursor.checkpoint();
            if (skipTemplateArguments())
                continue;
            mCursor.restore(templateStart);
        }
        mCursor.advance();
    }
}

void CppDeclarationParser::skipTemplateRequiresClause()
{
    static const Latin1Keywords declarationStarts = makeKeywords({
        "class", "struct", "union", "enum", "namespace", "using",
        "static", "extern", "register", "thread_local", "mutable",
        "inline", "virtual", "friend", "constexpr", "consteval",
        "constinit", "explicit", "typedef", "const", "volatile",
        "decltype", "typename", "operator"
    });
    static const Latin1Keywords wordOperators = makeKeywords({
        "and", "and_eq", "bitand", "bitor", "compl", "not", "not_eq",
        "or", "or_eq", "xor", "xor_eq"
    });
    bool expectOperand = true;
    while (!mCursor.atEnd()) {
        if (mCursor.current().kind == CppTokenizer::TokenKind::FileBoundary)
            return;
        const QStringView text = mCursor.currentText();
        if (text == QLatin1String(";") || text == QLatin1String("}"))
            return;
        if (expectOperand) {
            if (text == QLatin1String("requires")) {
                mCursor.advance();
                if (tokenTextEquals(mCursor.currentText(), QLatin1String("(")))
                    skipBalancedToken();
                if (tokenTextEquals(mCursor.currentText(), QLatin1String("{")))
                    skipBalancedToken();
                expectOperand = false;
                continue;
            }
            if (mCursor.current().matchingBracketIndex > mCursor.index()) {
                skipBalancedToken();
                expectOperand = false;
                continue;
            }
            if (text == QLatin1String("::") || wordOperators.contains(text)
                    || (mCursor.current().kind == CppTokenizer::TokenKind::Operator
                        && (text == QLatin1String("!") || text == QLatin1String("~") || text == QLatin1String("+") || text == QLatin1String("-")
                            || text == QLatin1String("*") || text == QLatin1String("&") || text == QLatin1String("++") || text == QLatin1String("--")))) {
                mCursor.advance();
                continue;
            }
            mCursor.advance();
            expectOperand = false;
            continue;
        }
        if (declarationStarts.contains(text) || isBuiltinType(text)
                || mCursor.current().kind == CppTokenizer::TokenKind::Identifier) {
            if (!wordOperators.contains(text))
                return;
        }
        if (mCursor.current().matchingBracketIndex > mCursor.index()) {
            skipBalancedToken();
            continue;
        }
        if (text == QLatin1String("<") && mCursor.peek(-1).kind == CppTokenizer::TokenKind::Identifier) {
            TokenCursor::Checkpoint templateStart = mCursor.checkpoint();
            if (skipTemplateArguments())
                continue;
            mCursor.restore(templateStart);
        }
        if (mCursor.current().kind == CppTokenizer::TokenKind::Operator
                || wordOperators.contains(text)) {
            mCursor.advance();
            expectOperand = text != QLatin1String("...") && text != QLatin1String("++") && text != QLatin1String("--");
            continue;
        }
        return;
    }
}

void CppDeclarationParser::skipRequiresClause()
{
    bool requiresExpression = false;
    while (!mCursor.atEnd()) {
        const QStringView text = mCursor.currentText();
        if (text == QLatin1String(";") || (text == QLatin1String("{") && !requiresExpression))
            return;
        if (text == QLatin1String("requires")) {
            requiresExpression = true;
            mCursor.advance();
            continue;
        }
        if (text == QLatin1String("{")) {
            skipBalancedToken();
            requiresExpression = false;
            continue;
        }
        if (mCursor.current().matchingBracketIndex > mCursor.index())
            skipBalancedToken();
        else
            mCursor.advance();
    }
}

void CppDeclarationParser::skipTemplateDefaultArgument(bool nonType)
{
    int level = 0;
    while (!mCursor.atEnd()) {
        const QStringView text = mCursor.currentText();
        if (mCursor.current().matchingBracketIndex > mCursor.index()) {
            skipBalancedToken();
            continue;
        }
        if (mCursor.current().kind == CppTokenizer::TokenKind::Operator) {
            if (text == QLatin1String("<")) {
                bool templateOpening = !nonType
                        || (mCursor.peek(-1).kind == CppTokenizer::TokenKind::Identifier
                            && mCursor.peek().kind == CppTokenizer::TokenKind::Identifier);
                if (templateOpening)
                    ++level;
                mCursor.advance();
                continue;
            }
            if (text == QLatin1String(">") || text == QLatin1String(">>")) {
                if (level == 0)
                    return;
                mCursor.consumeGreater();
                --level;
                continue;
            }
        }
        if (text == QLatin1String(",") && level == 0)
            return;
        mCursor.advance();
    }
}

void CppDeclarationParser::readNoexcept(NoexceptKind &kind, QString &expression)
{
    kind = NoexceptKind::Always;
    expression.clear();
    if (!tokenTextEquals(mCursor.currentText(), QLatin1String("(")))
        return;
    TokenCursor::Checkpoint start = mCursor.checkpoint();
    skipBalancedToken();
    kind = NoexceptKind::Expression;
    QString text = readConsumedText(start);
    expression = text.mid(1, text.size() - 2).trimmed();
}

void CppDeclarationParser::applyTrailingReturn(TypeDerivation &function)
{
    TokenCursor::Checkpoint start = mCursor.checkpoint();
    TypeInfo trailing;
    if (!parseTypeName(trailing))
        return;
    if (tokenTextEquals(mCursor.currentText(), QLatin1String("{"))) {
        function.trailingReturnType = trailing.toString();
        return;
    }
    DeclaratorInfo abstractDeclarator;
    if (!parseDeclarator(abstractDeclarator)) {
        mCursor.restore(start);
        return;
    }
    appendTypeDerivation(trailing, abstractDeclarator);
    function.trailingReturnType = trailing.toString();
}

bool CppDeclarationParser::isBuiltinType(QStringView text) const
{
    static const Latin1Keywords standardTypes = makeKeywords({
        "auto", "void", "bool", "char", "wchar_t", "char8_t", "char16_t",
        "char32_t", "short", "int", "long", "signed", "unsigned", "float",
        "double", "_Complex"
    });
    static const Latin1Keywords gccTypes = makeKeywords({"__complex__", "__int128", "__float128"});
    static const Latin1Keywords clangTypes = makeKeywords({"__complex__", "__int128", "__float128"});
    return supportsDeclarationName(mOptions.compilerType, text, standardTypes, gccTypes, clangTypes);
}

bool CppDeclarationParser::consumePointerQualifier(TypeDerivation &derivation)
{
    if (mCursor.consume("const")) {
        derivation.qualifiers.setFlag(TypeQualifier::Const);
        return true;
    }
    static const Latin1Keywords standardVolatileQualifiers = makeKeywords({"volatile"});
    static const Latin1Keywords gccVolatileQualifiers = makeKeywords({"__volatile__"});
    static const Latin1Keywords clangVolatileQualifiers = makeKeywords({"__volatile__"});
    if (supportsDeclarationName(mOptions.compilerType, mCursor.currentText(),
                                standardVolatileQualifiers, gccVolatileQualifiers,
                                clangVolatileQualifiers)) {
        derivation.qualifiers.setFlag(TypeQualifier::Volatile);
        mCursor.advance();
        return true;
    }
    static const Latin1Keywords standardIgnoredQualifiers;
    static const Latin1Keywords gccIgnoredQualifiers = makeKeywords({"__restrict", "__restrict__"});
    static const Latin1Keywords clangIgnoredQualifiers = makeKeywords({
        "__restrict", "__restrict__", "__ptr64", "__unaligned"
    });
    if (supportsDeclarationName(mOptions.compilerType, mCursor.currentText(),
                                standardIgnoredQualifiers, gccIgnoredQualifiers,
                                clangIgnoredQualifiers)) {
        mCursor.advance();
        return true;
    }
    return false;
}

bool CppDeclarationParser::isDeclarationDelimiter(QStringView text) const
{
    static const Latin1Keywords delimiters = makeKeywords({",", ";", ")", "]", "}", ">", ">>", "=", ":"});
    return delimiters.contains(text);
}
