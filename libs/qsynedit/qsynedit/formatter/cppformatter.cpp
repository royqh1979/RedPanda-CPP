#include "cppformatter.h"
#include "../qsynedit.h"
#include "../document.h"
#include "../syntaxer/cpp.h"
#include <QDebug>
#include <QVarLengthArray>

namespace QSynedit {
    CppFormatter::CppFormatter()
    {

    }

    ProgrammingLanguage CppFormatter::supportLanguage()
    {
        return ProgrammingLanguage::CPP;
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
        // test if previous line ending with '\', keep originalSpaces
        if (line>=1) {
            PSyntaxState  statePrevLine = editor->lineSyntaxState(line-1);
            if (cppSyntaxer->mergeWithNextLine(statePrevLine))
                return editor->leftSpaces(lineText);
        }
        // test if last line is non-end string
        int lastLine = line-1;
        if (lastLine>=0) {
            PSyntaxState rangeLastLine = editor->lineSyntaxState(lastLine);
            if (cppSyntaxer->isStringNotFinished(rangeLastLine) )
                return editor->leftSpaces(lineText);
        }
        // find the first non-empty preceeding line
        int startLine = line-1;
        if (cache && cache->validLine == line - 1) {
            const QString prevLineText = editor->lineText(line - 1);
            if (prevLineText.startsWith('#') || prevLineText.trimmed().isEmpty())
                startLine = cache->startLine;
        } else {
            while (startLine>=0) {
                const QString text = editor->lineText(startLine);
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
        if (startLine>=0) {
            //calculate the indents of last statement;
            QString startLineText = editor->lineText(startLine);
            indentSpaces = editor->leftSpaces(startLineText);
            PSyntaxState rangePreceeding = editor->lineSyntaxState(startLine);
            if (rangePreceeding->state == CppSyntaxer::RangeState::rsRawStringNotEscaping)
                return 0;

            if (rangePreceeding->getLastIndentType() == IndentType::Parenthesis) {
                bool lastLineHasLastParentheis = true;
                if (startLine > 0) {
                    PSyntaxState synState = editor->lineSyntaxState(startLine - 1);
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
                bool needScan = isLabelPrefix
                        || trimmedLineText.startsWith(QLatin1Char('#'))
                        || trimmedLineText.startsWith(QLatin1Char('}'))
                        || trimmedLineText.startsWith(QLatin1Char('{'))
                        || trimmedLineText.startsWith(QLatin1String("else"));

                PSyntaxState rangeAfterFirstToken;
                QString firstToken;
                bool isPreprocAttr = false;
                if (needScan) {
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
                    scanCache.syntaxer.setLine(line, trimmedLineText, editor->lineSeq(line));
                    PSyntaxState scannedState = scanCache.syntaxer.getState();
                    QString scannedToken = scanCache.syntaxer.getToken();
                    bool isAccessOrCaseLabel = (scanCache.syntaxer.getTokenType() == TokenType::Keyword
                            && lineText.endsWith(':')
                            && (scannedToken == QLatin1String("public") || scannedToken == QLatin1String("private")
                                || scannedToken == QLatin1String("protected")
                                || scannedToken == QLatin1String("case") || scannedToken == QLatin1String("default")));
                    if (isAccessOrCaseLabel) {
                        // public: private: protected: case: default: indent like the parent statement
                        scanCache.syntaxer.setState(rangePreceeding);
                        scanCache.syntaxer.setLine(line, QStringLiteral("}"), 0);
                        rangeAfterFirstToken = scanCache.syntaxer.getState();
                        firstToken = scanCache.syntaxer.getToken();
                    } else {
                        rangeAfterFirstToken = scannedState;
                        firstToken = scannedToken;
                    }
                    if (trimmedLineText.startsWith(QLatin1Char('#')))
                        isPreprocAttr = (scanCache.syntaxer.getTokenAttribute() == scanCache.syntaxer.preprocessorAttribute());
                }

                if (needScan && trimmedLineText.startsWith(QLatin1Char('#')) && isPreprocAttr) {
                    indentSpaces=0;
                } else if (cppSyntaxer->isDocstringNotFinished(rangePreceeding)) {
                    if (trimmedLineText.startsWith(QLatin1Char('*'))) {
                        int commentStartLine = findCommentStartLine(startLine,editor);
                        indentSpaces = editor->leftSpaces(editor->lineText(commentStartLine))+1;
                    } else {
                        int commentStartLine = findCommentStartLine(startLine,editor);
                        indentSpaces = editor->leftSpaces(editor->lineText(commentStartLine))+2;
                    }
                } else if (needScan && rangeAfterFirstToken->lastUnindent.type!=IndentType::None
                           && firstToken == QLatin1String("}")) {
                    IndentInfo matchingIndents = rangeAfterFirstToken->lastUnindent;
                    QString matchingLineText;
                    if (editor->findLineTextBySeq(matchingIndents.lineSeq, matchingLineText)) {
                        indentSpaces = editor->leftSpaces(matchingLineText);
                    }
                } else if (needScan && firstToken == QLatin1String("{")) {
                    IndentInfo matchingIndents = rangeAfterFirstToken->getLastIndent();
                    QString matchingLineText;
                    if (editor->lineSeq(line) != matchingIndents.lineSeq
                            && editor->findLineTextBySeq(matchingIndents.lineSeq, matchingLineText)) {
                        indentSpaces = editor->leftSpaces(matchingLineText);
                    } else if (rangeAfterFirstToken->indents.count()>=2){
                        IndentInfo info = rangeAfterFirstToken->indents[rangeAfterFirstToken->indents.count()-2];
                        QString infoLineText;
                        if (editor->findLineTextBySeq(info.lineSeq,infoLineText)) {
                            indentSpaces = editor->leftSpaces(infoLineText)+editor->indentStepWidth();
                        }
                    } else {
                        indentSpaces = 0;
                    }
                } else if (needScan && firstToken == QLatin1String("else")) {
                    IndentInfo matchingIndents = rangeAfterFirstToken->getLastIndent();
                    if (matchingIndents.lineSeq == editor->lineSeq(line)) {
                        if (rangeAfterFirstToken->indents.count()>=2){
                            IndentInfo info = rangeAfterFirstToken->indents[rangeAfterFirstToken->indents.count()-2];
                            QString infoLineText;
                            if (editor->findLineTextBySeq(info.lineSeq, infoLineText)) {
                                indentSpaces = editor->leftSpaces(infoLineText)+editor->indentStepWidth();
                            }
                        } else {
                            indentSpaces = 0;
                        }
                    }
                } else if (rangePreceeding->getLastIndentType()!=IndentType::None) {
                    IndentInfo matchingIndents = rangePreceeding->getLastIndent();
                    QString matchingLineText;
                    if (editor->findLineTextBySeq(matchingIndents.lineSeq, matchingLineText)) {
                        indentSpaces = editor->leftSpaces(matchingLineText)+editor->indentStepWidth();
                    }
                } else {
                    indentSpaces = 0;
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
        QString lineText = editor->lineText(line);
        int leading = editor->leftSpaces(lineText);
        int leftTrim = 0;
        while (leftTrim < lineText.size() && lineText.at(leftTrim).isSpace())
            leftTrim++;

        QVarLengthArray<int, 32> posList;
        LineTokenSnapshot snap = editor->document()->getLineTokenSnapshot(line);
        if (snap.tokens) {
            for (const LineToken &t : snap.tokens->tokens) {
                if (t.kind == static_cast<uint8_t>(LineTokenKind::LParen)) {
                    posList.append(t.pos - leftTrim);
                } else if (t.kind == static_cast<uint8_t>(LineTokenKind::RParen)) {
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
