/*
 * Copyright (C) 2020-2022 Roy Qu (royqh1979@gmail.com)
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
#include "exporter.h"
#include "../document.h"
#include "../miscprocs.h"
#include "qdebug.h"
#include <QClipboard>
#include <QFile>
#include <QGuiApplication>
#include <QMimeData>
#include <QPalette>
#include <qt_utils/utils.h>

namespace QSynedit {

Exporter::Exporter(int tabSize, const QByteArray charset):
    mTabSize{tabSize},
    mCharset{charset},
    mFont{QGuiApplication::font()},
    mBackgroundColor{QColor{Qt::white}},
    mForegroundColor{QColor{Qt::black}},
    mUseBackground{false},
    mFileEndingType{NewlineType::Windows},
    mExportLineNumber(false),
    mRecalcLineNumber(true),
    mLineNumberStartFromZero(false)
{
    setTitle("");
}

void Exporter::clear()
{
    mText.clear();
    mLastStyle = FontStyle::fsNone;
    mLastBG = QGuiApplication::palette().color(QPalette::Base);
    mLastFG = QGuiApplication::palette().color(QPalette::Text);
}

void Exporter::exportAll(const std::shared_ptr<const Document>& doc)
{
    exportRange(doc, CharPos{0, 0}, CharPos{INT_MAX, INT_MAX});
}

void Exporter::exportRange(const std::shared_ptr<const Document>& doc, CharPos start, CharPos end)
{
    clear();
    if (!doc || (doc->count() == 0))
        return;
    end.line = std::max(0, std::min(end.line, doc->count()-1));
    end.ch = std::max(0, std::min(end.ch, doc->getLine(end.line).length()));
    start.line = std::max(0, std::min(start.line, doc->count()-1));
    start.ch = std::max(0, std::min(start.ch, doc->getLine(start.line).length()));
    if ( (start.line >= doc->count()) || (start.line > end.line) )
        return;
    if ((start.line == end.line) && (start.ch >= end.ch))
        return;
    // export all the lines into fBuffer
    mFirstAttribute = true;

    int baseStartLine = mLineNumberStartFromZero ? 0 : -1;
    if (mRecalcLineNumber)
        baseStartLine += start.line;
    if (mExportLineNumber)
        addData(getStartLineNumberString(start.line-baseStartLine, end.line-baseStartLine));
    DocumentLineTokenCursor cursor(doc.get());
    PaintHighlightTokenList tokens;
    tokens.reserve(16);
    for (int i = start.line; i<=end.line; i++) {
        tokens.clear();
        if (mExportLineNumber)
            addData(getLineNumberString(i-baseStartLine));
        QString lineText;
        QVector<LineToken> lineTokens;
        {
            // Read without writing back into document cache; copy out before formatting.
            Document::LockGuard guard(doc.get());
            const LineTokensView v = cursor.get(i);
            lineText = v.text;
            if (v.tokens)
                lineTokens = *v.tokens;
        }
        for (int ti = 0; ti < lineTokens.size(); ++ti) {
            const LineToken &lt = lineTokens.at(ti);
            const int tokEnd = lineTokenEnd(lineTokens, ti, int(lineText.size()));
            PaintHighlightToken token{};
            token.ch = lt.pos;
            token.text = lineText.mid(lt.pos, tokEnd - lt.pos);
            token.attr = mSyntaxer->hasAttributeSlot(lt.attrSlot())
                    ? mSyntaxer->attributeForSlot(lt.attrSlot()) : PTokenAttribute();
            token.tokenType = static_cast<TokenType>(lt.tokenType());
            if (token.attr) {
                token.foreground = token.attr->foreground();
                token.background = token.attr->background();
                token.style = token.attr->styles();
            } else {
                token.foreground = mForegroundColor;
                token.background = mBackgroundColor;
            }
            tokens.append(std::move(token));
        }
        if (mOnFormatTokens)
            mOnFormatTokens(i, tokens);
        for (const PaintHighlightToken &highlightToken : tokens) {
            int startPos = highlightToken.ch;
            QString tokenText = highlightToken.text;
            if (i==start.line && (startPos+tokenText.length() <= start.ch))
                continue;
            if (i==end.line && (startPos >= end.ch))
                continue;
            if (i==end.line && (startPos+tokenText.length() > end.ch ))
                tokenText = tokenText.left(end.ch - startPos);
            if (i==start.line && startPos < start.ch)
                tokenText = tokenText.mid(start.ch-startPos);

            setTokenAttribute(highlightToken);
            formatToken(replaceReservedChars(tokenText));
        }
        if (i!=end.line)
            formatNewLine();
    }
    if (!mFirstAttribute)
        formatAfterLastAttribute();
    if (mExportLineNumber)
        addData(getEndLineNumberString(start.line-baseStartLine, end.line-baseStartLine));
    // insert header
    insertData(0, getHeader());
    // add footer
    addData(getFooter());
}

void Exporter::saveToFile(const QString &filename)
{
    QFile file(filename);
    if (file.open(QIODevice::WriteOnly)) {
        writeToStream(file);
    } else {
        throw FileError(QObject::tr("Can't open file '%1' to write!").arg(filename));
    }
}

void Exporter::writeToStream(QIODevice &stream)
{
    TextEncoder encoder = getEncoder();
    auto [ok, encoded] = encoder.encode(mText);
    if (!ok) {
        throw FileError(QObject::tr("Failed to encode exported text as %1.")
                        .arg(QString::fromLatin1(mCharset)));
    }
    if (stream.write(encoded) != encoded.size())
        throw FileError(QObject::tr("Failed to write data."));
}

QFont Exporter::font() const
{
    return mFont;
}

void Exporter::setFont(const QFont &font)
{
    mFont = font;
}

PSyntaxer Exporter::syntaxer() const
{
    return mSyntaxer;
}

void Exporter::setSyntaxer(PSyntaxer value)
{
    if (mSyntaxer != value) {
        mSyntaxer = value;
        clear();
    }
}

QString Exporter::title() const
{
    return mTitle;
}

void Exporter::setTitle(const QString &value)
{
    if (mTitle != value) {
      if (!value.isEmpty())
          mTitle = value;
      else
          mTitle = "Untitled";
    }
}

bool Exporter::useBackground() const
{
    return mUseBackground;
}

void Exporter::setUseBackground(bool value)
{
    if (mUseBackground != value) {
        mUseBackground = value;
        clear();
    }
}

NewlineType Exporter::fileEndingType() const
{
    return mFileEndingType;
}

void Exporter::setFileEndingType(const NewlineType &fileEndingType)
{
    mFileEndingType = fileEndingType;
}

QColor Exporter::foregroundColor() const
{
    return mForegroundColor;
}

void Exporter::setForegroundColor(const QColor &value)
{
    if (mForegroundColor != value) {
        mForegroundColor = value;
    }
}

QColor Exporter::backgroundColor() const
{
    return mBackgroundColor;
}

void Exporter::setBackgroundColor(const QColor &value)
{
    if (mBackgroundColor != value) {
        mBackgroundColor = value;
    }
}

QByteArray Exporter::charset() const
{
    return mCharset;
}

void Exporter::setCharset(const QByteArray &charset)
{
    mCharset = charset;
}

QString Exporter::defaultFilter() const
{
    return mDefaultFilter;
}

void Exporter::setDefaultFilter(const QString &defaultFilter)
{
    mDefaultFilter = defaultFilter;
}

void Exporter::addData(const QString &text)
{
    if (!text.isEmpty()) {
        mText.append(text);
    }
}

void Exporter::addDataNewLine(const QString &text)
{
    addData(text);
    addNewLine();
}

void Exporter::addNewLine()
{
    addData(lineBreak());
}

void Exporter::formatToken(const QString &token)
{
    addData(token);
}

int Exporter::getBufferSize() const
{
    return mText.size();
}

TextEncoder Exporter::getEncoder() const {
    TextEncoder encoder(mCharset);
    if (encoder.isValid())
        return encoder;
    else
        return TextEncoder::encoderForSystem();
}

double Exporter::fontPointSize() const
{
    if (mFont.pixelSize() > 0)
        return pixelToPoint(mFont.pixelSize());
    if (mFont.pointSizeF() > 0)
        return mFont.pointSizeF();
    return 10.0;
}

void Exporter::insertData(int pos, const QString &text)
{
    if (!text.isEmpty()) {
        mText.insert(pos,text);
    }
}

QString Exporter::replaceReservedChars(const QString &token)
{
    if (token.isEmpty())
        return "";
    QString result;
    result.reserve(token.size());
    for (QChar ch:token) {
        auto replacement = mReplaceReserved.constFind(ch);
        if (replacement != mReplaceReserved.constEnd())
            result += replacement.value();
        else
            result += ch;
    }
    return result;
}

static QColor ValidatedColor(const QColor& color, const QColor& defaultColor) {
    if (color.isValid())
        return color;
    else
        return defaultColor;
}

void Exporter::setTokenAttribute(const PaintHighlightToken &token)
{
    QColor background = ValidatedColor(token.background, mBackgroundColor);
    QColor foreground = ValidatedColor(token.foreground, mForegroundColor);
    if (mFirstAttribute) {
        mFirstAttribute = false;
        mLastBG = background;
        mLastFG = foreground;
        mLastStyle = token.style;
        formatBeforeFirstAttribute(
                    mUseBackground && (mLastBG != mBackgroundColor),
                    mLastFG != mForegroundColor, token.style);
    } else {
        bool changedBG = mUseBackground && (mLastBG != background);
        bool changedFG = (mLastFG != foreground);
        if (changedBG || changedFG ||  (mLastStyle != token.style)) {
            // which font style bits are to reset?
            FontStyles changedStyles = mLastStyle & ~(token.style);
            formatAttributeDone(changedBG, changedFG, changedStyles);
            // which font style bits are to set?
            changedStyles = token.style & ~(mLastStyle);
            mLastBG = background;
            mLastFG = foreground;
            mLastStyle = token.style;
            formatAttributeInit(changedBG, changedFG, changedStyles);
        }
    }
}

QString Exporter::getStartLineNumberString(int startLine, int endLine)
{
    Q_UNUSED(startLine)
    Q_UNUSED(endLine)
    return QString();
}

QString Exporter::getLineNumberString(int line)
{
    Q_UNUSED(line)
    return QString();
}

QString Exporter::getEndLineNumberString(int startLine, int endLine)
{
    Q_UNUSED(startLine);
    Q_UNUSED(endLine);
    return QString();
}

QByteArray Exporter::buffer() const
{
    TextEncoder encoder = getEncoder();
    auto [_, encoded] = encoder.encode(mText);
    return encoded;
}

const QString &Exporter::text() const
{
    return mText;
}

bool Exporter::exportLineNumber() const
{
    return mExportLineNumber;
}

void Exporter::setExportLineNumber(bool newExportLineNumber)
{
    mExportLineNumber = newExportLineNumber;
}

bool Exporter::recalcLineNumber() const
{
    return mRecalcLineNumber;
}

void Exporter::setRecalcLineNumber(bool newRecalcLineNumber)
{
    mRecalcLineNumber = newRecalcLineNumber;
}

bool Exporter::lineNumberStartFromZero() const
{
    return mLineNumberStartFromZero;
}

void Exporter::setLineNumberStartFromZero(bool newLineNumberStartFromZero)
{
    mLineNumberStartFromZero = newLineNumberStartFromZero;
}

QColor Exporter::lineNumberColor() const
{
    return mLineNumberColor;
}

void Exporter::setLineNumberColor(const QColor &newLineNumberColor)
{
    mLineNumberColor = newLineNumberColor;
}

QColor Exporter::lineNumberBackgroundColor() const
{
    return mLineNumberBackgroundColor;
}

void Exporter::setLineNumberBackgroundColor(const QColor &newLineNumberBackgroundColor)
{
    mLineNumberBackgroundColor = newLineNumberBackgroundColor;
}

QByteArray Exporter::clipboardFormat()
{
    return mClipboardFormat;
}

FormatTokensHandler Exporter::onFormatTokens() const
{
    return mOnFormatTokens;
}

void Exporter::setOnFormatTokens(const FormatTokensHandler &onFormatTokens)
{
    mOnFormatTokens = onFormatTokens;
}

QString Exporter::lineBreak()
{
    switch(mFileEndingType) {
    case NewlineType::Unix:
        return "\n";
    case NewlineType::Windows:
        return "\r\n";
    case NewlineType::MacOld:
        return "\r";
    }
    return "\n";
}

}
