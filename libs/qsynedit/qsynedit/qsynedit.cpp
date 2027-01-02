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
#include "qsynedit.h"
#include "document.h"
#include "wraplayoutjob.h"
#include "searcher/regexsearcher.h"
#include "syntaxer/syntaxer.h"
#include <QThreadPool>
#include <QApplication>
#include <QFontMetrics>
#include <algorithm>
#include <cmath>
#include <QScrollBar>
#include <QPaintEvent>
#include <QPainter>
#include <QTimerEvent>
#include "syntaxer/syntaxer.h"
#include "syntaxer/cpp.h"
#include "syntaxer/textfile.h"
#include "painter.h"
#include <QClipboard>
#include <QDebug>
#include <QGuiApplication>
#include <QInputMethodEvent>
#include <QPaintEvent>
#include <QResizeEvent>
#include <QStyleHints>
#include <QMessageBox>
#include <QDrag>
#include <QMimeData>
#include <QTextEdit>
#include <QMimeData>

#define UPDATE_HORIZONTAL_SCROLLBAR_EVENT ((QEvent::Type)(QEvent::User+1))
#define UPDATE_VERTICAL_SCROLLBAR_EVENT ((QEvent::Type)(QEvent::User+2))

namespace QSynedit {

// key for preserving the collapsed flag across a fold-block rescan:
// matches blocks by their kind and (fromLine, toLine) range without string
// formatting
struct CodeBlockRangeKey {
    CodeBlockKind kind;
    int from;
    int to;
};

inline bool operator<(const CodeBlockRangeKey &a, const CodeBlockRangeKey &b)
{
    return a.kind < b.kind
            || (a.kind == b.kind
                && (a.from < b.from || (a.from == b.from && a.to < b.to)));
}
QSynEdit::QSynEdit(QWidget *parent) : QAbstractScrollArea(parent),
    mEditingCount{0},
    mDropped{false},
    mWheelAccumulatedDeltaX{0},
    mWheelAccumulatedDeltaY{0},
    mDragging{false}
{
    mSyntaxer = std::make_shared<TextSyntaxer>();
    mCharWidth=1;
    mTextHeight = 1;
    mLastKey = 0;
    mLastKeyModifiers = Qt::NoModifier;
    mPaintLock = 0;
    mFontDummy = QFont("monospace",14);
    mFontDummy.setStyleStrategy(QFont::PreferAntialias);
    // the document's lifetime is managed by shared_ptr, NOT by QObject
    // parentship: when several views share it, deleting the first view
    // must not delete the document out from under the others
    mDocument = std::make_shared<Document>();
    mRowIndex.reset(mDocument->count());

    mMouseOrigin = QPoint(0,0);
    mUndoing = false;
    mMergeCaretStatusChangeLock = 0;

    connect(mDocument.get(), &Document::changed, this, &QSynEdit::onLinesChanged);
    connect(mDocument.get(), &Document::changing, this, &QSynEdit::onLinesChanging);
    connect(mDocument.get(), &Document::contentChanged, this, &QSynEdit::onDocumentContentChanged);
    connect(mDocument.get(), &Document::undoRedoStateChanged,
            this, &QSynEdit::updateModifiedStatusForUndoRedo);
    connect(mDocument.get(), &Document::modifiedChanged,
            this, &QSynEdit::onDocumentModifiedChanged);
    connect(mDocument.get(), &Document::syntaxerChanged,
            this, &QSynEdit::onDocumentSyntaxerChanged);
    connect(mDocument.get(), &Document::linesReparsed,
            this, &QSynEdit::onDocumentLinesReparsed);
    connect(mDocument.get(), &Document::indentStyleChanged,
            this, &QSynEdit::onDocumentIndentStyleChanged);

    mGutterWidth = 0;

    // the undo/redo stacks are owned by the (possibly shared) document;
    // the view keeps pointers to them for convenience
    mUndoList = mDocument->undoList();
    mRedoList = mDocument->redoList();
    connect(mUndoList.get(), &UndoList::addedUndo, this, &QSynEdit::onUndoAdded);

    mForegroundColor=palette().color(QPalette::Text);
    mBackgroundColor=palette().color(QPalette::Base);
    mCaretColor = Qt::red;
    mCaretUseTextColor = false;
    mActiveLineColor = Qt::blue;
    mSelectedBackground = palette().color(QPalette::Highlight);
    mSelectedForeground = palette().color(QPalette::HighlightedText);

    //  fRightEdge has to be set before FontChanged is called for the first time
    mRightEdge = 80;

    mMouseWheelScrollSpeed = 3;
    mMouseSelectionScrollSpeed = 1;

    mGutter.setRightOffset(21);
    mGutter.connect(&mGutter, &Gutter::changed, this, &QSynEdit::onGutterChanged);
    mGutterWidth = mGutter.realGutterWidth(charWidth());
    // the I-beam belongs to the text area (viewport) only; setting it on the
    // frame would leak it to the scrollbars (they inherit the parent cursor)
    viewport()->setCursor(Qt::CursorShape::IBeamCursor);
    mInserting = true;
    mLineSpacingFactor = 1.0;

    this->setFrameShape(QFrame::Panel);
    this->setFrameShadow(QFrame::Sunken);
    this->setLineWidth(1);
    mInsertCaret = EditCaretType::VerticalLine;
    mOverwriteCaret = EditCaretType::Block;
    mActiveSelectionMode = SelectionMode::Normal;
    mReadOnly = false;

    //stop qt to auto fill background
    setAutoFillBackground(false);
    setDefaultKeystrokes();
    mRightEdgeColor = Qt::lightGray;

    mWantReturns = true;
    mWantTabs = false;
    mLeftPos = 0;
    mTopPos = 0;
    mCaretCh = 0;
    mLastCaretX = 0;
    mCaretLine = 0;
    mSelectionBegin.ch = 0;
    mSelectionBegin.line = 0;
    mSelectionEnd = mSelectionBegin;
    mOptions = EditorOption::AutoIndent
            | EditorOption::DragDropEditing | EditorOption::EnhanceEndKey
            | EditorOption::TabIndent | EditorOption::GroupUndo
            | EditorOption::KeepCaretX
            | EditorOption::SelectWordByDblClick;

    mScrollTimer = new QTimer(this);
    //mScrollTimer->setInterval(100);
    connect(mScrollTimer, &QTimer::timeout,this, &QSynEdit::onScrollTimeout);

    qreal dpr=devicePixelRatioF();
    mContentImage = std::make_shared<QImage>(clientWidth()*dpr,clientHeight()*dpr,QImage::Format_ARGB32);
    mContentImage->setDevicePixelRatio(dpr);

    mUseCodeFolding = true;
    mBlinkTimerId = 0;
    mBlinkStatus = 0;

    hideCaret();

    connect(horizontalScrollBar(),&QScrollBar::valueChanged,
            this, &QSynEdit::onHScrolled);
    connect(verticalScrollBar(),&QScrollBar::valueChanged,
            this, &QSynEdit::onVScrolled);
    connect(verticalScrollBar(), &QAbstractSlider::sliderReleased,
            this, &QSynEdit::ensureLineAlignedWithTop);
    //enable input method
    setAttribute(Qt::WA_InputMethodEnabled);

    setMouseTracking(true);
    setAcceptDrops(true);

    setFont(mFontDummy);
    setScrollBars(ScrollStyle::Both);
    // no reparseDocument() here: the document reparses itself on birth,
    // load and edits
}

int QSynEdit::lineCount() const
{
    return mDocument->count();
}

int QSynEdit::displayLineCount() const
{
    // O(1): root sum of the row index. Uncomputed lines count as 1
    // segment until the background layout refines them (lower bound)
    return mRowIndex.visibleSegCount();
}

int QSynEdit::wrapWidth() const
{
    return viewport()->width() - mGutterWidth - 2;
}

bool QSynEdit::lineVisibleForWrap(int line) const
{
    // clamp against the TREE's count, not the document's: mid-batch the
    // document is already edited but the row index only catches up in the
    // contentChanged slot
    if (line <= 0 || line >= mRowIndex.count())
        return true;
    return !mRowIndex.isHidden(line);
}

void QSynEdit::rowToLineSegment(int row, int &line, int &segment) const
{
    mRowIndex.lineSegAtVisibleRow(row, line, segment);
}

int QSynEdit::lineSegmentToRow(int line, int segment) const
{
    return mRowIndex.visibleSegsBefore(line) + segment;
}

int QSynEdit::wrapSegmentCount(int line) const
{
    return wrapLayout(line).segmentStartChars.count();
}

int QSynEdit::wrapSegmentOfChar(int line, int ch) const
{
    const WrapLayout &layout = wrapLayout(line);
    int seg = searchForSegmentIdx(layout.segmentStartChars, mDocument->getLine(line).length(), ch);
    return std::min(seg, layout.segmentStartChars.count()-1);
}

int QSynEdit::wrapSegmentEndChar(int line, int segment) const
{
    const WrapLayout &layout = wrapLayout(line);
    if (segment+1 < layout.segmentStartChars.count())
        return layout.segmentStartChars[segment+1];
    return mDocument->getLine(line).length();
}

const WrapLayout &QSynEdit::wrapLayout(int line) const
{
    size_t seq = mDocument->getLineSeq(line);
    auto it = mWrapLayouts.constFind(seq);
    if (it != mWrapLayouts.constEnd())
        return it.value();
    WrapLayout layout = computeWrapLayout(line);
    auto inserted = mWrapLayouts.insert(seq, layout);
    mWrapMissingSeqs.remove(seq);
    // keep the row index's estimate in sync with the exact layout. Guard:
    // mid-batch this may compute a line the index does not have yet (it is
    // only synced in the contentChanged slot, which restores such cached
    // counts for the inserted lines)
    if (line < mRowIndex.count())
        mRowIndex.setSegCount(line, layout.segmentStartChars.count());
    noteLineWidthKnown(seq, layout.totalWidth);
    return inserted.value();
}

void QSynEdit::noteLineWidthKnown(size_t seq, int width) const
{
    if (mMaxLineWidthSeq == 0) {
        mMaxLineWidthSeq = seq;
        mMaxLineWidthMaybeStale = true;
        noteMaxLineWidthDirty();
        return;
    }
    if (mMaxLineWidthSeq == seq) {
        auto it = mWrapLayouts.constFind(seq);
        if (it != mWrapLayouts.constEnd() && it->totalWidth != width)
            noteMaxLineWidthDirty();
        return;
    }
    auto maxIt = mWrapLayouts.constFind(mMaxLineWidthSeq);
    if (maxIt == mWrapLayouts.constEnd()) {
        mMaxLineWidthSeq = seq;
        mMaxLineWidthMaybeStale = true;
        noteMaxLineWidthDirty();
    } else if (maxIt->totalWidth < width) {
        mMaxLineWidthSeq = seq;
        noteMaxLineWidthDirty();
    }
}

void QSynEdit::charToSegmentCoord(int line, int ch, int &segment, int &x) const
{
    const WrapLayout &layout = wrapLayout(line);
    segment = wrapSegmentOfChar(line, ch);
    // use the layout's own styled glyph positions: no dependence on the
    // painter's (possibly base-font) metrics
    int glyphIdx = mDocument->charToGlyphIndex(line, ch);
    int absX = (glyphIdx < layout.glyphStartXList.count())
            ? layout.glyphStartXList[glyphIdx] : layout.totalWidth;
    x = absX - layout.segmentStartXs[segment];
}

int QSynEdit::segmentCoordToChar(int line, int segment, int x) const
{
    const WrapLayout &layout = wrapLayout(line);
    segment = minMax(segment, 0, layout.segmentStartChars.count()-1);
    int absX = x + layout.segmentStartXs[segment];
    // same styled measurement as the layout, so the caret roundtrip is
    // exact even before the painter has run
    int glyphIdx = searchForSegmentIdx(layout.glyphStartXList, layout.totalWidth, absX);
    return mDocument->glyphStartChar(line, glyphIdx);
}

bool QSynEdit::advanceLineSegment(int &line, int &segment) const
{
    int count = mDocument->count();
    if (count <= 0)
        return false;
    const bool wordWrap = mOptions.testFlag(EditorOption::WordWrap);
    line = minMax(line, 0, count-1);
    if (lineVisibleForWrap(line)) {
        if (wordWrap) {
            segment = minMax(segment, 0, wrapSegmentCount(line)-1);
            if (segment+1 < wrapSegmentCount(line)) {
                segment++;
                return true;
            }
        } else {
            segment = 0;
        }
    }
    // skip folded regions whole instead of stepping through them
    int next = mRowIndex.nextVisibleLine(line);
    if (next >= 0) {
        line = next;
        segment = 0;
        return true;
    }
    // no visible segment below: keep the position at the last visible
    // segment (a hidden line always has its visible fold start above)
    while (!lineVisibleForWrap(line))
        line--;
    segment = wordWrap ? wrapSegmentCount(line)-1 : 0;
    return false;
}

bool QSynEdit::retreatLineSegment(int &line, int &segment) const
{
    int count = mDocument->count();
    if (count <= 0)
        return false;
    const bool wordWrap = mOptions.testFlag(EditorOption::WordWrap);
    line = minMax(line, 0, count-1);
    if (lineVisibleForWrap(line) && wordWrap) {
        segment = minMax(segment, 0, wrapSegmentCount(line)-1);
        if (segment > 0) {
            segment--;
            return true;
        }
    }
    // skip folded regions whole instead of stepping through them
    int prev = mRowIndex.prevVisibleLine(line);
    if (prev >= 0) {
        line = prev;
        segment = wordWrap ? wrapSegmentCount(prev)-1 : 0;
        return true;
    }
    // no visible segment above: keep the position at the first visible
    // segment (line 0 is always visible)
    while (!lineVisibleForWrap(line))
        line++;
    segment = 0;
    return false;
}

int QSynEdit::windowRowOfLineSegment(int line, int segment) const
{
    // walk from the anchor; capped just past the window so positions
    // outside it need no repaint and the caller can tell which side
    // they are on from the sign
    int cap = mLinesInWindow + 2;
    int l = mTopLine, s = mTopSegment;
    int row = 0;
    if (line > l || (line == l && segment > s)) {
        while ((l != line || s != segment) && row < cap && advanceLineSegment(l, s))
            row++;
        if (l != line || s != segment)
            return cap;  // below the window (or a hidden position)
        return row;
    }
    while ((l != line || s != segment) && row > -cap && retreatLineSegment(l, s))
        row--;
    if (l != line || s != segment)
        return -cap;  // above the window (or a hidden position)
    return row;
}

void QSynEdit::deriveAnchorFromTopPos()
{
    if (mDocument->count() <= 0 || mTextHeight <= 0 || displayLineCount() <= 0) {
        mTopLine = 0;
        mTopSegment = 0;
        return;
    }
    int row = minMax(mTopPos / mTextHeight, 0, displayLineCount()-1);
    mRowIndex.lineSegAtVisibleRow(row, mTopLine, mTopSegment);
}

void QSynEdit::recalcTopPosFromAnchor()
{
    if (mDocument->count() <= 0 || mTextHeight <= 0) {
        mTopLine = 0;
        mTopSegment = 0;
        mTopPos = 0;
        return;
    }
    mTopLine = minMax(mTopLine, 0, mDocument->count()-1);
    mTopSegment = minMax(mTopSegment, 0, wrapSegmentCount(mTopLine)-1);
    // keep the smooth-scroll remainder; everything else is derived
    int newTopPos = lineSegmentToRow(mTopLine, mTopSegment) * mTextHeight
            + mTopPos % mTextHeight;
    int maxTopPos = std::max(maxScrollHeight(), 0);
    if (newTopPos <= maxTopPos) {
        mTopPos = newTopPos;
    } else {
        // the scroll range shrank (content deleted below the anchor,
        // window grew, ...): slide up and take the anchor the row index
        // gives for the clamped offset
        mTopPos = maxTopPos;
        deriveAnchorFromTopPos();
    }
}

void QSynEdit::adjustTopPosToAnchor()
{
    if (mDocument->count() <= 0 || mTextHeight <= 0) {
        mTopLine = 0;
        mTopSegment = 0;
        setTopPos(0);
        return;
    }
    // keep the content at the viewport top stable: preserve the anchor
    // (clamped into the new mapping's valid range) and re-derive the
    // pixel offset from it. The sub-pixel remainder is in old-metric
    // units after a font change: snap to the segment boundary instead
    // (a mapping rebuild is a visual discontinuity anyway)
    mTopLine = minMax(mTopLine, 0, mDocument->count()-1);
    mTopSegment = minMax(mTopSegment, 0, wrapSegmentCount(mTopLine)-1);
    setTopPos(lineSegmentToRow(mTopLine, mTopSegment) * mTextHeight);
}

QSynEdit::~QSynEdit()
{
    // cancel-and-join: no worker may outlive the view, so no result can
    // ever be posted to a destroyed view
    QMutexLocker locker(&mWrapJobState->mutex);
    mWrapJobState->viewDead = true;
    while (mWrapJobState->jobsInFlight > 0)
        mWrapJobState->jobsDone.wait(&mWrapJobState->mutex);
}

void QSynEdit::scheduleWrapLayoutJob() const
{
    if (mWrapAllComputed)
        return;
    if (mDocument->count() <= 0) {
        // nothing to compute: skip the worker thread entirely (also keeps
        // tests free of event-loop waits)
        mWrapAllComputed = true;
        return;
    }
    QSet<size_t> pendingSeqs = mWrapMissingSeqs;
    if (pendingSeqs.isEmpty()) {
        mWrapAllComputed = true;
        if (mMaxLineWidthMaybeStale)
            recomputeMaxLineWidthAndNotify();
        finalizeMaxLineWidth();
        return;
    }
    qRegisterMetaType<WrapLayoutBatch>();
    int docContentVersion = mDocument->contentVersion();
    QMutexLocker locker(&mWrapJobState->mutex);
    // deduplicate only a job started for the SAME document state: a job
    // scheduled before a content change aborts early on its own (see the
    // inUpdate/contentVersion check in WrapLayoutJob::run), so a schedule
    // after the change must not be lost
    if (mWrapJobState->latestGeneration == mWrapGeneration
            && mWrapJobState->latestContentVersion == docContentVersion
            && mWrapJobState->jobsInFlight > 0)
        return;
    mWrapJobState->latestGeneration = mWrapGeneration;
    mWrapJobState->latestContentVersion = docContentVersion;
    mWrapJobState->jobsInFlight++;
    WrapLayoutJob *job = new WrapLayoutJob(
                mDocument, mWrapGeneration, mWrapContentVersion,
                // clone of the view's syntaxer with the scheme's attribute
                // styles (they affect glyph widths)
                mSyntaxer->createInstance(),
                font(), mGlyphCalculator, wrapWidth(),
                mOptions.testFlag(EditorOption::WordWrap), mWrapJobState, pendingSeqs);
    connect(job, &WrapLayoutJob::layoutsReady,
            this, &QSynEdit::onWrapLayoutBatch, Qt::QueuedConnection);
    QThreadPool::globalInstance()->start(job);
}

void QSynEdit::onWrapLayoutBatch(const WrapLayoutBatch &batch)
{
    // the view is the only writer of the layout cache: every validity
    // check is applied here, so a stale batch can never corrupt it
    if (batch.generation != mWrapGeneration || batch.document != mDocument)
        return;
    if (batch.aborted) {
        // the job quit early because the content changed mid-computation:
        // it delivered nothing, so restart the sweep with fresh inputs
        // (otherwise nobody would — the finished-batch reschedule is the
        // only other trigger)
        scheduleWrapLayoutJob();
        return;
    }
    for (auto it = batch.layouts.constBegin(); it != batch.layouts.constEnd(); ++it) {
        size_t seq = it.key();
        auto dirty = mWrapDirtySeqs.constFind(seq);
        if (dirty != mWrapDirtySeqs.constEnd() && dirty.value() >= batch.contentVersion)
            continue;  // the line was edited after the job started: stale
        if (!mWrapLayouts.contains(seq)) {
            mWrapLayouts.insert(seq, it.value());
            noteLineWidthKnown(seq, it->totalWidth);
        }
        mWrapMissingSeqs.remove(seq);
        if (dirty != mWrapDirtySeqs.constEnd())
            mWrapDirtySeqs.erase(dirty);
        // point-update the row index with the refined segment count; the
        // line index the worker recorded is validated against the seq
        // (lines may have shifted since the batch was computed)
        int line = batch.lines.value(seq, -1);
        if (line >= 0 && line < mDocument->count()
                && mDocument->getLineSeq(line) == seq)
            mRowIndex.setSegCount(line, it->segmentStartChars.count());
    }
    // the tree was point-updated above: recompute mTopPos from the
    // unchanged anchor. The painted content is provably identical (the
    // anchor still resolves to the same row and the sub-pixel offset is
    // kept), so no repaint is needed — only the scrollbar value/range move
    if (mTextHeight > 0 && mDocument->count() > 0) {
        int newTopPos = lineSegmentToRow(mTopLine, mTopSegment) * mTextHeight
                + mTopPos % mTextHeight;
        // refinement only grows segment counts, so with a stable anchor
        // this can never exceed the scroll range (wordwrap plan doc)
        Q_ASSERT(newTopPos <= std::max(maxScrollHeight(), 0));
        mTopPos = newTopPos;
    }
    if (batch.finished) {
        // drop dirty entries of lines that no longer exist (their content
        // can never be recomputed, e.g. edits followed by a wholesale
        // reload or by deleting the edited lines)
        {
            Document::LockGuard guard(mDocument.get());
            for (auto it = mWrapDirtySeqs.begin(); it != mWrapDirtySeqs.end();) {
                if (!mDocument->isLineSeqExistsNoLock(it.key()))
                    it = mWrapDirtySeqs.erase(it);
                else
                    ++it;
            }
        }
        mWrapAllComputed = mWrapMissingSeqs.isEmpty();
        updateVScrollbar();
        if (!mWrapAllComputed) {
            scheduleWrapLayoutJob();
        } else {
            if (mMaxLineWidthMaybeStale)
                recomputeMaxLineWidthAndNotify();
            finalizeMaxLineWidth();
        }
    } else {
        updateVScrollbar();
    }
}

static bool isWrapBreakableGlyph(const QString &glyph)
{
    if (glyph.isEmpty())
        return false;
    QChar ch = glyph[0];
    // underscore is a word constituent (foo_bar), NOT a break opportunity
    return ch == '\t' || ch == ' ' || (ch.isPunct() && ch != '_');
}

WrapLayout QSynEdit::computeWrapLayout(int line) const
{
    return computeWrapLayoutForLine(
                mDocument, line, mSyntaxer.get(), mGlyphCalculator, font(), wrapWidth(),
                mOptions.testFlag(EditorOption::WordWrap));
}

static void startParseLineForDocument(Syntaxer *syntaxer, const PDocument &document, int line, const QString &text)
{
    if (line == 0)
        syntaxer->resetState();
    else
        syntaxer->setState(document->getSyntaxState(line-1));
    syntaxer->setLine(line, text, document->getLineSeq(line));
}

// Deliberately scans directly with `syntaxer` on local `text` instead of using
// DocumentLineTokenCursor: layout must visit and measure every glyph of every line
// (no character/line prefilter can skip uncached work), so a token cursor still has
// to run a full syntaxer pass per uncached line and would only add LineToken vector
// materialization and COW scratch copies. Using this syntaxer's getTokenAttribute()
// also binds font styles and token positions to one pass over the same `text` whose
// glyphs we slice, without scratch lifetimes or per-line lock/copy handling on the
// background WrapLayoutJob thread.
WrapLayout computeWrapLayoutForLine(const PDocument &document, int line,
                                    Syntaxer *syntaxer,
                                    const GlyphCalculator &glyphCalculator,
                                    const QFont &baseFont, int wrapWidth,
                                    bool wordWrap)
{
    // COW-shared {0} start lists: 1-segment lines share one buffer and only
    // allocate their own segment arrays when a second segment is appended.
    static const QVector<int> sharedZeroStarts{0};
    WrapLayout result;
    result.segmentStartChars = sharedZeroStarts;
    result.segmentStartXs = sharedZeroStarts;
    QString text = document->getLine(line);
    if (text.isEmpty())
        return result;
    // NOTE: a non-positive wrapWidth (widget not sized yet at load time)
    // must NOT skip the glyph position computation: glyph x positions are
    // width-independent and the painter always needs them. With no valid
    // width the segment structure is just the single-segment estimate;
    // a later resize re-invalidates when word wrap is on.
    // snapshot-consistent with the parsed text: if the line was edited in
    // between, the list is computed for the text we parse, not the newer one
    PackedIntList glyphStartCharList = document->getGlyphStartCharList(line, text);
    result.glyphStartXList.reserve(glyphStartCharList.length());
    // exact per-token styled measurement (same font logic as the painter):
    // every layout is exact, there is no base-font estimate path
    startParseLineForDocument(syntaxer, document, line, text);
    int x = 0;          // absolute x in the line's glyph space
    int segStart = 0;   // current segment's start char
    int segStartX = 0;  // current segment's absolute start x
    int breakChar = -1;  // preferred break point (char after a breakable glyph)
    int breakX = 0;
    while (!syntaxer->eol()) {
        QString token = syntaxer->getToken();
        if (token.isEmpty()) {
            syntaxer->next();
            continue;
        }
        int tokenStart = syntaxer->getTokenPos();
        int tokenEnd = tokenStart + token.length();
        QFont tokenFont = baseFont;
        if (PTokenAttribute attr = syntaxer->getTokenAttribute()) {
            FontStyles style = attr->styles();
            tokenFont.setBold(style & FontStyle::fsBold);
            tokenFont.setItalic(style & FontStyle::fsItalic);
            tokenFont.setStrikeOut(style & FontStyle::fsStrikeOut);
            tokenFont.setUnderline(style & FontStyle::fsUnderline);
        }
        QFontMetrics fm(tokenFont);
        int startGlyph = searchForSegmentIdx(glyphStartCharList, text.length(), tokenStart);
        int endGlyph = searchForSegmentIdx(glyphStartCharList, text.length(), tokenEnd);
        for (int i=startGlyph;i<endGlyph;i++) {
            int glyphEnd = (i+1<glyphStartCharList.count()) ? glyphStartCharList[i+1] : text.length();
            QString glyph = text.mid(glyphStartCharList[i], glyphEnd-glyphStartCharList[i]);
            result.glyphStartXList.append(x);
            int gw = glyphCalculator.glyphWidth(glyph, x, fm, glyphCalculator.forceMonospace());
            if (wordWrap && wrapWidth > 0 && x - segStartX + gw > wrapWidth && x - segStartX > 0) {
                int newStart, newX;
                if (breakChar > segStart) {
                    newStart = breakChar;
                    newX = breakX;
                } else {
                    newStart = glyphStartCharList[i];
                    newX = x;
                }
                result.segmentStartChars.append(newStart);
                result.segmentStartXs.append(newX);
                segStart = newStart;
                segStartX = newX;
                breakChar = -1;
            }
            x += gw;
            if (isWrapBreakableGlyph(glyph)) {
                breakChar = glyphEnd;
                breakX = x;
            }
        }
        syntaxer->next();
    }
    result.totalWidth = x;
    return result;
}

void QSynEdit::setCaretPos(const CharPos &pos)
{
    CharPos safePos = ensureCaretPosValid(pos);
    beginInternalChanges();
    internalSetSelBegin(safePos);
    internalSetCaretPos(safePos, true);
    endInternalChanges();
}

void QSynEdit::setCaretPosCentered(const CharPos &pos)
{
    CharPos safePos = ensureCaretPosValid(pos);
    beginInternalChanges();
    internalSetSelBegin(safePos);
    internalSetCaretPos(safePos, false);
    ensureCaretVisible(true); // but here after block has been set
    endInternalChanges();
}

void QSynEdit::uncollapseAroundLine(int line)
{
    while (true) { // Open up the closed folds around the focused line until we can see the line we're looking for
      PCodeBlock fold = foldHidesLine(line);
      if (fold)
          uncollapse(fold);
      else
          break;
    }
}

PCodeBlock QSynEdit::foldHidesLine(int line)
{
    return foldAroundLineEx(line, true, false, true);
}

void QSynEdit::setInsertMode(bool value)
{
    if (mReadOnly)
        return;
    if (mInserting != value) {
        mInserting = value;
        updateCaret();
        setStatusChanged(StatusChange::InsertMode);
    }
}

bool QSynEdit::insertMode() const
{
    return mInserting;
}

bool QSynEdit::canUndo() const
{
    return !mReadOnly && mUndoList->canUndo();
}

bool QSynEdit::canRedo() const
{
    return !mReadOnly && mRedoList->canRedo();
}

int QSynEdit::maxScrollWidth() const
{
    if (mOptions.testFlag(EditorOption::WordWrap))
        return 0;
    int maxWidth = maxLineWidth();
    if (maxWidth < 0)
        return -1;
    if (useCodeFolding())
        maxWidth += stringWidth(mSyntaxer->foldString(""),maxWidth);
    if (mOptions.testFlag(EditorOption::ScrollPastEol))
        return std::max(maxWidth-2*mCharWidth, 0);
    else
        return std::max(maxWidth-viewWidth()+mCharWidth, 0);
}

static bool doGetTokenAttrImpl(const PDocument &document, const CharPos &pos,
                               QString &token, int &start, PTokenAttribute &attr,
                               PSyntaxState *stateOut, TokenType *tokenType)
{
    const DocumentTokenInfo info = document->getTokenInfoAt(
                pos.line, pos.ch, stateOut != nullptr);
    if (info.cacheUsable && info.found) {
        start = info.start;
        token = info.text;
        attr = info.attr;
        if (stateOut)
            *stateOut = info.syntaxState;
        if (tokenType)
            *tokenType = info.tokenType;
        return true;
    }
    token = QString();
    attr = PTokenAttribute();
    return false;
}

bool QSynEdit::getTokenAttr(const CharPos &pos, QString &token, PTokenAttribute &attr, TokenType *tokenType) const
{
    int tmpStart = 0;
    return doGetTokenAttrImpl(mDocument, pos, token, tmpStart, attr, nullptr, tokenType);
}

bool QSynEdit::getTokenAttr(
        const CharPos &pos, QString &token,
        PTokenAttribute &attr, PSyntaxState &syntaxState, TokenType *tokenType) const
{
    int start = 0;
    return doGetTokenAttrImpl(mDocument, pos, token, start, attr, &syntaxState, tokenType);
}

bool QSynEdit::getTokenAttr(const CharPos &pos, QString &token, int &start, PTokenAttribute &attr, TokenType *tokenType) const
{
    return doGetTokenAttrImpl(mDocument, pos, token, start, attr, nullptr, tokenType);
}

bool QSynEdit::getTokenAttr(const CharPos &pos, QString &token, int &start, PTokenAttribute &attr, PSyntaxState &syntaxState, TokenType *tokenType) const
{
    return doGetTokenAttrImpl(mDocument, pos, token, start, attr, &syntaxState, tokenType);
}

void QSynEdit::addGroupUndoBreak()
{
    if (!mUndoing && mOptions.testFlag(EditorOption::GroupUndo))
        mUndoList->addGroupBreak();
}

void QSynEdit::addChangeToUndo(ChangeReason reason, const CharPos &start, const CharPos &end, const QStringList &changeText, SelectionMode selMode)
{
    if (!mUndoing)
        mUndoList->addChange(reason, start, end, changeText, selMode);
}

void QSynEdit::addCaretToUndo()
{
    CharPos p=caretPos();
    addChangeToUndo(ChangeReason::Caret,p,p,QStringList(), mActiveSelectionMode);
}

void QSynEdit::addLeftTopToUndo()
{
    CharPos p;
    //todo: use buffer coord to save left/top pos is ugly
    p.ch = leftPos();
    p.line = topPos();
    addChangeToUndo(ChangeReason::LeftTop,p,p,QStringList(), mActiveSelectionMode);
}

void QSynEdit::addSelectionToUndo()
{
    addChangeToUndo(ChangeReason::Selection,mSelectionBegin,
                         mSelectionEnd,QStringList(),mActiveSelectionMode);
}

void QSynEdit::replaceContent(const QString &newContent)
{
    if (mReadOnly)
        return;
    int oldTopLine = mTopLine;
    int oldTopSegment = mTopSegment;
    CharPos oldCaret = caretPos();
    QString oldContent = text();

    beginEditing();
    auto action = finally([this] {
        endEditing();
    });
    EditorOptions oldOptions = mOptions;
    EditorOptions newOptions = oldOptions;
    newOptions.setFlag(EditorOption::AutoIndent, false);
    setOptions(newOptions);
    mDocument->replaceContent(newContent);
    addChangeToUndo(ChangeReason::ReplaceContent,
                    fileBegin(), fileBegin(), {oldContent}, SelectionMode::Normal);
    setCaretPos(ensureCharPosValid(oldCaret));
    setTopLineSegment(oldTopLine, oldTopSegment);
    setOptions(oldOptions);
}

void QSynEdit::doTrimTrailingSpaces()
{
    if (mReadOnly || mDocument->empty())
        return;
    beginEditing();
    auto action=finally([this](){
        endEditing();
    });
    for (int line=0;line<mDocument->count();line++) {
        if (mDocument->getSyntaxState(line)->hasTrailingSpaces) {
                QString oldLine = mDocument->getLine(line);
                QString newLine = trimRight(oldLine);
                if (newLine.isEmpty())
                    continue;
                QString deleted = oldLine.mid(newLine.length());
                properSetLine(line,newLine,false);
                addChangeToUndo(ChangeReason::Delete,
                        CharPos{(int)newLine.length(), line},
                        CharPos{(int)oldLine.length(), line},
                        QStringList({deleted}),
                        SelectionMode::Normal
                        );
        }
    } 
}

static int matchBracketTokenKind(uint8_t kind, uint8_t openKind, uint8_t closeKind)
{
    if (kind == openKind)
        return 1;
    if (kind == closeKind)
        return -1;
    return 0;
}

CharPos QSynEdit::getMatchingBracket()
{
    return getMatchingBracket(caretPos());
}

CharPos QSynEdit::getMatchingBracket(const CharPos &pos)
{
    Q_ASSERT(validInDoc(pos));
    if (!validInDoc(pos))
        return CharPos{-1, -1};

    const QChar testCh = charAt(pos);
    struct BracketPair {
        QChar openCh;
        QChar closeCh;
        uint8_t openKind;
        uint8_t closeKind;
    };
    static const BracketPair pairs[] = {
        { QLatin1Char('('), QLatin1Char(')'), static_cast<uint8_t>(LineTokenKind::LParen), static_cast<uint8_t>(LineTokenKind::RParen) },
        { QLatin1Char('['), QLatin1Char(']'), static_cast<uint8_t>(LineTokenKind::LBracket), static_cast<uint8_t>(LineTokenKind::RBracket) },
        { QLatin1Char('{'), QLatin1Char('}'), static_cast<uint8_t>(LineTokenKind::LBrace), static_cast<uint8_t>(LineTokenKind::RBrace) },
    };
    const BracketPair *pair = nullptr;
    bool forward = false;
    for (const BracketPair &p : pairs) {
        if (testCh == p.openCh) {
            pair = &p;
            forward = true;
            break;
        }
        if (testCh == p.closeCh) {
            pair = &p;
            forward = false;
            break;
        }
    }
    if (!pair)
        return CharPos{-1, -1};

    return matchBracketPair(pos, pair->openCh, pair->closeCh,
                            pair->openKind, pair->closeKind, forward);
}

CharPos QSynEdit::matchBracketPair(const CharPos &pos, QChar openCh, QChar closeCh,
                                   uint8_t openKind, uint8_t closeKind, bool forward) const
{
    Q_ASSERT(validInDoc(pos));
    if (!validInDoc(pos))
        return CharPos{-1, -1};

    int level = 1;
    Document::LockGuard docLock(mDocument.get());
    DocumentLineTokenCursor cursor(mDocument.get());
    const int lineCount = mDocument->mLines.size();
    const int step = forward ? 1 : -1;

    for (int line = pos.line; line >= 0 && line < lineCount; line += step) {
        const QString lineText = mDocument->lineTextNoLock(line);
        const int fromCh = (forward && line == pos.line) ? pos.ch + 1 : 0;
        const int toCh = (!forward && line == pos.line) ? pos.ch : lineText.size();
        if (forward ? (fromCh >= lineText.size()) : (toCh <= 0))
            continue;
        const bool hasRaw = forward
                ? (lineText.indexOf(openCh, fromCh) >= 0 || lineText.indexOf(closeCh, fromCh) >= 0)
                : (lineText.lastIndexOf(openCh, toCh - 1) >= 0 || lineText.lastIndexOf(closeCh, toCh - 1) >= 0);
        if (!hasRaw)
            continue;

        const LineTokensView v = cursor.get(line);
        Q_ASSERT(v.tokens != nullptr);
        const QVector<LineToken> &tokens = *v.tokens;
        for (int i = 0; i < tokens.size(); ++i) {
            const LineToken &t = tokens.at(forward ? i : tokens.size() - 1 - i);
            if (forward ? (t.pos < fromCh) : (t.pos >= toCh))
                continue;
            Q_ASSERT(t.pos >= 0 && t.pos <= v.text.size());
            const int m = matchBracketTokenKind(t.kind(), openKind, closeKind);
            level += forward ? m : -m;
            if (level == 0)
                return CharPos{t.pos, line};
        }
    }
    return CharPos{-1, -1};
}

QStringList QSynEdit::content()
{
    return document()->content();
}

QString QSynEdit::text()
{
    return document()->text();
}

bool QSynEdit::validLine(int line) const
{
    return line>=0 && line<mDocument->count();
}

bool QSynEdit::validInDoc(int line, int ch) const
{
    if (ch == 0 && line ==0)
        return true;
    if (line<0 || line>=mDocument->count())
        return false;
    if (ch<0)
        return false;
    return ch <= mDocument->getLine(line).length();
}

bool QSynEdit::validCaretPos(const CharPos &pos) const
{
    if (validInDoc(pos))
        return true;
    PCodeBlock block = foldStartAtLine(pos.line);
    return foldHasHiddenLines(block) && !foldEndLineVisible(block)
            && pos.ch == getDisplayStringAtLine(pos.line).length();
}

bool QSynEdit::validGlyphStart(const CharPos &pos) const
{
    if (!validInDoc(pos))
        return validCaretPos(pos);
    return pos.ch == mDocument->charToGlyphStartChar(pos.line, pos.ch);

}


bool QSynEdit::getPositionOfMouse(CharPos &pos) const
{
    QPoint point = QCursor::pos();
    point = mapFromGlobal(point);
    return pointToCharLine(point,pos);
}

bool QSynEdit::getLineOfMouse(int &line) const
{
    QPoint point = QCursor::pos();
    point = mapFromGlobal(point);
    return pointToLine(point,line);
}

bool QSynEdit::pointToCharLine(const QPoint &point, CharPos &pos) const
{
    // Make sure it fits within the SynEdit bounds (and on the gutter)
    if ((point.x() < gutterWidth() + clientLeft())
            || (point.x()> clientWidth()+clientLeft())
            || (point.y() < clientTop())
            || (point.y() > clientTop()+clientHeight())) {
        return false;
    }

    pos = displayToBufferPos(pixelsToGlyphPos(point.x(),point.y()));
    return true;
}

bool QSynEdit::pointToLine(const QPoint &point, int &line) const
{
    if ((point.y() < clientTop())
            || (point.y() > clientTop()+clientHeight())) {
        return false;
    }
    line = rowToLine(yposToRow(point.y()));
    return true;
}

void QSynEdit::invalidateGutter()
{
    invalidateGutterLines(-1, -1);
}

void QSynEdit::invalidateGutterLine(int line)
{
    if ((line < 0) || (line >= mDocument->count()))
        return;

    invalidateGutterLines(line, line+1);
}

void QSynEdit::invalidateGutterLines(int startLine, int endLine)
{
    QRect rcInval;
    if (!isVisible())
        return;
    if (startLine == -1 && endLine == -1) {
        rcInval = QRect(0, 0, mGutterWidth, clientHeight());
        invalidateRect(rcInval);
    } else if (endLine > startLine){
        // find the visible lines first
        if (endLine < startLine)
            std::swap(endLine, startLine);
        int firstRow = windowRowOfLineSegment(startLine, 0);
        int endRow;
        if (endLine <= mDocument->count())
            endRow = windowRowOfLineSegment(endLine-1, wrapSegmentCount(endLine-1)-1);
        else
            endRow = mLinesInWindow + 2;
        // any line visible?
        int firstLineTop = std::max(firstRow*mTextHeight - (mTopPos % mTextHeight), 0);
        int lastLineBottom = std::min((endRow+1)*mTextHeight - (mTopPos % mTextHeight), clientHeight());
        if (lastLineBottom > firstLineTop) {
            rcInval = {0, firstLineTop,
                       mGutterWidth, lastLineBottom - firstLineTop};
            invalidateRect(rcInval);
        }
    }
}

/**
 * @brief Convert point on the edit (x,y) to (row,column)
 * @param x
 * @param y
 * @return
 */

VisualPos QSynEdit::pixelsToNearestGlyphPos(int x, int y) const
{
    int xpos = std::max(0, leftPos() + x - mGutterWidth - 2);
    int row = yposToRow(y);
    int line, segment;
    rowToLineSegment(row, line, segment);
    int segStartX = mOptions.testFlag(EditorOption::WordWrap) ? wrapLayout(line).segmentStartXs[segment] : 0;
    xpos += segStartX;
    if (xpos<0) {
        xpos=0;
    } else if (xpos>lineWidth(line)) {
        xpos=lineWidth(line)+1;
    } else {
        int glyphIndex = xposToGlyphIndex(line, xpos);
        int nextGlyphPos = glyphStartX(line, glyphIndex+1);
        if (nextGlyphPos - xpos < mCharWidth / 2)
            xpos = nextGlyphPos;
        else
            xpos = glyphStartX(line, glyphIndex);
    }
    return VisualPos{xpos - segStartX, row * mTextHeight};
}

VisualPos QSynEdit::pixelsToGlyphPos(int x, int y) const
{
    int xpos = std::max(0, leftPos() + x - mGutterWidth - 2);
    int row = yposToRow(y);
    int line, segment;
    rowToLineSegment(row, line, segment);
    int segStartX = mOptions.testFlag(EditorOption::WordWrap) ? wrapLayout(line).segmentStartXs[segment] : 0;
    xpos += segStartX;
    if (xpos<0) {
        xpos=0;
    } else if (xpos>lineWidth(line)) {
        xpos=lineWidth(line)+1;
    } else {
        int glyphIndex = xposToGlyphIndex(line, xpos);
        xpos = glyphStartX(line, glyphIndex);
    }
    return VisualPos{xpos - segStartX, row * mTextHeight};
}

QPoint QSynEdit::displayCoordToPixels(const VisualPos &coord) const
{
    QPoint result;
    result.setX(coord.x + textOffset());
    result.setY(coord.y - mTopPos);
    return result;
}

VisualPos QSynEdit::bufferToDisplayPos(const CharPos &p) const
{
    Q_ASSERT(validCaretPos(p));
    VisualPos result {p.ch, p.line * mTextHeight};
    if (p.line<0)
        return result;
    if (p.line<mDocument->count()) {
        int row;
        if (mOptions.testFlag(EditorOption::WordWrap)) {
            int segment;
            charToSegmentCoord(p.line, p.ch, segment, result.x);
            row = lineSegmentToRow(p.line, segment);
        } else {
            result.x = charToGlyphLeft(p.line,p.ch);
            row = lineToRow(p.line);
        }
        result.y = row * mTextHeight;
    }
    return result;
}

CharPos QSynEdit::displayToBufferPos(const VisualPos &p) const
{
    if (p.y<0)
        return CharPos{p.x,-1};
    int row = p.y / mTextHeight;
    CharPos result{p.x,row};
    if (mOptions.testFlag(EditorOption::WordWrap)) {
        int line, segment;
        rowToLineSegment(row, line, segment);
        result.line = line;
        if (line < mDocument->count())
            result.ch = segmentCoordToChar(line, segment, p.x);
        return result;
    }
    // Account for code folding
    result.line = rowToLine(row);
    // Account for tabs
    if (result.line < mDocument->count() ) {
        result.ch = xposToGlyphStartChar(result.line,p.x);
    }
    return result;
}

int QSynEdit::leftSpaces(const QString &lineText) const
{
    int result = 0;
    for (QChar ch : lineText) {
        if (ch == '\t') {
            result += tabSize() - (result % tabSize());
        } else if (ch == ' ') {
            result++;
        } else {
            break;
        }
    }
    return result;
}

QString QSynEdit::genSpaces(int charCount) const
{
    if (indentType() == IndentStyleType::Tab && tabSize() > 0) {
        return QString(charCount / tabSize(),'\t') + QString(charCount % tabSize(),' ');
    } else {
        return QString(charCount,' ');
    }
}

int QSynEdit::charToGlyphLeft(int line, int ch) const
{
    QString s = getDisplayStringAtLine(line);
    Q_ASSERT(ch>=0 && ch<=s.length());
    return charToGlyphStartX(line, s, ch);
}

int QSynEdit::charToGlyphLeft(int line, const QString &s, int ch) const
{
    return charToGlyphStartX(line, s, ch);
}

// }

int QSynEdit::xposToGlyphStartChar(int line, int xpos) const
{
    Q_ASSERT(line>=0 && line < mDocument->count());
    QString s = getDisplayStringAtLine(line);
    return xposToGlyphStartChar(line,s,xpos);
}

int QSynEdit::xposToGlyphStartChar(int line, const QString &s, int xpos) const
{
    Q_ASSERT(line>=0 && line < mDocument->count());
    if (mDocument->getLine(line) == s) {
        const WrapLayout &layout = wrapLayout(line);
        int glyphIdx = searchForSegmentIdx(layout.glyphStartXList, layout.totalWidth, xpos);
        return mDocument->glyphStartChar(line, glyphIdx);
    }
    int width;
    QVector<int> glyphPositionList = mGlyphCalculator.calcGlyphPositionList(s, width);
    int glyphIdx = searchForSegmentIdx(glyphPositionList, width, xpos);
    return mDocument->glyphStartChar(line, glyphIdx);
}

int QSynEdit::xposToGlyphLeft(int line, int xpos) const
{
    Q_ASSERT(line>=0 && line < mDocument->count());
    int glyphIndex = xposToGlyphIndex(line,xpos);
    return glyphStartX(line,glyphIndex);
}

// {
//     Q_ASSERT(line>=1 && line <= mDocument->count());
//     int glyphIndex = xposToGlyphIndex(line-1,xpos);
//     return glyphStartX(line-1,glyphIndex) + mDocument->glyphLength(line-1,glyphIndex)+1;
// }

int QSynEdit::stringWidth(const QString &lineText, int left) const
{
    return mGlyphCalculator.stringWidth(lineText, left);
}

int QSynEdit::lineWidth(int line) const
{
    if (line>=0 && line < mDocument->count())
        return wrapLayout(line).totalWidth;
    return 0;
}

int QSynEdit::lineWidth(int line, const QString &newText) const
{
    if (line<0 || line >= mDocument->count())
        return 0;
    if (mDocument->getLine(line)==newText)
        return wrapLayout(line).totalWidth;
    return mGlyphCalculator.stringWidth(newText,0);
}

int QSynEdit::maxLineWidth() const
{
    if (mMaxLineWidthMaybeStale)
        return -1;
    if (mMaxLineWidthSeq != 0) {
        auto it = mWrapLayouts.constFind(mMaxLineWidthSeq);
        if (it != mWrapLayouts.constEnd())
            return it->totalWidth;
        mMaxLineWidthSeq = 0;
        mMaxLineWidthMaybeStale = true;
        noteMaxLineWidthDirty();
    }
    if (mDocument->empty())
        return 0;
    return -1;
}

PackedIntList QSynEdit::glyphStartXList(int line) const
{
    return wrapLayout(line).glyphStartXList;
}

int QSynEdit::glyphStartX(int line, int glyphIdx) const
{
    if (line<0 || line>=mDocument->count())
        return 0;
    if (glyphIdx<0)
        return 0;
    const WrapLayout &layout = wrapLayout(line);
    if (glyphIdx >= layout.glyphStartXList.length())
        return layout.totalWidth;
    return layout.glyphStartXList[glyphIdx];
}

int QSynEdit::glyphWidth(int line, int glyphIdx) const
{
    if (line<0 || line>=mDocument->count())
        return 0;
    const WrapLayout &layout = wrapLayout(line);
    return calcSegmentInterval(layout.glyphStartXList, layout.totalWidth, glyphIdx);
}

int QSynEdit::glyphWidth(const QString &glyph, int left) const
{
    return mGlyphCalculator.glyphWidth(glyph, left);
}

int QSynEdit::xposToGlyphIndex(int line, int xpos) const
{
    if (line<0 || line>=mDocument->count())
        return 0;
    const WrapLayout &layout = wrapLayout(line);
    return searchForSegmentIdx(layout.glyphStartXList, layout.totalWidth, xpos);
}

int QSynEdit::charToGlyphStartX(int line, int charPos) const
{
    if (line<0 || line>=mDocument->count())
        return 0;
    QString lineText = mDocument->getLine(line);
    PackedIntList glyphStartCharList = mDocument->getGlyphStartCharList(line, lineText);
    int glyphIdx = searchForSegmentIdx(glyphStartCharList, lineText.length(), charPos);
    return glyphStartX(line, glyphIdx);
}

int QSynEdit::charToGlyphStartX(int line, const QString &newStr, int charPos) const
{
    if (line>=0 && line<mDocument->count() && mDocument->getLine(line) == newStr)
        return charToGlyphStartX(line, charPos);
    PackedIntList glyphStartCharList = calcGlyphStartCharList(newStr);
    int glyphIdx = searchForSegmentIdx(glyphStartCharList, newStr.length(), charPos);
    int width;
    QVector<int> glyphStartXList = mGlyphCalculator.calcGlyphPositionList(newStr, width);
    if (glyphIdx<glyphStartCharList.length())
        return glyphStartXList[glyphIdx];
    return width;
}

int QSynEdit::spaceWidth() const
{
    return mGlyphCalculator.spaceWidth();
}

void QSynEdit::invalidateAllLineMetrics()
{
    mWrapLayouts.clear();
    mWrapMissingSeqs.clear();
    for (int line = 0; line < mDocument->count(); ++line)
        mWrapMissingSeqs.insert(mDocument->getLineSeq(line));
    mWrapGeneration++;
    mWrapDirtySeqs.clear();
    mWrapAllComputed = false;
    mMaxLineWidthSeq = 0;
    mMaxLineWidthMaybeStale = true;
    noteMaxLineWidthDirty();
    // every cached layout is gone: the row index falls back to the
    // 1-segment estimate for all lines (hidden flags are kept)
    mRowIndex.resetSegCounts();
    // re-sync mTopPos with the fresh (estimate) mapping: the anchor is
    // authoritative, so the pixel offset must be re-derived from it —
    // otherwise painting maps the stale pixel value through the reset tree
    // and shows the wrong content until the next sweep completes
    recalcTopPosFromAnchor();
    // eager: recompute in the background on every full invalidation
    scheduleWrapLayoutJob();
}


void QSynEdit::compactLineMetrics()
{
    // entries of deleted lines are unreachable (seqs are never reused) but
    // would leak; rebuild when the map grows well past the line count
    if (mWrapLayouts.size() > 2*mDocument->count()+64) {
        Document::LockGuard guard(mDocument.get());
        for (auto it = mWrapLayouts.begin(); it != mWrapLayouts.end();) {
            if (!mDocument->isLineSeqExistsNoLock(it.key()))
                it = mWrapLayouts.erase(it);
            else
                ++it;
        }
    }
}

void QSynEdit::noteMaxLineWidthDirty() const
{
    mMaxLineWidthUpdatePending = true;
}

void QSynEdit::recomputeMaxLineWidthAndNotify() const
{
    int maxWidth = -1;
    size_t maxSeq = 0;
    bool complete = true;
    for (int line = 0; line < mDocument->count(); ++line) {
        size_t seq = mDocument->getLineSeq(line);
        auto it = mWrapLayouts.constFind(seq);
        if (it == mWrapLayouts.constEnd()) {
            complete = false;
            continue;
        }
        if (it->totalWidth > maxWidth) {
            maxWidth = it->totalWidth;
            maxSeq = seq;
        }
    }
    if (maxSeq != 0)
        mMaxLineWidthSeq = maxSeq;
    mMaxLineWidthMaybeStale = !complete;
    if (complete)
        finalizeMaxLineWidth();
}

void QSynEdit::finalizeMaxLineWidth() const
{
    if (!mMaxLineWidthUpdatePending || mMaxLineWidthMaybeStale)
        return;
    if (mMaxLineWidthSeq == 0 && !mDocument->empty())
        return;
    mMaxLineWidthUpdatePending = false;
    updateHScrollBarLater();
}

int QSynEdit::getLineIndent(const QString &lineText) const
{
    int indents = 0;
    for (QChar ch:lineText) {
        switch(ch.unicode()) {
        case '\t':
            indents+=tabSize();
            break;
        case ' ':
            indents+=1;
            break;
        default:
            return indents;
        }
    }
    return indents;
}

int QSynEdit::rowToLine(int row) const
{
    int line, segment;
    mRowIndex.lineSegAtVisibleRow(row, line, segment);
    return line;
}

int QSynEdit::lineToRow(int line) const
{
    return mRowIndex.visibleSegsBefore(line);
}


void QSynEdit::setDefaultKeystrokes()
{
    mKeyStrokes.resetDefaults();
}

void QSynEdit::setExtraKeystrokes()
{
    mKeyStrokes.setExtraKeyStrokes();
}

void QSynEdit::invalidateLine(int line)
{
    if (line<0 || (line>=mDocument->count() &&
                   line!=0) || !isVisible())
        return;

    // invalidate text area of this line (all of its wrap segments);
    // the window row is walked from the anchor: exact under any mapping
    // state, and lines outside the window need no repaint
    int row = windowRowOfLineSegment(line, 0);
    int y = row * mTextHeight - (mTopPos % mTextHeight);
    int height = mTextHeight * wrapSegmentCount(line);
    if (y + height >= 0 && y < clientHeight()) {
        QRect rcInval = { mGutterWidth, y, clientWidth(), height };
        invalidateRect(rcInval);
    }
}

void QSynEdit::invalidateLines(int startLine, int endLine)
{
    if (!isVisible())
        return;
    if (startLine == -1 && endLine == -1) {
        QRect rcInval = clientRect();
        rcInval.setLeft(rcInval.left()+mGutterWidth);
        invalidateRect(rcInval);
    } else if (startLine < endLine){
        startLine = std::max(startLine, 0);
        endLine = std::max(endLine, 0);

        // window rows walked from the anchor (exact under any mapping
        // state), capped outside the window
        int firstRow = windowRowOfLineSegment(startLine, 0);
        int lastRow;
        if (endLine>= mDocument->count())
            lastRow = mLinesInWindow + 2; // paint empty space beyond last line
        else
            lastRow = windowRowOfLineSegment(endLine-1, wrapSegmentCount(endLine-1)-1);

        int firstLineTop = std::max(firstRow*mTextHeight - (mTopPos % mTextHeight), 0);
        int lastLineBottom = std::min((lastRow+1)*mTextHeight - (mTopPos % mTextHeight),
                                      clientHeight());

        // qDebug()<<firstLineTop<<lastLineBottom<<firstLine<<lastLine;
        // any line visible?
        if (lastLineBottom > firstLineTop) {
            QRect rcInval = {
                clientLeft()+mGutterWidth,
                firstLineTop,
                clientWidth(), lastLineBottom - firstLineTop
            };
            invalidateRect(rcInval);
        }
        // qDebug()<<rcInval;
    }
}

void QSynEdit::invalidateSelection()
{
    invalidateLines(selBegin().line, selEnd().line+1);
}

void QSynEdit::invalidateRect(const QRect &rect)
{
    viewport()->update(rect);
}

void QSynEdit::invalidate()
{
    viewport()->update();
}

bool QSynEdit::selAvail() const
{
    // a selection exists iff its anchor differs from its active end,
    // even if its content is empty (e.g. a zero-width column selection)
    return mSelectionBegin != mSelectionEnd;
}

bool QSynEdit::hasSelContent() const
{
    if (!selAvail())
        return false;
    if (mActiveSelectionMode != SelectionMode::Column)
        return true;
    if (mSelectionBegin.line == mSelectionEnd.line)
        return true; // same line and begin != end, so chars differ
    VisualPos coordBegin = bufferToDisplayPos(mSelectionBegin);
    VisualPos coordEnd = bufferToDisplayPos(mSelectionEnd);
    return coordBegin.x != coordEnd.x;
}

QString QSynEdit::wordAtCursor() const
{
    return tokenAt(caretPos());
}

QString QSynEdit::tokenAt(const CharPos &pos) const
{
    Q_ASSERT(validInDoc(pos));
    int start;
    QString token;
    PTokenAttribute attr;
    if (getTokenAttr(pos, token, start, attr)) {
        return token;
    }
    return QString();
}

QChar QSynEdit::charAt(const CharPos &pos) const
{
    if ((pos.line >= 0) && (pos.line < mDocument->count())) {
        QString lineText = mDocument->getLine(pos.line);
        int len = lineText.length();
        if (len == 0)
            return QChar(0);
        if (pos.ch<0 || pos.ch>=len)
            return QChar(0);
        return lineText[pos.ch];
    }
    return QChar(0);
}

void QSynEdit::setCaretAndSelection(const CharPos &posCaret, const CharPos &posSelBegin, const CharPos &posSelEnd)
{
    // Note: this function does NOT touch the active selection mode.
    // Callers that intend a normal-mode selection must reset the mode
    // themselves; mode-preserving (e.g. column-mode) code should use
    // the internal setters instead.
    beginInternalChanges();
    internalSetCaretPos(ensureCaretPosValid(posCaret));
    internalSetSelBegin(ensureCaretPosValid(posSelBegin));
    internalSetSelEnd(ensureCaretPosValid(posSelEnd));
    endInternalChanges();
}

void QSynEdit::loadFromFile(const QString& filename, const QByteArray& encoding, QByteArray& realEncoding)
{
    beginEditing();
    resetEditState();
    mDocument->loadFromFile(filename, encoding, realEncoding);
    setStatusChanged(StatusChange::FileLoaded);
    endEditing();
}

void QSynEdit::loadContent(const QString &text)
{
    beginEditing();
    resetEditState();
    mDocument->setText(text);
    endEditing();
}

void QSynEdit::loadContent(const QStringList &text)
{
    beginEditing();
    resetEditState();
    mDocument->setContents(text);
    endEditing();
}

void QSynEdit::collapseAll()
{
    beginInternalChanges();
    foreach(const PCodeBlock &block, mCodeBlocks){
        block->collapsed=true;
    }
    updateHScrollbar();
    updateVScrollbar();
    ensureCaretVisible();
    invalidate();
    endInternalChanges();
}

void QSynEdit::unCollpaseAll()
{
    beginInternalChanges();
    foreach(const PCodeBlock &block, mCodeBlocks){
        block->collapsed=false;
    }
    updateHScrollbar();
    updateVScrollbar();
    ensureCaretVisible();
    invalidate();
    endInternalChanges();
}

namespace {
CharPos lineEndPos(const QSynEdit *editor, int line)
{
    if (line + 1 < editor->lineCount())
        return CharPos{0, line + 1};
    return CharPos{(int)(editor->lineText(line).length()) , line};
}

bool hasSingleFullLineSelection(const QSynEdit *editor)
{
    if (editor->activeSelectionMode() != SelectionMode::Normal)
        return false;
    CharPos start = editor->selBegin();
    CharPos end = editor->selEnd();
    if (end < start)
        std::swap(start, end);
    if (start.ch != 0)
        return false;
    if (end.line == start.line + 1)
        return end.ch == 0;
    if (end.line == start.line)
        return end.ch == editor->lineText(start.line).length();
    return false;
}
}

void QSynEdit::processGutterClick(QMouseEvent *event)
{
    int x = event->pos().x();
    int y = event->pos().y();
    int row = yposToRow(y);
    int line = rowToLine(row);

    // Check if we clicked on a folding thing
    if (useCodeFolding()) {
        PCodeBlock foldRange = foldStartAtLine(line);
        if (foldRange) {
            // See if we actually clicked on the rectangle...
            QRect rect;
            rect.setLeft(mGutterWidth - mGutter.rightOffset());
            rect.setRight(rect.left() + mGutter.rightOffset() - 4);
            rect.setTop(row * mTextHeight - mTopPos);
            rect.setBottom(rect.top() + mTextHeight - 1);
            if (rect.contains(event->pos())) {
                setCaretPos(CharPos{0, foldRange->fromLine});
                if (foldRange->collapsed)
                    uncollapse(foldRange);
                else
                    collapse(foldRange);
                return;
            }
        }
    }

    if (line >= 0 && line < mDocument->count()
            && event->button() == Qt::LeftButton
            && mGutter.showLineNumbers() && x >= mGutter.leftOffset()) {
        CharPos start{0, line};
        CharPos end = lineEndPos(this, line);
        if (event->modifiers() == Qt::ShiftModifier
                && hasSingleFullLineSelection(this)) {
            CharPos selectedStart = std::min(selBegin(), selEnd());
            CharPos selectedEnd = std::max(selBegin(), selEnd());
            if (selectedStart < start)
                start = selectedStart;
            if (end < selectedEnd)
                end = selectedEnd;
        }
        setActiveSelectionMode(SelectionMode::Normal);
        setCaretAndSelection(caretPos(), start, end);
        return;
    }

    // If not, check gutter marks
    if (line>=0 && line < mDocument->count()) {
        emit gutterClicked(event->button(),x,y,line);
    }
}

void QSynEdit::clearUndo()
{
    mUndoList->clear();
    mRedoList->clear();
}

void QSynEdit::showCaret()
{
    if (mBlinkTimerId!=0)
        killTimer(mBlinkTimerId);
    mBlinkTimerId = startTimer(500);
    mBlinkStatus = 1;
    updateCaret();
}

void QSynEdit::hideCaret()
{
    if (mBlinkTimerId!=0) {
        killTimer(mBlinkTimerId);
        mBlinkTimerId = 0;
        mBlinkStatus = 0;
        updateCaret();
    }
}

bool QSynEdit::inSelection(const CharPos &pos) const
{
    CharPos blockBegin = selBegin();
    CharPos blockEnd = selEnd();
    if ((pos.line >= blockBegin.line) && (pos.line <= blockEnd.line) &&
            ((blockBegin.line != blockEnd.line) || (blockBegin.ch != blockEnd.ch))) {
        if (mActiveSelectionMode == SelectionMode::Column) {
            if (blockBegin.ch > blockEnd.ch)
                return (pos.ch >= blockEnd.ch) && (pos.ch < blockBegin.ch);
            else if (blockBegin.ch < blockEnd.ch)
                return (pos.ch >= blockBegin.ch) && (pos.ch < blockEnd.ch);
            else
                return false;
        } else
            return ((pos.line > blockBegin.line) || (pos.ch >= blockBegin.ch)) &&
      ((pos.line < blockEnd.line) || (pos.ch < blockEnd.ch));
    } else
        return false;
}

CharPos QSynEdit::findNextChar(const CharPos &pos, CharType type) const
{
    Q_ASSERT(validInDoc(pos));
    int ch = pos.ch;
    int line = pos.line;
    if (mDocument->count()<=0)
        return CharPos{};
    while (line < mDocument->count()) {
        QString s = mDocument->getLine(line);
        int lineLen = s.length();
        while (ch<lineLen) {
            if (type == CharType::SpaceChar && isSpaceChar(s[ch]))
                return CharPos{ch,line};
            else if (type == CharType::NonSpaceChar && !isSpaceChar(s[ch]))
                return CharPos{ch,line};
            ch++;
        }
        line++;
        ch = 0;
        continue;
    }
    return CharPos{};
}

CharPos QSynEdit::findPrevChar(const CharPos &pos, CharType type) const
{
    Q_ASSERT(validInDoc(pos));
    int ch = pos.ch-1;
    int line = pos.line;
    QString s = mDocument->getLine(line);
    if (ch>=s.length())
        ch = s.length()-1;
    while (line >=0 ) {
        while (ch>=0) {
            if (type == CharType::SpaceChar && isSpaceChar(s[ch]))
                return CharPos{ch,line};
            else if (type == CharType::NonSpaceChar && !isSpaceChar(s[ch]))
                return CharPos{ch,line};
            ch--;
        }
        line--;
        if (line>=0) {
            s = mDocument->getLine(line);
            ch = s.length()-1;
        }
    }
    return CharPos{};
}

bool QSynEdit::inWord(const CharPos &pos) const
{
    Q_ASSERT(validInDoc(pos));
    return !isSpaceChar(charAt(pos));
}

CharPos QSynEdit::getTokenBegin(const CharPos &pos) const
{
    Q_ASSERT(validInDoc(pos));
    int start;
    QString token;
    PTokenAttribute attr;
    if (getTokenAttr(pos, token, start, attr)) {
        if (!token.isEmpty())
            return CharPos(start, pos.line);
    }
    return pos;
}


CharPos QSynEdit::getTokenEnd(const CharPos &pos) const
{
    Q_ASSERT(validInDoc(pos));
    int start;
    QString token;
    PTokenAttribute attr;
    if (getTokenAttr(pos, token, start, attr)) {
        if (!token.isEmpty())
            return CharPos(start+token.length(), pos.line);
    }
    return pos;
}

CharPos QSynEdit::prevWordBegin(CharPos pos) const
{
    Q_ASSERT(validInDoc(pos));
    if (pos.ch == 0
            || pos.ch >= mDocument->getLine(pos.line).length()
            || isSpaceChar(charAt(pos))) {
        CharPos p = prevNonSpaceChar(pos);
        if (p.isValid())
            return getTokenBegin(p);
        else
            return fileBegin();
    } else {
        CharPos p=getTokenBegin(pos);
        if (p==pos) {// pos at word start
            p = prevNonSpaceChar(pos);
            if (p.isValid())
                return getTokenBegin(p);
            else
                return fileBegin();
         } else
            return p;
    }
}

CharPos QSynEdit::prevWordEnd(const CharPos &pos) const
{
    Q_ASSERT(validInDoc(pos));
    CharPos p;
    if (pos.ch == 0) {
        p = prevNonSpaceChar(pos);
    } else if (pos.ch >= mDocument->getLine(pos.line).length()) {
        p = prevSpaceChar(CharPos{(int)mDocument->getLine(pos.line).length()-1,pos.line});
        if (p.isValid())
            p = prevNonSpaceChar(p);
    } else if (isSpaceChar(charAt(CharPos{pos.ch-1,pos.line}))){
        p = prevNonSpaceChar(pos);
    } else {
        p = prevSpaceChar(pos);
        if (p.isValid())
            p = prevNonSpaceChar(p);
    }
    if (!p.isValid())
        return fileBegin();
    p.ch++;
    return p;
}

CharPos QSynEdit::nextWordBegin(const CharPos &pos) const
{
    Q_ASSERT(validInDoc(pos));
    CharPos p;
    if (pos.ch>=mDocument->getLine(pos.line).length()
            || isSpaceChar(charAt(pos))) {
        p = nextNonSpaceChar(pos);
    } else {
        p = getTokenEnd(pos);
        if (p.isValid()) {
            if (isSpaceChar(charAt(p)))
                p = nextNonSpaceChar(p);
        }
    }
    return (p.isValid())?p:fileEnd();
}

CharPos QSynEdit::nextWordEnd(const CharPos &pos) const
{
    Q_ASSERT(validInDoc(pos));
    CharPos p;
    if (pos.ch>=mDocument->getLine(pos.line).length()
            || isSpaceChar(charAt(pos))) {
        p = nextNonSpaceChar(pos);
        if (p.isValid())
            p = getTokenEnd(p);
    } else {
        p = getTokenEnd(pos);
    }
    return (p.isValid())?p:fileEnd();
}

CharPos QSynEdit::lineBegin(int line) const
{
    Q_ASSERT(line>=0 && line<mDocument->count());
    return CharPos{0, line};
}

CharPos QSynEdit::lineEnd(int line) const
{
    Q_ASSERT(line>=0 && line<mDocument->count());
    return CharPos{(int)mDocument->getLine(line).length(), line};
}

bool QSynEdit::getContainingBlockStart(const CharPos &pos, CharPos &blockStart) const
{
    if (!useCodeFolding())
        return false;

    if (!validInDoc(pos))
        return false;

    if (mSyntaxer->language()!=ProgrammingLanguage::CPP)
        return false;

    const CharPos found = matchBracketPair(pos, QLatin1Char('{'), QLatin1Char('}'),
                                           static_cast<uint8_t>(LineTokenKind::LBrace),
                                           static_cast<uint8_t>(LineTokenKind::RBrace), false);
    if (found.isValid()) {
        blockStart = found;
        return true;
    }
    blockStart = fileBegin();
    return false;
}

bool QSynEdit::getContainingBlockEnd(const CharPos &pos, CharPos &blockEnd) const
{
    if (!useCodeFolding())
        return false;

    if (!validInDoc(pos))
        return false;

    if (mSyntaxer->language()!=ProgrammingLanguage::CPP)
        return false;

    const CharPos found = matchBracketPair(pos, QLatin1Char('{'), QLatin1Char('}'),
                                           static_cast<uint8_t>(LineTokenKind::LBrace),
                                           static_cast<uint8_t>(LineTokenKind::RBrace), true);
    if (found.isValid()) {
        blockEnd = found;
        return true;
    }
    blockEnd = fileEnd();
    return false;
}

CharPos QSynEdit::fileEnd() const
{
    int line = mDocument->count()-1;
    return CharPos{(int)mDocument->getLine(line).length(),line};
}

void QSynEdit::selCurrentToken()
{
    selTokenAt(caretPos());
}

void QSynEdit::selTokenAt(const CharPos &pos)
{
    Q_ASSERT(validInDoc(pos));
    beginInternalChanges();
    int start;
    QString token;
    PTokenAttribute attr;
    TokenType tokenType;
    auto isWordChar = [this](QChar ch) {
        return isIdentChar(ch);
    };
    auto isEscapeToken = [](const QString &text) {
        if (text.length() < 2 || !text.startsWith('\\'))
            return false;
        switch (text[1].unicode()) {
        case '\'':
        case '"':
        case '?':
        case 'a':
        case 'b':
        case 'f':
        case 'n':
        case 'r':
        case 't':
        case 'v':
        case '\\':
        case '0':
        case '1':
        case '2':
        case '3':
        case '4':
        case '5':
        case '6':
        case '7':
        case '8':
        case '9':
        case 'x':
        case 'u':
        case 'U':
            return true;
        default:
            return false;
        }
    };
    bool endOfLine = pos.ch == mDocument->getLine(pos.line).length() && pos.ch > 0;
    bool hasToken = endOfLine
            ? getTokenAttr(CharPos{pos.ch - 1, pos.line}, token, start, attr, &tokenType)
            : getTokenAttr(pos, token, start, attr, &tokenType);
    if (hasToken) {
        bool extracted = endOfLine && tokenType != TokenType::Default;
        int offset = pos.ch - start;
        if ((tokenType == TokenType::String || tokenType == TokenType::Character)
                && isEscapeToken(token))
            extracted = true;
        if (!extracted && start == pos.ch && !token.isEmpty()
                && !isWordChar(token.front()) && pos.ch > 0
                && (offset >= token.length() || token[offset] != '\\')) {
            QString previousToken;
            int previousStart;
            if (getTokenAttr(CharPos{pos.ch - 1, pos.line},
                             previousToken, previousStart, attr)
                    && previousStart + previousToken.length() == pos.ch) {
                if (isEscapeToken(previousToken)) {
                    token = previousToken;
                    start = previousStart;
                    extracted = true;
                } else {
                    int wordStart = previousToken.length();
                    while (wordStart > 0 && isWordChar(previousToken[wordStart - 1]))
                        --wordStart;
                    if (wordStart < previousToken.length()) {
                        token = previousToken.mid(wordStart);
                        start = previousStart + wordStart;
                        extracted = true;
                    }
                }
            }
        }
        if (!extracted && tokenType == TokenType::Default
                && mSyntaxer->language() == ProgrammingLanguage::CPP) {
            QString lineText = mDocument->getLine(pos.line);
            int bodyStart = 0;
            while (bodyStart < lineText.length() && isSpaceChar(lineText[bodyStart]))
                ++bodyStart;
            if (bodyStart < lineText.length() && lineText[bodyStart] == '#')
                ++bodyStart;
            while (bodyStart < lineText.length() && isSpaceChar(lineText[bodyStart]))
                ++bodyStart;
            while (bodyStart < lineText.length() && isWordChar(lineText[bodyStart]))
                ++bodyStart;
            while (bodyStart < lineText.length() && isSpaceChar(lineText[bodyStart]))
                ++bodyStart;
            while (bodyStart < lineText.length() && isWordChar(lineText[bodyStart]))
                ++bodyStart;
            PSyntaxer syntaxer = mDocument->createSyntaxerInstance();
            syntaxer->resetState();
            syntaxer->setLine(0, lineText.mid(bodyStart), 0);
            int bodyOffset = pos.ch - bodyStart - (endOfLine ? 1 : 0);
            QString previousToken;
            int previousStart = 0;
            while (!syntaxer->eol()) {
                QString currentToken = syntaxer->getToken();
                int currentStart = syntaxer->getTokenPos();
                int currentEnd = currentStart + currentToken.length();
                if (bodyOffset >= currentStart && bodyOffset < currentEnd) {
                    int currentOffset = bodyOffset - currentStart;
                    if (isEscapeToken(currentToken)) {
                        token = currentToken;
                        start = bodyStart + currentStart;
                        extracted = true;
                        break;
                    }
                    if (!endOfLine && currentOffset == 0 && !currentToken.isEmpty()
                            && !isWordChar(currentToken.front()) && !previousToken.isEmpty()
                            && previousStart + previousToken.length() == currentStart) {
                        if (isEscapeToken(previousToken)) {
                            token = previousToken;
                            start = bodyStart + previousStart;
                            extracted = true;
                            break;
                        }
                        int wordStart = previousToken.length();
                        while (wordStart > 0 && isWordChar(previousToken[wordStart - 1]))
                            --wordStart;
                        if (wordStart < previousToken.length()) {
                            token = previousToken.mid(wordStart);
                            start = bodyStart + previousStart + wordStart;
                            extracted = true;
                            break;
                        }
                    }
                    if (currentOffset > 0 && !isWordChar(currentToken[currentOffset])
                            && isWordChar(currentToken[currentOffset - 1])) {
                        int wordStart = currentOffset;
                        while (wordStart > 0 && isWordChar(currentToken[wordStart - 1]))
                            --wordStart;
                        token = currentToken.mid(wordStart, currentOffset - wordStart);
                        currentStart += wordStart;
                    } else if (isWordChar(currentToken[currentOffset])) {
                        int wordStart = currentOffset;
                        int wordEnd = currentOffset + 1;
                        while (wordStart > 0 && isWordChar(currentToken[wordStart - 1]))
                            --wordStart;
                        while (wordEnd < currentToken.length() && isWordChar(currentToken[wordEnd]))
                            ++wordEnd;
                        token = currentToken.mid(wordStart, wordEnd - wordStart);
                        currentStart += wordStart;
                    } else {
                        token = currentToken;
                    }
                    start = bodyStart + currentStart;
                    extracted = true;
                    break;
                }
                previousToken = currentToken;
                previousStart = currentStart;
                syntaxer->next();
            }
        }
        if (!extracted) {
            if (offset > 0 && offset < token.length()
                    && !isWordChar(token[offset]) && isWordChar(token[offset - 1])) {
                int wordStart = offset;
                while (wordStart > 0 && isWordChar(token[wordStart - 1]))
                    --wordStart;
                token = token.mid(wordStart, offset - wordStart);
                start += wordStart;
            } else if (offset >= 0 && offset < token.length() && isWordChar(token[offset])) {
                int wordStart = offset;
                int wordEnd = offset + 1;
                while (wordStart > 0 && isWordChar(token[wordStart - 1]))
                    --wordStart;
                while (wordEnd < token.length() && isWordChar(token[wordEnd]))
                    ++wordEnd;
                token = token.mid(wordStart, wordEnd - wordStart);
                start += wordStart;
            }
        }
    }
    if (!token.isEmpty()) {
        CharPos wordStart{start, pos.line};
        CharPos wordEnd{start+(int)token.length(), pos.line};
        setActiveSelectionMode(SelectionMode::Normal);
        setCaretAndSelection(wordEnd, wordStart, wordEnd);
    }
    endInternalChanges();
}

void QSynEdit::doExpandSelection(const CharPos &pos)
{
    Q_ASSERT(validInDoc(pos));
    //todo
}

void QSynEdit::doShrinkSelection(const CharPos &pos)
{
    Q_ASSERT(validInDoc(pos));
    //todo
}

bool QSynEdit::shouldInsertAfterCurrentLine(int line, const QString &newLineText, const QString &newLineText2) const
{
    // the split order decides which half keeps the line's identity (seq):
    // fold blocks and marks track lines by seq, so the half carrying block
    // tokens must stay on the original line object. If the left half has no
    // block delta the tokens are in the right half -> insert before.
    if (newLineText2.trimmed().isEmpty())
        return true;
    PSyntaxState oldState = mDocument->getSyntaxState(line);
    PSyntaxState newState = calcSyntaxStateAtLine(line, newLineText);
    if (newState->blockStarted == 0 && newState->blockEnded==0
            && newState->blockEvents.isEmpty())
        return false;
    return true;
}

bool QSynEdit::shouldDeleteNextLine(int line, const QString &currentLineText, const QString &nextLineText) const
{
    Q_UNUSED(currentLineText);
    Q_ASSERT(line+1<mDocument->count());
    if (nextLineText.trimmed().isEmpty())
        return true;
    PSyntaxState prevLineState = mDocument->getSyntaxState(line);
    if (prevLineState->blockStarted == 0 && prevLineState->blockEnded==0
            && prevLineState->blockEvents.isEmpty())
        return false;
    return true;
}

void QSynEdit::calcEffectiveFromToLine(const CharPos &startPos, const CharPos &endPos, int &fromLine, int &toLine)
{
    Q_ASSERT(validInDoc(startPos));
    Q_ASSERT(validInDoc(endPos));
    Q_ASSERT(startPos <= endPos);
    fromLine = startPos.line;
    toLine = endPos.line;
    if (startPos.line == endPos.line) {
        return;
    }
    if (endPos.ch == 0) {
        toLine--;
    }
    if (startPos.ch >= mDocument->getLine(startPos.line).length()) {
        fromLine++;
    }
    if (fromLine>toLine) {
        fromLine = toLine;
    }
}

int QSynEdit::calcIndentSpaces(int line, const QString& lineText, bool addIndent, IndentCalcCache *cache)
{
    line = std::min(line, mDocument->count());
    if (line<=0)
        return 0;
    if (mIndenter) {
        return mIndenter->calcIndentSpaces(line,lineText,addIndent,this,cache);
    }
    // find the first non-empty preceeding line
    int startLine = line-1;
    QString startLineText;
    while (startLine>=0) {
        startLineText = mDocument->getLine(startLine);
        if (!startLineText.trimmed().isEmpty()) {
            break;
        }
        startLine--;
    }
    int indentSpaces = 0;
    if (startLine>=0) {
        //calculate the indents of last statement;
        indentSpaces = leftSpaces(startLineText);
    }
    return std::max(0,indentSpaces);
}

bool QSynEdit::shouldRecalcIndent(int line)
{
    if (!mOptions.testFlag(EditorOption::AutoIndent))
        return false;
    if (mIndenter) {
        return mIndenter->shouldRecalcIndent(line,this);
    }
    return true;
}

void QSynEdit::doSelectAll()
{
    beginInternalChanges();
    auto action = finally([this](){
        endInternalChanges();
    });
    setActiveSelectionMode(SelectionMode::Normal);
    setCaretAndSelection(caretPos(), fileBegin(), fileEnd());
}

void QSynEdit::doComment()
{

    if (mReadOnly || mDocument->empty())
        return;
    if (mSyntaxer->lineCommentSymbol().isEmpty())
        return;
    beginEditing();
    CharPos origBlockBegin, origBlockEnd, origCaret;
    int fromLine, toLine;
    origBlockBegin = selBegin();
    origBlockEnd = selEnd();
    origCaret = caretPos();
    calcEffectiveFromToLine(origBlockBegin,origBlockEnd, fromLine, toLine);
    QString lineCommentSymbol = mSyntaxer->lineCommentSymbol();
    int symbolLen = lineCommentSymbol.length();
    for (int i = fromLine; i<=toLine; i++) {
        properSetLine(i, lineCommentSymbol + mDocument->getLine(i), i==toLine);
        addChangeToUndo(ChangeReason::Insert,
              CharPos{0, i},
              CharPos{symbolLen, i},
              QStringList(), SelectionMode::Normal);
        // Move begin of selection
        if (i == origBlockBegin.line)
            origBlockBegin.ch+=symbolLen;
        // Move end of selection
        if (i == origBlockEnd.line)
            origBlockEnd.ch+=symbolLen;
        // Move caret
        if (i == origCaret.line)
            origCaret.ch+=symbolLen;
    }
    setActiveSelectionMode(SelectionMode::Normal);
    setCaretAndSelection(origCaret, origBlockBegin, origBlockEnd);
    endEditing();
}

void QSynEdit::doUncomment()
{
    if (mReadOnly || mDocument->empty())
        return;
    if (mSyntaxer->lineCommentSymbol().isEmpty())
        return;
    beginEditing();
    QString lineCommentSymbol=mSyntaxer->lineCommentSymbol();
    int symbolLen = lineCommentSymbol.length();
    QStringList changeText({lineCommentSymbol});
    CharPos origBlockBegin, origBlockEnd, origCaret;
    int fromLine,toLine;
    origBlockBegin = selBegin();
    origBlockEnd = selEnd();
    origCaret = caretPos();
    calcEffectiveFromToLine(origBlockBegin,origBlockEnd, fromLine, toLine);
    for (int i = fromLine; i<= toLine; i++) {
        QString s = mDocument->getLine(i);
        if (!s.trimmed().startsWith(lineCommentSymbol))
            continue;
        // Find "//" after blanks only
        int j = 0;
        while ((j+1 < s.length()) && (s[j] == ' ' || s[j] == '\t'))
            j++;
        s.remove(j,symbolLen);
        properSetLine(i,s, i==toLine);
        addChangeToUndo(ChangeReason::Delete,
                             CharPos{j, i},
                             CharPos{j+symbolLen, i},
                             changeText, SelectionMode::Normal);
        // Move begin of selection
        if (i == origBlockBegin.line) {
            origBlockBegin.ch = std::max(0, origBlockBegin.ch-symbolLen);
        }
        // Move end of selection
        if (i == origBlockEnd.line) {
            origBlockEnd.ch = std::max(0, origBlockEnd.ch-symbolLen);
        }
        // Move caret
        if (i == origCaret.line) {
            origCaret.ch = std::max(0, origCaret.ch-symbolLen);
        }
    }
    setActiveSelectionMode(SelectionMode::Normal);
    setCaretAndSelection(origCaret,origBlockBegin,origBlockEnd);
    endEditing();
}

void QSynEdit::doToggleComment()
{
    CharPos origBlockBegin, origBlockEnd, origCaret;
    int fromLine, toLine;
    QString s;
    bool allCommented = true;
    if (mReadOnly || mDocument->empty())
        return;
    if (mSyntaxer->lineCommentSymbol().isEmpty())
        return;
    QString commentSymbol=mSyntaxer->lineCommentSymbol();

    origBlockBegin = selBegin();
    origBlockEnd = selEnd();
    origCaret = caretPos();
    // Ignore the last line the cursor is placed on
    calcEffectiveFromToLine(origBlockBegin, origBlockEnd, fromLine, toLine);
    for (int i = fromLine; i<= toLine; i++) {
        s = mDocument->getLine(i).trimmed();
        if (!s.startsWith(commentSymbol)) {
            allCommented = false;
            break;
        }
    }
    if (allCommented)
        doUncomment();
    else
        doComment();
}

void QSynEdit::doToggleBlockComment()
{
    if (mReadOnly || mDocument->empty())
        return;
    if (mSyntaxer->blockCommentBeginSymbol().isEmpty())
        return;

    beginEditing();
    EditorOptions oldOptions = mOptions;
    mOptions.setFlag(EditorOption::AutoIndent, false); //disable auto indent

    QString beginSymbol=mSyntaxer->blockCommentBeginSymbol();
    QString endSymbol=mSyntaxer->blockCommentEndSymbol();
    int beginSymLen = beginSymbol.length();
    int endSymLen = endSymbol.length();

    QString text=selText().trimmed();
    QString trimmedText = text.trimmed();
    if (trimmedText.length()>beginSymLen+endSymLen && trimmedText.startsWith(beginSymbol) && trimmedText.endsWith(endSymbol)) {
        QString newText=text;
        int pos = newText.indexOf(beginSymbol);
        if (pos>=0) {
            newText.remove(pos,beginSymLen);
        }
        pos = newText.lastIndexOf(endSymbol);
        if (pos>=0) {
            newText.remove(pos,endSymLen);
        }
        setSelText(newText);
    } else {
        QString newText=QString("%1%2%3").arg(beginSymbol,selText(),endSymbol);
        setSelText(newText);
    }

    mOptions = oldOptions;
    endEditing();
}

void QSynEdit::doMouseScroll(bool isDragging, int scrollX, int scrollY)
{
    if (mDropped) {
        mDropped=false;
        return;
    }
    if (mStateFlags.testFlag(StateFlag::DblClicked))
        return;
    if (!hasFocus())
        return;
    Qt::MouseButtons buttons = qApp->mouseButtons();
    if (!buttons.testFlag(Qt::LeftButton))
        return;
    QPoint mousePos = mapFromGlobal(QCursor::pos());
    QPoint delta = mousePos - mMouseOrigin;
    int glyphWidth = delta.x() < 0
            ? mMouseDownPreviousGlyphWidth : mMouseDownNextGlyphWidth;
    if (!isDragging && !selAvail()
            && std::abs(delta.x()) < glyphWidth
            && std::abs(delta.y()) < mTextHeight) {
        mScrollTimer->singleShot(20,this,&QSynEdit::onScrollTimeout);
        return;
    }
    VisualPos coord;

    coord = pixelsToNearestGlyphPos(mousePos.x(), mousePos.y());
    coord.y = minMax(coord.y, 0, (displayLineCount()-1) * mTextHeight);
    if (scrollX != 0) {
        int x;
        setLeftPos(leftPos() + scrollX * mMouseSelectionScrollSpeed);
        x = leftPos();
        if (scrollX > 0) // scrolling right?
            x+=viewWidth();
        coord.x = x;
    }
    if (scrollY != 0) {
        int y;
        setTopPos(mTopPos + scrollY * mMouseSelectionScrollSpeed);
        y = yposToRow(0);
        if (scrollY > 0)  // scrolling down?
            y+=mLinesInWindow - 1;
        coord.y = minMax(y, 0, displayLineCount()-1) * mTextHeight;
    }
    CharPos caret = displayToBufferPos(coord);
    if ((mCaretCh != caret.ch) || (mCaretLine != caret.line)) {
        // changes to line / column in one go
        beginInternalChanges();
        auto action = finally([this]{
            endInternalChanges();
        });
        internalSetCaretPos(caret, false);

        // if MouseCapture is True we're changing selection. otherwise we're dragging
        if (isDragging) {
            internalSetSelBegin(mDragSelBeginSave);
            internalSetSelEnd(mDragSelEndSave);
        } else
            internalSetSelEnd(caretPos());

    }
    if (isDragging) {
        mScrollTimer->singleShot(20,this,&QSynEdit::onDraggingScrollTimeout);
    } else  {
        mScrollTimer->singleShot(20,this,&QSynEdit::onScrollTimeout);
    }
}

void QSynEdit::doUndoRedoInput(const QString &oldGlyph,
                             const CharPos &changeStartPos,
                             const CharPos &changeEndPos,
                             SelectionMode changeSelMode,
                             size_t changeNumber,
                             bool undo)
{
    int changeLine = changeStartPos.line;
    QString lineText = mDocument->getLine(changeLine);
    QString replacedStr = lineText.mid(
                changeStartPos.ch,
                changeEndPos.ch-changeStartPos.ch);
    QString leftStr = lineText.left(changeStartPos.ch);
    QString rightStr = lineText.mid(changeEndPos.ch);
    QString restoredStr = leftStr+oldGlyph+rightStr;
    properSetLine(changeLine, restoredStr, true);
    if (undo) {
        mRedoList->addRedo(
                    ChangeReason::Input,
                    changeStartPos,
                    CharPos{changeStartPos.ch+(int)oldGlyph.length(),changeLine},
                    QStringList{replacedStr},
                    changeSelMode,
                    changeNumber);
    } else { //redo
        mUndoList->restoreChange(
                    ChangeReason::Input,
                    changeStartPos,
                    CharPos{changeStartPos.ch+(int)oldGlyph.length(),changeLine},
                    QStringList{replacedStr},
                    changeSelMode,
                    changeNumber);
    }
    internalSetCaretPos(changeStartPos);
}

void QSynEdit::doUndoRedoContentReplacement(const PUndoItem &item, bool undo)
{
    QString currentContent = text();
    mDocument->replaceContent(item->changeText()[0]);
    if (undo) {
        mRedoList->addRedo(ChangeReason::ReplaceContent,
                           fileBegin(), fileBegin(), {currentContent},
                           SelectionMode::Normal, item->changeNumber());
    } else {
        mUndoList->restoreChange(ChangeReason::ReplaceContent,
                                 fileBegin(), fileBegin(), {currentContent},
                                 SelectionMode::Normal, item->changeNumber());
    }
}

CharPos QSynEdit::documentPositionForFoldCaret(const CharPos &pos) const
{
    PCodeBlock block = foldStartAtLine(pos.line);
    if (block && block->collapsed && block->toCh >= 0
            && pos.ch > mDocument->getLine(block->fromLine).length())
        return CharPos{block->toCh + block->endDelimiterLength(), block->toLine};
    return pos;
}

void QSynEdit::normalizeVirtualCaretForEditing()
{
    CharPos caret = documentPositionForFoldCaret(caretPos());
    CharPos selBegin = documentPositionForFoldCaret(this->selBegin());
    CharPos selEnd = documentPositionForFoldCaret(this->selEnd());
    if (caret != caretPos() || selBegin != this->selBegin()
            || selEnd != this->selEnd())
        setCaretAndSelection(caret, selBegin, selEnd);
}

void QSynEdit::expandCollapsedFoldsForChange(const DocumentChange &change)
{
    int endLine = change.line + change.count - 1;
    if (change.kind == DocumentChangeKind::Delete
            || change.kind == DocumentChangeKind::Insert)
        endLine++;
    else if (change.kind == DocumentChangeKind::Move)
        endLine = std::max(change.line, change.count);
    CharPos changeBegin{change.startCh, change.line};
    CharPos changeEnd{change.endCh, endLine};
    const QVector<PCodeBlock> blocks = mCodeBlocks;
    for (const PCodeBlock &block : blocks) {
        if (!block->collapsed || block->unfinished)
            continue;
        CharPos blockBegin{0, block->fromLine};
        CharPos blockEnd{(int)mDocument->getLine(block->toLine).length(), block->toLine};
        if (changeEnd < blockBegin || changeBegin > blockEnd)
            continue;
        if (change.wholeLine && change.line <= block->fromLine
                && endLine >= block->toLine)
            continue;
        if (block->fromCh >= 0
                && changeEnd <= CharPos{block->fromCh, block->fromLine})
            continue;
        if (block->toCh >= 0
                && changeBegin >= CharPos{block->toCh + block->endDelimiterLength(), block->toLine}
                && block->hadEndLineSuffix == foldEndLineVisible(block))
            continue;

        auto mapPosition = [&](const CharPos &pos) {
            if (block->toCh >= 0 && pos.line == block->fromLine
                    && pos.ch > mDocument->getLine(block->fromLine).length())
                return CharPos{block->toCh + block->endDelimiterLength(), block->toLine};
            return pos;
        };
        CharPos caret = mapPosition(caretPos());
        CharPos selBegin = mapPosition(this->selBegin());
        CharPos selEnd = mapPosition(this->selEnd());
        uncollapse(block);
        if (caret != caretPos() || selBegin != this->selBegin()
                || selEnd != this->selEnd())
            setCaretAndSelection(caret, selBegin, selEnd);
    }
}

void QSynEdit::beginEditing()
{
    mDocument->beginUpdate();
    if (mEditingCount==0) {
        if (!mUndoing) {
            mUndoList->beginBlock(caretPos(), mSelectionBegin, mSelectionEnd, mActiveSelectionMode);
        }
    }
    mEditingCount++;
}

void QSynEdit::endEditing()
{
    Q_ASSERT(mEditingCount>0);
    if (mEditingCount==1) {
        if (!mUndoing)
            mUndoList->endBlock(caretPos(), mSelectionBegin, mSelectionEnd, mActiveSelectionMode);
        // keep mEditingCount>0 while the document's outermost endUpdate emits
        // contentChanged: it marks this view as the initiator, so the
        // marker-style caret/selection shift in onDocumentContentChanged
        // (meant for the OTHER views of a shared document) skips it
        mDocument->endUpdate();
        mEditingCount--;
    } else {
        mEditingCount--;
        mDocument->endUpdate();
    }
}

bool QSynEdit::foldEndLineVisible(const PCodeBlock &block) const
{
    return block && !block->unfinished && block->toCh >= 0
            && block->toCh + block->endDelimiterLength() < mDocument->getLine(block->toLine).length();
}

bool QSynEdit::foldHasHiddenLines(const PCodeBlock &block) const
{
    if (!block || !block->collapsed)
        return false;
    int lastHidden = foldEndLineVisible(block) ? block->toLine - 1 : block->toLine;
    return lastHidden > block->fromLine;
}

QString QSynEdit::foldDisplayText(const PCodeBlock &block, const QString &lineText) const
{
    if (!foldHasHiddenLines(block))
        return QString();
    if (foldEndLineVisible(block))
        return "...";
    if (block->kind == CodeBlockKind::Comment)
        return "...*/";
    return mSyntaxer->foldString(lineText);
}

QString QSynEdit::getDisplayStringAtLine(int line) const
{
    QString s = mDocument->getLine(line);
    return s + foldDisplayText(foldStartAtLine(line), s);
}

void QSynEdit::updateHScrollBarLater() const
{
    QEvent * event = new QEvent(UPDATE_HORIZONTAL_SCROLLBAR_EVENT);
    // posting an event does not modify the object; this method is const so
    // that const cache-filling paths (wrapLayout) can request the refresh
    qApp->postEvent(const_cast<QSynEdit*>(this),event);
}

void QSynEdit::doDeletePrevChar()
{
    if (mReadOnly || mDocument->empty())
        return ;

    normalizeVirtualCaretForEditing();
    if (mActiveSelectionMode==SelectionMode::Column) {
        CharPos start=selBegin();
        CharPos end=selEnd();
        if (!hasSelContent()) {
            start.ch--;
            internalSetSelBegin(start);
            internalSetSelEnd(end);
        }
        doDeleteSelection();
        return;
    }
    if (selAvail()) {
        doDeleteSelection();
        return;
    }
    QString tempStr = lineText();
    int tempStrLen = tempStr.length();
    CharPos caretBackup{caretPos()};
    QStringList helper;
    if (mCaretCh > tempStrLen ) {
        // only move caret one column
        return;
    } else if (mCaretCh == 0) {
        // join this line with the last line if possible
        doMergeWithPrevLine();
    } else {
        // delete char
        QString lastDelText;
        bool shouldAddGroupBreak = false;
        if (!mUndoing && mOptions.testFlag(EditorOption::GroupUndo)) {
            PUndoItem undoItem = mUndoList->peekItem();
            if (undoItem &&
                    (undoItem->changeReason() ==ChangeReason::DeletePreviousChar
                    && undoItem->changeStartPos().line == mCaretLine
                    && undoItem->changeStartPos().ch == mCaretCh
                    ))
                lastDelText = undoItem->changeText()[0];
            else
                shouldAddGroupBreak = true;
        }

        beginEditing();
        int glyphIndex = mDocument->charToGlyphIndex(mCaretLine,mCaretCh);
        Q_ASSERT(glyphIndex>0);
        int oldCaretX = mCaretCh;
        int newCaretX = mDocument->glyphStartChar(mCaretLine, glyphIndex-1);
        const int indentWidthCols = indentWidth();
        if (indentType() == IndentStyleType::Spaces
                && tempStr[mCaretCh - 1] == ' ') {
            int column = calcLogicalColumn(tempStr, mCaretCh, tabSize());
            if (column > 0 && column % indentWidthCols == 0) {
                int spaceCount = 0;
                while (spaceCount < indentWidthCols
                       && mCaretCh - spaceCount - 1 >= 0
                       && tempStr[mCaretCh - spaceCount - 1] == ' ') {
                    ++spaceCount;
                }
                newCaretX = mCaretCh - spaceCount;
            }
        }
        //qDebug()<<"delete last char:"<<oldCaretX<<newCaretX<<glyphIndex<<mCaretLine;
        QString deletedGlyph = tempStr.mid(newCaretX, oldCaretX-newCaretX);
        setCaretCh(newCaretX);
        if (!shouldAddGroupBreak) {
            if (deletedGlyph.length() == 1) {
                if (lastDelText.length()==1) {
                    QChar lastDelCh = lastDelText[0];
                    if (isSpaceChar(deletedGlyph[0]))
                        shouldAddGroupBreak = !isSpaceChar(lastDelCh);
                    else if (isIdentChar(deletedGlyph[0]))
                        shouldAddGroupBreak = !isIdentChar(lastDelCh);
                    else
                        shouldAddGroupBreak = isIdentChar(lastDelCh) || isSpaceChar(lastDelCh);
                } else
                    shouldAddGroupBreak = true;
            } else {
                if (lastDelText.length()==1)
                    shouldAddGroupBreak = true;
            }
        }

        helper.append(deletedGlyph);
        tempStr.remove(newCaretX, oldCaretX-newCaretX);
        properSetLine(mCaretLine, tempStr, true);
        if (shouldAddGroupBreak)
            addGroupUndoBreak();
        addChangeToUndo(ChangeReason::DeletePreviousChar, caretPos(), caretBackup, helper,
                        mActiveSelectionMode);
        endEditing();
    }

}

void QSynEdit::doDeleteCurrentChar()
{
    QStringList helper;
    CharPos newCaret{};
    if (mReadOnly || mDocument->empty())
        return;

    normalizeVirtualCaretForEditing();
    if (mActiveSelectionMode==SelectionMode::Column) {
        CharPos start=selBegin();
        CharPos end=selEnd();
        if (!hasSelContent()) {
            end.ch++;
            internalSetSelBegin(start);
            internalSetSelEnd(end);
        }
        doDeleteSelection();
        return;
    }
    if (selAvail())
        doDeleteSelection();
    else {
        // Call UpdateLastCaretX. Even though the caret doesn't move, the
        // current caret position should "stick" whenever text is modified.
        updateLastCaretX();
        QString tempStr = lineText();
        int tempStrLen = tempStr.length();
        if (mCaretCh>tempStrLen) {
            return;
        } else if (mCaretCh < tempStrLen) {
            QString lastDelText;
            bool shouldAddGroupBreak = false;
            if (!mUndoing && mOptions.testFlag(EditorOption::GroupUndo)) {
                PUndoItem undoItem = mUndoList->peekItem();
                if (undoItem &&
                        (undoItem->changeReason() ==ChangeReason::DeleteChar
                        && undoItem->changeStartPos().line == mCaretLine
                        && undoItem->changeStartPos().ch == mCaretCh
                        )) {
                    lastDelText = undoItem->changeText()[0];
                } else
                    shouldAddGroupBreak = true;
            }

            beginEditing();
            QString deletedGlyph = mDocument->glyphAt(mCaretLine, mCaretCh);
            const int indentWidthCols = indentWidth();
            if (indentType() == IndentStyleType::Spaces
                    && tempStr[mCaretCh] == ' '
                    && calcLogicalColumn(tempStr, mCaretCh, tabSize()) % indentWidthCols == 0) {
                int spaceCount = 0;
                while (spaceCount < indentWidthCols
                       && mCaretCh + spaceCount < tempStrLen
                       && tempStr[mCaretCh + spaceCount] == ' ') {
                    ++spaceCount;
                }
                deletedGlyph = tempStr.mid(mCaretCh, spaceCount);
            }
            if (!shouldAddGroupBreak) {
                if (deletedGlyph.length() == 1) {
                    if (lastDelText.length()==1) {
                        QChar lastDelCh = lastDelText[0];
                        if (isSpaceChar(deletedGlyph[0]))
                            shouldAddGroupBreak = !isSpaceChar(lastDelCh);
                        else if (isIdentChar(deletedGlyph[0]))
                            shouldAddGroupBreak = !isIdentChar(lastDelCh);
                        else
                            shouldAddGroupBreak = isIdentChar(lastDelCh) || isSpaceChar(lastDelCh);
                    } else
                        shouldAddGroupBreak = true;
                } else {
                    if (lastDelText.length()==1)
                        shouldAddGroupBreak = true;
                }
            }

            // delete char
            helper.append(deletedGlyph);
            newCaret.ch = mCaretCh + deletedGlyph.length();
            newCaret.line = mCaretLine;
            tempStr.remove(mCaretCh, deletedGlyph.length());
            properSetLine(mCaretLine, tempStr, true);
            if (!mUndoing) {
                if (shouldAddGroupBreak)
                    addGroupUndoBreak();
                addChangeToUndo(ChangeReason::DeleteChar, caretPos(), newCaret,
                      helper, mActiveSelectionMode);
            }
            endEditing();
        } else {
            // join line with the line after
            doMergeWithNextLine();
        }
    }
}

void QSynEdit::doMergeWithNextLine()
{
    if (mActiveSelectionMode != SelectionMode::Normal)
        return;
    if (mCaretLine+1 < mDocument->count()) {
        CharPos newCaret{0, mCaretLine+1};
        QString currentLineText = mDocument->getLine(mCaretLine);
        beginEditing();
        QString nextLineText = mDocument->getLine(mCaretLine+1);
        QString newString = currentLineText + nextLineText;
        if (shouldDeleteNextLine(mCaretLine, currentLineText, nextLineText)) {
            properDeleteLine(mCaretLine + 1, false);
        } else {
            properDeleteLine(mCaretLine, false);
        }
        properSetLine(mCaretLine, newString, true);
        addChangeToUndo(ChangeReason::MergeWithNextLine, caretPos(), newCaret,
                        QStringList{}, mActiveSelectionMode);
        endEditing();
    }
}

void QSynEdit::doMergeWithPrevLine()
{
    if (mActiveSelectionMode!=SelectionMode::Normal)
        return;
    if (mCaretLine > 0) {
        CharPos caretBackup{caretPos()};
        QString tempStr = lineText();
        beginEditing();
        QString lastLine = mDocument->getLine(mCaretLine-1);
        if (shouldDeleteNextLine(mCaretLine-1, lastLine, tempStr)) {
            properDeleteLine(mCaretLine, false);
        } else {
            properDeleteLine(mCaretLine-1, false);
        }
        properSetLine(mCaretLine-1, lastLine+tempStr, true);
        setCaretPos(CharPos{(int)lastLine.length(), mCaretLine - 1});
        addChangeToUndo(ChangeReason::MergeWithPrevLine, caretPos(), caretBackup, QStringList{},
                        mActiveSelectionMode);
        endEditing();
    }

}

void QSynEdit::doDeleteCurrentToken()
{
    if (mReadOnly || mDocument->empty())
        return;
    if (mCaretCh>lineText().length())
        return;
    CharPos pos{caretPos()};
    int start;
    QString token;
    PTokenAttribute attr;
    if (getTokenAttr(pos, token, start, attr)) {
        if (!token.isEmpty()) {
            CharPos wordStart{start, pos.line};
            CharPos wordEnd{start+(int)token.length(), pos.line};
            doDeleteText(wordStart, wordEnd, SelectionMode::Normal);
        }
    }
}

void QSynEdit::doDeleteToEOL()
{
    if (mReadOnly || mDocument->empty())
        return;
    if (mCaretCh>lineText().length())
        return;

    doDeleteText(caretPos(),CharPos{(int)lineText().length(),mCaretLine},SelectionMode::Normal);
}

void QSynEdit::doDeleteToWordStart()
{
    if (mReadOnly || mDocument->empty())
        return;
    if (mCaretCh>lineText().length()+1)
        return;

    CharPos end = caretPos();
    CharPos start = getTokenBegin(end);
    if (start==end)
        start = prevWordEnd(end);
    if (start.isValid() && end.isValid())
    doDeleteText(start,end,SelectionMode::Normal);
}

void QSynEdit::doDeleteToWordEnd()
{
    if (mReadOnly || mDocument->empty())
        return;
    if (mCaretCh>lineText().length()+1)
        return;

    CharPos start = caretPos();
    CharPos end = getTokenEnd(start);
    if (start.isValid() && end.isValid())
        doDeleteText(start,end,SelectionMode::Normal);
}

void QSynEdit::doDeleteCurrentTokenAndTralingSpaces()
{
    if (mReadOnly || mDocument->empty())
        return;
    if (mCaretCh>lineText().length()+1)
        return;

    CharPos start = getTokenBegin(caretPos());
    CharPos end = nextWordBegin(caretPos());
    if (start.isValid() && end.isValid())
        doDeleteText(start,end,SelectionMode::Normal);
}

void QSynEdit::doDeleteFromBOL()
{
    if (mReadOnly || mDocument->empty())
        return;
    doDeleteText(CharPos{0,mCaretLine},caretPos(),SelectionMode::Normal);
}

void QSynEdit::doDeleteCurrentLine()
{
    if (mReadOnly || mDocument->empty())
        return;
//    PCodeFoldingRange foldRange=foldStartAtLine(mCaretLine);
//    if (foldRange && foldRange->collapsed)
//        return;
    beginEditing();
    if (selAvail())
        internalSetSelBegin(caretPos());
    int oldCaretY = mCaretLine;
    bool isLastLine = (oldCaretY >= mDocument->count() - 1);
    bool isFirstLine = (oldCaretY == 0);
    CharPos startPos;
    CharPos endPos;
    if (isLastLine) {
        if (isFirstLine) {
            startPos.ch = 0;
            startPos.line = oldCaretY;
        } else {
            startPos.ch = mDocument->getLine(oldCaretY-1).length();
            startPos.line = oldCaretY-1;
        }
        endPos.ch = lineText().length();
        endPos.line = oldCaretY;
    } else {
        startPos.ch = 0;
        startPos.line = oldCaretY;
        endPos.ch = 0;
        endPos.line = oldCaretY+1;
    }
    doDeleteText(startPos, endPos, SelectionMode::Normal);
    endEditing();
    if (isLastLine) {
        setCaretPos(fileEnd());
    } else
        setCaretPos(lineBegin(oldCaretY));
}

void QSynEdit::doDuplicate()
{
    if (mReadOnly)
        return;
    if (hasSelContent()) {
        doDuplicateSelection();
    } else {
        doDuplicateCurrentLine();
    }
}

void QSynEdit::doDuplicateSelection()
{
    if (mReadOnly)
        return;
    if (!hasSelContent())
        return;
    //CharPos beginPos = selBegin();
    CharPos endPos = selEnd();
    beginEditing();
    EditorOptions oldOptions = mOptions;
    mOptions.setFlag(EditorOption::AutoIndent, false); //disable auto indent
    doInsertTextByNormalMode(endPos,selContent());
    mOptions = oldOptions;
    CharPos newSelBegin{endPos};
    CharPos newSelEnd{caretPos()};
    setActiveSelectionMode(SelectionMode::Normal);
    setCaretAndSelection(newSelEnd, newSelBegin, newSelEnd);
    endEditing();
}

void QSynEdit::doSelectLine()
{
    CharPos blockBegin{0,mCaretLine};
    CharPos blockEnd;
    if (mCaretLine==mDocument->count()-1)
        blockEnd = CharPos{(int)lineText().length(),mCaretLine};
    else
        blockEnd = CharPos{0,mCaretLine+1};
    setActiveSelectionMode(SelectionMode::Normal);
    setCaretAndSelection(blockBegin,blockBegin,blockEnd);
}

CharPos QSynEdit::ensureCharPosValid(const CharPos &pos) const
{
    int maxX;
    CharPos value = pos;
    if (value.line >= mDocument->count())
        return fileEnd();
    if (value.line < 0)
        return fileBegin();
    if (mActiveSelectionMode!=SelectionMode::Column) {
        maxX = mDocument->getLine(value.line).length();
        value.ch = std::min(value.ch, maxX);
    }
    value.ch = std::max(value.ch,0);
    value.ch = mDocument->charToGlyphStartChar(value.line, value.ch);
    return value;
}

CharPos QSynEdit::ensureCaretPosValid(const CharPos &pos) const
{
    CharPos value = ensureCharPosValid(pos);
    PCodeBlock block = foldStartAtLine(value.line);
    if (foldHasHiddenLines(block) && !foldEndLineVisible(block)
            && pos.ch > value.ch)
        value.ch = getDisplayStringAtLine(value.line).length();
    return value;
}

void QSynEdit::doDuplicateCurrentLine()
{
    if (!mReadOnly) {
        beginEditing();
        QString s = lineText();
        properInsertLine(mCaretLine+1, lineText(), true);
        addChangeToUndo(ChangeReason::DuplicateLine,
                        caretPos(),
                        CharPos{0,mCaretLine+1}, QStringList(), SelectionMode::Normal);
        setCaretLine(mCaretLine+1);
        endEditing();
    }
}

void QSynEdit::doMoveSelUp()
{
    if (mActiveSelectionMode == SelectionMode::Column)
        return;
    int fromLine,toLine;
    CharPos origBlockBegin = selBegin();
    CharPos origBlockEnd = selEnd();
    calcEffectiveFromToLine(origBlockBegin, origBlockEnd, fromLine, toLine);
    if (!mReadOnly && (!mDocument->empty()) && (fromLine > 0)) {
        CharPos oldCaret = caretPos();
        beginEditing();
        // Move line above selection to below selection
        properMoveLine(fromLine-1, toLine, true);

        // Restore caret and selection
        CharPos newCaret;
        if (oldCaret>= origBlockBegin && oldCaret <= origBlockEnd) {
            newCaret = ensureCharPosValid(CharPos{oldCaret.ch, oldCaret.line-1});
        } else if (oldCaret.line == fromLine-1) {
            newCaret = ensureCharPosValid(CharPos{oldCaret.ch, toLine});
        }
        CharPos newSelBegin;
        if (fromLine != origBlockBegin.line) {
            if (origBlockBegin.line ==0 ) {
                newSelBegin = fileBegin();
            } else {
                newSelBegin.line = origBlockBegin.line-1;
                newSelBegin.ch = mDocument->getLine(newSelBegin.line).length();
            }
        } else {
            newSelBegin=CharPos{origBlockBegin.ch, origBlockBegin.line-1};
        }
        CharPos newSelEnd = ensureCharPosValid(CharPos{origBlockEnd.ch, origBlockEnd.line-1});
        setCaretAndSelection(
                  newCaret,
                  newSelBegin,
                  newSelEnd
        );
        addChangeToUndo(ChangeReason::MoveLine,
                CharPos{0, fromLine-1},
                CharPos{0, toLine},
                QStringList(),
                SelectionMode::Normal);
        endEditing();
    }
}

void QSynEdit::doMoveSelDown()
{
    if (mActiveSelectionMode == SelectionMode::Column)
        return;
    int fromLine,toLine;
    CharPos origBlockBegin = selBegin();
    CharPos origBlockEnd = selEnd();
    calcEffectiveFromToLine(origBlockBegin, origBlockEnd, fromLine, toLine);
    if (!mReadOnly && (!mDocument->empty()) && (toLine+1 < mDocument->count())) {
        CharPos oldCaret = caretPos();
        beginEditing();

        // Move line below selection to above selection
        properMoveLine(toLine + 1, fromLine, true);

        // Restore caret and selection
        CharPos newCaret;
        if (oldCaret>= origBlockBegin && oldCaret <= origBlockEnd) {
            newCaret = ensureCharPosValid(CharPos{oldCaret.ch, oldCaret.line+1});
        } else if (oldCaret.line == toLine+1) {
            newCaret = ensureCharPosValid(CharPos{oldCaret.ch, fromLine});
        }
        CharPos newSelBegin;
        if (fromLine != origBlockBegin.line) {
            newSelBegin.line = origBlockBegin.line+1;
            newSelBegin.ch = mDocument->getLine(newSelBegin.line).length();
        } else {
            newSelBegin=CharPos{origBlockBegin.ch, origBlockBegin.line+1};
        }
        CharPos newSelEnd = ensureCharPosValid(CharPos{origBlockEnd.ch, origBlockEnd.line+1});
        setCaretAndSelection(
                    newCaret,
                    newSelBegin,
                    newSelEnd
                    );

        addChangeToUndo(ChangeReason::MoveLine,
                CharPos{0, toLine + 1},
                CharPos{0, fromLine},
                QStringList(),
                SelectionMode::Normal);
        endEditing();
    }
}

void QSynEdit::resetEditState()
{
    // reset view/edit state only; document content is replaced by the caller
    setCaretPos(fileBegin());
    // the pending content replacement is not an edit: the anchor must not
    // be marker-shifted by its change set
    mAnchorResetPending = true;
    mTopLine = 0;
    mTopSegment = 0;
    mPendingTopLine = -1;
    mPendingTopSegment = 0;
    mPendingTopChangeIndex = 0;
    mStateFlags.setFlag(StateFlag::EnsureCaretVisible, false);
    mStateFlags.setFlag(StateFlag::EnsureCaretVisibleForceMiddle, false);
    mCodeBlocks.clear();
    setModified(false);
    clearUndo();
}

void QSynEdit::doClearAll()
{
    beginEditing();
    resetEditState();
    mDocument->clear();
    endEditing();
}

void QSynEdit::doBreakLine()
{
    if (mReadOnly)
        return;
    normalizeVirtualCaretForEditing();
    const bool masterAutoIndent = mOptions.testFlag(EditorOption::AutoIndent);
    const bool runEnterAction = masterAutoIndent && mInputFormatOptions.onEnter
            && mInputFormatOptions.enterAction != InputFormatAction::KeepUnchanged;
    const bool savedAutoIndentOption = mOptions.testFlag(EditorOption::AutoIndent);
    mOptions.setFlag(EditorOption::AutoIndent, runEnterAction);
    auto restoreAutoIndentOpt = finally([this, savedAutoIndentOption] {
        mOptions.setFlag(EditorOption::AutoIndent, savedAutoIndentOption);
    });
    if (!mUndoing)
        beginEditing();
    auto action = finally([this] {
        if (!mUndoing)
            endEditing();
    });
    mDocument->lock();
    auto unlockDoc = finally([this] { mDocument->unlock(); });
    QString helper;
    if (hasSelContent()) {
        helper = selText();
        doDeleteSelection();
    }

    QString temp = lineText();
//    if (mCaretCh>lineText().length()) {
//        PCodeFoldingRange foldRange = foldStartAtLine(mCaretLine);
//        if ((foldRange) && foldRange->collapsed) {
//            QString s = temp+mSyntaxer->foldString(temp);
//            if (mCaretCh >= s.length()) {
//                if (!mUndoing) {
//                    addCaretToUndo();
//                    addSelectionToUndo();
//                }
//                mCaretLine=foldRange->toLine;
//                if (mCaretLine>=mDocument->count()) {
//                    mCaretLine=mDocument->count()-1;
//                }
//                temp = lineText();
//                mCaretCh=temp.length();
//            }
//        }
//    }

    // This is sloppy, but the Right Thing would be to track the column of markers
    // too, so they could be moved depending on whether they are after the caret...
    QString leftLineText = lineText().mid(0, mCaretCh);
    QString rightLineText = lineText().mid(mCaretCh);
    if (!mUndoing)
        addChangeToUndo(ChangeReason::LineBreak, caretPos(), caretPos(), QStringList(rightLineText),
              SelectionMode::Normal);
    bool notInComment=true;
    QString trimmedleftLineText=trimLeft(leftLineText);
    startParseLine(mSyntaxer.get(), mCaretLine, trimmedleftLineText);
    int indentSpaces = 0;
    if (!mUndoing
            && mSyntaxer->language() == ProgrammingLanguage::CPP
            && mSyntaxer->getToken()=="else"
            && shouldRecalcIndent(mCaretLine)) {
        indentSpaces = calcIndentSpaces(mCaretLine,
                                        trimmedleftLineText,true
                                        );
        QString indentSpacesForLeftLineText = genSpaces(indentSpaces);
        leftLineText = indentSpacesForLeftLineText + trimmedleftLineText;
    }
    bool insertAfter = shouldInsertAfterCurrentLine(mCaretLine, leftLineText, rightLineText);
    if (insertAfter)
        properSetLine(mCaretLine, leftLineText, false);
    else
        properInsertLine(mCaretLine,leftLineText,false);


    notInComment = !mSyntaxer->isCommentNotFinished(
                mSyntaxer->getState())
            && !mSyntaxer->isStringNotFinished(
                mSyntaxer->getState());

    indentSpaces = 0;
    if (shouldRecalcIndent(mCaretLine+1)) {
        rightLineText=trimLeft(rightLineText);
        indentSpaces = calcIndentSpaces(mCaretLine+1,
                                        rightLineText,true
                                            );
    }
    QString indentSpacesForRightLineText = genSpaces(indentSpaces);
    if (insertAfter)
        properInsertLine(mCaretLine+1, indentSpacesForRightLineText+rightLineText, true);
    else
        properSetLine(mCaretLine+1, indentSpacesForRightLineText+rightLineText, true);

    if (!mUndoing) {
        //insert new line in middle of "/*" and "*/"
        if (!notInComment && (!syntaxer()->blockCommentBeginSymbol().isEmpty())
                && (!syntaxer()->blockCommentEndSymbol().isEmpty())
                && ( leftLineText.trimmed().endsWith(syntaxer()->blockCommentBeginSymbol())
                     && rightLineText.trimmed().startsWith(syntaxer()->blockCommentEndSymbol())
                 )) {
            indentSpaces = calcIndentSpaces(mCaretLine+1, "" , mOptions.testFlag(EditorOption::AutoIndent));
            indentSpacesForRightLineText = genSpaces(indentSpaces);
            properInsertLine(mCaretLine+1, indentSpacesForRightLineText ,true);
            addChangeToUndo(ChangeReason::LineBreak, caretPos(), caretPos(), QStringList(),
                    SelectionMode::Normal);
        }
        //insert new line in middle of "{" and "}"
        if (notInComment &&
                ( leftLineText.trimmed().endsWith('{') && rightLineText.trimmed().startsWith('}')
                 )) {
            indentSpaces = calcIndentSpaces(mCaretLine+1, "" , mOptions.testFlag(EditorOption::AutoIndent)
                                                                   && notInComment);
            indentSpacesForRightLineText = genSpaces(indentSpaces);
            properInsertLine(mCaretLine+1, indentSpacesForRightLineText, true);
            addChangeToUndo(ChangeReason::LineBreak, caretPos(), caretPos(), QStringList(),
                    SelectionMode::Normal);
        }
    }
    setCaretPos(CharPos{(int)indentSpacesForRightLineText.length(),mCaretLine + 1});
    updateLastCaretX();
    if (!mUndoing && runEnterAction
            && mInputFormatOptions.enterAction == InputFormatAction::AutoFormat
            && notInComment) {
        const int completedLine = mCaretLine - 1;
        if (completedLine >= 0)
            autoFormatLineRange(completedLine, completedLine, true);
    }
}

void QSynEdit::doTabKey()
{
    // Provide Visual Studio like block indenting
    if (mActiveSelectionMode != SelectionMode::Column && mOptions.testFlag(EditorOption::TabIndent) && canDoBlockIndent()) {
        doBlockIndent();
        return;
    }
    beginEditing();
    if (hasSelContent()) {
        doDeleteSelection();
    }
    QString spaces;
    if (indentType() == IndentStyleType::Spaces) {
        const int width = qMax(1, indentWidth());
        int column = calcLogicalColumn(getDisplayStringAtLine(mCaretLine), mCaretCh, tabSize());
        spaces = QString(width - column % width, ' ');
    } else {
        spaces = '\t';
    }
    doInputStr(spaces);
    endEditing();
}

void QSynEdit::doShiftTabKey()
{
    // Provide Visual Studio like block indenting
    if (!mOptions.testFlag(EditorOption::TabIndent))
        return;
    doBlockUnindent();
}


bool QSynEdit::canDoBlockIndent() const
{
    if (selAvail())
        return true;

    if (caretLine()<0 || caretLine() >= mDocument->count()) {
        return false;
    }

    QString s = mDocument->getLine(caretLine()).left(caretCh());
    return (s.trimmed().isEmpty());
}

QRect QSynEdit::calculateCaretRect() const
{
    VisualPos coord = displayXY();
    if (!mInputPreeditString.isEmpty()) {
        QString lineTextWithPreedit = lineText().left(mCaretCh)
                + mInputPreeditString
                + lineText().mid(mCaretCh);
        if (lineTextWithPreedit == mGlyphPostionCacheForInputMethod.str)  {
            int glyphIdx = searchForSegmentIdx(mGlyphPostionCacheForInputMethod.glyphCharList,lineTextWithPreedit.length(),mCaretCh+mInputPreeditString.length());
            coord.x = segmentIntervalStart(mGlyphPostionCacheForInputMethod.glyphPositionList,mGlyphPostionCacheForInputMethod.strWidth, glyphIdx);
        } else
            coord.x = charToGlyphLeft(mCaretLine, lineTextWithPreedit, mCaretCh+mInputPreeditString.length());
    }
    int rows=1;
    if (mActiveSelectionMode == SelectionMode::Column) {
        int startRow = lineToRow(std::min(selBegin().line, selEnd().line));
        int endRow = lineToRow(std::max(selBegin().line, selEnd().line));
        coord.y = startRow * mTextHeight;
        rows = endRow-startRow+1;
    }
    QPoint caretPos = displayCoordToPixels(coord);
    int caretWidth = mCharWidth;
    if (mCaretLine >= 0 && mCaretLine < mDocument->count()
            && mCaretCh >=0 && mCaretCh < mDocument->getLine(mCaretLine).length()) {
        int glyphIndex = mDocument->charToGlyphIndex(mCaretLine, mCaretCh);
        caretWidth = glyphWidth(mCaretLine, glyphIndex);
    }
//    qDebug()<<"caret:"<<mCaretCh<<mCaretLine<<caretWidth;
    if (mActiveSelectionMode == SelectionMode::Column) {
        return QRect(caretPos.x(),caretPos.y(),caretWidth,
                     mTextHeight*(rows));
    } else {
        return QRect(caretPos.x(),caretPos.y(),caretWidth,
                     mTextHeight);
    }
}

QRect QSynEdit::calculateInputCaretRect() const
{
    VisualPos coord = displayXY();
    QPoint caretPos = displayCoordToPixels(coord);
    int caretWidth=mCharWidth;
    if (mCaretLine >= 0 && mCaretLine < mDocument->count()
            && mCaretCh >=0 && mCaretCh < mDocument->getLine(mCaretLine).length()) {
        int glyphIndex = mDocument->charToGlyphIndex(mCaretLine, mCaretCh);
        caretWidth = glyphWidth(mCaretLine, glyphIndex);
    }
    return QRect(caretPos.x(),caretPos.y(),caretWidth,
                 mTextHeight);
}

void QSynEdit::computeCaret(const QPoint &point)
{
    int x=point.x();
    int y=point.y();

    VisualPos caretNearestPos = pixelsToNearestGlyphPos(x, y);
    caretNearestPos.y = minMax(caretNearestPos.y, 0,
                               (displayLineCount()-1) * mTextHeight);
    setCaretDisplayXY(caretNearestPos, false);
    showCaret();
}

void QSynEdit::computeScroll(bool isDragging)
{
    QPoint mousePos = QCursor::pos();
    mousePos = mapFromGlobal(mousePos);
    int x=mousePos.x();
    int y=mousePos.y();

    QRect scrollBounds; // relative to the client area
    int dispX=2,dispY = 2;
    int left = mGutterWidth+frameWidth()+dispX;
    int top = frameWidth()+dispY;
    scrollBounds = QRect(left,
                          top,
                          clientWidth()-left-dispX,
                          clientHeight()-top-dispY);

    int scrollX,scrollY;
    if (x < scrollBounds.left())
        scrollX = (x - scrollBounds.left()) / mCharWidth - 1;
    else if (x >= scrollBounds.right())
        scrollX = (x - scrollBounds.right()) / mCharWidth + 1;
    else
        scrollX = 0;

    if (y < scrollBounds.top())
        scrollY = (y - scrollBounds.top()) / mTextHeight - 1;
    else if (y >= scrollBounds.bottom()) {
        scrollY = (y - scrollBounds.bottom()) / mTextHeight + 1;
    } else
        scrollY = 0;

    doMouseScroll(isDragging, scrollX, scrollY);
}

void QSynEdit::doBlockIndent()
{
    CharPos  oldCaretPos{caretPos()};
    CharPos  blockBegin, blockEnd;
    QStringList strToInsert;
    int endLine,newCaretX;
    QString spaces;

    // keep current selection detail
    if (hasSelContent()) {
        blockBegin = selBegin();
        blockEnd = selEnd();
    } else {
        blockBegin = caretPos();
        blockEnd = caretPos();
    }
    // build text to insert
    if (indentType() == IndentStyleType::Spaces) {
        spaces = QString(qMax(1, indentWidth()),' ') ;
    } else {
        spaces = "\t";
    }
    if (blockEnd.ch == 0 && blockEnd.line != blockBegin.line) {
        endLine = blockEnd.line - 1;
        newCaretX = 0;
    } else {
        endLine = blockEnd.line;
        newCaretX = caretCh() + spaces.length();
    }
    endLine = std::min(endLine, mDocument->count()-1);
    beginEditing();
    for (int i = blockBegin.line; i<=endLine;i++) {
        QString lineText=mDocument->getLine(i);
        addChangeToUndo(ChangeReason::Insert,
                CharPos{0, i},
                CharPos{(int)spaces.length(), i},
                QStringList(),
                SelectionMode::Normal);
        if (lineText.isEmpty()) {
            lineText = spaces;
        } else {
            lineText = spaces+lineText;
        }
        properSetLine(i,lineText, i==endLine);
    }
    //adjust caret and selection
    oldCaretPos.ch = newCaretX;
    if (blockBegin == blockEnd) {
        setCaretAndSelection(oldCaretPos,
          oldCaretPos, oldCaretPos);
    } else {
        if (blockBegin.ch > 0)
            blockBegin.ch += spaces.length();
        if (blockEnd.ch > 0)
          blockEnd.ch+=spaces.length();
        setCaretAndSelection(oldCaretPos,
          blockBegin, blockEnd);
    }
    endEditing();
}

void QSynEdit::doBlockUnindent()
{
    int lastLineIndent = 0;
    int firstLineIndent = 0;

    CharPos blockBegin,blockEnd;
    // keep current selection detail
    if (hasSelContent()) {
        blockBegin = selBegin();
        blockEnd = selEnd();
    } else {
        blockBegin = caretPos();
        blockEnd = caretPos();
    }
    CharPos oldCaretPos = caretPos();
    int caretLineIndent = 0;
    beginEditing();

    int endLine = blockEnd.line;
    // convert selection to complete lines
    if (blockEnd.ch == 0 && blockEnd.line != blockBegin.line)
        endLine = blockEnd.line - 1;
    // build string to delete
    const int indentStep = qMax(1, indentStepWidth());
    for (int i = blockBegin.line; i<= endLine;i++) {
        QString lineText = mDocument->getLine(i);
        if (lineText.isEmpty())
            continue;
        int charsToDelete = 0;
        if (lineText[0]=='\t') {
            charsToDelete = 1;
        } else {
            while (charsToDelete < indentStep &&
                   charsToDelete < lineText.length() &&
                   lineText[charsToDelete] == ' ')
                charsToDelete++;
        }
        if (charsToDelete == 0)
            continue;
        if (i==blockBegin.line)
            firstLineIndent = charsToDelete;
        if (i==endLine)
            lastLineIndent = charsToDelete;
        if (i==oldCaretPos.line)
            caretLineIndent = charsToDelete;
        QString tempString = lineText.mid(charsToDelete);
        properSetLine(i,tempString, i==endLine);
        addChangeToUndo(ChangeReason::Delete,
                CharPos{0,i},
                CharPos{charsToDelete,i},
                QStringList(lineText.left(charsToDelete)),
                SelectionMode::Normal);
    }
  // restore selection
  //adjust the x position of orgcaretpos appropriately

    oldCaretPos.ch -= caretLineIndent;
    blockBegin.ch -= firstLineIndent;
    blockEnd.ch -= lastLineIndent;
    setActiveSelectionMode(SelectionMode::Normal);
    setCaretAndSelection(oldCaretPos, blockBegin, blockEnd);
    endEditing();
}

void QSynEdit::convertIndentation(IndentStyleType type, int width)
{
    if (mReadOnly)
        return;
    const IndentStyleType oldType = indentType();
    const int oldWidth = indentWidth();
    const int tabCols = qMax(1, tabSize());
    const int stepOld = (oldType == IndentStyleType::Spaces) ? qMax(1, oldWidth) : tabCols;
    const int newWidth = qBound(1, width, 16);
    const int stepNew = (type == IndentStyleType::Spaces) ? newWidth : tabCols;

    setIndentStyle(type, newWidth);

    const QStringList lines = mDocument->content();
    QStringList newLines;
    newLines.reserve(lines.size());
    for (const QString &line : lines) {
        int prefixLen = 0;
        while (prefixLen < line.size()
               && (line.at(prefixLen) == QLatin1Char(' ') || line.at(prefixLen) == QLatin1Char('\t')))
            ++prefixLen;
        if (prefixLen == 0 || prefixLen == line.size()) {
            newLines.append(line);
            continue;
        }
        int col = 0;
        for (int i = 0; i < prefixLen; ++i) {
            if (line.at(i) == QLatin1Char('\t'))
                col += tabCols - (col % tabCols);
            else
                ++col;
        }
        const int newCol = (col / stepOld) * stepNew + (col % stepOld);
        QString newPrefix;
        if (type == IndentStyleType::Spaces) {
            newPrefix = QString(newCol, ' ');
        } else {
            newPrefix = QString(newCol / tabCols, '\t') + QString(newCol % tabCols, ' ');
        }
        newLines.append(newPrefix + line.mid(prefixLen));
    }
    const QString converted = newLines.join(mDocument->lineBreak());
    if (converted != text())
        replaceContent(converted);
}

void QSynEdit::internalInputStr(const QString& inputStr)
{
    if ((mActiveSelectionMode != SelectionMode::Normal)
            || selAvail()) {
        doSetSelText(inputStr);
        return;
    }
    Q_ASSERT(validGlyphStart(caretPos()));
    beginEditing();
    QString s = lineText();
    QString replaceStr;
    QString newS;
    if (!mInserting) {
        int inputGlyphCounts = calcGlyphStartCharList(inputStr).length();
        int currentGlyphIdx = mDocument->charToGlyphIndex(mCaretLine, mCaretCh);
        if (currentGlyphIdx < mDocument->glyphCount(mCaretLine)) {
            int endDeleteGlyphIdx = std::min(currentGlyphIdx + inputGlyphCounts - 1, mDocument->glyphCount(mCaretLine) - 1);
            int replaceEnd = mDocument->glyphEndChar(mCaretLine, endDeleteGlyphIdx);
            replaceStr = s.mid(mCaretCh, replaceEnd-mCaretCh);
            newS = s.left(mCaretCh)+inputStr+s.mid(replaceEnd);
        }
    }
    if (replaceStr.isEmpty()) {
        newS = s.left(mCaretCh)+inputStr+s.mid(mCaretCh);
    }
    properSetLine(mCaretLine,newS,true);
    addChangeToUndo(ChangeReason::Input,
            CharPos{mCaretCh, mCaretLine},
            CharPos{mCaretCh+(int)inputStr.length(), mCaretLine},
            QStringList(replaceStr),
            SelectionMode::Normal
            );
    setCaretCh(mCaretCh+inputStr.length());
    endEditing();
}

void QSynEdit::doInputStr(const QString& s)
{
    if (mReadOnly)
        return;
    normalizeVirtualCaretForEditing();
    QString inputStr = s;
    for(int i=0;i<s.length();i++) {
        if (s[i]=='\r' || s[i]=='\n' || s[i]=='\0') {
            inputStr = s.left(i);
            break;
        }
    }
    if (inputStr.isEmpty())
        return;
    if (inputStr.length() == 1 ) {
        if (!inputStr[0].isPrint() && inputStr[0]!='\t')
            return;
    }

    if (mActiveSelectionMode == SelectionMode::Column) {
        // column-mode input: perform the same replacement on every line
        // (design doc 8.6)
        if (!mInserting && !hasSelContent()) {
            // overwrite mode at a column cursor: expand the selection to
            // cover the chars to be overwritten on each line
            CharPos start=mSelectionBegin;
            CharPos end=mSelectionEnd;
            if (start.line > end.line )
                std::swap(start,end);
            start.ch += inputStr.length();
            internalSetSelBegin(start);
            internalSetSelEnd(end);
        }
        doSetSelText(inputStr);
        return;
    }
    beginEditing();
    {

        if (inputStr.length()>1) {
            bool shouldAddBreak = true;
            if (!selAvail()) {
                PUndoItem undoItem = mUndoList->peekItem();
                if (undoItem && undoItem->changeReason()==ChangeReason::Input
                        && undoItem->changeEndPos().line == mCaretLine
                        && undoItem->changeEndPos().ch == mCaretCh
                        && undoItem->changeEndPos().ch - undoItem->changeStartPos().ch>1) {
                    shouldAddBreak = false;
                }
            }
            if (shouldAddBreak)
                addGroupUndoBreak();
            internalInputStr(inputStr);
        } else {
            QChar lastCh{0};
            if (!selAvail()) {
                PUndoItem undoItem = mUndoList->peekItem();
                if (undoItem && undoItem->changeReason()==ChangeReason::Input) {
                    if (undoItem->changeEndPos().line == mCaretLine
                        && undoItem->changeEndPos().ch == mCaretCh
                        && undoItem->changeStartPos().line == mCaretLine
                        && undoItem->changeStartPos().ch == mCaretCh-1) {
                        QString lineText = mDocument->getLine(mCaretLine);
                        int i=mCaretCh-1;
                        if (i>=0 && i<lineText.length())
                            lastCh=lineText[i];
                    } else {
                        addGroupUndoBreak();
                    }
                }
            }
            if (isIdentChar(inputStr[0])) {
                if (lastCh!=0 && !isIdentChar(lastCh)) {
                    addGroupUndoBreak();
                }
                internalInputStr(inputStr);
            } else if (isSpaceChar(inputStr[0])) {
                // break group undo chain
                if (lastCh!=0 && !isSpaceChar(lastCh)) {
                    addGroupUndoBreak();
                }
                internalInputStr(inputStr);
            } else {
                if ((lastCh!=0 && isSpaceChar(lastCh)) || isIdentChar(lastCh)) {
                    addGroupUndoBreak();
                }
                internalInputStr(inputStr);
                int oldCaretX=mCaretCh - inputStr.length();
                int oldCaretY=mCaretLine;
                const bool masterAutoIndent = mOptions.testFlag(EditorOption::AutoIndent);
                bool specialOn = false;
                InputFormatAction specialAction = InputFormatAction::KeepUnchanged;
                if (inputStr == QLatin1String(":")) {
                    specialOn = masterAutoIndent && mInputFormatOptions.onColon;
                    specialAction = mInputFormatOptions.colonAction;
                } else if (inputStr == QLatin1String("*")) {
                    specialOn = masterAutoIndent && mInputFormatOptions.onStar;
                    specialAction = mInputFormatOptions.starAction;
                } else if (inputStr == QLatin1String("{") || inputStr == QLatin1String("}")
                           || inputStr == QLatin1String("#")) {
                    specialOn = masterAutoIndent && mInputFormatOptions.onBraceHash;
                    specialAction = mInputFormatOptions.braceHashAction;
                }
                const bool hasSpecialTrigger = inputStr == QLatin1String(":")
                        || inputStr == QLatin1String("*") || inputStr == QLatin1String("{")
                        || inputStr == QLatin1String("}") || inputStr == QLatin1String("#");
                const bool runSpecialAction = specialOn
                        && specialAction != InputFormatAction::KeepUnchanged;
                const bool savedSpecialAIFlag = mOptions.testFlag(EditorOption::AutoIndent);
                if (hasSpecialTrigger)
                    mOptions.setFlag(EditorOption::AutoIndent, runSpecialAction);
                auto restoreSpecialAI = finally([this, hasSpecialTrigger, savedSpecialAIFlag]() mutable {
                    if (hasSpecialTrigger)
                        mOptions.setFlag(EditorOption::AutoIndent, savedSpecialAIFlag);
                });
                // auto indent
                if (mActiveSelectionMode==SelectionMode::Normal
                        && shouldRecalcIndent(oldCaretY)
                        ) {
                    mDocument->lock();
                    auto unlockDoc = finally([this] { mDocument->unlock(); });
                    //unindent if ':' at end of the line
                    if (inputStr == ":") {
                        QString lineText = mDocument->getLine(oldCaretY);
                        if (mCaretCh == lineText.length()) {
                            int indentSpaces = calcIndentSpaces(oldCaretY,lineText, true);
                            if (indentSpaces != leftSpaces(lineText)) {
                                QString newLine = genSpaces(indentSpaces) + trimLeft(lineText);
                                properSetLine(oldCaretY,newLine,true);
                                setCaretPos(CharPos{(int)newLine.length(),oldCaretY});
                                addChangeToUndo(ChangeReason::Delete,
                                        CharPos{0, oldCaretY},
                                        CharPos{(int)lineText.length(), oldCaretY},
                                        QStringList(lineText),
                                        SelectionMode::Normal
                                        );
                                addChangeToUndo(ChangeReason::Insert,
                                        CharPos{0, oldCaretY},
                                        CharPos{(int)newLine.length(), oldCaretY},
                                        QStringList(),
                                        SelectionMode::Normal
                                        );
                            }
                        }
                    } else if (inputStr == "*") {
                        QString lineText = mDocument->getLine(oldCaretY);
                        if (mCaretCh == lineText.length()) {
                            int indentSpaces = calcIndentSpaces(oldCaretY,lineText+"*", true);
                            if (indentSpaces != leftSpaces(lineText)) {
                                QString newLine = genSpaces(indentSpaces) + trimLeft(lineText);
                                properSetLine(oldCaretY,newLine, true);
                                setCaretPos(CharPos{(int)newLine.length(), oldCaretY});
                                addChangeToUndo(ChangeReason::Delete,
                                        CharPos{0, oldCaretY},
                                        CharPos{(int)lineText.length(), oldCaretY},
                                        QStringList(lineText),
                                        SelectionMode::Normal
                                        );
                                addChangeToUndo(ChangeReason::Insert,
                                        CharPos{0, oldCaretY},
                                        CharPos{(int)newLine.length(), oldCaretY},
                                        QStringList(),
                                        SelectionMode::Normal
                                        );
                            }
                        }
                    } else if (inputStr[0] == "{" || inputStr[0] == "}" || inputStr[0] == "#") {
                        //Reindent line when add '{' '}' and '#' at the beginning
                        QString left = mDocument->getLine(oldCaretY).left(oldCaretX);
                        // and the first nonblank char is this new {
                        if (left.trimmed().isEmpty()) {
                            int indentSpaces = calcIndentSpaces(oldCaretY,inputStr, true);
                            if (indentSpaces != leftSpaces(left)) {
                                QString right = mDocument->getLine(oldCaretY).mid(oldCaretX);
                                QString newLeft = genSpaces(indentSpaces);
                                properSetLine(oldCaretY,newLeft+right, true);
                                setCaretPos(CharPos{(int)newLeft.length(),oldCaretY});
                                addChangeToUndo(ChangeReason::Delete,
                                        CharPos{0, oldCaretY},
                                        CharPos{(int)left.length(), oldCaretY},
                                        QStringList(left),
                                        SelectionMode::Normal
                                        );
                                addChangeToUndo(ChangeReason::Insert,
                                        CharPos{0, oldCaretY},
                                        CharPos{(int)newLeft.length(), oldCaretY},
                                        QStringList(""),
                                        SelectionMode::Normal
                                        );

                            }
                        }
                    }
                }
                if (mActiveSelectionMode == SelectionMode::Normal && !mUndoing
                        && runSpecialAction && specialAction == InputFormatAction::AutoFormat
                        && syntaxer() && syntaxer()->language() == ProgrammingLanguage::CPP)
                    autoFormatLineRange(oldCaretY, oldCaretY, true);
            }
        }
    }
    endEditing();
}

void QSynEdit::doCutToClipboard()
{
    if (mReadOnly || mDocument->empty())
        return;
    beginEditing();
    if (!hasSelContent()) {
        doSelectLine();
    }
    internalDoCopyToClipboard(selText());
    doDeleteSelection();
    endEditing();
}

void QSynEdit::doCopyToClipboard()
{
    bool selected=hasSelContent();
    if (!selected)
        doSelectLine();
    QString text;
    text = selText();
    internalDoCopyToClipboard(text);
}

void QSynEdit::internalDoCopyToClipboard(const QString &s)
{
    QClipboard* clipboard=QGuiApplication::clipboard();
    clipboard->clear();
    clipboard->setText(s);
}

void QSynEdit::doPasteFromClipboard(bool forceVerbatim)
{
    if (mReadOnly)
        return;
    QClipboard* clipboard = QGuiApplication::clipboard();
    QString text = clipboard->text();
    if (text.isEmpty())
        return;

    const bool masterAutoIndent = mOptions.testFlag(EditorOption::AutoIndent);
    const bool runPasteAction = !forceVerbatim && masterAutoIndent && mInputFormatOptions.onPaste
            && mInputFormatOptions.pasteAction != InputFormatAction::KeepUnchanged;
    const bool doPasteAutoFormat = runPasteAction
            && mInputFormatOptions.pasteAction == InputFormatAction::AutoFormat
            && mActiveSelectionMode != SelectionMode::Column;

    const int firstLine = hasSelContent()
            ? std::min(selBegin().line, selEnd().line) : caretPos().line;
    const bool savedAutoIndentOption = mOptions.testFlag(EditorOption::AutoIndent);
    mOptions.setFlag(EditorOption::AutoIndent, runPasteAction);
    auto restoreAutoIndentOpt = finally([this, savedAutoIndentOption] {
        mOptions.setFlag(EditorOption::AutoIndent, savedAutoIndentOption);
    });

    beginEditing();
    doSetSelTextPrimitive(splitStrings(text));
    if (doPasteAutoFormat && !mUndoing) {
        const int lastLine = caretPos().line;
        if (lastLine >= firstLine)
            autoFormatLineRange(firstLine, lastLine, false);
    }
    endEditing();
}

void QSynEdit::beginInternalChanges()
{
    mPaintLock ++ ;
    beginMergeCaretAndSelectionStatusChange();
}

void QSynEdit::endInternalChanges()
{
    Q_ASSERT(mPaintLock > 0);
    endMergeCaretAndSelectionStatusChange();
    mPaintLock--;
    if (mPaintLock == 0 ) {
        Q_ASSERT(!mDocument->inUpdate());
        flushDeferredViewState();
        if (mStateFlags.testFlag(StateFlag::HScrollbarChanged)) {
            updateHScrollbar();
        }
        if (mStateFlags.testFlag(StateFlag::VScrollbarChanged)) {
            updateVScrollbar();
        }
        if (mStatusChanges!=0)
            notifyStatusChange(mStatusChanges);
    }
}

void QSynEdit::beginMergeCaretAndSelectionStatusChange()
{
    if (mMergeCaretStatusChangeLock == 0) {
        mCaretBeforeMerging = caretPos();
        mSelBeginBeforeMerging = selBegin();
        mSelEndBeforeMerging = selEnd();
        mSelModeBeforeMerging = mActiveSelectionMode;
    }
    ++mMergeCaretStatusChangeLock;
}

void QSynEdit::endMergeCaretAndSelectionStatusChange()
{
    --mMergeCaretStatusChangeLock;
    if (mMergeCaretStatusChangeLock == 0) {
        //ensureCaretVisible();
        if (mCaretBeforeMerging.ch != mCaretCh)
            setStatusChanged(StatusChange::CaretX);
        if (mCaretBeforeMerging.line != mCaretLine)
            setStatusChanged(StatusChange::CaretY);
        CharPos selBeginNow = selBegin();
        CharPos selEndNow = selEnd();
        if (mSelModeBeforeMerging != mActiveSelectionMode)
            setStatusChanged(StatusChange::Selection);
        if (mSelBeginBeforeMerging == mSelEndBeforeMerging) {
            if (selBeginNow != selEndNow)
                setStatusChanged(StatusChange::Selection);
        } else {
            if (selBeginNow != mSelBeginBeforeMerging
                    || selEndNow != mSelEndBeforeMerging)
                setStatusChanged(StatusChange::Selection);
        }        
    }
}

PSyntaxState QSynEdit::calcSyntaxStateAtLine(int line, const QString &newLineText, bool handleLastBackSlash) const
{
    PSyntaxer syntaxer = mSyntaxer->createInstance();
    if (syntaxer->language() == ProgrammingLanguage::CPP) {
        std::shared_ptr<QSynedit::CppSyntaxer> cppSyntaxer = std::dynamic_pointer_cast<QSynedit::CppSyntaxer>(syntaxer);
        cppSyntaxer->setHandleLastBackSlash(handleLastBackSlash);
    }
    startParseLine(syntaxer.get(), line, newLineText);
    syntaxer->nextToEol();
    return syntaxer->getState();
}

void QSynEdit::invalidateAllNonTempLineWidth()
{
    invalidateAllLineMetrics();
}

int QSynEdit::calcLineAlignedTopPos(int currentValue, bool passFirstLine)
{
    int offset = currentValue % mTextHeight;
    if (offset!=0) {
        if (passFirstLine)
            currentValue += (mTextHeight - offset);
        else
            currentValue -= offset;
    }
    return currentValue;
}

void QSynEdit::ensureLineAlignedWithTop(void)
{
    int value = mTopPos;
    int offset = value % mTextHeight;
    if (offset!=0) {
        if (offset < mTextHeight / 3)
            value -= offset;
        else
            value += (mTextHeight - offset);
    }
    setTopPos(value);
}

int QSynEdit::clientWidth() const
{
    return viewport()->size().width();
}

int QSynEdit::clientHeight() const
{
    return viewport()->size().height();
}

int QSynEdit::clientTop() const
{
    return 0;
}

int QSynEdit::clientLeft() const
{
    return 0;
}

QRect QSynEdit::clientRect() const
{
    return QRect(0,0, clientWidth(), clientHeight());
}

void QSynEdit::synFontChanged()
{
    beginInternalChanges();
    recalcCharExtent();
    endInternalChanges();
}


void QSynEdit::updateLastCaretX()
{
    mLastCaretX = displayX();
}

void QSynEdit::ensureCaretVisible(bool forceToMiddle)
{
    if (mDocument->inUpdate()) {
        // The row index is stale until contentChanged; the outermost
        // endInternalChanges resolves the last requested visibility intent.
        mStateFlags.setFlag(StateFlag::EnsureCaretVisible, !forceToMiddle);
        mStateFlags.setFlag(StateFlag::EnsureCaretVisibleForceMiddle, forceToMiddle);
        return;
    }
    // Make sure Y is visible. Visibility is judged by RETREATING from the
    // caret toward the anchor instead of walking forward from it: mid-batch
    // the row index does not know just-inserted lines yet, so a forward walk
    // can fail to reach the caret and misjudge it as below the window.
    // Retreating from the caret only crosses lines at or below it, which the
    // index already covers (prevVisibleLine clamps out-of-range lines).
    int segment, x;
    charToSegmentCoord(mCaretLine, mCaretCh, segment, x);
    // above the window: the anchor is always a visible position, so a plain
    // (line, segment) comparison is exact
    bool caretAbove = (mCaretLine < mTopLine)
            || (mCaretLine == mTopLine && segment < mTopSegment);
    int l = mCaretLine, s = segment;
    int steps = 0;
    while (steps < mLinesInWindow - 1
           && (l != mTopLine || s != mTopSegment)
           && retreatLineSegment(l, s))
        steps++;
    bool caretVisible = !caretAbove && l == mTopLine && s == mTopSegment;
    if (forceToMiddle) {
        if (!caretVisible) {
            // anchor = the caret's segment retreated by half a window
            int l2 = mCaretLine, s2 = segment;
            for (int i = 0; i < (mLinesInWindow - 1) / 2; i++)
                if (!retreatLineSegment(l2, s2))
                    break;
            setTopLineSegment(l2, s2);
        }
    } else {
        if (caretAbove) {
            // above the window: the caret's segment becomes the top
            setTopLineSegment(mCaretLine, segment);
        } else if (!caretVisible) {
            // below the window: (l, s) is the caret's segment retreated by a
            // window minus one (caret lands on the last full row)
            setTopLineSegment(l, s);
        }
    }
    // Make sure X is visible. This depends on the caret layout, not on
    // whether the longest line in the document is currently known.
    int visibleX = displayX();
    if (visibleX < leftPos()) {
        if (viewWidth() / 3 >visibleX)
            setLeftPos(0);
        else if (viewWidth() > tabWidth() + mCharWidth)
            setLeftPos(std::max(0,visibleX - tabWidth()));
        else
            setLeftPos(visibleX);
    } else if (visibleX > viewWidth() + leftPos() - mCharWidth && viewWidth()>0)
        if (viewWidth() >= 3*mCharWidth )
            setLeftPos(visibleX - viewWidth() + 3*mCharWidth);
        else
            setLeftPos(visibleX - viewWidth() + mCharWidth);
    else
        setLeftPos(leftPos());
}

void QSynEdit::scrollWindow(int dx, int dy)
{
    int nx = horizontalScrollBar()->value()+dx;
    int ny = verticalScrollBar()->value()+dy;
    horizontalScrollBar()->setValue(nx);
    verticalScrollBar()->setValue(ny);
}

void QSynEdit::setCaretDisplayXY(const VisualPos &pos, bool ensureCaretVisible)
{
    beginInternalChanges();
    internalSetCaretPos(displayToBufferPos(pos), ensureCaretVisible);
    endInternalChanges();
}

void QSynEdit::internalSetCaretPos(CharPos value, bool ensureVisible)
{
    Q_ASSERT(validCaretPos(value));
    Q_ASSERT(validGlyphStart(value));
    if ((value.ch != mCaretCh) || (value.line != mCaretLine)) {
        beginInternalChanges();
        auto action = finally([this]{
            endInternalChanges();
        });
        if (mCaretCh != value.ch) {
            mCaretCh = value.ch;
            setStatusChanged(StatusChange::CaretX);
            invalidateLine(mCaretLine);
        }
        if (mCaretLine != value.line) {
            int oldCaretLine = mCaretLine;
            mCaretLine = value.line;
            invalidateLine(mCaretLine);
            invalidateGutterLine(mCaretLine);
            invalidateLine(oldCaretLine);
            invalidateGutterLine(oldCaretLine);
            setStatusChanged(StatusChange::CaretY);
        }
        updateLastCaretX();
        if (ensureVisible)
            ensureCaretVisible();
    } else {
        // Always update mLastCaretX whenever the caret is assigned to,
        // even if it didn't move.
        updateLastCaretX();
    }
}

void QSynEdit::internalSetCaretCh(int value)
{
    internalSetCaretPos(CharPos{value, mCaretLine});
}

void QSynEdit::setStatusChanged(StatusChanges changes)
{
    if (mMergeCaretStatusChangeLock>0)
        changes &= ~(StatusChange::CaretX | StatusChange::CaretY | StatusChange::Selection);
    mStatusChanges = mStatusChanges | changes;
    if (mPaintLock == 0)
        notifyStatusChange(mStatusChanges);
}

void QSynEdit::notifyStatusChange(StatusChanges)
{
    if (mStatusChanges.testFlag(StatusChange::CaretX)
            || mStatusChanges.testFlag(StatusChange::CaretY)) {
        qApp->inputMethod()->update(Qt::ImCursorPosition);
    }
    emit statusChanged(mStatusChanges);
    mStatusChanges = StatusChange::None;
}

void QSynEdit::updateHScrollbar()
{
    if (mPaintLock!=0) {
        mStateFlags.setFlag(StateFlag::HScrollbarChanged);
    } else {
        mStateFlags.setFlag(StateFlag::HScrollbarChanged,false);
        doUpdateHScrollbar();
    }
}

void QSynEdit::doUpdateHScrollbar()
{
    int minValue = 0;
    int maxValue = maxScrollWidth();
    if (maxValue<0)
        return;
    int pageStep = viewWidth();
    int value = mLeftPos;
    horizontalScrollBar()->setMinimum(minValue);
    horizontalScrollBar()->setMaximum(maxValue);
    horizontalScrollBar()->setPageStep(pageStep);
    horizontalScrollBar()->setValue(value);
    horizontalScrollBar()->setSingleStep(mCharWidth);
    if (mStateFlags.testFlag(StateFlag::EnsureCaretVisible)) {
        ensureCaretVisible(false);
        mStateFlags.setFlag(StateFlag::EnsureCaretVisible,false);
    } else if (mStateFlags.testFlag(StateFlag::EnsureCaretVisibleForceMiddle)) {
        ensureCaretVisible(true);
        mStateFlags.setFlag(StateFlag::EnsureCaretVisibleForceMiddle,false);
    }
}

void QSynEdit::updateVScrollbar()
{
    if (mPaintLock!=0) {
        mStateFlags.setFlag(StateFlag::VScrollbarChanged);
    } else {
        mStateFlags.setFlag(StateFlag::VScrollbarChanged,false);
        doUpdateVScrollbar();
    }
}

void QSynEdit::doUpdateVScrollbar()
{
    int minValue = 0;
    int maxValue = maxScrollHeight();
    int pageStep = mLinesInWindow * mTextHeight;
    if (!mWrapAllComputed) {
        // while the background layout is incomplete the count is a lower
        // bound that *drops* on mapping resets (resize, font, wrap toggle);
        // never let the estimate clamp the view position back
        maxValue = std::max(maxValue, mTopPos);
    } else if (mTopPos > maxValue) {
        // exact range shrank (content deleted, window grew, ...): with the
        // valueChanged signal blocked below, Qt's implicit clamping is
        // swallowed, so clamp and re-derive the anchor here
        mTopPos = std::max(maxValue, 0);
        deriveAnchorFromTopPos();
        invalidate();
    }
    QScrollBar *scrollBar = verticalScrollBar();
    // programmatic sync: onVScrolled serves user scrolls only
    const QSignalBlocker blocker(scrollBar);
    scrollBar->setMinimum(minValue);
    scrollBar->setMaximum(maxValue);
    scrollBar->setPageStep(pageStep);
    scrollBar->setValue(mTopPos);
    scrollBar->setSingleStep(mTextHeight);
}

void QSynEdit::updateCaret()
{
    if (maxLineWidth()<0)
        return;
    invalidateRect(calculateCaretRect());
}

void QSynEdit::recalcCharExtent()
{
    int currentLeftCol = mLeftPos / mCharWidth;

    FontStyle styles[] = {FontStyle::fsBold, FontStyle::fsItalic, FontStyle::fsStrikeOut, FontStyle::fsUnderline};
    bool hasStyles[] = {false,false,false,false};
    int size = 4;
    if (mSyntaxer->attributes().count()>0) {
        foreach (const PTokenAttribute& attribute, mSyntaxer->attributes()) {
            for (int i=0;i<size;i++) {
                if (attribute->styles().testFlag(styles[i]))
                    hasStyles[i] = true;
            }
        }
    }

    QFontMetrics fm(font());
    mTextHeight = fm.lineSpacing();
    mCharWidth = fm.horizontalAdvance("M");

    if (hasStyles[0]) { // has bold font
        QFont f = font();
        f.setBold(true);
        QFontMetrics styleFm(f);
        if (styleFm.lineSpacing()>mTextHeight)
            mTextHeight=styleFm.lineSpacing();
        if (styleFm.horizontalAdvance("M")>mCharWidth)
            mCharWidth = styleFm.horizontalAdvance("M");
    }
    if (hasStyles[1]) { // has italic font
        QFont f = font();
        f.setItalic(true);
        QFontMetrics styleFm(f);
        if (styleFm.lineSpacing()>mTextHeight)
            mTextHeight=styleFm.lineSpacing();
        if (styleFm.horizontalAdvance("M")>mCharWidth)
            mCharWidth = styleFm.horizontalAdvance("M");
    }
    if (hasStyles[2]) { // has strikeout
        QFont f = font();
        f.setStrikeOut(true);
        QFontMetrics styleFm(f);
        if (styleFm.lineSpacing()>mTextHeight)
            mTextHeight=styleFm.lineSpacing();
        if (styleFm.horizontalAdvance("M")>mCharWidth)
            mCharWidth = styleFm.horizontalAdvance("M");
    }
    if (hasStyles[3]) { // has underline
        QFont f = font();
        f.setUnderline(true);
        QFontMetrics styleFm(f);
        if (styleFm.lineSpacing()>mTextHeight)
            mTextHeight=styleFm.lineSpacing();
        if (styleFm.horizontalAdvance("M")>mCharWidth)
            mCharWidth = styleFm.horizontalAdvance("M");
    }
    mTextHeight *= mLineSpacingFactor;

    onSizeOrFontChanged();
    // font metrics changed the glyph widths and thus the whole line->row
    // mapping: keep the content at the viewport top stable
    adjustTopPosToAnchor();
    setLeftPos(currentLeftCol * mCharWidth);
}

void QSynEdit::updateModifiedStatusForUndoRedo()
{
    if (!mUndoList->initialState()) {
        // per-view notification on every edit away from the save point
        // (not only on flag transitions)
        mLastModifyTime = QDateTime::currentDateTime();
        setStatusChanged(StatusChange::Modified);
    }
    mDocument->setModified(!mUndoList->initialState(), true);
}

void QSynEdit::onDocumentLinesReparsed(int startLine, int endLine)
{
#ifdef QSYNEDIT_TEST
    if (endLine != INT_MAX)
        emit linesReparesd(startLine, endLine-startLine);
#endif
    if (mDocument->inUpdate()) {
        // mid-batch: the fold mapping is not updated yet (it is shifted and
        // rescanned in onDocumentContentChanged), and invalidateLines()
        // depends on it via lineToRow(). Defer the repaint to there.
        if (mPendingReparseInvalidateStart < 0 || startLine < mPendingReparseInvalidateStart)
            mPendingReparseInvalidateStart = startLine;
        if (endLine == INT_MAX || mPendingReparseInvalidateEnd == INT_MAX) {
            mPendingReparseInvalidateEnd = INT_MAX;
        } else if (endLine > mPendingReparseInvalidateEnd) {
            mPendingReparseInvalidateEnd = endLine;
        }
    } else {
        invalidateLines(startLine, endLine);
    }
}

void QSynEdit::uncollapse(const PCodeBlock &foldRange)
{
    beginInternalChanges();
    foldRange->collapsed = false;
    syncFoldVisibility();

    // Redraw the collapsed line
    invalidateLines(foldRange->fromLine, INT_MAX);

    // Redraw fold mark
    invalidateGutterLines(foldRange->fromLine, INT_MAX);
    updateHScrollbar();
    updateVScrollbar();
    ensureCaretVisible();
    endInternalChanges();
}

void QSynEdit::collapse(const PCodeBlock &foldRange)
{
    beginInternalChanges();
    foldRange->collapsed = true;
    syncFoldVisibility();

    // Extract caret from fold
    if ((mCaretLine > foldRange->fromLine) && (mCaretLine <= foldRange->toLine)) {
          setCaretPos(CharPos{(int)mDocument->getLine(foldRange->fromLine).length(),
                                 foldRange->fromLine});
    }

    // Redraw the collapsed line
    invalidateLines(foldRange->fromLine, INT_MAX);

    // Redraw fold mark
    invalidateGutterLines(foldRange->fromLine, INT_MAX);

    updateHScrollbar();
    updateVScrollbar();
    ensureCaretVisible();
    endInternalChanges();
}

bool QSynEdit::collapse(int fromLine, int toLine)
{
    foreach(const PCodeBlock &block, mCodeBlocks) {
        if (block->fromLine == fromLine
                && block->toLine == toLine) {
            collapse(block);
            return true;
        }
    }
    return false;
}

bool QSynEdit::uncollapase(int fromLine, int toLine)
{
    foreach(const PCodeBlock &block, mCodeBlocks) {
        if (block->fromLine == fromLine
                && block->toLine == toLine) {
            uncollapse(block);
            return true;
        }
    }
    return false;
}

#ifdef QSYNEDIT_TEST
int QSynEdit::subBlockCounts(int fromLine, int toLine) const
{
    foreach(const PCodeBlock &block, mCodeBlocks) {
        if (block->fromLine == fromLine
                && block->toLine == toLine) {
            return block->subBlocks.count();
        }
    }
    return 0;
}

bool QSynEdit::isCollapsed(int fromLine, int toLine) const
{
    foreach(const PCodeBlock &block, mCodeBlocks) {
        if (block->fromLine == fromLine
                && block->toLine == toLine) {
            return block->collapsed;
        }
    }
    return false;
}

int QSynEdit::codeBlockCount() const
{
    return mCodeBlocks.count();
}

QList<std::tuple<int,int,bool>> QSynEdit::foldRangesForTest() const
{
    QList<std::tuple<int,int,bool>> result;
    foreach (const PCodeBlock &block, mCodeBlocks) {
        result.append({block->fromLine, block->toLine, block->collapsed});
    }
    return result;
}

bool QSynEdit::hasCodeBlock(int fromLine, int toLine) const
{
    foreach(const PCodeBlock &block, mCodeBlocks) {
        if (block->fromLine == fromLine
                && block->toLine == toLine) {
            return true;
        }
    }
    return false;
}
#endif

void QSynEdit::processCodeBlocksOnLinesInserted(int line, int count)
{
    if (!useCodeFolding())
        return;
    bool collapseChanged=false;
    for (int i = mCodeBlocks.count()-1;i>=0;i--) {
        PCodeBlock block = mCodeBlocks[i];
        if (block->fromLine >= line) // insertion of count lines above FromLine
            block->move(count);
        else if (block->toLine >= line) {
            block->toLine += count;
            if (block->collapsed) { // uncollapse it
                collapseChanged = true;
                block->collapsed = false;
            }
        } else if (block->unfinished) {
            // open to the end of file: stay open as the file grows
            block->toLine = mDocument->count() - 1;
        }
    }
    if (collapseChanged) {
        beginInternalChanges();
        updateHScrollbar();
        updateVScrollbar();
        invalidate();
        endInternalChanges();
    }
}

void QSynEdit::processFoldsOnLinesDeleted(int line, int count)
{
    if (!useCodeFolding())
        return ;

    bool collapseChanged=false;
    beginInternalChanges();
    QVector<PCodeBlock> keptBlocks;
    keptBlocks.reserve(mCodeBlocks.count());
    for (const PCodeBlock &block : mCodeBlocks) {
        if (block->fromLine >= line
                && block->fromLine < line+count)  {
            // the opener is deleted: the block is gone for good
            continue;
        }
        if (block->toLine >= line
                && block->toLine < line+count) {
            // only the closure is deleted: the block is still open and
            // must stay in the list (the rescan assigns its new toLine),
            // otherwise the partial scan loses it from its initial stack
            if (block->collapsed) { // its range will change: uncollapse it
                collapseChanged = true;
                block->collapsed = false;
            }
        } else if (block->fromLine >= line + count) { // Move after affected area
            block->move(-count);
        } else if (block->toLine >= line + count) {
            if (block->toLine <= block->fromLine)
                continue;
            block->toLine -= count;
            if (block->collapsed) { // uncollapse it
                collapseChanged = true;
                block->collapsed = false;
            }
        }
        keptBlocks.append(block);
    }
    mCodeBlocks = keptBlocks;
    if (collapseChanged) {
        updateHScrollbar();
        updateVScrollbar();
        invalidate();
    }
    endInternalChanges();
}

void QSynEdit::processFoldsOnLineMoved(int from, int to)
{
    if (!useCodeFolding())
        return;
    bool collapseChanged=false;
    for (int i = mCodeBlocks.count()-1;i>=0;i--) {
        PCodeBlock block = mCodeBlocks[i];
        if (block->fromLine == from || block->toLine == from) {
            if (block->collapsed) {
                collapseChanged = true;
                block->collapsed=false;
            }
        }
        if (from<to) {
            if (block->fromLine == from) {
                block->fromLine = to;
            } else if (from < block->fromLine && block->fromLine <= to)
                block->fromLine -=1;
            if (block->toLine == from) {
                block->toLine = to;
            } else if (from < block->toLine && block->toLine <= to)
                block->toLine -= 1;
        } else if (from > to) {
            if (block->fromLine == from) {
                block->fromLine = to;
            } else if (to <= block->fromLine && block->fromLine < from)
                block->fromLine +=1;
            if (block->toLine == from) {
                block->toLine = to;
            } else if (to <= block->toLine && block->toLine < from)
                block->toLine +=1;
        }
        if (block->toLine < block->fromLine)
            mCodeBlocks.remove(i);
    }
    if (collapseChanged) {
        beginInternalChanges();
        updateHScrollbar();
        updateVScrollbar();
        invalidate();
        endInternalChanges();
    }
}

void QSynEdit::rescanCodeBlocks()
{
    // a full rescan is just the partial scan over the whole document
    partialScanCodeBlocks(0, mDocument->count());
}

void QSynEdit::syncFoldVisibility()
{
    // rebuild the row index's hidden flags from the fold ranges: unhide
    // everything, then hide the effective collapsed ranges (the fold start
    // line itself stays visible)
    int count = mDocument->count();
    if (count > 0)
        mRowIndex.setHidden(0, count - 1, false);
    if (useCodeFolding()) {
        foreach (const PCodeBlock &block, mCodeBlocks) {
            if (block->collapsed && !block->parentCollapsed()
                    && foldHasHiddenLines(block)) {
                int lastHidden = foldEndLineVisible(block)
                        ? block->toLine - 1 : block->toLine;
                mRowIndex.setHidden(block->fromLine + 1, lastHidden, true);
            }
            block->hadEndLineSuffix = foldEndLineVisible(block);
        }
    }
    // the anchor may have been folded away: re-adsorb it to the fold start
    // (the nearest visible line above; line 0 is never hidden), keeping the
    // segment number where it still fits (recalc clamps it)
    if (mTopLine >= 0 && mTopLine < mRowIndex.count()
            && mRowIndex.isHidden(mTopLine)) {
        int prev = mRowIndex.prevVisibleLine(mTopLine);
        mTopLine = std::max(prev, 0);
    }
    recalcTopPosFromAnchor();
}

void QSynEdit::partialScanCodeBlocks(int fromLine, int reparseToLine)
{
    if (!useCodeFolding()) {
        // folding off: nothing may stay hidden in the row index
        syncFoldVisibility();
        return;
    }

    beginInternalChanges();
    // snapshot of the (already shift-maintained) block list
    QVector<PCodeBlock> oldBlocks = mCodeBlocks;
    // chain blocks: old blocks strictly containing the scan start,
    // outermost first (oldBlocks is sorted by fromLine)
    QVector<PCodeBlock> stack;
    foreach (const PCodeBlock &block, oldBlocks) {
        if (block->fromLine < fromLine
                && (block->toLine >= fromLine || block->unfinished))
            stack.append(block);
    }
    // collapsed blocks are re-matched by kind and range when the scan closes a block
    QMap<CodeBlockRangeKey, PCodeBlock> collapsedBlocks;
    foreach (const PCodeBlock &block, oldBlocks) {
        if (block->collapsed)
            collapsedBlocks.insert({block->kind, block->fromLine, block->toLine}, block);
    }
    // kept blocks before the scan start: identity, flags and subtrees are
    // all preserved (their children lie entirely before the start too)
    QVector<PCodeBlock> newBlocks;
    foreach (const PCodeBlock &block, oldBlocks) {
        if (block->fromLine < fromLine)
            newBlocks.append(block);
    }
    // chain blocks keep their children before the start; children inside
    // the scan region are rebuilt by the scan
    for (const PCodeBlock &block : stack) {
        QVector<PCodeBlock> keptChildren;
        foreach (const PCodeBlock &child, block->subBlocks) {
            if (child->fromLine < fromLine)
                keptChildren.append(child);
        }
        block->subBlocks = keptChildren;
    }
    // freeze line: syntax states at/after it are provably unchanged
    int L = std::min(std::max(reparseToLine, fromLine), mDocument->count());
    // old open stack at the freeze line, for the positional fixup after
    // the scan stops (pre-scan values: chain blocks' toLines are only
    // assigned when the scan closes them, so blocks still open at L keep
    // their old toLine)
    auto collectOldStackAt = [&oldBlocks, this](int pos) {
        QVector<PCodeBlock> result;
        if (pos < mDocument->count()) {
            foreach (const PCodeBlock &block, oldBlocks) {
                if (block->fromLine < pos
                        && (block->toLine >= pos || block->unfinished))
                    result.append(block);
            }
        }
        return result;
    };
    QVector<PCodeBlock> oldStackAtL = collectOldStackAt(L);

    PCodeBlock parent = stack.isEmpty() ? PCodeBlock() : stack.last();
    int count = mDocument->count();
    int line = fromLine;
    // isomorphic to the full scan from this point on: same initial stack,
    // same deltas ahead
    while (line < count) {
        if (line >= L) {
            int openCount = 0;
            for (PCodeBlock p = parent; p; p = p->parent.lock())
                ++openCount;
            // Blocks whose closing line was deleted keep their old toLine before L while
            // staying open; extend the scan until open-stack depth aligns for 1:1 stitching.
            if (openCount <= collectOldStackAt(line).count())
                break;
        }
        QVector<BlockDelimiterEvent> events = mDocument->blockEvents(line);
        if (events.isEmpty()) {
            int ended = mDocument->blockEnded(line);
            int started = mDocument->blockStarted(line);
            for (int i = 0; i < ended + started; ++i)
                events.append({-1, i >= ended});
        }
        for (const BlockDelimiterEvent &event : events) {
            if (!event.started) {
                if (!parent)
                    continue;
                if (parent->fromLine == line) {
                    PCodeBlock sameLineBlock = parent;
                    parent = parent->parent.lock();
                    newBlocks.removeOne(sameLineBlock);
                    if (parent)
                        parent->subBlocks.removeOne(sameLineBlock);
                    continue;
                }
                parent->toLine = line;
                parent->toCh = event.ch;
                parent->unfinished = false;
                // collapsed preservation: restore the flag only when the
                // rebuilt range matches a previously collapsed block
                parent->collapsed = collapsedBlocks.contains(
                            {parent->kind, parent->fromLine, parent->toLine});
                parent = parent->parent.lock();
                continue;
            }
            PCodeBlock newBlock = std::make_shared<CodeBlock>(parent, line, line, event.kind);
            newBlock->fromCh = event.ch;
            if (parent) {
                parent->subBlocks.append(newBlock);
            }
            newBlocks.append(newBlock);
            parent = newBlock;
        }
        line++;
    }
    L = line;
    oldStackAtL = collectOldStackAt(L);
    if (line == count) {
        // ran out of document: the still-open blocks stay open to the end
        // of file (a later edit can complete them and revive the fold)
        while (parent != nullptr) {
            parent->unfinished = true;
            parent->toLine = count - 1;
            parent->toCh = -1;
            parent->collapsed = collapsedBlocks.contains(
                        {parent->kind, parent->fromLine, parent->toLine});
            parent = parent->parent.lock();
        }
    } else {
        // stopped at the freeze line: the old and new open stacks have
        // equal depth, except that the old stack may additionally hold
        // chain blocks the scan already closed early (their closure brace
        // at L is an extra close in the new pairing)
        QVector<PCodeBlock> newStack;
        for (PCodeBlock p = parent; p; p = p->parent.lock())
            newStack.prepend(p);
        Q_ASSERT(newStack.count() <= oldStackAtL.count());
        int matched = std::min(newStack.count(), oldStackAtL.count());
        for (int i = 0; i < matched; i++) {
            const PCodeBlock &oldB = oldStackAtL[i];
            const PCodeBlock &newB = newStack[i];
            if (oldB == newB) {
                // identity-preserved chain block: re-append the children
                // the region surgery removed (their parent links were
                // never touched)
                foreach (const PCodeBlock &child, oldB->subBlocks) {
                    if (child->fromLine >= L)
                        newB->subBlocks.append(child);
                }
            } else {
                // rebuilt block: it closes at the same line as its old
                // counterpart (deltas below L are frozen)
                newB->toLine = oldB->toLine;
                newB->toCh = oldB->toCh;
                newB->unfinished = oldB->unfinished;
                newB->collapsed = collapsedBlocks.contains(
                            {newB->kind, newB->fromLine, newB->toLine});
                // adopt the old counterpart's children below the freeze line
                foreach (const PCodeBlock &child, oldB->subBlocks) {
                    if (child->fromLine >= L) {
                        child->parent = newB;
                        newB->subBlocks.append(child);
                    }
                }
            }
        }
#ifdef QT_DEBUG
        // Remaining identity-preserved chain blocks must have been closed
        // early. Blocks rebuilt or removed inside the scan region do not
        // carry that invariant.
        for (int i = matched; i < oldStackAtL.count(); i++) {
            if (oldStackAtL[i]->fromLine < fromLine)
                Q_ASSERT(oldStackAtL[i]->toLine < L || oldStackAtL[i]->unfinished);
        }
#endif
    }
    // frozen blocks at/below the freeze line are appended wholesale;
    // their ranges and parent links are intact
    foreach (const PCodeBlock &block, oldBlocks) {
        if (block->fromLine >= L)
            newBlocks.append(block);
    }
    mCodeBlocks = newBlocks;
#ifdef QSYNEDIT_TEST
    emit foldsRescaned();
#endif
    // the fold structure changed: rebuild the row index's hidden flags
    syncFoldVisibility();
    invalidateGutter();
    endInternalChanges();
}

PCodeBlock QSynEdit::foldStartAtLine(int line) const
{
    auto it = std::lower_bound(mCodeBlocks.begin(), mCodeBlocks.end(), line,
        [](const PCodeBlock &block, int lineValue) {
            return block->fromLine < lineValue;
        });
    if (it != mCodeBlocks.end() && (*it)->fromLine == line)
        return *it;
    return PCodeBlock();
}

PCodeBlock QSynEdit::foldAroundLine(int line)
{
    return foldAroundLineEx(line,false,false,false);
}

PCodeBlock QSynEdit::foldAroundLineEx(int line, bool wantCollapsed, bool acceptFromLine, bool acceptToLine)
{
    // Check global list
    PCodeBlock result = checkFoldRange(mCodeBlocks, line, wantCollapsed, acceptFromLine, acceptToLine);

    // Found an item in the top level list?
    if (result) {
        while (true) {
            PCodeBlock ResultChild = checkFoldRange(result->subBlocks, line, wantCollapsed, acceptFromLine, acceptToLine);
            if (!ResultChild)
                break;
            result = ResultChild; // repeat for this one
        }
    }
    return result;
}

PCodeBlock QSynEdit::checkFoldRange(const QVector<PCodeBlock> &blocksToCheck, int line, bool wantCollapsed, bool acceptFromLine, bool acceptToLine)
{
    // blocksToCheck is sorted by fromLine; blocks starting after line cannot match
    QVector<PCodeBlock>::const_iterator endIt;
    if (acceptFromLine) {
        endIt = std::upper_bound(blocksToCheck.begin(), blocksToCheck.end(), line,
            [](int lineValue, const PCodeBlock &block) { return lineValue < block->fromLine; });
    } else {
        endIt = std::lower_bound(blocksToCheck.begin(), blocksToCheck.end(), line,
            [](const PCodeBlock &block, int lineValue) { return block->fromLine < lineValue; });
    }
    for (auto it = blocksToCheck.begin(); it != endIt; ++it) {
        const PCodeBlock &block = *it;
        if (((block->fromLine < line) || ((block->fromLine <= line) && acceptFromLine)) &&
          ((block->toLine > line) || ((block->toLine >= line) && acceptToLine))) {
            if (block->collapsed == wantCollapsed) {
                return block;
            }
        }
    }
    return PCodeBlock();
}

PCodeBlock QSynEdit::foldEndAtLine(int line)
{
    foreach(const PCodeBlock &block, mCodeBlocks){
        if (block->toLine == line ){
            return block;
        } else if (block->fromLine>line)
            break; // sorted by line. don't bother scanning further
    }
    return PCodeBlock();
}

void QSynEdit::paintCaret(QPainter &painter, const QRect rcClip)
{
    if (mBlinkStatus!=1)
        return;
    painter.setClipRect(rcClip);
    if (rcClip.left() < mGutterWidth)
        return;
    EditCaretType ct;
    if (this->mInserting) {
        ct = mInsertCaret;
    } else {
        ct =mOverwriteCaret;
    }
    QColor caretColor;
    if (mCaretUseTextColor) {
        caretColor = mForegroundColor;
    } else {
        caretColor = mCaretColor;
    }
    switch(ct) {
    case EditCaretType::VerticalLine: {
        QRect caretRC;
        int size = std::max(1, mTextHeight/15);
        caretRC.setLeft(rcClip.left()+1);
        caretRC.setTop(rcClip.top());
        caretRC.setBottom(rcClip.bottom());
        caretRC.setRight(rcClip.left()+1+size);
        painter.fillRect(caretRC,caretColor);
        break;
    }
    case EditCaretType::HorizontalLine: {
        QRect caretRC;
        int size = std::max(1,mTextHeight/15);
        caretRC.setLeft(rcClip.left());
        caretRC.setTop(rcClip.bottom()-1-size);
        caretRC.setBottom(rcClip.bottom()-1);
        caretRC.setRight(rcClip.right());
        painter.fillRect(caretRC,caretColor);
        break;
    }
    case EditCaretType::Block:
        painter.fillRect(rcClip, caretColor);
        break;
    case EditCaretType::HalfBlock:
        QRect rc=rcClip;
        rc.setTop(rcClip.top()+rcClip.height() / 2);
        painter.fillRect(rcClip, caretColor);
        break;
    }
}

int QSynEdit::textOffset() const
{
    return mGutterWidth + 2 - mLeftPos ;
}

EditCommand QSynEdit::TranslateKeyCode(int key, Qt::KeyboardModifiers modifiers)
{
    PEditKeyStroke keyStroke = mKeyStrokes.findKeycode2(mLastKey,mLastKeyModifiers,
                                                           key, modifiers);
    EditCommand cmd=EditCommand::None;
    if (keyStroke)
        cmd = keyStroke->command();
    else {
        keyStroke = mKeyStrokes.findKeycode(key,modifiers);
        if (keyStroke)
            cmd = keyStroke->command();
    }
    if (cmd == EditCommand::None) {
        mLastKey = key;
        mLastKeyModifiers = modifiers;
    } else {
        mLastKey = 0;
        mLastKeyModifiers = Qt::NoModifier;
    }
    return cmd;
}

void QSynEdit::onSizeOrFontChanged()
{
    mLinesInWindow = clientHeight() / mTextHeight;
    if (mGutter.showLineNumbers())
        onGutterChanged();
    updateHScrollbar();
    updateVScrollbar();
    invalidate();
}

void QSynEdit::onChanged()
{
    emit changed();
}

void QSynEdit::onHScrolled(int value)
{
    mLeftPos = value;
    invalidate();
}

void QSynEdit::onVScrolled(int value)
{
    // user scrolls only: programmatic syncs block valueChanged
    mTopPos = value;
    deriveAnchorFromTopPos();
    invalidate();
}


const PIndenter &QSynEdit::indenter() const
{
    return mIndenter;
}

void QSynEdit::setIndenter(const PIndenter &newFormatter)
{
    mIndenter = newFormatter;
}

void QSynEdit::setInputFormatOptions(const InputFormatOptions &options)
{
    mInputFormatOptions = options;
}

void QSynEdit::autoFormatLineRange(int, int, bool)
{
}

const QDateTime &QSynEdit::lastModifyTime() const
{
    return mLastModifyTime;
}

double QSynEdit::lineSpacingFactor() const
{
    return mLineSpacingFactor;
}

void QSynEdit::setLineSpacingFactor(double newLineSpacingFactor)
{
    if (newLineSpacingFactor<1.0)
        newLineSpacingFactor = 1.0;
    if (mLineSpacingFactor != newLineSpacingFactor) {
        beginInternalChanges();
        mLineSpacingFactor = newLineSpacingFactor;
        recalcCharExtent();
        endInternalChanges();
    }
}

ScrollStyle QSynEdit::scrollBars() const
{
    return mScrollBars;
}

void QSynEdit::setScrollBars(ScrollStyle newScrollBars)
{
    mScrollBars = newScrollBars;
    if (mScrollBars == ScrollStyle::Both ||  mScrollBars == ScrollStyle::OnlyHorizontal) {
        if (mOptions.testFlag(EditorOption::AutoHideScrollbars)) {
            setHorizontalScrollBarPolicy(Qt::ScrollBarPolicy::ScrollBarAsNeeded);
        } else {
            setHorizontalScrollBarPolicy(Qt::ScrollBarPolicy::ScrollBarAlwaysOn);
        }
        updateHScrollbar();
    } else {
        setHorizontalScrollBarPolicy(Qt::ScrollBarPolicy::ScrollBarAlwaysOff);
    }
    if (mScrollBars == ScrollStyle::Both ||  mScrollBars == ScrollStyle::OnlyVertical) {
        if (mOptions.testFlag(EditorOption::AutoHideScrollbars)) {
            setVerticalScrollBarPolicy(Qt::ScrollBarPolicy::ScrollBarAsNeeded);
        } else {
            setVerticalScrollBarPolicy(Qt::ScrollBarPolicy::ScrollBarAlwaysOn);
        }
        updateVScrollbar();
    } else {
        setVerticalScrollBarPolicy(Qt::ScrollBarPolicy::ScrollBarAlwaysOff);
    }
}

int QSynEdit::mouseSelectionScrollSpeed() const
{
    return mMouseSelectionScrollSpeed;
}

void QSynEdit::setMouseSelectionScrollSpeed(int newMouseSelectionScrollSpeed)
{
    mMouseSelectionScrollSpeed = newMouseSelectionScrollSpeed;
}

const QColor &QSynEdit::backgroundColor() const
{
    return mBackgroundColor;
}

void QSynEdit::setBackgroundColor(const QColor &newBackgroundColor)
{
    mBackgroundColor = newBackgroundColor;
}

bool QSynEdit::empty() const
{
    return mDocument->empty();
}

const QColor &QSynEdit::foregroundColor() const
{
    return mForegroundColor;
}

void QSynEdit::setForegroundColor(const QColor &newForegroundColor)
{
    mForegroundColor = newForegroundColor;
}

int QSynEdit::mouseWheelScrollSpeed() const
{
    return mMouseWheelScrollSpeed;
}

void QSynEdit::setMouseWheelScrollSpeed(int newMouseWheelScrollSpeed)
{
    mMouseWheelScrollSpeed = newMouseWheelScrollSpeed;
}

const PTokenAttribute &QSynEdit::rainbowAttr3() const
{
    return mRainbowAttr3;
}

const PTokenAttribute &QSynEdit::rainbowAttr2() const
{
    return mRainbowAttr2;
}

const PTokenAttribute &QSynEdit::rainbowAttr1() const
{
    return mRainbowAttr1;
}

const PTokenAttribute &QSynEdit::rainbowAttr0() const
{
    return mRainbowAttr0;
}

bool QSynEdit::caretUseTextColor() const
{
    return mCaretUseTextColor;
}

void QSynEdit::setCaretUseTextColor(bool newCaretUseTextColor)
{
    mCaretUseTextColor = newCaretUseTextColor;
}

const QColor &QSynEdit::rightEdgeColor() const
{
    return mRightEdgeColor;
}

void QSynEdit::setRightEdgeColor(const QColor &newRightEdgeColor)
{
    if (newRightEdgeColor!=mRightEdgeColor) {
        mRightEdgeColor = newRightEdgeColor;
    }
}

int QSynEdit::rightEdge() const
{
    return mRightEdge;
}

void QSynEdit::setRightEdge(int newRightEdge)
{
    if (mRightEdge != newRightEdge) {
        beginInternalChanges();
        mRightEdge = newRightEdge;
        invalidate();
        endInternalChanges();
    }
}

const QColor &QSynEdit::selectedBackground() const
{
    return mSelectedBackground;
}

void QSynEdit::setSelectedBackground(const QColor &newSelectedBackground)
{
    mSelectedBackground = newSelectedBackground;
}

const QColor &QSynEdit::selectedForeground() const
{
    return mSelectedForeground;
}

void QSynEdit::setSelectedForeground(const QColor &newSelectedForeground)
{
    mSelectedForeground = newSelectedForeground;
}

int QSynEdit::textHeight() const
{
    return mTextHeight;
}

bool QSynEdit::readOnly() const
{
    return mReadOnly;
}

void QSynEdit::setReadOnly(bool readOnly)
{
    if (mReadOnly != readOnly) {
        mReadOnly = readOnly;
        setStatusChanged(StatusChange::ReadOnlyChanged);
    }
}

Gutter& QSynEdit::gutter()
{
    return mGutter;
}

EditCaretType QSynEdit::insertCaret() const
{
    return mInsertCaret;
}

void QSynEdit::setInsertCaret(const EditCaretType &insertCaret)
{
    mInsertCaret = insertCaret;
}

EditCaretType QSynEdit::overwriteCaret() const
{
    return mOverwriteCaret;
}

void QSynEdit::setOverwriteCaret(const EditCaretType &overwriteCaret)
{
    mOverwriteCaret = overwriteCaret;
}

QColor QSynEdit::activeLineColor() const
{
    return mActiveLineColor;
}

void QSynEdit::setActiveLineColor(const QColor &activeLineColor)
{
    if (mActiveLineColor!=activeLineColor) {
        mActiveLineColor = activeLineColor;
        invalidateLine(mCaretLine);
    }
}

QColor QSynEdit::caretColor() const
{
    return mCaretColor;
}

void QSynEdit::setCaretColor(const QColor &caretColor)
{
    mCaretColor = caretColor;
}

void QSynEdit::setTabSize(int newTabSize)
{
    if (newTabSize!=tabSize()) {
        beginInternalChanges();
        mGlyphCalculator.setTabSize(newTabSize);
        invalidateAllLineMetrics();
        invalidate();
        endInternalChanges();
    }
}

int QSynEdit::tabWidth() const
{
    return mGlyphCalculator.tabWidth();
}

EditorOptions QSynEdit::getOptions() const
{
    return mOptions;
}

static bool sameEditorOption(const EditorOptions& value1, const EditorOptions& value2, EditorOption flag) {
    return value1.testFlag(flag)==value2.testFlag(flag);
}
void QSynEdit::setOptions(const EditorOptions &value)
{
    if (value != mOptions) {
        beginInternalChanges();
        bool updateAll =
                !sameEditorOption(value,mOptions, EditorOption::ShowLeadingSpaces)
                || !sameEditorOption(value,mOptions, EditorOption::LigatureSupport)
                || !sameEditorOption(value,mOptions, EditorOption::ForceMonospace)
                || !sameEditorOption(value,mOptions, EditorOption::ShowInnerSpaces)
                || !sameEditorOption(value,mOptions, EditorOption::ShowTrailingSpaces)
                || !sameEditorOption(value,mOptions, EditorOption::ShowLineBreaks)
                || !sameEditorOption(value,mOptions, EditorOption::ShowRainbowColor);
        bool wordWrapChanged = !sameEditorOption(value,mOptions, EditorOption::WordWrap);
        mOptions = value;
        if (wordWrapChanged)
            mLeftPos = 0;

        setScrollBars(mScrollBars);
        mGlyphCalculator.setForceMonospace(mOptions.testFlag(EditorOption::ForceMonospace));
        invalidateAllLineMetrics();
        if (wordWrapChanged)
            // every line's segment count changed; keep the content at
            // the viewport top stable
            adjustTopPosToAnchor();

        // constrain caret position to MaxScrollWidth if eoScrollPastEol is enabled
        internalSetCaretPos(caretPos());
        if (mOptions.testFlag(EditorOption::ScrollPastEol)) {
            internalSetSelBegin(selBegin());
            internalSetSelEnd(selEnd());
        }
        updateHScrollbar();
        updateVScrollbar();
        if (updateAll || wordWrapChanged)
            invalidate();
        endInternalChanges();
    }
}

int QSynEdit::tabSize() const
{
    return mGlyphCalculator.tabSize();
}

inline bool isGroupChange(ChangeReason reason){
    return (reason == ChangeReason::Input
            || reason == ChangeReason::DeleteChar
            || reason == ChangeReason::DeletePreviousChar);
}

void QSynEdit::doUndo()
{
    if (mReadOnly)
        return;

    QSet<size_t> undoedNumbers;

    beginEditing();
    //Remove Group Break;
    while (mUndoList->lastChangeReason() ==  ChangeReason::GroupBreak) {
        PUndoItem item = mUndoList->popItem();
        undoedNumbers.insert(item->changeNumber());
        mRedoList->addRedo(item);
    }

    PCaretAndSelectionInfo endInfo;
    PUndoItem item = mUndoList->peekItem();
    if (item) {
        size_t oldChangeNumber = item->changeNumber();
        ChangeReason  lastChange = mUndoList->lastChangeReason();
        bool keepGoing;
        do {
            doUndoItem();
            endInfo = mUndoList->caretAndSelBeforeChange(item->changeNumber());
            undoedNumbers.insert(item->changeNumber());
            item = mUndoList->peekItem();
            if (!item)
                keepGoing = false;
            else {
                if (item->changeNumber() == oldChangeNumber)
                    keepGoing = true;
                else {
                    keepGoing = (mOptions.testFlag(EditorOption::GroupUndo)
                                 && (lastChange == item->changeReason())
                                 && (isGroupChange(item->changeReason())));
                }
                oldChangeNumber=item->changeNumber();
                lastChange = item->changeReason();
            }
        } while (keepGoing);
        // restore the pre-edit caret/selection/mode as recorded by the block;
        // use the internal setters so the restored mode (e.g. Column)
        // is not clobbered
        beginInternalChanges();
        internalSetCaretPos(endInfo->caret);
        internalSetSelBegin(endInfo->selBegin);
        internalSetSelEnd(endInfo->selEnd);
        setActiveSelectionMode(endInfo->selMode);
        endInternalChanges();
    }
    foreach(size_t number, undoedNumbers) {
        mRedoList->addCaretAndSelectionInfo(
                    number,
                    mUndoList->caretAndSelBeforeChange(number),
                    mUndoList->caretAndSelAfterChange(number));
        mUndoList->removeCaretAndSelInfo(number);
    }
    updateModifiedStatusForUndoRedo();
    mDocument->notifyUndoRedoStateChanged();
    endEditing();
    onChanged();
}

void QSynEdit::doUndoItem()
{
    mUndoing = true;
    beginEditing();
    bool changeScrollPastEol = ! mOptions.testFlag(EditorOption::ScrollPastEol);
    mOptions.setFlag(EditorOption::ScrollPastEol);
    auto action = finally([&,this]{
        endEditing();
        if (changeScrollPastEol)
            mOptions.setFlag(EditorOption::ScrollPastEol,false);
        mUndoing = false;
    });

    PUndoItem item = mUndoList->popItem();
    if (item) {
        setActiveSelectionMode(item->changeSelMode());
        switch(item->changeReason()) {
        case ChangeReason::Caret:
            mRedoList->addRedo(
                        item->changeReason(),
                        item->changeStartPos(),
                        item->changeEndPos(),
                        QStringList(),
                        item->changeSelMode(),
                        item->changeNumber());
            internalSetCaretPos(item->changeStartPos());
            break;
        case ChangeReason::LeftTop:
        {
            CharPos p;
            p.ch = leftPos();
            p.line = topPos();
            mRedoList->addRedo(
                        item->changeReason(),
                        item->changeStartPos(),
                        item->changeEndPos(),
                        QStringList(),
                        item->changeSelMode(),
                        item->changeNumber());
            setLeftPos(item->changeStartPos().ch);
            setTopPos(item->changeStartPos().line);
        }
            break;
        case ChangeReason::Selection:
            mRedoList->addRedo(
                        item->changeReason(),
                        item->changeStartPos(),
                        item->changeEndPos(),
                        QStringList(),
                        item->changeSelMode(),
                        item->changeNumber());
            // the mode was already restored from the item at function
            // entry; use the internal setters so it is not clobbered
            internalSetSelBegin(item->changeStartPos());
            internalSetSelEnd(item->changeEndPos());
            break;
        case ChangeReason::InsertLine:
            Q_ASSERT(mDocument->count()==1);
            properDeleteLine(0,true);
            setCaretPos(fileBegin());
            mRedoList->addRedo(
                        item->changeReason(),
                        item->changeStartPos(),
                        item->changeEndPos(),
                        QStringList{},
                        item->changeSelMode(),
                        item->changeNumber());
            break;
        case ChangeReason::ReplaceContent:
            doUndoRedoContentReplacement(item, true);
            break;
        case ChangeReason::Input: {
            doUndoRedoInput(item->changeText()[0],
                          item->changeStartPos(),
                          item->changeEndPos(),
                          item->changeSelMode(),
                          item->changeNumber(),
                    true);
            break;
        }
        case ChangeReason::Insert: {
            QStringList tmpText = getContent(item->changeStartPos(),item->changeEndPos(),item->changeSelMode());
            doDeleteText(item->changeStartPos(),item->changeEndPos(),item->changeSelMode());
            mRedoList->addRedo(
                        item->changeReason(),
                        item->changeStartPos(),
                        item->changeEndPos(),
                        tmpText,
                        item->changeSelMode(),
                        item->changeNumber());
            setCaretPos(item->changeStartPos());
            break;
        }
        case ChangeReason::ReplaceLine:
            mRedoList->addRedo(
                        item->changeReason(),
                        item->changeStartPos(),
                        item->changeEndPos(),
                        QStringList(mDocument->getLine(item->changeStartPos().line)),
                        item->changeSelMode(),
                        item->changeNumber()
                        );
            properSetLine(item->changeStartPos().line,item->changeText()[0], true);
            break;
        case ChangeReason::MoveLine: {
            int fromLine = item->changeEndPos().line;
            int toLine = item->changeStartPos().line;
            properMoveLine(fromLine, toLine,true);
            setCaretPos(item->changeStartPos());
            mRedoList->addRedo(
                        item->changeReason(),
                        item->changeStartPos(),
                        item->changeEndPos(),
                        item->changeText(),
                        item->changeSelMode(),
                        item->changeNumber());
        }
            break;
        case ChangeReason::MergeWithNextLine: {
            CharPos startPos = item->changeStartPos();
            QString tempStr = mDocument->getLine(startPos.line);
            QString leftStr = tempStr.left(startPos.ch);
            QString rightStr = tempStr.mid(startPos.ch);
            QStringList helper({"",""});
            beginEditing();
            if (shouldInsertAfterCurrentLine(startPos.line, leftStr, rightStr)) {
                properSetLine(startPos.line, leftStr, false);
                properInsertLine(startPos.line+1, rightStr, true);
            } else {
                properInsertLine(startPos.line, leftStr,false);
                properSetLine(startPos.line+1, rightStr, true);
            }
            setCaretPos(item->changeStartPos());
            endEditing();
            mRedoList->addRedo(
                        item->changeReason(),
                        item->changeStartPos(),
                        item->changeEndPos(),
                        item->changeText(),
                        item->changeSelMode(),
                        item->changeNumber());
            break;
        }
        case ChangeReason::MergeWithPrevLine: {
            CharPos startPos = item->changeStartPos();
            QString tempStr = mDocument->getLine(startPos.line);
            QString leftStr = tempStr.left(startPos.ch);
            QString rightStr = tempStr.mid(startPos.ch);
            QStringList helper({"",""});
            beginEditing();
            if (shouldInsertAfterCurrentLine(startPos.line, leftStr, rightStr)) {
                properSetLine(startPos.line, leftStr, false);
                properInsertLine(startPos.line+1, rightStr, true);
            } else {
                properInsertLine(startPos.line, leftStr,false);
                properSetLine(startPos.line+1, rightStr, true);
            }
            setCaretPos(item->changeEndPos());
            endEditing();
            mRedoList->addRedo(
                        item->changeReason(),
                        item->changeStartPos(),
                        item->changeEndPos(),
                        item->changeText(),
                        item->changeSelMode(),
                        item->changeNumber());
            break;
        }
        case ChangeReason::DeleteChar:
        case ChangeReason::DeletePreviousChar:
        case ChangeReason::Delete: {
            // If there's no selection, we have to set
            // the Caret's position manualy.
            CharPos startPos = item->changeStartPos();
            CharPos endPos = item->changeEndPos();
            doInsertText(startPos,item->changeText(),item->changeSelMode(),
                         startPos.line,
                         endPos.line);
            if (item->changeReason() == ChangeReason::DeleteChar)
                setCaretPos(item->changeStartPos());
            else
                setCaretPos(item->changeEndPos());
            mRedoList->addRedo(
                        item->changeReason(),
                        item->changeStartPos(),
                        item->changeEndPos(),
                        item->changeText(),
                        item->changeSelMode(),
                        item->changeNumber());
            break;
        }
        case ChangeReason::ColumnDelete: {
            std::shared_ptr<ColumnDeleteUndoItem> colItem =
                    std::dynamic_pointer_cast<ColumnDeleteUndoItem>(item);
            Q_ASSERT(colItem);
            const QStringList &text = item->changeText();
            const QList<int> &leftChars = colItem->perLineLeftChars();
            Q_ASSERT(text.size() == leftChars.size());
            // reinsert the deleted text at the exact per-line positions
            // recorded by the deletion
            int line = std::min(item->changeStartPos().line,
                                item->changeEndPos().line);
            for (int i = 0; i < text.size(); i++, line++) {
                QString s = mDocument->getLine(line);
                s.insert(leftChars[i], text[i]);
                properSetLine(line, s, i == text.size()-1);
            }
            setCaretPos(item->changeEndPos());
            // push the same item to the redo list, keeping the per-line
            // left edges for a subsequent undo
            mRedoList->addRedo(item);
            break;
        }
        case ChangeReason::LineBreak:{
            QString s;
            if (!item->changeText().isEmpty()) {
                s=item->changeText()[0];
            }
            // If there's no selection, we have to set
            // the Caret's position manualy.
            CharPos pos = item->changeStartPos();
            QString tmpStr = mDocument->getLine(pos.line);

            if (shouldInsertAfterCurrentLine(pos.line,tmpStr,s)) {
                properDeleteLine(pos.line+1, false);
            } else {
                properDeleteLine(pos.line, false);
            }
            properSetLine(pos.line, tmpStr+s, true);
            setCaretPos(pos);
            mRedoList->addRedo(
                        item->changeReason(),
                        item->changeStartPos(),
                        item->changeEndPos(),
                        item->changeText(),
                        item->changeSelMode(),
                        item->changeNumber());
            break;
        }
        case ChangeReason::DuplicateLine:{
            QString s;
            properDeleteLine(item->changeStartPos().line+1,true);
            setCaretPos(item->changeStartPos());
            mRedoList->addRedo(
                        item->changeReason(),
                        item->changeStartPos(),
                        item->changeEndPos(),
                        item->changeText(),
                        item->changeSelMode(),
                        item->changeNumber());
            break;
        }
        default:
            mRedoList->addRedo(item);
            break;
        }
    }
}

void QSynEdit::doRedo()
{
    if (mReadOnly)
        return;

    PUndoItem item = mRedoList->peekItem();
    if (!item)
        return;
    size_t oldChangeNumber = item->changeNumber();
    QSet<size_t> redoedNumbers;

    beginEditing();
    //skip group chain breakers
    while (mRedoList->lastChangeReason()==ChangeReason::GroupBreak) {
        PUndoItem poppedItem = mRedoList->popItem();
        redoedNumbers.insert(poppedItem->changeNumber());
        mUndoList->restoreChange(poppedItem);
    }
    ChangeReason lastChange = mRedoList->lastChangeReason();
    bool keepGoing;
    item = mRedoList->peekItem();
    PCaretAndSelectionInfo endInfo;
    do {
      doRedoItem();
      redoedNumbers.insert(item->changeNumber());
      endInfo = mRedoList->caretAndSelAfterChange(item->changeNumber());
      item = mRedoList->peekItem();
      if (!item)
          keepGoing = false;
      else {
        if (item->changeNumber() == oldChangeNumber)
            keepGoing = true;
        else {
            keepGoing = (mOptions.testFlag(EditorOption::GroupUndo)
                         && (lastChange == item->changeReason())
                         && (isGroupChange(item->changeReason())));
        }
        oldChangeNumber=item->changeNumber();
        lastChange = item->changeReason();
      }
    } while (keepGoing);

    foreach(size_t number, redoedNumbers) {
        mUndoList->restoreCaretAndSelInfos(
                    number,
                    mRedoList->caretAndSelBeforeChange(number),
                    mRedoList->caretAndSelAfterChange(number));
        mRedoList->removeCaretAndSelInfo(number);
    }
    // restore the post-edit caret/selection/mode as recorded by the block;
    // use the internal setters so the restored mode (e.g. Column)
    // is not clobbered
    beginInternalChanges();
    internalSetCaretPos(endInfo->caret);
    internalSetSelBegin(endInfo->selBegin);
    internalSetSelEnd(endInfo->selEnd);
    setActiveSelectionMode(endInfo->selMode);
    endInternalChanges();
    updateModifiedStatusForUndoRedo();
    mDocument->notifyUndoRedoStateChanged();
    onChanged();
    endEditing();
}

void QSynEdit::doRedoItem()
{
    mUndoing = true;
    bool changeScrollPastEol = ! mOptions.testFlag(EditorOption::ScrollPastEol);
    mOptions.setFlag(EditorOption::ScrollPastEol);
    mUndoList->setInsideRedo(true);
    beginEditing();
    auto action = finally([&,this]{
        endEditing();
        mUndoList->setInsideRedo(false);
        if (changeScrollPastEol)
            mOptions.setFlag(EditorOption::ScrollPastEol,false);
        mUndoing = false;
    });
    PUndoItem item = mRedoList->popItem();
    if (item) {
        setActiveSelectionMode(item->changeSelMode());
        switch(item->changeReason()) {
        case ChangeReason::Caret:
            mUndoList->restoreChange(
                        item->changeReason(),
                        item->changeStartPos(),
                        item->changeEndPos(),
                        QStringList(),
                        mActiveSelectionMode,
                        item->changeNumber());
            //setCaretPos(item->changeStartPos());
            break;
        case ChangeReason::LeftTop:
        {
            CharPos p;
            p.ch = leftPos();
            p.line = topPos();
            mUndoList->restoreChange(
                        item->changeReason(),
                        item->changeStartPos(),
                        item->changeEndPos(),
                        QStringList(),
                        item->changeSelMode(),
                        item->changeNumber());
            setLeftPos(item->changeStartPos().ch);
            setTopPos(item->changeStartPos().line);
        }
            break;
        case ChangeReason::Selection:
            mUndoList->restoreChange(
                        item->changeReason(),
                        item->changeStartPos(),
                        item->changeEndPos(),
                        QStringList(),
                        mActiveSelectionMode,
                        item->changeNumber());
//            setCaretAndSelection(
//                        caretPos(),
//                        item->changeStartPos(),
//                        item->changeEndPos());
            break;
        case ChangeReason::MoveLine: {
            int fromLine = item->changeStartPos().line;
            int toLine = item->changeEndPos().line;
            properMoveLine(fromLine, toLine, true);
            mUndoList->restoreChange(
                        item->changeReason(),
                        item->changeStartPos(),
                        item->changeEndPos(),
                        item->changeText(),
                        item->changeSelMode(),
                        item->changeNumber());
        }
            break;
        case ChangeReason::InsertLine:
            Q_ASSERT(mDocument->count()==0);
            properInsertLine(0,"",true);
            setCaretPos(fileBegin());
            mUndoList->restoreChange(
                        item->changeReason(),
                        item->changeStartPos(),
                        item->changeEndPos(),
                        QStringList{},
                        item->changeSelMode(),
                        item->changeNumber());
            break;
        case ChangeReason::ReplaceLine:
            mUndoList->restoreChange(
                        item->changeReason(),
                        item->changeStartPos(),
                        item->changeEndPos(),
                        QStringList(mDocument->getLine(item->changeStartPos().line)),
                        item->changeSelMode(),
                        item->changeNumber()
                        );
            properSetLine(item->changeStartPos().line,item->changeText()[0], true);
            break;
        case ChangeReason::ReplaceContent:
            doUndoRedoContentReplacement(item, false);
            break;
        case ChangeReason::Input: {
            doUndoRedoInput(item->changeText()[0],
                          item->changeStartPos(),
                          item->changeEndPos(),
                          item->changeSelMode(),
                          item->changeNumber(),
                    false);
            break;
        }
        case ChangeReason::Insert:
            setCaretAndSelection(
                        item->changeStartPos(),
                        item->changeStartPos(),
                        item->changeStartPos());
            doInsertText(item->changeStartPos(),item->changeText(), item->changeSelMode(),
                         item->changeStartPos().line,
                         item->changeEndPos().line);
            setCaretPos(item->changeEndPos());
            mUndoList->restoreChange(item->changeReason(),
                                 item->changeStartPos(),
                                 item->changeEndPos(),
                                 QStringList(),
                                 item->changeSelMode(),
                                 item->changeNumber());
            break;
        case ChangeReason::MergeWithNextLine:
            setCaretPos(item->changeStartPos());
            doMergeWithNextLine();
            mUndoList->restoreChange(item->changeReason(), item->changeStartPos(),
                                 item->changeEndPos(),item->changeText(),
                                 item->changeSelMode(),item->changeNumber());
            break;
        case ChangeReason::MergeWithPrevLine:
            setCaretPos(item->changeEndPos());
            doMergeWithPrevLine();
            mUndoList->restoreChange(item->changeReason(), item->changeStartPos(),
                                 item->changeEndPos(),item->changeText(),
                                 item->changeSelMode(),item->changeNumber());
            break;
        case ChangeReason::DeleteChar:
        case ChangeReason::DeletePreviousChar:
        case ChangeReason::Delete:
            doDeleteText(item->changeStartPos(),item->changeEndPos(),item->changeSelMode());
            mUndoList->restoreChange(item->changeReason(), item->changeStartPos(),
                                 item->changeEndPos(),item->changeText(),
                                 item->changeSelMode(),item->changeNumber());
            setCaretPos(item->changeStartPos());
            break;
        case ChangeReason::ColumnDelete:
            doDeleteText(item->changeStartPos(),item->changeEndPos(),item->changeSelMode());
            // push the same item back to the undo list, keeping the
            // per-line left edges for a subsequent undo
            mUndoList->restoreChange(item);
            setCaretPos(item->changeStartPos());
            break;
        case ChangeReason::LineBreak: {
            CharPos caret = item->changeStartPos();
            mUndoList->restoreChange(item->changeReason(), item->changeStartPos(),
                                 item->changeEndPos(),item->changeText(),
                                 item->changeSelMode(),item->changeNumber());
            setCaretAndSelection(caret, caret, caret);
            doBreakLine();
            break;
        }
        case ChangeReason::DuplicateLine: {
            mUndoList->restoreChange(item->changeReason(), item->changeStartPos(),
                                 item->changeEndPos(),item->changeText(),
                                 item->changeSelMode(),item->changeNumber());
            setCaretPos(item->changeStartPos());
            doDuplicateCurrentLine();
            break;
        }
        default:
            mUndoList->restoreChange(item);
            break;
        }
    }
}

void QSynEdit::doZoomIn()
{
    QFont newFont = font();
    int size = newFont.pointSize();
    size++;
    newFont.setPointSize(size);
    setFont(newFont);
}

void QSynEdit::doZoomOut()
{
    QFont newFont = font();
    int size = newFont.pointSize();
    size--;
    if (size<2)
        size = 2;
    newFont.setPointSize(size);
    setFont(newFont);
}

QString QSynEdit::selText() const
{
    if (!hasSelContent()) {
        return "";
    } else {
        int firstLine = selBegin().line;
        int lastLine = selEnd().line;

        switch(mActiveSelectionMode) {
        case SelectionMode::Normal:{
            int charFrom = selBegin().ch;
            int charTo = selEnd().ch;
//            PCodeFoldingRange foldRange = foldStartAtLine(selEnd().line);
//            QString s = mDocument->getLine(lastLine);
//            if ((foldRange) && foldRange->collapsed && charTo>s.length()) {
//                s=s+mSyntaxer->foldString(s);
//                if (charTo>s.length()) {
//                    lastLine = foldRange->toLine;
//                    charTo = mDocument->getLine(lastLine).length();
//                }
//            }
            if (firstLine == lastLine)
                return  mDocument->getLine(firstLine).mid(charFrom, charTo - charFrom);
            else {
                QString result = mDocument->getLine(firstLine).mid(charFrom);
                result+= lineBreak();
                for (int i = firstLine + 1; i<=lastLine - 1; i++) {
                    result += mDocument->getLine(i);
                    result+=lineBreak();
                }
                const QString &lineText = mDocument->getLine(lastLine);
                result.append(lineText.constData(), charTo);
                return result;
            }
        }
        case SelectionMode::Column:
        {
            int xFrom, xTo;
            firstLine = selBegin().line;
            xFrom = charToGlyphLeft(selBegin().line, selBegin().ch);
            lastLine = selEnd().line;
            xTo = charToGlyphLeft(selEnd().line, selEnd().ch);
            if (xFrom > xTo)
              std::swap(xFrom, xTo);
            if (firstLine>lastLine)
              std::swap(firstLine,lastLine);
            QString result;
            for (int i = firstLine; i <= lastLine; i++) {
                int l = xposToGlyphStartChar(i,xFrom);
                int r = xposToGlyphStartChar(i,xTo);
                QString s = mDocument->getLine(i);
                result += s.mid(l,r-l);
                if (i<lastLine)
                    result+=lineBreak();
            }
            return result;
        }
        }
    }
    return "";
}

QStringList QSynEdit::selContent() const
{
    QStringList result;
    if (!hasSelContent()) {
        return result;
    } else {
        int firstLine = selBegin().line;
        int lastLine = selEnd().line;

        switch(mActiveSelectionMode) {
        case SelectionMode::Normal:{
            int charFrom = selBegin().ch;
            int charTo = selEnd().ch;
            if (firstLine == lastLine) {
                result.append(mDocument->getLine(firstLine).mid(charFrom, charTo - charFrom));
                return result;
            } else {
                result.append(mDocument->getLine(firstLine).mid(charFrom));
                for (int i = firstLine + 1; i<=lastLine - 1; i++) {
                    result += mDocument->getLine(i);
                }
                const QString &lineText = mDocument->getLine(lastLine);
                result.append(lineText.left(charTo));
                return result;
            }
        }
        case SelectionMode::Column:
        {
            int xFrom, xTo;
            firstLine = selBegin().line;
            xFrom = charToGlyphLeft(selBegin().line, selBegin().ch);
            lastLine = selEnd().line;
            xTo = charToGlyphLeft(selEnd().line, selEnd().ch);
            if (xFrom > xTo)
              std::swap(xFrom, xTo);
            if (firstLine>lastLine)
              std::swap(firstLine,lastLine);
            for (int i = firstLine; i <= lastLine; i++) {
                int l = xposToGlyphStartChar(i,xFrom);
                int r = xposToGlyphStartChar(i,xTo);
                QString s = mDocument->getLine(i);
                result.append(s.mid(l,r-l));
            }
            return result;
        }
        }
    }
    return result;
}

int QSynEdit::selCount() const
{
    if (!hasSelContent())
        return 0;
    if (mActiveSelectionMode == SelectionMode::Column)
        return selText().length();
    CharPos begin=selBegin();
    CharPos end = selEnd();
    if (begin.line == end.line)
        return (end.ch - begin.ch);
    int count = mDocument->getLine(begin.line).length()-begin.ch;
    int lineEndCount = lineBreak().length();
    count += lineEndCount;
    for (int i=begin.line+1;i<end.line;i++) {
        count += mDocument->getLine(i).length();
        count += lineEndCount;
    }
    count+= end.ch;
    return count;
}

QStringList QSynEdit::getContent(CharPos startPos, CharPos endPos, SelectionMode mode) const
{
    Q_ASSERT(validInDoc(startPos));
    Q_ASSERT(validInDoc(endPos));

    QStringList result;
    if (startPos==endPos) {
        return result;
    }
    if (startPos>endPos) {
        std::swap(startPos,endPos);
    }
    int firstLine = startPos.line;
    int lastLine = endPos.line;

    switch(mode) {
    case SelectionMode::Normal:{
        int chFrom = startPos.ch;
        int chTo = endPos.ch;
//        PCodeFoldingRange foldRange = foldStartAtLine(endPos.line);
//        QString s = mDocument->getLine(lastLine);
//        if ((foldRange) && foldRange->collapsed && chTo>s.length()) {
//            s=s+mSyntaxer->foldString(s);
//            if (chTo>s.length()) {
//                lastLine = foldRange->toLine;
//                chTo = s.length();
//            }
//        }
        if (firstLine == lastLine) {
            result.append(mDocument->getLine(firstLine).mid(chFrom, chTo - chFrom));
        } else {
            result.append(mDocument->getLine(firstLine).mid(chFrom));
            for (int i = firstLine + 1; i<=lastLine - 1; i++) {
                result.append(mDocument->getLine(i));
            }
            result.append(mDocument->getLine(lastLine).left(chTo));
        }
    }
        break;
    case SelectionMode::Column: {
        int xFrom, xTo;
        firstLine = selBegin().line;
        xFrom = charToGlyphLeft(selBegin().line, selBegin().ch);
        lastLine = selEnd().line;
        xTo = charToGlyphLeft(selEnd().line, selEnd().ch);
        if (xFrom > xTo)
          std::swap(xFrom, xTo);
        if (firstLine>lastLine)
          std::swap(firstLine,lastLine);
        for (int i = firstLine; i <= lastLine; i++) {
          int l = xposToGlyphStartChar(i,xFrom);
          int r = xposToGlyphStartChar(i,xTo);
          QString s = mDocument->getLine(i);
          result.append(s.mid(l,r-l));
        }
    }
        break;
    }
    return result;
}

QString QSynEdit::lineBreak() const
{
    return mDocument->lineBreak();
}

NewlineType QSynEdit::getNewlineType() const
{
    return mDocument->getNewlineType();
}

void QSynEdit::setNewlineType(NewlineType type)
{
    if (mDocument->getNewlineType() == type)
        return;
    mDocument->setNewlineType(type);
    emit newlineTypeChanged();
}

IndentStyleType QSynEdit::indentType() const
{
    return mDocument->getIndentType();
}

int QSynEdit::indentWidth() const
{
    return mDocument->getIndentWidth();
}

void QSynEdit::setIndentStyle(IndentStyleType type, int width)
{
    mDocument->setIndentStyle(type, width);
}

int QSynEdit::indentStepWidth() const
{
    return indentType() == IndentStyleType::Spaces ? indentWidth() : tabSize();
}

bool QSynEdit::useCodeFolding() const
{
    return mUseCodeFolding && mSyntaxer->supportFolding();
}

void QSynEdit::setUseCodeFolding(bool value)
{
    if (mUseCodeFolding!=value) {
        mUseCodeFolding = value;
        // toggling folding off must unhide everything in the row index
        syncFoldVisibility();
    }
}

CodeFoldingOptions &QSynEdit::codeFolding()
{
    return mCodeFolding;
}

void QSynEdit::saveToFile(QFile &file, const QByteArray &encoding, QByteArray &realEncoding) const
{
    mDocument->saveToFile(file,encoding,realEncoding);
}

QString QSynEdit::displayLineText()
{
    return getDisplayStringAtLine(mCaretLine);
}

QString QSynEdit::lineText() const
{
    return mDocument->getLine(mCaretLine);
}

QString QSynEdit::lineText(int line) const
{
    return mDocument->getLine(line);
}

size_t QSynEdit::lineSeq(int line) const
{
    return mDocument->getLineSeq(line);
}

PSyntaxState QSynEdit::lineSyntaxState(int line) const
{
    return mDocument->getSyntaxState(line);
}

PConstSyntaxer QSynEdit::syntaxer() const
{
    return mSyntaxer;
}

void QSynEdit::setSyntaxer(const PSyntaxer &syntaxer)
{
    Q_ASSERT(syntaxer!=nullptr);
    PSyntaxer oldSyntaxer = mSyntaxer;
    mSyntaxer = syntaxer;
    if (oldSyntaxer ->language() != syntaxer->language()) {
        recalcCharExtent();
        // the document keeps its own bare instance as the single writer of
        // the shared syntax states; it reparses and notifies the other views
        mDocument->setSyntaxer(syntaxer->createInstance());
    }
    invalidateAllLineMetrics();
    invalidate();
}

void QSynEdit::onDocumentIndentStyleChanged()
{
    viewport()->update();
    emit indentStyleChanged();
}

void QSynEdit::onDocumentSyntaxerChanged()
{
    if (mSyntaxer->language() != mDocument->syntaxerLanguage()) {
        // the language was changed by another view sharing this document:
        // adopt it with a default-configured instance; reapplying the color
        // scheme is the application side's business
        mSyntaxer = mDocument->createSyntaxerInstance();
        recalcCharExtent();
        invalidateAllLineMetrics();
    }
    rescanCodeBlocks();
    invalidate();
}

PDocument QSynEdit::document() const
{
    return mDocument;
}

void QSynEdit::setDocument(const PDocument &document)
{
    Q_ASSERT(document);
    if (!document || mDocument == document)
        return;
    disconnect(mDocument.get(), nullptr, this, nullptr);
    disconnect(mUndoList.get(), nullptr, this, nullptr);
    mDocument = document;
    // the row index mirrors the new document's structure; the fold
    // visibility is synced by the rescan below
    mRowIndex.reset(document->count());
    // the undo/redo stacks are owned by the document; the view re-points
    // its aliases and inherits the shared history as-is
    mUndoList = mDocument->undoList();
    mRedoList = mDocument->redoList();
    connect(mDocument.get(), &Document::changed, this, &QSynEdit::onLinesChanged);
    connect(mDocument.get(), &Document::changing, this, &QSynEdit::onLinesChanging);
    connect(mDocument.get(), &Document::contentChanged, this, &QSynEdit::onDocumentContentChanged);
    connect(mDocument.get(), &Document::undoRedoStateChanged,
            this, &QSynEdit::updateModifiedStatusForUndoRedo);
    connect(mDocument.get(), &Document::modifiedChanged,
            this, &QSynEdit::onDocumentModifiedChanged);
    connect(mDocument.get(), &Document::syntaxerChanged,
            this, &QSynEdit::onDocumentSyntaxerChanged);
    connect(mDocument.get(), &Document::linesReparsed,
            this, &QSynEdit::onDocumentLinesReparsed);
    connect(mDocument.get(), &Document::indentStyleChanged,
            this, &QSynEdit::onDocumentIndentStyleChanged);
    connect(mUndoList.get(), &UndoList::addedUndo, this, &QSynEdit::onUndoAdded);
    // reset per-view state; the caret/scroll reset must not be recorded
    // into the shared undo stacks
    bool oldUndoing = mUndoing;
    mUndoing = true;
    mTopPos = 0;
    mTopLine = 0;
    mTopSegment = 0;
    mLeftPos = 0;
    setCaretPos(fileBegin());
    mCodeBlocks.clear();
    mUndoing = oldUndoing;
    // the language is a document-level property: adopt the shared document's
    // syntaxer (with default attributes; the color scheme is view-side and
    // reapplied by the application)
    if (mSyntaxer->language() != mDocument->syntaxerLanguage()) {
        mSyntaxer = mDocument->createSyntaxerInstance();
        recalcCharExtent();
    }
    mPendingReparseInvalidateStart = -1;
    mPendingReparseInvalidateEnd = -1;
    invalidateAllLineMetrics();
    // the document's modified flag is authoritative: attaching a view must
    // not recompute it from the undo stacks (a document can be modified
    // with an empty history, e.g. right after setContent)
    setStatusChanged(StatusChange::ModifyChanged);
    // no reparse here: the shared document keeps its own states consistent;
    // the view only rebuilds its fold ranges from them
    rescanCodeBlocks();
    onGutterChanged();
    updateVScrollbar();
    invalidate();
}

bool QSynEdit::isSpaceChar(const QChar &ch) const
{
    return mSyntaxer->isSpaceChar(ch);
}

void QSynEdit::startParseLine(Syntaxer *syntaxer, int lineIndex) const
{
    Q_ASSERT(validLine(lineIndex));
    if (lineIndex == 0) {
        syntaxer->resetState();
    } else {
        syntaxer->setState(mDocument->getSyntaxState(lineIndex-1));
    }
    syntaxer->setLine(lineIndex, mDocument->getLine(lineIndex), mDocument->getLineSeq(lineIndex));
}

void QSynEdit::startParseLine(Syntaxer *syntaxer, int lineIndex, const QString lineText) const
{
    Q_ASSERT(validLine(lineIndex));
    if (lineIndex == 0) {
        syntaxer->resetState();
    } else {
        syntaxer->setState(mDocument->getSyntaxState(lineIndex-1));
    }
    syntaxer->setLine(lineIndex, lineText, mDocument->getLineSeq(lineIndex));
}


void QSynEdit::moveCaretHorz(int deltaX, bool isSelection)
{
    CharPos dstPos = caretPos();
    QString s = lineText();
    int lineLen = s.length();
    if (!isSelection && selAvail() && (deltaX!=0)) {
        if (deltaX<0)
            dstPos = selBegin();
        else
            dstPos = selEnd();
    } else {
        if (mOptions.testFlag(EditorOption::AltSetsColumnMode)) {
            if (qApp->keyboardModifiers().testFlag(Qt::AltModifier) && !mReadOnly) {
                setActiveSelectionMode(SelectionMode::Column);
            } else
                setActiveSelectionMode(SelectionMode::Normal);
        }

        // only moving or selecting one char can change the line
        //bool changeY = !mOptions.testFlag(SynEditorOption::eoScrollPastEol);
        bool changeY=true;
        int glyphIndex = mDocument->charToGlyphIndex(dstPos.line,dstPos.ch);
        int displayLineLen = getDisplayStringAtLine(dstPos.line).length();
        PCodeBlock block = foldStartAtLine(dstPos.line);
        bool hasVirtualEnd = foldHasHiddenLines(block) && !foldEndLineVisible(block);
        if (deltaX == 1 && dstPos.ch == lineLen && hasVirtualEnd) {
            dstPos.ch = displayLineLen;
        } else if (deltaX == -1 && dstPos.ch == displayLineLen && hasVirtualEnd) {
            dstPos.ch = lineLen;
        } else if (changeY && (deltaX == -1) && (glyphIndex==0) && (dstPos.line > 0)) {
            // end of previous line
            if (mActiveSelectionMode==SelectionMode::Column) {
                return;
            }
            int line = mRowIndex.prevVisibleLine(dstPos.line);
            if (line>=0 && line!=dstPos.line) {
                dstPos.line = line;
                PCodeBlock previousBlock = foldStartAtLine(line);
                if (foldHasHiddenLines(previousBlock)
                        && !foldEndLineVisible(previousBlock))
                    dstPos.ch = getDisplayStringAtLine(line).length();
                else
                    dstPos.ch = mDocument->getLine(line).length();
            }
        } else if (changeY && (deltaX == 1) && (glyphIndex >= mDocument->glyphCount(dstPos.line)) && (dstPos.line < mDocument->count()-1)) {
            // start of next line
            if (mActiveSelectionMode==SelectionMode::Column) {
                return;
            }
            int line = mRowIndex.nextVisibleLine(dstPos.line);
            if (line>=0) {
                dstPos.line = line;
                dstPos.ch = 0;
            }
        } else {
            dstPos.ch = std::max(0, mDocument->glyphStartChar(dstPos.line, glyphIndex + deltaX));
            // don't go past last char when ScrollPastEol option not set
            if ((deltaX > 0) && changeY)
              dstPos.ch = std::min(dstPos.ch, lineLen);
        }
    }
    // set caret and block begin / end
    beginInternalChanges();
    //ensureCaretVisible();
    moveCaretAndSelection(caretPos(), dstPos, isSelection);
    endInternalChanges();
}

void QSynEdit::moveCaretVert(int deltaY, bool isSelection)
{
    VisualPos originCoord = displayXY();
    // when collapsing a selection, the vertical move starts from its edge
    CharPos startPos = caretPos();
    if (!isSelection && selAvail())
        startPos = (deltaY<0) ? selBegin() : selEnd();

    // walk segment by segment from the start position: exact at any sweep
    // state (each crossed line's layout is computed on demand) and
    // independent of the global row mapping
    int line = startPos.line;
    int segment, x;
    charToSegmentCoord(line, startPos.ch, segment, x);
    int steps = 0;
    while (steps < deltaY && advanceLineSegment(line, segment))
        steps++;
    while (steps > deltaY && retreatLineSegment(line, segment))
        steps--;

    if (mOptions.testFlag(EditorOption::AltSetsColumnMode)) {
        if (qApp->keyboardModifiers().testFlag(Qt::AltModifier) && !mReadOnly)
            setActiveSelectionMode(SelectionMode::Column);
        else
            setActiveSelectionMode(SelectionMode::Normal);
    }

    CharPos dstPos;
    if (steps == 0 && isSelection && deltaY != 0) {
        // at the document boundary with an active selection: select to the
        // file begin/end (legacy behavior)
        if (deltaY < 0)
            dstPos = fileBegin();
        else
            dstPos = fileEnd();
    } else {
        if (steps != 0 && mOptions.testFlag(EditorOption::KeepCaretX))
            x = mLastCaretX;
        dstPos = CharPos{segmentCoordToChar(line, segment, x), line};
    }

    if (mActiveSelectionMode==SelectionMode::Column) {
        int w=lineWidth(dstPos.line);
        if (w+1<originCoord.x)
            return;
    }

    int saveLastCaretX = mLastCaretX;

    // set caret and block begin / end
    beginInternalChanges();
    //ensureCaretVisible();
    moveCaretAndSelection(caretPos(), dstPos, isSelection);
    endInternalChanges();

    // Restore mLastCaretX after moving caret, since
    // updateLastCaretX, called by internalSetCaretPos, changes it. This is the
    // one case where we don't want that.
    mLastCaretX = saveLastCaretX;
}

void QSynEdit::moveCaretAndSelection(const CharPos &before, const CharPos &after, bool isSelection, bool ensureCaretVisible)
{
    beginInternalChanges();
    if (isSelection) {
        if (!selAvail())
          internalSetSelBegin(before);
        internalSetSelEnd(after);
    } else
        internalSetSelBegin(after);
    internalSetCaretPos(after,ensureCaretVisible);
    endInternalChanges();
}

void QSynEdit::moveCaretToLineStart(bool isSelection)
{
    int newX;
    if (mOptions.testFlag(EditorOption::WordWrap)) {
        // home goes to the wrap segment's start
        int segment = wrapSegmentOfChar(mCaretLine, mCaretCh);
        int segStart = wrapLayout(mCaretLine).segmentStartChars[segment];
        if (mOptions.testFlag(EditorOption::EnhanceHomeKey)) {
            QString s = mDocument->getLine(mCaretLine);
            int first_nonblank = segStart;
            int maxX = wrapSegmentEndChar(mCaretLine, segment);
            while ((first_nonblank < maxX) && (s[first_nonblank] == ' ' || s[first_nonblank] == '\t')) {
                first_nonblank++;
            }
            newX = mCaretCh;
            if ((newX > first_nonblank) || (newX == segStart))
                newX = first_nonblank;
            else
                newX = segStart;
        } else
            newX = segStart;
    } else
    // home key enhancement
    if (mOptions.testFlag(EditorOption::EnhanceHomeKey)) {
        QString s = mDocument->getLine(mCaretLine);

        int first_nonblank = 0;
        int maxX = s.length();
        while ((first_nonblank < maxX) && (s[first_nonblank] == ' ' || s[first_nonblank] == '\t')) {
            first_nonblank++;
        }
        newX = mCaretCh;

        if ((newX > first_nonblank)
                || (newX == 0))
            newX = first_nonblank;
        else
            newX = 0;
    } else
        newX = 0;
    moveCaretAndSelection(caretPos(), CharPos{newX, mCaretLine}, isSelection);
}

void QSynEdit::moveCaretToLineEnd(bool isSelection, bool ensureCaretVisible)
{
    int newX;
    if (mOptions.testFlag(EditorOption::WordWrap)) {
        // end goes to the wrap segment's end
        int segment = wrapSegmentOfChar(mCaretLine, mCaretCh);
        int segEnd = wrapSegmentEndChar(mCaretLine, segment);
        if (mOptions.testFlag(EditorOption::EnhanceEndKey)) {
            QString text = lineText();
            int lastNonBlank = segEnd-1;
            int minX = wrapLayout(mCaretLine).segmentStartChars[segment];
            while ((lastNonBlank >= minX) && (text[lastNonBlank] == ' ' || text[lastNonBlank] =='\t'))
                lastNonBlank--;
            newX = mCaretCh;
            if ((newX <= lastNonBlank) || (newX == segEnd))
                newX = lastNonBlank+1;
            else
                newX = segEnd;
        } else
            newX = segEnd;
    } else
    if (mOptions.testFlag(EditorOption::EnhanceEndKey)) {
        QString text = lineText();
        int lastNonBlank = text.length()-1;
        int minX = 0;
        while ((lastNonBlank >= minX) && (text[lastNonBlank] == ' ' || text[lastNonBlank] =='\t'))
            lastNonBlank--;
        newX = mCaretCh;
        if ((newX <= lastNonBlank) || (newX == text.length()))
            newX = lastNonBlank+1;
        else
            newX = text.length();
    } else
        newX = lineText().length();
    moveCaretAndSelection(caretPos(), CharPos{newX, mCaretLine}, isSelection, ensureCaretVisible);
}

void QSynEdit::doGotoBlockStart(bool isSelection)
{
    //todo: handle block other than {}
    CharPos blockStart;
    CharPos currentPos = caretPos();
    if (currentPos.ch>0) {
        CharPos prevPos{currentPos.ch-1,currentPos.line};
        if (charAt(prevPos)=='{')
            currentPos = prevPos;
    }
    if (getContainingBlockStart(currentPos, blockStart)) {
        blockStart.ch++;
        if (!isSelection)
            setCaretPos(blockStart);
        else {
            setActiveSelectionMode(SelectionMode::Normal);
            setCaretAndSelection(blockStart, blockStart, caretPos());
        }
    }
}

void QSynEdit::doGotoBlockEnd(bool isSelection)
{
    //todo: handle block other than {}
    CharPos blockEnd;
    CharPos currentPos = caretPos();
    if (charAt(currentPos)=='}')
        currentPos.ch++;
    if (getContainingBlockEnd(currentPos, blockEnd)) {
        if (!isSelection)
            setCaretPos(blockEnd);
        else {
            setActiveSelectionMode(SelectionMode::Normal);
            setCaretAndSelection(blockEnd, blockEnd, caretPos());
        }
    }
}

void QSynEdit::doGotoEditorStart(bool isSelection)
{
    CharPos newPos{fileBegin()};
    if (!isSelection)
        setCaretPos(newPos);
    else {
        setActiveSelectionMode(SelectionMode::Normal);
        setCaretAndSelection(newPos, newPos, caretPos());
    }
}

void QSynEdit::doGotoEditorEnd(bool isSelection)
{
    CharPos newPos{fileEnd()};
    if (!isSelection)
        setCaretPos(newPos);
    else {
        setActiveSelectionMode(SelectionMode::Normal);
        setCaretAndSelection(newPos, newPos, caretPos());
    }
}

void QSynEdit::doDeleteSelection()
{
    if (readOnly())
        return;
    CharPos startPos=selBegin();
    CharPos endPos=selEnd();
    doDeleteText(startPos,endPos,mActiveSelectionMode);
}

void QSynEdit::doSetSelTextPrimitive(const QStringList &text)
{
    if (readOnly())
        return;
    SelectionMode mode = mActiveSelectionMode;
    beginInternalChanges();
    bool groupUndo=false;
    CharPos startPos = selBegin();
    CharPos endPos = selEnd();
    bool selChanged = false;
    if (hasSelContent()) {
        if (!mUndoing && !text.isEmpty()) {
            beginEditing();
            groupUndo=true;
        }
        // compute the band's display x before the deletion: afterwards the
        // recorded positions may point past the shortened lines. The left
        // edge is preserved by the deletion, so re-mapping it later is safe.
        int xBegin = 0;
        int xEnd = 0;
        if (mode == SelectionMode::Column) {
            xBegin = charToGlyphLeft(startPos.line,startPos.ch);
            xEnd = charToGlyphLeft(endPos.line,endPos.ch);
        }
        doDeleteText(startPos,endPos,activeSelectionMode());
        if (mode == SelectionMode::Column) {
            CharPos caretTarget;
            if (xBegin<xEnd)
                caretTarget = startPos;
            else
                caretTarget = endPos;
            int x = charToGlyphLeft(caretTarget.line, caretTarget.ch);
            internalSetCaretPos(caretTarget);
            startPos.ch = xposToGlyphStartChar(startPos.line, x);
            endPos.ch = xposToGlyphStartChar(endPos.line, x);
            internalSetSelBegin(startPos);
            internalSetSelEnd(endPos);
        } else
            setCaretPos(startPos);
        selChanged = true;
    }
    if (!text.isEmpty()) {
        doInsertText(caretPos(),text,mode,mSelectionBegin.line,mSelectionEnd.line);
    }
    if (groupUndo) {
        endEditing();
    }
    if (selChanged)
        setStatusChanged(StatusChange::Selection);
    endInternalChanges();
}

void QSynEdit::doSetSelText(const QString &value)
{
    bool blockBeginned = false;
    auto action = finally([this, &blockBeginned]{
        if (blockBeginned)
            endEditing();
    });
    if (hasSelContent()) {
      beginEditing();
      blockBeginned = true;
    }
    CharPos startOfBlock = selBegin();
    CharPos endOfBlock = selEnd();
    mSelectionBegin = startOfBlock;
    mSelectionEnd = endOfBlock;
    doSetSelTextPrimitive(splitStrings(value));
}

static CharPos positionAfterReplacement(
        CharPos pos, const DocumentMatch &match, const QStringList &replacementLines)
{
    CharPos matchEnd{match.start.ch + match.length, match.start.line};
    if (pos < match.start)
        return pos;
    int addedLines = replacementLines.size() - 1;
    if (pos.line == match.start.line && pos.ch <= matchEnd.ch) {
        if (replacementLines.size() == 1)
            return CharPos{match.start.ch + (int)replacementLines.constFirst().size(),
                           match.start.line};
        return CharPos{(int)replacementLines.constLast().size(),
                       match.start.line + addedLines};
    }
    if (pos.line == matchEnd.line) {
        if (replacementLines.size() == 1) {
            pos.ch += replacementLines.constFirst().size() - match.length;
        } else {
            pos.ch = replacementLines.constLast().size() + pos.ch - matchEnd.ch;
            pos.line += addedLines;
        }
    } else if (pos.line > matchEnd.line) {
        pos.line += addedLines;
    }
    return pos;
}

std::optional<ReplacementResult> QSynEdit::replaceMatch(
        const DocumentMatch &match, const QString &replacement)
{
    CharPos end{match.start.ch + match.length, match.start.line};
    if (mReadOnly || match.documentVersion != mDocument->contentVersion()
            || !validInDoc(match.start) || !validInDoc(end))
        return std::nullopt;

    internalSetSelBegin(match.start);
    internalSetSelEnd(end);
    bool caretAtStart = caretPos() == match.start;
    internalSetCaretPos(caretAtStart ? match.start : end);
    bool oldAutoIndent = mOptions.testFlag(EditorOption::AutoIndent);
    mOptions.setFlag(EditorOption::AutoIndent, false);
    auto restoreOption = finally([this, oldAutoIndent] {
        mOptions.setFlag(EditorOption::AutoIndent, oldAutoIndent);
    });
    doSetSelText(replacement);
    if (caretAtStart)
        setCaretPos(match.start);
    return ReplacementResult{caretPos(), selBegin(), selEnd(), fileEnd()};
}

int QSynEdit::replaceAll(DocumentSearchSession &session, const QString &replacement)
{
    if (mReadOnly || session.document() != mDocument)
        return 0;
    QVector<QPair<DocumentMatch, QString>> replacements;
    CharPos from = session.scope().begin;
    while (true) {
        auto match = session.findNext(from, SearchDirection::Forward, WrapMode::Never);
        if (!match)
            break;
        replacements.append(qMakePair(*match, session.replacementText(*match, replacement)));
        from = match->start;
        from.ch += match->length;
        if (match->length == 0)
            from.ch++;
    }
    if (replacements.isEmpty())
        return 0;

    beginInternalChanges();
    beginEditing();
    auto finish = finally([this] {
        endInternalChanges();
        endEditing();
    });
    for (int i = replacements.size() - 1; i >= 0; --i) {
        DocumentMatch match = replacements.at(i).first;
        match.documentVersion = mDocument->contentVersion();
        replaceMatch(match, replacements.at(i).second);
    }
    return replacements.size();
}

int QSynEdit::searchReplace(const QString &searchText, const QString &replaceWith,
                            const CharPos &scopeBegin,
                            const CharPos &scopeEnd,
                            CharPos& newScopeEnd,
                            SearchOptions options, Searcher *searchEngine,
                            SearchMatchedProc matchedCallback,
                            SearchConfirmAroundProc confirmAroundCallback)
{
    if (!searchEngine || searchText.isEmpty())
        return 0;
    Q_ASSERT(scopeBegin <= scopeEnd);
    Q_ASSERT(validInDoc(scopeBegin));
    Q_ASSERT(validInDoc(scopeEnd));

    bool backwards = options.testFlag(ssoBackwards);
    SearchDirection direction = backwards
            ? SearchDirection::Backward : SearchDirection::Forward;
    bool searchInWholeDoc = scopeBegin == fileBegin() && scopeEnd == fileEnd();
    bool fromCaret = options.testFlag(ssoFromCaret) && searchInWholeDoc;
    bool wrapped = false;
    CharPos posBegin = scopeBegin;
    CharPos posEnd = scopeEnd;
    newScopeEnd = scopeEnd;
    if (fromCaret) {
        if (selBegin() == caretPos() || selEnd() == caretPos()) {
            if (options.testFlag(ssoIncludeCurrentSelection)) {
                if (backwards)
                    posEnd = std::max(selBegin(), selEnd());
                else
                    posBegin = std::min(selBegin(), selEnd());
            } else {
                if (backwards)
                    posEnd = std::min(selBegin(), selEnd());
                else
                    posBegin = std::max(selBegin(), selEnd());
            }
        } else {
            if (backwards)
                posEnd = caretPos();
            else
                posBegin = caretPos();
        }
    }

    CharPos from = backwards ? posEnd : posBegin;
    CharPos origCurrent = from;
    SearchQuery query{searchText, dynamic_cast<RegexSearcher *>(searchEngine) != nullptr,
                      options.testFlag(ssoMatchCase), options.testFlag(ssoWholeWord)};
    DocumentSearchSession session(mDocument, query, {posBegin, posEnd});
    int result = 0;
    bool batchReplace = false;
    auto finishBatch = finally([this, &batchReplace] {
        if (batchReplace) {
            endInternalChanges();
            endEditing();
        }
    });
    SearchAction searchAction = SearchAction::Exit;

    while (true) {
        auto match = session.findNext(from, direction, WrapMode::Never);
        if (!match) {
            if (!fromCaret || wrapped || !options.testFlag(ssoWrapAround))
                break;
            if (confirmAroundCallback && !confirmAroundCallback())
                break;
            wrapped = true;
            if (backwards) {
                session.setScope({origCurrent, scopeEnd});
                from = scopeEnd;
            } else {
                session.setScope({scopeBegin, origCurrent});
                from = scopeBegin;
            }
            continue;
        }

        result++;
        CharPos matchEnd{match->start.ch + match->length, match->start.line};
        internalSetSelBegin(match->start);
        internalSetSelEnd(matchEnd);
        internalSetCaretPos(backwards ? match->start : matchEnd);
        QString replaceText = session.replacementText(*match, replaceWith);
        if (searchAction == SearchAction::ReplaceAndExit) {
            searchAction = SearchAction::Exit;
        } else if (searchAction != SearchAction::ReplaceAll
                   && matchedCallback && !batchReplace) {
            searchAction = matchedCallback(selText(), replaceText,
                                           match->start, match->length);
        }
        if (searchAction == SearchAction::Exit)
            return result;

        bool replace = searchAction == SearchAction::Replace
                || searchAction == SearchAction::ReplaceAndExit
                || searchAction == SearchAction::ReplaceAll;
        if (replace) {
            if (!batchReplace && searchAction == SearchAction::ReplaceAll) {
                beginInternalChanges();
                beginEditing();
                batchReplace = true;
            }
            std::optional<ReplacementResult> replacementResult = replaceMatch(*match, replaceText);
            if (replacementResult) {
                QStringList replacementLines = splitStrings(replaceText);
                newScopeEnd = positionAfterReplacement(newScopeEnd, *match, replacementLines);
                SearchRange range = session.scope();
                range.end = positionAfterReplacement(range.end, *match, replacementLines);
                session.setScope(range);
                if (fromCaret && !wrapped)
                    origCurrent = positionAfterReplacement(origCurrent, *match, replacementLines);
                from = replacementResult->caret;
            } else {
                from = backwards ? match->start : matchEnd;
            }
        } else {
            from = backwards ? match->start : matchEnd;
        }

        if (match->length == 0) {
            if (backwards)
                from.ch = match->start.ch - 1;
            else
                from.ch++;
        }
    }
    return result;
}

void QSynEdit::properSetLine(int line, const QString &lineText, bool parseToEnd)
{
    mDocument->putLine(line, lineText, parseToEnd);
}

void QSynEdit::properInsertLine(int line, const QString &lineText, bool parseToEnd)
{
    mDocument->insertLine(line, lineText, parseToEnd);
}

void QSynEdit::properDeleteLines(int line, int count, bool parseToEnd)
{
    if (count<=0)
        return;
    mDocument->deleteLines(line, count, parseToEnd);
}

void QSynEdit::properInsertLines(int line, int count, bool parseToEnd)
{
    if (count<=0)
        return;
    mDocument->insertLines(line, count, parseToEnd);
}

void QSynEdit::properMoveLine(int from, int to, bool parseToEnd)
{
    if (from==to)
        return;
    mDocument->moveLine(from, to, parseToEnd);
}

void QSynEdit::doDeleteText(CharPos startPos, CharPos endPos, SelectionMode mode)
{
    startPos = documentPositionForFoldCaret(startPos);
    endPos = documentPositionForFoldCaret(endPos);
    Q_ASSERT(validInDoc(startPos));
    Q_ASSERT(validInDoc(endPos));
    Q_ASSERT(endPos >= startPos);
    if (mReadOnly || mDocument->empty())
        return;
    if (startPos == endPos)
        return;
//    if (mode == SelectionMode::Normal) {
//        PCodeFoldingRange foldRange = foldStartAtLine(endPos.line);
//        QString s = mDocument->getLine(endPos.line);
//        if ((foldRange) && foldRange->collapsed && endPos.ch>=s.length()) {
//            QString newS=s+mSyntaxer->foldString(s);
//            if ((startPos.ch<s.length() || startPos.line<endPos.line)
//                    && endPos.ch>=newS.length() ) {
//                //selection has whole block
//                endPos.line = foldRange->toLine;
//                endPos.ch = mDocument->getLine(endPos.line).length();
//            } else {
//                return;
//            }
//        }
//    }
    QStringList deleted=getContent(startPos,endPos,mode);
    QList<int> perLineLeftChars;
    beginEditing();
    switch(mode) {
    case SelectionMode::Normal:
        if (mDocument->count() > 0) {
            // Create a string that contains everything on the first line up
            // to the selection mark, and everything on the last line after
            // the selection mark.
            QString startLineLeft = mDocument->getLine(startPos.line).left(startPos.ch);
            QString newString = startLineLeft + mDocument->getLine(endPos.line).mid(endPos.ch);
            // Delete all lines in the selection range.
            if (startLineLeft.trimmed().isEmpty()) {
                properDeleteLines(startPos.line, endPos.line - startPos.line, false);
            } else {
                properDeleteLines(startPos.line+1, endPos.line - startPos.line, false);
            }
            properSetLine(startPos.line,newString,true);
            setCaretPos(startPos);
        }
        break;
    case SelectionMode::Column:
    {
        int firstLine = startPos.line;
        int xFrom = charToGlyphLeft(startPos.line, startPos.ch);
        int lastLine = endPos.line;
        int xTo = charToGlyphLeft(endPos.line, endPos.ch);
        if (xFrom > xTo)
            std::swap(xFrom, xTo);
        if (firstLine > lastLine)
            std::swap(firstLine,lastLine);
        for (int i = firstLine; i <= lastLine; i++) {
            int l = xposToGlyphStartChar(i,xFrom);
            int r = xposToGlyphStartChar(i,xTo);
            QString s = mDocument->getLine(i);
            perLineLeftChars.append(l);
            s.remove(l,r-l);
            properSetLine(i,s, i==lastLine);
        }
        // Lines never get deleted completely, so keep caret at end.
        CharPos newStartPos = startPos;
        CharPos newEndPos = endPos;
        newStartPos.line = firstLine;
        newStartPos.ch = xposToGlyphStartChar(newStartPos.line,xFrom);
        newEndPos.line = lastLine;
        newEndPos.ch = xposToGlyphStartChar(newEndPos.line, xFrom);
        // keep the column mode: deletion leaves a zero-width column
        // selection (i.e. a column cursor)
        beginInternalChanges();
        internalSetCaretPos(newStartPos);
        internalSetSelBegin(newStartPos);
        internalSetSelEnd(newEndPos);
        endInternalChanges();
        // Column deletion never removes a line entirely, so no mark
        // updating is needed here.
        break;
    }
    }
    if (mode == SelectionMode::Column) {
        // the per-line left edges are lost as soon as the glyphs are
        // gone (they can not be derived from the band afterwards), so
        // record them in a dedicated undo item
        if (!mUndoing)
            mUndoList->addColumnDeleteChange(startPos, endPos, deleted,
                                             perLineLeftChars);
    } else {
        addChangeToUndo(ChangeReason::Delete,
                startPos,
                endPos,
                deleted,
                mode);
    }
    endEditing();
}

void QSynEdit::doInsertText(const CharPos& pos,
                           const QStringList& text,
                           SelectionMode mode, int startLine, int endLine) {
    if (text.isEmpty())
        return;
    if (startLine>endLine)
        std::swap(startLine,endLine);
//    if (mode == SelectionMode::Normal) {
//        PCodeFoldingRange foldRange = foldStartAtLine(pos.line);
//        QString s = mDocument->getLine(pos.line);
//        if ((foldRange) && foldRange->collapsed && pos.ch>s.length()+1)
//            return;
//    }
    CharPos newPos;
    switch(mode){
    case SelectionMode::Normal:
        doInsertTextByNormalMode(pos,text);
        break;
    case SelectionMode::Column:{
        CharPos blockBegin=selBegin();
        CharPos blockEnd=selEnd();
        QList<int> insertPositions;
        doInsertTextByColumnMode(pos, text, startLine, endLine,
                                 mUndoing?nullptr:&insertPositions);
        if (!text.isEmpty() && !mUndoing) {
            // a column cursor after the pasted text only exists if every
            // pasted line has the same display width (design doc 8.5)
            int pastedWidth = -1;
            bool equalWidth = true;
            for (int k = 0; k <= endLine-startLine; k++) {
                const QString &s = text[std::min(k,(int)text.length()-1)];
                int w = stringWidth(s,0);
                if (pastedWidth<0)
                    pastedWidth = w;
                else if (w!=pastedWidth) {
                    equalWidth = false;
                    break;
                }
            }
            auto endCharOf = [&](int line) {
                int idx = line-startLine;
                const QString &s = text[std::min(idx,(int)text.length()-1)];
                return insertPositions[idx] + (int)s.length();
            };
            if (equalWidth) {
                // keep the column mode: the column cursor sits right
                // after the pasted text
                CharPos newBegin{endCharOf(blockBegin.line), blockBegin.line};
                CharPos newEnd{endCharOf(blockEnd.line), blockEnd.line};
                beginInternalChanges();
                internalSetCaretPos(newBegin);
                internalSetSelBegin(newBegin);
                internalSetSelEnd(newEnd);
                endInternalChanges();
            } else {
                // no aligned column cursor exists; leave column mode with
                // a normal caret after the pasted text on the caret's line
                CharPos newCaret{endCharOf(blockBegin.line), blockBegin.line};
                setActiveSelectionMode(SelectionMode::Normal);
                setCaretPos(newCaret);
            }
        }
    }
        break;
    }

}

void QSynEdit::doInsertTextByNormalMode(CharPos pos, const QStringList& text)
{
    pos = documentPositionForFoldCaret(pos);
    Q_ASSERT(validInDoc(pos));
    QString leftSide;
    QString rightSide;
    QString str;
    CharPos newPos;
    bool changeScroll;
    beginEditing();
    QString lineText = mDocument->getLine(pos.line);
    leftSide = lineText.left(pos.ch);
    rightSide = lineText.mid(pos.ch);
    int currentLine=pos.line;
    IndentCalcCache indentCache;
    // step1: insert the first line of text into current line
    if (text.length()>1) {
        mDocument->lock();
        auto unlockDoc = finally([this]() { mDocument->unlock(); });
        if (!mUndoing) {
            QString s = text[0];
            if (leftSide.trimmed().isEmpty() && shouldRecalcIndent(currentLine)) {
                s=s.trimmed();
                addChangeToUndo(ChangeReason::Delete,
                                {0,pos.line},
                                {pos.ch,pos.line},
                                QStringList({leftSide}),
                                SelectionMode::Normal
                                );
                leftSide = genSpaces(calcIndentSpaces(currentLine,s,true,&indentCache));
                pos.ch = leftSide.length();
                addChangeToUndo(ChangeReason::Insert,
                                {0,pos.line},
                                {pos.ch,pos.line},
                                QStringList({}),
                                SelectionMode::Normal
                                );
            }
            str = leftSide + s;
        } else
            str = leftSide + text[0];
        if (leftSide.trimmed().isEmpty()) {
            mDocument->insertLinesDeferred(currentLine, text.length()-1);
        } else {
            mDocument->insertLinesDeferred(currentLine+1, text.length()-1);
        }
        properSetLine(currentLine, str, false);
        // step2: insert remaining lines of text
        for (int i=1;i<text.length();i++) {
            currentLine=pos.line+i;
            if (text[i].isEmpty()) {
                if (i==text.length()-1) {
                    str = rightSide;
                } else {
                    str = "";
                }
            } else {
                str = text[i];
                if (i==text.length()-1)
                    str += rightSide;
            }
            bool recalcIndent = !mUndoing
                    && mSyntaxer->language()==ProgrammingLanguage::CPP
                    && shouldRecalcIndent(currentLine);
            QString indent;
            if (recalcIndent) {
                indent = genSpaces(calcIndentSpaces(currentLine,str,true,&indentCache));
                if (i==text.length()-1)
                    str = indent+trimLeft(text[i])+rightSide;
                else
                    str = indent+trimLeft(str);
            }
            if (i==text.length()-1) {
                int insertedLength = recalcIndent
                        ? indent.length() + trimLeft(text[i]).length()
                        : text[i].length();
                newPos = CharPos{insertedLength, currentLine};
            }
            properSetLine(currentLine, str, i==text.length()-1);
        }
    } else {
        if (!mUndoing) {
            QString s = text[0];
            if (leftSide.trimmed().isEmpty() && shouldRecalcIndent(currentLine)) {
                s=s.trimmed();
                addChangeToUndo(ChangeReason::Delete,
                                {0,pos.line},
                                {pos.ch,pos.line},
                                QStringList({leftSide}),
                                SelectionMode::Normal
                                );
                leftSide = genSpaces(calcIndentSpaces(currentLine,s,true,&indentCache));
                pos.ch = leftSide.length();
                addChangeToUndo(ChangeReason::Insert,
                                {0,pos.line},
                                {pos.ch,pos.line},
                                QStringList({}),
                                SelectionMode::Normal
                                );
            }
            str = leftSide + s + rightSide;
        } else
            str = leftSide + text[0] + rightSide;
        properSetLine(currentLine, str, true);
    }

    changeScroll = !mOptions.testFlag(EditorOption::ScrollPastEol);
    mOptions.setFlag(EditorOption::ScrollPastEol);
    auto action = finally([&,this]{
        if (changeScroll)
            mOptions.setFlag(EditorOption::ScrollPastEol,false);
    });
    if (text.length()==1)
        newPos = CharPos{(int)str.length() - (int)rightSide.length(),currentLine};
    //onLinesPutted(startLine-1,result+1);
    addChangeToUndo(ChangeReason::Insert,
            pos,newPos,
            QStringList(),SelectionMode::Normal);
    setCaretPos(newPos);
    endEditing();
}

void QSynEdit::doInsertTextByColumnMode(const CharPos& pos, const QStringList& text, int startLine, int endLine,
                                        QList<int> *insertPositions)
{
    QString str;
    QString tempString;
    int line;
    CharPos  lineBreakPos;
    // pixel x of the insertion column, consistent with doDeleteText's column branch
    int startX = charToGlyphLeft(pos.line,pos.ch);
    line = startLine;
    if (!mUndoing) {
        beginEditing();
    }
    int i=0;
    while(line<=endLine) {
        str = text[i];
        int insertPos = 0;
        int insertedLen = 0;
        if (line > mDocument->count()) {
            tempString = QString(startX/mCharWidth,' ') + str;
            properInsertLine(mDocument->count(), tempString, line==endLine);
            if (!mUndoing) {
                lineBreakPos.line = line - 1;
                lineBreakPos.ch = mDocument->getLine(line - 2).length() + 1;
                addChangeToUndo(ChangeReason::LineBreak,
                                 lineBreakPos,
                                 lineBreakPos,
                                 QStringList(), SelectionMode::Normal);
            }
        } else {
            tempString = mDocument->getLine(line);
            int lineWidthInPixels = lineWidth(line);
            if (lineWidthInPixels < startX) {
                // pad with spaces up to the insertion column
                insertPos = tempString.length();
                if (!str.isEmpty()) {
                    insertedLen = (startX - lineWidthInPixels)/mCharWidth;
                    tempString = tempString + QString(insertedLen,' ') + str;
                    insertedLen += str.length();
                }
            } else {
                insertPos = xposToGlyphStartChar(line,startX);
                if (!str.isEmpty()) {
                    tempString.insert(insertPos,str);
                    insertedLen = str.length();
                }
            }
            // inserting an empty string must not modify the line
            // (in particular, it must not pad it with spaces)
            if (insertedLen>0)
                properSetLine(line, tempString, line==endLine);
        }
        if (insertPositions)
            insertPositions->append(insertPos);
        // Add undo change here from PasteFromClipboard
        if (!mUndoing) {
            addChangeToUndo(ChangeReason::Insert,
                    CharPos{insertPos, line},
                    CharPos{insertPos+insertedLen, line},
                    QStringList(),
                    SelectionMode::Normal);
        }
        if (i<text.length()-1) {
            i++;
        }
        line++;
    }
    if (!mUndoing) {
        endEditing();
    }
    return;
}

bool QSynEdit::onGetSpecialLineColors(int, QColor &, QColor &)
{
    return false;
}

void QSynEdit::onGetEditingAreas(int, EditingAreaList &)
{

}

void QSynEdit::onGutterGetText(int , QString &)
{

}

void QSynEdit::onGutterPaint(QPainter &, int , int , int )
{

}

void QSynEdit::onPaint(QPainter &)
{

}

void QSynEdit::setPaintHighlightTokensPreparer(PaintHighlightTokensPreparer preparer)
{
    mPaintHighlightTokensPreparer = std::move(preparer);
}

void QSynEdit::processCommand(EditCommand command, QVariant commandData,QVariant extraCommandData)
{
    hideCaret();
    beginInternalChanges();

    auto action=finally([this] {
        endInternalChanges();
        showCaret();
    });
    switch(command) {
    //horizontal caret movement or selection
    case EditCommand::Left:
    case EditCommand::SelLeft:
        moveCaretHorz(-1, command == EditCommand::SelLeft);
        break;
    case EditCommand::Right:
    case EditCommand::SelRight:
        moveCaretHorz(1, command == EditCommand::SelRight);
        break;
    case EditCommand::PageLeft:
    case EditCommand::SelPageLeft:
        moveCaretHorz(-viewWidth(), command == EditCommand::SelPageLeft);
        break;
    case EditCommand::PageRight:
    case EditCommand::SelPageRight:
        moveCaretHorz(viewWidth(), command == EditCommand::SelPageRight);
        break;
    case EditCommand::LineStart:
    case EditCommand::SelLineStart:
        moveCaretToLineStart(command == EditCommand::SelLineStart);
        break;
    case EditCommand::LineEnd:
    case EditCommand::SelLineEnd:
        moveCaretToLineEnd(command == EditCommand::SelLineEnd);
        break;
    // vertical caret movement or selection
    case EditCommand::Up:
    case EditCommand::SelUp:
        moveCaretVert(-1, command == EditCommand::SelUp);
        break;
    case EditCommand::Down:
    case EditCommand::SelDown:
        moveCaretVert(1, command == EditCommand::SelDown);
        break;
    case EditCommand::PageUp:
    case EditCommand::SelPageUp:
    case EditCommand::PageDown:
    case EditCommand::SelPageDown:
    {
        int counter = mLinesInWindow;
        if (mOptions.testFlag(EditorOption::HalfPageScroll))
            counter /= 2;
        if (counter<0)
            break;
        if (command == EditCommand::PageUp || command == EditCommand::SelPageUp) {
            counter = -counter;
        }
        beginInternalChanges();
        // keep the caret's window row across the page scroll
        int caretSegment, caretX;
        charToSegmentCoord(mCaretLine, mCaretCh, caretSegment, caretX);
        int caretWindowRow = windowRowOfLineSegment(mCaretLine, caretSegment);
        moveCaretVert(counter, command == EditCommand::SelPageUp || command == EditCommand::SelPageDown);
        // anchor = the new caret position retreated by its old window row
        charToSegmentCoord(mCaretLine, mCaretCh, caretSegment, caretX);
        int l = mCaretLine, s = caretSegment;
        for (int i = 0; i < caretWindowRow; i++)
            if (!retreatLineSegment(l, s))
                break;
        setTopLineSegment(l, s);
        endInternalChanges();
        break;
    }
    case EditCommand::PageTop:
    case EditCommand::SelPageTop: {
        int segment, x;
        charToSegmentCoord(mCaretLine, mCaretCh, segment, x);
        moveCaretVert(-windowRowOfLineSegment(mCaretLine, segment), command == EditCommand::SelPageTop);
        break;
    }
    case EditCommand::PageBottom:
    case EditCommand::SelPageBottom: {
        int segment, x;
        charToSegmentCoord(mCaretLine, mCaretCh, segment, x);
        moveCaretVert(mLinesInWindow-1-windowRowOfLineSegment(mCaretLine, segment), command == EditCommand::SelPageBottom);
        break;
    }
    case EditCommand::FileStart:
    case EditCommand::SelFileStart:
        doGotoEditorStart(command == EditCommand::SelFileStart);
        break;
    case EditCommand::FileEnd:
    case EditCommand::SelFileEnd:
        doGotoEditorEnd(command == EditCommand::SelFileEnd);
        break;
    case EditCommand::BlockStart:
    case EditCommand::SelBlockStart:
        doGotoBlockStart(command == EditCommand::SelBlockStart);
        break;
    case EditCommand::BlockEnd:
    case EditCommand::SelBlockEnd:
        doGotoBlockEnd(command == EditCommand::SelBlockEnd);
        break;
    // goto special line / column position
    case EditCommand::GotoXY:
    case EditCommand::SelGotoXY:
        if (commandData.isValid())
            moveCaretAndSelection(caretPos(), commandData.value<CharPos>(), command == EditCommand::SelGotoXY);
        break;
    // word selection
    case EditCommand::PrevWordBegin:
    case EditCommand::SelPrevWordBegin:
    {
        CharPos newCaret = prevWordBegin(caretPos());
        moveCaretAndSelection(caretPos(), newCaret, command == EditCommand::SelPrevWordBegin);
        break;
    }
    case EditCommand::nextWordBegin:
    case EditCommand::SelNextWordBegin:
    {
        CharPos newCaret = nextWordBegin(caretPos());
        moveCaretAndSelection(caretPos(), newCaret, command == EditCommand::SelNextWordBegin);
        break;
    }
    case EditCommand::SelWord:
        selCurrentToken();
        break;
    case EditCommand::SelectAll:
        doSelectAll();
        break;
    case EditCommand::ExpandSelection:
        doExpandSelection(caretPos());
        break;
    case EditCommand::ShrinkSelection:
        doShrinkSelection(caretPos());
        break;
    case EditCommand::DeleteLastChar:
        doDeletePrevChar();
        break;
    case EditCommand::DeleteChar:
        doDeleteCurrentChar();
        break;
    case EditCommand::DeleteWord:
        doDeleteCurrentToken();
        break;
    case EditCommand::DeleteEOL:
        doDeleteToEOL();
        break;
    case EditCommand::DeleteWordStart:
        doDeleteToWordStart();
        break;
    case EditCommand::DeleteWordEnd:
        doDeleteToWordEnd();
        break;
    case EditCommand::DeleteBOL:
        doDeleteFromBOL();
        break;
    case EditCommand::DeleteLine:
        doDeleteCurrentLine();
        break;
    case EditCommand::Duplicate:
        doDuplicate();
        break;
    case EditCommand::MoveSelUp:
        doMoveSelUp();
        break;
    case EditCommand::MoveSelDown:
        doMoveSelDown();
        break;
    case EditCommand::ClearAll:
        doClearAll();
        break;
    case EditCommand::LineBreak:
        doBreakLine();
        break;
    case EditCommand::LineBreakAtEnd:
        beginEditing();
        mCaretCh = mDocument->getLine(mCaretLine).length();
        doBreakLine();
        endEditing();
        break;
    case EditCommand::BlockIndent:
        doBlockIndent();
        break;
    case EditCommand::BlockUnindent:
        doBlockUnindent();
        break;
    case EditCommand::Tab:
        doTabKey();
        break;
    case EditCommand::ShiftTab:
        doShiftTabKey();
        break;
    case EditCommand::ImeStr:
    case EditCommand::Input:
        if (commandData.canConvert<QChar>()) {
            doInputStr(commandData.toChar());
        } else
            doInputStr(commandData.toString());
        break;
    case EditCommand::ReplaceLine:
        doReplaceLine(commandData.toInt(), extraCommandData.toString());
        break;
    case EditCommand::InsertMode:
        setInsertMode(true);
        break;
    case EditCommand::OverwriteMode:
        setInsertMode(false);
        break;
    case EditCommand::ToggleMode:
        setInsertMode(!mInserting);
        break;
    case EditCommand::Cut:
        doCutToClipboard();
        break;
    case EditCommand::Copy:
        doCopyToClipboard();
        break;
    case EditCommand::Paste:
        doPasteFromClipboard();
        break;
    case EditCommand::Undo:
        doUndo();
        break;
    case EditCommand::Redo:
        doRedo();
        break;
    case EditCommand::ZoomIn:
        doZoomIn();
        break;
    case EditCommand::ZoomOut:
        doZoomOut();
        break;
    case EditCommand::Comment:
        doComment();
        break;
    case EditCommand::Uncomment:
        doUncomment();
        break;
    case EditCommand::ToggleComment:
        doToggleComment();
        break;
    case EditCommand::ToggleBlockComment:
        doToggleBlockComment();
        break;
    case EditCommand::ScrollLeft:
        horizontalScrollBar()->setValue(horizontalScrollBar()->value()-mCharWidth);
        break;
    case EditCommand::ScrollRight:
        horizontalScrollBar()->setValue(horizontalScrollBar()->value()+mCharWidth);
        break;
    case EditCommand::ScrollUp:
        verticalScrollBar()->setValue(verticalScrollBar()->value()-mTextHeight);
        break;
    case EditCommand::ScrollDown:
        verticalScrollBar()->setValue(verticalScrollBar()->value()+mTextHeight);
        break;
    case EditCommand::MatchBracket:
        {
        CharPos pos = getMatchingBracket();
        if (pos.isValid())
            setCaretPos(pos);
        }
        break;
    case EditCommand::TrimTrailingSpaces:
        doTrimTrailingSpaces();
        break;
    default:
        break;
    }
}

bool QSynEdit::isIdentChar(const QChar &ch) const
{
    return mSyntaxer->isIdentChar(ch);
}

bool QSynEdit::isIdentStartChar(const QChar &ch) const
{
    return mSyntaxer->isIdentStartChar(ch);
}

void QSynEdit::setRainbowAttrs(const PTokenAttribute &attr0, const PTokenAttribute &attr1, const PTokenAttribute &attr2, const PTokenAttribute &attr3)
{
    mRainbowAttr0 = attr0;
    mRainbowAttr1 = attr1;
    mRainbowAttr2 = attr2;
    mRainbowAttr3 = attr3;
}

void QSynEdit::updateMouseCursor(){
    QPoint p = mapFromGlobal(cursor().pos());
    if (p.y() >= clientHeight() || p.x()>= clientWidth()) {
        viewport()->setCursor(Qt::ArrowCursor);
    } else if (p.x() > mGutterWidth) {
        CharPos pos;
        if (pointToCharLine(p,pos)) {
            if (inSelection(pos)) {
                viewport()->setCursor(Qt::ArrowCursor);
                return;
            }
        }
        viewport()->setCursor(Qt::IBeamCursor);
    } else {
        viewport()->setCursor(Qt::PointingHandCursor);
    }
}

bool QSynEdit::isCaretVisible()
{
    VisualPos caret = displayXY();
    int segment, x;
    charToSegmentCoord(mCaretLine, mCaretCh, segment, x);
    int row = windowRowOfLineSegment(mCaretLine, segment);
    if (row < 0 || row > mLinesInWindow)
        return false;
    if (caret.x < mLeftPos)
        return false;
    if (caret.x >= mLeftPos + viewWidth())
        return false;
    return true;
}

void QSynEdit::paintEvent(QPaintEvent *event)
{
    // Now paint everything while the caret is hidden.
    QPainter painter(viewport());
    //Get the invalidated rect.
    QRect rcClip = event->rect();
    QRect rcCaret;
    bool onlyUpdateCaret = false;
    if (maxLineWidth()>=0) {
        onlyUpdateCaret = (calculateCaretRect() == rcClip);
    }
    if (onlyUpdateCaret) {
        rcCaret = rcClip;
        // only update caret
        // calculate the needed invalid area for caret
        // qDebug()<<"update caret"<<rcCaret;
        QRectF cacheRC;
        qreal dpr = mContentImage->devicePixelRatioF();
        cacheRC.setLeft(rcClip.left()*dpr);
        cacheRC.setTop(rcClip.top()*dpr);
        cacheRC.setWidth(rcClip.width()*dpr);
        cacheRC.setHeight(rcClip.height()*dpr);
        painter.drawImage(rcCaret,*mContentImage,cacheRC);
    } else {
        //qDebug()<<"paint event:"<<QDateTime::currentDateTime()<<rcClip;
        QRect rcDraw;
        int firstRow, lastRow, firstX, lastX;
        // Compute the invalid area in lines / columns.
        // columns
        firstX = mLeftPos;
        if (rcClip.left() > mGutterWidth + 2 )
            firstX += (rcClip.left() - mGutterWidth - 2 ) ;
        lastX = mLeftPos + (rcClip.right() - mGutterWidth - 2);
        // lines
        firstRow = minMax(yposToRow(0) + rcClip.top() / mTextHeight, yposToRow(0), displayLineCount()-1);
        lastRow = minMax(yposToRow(0) + (rcClip.bottom() + mTextHeight - 1) / mTextHeight, 0, displayLineCount()-1);


        QPainter cachePainter(mContentImage.get());
        cachePainter.setFont(font());
        QSynEditPainter textPainter(this, &cachePainter,
                                       firstRow,lastRow,firstX,lastX);
        // First paint paint the text area if it was (partly) invalidated.
        if (rcClip.right() > mGutterWidth ) {
            rcDraw = rcClip;
            rcDraw.setLeft( std::max(rcDraw.left(), mGutterWidth));
            textPainter.paintEditingArea(rcDraw);
        }

        // Then the gutter area if it was (partly) invalidated.
        if (rcClip.left() < mGutterWidth) {
            rcDraw = rcClip;
            rcDraw.setRight(mGutterWidth-1);
            textPainter.paintGutter(rcDraw);
        }

        // If there is a custom paint handler call it.
        onPaint(painter);
        QRectF cacheRC;
        qreal dpr = mContentImage->devicePixelRatioF();
        cacheRC.setLeft(rcClip.left()*dpr);
        cacheRC.setTop(rcClip.top()*dpr);
        cacheRC.setWidth(rcClip.width()*dpr);
        cacheRC.setHeight(rcClip.height()*dpr);
        painter.drawImage(rcClip,*mContentImage,cacheRC);
        //glyph positions may be updated while painting, so we need to recalc here.
        rcCaret = calculateCaretRect();
    }
    paintCaret(painter, rcCaret);
}

void QSynEdit::resizeEvent(QResizeEvent *)
{
    //resize the cache image
    qreal dpr = devicePixelRatioF();
    mContentImage = std::make_shared<QImage>(clientWidth()*dpr,clientHeight()*dpr,
                                                            QImage::Format_ARGB32);
    mContentImage->setDevicePixelRatio(dpr);

    // the wrap width depends on the viewport width
    if (mOptions.testFlag(EditorOption::WordWrap))
        invalidateAllLineMetrics();
    onSizeOrFontChanged();
}

void QSynEdit::timerEvent(QTimerEvent *event)
{
    if (event->timerId() == mBlinkTimerId) {
        if (mPaintLock>0)
            return;
        mBlinkStatus = 1- mBlinkStatus;
        updateCaret();
    }
}

bool QSynEdit::event(QEvent *event)
{
    switch(event->type()) {
    case UPDATE_HORIZONTAL_SCROLLBAR_EVENT:
        event->setAccepted(true);
        doUpdateHScrollbar();
        break;
    case QEvent::KeyPress:{
        QKeyEvent* keyEvent = dynamic_cast<QKeyEvent *>(event);
        if(keyEvent->key() == Qt::Key_Tab || keyEvent->key() == Qt::Key_Backtab)
        {
            // process tab key presse event
            keyPressEvent(keyEvent);
            return true;
        }
    }
        break;
    case QEvent::MouseMove: {
        updateMouseCursor();
        break;
    }
    case QEvent::FontChange: {
        mGlyphCalculator.setFont(font());
        invalidateAllLineMetrics();
        synFontChanged();
        break;
    }
    default:
        break;
    }
    return QAbstractScrollArea::event(event);
}

void QSynEdit::focusInEvent(QFocusEvent *)
{
    showCaret();
    updateMouseCursor();
}

void QSynEdit::focusOutEvent(QFocusEvent *)
{
    hideCaret();
}

void QSynEdit::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape && mActiveSelectionMode != SelectionMode::Normal) {
        setActiveSelectionMode(SelectionMode::Normal);
        internalSetSelBegin(caretPos());
        internalSetSelEnd(caretPos());
        event->accept();
    } else {
        EditCommand cmd=TranslateKeyCode(event->key(),event->modifiers());
        if (cmd!=EditCommand::None) {
            processCommand(cmd);
            event->accept();
        } else if (!event->text().isEmpty()) {
            if (event->text().length()==1) {
                QChar c = event->text().at(0);
                if (c=='\t' || c.isPrint()) {
                    processCommand(EditCommand::Input,event->text());
                    event->accept();
                }
            } else  {
                processCommand(EditCommand::Input,event->text());
                event->accept();
            }
        }
    }
    if (!event->isAccepted()) {
        QAbstractScrollArea::keyPressEvent(event);
    }
}

void QSynEdit::mousePressEvent(QMouseEvent *event)
{
    bool wasSel = false;
    bool startDrag = false;
    mMouseOrigin = event->pos();
    mMouseDownTime.start();
    Qt::MouseButton button = event->button();
    int x=event->pos().x();
    int y=event->pos().y();
    mMouseDownPreviousGlyphWidth = mCharWidth;
    mMouseDownNextGlyphWidth = mCharWidth;
    CharPos mouseChar = displayToBufferPos(pixelsToGlyphPos(x, y));
    if (mouseChar.line >= 0 && mouseChar.line < mDocument->count()
            && mouseChar.ch >= 0 && mouseChar.ch <= mDocument->getLine(mouseChar.line).length()) {
        int glyphIndex = mDocument->charToGlyphIndex(mouseChar.line, mouseChar.ch);
        if (mouseChar.ch < mDocument->getLine(mouseChar.line).length())
            mMouseDownNextGlyphWidth = glyphWidth(mouseChar.line, glyphIndex);
        mMouseDownPreviousGlyphWidth = glyphIndex > 0
                ? glyphWidth(mouseChar.line, glyphIndex - 1) : mMouseDownNextGlyphWidth;
    }

    if (button == Qt::LeftButton && x < mGutterWidth) {
        processGutterClick(event);
        return;
    }

    QAbstractScrollArea::mousePressEvent(event);

    if (button == Qt::RightButton) {
        if (mOptions.testFlag(EditorOption::RightMouseMovesCursor) &&
                ( (selAvail() && ! inSelection(displayToBufferPos(pixelsToGlyphPos(x, y))))
                  || ! selAvail())) {
            invalidateSelection();
            //mBlockEnd=mBlockBegin;
            computeCaret(event->pos());
        }else {
            return;
        }
    } else if (button == Qt::LeftButton) {
        if (selAvail()) {
            //remember selection state, as it will be cleared later
            wasSel = true;
            mMouseDownPos = event->pos();
        }
        CharPos caretBeforeDrag = caretPos();
        if (x >= mGutterWidth)
            computeCaret(event->pos());
        mStateFlags.setFlag(StateFlag::WaitForDragging,false);
        if (wasSel && mOptions.testFlag(EditorOption::DragDropEditing) && (x >= mGutterWidth + 2)
                && (mActiveSelectionMode == SelectionMode::Normal) && inSelection(displayToBufferPos(pixelsToGlyphPos(x, y))) ) {
            startDrag = true;
        }
        if (startDrag && !mReadOnly) {
            mDragCaretSave = caretBeforeDrag;
            mDragSelBeginSave = selBegin();
            mDragSelEndSave = selEnd();
            internalSetCaretPos(caretBeforeDrag);
            mStateFlags.setFlag(StateFlag::WaitForDragging);
        } else {
            if (event->modifiers() & Qt::ControlModifier) {
            } else if (event->modifiers() == Qt::ShiftModifier) {
            } else {
                if (mOptions.testFlag(EditorOption::AltSetsColumnMode)) {
                    if (event->modifiers() == Qt::AltModifier && !mReadOnly)
                        setActiveSelectionMode(SelectionMode::Column);
                    else
                        setActiveSelectionMode(SelectionMode::Normal);
                } else {
                    setActiveSelectionMode(SelectionMode::Normal);
                }
                //Selection mode must be set before calling SetBlockBegin
                internalSetSelBegin(caretPos());
            }
            computeScroll(false);
        }
    }
}

void QSynEdit::mouseReleaseEvent(QMouseEvent *event)
{
    beginInternalChanges();
    QAbstractScrollArea::mouseReleaseEvent(event);

    if (mStateFlags.testFlag(StateFlag::WaitForDragging) &&
            !mStateFlags.testFlag(StateFlag::DblClicked)) {
        computeCaret(event->pos());
        if (! (event->modifiers() & Qt::ShiftModifier))
            internalSetSelBegin(caretPos());
        internalSetSelEnd(caretPos());
        mStateFlags.setFlag(StateFlag::WaitForDragging, false);
    }
    mStateFlags.setFlag(StateFlag::DblClicked,false);
    ensureLineAlignedWithTop();
    ensureCaretVisible();
    endInternalChanges();
}

bool QSynEdit::shouldStartDrag(const QPoint &point) const
{
    return (point - mMouseDownPos).manhattanLength() >= QApplication::startDragDistance()
            && mMouseDownTime.elapsed() >= QApplication::startDragTime();
}

void QSynEdit::mouseMoveEvent(QMouseEvent *event)
{
    QAbstractScrollArea::mouseMoveEvent(event);
    Qt::MouseButtons buttons = event->buttons();
    if (mStateFlags.testFlag(StateFlag::WaitForDragging)
            && !mReadOnly) {
        if (shouldStartDrag(event->pos())) {
            mStateFlags.setFlag(StateFlag::WaitForDragging,false);
            QDrag *drag = new QDrag(this);
            QMimeData *mimeData = new QMimeData;

            mimeData->setText(selText());
            drag->setMimeData(mimeData);

            drag->exec(Qt::DropActions(Qt::CopyAction | Qt::MoveAction));
        }
    } else if (buttons == Qt::LeftButton) {
        if (mOptions.testFlag(EditorOption::AltSetsColumnMode)) {
                if (event->modifiers() == Qt::AltModifier && !mReadOnly)
                    setActiveSelectionMode(SelectionMode::Column);
                else
                    setActiveSelectionMode(SelectionMode::Normal);
        }
    } else if (buttons == Qt::NoButton) {
        updateMouseCursor();
    }
}

void QSynEdit::mouseDoubleClickEvent(QMouseEvent *event)
{
    QAbstractScrollArea::mouseDoubleClickEvent(event);
    QPoint mousePos = event->pos();
    if (mousePos.x() >= mGutterWidth) {
        if (mOptions.testFlag(EditorOption::SelectWordByDblClick))
            selCurrentToken();
        mStateFlags.setFlag(StateFlag::DblClicked);
    }
}

void QSynEdit::inputMethodEvent(QInputMethodEvent *event)
{
//    qDebug()<<event->replacementStart()<<":"<<event->replacementLength()<<" - "
//           << event->preeditString()<<" - "<<event->commitString();

    QString oldString = mInputPreeditString;
    mInputPreeditString = event->preeditString();
    if (oldString!=mInputPreeditString) {
        if (mActiveSelectionMode==SelectionMode::Column) {
            invalidateLines(selBegin().line,selEnd().line+1);
        } else
            invalidateLine(mCaretLine);
    }
    QString s = event->commitString();
    if (!s.isEmpty()) {
        processCommand(EditCommand::ImeStr,s);
//        for (QChar ch:s) {
//            CommandProcessor(SynEditorCommand::ecChar,ch);
//        }
    }
}

void QSynEdit::leaveEvent(QEvent *)
{
    setCursor(Qt::ArrowCursor);
}

void QSynEdit::wheelEvent(QWheelEvent *event)
{
    int sign = mOptions.testFlag(EditorOption::InvertMouseScroll)?+1:-1;
    if (event->modifiers() == Qt::ShiftModifier) {
        if ( (mWheelAccumulatedDeltaX>0 &&event->angleDelta().y()<0)
             || (mWheelAccumulatedDeltaX<0 &&event->angleDelta().y()>0))
            mWheelAccumulatedDeltaX=0;
        mWheelAccumulatedDeltaX+=event->angleDelta().y();
        int value = horizontalScrollBar()->value();
        int oldValue = value;
        while (mWheelAccumulatedDeltaX>=120) {
            mWheelAccumulatedDeltaX-=120;
            value += sign*mMouseWheelScrollSpeed*mCharWidth;
        }
        while (mWheelAccumulatedDeltaX<=-120) {
            mWheelAccumulatedDeltaX+=120;
            value -= sign*mMouseWheelScrollSpeed*mCharWidth;
        }
        if (value != oldValue)
            horizontalScrollBar()->setValue(value);
    } else {
        if ( (mWheelAccumulatedDeltaY>0 &&event->angleDelta().y()<0)
             || (mWheelAccumulatedDeltaY<0 &&event->angleDelta().y()>0))
            mWheelAccumulatedDeltaY=0;
        mWheelAccumulatedDeltaY+=event->angleDelta().y();
        int value = verticalScrollBar()->value();
        int oldValue = value;
        while (mWheelAccumulatedDeltaY>=120) {
            mWheelAccumulatedDeltaY-=120;
            value += sign*mMouseWheelScrollSpeed*mTextHeight;
        }
        while (mWheelAccumulatedDeltaY<=-120) {
            mWheelAccumulatedDeltaY+=120;
            value -= sign*mMouseWheelScrollSpeed*mTextHeight;
        }
        if (value != oldValue)
            verticalScrollBar()->setValue(value);

        if ( (mWheelAccumulatedDeltaX>0 &&event->angleDelta().x()<0)
             || (mWheelAccumulatedDeltaX<0 &&event->angleDelta().x()>0))
            mWheelAccumulatedDeltaX=0;
        mWheelAccumulatedDeltaX+=event->angleDelta().x();
        value = horizontalScrollBar()->value();
        oldValue = value;
        while (mWheelAccumulatedDeltaX>=120) {
            mWheelAccumulatedDeltaX-=120;
            value += sign*mMouseWheelScrollSpeed*mCharWidth;
        }
        while (mWheelAccumulatedDeltaX<=-120) {
            mWheelAccumulatedDeltaX+=120;
            value -= sign*mMouseWheelScrollSpeed*mCharWidth;
        }
        if (value != oldValue)
            horizontalScrollBar()->setValue(value);
    }
    event->accept();
}

bool QSynEdit::viewportEvent(QEvent * event)
{
//    switch (event->type()) {
//        case QEvent::Resize:
//            sizeOrFontChanged(false);
//        break;
//    }
    return QAbstractScrollArea::viewportEvent(event);
}

QVariant QSynEdit::inputMethodQuery(Qt::InputMethodQuery property) const
{
    QRect rect = calculateInputCaretRect();

    switch(property) {
    case Qt::ImCursorRectangle:
        return rect;
    default:
        return QWidget::inputMethodQuery(property);
    }

}

void QSynEdit::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasFormat("text/plain")) {
        bool internalDrag = event->source() == this;
        event->acceptProposedAction();
        mDragging = true;
        if (!internalDrag) {
            mDragCaretSave = caretPos();
            mDragSelBeginSave = selBegin();
            mDragSelEndSave = selEnd();
        }
        CharPos pos = displayToBufferPos(pixelsToNearestGlyphPos(event->pos().x(),
                                                                        event->pos().y()));
        internalSetCaretPos(pos);
        internalSetSelBegin(mDragSelBeginSave);
        internalSetSelEnd(mDragSelEndSave);
        properInsertLine(mDocument->count(),"",true); //add a line to handle drag to the last
        showCaret();
        computeScroll(true);
    }
}

void QSynEdit::dropEvent(QDropEvent *event)
{
    //mScrollTimer->stop();

    CharPos pos = displayToBufferPos(pixelsToNearestGlyphPos(event->pos().x(),
                                                                    event->pos().y()));
    if (
            (event->proposedAction() == Qt::DropAction::CopyAction
             && pos>mDragSelBeginSave && pos<mDragSelEndSave)
             ||
             (event->proposedAction() != Qt::DropAction::CopyAction
             && pos>=mDragSelBeginSave && pos<=mDragSelEndSave)
            ) {
        properDeleteLine(mDocument->count()-1,true);
        ensureLineAlignedWithTop();
        ensureCaretVisible();
        //do nothing if drag onto itself
        event->acceptProposedAction();
        mDropped = true;
        return;
    }
    bool lastLineUsed = (pos.line == mDocument->count()-1);
    int topPos = mTopPos;
    int leftPos = mLeftPos;
    QStringList text=splitStrings(event->mimeData()->text());
    const bool masterDropAutoIndent = mOptions.testFlag(EditorOption::AutoIndent);
    const bool runDropAction = masterDropAutoIndent && mInputFormatOptions.onDrop
            && mInputFormatOptions.dropAction != InputFormatAction::KeepUnchanged;
    const bool doDropAutoFormat = runDropAction
            && mInputFormatOptions.dropAction == InputFormatAction::AutoFormat
            && mActiveSelectionMode != SelectionMode::Column;
    const bool savedDropAIFlag = mOptions.testFlag(EditorOption::AutoIndent);
    mOptions.setFlag(EditorOption::AutoIndent, runDropAction);
    auto restoreDropAI = finally([this, savedDropAIFlag] {
        mOptions.setFlag(EditorOption::AutoIndent, savedDropAIFlag);
    });

    //let beginEditing record old position;
    setCaretAndSelection(mDragCaretSave, mDragSelBeginSave, mDragSelEndSave);
    beginEditing();
    if (lastLineUsed) {
        int line=mDocument->count()-2;
        QString s=mDocument->getLine(line);
        addChangeToUndo(ChangeReason::LineBreak,
                         CharPos{(int)s.length(),line},
                         CharPos{(int)s.length(),line}, QStringList(), SelectionMode::Normal);
    } else
        properDeleteLine(mDocument->count()-1, true);
    addLeftTopToUndo();
    internalSetCaretPos(pos);
    if (event->proposedAction() == Qt::DropAction::CopyAction) {
        //just copy it
        doInsertText(pos,text,mActiveSelectionMode,pos.line,pos.line+text.length()-1);
    } else if (event->proposedAction() == Qt::DropAction::MoveAction)  {
        if (pos < mDragSelBeginSave ) {
            //delete old
            doDeleteText(mDragSelBeginSave,mDragSelEndSave,mActiveSelectionMode);
            //paste to new position
            doInsertText(pos,text,mActiveSelectionMode,pos.line,pos.line+text.length()-1);
        } else {
            if (pos.line>mDocument->count()) {
                int line=mDocument->count();
                QString s=mDocument->getLine(line);
                beginEditing();
                properInsertLine(mDocument->count(),"",true);
                addChangeToUndo(ChangeReason::LineBreak,
                                     CharPos{(int)s.length()+1,line},
                                     CharPos{(int)s.length()+1,line}, QStringList(), SelectionMode::Normal);
                endEditing();
                pos.line = line;
                pos.ch=0;
            } else {

            }
            //paste to new position
            doInsertText(pos,text,mActiveSelectionMode,pos.line,pos.line+text.length()-1);
            //delete old
            doDeleteText(mDragSelBeginSave,mDragSelEndSave,mActiveSelectionMode);
            //set caret to right pos
            if (mDragSelBeginSave.line == mDragSelEndSave.line) {
                if (pos.line == mDragSelEndSave.line) {
                    pos.ch -= mDragSelEndSave.ch-mDragSelBeginSave.ch;
                }
            } else {
                if (pos.line == mDragSelEndSave.line) {
                    pos.ch -= mDragSelEndSave.ch-1;
                } else {
                    pos.line -= mDragSelEndSave.line-mDragSelBeginSave.line;
                    topPos -= (mDragSelEndSave.line-mDragSelBeginSave.line) * mTextHeight;
                }
            }
        }
    }
    if (doDropAutoFormat && !mUndoing && !text.isEmpty()) {
        const int dropFirstLine = pos.line;
        const int dropLastLine = std::min(mDocument->count() - 1,
                                         pos.line + int(text.size()) - 1);
        if (dropLastLine >= dropFirstLine)
            autoFormatLineRange(dropFirstLine, dropLastLine, false);
    }
    endEditing();
    event->acceptProposedAction();
    mDragging = false;
    mDropped = true;
    topPos = calcLineAlignedTopPos(topPos, false);
    setTopPos(topPos);
    setLeftPos(leftPos);
    setCaretPos(pos);
}

void QSynEdit::dragMoveEvent(QDragMoveEvent *event)
{
    if (event->keyboardModifiers() ==  Qt::ControlModifier) {
        event->setDropAction(Qt::CopyAction);
    } else {
        event->setDropAction(Qt::MoveAction);
    }
    // should we begin scrolling?
//    computeScroll(event->pos().x(),
//                  event->pos().y(),true);

    QPoint mousePos = QCursor::pos();
    mousePos = mapFromGlobal(mousePos);
    int x=mousePos.x();
    int y=mousePos.y();
    CharPos pos = displayToBufferPos(pixelsToNearestGlyphPos(x,y));
    internalSetCaretPos(pos);
    internalSetSelBegin(mDragSelBeginSave);
    internalSetSelEnd(mDragSelEndSave);
    showCaret();
}

void QSynEdit::dragLeaveEvent(QDragLeaveEvent *)
{
    mDragging = false;
    properDeleteLine(mDocument->count()-1,true);
//    setCaretPos(mDragCaretSave);
//    setBlockBegin(mDragSelBeginSave);
//    setBlockEnd(mDragSelEndSave);
    //    showCaret();
}

int QSynEdit::maxScrollHeight() const
{
    if (mOptions.testFlag(EditorOption::ScrollPastEof))
        return (std::max(displayLineCount(),1) - 1) * mTextHeight;
    else
        return std::max((displayLineCount()-mLinesInWindow+1) * mTextHeight, 0) ;
}

bool QSynEdit::modified() const
{
    return mDocument->modified();
}

void QSynEdit::setModified(bool value, bool skipUndo)
{
    if (value && mDocument->modified()) {
        // already modified: keep the old per-view side effects that don't
        // touch the document flag (timestamp + StatusChange::Modified)
        mLastModifyTime = QDateTime::currentDateTime();
        setStatusChanged(StatusChange::Modified);
    }
    // the modified flag lives in the shared document; it emits
    // modifiedChanged, which updates every view's UI
    mDocument->setModified(value, skipUndo);
}

void QSynEdit::onDocumentModifiedChanged()
{
    if (mDocument->modified()) {
        mLastModifyTime = QDateTime::currentDateTime();
        setStatusChanged(StatusChange::Modified);
    }
    setStatusChanged(StatusChange::ModifyChanged);
}

int QSynEdit::gutterWidth() const
{
    return mGutterWidth;
}

void QSynEdit::setGutterWidth(int value)
{
    value = std::max(value, 0);
    if (mGutterWidth != value) {
        mGutterWidth = value;
        // onSizeOrFontChanged(false);
        invalidate();
    }
}

void QSynEdit::onBookMarkOptionsChanged()
{
    invalidateGutter();
}

namespace {
// shift a buffer position by a line-level document change, marker-style.
// Pure line math; character-index clamping is done by the caller afterwards.
CharPos shiftPosByChange(const CharPos &pos, const DocumentChange &change)
{
    switch (change.kind) {
    case DocumentChangeKind::Insert:
        if (pos.line >= change.line)
            return CharPos{pos.ch, pos.line + change.count};
        break;
    case DocumentChangeKind::Delete:
        if (pos.line >= change.line + change.count)
            return CharPos{pos.ch, pos.line - change.count};
        if (pos.line >= change.line)
            // inside the deleted band: land at the deletion point
            return CharPos{pos.ch, change.line};
        break;
    case DocumentChangeKind::Move:
        // count carries the target line
        if (pos.line == change.line)
            return CharPos{pos.ch, change.count};
        if (change.line < change.count
                && change.line < pos.line && pos.line <= change.count)
            return CharPos{pos.ch, pos.line - 1};
        if (change.count < change.line
                && change.count <= pos.line && pos.line < change.line)
            return CharPos{pos.ch, pos.line + 1};
        break;
    case DocumentChangeKind::SetLine:
        break;
    }
    return pos;
}
}

void QSynEdit::onDocumentContentChanged(const DocumentChangeSet &changes, bool foldStateDirty, int reparseToLine,
                                        bool fullContentReplacement)
{
    // Structural guard: the signal is emitted at the outermost endUpdate,
    // so the document must be quiescent here (see design doc chapter 6).
    Q_ASSERT(!mDocument->inUpdate());
    // Convergence contract: a fold-dirty batch must have reparsed (see
    // design doc chapter 5)
    Q_ASSERT(!foldStateDirty || reparseToLine >= 0);
    // Only idempotent, fact-driven maintenance is allowed in this slot.
    bool scrollbarChanged = false;
    int invalidateFrom = -1;
    // first edited line in post-edit coordinates: the scan start of the
    // local fold rescan (only used when foldStateDirty is set)
    int dirtyFrom = INT_MAX;
    for (int changeIndex = 0; changeIndex < changes.count(); changeIndex++) {
        const DocumentChange &change = changes[changeIndex];
        expandCollapsedFoldsForChange(change);
        int changeFrom = change.line;
        switch (change.kind) {
        case DocumentChangeKind::Insert:
            processCodeBlocksOnLinesInserted(change.line, change.count);
            // the row index mirrors the document's structure (new lines
            // get the 1-segment estimate and are visible)
            mRowIndex.insertLines(change.line, change.count);
            for (int i = change.line; i < change.line + change.count; ++i) {
                size_t seq = mDocument->getLineSeq(i);
                if (!mWrapLayouts.contains(seq))
                    mWrapMissingSeqs.insert(seq);
            }
            mWrapAllComputed = false;
            if (change.count == 1) {
                mRowIndex.setSegCount(change.line, wrapSegmentCount(change.line));
            } else {
                // layouts computed mid-batch (before the index caught up) are
                // already cached: restore their exact segment counts without
                // forcing computation of the rest
                for (int i = change.line; i < change.line + change.count; i++) {
                    auto it = mWrapLayouts.constFind(mDocument->getLineSeq(i));
                    if (it != mWrapLayouts.constEnd())
                        mRowIndex.setSegCount(i, it->segmentStartChars.count());
                }
            }
            emit linesInserted(change.line, change.count);
            scrollbarChanged = true;
            if (invalidateFrom < 0 || change.line < invalidateFrom)
                invalidateFrom = change.line;
            break;
        case DocumentChangeKind::Delete:
            processFoldsOnLinesDeleted(change.line, change.count);
            mRowIndex.eraseLines(change.line, change.count);
            emit linesDeleted(change.line, change.count);
            scrollbarChanged = true;
            if (invalidateFrom < 0 || change.line < invalidateFrom)
                invalidateFrom = change.line;
            {
                // Related post-delete lineSeq cache cleanups share one document lock
                Document::LockGuard guard(mDocument.get());
                if (mMaxLineWidthSeq != 0
                        && !mDocument->isLineSeqExistsNoLock(mMaxLineWidthSeq)) {
                    mMaxLineWidthSeq = 0;
                    mMaxLineWidthMaybeStale = true;
                    noteMaxLineWidthDirty();
                }
                // seqs of deleted lines die with them; their cached metrics are
                // unreachable (seqs are never reused) and get purged lazily
                compactLineMetrics();
                for (auto it = mWrapMissingSeqs.begin(); it != mWrapMissingSeqs.end();) {
                    if (!mDocument->isLineSeqExistsNoLock(*it))
                        it = mWrapMissingSeqs.erase(it);
                    else
                        ++it;
                }
            }
            break;
        case DocumentChangeKind::Move:
            processFoldsOnLineMoved(change.line, change.count);
            // Move = erase + insert in the row index; the moved line's
            // layout survives (its seq is unchanged), so restore its exact
            // segment count from the cache right away
            mRowIndex.eraseLines(change.line, 1);
            mRowIndex.insertLines(change.count, 1);
            mRowIndex.setSegCount(change.count, wrapSegmentCount(change.count));
            emit lineMoved(change.line, change.count);
            scrollbarChanged = true;
            changeFrom = std::min(change.line, change.count);
            break;
        case DocumentChangeKind::SetLine:
            // repaint of content-changed lines is driven by the deferred
            // linesReparsed invalidate below
            for (int i=change.line; i<change.line+change.count; i++) {
                // the text changed: the cached metrics are stale now
                size_t seq = mDocument->getLineSeq(i);
                if (seq == mMaxLineWidthSeq) {
                    mMaxLineWidthSeq = 0;
                    mMaxLineWidthMaybeStale = true;
                    noteMaxLineWidthDirty();
                }
                mWrapLayouts.remove(seq);
                mWrapMissingSeqs.insert(seq);
                mWrapDirtySeqs.insert(seq, mWrapContentVersion++);
                mWrapAllComputed = false;
                if (change.count == 1) {
                    // ordinary typing gets an exact layout immediately and
                    // normally needs no background job
                    mRowIndex.setSegCount(i, wrapSegmentCount(i));
                } else {
                    // bulk edits use the same cache-or-1 estimate as a full
                    // invalidation; queries and the background job refine it
                    mRowIndex.setSegCount(i, 1);
                }
            }
            // the segment count may have changed (word wrap): the scroll
            // range and the anchor's pixel offset need a refresh
            scrollbarChanged = true;
            break;
        }
        // Only the initiating view's implicit anchor follows its content.
        // An explicit top command in any view starts at its checkpoint:
        // earlier changes are skipped, later changes move the pending anchor.
        if (!mAnchorResetPending) {
            if (mPendingTopLine >= 0 && changeIndex >= mPendingTopChangeIndex)
                shiftAnchorByChange(change, mPendingTopLine, mPendingTopSegment);
            else if (mPendingTopLine < 0 && mEditingCount > 0)
                shiftAnchorByChange(change, mTopLine, mTopSegment);
        }
        dirtyFrom = std::min(dirtyFrom, changeFrom);
    }
    mAnchorResetPending = false;
    // rebuild fold ranges from the (shared) syntax states: incremental
    // shifts above only track line numbers, they don't notice blocks
    // appearing/disappearing. Every view needs this, not just the one
    // that initiated the edit. Skip it entirely when the batch proved
    // no fold-relevant syntax state changed (the common typing case);
    // otherwise rescan locally from the edited region to the reparse
    // stabilization line.
    if (foldStateDirty)
        partialScanCodeBlocks(dirtyFrom, reparseToLine);
    else
        // rescanCodeBlocks() normally repaints the gutter; keep that
        // behavior for shifted line numbers
        invalidateGutter();
    if (mEditingCount == 0) {
        if (fullContentReplacement) {
            // There is no old-to-new text mapping for a full replacement.
            // Keep this view's coordinates and only clamp them to the new
            // document; do not scroll it to the caret.
            clampCaretAndSelectionAfterFullReplacement();
        } else {
            shiftCaretAndSelectionByChanges(changes);
        }
    }
    // Marker-shifted anchors are resolved after the row index and fold
    // rescan have settled. Deferred intents wait for the outermost
    // endInternalChanges, reached through the Document::changed signal.
    syncFoldVisibility();
    recalcTopPosFromAnchor();
    if (scrollbarChanged)
        updateVScrollbar();
    // repaint after the fold rescan: invalidateLines() maps lines to rows
    // through the fold mapping, so it must run on the rescanned state.
    // Insert/Delete invalidate to the end, which subsumes any deferred
    // reparse-tail range; a SetLine-only batch repaints just the reparsed
    // range.
    if (invalidateFrom >= 0) {
        //we must invalidate whole editor to properly render contents
        invalidateLines(invalidateFrom, INT_MAX);
    } else if (mPendingReparseInvalidateStart >= 0) {
        invalidateLines(mPendingReparseInvalidateStart, mPendingReparseInvalidateEnd);
    }
    mPendingReparseInvalidateStart = -1;
    mPendingReparseInvalidateEnd = -1;
    // never leave the sweep stalled: edits mark the state not-ready, so
    // make sure a job is (re)scheduled — otherwise an aborted/missed job
    // would leave the layout cache permanently incomplete
    if (!mWrapAllComputed) {
        scheduleWrapLayoutJob();
    } else {
        if (mMaxLineWidthMaybeStale)
            recomputeMaxLineWidthAndNotify();
        finalizeMaxLineWidth();
    }
    // Coalescing keeps repeated SetLine writes to the SAME line as separate entries,
    // so test line span (min < max), not entry count. Pure Insert/Delete line-count
    // changes are already covered by listeners' lineCount tracking.
    int minSetLine = INT_MAX;
    int maxSetLine = -1;
    bool hasLineMove = false;
    for (const DocumentChange &change : changes) {
        if (change.kind == DocumentChangeKind::SetLine) {
            minSetLine = qMin(minSetLine, change.line);
            maxSetLine = qMax(maxSetLine, change.line + change.count - 1);
        } else if (change.kind == DocumentChangeKind::Move) {
            hasLineMove = true;
        }
    }
    if (hasLineMove || minSetLine < maxSetLine)
        setStatusChanged(StatusChange::MultiLineModified);
}

void QSynEdit::shiftAnchorByChange(const DocumentChange &change, int &line, int &segment)
{
    // Insertions keep the current top line so newly inserted content is
    // visible immediately. A deletion band containing the anchor clamps it
    // to the band start
    switch (change.kind) {
    case DocumentChangeKind::Insert:
        break;
    case DocumentChangeKind::Delete:
        if (line >= change.line + change.count) {
            line -= change.count;
        } else if (line >= change.line) {
            line = change.line;
            segment = 0;
        }
        break;
    case DocumentChangeKind::Move:
        // count carries the target line
        if (line == change.line)
            line = change.count;
        else if (change.line < change.count
                 && change.line < line && line <= change.count)
            line--;
        else if (change.count < change.line
                 && change.count <= line && line < change.line)
            line++;
        break;
    case DocumentChangeKind::SetLine:
        // the line count doesn't change, but an edited anchor line may
        // have fewer wrap segments now (the SetLine branch already
        // recomputed the line's layout synchronously)
        if (change.line <= line && line < change.line + change.count)
            segment = std::min(segment, wrapSegmentCount(line)-1);
        break;
    }
}

void QSynEdit::shiftCaretAndSelectionByChanges(const DocumentChangeSet &changes)
{
    CharPos caret = caretPos();
    CharPos selB = selBegin();
    CharPos selE = selEnd();
    bool caretTouched = false, selBTouched = false, selETouched = false;
    for (const DocumentChange &change : changes) {
        CharPos newCaret = shiftPosByChange(caret, change);
        CharPos newSelB = shiftPosByChange(selB, change);
        CharPos newSelE = shiftPosByChange(selE, change);
        // a SetLine on the position's line may have shortened it
        bool onSetLine = change.kind == DocumentChangeKind::SetLine;
        caretTouched = caretTouched || newCaret != caret
                || (onSetLine && caret.line == change.line);
        selBTouched = selBTouched || newSelB != selB
                || (onSetLine && selB.line == change.line);
        selETouched = selETouched || newSelE != selE
                || (onSetLine && selE.line == change.line);
        caret = newCaret;
        selB = newSelB;
        selE = newSelE;
    }
    // clamp only touched positions (the document is quiescent here): a
    // position inside a deleted band may point past the new line end, and a
    // SetLine may have shortened its line. Untouched positions stay as-is:
    // a column-mode caret may legitimately sit past the line end.
    if (caretTouched)
        caret = ensureCharPosValid(caret);
    if (selBTouched)
        selB = ensureCharPosValid(selB);
    if (selETouched)
        selE = ensureCharPosValid(selE);
    if (selE < selB)
        // shifting is monotone per position, but a Move can invert a
        // selection spanning the move boundary; keep the invariant
        std::swap(selB, selE);
    if (caret != caretPos() || selB != selBegin() || selE != selEnd()) {
        beginInternalChanges();
        // ensureVisible=false: another view's edit must not scroll this view
        internalSetCaretPos(caret, false);
        internalSetSelBegin(selB);
        internalSetSelEnd(selE);
        endInternalChanges();
    }
}

void QSynEdit::clampCaretAndSelectionAfterFullReplacement()
{
    CharPos caret = ensureCharPosValid(caretPos());
    CharPos selB = ensureCharPosValid(selBegin());
    CharPos selE = ensureCharPosValid(selEnd());
    if (selE < selB)
        std::swap(selB, selE);
    if (caret != caretPos() || selB != selBegin() || selE != selEnd()) {
        beginInternalChanges();
        internalSetCaretPos(caret, false);
        internalSetSelBegin(selB);
        internalSetSelEnd(selE);
        endInternalChanges();
    }
}

void QSynEdit::onLinesChanged()
{
    if (mGutter.showLineNumbers() && (mGutter.autoSize()))
        mGutter.autoSizeDigitCount(mDocument->count());
    // a batch without content changes never emits contentChanged (e.g. a
    // putLine whose text is unchanged still reparses); flush any deferred
    // reparse repaint here, where the fold mapping is consistent
    if (mPendingReparseInvalidateStart >= 0) {
        invalidateLines(mPendingReparseInvalidateStart, mPendingReparseInvalidateEnd);
        mPendingReparseInvalidateStart = -1;
        mPendingReparseInvalidateEnd = -1;
    }
    endInternalChanges();
}

void QSynEdit::onLinesChanging()
{
    beginInternalChanges();
}

void QSynEdit::onUndoAdded()
{
    updateModifiedStatusForUndoRedo();

    // the redo stack clearing on new edits is handled by the Document
    // (it owns the shared stacks)

    onChanged();
}

SelectionMode QSynEdit::activeSelectionMode() const
{
    return mActiveSelectionMode;
}

void QSynEdit::setActiveSelectionMode(const SelectionMode &value)
{
    if (mActiveSelectionMode != value) {
        if (selAvail())
            invalidateSelection();
        mActiveSelectionMode = value;
        if (selAvail())
            invalidateSelection();
        setStatusChanged(StatusChange::Selection);
    }
}

const CharPos &QSynEdit::selEnd() const
{
    if (mActiveSelectionMode==SelectionMode::Column)
        return mSelectionEnd;
    if (mSelectionBegin > mSelectionEnd)
        return mSelectionBegin;
    else
        return mSelectionEnd;
}

int QSynEdit::selectionBeginLine() const
{
    if (mActiveSelectionMode == SelectionMode::Column) {
        return (mSelectionBegin.line < mSelectionEnd.line)? mSelectionBegin.line : mSelectionEnd.line;
    } else {
        return (mSelectionBegin.line < mSelectionEnd.line)? mSelectionBegin.line : mSelectionEnd.line;
    }
}

int QSynEdit::selectionEndLine() const
{
    if (mActiveSelectionMode == SelectionMode::Column) {
        return (mSelectionBegin.line < mSelectionEnd.line)? mSelectionEnd.line : mSelectionBegin.line;
    } else {
        if (mSelectionBegin.line < mSelectionEnd.line) {
            return (mSelectionEnd.ch==1)?mSelectionEnd.line-1 : mSelectionEnd.line;
        } else if (mSelectionBegin.line == mSelectionEnd.line){
            return mSelectionBegin.line;
        } else {
            return (mSelectionBegin.ch==1)?mSelectionBegin.line-1 : mSelectionBegin.line;
        }
    }
}

void QSynEdit::clearSelection()
{
    setActiveSelectionMode(SelectionMode::Normal);
    internalSetSelBegin(caretPos());
}

void QSynEdit::internalSetSelEnd(const CharPos &value)
{
    Q_ASSERT(validCaretPos(value));
    Q_ASSERT(validGlyphStart(value));

    beginInternalChanges();
    if (value.ch != mSelectionEnd.ch || value.line != mSelectionEnd.line) {
        if (mActiveSelectionMode == SelectionMode::Column && value.ch != mSelectionEnd.ch) {
            CharPos oldBlockEnd = mSelectionEnd;
            mSelectionEnd = value;
            invalidateLines(
                        std::min(mSelectionBegin.line, std::min(mSelectionEnd.line, oldBlockEnd.line)),
                        std::max(mSelectionBegin.line, std::max(mSelectionEnd.line, oldBlockEnd.line))+1);
        } else {
            CharPos oldBlockEnd = mSelectionEnd;
            mSelectionEnd = value;
            if (mActiveSelectionMode != SelectionMode::Column || mSelectionBegin.ch != mSelectionEnd.ch) {
                invalidateLines(
                            std::min(mSelectionEnd.line, oldBlockEnd.line),
                            std::max(mSelectionEnd.line, oldBlockEnd.line)+1);
            }
        }
        setStatusChanged(StatusChange::Selection);
    }
    endInternalChanges();
}

void QSynEdit::setSelBeginEnd(const CharPos &beginPos, const CharPos &endPos)
{
    beginInternalChanges();
    internalSetSelBegin(beginPos);
    internalSetSelEnd(endPos);
    endInternalChanges();
}

void QSynEdit::setSelLength(int len)
{
    if (mSelectionBegin.line>=mDocument->count() || mSelectionBegin.line<0)
        return;

    if (len >= 0) {
        int y = mSelectionBegin.line;
        int ch = mSelectionBegin.ch;
        int x = ch + len;
        QString lineText;
        while (y<=mDocument->count()) {
            lineText = mDocument->getLine(y);
            if (x <= lineText.length()) {
                break;
            }
            x -= lineText.length()+1;
            y++;
        }
        if (y>=mDocument->count()) {
            y = mDocument->count()-1;
            x = mDocument->getLine(y).length();
        }
        CharPos newEnd{x,y};
        setActiveSelectionMode(SelectionMode::Normal);
        setCaretAndSelection(newEnd, mSelectionBegin, newEnd);
    } else {
        int y = mSelectionBegin.line;
        int ch = mSelectionBegin.ch;
        int x = len;
        QString lineText = mDocument->getLine(y);
        while (true) {
            if (x<=ch)
                break;
            x-=(ch+1);
            y--;
            if (y<0)
                break;
            lineText = mDocument->getLine(y);
            ch =  lineText.length();
        }
        if (y<0) {
            y = 0;
            x = 0;
        } else {
            x = ch - x;
        }
        CharPos newStart{x,y};
        setActiveSelectionMode(SelectionMode::Normal);
        setCaretAndSelection(newStart, newStart, mSelectionBegin);
    }
}

void QSynEdit::setSelText(const QString &text)
{
    doSetSelText(text);
}

void QSynEdit::replaceLineSpan(int firstLine, int lastLine, const QString &newText)
{
    if (mReadOnly || firstLine < 0 || lastLine < firstLine || lastLine >= mDocument->count())
        return;
    beginEditing();
    auto endGuard = finally([this] { endEditing(); });
    const bool savedAutoIndent = mOptions.testFlag(EditorOption::AutoIndent);
    mOptions.setFlag(EditorOption::AutoIndent, false);
    auto restoreOptGuard = finally([this, savedAutoIndent] {
        mOptions.setFlag(EditorOption::AutoIndent, savedAutoIndent);
    });
    const int lastLineLen = int(mDocument->getLine(lastLine).length());
    setSelBeginEnd(CharPos{0, firstLine}, CharPos{lastLineLen, lastLine});
    setSelText(newText);
}

void QSynEdit::doReplaceLine(int line, const QString &lineText)
{
    beginEditing();
    CharPos pos{0,line};
    addChangeToUndo(ChangeReason::ReplaceLine,pos,pos,QStringList(mDocument->getLine(line)),SelectionMode::Normal);
    properSetLine(line, lineText,true);
    setCaretPos(ensureCharPosValid(caretPos()));
    endEditing();
}

const CharPos &QSynEdit::selBegin() const
{
    if (mActiveSelectionMode==SelectionMode::Column)
        return mSelectionBegin;
    if (mSelectionEnd < mSelectionBegin)
        return mSelectionEnd;
    else
        return mSelectionBegin;
}

void QSynEdit::internalSetSelBegin(const CharPos &value)
{
    Q_ASSERT(validCaretPos(value));
    Q_ASSERT(validGlyphStart(value));
    beginInternalChanges();
    if (selAvail()) {
        int invalLine1, invalLine2;
        if (mSelectionBegin.line < mSelectionEnd.line) {
            invalLine1 = std::min(value.line, mSelectionBegin.line);
            invalLine2 = std::max(value.line, mSelectionEnd.line);
        } else {
            invalLine1 = std::min(value.line, mSelectionEnd.line);
            invalLine2 = std::max(value.line, mSelectionBegin.line);
        };
        mSelectionBegin = value;
        mSelectionEnd = value;
        invalidateLines(invalLine1, invalLine2+1);
        setStatusChanged(StatusChange::Selection);
    } else {
        mSelectionBegin = value;
        mSelectionEnd = value;
    }
    endInternalChanges();
}

int QSynEdit::leftPos() const
{
    return mLeftPos;
}

void QSynEdit::setLeftPos(int value)
{
    value = std::max(value, 0);
    if (value != mLeftPos) {
        if (maxLineWidth()<0)
            mLeftPos = value;
        setStatusChanged(StatusChange::LeftPos);
        if (mScrollBars == ScrollStyle::Both ||  mScrollBars == ScrollStyle::OnlyHorizontal) {
            // the scrollbar maximum is a lower-bound estimate while the
            // line width computation is incomplete: never let it clamp
            // the new value back down
            if (value > horizontalScrollBar()->maximum())
                horizontalScrollBar()->setMaximum(value);
            horizontalScrollBar()->setValue(value);
        } else {
            if (maxLineWidth()>0) {
                mLeftPos = std::max(value, 0);
                mLeftPos = std::min(mLeftPos, maxScrollWidth());
            }
            invalidate();
        }
    }
}

int QSynEdit::linesInWindow() const
{
    return mLinesInWindow;
}

int QSynEdit::topPos() const
{
    return mTopPos;
}

int QSynEdit::topLine() const
{
    return mTopLine;
}

int QSynEdit::topSegment() const
{
    return mTopSegment;
}

void QSynEdit::setTopLineSegment(int line, int segment)
{
    if (mDocument->count() <= 0) {
        mTopLine = 0;
        mTopSegment = 0;
        mPendingTopLine = -1;
        mPendingTopChangeIndex = 0;
        setTopPos(0);
        return;
    }
    line = minMax(line, 0, mDocument->count()-1);
    segment = minMax(segment, 0, wrapSegmentCount(line)-1);
    if (mDocument->inUpdate()) {
        // Keep the command ordered with respect to document edits. The
        // checkpoint also prevents the next edit from coalescing across it.
        mPendingTopLine = line;
        mPendingTopSegment = segment;
        mPendingTopChangeIndex = mDocument->createChangeCheckpoint();
        return;
    }
    // a folded-away line has no display position: snap to the fold start
    // (the nearest visible line above; line 0 is never hidden)
    if (line < mRowIndex.count() && mRowIndex.isHidden(line)) {
        int prev = mRowIndex.prevVisibleLine(line);
        line = std::max(prev, 0);
    }
    mTopLine = line;
    mTopSegment = segment;
    // setTopPos clamps, re-derives the (same) anchor, syncs the scrollbar
    // and repaints. Under the estimate mapping the pixel value converges
    // around the fixed anchor as background refinement lands
    setTopPos(lineSegmentToRow(mTopLine, mTopSegment) * mTextHeight);
}

void QSynEdit::applyPendingTopAnchor()
{
    if (mPendingTopLine < 0)
        return;
    int line = mPendingTopLine;
    int segment = mPendingTopSegment;
    mPendingTopLine = -1;
    mPendingTopSegment = 0;
    mPendingTopChangeIndex = 0;
    if (mDocument->count() <= 0) {
        mTopLine = 0;
        mTopSegment = 0;
        return;
    }
    line = minMax(line, 0, mDocument->count()-1);
    // the tree is current here (unlike the mid-batch call): fold-aware
    // snapping sees the settled hidden states
    if (line < mRowIndex.count() && mRowIndex.isHidden(line)) {
        int prev = mRowIndex.prevVisibleLine(line);
        line = std::max(prev, 0);
    }
    segment = minMax(segment, 0, wrapSegmentCount(line)-1);
    mTopLine = line;
    mTopSegment = segment;
}

void QSynEdit::flushDeferredViewState()
{
    if (mPendingTopLine < 0
            && !mStateFlags.testFlag(StateFlag::EnsureCaretVisible)
            && !mStateFlags.testFlag(StateFlag::EnsureCaretVisibleForceMiddle))
        return;
    Q_ASSERT(!mDocument->inUpdate());
    int oldTopPos = mTopPos;
    applyPendingTopAnchor();
    if (mStateFlags.testFlag(StateFlag::EnsureCaretVisible)) {
        mStateFlags.setFlag(StateFlag::EnsureCaretVisible, false);
        ensureCaretVisible(false);
    } else if (mStateFlags.testFlag(StateFlag::EnsureCaretVisibleForceMiddle)) {
        mStateFlags.setFlag(StateFlag::EnsureCaretVisibleForceMiddle, false);
        ensureCaretVisible(true);
    }
    recalcTopPosFromAnchor();
    if (mTopPos != oldTopPos) {
        updateVScrollbar();
        invalidate();
    }
}

void QSynEdit::setTopPos(int value)
{
    value = std::min(value,maxScrollHeight());
    value = std::max(value, 0);
    if (value != mTopPos) {
        setStatusChanged(StatusChange::TopPos);
        mTopPos = value;
        deriveAnchorFromTopPos();
        if (mScrollBars == ScrollStyle::Both ||  mScrollBars == ScrollStyle::OnlyVertical) {
            // the scrollbar maximum is a lower-bound estimate while the
            // background layout is incomplete: never let it clamp the new
            // value back down (the exact maximum is fixed once the
            // computation finishes)
            QScrollBar *scrollBar = verticalScrollBar();
            // programmatic sync: onVScrolled serves user scrolls only
            const QSignalBlocker blocker(scrollBar);
            if (value > scrollBar->maximum())
                scrollBar->setMaximum(value);
            scrollBar->setValue(value);
        }
        invalidate();
    }
}

void QSynEdit::onGutterChanged()
{
    beginInternalChanges();
    if (mGutter.showLineNumbers() && mGutter.autoSize())
        mGutter.autoSizeDigitCount(mDocument->count());
    int newGutterWidth;
    if (mGutter.useFontStyle()) {
        QFontMetrics fm=QFontMetrics(mGutter.font());
        newGutterWidth = mGutter.realGutterWidth(fm.averageCharWidth());
    } else {
        newGutterWidth = mGutter.realGutterWidth(mCharWidth);
    }
    if (newGutterWidth == mGutterWidth)
        invalidateGutter();
    else
        setGutterWidth(newGutterWidth);
    endInternalChanges();
}

void QSynEdit::onScrollTimeout()
{
    computeScroll(false);
    //doMouseScroll(false);
}

void QSynEdit::onDraggingScrollTimeout()
{
    computeScroll(true);
    //doMouseScroll(true);
}
}
