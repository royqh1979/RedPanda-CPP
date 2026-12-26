#include "test_preprocessor_snapshot.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

#include "preprocessor_snapshot.h"
#include "src/parser/cpppreprocessor.h"
#include "src/parser/sourcetokencursor.h"
#include "src/parser/preprocessedtoken.h"

using namespace PreprocessorTest;

namespace {

TokenItem makeItem(CppTokenizer::TokenKind kind, const QString &text,
                   const QString &fileName, int line, int ch, int logicalLine,
                   int matchingBracketIndex, bool atBol, const QString &ws)
{
    TokenItem item;
    item.kind = kind;
    item.text = text;
    item.fileName = fileName;
    item.line = line;
    item.ch = ch;
    Q_UNUSED(logicalLine);
    item.matchingBracketIndex = matchingBracketIndex;
    item.atBol = atBol;
    item.leadingWhitespace = ws;
    resetBoundaryFields(item);
    return item;
}

void pairTokens(QVector<PreprocessedToken> &tokens)
{
    QVector<int> braces, brackets, parens;
    for (int i = 0; i < tokens.size(); ++i) {
        if (tokens[i].kind != CppTokenizer::TokenKind::Operator)
            continue;
        const QStringView t = tokens[i].text;
        QVector<int> *stack = nullptr;
        bool close = false;
        if (t == QLatin1String("{")) { stack = &braces; }
        else if (t == QLatin1String("}")) { stack = &braces; close = true; }
        else if (t == QLatin1String("[")) { stack = &brackets; }
        else if (t == QLatin1String("]")) { stack = &brackets; close = true; }
        else if (t == QLatin1String("(")) { stack = &parens; }
        else if (t == QLatin1String(")")) { stack = &parens; close = true; }
        if (!stack)
            continue;
        if (!close) {
            stack->append(i);
        } else if (!stack->isEmpty()) {
            const int open = stack->takeLast();
            tokens[open].matchingBracketIndex = i;
            tokens[i].matchingBracketIndex = open;
        }
    }
    for (int idx : braces) tokens[idx].matchingBracketIndex = tokens.size();
    for (int idx : brackets) tokens[idx].matchingBracketIndex = tokens.size();
    for (int idx : parens) tokens[idx].matchingBracketIndex = tokens.size();
}

} // namespace

PreprocessSnapshot TestPreprocessorSnapshot::snapshotFromSourceLines(
        const QStringList &lines)
{
    TokenTextArena pool;
    SourceTokenCursor cursor(pool, lines, QString());
    QVector<PreprocessedToken> tokens;
    while (const PreprocessedToken *t = cursor.nextToken())
        tokens.append(*t);
    pairTokens(tokens);
    return snapshotFromTokens(tokens);
}

PreprocessSnapshot TestPreprocessorSnapshot::snapshotFromVirtualFiles(
        const QHash<QString, QStringList> &files, const QString &root)
{
    QTemporaryDir dir;
    mLastRootPath.clear();
    if (!dir.isValid())
        return {};
    for (auto it = files.constBegin(); it != files.constEnd(); ++it) {
        const QString full = QDir(dir.path()).absoluteFilePath(it.key());
        QDir().mkpath(QFileInfo(full).absolutePath());
        QFile f(full);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return {};
        f.write(it.value().join(QLatin1Char('\n')).toUtf8());
        f.close();
    }
    CppPreprocessor p;
    p.addIncludePath(dir.path());
    CppPreprocessor::Session s;
    const QString rootPath = QDir(dir.path()).absoluteFilePath(root);
    const bool ok = p.preprocess(s, rootPath);
    if (ok)
        mLastRootPath = rootPath;
    return ok ? snapshotFromTokens(s.tokens) : PreprocessSnapshot();
}

void TestPreprocessorSnapshot::test_simple_code_handwritten()
{
    const TokenSnapshot expected{
        makeItem(CppTokenizer::TokenKind::Identifier, "int", "", 0, 0, 0, -1, true, ""),
        makeItem(CppTokenizer::TokenKind::Identifier, "value", "", 0, 4, 0, -1, false, " "),
        makeItem(CppTokenizer::TokenKind::Operator, "=", "", 0, 10, 0, -1, false, " "),
        makeItem(CppTokenizer::TokenKind::IntegerLiteral, "1", "", 0, 12, 0, -1, false, " "),
        makeItem(CppTokenizer::TokenKind::Operator, ";", "", 0, 13, 0, -1, false, ""),
    };
    const PreprocessSnapshot snap = snapshotFromSourceLines({"int value = 1;"});
    const QString diff = compareTokenSnapshots(snap.tokens, expected);
    QVERIFY2(diff.isEmpty(), qPrintable(diff));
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
    const PreprocessSnapshot snap = snapshotFromSourceLines({" \tint  a;", "  int b;"});
    const QString diff = compareTokenSnapshots(snap.tokens, expected);
    QVERIFY2(diff.isEmpty(), qPrintable(diff));
}

void TestPreprocessorSnapshot::test_boundaries_and_positions()
{
    const QHash<QString, QStringList> files{
        {"main.cpp", {"int root;", "#include \"a.h\"", "int after;"}},
        {"a.h", {"int included;"}}
    };
    const PreprocessSnapshot snap = snapshotFromVirtualFiles(files, "main.cpp");
    const TokenSnapshot &tokens = snap.tokens;
    QVERIFY(tokens.size() >= 10);
    QCOMPARE(tokens.at(0).kind, CppTokenizer::TokenKind::FileBoundary);
    QCOMPARE(tokens.at(0).boundaryKind, BoundaryKind::Enter);
    QCOMPARE(tokens.at(0).boundaryTargetLine, 0);
    QCOMPARE(tokens.at(0).text, QStringLiteral(" "));

    QList<int> boundaries;
    for (int i = 0; i < tokens.size(); ++i) {
        if (tokens.at(i).kind == CppTokenizer::TokenKind::FileBoundary)
            boundaries.append(i);
    }
    QCOMPARE(boundaries.size(), 3);
    const TokenItem &childEnter = tokens.at(boundaries.at(1));
    QCOMPARE(childEnter.fileName, QDir(QFileInfo(mLastRootPath).absolutePath()).absoluteFilePath("a.h"));
    QCOMPARE(childEnter.boundaryKind, BoundaryKind::Enter);
    QCOMPARE(childEnter.boundaryTargetLine, 0);
    const TokenItem &rootReturn = tokens.at(boundaries.at(2));
    QCOMPARE(rootReturn.fileName, mLastRootPath);
    QCOMPARE(rootReturn.boundaryKind, BoundaryKind::Return);
    QCOMPARE(tokens.at(boundaries.at(0) + 1).fileName, mLastRootPath);
    QCOMPARE(tokens.at(boundaries.at(0) + 1).line, 0);
}

void TestPreprocessorSnapshot::test_match_indices_and_unmatched()
{
    {
        const PreprocessSnapshot snap = snapshotFromSourceLines({"{ }"});
        QCOMPARE(snap.tokens.size(), 2);
        QCOMPARE(snap.tokens.at(0).matchingBracketIndex, 1);
        QCOMPARE(snap.tokens.at(1).matchingBracketIndex, 0);
    }
    {
        const PreprocessSnapshot snap = snapshotFromSourceLines({"(1"});
        QCOMPARE(snap.tokens.size(), 2);
        QCOMPARE(snap.tokens.at(0).matchingBracketIndex, 2);
        QCOMPARE(snap.tokens.at(1).matchingBracketIndex, -1);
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
    const QString line = "\"a\\\"b\"s u'c' u8R\"tag(raw\\n)tag\"x <=> >>= ...";
    const PreprocessSnapshot actual = snapshotFromSourceLines({line});
    QCOMPARE(actual.tokens.size(), expected.size());
    for (int i = 0; i < expected.size(); ++i) {
        QCOMPARE(actual.tokens.at(i).kind, expected.at(i).kind);
        QCOMPARE(actual.tokens.at(i).text, expected.at(i).text);
    }

    const PreprocessSnapshot multi = snapshotFromSourceLines({"u8R\"tag(raw", ")tag\"x <=> >>= ..."});
    const QString diff = compareTokenSnapshots(multi.tokens, {
        makeItem(CppTokenizer::TokenKind::StringLiteral, "u8R\"tag(raw\n)tag\"x", "", 0, 0, 0, -1, true, ""),
        makeItem(CppTokenizer::TokenKind::Operator, "<=>", "", 1, 7, 1, -1, true, " "),
        makeItem(CppTokenizer::TokenKind::Operator, ">>=", "", 1, 11, 1, -1, false, " "),
        makeItem(CppTokenizer::TokenKind::Operator, "...", "", 1, 15, 1, -1, false, " "),
    });
    QVERIFY2(diff.isEmpty(), qPrintable(diff));

    const PreprocessSnapshot numsSnap = snapshotFromSourceLines({"0x1f 1'000 .5 1e+2 0x1p-2 42_km"});
    const TokenSnapshot &nums = numsSnap.tokens;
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
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = QDir(dir.path()).absoluteFilePath(QStringLiteral("ext.cpp"));
    {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write(lines.join(QLatin1Char('\n')).toUtf8());
    }
    CppPreprocessor pp;
    CppPreprocessor::Session s;
    QVERIFY(pp.preprocess(s, path));
    QVector<PreprocessedToken> codeTokens;
    for (const PreprocessedToken &t : s.tokens) {
        if (t.kind != CppTokenizer::TokenKind::FileBoundary
                && t.kind != CppTokenizer::TokenKind::Preprocessor)
            codeTokens.append(t);
    }
    pairTokens(codeTokens);
    const TokenSnapshot actual = snapshotFromTokens(codeTokens).tokens;
    QCOMPARE(codeTokenTexts(actual), QStringList({
        "int", "value", ";", "inline", "int", "f", "(", ")", ";",
        "int", "a", ";", "typedef", "int", "T", ";", "int", "p", ";"
    }));
    QCOMPARE(actual.at(0).text, QStringLiteral("int"));
    QCOMPARE(actual.at(0).line, 0);
    QCOMPARE(actual.at(0).ch, 17);
}

void TestPreprocessorSnapshot::test_preprocessor_tokens()
{
    const PreprocessSnapshot snap = snapshotFromVirtualFiles(
                {{"/virtual/main.cpp", {"#define X 1", "#define A 1\\", "2", "int v = X;"}}},
                "/virtual/main.cpp");
    QList<int> ppIndices;
    for (int i = 0; i < snap.tokens.size(); ++i) {
        if (snap.tokens.at(i).kind == CppTokenizer::TokenKind::Preprocessor)
            ppIndices.append(i);
    }
    QCOMPARE(ppIndices.size(), 2);
    QCOMPARE(snap.tokens.at(ppIndices.at(0)).text, QStringLiteral("#define X 1"));
    QVERIFY(snap.tokens.at(ppIndices.at(1)).text.startsWith(QStringLiteral("#define A")));
    QCOMPARE(codeTokenTexts(snap.tokens), QStringList({"int", "v", "=", "1", ";"}));
}

void TestPreprocessorSnapshot::test_sequence_queries()
{
    const TokenSnapshot snap = snapshotFromSourceLines({
        "int a;", "int b;", "myint a; int a;"
    }).tokens;
    QCOMPARE(countWholeLineTokens(snap, {"int", "a", ";"}), 1);
    QCOMPARE(countWholeLineTokens(snap, {"int", "a"}), 0);
    QVERIFY(hasWholeLineTokens(snap, {"int", "b", ";"}));
    QVERIFY(!hasWholeLineTokens(snap, {"myint", "b"}));
    QCOMPARE(countWholeLineTokens(snap, {}), 0);

    const TokenSnapshot crossLine = snapshotFromSourceLines({"int", "a", ";"}).tokens;
    QCOMPARE(countWholeLineTokens(crossLine, {"int", "a", ";"}), 0);
    QCOMPARE(codeTokenTexts(crossLine), QStringList({"int", "a", ";"}));

    const TokenSnapshot crossDirective = snapshotFromVirtualFiles(
                {{"q.cpp", {"int", "#define A 1", "int b;"}}}, "q.cpp").tokens;
    QCOMPARE(countWholeLineTokens(crossDirective, {"int", "a", ";"}), 0);
}

void TestPreprocessorSnapshot::test_snapshot_matches_reference_tokens()
{
    const QList<QStringList> cases{
        {"const char* s = R\"(a // not a comment)\";", "auto x = std::vector<std::vector<int>>();"},
        {"template <typename T> struct S;", "template <typename T> struct S<T*> { void f() {} };"}
    };
    for (const QStringList &lines : cases) {
        const TokenSnapshot actual = toContractView(snapshotFromSourceLines(lines).tokens);
        const TokenSnapshot ref = toContractView(referenceTokenize(lines));
        const QString diff = compareTokenSnapshots(actual, ref);
        QVERIFY2(diff.isEmpty(), qPrintable(diff));
    }
    QCOMPARE(codeTokenTexts(snapshotFromSourceLines({"/* none */", "    ", "\tint\tx;", ""}).tokens),
             QStringList({"int", "x", ";"}));
}

void TestPreprocessorSnapshot::test_compare_detects_mutations()
{
    const PreprocessSnapshot snap = snapshotFromVirtualFiles(
                {{"/virtual/main.cpp", {"int x = {1, 2};"}}}, "/virtual/main.cpp");
    const TokenSnapshot base = snap.tokens;
    QVERIFY(base.size() > 8);
    QCOMPARE(base.at(0).kind, CppTokenizer::TokenKind::FileBoundary);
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
    expectTokenMismatch(1, [](TokenItem &t) { t.atBol = !t.atBol; });
    expectTokenMismatch(1, [](TokenItem &t) { t.leadingWhitespace += QLatin1Char(' '); });
    expectTokenMismatch(0, [](TokenItem &t) { t.boundaryKind = BoundaryKind::Return; });
    expectTokenMismatch(0, [](TokenItem &t) { t.boundaryTargetLine += 1; });

    int pairIndex = -1;
    for (int i = 0; i < base.size(); ++i) {
        if (base.at(i).matchingBracketIndex >= 0) {
            pairIndex = i;
            break;
        }
    }
    QVERIFY(pairIndex >= 0);
    expectTokenMismatch(pairIndex, [](TokenItem &t) { t.matchingBracketIndex = -1; });

    TokenSnapshot fewer = base;
    fewer.removeLast();
    QVERIFY(compareTokenSnapshots(fewer, base).contains(QStringLiteral("token count mismatch")));
    TokenSnapshot more = base;
    more.append(base.first());
    QVERIFY(compareTokenSnapshots(more, base).contains(QStringLiteral("token count mismatch")));
}

void TestPreprocessorSnapshot::test_snapshot_contract_view()
{
    const PreprocessSnapshot raw = snapshotFromVirtualFiles({
        {"root.cpp", {"  int\tx  ", "#include \"h.h\"", "int after;"}},
        {"h.h", {"int in_h;"}}
    }, "root.cpp");
    const PreprocessSnapshot view = toContractView(raw);
    QCOMPARE(toContractView(view), view);

    QVERIFY(view.tokens.size() >= 2);
    const TokenItem &enterBoundary = view.tokens.first();
    QCOMPARE(enterBoundary.kind, CppTokenizer::TokenKind::FileBoundary);
    QCOMPARE(enterBoundary.text, QStringLiteral(" "));
    QCOMPARE(enterBoundary.boundaryKind, BoundaryKind::Enter);
    QCOMPARE(enterBoundary.boundaryTargetLine, 0);

    bool sawReturn = false;
    int boundaryCount = 0;
    for (int i = 0; i < view.tokens.size(); ++i) {
        const TokenItem &t = view.tokens.at(i);
        if (t.boundaryKind != BoundaryKind::None) {
            ++boundaryCount;
            QCOMPARE(t.kind, CppTokenizer::TokenKind::FileBoundary);
            QCOMPARE(t.text, QStringLiteral(" "));
            if (t.boundaryKind == BoundaryKind::Return)
                sawReturn = true;
        }
    }
    QVERIFY(sawReturn);
    QCOMPARE(boundaryCount, 3);
    QCOMPARE(view.tokens.at(1).text, QStringLiteral("int"));
    QCOMPARE(raw.tokens.at(1).leadingWhitespace, QStringLiteral("  "));
    QVERIFY(view.tokens.at(1).leadingWhitespace.isEmpty());

    QCOMPARE(countWholeLineTokens(raw.tokens, {QStringLiteral("in_h"), QStringLiteral("after")}), 0);
    QCOMPARE(countWholeLineTokens(raw.tokens, {QStringLiteral("int"), QStringLiteral("after")}), 0);

    TokenSnapshot mutated = view.tokens;
    for (TokenItem &t : mutated) {
        if (t.kind == CppTokenizer::TokenKind::Identifier) {
            t.text = QStringLiteral("MUTATED");
            break;
        }
    }
    QVERIFY(!compareTokenSnapshots(mutated, view.tokens).isEmpty());
}

void TestPreprocessorSnapshot::test_snapshot_from_tokens_layout()
{
    const QString path = QStringLiteral("/virtual/token_snap_main.cpp");
    CppPreprocessor p;
    p.setOnGetFileStream([](const QString &, QStringList &out, int &v) {
        out = QStringList{
            QStringLiteral("  const char *r = R\"(multi"),
            QStringLiteral("line)\";  "),
            QStringLiteral("  int	 x  =  1;  ")
        };
        v = 1;
        return true;
    }, [](const QString &) { return 1; });
    CppPreprocessor::Session s;
    const bool batch_ok = p.preprocess(s, path);
    QVERIFY(batch_ok);
    const int bufferSizeBefore = s.tokens.size();

    const PreprocessSnapshot snap = snapshotFromTokens(s.tokens);
    QCOMPARE(snap.tokens.size(), bufferSizeBefore);

    bool foundMultiLineRaw = false;
    bool foundXOnLine2 = false;
    int boundaryCount = 0;
    for (const TokenItem &t : snap.tokens) {
        if (t.kind == CppTokenizer::TokenKind::FileBoundary) {
            ++boundaryCount;
            QCOMPARE(t.text, QStringLiteral(" "));
        }
        if (t.text == QStringLiteral("R\"(multi\nline)\"")) {
            foundMultiLineRaw = true;
            QCOMPARE(t.kind, CppTokenizer::TokenKind::StringLiteral);
            QCOMPARE(t.fileName, path);
            QCOMPARE(t.line, 0);
            QCOMPARE(t.ch, 18);
        }
        if (t.text == QStringLiteral("x")) {
            QCOMPARE(t.line, 2);
            foundXOnLine2 = true;
        }
    }
    QVERIFY(foundMultiLineRaw);
    QVERIFY(foundXOnLine2);
    QCOMPARE(boundaryCount, 1);
    QCOMPARE(toContractView(snap), toContractView(toContractView(snap)));
    QCOMPARE(s.tokens.size(), bufferSizeBefore);
    QCOMPARE(countWholeLineTokens(snap.tokens, {QStringLiteral("x"), QStringLiteral("int")}), 0);
}
