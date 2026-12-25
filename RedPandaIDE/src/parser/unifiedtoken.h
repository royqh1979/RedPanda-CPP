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
#ifndef UNIFIEDTOKEN_H
#define UNIFIEDTOKEN_H

#include <QString>
#include <QStringView>

#include "cpptokenizer.h"

using SourceFileId = int;
inline constexpr SourceFileId InvalidSourceFileId = -1;

struct UnifiedSourceLocation {
    SourceFileId fileId = InvalidSourceFileId;
    SourcePosition position;

    bool operator==(const UnifiedSourceLocation &other) const;
    bool operator!=(const UnifiedSourceLocation &other) const { return !(*this == other); }
};

enum class UnifiedBoundaryKind {
    None,
    Enter,
    Return
};

struct UnifiedFileBoundary {
    int tokenIndex = -1;
    UnifiedBoundaryKind kind = UnifiedBoundaryKind::None;
    SourceFileId targetFileId = InvalidSourceFileId;
    int targetLine = -1;
    int occurrence = -1;
    QString boundaryAncestor;
};

struct UnifiedToken {
    CppTokenizer::TokenKind kind = CppTokenizer::TokenKind::Operator;
    QStringView spelling;
    UnifiedSourceLocation spellingLocation;
    UnifiedSourceLocation effectiveLocation;
    int logicalLine = -1;
    int matchIndex = -1;
    QStringView leadingWhitespace;
    bool atBol = false;
    bool noExpand = false;
    int boundaryIndex = -1;
};

struct UnifiedTokenCheckpoint {
    int index = -1;
    int greaterConsumed = 0;
};

struct UnifiedTokenRange {
    UnifiedTokenCheckpoint start;
    UnifiedTokenCheckpoint end;

    bool isValid() const;
};

class UnifiedDefine
{
public:
    UnifiedDefine(QString name, QString replacementText);
    const QString &name() const;
    const QString &replacementText() const;
    QStringView replacementView() const;

private:
    QString mName;
    QString mReplacementText;
};

#endif // UNIFIEDTOKEN_H
