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
#include "conditionevaluator.h"

#include <QSet>

bool ConditionEvaluator::isConditionOperatorSupported(CppCompilerType type, QStringView name)
{
    const bool clang = type == CppCompilerType::Clang;
    const bool gcc = type == CppCompilerType::GCC;
    if (name == QLatin1String("__has_builtin") || name == QLatin1String("__has_include")
            || name == QLatin1String("__has_include_next"))
        return clang || gcc;
    if (name == QLatin1String("__has_feature") || name == QLatin1String("__building_module"))
        return clang;
    return false;
}

bool ConditionEvaluator::isBuiltinSupportedInHasBuiltin(CppCompilerType type, QStringView name)
{
    static const char *const clangSupported[] = {
        "__is_array", "__is_trivially_destructible", "__is_trivially_constructible",
        "__is_trivially_assignable", "__is_trivially_copyable", "__add_lvalue_reference",
        "__add_rvalue_reference", "__add_pointer", "__remove_extent", "__remove_reference_t",
        "__remove_cv", "__remove_cv_t", "__is_aggregate", "__is_final",
        "__has_unique_object_representations", "__builtin_launder"
    };
    static const char *const gccSupported[] = {
        "__is_aggregate", "__has_unique_object_representations", "__builtin_launder",
        "__add_lvalue_reference", "__add_rvalue_reference", "__add_pointer",
        "__remove_extent", "__remove_reference", "__remove_cv", "__remove_cvref",
        "__remove_pointer", "__remove_all_extents", "__decay",
        "__is_pointer", "__is_reference", "__is_const", "__is_volatile",
        "__is_function", "__is_object", "__is_convertible", "__array_rank", "__is_final",
        "__is_member_pointer", "__is_member_object_pointer", "__is_member_function_pointer",
        "__type_pack_element"
    };
    auto contains = [name](const char *const *list, int count) {
        for (int i = 0; i < count; ++i) {
            if (name == QLatin1String(list[i]))
                return true;
        }
        return false;
    };
    if (type == CppCompilerType::Clang)
        return contains(clangSupported, int(sizeof(clangSupported) / sizeof(clangSupported[0])));
    if (type == CppCompilerType::GCC)
        return contains(gccSupported, int(sizeof(gccSupported) / sizeof(gccSupported[0])));
    return false;
}

ConditionEvaluator::ConditionEvaluator(ConditionTokenCursor &input)
    : mInput(&input)
{
}

bool ConditionEvaluator::evaluate(qlonglong &result)
{
    return parseExpression(result, true) && atEnd();
}

bool ConditionEvaluator::atEnd() const
{
    if (mPeekedToken != nullptr)
        return false;
    return mInput->atEnd();
}

bool ConditionEvaluator::parseIntegerValue(QStringView text, qlonglong &result)
{
    qsizetype end = text.size();
    for (int suffix = 0; suffix < 3 && end > 0; ++suffix) {
        const QChar c = text.at(end - 1);
        if (c != QLatin1Char('u') && c != QLatin1Char('U')
                && c != QLatin1Char('l') && c != QLatin1Char('L'))
            break;
        --end;
    }

    int base = 10;
    qsizetype pos = 0;
    if (end >= 2 && text.at(0) == QLatin1Char('0')
            && (text.at(1) == QLatin1Char('x') || text.at(1) == QLatin1Char('X'))) {
        base = 16;
        pos = 2;
    } else if (end >= 2 && text.at(0) == QLatin1Char('0')) {
        base = 8;
        pos = 1;
    }
    if (pos >= end)
        return false;

    qulonglong value = 0;
    for (; pos < end; ++pos) {
        const QChar ch = text.at(pos);
        int digit = -1;
        if (ch >= QLatin1Char('0') && ch <= QLatin1Char('9'))
            digit = ch.unicode() - '0';
        else if (ch >= QLatin1Char('a') && ch <= QLatin1Char('f'))
            digit = ch.unicode() - 'a' + 10;
        else if (ch >= QLatin1Char('A') && ch <= QLatin1Char('F'))
            digit = ch.unicode() - 'A' + 10;
        if (digit < 0 || digit >= base)
            return false;
        value = value * static_cast<qulonglong>(base) + static_cast<qulonglong>(digit);
    }
    result = static_cast<qlonglong>(value);
    return true;
}

bool ConditionEvaluator::parseCharLiteralValue(QStringView text, qlonglong &result)
    {
        int pos = 1;
        if (pos >= text.length())
            return false;
        if (text[pos] == '\\') {
            ++pos;
            if (pos >= text.length())
                return false;
            switch (text[pos].unicode()) {
            case 'n': result = '\n'; break;
            case 't': result = '\t'; break;
            case 'r': result = '\r'; break;
            case '0': result = 0; break;
            case 'a': result = '\a'; break;
            case 'b': result = '\b'; break;
            case 'f': result = '\f'; break;
            case 'v': result = '\v'; break;
            default: result = text[pos].unicode(); break;
            }
            ++pos;
        } else {
            result = text[pos].unicode();
            ++pos;
        }
        while (pos < text.length() && text[pos] != '\'') {
            result = (result << 8) | text[pos].unicode();
            ++pos;
        }
        return pos + 1 == text.length() && text[pos] == '\'';
    }

bool ConditionEvaluator::parsePrimary(qlonglong &result, bool evaluate)
    {
        if (consumeSpelling("(")) {
            return parseExpression(result, evaluate) && consumeSpelling(")");
        }
        if (!peekToken())
            return false;
        const PreprocessedToken *token = mPeekedToken;
        mPeekedToken = nullptr;
        if (token->kind == CppTokenizer::TokenKind::IntegerLiteral)
            return parseIntegerValue(token->text, result);
        if (token->kind == CppTokenizer::TokenKind::CharacterLiteral)
            return parseCharLiteralValue(token->text, result);
        return false;
    }

bool ConditionEvaluator::parseUnary(qlonglong &result, bool evaluate)
    {
        if (peekToken() && mPeekedToken->text.size() == 1) {
            const QChar c = mPeekedToken->text.at(0);
            if (c == QLatin1Char('+') || c == QLatin1Char('-')
                    || c == QLatin1Char('~') || c == QLatin1Char('!')) {
                mPeekedToken = nullptr;
                if (c == QLatin1Char('+'))
                    return parsePrimary(result, evaluate);
                if (!parsePrimary(result, evaluate))
                    return false;
                if (evaluate) {
                    if (c == QLatin1Char('-'))
                        result = -result;
                    else if (c == QLatin1Char('~'))
                        result = ~result;
                    else
                        result = !result;
                }
                return true;
            }
        }
        return parsePrimary(result, evaluate);
    }

bool ConditionEvaluator::parseMul(qlonglong &result, bool evaluate)
    {
        if (!parseUnary(result, evaluate))
            return false;
        while (true) {
            enum class Operation { Multiply, Divide, Modulo };
            Operation operation;
            if (consumeSpelling("*"))
                operation = Operation::Multiply;
            else if (consumeSpelling("/"))
                operation = Operation::Divide;
            else if (consumeSpelling("%"))
                operation = Operation::Modulo;
            else
                return true;
            qlonglong right = 0;
            if (!parseUnary(right, evaluate))
                return false;
            if (evaluate) {
                switch (operation) {
                case Operation::Multiply:
                    result *= right;
                    break;
                case Operation::Divide:
                    result = right != 0 ? result / right : 0;
                    break;
                case Operation::Modulo:
                    result = right != 0 ? result % right : 0;
                    break;
                }
            }
        }
    }

bool ConditionEvaluator::parseAdd(qlonglong &result, bool evaluate)
    {
        if (!parseMul(result, evaluate))
            return false;
        while (true) {
            bool subtract = false;
            if (!consumeSpelling("+")) {
                if (!consumeSpelling("-"))
                    return true;
                subtract = true;
            }
            qlonglong right = 0;
            if (!parseMul(right, evaluate))
                return false;
            if (evaluate)
                result = subtract ? result - right : result + right;
        }
    }

bool ConditionEvaluator::parseShift(qlonglong &result, bool evaluate)
    {
        if (!parseAdd(result, evaluate))
            return false;
        while (true) {
            bool rightShift = false;
            if (!consumeSpelling("<<")) {
                if (!consumeSpelling(">>"))
                    return true;
                rightShift = true;
            }
            qlonglong right = 0;
            if (!parseAdd(right, evaluate))
                return false;
            if (evaluate)
                result = rightShift ? result >> right : result << right;
        }
    }

bool ConditionEvaluator::parseRelation(qlonglong &result, bool evaluate)
    {
        if (!parseShift(result, evaluate))
            return false;
        while (true) {
            enum class Operation { LessEqual, GreaterEqual, Less, Greater };
            Operation operation;
            if (consumeSpelling("<="))
                operation = Operation::LessEqual;
            else if (consumeSpelling(">="))
                operation = Operation::GreaterEqual;
            else if (consumeSpelling("<"))
                operation = Operation::Less;
            else if (consumeSpelling(">"))
                operation = Operation::Greater;
            else
                return true;
            qlonglong right = 0;
            if (!parseShift(right, evaluate))
                return false;
            if (evaluate) {
                switch (operation) {
                case Operation::LessEqual:
                    result = result <= right;
                    break;
                case Operation::GreaterEqual:
                    result = result >= right;
                    break;
                case Operation::Less:
                    result = result < right;
                    break;
                case Operation::Greater:
                    result = result > right;
                    break;
                }
            }
        }
    }

bool ConditionEvaluator::parseEquality(qlonglong &result, bool evaluate)
    {
        if (!parseRelation(result, evaluate))
            return false;
        while (true) {
            bool unequal = false;
            if (!consumeSpelling("==")) {
                if (!consumeSpelling("!="))
                    return true;
                unequal = true;
            }
            qlonglong right = 0;
            if (!parseRelation(right, evaluate))
                return false;
            if (evaluate)
                result = unequal ? result != right : result == right;
        }
    }

bool ConditionEvaluator::parseBitAnd(qlonglong &result, bool evaluate)
    {
        if (!parseEquality(result, evaluate))
            return false;
        while (consumeSpelling("&")) {
            qlonglong right = 0;
            if (!parseEquality(right, evaluate))
                return false;
            if (evaluate)
                result &= right;
        }
        return true;
    }

bool ConditionEvaluator::parseBitXor(qlonglong &result, bool evaluate)
    {
        if (!parseBitAnd(result, evaluate))
            return false;
        while (consumeSpelling("^")) {
            qlonglong right = 0;
            if (!parseBitAnd(right, evaluate))
                return false;
            if (evaluate)
                result ^= right;
        }
        return true;
    }

bool ConditionEvaluator::parseBitOr(qlonglong &result, bool evaluate)
    {
        if (!parseBitXor(result, evaluate))
            return false;
        while (consumeSpelling("|")) {
            qlonglong right = 0;
            if (!parseBitXor(right, evaluate))
                return false;
            if (evaluate)
                result |= right;
        }
        return true;
    }

bool ConditionEvaluator::parseLogicAnd(qlonglong &result, bool evaluate)
    {
        if (!parseBitOr(result, evaluate))
            return false;
        while (consumeSpelling("&&")) {
            qlonglong right = 0;
            if (!parseBitOr(right, evaluate && result))
                return false;
            if (evaluate)
                result = result && right;
        }
        return true;
    }

bool ConditionEvaluator::parseLogicOr(qlonglong &result, bool evaluate)
    {
        if (!parseLogicAnd(result, evaluate))
            return false;
        while (consumeSpelling("||")) {
            qlonglong right = 0;
            if (!parseLogicAnd(right, evaluate && !result))
                return false;
            if (evaluate)
                result = result || right;
        }
        return true;
    }

bool ConditionEvaluator::parseExpression(qlonglong &result, bool evaluate)
    {
        if (!parseLogicOr(result, evaluate))
            return false;
        if (!consumeSpelling("?"))
            return true;
        bool condition = result != 0;
        qlonglong whenTrue = 0;
        if (!parseExpression(whenTrue, evaluate && condition) || !consumeSpelling(":"))
            return false;
        qlonglong whenFalse = 0;
        if (!parseExpression(whenFalse, evaluate && !condition))
            return false;
        if (evaluate)
            result = condition ? whenTrue : whenFalse;
        return true;
    }

