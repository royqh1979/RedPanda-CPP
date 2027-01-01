// Manual benchmark for C++ lineFlags-based auto-indent, state-diff incremental reparse,
// reparseAll and multi-line paste scaling. Not part of ctest; run via
// run_auto_indent_lineflags_bench.py.
#include <QApplication>
#include <QClipboard>
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QTest>
#include <algorithm>
#include <cstdio>
#include <memory>
#include <vector>

#include "qsynedit/qsynedit.h"
#include "qsynedit/document.h"
#include "qsynedit/syntaxer/cpp.h"
#include "qsynedit/formatter/cppformatter.h"

using namespace QSynedit;

static QString loadFile(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return QString();
    return QString::fromUtf8(f.readAll());
}

static QStringList splitClean(const QString &text)
{
    QStringList lines = text.split('\n');
    for (QString &s : lines) {
        while (s.endsWith(QLatin1Char('\r')))
            s.chop(1);
    }
    return lines;
}

static std::vector<int> sampleIndices(int count, int maxN, int salt)
{
    std::vector<int> out;
    if (count <= maxN) {
        for (int i = 0; i < count; ++i)
            out.push_back(i);
        return out;
    }
    unsigned int seed = 12345u + salt * 7919u;
    out.reserve(maxN);
    for (int i = 0; i < maxN; ++i) {
        seed = seed * 1664525u + 1013904223u;
        int pos = static_cast<int>((seed >> 8) % static_cast<unsigned int>(count));
        out.push_back(pos);
    }
    return out;
}

struct ScenarioSamples {
    QString name;
    std::vector<int> enterLines;
    std::vector<int> closeBraceLines;
    std::vector<int> openBraceLines;
    std::vector<int> elseLines;
    std::vector<int> parenContLines;
};

static ScenarioSamples collectSamples(const QString &tag, const QStringList &lines, const PDocument &doc)
{
    ScenarioSamples s;
    s.name = tag;
    std::vector<int> allLines(lines.size());
    for (int i = 0; i < lines.size(); ++i)
        allLines[i] = i;
    auto allIdx = sampleIndices(lines.size(), 12000, 1);
    for (int idx : allIdx) {
        if (idx <= 0 || idx >= lines.size())
            continue;
        const QString t = lines[idx].trimmed();
        PSyntaxState st = doc->getSyntaxState(idx);
        if (st && st->state == CppSyntaxer::rsUnknown && !t.isEmpty()) {
            s.enterLines.push_back(idx);
        }
        if (t.startsWith(QLatin1Char('}')) && s.closeBraceLines.size() < 1000)
            s.closeBraceLines.push_back(idx);
        if (t.startsWith(QLatin1Char('{')) && s.openBraceLines.size() < 1000)
            s.openBraceLines.push_back(idx);
        if (t.startsWith(QLatin1String("else")) && s.elseLines.size() < 1000)
            s.elseLines.push_back(idx);
        PSyntaxState prevSt = doc->getSyntaxState(idx - 1);
        if (st && prevSt && st->parenthesisLevel > prevSt->parenthesisLevel && st->state == CppSyntaxer::rsUnknown)
            s.parenContLines.push_back(idx);
    }
    auto trimVec = [](std::vector<int> &v, size_t n) {
        if (v.size() > n) {
            std::vector<int> r(n);
            for (size_t i = 0; i < n; ++i)
                r[i] = v[(i * v.size()) / n];
            v.swap(r);
        }
    };
    trimVec(s.enterLines, 2000);
    trimVec(s.closeBraceLines, 800);
    trimVec(s.openBraceLines, 600);
    trimVec(s.elseLines, 500);
    trimVec(s.parenContLines, 400);
    return s;
}

static void setupEdit(QSynEdit &edit, const QStringList &lines, bool autoIndent)
{
    EditorOptions opt = EditorOption::GroupUndo | EditorOption::TabIndent;
    if (autoIndent)
        opt |= EditorOption::AutoIndent;
    edit.setOptions(opt);
    edit.setTabSize(4);
    edit.setSyntaxer(std::make_shared<CppSyntaxer>());
    edit.setFormatter(std::make_shared<CppFormatter>());
    edit.loadContent(lines);
    edit.document()->reparseAll();
}

static void warmTokenCache(QSynEdit &edit)
{
    const int n = edit.lineCount();
    for (int i = 0; i < n; ++i)
        edit.document()->getLineTokenSnapshot(i);
}

static void runBench(QSynEdit &edit, const ScenarioSamples &s, const QString &fileTag, bool warm)
{
    if (warm)
        warmTokenCache(edit);
    PFormatter fmt = edit.formatter();
    struct Group { const char *tag; const std::vector<int> *idx; int mode; };
    std::vector<Group> groups{
        {"EnterNormal", &s.enterLines, 0},
        {"Input}", &s.closeBraceLines, 1},
        {"Input{", &s.openBraceLines, 2},
        {"Else", &s.elseLines, 3},
        {"ParenCont", &s.parenContLines, 4},
    };
    long long totalPairCalls = 0, totalPairNs = 0;
    long long totalCalcCalls = 0, totalCalcNs = 0;
    for (const auto &g : groups) {
        std::vector<double> pairAvg, calcAvg;
        for (int round = 0; round < 9; ++round) {
            QElapsedTimer tp, tc;
            qint64 pairNs = 0, calcNs = 0;
            long long n = 0;
            for (int line : *g.idx) {
                QString txt;
                switch (g.mode) {
                case 0: txt = edit.lineText(line).trimmed(); break;
                case 1: txt = QStringLiteral("}"); break;
                case 2: txt = QStringLiteral("{"); break;
                default: txt = edit.lineText(line).trimmed(); break;
                }
                tp.start();
                bool recalc = edit.formatter()->shouldRecalcIndent(line, &edit);
                (void)recalc;
                int a = fmt->calcIndentSpaces(line, txt, true, &edit);
                pairNs += tp.nsecsElapsed();
                tc.start();
                int b = fmt->calcIndentSpaces(line, txt, true, &edit);
                calcNs += tc.nsecsElapsed();
                if (a < -1000000 || b < -1000000)
                    printf("unexpected\n");
                ++n;
            }
            if (n > 0) {
                pairAvg.push_back(double(pairNs) / n / 1000.0);
                calcAvg.push_back(double(calcNs) / n / 1000.0);
                if (round >= 3) {
                    totalPairNs += pairNs;
                    totalCalcNs += calcNs;
                    totalPairCalls += n;
                    totalCalcCalls += n;
                }
            }
        }
        std::sort(pairAvg.begin(), pairAvg.end());
        std::sort(calcAvg.begin(), calcAvg.end());
        printf("AI_AVG file=%s warm=%d group=%s n=%zu medPair_us=%.3f medCalc_us=%.3f\n",
               qPrintable(fileTag), int(warm), g.tag, g.idx->size(),
               pairAvg.empty() ? 0.0 : pairAvg[4], calcAvg.empty() ? 0.0 : calcAvg[4]);
    }
    printf("AI_AVG_WEIGHTED file=%s warm=%d pair_us=%.3f calc_us=%.3f\n",
           qPrintable(fileTag), int(warm),
           totalPairCalls ? double(totalPairNs) / totalPairCalls / 1000.0 : 0.0,
           totalCalcCalls ? double(totalCalcNs) / totalCalcCalls / 1000.0 : 0.0);
}

static void runReparseBench(const QStringList &lines, const QString &fileTag)
{
    std::vector<double> times;
    for (int i = 0; i < 15; ++i) {
        QSynEdit edit;
        setupEdit(edit, lines, true);
        QElapsedTimer t;
        t.start();
        edit.document()->reparseAll();
        times.push_back(t.nsecsElapsed() / 1000.0);
    }
    std::sort(times.begin(), times.end());
    printf("REPARSE_ALL file=%s median_us=%.1f\n", qPrintable(fileTag), times[7]);
}

static void runPasteCase(const char *tag, const QString &blockText, bool autoInd)
{
    std::vector<double> tot;
    for (int r = 0; r < 9; ++r) {
        QSynEdit edit;
        setupEdit(edit, QStringList{"void target() {", "    int base = 0;", "}"}, autoInd);
        edit.setCaretPos(CharPos{0, 2});
        QElapsedTimer t;
        t.start();
        edit.setSelText(blockText);
        tot.push_back(t.nsecsElapsed() / 1000.0);
    }
    std::sort(tot.begin(), tot.end());
    printf("PASTE_SCALE %-10s ai=%d medTotal_us=%.1f\n", tag, int(autoInd), tot[4]);
}

static QStringList loadSlice(const QString &root, int maxLines)
{
    QFile f(root + QStringLiteral("/libs/qsynedit/test/resources/miniaudio.h"));
    f.open(QIODevice::ReadOnly);
    QStringList lines;
    for (const QString &l : QString::fromUtf8(f.readAll()).split('\n')) {
        QString s = l;
        while (s.endsWith(QLatin1Char('\r'))) s.chop(1);
        lines << s;
        if (lines.size() >= maxLines) break;
    }
    return lines;
}


static void runPutlineCase(const char *tag, const QStringList &lines, const QString &payload)
{
    PDocument doc = std::make_shared<Document>();
    doc->setSyntaxer(std::make_shared<CppSyntaxer>());
    doc->setContents(lines);
    const int n = doc->count();
    std::vector<int> pos;
    std::vector<QString> orig;
    quint32 seed = 13579u;
    for (int k = 0; k < 12; ++k) {
        seed = seed * 1664525u + 1013904223u;
        int p = int((seed >> 8) % (quint32)(n / 2)) + n / 4;
        pos.push_back(p);
        orig.push_back(doc->getLine(p));
    }
    // Warmup once
    for (int k = 0; k < (int)pos.size(); ++k) {
        doc->putLine(pos[k], payload, true);
        doc->putLine(pos[k], orig[k], true);
    }
    std::vector<double> times;
    for (int r = 0; r < 7; ++r) {
        QElapsedTimer t;
        t.start();
        for (int k = 0; k < (int)pos.size(); ++k) {
            doc->putLine(pos[k], payload, true);
            doc->putLine(pos[k], orig[k], true);
        }
        times.push_back(t.nsecsElapsed() / 1000.0 / pos.size() / 2.0);
    }
    std::sort(times.begin(), times.end());
    printf("PUT_BENCH case=%s med_us=%.1f min_us=%.1f\n", tag, times[3], times[0]);
    fflush(stdout);
}

static void runPutlineBench(const QString &root)
{
    const QStringList slice20k = loadSlice(root, 20000);
    const QStringList full = loadSlice(root, 95845);
    runPutlineCase("20k_plain", slice20k, QStringLiteral("int local_value = 12345;"));
    runPutlineCase("20k_open_brace", slice20k, QStringLiteral("if (cond) {"));
    runPutlineCase("20k_preproc_if", slice20k, QStringLiteral("#if defined(FEATURE)"));
    runPutlineCase("20k_preproc_else", slice20k, QStringLiteral("#else"));
    runPutlineCase("full_open_brace", full, QStringLiteral("if (cond) {"));
}

static void runBenchAll(const QString &root)
{
    const QStringList miniaudio = splitClean(loadFile(root + "/libs/qsynedit/test/resources/miniaudio.h"));
    const QStringList cppSrc = splitClean(loadFile(root + "/libs/qsynedit/qsynedit/syntaxer/cpp.cpp"));
    {
        QSynEdit e;
        setupEdit(e, miniaudio, true);
        ScenarioSamples s = collectSamples("miniaudio", miniaudio, e.document());
        runBench(e, s, "miniaudio", false);
        runBench(e, s, "miniaudio", true);
    }
    {
        QSynEdit e;
        setupEdit(e, cppSrc, true);
        ScenarioSamples s = collectSamples("cpp.cpp", cppSrc, e.document());
        runBench(e, s, "cpp.cpp", false);
        runBench(e, s, "cpp.cpp", true);
    }
    runReparseBench(miniaudio, "miniaudio");
    runReparseBench(cppSrc, "cpp.cpp");

    for (int n : {100, 200, 400, 800}) {
        QString h, code, ifelse;
        for (int i = 0; i < n; ++i) {
            if (i) { h += '\n'; code += '\n'; ifelse += '\n'; }
            h += QStringLiteral("#define MACRO_ITEM_%1 1").arg(i);
            code += QStringLiteral("int value_%1 = %1;").arg(i);
            static const QString pat[6] = {"if (a)", "x = 1;", "else", "y = 2;", "int k = 3;", "z = 4;"};
            ifelse += pat[i % 6];
        }
        char buf[32];
        snprintf(buf, sizeof(buf), "hash%d", n);
        runPasteCase(buf, h, true);
        runPasteCase(buf, h, false);
        snprintf(buf, sizeof(buf), "code%d", n);
        runPasteCase(buf, code, true);
        snprintf(buf, sizeof(buf), "ifelse%d", n);
        runPasteCase(buf, ifelse, true);
    }
}

static std::vector<QStringList> syntheticSnippets()
{
    std::vector<QStringList> v;
    auto add = [&v](const QString &s) { v.push_back(splitClean(s)); };
    add("void f() {\nif (a)\nx = 1;\nelse\ny = 2;\nz = 3;\n}");
    add("void f() {\nif (a) {\nx = 1;\n} else if (b) {\ny = 1;\n} else {\nz = 1;\n}\n}");
    add("void f() {\nif (a)\nif (b)\nx = 1;\nelse\ny = 1;\nz = 2;\n}");
    add("void f() {\nif (a)\nif (b)\nx = 1;\nelse\nif (c)\ny = 1;\n}");
    add("void f() {\nfor (int i = 0; i < n; ++i)\nfor (int j = 0; j < m; ++j)\na[i][j] = 0;\nt = 1;\n}");
    add("void f() {\nwhile (a)\nb = c();\nwhile (d)\ne = f();\ng = 1;\n}");
    add("void f() {\ndo\nx = f();\nwhile (x < 10);\ny = 1;\n}");
    add("void f() {\nfor (int i = 0;\ni < n;\n++i)\nx += i;\n}");
    add("void f() {\nif (\na &&\nb)\nx = 1;\ny = 2;\n}");
    add("void f() {\nif (a) {\n\n#define M 1\n\nx = 1;\n#endif\ny = 2;\n}");
    add("#define CHECK(x) if (!(x)) return\nvoid f() {\nCHECK(a);\nx = 1;\n}");
    add("void f() {\nif (a)\n#define BODY(x) x++\nBODY(a);\nz = 1;\n}");
    add("class C {\npublic:\nint f() {\nif (x)\nreturn 1;\nreturn 2;\n}\nprivate:\nint m;\n};");
    add("void f() {\nswitch (v) {\ncase 1:\nx = 1;\nbreak;\ncase 2:\nif (a)\ny = 2;\nbreak;\ndefault:\n}\n}");
    add("void f() {\ntry {\nx();\n} catch (const E &e) {\ny();\n} catch (...) {\nz();\n}\nw();\n}");
    add("void f() {\n/** doc\n* more\n*/\nif (a)\n/** inner\n* doc2\n*/\nx();\n}");
    add("void f() {\nauto l = []() {\nif (a)\nx();\nreturn 1;\n};\nint y = []{ return 2; }();\nz();\n}");
    add("void f() {\nstruct S { int a; int b; } s{1, 2};\nif (s.a)\ns.b = 2;\n}");
    add("void f() {\nif (a) if (b) x = 1; else y = 1;\nz = 2;\n}");
    add("void f() {\nif (a) x = 1; else y = 1;\nz = 2;\n}");
    add("void f() {\nif (a) { x = 1; } else { y = 2; }\nz = 3;\n}");
    add("if (top)\na = 1;\nb = 2;");
    add("if (a)\n{ \n x = 1;\n}\nelse\n{\ny = 2;\n}");
    add("void f() {\nif (a)\n;\nelse\ny = 1;\nz = 2;\n}");
    add("void f() {\nif (a)\n// comment\nx = 1;\n}");
    add("void f() {\nif (a)\n/* block comment\n   line2 */\nx = 1;\n}");
    add("void f() {\nconst char *s = \"if (x) { }\";\nif (a)\nx = 1;\n}");
    add("void f() {\nfor (;;)\nbreak;\nafter = 1;\n}");
    add("void f() {\nwhile (*p)\n*p++ = 0;\n*p = 1;\n}");
    add("void f() {\nif constexpr (a)\nif (b)\nx();\nelse\ny();\n}");
    return v;
}

static void runDump(const QString &outPath, const QString &root)
{
    QFile out(outPath);
    out.open(QIODevice::WriteOnly | QIODevice::Truncate);
    QTextStream ts(&out);

    const QStringList inputs{
        QString(), QStringLiteral("}"), QStringLiteral("{"),
        QStringLiteral("else"), QStringLiteral("else if (c)"),
        QStringLiteral("if (d)"), QStringLiteral("for (;;)"),
        QStringLiteral("int z = 1;"), QStringLiteral("public:"),
        QStringLiteral("case 2:"), QStringLiteral("#define X 1")
    };

    auto snippets = syntheticSnippets();
    int snIdx = 0;
    for (const QStringList &base : snippets) {
        for (int variant = 0; variant < 2; ++variant) {
            QStringList content = base;
            if (variant == 1) {
                // pre-indented variant: add 4 leading spaces on every line after first to stress reference leftSpaces
                for (int i = 1; i < content.size(); ++i)
                    content[i] = "    " + content[i];
            }
            QSynEdit edit;
            setupEdit(edit, content, true);
            PFormatter fmt = edit.formatter();
            const int n = edit.lineCount();
            for (int l = 1; l <= n; ++l) {
                for (const QString &txt : inputs) {
                    int r1 = fmt->calcIndentSpaces(l, txt, true, &edit);
                    int r2 = fmt->calcIndentSpaces(l, txt, false, &edit);
                    ts << "M\t" << snIdx << '\t' << variant << '\t' << l << '\t'
                       << QString::number(r1) << '\t' << QString::number(r2) << '\t'
                       << QString(txt).replace('\n', ' ').toUtf8().toBase64() << '\n';
                }
            }
        }
        ++snIdx;
    }

    // Sequential multi-line paste of synthetic snippets into contexts
    const QStringList contexts{
        QString(),
        QStringLiteral("void f() {\n"),
        QStringLiteral("void f() {\n\tif (q)\n"),
        QStringLiteral("void f() {\n\t")
    };
    for (int i = 0; i < static_cast<int>(snippets.size()); ++i) {
        for (int c = 0; c < contexts.size(); ++c) {
            QSynEdit edit;
            setupEdit(edit, QStringList{""}, true);
            edit.setCaretPos(CharPos{0, 0});
            edit.setSelText(contexts[c] + snippets[i].join('\n'));
            ts << "P\t" << i << '\t' << c << '\t' << edit.content().join('\n').toUtf8().toBase64() << '\n';
        }
    }

    // Real Enter and char typing on a subset of snippets
    for (int i = 0; i < static_cast<int>(snippets.size()); ++i) {
        const QStringList &base = snippets[i];
        for (int l = 0; l < base.size(); ++l) {
            {
                QSynEdit edit;
                setupEdit(edit, base, true);
                edit.setCaretPos(CharPos{edit.lineText(l).size(), l});
                QTest::keyPress(&edit, Qt::Key_Return);
                ts << "E\t" << i << '\t' << l << "\treturn\t"
                   << edit.content().join('\n').toUtf8().toBase64() << '\n';
            }
            for (char ch : {'}', '{', ':'}) {
                QSynEdit edit;
                setupEdit(edit, base, true);
                edit.setCaretPos(CharPos{0, l});
                QTest::keyPress(&edit, ch == '}' ? Qt::Key_BraceRight : (ch == '{' ? Qt::Key_BraceLeft : Qt::Key_Colon));
                ts << "K\t" << i << '\t' << l << '\t' << ch << "\t"
                   << edit.content().join('\n').toUtf8().toBase64() << '\n';
            }
        }
    }

    // Real files: sample positions, calcIndentSpaces with several lineText values
    const QStringList files{
        root + "/libs/qsynedit/test/resources/miniaudio.h",
        root + "/libs/qsynedit/qsynedit/syntaxer/cpp.cpp"
    };
    for (int fi = 0; fi < files.size(); ++fi) {
        QStringList lines = splitClean(loadFile(files[fi]));
        QSynEdit edit;
        setupEdit(edit, lines, true);
        PFormatter fmt = edit.formatter();
        std::vector<int> idxs = sampleIndices(lines.size(), 8000, 42 + fi);
        int count = 0;
        for (int l : idxs) {
            if (l <= 0 || l >= edit.lineCount())
                continue;
            PSyntaxState st = edit.lineSyntaxState(l - 1);
            if (!st)
                continue;
            QString txt = edit.lineText(l).trimmed();
            for (const QString &cand : {txt, QStringLiteral("}"), QStringLiteral("{"), QStringLiteral("else")}) {
                int r = fmt->calcIndentSpaces(l, cand, true, &edit);
                ts << "R\t" << fi << '\t' << l << '\t' << r << '\t'
                   << cand.toUtf8().toBase64() << '\n';
            }
            ++count;
        }
    }
    out.close();
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    if (argc >= 2 && QString::fromLocal8Bit(argv[1]) == QLatin1String("dump")) {
        const QString root = argc >= 3 ? QString::fromLocal8Bit(argv[3]) : QStringLiteral(".");
        runDump(QString::fromLocal8Bit(argv[2]), root);
        return 0;
    }
    QString root = QStringLiteral(".");
    if (argc >= 2 && QString::fromLocal8Bit(argv[1]) == QLatin1String("bench")) {
        if (argc >= 3) root = QString::fromLocal8Bit(argv[2]);
    } else if (argc >= 2) {
        root = QString::fromLocal8Bit(argv[1]);
    }
    runBenchAll(root);
    runPutlineBench(root);
    return 0;
}
