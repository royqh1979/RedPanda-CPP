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
#ifndef CPPSCOPES_H
#define CPPSCOPES_H

#include "cpptypes.h"

struct CppScope {
    SourceRange range;
    std::weak_ptr<AbstractStatement> statement;
    int parentIndex = -1;
    QVector<int> children;
};

// Append-only node storage so integer handles and parentIndex never shift after insertion.
// Children index lists are ordered by range.start for binary-search tree queries.
class CppScopes
{
public:
    std::shared_ptr<AbstractStatement> findScopeAt(const SourcePosition &position) const;
    int addScope(const SourceRange &range, const std::shared_ptr<AbstractStatement> &statement,
                 int parentIndex = -1);
    void clear();
    int count() const { return mScopes.count(); }
    const QVector<CppScope> &entries() const { return mScopes; }

private:
    QVector<CppScope> mScopes;
    QVector<int> mRootIndices;
};

#endif // CPPSCOPES_H
