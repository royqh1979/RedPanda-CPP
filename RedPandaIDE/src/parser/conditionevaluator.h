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
#ifndef CONDITIONEVALUATOR_H
#define CONDITIONEVALUATOR_H

#include <optional>

#include <QtGlobal>
#include <QStringView>

#include "cpptypes.h"
#include "macroengine.h"

class ConditionEvaluator
{
public:
    explicit ConditionEvaluator(ConditionTokenCursor &input);

    bool evaluate(qlonglong &result);
    bool atEnd() const;

    static bool isConditionOperatorSupported(CppCompilerType type, QStringView name);
    static bool isBuiltinSupportedInHasBuiltin(CppCompilerType type, QStringView name);

private:
    bool parseIntegerValue(QStringView text, qlonglong &result);
    bool parseCharLiteralValue(QStringView text, qlonglong &result);
    bool parsePrimary(qlonglong &result, bool evaluate);
    bool parseUnary(qlonglong &result, bool evaluate);
    bool parseMul(qlonglong &result, bool evaluate);
    bool parseAdd(qlonglong &result, bool evaluate);
    bool parseShift(qlonglong &result, bool evaluate);
    bool parseRelation(qlonglong &result, bool evaluate);
    bool parseEquality(qlonglong &result, bool evaluate);
    bool parseBitAnd(qlonglong &result, bool evaluate);
    bool parseBitXor(qlonglong &result, bool evaluate);
    bool parseBitOr(qlonglong &result, bool evaluate);
    bool parseLogicAnd(qlonglong &result, bool evaluate);
    bool parseLogicOr(qlonglong &result, bool evaluate);
    bool parseExpression(qlonglong &result, bool evaluate);

    bool peekToken()
    {
        if (mPeekedToken != nullptr)
            return true;
        mPeekedToken = mInput->next();
        return mPeekedToken != nullptr;
    }
    template <int N>
    bool consumeSpelling(const char (&text)[N])
    {
        if (!peekToken() || mPeekedToken->text != QLatin1String(text, N - 1))
            return false;
        mPeekedToken = nullptr;
        return true;
    }

    ConditionTokenCursor *mInput;
    const PreprocessedToken *mPeekedToken = nullptr;
};

#endif // CONDITIONEVALUATOR_H
