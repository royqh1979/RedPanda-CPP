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
#ifndef QSYNEDIT_H
#define QSYNEDIT_H

#include <QAbstractScrollArea>
#include <QCursor>
#include <QDateTime>
#include <QFrame>
#include <QColor>
#include <QSet>
#include <QVector>
#include <QStringList>
#include <QTimer>
#include <QElapsedTimer>
#include <QWidget>
#include <QFile>
#include <QWaitCondition>
#include <functional>
#include "gutter.h"
#include "qt_utils/utils.h"
#include "codefolding.h"
#include "document.h"
#include "glyphcalculator.h"
#include "rowindex.h"
#include "types.h"
#include "keystrokes.h"
#include "searcher/documentsearchsession.h"
#include "syntaxer/syntaxer.h"
#include "formatter/indenter.h"

namespace QSynedit {

Q_DECLARE_FLAGS(StatusChanges, StatusChange)
Q_DECLARE_OPERATORS_FOR_FLAGS(StatusChanges)

enum class StateFlag  {
    HScrollbarChanged             = 0x0001,
    VScrollbarChanged             = 0x0002,
    DblClicked                    = 0x0004,
    WaitForDragging               = 0x0008,
    EnsureCaretVisible            = 0x0010,
    EnsureCaretVisibleForceMiddle = 0x0020,
};
Q_DECLARE_FLAGS(StateFlags,StateFlag)

Q_DECLARE_OPERATORS_FOR_FLAGS(StateFlags)

enum class EditorOption {
    AltSetsColumnMode =     0x00000001, //Holding down the Alt Key will put the selection mode into columnar format
    AutoIndent =            0x00000002, //Will auto calculate the indent when input
    LigatureSupport =       0x00000004, //Support ligaures in fonts like fira code
    DragDropEditing =       0x00000008, //Allows you to select a block of text and drag it within the document to another location
    DropFiles =             0x00000010, //Allows the editor accept OLE file drops
    EnhanceHomeKey =        0x00000020, //enhances home key positioning, similar to visual studio
    EnhanceEndKey =         0x00000040, //enhances End key positioning, similar to JDeveloper
    GroupUndo =             0x00000080, //When undoing/redoing actions, handle all continous changes of the same kind in one call instead undoing/redoing each command separately
    HalfPageScroll =        0x00000100, //When scrolling with page-up and page-down commands, only scroll a half page at a time
    AutoHideScrollbars =    0x00000200, //if enabled, then the scrollbars will only show when necessary.  If you have ScrollPastEOL, then it the horizontal bar will always be there (it uses MaxLength instead)
    KeepCaretX =            0x00000400 , //When moving through lines w/o Cursor Past EOL, keeps the X position of the cursor
    RightMouseMovesCursor=  0x00000800, //When clicking with the right mouse for a popup menu, move the cursor to that location
//    ScrollByOneLess =       0x00001000, //Forces scrolling to be one less
    ScrollPastEof =         0x00002000, //Allows the cursor to go past the end of file marker
    ScrollPastEol =         0x00004000, //Allows the cursor to go past the last character into the white space at the end of a line
    InvertMouseScroll =     0x00008000, //Shows the special Characters
//  SpecialLineDefaultFg = 0x00010000, //disables the foreground text color override when using the OnSpecialLineColor event
    TabIndent =             0x00020000, //When active <Tab> and <Shift><Tab> act as block indent, unindent when text is selected
    ShowRainbowColor    =   0x00080000,
    SelectWordByDblClick =  0x00100000,
    ShowLeadingSpaces =     0x00200000,
    ShowTrailingSpaces =    0x00400000,
    ShowInnerSpaces =       0x00800000,
    ShowLineBreaks =        0x01000000,
    ForceMonospace =        0x02000000,
    WordWrap =              0x04000000, //wrap long lines at the viewport's text width (per-view; disables horizontal scrolling)
};

Q_DECLARE_FLAGS(EditorOptions, EditorOption)

Q_DECLARE_OPERATORS_FOR_FLAGS(EditorOptions)

enum class SearchAction {
    Replace,
    ReplaceAll,
    ReplaceAndExit,
    Skip,
    Exit
};

using SearchMatchedProc = std::function<SearchAction(const QString& sFound,
    const QString& sReplace, const CharPos& pos, int wordLen)>;
using SearchConfirmAroundProc = std::function<bool ()>;

struct ReplacementResult {
    CharPos caret;
    CharPos selectionBegin;
    CharPos selectionEnd;
    CharPos scopeEnd;
};

struct GlyphPostionsListCache {
    QString str;
    PackedIntList glyphCharList;
    PackedIntList glyphPositionList;
    int strWidth;
};

/**
 * @brief font-dependent per-line display metrics
 *
 * Computed lazily (at paint time with the styled per-token fonts, or on
 * demand with the view's base font) and cached by the view, keyed by the
 * document line's seq. The document only holds font-independent data.
 */
// word-wrap layout of one buffer line: the line is broken into
// segmentStartChars.size() display segments. Both lists are parallel;
// segmentStartXs are the segments' absolute start x in the line's glyph
// space (with per-token styled fonts, so painting and wrapping agree).
struct WrapLayout {
    // segmentStartChars and segmentStartXs start as a COW-shared {0} QVector
    // so 1-segment lines allocate no segment array heap blocks; appending a
    // second segment detaches via QVector implicit sharing.
    QVector<int> segmentStartChars;   // first entry is always 0
    QVector<int> segmentStartXs;      // parallel to segmentStartChars
    // per-glyph pixel positions with the SAME (styled) measurement as the
    // segment boundaries, so caret x positions never depend on whether the
    // painter has run: no base-font/styled-font mismatch. Values are in
    // [0, totalWidth]: packed 2B in PackedIntList and auto-widened to 4B on
    // append if x exceeds 65535 (usually decided by totalWidth).
    PackedIntList glyphStartXList;
    int totalWidth = 0;
    // true = computed with the base (unstyled) font (short path);
    // false = exact per-token styled metrics (long path or painter writeback)
    bool isTemp = true;
};

// a batch of background-computed wrap layouts, posted to the view by a
// WrapLayoutJob. contentVersion lets the view reject results for lines
// that were edited after the job started.
struct WrapLayoutBatch {
    int generation = 0;
    int contentVersion = 0;
    PDocument document;
    QHash<size_t, WrapLayout> layouts;
    // seq -> line index at compute time (validated against the seq when
    // applied, since lines may have shifted since)
    QHash<size_t, int> lines;
    bool finished = false;
    // the job aborted early because the document was modified mid-computation:
    // a pure control signal (no layouts delivered), the view must reschedule
    bool aborted = false;
};

class WrapLayoutJob;
// shared between the view and its in-flight WrapLayoutJobs: the view's
// destructor sets viewDead (cancel) and then waits on jobsDone for the
// workers to exit (cancel-and-join), so no worker ever outlives the view
struct WrapJobSharedState {
    QMutex mutex;
    QWaitCondition jobsDone;
    bool viewDead = false;
    int jobsInFlight = 0;
    int latestGeneration = -1;
    // document contentVersion at the last schedule: a job started before a
    // content change is doomed to abort early, so a new schedule must not be
    // deduplicated against it
    int latestContentVersion = -1;
};
using PWrapJobSharedState = std::shared_ptr<WrapJobSharedState>;


class QSynEdit;
using PSynEdit = std::shared_ptr<QSynEdit>;

class TokenAttribute;
using PTokenAttribute = std::shared_ptr<TokenAttribute>;
using PaintHighlightTokensPreparer = std::function<void(int, PaintHighlightTokenList&)>;

class Document;
using PDocument = std::shared_ptr<Document>;
struct SyntaxState;
using PSyntaxState = std::shared_ptr<SyntaxState>;
class Syntaxer;
using PSyntaxer = std::shared_ptr<Syntaxer>;
class UndoList;
class RedoList;
using PUndoList = std::shared_ptr<UndoList>;
using PRedoList = std::shared_ptr<RedoList>;

enum class ChangeReason;

class QSynEdit : public QAbstractScrollArea
{
    Q_OBJECT
public:
    enum  class CharType {
        SpaceChar,
        NonSpaceChar
    };
    explicit QSynEdit(QWidget* parent=nullptr);
    ~QSynEdit() override;
    QSynEdit(const QSynEdit&)=delete;
    QSynEdit& operator=(const QSynEdit&)=delete;


    int lineCount() const;
    /**
     * Returns how many rows are there in the editor
     * @return
     */
    int displayLineCount() const;

    /**
     * @brief displayX
     * @return
     */
    VisualPos displayXY() const {
        return bufferToDisplayPos(caretPos());
    }
    int displayX() const {
        return displayXY().x;
    }
    int displayY() const {
        return displayXY().y;
    }
    CharPos caretPos() const {
        return CharPos{caretCh(),caretLine()};
    }
    int caretCh() const {
        return mCaretCh;
    }
    int caretLine() const {
        return mCaretLine;
    }

    void invalidateGutter();
    void invalidateGutterLine(int line);
    void invalidateGutterLines(int startLine, int endLine);

    int yposToRow(int y) const {
        return std::max(0, (y + mTopPos) / mTextHeight);
    }

    VisualPos pixelsToNearestGlyphPos(int x, int y) const;
    VisualPos pixelsToGlyphPos(int x, int y) const;
    QPoint displayCoordToPixels(const VisualPos& coord) const;
    VisualPos bufferToDisplayPos(const CharPos& p) const;
    CharPos displayToBufferPos(const VisualPos& p) const;

    int leftSpaces(const QString& lineText) const;
    QString genSpaces(int charCount) const;
    int charToGlyphLeft(int line, int ch) const;
    int charToGlyphLeft(int line, const QString& s, int ch) const;
    int xposToGlyphStartChar(int line, int xpos) const;
    int xposToGlyphStartChar(int line, const QString& s, int xpos) const;
    int xposToGlyphLeft(int line, int xpos) const;
    //int xposToGlyphRight(int line, int xpos) const;
    int stringWidth(const QString& lineText, int left) const;
    // font-dependent line metrics (this view's font; cached per line):
    int lineWidth(int line) const;
    int lineWidth(int line, const QString &newText) const;
    // -1: the longest line is unknown (metrics incomplete, e.g. right after
    // a font change; re-established once the background layout sweep
    // finishes)
    int maxLineWidth() const;
    PackedIntList glyphStartXList(int line) const;
    int glyphStartX(int line, int glyphIdx) const;
    int glyphWidth(int line, int glyphIdx) const;
    int glyphWidth(const QString &glyph, int left) const;
    int xposToGlyphIndex(int line, int xpos) const;
    int charToGlyphStartX(int line, int charPos) const;
    int charToGlyphStartX(int line, const QString &newStr, int charPos) const;
    int spaceWidth() const;
    int getLineIndent(const QString& lineText) const;
    int rowToLine(int row) const;
    int lineToRow(int line) const;
    // word-wrap segment mapping (when WordWrap is off, a line has exactly
    // one segment and these reduce to rowToLine/lineToRow)
    void rowToLineSegment(int row, int &line, int &segment) const;
    int lineSegmentToRow(int line, int segment) const;
    int wrapWidth() const;
    int wrapSegmentCount(int line) const;
    int wrapSegmentOfChar(int line, int ch) const;
    int wrapSegmentEndChar(int line, int segment) const;
    const WrapLayout &wrapLayout(int line) const;
    // (line, char) <-> (line, segment, segment-relative pixel x):
    // per-line conversions, no global-row computation
    void charToSegmentCoord(int line, int ch, int &segment, int &x) const;
    int segmentCoordToChar(int line, int segment, int x) const;
    // segment stepping for window-relative navigation (used by the
    // painter's row loops). Boundary contract: inputs are clamped to valid
    // ranges first; the functions return false at the document start/end
    // and leave the position at the clamped boundary segment; hidden
    // (folded) lines are skipped
    bool advanceLineSegment(int &line, int &segment) const;
    bool retreatLineSegment(int &line, int &segment) const;
    void setDefaultKeystrokes();
    void setExtraKeystrokes();
    void invalidateLine(int line);
    void invalidateLines(int startLine, int endLine);
    void invalidateSelection();
    void invalidateRect(const QRect& rect);
    void invalidate();
    bool selAvail() const;
    bool hasSelContent() const;
    QString wordAtCursor() const;
    QString tokenAt(const CharPos& XY) const;

    QChar charAt(const CharPos& pos) const;

    bool inSelection(const CharPos& pos) const;
    CharPos findNextChar(const CharPos &pos, CharType type) const;
    CharPos findPrevChar(const CharPos &pos, CharType type) const;
    CharPos nextSpaceChar(const CharPos &pos) const { return findNextChar(pos, CharType::SpaceChar); }
    CharPos nextNonSpaceChar(const CharPos &pos) const { return findNextChar(pos, CharType::NonSpaceChar); }
    CharPos prevSpaceChar(const CharPos &pos) const { return findPrevChar(pos, CharType::SpaceChar); }
    CharPos prevNonSpaceChar(const CharPos &pos) const { return findPrevChar(pos, CharType::NonSpaceChar); }

    bool inWord(const CharPos& pos) const;

    CharPos getTokenBegin(const CharPos& pos) const;
    CharPos getTokenEnd(const CharPos& pos) const;

    CharPos prevWordBegin(CharPos pos) const;
    CharPos prevWordEnd(const CharPos &pos) const;
    CharPos nextWordBegin(const CharPos & pos) const;
    CharPos nextWordEnd(const CharPos &pos) const;
    CharPos fileBegin() const { return CharPos{0,0}; }
    CharPos fileEnd() const;
    CharPos lineBegin(int line) const;
    CharPos lineEnd(int line) const;

    bool getContainingBlockStart(const CharPos &pos, CharPos &blockStart) const;
    bool getContainingBlockEnd(const CharPos &pos, CharPos &blockEnd) const;

    //Caret
    void showCaret();
    void hideCaret();
    void setCaretCh(int ch) {
        setCaretPos({ch,mCaretLine});
    }
    void setCaretLine(int line) {
        setCaretPos({mCaretCh,line});
    }
    void setCaretPos(const CharPos& pos);
    void setCaretPosCentered(const CharPos& pos);
    void setCaretAndSelection(const CharPos& posCaret,
                              const CharPos& posSelBegin,
                              const CharPos& posSelEnd);

    bool inputMethodOn() const {
        return !mInputPreeditString.isEmpty();
    }

    void collapseAll();
    void unCollpaseAll();
    void uncollapseAroundLine(int line);
    bool collapse(int fromLine, int toLine);
    bool uncollapase(int fromLine, int toLine);
#ifdef QSYNEDIT_TEST
    int codeBlockCount() const;
    bool hasCodeBlock(int fromLine, int toLine) const; // for testing
    int subBlockCounts(int fromLine, int toLine) const;
    bool isCollapsed(int fromLine, int toLine) const;
    // (fromLine, toLine, collapsed) snapshot of the whole fold list, for
    // differential tests of partialScanCodeBlocks()
    QList<std::tuple<int,int,bool>> foldRangesForTest() const;
    // full (non-incremental) fold rescan, as the reference for
    // partialScanCodeBlocks()
    void fullRescanCodeBlocksForTest() { rescanCodeBlocks(); }
#endif
    PCodeBlock foldHidesLine(int line);
    void setSelLength(int len);
    void setSelText(const QString& text);

    void replaceLine(int line, const QString& lineText) { processCommand(EditCommand::ReplaceLine, line, lineText);};
    // Replace content of lines [firstLine, lastLine] (no trailing newline) without
    // auto-indent; merges into the caller's outer beginEditing undo block.
    void replaceLineSpan(int firstLine, int lastLine, const QString &newText);

    int searchReplace(const QString& searchText, const QString& replaceWith,
                      const CharPos & scopeBegin,
                      const CharPos & scopeEnd,
                      CharPos& newScopeEnd,
                      SearchOptions options,
               Searcher *searchEngine,  SearchMatchedProc matchedCallback = nullptr,
                      SearchConfirmAroundProc confirmAroundCallback = nullptr);
    std::optional<ReplacementResult> replaceMatch(
            const DocumentMatch &match, const QString &replacement);
    int replaceAll(DocumentSearchSession &session, const QString &replacement);

    int maxScrollWidth() const;
    int maxScrollHeight() const;

    bool getTokenAttr(const CharPos& pos, QString& token,
      PTokenAttribute& attr, TokenType *tokenType = nullptr) const;
    bool getTokenAttr(const CharPos& pos, QString& token,
      PTokenAttribute& attr, PSyntaxState &syntaxState,
      TokenType *tokenType = nullptr) const;
    bool getTokenAttr(const CharPos& pos, QString& token,
      int &start, PTokenAttribute& attr, TokenType *tokenType = nullptr) const;
    bool getTokenAttr(const CharPos& pos, QString& token,
      int &start, PTokenAttribute& attr, PSyntaxState &syntaxState,
      TokenType *tokenType = nullptr) const;
    void beginEditing();
    void endEditing();
    bool editing() const {return mEditingCount!=0;} // for testing
    void addCaretToUndo();
    void addLeftTopToUndo();
    void addSelectionToUndo();

    void processCommand(EditCommand command, QVariant commandData=QVariant(),QVariant extraCommandData=QVariant());


    //Commands
    void trimTrailingSpaces() { processCommand(EditCommand::TrimTrailingSpaces); }
    void clear() { processCommand(EditCommand::ClearAll); }

    virtual void cutToClipboard() { processCommand(EditCommand::Cut);}
    virtual void copyToClipboard() { processCommand(EditCommand::Copy);}
    virtual void pasteFromClipboard() { processCommand(EditCommand::Paste);}
    void pasteFromClipboardKeepOriginal() { doPasteFromClipboard(true); }
    virtual void undo()  { processCommand(EditCommand::Undo);}
    virtual void redo()  { processCommand(EditCommand::Redo);}
    virtual void zoomIn()  { processCommand(EditCommand::ZoomIn);}
    virtual void zoomOut()  { processCommand(EditCommand::ZoomOut);}
    virtual void selectAll() {
        processCommand(EditCommand::SelectAll);
    }
    virtual void selectWord() {
        processCommand(EditCommand::SelWord);
    }
    virtual void tab() { processCommand(EditCommand::Tab);}
    virtual void shifttab() { processCommand(EditCommand::ShiftTab);}
    virtual void toggleComment() { processCommand(EditCommand::ToggleComment);}
    virtual void toggleBlockComment() { processCommand(EditCommand::ToggleBlockComment);}
    virtual void matchBracket() { processCommand(EditCommand::MatchBracket);}
    virtual void moveSelUp(){ processCommand(EditCommand::MoveSelUp);}
    virtual void moveSelDown(){ processCommand(EditCommand::MoveSelDown);}

    virtual CharPos getMatchingBracket();
    virtual CharPos getMatchingBracket(const CharPos &pos);
    void startParseLine(Syntaxer *syntaxer, int lineIndex) const;
    void startParseLine(Syntaxer *syntaxer, int lineIndex, const QString lineText) const;

    QStringList content();
    QString text();

    CharPos ensureCharPosValid(const CharPos& pos) const;
    CharPos ensureCaretPosValid(const CharPos& pos) const;
    bool validLine(int line) const;
    bool validInDoc(int line, int ch) const;
    bool validCaretPos(const CharPos &pos) const;
    bool validInDoc(const CharPos& pos) const { return validInDoc(pos.line, pos.ch); }
    bool validGlyphStart(const CharPos& pos) const;
    bool getPositionOfMouse(CharPos& pos) const;
    bool getLineOfMouse(int& line) const;
    bool pointToCharLine(const QPoint& point, CharPos& pos) const;
    bool pointToLine(const QPoint& point, int& line) const;
    bool isIdentChar(const QChar& ch) const;
    bool isIdentStartChar(const QChar& ch) const;
    bool isSpaceChar(const QChar& ch) const;

    void setRainbowAttrs(const PTokenAttribute &attr0,
                         const PTokenAttribute &attr1,
                         const PTokenAttribute &attr2,
                         const PTokenAttribute &attr3);

    void updateMouseCursor();

    bool isCaretVisible();

    // setter && getters
    // the anchor: (line, segment) of the content at the viewport top.
    // This is the authoritative top-of-view state; use it for semantic
    // positioning and persistence (pixel offsets are derived from it and
    // are only stable within a session's mapping state)
    int topLine() const;
    int topSegment() const;
    // scroll so that (line, segment) becomes the top row; out-of-range
    // values are clamped, a folded-away line snaps to its fold start
    void setTopLineSegment(int line, int segment);

    int linesInWindow() const;

    int leftPos() const;
    void setLeftPos(int value);

    const CharPos &selBegin() const;
    const CharPos &selEnd() const;
    int selectionBeginLine() const;
    int selectionEndLine() const;

    void clearSelection();
    void setSelBeginEnd(const CharPos &beginPos, const CharPos &endPos);

    SelectionMode activeSelectionMode() const;
    void setActiveSelectionMode(const SelectionMode &value);

    int charWidth() const {
        return mCharWidth;
    }

    int viewWidth() const{
        return clientWidth() - mGutterWidth - 2;
    }

    int gutterWidth() const;
    void setGutterWidth(int value);

    bool modified() const;
    void setModified(bool value, bool skipUndo=false);

    PConstSyntaxer syntaxer() const;
    void setSyntaxer(const PSyntaxer &syntaxer);

    bool useCodeFolding() const;
    void setUseCodeFolding(bool value);

    CodeFoldingOptions & codeFolding();

    void saveToFile(QFile &file, const QByteArray& encoding, QByteArray& realEncoding) const;
    QString displayLineText();
    QString lineText() const;
    QString lineText(int line) const;
    size_t lineSeq(int line) const;
    PSyntaxState lineSyntaxState(int line) const;


    PDocument document() const;
    /**
     * @brief attach this view to a (possibly shared) document.
     *
     * The view's per-view state is reset: caret/selection to the document
     * begin, scroll to top-left, fold ranges rebuilt. The undo/redo
     * histories belong to the document and are inherited as-is; the view's
     * modified status is synced from the shared undo state.
     * The document keeps the font it was constructed with; views sharing a
     * document must use the same font metrics until line metrics move out
     * of Document.
     */
    void setDocument(const PDocument &document);

    void loadFromFile(const QString& filename, const QByteArray& encoding, QByteArray& realEncoding);
    // Undoable whole-content replacement: preserve the initiating view's
    // caret/top anchor and other views' caret/selection coordinates.
    void replaceContent(const QString& newContent);
    // load-style full reset for widget loading: replaces the whole document content,
    // resets the view state and clears the undo history (NOT an undoable edit, does not
    // mark the document modified, and may emit no statusChanged). Never triggers reparse;
    // an owner with a parser must call reparse() explicitly after loadContent if needed.
    void loadContent(const QString& text);
    void loadContent(const QStringList& text);

    QString selText() const;
    QStringList selContent() const;
    int selCount() const;

    QStringList getContent(CharPos startPos, CharPos endPos, SelectionMode mode) const;

    QString lineBreak() const;

    NewlineType getNewlineType() const;
    void setNewlineType(NewlineType type);

    IndentStyleType indentType() const;
    int indentWidth() const;
    void setIndentStyle(IndentStyleType type, int width);
    int indentStepWidth() const;
    void convertIndentation(IndentStyleType type, int width);

    EditorOptions getOptions() const;
    void setOptions(const EditorOptions &value);

    int tabSize() const;
    void setTabSize(int tabSize);
    int tabWidth() const;

    QColor caretColor() const;
    void setCaretColor(const QColor &caretColor);

    QColor activeLineColor() const;
    void setActiveLineColor(const QColor &activeLineColor);

    EditCaretType overwriteCaret() const;
    void setOverwriteCaret(const EditCaretType &overwriteCaret);

    EditCaretType insertCaret() const;
    void setInsertCaret(const EditCaretType &insertCaret);

    Gutter& gutter();

    bool readOnly() const;
    void setReadOnly(bool readOnly);

    void setInsertMode(bool value);
    bool insertMode() const;

    bool canUndo() const;
    bool canRedo() const;

    int textHeight() const;

    const QColor &selectedForeground() const;
    void setSelectedForeground(const QColor &newSelectedForeground);

    const QColor &selectedBackground() const;
    void setSelectedBackground(const QColor &newSelectedBackground);

    int rightEdge() const;
    void setRightEdge(int newRightEdge);

    const QColor &rightEdgeColor() const;
    void setRightEdgeColor(const QColor &newRightEdgeColor);

    bool caretUseTextColor() const;
    void setCaretUseTextColor(bool newCaretUseTextColor);

    const PTokenAttribute &rainbowAttr0() const;

    const PTokenAttribute &rainbowAttr1() const;

    const PTokenAttribute &rainbowAttr2() const;

    const PTokenAttribute &rainbowAttr3() const;

    int mouseWheelScrollSpeed() const;
    void setMouseWheelScrollSpeed(int newMouseWheelScrollSpeed);

    const QColor &foregroundColor() const;
    void setForegroundColor(const QColor &newForegroundColor);

    const QColor &backgroundColor() const;
    void setBackgroundColor(const QColor &newBackgroundColor);

    bool empty() const;

    int mouseSelectionScrollSpeed() const;
    void setMouseSelectionScrollSpeed(int newMouseSelectionScrollSpeed);

    ScrollStyle scrollBars() const;
    void setScrollBars(ScrollStyle newScrollBars);

    double lineSpacingFactor() const;
    void setLineSpacingFactor(double newLineSpacingFactor);

    const QDateTime &lastModifyTime() const;

    const PIndenter &indenter() const;
    void setIndenter(const PIndenter &newFormatter);
    void setInputFormatOptions(const InputFormatOptions &options);
    InputFormatOptions inputFormatOptions() const { return mInputFormatOptions; }

    void setPaintHighlightTokensPreparer(PaintHighlightTokensPreparer preparer);
signals:
    void linesDeleted(int firstLine, int count);
    void linesInserted(int firstLine, int count);
    void lineMoved(int from, int to);
    void changed();
    void gutterClicked(Qt::MouseButton button, int x, int y, int line);
    void statusChanged(QSynedit::StatusChanges changes);
    void newlineTypeChanged();
    void indentStyleChanged();
#ifdef QSYNEDIT_TEST
    void foldsRescaned(); // for test
    void linesReparesd(int start, int count);
#endif
protected:
    virtual bool onGetSpecialLineColors(int line,
         QColor& foreground, QColor& backgroundColor) ;
    virtual void onGetEditingAreas(int line, EditingAreaList& areaList);
    virtual void onGutterGetText(int line, QString& text);
    virtual void onGutterPaint(QPainter& painter, int line, int x, int y);
    virtual void onPaint(QPainter& painter);
    // Called inside the active edit/undo block for InputFormatAction::AutoFormat.
    virtual void autoFormatLineRange(int firstLine, int lastLine, bool singleLineOnly);
protected:
    int clientWidth() const;
    int clientHeight() const;
    int clientTop() const;
    int clientLeft() const;
    QRect clientRect() const;
    void doSelectLine();
    void beginInternalChanges();
    void endInternalChanges();
    void beginMergeCaretAndSelectionStatusChange();
    void endMergeCaretAndSelectionStatusChange();

    PSyntaxState calcSyntaxStateAtLine(int line, const QString &newLineText, bool handleLastBackSlash = true) const;
    bool dragging() const { return mDragging; }

    void invalidateAllNonTempLineWidth();
    void setStatusChanged(StatusChanges changes);

private:
    CharPos matchBracketPair(const CharPos &pos, QChar openCh, QChar closeCh,
                             uint8_t openKind, uint8_t closeKind, bool forward) const;
    // pixel-level scroll entry: internal use (scrollbar, smooth scrolling,
    // undo LeftTop). Semantic positioning goes through setTopLineSegment
    int topPos() const;
    void setTopPos(int value);
    // derive the anchor (mTopLine/mTopSegment) from mTopPos via the row
    // index; called after every mTopPos change that did not come from the
    // anchor itself
    void deriveAnchorFromTopPos();
    // recompute mTopPos from the anchor via the row index, keeping the
    // sub-pixel offset; clamps to the scroll range and re-derives the
    // anchor if clamped
    void recalcTopPosFromAnchor();
    // apply a mid-batch setTopLineSegment intent recorded in
    // mPendingTopLine/mPendingTopSegment at the outermost
    // endInternalChanges, when the row index and fold states are current
    void applyPendingTopAnchor();
    // resolve deferred top-anchor and caret-visibility intents at the
    // outermost endInternalChanges
    void flushDeferredViewState();
    // window row of (line, segment) relative to the anchor, walked from it
    // (exact under any mapping state, no row-index query). Capped at
    // ±(mLinesInWindow+2): positions outside the window need no repaint,
    // and the cap's sign tells which side they're on
    int windowRowOfLineSegment(int line, int segment) const;
    // for rare events that rebuild the whole line->row mapping (word wrap
    // toggle, font metrics change): keep the content at the viewport top
    // stable by preserving the anchor (clamping it into the new mapping's
    // valid range) and re-deriving mTopPos from it
    void adjustTopPosToAnchor();
    int calcLineAlignedTopPos(int currentValue, bool passFirstLine);
    void ensureLineAlignedWithTop(void);
    void computeCaret(const QPoint &point);
    bool shouldStartDrag(const QPoint &point) const;
    void computeScroll(bool isDragging);
    void selCurrentToken();
    void selTokenAt(const CharPos &pos);

    void synFontChanged();

    void doSetSelText(const QString& value);

    void updateLastCaretX();
    void ensureCaretVisible(bool forceToMiddle=false);
    void scrollWindow(int dx,int dy);
    void setCaretDisplayXY(const VisualPos& pos, bool ensureCaretVisible = true);
    void internalSetSelBegin(const CharPos &value);
    void internalSetSelEnd(const CharPos &value);
    void internalSetCaretPos(CharPos value, bool ensureVisible = true);
    void internalSetCaretCh(int value);
    void notifyStatusChange(StatusChanges changes);
    void updateHScrollbar();
    void doUpdateHScrollbar();
    void updateVScrollbar();
    void doUpdateVScrollbar();
    void updateCaret();
    void recalcCharExtent();
    void updateModifiedStatusForUndoRedo();
    void onDocumentModifiedChanged();
    void uncollapse(const PCodeBlock &foldRange);
    void collapse(const PCodeBlock &foldRange);
    void processCodeBlocksOnLinesInserted(int line, int count);
    void processFoldsOnLinesDeleted(int line, int count);
    void processFoldsOnLineMoved(int from, int to);
    void rescanCodeBlocks(); // rescan for folds
    /**
     * @brief local variant of rescanCodeBlocks(): rebuilds the code-block
     * pairing only from the edited region start `fromLine` up to the
     * reparse stabilization line `reparseToLine`, reusing the old blocks
     * before it (isomorphic to a full scan that stopped early), then
     * patches the links of the frozen blocks below (see design doc 5.x).
     */
    void partialScanCodeBlocks(int fromLine, int reparseToLine);
    // rebuild the row index's hidden flags from the fold ranges: unhide all,
    // then hide the effective collapsed ranges (top-level collapsed blocks
    // never overlap; the fold start line itself stays visible)
    void syncFoldVisibility();
    // marker-style caret/selection shift for views that did not initiate an
    // edit (called from onDocumentContentChanged when mEditingCount==0)
    void shiftCaretAndSelectionByChanges(const DocumentChangeSet &changes);
    void clampCaretAndSelectionAfterFullReplacement();
    // marker-style anchor shift (mirrors shiftPosByChange) for one document
    // change; used for the initiating view's current or pending top anchor
    void shiftAnchorByChange(const DocumentChange &change, int &line, int &segment);
    void invalidateAllLineMetrics();
    void compactLineMetrics();  // drop entries of deleted lines when the map grows
    // word-wrap layout computation (view-side, lazily cached per line seq)
    WrapLayout computeWrapLayout(int line) const;
    bool lineVisibleForWrap(int line) const;
    void scheduleWrapLayoutJob() const;
    Q_INVOKABLE void onWrapLayoutBatch(const WrapLayoutBatch &batch);
    // mark that the horizontal scrollbar needs a refresh once the longest-line
    // width is valid; no temporary candidate may trigger an update
    void noteMaxLineWidthDirty() const;
    // longest-line bookkeeping for a freshly computed/accepted layout
    void noteLineWidthKnown(size_t seq, int width) const;
    // recompute the longest line using only cached layouts, then notify once
    // if a valid result is available and an update is pending
    void recomputeMaxLineWidthAndNotify() const;
    void finalizeMaxLineWidth() const;
    PCodeBlock foldStartAtLine(int line) const;
    bool foldEndLineVisible(const PCodeBlock &block) const;
    bool foldHasHiddenLines(const PCodeBlock &block) const;
    QString foldDisplayText(const PCodeBlock &block, const QString &lineText) const;
    CharPos documentPositionForFoldCaret(const CharPos &pos) const;
    void normalizeVirtualCaretForEditing();
    void expandCollapsedFoldsForChange(const DocumentChange &change);
    //QString substringByColumns(const QString& s, int startColumn, int& colLen);
    PCodeBlock foldAroundLine(int line);
    PCodeBlock foldAroundLineEx(int line, bool wantCollapsed, bool acceptFromLine, bool acceptToLine);
    PCodeBlock checkFoldRange(const QVector<PCodeBlock> &blocksToCheck,int line, bool wantCollapsed, bool acceptFromLine, bool acceptToLine);
    PCodeBlock foldEndAtLine(int line);
    void paintCaret(QPainter& painter, const QRect rcClip);
    int textOffset() const;
    EditCommand TranslateKeyCode(int key, Qt::KeyboardModifiers modifiers);
    /**
     * Move the caret to right DX columns
     * @param DX
     * @param SelectionCommand
     */
    void moveCaretHorz(int deltaX, bool isSelection);
    void moveCaretVert(int deltaY, bool isSelection);
    void moveCaretAndSelection(const CharPos& before, const CharPos& after,
                               bool isSelection, bool ensureCaretVisible = true);
    void moveCaretToLineStart(bool isSelection);
    void moveCaretToLineEnd(bool isSelection, bool ensureCaretVisible = true);
    void doGotoBlockStart(bool isSelection);
    void doGotoBlockEnd(bool isSelection);
    void doGotoEditorStart(bool isSelection);
    void doGotoEditorEnd(bool isSelection);
    void doDeleteSelection();
    void doSetSelTextPrimitive(const QStringList& text);
    void properSetLine(int line, const QString& lineText, bool parseToEnd);
    void properInsertLine(int line, const QString& lineText, bool parseToEnd);
    void properDeleteLines(int line, int count, bool parseToEnd);
    void properDeleteLine(int line, bool parseToEnd) { properDeleteLines(line, 1, parseToEnd); }
    void properInsertLines(int line, int count, bool parseToEnd);
    void properMoveLine(int from, int to, bool parseToEnd);

    //primitive edit operations
    void doDeleteText(CharPos startPos, CharPos endPos, SelectionMode mode);
    void doInsertText(const CharPos& pos, const QStringList& text, SelectionMode mode, int startLine, int endLine);
    void doInsertTextByNormalMode(CharPos pos, const QStringList& text);
    void doInsertTextByColumnMode(const CharPos& pos, const QStringList& text, int startLine, int endLine,
                                  QList<int> *insertPositions = nullptr);

    void doExpandSelection(const CharPos& pos);
    void doShrinkSelection(const CharPos& pos);

    bool shouldInsertAfterCurrentLine(int line, const QString &newLineText, const QString &newLineText2) const;
    bool shouldDeleteNextLine(int line, const QString &currentLineText, const QString &nextLineText) const;
    void calcEffectiveFromToLine(const CharPos &beginPos, const CharPos &endPos, int &fromLine, int &toLine);

    int calcIndentSpaces(int line, const QString& lineText, bool addIndent, IndentCalcCache *cache = nullptr);
    bool shouldRecalcIndent(int line);
    void processGutterClick(QMouseEvent* event);

    void clearUndo();
    bool canDoBlockIndent() const;

    QRect calculateCaretRect() const;
    QRect calculateInputCaretRect() const;

    //Commands
    void doTrimTrailingSpaces();
    void doDeletePrevChar();
    void doDeleteCurrentChar();
    void doMergeWithNextLine();
    void doMergeWithPrevLine();
    void doDeleteToEOL();
    void doDeleteCurrentToken();

    void doDeleteToWordStart();
    void doDeleteToWordEnd();
    void doDeleteCurrentTokenAndTralingSpaces();
    void doDeleteFromBOL();
    void doDeleteCurrentLine();

    void doDuplicate();
    void doDuplicateSelection();
    void doDuplicateCurrentLine();
    void doMoveSelUp();
    void doMoveSelDown();
    void doClearAll();
    void doBreakLine();
    void doReplaceLine(int line, const QString &lineText);
    void doTabKey();
    void doShiftTabKey();
    void doBlockIndent();
    void doBlockUnindent();
    void internalInputStr(const QString& inputStr);
    void resetEditState();
    void doInputStr(const QString& chText);
    void doCutToClipboard();
    void doCopyToClipboard();
    void internalDoCopyToClipboard(const QString& s);
    void doPasteFromClipboard(bool forceVerbatim = false);
    void doUndo();
    void doUndoItem();
    void doRedo();
    void doRedoItem();
    void doZoomIn();
    void doZoomOut();
    void doSelectAll();
    void doComment();
    void doUncomment();
    void doToggleComment();
    void doToggleBlockComment();
    void doMouseScroll(bool isDragging, int scrollX, int scrollY);
    void doUndoRedoInput(const QString &oldGlyph,
                       const CharPos &changeStartPos,
                       const CharPos &changeEndPos,
                       SelectionMode changeSelectionMode,
                       size_t changeNumber,
                       bool undo);
    void doUndoRedoContentReplacement(const PUndoItem &item, bool undo);

    QString getDisplayStringAtLine(int line) const;

    void addGroupUndoBreak();
    void addChangeToUndo(ChangeReason reason, const CharPos& start, const CharPos& end,
                 const QStringList& changeText, SelectionMode selMode);
private slots:
    void updateHScrollBarLater() const;
    void onBookMarkOptionsChanged();
    void onGutterChanged();
    void onLinesChanged();
    void onLinesChanging();
    void onDocumentContentChanged(const DocumentChangeSet &changes, bool foldStateDirty, int reparseToLine,
                                  bool fullContentReplacement);
    void onDocumentSyntaxerChanged();
    void onDocumentLinesReparsed(int startLine, int endLine);
    void onDocumentIndentStyleChanged();
    //void onRedoAdded();
    void onScrollTimeout();
    void onDraggingScrollTimeout();
    void onUndoAdded();
    void onSizeOrFontChanged();
    void onChanged();
    void onHScrolled(int value);
    void onVScrolled(int value);

private:
    std::shared_ptr<QImage> mContentImage;
    QVector<PCodeBlock> mCodeBlocks;
    CodeFoldingOptions mCodeFolding;
    int mEditingCount;
    bool mUseCodeFolding;
    bool  mAlwaysShowCaret;
    CharPos mSelectionBegin;
    CharPos mSelectionEnd;
    int mLastCaretX;
    int mCaretCh;
    int mCaretLine;
    int mCharWidth;
    QFont mFontDummy;
    // font-dependent line metrics, computed with this view's font and cached
    // per line, keyed by the document line's seq (seqs follow lines through
    // insert/delete/move, so cached entries stay attached to their line;
    // SetLine invalidates the line's entry). See design doc 2.1 item 3.
    GlyphCalculator mGlyphCalculator{QFont("monospace")};
    mutable QHash<size_t, WrapLayout> mWrapLayouts;
    // per-view row index: line/seg <-> global row mapping and fold
    // visibility. Holds the same cache-or-1 segment estimates as
    // mWrapLayouts (point-updated whenever a layout is computed or
    // accepted); hidden flags mirror the effective collapsed fold ranges.
    // All mapping queries are O(log N) tree operations; see
    // docs/design/qsynedit/qsynedit-wordwrap-plan.md (batch B).
    mutable RowIndex mRowIndex;
    // shared with in-flight WrapLayoutJobs: the destructor marks the view
    // dead, serialized with the jobs' result posting
    PWrapJobSharedState mWrapJobState = std::make_shared<WrapJobSharedState>();
    // background wrap-layout computation: generation invalidates whole
    // batches (font/width/gutter changes); contentVersion rejects results
    // for lines edited after a job started
    int mWrapGeneration = 0;
    int mWrapContentVersion = 0;
    QHash<size_t, int> mWrapDirtySeqs;
    // existing lines without a valid layout; scheduling consumes this set
    // directly instead of rescanning the document
    mutable QSet<size_t> mWrapMissingSeqs;
    mutable bool mWrapAllComputed = false;
    mutable size_t mMaxLineWidthSeq = 0;  // 0 = longest line unknown
    // set when the max was adopted from a partial (still computing) cache:
    // recompute from the complete cache once the sweep finishes
    mutable bool mMaxLineWidthMaybeStale = false;
    mutable bool mMaxLineWidthUpdatePending = false;
    QPoint mMouseOrigin;
    int mMouseDownPreviousGlyphWidth;
    int mMouseDownNextGlyphWidth;

    bool mInserting;
    PDocument mDocument;
    int mLinesInWindow;
    int mLeftPos;
    int mPaintLock; // lock counter for internal calculations
    bool mReadOnly;
    int mRightEdge;
    QColor mRightEdgeColor;
    ScrollStyle mScrollBars;
    int mTextHeight;
    int mTopPos;
    // anchor: the visible (line, segment) at the viewport's top row.
    // The anchor is the authoritative top state; mTopPos is a derived
    // pixel cache re-computed from it via the row index (see
    // docs/design/qsynedit/qsynedit-wordwrap-plan.md)
    int mTopLine = 0;
    int mTopSegment = 0;
    // mid-batch setTopLineSegment intent: changes before the command leave
    // it untouched, while later changes shift it marker-style. Application
    // waits for the outermost endInternalChanges. -1 = no pending intent.
    int mPendingTopLine = -1;
    int mPendingTopSegment = 0;
    int mPendingTopChangeIndex = 0;
    // set by resetEditState: the pending content replacement (load/clear)
    // is not an edit, so onDocumentContentChanged must not marker-shift
    // the anchor for its change set
    bool mAnchorResetPending = false;
    PSyntaxer mSyntaxer;
    // reparse ranges reported by Document::linesReparsed while a document
    // batch is in flight; the repaint is deferred to onDocumentContentChanged
    // (after the fold rescan). -1 = no pending range; end may be INT_MAX.
    int mPendingReparseInvalidateStart = -1;
    int mPendingReparseInvalidateEnd = -1;
    QColor mSelectedForeground;
    QColor mSelectedBackground;
    QColor mForegroundColor;
    QColor mBackgroundColor;
    QColor mCaretColor;
    PTokenAttribute mRainbowAttr0;
    PTokenAttribute mRainbowAttr1;
    PTokenAttribute mRainbowAttr2;
    PTokenAttribute mRainbowAttr3;

    bool mCaretUseTextColor;
    QColor mActiveLineColor;
    PUndoList mUndoList;
    PRedoList mRedoList;
    QPoint mMouseDownPos;
    QElapsedTimer mMouseDownTime;
    EditCaretType mOverwriteCaret;
    EditCaretType  mInsertCaret;
    QPoint mCaretOffset;
    EditKeyStrokes mKeyStrokes;
    QDateTime mLastModifyTime;
    double mLineSpacingFactor;
    SelectionMode mActiveSelectionMode; //mode of the active selection
    bool mWantReturns;
    bool mWantTabs;
    Gutter mGutter;
    StateFlags mStateFlags;
    EditorOptions mOptions;
    StatusChanges  mStatusChanges;
    int mLastKey;
    Qt::KeyboardModifiers mLastKeyModifiers;
    QTimer*  mScrollTimer;

    PSynEdit  fChainedEditor;

    bool mIsScrolling;
    int mMergeCaretStatusChangeLock;
    CharPos mCaretBeforeMerging;
    CharPos mSelBeginBeforeMerging;
    CharPos mSelEndBeforeMerging;
    SelectionMode mSelModeBeforeMerging;
    bool mUndoing;
    int mGutterWidth;
    //caret blink related
    int mBlinkTimerId;
    int mBlinkStatus;

    QCursor mDefaultCursor;

    QString mInputPreeditString;

    int mMouseWheelScrollSpeed;
    int mMouseSelectionScrollSpeed;

    CharPos mDragCaretSave;
    CharPos mDragSelBeginSave;
    CharPos mDragSelEndSave;
    bool mDropped;
    int mWheelAccumulatedDeltaX;
    int mWheelAccumulatedDeltaY;

    PIndenter mIndenter;
    InputFormatOptions mInputFormatOptions;
    PaintHighlightTokensPreparer mPaintHighlightTokensPreparer;
    GlyphPostionsListCache mGlyphPostionCacheForInputMethod;
    bool mDragging;

friend class QSynEditPainter;
friend class TestQSyneditCpp;
friend class TestQSyneditDisplay;

// QWidget interface
protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void timerEvent(QTimerEvent *event) override;
    bool event(QEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

// QAbstractScrollArea interface
protected:
    bool viewportEvent(QEvent * event) override;

    // QWidget interface
public:
    QVariant inputMethodQuery(Qt::InputMethodQuery property) const override;

protected:
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
};

}

Q_DECLARE_METATYPE(QSynedit::StatusChanges);
Q_DECLARE_METATYPE(QSynedit::WrapLayoutBatch);
#endif // QSYNEDIT_H
