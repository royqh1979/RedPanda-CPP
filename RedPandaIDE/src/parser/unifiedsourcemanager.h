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
#ifndef UNIFIEDSOURCEMANAGER_H
#define UNIFIEDSOURCEMANAGER_H

#include <deque>

#include <QString>
#include <QStringList>
#include <QStringView>

#include "unifiedtoken.h"

class SourceFile
{
public:
    SourceFileId id() const;
    const QString &canonicalPath() const;
    int contentVersion() const;
    const QStringList &lines() const;

private:
    friend class SourceManager;
    SourceFile(SourceFileId id, QString canonicalPath,
               QStringList lines, int contentVersion);

    SourceFileId mId;
    QString mCanonicalPath;
    QStringList mLines;
    int mContentVersion;
};

class SourceManager
{
public:
    SourceManager() = default;
    SourceManager(const SourceManager &) = delete;
    SourceManager &operator=(const SourceManager &) = delete;

    SourceFileId addFile(QString canonicalPath, QStringList lines,
                         int contentVersion = 0);
    int fileCount() const;
    const SourceFile &file(SourceFileId id) const;
    QStringView storeSyntheticText(QString text);

private:
    std::deque<SourceFile> mFiles;
    std::deque<QString> mSyntheticTexts;
};

#endif // UNIFIEDSOURCEMANAGER_H
