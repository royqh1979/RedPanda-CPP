#ifndef PREPROCESSOR_SNAPSHOT_H
#define PREPROCESSOR_SNAPSHOT_H

#include <QString>
#include <QStringList>
#include <QVector>
#include "src/parser/cpptokenizer.h"

struct UnifiedToken;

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
    int matchIndex = -1;
    bool atBol = false;
    QString leadingWhitespace;
    BoundaryKind boundaryKind = BoundaryKind::None;
    int boundaryTargetLine = -1;

    bool operator==(const TokenItem &other) const;
    bool operator!=(const TokenItem &other) const { return !(*this == other); }
};

using TokenSnapshot = QVector<TokenItem>;

struct PreprocessSnapshot {
    TokenSnapshot tokens;

    bool operator==(const PreprocessSnapshot &other) const { return tokens == other.tokens; }
    bool operator!=(const PreprocessSnapshot &other) const { return !(*this == other); }
};

PreprocessSnapshot fromLegacyResult(const QStringList &resultLines);
PreprocessSnapshot fromUnifiedBatch(const QVector<UnifiedToken> &tokens);
PreprocessSnapshot toContractView(const PreprocessSnapshot &snapshot);
TokenSnapshot toContractView(const TokenSnapshot &tokens);
TokenSnapshot referenceTokenize(const QStringList &resultLines);

void fillLegacyBoundaryFields(TokenItem &item);

int countWholeLineTokens(const TokenSnapshot &tokens,
                         const QStringList &tokenTexts);
bool hasWholeLineTokens(const TokenSnapshot &tokens,
                        const QStringList &tokenTexts);
QStringList codeTokenTexts(const TokenSnapshot &tokens);

QString compareTokenSnapshots(const TokenSnapshot &actual,
                              const TokenSnapshot &expected);

void expectPreprocessLines(const PreprocessSnapshot &actual,
                           const QStringList &expectedLines);

} // namespace PreprocessorTest

#endif // PREPROCESSOR_SNAPSHOT_H
