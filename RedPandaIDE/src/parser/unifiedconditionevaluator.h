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
#ifndef UNIFIEDCONDITIONEVALUATOR_H
#define UNIFIEDCONDITIONEVALUATOR_H

#include <optional>

#include <QtGlobal>
#include <QStringView>

#include "cpptypes.h"
#include "unifiedmacroengine.h"

class UnifiedConditionEvaluator
{
public:
    explicit UnifiedConditionEvaluator(UnifiedConditionTokenCursor &input);

    bool evaluate(qlonglong &result);
    bool atEnd() const;

    static bool supportsConditionBuiltin(CppCompilerType type, QStringView name);
    static bool supportsBuiltinName(CppCompilerType type, QStringView name);

private:
    bool parseNumber(QStringView text, qlonglong &result);
    bool parseCharacter(QStringView text, qlonglong &result);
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

    bool peek();
    template <int N>
    bool consumeLatin(const char (&text)[N])
    {
        if (!peek() || mLookahead->text != QLatin1String(text, N - 1))
            return false;
        mLookahead = nullptr;
        return true;
    }

    UnifiedConditionTokenCursor *mInput;
    const UnifiedToken *mLookahead = nullptr;
};

#endif // UNIFIEDCONDITIONEVALUATOR_H
