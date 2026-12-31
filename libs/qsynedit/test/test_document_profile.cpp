#include "test_document_profile.h"

#include <QElapsedTimer>
#include <QFile>
#include <QFont>
#include <QImage>
#include <QTest>
#include <QVector>
#include <algorithm>
#include <climits>

#include "qsynedit/document.h"
#include "qsynedit/qsynedit.h"
#include "qsynedit/syntaxer/cpp.h"
#include "test_utils.h"

namespace QSynedit {
namespace {

QString profileLine(bool foldBoundary, int index)
{
    QString suffix = foldBoundary ? (index % 2 == 0 ? QStringLiteral("{") : QStringLiteral("}"))
                                  : QStringLiteral(" ");
    return QStringLiteral("static int red_panda_profile_value = 1; ") + suffix;
}

int profileStartLine(const Document &document, int count, const QString &position)
{
    int lastStart = qMax(0, document.count() - count - 1);
    int startLine = qMin((document.count() - count) / 2, lastStart);
    if (position == QStringLiteral("begin"))
        startLine = qMin(1000, lastStart);
    else if (position == QStringLiteral("end"))
        startLine = qMax(0, document.count() - count - 1000);

    auto syntaxer = document.createSyntaxerInstance();
    while (startLine > 0 && startLine < lastStart) {
        PSyntaxState state = document.getSyntaxState(startLine - 1);
        if (!state || (!syntaxer->isCommentNotFinished(state)
                       && !syntaxer->isStringNotFinished(state)))
            break;
        ++startLine;
    }
    return startLine;
}

void replaceLines(Document &document, int startLine, int count, bool foldBoundary)
{
    document.beginUpdate();
    for (int i = 0; i < count; ++i) {
        document.putLine(startLine + i, foldBoundary ? profileLine(true, i)
                         : QStringLiteral("static int red_panda_profile_value = 0;  "),
                         i == count - 1);
    }
    document.endUpdate();
}

void applyEdit(Document &document, const QString &operation, int startLine,
               int count, bool foldBoundary)
{
    document.beginUpdate();
    if (operation == QStringLiteral("modify")) {
        for (int i = 0; i < count; ++i) {
            document.putLine(startLine + i, profileLine(foldBoundary, i),
                             i == count - 1);
        }
    } else if (operation == QStringLiteral("insert")) {
        document.insertLinesDeferred(startLine, count);
        for (int i = 0; i < count; ++i) {
            document.putLine(startLine + i, profileLine(foldBoundary, i),
                             i == count - 1);
        }
    } else if (operation == QStringLiteral("move")) {
        for (int i = count - 1; i >= 0; --i) {
            document.moveLine(startLine + i, startLine + i + 100, i == 0);
        }
    } else if (operation == QStringLiteral("delete")) {
        document.deleteLines(startLine, count, true);
    } else if (operation == QStringLiteral("replace")) {
        document.deleteLines(startLine, count, false);
        document.insertLinesDeferred(startLine, count);
        for (int i = 0; i < count; ++i) {
            document.putLine(startLine + i, profileLine(foldBoundary, i),
                             i == count - 1);
        }
    } else {
        Q_ASSERT(false);
    }
    document.endUpdate();
}

double medianMs(const QVector<qint64> &nsValues)
{
    QVector<qint64> sorted = nsValues;
    std::sort(sorted.begin(), sorted.end());
    return sorted.at(sorted.size() / 2) / 1000000.0;
}

QFont tokenProfileFont()
{
    QFont font;
    font.setFamily(defaultMonoFont());
    font.setPointSize(10);
    font.setStyleStrategy(QFont::NoAntialias);
    return font;
}

}

void TestDocumentProfile::initTestCase()
{
    if (qEnvironmentVariable("QSYNEDIT_EDIT_PROFILE") == "1") {
        QFile file("resources/miniaudio.h");
        QVERIFY(file.open(QIODevice::ReadOnly));
        mSourceLines = QString::fromUtf8(file.readAll()).split('\n', Qt::KeepEmptyParts);
        for (QString &s : mSourceLines) {
            if (s.endsWith(QLatin1Char('\r')))
                s.chop(1);
        }
        QVERIFY(mSourceLines.count() > 20000);
    }
    bool ok = false;
    int repeats = qEnvironmentVariableIntValue("QSYNEDIT_EDIT_PROFILE_REPEAT", &ok);
    if (ok && repeats > 0)
        mRepeats = repeats;
}

void TestDocumentProfile::test_edit_matrix_data()
{
    QTest::addColumn<QString>("operation");
    QTest::addColumn<int>("count");
    QTest::addColumn<bool>("foldBoundary");
    QTest::addColumn<QString>("position");

    const QStringList operations{"modify", "insert", "delete", "replace", "move"};
    const QList<int> counts{1, 10, 100, 1000, 10000};
    for (const QString &operation : operations) {
        for (int count : counts) {
            for (bool foldBoundary : {false, true}) {
                QString name = QStringLiteral("%1_%2_%3_middle")
                        .arg(operation).arg(count)
                        .arg(foldBoundary ? QStringLiteral("fold") : QStringLiteral("plain"));
                QTest::newRow(name.toUtf8().constData())
                        << operation << count << foldBoundary << QStringLiteral("middle");
            }
        }
    }
    for (int count : {1, 1000}) {
        for (const QString &position : {QStringLiteral("begin"), QStringLiteral("end")}) {
            for (bool foldBoundary : {false, true}) {
                QString name = QStringLiteral("modify_%1_%2_%3")
                        .arg(count).arg(foldBoundary ? QStringLiteral("fold") : QStringLiteral("plain"), position);
                QTest::newRow(name.toUtf8().constData())
                        << QStringLiteral("modify") << count << foldBoundary << position;
            }
        }
    }
}

void TestDocumentProfile::test_edit_matrix()
{
    if (qEnvironmentVariable("QSYNEDIT_EDIT_PROFILE") != "1")
        QSKIP("Set QSYNEDIT_EDIT_PROFILE=1 to run document edit profiling");
    QVERIFY(mSourceLines.count() > 20000);

    QFETCH(QString, operation);
    QFETCH(int, count);
    QFETCH(bool, foldBoundary);
    QFETCH(QString, position);

    for (int sample = 0; sample < mRepeats; ++sample) {
        auto document = std::make_shared<Document>();
        document->setContents(mSourceLines);
        document->setSyntaxer(std::make_shared<CppSyntaxer>());
        int startLine = profileStartLine(*document, count, position);
        if (operation != QStringLiteral("insert")) {
            bool prepareFold = (operation == QStringLiteral("delete")
                                || operation == QStringLiteral("move")) && foldBoundary;
            replaceLines(*document, startLine, count, prepareFold);
        }

        QObject context;
        int reparsedLines = 0;
        int changeEntries = 0;
        int changedLines = 0;
        bool foldStateDirty = false;
        connect(document.get(), &Document::linesReparsed, &context,
                [&](int firstLine, int endLine) {
            int boundedEnd = endLine == INT_MAX ? document->count()
                                                : qMin(endLine, document->count());
            reparsedLines += qMax(0, boundedEnd - firstLine);
        });
        connect(document.get(), &Document::contentChanged, &context,
                [&](const DocumentChangeSet &changes, bool dirty, int, bool) {
            changeEntries += changes.count();
            for (const DocumentChange &change : changes)
                changedLines += change.kind == DocumentChangeKind::Move ? 1 : change.count;
            foldStateDirty = foldStateDirty || dirty;
        });

        int oldLineCount = document->count();
        QElapsedTimer timer;
        timer.start();
        applyEdit(*document, operation, startLine, count, foldBoundary);
        qint64 elapsed = timer.nsecsElapsed();

        int expectedLineCount = oldLineCount;
        if (operation == QStringLiteral("insert"))
            expectedLineCount += count;
        else if (operation == QStringLiteral("delete"))
            expectedLineCount -= count;
        QCOMPARE(document->count(), expectedLineCount);
        QVERIFY(!document->inUpdate());
        QVERIFY(reparsedLines > 0);
        QCOMPARE(foldStateDirty, foldBoundary);

        qInfo().noquote() << QStringLiteral(
                    "DOCUMENT_EDIT_PROFILE,%1,%2,%3,%4,%5,%6,%7,%8,%9,%10")
                .arg(operation).arg(count)
                .arg(foldBoundary ? QStringLiteral("fold") : QStringLiteral("plain"), position)
                .arg(sample).arg(elapsed).arg(reparsedLines)
                .arg(changeEntries).arg(changedLines).arg(foldStateDirty ? 1 : 0);
    }
}

void TestDocumentProfile::test_code_paint_profile()
{
    if (qEnvironmentVariable("QSYNEDIT_TOKEN_PROFILE") != "1")
        QSKIP("Set QSYNEDIT_TOKEN_PROFILE=1 to run code token paint profiling");

    QFile file(QStringLiteral("resources/miniaudio.h"));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QStringList sourceLines = QString::fromUtf8(file.readAll()).split('\n', Qt::KeepEmptyParts);
    for (QString &s : sourceLines) {
        if (s.endsWith(QLatin1Char('\r')))
            s.chop(1);
    }
    QVERIFY(sourceLines.size() > 80000);

    PDocument doc = std::make_shared<Document>();
    doc->setContents(sourceLines);
    doc->setSyntaxer(std::make_shared<CppSyntaxer>());

    const QString label = qEnvironmentVariable("QSYNEDIT_TOKEN_PROFILE_LABEL",
                                               QStringLiteral("candidate"));
    bool ok = false;
    int overrideSamples = qEnvironmentVariableIntValue("QSYNEDIT_TOKEN_PROFILE_SAMPLES", &ok);
    const int samples = (ok && overrideSamples > 0) ? overrideSamples : 15;

    const PaintHighlightTokensPreparer testPreparer =
            [](int, PaintHighlightTokenList &tokens) {
        for (PaintHighlightToken &token : tokens) {
            if (token.tokenType == TokenType::Identifier)
                token.foreground = QColor(180, 40, 40);
        }
    };

    const QList<int> starts{10000, 30000, 50000, 80000};
    for (int startLine : starts) {
        for (bool withPreparer : {false, true}) {
            QSynEdit editor;
            editor.setDocument(doc);
            editor.setFont(tokenProfileFont());
            editor.setUseCodeFolding(false);
            EditorOptions options = editor.getOptions();
            options.setFlag(EditorOption::WordWrap, false);
            editor.setOptions(options);
            editor.resize(1200, editor.textHeight() * 82);
            editor.setTopLineSegment(startLine, 0);
            editor.setPaintHighlightTokensPreparer(
                        withPreparer ? testPreparer : PaintHighlightTokensPreparer());
            QImage image(editor.viewport()->size(), QImage::Format_ARGB32);
            editor.viewport()->render(&image);
            editor.setTopLineSegment(startLine, 0);

            QVector<qint64> ns;
            for (int s = 0; s < samples; ++s) {
                QElapsedTimer timer;
                timer.start();
                editor.viewport()->render(&image);
                ns.append(timer.nsecsElapsed());
            }
            const QString scen = QStringLiteral("miniaudio_w80_%1").arg(startLine);
            qInfo().noquote() << QStringLiteral(
                        "TOKEN_PAINT_PROFILE,%1,%2,%3,%4,%5,%6,%7,%8,%9,%10")
                    .arg(label)
                    .arg(scen)
                    .arg(QStringLiteral("cpp"))
                    .arg(withPreparer ? 1 : 0)
                    .arg(0)
                    .arg(0)
                    .arg(editor.leftPos())
                    .arg(QStringLiteral("warm_code"))
                    .arg(samples)
                    .arg(medianMs(ns), 0, 'f', 3);
        }
    }
}

void TestDocumentProfile::test_code_query_profile()
{
    if (qEnvironmentVariable("QSYNEDIT_TOKEN_PROFILE") != "1")
        QSKIP("Set QSYNEDIT_TOKEN_PROFILE=1 to run code token query profiling");

    QFile file(QStringLiteral("resources/miniaudio.h"));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QStringList sourceLines = QString::fromUtf8(file.readAll()).split('\n', Qt::KeepEmptyParts);
    for (QString &s : sourceLines) {
        if (s.endsWith(QLatin1Char('\r')))
            s.chop(1);
    }
    QVERIFY(sourceLines.size() > 80000);

    PDocument doc = std::make_shared<Document>();
    doc->setSyntaxer(std::make_shared<CppSyntaxer>());
    doc->setContents(sourceLines);

    QSynEdit queryEditor;
    queryEditor.setDocument(doc);

    QVector<QPair<int, int>> positions;
    positions.reserve(2000);
    quint32 seed = 987654321u;
    for (int i = 0; i < 2000; ++i) {
        seed = seed * 1664525u + 1013904223u;
        const int line = int((seed >> 8) % 90000u) + 100;
        const QString text = sourceLines.at(line);
        if (text.isEmpty() || text.trimmed().startsWith(QLatin1Char('#')))
            continue;
        const int len = text.length();
        seed = seed * 1664525u + 1013904223u;
        const int ch = int(seed % quint32(len));
        positions.append(qMakePair(line, ch));
    }
    QVERIFY(positions.size() > 1500);

    int foundCount = 0;
    for (const auto &p : positions) {
        QString t;
        PTokenAttribute a;
        if (queryEditor.getTokenAttr(CharPos(p.second, p.first), t, a, nullptr)
                && !t.isEmpty())
            ++foundCount;
    }
    QVERIFY(foundCount * 5 > positions.size() * 3);

    const QString label = qEnvironmentVariable("QSYNEDIT_TOKEN_PROFILE_LABEL",
                                               QStringLiteral("candidate"));
    int budgetMs = qEnvironmentVariableIntValue("QSYNEDIT_CODE_PROFILE_BUDGET_MS");
    if (budgetMs <= 0)
        budgetMs = 400;

    for (bool withState : {false, true}) {
        QVector<double> runsUs;
        for (int r = 0; r < 5; ++r) {
            QString token;
            PTokenAttribute attr;
            TokenType type = TokenType::Default;
            PSyntaxState state;
            volatile int sink = 0;
            int batch = 1;
            qint64 count = 0;
            double msSum = 0.0;
            QElapsedTimer total;
            total.start();
            while (total.elapsed() < budgetMs && count < 20000000) {
                QElapsedTimer bt;
                bt.start();
                for (int i = 0; i < batch; ++i) {
                    const QPair<int, int> &p = positions.at(i % positions.size());
                    const CharPos pos(p.second, p.first);
                    if (withState)
                        queryEditor.getTokenAttr(pos, token, attr, state, &type);
                    else
                        queryEditor.getTokenAttr(pos, token, attr, &type);
                    sink += int(token.size()) + (attr ? 1 : 0) + int(type);
                }
                const double ms = bt.nsecsElapsed() / 1000000.0;
                count += batch;
                msSum += ms;
                if (ms < 2.0 && batch < (1 << 20))
                    batch *= 2;
                else if (ms > 40.0 && batch > 1)
                    batch = qMax(1, batch / 2);
            }
            QVERIFY(sink >= 0);
            runsUs.append(msSum * 1000.0 / double(count));
        }
        std::sort(runsUs.begin(), runsUs.end());
        qInfo().noquote() << QStringLiteral(
                    "TOKEN_QUERY_PROFILE,%1,%2,%3,%4,%5,%6,%7,%8,%9")
                .arg(label)
                .arg(QStringLiteral("miniaudio_code_rnd"))
                .arg(QStringLiteral("cpp"))
                .arg(withState ? QStringLiteral("state") : QStringLiteral("plain"))
                .arg(0).arg(0).arg(5)
                .arg(runsUs.at(runsUs.size() / 2), 0, 'f', 4)
                .arg(budgetMs);
    }
}

}
