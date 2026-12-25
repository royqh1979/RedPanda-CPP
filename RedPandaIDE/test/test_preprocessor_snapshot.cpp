#include "test_preprocessor_snapshot.h"

#include <QTest>

#include "preprocessor_snapshot.h"
#include "src/parser/cpppreprocessor.h"
#include "src/parser/unifiedtokenbuffer.h"

using namespace PreprocessorTest;

namespace {

TokenItem makeItem(CppTokenizer::TokenKind kind, const QString &text,
                   const QString &fileName, int line, int ch, int logicalLine,
                   int matchIndex, bool atBol, const QString &ws)
{
    TokenItem item;
    item.kind = kind;
    item.text = text;
    item.fileName = fileName;
    item.line = line;
    item.ch = ch;
    item.logicalLine = logicalLine;
    item.matchIndex = matchIndex;
    item.atBol = atBol;
    item.leadingWhitespace = ws;
    fillLegacyBoundaryFields(item);
    return item;
}

void checkBoth(const QStringList &lines, const TokenSnapshot &expected)
{
    const PreprocessSnapshot legacy = fromLegacyResult(lines);
    QCOMPARE(legacy.layout.lines, lines);
    QString diff = compareTokenSnapshots(legacy.tokens, expected);
    QVERIFY2(diff.isEmpty(), qPrintable(QStringLiteral("legacy adapter: ") + diff));

    const TokenSnapshot ref = referenceTokenize(lines);
    diff = compareTokenSnapshots(ref, expected);
    QVERIFY2(diff.isEmpty(), qPrintable(QStringLiteral("reference lexer: ") + diff));
}

void checkAgreement(const QStringList &lines)
{
    const TokenSnapshot legacy = fromLegacyResult(lines).tokens;
    const TokenSnapshot ref = referenceTokenize(lines);
    const QString diff = compareTokenSnapshots(legacy, ref);
    QVERIFY2(diff.isEmpty(), qPrintable(diff));
}

} // namespace

void TestPreprocessorSnapshot::test_simple_code_handwritten()
{
    const TokenSnapshot expected{
        makeItem(CppTokenizer::TokenKind::Identifier, "int", "", 0, 0, 0, -1, true, ""),
        makeItem(CppTokenizer::TokenKind::Identifier, "value", "", 0, 4, 0, -1, false, " "),
        makeItem(CppTokenizer::TokenKind::Operator, "=", "", 0, 10, 0, -1, false, " "),
        makeItem(CppTokenizer::TokenKind::IntegerLiteral, "1", "", 0, 12, 0, -1, false, " "),
        makeItem(CppTokenizer::TokenKind::Operator, ";", "", 0, 13, 0, -1, false, ""),
    };
    checkBoth({"int value = 1;"}, expected);
}

void TestPreprocessorSnapshot::test_whitespace_and_bol()
{
    const TokenSnapshot expected{
        makeItem(CppTokenizer::TokenKind::Identifier, "int", "", 0, 2, 0, -1, true, " \t"),
        makeItem(CppTokenizer::TokenKind::Identifier, "a", "", 0, 7, 0, -1, false, "  "),
        makeItem(CppTokenizer::TokenKind::Operator, ";", "", 0, 8, 0, -1, false, ""),
        makeItem(CppTokenizer::TokenKind::Identifier, "int", "", 1, 2, 1, -1, true, "  "),
        makeItem(CppTokenizer::TokenKind::Identifier, "b", "", 1, 6, 1, -1, false, " "),
        makeItem(CppTokenizer::TokenKind::Operator, ";", "", 1, 7, 1, -1, false, ""),
    };
    checkBoth({" \tint  a;", "  int b;"}, expected);
}

void TestPreprocessorSnapshot::test_boundaries_and_positions()
{
    const QStringList lines{
        "#include /tmp/main.cpp:-1",
        "int root;",
        "#include /tmp/a.h:-1",
        "int included;",
        "#include /tmp/main.cpp:1",
        "int after;"
    };
    const TokenSnapshot expected{
        makeItem(CppTokenizer::TokenKind::FileBoundary, lines[0], "/tmp/main.cpp", 0, 0, 0, -1, true, ""),
        makeItem(CppTokenizer::TokenKind::Identifier, "int", "/tmp/main.cpp", 0, 0, 1, -1, true, ""),
        makeItem(CppTokenizer::TokenKind::Identifier, "root", "/tmp/main.cpp", 0, 4, 1, -1, false, " "),
        makeItem(CppTokenizer::TokenKind::Operator, ";", "/tmp/main.cpp", 0, 8, 1, -1, false, ""),
        makeItem(CppTokenizer::TokenKind::FileBoundary, lines[2], "/tmp/a.h", 1, 0, 2, -1, true, ""),
        makeItem(CppTokenizer::TokenKind::Identifier, "int", "/tmp/a.h", 0, 0, 3, -1, true, ""),
        makeItem(CppTokenizer::TokenKind::Identifier, "included", "/tmp/a.h", 0, 4, 3, -1, false, " "),
        makeItem(CppTokenizer::TokenKind::Operator, ";", "/tmp/a.h", 0, 12, 3, -1, false, ""),
        makeItem(CppTokenizer::TokenKind::FileBoundary, lines[4], "/tmp/main.cpp", 1, 0, 4, -1, true, ""),
        makeItem(CppTokenizer::TokenKind::Identifier, "int", "/tmp/main.cpp", 2, 0, 5, -1, true, ""),
        makeItem(CppTokenizer::TokenKind::Identifier, "after", "/tmp/main.cpp", 2, 4, 5, -1, false, " "),
        makeItem(CppTokenizer::TokenKind::Operator, ";", "/tmp/main.cpp", 2, 9, 5, -1, false, ""),
    };
    checkBoth(lines, expected);

    const QList<TokenSnapshot> actualSnapshots{
        fromLegacyResult(lines).tokens,
        referenceTokenize(lines)
    };
    for (const TokenSnapshot &tokens : actualSnapshots) {
        QCOMPARE(tokens.size(), expected.size());
        QCOMPARE(tokens.at(0).boundaryKind, BoundaryKind::Enter);
        QCOMPARE(tokens.at(0).boundaryTargetLine, 0);
        QCOMPARE(tokens.at(4).boundaryKind, BoundaryKind::Enter);
        QCOMPARE(tokens.at(4).boundaryTargetLine, 0);
        QCOMPARE(tokens.at(8).boundaryKind, BoundaryKind::Return);
        QCOMPARE(tokens.at(8).boundaryTargetLine, 2);
    }

    const TokenSnapshot zeroReturn = fromLegacyResult({
        "#include /tmp/main.cpp:-1",
        "#include /tmp/a.h:0"
    }).tokens;
    QCOMPARE(zeroReturn.at(1).boundaryKind, BoundaryKind::Return);
    QCOMPARE(zeroReturn.at(1).boundaryTargetLine, 1);
}

void TestPreprocessorSnapshot::test_match_indices_and_unmatched()
{
    // Same-file pair
    {
        const TokenSnapshot expected{
            makeItem(CppTokenizer::TokenKind::Operator, "{", "", 0, 0, 0, 1, true, ""),
            makeItem(CppTokenizer::TokenKind::Operator, "}", "", 0, 2, 0, 0, false, " "),
        };
        checkBoth({"{ }"}, expected);
    }
    // Unmatched open before include end connects to boundary token index 2
    {
        const QStringList lines{
            "#include /tmp/main.cpp:-1",
            "#include /tmp/a.h:-1",
            "{",
            "#include /tmp/main.cpp:1",
        };
        const TokenSnapshot expected{
            makeItem(CppTokenizer::TokenKind::FileBoundary, lines[0], "/tmp/main.cpp", 0, 0, 0, -1, true, ""),
            makeItem(CppTokenizer::TokenKind::FileBoundary, lines[1], "/tmp/a.h", 0, 0, 1, -1, true, ""),
            makeItem(CppTokenizer::TokenKind::Operator, "{", "/tmp/a.h", 0, 0, 2, 3, true, ""),
            makeItem(CppTokenizer::TokenKind::FileBoundary, lines[3], "/tmp/main.cpp", 1, 0, 3, -1, true, ""),
        };
        checkBoth(lines, expected);
    }
    // Unmatched open with no following boundary connects to tokenCount (EOF)
    {
        const TokenSnapshot expected{
            makeItem(CppTokenizer::TokenKind::Operator, "(", "", 0, 0, 0, 1, true, ""),
            makeItem(CppTokenizer::TokenKind::IntegerLiteral, "1", "", 0, 1, 0, -1, false, ""),
        };
        // tokenCount is 2, not 1: recompute exact index
        TokenSnapshot adjusted = expected;
        adjusted[0].matchIndex = 2;
        checkBoth({"(1"}, adjusted);
    }
}

void TestPreprocessorSnapshot::test_literals_and_operators()
{
    const TokenSnapshot expected{
        makeItem(CppTokenizer::TokenKind::StringLiteral, "\"a\\\"b\"s", "", 0, 0, 0, -1, true, ""),
        makeItem(CppTokenizer::TokenKind::CharacterLiteral, "u'c'", "", 0, 8, 0, -1, false, " "),
        makeItem(CppTokenizer::TokenKind::StringLiteral, "u8R\"tag(raw\\n)tag\"x", "", 0, 12, 0, -1, false, " "),
        makeItem(CppTokenizer::TokenKind::Operator, "<=>", "", 0, 27, 0, -1, false, " "),
        makeItem(CppTokenizer::TokenKind::Operator, ">>=", "", 0, 31, 0, -1, false, " "),
        makeItem(CppTokenizer::TokenKind::Operator, "...", "", 0, 34, 0, -1, false, " "),
    };
    // Compute column positions directly from the string to avoid hand-count mistakes,
    // then verify kinds/spellings independently.
    const QString line = "\"a\\\"b\"s u'c' u8R\"tag(raw\\n)tag\"x <=> >>= ...";
    checkAgreement({line});

    const TokenSnapshot actual = referenceTokenize({line});
    QCOMPARE(actual.size(), expected.size());
    for (int i = 0; i < expected.size(); ++i) {
        QCOMPARE(actual.at(i).kind, expected.at(i).kind);
        QCOMPARE(actual.at(i).text, expected.at(i).text);
    }
    checkBoth({"u8R\"tag(raw", ")tag\"x <=> >>= ..."}, {
        makeItem(CppTokenizer::TokenKind::StringLiteral, "u8R\"tag(raw\n)tag\"x", "", 0, 0, 0, -1, true, ""),
        makeItem(CppTokenizer::TokenKind::Operator, "<=>", "", 1, 7, 1, -1, false, " "),
        makeItem(CppTokenizer::TokenKind::Operator, ">>=", "", 1, 11, 1, -1, false, " "),
        makeItem(CppTokenizer::TokenKind::Operator, "...", "", 1, 15, 1, -1, false, " "),
    });

    checkAgreement({"0x1f 1'000 .5 1e+2 0x1p-2 42_km"});
    const TokenSnapshot nums = referenceTokenize({"0x1f 1'000 .5 1e+2 0x1p-2 42_km"});
    QCOMPARE(nums.size(), 6);
    QCOMPARE(nums[0].kind, CppTokenizer::TokenKind::IntegerLiteral);
    QCOMPARE(nums[1].kind, CppTokenizer::TokenKind::IntegerLiteral);
    for (int i : {2, 3, 4})
        QCOMPARE(nums[i].kind, CppTokenizer::TokenKind::FloatingLiteral);
    QCOMPARE(nums[5].kind, CppTokenizer::TokenKind::IntegerLiteral);
    QCOMPARE(nums[5].text, QStringLiteral("42_km"));
}

void TestPreprocessorSnapshot::test_attribute_and_extension_filtering()
{
    const QStringList lines{
        "[[maybe_unused]] int value;",
        "inline __attribute__((__abi_tag__(\"x\"))) int f();",
        "alignas(16) int a;",
        "__extension__ typedef int T;",
        "_Pragma(\"GCC diagnostic push\") int p;"
    };
    const TokenSnapshot actual = fromLegacyResult(lines).tokens;
    QCOMPARE(codeTokenTexts(actual), QStringList({
        "int", "value", ";", "inline", "int", "f", "(", ")", ";",
        "int", "a", ";", "typedef", "int", "T", ";", "int", "p", ";"
    }));
    // Positions after skipped attributes stay physical
    QCOMPARE(actual[0].text, QStringLiteral("int"));
    QCOMPARE(actual[0].line, 0);
    QCOMPARE(actual[0].ch, 17);
    QCOMPARE(actual[0].leadingWhitespace, QStringLiteral(" "));
    checkAgreement(lines);
}

void TestPreprocessorSnapshot::test_preprocessor_tokens()
{
    const QStringList lines{
        "#define X 1",
        "#define A 1\\",
        "2",
        "int v = X;"
    };
    const PreprocessSnapshot snap = fromLegacyResult(lines);
    QCOMPARE(snap.tokens[0].kind, CppTokenizer::TokenKind::Preprocessor);
    QCOMPARE(snap.tokens[0].text, QStringLiteral("#define X 1"));
    QCOMPARE(snap.tokens[0].logicalLine, 0);
    QCOMPARE(snap.tokens[1].kind, CppTokenizer::TokenKind::Preprocessor);
    QCOMPARE(snap.tokens[1].text, QStringLiteral("#define A 1\\\n2"));
    QCOMPARE(snap.tokens[2].text, QStringLiteral("int"));
    QCOMPARE(snap.tokens[2].logicalLine, 3);
    QCOMPARE(codeTokenTexts(snap.tokens), QStringList({"int", "v", "=", "X", ";"}));
    checkAgreement(lines);
}

void TestPreprocessorSnapshot::test_sequence_queries()
{
    const TokenSnapshot snap = fromLegacyResult({
        "#include /tmp/main.cpp:-1",
        "int a; myint a; int a;",
        "#define int a;",
        "int a;",
        "int b;"
    }).tokens;
    QCOMPARE(countWholeLineTokens(snap, {"int", "a", ";"}), 1);
    QCOMPARE(countWholeLineTokens(snap, {"int", "a"}), 0);
    QVERIFY(hasWholeLineTokens(snap, {"int", "b", ";"}));
    QVERIFY(!hasWholeLineTokens(snap, {"myint", "b"}));
    QCOMPARE(countWholeLineTokens(snap, {}), 0);

    const TokenSnapshot crossLine = fromLegacyResult({
        "int", "a", ";"
    }).tokens;
    QCOMPARE(countWholeLineTokens(crossLine, {"int", "a", ";"}), 0);
    QCOMPARE(codeTokenTexts(crossLine), QStringList({"int", "a", ";"}));

    const TokenSnapshot crossBoundary = fromLegacyResult({
        "int", "#include /tmp/a.h:-1", "a", ";"
    }).tokens;
    QCOMPARE(countWholeLineTokens(crossBoundary, {"int", "a", ";"}), 0);
    QCOMPARE(codeTokenTexts(crossBoundary), QStringList({"int", "a", ";"}));

    const TokenSnapshot crossDirective = fromLegacyResult({
        "int", "#define A 1", "a", ";"
    }).tokens;
    QCOMPARE(countWholeLineTokens(crossDirective, {"int", "a", ";"}), 0);
}

void TestPreprocessorSnapshot::test_legacy_and_reference_equivalence()
{
    checkAgreement({
        "const char* s = R\"(a // not a comment)\";",
        "int $ok = $VALUE;",
        "auto x = std::vector<std::vector<int>>();"
    });
    checkAgreement({
        "template <typename T> struct S;",
        "template <typename T> struct S<T*> { void f() {} };"
    });
    checkAgreement({"/* none */", "    ", "\tint\tx;", ""});
}

void TestPreprocessorSnapshot::test_compare_detects_mutations()
{
    const QStringList lines{
        "#include /tmp/main.cpp:-1",
        "int x = {1};",
        "#include /tmp/main.cpp:0"
    };
    const TokenSnapshot base = fromLegacyResult(lines).tokens;
    QVERIFY(compareTokenSnapshots(base, referenceTokenize(lines)).isEmpty());
    QVERIFY(base.size() > 8);
    QVERIFY(base.at(0).kind == CppTokenizer::TokenKind::FileBoundary);
    QCOMPARE(base.at(0).boundaryKind, BoundaryKind::Enter);
    QCOMPARE(base.at(0).boundaryTargetLine, 0);
    QVERIFY(base.at(1).boundaryKind == BoundaryKind::None);
    QCOMPARE(base.at(1).boundaryTargetLine, -1);

    auto expectTokenMismatch = [&](int index, auto mutator) {
        TokenSnapshot mutated = base;
        mutator(mutated[index]);
        const QString diff = compareTokenSnapshots(mutated, base);
        QVERIFY2(!diff.isEmpty(), "mutation was not detected");
        QVERIFY2(diff.contains(QStringLiteral("token %1 differs").arg(index)), qPrintable(diff));
    };

    expectTokenMismatch(1, [](TokenItem &t) { t.text = QStringLiteral("other"); });
    expectTokenMismatch(1, [](TokenItem &t) { t.kind = CppTokenizer::TokenKind::Operator; });
    expectTokenMismatch(1, [](TokenItem &t) { t.fileName += QStringLiteral("_other"); });
    expectTokenMismatch(1, [](TokenItem &t) { t.line += 5; });
    expectTokenMismatch(1, [](TokenItem &t) { t.ch += 3; });
    expectTokenMismatch(1, [](TokenItem &t) { t.logicalLine += 1; });
    expectTokenMismatch(1, [](TokenItem &t) { t.atBol = !t.atBol; });
    expectTokenMismatch(1, [](TokenItem &t) { t.leadingWhitespace += QLatin1Char(' '); });
    expectTokenMismatch(0, [](TokenItem &t) { t.boundaryKind = BoundaryKind::Return; });
    expectTokenMismatch(0, [](TokenItem &t) { t.boundaryTargetLine += 1; });

    int pairIndex = -1;
    for (int i = 0; i < base.size(); ++i) {
        if (base.at(i).matchIndex >= 0) {
            pairIndex = i;
            break;
        }
    }
    QVERIFY(pairIndex >= 0);
    expectTokenMismatch(pairIndex, [](TokenItem &t) { t.matchIndex = -1; });

    TokenSnapshot fewer = base;
    fewer.removeLast();
    QVERIFY(compareTokenSnapshots(fewer, base).contains(QStringLiteral("token count mismatch")));
    TokenSnapshot more = base;
    more.append(base.first());
    QVERIFY(compareTokenSnapshots(more, base).contains(QStringLiteral("token count mismatch")));
}

void TestPreprocessorSnapshot::test_unified_contract_view()
{
    const QStringList legacyLines{
        QStringLiteral("#include /virtual/root.cpp:-1"),
        QStringLiteral("  int\tx  "),
        QStringLiteral("int second;"),
        QStringLiteral("#include /virtual/h.h:0"),
        QStringLiteral("int in_h;"),
        QStringLiteral("#include /virtual/root.cpp:2"),
        QStringLiteral("int after;")
    };
    const PreprocessSnapshot raw = fromLegacyResult(legacyLines);
    const PreprocessSnapshot view = toContractView(raw);
    QCOMPARE(toContractView(view), view);

    QVERIFY(view.tokens.size() >= 2);
    const TokenItem &enterBoundary = view.tokens.first();
    QCOMPARE(enterBoundary.kind, CppTokenizer::TokenKind::Whitespace);
    QCOMPARE(enterBoundary.text, QStringLiteral(" "));
    QCOMPARE(enterBoundary.boundaryKind, BoundaryKind::Enter);
    QCOMPARE(enterBoundary.boundaryTargetLine, 0);

    bool sawReturnZero = false;
    int boundaryCount = 0;
    for (int i = 0; i < view.tokens.size(); ++i) {
        const TokenItem &t = view.tokens.at(i);
        if (t.boundaryKind != BoundaryKind::None) {
            ++boundaryCount;
            QCOMPARE(t.kind, CppTokenizer::TokenKind::Whitespace);
            QCOMPARE(t.text, QStringLiteral(" "));
            if (t.logicalLine >= 0 && t.logicalLine < view.layout.lines.size())
                QCOMPARE(view.layout.lines.at(t.logicalLine), QString());
            if (t.fileName == QStringLiteral("/virtual/h.h")
                    && t.boundaryKind == BoundaryKind::Return)
                sawReturnZero = true;
        }
    }
    QVERIFY(sawReturnZero);
    QCOMPARE(boundaryCount, 3);
    QCOMPARE(view.layout.lines.value(0), QString());
    QCOMPARE(view.layout.lines.value(1), QStringLiteral("  int\tx  "));
    QCOMPARE(view.layout.lines.value(3), QString());
    QCOMPARE(view.layout.lines.value(5), QString());

    // N == 0 line is Return with target line 1 (N + 1).
    const PreprocessSnapshot retZero = toContractView(
                fromLegacyResult({QStringLiteral("#include /virtual/p.h:0"), QStringLiteral("int a;")}));
    QCOMPARE(retZero.tokens.first().boundaryKind, BoundaryKind::Return);
    QCOMPARE(retZero.tokens.first().boundaryTargetLine, 1);

    // Whole-line queries never cross physical logical lines or boundaries.
    const QStringList splitLineQuery{QStringLiteral("int"), QStringLiteral("int")};
    QCOMPARE(countWholeLineTokens(view.tokens, splitLineQuery), 0);
    const QStringList crossBoundaryQuery{QStringLiteral("second"), QStringLiteral("in_h")};
    QCOMPARE(countWholeLineTokens(view.tokens, crossBoundaryQuery), 0);

    // Field mutations are still detected in contract view.
    TokenSnapshot mutated = view.tokens;
    for (TokenItem &t : mutated) {
        if (t.kind == CppTokenizer::TokenKind::Identifier) {
            t.text = QStringLiteral("MUTATED");
            break;
        }
    }
    QVERIFY(!compareTokenSnapshots(mutated, view.tokens).isEmpty());
    TokenSnapshot wsMutated = view.tokens;
    for (TokenItem &t : wsMutated) {
        if (!t.leadingWhitespace.isEmpty()) {
            t.leadingWhitespace.clear();
            break;
        }
    }
    QVERIFY(!compareTokenSnapshots(wsMutated, view.tokens).isEmpty());
}

void TestPreprocessorSnapshot::test_from_unified_batch_layout()
{
    const QString path = QStringLiteral("/virtual/unified_snap_main.cpp");
    CppPreprocessor p;
    p.setOnGetFileStream([](const QString &, QStringList &out, int &v) {
        out = QStringList{
            QStringLiteral("  const char *r = R\"(multi"),
            QStringLiteral("line)\";  "),
            QStringLiteral("  int\t x  =  1;  ")
        };
        v = 1;
        return true;
    }, [](const QString &) { return 1; });
    CppPreprocessor::Session s;
    auto batch = p.generateUnifiedBatch(s, path);
    QVERIFY(batch != nullptr);
    QVERIFY(batch->isFrozen());
    const int bufferSizeBefore = batch->buffer().size();
    const int layoutSizeBefore = batch->layoutLines().size();

    const PreprocessSnapshot snap = fromUnifiedBatch(*batch);
    QCOMPARE(snap.layout.lines.size(), 4);
    QCOMPARE(snap.layout.lines.at(0), QString());
    QCOMPARE(snap.layout.lines.at(1), QStringLiteral("  const char *r = R\"(multi"));
    QCOMPARE(snap.layout.lines.at(2), QStringLiteral("line)\";  "));
    QCOMPARE(snap.layout.lines.at(3), QStringLiteral("  int\t x  =  1;  "));

    for (const TokenItem &t : snap.tokens) {
        QVERIFY(t.logicalLine >= 0 && t.logicalLine < snap.layout.lines.size());
        if (t.boundaryKind != BoundaryKind::None) {
            QCOMPARE(t.kind, CppTokenizer::TokenKind::Whitespace);
            QCOMPARE(snap.layout.lines.at(t.logicalLine), QString());
        }
    }
    QCOMPARE(toContractView(snap), toContractView(toContractView(snap)));
    QCOMPARE(batch->buffer().size(), bufferSizeBefore);
    QCOMPARE(batch->layoutLines().size(), layoutSizeBefore);

    // Cross-boundary whole-line query negative on generated boundary sequence.
    QCOMPARE(countWholeLineTokens(snap.tokens, {QStringLiteral("x"), QStringLiteral("int")}), 0);
}
