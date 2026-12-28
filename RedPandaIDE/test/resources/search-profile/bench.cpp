#include <QApplication>
#include <QElapsedTimer>
#include <QProgressDialog>
#include <algorithm>
#include <cstdio>
#include <vector>
#include "filesearchengine.h"
#include <qsynedit/searcher/basicsearcher.h>

static double medianOf(std::vector<double> v)
{
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

static QString baseCommandOld(QString command)
{
    if (command.startsWith('~'))
        command.remove(0, 1);
    int angle = command.indexOf('<');
    if (angle >= 0)
        command.truncate(angle);
    return command;
}

static QStringView baseCommandNew(QStringView command)
{
    if (command.startsWith(QLatin1Char('~')))
        command = command.mid(1);
    const int angle = command.indexOf(QLatin1Char('<'));
    if (angle >= 0)
        command = command.left(angle);
    return command;
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    const QString mode = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QStringLiteral("search");

    if (mode == QStringLiteral("search")) {
        QStringList lines;
        lines.reserve(4000);
        for (int i = 0; i < 4000; ++i) {
            if (i % 4 == 0)
                lines.append(QStringLiteral("int value_%1 = value(%2) + Value(3) + otherValue;").arg(i).arg(i));
            else if (i % 4 == 1)
                lines.append(QStringLiteral("int unrelated_%1 = computeSomething(%2) + delta;").arg(i).arg(i));
            else
                lines.append(QStringLiteral("// comment line %1: value mention and more text abcdefghijklmnop").arg(i));
        }
        FileSearchEngine engine;
        QSynedit::SearchQuery qCi{"value", false, false, false};
        QSynedit::SearchQuery qCs{"value", false, true, false};
        for (int warm = 0; warm < 3; ++warm)
            engine.searchText(QStringLiteral("bench.cpp"), lines, qCi, {});

        std::vector<double> ciMs, csMs, denseMs;
        int lastMatchesCi = 0, lastMatchesCs = 0;
        for (int r = 0; r < 9; ++r) {
            QElapsedTimer t;
            t.start();
            int m1 = engine.searchText(QStringLiteral("bench.cpp"), lines, qCi, {});
            double t1 = t.nsecsElapsed() / 1e6;
            t.restart();
            int m2 = engine.searchText(QStringLiteral("bench.cpp"), lines, qCs, {});
            double t2 = t.nsecsElapsed() / 1e6;
            if (r >= 2) {
                ciMs.push_back(t1);
                csMs.push_back(t2);
            }
            lastMatchesCi = m1;
            lastMatchesCs = m2;
        }

        QSynedit::BasicSearcher basic;
        basic.setPattern(QStringLiteral("ab"));
        const QString denseLine = QStringLiteral("ab--").repeated(500);
        quint64 sink = 0;
        for (int r = 0; r < 9; ++r) {
            QElapsedTimer t;
            t.start();
            for (int k = 0; k < 3000; ++k)
                sink += (quint64)basic.findAll(denseLine).size();
            if (r >= 2)
                denseMs.push_back(t.nsecsElapsed() / 1e6);
        }
        std::printf("SEARCH ciMs=%.3f csMs=%.3f denseMs=%.3f matchesCi=%d matchesCs=%d sink=%llu\n",
                    medianOf(ciMs), medianOf(csMs), medianOf(denseMs),
                    lastMatchesCi, lastMatchesCs, (unsigned long long)sink);
        fflush(stdout);
    }

    if (mode == QStringLiteral("progress")) {
        const int N = 8000;
        volatile quint64 workSink = 0;
        std::vector<double> workOnlyMs, oldLoopMs, newLoopMs;
        int oldUpdates = 0, newUpdates = 0;
        for (int r = 0; r < 9; ++r) {
            QElapsedTimer t0;
            t0.start();
            for (int i = 1; i <= N; ++i) {
                for (int s = 0; s < 400; ++s)
                    workSink += (quint64)(i + s);
            }
            double baseOnly = t0.nsecsElapsed() / 1e6;

            QProgressDialog dlg1(QStringLiteral("Searching..."), QStringLiteral("Abort"), 0, N);
            dlg1.setWindowModality(Qt::WindowModal);
            dlg1.show();
            QElapsedTimer timer;
            timer.start();
            int pumpsOld = 0;
            for (int i = 1; i <= N; ++i) {
                dlg1.setValue(i);
                dlg1.setLabelText(QStringLiteral("Searching %1/%2...").arg(i).arg(N));
                QCoreApplication::processEvents();
                ++pumpsOld;
                if (dlg1.wasCanceled())
                    break;
            }
            double oldLoop = timer.nsecsElapsed() / 1e6;
            dlg1.close();

            QProgressDialog dlg2(QStringLiteral("Searching..."), QStringLiteral("Abort"), 0, N);
            dlg2.setWindowModality(Qt::WindowModal);
            dlg2.show();
            QElapsedTimer timer2;
            timer2.start();
#ifdef AFTER_BUILD
            SearchProgressThrottle throttle(60);
#endif
            int pumpsNew = 0;
            for (int i = 1; i <= N; ++i) {
#ifdef AFTER_BUILD
                if (throttle.shouldUpdateAt(timer2.elapsed())) {
                    dlg2.setLabelText(QStringLiteral("Searching %1/%2...").arg(i).arg(N));
                    dlg2.setValue(i);
                    ++pumpsNew;
                }
                if (dlg2.wasCanceled())
                    break;
#else
                dlg2.setValue(i);
                dlg2.setLabelText(QStringLiteral("Searching %1/%2...").arg(i).arg(N));
                QCoreApplication::processEvents();
                ++pumpsNew;
#endif
            }
            double newLoop = timer2.nsecsElapsed() / 1e6;
            dlg2.close();

            if (r >= 2) {
                workOnlyMs.push_back(baseOnly);
                oldLoopMs.push_back(oldLoop);
                newLoopMs.push_back(newLoop);
                oldUpdates = pumpsOld;
                newUpdates = pumpsNew;
            }
        }
        std::printf("PROGRESS workOnlyMs=%.2f oldLoopMs=%.2f newLoopMs=%.2f oldUpdates=%d newUpdates=%d sink=%llu\n",
                    medianOf(workOnlyMs), medianOf(oldLoopMs), medianOf(newLoopMs),
                    oldUpdates, newUpdates, (unsigned long long)workSink);
        fflush(stdout);
    }

    if (mode == QStringLiteral("base")) {
        const QStringList names{
            QStringLiteral("foo"), QStringLiteral("foo<int>"), QStringLiteral("~Widget"),
            QStringLiteral("bar<std::vector<int>>"), QStringLiteral("simple")};
        std::vector<double> oldMs, newMs;
        quint64 sumOld = 0, sumNew = 0;
        for (int r = 0; r < 9; ++r) {
            QElapsedTimer t;
            t.start();
            for (int i = 0; i < 500000; ++i)
                sumOld += (quint64)baseCommandOld(names.at(i % 5)).size();
            double o = t.nsecsElapsed() / 1e6;
            t.restart();
            for (int i = 0; i < 500000; ++i)
                sumNew += (quint64)baseCommandNew(names.at(i % 5)).size();
            double n = t.nsecsElapsed() / 1e6;
            if (r >= 2) {
                oldMs.push_back(o);
                newMs.push_back(n);
            }
        }
        std::printf("BASE oldMs=%.3f newMs=%.3f sumOld=%llu sumNew=%llu\n",
                    medianOf(oldMs), medianOf(newMs),
                    (unsigned long long)sumOld, (unsigned long long)sumNew);
        fflush(stdout);
    }
    return 0;
}
