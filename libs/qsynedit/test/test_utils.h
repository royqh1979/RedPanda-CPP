#ifndef TEST_UTILS_H
#define TEST_UTILS_H

#include <QObject>
#include <QSet>
#include <QHash>
#include <QFont>
#include <memory>
#include <unordered_set>
#include "qsynedit/syntaxer/syntaxer.h"

struct TokenInfo{
    QString token;
    QSynedit::PTokenAttribute attribute;
    QSynedit::TokenType type;
    QSynedit::PSyntaxState state;
    int startChar;
};

using PTokenInfo = std::shared_ptr<TokenInfo>;

using TokenInfoList = QList<PTokenInfo>;

TokenInfoList parseLine(QSynedit::Syntaxer *syntaxer,
                            const QString& lineText);

QList<TokenInfoList> parseLines(QSynedit::Syntaxer *syntaxer,
                                 const QStringList &text);
#ifdef QSYNEDIT_PROFILE_TESTS
void profileSyntaxerFile(QSynedit::Syntaxer *syntaxer, const QString &fileName,
                         const QString &syntaxerName);
#endif

QStringList filterTokens(const QList<TokenInfoList> &infoList,
                            const std::unordered_set<QSynedit::PTokenAttribute> &targetAttributes);
QStringList filterTokens(const QList<TokenInfoList> &infoList,
                            const QSynedit::PTokenAttribute &targetAttribute);

void verifyTokenLengthContract(QSynedit::Syntaxer &syntaxer, const QStringList &lines);

QString defaultMonoFont();
QString testProportionalFont();

#endif // TEST_UTILS_H
