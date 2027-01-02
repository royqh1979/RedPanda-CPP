#ifndef QSYNEDIT_CPPFORMATTER_H
#define QSYNEDIT_CPPFORMATTER_H

#include "formatter.h"

namespace QSynedit {
class Document;
struct LineTokenList;
typedef std::shared_ptr<Document> PDocument;
class CppFormatter : public Formatter
{
public:
    CppFormatter();

    // IndentCalculator interface
public:
    ProgrammingLanguage supportLanguage() override;
    int calcIndentSpaces(int line, const QString &lineText, bool addIndent,
                         const QSynEdit *editor, IndentCalcCache *cache = nullptr) override;

    bool shouldRecalcIndent(int line, const QSynEdit *editor) override;
    // IndentCalculator interface
protected:
    int findCommentStartLine(int searchStartLine, const QSynEdit *editor);
    int findLastParenthesis(int line, const QSynEdit *editor);

private:
    // Helpers reading Document's non-locking private interface; the caller's
    // edit/batch scope must already hold Document::lock().
    static int findInnermostOpenBraceLine(int fromLine, const PDocument &doc);
    static int findMatchingIfLineForElse(int line, const PDocument &doc);
    static int resolveOpenBraceLine(int anchorLine, uint32_t anchorFlags, int anchorBraceLevel,
                                    const PDocument &doc, IndentCalcCache *cache, bool updateCache);
    static int blockBodyIndentSpaces(int openBraceLine, const QSynEdit *editor,
                                     const PDocument &doc, int step);
};
}

#endif // CPPFORMATTER_H
