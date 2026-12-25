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
#include "unifiedconditionevaluator.h"

#include <QSet>

bool UnifiedConditionEvaluator::supportsConditionBuiltin(CppCompilerType type, QStringView name)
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

bool UnifiedConditionEvaluator::supportsBuiltinName(CppCompilerType type, QStringView name)
{
    static const char *const clangSupported[] = {
        "__is_array", "__is_trivially_destructible", "__is_trivially_constructible",
        "__is_trivially_assignable", "__is_trivially_copyable", "__add_lvalue_reference",
        "__add_rvalue_reference", "__add_pointer", "__remove_extent", "__remove_reference_t",
        "__remove_cv", "__remove_cv_t", "__is_aggregate",
        "__has_unique_object_representations", "__builtin_launder"
    };
    static const char *const gccSupported[] = {
        "__is_aggregate", "__has_unique_object_representations", "__builtin_launder"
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

UnifiedConditionEvaluator::UnifiedConditionEvaluator(UnifiedConditionTokenCursor &input)
    : mInput(&input)
{
}

bool UnifiedConditionEvaluator::evaluate(qlonglong &result)
{
    return parseExpression(result, true) && atEnd();
}

bool UnifiedConditionEvaluator::atEnd() const
{
    if (mLookahead != nullptr)
        return false;
    return mInput->atEnd();
}

bool UnifiedConditionEvaluator::peek()
{
    if (mLookahead != nullptr)
        return true;
    mLookahead = mInput->next();
    return mLookahead != nullptr;
}

bool UnifiedConditionEvaluator::consumeLatin(const char *text)
{
    if (!peek() || mLookahead->text != QLatin1String(text))
        return false;
    mLookahead = nullptr;
    return true;
}

bool UnifiedConditionEvaluator::parseNumber(QStringView text, qlonglong &result)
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

bool UnifiedConditionEvaluator::parseCharacter(QStringView text, qlonglong &result)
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

bool UnifiedConditionEvaluator::parsePrimary(qlonglong &result, bool evaluate)
    {
        if (consumeLatin("(")) {
            return parseExpression(result, evaluate) && consumeLatin(")");
        }
        if (!peek())
            return false;
        const UnifiedToken *token = mLookahead;
        mLookahead = nullptr;
        if (token->kind == CppTokenizer::TokenKind::IntegerLiteral)
            return parseNumber(token->text, result);
        if (token->kind == CppTokenizer::TokenKind::CharacterLiteral)
            return parseCharacter(token->text, result);
        return false;
    }

bool UnifiedConditionEvaluator::parseUnary(qlonglong &result, bool evaluate)
    {
        if (consumeLatin("+"))
            return parsePrimary(result, evaluate);
        if (consumeLatin("-")) {
            if (!parsePrimary(result, evaluate))
                return false;
            if (evaluate)
                result = -result;
            return true;
        }
        if (consumeLatin("~")) {
            if (!parsePrimary(result, evaluate))
                return false;
            if (evaluate)
                result = ~result;
            return true;
        }
        if (consumeLatin("!")) {
            if (!parsePrimary(result, evaluate))
                return false;
            if (evaluate)
                result = !result;
            return true;
        }
        return parsePrimary(result, evaluate);
    }

bool UnifiedConditionEvaluator::parseMul(qlonglong &result, bool evaluate)
    {
        if (!parseUnary(result, evaluate))
            return false;
        while (true) {
            enum class Operation { Multiply, Divide, Modulo };
            Operation operation;
            if (consumeLatin("*"))
                operation = Operation::Multiply;
            else if (consumeLatin("/"))
                operation = Operation::Divide;
            else if (consumeLatin("%"))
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

bool UnifiedConditionEvaluator::parseAdd(qlonglong &result, bool evaluate)
    {
        if (!parseMul(result, evaluate))
            return false;
        while (true) {
            bool subtract = false;
            if (!consumeLatin("+")) {
                if (!consumeLatin("-"))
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

bool UnifiedConditionEvaluator::parseShift(qlonglong &result, bool evaluate)
    {
        if (!parseAdd(result, evaluate))
            return false;
        while (true) {
            bool rightShift = false;
            if (!consumeLatin("<<")) {
                if (!consumeLatin(">>"))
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

bool UnifiedConditionEvaluator::parseRelation(qlonglong &result, bool evaluate)
    {
        if (!parseShift(result, evaluate))
            return false;
        while (true) {
            enum class Operation { LessEqual, GreaterEqual, Less, Greater };
            Operation operation;
            if (consumeLatin("<="))
                operation = Operation::LessEqual;
            else if (consumeLatin(">="))
                operation = Operation::GreaterEqual;
            else if (consumeLatin("<"))
                operation = Operation::Less;
            else if (consumeLatin(">"))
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

bool UnifiedConditionEvaluator::parseEquality(qlonglong &result, bool evaluate)
    {
        if (!parseRelation(result, evaluate))
            return false;
        while (true) {
            bool unequal = false;
            if (!consumeLatin("==")) {
                if (!consumeLatin("!="))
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

bool UnifiedConditionEvaluator::parseBitAnd(qlonglong &result, bool evaluate)
    {
        if (!parseEquality(result, evaluate))
            return false;
        while (consumeLatin("&")) {
            qlonglong right = 0;
            if (!parseEquality(right, evaluate))
                return false;
            if (evaluate)
                result &= right;
        }
        return true;
    }

bool UnifiedConditionEvaluator::parseBitXor(qlonglong &result, bool evaluate)
    {
        if (!parseBitAnd(result, evaluate))
            return false;
        while (consumeLatin("^")) {
            qlonglong right = 0;
            if (!parseBitAnd(right, evaluate))
                return false;
            if (evaluate)
                result ^= right;
        }
        return true;
    }

bool UnifiedConditionEvaluator::parseBitOr(qlonglong &result, bool evaluate)
    {
        if (!parseBitXor(result, evaluate))
            return false;
        while (consumeLatin("|")) {
            qlonglong right = 0;
            if (!parseBitXor(right, evaluate))
                return false;
            if (evaluate)
                result |= right;
        }
        return true;
    }

bool UnifiedConditionEvaluator::parseLogicAnd(qlonglong &result, bool evaluate)
    {
        if (!parseBitOr(result, evaluate))
            return false;
        while (consumeLatin("&&")) {
            qlonglong right = 0;
            if (!parseBitOr(right, evaluate && result))
                return false;
            if (evaluate)
                result = result && right;
        }
        return true;
    }

bool UnifiedConditionEvaluator::parseLogicOr(qlonglong &result, bool evaluate)
    {
        if (!parseLogicAnd(result, evaluate))
            return false;
        while (consumeLatin("||")) {
            qlonglong right = 0;
            if (!parseLogicAnd(right, evaluate && !result))
                return false;
            if (evaluate)
                result = result || right;
        }
        return true;
    }

bool UnifiedConditionEvaluator::parseExpression(qlonglong &result, bool evaluate)
    {
        if (!parseLogicOr(result, evaluate))
            return false;
        if (!consumeLatin("?"))
            return true;
        bool condition = result != 0;
        qlonglong whenTrue = 0;
        if (!parseExpression(whenTrue, evaluate && condition) || !consumeLatin(":"))
            return false;
        qlonglong whenFalse = 0;
        if (!parseExpression(whenFalse, evaluate && !condition))
            return false;
        if (evaluate)
            result = condition ? whenTrue : whenFalse;
        return true;
    }

