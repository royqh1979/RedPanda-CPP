#include "cppformatter.h"
#include "../qsynedit.h"
#include "../document.h"
#include "../syntaxer/cpp.h"
#include <QDebug>
#include <QVarLengthArray>
#include <algorithm>

namespace QSynedit {
    CppFormatter::CppFormatter()
    {

    }

    ProgrammingLanguage CppFormatter::supportLanguage()
    {
        return ProgrammingLanguage::CPP;
    }

    int CppFormatter::findInnermostOpenBraceLine(int fromLine, const PDocument &doc)
    {
        int depth = 0;
        for (int l = fromLine; l >= 0; --l) {
            const uint32_t fl = doc->lineFlagsNoLock(l);
            if (!(fl & (LineFlagHasOpenBrace | LineFlagHasCloseBrace)))
                continue;
            const SyntaxState *st = doc->syntaxStatePtrNoLock(l);
            if (!st)
                continue;
            if (!(fl & LineFlagHasCloseBrace)) {
                // Pure '{' open line: net unclosed '{' count is braceLevel delta.
                const SyntaxState *prevSt = l > 0 ? doc->syntaxStatePtrNoLock(l - 1) : nullptr;
                const int prevLevel = prevSt ? prevSt->braceLevel : 0;
                const int ownOpenLeft = st->braceLevel - prevLevel;
                if (depth < ownOpenLeft)
                    return l;
                depth -= ownOpenLeft;
                continue;
            }
            if (!(fl & LineFlagHasOpenBrace)) {
                // Pure closer of earlier '{': all '{' on this line pair below on this line.
                const SyntaxState *prevSt = l > 0 ? doc->syntaxStatePtrNoLock(l - 1) : nullptr;
                const int prevLevel = prevSt ? prevSt->braceLevel : 0;
                depth += std::max(1, prevLevel - st->braceLevel);
                continue;
            }
            const QVector<BlockDelimiterEvent> &evs = st->blockEvents;
            for (int j = evs.size() - 1; j >= 0; --j) {
                const BlockDelimiterEvent &e = evs[j];
                if (e.kind != CodeBlockKind::Code)
                    continue;
                if (e.started) {
                    if (depth == 0)
                        return l;
                    --depth;
                } else {
                    ++depth;
                }
            }
        }
        return -1;
    }

    int CppFormatter::resolveOpenBraceLine(int anchorLine, uint32_t anchorFlags, int anchorBraceLevel,
                                           const PDocument &doc, IndentCalcCache *cache, bool updateCache)
    {
        int openBraceLine = -1;
        if (!(anchorFlags & LineFlagHasCloseBrace) && (anchorFlags & LineFlagHasOpenBrace)) {
            openBraceLine = anchorLine;
        } else if (cache && cache->ctxLine == anchorLine - 1
                && doc->lineSeqNoLock(anchorLine - 1) == cache->ctxLineSeq
                && !(anchorFlags & LineFlagHasCloseBrace)) {
            openBraceLine = cache->openBraceLine;
        } else if (anchorBraceLevel > 0) {
            openBraceLine = findInnermostOpenBraceLine(anchorLine, doc);
        }
        if (updateCache && cache) {
            cache->ctxLine = anchorLine;
            cache->ctxLineSeq = doc->lineSeqNoLock(anchorLine);
            cache->openBraceLine = openBraceLine;
        }
        return openBraceLine;
    }

    int CppFormatter::blockBodyIndentSpaces(int openBraceLine, const QSynEdit *editor,
                                            const PDocument &doc, int step)
    {
        return openBraceLine >= 0
                ? editor->leftSpaces(doc->lineTextNoLock(openBraceLine)) + step : 0;
    }

    int CppFormatter::findMatchingIfLineForElse(int line, const PDocument &doc)
    {
        const uint8_t kLBrace = static_cast<uint8_t>(LineTokenKind::LBrace);
        const uint8_t kRBrace = static_cast<uint8_t>(LineTokenKind::RBrace);
        const uint8_t kIf = static_cast<uint8_t>(LineTokenKind::If);
        const uint8_t kElse = static_cast<uint8_t>(LineTokenKind::Else);

        int pendingElse = 1;
        int braceDepth = 0;
        const uint32_t matchMask = LineFlagHasIfKw | LineFlagHasElseKw
                | LineFlagHasOpenBrace | LineFlagHasCloseBrace;
        for (int l = line - 1; l >= 0; --l) {
            const uint32_t fl = doc->lineFlagsNoLock(l);
            if ((fl & LineFlagPureNonCode) || !(fl & matchMask))
                continue;
            auto tl = doc->lineTokensNoLock(l);
            if (tl) {
                if (tl->tokens.isEmpty())
                    continue;
                const QVector<LineToken> &tv = tl->tokens;
                for (int i = tv.size() - 1; i >= 0; --i) {
                    const uint8_t k = tv[i].kind();
                    if (k == 0)
                        continue;
                    if (k == kRBrace) {
                        ++braceDepth;
                    } else if (k == kLBrace) {
                        if (braceDepth == 0)
                            return -1;
                        --braceDepth;
                    } else if (braceDepth == 0) {
                        if (k == kElse)
                            ++pendingElse;
                        else if (k == kIf) {
                            if (pendingElse <= 1)
                                return l;
                            --pendingElse;
                        }
                    }
                }
                continue;
            }

            // Uncached line: merge brace event positions with keyword boundary positions
            // from line text (never re-tokenize in formatter).
            struct Ev { int pos; uint8_t kind; };
            QVector<Ev> evs;
            const SyntaxState *st = doc->syntaxStatePtrNoLock(l);
            if (st) {
                for (const BlockDelimiterEvent &e : st->blockEvents) {
                    if (e.kind == CodeBlockKind::Code)
                        evs.append({e.ch, e.started ? kLBrace : kRBrace});
                }
            }
            const QString text = doc->lineTextNoLock(l);
            const int n = text.size();
            auto wordMatches = [&](const char *w, int len) {
                QVector<int> posList;
                for (int i = 0; i + len <= n; ++i) {
                    bool ok = true;
                    for (int j = 0; j < len; ++j) {
                        if (text.at(i + j).unicode() != static_cast<ushort>(w[j])) {
                            ok = false;
                            break;
                        }
                    }
                    if (!ok)
                        continue;
                    if (i > 0 && (text.at(i - 1).isLetterOrNumber() || text.at(i - 1) == QLatin1Char('_')))
                        continue;
                    const int after = i + len;
                    if (after < n && (text.at(after).isLetterOrNumber() || text.at(after) == QLatin1Char('_')))
                        continue;
                    posList.append(i);
                }
                return posList;
            };
            if (fl & LineFlagHasIfKw) {
                for (int p : wordMatches("if", 2))
                    evs.append({p, kIf});
            }
            if (fl & LineFlagHasElseKw) {
                for (int p : wordMatches("else", 4))
                    evs.append({p, kElse});
            }
            std::sort(evs.begin(), evs.end(), [](const Ev &x, const Ev &y) { return x.pos < y.pos; });
            for (int i = evs.size() - 1; i >= 0; --i) {
                const uint8_t k = evs[i].kind;
                if (k == kRBrace) {
                    ++braceDepth;
                } else if (k == kLBrace) {
                    if (braceDepth == 0)
                        return -1;
                    --braceDepth;
                } else if (braceDepth == 0) {
                    if (k == kElse)
                        ++pendingElse;
                    else if (k == kIf) {
                        if (pendingElse <= 1)
                            return l;
                        --pendingElse;
                    }
                }
            }
        }
        return -1;
    }

    int CppFormatter::calcIndentSpaces(int line, const QString &lineText, bool addIndent,
                                              const QSynEdit *editor, IndentCalcCache *cache)
    {
        Q_ASSERT(editor!=nullptr);
        line = std::min(line, editor->lineCount());
        if (line<=0)
            return 0;
        std::shared_ptr<const CppSyntaxer> cppSyntaxer = std::dynamic_pointer_cast<const CppSyntaxer>(editor->syntaxer());
        if (!cppSyntaxer)
            return std::max(0, editor->leftSpaces(lineText));

        PDocument doc = editor->document();
        const PSyntaxState &prevEndState = doc->lineSyntaxStateNoLock(line - 1);
        if (cppSyntaxer->mergeWithNextLine(prevEndState))
            return editor->leftSpaces(lineText);
        if (cppSyntaxer->isStringNotFinished(prevEndState))
            return editor->leftSpaces(lineText);

        int startLine = line-1;
        if (cache && cache->validLine == line - 1) {
            const QString prevLineText = doc->lineTextNoLock(line - 1);
            if (prevLineText.startsWith('#') || prevLineText.trimmed().isEmpty())
                startLine = cache->startLine;
        } else {
            while (startLine>=0) {
                const QString text = doc->lineTextNoLock(startLine);
                if (!text.startsWith('#') && !text.trimmed().isEmpty()) {
                    break;
                }
                startLine -- ;
            }
        }
        if (cache) {
            cache->startLine = startLine;
            cache->validLine = line;
        }

        int indentSpaces = 0;
        if (startLine >= 0) {
            QString startLineText = doc->lineTextNoLock(startLine);
            indentSpaces = editor->leftSpaces(startLineText);
            const PSyntaxState &rangePreceeding = (startLine == line - 1) ? prevEndState
                                                                        : doc->lineSyntaxStateNoLock(startLine);
            if (rangePreceeding->state == CppSyntaxer::RangeState::rsRawStringNotEscaping)
                return 0;

            if (rangePreceeding->parenthesisLevel > 0) {
                bool lastLineHasLastParentheis = true;
                if (startLine > 0) {
                    const PSyntaxState &synState = doc->lineSyntaxStateNoLock(startLine - 1);
                    lastLineHasLastParentheis = rangePreceeding->parenthesisLevel > synState->parenthesisLevel;
                }
                if (lastLineHasLastParentheis) {
                    indentSpaces = findLastParenthesis(startLine, editor);
                    if (addIndent)
                        indentSpaces += 1;
                }
                return indentSpaces;
            }

            if (addIndent) {
                QString trimmedLineText = lineText.trimmed();
                bool isLabelPrefix = lineText.endsWith(':')
                        && (trimmedLineText.startsWith(QLatin1String("public"))
                            || trimmedLineText.startsWith(QLatin1String("private"))
                            || trimmedLineText.startsWith(QLatin1String("protected"))
                            || trimmedLineText.startsWith(QLatin1String("case"))
                            || trimmedLineText.startsWith(QLatin1String("default")));
                bool isPreprocLine = trimmedLineText.startsWith(QLatin1Char('#'));
                bool isCloseBraceLine = trimmedLineText.startsWith(QLatin1Char('}'));
                bool isOpenBraceLine = trimmedLineText.startsWith(QLatin1Char('{'));
                bool isElseLine = trimmedLineText.startsWith(QLatin1String("else"))
                        && (trimmedLineText.size() == 4
                            || !cppSyntaxer->isIdentChar(trimmedLineText.at(4)));

                bool isPreprocAttr = false;
                if (isPreprocLine) {
                    struct IndentScanCache {
                        CppSyntaxer syntaxer;
                        QSet<QString> customKeywords;
                    };
                    static thread_local IndentScanCache scanCache;
                    scanCache.syntaxer.setHandleLastBackSlash(cppSyntaxer->handleLastBackSlash());
                    const QSet<QString> &customKw = cppSyntaxer->customTypeKeywords();
                    if (scanCache.customKeywords != customKw) {
                        scanCache.syntaxer.setCustomTypeKeywords(customKw);
                        scanCache.customKeywords = customKw;
                    }
                    scanCache.syntaxer.setState(rangePreceeding);
                    scanCache.syntaxer.setLine(line, trimmedLineText, doc->lineSeqNoLock(line));
                    (void)scanCache.syntaxer.getToken();
                    isPreprocAttr = (scanCache.syntaxer.getTokenAttribute() == scanCache.syntaxer.preprocessorAttribute());
                }

                const int step = editor->indentStepWidth();
                const int anchorLine = (startLine == line - 1) ? line - 1 : startLine;
                const PSyntaxState &anchorEndState = (anchorLine == line - 1) ? prevEndState : rangePreceeding;
                const uint32_t anchorFlags = anchorEndState->lineFlags;
                const int anchorBraceLevel = anchorEndState->braceLevel;
                const bool updateCache = anchorLine == line - 1;

                if (isPreprocLine && isPreprocAttr) {
                    indentSpaces = 0;
                } else if (cppSyntaxer->isDocstringNotFinished(rangePreceeding)) {
                    if (trimmedLineText.startsWith(QLatin1Char('*'))) {
                        int commentStartLine = findCommentStartLine(startLine,editor);
                        indentSpaces = editor->leftSpaces(doc->lineTextNoLock(commentStartLine))+1;
                    } else {
                        int commentStartLine = findCommentStartLine(startLine,editor);
                        indentSpaces = editor->leftSpaces(doc->lineTextNoLock(commentStartLine))+2;
                    }
                } else if (isCloseBraceLine || isLabelPrefix) {
                    const int openBraceLine = resolveOpenBraceLine(anchorLine, anchorFlags, anchorBraceLevel,
                                                                   doc, cache, updateCache);
                    indentSpaces = openBraceLine >= 0 ? editor->leftSpaces(doc->lineTextNoLock(openBraceLine)) : 0;
                } else if (isOpenBraceLine) {
                    if (doc->lineFlagsNoLock(startLine) & LineFlagEndsOpenHeader)
                        indentSpaces = editor->leftSpaces(startLineText);
                    else
                        indentSpaces = blockBodyIndentSpaces(resolveOpenBraceLine(anchorLine, anchorFlags, anchorBraceLevel,
                                                                                doc, cache, updateCache),
                                                             editor, doc, step);
                } else if (isElseLine) {
                    int ifLine = findMatchingIfLineForElse(line, doc);
                    indentSpaces = ifLine >= 0 ? editor->leftSpaces(doc->lineTextNoLock(ifLine))
                                              : blockBodyIndentSpaces(resolveOpenBraceLine(anchorLine, anchorFlags, anchorBraceLevel,
                                                                                      doc, cache, updateCache),
                                                                      editor, doc, step);
                } else {
                    if (doc->lineFlagsNoLock(startLine) & LineFlagEndsOpenHeader)
                        indentSpaces = editor->leftSpaces(startLineText) + step;
                    else
                        indentSpaces = blockBodyIndentSpaces(resolveOpenBraceLine(anchorLine, anchorFlags, anchorBraceLevel,
                                                                                doc, cache, updateCache),
                                                             editor, doc, step);
                }
            }
        }
        return std::max(0,indentSpaces);
    }

    bool CppFormatter::shouldRecalcIndent(int line, const QSynEdit *editor)
    {
        Q_ASSERT(editor!=nullptr);
        Q_ASSERT(line>=0);
        if (line==0)
            return true;
        std::shared_ptr<const CppSyntaxer> cppSyntaxer = std::dynamic_pointer_cast<const CppSyntaxer>(editor->syntaxer());
        // test if previous line ending with '\', keep original indents
        PSyntaxState  statePrevLine = editor->lineSyntaxState(line-1);
        if (cppSyntaxer->mergeWithNextLine(statePrevLine))
            return false;
        // test if previous line is non-end string
        if (cppSyntaxer->isRawStringNoEscape(statePrevLine))
            return false;

        return true;
    }

    int CppFormatter::findCommentStartLine(int searchStartLine, const QSynEdit* editor)
    {
        std::shared_ptr<const CppSyntaxer> cppSyntaxer = std::dynamic_pointer_cast<const CppSyntaxer>(editor->syntaxer());
        int commentStartLine = searchStartLine;
        PSyntaxState range;
        while (commentStartLine>=0) {
            range = editor->lineSyntaxState(commentStartLine);
            if (!cppSyntaxer->isBlockCommentNotFinished(range)){
                commentStartLine++;
                break;
            }
            commentStartLine--;
        }
        if (commentStartLine<0)
            commentStartLine = 0;
        return commentStartLine;
    }

    int CppFormatter::findLastParenthesis(int line, const QSynEdit *editor)
    {
        PDocument doc = editor->document();
        QString lineText = doc->lineTextNoLock(line);
        int leading = editor->leftSpaces(lineText);
        int leftTrim = 0;
        while (leftTrim < lineText.size() && lineText.at(leftTrim).isSpace())
            leftTrim++;

        QVarLengthArray<int, 32> posList;
        auto tl = doc->lineTokensNoLock(line);
        if (!tl) {
            for (int i = leftTrim; i < lineText.size(); ++i) {
                if (lineText.at(i) == QLatin1Char('('))
                    posList.append(i - leftTrim);
                else if (lineText.at(i) == QLatin1Char(')') && !posList.isEmpty())
                    posList.removeLast();
            }
            if (posList.isEmpty())
                return leading;
            return leading + posList.last();
        }
        if (tl) {
            for (const LineToken &t : tl->tokens) {
                if (t.kind() == static_cast<uint8_t>(LineTokenKind::LParen)) {
                    posList.append(t.pos - leftTrim);
                } else if (t.kind() == static_cast<uint8_t>(LineTokenKind::RParen)) {
                    if (!posList.isEmpty())
                        posList.removeLast();
                }
            }
        }
        if (posList.isEmpty())
            return leading;
        return leading + posList.last();
    }
}
