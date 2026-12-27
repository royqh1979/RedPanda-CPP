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
#include "cpptypes.h"

#include <QHash>
#include <QStringList>

namespace {
bool isSuffix(TypeDerivationKind kind)
{
    return kind == TypeDerivationKind::Array || kind == TypeDerivationKind::Function;
}

QString renderParameters(const TypeDerivation &derivation)
{
    QString result;
    bool first = true;
    for (const ParameterInfo &parameter : derivation.parameters) {
        if (!first)
            result += QLatin1String(", ");
        first = false;
        result += parameter.toString();
    }
    if (derivation.functionProperties.testFlag(FunctionProperty::Variadic)) {
        if (!first)
            result += QLatin1String(", ");
        result += QLatin1String("...");
    }
    return result;
}

QString renderDeclarator(const QString &name, const QVector<TypeDerivation> &derivations,
                         bool includeTrailingReturn)
{
    QString result = name;
    for (int i = 0; i < derivations.count(); ++i) {
        const TypeDerivation &derivation = derivations[i];
        switch (derivation.kind) {
        case TypeDerivationKind::Pointer:
        case TypeDerivationKind::LvalueReference:
        case TypeDerivationKind::RvalueReference:
        case TypeDerivationKind::MemberPointer: {
            QString prefix;
            if (derivation.kind == TypeDerivationKind::Pointer)
                prefix = QLatin1Char('*');
            else if (derivation.kind == TypeDerivationKind::LvalueReference)
                prefix = QLatin1Char('&');
            else if (derivation.kind == TypeDerivationKind::RvalueReference)
                prefix = QLatin1String("&&");
            else
                prefix = derivation.memberClass + QLatin1String("::*");
            if (derivation.qualifiers.testFlag(TypeQualifier::Const))
                prefix += QLatin1String("const");
            if (derivation.qualifiers.testFlag(TypeQualifier::Volatile))
                prefix += QLatin1String("volatile");
            if (!result.isEmpty() && prefix.back() != '*' && prefix.back() != '&')
                prefix += QLatin1Char(' ');
            result.prepend(prefix);
            if (i + 1 < derivations.count() && isSuffix(derivations[i + 1].kind)) {
                result.prepend(QLatin1Char('('));
                result.append(QLatin1Char(')'));
            }
            break;
        }
        case TypeDerivationKind::Array:
            result += derivation.text;
            break;
        case TypeDerivationKind::Function:
            result += QLatin1Char('(');
            result += renderParameters(derivation);
            result += QLatin1Char(')');
            if (derivation.qualifiers.testFlag(TypeQualifier::Const))
                result += QLatin1String(" const");
            if (derivation.qualifiers.testFlag(TypeQualifier::Volatile))
                result += QLatin1String(" volatile");
            if (derivation.refQualifier == ReferenceQualifier::Lvalue)
                result += QLatin1String(" &");
            else if (derivation.refQualifier == ReferenceQualifier::Rvalue)
                result += QLatin1String(" &&");
            if (includeTrailingReturn && !derivation.trailingReturnType.isEmpty()) {
                result += QLatin1String(" -> ");
                result += derivation.trailingReturnType;
            }
            break;
        }
    }
    return result;
}

QString renderType(const TypeInfo &type, const QString &name = QString())
{
    if (name.isEmpty() && type.qualifiers == TypeQualifiers()
            && type.derivations.isEmpty() && type.templateArguments.isEmpty()) {
        const QString &text = type.qualifiedNameText.contains('<')
                ? type.qualifiedNameText : type.qualifiedName;
        if (text.isEmpty() || (!text.front().isSpace() && !text.back().isSpace()))
            return text;
        return text.trimmed();
    }
    QString result;
    if (type.qualifiers.testFlag(TypeQualifier::Const))
        result += QLatin1String("const ");
    if (type.qualifiers.testFlag(TypeQualifier::Volatile))
        result += QLatin1String("volatile ");
    bool useQualifiedNameText = type.templateArguments.isEmpty()
            && type.qualifiedNameText.contains('<');
    result += useQualifiedNameText ? type.qualifiedNameText : type.qualifiedName;
    if (!useQualifiedNameText && !type.templateArguments.isEmpty()) {
        result += QLatin1Char('<');
        for (int i = 0; i < type.templateArguments.count(); ++i) {
            if (i > 0)
                result += QLatin1Char(',');
            result += type.templateArguments[i].toString();
        }
        result += QLatin1Char('>');
    }
    QString declarator = renderDeclarator(name, type.derivations, true);
    if (!declarator.isEmpty()) {
        if (!result.isEmpty())
            result += QLatin1Char(' ');
        result += declarator;
    }
    if (result.isEmpty() || (!result.front().isSpace() && !result.back().isSpace()))
        return result;
    return result.trimmed();
}
}

TemplateArgument TemplateArgument::fromType(const TypeInfo &type)
{
    TemplateArgument result;
    result.kind = TemplateArgumentKind::Type;
    result.type = std::make_shared<TypeInfo>(type);
    return result;
}

TemplateArgument TemplateArgument::fromConstant(const QString &expression)
{
    TemplateArgument result;
    result.constantExpression = expression;
    return result;
}

QString TemplateArgument::toString() const
{
    if (kind == TemplateArgumentKind::Type && type)
        return type->toString();
    return constantExpression;
}

QString ParameterInfo::toString(bool includeName) const
{
    if (!type)
        return includeName ? name : QString();
    if (!parameterPack)
        return renderType(*type, includeName ? name : QString());
    QString result = renderType(*type, QString());
    if (includeName && !name.isEmpty())
        result += "... " + name;
    else
        result += "...";
    return result;
}

namespace {
struct ArithmeticInfo {
    ArithmeticCategory category = ArithmeticCategory::None;
    QString name;
    int rank = 0;
    int bits = 0;
    bool isUnsigned = false;
};

QString canonicalArithmeticName(const QString &name)
{
    static const QHash<QString, QString> aliases{
        {"signed", "int"}, {"signed int", "int"}, {"unsigned", "unsigned int"},
        {"short int", "short"}, {"signed short", "short"}, {"signed short int", "short"},
        {"unsigned short int", "unsigned short"}, {"short unsigned", "unsigned short"},
        {"short unsigned int", "unsigned short"},
        {"long int", "long"}, {"signed long", "long"}, {"signed long int", "long"},
        {"unsigned long int", "unsigned long"}, {"long unsigned", "unsigned long"},
        {"long unsigned int", "unsigned long"},
        {"long long int", "long long"}, {"signed long long", "long long"},
        {"signed long long int", "long long"},
        {"unsigned long long int", "unsigned long long"},
        {"long long unsigned", "unsigned long long"},
        {"long long unsigned int", "unsigned long long"},
        {"signed __int128", "__int128"}, {"__int128 signed", "__int128"},
        {"__int128 unsigned", "unsigned __int128"}
    };
    QString simplified = name.simplified();
    if (simplified.startsWith("__complex__ "))
        simplified = simplified.mid(12) + " _Complex";
    else if (simplified.startsWith("_Complex "))
        simplified = simplified.mid(9) + " _Complex";
    else if (simplified.endsWith(" __complex__"))
        simplified = simplified.left(simplified.size() - 12) + " _Complex";
    return aliases.value(simplified, simplified);
}

ArithmeticInfo arithmeticInfo(const TypeInfo &type)
{
    if (!type.derivations.isEmpty())
        return {};
    ArithmeticInfo result;
    result.name = canonicalArithmeticName(type.qualifiedName);
    result.isUnsigned = result.name.startsWith("unsigned ") || result.name == "char8_t"
            || result.name == "char16_t" || result.name == "char32_t";
    if (result.name.endsWith(" _Complex")) {
        TypeInfo realType;
        realType.qualifiedName = result.name.left(result.name.size() - 9);
        ArithmeticInfo real = arithmeticInfo(realType);
        if (real.category == ArithmeticCategory::None)
            return {};
        result.category = ArithmeticCategory::Complex;
        result.rank = real.rank;
        result.bits = real.bits;
        return result;
    }
    if (result.name == "__float128" || result.name == "long double"
            || result.name == "double" || result.name == "float") {
        result.category = ArithmeticCategory::Floating;
        result.rank = result.name == "__float128" ? 100
                : result.name == "long double" ? 90 : result.name == "double" ? 80 : 70;
        return result;
    }
    static const QHash<QString, int> ranks{
        {"bool", 10}, {"char", 20}, {"signed char", 20}, {"unsigned char", 20},
        {"wchar_t", 20}, {"char8_t", 20}, {"char16_t", 20}, {"char32_t", 20},
        {"short", 30}, {"unsigned short", 30}, {"int", 40}, {"unsigned int", 40},
        {"long", 50}, {"unsigned long", 50}, {"long long", 60}, {"unsigned long long", 60},
        {"__int128", 70}, {"unsigned __int128", 70}
    };
    if (!ranks.contains(result.name))
        return {};
    result.category = ArithmeticCategory::Integral;
    result.rank = ranks[result.name];
    if (result.rank <= 20)
        result.bits = result.name == "char32_t" ? 32 : result.name == "wchar_t" ? 16 : 8;
    else if (result.rank == 30)
        result.bits = 16;
    else if (result.rank == 40)
        result.bits = 32;
    else if (result.rank == 50) {
#ifdef Q_OS_WIN
        result.bits = 32;
#else
        result.bits = sizeof(long) * 8;
#endif
    } else if (result.rank == 70) {
        result.bits = 128;
    } else {
        result.bits = 64;
    }
    return result;
}

TypeInfo arithmeticType(const QString &name)
{
    TypeInfo result;
    result.qualifiedName = name;
    return result;
}

QString unsignedArithmeticName(const QString &name)
{
    if (name.startsWith("unsigned "))
        return name;
    return "unsigned " + name;
}
}

ArithmeticCategory arithmeticCategory(const TypeInfo &type)
{
    return arithmeticInfo(type).category;
}

TypeInfo canonicalArithmeticType(const TypeInfo &type)
{
    ArithmeticInfo info = arithmeticInfo(type);
    return info.category == ArithmeticCategory::None ? TypeInfo() : arithmeticType(info.name);
}

TypeInfo promotedArithmeticType(const TypeInfo &type)
{
    ArithmeticInfo info = arithmeticInfo(type);
    if (info.category == ArithmeticCategory::None)
        return {};
    if (info.category == ArithmeticCategory::Complex)
        return arithmeticType(info.name);
    if (info.category == ArithmeticCategory::Floating)
        return arithmeticType(info.name == "float" ? "double" : info.name);
    if (info.name == "char32_t")
        return arithmeticType("unsigned int");
    return arithmeticType(info.rank < 40 ? "int" : info.name);
}

TypeInfo usualArithmeticType(const TypeInfo &left, const TypeInfo &right)
{
    ArithmeticInfo leftInfo = arithmeticInfo(left);
    ArithmeticInfo rightInfo = arithmeticInfo(right);
    if (leftInfo.category == ArithmeticCategory::None || rightInfo.category == ArithmeticCategory::None)
        return {};
    if (leftInfo.category == ArithmeticCategory::Complex
            || rightInfo.category == ArithmeticCategory::Complex) {
        TypeInfo leftReal = arithmeticType(leftInfo.category == ArithmeticCategory::Complex
                                           ? leftInfo.name.left(leftInfo.name.size() - 9)
                                           : leftInfo.name);
        TypeInfo rightReal = arithmeticType(rightInfo.category == ArithmeticCategory::Complex
                                            ? rightInfo.name.left(rightInfo.name.size() - 9)
                                            : rightInfo.name);
        TypeInfo commonReal = usualArithmeticType(leftReal, rightReal);
        return commonReal.qualifiedName.isEmpty()
                ? TypeInfo() : arithmeticType(commonReal.qualifiedName + " _Complex");
    }
    if (leftInfo.category == ArithmeticCategory::Floating
            || rightInfo.category == ArithmeticCategory::Floating) {
        const ArithmeticInfo &selected = leftInfo.rank >= rightInfo.rank ? leftInfo : rightInfo;
        return arithmeticType(selected.name);
    }
    TypeInfo leftPromoted = promotedArithmeticType(left);
    TypeInfo rightPromoted = promotedArithmeticType(right);
    leftInfo = arithmeticInfo(leftPromoted);
    rightInfo = arithmeticInfo(rightPromoted);
    if (leftInfo.name == rightInfo.name)
        return arithmeticType(leftInfo.name);
    if (leftInfo.rank == rightInfo.rank)
        return arithmeticType(leftInfo.isUnsigned ? leftInfo.name : rightInfo.name);
    const ArithmeticInfo &higher = leftInfo.rank > rightInfo.rank ? leftInfo : rightInfo;
    const ArithmeticInfo &lower = leftInfo.rank > rightInfo.rank ? rightInfo : leftInfo;
    if (higher.isUnsigned)
        return arithmeticType(higher.name);
    if (lower.isUnsigned && higher.bits <= lower.bits)
        return arithmeticType(unsignedArithmeticName(higher.name));
    return arithmeticType(higher.name);
}

TypeDerivation TypeDerivation::pointer(TypeQualifiers qualifiers)
{
    TypeDerivation result;
    result.kind = TypeDerivationKind::Pointer;
    result.qualifiers = qualifiers;
    return result;
}

TypeDerivation TypeDerivation::lvalueReference()
{
    TypeDerivation result;
    result.kind = TypeDerivationKind::LvalueReference;
    return result;
}

TypeDerivation TypeDerivation::rvalueReference()
{
    TypeDerivation result;
    result.kind = TypeDerivationKind::RvalueReference;
    return result;
}

TypeDerivation TypeDerivation::memberPointer(const QString &memberClass,
                                              TypeQualifiers qualifiers)
{
    TypeDerivation result = pointer(qualifiers);
    result.kind = TypeDerivationKind::MemberPointer;
    result.memberClass = memberClass;
    return result;
}

TypeDerivation TypeDerivation::array(const QString &text)
{
    TypeDerivation result;
    result.kind = TypeDerivationKind::Array;
    result.text = text;
    return result;
}

TypeDerivation TypeDerivation::function(const QVector<ParameterInfo> &parameters)
{
    TypeDerivation result;
    result.kind = TypeDerivationKind::Function;
    result.parameters = parameters;
    return result;
}

QString TypeInfo::toString() const
{
    return renderType(*this);
}

QString DeclaratorInfo::toString() const
{
    QString fullName;
    if (globallyQualified)
        fullName = "::";
    if (!qualifier.isEmpty()) {
        fullName += qualifier;
        if (!name.isEmpty())
            fullName += "::";
    }
    fullName += name;
    return renderDeclarator(fullName, derivations, true);
}
