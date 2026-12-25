#ifndef PREPROCESSOR_SNAPSHOT_H
#define PREPROCESSOR_SNAPSHOT_H

#include <QString>
#include <QStringList>
#include <QVector>
#include "src/parser/cpptokenizer.h"

class UnifiedTokenBatch;

namespace PreprocessorTest {

enum class BoundaryKind {
    None,
    Enter,
    Return
};

struct TokenItem {
    CppTokenizer::TokenKind kind = CppTokenizer::TokenKind::Operator;
    QString text;
    QString fileName;
    int line = -1;
    int ch = -1;
    int logicalLine = -1;
    int matchIndex = -1;
    bool atBol = false;
    QString leadingWhitespace;
    BoundaryKind boundaryKind = BoundaryKind::None;
    int boundaryTargetLine = -1;

    bool operator==(const TokenItem &other) const;
    bool operator!=(const TokenItem &other) const { return !(*this == other); }
};

using TokenSnapshot = QVector<TokenItem>;

struct LayoutSnapshot {
    QStringList lines;

    bool operator==(const LayoutSnapshot &other) const { return lines == other.lines; }
    bool operator!=(const LayoutSnapshot &other) const { return !(*this == other); }
};

struct PreprocessSnapshot {
    TokenSnapshot tokens;
    LayoutSnapshot layout;

    bool operator==(const PreprocessSnapshot &other) const
    {
        return tokens == other.tokens && layout == other.layout;
    }
    bool operator!=(const PreprocessSnapshot &other) const { return !(*this == other); }
};

PreprocessSnapshot fromLegacyResult(const QStringList &resultLines);
PreprocessSnapshot fromUnifiedBatch(const UnifiedTokenBatch &batch);
PreprocessSnapshot toContractView(const PreprocessSnapshot &snapshot);
TokenSnapshot referenceTokenize(const QStringList &resultLines);

void fillLegacyBoundaryFields(TokenItem &item);

int countWholeLineTokens(const TokenSnapshot &tokens,
                         const QStringList &tokenTexts);
bool hasWholeLineTokens(const TokenSnapshot &tokens,
                        const QStringList &tokenTexts);
QStringList codeTokenTexts(const TokenSnapshot &tokens);

QString compareTokenSnapshots(const TokenSnapshot &actual,
                              const TokenSnapshot &expected);

void expectPreprocessLines(const QStringList &actualResultLines,
                           const QStringList &expectedLines);

} // namespace PreprocessorTest

#endif // PREPROCESSOR_SNAPSHOT_H
