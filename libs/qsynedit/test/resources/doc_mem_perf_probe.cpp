#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QFont>
#include <windows.h>
#include <psapi.h>
#include <algorithm>
#include <cstdio>
#include <vector>
#include "qsynedit/document.h"
#include "qsynedit/qsynedit.h"
#include "qsynedit/glyphcalculator.h"
#include "qsynedit/wraplayoutjob.h"
#include "qsynedit/syntaxer/cpp.h"

using namespace QSynedit;

static volatile long long g_sink = 0;

static double privMB() {
    PROCESS_MEMORY_COUNTERS pmc;
    GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc));
    return double(pmc.PagefileUsage) / (1024.0 * 1024.0);
}
static double wsMB() {
    PROCESS_MEMORY_COUNTERS pmc;
    GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc));
    return double(pmc.WorkingSetSize) / (1024.0 * 1024.0);
}

static QStringList readLines(const QString &path) {
    QFile f(path);
    f.open(QIODevice::ReadOnly);
    QStringList lines = QString::fromUtf8(f.readAll()).split('\n');
    for (QString &l : lines) while (l.endsWith(QLatin1Char('\r'))) l.chop(1);
    return lines;
}

template <typename F>
static double medianMs(int reps, F fn) {
    std::vector<double> v;
    for (int i = 0; i < reps; ++i) {
        QElapsedTimer t;
        t.start();
        fn();
        v.push_back(double(t.nsecsElapsed()) / 1e6);
    }
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    const QByteArray mode = argc > 1 ? argv[1] : "perf";
    const QString inputPath = argc > 2 ? QString::fromLocal8Bit(argv[2])
                                       : QStringLiteral("libs/qsynedit/test/resources/miniaudio.h");
    QStringList lines = readLines(inputPath);

    QFont font(QStringLiteral("Consolas"), 10);
    GlyphCalculator glyphCalc(font);
    auto syn = std::make_shared<CppSyntaxer>();

    if (mode == "mem") {
        const double basePriv = privMB();
        const double baseWs = wsMB();

        QElapsedTimer t0;
        t0.start();
        PDocument doc = std::make_shared<Document>();
        doc->setSyntaxer(syn);
        doc->setContents(lines);
        lines.clear();
        const double loadMs = double(t0.nsecsElapsed()) / 1e6;
        const double loadPriv = privMB();
        const double loadWs = wsMB();

        QElapsedTimer t1;
        t1.start();
        doc->reparseAll();
        const double reparseMs = double(t1.nsecsElapsed()) / 1e6;
        const double parsePriv = privMB();

        long long wrapChars = 0, wrapWidth = 0;
        std::vector<WrapLayout> wraps;
        wraps.reserve(doc->count());
        QElapsedTimer t2;
        t2.start();
        for (int i = 0; i < doc->count(); ++i) {
            WrapLayout w = computeWrapLayoutForLine(doc, i, syn.get(), glyphCalc, font, 800, true);
            wrapChars += w.segmentStartChars.last();
            wrapWidth += w.totalWidth;
            wraps.push_back(std::move(w));
        }
        g_sink = wrapChars + wrapWidth;
        const double wrapAllMs = double(t2.nsecsElapsed()) / 1e6;
        const double wrapPriv = privMB();
        const double wrapWs = wsMB();

    std::vector<double> wrapReadReps;
    for (int r = 0; r < 3; ++r) {
        QElapsedTimer tr;
        tr.start();
        long long s = 0;
        for (size_t wi = 0; wi < wraps.size(); ++wi) {
            auto gx = wraps[wi].glyphStartXList;
            const int n = gx.length();
            for (int k = 0; k < n; ++k) s += gx[k];
            s += n;
        }
        g_sink += s;
        wrapReadReps.push_back(double(tr.nsecsElapsed()) / 1e6);
    }
    std::sort(wrapReadReps.begin(), wrapReadReps.end());
    const double wrapGlyphXReadMs = wrapReadReps[1];

        printf("MEM_RESULT basePriv=%.2f baseWs=%.2f loadPrivDelta=%.2f loadWsDelta=%.2f loadMs=%.2f reparseMs=%.2f parsePrivDelta=%.2f wrapAllPrivDelta=%.2f wrapAllWsDelta=%.2f wrapAllMs=%.2f wrapGlyphXReadMs=%.2f lines=%d\n",
               basePriv, baseWs, loadPriv - basePriv, loadWs - baseWs, loadMs,
               reparseMs, parsePriv - basePriv, wrapPriv - basePriv, wrapWs - baseWs,
               wrapAllMs, wrapGlyphXReadMs, doc->count());
        fflush(stdout);
        return 0;
    }

    double setContentsMs[7], reparseMs[7], wrap20kMs[5];
    double glyphFetchOnlyMs[5];
    double glyphAllMs[5];
    for (int r = 0; r < 7; ++r) {
        PDocument d = std::make_shared<Document>();
        d->setSyntaxer(std::make_shared<CppSyntaxer>());
        setContentsMs[r] = medianMs(1, [&]{ d->setContents(lines); });
        if (r < 5)
            reparseMs[r] = medianMs(1, [&]{ d->reparseAll(); });
    }
    std::sort(setContentsMs, setContentsMs + 7);
    std::sort(reparseMs, reparseMs + 5);

    PDocument doc = std::make_shared<Document>();
    doc->setSyntaxer(syn);
    doc->setContents(lines);

    const QString orig = doc->getLine(20000);
    const double putNoParse = medianMs(5, [&]{
        doc->beginUpdate();
        for (int i = 0; i < 500; ++i)
            doc->putLine(20000, QStringLiteral("int value = 123;"), false);
        for (int i = 0; i < 500; ++i)
            doc->putLine(20000, orig, false);
        doc->endUpdate();
    });
    const double putParse = medianMs(5, [&]{
        for (int i = 0; i < 200; ++i) {
            doc->putLine(20000, QStringLiteral("int value = 123;"), true);
            doc->putLine(20000, orig, true);
        }
    });

    const QString braceOrig = doc->getLine(100);
    const double braceCascade = medianMs(5, [&]{
        for (int i = 0; i < 20; ++i) {
            doc->putLine(100, braceOrig + QLatin1Char('{'), true);
            doc->putLine(100, braceOrig, true);
        }
    });

    const double insDel = medianMs(5, [&]{
        for (int i = 0; i < 2000; ++i) {
            doc->insertLine(50000, QStringLiteral("int tmp;"), false);
            doc->deleteLine(50000, false);
        }
    });

    const double bulkDef = medianMs(5, [&]{
        doc->beginUpdate();
        doc->insertLinesDeferred(100, 20000);
        doc->endUpdate();
        doc->deleteLines(100, 20000, false);
    });

    double wrapTotal = 0;
    for (int r = 0; r < 5; ++r) {
        QElapsedTimer tw;
        tw.start();
        for (int i = 0; i < 20000; ++i) {
            WrapLayout w = computeWrapLayoutForLine(doc, i, syn.get(), glyphCalc, font, 800, true);
            wrapTotal += w.totalWidth;
        }
        wrap20kMs[r] = double(tw.nsecsElapsed()) / 1e6;
    }
    std::sort(wrap20kMs, wrap20kMs + 5);
    g_sink = static_cast<long long>(wrapTotal);

    for (int r = 0; r < 5; ++r) {
        QElapsedTimer tg;
        tg.start();
        long long s = 0;
        for (int i = 0; i < doc->count(); ++i) {
            auto list = doc->getGlyphStartCharList(i);
            s += list.size();
        }
        glyphFetchOnlyMs[r] = double(tg.nsecsElapsed()) / 1e6;
        g_sink += s;
    }
    std::sort(glyphFetchOnlyMs, glyphFetchOnlyMs + 5);

    for (int r = 0; r < 5; ++r) {
        QElapsedTimer tg;
        tg.start();
        long long s = 0;
        for (int i = 0; i < doc->count(); ++i) {
            auto list = doc->getGlyphStartCharList(i);
            const int n = list.size();
            for (int k = 0; k < n; ++k) s += list[k];
            s += n;
        }
        glyphAllMs[r] = double(tg.nsecsElapsed()) / 1e6;
        g_sink += s;
    }
    std::sort(glyphAllMs, glyphAllMs + 5);

    double seqQueryNs = -1;
#if SEQ_LOOKUP_MODE == 2 || SEQ_LOOKUP_MODE == 1
    std::vector<size_t> seqs(50000);
    for (size_t i = 0; i < 50000; ++i) seqs[i] = doc->getLineSeq(int(i) + 100);
    std::vector<size_t> targets;
    targets.reserve(500000);
    unsigned int seed = 12345;
    for (int i = 0; i < 500000; ++i) {
        seed = seed * 1664525u + 1013904223u;
        if (i % 2 == 0)
            targets.push_back(seqs[seed % 50000]);
        else
            targets.push_back((seed % 2000000u) + size_t(500000000));
    }
    size_t found = 0;
    QElapsedTimer tq;
    tq.start();
#if SEQ_LOOKUP_MODE == 2
    {
        Document::LockGuard guard(doc.get());
        for (int rep = 0; rep < 10; ++rep)
            for (size_t q : targets)
                if (doc->isLineSeqExistsNoLock(q)) ++found;
    }
#else
    for (int rep = 0; rep < 10; ++rep)
        for (size_t q : targets)
            if (doc->isLineSeqExists(q)) ++found;
#endif
    g_sink += static_cast<long long>(found);
    seqQueryNs = double(tq.nsecsElapsed()) / (10.0 * double(targets.size()));
#endif

    printf("PERF_RESULT setContentsMs=%.2f reparseMs=%.2f put1kNoParseMs=%.2f put400ParseMs=%.2f brace40EditsMs=%.2f insDel4kMs=%.2f bulkDef20kMs=%.2f wrap20kMs=%.2f seqQueryNs=%.2f glyphFetchOnlyMs=%.2f glyphAllMs=%.2f\n",
           setContentsMs[3], reparseMs[2], putNoParse, putParse,
           braceCascade, insDel, bulkDef, wrap20kMs[2], seqQueryNs,
           glyphFetchOnlyMs[2], glyphAllMs[2]);
    fflush(stdout);
    return 0;
}
