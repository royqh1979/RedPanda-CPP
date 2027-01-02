#include <QTest>
#include <qsynedit/syntaxer/cpp.h>
#include "../src/formatter/codeformatter.h"
#include "../src/parser/cppparser.h"
#include "test_codeformatter.h"
#include "test_parser_utils.h"

using namespace CodeFormat;
using QSynedit::CharPos;
using QSynedit::CppSyntaxer;
using QSynedit::LineToken;
using QSynedit::TokenScanMeta;
using QSynedit::TokenType;

namespace {

QVector<LineTokensInput> scanLinesForTest(const QString &code)
{
    QStringList lines = code.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
    QVector<LineTokensInput> result(lines.size());
    CppSyntaxer syn;
    for (int i = 0; i < lines.size(); ++i) {
        const QString &text = lines.at(i);
        syn.setLine(i, text, size_t(i) + 1);
        LineTokensInput in;
        in.text = text;
        in.tokensComplete = true;
        int expectedPos = 0;
        while (!syn.eol()) {
            int pos = 0, len = 0;
            const TokenScanMeta meta = syn.currentCacheTokenMeta(pos, len);
            if (len == 0) {
                syn.next();
                continue;
            }
            if (pos != expectedPos || pos + len > text.size()
                    || meta.attrSlot < 0 || meta.attrSlot > 255
                    || !syn.hasAttributeSlot(meta.attrSlot)
                    || meta.lexState < 0 || meta.lexState > 255) {
                in.tokensComplete = false;
            }
            in.tokens.append(LineToken::fromScanMeta(pos, meta));
            expectedPos = pos + len;
            syn.next();
        }
        if (expectedPos != text.size())
            in.tokensComplete = false;
        result[i] = in;
    }
    return result;
}

QStringList nonSpaceTokenTexts(const QVector<LineTokensInput> &in)
{
    QStringList texts;
    CppSyntaxer syn;
    for (int i = 0; i < in.size(); ++i) {
        const QString &text = in[i].text;
        syn.setLine(i, text, size_t(i) + 1);
        while (!syn.eol()) {
            int pos = 0, len = 0;
            syn.currentCacheTokenMeta(pos, len);
            if (len > 0 && pos >= 0 && pos + len <= text.size()
                    && syn.getTokenType() != TokenType::Space) {
                texts.append(text.mid(pos, len));
            }
            syn.next();
        }
    }
    return texts;
}

bool isAllWhitespaceText(const QString &s)
{
    for (const QChar &c : s) {
        if (c == QLatin1Char(' ') || c == QLatin1Char('\t')
                || c == QLatin1Char('\n') || c == QLatin1Char('\r'))
            continue;
        return false;
    }
    return true;
}

void runFormatAndVerify(const QString &code, const FormatOptions &opt, QString &outResult,
                        const LineRange &range = LineRange{},
                        const SemanticHints *hints = nullptr)
{
    QVector<LineTokensInput> in = scanLinesForTest(code);
    const QStringList beforeToks = nonSpaceTokenTexts(in);

    FormatRequest req;
    req.lines = in;
    req.lineRange = range;
    req.options = opt;
    req.hints = hints;
    QVector<TextReplacement> edits = formatLines(req);

    QString origJoined;
    for (int i = 0; i < in.size(); ++i) {
        if (i > 0)
            origJoined.append(QLatin1Char('\n'));
        origJoined.append(in[i].text);
    }
    QVector<qint64> prefix(in.size() + 1, 0);
    for (int i = 0; i < in.size(); ++i)
        prefix[i + 1] = prefix[i] + in[i].text.size() + 1;

    qint64 prevEnd = 0;
    for (const TextReplacement &r : edits) {
        const qint64 a = prefix[r.from.line] + r.from.ch;
        const qint64 b = prefix[r.to.line] + r.to.ch;
        QVERIFY2(a >= prevEnd && b >= a, "edits must be sorted and non-overlapping");
        QVERIFY2(isAllWhitespaceText(origJoined.mid(int(a), int(b - a))),
                 "edits must only cover whitespace");
        QVERIFY2(isAllWhitespaceText(r.newText), "replacement must be whitespace");
        prevEnd = b;
    }

    QString out = applyReplacementsToLines(in, edits);
    const QStringList afterToks = nonSpaceTokenTexts(scanLinesForTest(out));
    if (afterToks != beforeToks) {
        qWarning() << "BEFORE:\n" << code << "\nOUT:\n" << out;
    }
    QCOMPARE(afterToks, beforeToks);

    if (!hints) {
        QVector<LineTokensInput> in2 = scanLinesForTest(out);
        FormatRequest req2;
        req2.lines = in2;
        req2.lineRange = range;
        req2.options = opt;
        QVector<TextReplacement> edits2 = formatLines(req2);
        const QString out2 = applyReplacementsToLines(in2, edits2);
        if (out2 != out)
            qWarning() << "PASS1:\n" << out << "\nPASS2:\n" << out2;
        QCOMPARE(out2, out);
    } else {
        // With fixed value hints, running the same request twice must be deterministic.
        req.lines = scanLinesForTest(code);
        QVector<TextReplacement> editsAgain = formatLines(req);
        QCOMPARE(applyReplacementsToLines(req.lines, editsAgain), out);
    }
    outResult = out;
}

}

void TestCodeFormatter::test_preserve_default_basic()
{
    const QString in = QStringLiteral("void  f( int*  p ){\nint a=1;\nif(a>0){a++;}\n}");
    const QString expected = QStringLiteral("void f(int* p) {\n    int a = 1;\n    if (a > 0) { a++; }\n}");
    QString out;
    runFormatAndVerify(in, FormatOptions::defaults(), out);
    QCOMPARE(out, expected);
}

void TestCodeFormatter::test_attach_preset_blocks_and_else()
{
    const QString in = QStringLiteral("void f(){\nif(x){foo(x);}\nelse{\nbar();\n}\n}");
    const QString expected = QStringLiteral("void f() {\n    if (x) {\n        foo(x);\n    } else {\n        bar();\n    }\n}");
    QString out;
    runFormatAndVerify(in, FormatOptions::presetAttach(), out);
    QCOMPARE(out, expected);
}

void TestCodeFormatter::test_allman_preset_blocks()
{
    const QString in = QStringLiteral("void f(){\nif(x){foo(x);}\nelse{\nbar();\n}\n}");
    const QString expected = QStringLiteral("void f()\n{\n    if (x)\n    {\n        foo(x);\n    }\n    else\n    {\n        bar();\n    }\n}");
    QString out;
    runFormatAndVerify(in, FormatOptions::presetAllman(), out);
    QCOMPARE(out, expected);
}

void TestCodeFormatter::test_init_lists_lambdas_and_pointers()
{
    const QString in = QStringLiteral(
        "int* p=nullptr;\n"
        "std::vector<int> v={1,2,3};\n"
        "auto fn=[](int a,int b){return a+b;};");
    const QString expected = QStringLiteral(
        "int* p = nullptr;\n"
        "std::vector<int> v = {1, 2, 3};\n"
        "auto fn = [](int a, int b) {\n    return a + b;\n};");
    QString out;
    runFormatAndVerify(in, FormatOptions::presetAttach(), out);
    QCOMPARE(out, expected);
}

void TestCodeFormatter::test_for_semicolons_preprocessor_and_comments()
{
    const QString in = QStringLiteral(
        "for(int i=0;i<3;i++){sum+=i;}\n"
        "#define MAX(a,b) ((a)>(b)?(a):(b))\n"
        "// comment  { }\n"
        "if(x) // tail comment\n"
        "y();");
    const QString expected = QStringLiteral(
        "for (int i = 0; i < 3; i++) { sum += i; }\n"
        "#define MAX(a,b) ((a)>(b)?(a):(b))\n"
        "// comment  { }\n"
        "if (x) // tail comment\n"
        "    y();");
    QString out;
    runFormatAndVerify(in, FormatOptions::defaults(), out);
    QCOMPARE(out, expected);
}

void TestCodeFormatter::test_unbraced_control_body_indent()
{
    const QString in = QStringLiteral("void f() {\nif (a)\nfoo();\nelse\nbar();\n}");
    const QString expected = QStringLiteral("void f() {\n    if (a)\n        foo();\n    else\n        bar();\n}");
    QString out;
    runFormatAndVerify(in, FormatOptions::defaults(), out);
    QCOMPARE(out, expected);
}

void TestCodeFormatter::test_tokens_incomplete_line_untouched()
{
    const QString code = QStringLiteral("int   a=1;\n");
    QVector<LineTokensInput> in = scanLinesForTest(code);
    in[0].tokensComplete = false;
    FormatRequest req;
    req.lines = in;
    req.options = FormatOptions::defaults();
    req.lineRange = LineRange{};
    QVERIFY(formatLines(req).isEmpty());
}

void TestCodeFormatter::test_line_range_only_changes_selected_lines()
{
    const QString in = QStringLiteral("int  a = 1;\nint   b = 2;\nint  c = 3;");
    LineRange range;
    range.startLine = 1;
    range.endLine = 1;
    const QString expected = QStringLiteral("int  a = 1;\nint b = 2;\nint  c = 3;");
    QString out;
    runFormatAndVerify(in, FormatOptions::defaults(), out, range);
    QCOMPARE(out, expected);
}

void TestCodeFormatter::test_column_reflow()
{
    FormatOptions opt = FormatOptions::defaults();
    opt.reflowMode = ReflowMode::ReflowToColumnLimit;
    opt.columnLimit = 40;
    const QString in = QStringLiteral(
        "void call(int alpha, int beta, int gamma, int delta, int epsilon);");
    QString out;
    runFormatAndVerify(in, opt, out);
    QVERIFY(out.contains(QLatin1Char('\n')));
}

void TestCodeFormatter::test_semantic_hints_braces_and_types()
{
    // Parser semantic hints: Foo is a type name -> 'Foo* p'; bar is a value -> 'bar * x'.
    const QString code = QStringLiteral("Foo*p;\nbar*x;");
    QVector<LineTokensInput> input = scanLinesForTest(code);
    SemanticHints hints;
    hints.identifierIsType.insert(hintKey(0, 0), true);
    hints.identifierIsType.insert(hintKey(1, 0), false);

    FormatOptions opt = FormatOptions::defaults();
    opt.pointerAlignment = PointerAlign::LeftStar;
    FormatRequest req;
    req.lines = input;
    req.options = opt;
    req.hints = &hints;
    const QString out = applyReplacementsToLines(input, formatLines(req));
    QCOMPARE(out, QStringLiteral("Foo* p;\nbar * x;"));
    QCOMPARE(nonSpaceTokenTexts(scanLinesForTest(out)), nonSpaceTokenTexts(input));

    // Brace hint classifies an ambiguous trailing brace after call-like header as Function block:
    // without hint it would be heuristics; with explicit Function hint + function wrap Attach/Break it follows function.
    const QString bcode = QStringLiteral("auto x = expr {int a;};\n");
    QVector<LineTokensInput> bin = scanLinesForTest(bcode);
    SemanticHints bh;
    const int braceCh = bcode.indexOf(QLatin1Char('{'));
    bh.braceKinds.insert(hintKey(0, braceCh), uint8_t(HintBraceKind::InitList));
    FormatOptions bOpt = FormatOptions::presetAllman(); // Allman breaks block braces, keeps init braces inline
    FormatRequest bReq;
    bReq.lines = bin;
    bReq.options = bOpt;
    bReq.hints = &bh;
    QVector<TextReplacement> bEdits1 = formatLines(bReq);
    const QString bout1 = applyReplacementsToLines(bin, bEdits1);
    // Hinted InitList keeps inline braces (no newline inside), unlike block brace under Allman.
    QCOMPARE(bout1, QStringLiteral("auto x = expr{int a;};\n"));
    // Deterministic for fixed hints and same input coordinates
    QVector<TextReplacement> bEdits2 = formatLines(bReq);
    QCOMPARE(applyReplacementsToLines(bin, bEdits2), bout1);
    QCOMPARE(nonSpaceTokenTexts(scanLinesForTest(bout1)), nonSpaceTokenTexts(bin));
}

void TestCodeFormatter::test_apply_indent_settings_mapping()
{
    FormatOptions opt = FormatOptions::defaults();
    applyIndentSettings(opt, false, 3, 4);
    QVERIFY(!opt.useTabs);
    QCOMPARE(opt.indentWidth, 3);
    QCOMPARE(opt.tabWidth, 4);
    QCOMPARE(opt.continuationIndent, 3);

    QVector<LineTokensInput> lines = scanLinesForTest(
        QStringLiteral("void f(){\nint a=1;\n}"));
    FormatRequest req;
    req.lines = lines;
    req.options = opt;
    QString out = applyReplacementsToLines(lines, formatLines(req));
    QVERIFY(out.contains(QStringLiteral("\n   int a = 1;\n")));

    // Tab step columns follow tabWidth (like CppIndenter indentStepWidth), ignoring
    // stale spaces indentWidth.
    applyIndentSettings(opt, true, 2, 4);
    QVERIFY(opt.useTabs);
    QCOMPARE(opt.indentWidth, 4);
    QCOMPARE(opt.tabWidth, 4);
    QCOMPARE(opt.continuationIndent, 4);

    req.options = opt;
    out = applyReplacementsToLines(lines, formatLines(req));
    QVERIFY(out.contains(QStringLiteral("\n\tint a = 1;\n")));
}

void TestCodeFormatter::test_compress_blank_lines_option()
{
    const QString input = QStringLiteral(
        "void f(){\n"
        "\n\n\n"
        "int a=1;\n"
        "\n\n"
        "int b=2;\n"
        "\n"
        "}");
    // Default option keeps all blank lines untouched.
    {
        QString out;
        runFormatAndVerify(input, FormatOptions::defaults(), out);
        QCOMPARE(out.split(QLatin1Char('\n'), Qt::KeepEmptyParts).size(), 10);
        QCOMPARE(out.split(QLatin1Char('\n'), Qt::KeepEmptyParts).count(QString()), 6);
    }
    // Compress to at most 1 blank line.
    {
        FormatOptions opt = FormatOptions::defaults();
        opt.compressBlankLines = true;
        opt.maxBlankLines = 1;
        QString out;
        runFormatAndVerify(input, opt, out);
        QCOMPARE(out, QStringLiteral("void f() {\n\n    int a = 1;\n\n    int b = 2;\n\n}"));
    }
    // Compress to at most 2 blank lines.
    {
        FormatOptions opt = FormatOptions::defaults();
        opt.compressBlankLines = true;
        opt.maxBlankLines = 2;
        QString out;
        runFormatAndVerify(input, opt, out);
        QCOMPARE(out, QStringLiteral("void f() {\n\n\n    int a = 1;\n\n\n    int b = 2;\n\n}"));
    }
    // Across presets with different preserveBraces / braceWrap modes.
    for (const FormatOptions &base : {FormatOptions::defaults(), FormatOptions::presetLLVM(),
                                      FormatOptions::presetAllman(), FormatOptions::presetGoogle()}) {
        for (int maxB : {1, 2}) {
            FormatOptions opt = base;
            opt.compressBlankLines = true;
            opt.maxBlankLines = maxB;
            QString out;
            runFormatAndVerify(input, opt, out);
        }
    }
}

namespace {
QStringList nonEmptyLinesOf(const QString &text)
{
    QStringList res;
    const QStringList all = text.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
    for (const QString &l : all) {
        if (!l.isEmpty())
            res.append(l);
    }
    return res;
}
}

void TestCodeFormatter::test_after_definition_blank_rules_each_category()
{
    const QStringList items{
        QStringLiteral("class C { public: int m() { return 1; } };"),
        QStringLiteral("struct S { int x; } s1, s2;"),
        QStringLiteral("union U { int i; };"),
        QStringLiteral("enum class E { A, B };"),
        QStringLiteral("namespace N { int x; }"),
        QStringLiteral("extern \"C\" { int g(); }"),
        QStringLiteral("void freeFn() { int a = 0; }"),
        QStringLiteral("auto lam = []{ return 1; };"),
        QStringLiteral("int afterVar = 0;")
    };
    // Index of anchor original line for each DefBlankCategory order.
    const QVector<int> anchorLineForCat{6, 0, 1, 2, 3, 4, 5};
    QCOMPARE(anchorLineForCat.size(), int(DefBlankCategory::Count));

    const QString compactInput = items.join(QLatin1Char('\n'));
    const QString gapInput = items.join(QStringLiteral("\n\n\n")); // 2 blank lines everywhere

    // 1) Each category Ensure independently on input with zero blank lines.
    {
        QString baseOut;
        runFormatAndVerify(compactInput, FormatOptions::defaults(), baseOut);
        const QStringList baseLines = baseOut.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
        QCOMPARE(baseLines.size(), items.size());
        for (int c = 0; c < int(DefBlankCategory::Count); ++c) {
            FormatOptions opt = FormatOptions::defaults();
            opt.afterDefBlank[size_t(c)] = AfterDefBlankMode::Ensure;
            QString out;
            runFormatAndVerify(compactInput, opt, out);
            QStringList expected = baseLines;
            expected.insert(anchorLineForCat[c] + 1, QString());
            QCOMPARE(out.split(QLatin1Char('\n'), Qt::KeepEmptyParts), expected);
        }
    }

    // 2) Each category Remove independently on input with 2 blank lines everywhere.
    {
        QString baseOut;
        runFormatAndVerify(gapInput, FormatOptions::defaults(), baseOut);
        const QStringList baseNonEmpty = nonEmptyLinesOf(baseOut);
        QCOMPARE(baseNonEmpty.size(), items.size());
        for (int c = 0; c < int(DefBlankCategory::Count); ++c) {
            FormatOptions opt = FormatOptions::defaults();
            opt.afterDefBlank[size_t(c)] = AfterDefBlankMode::Remove;
            QString out;
            runFormatAndVerify(gapInput, opt, out);
            QStringList expected;
            for (int k = 0; k < baseNonEmpty.size(); ++k) {
                expected.append(baseNonEmpty[k]);
                if (k < baseNonEmpty.size() - 1) {
                    const int blanksAfter = (k == anchorLineForCat[c]) ? 0 : 2;
                    for (int b = 0; b < blanksAfter; ++b)
                        expected.append(QString());
                }
            }
            QCOMPARE(out.split(QLatin1Char('\n'), Qt::KeepEmptyParts), expected);
        }
    }

    // 3) Ensure semantics = minimum 1 (does not remove extra blanks); Remove + global cap
    // and Ensure + global cap precedence.
    {
        const QString extraInput = QStringLiteral("void f() {\n    int a = 1;\n}\n\n\n\nint g() {\n    return 2;\n}");
        FormatOptions opt = FormatOptions::defaults();
        opt.afterDefBlank[size_t(DefBlankCategory::Function)] = AfterDefBlankMode::Ensure;
        QString out;
        runFormatAndVerify(extraInput, opt, out);
        // Extra blank lines preserved when global compress is off and blank >= 1.
        QVERIFY(out.contains(QStringLiteral("}\n\n\n\nint g")));

        // With compress max 2, extra blanks above are capped to 2 while 0-blank gaps get 1.
        const QString twoGaps = QStringLiteral("void f() {\n    int a = 1;\n}\n\n\n\nint g() {\n    return 2;\n}\nint h() {\n    return 3;\n}");
        FormatOptions optCap = opt;
        optCap.compressBlankLines = true;
        optCap.maxBlankLines = 2;
        runFormatAndVerify(twoGaps, optCap, out);
        QVERIFY(out.contains(QStringLiteral("}\n\n\nint g")));
        QVERIFY(out.contains(QStringLiteral("}\n\nint h")));

        // Remove stays 0 even if global cap is larger.
        FormatOptions optRem = FormatOptions::defaults();
        optRem.afterDefBlank[size_t(DefBlankCategory::Function)] = AfterDefBlankMode::Remove;
        optRem.compressBlankLines = true;
        optRem.maxBlankLines = 5;
        runFormatAndVerify(extraInput, optRem, out);
        QVERIFY(out.contains(QStringLiteral("}\nint g")));
    }
}

void TestCodeFormatter::test_blank_rules_edge_cases_and_cross_presets()
{
    // typedef anonymous struct with declarator name belongs to Struct, not Class.
    const QString td = QStringLiteral("typedef struct { int a; } Foo;\nint x=1;\n");
    {
        FormatOptions optS = FormatOptions::defaults();
        optS.afterDefBlank[size_t(DefBlankCategory::Struct)] = AfterDefBlankMode::Ensure;
        QString out;
        runFormatAndVerify(td, optS, out);
        QCOMPARE(out, QStringLiteral("typedef struct { int a; } Foo;\n\nint x = 1;\n"));

        FormatOptions optC = FormatOptions::defaults();
        optC.afterDefBlank[size_t(DefBlankCategory::Class)] = AfterDefBlankMode::Ensure;
        runFormatAndVerify(td, optC, out);
        QCOMPARE(out, QStringLiteral("typedef struct { int a; } Foo;\nint x = 1;\n"));    }

    // Type anchor is ';' even if ';' sits on its own line: no blank inserted before ';'.
    {
        const QString splitSemi = QStringLiteral("class C {\n}\n;\nint x = 1;\n");
        FormatOptions opt = FormatOptions::defaults();
        opt.afterDefBlank[size_t(DefBlankCategory::Class)] = AfterDefBlankMode::Ensure;
        QString out;
        runFormatAndVerify(splitSemi, opt, out);
        const QStringList ls = out.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
        int semiLine = -1;
        for (int i = 0; i < ls.size(); ++i) {
            if (ls[i].trimmed() == QLatin1String(";")) {
                semiLine = i;
                break;
            }
        }
        QVERIFY(semiLine > 0);
        QCOMPARE(ls[semiLine - 1].trimmed(), QStringLiteral("}"));
        QVERIFY(ls[semiLine + 1].isEmpty());
    }

    // Anonymous namespace and multi-line member function body classification.
    {
        const QString anon = QStringLiteral("namespace {\nint a = 1;\n}\nint b = 2;\n");
        FormatOptions opt = FormatOptions::defaults();
        opt.afterDefBlank[size_t(DefBlankCategory::Namespace)] = AfterDefBlankMode::Ensure;
        QString out;
        runFormatAndVerify(anon, opt, out);
        const QStringList ls = out.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
        int closeLine = -1;
        for (int i = 0; i < ls.size(); ++i)
            if (ls[i].trimmed() == QLatin1String("}")) { closeLine = i; break; }
        QVERIFY(closeLine >= 0);
        QVERIFY(ls[closeLine + 1].isEmpty());
        QVERIFY(ls[closeLine + 2].contains(QStringLiteral("int b")));

        const QString memberFn = QStringLiteral("class K {\nvoid f() {\nint a = 1;\n}\nint x = 2;\n};\n");
        FormatOptions mOpt = FormatOptions::defaults();
        mOpt.afterDefBlank[size_t(DefBlankCategory::Function)] = AfterDefBlankMode::Ensure;
        mOpt.afterDefBlank[size_t(DefBlankCategory::Class)] = AfterDefBlankMode::Remove;
        runFormatAndVerify(memberFn, mOpt, out);
        const QStringList mls = out.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
        // Member function close gets a blank after it; class terminating ';' ends block without trailing blank addition.
        bool foundBlankAfterFn = false;
        for (int i = 0; i + 2 < mls.size(); ++i) {
            if (mls[i].trimmed() == QLatin1String("}") && mls[i + 1].isEmpty()
                    && mls[i + 2].contains(QStringLiteral("int x")))
                foundBlankAfterFn = true;
        }
        QVERIFY(foundBlankAfterFn);
    }

    // Cross-preset invariants + idempotence with mixed per-category rules, compress,
    // declarator lists, comments and directives; also determinism with parser hints.
    const QVector<QString> snippets{
        QStringLiteral("void a(){int x=1;}\n\n\nvoid b(){int y=2;}\nclass C{};\nstruct S{}s;\nunion U{}u;\nenum E{A};\nnamespace N{}\nextern \"C\"{int f();}\n"),
        QStringLiteral("template<typename T>class Box{T v;};typedef struct {int x;} Alias;\nauto f=[](){return 1;};\n"),
        QStringLiteral("#if 1\nvoid a(){}\n\n\n#endif\n// comment\n\n\nvoid b(){}\n"),
        QStringLiteral("namespace {\nvoid local(){}\n}\nnamespace N { class D { public: void m(){int z=0;} }; }\n")
    };
    QVector<FormatOptions> combos;
    for (const FormatOptions &base : {FormatOptions::defaults(), FormatOptions::presetLLVM(),
                                      FormatOptions::presetAllman(), FormatOptions::presetAttach()}) {
        FormatOptions c1 = base;
        c1.compressBlankLines = true;
        c1.maxBlankLines = 1;
        combos.append(c1);

        FormatOptions c2 = base;
        c2.compressBlankLines = true;
        c2.maxBlankLines = 2;
        for (int k = 0; k < int(DefBlankCategory::Count); ++k)
            c2.afterDefBlank[size_t(k)] = (k % 3 == 0) ? AfterDefBlankMode::Ensure
                    : ((k % 3 == 1) ? AfterDefBlankMode::Remove : AfterDefBlankMode::Keep);
        combos.append(c2);

        FormatOptions c3 = base;
        for (int k = 0; k < int(DefBlankCategory::Count); ++k)
            c3.afterDefBlank[size_t(k)] = (k % 2 == 0) ? AfterDefBlankMode::Remove
                    : AfterDefBlankMode::Ensure;
        combos.append(c3);
    }
    for (const FormatOptions &opt : combos) {
        for (const QString &s : snippets) {
            QString out;
            runFormatAndVerify(s, opt, out);
        }
    }

    SemanticHints hints;
    hints.braceKinds.insert(hintKey(0, 7), uint8_t(HintBraceKind::Function));
    FormatOptions hOpt = FormatOptions::defaults();
    hOpt.afterDefBlank[size_t(DefBlankCategory::Function)] = AfterDefBlankMode::Ensure;
    QString hOut1, hOut2;
    runFormatAndVerify(snippets.at(0), hOpt, hOut1, LineRange{}, &hints);
    runFormatAndVerify(snippets.at(0), hOpt, hOut2, LineRange{}, &hints);
    QCOMPARE(hOut1, hOut2);
}

void TestCodeFormatter::test_cross_preset_invariants_and_idempotence()
{
    const QVector<QString> snippets{
        QStringLiteral("template <typename T> T maxv(T a,T b){if(a>b)return a;else return b;}"),
        QStringLiteral("class Foo{public:int x(){return 1;}private:int m=0;};"),
        QStringLiteral("try{f();}catch(...){g();}do{x++;}while(x<10);"),
        QStringLiteral("auto l=[&](const std::string& s)->bool{return !s.empty();};"),
        QStringLiteral("switch(v){case 1:a();break;case 2:{b();break;}default:c();}"),
        QStringLiteral("if(a)b();else if(c)d();else e();"),
        QStringLiteral("namespace N{extern \"C\" void f(){}}"),
        QStringLiteral("enum class E{A=1,B=2,C};"),
        QStringLiteral("/* multi\n   line { } */\nint x=1;"),
        QStringLiteral("const char* s=R\"(raw\n  text)\";"),
        QStringLiteral("#if 0\n  int dead   =1;\n#else\nint live=2;\n#endif"),
        QStringLiteral("int (*fp)(int,int)=nullptr; a=b+c*d-e/f; ++i; j--; a= b-- - --c;")
    };
    const QVector<FormatOptions> opts{
        FormatOptions::defaults(),
        FormatOptions::presetLLVM(),
        FormatOptions::presetGoogle(),
        FormatOptions::presetAllman(),
        FormatOptions::presetAttach(),
        FormatOptions::presetLinux(),
        FormatOptions::presetStroustrup(),
        FormatOptions::presetMozilla(),
        FormatOptions::presetWebKit(),
        FormatOptions::presetMicrosoft()
    };
    for (const FormatOptions &opt : opts) {
        for (const QString &s : snippets) {
            QString out;
            runFormatAndVerify(s, opt, out);
        }
    }
}

void TestCodeFormatter::test_pointer_decl_vs_multiplication_semantic_hints()
{
    const QString code = QStringLiteral("Foo*p;\nbar*p;\nns::T*q;");
    SemanticHints hints;
    hints.identifierIsType.insert(hintKey(0, 0), true);
    hints.identifierIsType.insert(hintKey(1, 0), false);
    hints.identifierIsType.insert(hintKey(2, 4), true);

    FormatOptions opt = FormatOptions::defaults();
    opt.pointerAlignment = PointerAlign::LeftStar;
    QString out;
    runFormatAndVerify(code, opt, out, LineRange{}, &hints);
    QCOMPARE(out, QStringLiteral("Foo* p;\nbar * p;\nns::T* q;"));
}

void TestCodeFormatter::test_syntax_error_and_missing_include_fallback()
{
    const QString code = QStringLiteral(
        "#define STR(x) #x\n"
        "#define MULTI(x) \\\n"
        "  \"a  b\" #x\n"
        "#include \"definitely_missing_header_987654.h\"\n"
        "#ifdef NEVER_DEFINED_MACRO_XYZ\n"
        "int hidden( {\n"
        "#else\n"
        "int a=1;\n"
        "#endif\n"
        "void broken( {\n"
        "int x = (2+3;\n"
        "}}}\n"
        "A*B;\n"
        "int y=4;\n");

    for (const FormatOptions &opt : {FormatOptions::defaults(), FormatOptions::presetAllman()}) {
        QString out;
        runFormatAndVerify(code, opt, out);
        QVERIFY2(out.contains(QStringLiteral("int a = 1;")), qPrintable(out));
        QVERIFY2(out.contains(QStringLiteral("int y = 4;")), qPrintable(out));
        QVERIFY2(out.contains(QStringLiteral("#include \"definitely_missing_header_987654.h\"")), qPrintable(out));
        QVERIFY2(out.contains(QStringLiteral("#define STR(x) #x")), qPrintable(out));
        QVERIFY2(out.contains(QStringLiteral("  \"a  b\" #x")), qPrintable(out));
    }
}

void TestCodeFormatter::test_partial_and_wrong_hints_keep_token_invariants()
{
    const QString code = QStringLiteral(
        "void f(){int x=1; if(x){x=x*2;}}\n"
        "int a[2]{1,2};\n"
        "void g( {\n");
    SemanticHints partial;
    const int bracePos = code.indexOf(QLatin1Char('{'));
    partial.braceKinds.insert(hintKey(0, bracePos), uint8_t(HintBraceKind::Class));
    partial.identifierIsType.insert(hintKey(0, code.indexOf(QStringLiteral("x=1"))), true);
    partial.identifierIsType.insert(hintKey(99, 0), true);
    partial.braceKinds.insert(hintKey(88, 3), uint8_t(HintBraceKind::Function));

    for (const FormatOptions &opt : {FormatOptions::defaults(), FormatOptions::presetAllman(),
                                     FormatOptions::presetLLVM()}) {
        QString out;
        runFormatAndVerify(code, opt, out, LineRange{}, &partial);
        runFormatAndVerify(code, opt, out, LineRange{}, nullptr);
    }
}

void TestCodeFormatter::test_real_parser_hints_with_missing_header_and_errors()
{
    const QString fileName = QStringLiteral("fmt_semantic_missing_inc_test.cpp");
    const QString code = QStringLiteral(
        "#include \"definitely_missing_header_987654.h\"\n"
        "struct Foo { int m; };\n"
        "Foo*p;\n"
        "void f(Foo*arg){}\n");
    QVector<LineTokensInput> lines = scanLinesForTest(code);
    QStringList srcLines = code.split(QLatin1Char('\n'), Qt::KeepEmptyParts);

    PCppParser parser = std::make_shared<CppParser>();
    parser->setLanguage(ParserLanguage::CPlusPlus);
    parser->setOnGetFileStream([&](const QString &, QStringList &buffer, int &version) {
        buffer = srcLines;
        version = 1;
        return true;
    }, [](const QString &) { return 0; });

    parseFileBlockingForTest(parser, fileName, "");
    QVERIFY(!parser->parsing());

    const SemanticHints hints = buildParserSemanticHints(parser, fileName, lines);
    QCOMPARE(hints.identifierIsType.value(hintKey(2, 0), false), true);   // Foo in Foo*p;
    QCOMPARE(hints.identifierIsType.value(hintKey(2, 4), true), false);   // p in Foo*p;
    QCOMPARE(hints.identifierIsType.value(hintKey(3, 7), false), true);   // Foo in Foo*arg
    QCOMPARE(hints.identifierIsType.value(hintKey(3, 11), true), false);  // arg in Foo*arg

    FormatOptions opt = FormatOptions::defaults();
    opt.pointerAlignment = PointerAlign::LeftStar;
    QString out;
    runFormatAndVerify(code, opt, out, LineRange{}, &hints);
    QVERIFY(out.contains(QStringLiteral("Foo* p;")));
    QVERIFY(out.contains(QStringLiteral("Foo* arg")));

    const SemanticHints nullHints = buildParserSemanticHints(nullptr, fileName, lines);
    QVERIFY(nullHints.braceKinds.isEmpty());
    QVERIFY(nullHints.identifierIsType.isEmpty());

    // Broken syntax after missing include: parser hints may be partial or empty,
    // formatting must still preserve every non-whitespace token.
    const QString brokenCode = QStringLiteral(
        "#include \"definitely_missing_header_987654.h\"\n"
        "struct Bar { int m; };\n"
        "void f( {\n"
        "int a=1;\n"
        "if (a > ) { a++; \n"
        "Bar*p;\n"
        "}}}\n"
        "Bar*q;\n");
    QVector<LineTokensInput> brokenLines = scanLinesForTest(brokenCode);
    QStringList brokenSrc = brokenCode.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
    parser->setOnGetFileStream([&](const QString &, QStringList &buffer, int &version) {
        buffer = brokenSrc;
        version = 2;
        return true;
    }, [](const QString &) { return 0; });
    parseFileBlockingForTest(parser, fileName, "");
    QVERIFY(!parser->parsing());

    const SemanticHints brokenHints = buildParserSemanticHints(parser, fileName, brokenLines);
    QString brokenOut;
    runFormatAndVerify(brokenCode, opt, brokenOut, LineRange{}, &brokenHints);
    runFormatAndVerify(brokenCode, opt, brokenOut, LineRange{}, nullptr);
}
