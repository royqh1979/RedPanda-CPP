#include "test_utils.h"
#include <QFontDatabase>
#include <QDebug>
#include <QElapsedTimer>
#include <QFile>
#include <QTest>

TokenInfoList parseLine(QSynedit::Syntaxer *syntaxer, const QString &lineText)
{
    TokenInfoList result;
    syntaxer->resetState();
    syntaxer->setLine(0,lineText,0);
    while(!syntaxer->eol()) {
        PTokenInfo info = std::make_shared<TokenInfo>();
        info->token = syntaxer->getToken();
        info->attribute = syntaxer->getTokenAttribute();
        info->type = syntaxer->getTokenType();
        info->startChar = syntaxer->getTokenPos();
        info->state = syntaxer->getState();
        result.append(info);
        syntaxer->next();
    }
    return result;
}

QList<TokenInfoList> parseLines(QSynedit::Syntaxer *syntaxer, const QStringList &text)
{
    QList<TokenInfoList> result;
    syntaxer->resetState();
    for (int i=0;i<text.size();i++) {
        TokenInfoList list;
        syntaxer->setLine(i,text[i],i);
        while(!syntaxer->eol()) {
            PTokenInfo info = std::make_shared<TokenInfo>();
            info->token = syntaxer->getToken();
            info->attribute = syntaxer->getTokenAttribute();
            info->type = syntaxer->getTokenType();
            info->startChar = syntaxer->getTokenPos();
            info->state = syntaxer->getState();
            list.append(info);
            syntaxer->next();
        }
        result.append(list);
    }
    return result;
}

#ifdef QSYNEDIT_PROFILE_TESTS
void profileSyntaxerFile(QSynedit::Syntaxer *syntaxer, const QString &fileName,
                         const QString &syntaxerName)
{
    QFile file(fileName);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QStringList sourceLines = QString::fromUtf8(file.readAll()).split('\n', Qt::KeepEmptyParts);
    file.close();
    bool repeatValid = false;
    int repeat = qEnvironmentVariableIntValue("QSYNEDIT_PROFILE_REPEAT", &repeatValid);
    if (!repeatValid || repeat < 1)
        repeat = 1;
    QStringList lines;
    if (repeat > 1)
        lines.reserve(sourceLines.count() * repeat);
    for (int i = 0; i < repeat; ++i)
        lines += sourceLines;

    for (int mode = 0; mode < 2; ++mode) {
        for (int run = 0; run < 3; ++run) {
            syntaxer->resetState();
            qint64 tokens = 0;
            qint64 tokenChars = 0;
            int attributeTypes = 0;
            QElapsedTimer timer;
            timer.start();
            for (int i = 0; i < lines.count(); ++i) {
                syntaxer->setLine(i, lines[i], i);
                while (!syntaxer->eol()) {
                    ++tokens;
                    attributeTypes += int(syntaxer->getTokenType());
                    if (mode == 1)
                        tokenChars += syntaxer->getToken().length();
                    syntaxer->next();
                }
            }
            qint64 elapsed = timer.nsecsElapsed();
            qWarning().noquote() << QString(
                        "SYNTAXER_PROFILE syntaxer=%1 mode=%2 run=%3 ns=%4 tokens=%5 tokenChars=%6 attributes=%7")
                        .arg(syntaxerName, mode == 0 ? "scan" : "materialize")
                        .arg(run).arg(elapsed).arg(tokens).arg(tokenChars).arg(attributeTypes);
        }
    }
}
#endif


QStringList filterTokens(const QList<TokenInfoList> &infoList, const std::unordered_set<QSynedit::PTokenAttribute> &targetAttributes)
{
    QList<QString> result;
    for (int i=0;i<infoList.size();i++) {
        for (int j=0;j<infoList[i].size();j++) {
            if (targetAttributes.find(infoList[i][j]->attribute)!=targetAttributes.end())
                result.append(infoList[i][j]->token);
        }
    }
    return result;
}

QStringList filterTokens(const QList<TokenInfoList> &infoList, const QSynedit::PTokenAttribute &targetAttribute)
{
    QList<QString> result;
    for (int i=0;i<infoList.size();i++) {
        for (int j=0;j<infoList[i].size();j++) {
            if (targetAttribute == infoList[i][j]->attribute)
                result.append(infoList[i][j]->token);
        }
    }
    return result;
}

void verifyTokenLengthContract(QSynedit::Syntaxer &syntaxer, const QStringList &lines)
{
    for (int mode = 0; mode < 3; ++mode) {
        QSynedit::PSyntaxState prevState;
        for (int step = 0; step < lines.size(); ++step) {
            const int lineIndex = (mode == 2) ? (lines.size() - 1 - step) : step;
            if (mode == 1 && lineIndex > 0 && prevState)
                syntaxer.setState(prevState);
            else
                syntaxer.resetState();
            syntaxer.setLine(lineIndex, lines.at(lineIndex), static_cast<size_t>(lineIndex + 1));
            while (!syntaxer.eol()) {
                const int len = syntaxer.getTokenLen();
                const QString materialized = syntaxer.getToken();
                const QString contextInfo = QString("mode=%1 line=%2 len=%3 token='%4'")
                        .arg(mode).arg(lineIndex).arg(len).arg(materialized);
                QVERIFY2(len >= 0 && len == materialized.length(), qPrintable(contextInfo));
                syntaxer.next();
            }
            prevState = syntaxer.getState();
        }
    }
}

// The bundled test fonts (libs/qsynedit/test/fonts/, generated by
// gen_test_font.py) have fully deterministic metrics: half-width ASCII,
// full-width CJK/emoji, zero-width ZWJ/variation selectors. Use them
// instead of environment fonts so tests don't depend on the platform's
// font fallback.
static bool installTestFonts()
{
    static bool ok = [](){
        int mono = QFontDatabase::addApplicationFont("fonts/qsynedit-test-mono.ttf");
        int prop = QFontDatabase::addApplicationFont("fonts/qsynedit-test-prop.ttf");
        bool result = (mono >= 0 && prop >= 0);
        if (!result)
            qWarning() << "failed to install the bundled test fonts;"
                       << "tests that depend on font metrics will fail";
        return result;
    }();
    return ok;
}

QString defaultMonoFont()
{
    installTestFonts();
    return "QSynedit Test Mono";
}

QString testProportionalFont()
{
    installTestFonts();
    return "QSynedit Test Prop";
}
