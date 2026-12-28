/*
 * Copyright (C) 2020-2026 Roy Qu (royqh1979@gmail.com)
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
#ifndef UTILS_FILE_H
#define UTILS_FILE_H
#include <QFile>
#include <QObject>
#include <QTemporaryFile>
#include <memory>
#include <QString>
#include <qt_utils/utils.h>
#include <qsynedit/document.h>


enum class FileType{
    None,
    ATTASM, // deprecated: AT&T Style GNU assembler source file (.s)
    INTELASM, // deprecated: Intel Style GNU assembler source file (.s)
    LUA, // lua file (.lua)
    CSource, // c source file (.c)
    CppSource, // c++ source file (.cpp)
    CCppHeader, // c header (.h)
    PreprocessedSource, //(.p)
    GIMPLE, // gcc gimple file (.gimple)
    WindowsResourceSource, // resource source (.res)
    Project, //Red Panda C++ Project (.dev)
    Text, // text file
    FragmentShader,
    VerticeShader,
    ModuleDef, // Windows Module Definition
    MakeFile,
    Other, // any others
    NASM, // NASM Files
    GAS, //GAS Files
};

struct NonExclusiveTemporaryFileOwner {
    const QString filename;

    // take ownership
    explicit NonExclusiveTemporaryFileOwner(std::unique_ptr<QTemporaryFile> &tempFile);

    NonExclusiveTemporaryFileOwner(const NonExclusiveTemporaryFileOwner &) = delete;
    NonExclusiveTemporaryFileOwner(NonExclusiveTemporaryFileOwner &&) = delete;
    NonExclusiveTemporaryFileOwner& operator=(const NonExclusiveTemporaryFileOwner &) = delete;
    NonExclusiveTemporaryFileOwner& operator=(NonExclusiveTemporaryFileOwner &&) = delete;
    ~NonExclusiveTemporaryFileOwner();
};

using PNonExclusiveTemporaryFileOwner = std::unique_ptr<NonExclusiveTemporaryFileOwner>;

FileType getFileType(const QString& filename);

QString fileTypeToName(FileType fileType);

FileType nameToFileType(const QString& name);

constexpr bool isASMSourceFile(FileType fileType) { return fileType == FileType::NASM || fileType == FileType::GAS; }

constexpr bool isC_CPPSourceFile(FileType fileType) {
    return fileType == FileType::CSource || fileType == FileType::CppSource;
}

constexpr bool isC_CPPHeaderFile(FileType fileType) {
    return fileType == FileType::CCppHeader;
}

constexpr bool isC_CPP_ASMSourceFile(FileType fileType) {
    return isC_CPPSourceFile(fileType) || isASMSourceFile(fileType);
}


int getNewFileNumber();

inline void loadDocumentWithEncodingHint(QSynedit::Document &document, const QString &fileName,
                                         const QByteArray &encodingHint, QByteArray &realEncoding)
{
    QByteArray loadEncoding = encodingHint;
    if (loadEncoding.isEmpty() || loadEncoding == ENCODING_AUTO_DETECT
            || loadEncoding == ENCODING_PROJECT) {
        loadEncoding = ENCODING_AUTO_DETECT;
    } else {
        QFile file(fileName);
        if (file.open(QFile::ReadOnly)) {
            const QByteArray head = file.peek(4);
            const bool hasBom = head.startsWith("\xEF\xBB\xBF") || head.startsWith("\xFF\xFE");
            file.close();
            if (hasBom || loadEncoding.endsWith(" BOM")
                    || loadEncoding == ENCODING_UTF16 || loadEncoding == ENCODING_UTF32
                    || (loadEncoding != ENCODING_SYSTEM_DEFAULT && !TextDecoder(loadEncoding).isValid())) {
                loadEncoding = ENCODING_AUTO_DETECT;
            }
        }
    }
    document.loadFromFile(fileName, loadEncoding, realEncoding);
    const bool bomEncoding = realEncoding == ENCODING_UTF8_BOM
            || realEncoding == ENCODING_UTF16_BOM || realEncoding == ENCODING_UTF32_BOM;
    if (!bomEncoding) {
        QFile rawFile(fileName);
        if (rawFile.open(QFile::ReadOnly)) {
            const QByteArray raw = rawFile.readAll();
            rawFile.close();
            bool ok = true;
            if (realEncoding == ENCODING_ASCII) {
                for (char ch : raw) {
                    if (static_cast<unsigned char>(ch) > 0x7F) {
                        ok = false;
                        break;
                    }
                }
            } else {
                TextDecoder decoder = realEncoding == ENCODING_SYSTEM_DEFAULT
                            ? TextDecoder::decoderForSystem() : TextDecoder(realEncoding);
                ok = decoder.isValid() && decoder.decode(raw).first;
            }
            if (!ok) {
                throw QSynedit::BinaryFileError(
                            QObject::tr("Can't determine encoding of file '%1'!").arg(fileName));
            }
        }
    }
}

#endif // UTILS_FILE_H
