#ifndef PREPROCESSOR_SNAPSHOT_H
#define PREPROCESSOR_SNAPSHOT_H

#include <QString>
#include <QStringList>
#include <QVector>
#include "src/parser/cpptokenizer.h"

namespace PreprocessorTest {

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
};

PreprocessSnapshot fromLegacyResult(const QStringList &resultLines);
TokenSnapshot referenceTokenize(const QStringList &resultLines);

int countCodeTokenSequence(const TokenSnapshot &tokens,
                           const QStringList &tokenTexts);
bool hasCodeTokenSequence(const TokenSnapshot &tokens,
                          const QStringList &tokenTexts);
QStringList codeTokenTexts(const TokenSnapshot &tokens);

QString compareTokenSnapshots(const TokenSnapshot &actual,
                              const TokenSnapshot &expected);

void expectPreprocessLines(const QStringList &actualResultLines,
                           const QStringList &expectedLines);

} // namespace PreprocessorTest

#endif // PREPROCESSOR_SNAPSHOT_H
