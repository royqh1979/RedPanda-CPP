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

QStringList fsmNonWsTokenForms(const QVector<LineTokensInput> &in)
{
    // CppSyntaxer merges "#  if" into ONE TokenType::Preprocessor token containing spaces.
    // AfterHash legitimately adjusts only that embedded horizontal gap. For all other
    // tokens the text is compared byte-for-byte (so ++ merging or ident gluing still fails);
    // for directive-head tokens the non-whitespace characters (#if) must stay identical.
    QStringList out;
    for (const LineTokensInput &row : in) {
        const auto &tks = row.tokens;
        for (int ti = 0; ti < tks.size(); ++ti) {
            const auto &lt = tks.at(ti);
            if (lt.tokenType() == uint8_t(TokenType::Space))
                continue;
            const int end = (ti + 1 < tks.size()) ? tks.at(ti + 1).pos : int(row.text.size());
            QString txt = (lt.pos >= 0 && end > lt.pos && end <= row.text.size())
                    ? row.text.mid(lt.pos, end - lt.pos) : QString();
            if (lt.tokenType() == uint8_t(TokenType::Preprocessor)) {
                QString compact;
                for (QChar c : txt) {
                    if (c != QLatin1Char(' ') && c != QLatin1Char('\t'))
                        compact.append(c);
                }
                txt = compact;
            }
            out.append(txt);
        }
    }
    return out;
}

void runFormatAndVerify(const QString &code, const FormatOptions &opt, QString &outResult,
                        const LineRange &range = LineRange{},
                        const SemanticHints *hints = nullptr)
{
    QVector<LineTokensInput> in = scanLinesForTest(code);
    const QStringList beforeToks = fsmNonWsTokenForms(in);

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
    const QStringList afterToks = fsmNonWsTokenForms(scanLinesForTest(out));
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
    // Items: 4 type definitions in a row (one Type family), namespace, extern, function,
    // lambda (not Function category), plain variable.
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
    const QVector<QSet<int>> targetOriginalLines{
        QSet<int>{6},          // Function
        QSet<int>{0, 1, 2, 3}, // Type family: all four type lines at once
        QSet<int>{4},          // Namespace
        QSet<int>{5}           // ExternBlock
    };
    QCOMPARE(targetOriginalLines.size(), int(DefBlankCategory::Count));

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
            const QSet<int> targets = targetOriginalLines[c];
            QList<int> sortedTargets = targets.values();
            std::sort(sortedTargets.begin(), sortedTargets.end(), std::greater<int>());
            for (int origLine : sortedTargets)
                expected.insert(origLine + 1, QString());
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
                    const int blanksAfter = targetOriginalLines[c].contains(k) ? 0 : 2;
                    for (int b = 0; b < blanksAfter; ++b)
                        expected.append(QString());
                }
            }
            QCOMPARE(out.split(QLatin1Char('\n'), Qt::KeepEmptyParts), expected);
        }
    }

    // 3) Ensure minimum semantics and global cap precedence.
    {
        const QString extraInput = QStringLiteral("void f() {\n    int a = 1;\n}\n\n\n\nint g() {\n    return 2;\n}");
        FormatOptions opt = FormatOptions::defaults();
        opt.afterDefBlank[size_t(DefBlankCategory::Function)] = AfterDefBlankMode::Ensure;
        QString out;
        runFormatAndVerify(extraInput, opt, out);
        QVERIFY(out.contains(QStringLiteral("}\n\n\n\nint g")));

        const QString twoGaps = QStringLiteral("void f() {\n    int a = 1;\n}\n\n\n\nint g() {\n    return 2;\n}\nint h() {\n    return 3;\n}");
        FormatOptions optCap = opt;
        optCap.compressBlankLines = true;
        optCap.maxBlankLines = 2;
        runFormatAndVerify(twoGaps, optCap, out);
        QVERIFY(out.contains(QStringLiteral("}\n\n\nint g")));
        QVERIFY(out.contains(QStringLiteral("}\n\nint h")));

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
    // typedef anonymous struct + declarator name is Type family.
    const QString td = QStringLiteral("typedef struct { int a; } Foo;\nint x=1;\n");
    {
        FormatOptions optT = FormatOptions::defaults();
        optT.afterDefBlank[size_t(DefBlankCategory::Type)] = AfterDefBlankMode::Ensure;
        QString out;
        runFormatAndVerify(td, optT, out);
        QCOMPARE(out, QStringLiteral("typedef struct { int a; } Foo;\n\nint x = 1;\n"));

        FormatOptions optF = FormatOptions::defaults();
        optF.afterDefBlank[size_t(DefBlankCategory::Function)] = AfterDefBlankMode::Ensure;
        runFormatAndVerify(td, optF, out);
        QCOMPARE(out, QStringLiteral("typedef struct { int a; } Foo;\nint x = 1;\n"));
    }

    // Type anchor is ';' even if ';' sits on its own line: no blank inserted before ';'.
    {
        const QString splitSemi = QStringLiteral("class C {\n}\n;\nint x = 1;\n");
        FormatOptions opt = FormatOptions::defaults();
        opt.afterDefBlank[size_t(DefBlankCategory::Type)] = AfterDefBlankMode::Ensure;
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
        mOpt.afterDefBlank[size_t(DefBlankCategory::Type)] = AfterDefBlankMode::Remove;
        runFormatAndVerify(memberFn, mOpt, out);
        const QStringList mls = out.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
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
    hints.braceKinds.insert(hintKey(0, snippets.at(0).indexOf(QLatin1Char('{'))),
                            uint8_t(HintBraceKind::Function));
    FormatOptions hOpt = FormatOptions::defaults();
    hOpt.afterDefBlank[size_t(DefBlankCategory::Function)] = AfterDefBlankMode::Ensure;
    QString hOut1, hOut2;
    runFormatAndVerify(snippets.at(0), hOpt, hOut1, LineRange{}, &hints);
    runFormatAndVerify(snippets.at(0), hOpt, hOut2, LineRange{}, &hints);
    QCOMPARE(hOut1, hOut2);
}

void TestCodeFormatter::test_reference_and_param_disambiguation()
{
    // Clear function parameter lists without parser hints: A*B is a pointer parameter.
    const QString decl = QStringLiteral("void f(A*B,A* q,A*);");
    for (const PointerAlign pa : {PointerAlign::LeftStar, PointerAlign::MiddleStar,
                                  PointerAlign::RightStar}) {
        FormatOptions opt = FormatOptions::defaults();
        opt.pointerAlignment = pa;
        QVector<LineTokensInput> in = scanLinesForTest(decl);
        FormatRequest req;
        req.lines = in;
        req.options = opt;
        const QString out = applyReplacementsToLines(in, formatLines(req));
        if (pa == PointerAlign::LeftStar)
            QCOMPARE(out, QStringLiteral("void f(A* B, A* q, A*);"));
        else if (pa == PointerAlign::MiddleStar)
            QCOMPARE(out, QStringLiteral("void f(A * B, A * q, A *);"));
        else
            QCOMPARE(out, QStringLiteral("void f(A *B, A *q, A *);"));

        // Multiplication inside ordinary function calls must NOT become pointer declarators.
        const QString calls = QStringLiteral("f(a*b);\nns::g(a*b);\nobj.m(a*b);\nint x = a*b;\n");
        QVector<LineTokensInput> cin = scanLinesForTest(calls);
        req.lines = cin;
        const QString coutText = applyReplacementsToLines(cin, formatLines(req));
        QCOMPARE(coutText, QStringLiteral("f(a * b);\nns::g(a * b);\nobj.m(a * b);\nint x = a * b;\n"));
    }

    // Unambiguous type-prefixed declarators / references without parser hints follow pointerAlignment.
    const QString refs = QStringLiteral("int&r1=x;\nconst int&r2=y;\nFoo<int>&r3=z;\nns::Foo&r4=w;\nint(&r5)[2];\nint*p=&r1;\n");
    FormatOptions left = FormatOptions::defaults();
    left.pointerAlignment = PointerAlign::LeftStar;
    QVector<LineTokensInput> rin = scanLinesForTest(refs);
    FormatRequest rreq;
    rreq.lines = rin;
    rreq.options = left;
    const QString lout = applyReplacementsToLines(rin, formatLines(rreq));
    QCOMPARE(lout, QStringLiteral("int& r1 = x;\nconst int& r2 = y;\nFoo<int>& r3 = z;\nns::Foo& r4 = w;\nint(& r5)[2];\nint* p = &r1;\n"));

    FormatOptions right = left;
    right.pointerAlignment = PointerAlign::RightStar;
    rreq.options = right;
    const QString rout = applyReplacementsToLines(rin, formatLines(rreq));
    QCOMPARE(rout, QStringLiteral("int &r1 = x;\nconst int &r2 = y;\nFoo<int> &r3 = z;\nns::Foo &r4 = w;\nint(&r5)[2];\nint *p = &r1;\n"));

    // Lambda parameter lists are parameter lists too.
    FormatOptions mid = left;
    mid.pointerAlignment = PointerAlign::MiddleStar;
    QVector<LineTokensInput> lin = scanLinesForTest(QStringLiteral("auto f=[](A*B){return B;};\n"));
    rreq.lines = lin;
    rreq.options = mid;
    const QString lamOut = applyReplacementsToLines(lin, formatLines(rreq));
    QVERIFY2(lamOut.contains(QStringLiteral("A * B")), qPrintable(lamOut));

    // Bitwise / logical & stays binary, unary address-of stays unary, unaffected by pointerAlignment.
    const QString exprs = QStringLiteral("int c=a&b;\nint d=a&&b;\nint e=a*b;\nbool f=(a&&b);\n");
    for (const PointerAlign pa : {PointerAlign::LeftStar, PointerAlign::MiddleStar,
                                  PointerAlign::RightStar}) {
        FormatOptions opt = left;
        opt.pointerAlignment = pa;
        rreq.options = opt;
        QVector<LineTokensInput> ein = scanLinesForTest(exprs);
        rreq.lines = ein;
        QCOMPARE(applyReplacementsToLines(ein, formatLines(rreq)),
                 QStringLiteral("int c = a & b;\nint d = a && b;\nint e = a * b;\nbool f = (a && b);\n"));
    }

    // Ambiguous two-identifier variable initialization Foo bar(a*b) stays expression without hints,
    // while parser identifierIsType hint resolves it.
    const QString amb = QStringLiteral("Foo bar(a*b);\nvoid f(A*B);\n");
    FormatOptions opt = left;
    rreq.options = opt;
    rreq.hints = nullptr;
    QVector<LineTokensInput> ain = scanLinesForTest(amb);
    rreq.lines = ain;
    QCOMPARE(applyReplacementsToLines(ain, formatLines(rreq)),
             QStringLiteral("Foo bar(a * b);\nvoid f(A* B);\n"));

    SemanticHints hints;
    const int aPos = amb.indexOf(QStringLiteral("A*B")) ;
    hints.identifierIsType.insert(hintKey(1, aPos), true);
    rreq.hints = &hints;
    QCOMPARE(applyReplacementsToLines(ain, formatLines(rreq)),
             QStringLiteral("Foo bar(a * b);\nvoid f(A* B);\n"));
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

void TestCodeFormatter::test_parser_prototype_vs_variable_init()
{
    const QString code = QStringLiteral(
        "struct A { int x; };\n"
        "struct Foo { Foo(int v); };\n"
        "int a = 1, b = 2;\n"
        "Foo proto1(A*B);\n"
        "Foo proto2(A* p);\n"
        "Foo varEq = a*b;\n"
        "int z = a*b;\n"
        "void vf(A*B);\n");
    QVector<LineTokensInput> lines = scanLinesForTest(code);
    const QString fileName = QStringLiteral("proto_vs_var_hint_test.cpp");
    QStringList src = code.split(QLatin1Char('\n'), Qt::KeepEmptyParts);

    PCppParser parser = std::make_shared<CppParser>();
    parser->setLanguage(ParserLanguage::CPlusPlus);
    parser->setOnGetFileStream([&](const QString &, QStringList &buffer, int &version) {
        buffer = src;
        version = 1;
        return true;
    }, [](const QString &) { return 0; });
    parseFileBlockingForTest(parser, fileName, "");
    QVERIFY(!parser->parsing());

    // Verify parser AST distinguishes parameter lists (prototypes) from variable declarations:
    // prototypes expose Parameter statements with param names; varEq is a variable declaration
    // with no Parameter entry on its line.
    int paramCountOnProto1 = 0, paramCountOnProto2 = 0, paramCountOnVarEq = 0, paramCountOnVf = 0;
    bool sawVarEqDecl = false;
    const StatementModel &model = parser->statementList();
    model.forEachStatement([&](const PStatement &st) {
        if (!st || st->definition.fileName != fileName)
            return;
        const int line = st->definition.range.start.line;
        if (st->kind == StatementKind::Parameter) {
            if (line == 3 && st->command == QLatin1String("B")) ++paramCountOnProto1;
            if (line == 4 && st->command == QLatin1String("p")) ++paramCountOnProto2;
            if (line == 5) ++paramCountOnVarEq;
            if (line == 7 && st->command == QLatin1String("B")) ++paramCountOnVf;
        }
        if (line == 5 && st->command == QLatin1String("varEq")
                && (st->kind == StatementKind::Variable || st->kind == StatementKind::GlobalVariable
                    || st->kind == StatementKind::LocalVariable))
            sawVarEqDecl = true;
    });
    QCOMPARE(paramCountOnProto1, 1);
    QCOMPARE(paramCountOnProto2, 1);
    QCOMPARE(paramCountOnVarEq, 0);
    QCOMPARE(paramCountOnVf, 1);
    QVERIFY(sawVarEqDecl);

    const SemanticHints hints = buildParserSemanticHints(parser, fileName, lines);

    FormatOptions opt = FormatOptions::defaults();
    opt.pointerAlignment = PointerAlign::LeftStar;
    QString out;
    runFormatAndVerify(code, opt, out, LineRange{}, &hints);

    QVERIFY2(out.contains(QStringLiteral("Foo proto1(A* B);")), qPrintable(out));
    QVERIFY2(out.contains(QStringLiteral("Foo proto2(A* p);")), qPrintable(out));
    QVERIFY2(out.contains(QStringLiteral("void vf(A* B);")), qPrintable(out));
    QVERIFY2(out.contains(QStringLiteral("Foo varEq = a * b;")), qPrintable(out));
    QVERIFY2(out.contains(QStringLiteral("int z = a * b;")), qPrintable(out));
}

void TestCodeFormatter::test_expr_eval_type_hints_qualifiers_and_static_vars()
{
    const QString fileName = QStringLiteral("expr_eval_hint_types.cpp");
    const QString srcText = QStringLiteral(
        "namespace ns { struct Foo { int x; }; const int MAX = 10; }\n"
        "class Outer { public: typedef int Word; struct Inner { int v; }; static int scale; };\n"
        "struct Plain { int x; };\n"
        "int globalA = 1;\n"
        "void targetScope() {}\n");
    QStringList src = srcText.split(QLatin1Char('\n'), Qt::KeepEmptyParts);

    PCppParser parser = std::make_shared<CppParser>();
    parser->setLanguage(ParserLanguage::CPlusPlus);
    parser->setOnGetFileStream([&](const QString &, QStringList &buffer, int &version) {
        buffer = src;
        version = 1;
        return true;
    }, [](const QString &) { return 0; });
    parseFileBlockingForTest(parser, fileName, "");
    QVERIFY(!parser->parsing());

    // Lines below have never been parsed by this parser.
    const QString unparsed = QStringLiteral(
        "ns::Foo *p1;\n"
        "ns::MAX*count;\n"
        "ns::MAX* count2;\n"
        "Outer::Word *p2;\n"
        "Outer::scale*x;\n"
        "Plain *p3;\n"
        "int y = a*b;\n"
        "globalA*other;\n");
    QVector<LineTokensInput> lines = scanLinesForTest(unparsed);

    SemanticHints hints;
    LineRange range;
    range.startLine = 0;
    range.endLine = lines.size() - 1;
    buildExprTypeHints(parser, fileName, lines, 0, range, hints);
    QVERIFY(!hints.identifierIsType.isEmpty());

    FormatOptions opt = FormatOptions::defaults();
    opt.pointerAlignment = PointerAlign::LeftStar;
    FormatRequest req;
    req.lines = lines;
    req.options = opt;
    req.hints = &hints;
    const QString out = applyReplacementsToLines(lines, formatLines(req));
    const QString expected = QStringLiteral(
        "ns::Foo* p1;\n"
        "ns::MAX * count;\n"
        "ns::MAX * count2;\n"
        "Outer::Word* p2;\n"
        "Outer::scale * x;\n"
        "Plain* p3;\n"
        "int y = a * b;\n"
        "globalA * other;\n");
    QCOMPARE(out, expected);

    // Baseline without parser hints: pure lexical keeps the static-value case as a guessed pointer.
    FormatRequest noHintsReq = req;
    noHintsReq.hints = nullptr;
    const QString noHintsOut = applyReplacementsToLines(lines, formatLines(noHintsReq));
    QVERIFY2(noHintsOut != expected, qPrintable(noHintsOut));

    // RightStar respects pointer alignment on evaluated type names too.
    opt.pointerAlignment = PointerAlign::RightStar;
    QVector<LineTokensInput> lines2 = scanLinesForTest(QStringLiteral("ns::Foo*p1;\nOuter::scale*x;\n"));
    SemanticHints hints2;
    buildExprTypeHints(parser, fileName, lines2, 0, range, hints2);
    FormatRequest req2;
    req2.lines = lines2;
    req2.options = opt;
    req2.hints = &hints2;
    QCOMPARE(applyReplacementsToLines(lines2, formatLines(req2)),
             QStringLiteral("ns::Foo *p1;\nOuter::scale * x;\n"));

    SemanticHints capped;
    buildExprTypeHints(parser, fileName, lines, 0, range, capped, 0);
    QVERIFY(capped.identifierIsType.isEmpty());
    SemanticHints nullParserHints;
    buildExprTypeHints(nullptr, fileName, lines, 0, range, nullParserHints);
    QVERIFY(nullParserHints.identifierIsType.isEmpty());
}

void TestCodeFormatter::test_short_and_special_rules_exact()
{
    // Short function body Merge / Expand on clean simple bodies.
    {
        FormatOptions opt = FormatOptions::presetAttach();
        opt.shortFunctionRule = ShortLineRule::Merge;
        QString out;
        runFormatAndVerify(QStringLiteral("void f() {\n int a=1;\n\n return;\n}\n"), opt, out, LineRange{}, nullptr);
        QCOMPARE(out, QStringLiteral("void f() { int a = 1; return; }\n"));

        // Width budget prevents flattening an overly long body.
        QString longBody = QStringLiteral("void g() {\n");
        for (int i = 0; i < 12; ++i)
            longBody += QStringLiteral(" value_%1 = compute_something_long(%2);\n").arg(i).arg(i);
        longBody += QStringLiteral("}\n");
        runFormatAndVerify(longBody, opt, out, LineRange{}, nullptr);
        QVERIFY(out.split(QLatin1Char('\n')).size() > 6);
    }
    {
        FormatOptions opt = FormatOptions::presetAttach();
        opt.shortFunctionRule = ShortLineRule::Expand;
        applyIndentSettings(opt, false, 4, 4);
        QString out;
        runFormatAndVerify(QStringLiteral("void f() { return 1; }\n"), opt, out, LineRange{}, nullptr);
        QCOMPARE(out, QStringLiteral("void f() {\n    return 1;\n}\n"));
    }

    // Short statement bodies: MergeIfNoElse merges plain if body but leaves if-with-else body alone.
    {
        FormatOptions opt = FormatOptions::presetAttach();
        opt.shortStatementRule = ShortStatementRule::MergeIfNoElse;
        applyIndentSettings(opt, false, 4, 4);
        QString out;
        runFormatAndVerify(QStringLiteral("if (a)\n run();\n"), opt, out, LineRange{}, nullptr);
        QCOMPARE(out, QStringLiteral("if (a) run();\n"));

        opt.shortStatementRule = ShortStatementRule::Expand;
        runFormatAndVerify(QStringLiteral("if (a) return;\n"), opt, out, LineRange{}, nullptr);
        QCOMPARE(out, QStringLiteral("if (a)\n    return;\n"));

        opt.shortStatementRule = ShortStatementRule::MergeIfNoElse;
        runFormatAndVerify(QStringLiteral("for (int i=0;i<2;++i)\n step(i);\n"), opt, out, LineRange{}, nullptr);
        QCOMPARE(out, QStringLiteral("for (int i = 0; i < 2; ++i) step(i);\n"));
    }

    // Constructor initializer breaks: two very different input layouts converge to identical text.
    {
        const QString inputA = QStringLiteral("Foo() : a(1), b(2) {\n}\n");
        const QString inputB = QStringLiteral("Foo()\n:\n  a( 1 )\n  ,\n  b( 2 )\n  {\n}\n");
        struct Case { CtorInitBreak mode; const char *expected; };
        const Case cases[] = {
            {CtorInitBreak::BeforeColon, "Foo()\n    : a(1),\n      b(2) {\n}\n"},
            {CtorInitBreak::BeforeComma, "Foo()\n    : a(1)\n    , b(2) {\n}\n"},
            {CtorInitBreak::AfterColon, "Foo() :\n    a(1),\n    b(2) {\n}\n"},
        };
        for (const auto &c : cases) {
            FormatOptions opt = FormatOptions::presetAttach();
            opt.ctorInitBreak = c.mode;
            applyIndentSettings(opt, false, 4, 4);
            QString outA, outB;
            runFormatAndVerify(inputA, opt, outA, LineRange{}, nullptr);
            runFormatAndVerify(inputB, opt, outB, LineRange{}, nullptr);
            QCOMPARE(outA, QString::fromUtf8(c.expected));
            QCOMPARE(outB, outA);
        }
    }

    // Multi-statement block Expand keeps every expanded statement at the same block indent.
    {
        FormatOptions opt = FormatOptions::presetAttach();
        opt.shortBlockRule = ShortLineRule::Expand;
        applyIndentSettings(opt, false, 4, 4);
        QString out;
        runFormatAndVerify(QStringLiteral("while (x) { a(); b(); }\n"), opt, out, LineRange{}, nullptr);
        QCOMPARE(out, QStringLiteral("while (x) {\n    a();\n    b();\n}\n"));

        // Declaration constructor initializer list ending in ';' is also supported.
        opt.ctorInitBreak = CtorInitBreak::BeforeComma;
        runFormatAndVerify(QStringLiteral("Foo() : a(1), b(2);\n"), opt, out, LineRange{}, nullptr);
        QCOMPARE(out, QStringLiteral("Foo()\n    : a(1)\n    , b(2);\n"));
    }

    // Consecutive assignment '=' alignment.
    {
        FormatOptions opt = FormatOptions::defaults();
        opt.alignConsecutiveAssignments = true;
        applyIndentSettings(opt, false, 4, 4);
        const QString in = QStringLiteral(
            "void f() {\n"
            "    a = 1;\n"
            "    longerName = 2;\n"
            "    mid=3;\n"
            "\n"
            "    x = 10;\n"
            "    veryLongVar = 20;\n"
            "    int obj.mem = 1;\n"
            "}\n");
        QString out;
        runFormatAndVerify(in, opt, out, LineRange{}, nullptr);
        const QStringList lines = out.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
        QVERIFY(lines.size() > 7);
        // Group 1: a / longerName / mid aligned to same '=' column (indent 4 + 10 + 1 = 15).
        const int eq1 = lines.at(1).indexOf(QLatin1Char('='));
        QCOMPARE(lines.at(2).indexOf(QLatin1Char('=')), eq1);
        QCOMPARE(lines.at(3).indexOf(QLatin1Char('=')), eq1);
        QCOMPARE(eq1, 15);
        QVERIFY(lines.at(1).startsWith(QStringLiteral("    a          =")));
        QVERIFY(lines.at(2).startsWith(QStringLiteral("    longerName =")));
        // Blank line splits group 2 (x / veryLongVar / int obj.mem share next group after obj line? x/veryLong adjacent).
        const int eq2 = lines.at(5).indexOf(QLatin1Char('='));
        QCOMPARE(lines.at(6).indexOf(QLatin1Char('=')), eq2);
        // 'int obj.mem' has LHS keyword 'int' before obj so last token is Identifier obj -> 'obj' ends ident, aligned group.
        QVERIFY(lines.at(7).indexOf(QLatin1Char('=')) >= 0);

        // Default off leaves non-uniform '=' columns untouched.
        opt.alignConsecutiveAssignments = false;
        QVector<LineTokensInput> lin = scanLinesForTest(QStringLiteral("a=1;\nlongerName = 2;\n"));
        FormatRequest req;
        req.lines = lin;
        req.options = opt;
        const QString offOut = applyReplacementsToLines(lin, formatLines(req));
        const QStringList ol = offOut.split(QLatin1Char('\n'));
        QVERIFY(ol.at(0).indexOf(QLatin1Char('=')) != ol.at(1).indexOf(QLatin1Char('=')));
    }

    // Return type break for function definitions (constructors are not broken).
    {
        FormatOptions opt = FormatOptions::presetAttach();
        opt.breakAfterReturnType = true;
        applyIndentSettings(opt, false, 4, 4);
        QString out;
        runFormatAndVerify(QStringLiteral("int ns::calc(int x) { return x; }\n"), opt, out, LineRange{}, nullptr);
        QVERIFY2(out.startsWith(QStringLiteral("int\nns::calc(")), qPrintable(out));

        runFormatAndVerify(QStringLiteral("class C {\npublic:\n    C() {\n    }\n};\n"),
                           opt, out, LineRange{}, nullptr);
        QVERIFY2(out.contains(QStringLiteral("C()")), qPrintable(out));
    }

    // Access-label blank lines.
    {
        FormatOptions opt = FormatOptions::presetAttach();
        applyIndentSettings(opt, false, 4, 4);
        opt.accessBlankBefore = AccessBlankBefore::BeforeEachExceptFirst;
        QString out;
        const QString in = QStringLiteral("class C {\npublic:\n    int a;\n\nprivate:\n    int b;\n};\n");
        runFormatAndVerify(in, opt, out, LineRange{}, nullptr);
        QCOMPARE(out, QStringLiteral("class C {\npublic:\n    int a;\n\nprivate:\n    int b;\n};\n"));

        opt.accessBlankBefore = AccessBlankBefore::Remove;
        const QString messy = QStringLiteral("class C {\npublic:\n    int a;\n\n\n\nprivate:\n\n\n    int b;\n};\n");
        runFormatAndVerify(messy, opt, out, LineRange{}, nullptr);
        QCOMPARE(out, QStringLiteral("class C {\npublic:\n    int a;\nprivate:\n\n\n    int b;\n};\n"));
    }

    // Interactive preserveBraces=true (Enter auto-format contract) never applies these line policies.
    {
        FormatOptions opt = FormatOptions::presetAllman();
        opt.preserveBraces = true; // forced by singleLineOnly interactive path
        opt.shortFunctionRule = ShortLineRule::Merge;
        opt.shortStatementRule = ShortStatementRule::Expand;
        opt.shortBlockRule = ShortLineRule::Expand;
        opt.ctorInitBreak = CtorInitBreak::BeforeComma;
        opt.breakAfterReturnType = true;
        opt.accessBlankBefore = AccessBlankBefore::Remove;
        const QString in = QStringLiteral("int f() { return 1; }\nif (a) b();\n");
        QVector<LineTokensInput> lines = scanLinesForTest(in);
        FormatRequest req;
        req.lines = lines;
        req.options = opt;
        const QVector<TextReplacement> edits = formatLines(req);
        // Line count in output must be unchanged: every replacement with '\n' disabled.
        for (const auto &e : edits)
            QVERIFY(!e.newText.contains(QLatin1Char('\n')));
    }
}

void TestCodeFormatter::test_short_and_special_cross_combination_invariants()
{
    const QStringList snippets = {
        QStringLiteral(
            "class Foo {\npublic:\n int m(int a) { return a*2; }\n\n\nprivate:\n int x;\n"
            "public:\n Foo() : x(1), m_v(2) {}\n};\n"),
        QStringLiteral(
            "int ns::calc(int a)\n{\n if (a > 0) return a;\n if (a < 0)\n return -a;\n else\n return 0;\n"
            " for (int i=0; i<3; ++i) step(i);\n while (x) { step2(); }\n return a*b;\n}\n"),
        QStringLiteral(
            "void f() {\n int a = 1;\n int b = 2;\n return;\n}\n"
            "void g() {\n if (x) {\n a();\n } else {\n b();\n }\n}\n")
    };

    const ShortLineRule lineRules[] = {ShortLineRule::Keep, ShortLineRule::Expand, ShortLineRule::Merge};
    const ShortStatementRule stmtRules[] = {ShortStatementRule::Keep, ShortStatementRule::Expand,
                                            ShortStatementRule::Merge, ShortStatementRule::MergeIfNoElse};
    const CtorInitBreak ctorModes[] = {CtorInitBreak::Keep, CtorInitBreak::BeforeColon,
                                       CtorInitBreak::BeforeComma, CtorInitBreak::AfterColon};
    const AccessBlankBefore accModes[] = {AccessBlankBefore::Keep,
                                          AccessBlankBefore::BeforeEachExceptFirst,
                                          AccessBlankBefore::Remove};
    const FormatOptions presets[] = {FormatOptions::presetAttach(), FormatOptions::presetLLVM(),
                                     FormatOptions::presetGoogle(), FormatOptions::presetWebKit(),
                                     FormatOptions::presetAllman()};

    int round = 0;
    for (int pi = 0; pi < int(sizeof(presets) / sizeof(presets[0])); ++pi) {
        for (const ShortLineRule br : lineRules) {
            for (const ShortStatementRule sr : stmtRules) {
                for (const ShortLineRule fr : lineRules) {
                    FormatOptions opt = presets[pi];
                    opt.shortBlockRule = br;
                    opt.shortStatementRule = sr;
                    opt.shortFunctionRule = fr;
                    opt.ctorInitBreak = ctorModes[round % 4];
                    opt.breakAfterReturnType = (round % 2) == 1;
                    opt.accessBlankBefore = accModes[(round / 2) % 3];
                    opt.columnLimit = 60; // also exercise width-capped short merges
                    opt.alignConsecutiveAssignments = (round % 2) == 0;
                    ++round;
                    for (const QString &code : snippets) {
                        QString out;
                        runFormatAndVerify(code, opt, out, LineRange{}, nullptr);
                    }
                }
            }
        }
    }
}

static void expectSameFormatOptions(const CodeFormat::FormatOptions &a,
                                    const CodeFormat::FormatOptions &b)
{
    using namespace CodeFormat;
    QCOMPARE(a.presetName, b.presetName);
    QCOMPARE(a.preserveBraces, b.preserveBraces);
    QCOMPARE(int(a.braceWrap.function), int(b.braceWrap.function));
    QCOMPARE(int(a.braceWrap.control), int(b.braceWrap.control));
    QCOMPARE(int(a.braceWrap.namespace_), int(b.braceWrap.namespace_));
    QCOMPARE(int(a.braceWrap.extern_), int(b.braceWrap.extern_));
    QCOMPARE(int(a.braceWrap.class_), int(b.braceWrap.class_));
    QCOMPARE(int(a.braceWrap.enum_), int(b.braceWrap.enum_));
    QCOMPARE(int(a.braceWrap.else_), int(b.braceWrap.else_));
    QCOMPARE(int(a.braceWrap.catch_), int(b.braceWrap.catch_));
    QCOMPARE(a.indentFromEditor, b.indentFromEditor);
    QCOMPARE(a.useTabs, b.useTabs);
    QCOMPARE(a.indentWidth, b.indentWidth);
    QCOMPARE(a.tabWidth, b.tabWidth);
    QCOMPARE(a.continuationIndent, b.continuationIndent);
    QCOMPARE(a.alignAfterOpenBracket, b.alignAfterOpenBracket);
    QCOMPARE(a.alignConsecutiveAssignments, b.alignConsecutiveAssignments);
    QCOMPARE(a.accessModifierIndent, b.accessModifierIndent);
    QCOMPARE(a.indentNamespaces, b.indentNamespaces);
    QCOMPARE(a.indentClasses, b.indentClasses);
    QCOMPARE(a.indentSwitchCase, b.indentSwitchCase);
    QCOMPARE(int(a.preprocessorIndent), int(b.preprocessorIndent));
    QCOMPARE(a.columnLimit, b.columnLimit);
    QCOMPARE(int(a.reflowMode), int(b.reflowMode));
    QCOMPARE(a.breakBeforeBinaryOperators, b.breakBeforeBinaryOperators);
    QCOMPARE(int(a.pointerAlignment), int(b.pointerAlignment));
    QCOMPARE(int(a.spaceBeforeParenControl), int(b.spaceBeforeParenControl));
    QCOMPARE(int(a.spaceInsideParens), int(b.spaceInsideParens));
    QCOMPARE(int(a.spaceBeforeInitListBrace), int(b.spaceBeforeInitListBrace));
    QCOMPARE(int(a.spaceInsideInitBrace), int(b.spaceInsideInitBrace));
    QCOMPARE(int(a.spaceAroundBinaryOps), int(b.spaceAroundBinaryOps));
    QCOMPARE(int(a.spaceAfterComma), int(b.spaceAfterComma));
    QCOMPARE(int(a.shortBlockRule), int(b.shortBlockRule));
    QCOMPARE(int(a.shortStatementRule), int(b.shortStatementRule));
    QCOMPARE(int(a.shortFunctionRule), int(b.shortFunctionRule));
    QCOMPARE(int(a.ctorInitBreak), int(b.ctorInitBreak));
    QCOMPARE(a.breakAfterReturnType, b.breakAfterReturnType);
    QCOMPARE(int(a.accessBlankBefore), int(b.accessBlankBefore));
    QCOMPARE(a.useParserSemantics, b.useParserSemantics);
    QCOMPARE(a.compressBlankLines, b.compressBlankLines);
    QCOMPARE(a.maxBlankLines, b.maxBlankLines);
    for (size_t i = 0; i < b.afterDefBlank.size(); ++i)
        QCOMPARE(int(a.afterDefBlank[i]), int(b.afterDefBlank[i]));
}

void TestCodeFormatter::test_authoritative_preset_values()
{
    using namespace CodeFormat;
    auto base = []() { return FormatOptions(); };

    {
        FormatOptions e = base();
        e.presetName = QStringLiteral("Red Panda");
        expectSameFormatOptions(FormatOptions::defaults(), e);
    }
    {
        FormatOptions e = base();
        e.presetName = QStringLiteral("LLVM");
        e.preserveBraces = false;
        e.pointerAlignment = PointerAlign::RightStar;
        e.indentSwitchCase = false;
        e.indentNamespaces = false;
        e.columnLimit = 80;
        e.preprocessorIndent = PreprocessorIndentMode::FlushLeft;
        e.shortFunctionRule = ShortLineRule::Merge;
        e.shortStatementRule = ShortStatementRule::Expand;
        expectSameFormatOptions(FormatOptions::presetLLVM(), e);
    }
    {
        // Google C++ guide / getGoogleStyle(LK_Cpp); inherits LLVM PPDIS_None (# flush-left) & short funcs.
        FormatOptions e = base();
        e.presetName = QStringLiteral("Google");
        e.preserveBraces = false;
        e.pointerAlignment = PointerAlign::LeftStar;
        e.indentSwitchCase = true;
        e.indentNamespaces = false;
        e.accessModifierIndent = 1;
        e.columnLimit = 80;
        e.preprocessorIndent = PreprocessorIndentMode::FlushLeft;
        e.shortFunctionRule = ShortLineRule::Merge;
        e.shortStatementRule = ShortStatementRule::MergeIfNoElse;
        expectSameFormatOptions(FormatOptions::presetGoogle(), e);
    }
    {
        // Allman brace placement; indentNamespaces=true is project convention (no official PP/NS spec).
        FormatOptions e = base();
        e.presetName = QStringLiteral("Allman");
        e.preserveBraces = false;
        e.braceWrap.function = BraceWrap::Break;
        e.braceWrap.control = BraceWrap::Break;
        e.braceWrap.namespace_ = BraceWrap::Break;
        e.braceWrap.extern_ = BraceWrap::Break;
        e.braceWrap.class_ = BraceWrap::Break;
        e.braceWrap.enum_ = BraceWrap::Break;
        e.braceWrap.else_ = BraceWrap::Break;
        e.braceWrap.catch_ = BraceWrap::Break;
        e.indentNamespaces = true;
        expectSameFormatOptions(FormatOptions::presetAllman(), e);
    }
    {
        FormatOptions e = base();
        e.presetName = QStringLiteral("Attach");
        e.preserveBraces = false;
        e.indentNamespaces = true; // convention
        expectSameFormatOptions(FormatOptions::presetAttach(), e);
    }
    {
        FormatOptions e = base();
        e.presetName = QStringLiteral("Linux");
        e.preserveBraces = false;
        e.braceWrap.function = BraceWrap::Break;
        e.braceWrap.control = BraceWrap::Attach;
        e.braceWrap.namespace_ = BraceWrap::Attach;
        e.braceWrap.extern_ = BraceWrap::Attach;
        e.braceWrap.class_ = BraceWrap::Attach;
        e.braceWrap.enum_ = BraceWrap::Attach;
        e.braceWrap.else_ = BraceWrap::Attach;
        e.braceWrap.catch_ = BraceWrap::Attach;
        e.pointerAlignment = PointerAlign::RightStar;
        e.indentSwitchCase = false;
        e.columnLimit = 80;
        e.preprocessorIndent = PreprocessorIndentMode::FlushLeft;
        expectSameFormatOptions(FormatOptions::presetLinux(), e);
    }
    {
        FormatOptions e = base();
        e.presetName = QStringLiteral("Stroustrup");
        e.preserveBraces = false;
        e.braceWrap.function = BraceWrap::Break;
        e.braceWrap.else_ = BraceWrap::Break;
        e.braceWrap.catch_ = BraceWrap::Break;
        e.pointerAlignment = PointerAlign::LeftStar;
        expectSameFormatOptions(FormatOptions::presetStroustrup(), e);
    }
    {
        // Current Firefox .clang-format = BasedOnStyle Google + overrides (80 cols, AfterHash).
        FormatOptions e = base();
        e.presetName = QStringLiteral("Mozilla");
        e.preserveBraces = false;
        e.pointerAlignment = PointerAlign::LeftStar;
        e.indentSwitchCase = true;
        e.indentNamespaces = false;
        e.accessModifierIndent = 1;
        e.columnLimit = 80;
        e.preprocessorIndent = PreprocessorIndentMode::AfterHash;
        e.shortFunctionRule = ShortLineRule::Merge;
        e.shortStatementRule = ShortStatementRule::MergeIfNoElse;
        expectSameFormatOptions(FormatOptions::presetMozilla(), e);
    }
    {
        FormatOptions e = base();
        e.presetName = QStringLiteral("WebKit");
        e.preserveBraces = false;
        e.braceWrap.function = BraceWrap::Break;
        e.braceWrap.control = BraceWrap::Attach;
        e.braceWrap.namespace_ = BraceWrap::Attach;
        e.braceWrap.extern_ = BraceWrap::Attach;
        e.braceWrap.class_ = BraceWrap::Attach;
        e.braceWrap.enum_ = BraceWrap::Attach;
        e.braceWrap.else_ = BraceWrap::Attach;
        e.braceWrap.catch_ = BraceWrap::Attach;
        e.pointerAlignment = PointerAlign::LeftStar;
        e.indentSwitchCase = false;
        e.indentNamespaces = false;
        e.columnLimit = 0;
        e.spaceBeforeInitListBrace = SpaceMode::Space;
        e.spaceInsideInitBrace = SpaceMode::Space;
        e.breakBeforeBinaryOperators = true;
        e.preprocessorIndent = PreprocessorIndentMode::FlushLeft;
        e.shortFunctionRule = ShortLineRule::Merge;
        e.shortStatementRule = ShortStatementRule::Expand;
        expectSameFormatOptions(FormatOptions::presetWebKit(), e);
    }
    {
        // clang-format getMicrosoftStyle().
        FormatOptions e = base();
        e.presetName = QStringLiteral("Microsoft");
        e.preserveBraces = false;
        e.braceWrap.function = BraceWrap::Break;
        e.braceWrap.control = BraceWrap::Break;
        e.braceWrap.namespace_ = BraceWrap::Break;
        e.braceWrap.extern_ = BraceWrap::Break;
        e.braceWrap.class_ = BraceWrap::Break;
        e.braceWrap.enum_ = BraceWrap::Break;
        e.braceWrap.else_ = BraceWrap::Break;
        e.braceWrap.catch_ = BraceWrap::Break;
        e.indentNamespaces = false;
        e.indentSwitchCase = false;
        e.columnLimit = 120;
        e.pointerAlignment = PointerAlign::RightStar;
        e.accessModifierIndent = 2;
        e.preprocessorIndent = PreprocessorIndentMode::FlushLeft;
        expectSameFormatOptions(FormatOptions::presetMicrosoft(), e);
    }
}


void TestCodeFormatter::test_new_spacing_pp_access_and_wrap_options()
{
    // 1. spaceInsideInitBrace three modes on non-empty braces; empty {} stays {}.
    const QString initIn = QStringLiteral("Foo a { 1, 2 };\nFoo b {3};\nFoo e {};\n");
    for (SpaceMode m : {SpaceMode::Keep, SpaceMode::Space, SpaceMode::NoSpace}) {
        FormatOptions opt = FormatOptions::defaults();
        opt.spaceBeforeInitListBrace = SpaceMode::Keep;
        opt.spaceInsideInitBrace = m;
        QVector<LineTokensInput> lines = scanLinesForTest(initIn);
        FormatRequest req;
        req.lines = lines;
        req.options = opt;
        const QString out = applyReplacementsToLines(lines, formatLines(req));
        if (m == SpaceMode::Keep)
            QCOMPARE(out, initIn);
        else if (m == SpaceMode::Space)
            QCOMPARE(out, QStringLiteral("Foo a { 1, 2 };\nFoo b { 3 };\nFoo e {};\n"));
        else
            QCOMPARE(out, QStringLiteral("Foo a {1, 2};\nFoo b {3};\nFoo e {};\n"));

        QVector<LineTokensInput> l2 = scanLinesForTest(out);
        req.lines = l2;
        QCOMPARE(applyReplacementsToLines(l2, formatLines(req)), out);
    }

    {
        FormatOptions opt = FormatOptions::defaults();
        opt.spaceBeforeInitListBrace = SpaceMode::NoSpace;
        opt.spaceInsideInitBrace = SpaceMode::NoSpace;
        QVector<LineTokensInput> lines = scanLinesForTest(QStringLiteral("Foo a { 1, 2 };\nFoo b {3};\n"));
        FormatRequest req;
        req.lines = lines;
        req.options = opt;
        QCOMPARE(applyReplacementsToLines(lines, formatLines(req)),
                 QStringLiteral("Foo a{1, 2};\nFoo b{3};\n"));
    }

    // 2. accessModifierIndent relative to enclosing class keyword column inside namespace.
    const QString clsIn = QStringLiteral("namespace N {\nclass C {\npublic:\nint a;\nprivate:\nint b;\n};\n}\n");
    for (int off : {0, 1, 2}) {
        FormatOptions opt = FormatOptions::defaults();
        opt.indentNamespaces = true;
        opt.accessModifierIndent = off;
        applyIndentSettings(opt, false, 2, 2); // 2-space steps
        QVector<LineTokensInput> lines = scanLinesForTest(clsIn);
        FormatRequest req;
        req.lines = lines;
        req.options = opt;
        const QString out = applyReplacementsToLines(lines, formatLines(req));
        const QString aPad(off, QLatin1Char(' '));
        const QString expected = QStringLiteral(
            "namespace N {\n  class C {\n  ") + aPad + QStringLiteral("public:\n    int a;\n  ")
            + aPad + QStringLiteral("private:\n    int b;\n  };\n}\n");
        QCOMPARE(out, expected);

        QVector<LineTokensInput> l2 = scanLinesForTest(out);
        req.lines = l2;
        QCOMPARE(applyReplacementsToLines(l2, formatLines(req)), out);
    }

    // 3. Preprocessor conditional-depth indentation (not code-brace depth).
    const QString ppIn = QStringLiteral(
        "#if A\n"
        "#if B\n"
        "#include <x>\n"
        "#else\n"
        "#define Y 1\n"
        "#endif\n"
        "#endif\n");
    for (PreprocessorIndentMode mode : {PreprocessorIndentMode::None,
                                       PreprocessorIndentMode::BeforeHash,
                                       PreprocessorIndentMode::AfterHash}) {
        FormatOptions opt = FormatOptions::defaults();
        opt.preprocessorIndent = mode;
        applyIndentSettings(opt, false, 2, 2);
        QVector<LineTokensInput> lines = scanLinesForTest(ppIn);
        FormatRequest req;
        req.lines = lines;
        req.options = opt;
        const QString out = applyReplacementsToLines(lines, formatLines(req));
        if (mode == PreprocessorIndentMode::None)
            QCOMPARE(out, ppIn);
        else if (mode == PreprocessorIndentMode::BeforeHash)
            QCOMPARE(out, QStringLiteral(
                "#if A\n  #if B\n    #include <x>\n  #else\n    #define Y 1\n  #endif\n#endif\n"));
        else
            QCOMPARE(out, QStringLiteral(
                "#if A\n#  if B\n#    include <x>\n#  else\n#    define Y 1\n#  endif\n#endif\n"));

        QVector<LineTokensInput> l2 = scanLinesForTest(out);
        req.lines = l2;
        QCOMPARE(applyReplacementsToLines(l2, formatLines(req)), out);
    }

    // Messy input with non-standard spaces after '#' still normalizes AfterHash cleanly.
    {
        const QString messy = QStringLiteral("   #if A\n#       if B\n # include <a.h>\n#endif\n#endif\n");
        FormatOptions opt = FormatOptions::defaults();
        opt.preprocessorIndent = PreprocessorIndentMode::AfterHash;
        applyIndentSettings(opt, false, 2, 2);
        QString out;
        runFormatAndVerify(messy, opt, out, LineRange{}, nullptr);
        QCOMPARE(out, QStringLiteral("#if A\n#  if B\n#    include <a.h>\n#  endif\n#endif\n"));
    }

    // FlushLeft forces '#' to column 0 but keeps whitespace after '#' unchanged.
    {
        FormatOptions opt = FormatOptions::defaults();
        opt.preprocessorIndent = PreprocessorIndentMode::FlushLeft;
        applyIndentSettings(opt, false, 4, 4);
        QString out;
        const QString src = QStringLiteral("void f() {\n    #if A\n        #  include <x>\n    #endif\n}\n");
        runFormatAndVerify(src, opt, out, LineRange{}, nullptr);
        QCOMPARE(out, QStringLiteral("void f() {\n#if A\n#  include <x>\n#endif\n}\n"));

        const QString messy = QStringLiteral("  #  define X  1\n\t#ifdef Y\n  #endif\n");
        runFormatAndVerify(messy, opt, out, LineRange{}, nullptr);
        QCOMPARE(out, QStringLiteral("#  define X  1\n#ifdef Y\n#endif\n"));
    }

    // Directives inside a C++ function: PP indent driven by #if nesting rather than function indent.
    {
        const QString inFn = QStringLiteral("void f() {\n#if A\nint x=1;\n#endif\n}\n");
        FormatOptions opt = FormatOptions::defaults();
        opt.preprocessorIndent = PreprocessorIndentMode::BeforeHash;
        applyIndentSettings(opt, false, 4, 4);
        QString out;
        runFormatAndVerify(inFn, opt, out, LineRange{}, nullptr);
        QVERIFY2(out.contains(QStringLiteral("\n#if A\n")), qPrintable(out));
        QVERIFY2(out.contains(QStringLiteral("\n#endif\n")), qPrintable(out));
    }

    // 4. breakBeforeBinaryOperators vs break-after on long expressions.
    const QString longExpr = QStringLiteral(
        "int result = alpha_value + beta_value + gamma_value + delta_value + epsilon_value;\n");
    QString afterOut, beforeOut;
    FormatOptions base = FormatOptions::defaults();
    base.reflowMode = ReflowMode::ReflowToColumnLimit;
    base.columnLimit = 30;
    base.breakBeforeBinaryOperators = false;
    runFormatAndVerify(longExpr, base, afterOut, LineRange{}, nullptr);

    FormatOptions beforeOpt = base;
    beforeOpt.breakBeforeBinaryOperators = true;
    runFormatAndVerify(longExpr, beforeOpt, beforeOut, LineRange{}, nullptr);

    QVERIFY(afterOut.contains(QLatin1Char('\n')));
    QVERIFY(beforeOut.contains(QLatin1Char('\n')));
    const QStringList afterLines = afterOut.split(QLatin1Char('\n'));
    const QStringList beforeLines = beforeOut.split(QLatin1Char('\n'));
    bool sawBeforeOpOnNextLine = false;
    for (int i = 1; i < beforeLines.size(); ++i) {
        if (beforeLines[i].trimmed().startsWith(QLatin1Char('+')))
            sawBeforeOpOnNextLine = true;
        QVERIFY2(!afterLines.value(i).trimmed().startsWith(QLatin1Char('+')),
                 qPrintable(afterLines.value(i)));
    }
    QVERIFY2(sawBeforeOpOnNextLine, qPrintable(beforeOut));

    // WebKit preset produces { bar } spacing on init lists and preserves invariants.
    QString wkOut;
    runFormatAndVerify(QStringLiteral("void f(){Foo foo{x};auto arr={1,2};}\n"),
                       FormatOptions::presetWebKit(), wkOut, LineRange{}, nullptr);
    QVERIFY2(wkOut.contains(QStringLiteral("{ x }")) || wkOut.contains(QStringLiteral("{ x,")),
             qPrintable(wkOut));
}

void TestCodeFormatter::test_space_modes_keep_add_remove()
{
    const QString input = QStringLiteral(
        "if  (a){int x = a + b;}\n"
        "void f(){\n"
        "int y = a * b;\n"
        "int arr[2] = { 1,2 };\n"
        "g(a,  b);\n"
        "}\n"
        "int s = p + +q;\n");

    {
        FormatOptions opt = FormatOptions::defaults();
        opt.spaceBeforeParenControl = SpaceMode::Keep;
        opt.spaceAroundBinaryOps = SpaceMode::Keep;
        opt.spaceInsideParens = SpaceMode::Keep;
        opt.spaceBeforeInitListBrace = SpaceMode::Keep;
        opt.spaceAfterComma = SpaceMode::Keep;
        QString out;
        runFormatAndVerify(input, opt, out);
        QVERIFY2(out.contains(QStringLiteral("if  (a)")), qPrintable(out));
        QVERIFY2(out.contains(QStringLiteral("a + b")), qPrintable(out));
        QVERIFY2(out.contains(QStringLiteral("p + +q")), qPrintable(out));
        QVERIFY2(out.contains(QStringLiteral("= {1,2}")), qPrintable(out));
        QVERIFY2(out.contains(QStringLiteral("g(a,  b)")), qPrintable(out));
    }

    {
        FormatOptions opt = FormatOptions::defaults();
        opt.spaceBeforeParenControl = SpaceMode::Space;
        opt.spaceAroundBinaryOps = SpaceMode::Space;
        opt.spaceInsideParens = SpaceMode::Space;
        opt.spaceBeforeInitListBrace = SpaceMode::Space;
        opt.spaceAfterComma = SpaceMode::Space;
        QString out;
        runFormatAndVerify(input, opt, out);
        QVERIFY2(out.contains(QStringLiteral("if ( a )")), qPrintable(out));
        QVERIFY2(out.contains(QStringLiteral("x = a + b")), qPrintable(out));
        QVERIFY2(out.contains(QStringLiteral("g( a, b )")), qPrintable(out));
    }

    {
        FormatOptions opt = FormatOptions::defaults();
        opt.spaceBeforeParenControl = SpaceMode::NoSpace;
        opt.spaceAroundBinaryOps = SpaceMode::NoSpace;
        opt.spaceInsideParens = SpaceMode::NoSpace;
        opt.spaceBeforeInitListBrace = SpaceMode::NoSpace;
        opt.spaceAfterComma = SpaceMode::NoSpace;
        QString out;
        runFormatAndVerify(input, opt, out);
        QVERIFY2(out.contains(QStringLiteral("if(a)")), qPrintable(out));
        QVERIFY2(out.contains(QStringLiteral("int x=a+b;")), qPrintable(out));
        QVERIFY2(out.contains(QStringLiteral("g(a,b)")), qPrintable(out));
        QVERIFY2(!out.contains(QStringLiteral("++")), qPrintable(out));
    }
}

void TestCodeFormatter::test_official_style_examples()
{
        {
            // clang-format BCIS_BeforeColon official clean layout
            const QString in = QString::fromUtf8("Constructor()\n    : initializer1(),\n      initializer2()\n");
            const QString exp = QString::fromUtf8("Constructor()\n    : initializer1(),\n      initializer2()\n");
            FormatOptions opt = FormatOptions::presetAttach();
            opt.ctorInitBreak = CtorInitBreak::BeforeColon; applyIndentSettings(opt, false, 4, 4);
            QString out;
            runFormatAndVerify(in, opt, out, LineRange{}, nullptr);
            QVERIFY2(out == exp, qPrintable(QStringLiteral("Case: clang-format BCIS_BeforeColon official clean layout\nOUT:\n") + out + QStringLiteral("\nEXP:\n") + exp));
        }
        {
            // clang-format BCIS_BeforeColon from one-line input
            const QString in = QString::fromUtf8("Constructor() : initializer1(), initializer2()\n");
            const QString exp = QString::fromUtf8("Constructor()\n    : initializer1(),\n      initializer2()\n");
            FormatOptions opt = FormatOptions::presetAttach();
            opt.ctorInitBreak = CtorInitBreak::BeforeColon; applyIndentSettings(opt, false, 4, 4);
            QString out;
            runFormatAndVerify(in, opt, out, LineRange{}, nullptr);
            QVERIFY2(out == exp, qPrintable(QStringLiteral("Case: clang-format BCIS_BeforeColon from one-line input\nOUT:\n") + out + QStringLiteral("\nEXP:\n") + exp));
        }
        {
            // clang-format BCIS_BeforeComma official clean layout
            const QString in = QString::fromUtf8("Constructor()\n    : initializer1()\n    , initializer2()\n");
            const QString exp = QString::fromUtf8("Constructor()\n    : initializer1()\n    , initializer2()\n");
            FormatOptions opt = FormatOptions::presetAttach();
            opt.ctorInitBreak = CtorInitBreak::BeforeComma; applyIndentSettings(opt, false, 4, 4);
            QString out;
            runFormatAndVerify(in, opt, out, LineRange{}, nullptr);
            QVERIFY2(out == exp, qPrintable(QStringLiteral("Case: clang-format BCIS_BeforeComma official clean layout\nOUT:\n") + out + QStringLiteral("\nEXP:\n") + exp));
        }
        {
            // clang-format BCIS_BeforeComma from one-line input
            const QString in = QString::fromUtf8("Constructor() : initializer1(), initializer2()\n");
            const QString exp = QString::fromUtf8("Constructor()\n    : initializer1()\n    , initializer2()\n");
            FormatOptions opt = FormatOptions::presetAttach();
            opt.ctorInitBreak = CtorInitBreak::BeforeComma; applyIndentSettings(opt, false, 4, 4);
            QString out;
            runFormatAndVerify(in, opt, out, LineRange{}, nullptr);
            QVERIFY2(out == exp, qPrintable(QStringLiteral("Case: clang-format BCIS_BeforeComma from one-line input\nOUT:\n") + out + QStringLiteral("\nEXP:\n") + exp));
        }
        {
            // clang-format BCIS_AfterColon official clean layout
            const QString in = QString::fromUtf8("Constructor() :\n    initializer1(),\n    initializer2()\n");
            const QString exp = QString::fromUtf8("Constructor() :\n    initializer1(),\n    initializer2()\n");
            FormatOptions opt = FormatOptions::presetAttach();
            opt.ctorInitBreak = CtorInitBreak::AfterColon; applyIndentSettings(opt, false, 4, 4);
            QString out;
            runFormatAndVerify(in, opt, out, LineRange{}, nullptr);
            QVERIFY2(out == exp, qPrintable(QStringLiteral("Case: clang-format BCIS_AfterColon official clean layout\nOUT:\n") + out + QStringLiteral("\nEXP:\n") + exp));
        }
        {
            // clang-format BCIS_AfterColon from one-line input
            const QString in = QString::fromUtf8("Constructor() : initializer1(), initializer2()\n");
            const QString exp = QString::fromUtf8("Constructor() :\n    initializer1(),\n    initializer2()\n");
            FormatOptions opt = FormatOptions::presetAttach();
            opt.ctorInitBreak = CtorInitBreak::AfterColon; applyIndentSettings(opt, false, 4, 4);
            QString out;
            runFormatAndVerify(in, opt, out, LineRange{}, nullptr);
            QVERIFY2(out == exp, qPrintable(QStringLiteral("Case: clang-format BCIS_AfterColon from one-line input\nOUT:\n") + out + QStringLiteral("\nEXP:\n") + exp));
        }
        {
            // WebKit official switch case-label Wrong->Right
            const QString in = QString::fromUtf8("switch (condition) {\n    case fooCondition:\n    case barCondition:\n        i++;\n        break;\n    default:\n        i--;\n}\n");
            const QString exp = QString::fromUtf8("switch (condition) {\ncase fooCondition:\ncase barCondition:\n    i++;\n    break;\ndefault:\n    i--;\n}\n");
            FormatOptions opt = FormatOptions::presetWebKit();
            applyIndentSettings(opt, false, 4, 4);
            QString out;
            runFormatAndVerify(in, opt, out, LineRange{}, nullptr);
            QVERIFY2(out == exp, qPrintable(QStringLiteral("Case: WebKit official switch case-label Wrong->Right\nOUT:\n") + out + QStringLiteral("\nEXP:\n") + exp));
        }
        {
            // WebKit official init brace Wrong1->Right
            const QString in = QString::fromUtf8("Foo foo{ bar };\n");
            const QString exp = QString::fromUtf8("Foo foo { bar };\n");
            FormatOptions opt = FormatOptions::presetWebKit();
            applyIndentSettings(opt, false, 4, 4);
            QString out;
            runFormatAndVerify(in, opt, out, LineRange{}, nullptr);
            QVERIFY2(out == exp, qPrintable(QStringLiteral("Case: WebKit official init brace Wrong1->Right\nOUT:\n") + out + QStringLiteral("\nEXP:\n") + exp));
        }
        {
            // WebKit official init brace Wrong2->Right
            const QString in = QString::fromUtf8("Foo foo {bar};\n");
            const QString exp = QString::fromUtf8("Foo foo { bar };\n");
            FormatOptions opt = FormatOptions::presetWebKit();
            applyIndentSettings(opt, false, 4, 4);
            QString out;
            runFormatAndVerify(in, opt, out, LineRange{}, nullptr);
            QVERIFY2(out == exp, qPrintable(QStringLiteral("Case: WebKit official init brace Wrong2->Right\nOUT:\n") + out + QStringLiteral("\nEXP:\n") + exp));
        }
        {
            // Linux kernel official sizeof Bad->Good
            const QString in = QString::fromUtf8("s = sizeof( struct file );\n");
            const QString exp = QString::fromUtf8("s = sizeof(struct file);\n");
            FormatOptions opt = FormatOptions::presetLinux();
            applyIndentSettings(opt, true, 8, 8);
            QString out;
            runFormatAndVerify(in, opt, out, LineRange{}, nullptr);
            QVERIFY2(out == exp, qPrintable(QStringLiteral("Case: Linux kernel official sizeof Bad->Good\nOUT:\n") + out + QStringLiteral("\nEXP:\n") + exp));
        }
        {
            // Linux kernel switch/case official block from unindented input
            const QString in = QString::fromUtf8("switch (suffix) {\ncase 'G':\ncase 'g':\nmem <<= 30;\nbreak;\ncase 'M':\ncase 'm':\nmem <<= 20;\nbreak;\ncase 'K':\ncase 'k':\nmem <<= 10;\nfallthrough;\ndefault:\nbreak;\n}\n");
            const QString exp = QString::fromUtf8("switch (suffix) {\ncase 'G':\ncase 'g':\n\tmem <<= 30;\n\tbreak;\ncase 'M':\ncase 'm':\n\tmem <<= 20;\n\tbreak;\ncase 'K':\ncase 'k':\n\tmem <<= 10;\n\tfallthrough;\ndefault:\n\tbreak;\n}\n");
            FormatOptions opt = FormatOptions::presetLinux();
            applyIndentSettings(opt, true, 8, 8);
            QString out;
            runFormatAndVerify(in, opt, out, LineRange{}, nullptr);
            QVERIFY2(out == exp, qPrintable(QStringLiteral("Case: Linux kernel switch/case official block from unindented input\nOUT:\n") + out + QStringLiteral("\nEXP:\n") + exp));
        }
        {
            // Linux kernel switch/case official block fixed point
            const QString in = QString::fromUtf8("switch (suffix) {\ncase 'G':\ncase 'g':\n\tmem <<= 30;\n\tbreak;\ncase 'M':\ncase 'm':\n\tmem <<= 20;\n\tbreak;\ncase 'K':\ncase 'k':\n\tmem <<= 10;\n\tfallthrough;\ndefault:\n\tbreak;\n}\n");
            const QString exp = QString::fromUtf8("switch (suffix) {\ncase 'G':\ncase 'g':\n\tmem <<= 30;\n\tbreak;\ncase 'M':\ncase 'm':\n\tmem <<= 20;\n\tbreak;\ncase 'K':\ncase 'k':\n\tmem <<= 10;\n\tfallthrough;\ndefault:\n\tbreak;\n}\n");
            FormatOptions opt = FormatOptions::presetLinux();
            applyIndentSettings(opt, true, 8, 8);
            QString out;
            runFormatAndVerify(in, opt, out, LineRange{}, nullptr);
            QVERIFY2(out == exp, qPrintable(QStringLiteral("Case: Linux kernel switch/case official block fixed point\nOUT:\n") + out + QStringLiteral("\nEXP:\n") + exp));
        }
        {
            // Linux kernel pointer declarator block
            const QString in = QString::fromUtf8("char* linux_banner;\nunsigned long long memparse(char* ptr,char** retptr);\nchar* match_strdup(substring_t*s);\n");
            const QString exp = QString::fromUtf8("char *linux_banner;\nunsigned long long memparse(char *ptr, char **retptr);\nchar *match_strdup(substring_t *s);\n");
            FormatOptions opt = FormatOptions::presetLinux();
            applyIndentSettings(opt, true, 8, 8);
            QString out;
            runFormatAndVerify(in, opt, out, LineRange{}, nullptr);
            QVERIFY2(out == exp, qPrintable(QStringLiteral("Case: Linux kernel pointer declarator block\nOUT:\n") + out + QStringLiteral("\nEXP:\n") + exp));
        }
        {
            // clang-format BS_Attach official excerpt fixed point
            const QString in = QString::fromUtf8("namespace N {\nenum E {\n  E1,\n  E2,\n};\n\nclass C {\npublic:\n  C();\n};\n\nvoid foo(bool b) {\n  if (b) {\n    baz(2);\n  } else {\n    baz(5);\n  }\n}\n\nvoid bar() { foo(true); }\n} // namespace N\n");
            const QString exp = QString::fromUtf8("namespace N {\nenum E {\n  E1,\n  E2,\n};\n\nclass C {\npublic:\n  C();\n};\n\nvoid foo(bool b) {\n  if (b) {\n    baz(2);\n  } else {\n    baz(5);\n  }\n}\n\nvoid bar() { foo(true); }\n} // namespace N\n");
            FormatOptions opt = FormatOptions::presetAttach();
            opt.indentNamespaces = false; opt.shortFunctionRule = ShortLineRule::Merge; applyIndentSettings(opt, false, 2, 2);
            QString out;
            runFormatAndVerify(in, opt, out, LineRange{}, nullptr);
            QVERIFY2(out == exp, qPrintable(QStringLiteral("Case: clang-format BS_Attach official excerpt fixed point\nOUT:\n") + out + QStringLiteral("\nEXP:\n") + exp));
        }
        {
            // clang-format BS_Attach official excerpt from unindented code lines
            const QString in = QString::fromUtf8("namespace N {\nenum E {\nE1,\nE2,\n};\n\nclass C {\npublic:\nC();\n};\n\nvoid foo(bool b) {\nif (b) {\nbaz(2);\n} else {\nbaz(5);\n}\n}\n\nvoid bar() { foo(true); }\n} // namespace N\n");
            const QString exp = QString::fromUtf8("namespace N {\nenum E {\n  E1,\n  E2,\n};\n\nclass C {\npublic:\n  C();\n};\n\nvoid foo(bool b) {\n  if (b) {\n    baz(2);\n  } else {\n    baz(5);\n  }\n}\n\nvoid bar() { foo(true); }\n} // namespace N\n");
            FormatOptions opt = FormatOptions::presetAttach();
            opt.indentNamespaces = false; opt.shortFunctionRule = ShortLineRule::Merge; applyIndentSettings(opt, false, 2, 2);
            QString out;
            runFormatAndVerify(in, opt, out, LineRange{}, nullptr);
            QVERIFY2(out == exp, qPrintable(QStringLiteral("Case: clang-format BS_Attach official excerpt from unindented code lines\nOUT:\n") + out + QStringLiteral("\nEXP:\n") + exp));
        }
        {
            // LLVM official Namespace Indentation example (placeholder ... lines removed)
            const QString in = QString::fromUtf8("namespace llvm {\nnamespace knowledge {\n\n/// This class represents things that Smith can have an intimate\n/// understanding of and contains the data associated with it.\nclass Grokable {\npublic:\nexplicit Grokable() { ... }\nvirtual ~Grokable() = 0;\n};\n} // namespace knowledge\n} // namespace llvm\n");
            const QString exp = QString::fromUtf8("namespace llvm {\nnamespace knowledge {\n\n/// This class represents things that Smith can have an intimate\n/// understanding of and contains the data associated with it.\nclass Grokable {\npublic:\n  explicit Grokable() { ... }\n  virtual ~Grokable() = 0;\n};\n} // namespace knowledge\n} // namespace llvm\n");
            FormatOptions opt = FormatOptions::presetLLVM();
            applyIndentSettings(opt, false, 2, 2);
            QString out;
            runFormatAndVerify(in, opt, out, LineRange{}, nullptr);
            QVERIFY2(out == exp, qPrintable(QStringLiteral("Case: LLVM official Namespace Indentation example (placeholder ... lines removed)\nOUT:\n") + out + QStringLiteral("\nEXP:\n") + exp));
        }
        {
            // Stroustrup official FAQ layout <pre> fixed point (Spaces normalized on < only)
            const QString in = QString::fromUtf8("class C : public B {\npublic:\n\t// ...\n};\n\nvoid f(int* p, int max)\n{\n\tif (p) {\n\t\t// ...\n\t}\n\n\tfor (int i = 0; i < max; ++i) {\n\t\t// ...\n\t}\n}\n");
            const QString exp = QString::fromUtf8("class C : public B {\npublic:\n\t// ...\n};\n\nvoid f(int* p, int max)\n{\n\tif (p) {\n\t\t// ...\n\t}\n\n\tfor (int i = 0; i < max; ++i) {\n\t\t// ...\n\t}\n}\n");
            FormatOptions opt = FormatOptions::presetStroustrup();
            applyIndentSettings(opt, true, 4, 4);
            QString out;
            runFormatAndVerify(in, opt, out, LineRange{}, nullptr);
            QVERIFY2(out == exp, qPrintable(QStringLiteral("Case: Stroustrup official FAQ layout <pre> fixed point (Spaces normalized on < only)\nOUT:\n") + out + QStringLiteral("\nEXP:\n") + exp));
        }
        {
            // Google official preprocessor Bad # indentation example under FlushLeft
            const QString in = QString::fromUtf8("// Bad - indented directives\nif (lopsided_score) {\n  #if DISASTER_PENDING  // Wrong!  The \"#if\" should be at beginning of line\n  DropEverything();\n  #endif                // Wrong!  Do not indent \"#endif\"\n  BackToNormal();\n}\n");
            const QString exp = QString::fromUtf8("// Bad - indented directives\nif (lopsided_score) {\n#if DISASTER_PENDING  // Wrong!  The \"#if\" should be at beginning of line\n  DropEverything();\n#endif                // Wrong!  Do not indent \"#endif\"\n  BackToNormal();\n}\n");
            FormatOptions opt = FormatOptions::presetGoogle();
            opt.preprocessorIndent = PreprocessorIndentMode::FlushLeft; applyIndentSettings(opt, false, 2, 2);
            QString out;
            runFormatAndVerify(in, opt, out, LineRange{}, nullptr);
            QVERIFY2(out == exp, qPrintable(QStringLiteral("Case: Google official preprocessor Bad # indentation example under FlushLeft\nOUT:\n") + out + QStringLiteral("\nEXP:\n") + exp));
        }
        {
            // clang-format BS_Allman official excerpt (brace positions + short function body merged on one line)
            const QString in = QString::fromUtf8("namespace N\n{\nenum E\n{\n  E1,\n  E2,\n};\n\nclass C\n{\npublic:\n  C();\n};\n\nvoid foo(bool b)\n{\n  if (b)\n  {\n    baz(2);\n  }\n  else\n  {\n    baz(5);\n  }\n}\n\nvoid bar() { foo(true); }\n} // namespace N\n");
            FormatOptions opt = FormatOptions::presetAllman();
            opt.indentNamespaces = false; opt.shortFunctionRule = ShortLineRule::Merge; applyIndentSettings(opt, false, 2, 2);
            QString out;
            runFormatAndVerify(in, opt, out, LineRange{}, nullptr);
            QVERIFY2(out.contains(QStringLiteral("void bar() { foo(true); }")), qPrintable(out));
            QVERIFY2(out.contains(QStringLiteral("namespace N\n{\nenum E\n{")), qPrintable(out));
            QVERIFY2(out.contains(QStringLiteral("class C\n{\npublic:\n  C();\n};")), qPrintable(out));
            QVERIFY2(out.contains(QStringLiteral("  if (b)\n  {\n    baz(2);\n  }\n  else\n  {")), qPrintable(out));
        }
}


void TestCodeFormatter::test_enum_and_assign_alignment_edge_cases()
{
    // Enum members separated by trailing commas and closing brace must share block indentation.
    {
        FormatOptions opt = FormatOptions::defaults();
        applyIndentSettings(opt, false, 2, 2);
        QString out;
        runFormatAndVerify(QStringLiteral("enum E {\nA,\nB,\n};\n"), opt, out, LineRange{}, nullptr);
        QCOMPARE(out, QStringLiteral("enum E {\n  A,\n  B,\n};\n"));

        // Multi-line call argument continuation inside parens still aligns cleanly.
        QString argsOut;
        runFormatAndVerify(QStringLiteral("void f(){ call(oneLongArg,\nsecondArg,\nthirdArg); }\n"),
                           opt, argsOut, LineRange{}, nullptr);
        runFormatAndVerify(QStringLiteral("enum E {\nA,\nB,\n};\n"), opt, argsOut, LineRange{}, nullptr);
    }

    // alignConsecutiveAssignments with Keep binary spacing, tabs and range limits.
    {
        FormatOptions opt = FormatOptions::defaults();
        opt.alignConsecutiveAssignments = true;
        opt.spaceAroundBinaryOps = SpaceMode::Keep;
        applyIndentSettings(opt, false, 4, 4);

        QString out;
        runFormatAndVerify(QStringLiteral("a=1;\nlongerVar = 2;\nshortX=3;\n"),
                           opt, out, LineRange{}, nullptr);
        const QStringList ls = out.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
        QVERIFY(ls.size() >= 3);
        QVERIFY(ls.at(0).indexOf('=') > 0);
        QCOMPARE(ls.at(0).indexOf('='), ls.at(1).indexOf('='));
        QCOMPARE(ls.at(1).indexOf('='), ls.at(2).indexOf('='));

        // Brace boundary and directive lines break groups.
        const QString multi = QStringLiteral(
            "a = 1;\nlongerVar = 2;\nvoid f() {\nzz = 3;\nveryLonger = 4;\n}\n");
        runFormatAndVerify(multi, opt, out, LineRange{}, nullptr);
        const QStringList ml = out.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
        QVERIFY(ml.size() >= 6);
        QVERIFY(ml.at(0).indexOf('=') == ml.at(1).indexOf('='));
        QVERIFY(ml.at(3).indexOf('=') == ml.at(4).indexOf('='));
        QVERIFY(ml.at(0).indexOf('=') != ml.at(3).indexOf('='));

        // Restricted lineRange must not modify '=' on lines outside range.
        const QVector<LineTokensInput> in = scanLinesForTest(QStringLiteral("a=1;\nlonger=2;\n"));
        FormatRequest req;
        req.lines = in;
        req.options = opt;
        req.lineRange.startLine = 1;
        req.lineRange.endLine = 1;
        const QString ranged = applyReplacementsToLines(in, formatLines(req));
        QVERIFY2(ranged.startsWith(QStringLiteral("a=1;\n")), qPrintable(ranged));
    }
}

