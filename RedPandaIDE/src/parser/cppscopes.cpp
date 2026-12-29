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
#include "cppscopes.h"

#include <QDebug>
#include <QElapsedTimer>

namespace {
struct ScopesProfile {
    bool enabled = qEnvironmentVariableIsSet("REDPANDA_PARSER_PROFILE");
    qint64 insertNs = 0;
    int insertCount = 0;
    ~ScopesProfile()
    {
        if (!enabled)
            return;
        qWarning() << "SCOPES_PROFILE insertMs" << insertNs / 1000000.0
                   << "count" << insertCount;
    }
};

ScopesProfile scopesProfile;

struct ScopesProfileScope {
    explicit ScopesProfileScope(qint64 &target) : target(target) {
        if (scopesProfile.enabled)
            timer.start();
    }
    ~ScopesProfileScope() {
        if (scopesProfile.enabled)
            target += timer.nsecsElapsed();
    }
    qint64 &target;
    QElapsedTimer timer;
};

std::shared_ptr<AbstractStatement> findInnermostScope(const QVector<CppScope> &scopes,
                              const QVector<int> &indices,
                              const SourcePosition &position)
{
    if (indices.isEmpty())
        return nullptr;

    int low = 0;
    int high = indices.size();
    while (low < high) {
        const int mid = low + (high - low) / 2;
        if (scopes.at(indices.at(mid)).range.start <= position)
            low = mid + 1;
        else
            high = mid;
    }

    for (int i = low - 1; i >= 0; --i) {
        const CppScope &scope = scopes.at(indices.at(i));
        if (!(scope.range.start <= position) || !scope.range.contains(position))
            continue;
        if (std::shared_ptr<AbstractStatement> inner = findInnermostScope(scopes, scope.children, position))
            return inner;
        if (std::shared_ptr<AbstractStatement> self = scope.statement.lock())
            return self;
    }
    return nullptr;
}
}

std::shared_ptr<AbstractStatement> CppScopes::findScopeAt(const SourcePosition &position) const
{
    if (mRootIndices.isEmpty() || !position.isValid())
        return nullptr;
    return findInnermostScope(mScopes, mRootIndices, position);
}

int CppScopes::addScope(const SourceRange &range,
                        const std::shared_ptr<AbstractStatement> &statement, int parentIndex)
{
    ScopesProfileScope profileScope(scopesProfile.insertNs);
    ++scopesProfile.insertCount;
    Q_ASSERT(parentIndex >= -1 && parentIndex < mScopes.count());

    const int index = mScopes.count();
    mScopes.append(CppScope{range, statement, parentIndex, {}});
    QVector<int> &siblings = parentIndex >= 0 ? mScopes[parentIndex].children : mRootIndices;
    int lo = 0;
    int hi = siblings.size();
    while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (mScopes.at(siblings.at(mid)).range.start < range.start)
            lo = mid + 1;
        else
            hi = mid;
    }
    siblings.insert(lo, index);
    return index;
}

void CppScopes::clear()
{
    mScopes.clear();
    mRootIndices.clear();
}
