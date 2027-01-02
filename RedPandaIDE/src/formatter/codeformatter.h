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
#ifndef CODE_FORMATTER_H
#define CODE_FORMATTER_H

#include <QString>
#include <QHash>
#include <QVector>
#include <array>
#include <memory>

class CppParser;
#include <qsynedit/document.h>

namespace CodeFormat {

enum class BraceWrap { Attach, Break };
enum class ReflowMode { KeepUserBreaks, ReflowToColumnLimit };
enum class PointerAlign { LeftStar, MiddleStar, RightStar }; // int* p / int * p / int *p

// Three-state inline spacing option: keep original, force spaces or remove spaces.
enum class SpaceMode : uint8_t { Keep = 0, Space = 1, NoSpace = 2 };
// Preprocessor directive indentation: keep unchanged / before '#' / after '#' / flush '#'.
// None = keep directive whitespace unchanged (PPDIS_Leave); BeforeHash/AfterHash indent by
// conditional nesting; FlushLeft forces '#' to column 0 without touching text after '#' (PPDIS_None).
enum class PreprocessorIndentMode : uint8_t { None = 0, BeforeHash = 1, AfterHash = 2, FlushLeft = 3 };
// Single-line layout policy for blocks / short functions; control statement bodies also allow
// merging only if-without-else bodies.
enum class ShortLineRule : uint8_t { Keep = 0, Expand = 1, Merge = 2 };
enum class ShortStatementRule : uint8_t { Keep = 0, Expand = 1, Merge = 2, MergeIfNoElse = 3 };
enum class CtorInitBreak : uint8_t { Keep = 0, BeforeColon = 1, BeforeComma = 2, AfterColon = 3 };
enum class AccessBlankBefore : uint8_t { Keep = 0, BeforeEachExceptFirst = 1, Remove = 2 };

// Blank-line rule applied after a definition's closing anchor (types anchor after
// their terminating ';', functions/namespaces/extern blocks after closing '}').
enum class AfterDefBlankMode : uint8_t { Keep = 0, Ensure = 1, Remove = 2 };

enum class DefBlankCategory : size_t {
    Function = 0,  // non-lambda function bodies
    Type,          // type definitions as one family: class / struct / union / enum
    Namespace,     // named or anonymous namespace
    ExternBlock,   // extern "C" etc. linkage blocks
    Count
};

struct BraceWrapRules {
    BraceWrap function = BraceWrap::Attach;
    BraceWrap control = BraceWrap::Attach;
    BraceWrap namespace_ = BraceWrap::Attach;
    BraceWrap extern_ = BraceWrap::Attach;
    BraceWrap class_ = BraceWrap::Attach;
    BraceWrap enum_ = BraceWrap::Attach;
    BraceWrap else_ = BraceWrap::Attach;
    BraceWrap catch_ = BraceWrap::Attach;
};

struct FormatOptions {
    QString presetName = QStringLiteral("Red Panda");
    bool preserveBraces = true;
    BraceWrapRules braceWrap;
    bool indentFromEditor = true;
    bool useTabs = false;
    int indentWidth = 4;
    int tabWidth = 4;
    int continuationIndent = 4;
    bool alignAfterOpenBracket = true;
    bool alignConsecutiveAssignments = false; // align '=' columns across adjacent assignment lines
    // Access label columns relative to the enclosing 'class' keyword's column
    // (0 = flush with class, 1 = one space in as in Google style).
    int accessModifierIndent = 0;
    bool indentNamespaces = false;
    bool indentClasses = true;
    bool indentSwitchCase = true;
    PreprocessorIndentMode preprocessorIndent = PreprocessorIndentMode::None;
    int columnLimit = 100;
    ReflowMode reflowMode = ReflowMode::KeepUserBreaks;
    bool breakBeforeBinaryOperators = false;
    PointerAlign pointerAlignment = PointerAlign::LeftStar;
    SpaceMode spaceBeforeParenControl = SpaceMode::Space;
    SpaceMode spaceInsideParens = SpaceMode::NoSpace;
    SpaceMode spaceBeforeInitListBrace = SpaceMode::NoSpace;
    SpaceMode spaceInsideInitBrace = SpaceMode::NoSpace;
    SpaceMode spaceAroundBinaryOps = SpaceMode::Space;
    SpaceMode spaceAfterComma = SpaceMode::Space;
    ShortLineRule shortBlockRule = ShortLineRule::Keep;         // control block braces
    ShortStatementRule shortStatementRule = ShortStatementRule::Keep; // unbraced control bodies
    ShortLineRule shortFunctionRule = ShortLineRule::Keep;      // function bodies
    CtorInitBreak ctorInitBreak = CtorInitBreak::Keep;
    bool breakAfterReturnType = false;                          // function definitions
    AccessBlankBefore accessBlankBefore = AccessBlankBefore::Keep;
    bool useParserSemantics = true;
    // Compress runs of blank lines between code tokens to at most maxBlankLines (1..10).
    bool compressBlankLines = false;
    int maxBlankLines = 1;
    // Per-category rule after definitions; default Keep leaves boundaries untouched.
    std::array<AfterDefBlankMode, size_t(DefBlankCategory::Count)> afterDefBlank{};

    static FormatOptions defaults();
    static FormatOptions presetLLVM();
    static FormatOptions presetGoogle();
    static FormatOptions presetAllman();
    static FormatOptions presetAttach();
    static FormatOptions presetLinux();
    static FormatOptions presetStroustrup();
    static FormatOptions presetMozilla();
    static FormatOptions presetWebKit();
    static FormatOptions presetMicrosoft();
};

struct LineRange {
    int startLine = 0;
    int endLine = -1; // 0-based inclusive range; endLine < startLine means full document
};

struct LineTokensInput {
    QString text;
    QVector<QSynedit::LineToken> tokens;
    bool tokensComplete = true;
};

// Value-only semantic hints extracted by the caller (e.g. from a frozen CppParser).
// Keys are hintKey(line, ch) in LineTokensInput line/column coordinates.
enum class HintBraceKind : uint8_t { Function = 1, Control = 2, Namespace = 3, Extern = 4, Class = 5, Enum = 6, InitList = 7 };

inline qint64 hintKey(int line, int ch)
{
    return (qint64(line) << 32) | quint32(ch);
}

struct SemanticHints {
    QHash<qint64, uint8_t> braceKinds;     // value = HintBraceKind for '{' tokens
    QHash<qint64, bool> identifierIsType;  // true = type name, false = value/expression identifier
};

// Replacement range with QSynedit::CharPos (.line, .ch); newText newlines use '\n'.
struct TextReplacement {
    QSynedit::CharPos from;
    QSynedit::CharPos to;
    QString newText;
};

struct FormatRequest {
    QVector<LineTokensInput> lines;
    LineRange lineRange;
    FormatOptions options;
    const SemanticHints *hints = nullptr;
};

// Applies shared indent settings (document style or global new-file default) onto
// FormatOptions. For Tab indentation one indent step equals tabWidth columns, matching
// CppIndenter's indentStepWidth() and genSpaces()/indentString() conversion.
void applyIndentSettings(FormatOptions &opt, bool useTabs, int indentWidth, int tabWidth);

// Runs the token-stream FSM over supplied line contents and token lists. Edits only
// cover whitespace between non-whitespace tokens; non-whitespace tokens never change.
QVector<TextReplacement> formatLines(const FormatRequest &req);
// Best-effort hints from CppParser::statementList(); freezes the parser internally
// (unfreezing on scope exit) and returns empty hints if parser is null or busy.
// Caller must only pass hints built for matching current document content.
SemanticHints buildParserSemanticHints(std::shared_ptr<CppParser> parser,
                                       const QString &fileName,
                                       const QVector<LineTokensInput> &lines);
// Fill identifierIsType hints for identifiers immediately before '*'/'&'/'&&' inside
// range (indices into 'lines') by evaluating the identifier or qualified chain
// (e.g. A::B) with CppParser::evalExpression. Works on unparsed/edited lines and is
// non-blocking (parser eval/scope APIs return immediately when a parse is running).
// Evaluates at most maxQueries expressions per call.
void buildExprTypeHints(std::shared_ptr<CppParser> parser, const QString &fileName,
                        const QVector<LineTokensInput> &lines, int lineOffset,
                        const LineRange &range, SemanticHints &hints, int maxQueries = 64);
// Convenience helper for standalone snippets (e.g. settings preview): scans text
// with a fresh CppSyntaxer into contiguous LineTokensInput rows.
QVector<LineTokensInput> scanTextForFormat(const QString &text);

QString applyReplacementsToLines(const QVector<LineTokensInput> &lines,
                                 const QVector<TextReplacement> &edits);

}
#endif // CODE_FORMATTER_H
