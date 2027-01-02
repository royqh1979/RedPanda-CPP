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
#include "codeformatter.h"
#include "../parser/cppparser.h"
#include "../parser/statementmodel.h"
#include "../parser/parserutils.h"
#include <qsynedit/syntaxer/cpp.h>
#include <QStringView>
#include <algorithm>

using QSynedit::CharPos;
using QSynedit::CppSyntaxer;
using QSynedit::LineToken;
using QSynedit::LineTokenKind;
using QSynedit::TokenType;

namespace CodeFormat {


namespace {

constexpr uint8_t kT(TokenType t) { return static_cast<uint8_t>(t); }
constexpr uint8_t kK(LineTokenKind k) { return static_cast<uint8_t>(k); }

constexpr uint8_t RoleUnary = 0x01;
constexpr uint8_t RolePointer = 0x02;
constexpr uint8_t RoleInitBrace = 0x04;
constexpr uint8_t RoleBlockBrace = 0x08;
constexpr uint8_t RolePostfix = 0x10;
constexpr uint8_t RoleTemplate = 0x20;

enum class BraceCat : uint8_t { None = 0, Function, Control, Namespace, Extern, Class, Enum };

struct FTok {
    int line = 0;
    int start = 0;
    int end = 0;
    int match = -1;
    uint8_t type = 0;
    uint8_t kind = 0;
    uint8_t role = 0;
    uint8_t lexState = 0;
    bool dir = false;
    bool labelColon = false;
    BraceCat bcat = BraceCat::None;
    int parenCtrl = 0; // for LParen: 0 none, 1 control, 2 for-paren
    bool parenParam = false; // for LParen: opens a function/lambda parameter list
    QStringView sv;
};

bool isWordChar(QChar ch)
{
    return ch.isLetterOrNumber() || ch == QLatin1Char('_');
}

int advanceColsView(int col, QStringView s, int tabWidth)
{
    const int tw = std::max(1, tabWidth);
    for (int i = 0; i < s.size(); ++i) {
        const QChar ch = s.at(i);
        if (ch == QLatin1Char('\t'))
            col += tw - (col % tw);
        else if (ch != QLatin1Char('\n'))
            col += 1;
    }
    return col;
}

int advanceColsRange(int col, const QString &s, int from, int to, int tabWidth)
{
    const int tw = std::max(1, tabWidth);
    for (int i = from; i < to; ++i) {
        const QChar ch = s.at(i);
        if (ch == QLatin1Char('\t'))
            col += tw - (col % tw);
        else
            col += 1;
    }
    return col;
}

bool isHorizontalWs(const QString &s, int from, int to)
{
    for (int i = from; i < to; ++i) {
        const QChar c = s.at(i);
        if (c != QLatin1Char(' ') && c != QLatin1Char('\t'))
            return false;
    }
    return true;
}

bool canNoSpace(const FTok &p, const FTok &c)
{
    if (p.sv.isEmpty() || c.sv.isEmpty())
        return false;
    const QChar l = p.sv.back();
    const QChar r = c.sv.front();
    if (isWordChar(l) && isWordChar(r))
        return false;
    switch (l.unicode()) {
    case '+': return r != QLatin1Char('+') && r != QLatin1Char('=');
    case '-': return r != QLatin1Char('-') && r != QLatin1Char('>') && r != QLatin1Char('=');
    case '&': return r != QLatin1Char('&') && r != QLatin1Char('=');
    case '|': return r != QLatin1Char('|') && r != QLatin1Char('=');
    case '<': return r != QLatin1Char('<') && r != QLatin1Char('=') && r != QLatin1Char('>');
    case '>': return r != QLatin1Char('>') && r != QLatin1Char('=');
    case ':': return r != QLatin1Char(':');
    case '=': return r != QLatin1Char('=');
    case '!': return r != QLatin1Char('=');
    case '*': return r != QLatin1Char('=') && r != QLatin1Char('/');
    case '/': return r != QLatin1Char('/') && r != QLatin1Char('*') && r != QLatin1Char('=');
    case '.': return !r.isDigit() && r != QLatin1Char('.');
    default: break;
    }
    if (r == QLatin1Char('"') && (l == QLatin1Char('R') || l == QLatin1Char('L')
                                   || l == QLatin1Char('u') || l == QLatin1Char('U')))
        return false;
    return true;
}

bool isBuiltinTypeWord(QStringView s)
{
    static const QLatin1String words[] = {
        QLatin1String("void"), QLatin1String("bool"), QLatin1String("char"),
        QLatin1String("short"), QLatin1String("int"), QLatin1String("long"),
        QLatin1String("float"), QLatin1String("double"), QLatin1String("signed"),
        QLatin1String("unsigned"), QLatin1String("auto"), QLatin1String("wchar_t"),
        QLatin1String("char8_t"), QLatin1String("char16_t"), QLatin1String("char32_t"),
        QLatin1String("size_t"), QLatin1String("ptrdiff_t"),
    };
    for (const QLatin1String &w : words) {
        if (s == w)
            return true;
    }
    return false;
}

bool isQualTypeWord(QStringView s)
{
    return s == QLatin1String("const") || s == QLatin1String("volatile")
            || s == QLatin1String("restrict") || s == QLatin1String("typename");
}

bool isTypeCtxWord(QStringView s)
{
    return isBuiltinTypeWord(s) || isQualTypeWord(s);
}

bool isDirectiveStateValue(int st)
{
    return st == CppSyntaxer::rsDirective || st == CppSyntaxer::rsDirectiveComment
            || st == CppSyntaxer::rsMultiLineDirective
            || st == CppSyntaxer::rsDefineIdentifier || st == CppSyntaxer::rsDefineRemaining;
}

bool isBinarySymbolOp(const FTok &t)
{
    if (t.type != kT(TokenType::Symbol) || (t.role & (RoleUnary | RolePointer | RolePostfix | RoleTemplate)))
        return false;
    const QStringView s = t.sv;
    static const QLatin1String ops[] = {
        QLatin1String("="), QLatin1String("+"), QLatin1String("-"), QLatin1String("*"),
        QLatin1String("/"), QLatin1String("%"), QLatin1String("=="), QLatin1String("!="),
        QLatin1String("<"), QLatin1String(">"), QLatin1String("<="), QLatin1String(">="),
        QLatin1String("&&"), QLatin1String("||"), QLatin1String("&"), QLatin1String("|"),
        QLatin1String("^"), QLatin1String("<<"), QLatin1String(">>"), QLatin1String("+="),
        QLatin1String("-="), QLatin1String("*="), QLatin1String("/="), QLatin1String("%="),
        QLatin1String("&="), QLatin1String("|="), QLatin1String("^="), QLatin1String("<<="),
        QLatin1String(">>="),
    };
    for (const QLatin1String &op : ops) {
        if (s == op)
            return true;
    }
    return false;
}

BraceCat braceCatFromHint(HintBraceKind k)
{
    switch (k) {
    case HintBraceKind::Function: return BraceCat::Function;
    case HintBraceKind::Control: return BraceCat::Control;
    case HintBraceKind::Namespace: return BraceCat::Namespace;
    case HintBraceKind::Extern: return BraceCat::Extern;
    case HintBraceKind::Class: return BraceCat::Class;
    case HintBraceKind::Enum: return BraceCat::Enum;
    case HintBraceKind::InitList: return BraceCat::Function;
    }
    return BraceCat::Function;
}

bool isAccessWord(QStringView s)
{
    return s == QLatin1String("public") || s == QLatin1String("private")
            || s == QLatin1String("protected");
}


enum class StmtState { Start, InExpr, AfterCondParen, AfterBlockClose };

enum class FrameType { Block, Switch, Init, Paren, Bracket, Single };

struct Frame {
    FrameType type = FrameType::Block;
    BraceCat bcat = BraceCat::None;
    int openTok = -1;
    int openCol = 0;
    int alignCol = -1;
    int baseIndent = 0;
    int delimDepth = 0;
    bool inCase = false;
};

struct SpaceDecision {
    bool change = false;
    QString text;
};

class BatchFSM {
public:
    BatchFSM(const FormatRequest &req, const QVector<int> &incompletePrefix)
        : mReq(req), mOpt(req.options), mIncompPrefix(incompletePrefix)
    {
        int totalEst = 0;
        for (const LineTokensInput &in : mReq.lines)
            totalEst += int(in.text.size()) / 3 + 1;
        mToks.reserve(totalEst);
        collectTokens();
        computePpLineDepths();

        if (mReq.lineRange.endLine >= mReq.lineRange.startLine) {
            mRangeStart = std::max(0, mReq.lineRange.startLine);
            mRangeEnd = std::min(int(mReq.lines.size()) - 1, mReq.lineRange.endLine);
        } else {
            mRangeStart = 0;
            mRangeEnd = int(mReq.lines.size()) - 1;
        }
        mRangeValid = mRangeEnd >= mRangeStart;
        mStep = std::max(1, mOpt.indentWidth);
        if (mOpt.indentFromEditor)
            mStep = std::max(1, mOpt.indentWidth);
        mTabW = std::max(1, mOpt.tabWidth);
        mContIndent = mOpt.continuationIndent > 0 ? mOpt.continuationIndent : mStep;
    }

    QVector<TextReplacement> run()
    {
        annotate();
        computeBoundaryPolicies();
        computeAfterDefCategories();
        QVector<TextReplacement> edits;
        if (mToks.isEmpty() || !mRangeValid)
            return edits;
        edits.reserve(mToks.size() / 2 + 16);

        QVector<Frame> stack;
        StmtState stmt = StmtState::Start;
        int delimDepth = 0;
        int ternary = 0;
        int prevEndOutCol = 0;
        int prevEndOutLine = 0;

        for (int i = 0; i < mToks.size(); ++i) {
            const FTok &cur = mToks[i];
            const bool firstOnLine = (i == 0 || mToks[i - 1].line != cur.line);

            preContext(stack, stmt, delimDepth, i);

            const int prevIdx = (i > 0) ? i - 1 : -1;
            const uint8_t pairAct = (prevIdx >= 0 && prevIdx < mPairAct.size())
                    ? mPairAct[prevIdx] : uint8_t(ActNone);
            int lineIndent = computeIndent(stack, stmt, i, lineBlockBase(stack));
            if (pairAct == ActNone && firstOnLine && i > 0 && !cur.dir && mToks[i - 1].line != cur.line) {
                const FTok &prevT = mToks[i - 1];
                const bool curIsClose = (cur.kind == kK(LineTokenKind::RParen)
                        || cur.kind == kK(LineTokenKind::RBracket)
                        || cur.kind == kK(LineTokenKind::RBrace));
                bool commaInBracket = false;
                if (prevT.kind == kK(LineTokenKind::Comma) && !stack.isEmpty()) {
                    const FrameType ft = stack.last().type;
                    commaInBracket = (ft == FrameType::Paren || ft == FrameType::Bracket);
                }
                const bool prevEndsCont = !prevT.dir && !curIsClose
                        && (commaInBracket
                            || (isBinarySymbolOp(prevT)
                                && !(prevT.role & (RolePointer | RoleUnary))));
                const bool curStartsOp = isBinarySymbolOp(cur)
                        && !(cur.role & (RolePointer | RoleUnary));
                if (prevEndsCont || curStartsOp)
                    lineIndent = computeContinuationIndent(stack, i);
            }
            const int prevIndex = (i > 0) ? i - 1 : -1;
            if (pairAct == ActNewlineCont)
                lineIndent = lineBlockBase(stack) + mContIndent;
            else if (pairAct == ActNewlineColonAlign)
                lineIndent = lineBlockBase(stack) + mContIndent + 2;


            // Piece B: cross-line break whitespace from prev.end to cur line col 0
            SpaceDecision bDec;
            bool bEligible = false;
            if (firstOnLine && prevIndex >= 0) {
                const FTok &prev = mToks[prevIndex];
                bEligible = lineInRange(prev.line) && lineInRange(cur.line)
                        && allLinesComplete(prev.line, cur.line);
                if (bEligible)
                    bDec = decideBreak(prevIndex, i, stack, stmt, delimDepth);
            }

            if (bEligible && !(mToks[prevIndex].dir || cur.dir)) {
                const int origBlank = cur.line - mToks[prevIndex].line - 1;
                const int cat = mAfterDefCat.value(prevIndex, -1);
                const AfterDefBlankMode mode = (cat >= 0) ? mOpt.afterDefBlank[size_t(cat)]
                                                          : AfterDefBlankMode::Keep;
                if (mode == AfterDefBlankMode::Remove) {
                    bDec = SpaceDecision{true, QStringLiteral("\n")};
                } else if (mode == AfterDefBlankMode::Ensure) {
                    int want = std::max(origBlank, 1);
                    if (mOpt.compressBlankLines)
                        want = std::min(want, std::max(1, mOpt.maxBlankLines));
                    bDec = SpaceDecision{true, QString(want + 1, QLatin1Char('\n'))};
                } else if (mOpt.compressBlankLines && !bDec.change) {
                    const int maxB = std::max(1, mOpt.maxBlankLines);
                    if (origBlank > maxB)
                        bDec = SpaceDecision{true, QString(maxB + 1, QLatin1Char('\n'))};
                }
            }

            // Deterministic structural boundary policies (short-line rules, ctor-init
            // breaks, return-type break and access-label blank lines). Never touch
            // whitespace when interactive single-line mode has preserveBraces=true.
            if (bEligible && prevIndex >= 0 && prevIndex < mPairAct.size()) {
                const uint8_t act = mPairAct[prevIndex];
                if (act == ActInline)
                    bDec = SpaceDecision{true, mPairGap.value(prevIndex)};
                else if (act == ActNewlineBlock || act == ActNewlineCont
                         || act == ActNewlineColonAlign)
                    bDec = SpaceDecision{true, QStringLiteral("\n")};
                else if (act == ActBlank)
                    bDec = SpaceDecision{true, QStringLiteral("\n\n")};
            }

            // Piece A: leading horizontal whitespace on cur.line
            const bool ppHashLine = cur.dir && firstOnLine
                    && cur.sv.startsWith(QLatin1Char('#'));
            const bool ppIndentOn = mOpt.preprocessorIndent != PreprocessorIndentMode::None;
            const bool aEligible = firstOnLine && lineInRange(cur.line)
                    && curTokensComplete(cur.line)
                    && cur.type != kT(TokenType::String)
                    && cur.type != kT(TokenType::Character)
                    && cur.type != kT(TokenType::Comment)
                    && (!cur.dir || (ppIndentOn && ppHashLine))
                    && isHorizontalWs(curLineText(cur.line), 0, cur.start);

            const bool joinB = bDec.change && !bDec.text.contains(QLatin1Char('\n'));
            QString aText;
            bool aEmit = false;
            if (aEligible && !joinB) {
                if (cur.dir)
                    aText = (mOpt.preprocessorIndent == PreprocessorIndentMode::BeforeHash)
                            ? indentString(mPpLineDepth.value(cur.line, 0) * mStep) : QString();
                else
                    aText = indentString(lineIndent);
                const QString origLead = curLineText(cur.line).mid(0, cur.start);
                aEmit = (origLead != aText);
            } else if (joinB && firstOnLine && isHorizontalWs(curLineText(cur.line), 0, cur.start)) {
                // Piece B already emitted the separator; remove original leading spaces on cur.line
                // ([prev.end..0,cur.line) and [0,cur.start) are adjacent and non-overlapping).
                aText.clear();
                aEmit = (cur.start > 0);
            }

            // Piece D (AfterHash only): whitespace after '#' inside the directive head token
            // [cur.start + 1, kwStart). Disjoint from Piece A ([0, cur.start)) and Piece C
            // (not emitted on the first token of a line).
            bool ppDChange = false;
            int ppDFrom = 0, ppDTo = 0;
            QString ppDText;
            if (cur.dir && ppHashLine && lineInRange(cur.line) && curTokensComplete(cur.line)
                    && mOpt.preprocessorIndent == PreprocessorIndentMode::AfterHash) {
                const QString &txt = curLineText(cur.line);
                const int gapBegin = cur.start + 1;
                int kwPos = gapBegin;
                const int limit = std::min(cur.end, int(txt.size()));
                while (kwPos < limit
                        && (txt.at(kwPos) == QLatin1Char(' ') || txt.at(kwPos) == QLatin1Char('\t')))
                    ++kwPos;
                if (kwPos >= gapBegin && isHorizontalWs(txt, gapBegin, kwPos)) {
                    const QString want(mPpLineDepth.value(cur.line, 0) * mStep, QLatin1Char(' '));
                    if (txt.mid(gapBegin, kwPos - gapBegin) != want) {
                        ppDChange = true;
                        ppDFrom = gapBegin;
                        ppDTo = kwPos;
                        ppDText = want;
                    }
                }
            }

            SpaceDecision cDec;
            bool cEligible = false;
            if (!firstOnLine && prevIndex >= 0) {
                const FTok &prev = mToks[prevIndex];
                cEligible = lineInRange(cur.line) && curTokensComplete(cur.line)
                        && !prev.dir && !cur.dir
                        && isHorizontalWs(curLineText(cur.line), prev.end, cur.start);
                if (cEligible) {
                    const int projCol = advanceColsRange(prevEndOutCol, curLineText(cur.line),
                                                         prev.end, cur.start, mTabW);
                    cDec = decideInline(prevIndex, i, ternary, stack, stmt, projCol, delimDepth);
                    // Same-line pairs that decideInline breaks onto new lines must get the
                    // same Ensure layout on pass 1 so pass 2 (now Piece B) is a fixed point.
                    if (cDec.change && cDec.text.contains(QLatin1Char('\n'))) {
                        const int cat = mAfterDefCat.value(prevIndex, -1);
                        if (cat >= 0
                                && mOpt.afterDefBlank[size_t(cat)] == AfterDefBlankMode::Ensure) {
                            int want = 1;
                            if (mOpt.compressBlankLines)
                                want = std::min(want, std::max(1, mOpt.maxBlankLines));
                            const int nlPos = cDec.text.indexOf(QLatin1Char('\n'));
                            cDec.text = QString(want + 1, QLatin1Char('\n')) + cDec.text.mid(nlPos + 1);
                        }
                    }
                    if (prevIndex >= 0 && prevIndex < mPairAct.size()) {
                        const uint8_t act = mPairAct[prevIndex];
                        if (act == ActInline)
                            cDec = SpaceDecision{true, mPairGap.value(prevIndex)};
                        else if (act == ActNewlineBlock || act == ActNewlineCont
                                 || act == ActNewlineColonAlign)
                            cDec = SpaceDecision{true, QStringLiteral("\n") + indentString(lineIndent)};
                        else if (act == ActBlank)
                            cDec = SpaceDecision{true, QStringLiteral("\n\n") + indentString(lineIndent)};
                    }
                }
            }

            if (bDec.change && bEligible)
                edits.append(TextReplacement{CharPos(mToks[prevIndex].end, mToks[prevIndex].line),
                                             CharPos(0, cur.line), bDec.text});
            if (aEmit)
                edits.append(TextReplacement{CharPos(0, cur.line), CharPos(cur.start, cur.line), aText});
            if (ppDChange)
                edits.append(TextReplacement{CharPos(ppDFrom, cur.line), CharPos(ppDTo, cur.line), ppDText});
            if (cDec.change && cEligible) {
                const FTok &prev = mToks[prevIndex];
                edits.append(TextReplacement{CharPos(prev.end, cur.line), CharPos(cur.start, cur.line), cDec.text});
            }

            int curStartOutLine = 0, curStartOutCol = 0;
            if (i == 0) {
                curStartOutLine = cur.line;
                curStartOutCol = aEmit
                        ? advanceColsView(0, QStringView(aText.constData(), aText.size()), mTabW)
                        : advanceColsRange(0, curLineText(cur.line), 0, cur.start, mTabW);
            } else if (firstOnLine) {
                const FTok &prev = mToks[prevIndex];
                int ln = prevEndOutLine, cl = prevEndOutCol;
                if (bDec.change)
                    advancePos(ln, cl, bDec.text);
                else {
                    ln = prevEndOutLine + (cur.line - prev.line);
                    cl = 0;
                }
                if (aEmit)
                    advancePos(ln, cl, aText);
                else
                    cl = advanceColsRange(cl, curLineText(cur.line), 0, cur.start, mTabW);
                curStartOutLine = ln;
                curStartOutCol = cl;
            } else {
                const FTok &prev = mToks[prevIndex];
                int ln = prevEndOutLine, cl = prevEndOutCol;
                if (cDec.change)
                    advancePos(ln, cl, cDec.text);
                else
                    cl = advanceColsRange(cl, curLineText(cur.line), prev.end, cur.start, mTabW);
                curStartOutLine = ln;
                curStartOutCol = cl;
            }

            if (!stack.isEmpty()) {
                Frame &top = stack.last();
                if ((top.type == FrameType::Paren || top.type == FrameType::Bracket || top.type == FrameType::Init)
                        && top.alignCol < 0 && cur.match != top.openTok) {
                    top.alignCol = curStartOutCol;
                }
            }

            postContext(stack, stmt, delimDepth, ternary, i, curStartOutCol);

            prevEndOutLine = curStartOutLine;
            prevEndOutCol = advanceColsView(curStartOutCol, cur.sv, mTabW);
        }

        return edits;
    }

private:
    const FormatRequest &mReq;
    const FormatOptions &mOpt;
    const QVector<int> &mIncompPrefix;
    QVector<FTok> mToks;
    QVector<int> mAfterDefCat;
    int mRangeStart = 0;
    int mRangeEnd = -1;
    bool mRangeValid = false;
    int mStep = 4;
    int mTabW = 4;
    int mContIndent = 4;
    QVector<int> mPpLineDepth;
    enum BoundaryAction : uint8_t {
        ActNone = 0, ActInline = 1, ActNewlineBlock = 2, ActNewlineCont = 5, ActBlank = 4,
        ActNewlineColonAlign = 6
    };
    QVector<uint8_t> mPairAct;   // indexed by left token index; boundary between pi and pi+1
    QVector<QString> mPairGap;   // horizontal whitespace for ActInline

    void advancePos(int &ln, int &cl, const QString &s) const
    {
        const int tw = std::max(1, mTabW);
        for (int i = 0; i < s.size(); ++i) {
            const QChar ch = s.at(i);
            if (ch == QLatin1Char('\n')) {
                ++ln;
                cl = 0;
            } else if (ch == QLatin1Char('\t')) {
                cl += tw - (cl % tw);
            } else {
                cl += 1;
            }
        }
    }

    const QString &curLineText(int line) const { return mReq.lines.at(line).text; }
    bool curTokensComplete(int line) const
    {
        return line >= 0 && line < mReq.lines.size() && mReq.lines.at(line).tokensComplete;
    }
    bool lineInRange(int line) const
    {
        return mRangeValid && line >= mRangeStart && line <= mRangeEnd;
    }
    bool allLinesComplete(int l0, int l1) const
    {
        if (l0 < 0 || l1 >= mIncompPrefix.size() - 1 || l1 < l0)
            return false;
        return mIncompPrefix[l1 + 1] - mIncompPrefix[l0] == 0;
    }

    void collectTokens()
    {
        for (int l = 0; l < mReq.lines.size(); ++l) {
            const LineTokensInput &in = mReq.lines.at(l);
            if (!in.tokensComplete)
                continue;
            const int n = in.tokens.size();
            for (int t = 0; t < n; ++t) {
                const LineToken &lt = in.tokens.at(t);
                const uint8_t type = lt.tokenType();
                if (type == kT(TokenType::Space))
                    continue;
                const int start = lt.pos;
                const int end = (t + 1 < n) ? in.tokens.at(t + 1).pos : int(in.text.size());
                if (end <= start || start < 0 || end > int(in.text.size()))
                    continue;
                FTok f;
                f.line = l;
                f.start = start;
                f.end = end;
                f.type = type;
                f.kind = lt.kind();
                f.lexState = lt.lexState();
                f.dir = (type == kT(TokenType::Preprocessor)) || isDirectiveStateValue(int(f.lexState));
                f.sv = QStringView(in.text.constData() + start, end - start);
                mToks.append(f);
            }
        }

        // Header names in directives ("#include \"...\"") are split into multiple
        // String tokens whose lexState is rsString/rsUnknown rather than rsDirective.
        // Propagate dir to every token on a directive line so no spacing edit ever
        // touches a preprocessor line's interior whitespace.
        QVector<bool> dirLine(mReq.lines.size(), false);
        for (const FTok &t : mToks) {
            if (t.dir)
                dirLine[t.line] = true;
        }
        for (int l = 1; l < mReq.lines.size(); ++l) {
            if (!dirLine[l - 1] || mReq.lines[l - 1].text.isEmpty())
                continue;
            const QString prevText = mReq.lines[l - 1].text;
            int end = int(prevText.size()) - 1;
            while (end >= 0 && (prevText.at(end) == QLatin1Char(' ')
                                || prevText.at(end) == QLatin1Char('\t')))
                --end;
            if (end >= 0 && prevText.at(end) == QLatin1Char('\\'))
                dirLine[l] = true;
        }
        for (FTok &t : mToks) {
            if (dirLine[t.line])
                t.dir = true;
        }
    }

    void computeParamParens()
    {
        const int n = mToks.size();
        for (int i = 0; i < n; ++i) {
            FTok &t = mToks[i];
            if (t.kind != kK(LineTokenKind::LParen) || i < 1)
                continue;
            const FTok &p = mToks[i - 1];
            if (p.kind == kK(LineTokenKind::If) || p.kind == kK(LineTokenKind::For)
                    || p.kind == kK(LineTokenKind::While) || p.kind == kK(LineTokenKind::Catch)
                    || p.sv == QLatin1String("switch"))
                continue;

            bool isParam = false;
            if (p.kind == kK(LineTokenKind::RBracket)) {
                isParam = true; // lambda capture followed by parameter list: ](...)
            } else if (p.type == kT(TokenType::Identifier) && i >= 2) {
                const FTok &q = mToks[i - 2];
                if (q.type == kT(TokenType::Keyword) && isTypeCtxWord(q.sv)) {
                    isParam = true; // void f( / int f(
                } else if (q.sv == QLatin1String("*") || q.sv == QLatin1String("&")
                           || q.sv == QLatin1String("&&")) {
                    isParam = true; // pointer/reference return type before function name
                } else if ((q.sv == QLatin1String(">") || q.sv == QLatin1String(">>"))
                           && (q.role & RoleTemplate)) {
                    isParam = true; // template-id return type or f<T>(
                } else if (q.sv == QLatin1String("::")) {
                    // void ns::f( or C::C( / ~C::C( constructor forms, or return type hint
                    if (i >= 4) {
                        const FTok &beforeScope = mToks[i - 4];
                        const bool typeBefore = (beforeScope.type == kT(TokenType::Keyword)
                                                && isTypeCtxWord(beforeScope.sv))
                                || beforeScope.sv == QLatin1String("*")
                                || beforeScope.sv == QLatin1String("&")
                                || beforeScope.sv == QLatin1String("~");
                        const bool ctorLike = (mToks[i - 3].type == kT(TokenType::Identifier)
                                              && mToks[i - 3].sv == p.sv);
                        if (typeBefore || ctorLike)
                            isParam = true;
                    }
                }
                // Two plain identifiers Foo bar( without a keyword/pointer return type
                // stay unflagged: ambiguous with direct variable initialization Foo bar(a*b).
                // Per-token identifierIsType hints on the inner type still resolve '*' / '&'.
            } else if (p.kind == kK(LineTokenKind::RParen) && p.match >= 0) {
                // Function pointer declarator parameter list: (*fp)(...), open '(' preceded by '*'.
                const int openDecl = p.match;
                if (openDecl + 1 < i - 1 && mToks[openDecl + 1].sv == QLatin1String("*"))
                    isParam = true;
            } else if (p.type == kT(TokenType::Keyword)
                       && p.sv.startsWith(QLatin1String("operator"))) {
                isParam = true; // operator overload declarator: operator*(...)
            }
            t.parenParam = isParam;
        }
    }

    void annotate()
    {
        const int n = mToks.size();
        // Bracket pairing
        QVector<int> st;
        for (int i = 0; i < n; ++i) {
            FTok &t = mToks[i];
            if (t.kind == kK(LineTokenKind::LParen) || t.kind == kK(LineTokenKind::LBracket)
                    || t.kind == kK(LineTokenKind::LBrace)) {
                st.append(i);
            } else if (t.kind == kK(LineTokenKind::RParen) || t.kind == kK(LineTokenKind::RBracket)
                       || t.kind == kK(LineTokenKind::RBrace)) {
                if (!st.isEmpty() && mToks[st.last()].kind + 1 == t.kind) {
                    const int openIdx = st.takeLast();
                    mToks[i].match = openIdx;
                    mToks[openIdx].match = i;
                }
            }
        }

        // Template angle heuristic on single-char '<' and '>'
        for (int i = 1; i < n; ++i) {
            FTok &t = mToks[i];
            if (t.sv != QLatin1String("<"))
                continue;
            const FTok &p = mToks[i - 1];
            if (p.type != kT(TokenType::Identifier) && p.type != kT(TokenType::Keyword)
                    && p.sv != QLatin1String(">"))
                continue;
            if (p.sv == QLatin1String("=") || p.sv == QLatin1String("(") || p.sv == QLatin1String(","))
                continue;
            int depth = 0;
            int closeIdx = -1;
            const int limit = std::min(n, i + 60);
            bool bad = false;
            for (int j = i; j < limit; ++j) {
                const FTok &q = mToks[j];
                if (q.sv == QLatin1String(";") || q.kind == kK(LineTokenKind::LBrace)
                        || q.kind == kK(LineTokenKind::LParen)) {
                    bad = true;
                    break;
                }
                if (q.sv == QLatin1String("<"))
                    ++depth;
                else if (q.sv == QLatin1String(">")) {
                    --depth;
                    if (depth == 0) {
                        closeIdx = j;
                        break;
                    }
                    if (depth < 0)
                        break;
                }
            }
            if (bad || closeIdx < 0)
                continue;
            if (closeIdx + 1 < n) {
                const FTok &after = mToks[closeIdx + 1];
                const bool okAfter = after.kind == kK(LineTokenKind::LParen)
                        || after.kind == kK(LineTokenKind::RParen)
                        || after.kind == kK(LineTokenKind::Comma)
                        || after.kind == kK(LineTokenKind::Semicolon)
                        || after.sv == QLatin1String("::") || after.sv == QLatin1String("*")
                        || after.sv == QLatin1String("&") || after.sv == QLatin1String(">")
                        || after.type == kT(TokenType::Identifier);
                if (!okAfter)
                    continue;
            }
            t.role |= RoleTemplate;
            mToks[closeIdx].role |= RoleTemplate;
        }

        computeParamParens();

        // Roles, brace categories, control parens, label colons
        bool expectOperand = true;
        int parenDepth = 0;
        QVector<int> openParenIdx;
        BraceCat headerCat = BraceCat::None;

        for (int i = 0; i < n; ++i) {
            FTok &t = mToks[i];
            const FTok *p = (i > 0) ? &mToks[i - 1] : nullptr;
            const FTok *pp = (i > 1) ? &mToks[i - 2] : nullptr;

            if (t.kind == kK(LineTokenKind::LParen)) {
                bool ctrl = false;
                if (p) {
                    if (p->kind == kK(LineTokenKind::If) || p->kind == kK(LineTokenKind::For)
                            || p->kind == kK(LineTokenKind::While) || p->kind == kK(LineTokenKind::Catch)
                            || p->sv == QLatin1String("switch")) {
                        ctrl = true;
                    }
                }
                t.parenCtrl = (p && p->kind == kK(LineTokenKind::For) && ctrl) ? 2 : (ctrl ? 1 : 0);
                ++parenDepth;
                openParenIdx.append(i);
            } else if (t.kind == kK(LineTokenKind::RParen)) {
                parenDepth = std::max(0, parenDepth - 1);
                if (!openParenIdx.isEmpty())
                    openParenIdx.removeLast();
            }

            if (t.type == kT(TokenType::Keyword)) {
                const QStringView w = t.sv;
                if (w == QLatin1String("namespace")) headerCat = BraceCat::Namespace;
                else if (w == QLatin1String("enum")) headerCat = BraceCat::Enum;
                else if (w == QLatin1String("class") || w == QLatin1String("struct") || w == QLatin1String("union")) {
                    if (headerCat != BraceCat::Enum)
                        headerCat = BraceCat::Class;
                } else if (w == QLatin1String("extern")) headerCat = BraceCat::Extern;
                else if (w == QLatin1String("if") || w == QLatin1String("for") || w == QLatin1String("while")
                         || w == QLatin1String("switch") || w == QLatin1String("catch") || w == QLatin1String("else")
                         || w == QLatin1String("do") || w == QLatin1String("try")) {
                    headerCat = BraceCat::Control;
                }
            }

            if (t.kind == kK(LineTokenKind::LBrace)) {
                int hintB = mReq.hints ? int(mReq.hints->braceKinds.value(hintKey(t.line, t.start), uint8_t(0))) : 0;
                if (hintB > 0) {
                    const HintBraceKind hk = static_cast<HintBraceKind>(hintB);
                    headerCat = BraceCat::None;
                    if (hk == HintBraceKind::InitList) {
                        t.role |= RoleInitBrace;
                    } else {
                        t.role |= RoleBlockBrace;
                        t.bcat = braceCatFromHint(hk);
                    }
                    expectOperand = true;
                    continue;
                }
                bool init = false;
                BraceCat cat = headerCat;
                if (headerCat != BraceCat::None) {
                    init = false;
                } else if (p) {
                    if (p->kind == kK(LineTokenKind::RParen) || p->kind == kK(LineTokenKind::RBracket)
                            || p->kind == kK(LineTokenKind::RBrace) || p->sv == QLatin1String("]")
                            || p->sv == QLatin1String("else") || p->sv == QLatin1String("do")
                            || p->sv == QLatin1String("try")) {
                        init = false;
                    } else if (p->kind == kK(LineTokenKind::LParen) || p->kind == kK(LineTokenKind::LBracket)
                               || p->kind == kK(LineTokenKind::Comma) || p->sv == QLatin1String("=")
                               || p->sv == QLatin1String(",") || p->sv == QLatin1String(":")
                               || p->sv == QLatin1String("?") || p->sv == QLatin1String("{")
                               || p->sv == QLatin1String("return")) {
                        init = true;
                    } else if (p->type == kT(TokenType::Identifier)
                               || p->sv == QLatin1String(">") || p->sv == QLatin1String(">>")) {
                        init = true;
                    } else if (p->type == kT(TokenType::Symbol) && p->sv.endsWith(QLatin1Char('='))) {
                        init = true;
                    }
                }
                if (init) {
                    t.role |= RoleInitBrace;
                } else {
                    t.role |= RoleBlockBrace;
                    t.bcat = (cat == BraceCat::None) ? BraceCat::Function : cat;
                }
                headerCat = BraceCat::None;
                expectOperand = true;
                continue;
            }

            if (t.kind == kK(LineTokenKind::RBrace)) {
                t.role &= ~uint8_t(RoleTemplate);
                expectOperand = false;
                if (parenDepth == 0)
                    headerCat = BraceCat::None;
                continue;
            }

            if (t.type == kT(TokenType::Symbol)) {
                const QStringView s = t.sv;
                if (s == QLatin1String("+") || s == QLatin1String("-")) {
                    if (expectOperand)
                        t.role |= RoleUnary;
                } else if (s == QLatin1String("!") || s == QLatin1String("~")) {
                    t.role |= RoleUnary;
                } else if (s == QLatin1String("++") || s == QLatin1String("--")) {
                    t.role |= (expectOperand ? RoleUnary : RolePostfix);
                } else if (s == QLatin1String("*") || s == QLatin1String("&") || s == QLatin1String("&&")) {
                    bool ptr = false;
                    if (p) {
                        if (p->type == kT(TokenType::Keyword) && isTypeCtxWord(p->sv)) {
                            ptr = true;
                        } else if (p->role & RolePointer) {
                            ptr = true;
                        } else if (p->type == kT(TokenType::Identifier)) {
                            bool knownHint = false, isType = false;
                            if (mReq.hints) {
                                auto it = mReq.hints->identifierIsType.constFind(hintKey(p->line, p->start));
                                if (it != mReq.hints->identifierIsType.constEnd()) {
                                    knownHint = true;
                                    isType = it.value();
                                }
                            }
                            if (knownHint) {
                                ptr = isType;
                            } else if (!openParenIdx.isEmpty()
                                       && mToks[openParenIdx.last()].parenParam) {
                                const int openP = openParenIdx.last();
                                if (i - 2 == openP) {
                                    ptr = true; // parameter type directly after '('
                                } else if (mToks[i - 2].kind == kK(LineTokenKind::Comma)) {
                                    ptr = true; // parameter type after parameter separator ','
                                } else if (mToks[i - 2].type == kT(TokenType::Keyword)
                                           && isQualTypeWord(mToks[i - 2].sv)) {
                                    const int beforeQual = i - 3;
                                    if (beforeQual == openP
                                            || mToks[beforeQual].kind == kK(LineTokenKind::Comma))
                                        ptr = true; // 'const A*' after qualifier in param type pos
                                }
                            } else if (pp && pp->sv == QLatin1String("::")) {
                                // Qualified type name ns::Foo& r; require a declarator tail to
                                // avoid misclassifying namespace variable expressions like ns::x & y.
                                const int nextIdx = i + 1;
                                if (nextIdx + 1 < n
                                        && mToks[nextIdx].type == kT(TokenType::Identifier)) {
                                    const QStringView tail = mToks[nextIdx + 1].sv;
                                    if (tail == QLatin1String(";") || tail == QLatin1String("=")
                                            || tail == QLatin1String("[") || tail == QLatin1String("(")
                                            || tail == QLatin1String("{") || tail == QLatin1String(","))
                                        ptr = true;
                                }
                            }
                        } else if ((p->sv == QLatin1String(">") || p->sv == QLatin1String(">>"))
                                   && (p->role & RoleTemplate)) {
                            // Closing template-id used as a type: Foo<T>& r / Foo<T>* p.
                            ptr = true;
                        } else if (p->kind == kK(LineTokenKind::LParen)) {
                            // Parenthesized declarator after a keyword type, e.g. int (&r)[3].
                            if (pp && pp->type == kT(TokenType::Keyword) && isTypeCtxWord(pp->sv))
                                ptr = true;
                        } else if (p->sv == QLatin1String("::")) {
                            ptr = true;
                        }
                    }
                    if (ptr)
                        t.role |= RolePointer;
                    else if (expectOperand)
                        t.role |= RoleUnary;
                }
            }

            if (t.kind == kK(LineTokenKind::Colon)) {
                bool lbl = false;
                if (p && (isAccessWord(p->sv) || p->sv == QLatin1String("signals")
                          || p->sv == QLatin1String("case") || p->sv == QLatin1String("default"))) {
                    lbl = true;
                } else {
                    int s0 = i - 1;
                    while (s0 >= 0 && mToks[s0].kind != kK(LineTokenKind::Semicolon)
                           && mToks[s0].kind != kK(LineTokenKind::LBrace)
                           && mToks[s0].kind != kK(LineTokenKind::RBrace)
                           && !mToks[s0].dir) {
                        --s0;
                    }
                    ++s0;
                    if (s0 == i - 1 && p && p->type == kT(TokenType::Identifier)) {
                        lbl = true;
                    } else if (s0 < i && mToks[s0].sv == QLatin1String("case")) {
                        lbl = true;
                    }
                }
                t.labelColon = lbl;
            }

            // expectOperand update
            if (t.kind == kK(LineTokenKind::RParen)) {
                const bool ctrlP = (t.match >= 0 && mToks[t.match].parenCtrl != 0);
                expectOperand = ctrlP ? true : false;
                if (ctrlP)
                    headerCat = BraceCat::Control;
            } else if (t.kind == kK(LineTokenKind::RBracket)) {
                expectOperand = false;
            } else if (t.kind == kK(LineTokenKind::Semicolon)) {
                expectOperand = true;
                if (parenDepth == 0)
                    headerCat = BraceCat::None;
            } else if (t.kind == kK(LineTokenKind::Comma) || t.kind == kK(LineTokenKind::Colon)) {
                expectOperand = true;
            } else if (t.type == kT(TokenType::Identifier) || t.type == kT(TokenType::Number)
                       || t.type == kT(TokenType::String) || t.type == kT(TokenType::Character)) {
                expectOperand = false;
            } else if (t.type == kT(TokenType::Keyword)) {
                const QStringView w = t.sv;
                if (isTypeCtxWord(w)) {
                    expectOperand = true;
                } else {
                expectOperand = (w == QLatin1String("return") || w == QLatin1String("throw")
                                 || w == QLatin1String("case") || w == QLatin1String("new")
                                 || w == QLatin1String("delete") || w == QLatin1String("co_await")
                                 || w == QLatin1String("co_return") || w == QLatin1String("sizeof"));
                }
            } else if (t.type == kT(TokenType::Symbol)) {
                if (t.sv == QLatin1String("::") || t.sv == QLatin1String(".") || t.sv == QLatin1String("->"))
                    expectOperand = false;
                else
                    expectOperand = true;
            }
        }
    }

    void computeAfterDefCategories()
    {
        const int n = mToks.size();
        mAfterDefCat = QVector<int>(n, -1);

        auto isTypeEndingSemi = [](int c) {
            return c == int(DefBlankCategory::Type);
        };

        auto isLambdaHeader = [&](int openIdx) {
            const int lower = std::max(0, openIdx - 40);
            for (int j = openIdx - 1; j >= lower; --j) {
                const uint8_t k = mToks[j].kind;
                if (k == kK(LineTokenKind::Semicolon) || k == kK(LineTokenKind::LBrace)
                        || k == kK(LineTokenKind::RBrace))
                    break;
                if (k == kK(LineTokenKind::RBracket) && mToks[j].match >= 0) {
                    const int openSq = mToks[j].match;
                    if (openSq >= lower) {
                        if (openSq == 0)
                            return true;
                        const FTok &beforeSq = mToks[openSq - 1];
                        const bool subscript = beforeSq.type == kT(TokenType::Identifier)
                                || beforeSq.type == kT(TokenType::Number)
                                || beforeSq.kind == kK(LineTokenKind::RParen)
                                || beforeSq.kind == kK(LineTokenKind::RBracket)
                                || beforeSq.sv == QLatin1String(">");
                        if (!subscript)
                            return true;
                    }
                }
            }
            return false;
        };

        for (int i = 0; i < n; ++i) {
            const FTok &t = mToks[i];
            if (t.kind != kK(LineTokenKind::RBrace) || t.match < 0)
                continue;
            const FTok &open = mToks[t.match];
            if (!(open.role & RoleBlockBrace))
                continue;
            int cat = -1;
            if (open.bcat == BraceCat::Enum || open.bcat == BraceCat::Class) {
                cat = int(DefBlankCategory::Type);
            } else if (open.bcat == BraceCat::Namespace) {
                cat = int(DefBlankCategory::Namespace);
            } else if (open.bcat == BraceCat::Extern) {
                cat = int(DefBlankCategory::ExternBlock);
            } else if (open.bcat == BraceCat::Function && !isLambdaHeader(t.match)) {
                cat = int(DefBlankCategory::Function);
            }
            if (cat < 0)
                continue;

            int anchor = -1;
            if (isTypeEndingSemi(cat)) {
                int d = 0;
                for (int j = i + 1; j < std::min(n, i + 65); ++j) {
                    const uint8_t k = mToks[j].kind;
                    if (k == kK(LineTokenKind::LParen) || k == kK(LineTokenKind::LBracket)) {
                        ++d;
                    } else if (k == kK(LineTokenKind::RParen) || k == kK(LineTokenKind::RBracket)) {
                        if (d <= 0)
                            break;
                        --d;
                    } else if (k == kK(LineTokenKind::LBrace) || k == kK(LineTokenKind::RBrace)) {
                        break;
                    } else if (k == kK(LineTokenKind::Semicolon) && d == 0) {
                        anchor = j;
                        break;
                    }
                }
            } else {
                anchor = i;
                if (anchor + 1 < n && mToks[anchor + 1].kind == kK(LineTokenKind::Semicolon))
                    ++anchor;
            }
            if (anchor >= 0 && anchor < n && mAfterDefCat[anchor] < 0)
                mAfterDefCat[anchor] = cat;
        }
    }

    void preContext(QVector<Frame> &stack, StmtState &stmt, int delimDepth, int i) const
    {
        const FTok &cur = mToks[i];
        // Pop block frame for closing '}' before computing indentation
        if (cur.kind == kK(LineTokenKind::RBrace) && cur.match >= 0) {
            for (int k = stack.size() - 1; k >= 0; --k) {
                if (stack[k].openTok == cur.match) {
                    stack.resize(k);
                    break;
                }
            }
            return;
        }
        // Pop dangling single-statement bodies on else / labels
        if (cur.kind == kK(LineTokenKind::Else) || cur.sv == QLatin1String("else")
                || cur.sv == QLatin1String("catch")) {
            for (int k = stack.size() - 1; k >= 0; --k) {
                if (stack[k].type == FrameType::Single && stack[k].delimDepth == delimDepth)
                    stack.remove(k);
            }
        }
        // Unbraced control body push
        if (stmt == StmtState::AfterCondParen
                && !(cur.kind == kK(LineTokenKind::LBrace) && (cur.role & RoleBlockBrace))
                && cur.kind != kK(LineTokenKind::Semicolon)
                && cur.kind != kK(LineTokenKind::If) && cur.sv != QLatin1String("if")) {
            Frame f;
            f.type = FrameType::Single;
            f.baseIndent = mStep;
            f.delimDepth = delimDepth;
            stack.append(f);
            stmt = StmtState::InExpr;
        }
        if (cur.sv == QLatin1String("case") || cur.sv == QLatin1String("default")) {
            for (int k = stack.size() - 1; k >= 0; --k) {
                if (stack[k].type == FrameType::Switch) {
                    stack[k].inCase = false;
                    break;
                }
                if (stack[k].type == FrameType::Block)
                    break;
            }
        }
    }

    int lineBlockBase(const QVector<Frame> &stack) const
    {
        int b = 0;
        for (const Frame &f : stack) {
            if (f.type == FrameType::Block || f.type == FrameType::Switch || f.type == FrameType::Single)
                b += f.baseIndent;
        }
        return b;
    }

    void computeBoundaryPolicies()
    {
        const int n = mToks.size();
        mPairAct.fill(ActNone, n);
        mPairGap.fill(QString(), n);
        if (mOpt.preserveBraces || n < 2)
            return;

        auto inRangeSpan = [&](int a, int b) {
            return a >= 0 && b < n && a <= b
                    && lineInRange(mToks[a].line) && lineInRange(mToks[b].line)
                    && allLinesComplete(mToks[a].line, mToks[b].line);
        };
        auto cleanForMerge = [&](int a, int b) {
            if (b < a || b - a + 1 > 64)
                return false;
            int depth = 0, chars = 0;
            for (int k = a; k <= b; ++k) {
                const FTok &t = mToks[k];
                if (t.dir || t.type == kT(TokenType::Comment))
                    return false;
                if (t.sv.contains(QLatin1Char('\n')) || t.sv.contains(QLatin1Char('\r')))
                    return false;
                if (k > a && (t.role & RoleBlockBrace))
                    return false; // only simple bodies without nested block braces
                if (t.kind == kK(LineTokenKind::LParen) || t.kind == kK(LineTokenKind::LBracket))
                    ++depth;
                else if (t.kind == kK(LineTokenKind::RParen) || t.kind == kK(LineTokenKind::RBracket)) {
                    --depth;
                    if (depth < 0)
                        return false;
                }
                chars += int(t.sv.size()) + 1;
            }
            if (depth != 0)
                return false;
            const int limit = mOpt.columnLimit > 0 ? mOpt.columnLimit : 120;
            return chars <= limit;
        };

        const QVector<Frame> noStack;
        auto inlineGap = [&](int pi) {
            const SpaceDecision d = decideInline(pi, pi + 1, 0, noStack, StmtState::Start, -1, 0);
            return (d.change && !d.text.contains(QLatin1Char('\n'))) ? d.text : QStringLiteral(" ");
        };
        auto setInline = [&](int pi, const QString &gap) {
            if (pi < 0 || pi >= n - 1)
                return;
            mPairAct[pi] = ActInline;
            mPairGap[pi] = gap;
        };
        auto setBlockAct = [&](int pi, uint8_t act) {
            if (pi < 0 || pi >= n - 1)
                return;
            mPairAct[pi] = act;
            mPairGap[pi].clear();
        };

        // 1. Braced block / short function bodies (structural span, independent of input line breaks).
        for (int open = 0; open < n; ++open) {
            const FTok &ot = mToks[open];
            if (ot.kind != kK(LineTokenKind::LBrace) || !(ot.role & RoleBlockBrace) || ot.match <= open)
                continue;
            const int close = ot.match;
            ShortLineRule rule = ShortLineRule::Keep;
            if (ot.bcat == BraceCat::Function)
                rule = mOpt.shortFunctionRule;
            else if (ot.bcat == BraceCat::Control)
                rule = mOpt.shortBlockRule;
            else
                continue;
            if (!inRangeSpan(open, close))
                continue;

            if (rule == ShortLineRule::Keep)
                continue;
            if (rule == ShortLineRule::Expand) {
                if (close == open + 1) {
                    setInline(open, QString());
                } else {
                    setBlockAct(open, ActNewlineBlock);
                    setBlockAct(close - 1, ActNewlineBlock);
                    for (int k = open + 1; k < close - 1; ++k) {
                        const FTok &tk = mToks[k];
                        if ((tk.kind == kK(LineTokenKind::LParen)
                             || tk.kind == kK(LineTokenKind::LBracket)
                             || tk.kind == kK(LineTokenKind::LBrace)) && tk.match > k) {
                            k = tk.match;
                            continue;
                        }
                        if (tk.kind == kK(LineTokenKind::Semicolon))
                            setBlockAct(k, ActNewlineBlock);
                    }
                }
                continue;
            }
            // Merge: only simple bodies fitting within the line budget; commit atomically.
            if (!cleanForMerge(open, close) || open < 1 || !lineInRange(mToks[open - 1].line))
                continue;
            QVector<QPair<int, QString>> gaps;
            gaps.reserve(close - open + 1);
            gaps.append(qMakePair(open - 1, QStringLiteral(" "))); // merge block brace onto header line
            for (int pi = open; pi < close; ++pi) {
                QString g;
                if (pi == open)
                    g = (close == open + 1) ? QString() : QStringLiteral(" ");
                else if (pi + 1 == close)
                    g = QStringLiteral(" ");
                else
                    g = inlineGap(pi);
                gaps.append(qMakePair(pi, g));
            }
            for (const auto &pr : gaps)
                setInline(pr.first, pr.second);
        }

        // 2. Unbraced control statement bodies (if/for/while).
        for (int i = 0; i + 2 < n; ++i) {
            const FTok &t = mToks[i];
            if (t.type != kT(TokenType::Keyword)
                    || (t.sv != QLatin1String("if") && t.sv != QLatin1String("for")
                        && t.sv != QLatin1String("while")))
                continue;
            if (mToks[i + 1].kind != kK(LineTokenKind::LParen) || mToks[i + 1].match < i + 2)
                continue;
            const int closeP = mToks[i + 1].match;
            const int bodyStart = closeP + 1;
            if (bodyStart >= n || mToks[bodyStart].kind == kK(LineTokenKind::LBrace)
                    || mToks[bodyStart].kind == kK(LineTokenKind::Semicolon)
                    || mToks[bodyStart].sv == QLatin1String("else")
                    || mToks[bodyStart].sv == QLatin1String("if"))
                continue;

            int semi = -1;
            for (int k = bodyStart; k < n && k < bodyStart + 200; ++k) {
                const FTok &tk = mToks[k];
                if ((tk.kind == kK(LineTokenKind::LParen) || tk.kind == kK(LineTokenKind::LBracket)
                     || tk.kind == kK(LineTokenKind::LBrace)) && tk.match > k) {
                    k = tk.match;
                    continue;
                }
                if (tk.kind == kK(LineTokenKind::Semicolon)) {
                    semi = k;
                    break;
                }
                if (tk.sv == QLatin1String("else") || (tk.role & RoleBlockBrace))
                    break;
            }
            if (semi < 0 || !inRangeSpan(i, semi))
                continue;

            const ShortStatementRule srule = mOpt.shortStatementRule;
            if (srule == ShortStatementRule::Keep)
                continue;
            if (srule == ShortStatementRule::Expand) {
                setBlockAct(closeP, ActNewlineBlock);
                continue;
            }
            if (srule == ShortStatementRule::MergeIfNoElse && t.sv == QLatin1String("if")) {
                if (semi + 1 < n && mToks[semi + 1].sv == QLatin1String("else"))
                    continue;
            }
            if (!cleanForMerge(i, semi))
                continue;
            QVector<QPair<int, QString>> gaps;
            for (int pi = closeP; pi < semi; ++pi)
                gaps.append(qMakePair(pi, pi == closeP ? QStringLiteral(" ") : inlineGap(pi)));
            for (const auto &pr : gaps)
                setInline(pr.first, pr.second);
        }

        // 3. Constructor initializer list breaks.
        if (mOpt.ctorInitBreak != CtorInitBreak::Keep) {
            for (int c = 2; c + 1 < n; ++c) {
                if (mToks[c].sv != QLatin1String(":") || mToks[c].labelColon)
                    continue;
                int beforeColon = c - 1;
                while (beforeColon >= 0 && mToks[beforeColon].type == kT(TokenType::Keyword)
                        && (mToks[beforeColon].sv == QLatin1String("const")
                            || mToks[beforeColon].sv == QLatin1String("noexcept")))
                    --beforeColon;
                if (beforeColon < 0 || mToks[beforeColon].kind != kK(LineTokenKind::RParen))
                    continue;

                int bodyOpen = -1;
                int k = c + 1;
                for (; k < n && k < c + 250; ++k) {
                    const FTok &tk = mToks[k];
                    if (tk.kind == kK(LineTokenKind::LBrace) && (tk.role & RoleBlockBrace)) {
                        bodyOpen = k;
                        break;
                    }
                    if ((tk.kind == kK(LineTokenKind::LParen) || tk.kind == kK(LineTokenKind::LBracket)
                         || tk.kind == kK(LineTokenKind::LBrace)) && tk.match > k) {
                        k = tk.match;
                        continue;
                    }
                    if (tk.kind == kK(LineTokenKind::Semicolon)) {
                        bodyOpen = k;
                        break;
                    }
                }
                if (bodyOpen < 0 && k >= n)
                    bodyOpen = n;
                if (bodyOpen < 0 || !inRangeSpan(beforeColon, std::min(bodyOpen, n - 1)))
                    continue;

                QVector<int> commas;
                for (int k = c + 1; k < bodyOpen; ++k) {
                    const FTok &tk = mToks[k];
                    if ((tk.kind == kK(LineTokenKind::LParen) || tk.kind == kK(LineTokenKind::LBracket)
                         || tk.kind == kK(LineTokenKind::LBrace)) && tk.match > k) {
                        k = tk.match;
                        continue;
                    }
                    if (tk.sv == QLatin1String(","))
                        commas.append(k);
                }

                const CtorInitBreak mode = mOpt.ctorInitBreak;
                if (bodyOpen - beforeColon > 80)
                    continue;
                const int spanCount = bodyOpen - beforeColon;
                auto relIdx = [&](int tokIdx) { return tokIdx - beforeColon; };
                QVector<uint8_t> role(spanCount, 0); // 0 normal, 1 colon itself, 2 after colon, 3 after comma, 4 before comma
                role[relIdx(c)] = 1;
                for (int k : commas) {
                    const int ra = relIdx(k);
                    const int rb = relIdx(k - 1);
                    if (ra >= 0 && ra < spanCount) role[ra] = 3;
                    if (rb >= 0 && rb < spanCount && role[rb] == 0) role[rb] = 4;
                }
                for (int pi = beforeColon; pi <= bodyOpen - 2; ++pi) {
                    setInline(pi, inlineGap(pi));
                    const uint8_t r = role.value(relIdx(pi));
                    if (mode == CtorInitBreak::BeforeColon) {
                        if (pi == beforeColon)
                            setBlockAct(pi, ActNewlineCont);
                        else if (r == 3)
                            setBlockAct(pi, ActNewlineColonAlign);
                        else if (pi == c)
                            setInline(pi, QStringLiteral(" "));
                    } else if (mode == CtorInitBreak::BeforeComma) {
                        if (pi == beforeColon || r == 4)
                            setBlockAct(pi, ActNewlineCont);
                        else if (pi == c || r == 3)
                            setInline(pi, QStringLiteral(" "));
                    } else if (mode == CtorInitBreak::AfterColon) {
                        if (pi == beforeColon)
                            setInline(pi, QStringLiteral(" "));
                        else if (pi == c || r == 3)
                            setBlockAct(pi, ActNewlineCont);
                    }
                }
            }
        }

        // 4. Function definition return type break (between return type and declarator name).
        if (mOpt.breakAfterReturnType) {
            for (int open = 0; open < n; ++open) {
                const FTok &ot = mToks[open];
                if (ot.kind != kK(LineTokenKind::LBrace) || !(ot.role & RoleBlockBrace)
                        || ot.bcat != BraceCat::Function || ot.match <= open)
                    continue;
                int k = open - 1, openP = -1, guard = 0;
                while (k >= 0 && guard++ < 24) {
                    if (mToks[k].kind == kK(LineTokenKind::RParen) && mToks[k].match >= 0) {
                        const int op = mToks[k].match;
                        if (op > 0 && mToks[op - 1].sv == QLatin1String("noexcept")) {
                            k = op - 2;
                            continue;
                        }
                        openP = op;
                        break;
                    }
                    if (mToks[k].type == kT(TokenType::Keyword)) {
                        --k;
                        continue;
                    }
                    break;
                }
                if (openP < 1)
                    continue;
                int fnStart = openP - 1;
                if (mToks[fnStart].type != kT(TokenType::Identifier)
                        && mToks[fnStart].sv != QLatin1String("operator")
                        && !mToks[fnStart].sv.startsWith(QLatin1String("operator")))
                    continue;
                while (fnStart - 2 >= 0 && mToks[fnStart - 1].sv == QLatin1String("::"))
                    fnStart -= 2;
                if (fnStart - 1 >= 0 && mToks[fnStart - 1].sv == QLatin1String("~"))
                    --fnStart;
                const int rtLast = fnStart - 1;
                if (rtLast < 0 || !inRangeSpan(rtLast, open))
                    continue;
                const QStringView beforeSv = mToks[rtLast].sv;
                if (beforeSv == QLatin1String(";") || beforeSv == QLatin1String("{")
                        || beforeSv == QLatin1String("}") || beforeSv == QLatin1String(":")
                        || isAccessWord(beforeSv))
                    continue;
                setBlockAct(rtLast, ActNewlineBlock);
            }
        }

        // 5. Blank line before access labels.
        if (mOpt.accessBlankBefore != AccessBlankBefore::Keep) {
            for (int i = 1; i + 1 < n; ++i) {
                if (!isAccessWord(mToks[i].sv) || mToks[i + 1].kind != kK(LineTokenKind::Colon))
                    continue;
                const int pi = i - 1;
                if (!inRangeSpan(pi, i))
                    continue;
                if (mToks[pi].kind == kK(LineTokenKind::LBrace) && (mToks[pi].role & RoleBlockBrace))
                    continue; // label directly after '{': never blank line before first label
                mPairAct[pi] = (mOpt.accessBlankBefore == AccessBlankBefore::BeforeEachExceptFirst)
                        ? ActBlank : ActNewlineBlock;
                mPairGap[pi].clear();
            }
        }
    }

    void computePpLineDepths()
    {
        mPpLineDepth.fill(0, int(mReq.lines.size()));
        int ppDepth = 0;
        for (int i = 0; i < mToks.size(); ++i) {
            const FTok &t = mToks[i];
            const bool firstOnLine = (i == 0 || mToks[i - 1].line != t.line);
            if (!firstOnLine || !t.dir || !t.sv.startsWith(QLatin1Char('#'))
                    || t.line < 0 || t.line >= mPpLineDepth.size())
                continue;
            QStringView rest = t.sv.mid(1);
            while (!rest.isEmpty()
                    && (rest.at(0) == QLatin1Char(' ') || rest.at(0) == QLatin1Char('\t')))
                rest = rest.mid(1);
            int klen = 0;
            while (klen < rest.size()
                    && (rest.at(klen).isLetterOrNumber() || rest.at(klen) == QLatin1Char('_')))
                ++klen;
            const QStringView kw = rest.left(klen);
            int lineDepth = ppDepth;
            if (kw == QLatin1String("if") || kw == QLatin1String("ifdef")
                    || kw == QLatin1String("ifndef")) {
                ++ppDepth;
            } else if (kw == QLatin1String("endif")) {
                ppDepth = std::max(0, ppDepth - 1);
                lineDepth = ppDepth;
            } else if (kw == QLatin1String("else") || kw == QLatin1String("elif")
                       || kw == QLatin1String("elifdef") || kw == QLatin1String("elifndef")) {
                lineDepth = std::max(0, ppDepth - 1);
            }
            mPpLineDepth[t.line] = lineDepth;
        }
    }

    int computeIndent(const QVector<Frame> &stack, StmtState, int i, int blockBase) const
    {
        const FTok &cur = mToks[i];
        if (i + 1 < mToks.size() && isAccessWord(cur.sv) && mToks[i + 1].kind == kK(LineTokenKind::Colon)) {
            int classIdx = -1;
            for (int k = int(stack.size()) - 1; k >= 0; --k) {
                if (stack[k].type == FrameType::Block && stack[k].bcat == BraceCat::Class) {
                    classIdx = k;
                    break;
                }
            }
            if (classIdx < 0) {
                for (int k = int(stack.size()) - 1; k >= 0; --k) {
                    if (stack[k].type == FrameType::Block) {
                        classIdx = k;
                        break;
                    }
                }
            }
            if (classIdx < 0)
                return std::max(0, blockBase + mOpt.accessModifierIndent);
            int classCol = 0;
            for (int k = 0; k < classIdx; ++k) {
                const FrameType ft = stack[k].type;
                if (ft == FrameType::Block || ft == FrameType::Switch || ft == FrameType::Single)
                    classCol += stack[k].baseIndent;
            }
            return std::max(0, classCol + mOpt.accessModifierIndent);
        }

        for (int k = stack.size() - 1; k >= 0; --k) {
            const Frame &f = stack[k];
            if (f.type == FrameType::Switch) {
                const int swBase = blockBase - f.baseIndent;
                if (cur.sv == QLatin1String("case") || cur.sv == QLatin1String("default"))
                    return std::max(0, swBase + (mOpt.indentSwitchCase ? mStep : 0));
                if (mOpt.indentSwitchCase)
                    return std::max(0, swBase + (f.inCase ? 2 * mStep : mStep));
                return std::max(0, swBase + mStep);
            }
            if (f.type == FrameType::Block || f.type == FrameType::Single)
                return blockBase;
            // Paren / Bracket / Init container is innermost
            if (cur.kind == kK(LineTokenKind::RParen) || cur.kind == kK(LineTokenKind::RBracket)) {
                if (cur.match == f.openTok)
                    return mOpt.alignAfterOpenBracket ? f.openCol : blockBase;
            }
            if (mOpt.alignAfterOpenBracket && f.alignCol >= 0)
                return f.alignCol;
            return blockBase + mContIndent;
        }
        return blockBase;
    }

    int computeContinuationIndent(const QVector<Frame> &stack, int i) const
    {
        const int blockBase = lineBlockBase(stack);
        for (int k = stack.size() - 1; k >= 0; --k) {
            const Frame &f = stack[k];
            if (f.type == FrameType::Paren || f.type == FrameType::Bracket || f.type == FrameType::Init) {
                if (mOpt.alignAfterOpenBracket && f.alignCol >= 0)
                    return f.alignCol;
                break;
            }
        }
        return blockBase + mContIndent;
    }

    int baseStepForCat(BraceCat c) const
    {
        if (c == BraceCat::Namespace)
            return mOpt.indentNamespaces ? mStep : 0;
        if (c == BraceCat::Class)
            return mOpt.indentClasses ? mStep : 0;
        return mStep;
    }

    SpaceDecision newlineWithCols(int cols) const
    {
        return SpaceDecision{true, QStringLiteral("\n") + indentString(cols)};
    }

    BraceWrap wrapForCat(BraceCat c) const
    {
        switch (c) {
        case BraceCat::Function: return mOpt.braceWrap.function;
        case BraceCat::Control: return mOpt.braceWrap.control;
        case BraceCat::Namespace: return mOpt.braceWrap.namespace_;
        case BraceCat::Extern: return mOpt.braceWrap.extern_;
        case BraceCat::Class: return mOpt.braceWrap.class_;
        case BraceCat::Enum: return mOpt.braceWrap.enum_;
        default: return mOpt.braceWrap.control;
        }
    }

    SpaceDecision decideBreak(int pi, int ci, const QVector<Frame> &, StmtState, int delimDepth) const
    {
        SpaceDecision keep;
        if (mOpt.preserveBraces)
            return keep;
        const FTok &p = mToks[pi];
        const FTok &c = mToks[ci];
        if (p.dir || c.dir || p.type == kT(TokenType::String) || c.type == kT(TokenType::String)
                || p.type == kT(TokenType::Character) || c.type == kT(TokenType::Character)
                || p.type == kT(TokenType::Comment) || c.type == kT(TokenType::Comment))
            return keep;

        auto brk = []() { return SpaceDecision{true, QStringLiteral("\n")}; };
        auto joinSp = []() { return SpaceDecision{true, QStringLiteral(" ")}; };
        auto join0 = []() { return SpaceDecision{true, QString()}; };

        if (c.kind == kK(LineTokenKind::LBrace) && (c.role & RoleBlockBrace)) {
            return wrapForCat(c.bcat) == BraceWrap::Attach ? joinSp() : brk();
        }
        if (p.kind == kK(LineTokenKind::LBrace) && (p.role & RoleBlockBrace)) {
            return brk();
        }
        if (c.kind == kK(LineTokenKind::RBrace)) {
            if (c.match >= 0 && (mToks[c.match].role & RoleBlockBrace)) {
                return brk();
            }
        }
        if (c.kind == kK(LineTokenKind::Else)) {
            return mOpt.braceWrap.else_ == BraceWrap::Attach ? joinSp() : brk();
        }
        if (c.sv == QLatin1String("catch")) {
            return mOpt.braceWrap.catch_ == BraceWrap::Attach ? joinSp() : brk();
        }
        if (p.kind == kK(LineTokenKind::RBrace) && p.match >= 0 && (mToks[p.match].role & RoleBlockBrace)) {
            if (c.kind == kK(LineTokenKind::Semicolon) || c.kind == kK(LineTokenKind::Comma)
                    || c.kind == kK(LineTokenKind::RParen) || c.kind == kK(LineTokenKind::RBracket)) {
                return join0();
            }
            if (c.sv == QLatin1String("while") || c.kind == kK(LineTokenKind::While))
                return joinSp();
        }
        return keep;
    }

    SpaceDecision makeNoSpace(const FTok &p, const FTok &c) const
    {
        if (!canNoSpace(p, c))
            return SpaceDecision{true, QStringLiteral(" ")};
        return SpaceDecision{true, QString()};
    }
    static SpaceDecision makeSpace() { return SpaceDecision{true, QStringLiteral(" ")}; }
    static SpaceDecision makeKeep() { return SpaceDecision{}; }

    SpaceDecision spacingForMode(SpaceMode mode, const FTok &p, const FTok &c) const
    {
        if (mode == SpaceMode::Keep)
            return makeKeep();
        if (mode == SpaceMode::Space)
            return makeSpace();
        return makeNoSpace(p, c);
    }

    SpaceDecision decideInline(int pi, int ci, int ternary, const QVector<Frame> &stack,
                               StmtState stmt, int curColApprox, int) const
    {
        const FTok &p = mToks[pi];
        const FTok &c = mToks[ci];
        if (p.dir || c.dir)
            return makeKeep();

        if (p.type == kT(TokenType::Comment) && c.type == kT(TokenType::Comment))
            return makeKeep();
        if (p.type == kT(TokenType::Comment) || c.type == kT(TokenType::Comment))
            return makeSpace();

        if (mOpt.reflowMode == ReflowMode::ReflowToColumnLimit && mOpt.columnLimit > 0
                && curColApprox > mOpt.columnLimit) {
            bool doBreak = false;
            if (mOpt.breakBeforeBinaryOperators)
                doBreak = isBinarySymbolOp(c) && !(c.role & (RolePointer | RoleUnary))
                        && p.kind != kK(LineTokenKind::LParen);
            else
                doBreak = (p.kind == kK(LineTokenKind::Comma) || isBinarySymbolOp(p));
            if (doBreak) {
                const int contCols = computeContinuationIndent(stack, ci);
                QString ws = QStringLiteral("\n") + indentString(contCols);
                return SpaceDecision{true, ws};
            }
        }

        if (!mOpt.preserveBraces) {
            if (c.kind == kK(LineTokenKind::LBrace) && (c.role & RoleBlockBrace)) {
                if (wrapForCat(c.bcat) == BraceWrap::Break)
                    return newlineWithCols(computeIndent(stack, stmt, ci, lineBlockBase(stack)));
                return makeSpace();
            }
            if (p.kind == kK(LineTokenKind::LBrace) && (p.role & RoleBlockBrace)) {
                return newlineWithCols(computeIndent(stack, stmt, ci, lineBlockBase(stack)));
            }
            if (c.kind == kK(LineTokenKind::RBrace) && c.match >= 0
                    && (mToks[c.match].role & RoleBlockBrace)) {
                return newlineWithCols(computeIndent(stack, stmt, ci, lineBlockBase(stack)));
            }
            if (p.kind == kK(LineTokenKind::RBrace) && p.match >= 0
                    && (mToks[p.match].role & RoleBlockBrace)) {
                if (c.kind == kK(LineTokenKind::Else)) {
                    return mOpt.braceWrap.else_ == BraceWrap::Attach
                            ? makeSpace() : newlineWithCols(lineBlockBase(stack));
                }
                if (c.sv == QLatin1String("catch")) {
                    return mOpt.braceWrap.catch_ == BraceWrap::Attach
                            ? makeSpace() : newlineWithCols(lineBlockBase(stack));
                }
                if (c.sv == QLatin1String("while"))
                    return makeSpace();
            }
        }

        if (c.role & RolePostfix)
            return makeNoSpace(p, c);
        if (p.kind == kK(LineTokenKind::LBrace) && c.kind == kK(LineTokenKind::RBrace))
            return makeNoSpace(p, c);
        if (c.kind == kK(LineTokenKind::Semicolon)) {
            if (p.kind == kK(LineTokenKind::LParen))
                return makeSpace();
            return makeNoSpace(p, c);
        }
        if (c.kind == kK(LineTokenKind::Comma) || c.kind == kK(LineTokenKind::RParen)
                || c.kind == kK(LineTokenKind::RBracket)) {
            if (c.kind == kK(LineTokenKind::RParen) && p.kind != kK(LineTokenKind::LParen)
                    && mOpt.spaceInsideParens != SpaceMode::NoSpace)
                return spacingForMode(mOpt.spaceInsideParens, p, c);
            return makeNoSpace(p, c);
        }
        if (c.kind == kK(LineTokenKind::RBrace)) {
            if (c.match >= 0 && (mToks[c.match].role & RoleInitBrace))
                return spacingForMode(mOpt.spaceInsideInitBrace, p, c);
            return makeSpace();
        }

        if (p.sv == QLatin1String("::") || c.sv == QLatin1String("::")
                || p.sv == QLatin1String(".") || c.sv == QLatin1String(".")
                || p.sv == QLatin1String("->") || c.sv == QLatin1String("->")) {
            return makeNoSpace(p, c);
        }

        if (c.role & RoleTemplate) {
            if (c.sv == QLatin1String("<")) {
                if (p.sv == QLatin1String("template"))
                    return makeSpace();
                return makeNoSpace(p, c);
            }
            return makeNoSpace(p, c);
        }
        if ((p.role & RoleTemplate) && !(c.role & RolePointer)) {
            if (p.sv == QLatin1String("<"))
                return makeNoSpace(p, c);
            if (c.sv == QLatin1String(">") || c.kind == kK(LineTokenKind::LParen)
                    || c.sv == QLatin1String("::"))
                return makeNoSpace(p, c);
            if (c.type == kT(TokenType::Identifier) || c.type == kT(TokenType::Keyword))
                return makeSpace();
            return makeNoSpace(p, c);
        }

        if (c.kind == kK(LineTokenKind::Colon)) {
            if (ternary > 0)
                return makeSpace();
            if (c.labelColon)
                return makeNoSpace(p, c);
            return makeSpace();
        }
        if (p.kind == kK(LineTokenKind::Colon))
            return makeSpace();

        if (p.kind == kK(LineTokenKind::Comma))
            return spacingForMode(mOpt.spaceAfterComma, p, c);

        if ((p.role & RolePointer) || (c.role & RolePointer)) {
            if ((p.role & RolePointer) && (c.role & RolePointer))
                return makeNoSpace(p, c);
            if (c.role & RolePointer) {
                if (p.kind == kK(LineTokenKind::LParen) || p.kind == kK(LineTokenKind::LBracket))
                    return makeNoSpace(p, c);
                return mOpt.pointerAlignment == PointerAlign::LeftStar ? makeNoSpace(p, c) : makeSpace();
            }
            if (c.kind == kK(LineTokenKind::RParen) || c.kind == kK(LineTokenKind::Comma)
                    || c.kind == kK(LineTokenKind::Semicolon))
                return makeNoSpace(p, c);
            return mOpt.pointerAlignment == PointerAlign::RightStar ? makeNoSpace(p, c) : makeSpace();
        }

        if (p.role & RoleUnary)
            return makeNoSpace(p, c);

        if (isBinarySymbolOp(p) || isBinarySymbolOp(c))
            return spacingForMode(mOpt.spaceAroundBinaryOps, p, c);

        if (p.sv == QLatin1String("?") || c.sv == QLatin1String("?"))
            return makeSpace();

        if (c.kind == kK(LineTokenKind::LBrace)) {
            if (c.role & RoleInitBrace) {
                if (mOpt.spaceBeforeInitListBrace == SpaceMode::Keep)
                    return makeKeep();
                if (p.kind == kK(LineTokenKind::LParen) || p.kind == kK(LineTokenKind::LBracket)
                        || p.kind == kK(LineTokenKind::Comma))
                    return makeNoSpace(p, c);
                return mOpt.spaceBeforeInitListBrace == SpaceMode::Space
                        ? makeSpace() : makeNoSpace(p, c);
            }
            return makeSpace();
        }
        if (p.kind == kK(LineTokenKind::LBrace)) {
            if (p.role & RoleInitBrace)
                return spacingForMode(mOpt.spaceInsideInitBrace, p, c);
            return makeSpace();
        }

        if (p.kind == kK(LineTokenKind::LParen) || p.kind == kK(LineTokenKind::LBracket)) {
            if (p.kind == kK(LineTokenKind::LParen) && mOpt.spaceInsideParens != SpaceMode::NoSpace)
                return spacingForMode(mOpt.spaceInsideParens, p, c);
            return makeNoSpace(p, c);
        }
        if (c.kind == kK(LineTokenKind::LParen)) {
            if (p.kind == kK(LineTokenKind::If) || p.kind == kK(LineTokenKind::For)
                    || p.kind == kK(LineTokenKind::While) || p.kind == kK(LineTokenKind::Catch)
                    || p.sv == QLatin1String("switch")) {
                return spacingForMode(mOpt.spaceBeforeParenControl, p, c);
            }
            if (p.type == kT(TokenType::Identifier) || p.kind == kK(LineTokenKind::RParen)
                    || p.kind == kK(LineTokenKind::RBracket) || p.sv == QLatin1String(">")) {
                return makeNoSpace(p, c);
            }
            if (p.type == kT(TokenType::Keyword)) {
                if (p.sv == QLatin1String("return") || p.sv == QLatin1String("throw"))
                    return makeSpace();
                return makeNoSpace(p, c);
            }
            return makeSpace();
        }
        if (c.kind == kK(LineTokenKind::LBracket)) {
            if (p.type == kT(TokenType::Identifier) || p.type == kT(TokenType::Number)
                    || p.kind == kK(LineTokenKind::RParen) || p.kind == kK(LineTokenKind::RBracket)) {
                return makeNoSpace(p, c);
            }
        }

        return makeSpace();
    }

    QString indentString(int cols) const
    {
        cols = std::max(0, cols);
        if (mOpt.useTabs) {
            const int t = std::max(1, mTabW);
            return QString(cols / t, QLatin1Char('\t')) + QString(cols % t, QLatin1Char(' '));
        }
        return QString(cols, QLatin1Char(' '));
    }

    void postContext(QVector<Frame> &stack, StmtState &stmt, int &delimDepth, int &ternary,
                     int i, int curStartOutCol) const
    {
        const FTok &cur = mToks[i];
        if (cur.kind == kK(LineTokenKind::LParen)) {
            Frame f;
            f.type = FrameType::Paren;
            f.openTok = i;
            f.openCol = curStartOutCol;
            f.alignCol = -1;
            stack.append(f);
            ++delimDepth;
            stmt = StmtState::InExpr;
        } else if (cur.kind == kK(LineTokenKind::LBracket)) {
            Frame f;
            f.type = FrameType::Bracket;
            f.openTok = i;
            f.openCol = curStartOutCol;
            f.alignCol = -1;
            stack.append(f);
            ++delimDepth;
            stmt = StmtState::InExpr;
        } else if (cur.kind == kK(LineTokenKind::LBrace)) {
            if (cur.role & RoleInitBrace) {
                Frame f;
                f.type = FrameType::Init;
                f.openTok = i;
                f.openCol = curStartOutCol;
                f.alignCol = -1;
                stack.append(f);
                stmt = StmtState::InExpr;
            } else {
                Frame f;
                f.type = FrameType::Block;
                f.bcat = cur.bcat;
                f.openTok = i;
                f.openCol = curStartOutCol;
                f.delimDepth = delimDepth;
                f.baseIndent = baseStepForCat(cur.bcat);
                // detect switch body from keyword preceding header
                if (cur.bcat == BraceCat::Control) {
                    int seg = i - 1;
                    bool sawSwitch = false;
                    while (seg >= 0 && mToks[seg].kind != kK(LineTokenKind::Semicolon)
                           && mToks[seg].kind != kK(LineTokenKind::LBrace)
                           && mToks[seg].kind != kK(LineTokenKind::RBrace)) {
                        if (mToks[seg].sv == QLatin1String("switch")) {
                            sawSwitch = true;
                            break;
                        }
                        --seg;
                    }
                    if (sawSwitch)
                        f.type = FrameType::Switch;
                }
                stack.append(f);
                stmt = StmtState::Start;
            }
        } else if (cur.kind == kK(LineTokenKind::RParen) || cur.kind == kK(LineTokenKind::RBracket)) {
            const int matchOpen = cur.match;
            for (int k = stack.size() - 1; k >= 0; --k) {
                if (stack[k].openTok == matchOpen) {
                    stack.resize(k);
                    break;
                }
            }
            delimDepth = std::max(0, delimDepth - 1);
            if (cur.kind == kK(LineTokenKind::RParen)) {
                stmt = (matchOpen >= 0 && mToks[matchOpen].parenCtrl != 0)
                        ? StmtState::AfterCondParen : StmtState::InExpr;
            } else {
                stmt = StmtState::InExpr;
            }
        } else if (cur.kind == kK(LineTokenKind::RBrace)) {
            stmt = StmtState::AfterBlockClose;
        } else if (cur.kind == kK(LineTokenKind::Semicolon)) {
            if (delimDepth == 0) {
                for (int k = stack.size() - 1; k >= 0; --k) {
                    if (stack[k].type == FrameType::Single && stack[k].delimDepth == delimDepth)
                        stack.remove(k);
                }
                stmt = StmtState::Start;
            } else {
                stmt = StmtState::InExpr;
            }
        } else if (cur.kind == kK(LineTokenKind::Colon) && cur.labelColon) {
            for (int k = stack.size() - 1; k >= 0; --k) {
                if (stack[k].type == FrameType::Switch) {
                    stack[k].inCase = true;
                    break;
                }
                if (stack[k].type == FrameType::Block)
                    break;
            }
            stmt = StmtState::Start;
        } else if (cur.kind == kK(LineTokenKind::Else) || cur.sv == QLatin1String("else")) {
            stmt = StmtState::AfterCondParen;
        } else if (cur.sv == QLatin1String("case") || cur.sv == QLatin1String("default")) {
            stmt = StmtState::InExpr;
        } else if (cur.type == kT(TokenType::Symbol) || cur.type == kT(TokenType::Identifier)
                   || cur.type == kT(TokenType::Number) || cur.type == kT(TokenType::Keyword)) {
            if (stmt == StmtState::AfterBlockClose && cur.sv != QLatin1String("else"))
                stmt = StmtState::InExpr;
            else if (stmt != StmtState::AfterBlockClose)
                stmt = StmtState::InExpr;
        }

        if (cur.sv == QLatin1String("?"))
            ternary++;
        else if (cur.sv == QLatin1String(":") && ternary > 0)
            ternary--;
        if (cur.kind == kK(LineTokenKind::Semicolon) && delimDepth == 0)
            ternary = 0;
    }
};

QVector<int> buildIncompletePrefix(const QVector<LineTokensInput> &lines)
{
    QVector<int> p(lines.size() + 1, 0);
    for (int i = 0; i < lines.size(); ++i)
        p[i + 1] = p[i] + (lines[i].tokensComplete ? 0 : 1);
    return p;
}

} // namespace

namespace {

void applyConsecutiveAssignAlignment(const FormatRequest &req, QVector<TextReplacement> &edits)
{
    const int lineCount = req.lines.size();
    if (lineCount < 2)
        return;

    QVector<qint64> origPrefix(lineCount + 1, 0);
    for (int i = 0; i < lineCount; ++i)
        origPrefix[i + 1] = origPrefix[i] + req.lines[i].text.size() + 1;

    const QString outJoined = applyReplacementsToLines(req.lines, edits);
    const QStringList outLines = outJoined.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
    QVector<qint64> outPrefix(outLines.size() + 1, 0);
    for (int i = 0; i < outLines.size(); ++i)
        outPrefix[i + 1] = outPrefix[i] + outLines[i].size() + 1;

    const int tabW = std::max(1, req.options.tabWidth);
    auto mapOff = [&](qint64 off) -> qint64 {
        qint64 curOrig = 0, outPos = 0;
        for (const TextReplacement &r : edits) {
            const qint64 a = origPrefix[r.from.line] + r.from.ch;
            const qint64 b = origPrefix[r.to.line] + r.to.ch;
            if (b < off || (b == off && a < b)) {
                outPos += (a - curOrig) + r.newText.size();
                curOrig = b;
            } else {
                break;
            }
        }
        return outPos + (off - curOrig);
    };
    auto displayColAt = [&](qint64 outOff) -> int {
        outOff = qBound<qint64>(0, outOff, outPrefix.last());
        int ln = int(std::upper_bound(outPrefix.constBegin(), outPrefix.constEnd(), outOff)
                     - outPrefix.constBegin()) - 1;
        ln = qBound(0, ln, int(outLines.size()) - 1);
        int col = 0;
        const int chars = int(qBound<qint64>(0, outOff - outPrefix[ln], outLines[ln].size()));
        for (int i = 0; i < chars; ++i) {
            if (outLines[ln].at(i) == QLatin1Char('\t'))
                col += tabW - (col % tabW);
            else
                ++col;
        }
        return col;
    };

    auto outLineOf = [&](qint64 outOff) -> int {
        outOff = qBound<qint64>(0, outOff, outPrefix.last());
        int ln = int(std::upper_bound(outPrefix.constBegin(), outPrefix.constEnd(), outOff)
                     - outPrefix.constBegin()) - 1;
        return qBound(0, ln, int(outLines.size()) - 1);
    };

    const int r0 = (req.lineRange.endLine < req.lineRange.startLine)
            ? 0 : std::max(0, req.lineRange.startLine);
    const int r1 = (req.lineRange.endLine < req.lineRange.startLine)
            ? lineCount - 1 : std::min(lineCount - 1, req.lineRange.endLine);

    struct Cand {
        bool valid = false;
        int prevEnd = 0;   // local offset on this line
        int eqStart = 0;   // local offset on this line
        bool blockEdge = false;
        int depthStart = 0;
        int eqOutLine = -1;
    };
    QVector<Cand> cands(lineCount);
    int braceDepth = 0;
    for (int l = 0; l < lineCount; ++l) {
        const int depthAtLineStart = braceDepth;
        const LineTokensInput &in = req.lines[l];
        struct Tok { int pos = 0; int end = 0; uint8_t type = 0; QStringView sv; };
        QVector<Tok> ts;
        for (int ti = 0; ti < in.tokens.size(); ++ti) {
            const auto &lt = in.tokens.at(ti);
            if (lt.tokenType() == uint8_t(QSynedit::TokenType::Space))
                continue;
            const int end = (ti + 1 < in.tokens.size())
                    ? in.tokens.at(ti + 1).pos : int(in.text.size());
            if (lt.pos < 0 || end < lt.pos || end > in.text.size())
                continue;
            Tok t;
            t.pos = lt.pos;
            t.end = end;
            t.type = lt.tokenType();
            t.sv = QStringView(in.text.constData() + t.pos, t.end - t.pos);
            ts.append(t);
        }
        for (const Tok &t : ts) {
            if (t.sv == QLatin1String("{")) ++braceDepth;
            else if (t.sv == QLatin1String("}")) --braceDepth;
        }
        if (!in.tokensComplete || ts.isEmpty() || l < r0 || l > r1)
            continue;
        if (ts.first().type == uint8_t(QSynedit::TokenType::Preprocessor)
                || ts.first().type == uint8_t(QSynedit::TokenType::Comment)
                || in.text.trimmed().startsWith(QLatin1Char('#')))
            continue;

        Cand c;
        c.depthStart = depthAtLineStart;
        c.blockEdge = (ts.first().sv == QLatin1String("{") || ts.last().sv == QLatin1String("}"));
        int parenDepth = 0, eqCount = 0, eqK = -1;
        for (int k = 0; k < ts.size(); ++k) {
            const QStringView s = ts[k].sv;
            if (s == QLatin1String("(") || s == QLatin1String("[") || s == QLatin1String("{"))
                ++parenDepth;
            else if (s == QLatin1String(")") || s == QLatin1String("]") || s == QLatin1String("}"))
                parenDepth = std::max(0, parenDepth - 1);
            else if (parenDepth == 0 && s == QLatin1String("=")
                     && ts[k].type == uint8_t(QSynedit::TokenType::Symbol)) {
                ++eqCount;
                eqK = k;
            }
        }
        if (eqCount != 1 || eqK <= 0 || eqK + 1 >= ts.size())
            continue;
        const QStringView prevSv = ts[eqK - 1].sv;
        if (ts[eqK - 1].type != uint8_t(QSynedit::TokenType::Identifier)
                && prevSv != QLatin1String(")") && prevSv != QLatin1String("]"))
            continue;
        if (ts[eqK + 1].sv == QLatin1String("default") || ts[eqK + 1].sv == QLatin1String("delete"))
            continue;
        const int prevEnd = ts[eqK - 1].end;
        const int eqStart = ts[eqK].pos;
        if (eqStart < prevEnd || !isHorizontalWs(in.text, prevEnd, eqStart))
            continue;
        c.valid = true;
        c.prevEnd = prevEnd;
        c.eqStart = eqStart;
        cands[l] = c;
    }

    // Compute every candidate line's LHS end column from the ORIGINAL Phase-1 edits and
    // ORIGINAL output snapshot before mutating any edits for padding.
    QVector<int> baseLhsCol(lineCount, -1);
    for (int l = 0; l < lineCount; ++l) {
        if (!cands[l].valid)
            continue;
        const qint64 lhsOut = mapOff(origPrefix[l] + cands[l].prevEnd);
        const qint64 eqOut = mapOff(origPrefix[l] + cands[l].eqStart);
        // Align only candidates whose '=' and its LHS end stay on the same output line
        // after Phase-1 edits (e.g. short-function Merge joined input lines onto one line).
        if (outLineOf(lhsOut) == outLineOf(eqOut)) {
            baseLhsCol[l] = displayColAt(lhsOut);
            cands[l].eqOutLine = outLineOf(eqOut);
        } else {
            cands[l].valid = false;
        }
    }

    QVector<int> group; // line indices
    auto flushGroup = [&]() {
        if (group.size() < 2) {
            group.clear();
            return;
        }
        QVector<int> lhsCols;
        for (int l : group)
            lhsCols.append(baseLhsCol[l]);
        int target = 0;
        for (int col : lhsCols)
            target = std::max(target, col + 1);
        for (int i = 0; i < group.size(); ++i) {
            const int l = group[i];
            const int gaLine = cands[l].prevEnd, gbLine = cands[l].eqStart;
            const qint64 ga = origPrefix[l] + gaLine;
            const qint64 gb = origPrefix[l] + gbLine;
            const QString want(target - lhsCols[i], QLatin1Char(' '));
            bool merged = false;
            int insertIdx = int(edits.size());
            for (int ei = 0; ei < edits.size(); ++ei) {
                const qint64 a = origPrefix[edits[ei].from.line] + edits[ei].from.ch;
                const qint64 b = origPrefix[edits[ei].to.line] + edits[ei].to.ch;
                if (a == ga && b == gb) {
                    edits[ei].newText = want;
                    merged = true;
                    break;
                }
                if (a >= gb) {
                    insertIdx = ei;
                    break;
                }
            }
            if (!merged) {
                // Only insert when no existing edit overlaps (ga, gb).
                bool freeGap = true;
                for (const TextReplacement &r : edits) {
                    const qint64 a = origPrefix[r.from.line] + r.from.ch;
                    const qint64 b = origPrefix[r.to.line] + r.to.ch;
                    if (b > ga && a < gb) { freeGap = false; break; }
                }
                if (freeGap) {
                    const TextReplacement nr{CharPos(gaLine, l), CharPos(gbLine, l), want};
                    if (insertIdx < 0 || insertIdx > edits.size())
                        insertIdx = int(edits.size());
                    edits.insert(insertIdx, nr);
                }
            }
        }
        group.clear();
    };

    for (int l = 0; l < lineCount; ++l) {
        if (cands[l].valid) {
            const bool contPrev = !group.isEmpty()
                    && cands[group.last()].eqOutLine + 1 == cands[l].eqOutLine
                    && cands[group.last()].depthStart == cands[l].depthStart
                    && !cands[l].blockEdge
                    && !cands[group.last()].blockEdge;
            if (!contPrev)
                flushGroup();
            group.append(l);
        } else {
            flushGroup();
        }
    }
    flushGroup();
}

} // namespace

QVector<TextReplacement> formatLines(const FormatRequest &req)
{
    const QVector<int> incompPrefix = buildIncompletePrefix(req.lines);
    BatchFSM fsm(req, incompPrefix);
    QVector<TextReplacement> edits = fsm.run();
    if (req.options.alignConsecutiveAssignments)
        applyConsecutiveAssignAlignment(req, edits);
    return edits;
}

QVector<LineTokensInput> scanTextForFormat(const QString &text)
{
    const QStringList parts = text.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
    QVector<LineTokensInput> result(parts.size());
    QSynedit::CppSyntaxer syn;
    for (int i = 0; i < parts.size(); ++i) {
        const QString &line = parts.at(i);
        syn.setLine(i, line, size_t(i) + 1);
        LineTokensInput in;
        in.text = line;
        in.tokensComplete = true;
        int expectedPos = 0;
        while (!syn.eol()) {
            int pos = 0, len = 0;
            const QSynedit::TokenScanMeta meta = syn.currentCacheTokenMeta(pos, len);
            if (len == 0) {
                syn.next();
                continue;
            }
            if (pos != expectedPos || pos + len > line.size()
                    || meta.attrSlot < 0 || meta.attrSlot > 255
                    || !syn.hasAttributeSlot(meta.attrSlot)) {
                in.tokensComplete = false;
            }
            in.tokens.append(QSynedit::LineToken::fromScanMeta(pos, meta));
            expectedPos = pos + len;
            syn.next();
        }
        if (expectedPos != line.size())
            in.tokensComplete = false;
        result[i] = in;
    }
    return result;
}

QString applyReplacementsToLines(const QVector<LineTokensInput> &lines,
                                const QVector<TextReplacement> &edits)
{
    QStringList list;
    list.reserve(lines.size());
    for (const LineTokensInput &in : lines)
        list.append(in.text);
    const QString joined = list.join(QStringLiteral("\n"));
    QVector<qint64> prefix(lines.size() + 1, 0);
    for (int i = 0; i < lines.size(); ++i)
        prefix[i + 1] = prefix[i] + lines[i].text.size() + 1;

    QString out;
    out.reserve(joined.size());
    qint64 cursor = 0;
    for (const TextReplacement &r : edits) {
        if (r.from.line < 0 || r.to.line < 0 || r.from.line >= lines.size() || r.to.line >= lines.size())
            continue;
        const qint64 a = prefix[r.from.line] + r.from.ch;
        const qint64 b = prefix[r.to.line] + r.to.ch;
        if (a < cursor || b < a)
            continue;
        out.append(joined.mid(int(cursor), int(a - cursor)));
        out.append(r.newText);
        cursor = b;
    }
    out.append(joined.mid(int(cursor)));
    return out;
}

void applyIndentSettings(FormatOptions &opt, bool useTabs, int indentWidth, int tabWidth)
{
    opt.useTabs = useTabs;
    opt.tabWidth = std::max(1, tabWidth);
    opt.indentWidth = useTabs ? opt.tabWidth : std::max(1, indentWidth);
    opt.continuationIndent = opt.indentWidth;
}

FormatOptions FormatOptions::defaults()
{
    FormatOptions o;
    o.presetName = QStringLiteral("Red Panda");
    return o;
}

FormatOptions FormatOptions::presetLLVM()
{
    // Source: LLVM Coding Standards and llvm-project .clang-format / getLLVMStyle().
    FormatOptions o = defaults();
    o.presetName = QStringLiteral("LLVM");
    o.preserveBraces = false;
    o.pointerAlignment = PointerAlign::RightStar;
    o.indentSwitchCase = false;
    o.indentNamespaces = false;
    o.accessModifierIndent = 0;
    o.columnLimit = 80;
    o.preprocessorIndent = PreprocessorIndentMode::FlushLeft;
    o.shortFunctionRule = ShortLineRule::Merge;
    o.shortStatementRule = ShortStatementRule::Expand;
    return o;
}

FormatOptions FormatOptions::presetGoogle()
{
    // Source: Google C++ Style Guide and getGoogleStyle(LK_Cpp).
    FormatOptions o = presetLLVM();
    o.presetName = QStringLiteral("Google");
    o.indentSwitchCase = true;
    o.pointerAlignment = PointerAlign::LeftStar;
    o.accessModifierIndent = 1;
    o.shortFunctionRule = ShortLineRule::Merge;
    o.shortStatementRule = ShortStatementRule::MergeIfNoElse;
    return o;
}

FormatOptions FormatOptions::presetAllman()
{
    // Brace placement per Allman convention; namespace body indent is a convention (no official spec).
    FormatOptions o = defaults();
    o.presetName = QStringLiteral("Allman");
    o.preserveBraces = false;
    o.braceWrap.function = BraceWrap::Break;
    o.braceWrap.control = BraceWrap::Break;
    o.braceWrap.namespace_ = BraceWrap::Break;
    o.braceWrap.extern_ = BraceWrap::Break;
    o.braceWrap.class_ = BraceWrap::Break;
    o.braceWrap.enum_ = BraceWrap::Break;
    o.braceWrap.else_ = BraceWrap::Break;
    o.braceWrap.catch_ = BraceWrap::Break;
    o.indentClasses = true;
    o.indentNamespaces = true;
    return o;
}

FormatOptions FormatOptions::presetAttach()
{
    FormatOptions o = defaults();
    o.presetName = QStringLiteral("Attach");
    o.preserveBraces = false;
    o.indentNamespaces = true;
    return o;
}

FormatOptions FormatOptions::presetLinux()
{
    // Source: Linux kernel Documentation/process/coding-style.rst (C rules; function brace next
    // line, control/struct braces attached, 'case' aligned with 'switch', '*' by name, 80 cols).
    FormatOptions o = defaults();
    o.presetName = QStringLiteral("Linux");
    o.preserveBraces = false;
    o.braceWrap.function = BraceWrap::Break;
    o.braceWrap.control = BraceWrap::Attach;
    o.braceWrap.namespace_ = BraceWrap::Attach;
    o.braceWrap.extern_ = BraceWrap::Attach;
    o.braceWrap.class_ = BraceWrap::Attach;
    o.braceWrap.enum_ = BraceWrap::Attach;
    o.braceWrap.else_ = BraceWrap::Attach;
    o.braceWrap.catch_ = BraceWrap::Attach;
    o.pointerAlignment = PointerAlign::RightStar;
    o.indentSwitchCase = false;
    o.columnLimit = 80;
    o.preprocessorIndent = PreprocessorIndentMode::FlushLeft;
    return o;
}

FormatOptions FormatOptions::presetStroustrup()
{
    // Source: Bjarne Stroustrup's C++ Style and Technique FAQ layout example and BS_Stroustrup
    // (class/control braces attached, function brace next line, else/catch on new line, int* p).
    FormatOptions o = defaults();
    o.presetName = QStringLiteral("Stroustrup");
    o.preserveBraces = false;
    o.braceWrap.function = BraceWrap::Break;
    o.braceWrap.control = BraceWrap::Attach;
    o.braceWrap.namespace_ = BraceWrap::Attach;
    o.braceWrap.extern_ = BraceWrap::Attach;
    o.braceWrap.class_ = BraceWrap::Attach;
    o.braceWrap.enum_ = BraceWrap::Attach;
    o.braceWrap.else_ = BraceWrap::Break;
    o.braceWrap.catch_ = BraceWrap::Break;
    o.pointerAlignment = PointerAlign::LeftStar;
    return o;
}

FormatOptions FormatOptions::presetMozilla()
{
    // Source: current mozilla-firefox/firefox .clang-format (BasedOnStyle: Google + overrides).
    FormatOptions o = presetGoogle();
    o.presetName = QStringLiteral("Mozilla");
    o.columnLimit = 80;
    o.preprocessorIndent = PreprocessorIndentMode::AfterHash;
    return o;
}

FormatOptions FormatOptions::presetWebKit()
{
    // Source: WebKit Code Style Guidelines and official WebKit .clang-format
    // (note: official guide and .clang-format use NamespaceIndentation None, unlike clang's preset).
    FormatOptions o = defaults();
    o.presetName = QStringLiteral("WebKit");
    o.preserveBraces = false;
    o.braceWrap.function = BraceWrap::Break;
    o.braceWrap.control = BraceWrap::Attach;
    o.braceWrap.namespace_ = BraceWrap::Attach;
    o.braceWrap.extern_ = BraceWrap::Attach;
    o.braceWrap.class_ = BraceWrap::Attach;
    o.braceWrap.enum_ = BraceWrap::Attach;
    o.braceWrap.else_ = BraceWrap::Attach;
    o.braceWrap.catch_ = BraceWrap::Attach;
    o.pointerAlignment = PointerAlign::LeftStar;
    o.indentSwitchCase = false;
    o.indentNamespaces = false;
    o.accessModifierIndent = 0;
    o.columnLimit = 0;
    o.spaceBeforeInitListBrace = SpaceMode::Space;
    o.spaceInsideInitBrace = SpaceMode::Space;
    o.breakBeforeBinaryOperators = true;
    o.shortFunctionRule = ShortLineRule::Merge;
    o.shortStatementRule = ShortStatementRule::Expand;
    o.preprocessorIndent = PreprocessorIndentMode::FlushLeft;
    return o;
}

FormatOptions FormatOptions::presetMicrosoft()
{
    // Source: clang-format getMicrosoftStyle() (Allman-like breaks, 120 cols, PAS_Right,
    // IndentCaseLabels false, NI_None, AccessModifierOffset -2 on 4-wide body -> 2 cols from class).
    FormatOptions o = presetAllman();
    o.presetName = QStringLiteral("Microsoft");
    o.columnLimit = 120;
    o.spaceBeforeParenControl = SpaceMode::Space;
    o.pointerAlignment = PointerAlign::RightStar;
    o.indentSwitchCase = false;
    o.indentNamespaces = false;
    o.accessModifierIndent = 2;
    o.preprocessorIndent = PreprocessorIndentMode::FlushLeft;
    return o;
}


namespace {

HintBraceKind scopeKindToHint(StatementKind kind, bool &ok)
{
    ok = true;
    switch (kind) {
    case StatementKind::Namespace: return HintBraceKind::Namespace;
    case StatementKind::Class: return HintBraceKind::Class;
    case StatementKind::EnumType:
    case StatementKind::EnumClassType: return HintBraceKind::Enum;
    case StatementKind::Function:
    case StatementKind::Constructor:
    case StatementKind::Destructor:
    case StatementKind::OverloadedOperator:
    case StatementKind::LiteralOperator:
    case StatementKind::Lambda: return HintBraceKind::Function;
    case StatementKind::Block: return HintBraceKind::Control;
    default:
        ok = false;
        return HintBraceKind::Function;
    }
}

bool statementIsTypeDecl(StatementKind kind)
{
    return kind == StatementKind::Class || kind == StatementKind::Typedef
            || kind == StatementKind::EnumType || kind == StatementKind::EnumClassType;
}

bool statementIsValueDecl(StatementKind kind)
{
    return kind == StatementKind::Variable || kind == StatementKind::LocalVariable
            || kind == StatementKind::GlobalVariable || kind == StatementKind::Parameter;
}

QStringView tokenTextView(const LineTokensInput &in, const QSynedit::LineToken &lt, int nextIdx)
{
    const int n = in.tokens.size();
    const int end = (nextIdx < n) ? in.tokens.at(nextIdx).pos : int(in.text.size());
    if (lt.pos < 0 || end <= lt.pos || end > in.text.size())
        return QStringView();
    return QStringView(in.text.constData() + lt.pos, end - lt.pos);
}

} // namespace

void buildExprTypeHints(std::shared_ptr<CppParser> parser, const QString &fileName,
                        const QVector<LineTokensInput> &lines, int lineOffset,
                        const LineRange &range, SemanticHints &hints, int maxQueries)
{
    if (!parser || lines.isEmpty() || maxQueries <= 0)
        return;

    const int first = std::max(0, range.startLine);
    const int last = (range.endLine < range.startLine)
            ? int(lines.size()) - 1
            : std::min(int(lines.size()) - 1, range.endLine);
    if (last < first)
        return;

    int queries = 0;
    for (int l = first; l <= last && queries < maxQueries; ++l) {
        const LineTokensInput &in = lines.at(l);
        if (!in.tokensComplete)
            continue;
        QVector<int> nonSpace;
        nonSpace.reserve(in.tokens.size());
        for (int ti = 0; ti < in.tokens.size(); ++ti) {
            if (in.tokens.at(ti).tokenType() != uint8_t(TokenType::Space))
                nonSpace.append(ti);
        }

        PStatement scope;
        bool scopeLookedUp = false;
        QHash<QString, int> evalCache; // 1 = type, 2 = non-type value, 3 = unresolved

        for (int k = 1; k < nonSpace.size() && queries < maxQueries; ++k) {
            const int starTi = nonSpace.at(k);
            const auto &starTok = in.tokens.at(starTi);
            if (starTok.tokenType() != uint8_t(TokenType::Symbol))
                continue;
            const QStringView starSv = tokenTextView(in, starTok, starTi + 1);
            if (starSv != QLatin1String("*") && starSv != QLatin1String("&")
                    && starSv != QLatin1String("&&"))
                continue;

            const int prevK = k - 1;
            const auto &prevTok = in.tokens.at(nonSpace.at(prevK));
            if (prevTok.tokenType() != uint8_t(TokenType::Identifier))
                continue;

            if (prevK >= 1) {
                const int sepTi = nonSpace.at(prevK - 1);
                const QStringView sepSv = tokenTextView(in, in.tokens.at(sepTi), sepTi + 1);
                if (sepSv == QLatin1String(".") || sepSv == QLatin1String("->"))
                    continue;
            }

            QString qualText;
            int c = prevK;
            while (c >= 0) {
                const int ti = nonSpace.at(c);
                if (in.tokens.at(ti).tokenType() != uint8_t(TokenType::Identifier))
                    break;
                const QString seg = tokenTextView(in, in.tokens.at(ti), ti + 1).toString();
                qualText = qualText.isEmpty() ? seg : seg + QLatin1String("::") + qualText;
                if (c == 0 || qualText.size() > 512)
                    break;
                const int sepTi = nonSpace.at(c - 1);
                const QStringView sepSv = tokenTextView(in, in.tokens.at(sepTi), sepTi + 1);
                if (sepSv != QLatin1String("::"))
                    break;
                c -= 2;
            }
            if (qualText.isEmpty())
                continue;

            const qint64 key = hintKey(l, prevTok.pos);
            if (hints.identifierIsType.contains(key))
                continue;

            auto it = evalCache.constFind(qualText);
            if (it != evalCache.constEnd()) {
                if (it.value() != 3)
                    hints.identifierIsType.insert(key, it.value() == 1);
                continue;
            }

            if (!scopeLookedUp) {
                scopeLookedUp = true;
                scope = parser->findScopeStatement(fileName, lineOffset + l, int(in.text.size()));
            }

            ++queries;
            QStringList expr{qualText};
            const EvalResult res = parser->evalExpression(fileName, expr, scope);
            if (!res.isValid()) {
                evalCache.insert(qualText, 3);
                continue;
            }
            const bool isType = (res.kind == EvalStatementKind::Type);
            evalCache.insert(qualText, isType ? 1 : 2);
            hints.identifierIsType.insert(key, isType);
        }
    }
}

SemanticHints buildParserSemanticHints(std::shared_ptr<CppParser> parser,
                                       const QString &fileName,
                                       const QVector<LineTokensInput> &lines)
{
    SemanticHints hints;
    if (!parser || lines.isEmpty() || !parser->freeze())
        return hints;

    struct UnfreezeGuard {
        CppParser *p;
        ~UnfreezeGuard() { if (p) p->unFreeze(); }
    } guard{parser.get()};

    // Flat index of non-space tokens on complete lines plus bracket matching, so
    // parser ranges (which may be shifted or partial on syntax errors) are only
    // accepted when they match real tokens in the editor buffer.
    QVector<int> flatLine;
    QVector<int> flatCol;
    QVector<int> flatIdx;
    QVector<int> bracketMatch;
    for (int l = 0; l < lines.size(); ++l) {
        if (!lines[l].tokensComplete)
            continue;
        const auto &tks = lines[l].tokens;
        for (int ti = 0; ti < tks.size(); ++ti) {
            const auto &lt = tks.at(ti);
            if (lt.tokenType() == uint8_t(TokenType::Space))
                continue;
            flatLine.append(l);
            flatCol.append(lt.pos);
            flatIdx.append(ti);
        }
    }
    QVector<QVector<int>> lineToFlat(lines.size());
    for (int i = 0; i < flatLine.size(); ++i)
        lineToFlat[flatLine[i]].append(i);
    bracketMatch.fill(-1, flatLine.size());
    QVector<int> openStack;
    for (int i = 0; i < flatLine.size(); ++i) {
        const auto kind = static_cast<LineTokenKind>(
                lines[flatLine[i]].tokens[flatIdx[i]].kind());
        if (kind == LineTokenKind::LParen || kind == LineTokenKind::LBracket
                || kind == LineTokenKind::LBrace) {
            openStack.append(i);
        } else if (kind == LineTokenKind::RParen || kind == LineTokenKind::RBracket
                   || kind == LineTokenKind::RBrace) {
            if (openStack.isEmpty())
                continue;
            const int oi = openStack.constLast();
            const auto okind = static_cast<LineTokenKind>(
                    lines[flatLine[oi]].tokens[flatIdx[oi]].kind());
            const bool matchPair = (kind == LineTokenKind::RParen && okind == LineTokenKind::LParen)
                    || (kind == LineTokenKind::RBracket && okind == LineTokenKind::LBracket)
                    || (kind == LineTokenKind::RBrace && okind == LineTokenKind::LBrace);
            if (matchPair) {
                openStack.removeLast();
                bracketMatch[i] = oi;
                bracketMatch[oi] = i;
            }
        }
    }

    auto isBraceToken = [&](int fi) {
        return flatLine.value(fi, -1) >= 0
                && lines[flatLine[fi]].tokens[flatIdx[fi]].kind() == uint8_t(LineTokenKind::LBrace);
    };
    auto isCloseBraceToken = [&](int fi) {
        return flatLine.value(fi, -1) >= 0
                && lines[flatLine[fi]].tokens[flatIdx[fi]].kind() == uint8_t(LineTokenKind::RBrace);
    };
    auto isIdentToken = [&](int fi) {
        return flatLine.value(fi, -1) >= 0
                && lines[flatLine[fi]].tokens[flatIdx[fi]].tokenType() == uint8_t(TokenType::Identifier);
    };
    auto tokenViewAt = [&](int fi) -> QStringView {
        const int l = flatLine[fi];
        const auto &in = lines[l];
        const int ti = flatIdx[fi];
        return tokenTextView(in, in.tokens.at(ti), ti + 1);
    };

    // Nearest identifier token with matching text on a line; col < 0 disables proximity.
    auto findIdentNear = [&](int l, int col, const QString &text) -> int {
        if (l < 0 || l >= lines.size() || !lines[l].tokensComplete || text.isEmpty())
            return -1;
        int best = -1;
        int bestDist = 0x7fffffff;
        for (int i : lineToFlat[l]) {
            if (!isIdentToken(i))
                continue;
            if (tokenViewAt(i) != QStringView(text))
                continue;
            const int d = (col >= 0) ? std::abs(flatCol[i] - col) : 0;
            if (d < bestDist) {
                bestDist = d;
                best = i;
                if (d == 0)
                    break;
            }
        }
        return best;
    };

    // Walk back from a declarator name over *, &, const, volatile and :: qualifiers
    // to mark the type identifier(s), e.g. A in "A*B;" or ns::A in "ns::A *x".
    auto markTypeBeforeDeclarator = [&](int nameFi) {
        if (nameFi < 0)
            return;
        const int line = flatLine[nameFi];
        int j = nameFi - 1;
        int scanned = 0;
        while (j >= 0 && flatLine[j] == line && scanned < 24) {
            if (isIdentToken(j)) {
                hints.identifierIsType.insert(hintKey(flatLine[j], flatCol[j]), true);
                // Continue left across scope resolution ns::Type
                if (j - 1 >= 0 && flatLine[j - 1] == line && tokenViewAt(j - 1) == QLatin1String("::")) {
                    j -= 2;
                    ++scanned;
                    continue;
                }
                break;
            }
            const auto &lt = lines[line].tokens[flatIdx[j]];
            const QStringView sv = tokenViewAt(j);
            const bool ptrSym = (sv == QLatin1String("*") || sv == QLatin1String("&")
                                 || sv == QLatin1String("&&"));
            const bool qualKw = (lt.tokenType() == uint8_t(TokenType::Keyword)
                                 && (sv == QLatin1String("const") || sv == QLatin1String("volatile")
                                     || sv == QLatin1String("typename") || sv == QLatin1String("class")));
            if (ptrSym || qualKw || sv == QLatin1String("::")) {
                --j;
                ++scanned;
                continue;
            }
            break;
        }
    };

    const StatementModel &model = parser->statementList();
    const int lineCount = int(lines.size());
    model.forEachStatement([&](const PStatement &st) {
        if (!st || hints.identifierIsType.size() >= 100000)
            return;
        const SourceRange &r = st->definition.range;
        if (!r.isValid() || r.start.line < 0 || r.start.line >= lineCount)
            return;
        if (!fileName.isEmpty() && st->definition.fileName != fileName)
            return;

        bool okCat = false;
        const HintBraceKind hk = scopeKindToHint(st->kind, okCat);
        if (okCat && hints.braceKinds.size() < 50000) {
            const int endLine = std::min(lineCount - 1, std::max(r.start.line, r.end.line));
            // Find the closing brace of the scope near range end and pair it back to
            // its matching "{", so constructor init lists "x{1} {}" or earlier nested
            // braces are not mistaken for the scope body.
            int closeFi = -1;
            for (int fi : lineToFlat[endLine]) {
                if (!isCloseBraceToken(fi))
                    continue;
                if (r.end.column >= 0 && flatCol[fi] > r.end.column + 4)
                    continue;
                closeFi = fi;
            }
            int openFi = (closeFi >= 0) ? bracketMatch[closeFi] : -1;
            if (openFi >= 0 && isBraceToken(openFi)) {
                const int ol = flatLine[openFi];
                if (ol >= r.start.line && ol <= endLine) {
                    hints.braceKinds.insert(hintKey(ol, flatCol[openFi]), uint8_t(hk));
                }
            }
        }

        if (statementIsTypeDecl(st->kind) || st->kind == StatementKind::Alias) {
            const int ti = findIdentNear(r.start.line, -1, st->command);
            if (ti >= 0)
                hints.identifierIsType.insert(hintKey(flatLine[ti], flatCol[ti]), true);
        } else if (statementIsValueDecl(st->kind)) {
            const int useTi = findIdentNear(r.start.line, -1, st->command);
            if (useTi >= 0) {
                hints.identifierIsType.insert(hintKey(flatLine[useTi], flatCol[useTi]), false);
                markTypeBeforeDeclarator(useTi);
            }
        }

        if (st->familyMask & FunctionStatement::FamilyBit) {
            // Also mark function return type identifier (e.g. Foo in Foo f(...)) so
            // two-identifier headers can be confirmed as declarations.
            const int nameFi = findIdentNear(r.start.line, -1, st->command);
            if (nameFi >= 0)
                markTypeBeforeDeclarator(nameFi);
            const auto *fn = static_cast<const FunctionStatement *>(st.get());
            for (const ParameterInfo &p : fn->parameters) {
                if (p.name.isEmpty() || !p.position.isValid() || p.position.line >= lineCount)
                    continue;
                const int pi = findIdentNear(p.position.line, p.position.column, p.name);
                if (pi >= 0) {
                    hints.identifierIsType.insert(hintKey(flatLine[pi], flatCol[pi]), false);
                    markTypeBeforeDeclarator(pi);
                }
            }
        }
    });
    return hints;
}

}
