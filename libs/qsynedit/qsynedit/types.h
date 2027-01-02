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
#ifndef QSYNEDIT_TYPES_H
#define QSYNEDIT_TYPES_H

#include <QIcon>
#include <QColor>
#include <QList>
#include <QVector>
#include <QFlags>
#include <memory>
#include <QDebug>

namespace QSynedit {

enum class SelectionMode {Normal, Column};

/**
 * @brief kinds of line-level content changes recorded in a DocumentChangeSet
 */
enum class DocumentChangeKind {
    SetLine,    // line content replaced: line = first line, count = number of lines
    Insert,     // count lines inserted at line
    Delete,     // count lines deleted at line
    Move        // one line moved: line = from, count = to
};

struct DocumentChange {
    DocumentChangeKind kind;
    int line;
    int count;
    int startCh = 0;
    int endCh = 0;
    bool wholeLine = false;
};

/**
 * @brief ordered list of line-level changes accumulated in one document
 * update batch, emitted via Document::contentChanged at the outermost
 * endUpdate. Entries are coalesced when adjacent (see Document::recordChange).
 *
 * Consumers must treat the entries as plain facts and only do idempotent,
 * fact-driven maintenance in response (see design doc chapter 6).
 */
using DocumentChangeSet = QList<DocumentChange>;

enum class EditCaretType {
    VerticalLine=0, HorizontalLine=1, HalfBlock=2, Block=3
};

enum class ScrollStyle {
    None, OnlyHorizontal, OnlyVertical, Both
};

enum class CodeBlockKind {
    Code,
    Preprocessor,
    Comment
};

enum class BlankLineIndentGuideMode {
    PreviousNonBlank = 0,
    FollowNonBlankLineStart = 1,
    OwnIndent = 2,
    Hide = 3
};

enum class IndentStyleType {
    Tab,
    Spaces
};

enum class InputFormatAction {
    AutoIndent = 0,
    AutoFormat = 1,
    KeepUnchanged = 2
};

struct InputFormatOptions {
    // Interactive auto-indent / auto-format triggers. Each scenario has its own
    // enable flag and action; they do not share a single master action.
    bool onEnter = true;
    InputFormatAction enterAction = InputFormatAction::AutoFormat;
    bool onPaste = true;
    InputFormatAction pasteAction = InputFormatAction::AutoFormat;
    bool onDrop = true;
    InputFormatAction dropAction = InputFormatAction::AutoIndent;
    bool onBraceHash = true;     // typing '{', '}' or '#'
    InputFormatAction braceHashAction = InputFormatAction::AutoIndent;
    bool onColon = true;         // typing ':'
    InputFormatAction colonAction = InputFormatAction::AutoIndent;
    bool onStar = true;          // typing '*'
    InputFormatAction starAction = InputFormatAction::AutoIndent;
};

enum class ProgrammingLanguage {
    DecideBySuffix,
    Composition,
    Assembly,
    GNU_Assembly,
    NetwideAssembly,
    CPP,
    GLSL,
    Makefile,
    LUA,
    XMAKE,
    Custom,
    Textfile,
    Unknown
};

enum StatusChange {
    None = 0,
    AllCleared = 0x0001,
    CaretX = 0x0002,
    CaretY = 0x0004,
    LeftPos = 0x0008,
    TopPos = 0x0010,
    InsertMode = 0x0020,
    ModifyChanged = 0x0040,
    Selection = 0x0080,
    ReadOnlyChanged = 0x0100,
    Modified = 0x0200,
    Custom0  = 0x0400,
    Custom1  = 0x0800,
    Custom2  = 0x1000,
    Custom3  = 0x2000,
    Custom4  = 0x4000,
    Custom5  = 0x8000,
    FileLoaded = 0x10000,
    // Additive flag (independent of Modified, never exclusive with it): this batch
    // replaced text on multiple distinct lines or moved lines.
    MultiLineModified = 0x20000,
};


struct CharPos {
    int ch; // starts from 0
    int line; // starts from 0

    CharPos(): ch{-1}, line{-1} {}
    CharPos(const CharPos &pos): ch{pos.ch}, line{pos.line} {}
    constexpr CharPos(int ch_, int line_) : ch{ch_}, line{line_} {}

    const CharPos& operator=(const CharPos &pos) {
        ch=pos.ch;
        line=pos.line;
        return *this;
    };

    bool operator==(const CharPos& pos) const;
    bool operator>=(const CharPos& pos) const;
    bool operator>(const CharPos& pos) const;
    bool operator<(const CharPos& pos) const;
    bool operator<=(const CharPos& pos) const;
    bool operator!=(const CharPos& pos) const;

    bool isValid() const { return ch>=0 && line >=0; }
};

QDataStream &operator<<(QDataStream &out, const CharPos &data);

QDataStream &operator>>(QDataStream &in, CharPos &data);

QDebug operator<<(QDebug dbg, const CharPos& data);

// Position on the document's display canvas (the whole document as one
// big image). Both fields are 0-based canvas pixels and include content
// scrolled off above the viewport. X is segment-relative under word wrap
// and line-absolute without it; Y crosses all visible segments.
struct VisualPos {
    int x;
    int y;
};

enum FontStyle {
    fsNone = 0,
    fsBold = 0x0001,
    fsItalic = 0x0002,
    fsUnderline = 0x0004,
    fsStrikeOut = 0x0008
};

Q_DECLARE_FLAGS(FontStyles,FontStyle)

Q_DECLARE_OPERATORS_FOR_FLAGS(FontStyles)

class TokenAttribute;
using PTokenAttribute = std::shared_ptr<TokenAttribute>;
enum class TokenType;

struct PaintHighlightToken {
    int ch;
    QString text;
    PTokenAttribute attr;
    TokenType tokenType;
    FontStyles style;
    QColor foreground;
    QColor background;
};
using PaintHighlightTokenList = QVector<PaintHighlightToken>;

enum class EditingAreaType {
  eatRectangleBorder,
  eatWaveUnderLine,
  eatUnderLine
};

struct EditingArea {
    int beginX;
    int endX;
    QColor color;
    EditingAreaType type;
};


using PEditingArea = std::shared_ptr<EditingArea>;
using EditingAreaList = QList<PEditingArea>;
using PEditingAreaList = std::shared_ptr<EditingAreaList>;

bool isAssemblyLanguage(ProgrammingLanguage lang);
}

Q_DECLARE_METATYPE(QSynedit::CharPos);

#endif // TYPES_H
