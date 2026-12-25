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
#include "unifiedsourcemanager.h"

#include <utility>

SourceFile::SourceFile(SourceFileId id, QString canonicalPath,
                       QStringList lines, int contentVersion)
    : mId(id),
      mCanonicalPath(std::move(canonicalPath)),
      mLines(std::move(lines)),
      mContentVersion(contentVersion)
{
}

SourceFileId SourceFile::id() const
{
    return mId;
}

const QString &SourceFile::canonicalPath() const
{
    return mCanonicalPath;
}

int SourceFile::contentVersion() const
{
    return mContentVersion;
}

const QStringList &SourceFile::lines() const
{
    return mLines;
}

SourceFileId SourceManager::addFile(QString canonicalPath, QStringList lines,
                                    int contentVersion)
{
    const SourceFileId id = static_cast<SourceFileId>(mFiles.size());
    mFiles.push_back(SourceFile(id, std::move(canonicalPath), std::move(lines), contentVersion));
    return id;
}

int SourceManager::fileCount() const
{
    return static_cast<int>(mFiles.size());
}

const SourceFile &SourceManager::file(SourceFileId id) const
{
    return mFiles.at(static_cast<std::size_t>(id));
}

QStringView SourceManager::storeSyntheticText(QString text)
{
    if (text.isEmpty())
        return QStringView();
    mSyntheticTexts.push_back(std::move(text));
    return QStringView(mSyntheticTexts.back());
}
