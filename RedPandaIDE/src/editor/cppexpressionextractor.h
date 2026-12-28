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
#ifndef CPPEXPRESSIONEXTRACTOR_H
#define CPPEXPRESSIONEXTRACTOR_H

#include <QStringList>
#include <QVector>
#include <qsynedit/syntaxer/syntaxer.h>
#include <qsynedit/types.h>

namespace QSynedit {
class QSynEdit;
}

struct CppExpressionInputToken {
    QString text;
    QSynedit::TokenType type;
};

struct CppExpressionUnit {
    int targetTokenIndex;
    QStringList expression;
    QVector<QSynedit::TokenType> tokenTypes;
    QVector<int> inputTokenIndexes;
};

class CppExpressionExtractor
{
public:
    CppExpressionExtractor() = delete;

    static QStringList extract(const QSynedit::QSynEdit *editor,
                               const QSynedit::PConstSyntaxer &syntaxer,
                               const QSynedit::CharPos &pos);
    static QStringList extract(const QStringList &lines,
                               const QVector<QSynedit::PSyntaxState> &lineEndStates,
                               const QSynedit::PConstSyntaxer &syntaxer,
                               const QSynedit::CharPos &pos);
    static QVector<CppExpressionUnit> extractLine(const QSynedit::QSynEdit *editor,
            const QSynedit::PConstSyntaxer &syntaxer, int line,
            const QVector<CppExpressionInputToken> &tokens);
};

#endif // CPPEXPRESSIONEXTRACTOR_H
