#include "test_tokenmodel.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QTemporaryDir>
#include <QTest>

#include "preprocessor_snapshot.h"
#include "src/parser/cpppreprocessor.h"
#include "src/parser/preprocessedtoken.h"
#include "src/parser/sourcetokencursor.h"
#include "src/parser/tokentextarena.h"

namespace {

using Kind = CppTokenizer::TokenKind;

bool writeFile(const QString &path, const QString &content)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write(content.toUtf8());
    return true;
}

PreprocessedToken makeToken(Kind kind, QStringView text, QStringView ws,
                       const QString &fileName, int line, int ch)
{
    PreprocessedToken token;
    token.kind = kind;
    token.text = text;
    token.fileName = fileName;
    token.position = SourcePosition{line, ch};
    token.leadingSpace = ws;
    token.atBol = true;
    return token;
}

QVector<int> indicesOfText(const QVector<PreprocessedToken> &tokens, QLatin1String text)
{
    QVector<int> result;
    for (int i = 0; i < tokens.size(); ++i) {
        if (tokens.at(i).kind != Kind::FileBoundary && tokens.at(i).text == text)
            result.append(i);
    }
    return result;
}

} // namespace

void TestTokenModel::test_snapshot_kind_diff_and_code_filter()
{
    PreprocessorTest::TokenItem boundary;
    boundary.kind = Kind::FileBoundary;
    boundary.text = QStringLiteral(" ");
    PreprocessorTest::TokenItem identifier;
    identifier.kind = Kind::Identifier;
    identifier.text = QStringLiteral("int");

    const PreprocessorTest::TokenSnapshot tokens{boundary, identifier};
    QCOMPARE(PreprocessorTest::codeTokenTexts(tokens), QStringList({"int"}));

    PreprocessorTest::TokenSnapshot other = tokens;
    other[0].kind = Kind::Preprocessor;
    const QString diff = PreprocessorTest::compareTokenSnapshots(tokens, other);
    QVERIFY(!diff.isEmpty());
    QVERIFY2(diff.contains(QStringLiteral("FileBoundary")), qPrintable(diff));
}

void TestTokenModel::test_source_text_ownership()
{
    CppPreprocessor p;
    CppPreprocessor::Session session;
    QStringList sourceLines{QStringLiteral("int value;")};
    p.setOnGetFileStream([&sourceLines](const QString &, QStringList &out, int &v) {
        out = sourceLines;
        v = 1;
        return true;
    }, [](const QString &) { return 1; });
    QVERIFY(p.preprocess(session, QStringLiteral("/virtual/a.cpp")));

    sourceLines[0] = QStringLiteral("xxxxxxxx");
    sourceLines.append(QStringLiteral("more lines"));

    QStringList texts;
    for (const PreprocessedToken &t : session.tokens) {
        if (t.kind != Kind::FileBoundary && t.kind != Kind::Preprocessor)
            texts.append(t.text.toString());
    }
    QCOMPARE(texts, QStringList({"int", "value", ";"}));
    const QVector<int> valueIdx = indicesOfText(session.tokens, QLatin1String("value"));
    QCOMPARE(valueIdx.size(), 1);
    QCOMPARE(session.tokens.at(valueIdx.at(0)).position.line, 0);
    QCOMPARE(session.tokens.at(valueIdx.at(0)).position.column, 4);
    QCOMPARE(session.tokens.at(valueIdx.at(0)).leadingSpace, QStringLiteral(" "));
}

void TestTokenModel::test_token_list_and_file_end()
{
    const QString fileName = QStringLiteral("/virtual/a.cpp");
    const QString t0 = QStringLiteral("int");
    const QString t1 = QStringLiteral("value");
    const QString t2 = QStringLiteral(";");
    QVector<PreprocessedToken> tokens;
    tokens.append(makeToken(Kind::Identifier, t0, QStringView(), fileName, 0, 0));
    tokens.append(makeToken(Kind::Identifier, t1, QStringLiteral(" "), fileName, 0, 4));
    tokens.append(makeToken(Kind::Operator, t2, QStringLiteral(" "), fileName, 0, 10));

    TokenCursor cursor(tokens);
    QVERIFY(!cursor.atEnd());
    QCOMPARE(cursor.peek(0).text, QStringLiteral("int"));
    QCOMPARE(cursor.peek().text, QStringLiteral("value"));
    QCOMPARE(cursor.peek(100).kind, Kind::FileEnd);
    QCOMPARE(cursor.peek(-5).kind, Kind::FileEnd);

    const TokenCursor::Checkpoint start = cursor.checkpoint();
    cursor.advance();
    QCOMPARE(cursor.index(), 1);
    cursor.advance();
    cursor.advance();
    QVERIFY(cursor.atEnd());
    QCOMPARE(cursor.current().kind, Kind::FileEnd);
    QCOMPARE(cursor.peek().kind, Kind::FileEnd);
    QVERIFY(cursor.currentText().isEmpty());
    cursor.advance();
    QCOMPARE(cursor.index(), 3);

    cursor.restore(start);
    QCOMPARE(cursor.index(), 0);
    QCOMPARE(cursor.gtHalfConsumed(), 0);
    QCOMPARE(tokens.size(), 3);
    cursor.restore(TokenCursor::Checkpoint{-1, 0});
    QCOMPARE(cursor.current().kind, Kind::FileEnd);
    QVERIFY(cursor.currentText().isEmpty());
}

void TestTokenModel::test_cursor_consume_and_checkpoint()
{
    const QString fileName = QStringLiteral("/virtual/a.cpp");
    const QString s0 = QStringLiteral("value");
    const QString s1 = QStringLiteral("+");
    const QString s2 = QStringLiteral("1");
    QVector<PreprocessedToken> tokens;
    tokens.append(makeToken(Kind::Identifier, s0, QStringView(), fileName, 0, 0));
    tokens.append(makeToken(Kind::Operator, s1, QStringLiteral(" "), fileName, 0, 6));
    tokens.append(makeToken(Kind::IntegerLiteral, s2, QStringLiteral(" "), fileName, 0, 8));

    TokenCursor cursor(tokens);
    QVERIFY(cursor.consume("value"));
    QCOMPARE(cursor.currentText(), QStringLiteral("+"));
    const TokenCursor::Checkpoint plusCp = cursor.checkpoint();
    cursor.advance();
    QCOMPARE(cursor.index(), 2);
    cursor.restore(plusCp);
    QCOMPARE(cursor.currentText(), QStringLiteral("+"));

    QVERIFY(!cursor.consume("wrong"));
    QCOMPARE(cursor.index(), 1);
    QCOMPARE(cursor.gtHalfConsumed(), 0);
    QVERIFY(cursor.consume(QStringView(QStringLiteral("+"))));
    QCOMPARE(cursor.index(), 2);
    QVERIFY(cursor.consume("1"));
    QVERIFY(cursor.atEnd());
    QVERIFY(!cursor.consume("1"));
}

void TestTokenModel::test_greater_split_checkpoint_and_range()
{
    const QString fileName = QStringLiteral("/virtual/a.cpp");
    const QStringList words{QStringLiteral("vector"), QStringLiteral("<"), QStringLiteral("vector"),
                            QStringLiteral("<"), QStringLiteral("int"), QStringLiteral(">>"),
                            QStringLiteral("x"), QStringLiteral(";")};
    QVector<PreprocessedToken> tokens;
    int ch = 0;
    for (const QString &w : words) {
        const Kind kind = (w == QLatin1String("<") || w == QLatin1String(">>")
                           || w == QLatin1String(";")) ? Kind::Operator : Kind::Identifier;
        tokens.append(makeToken(kind, w, QStringView(), fileName, 0, ch));
        ch += w.size();
    }

    const int gtIndex = 5;
    const int xIndex = 6;
    TokenCursor cursor(tokens);
    cursor.restore(TokenCursor::Checkpoint{gtIndex, 0});
    const TokenCursor::Checkpoint initial = cursor.checkpoint();
    QVERIFY(cursor.consumeGreater());
    QCOMPARE(cursor.index(), gtIndex);
    QCOMPARE(cursor.gtHalfConsumed(), 1);
    QCOMPARE(cursor.currentText(), QStringLiteral(">"));
    QCOMPARE(cursor.current().text, QStringLiteral(">>"));
    cursor.restore(initial);
    QCOMPARE(cursor.gtHalfConsumed(), 0);
    QCOMPARE(cursor.currentText(), QStringLiteral(">>"));

    cursor.restore(initial);
    QVERIFY(cursor.consume(">"));
    QCOMPARE(cursor.index(), gtIndex);
    QCOMPARE(cursor.gtHalfConsumed(), 1);
    QCOMPARE(cursor.currentText(), QStringLiteral(">"));
    QVERIFY(cursor.consume(">"));
    QCOMPARE(cursor.index(), xIndex);
    QCOMPARE(cursor.gtHalfConsumed(), 0);
    QCOMPARE(cursor.currentText(), QStringLiteral("x"));

    TokenCheckpointRange range;
    range.start = TokenCheckpoint{gtIndex, 1};
    range.end = TokenCheckpoint{xIndex, 0};
    QVERIFY(range.isValid());
    QVERIFY(!(TokenCheckpointRange{TokenCheckpoint{-1, 0}, TokenCheckpoint{1, 0}}).isValid());
    QVERIFY(!(TokenCheckpointRange{TokenCheckpoint{3, 0}, TokenCheckpoint{2, 0}}).isValid());
    QVERIFY(!(TokenCheckpointRange{TokenCheckpoint{1, 2}, TokenCheckpoint{2, 0}}).isValid());
    QVERIFY(!(TokenCheckpointRange{TokenCheckpoint{2, 1}, TokenCheckpoint{2, 0}}).isValid());
}

void TestTokenModel::test_balanced_and_mismatched_pairs()
{
    const QString path = QStringLiteral("/virtual/balanced.cpp");
    CppPreprocessor p;
    CppPreprocessor::Session session;
    p.setOnGetFileStream([](const QString &, QStringList &out, int &v) {
        out = QStringList{QStringLiteral("int main() { auto x = (values[0]); }")};
        v = 1;
        return true;
    }, [](const QString &) { return 1; });
    QVERIFY(p.preprocess(session, path));

    const int openBrace = indicesOfText(session.tokens, QLatin1String("{")).constFirst();
    const int closeBrace = indicesOfText(session.tokens, QLatin1String("}")).constFirst();
    const int openParen = indicesOfText(session.tokens, QLatin1String("(")).constFirst();
    const int closeParen = indicesOfText(session.tokens, QLatin1String(")")).constFirst();
    const int openBrack = indicesOfText(session.tokens, QLatin1String("[")).constFirst();
    const int closeBrack = indicesOfText(session.tokens, QLatin1String("]")).constFirst();
    QCOMPARE(session.tokens.at(openBrace).matchingBracketIndex, closeBrace);
    QCOMPARE(session.tokens.at(closeBrace).matchingBracketIndex, openBrace);
    QCOMPARE(session.tokens.at(openParen).matchingBracketIndex, closeParen);
    QCOMPARE(session.tokens.at(closeParen).matchingBracketIndex, openParen);
    QCOMPARE(session.tokens.at(openBrack).matchingBracketIndex, closeBrack);
    QCOMPARE(session.tokens.at(closeBrack).matchingBracketIndex, openBrack);

    TokenCursor cursor(session.tokens);
    cursor.restore(TokenCursor::Checkpoint{openBrace, 0});
    QCOMPARE(cursor.matchScope(), TokenCursor::MatchScope::SameFile);
    QCOMPARE(cursor.skipToMatch(), TokenCursor::MatchScope::SameFile);
    QCOMPARE(cursor.index(), closeBrace);

    CppPreprocessor p2;
    CppPreprocessor::Session mismatchedSession;
    p2.setOnGetFileStream([](const QString &, QStringList &out, int &v) {
        out = QStringList{QStringLiteral("{ ) ] }")};
        v = 1;
        return true;
    }, [](const QString &) { return 1; });
    QVERIFY(p2.preprocess(mismatchedSession, path));
    const QVector<int> braces = indicesOfText(mismatchedSession.tokens, QLatin1String("{"));
    const QVector<int> closesBrace = indicesOfText(mismatchedSession.tokens, QLatin1String("}"));
    const QVector<int> closesParen = indicesOfText(mismatchedSession.tokens, QLatin1String(")"));
    const QVector<int> closesBrack = indicesOfText(mismatchedSession.tokens, QLatin1String("]"));
    QCOMPARE(mismatchedSession.tokens.at(braces.constFirst()).matchingBracketIndex, closesBrace.constFirst());
    QCOMPARE(mismatchedSession.tokens.at(closesParen.constFirst()).matchingBracketIndex, -1);
    QCOMPARE(mismatchedSession.tokens.at(closesBrack.constFirst()).matchingBracketIndex, -1);
}

void TestTokenModel::test_unmatched_pairs_use_file_end()
{
    const QString path = QStringLiteral("/virtual/unmatched.cpp");
    CppPreprocessor p;
    CppPreprocessor::Session session;
    p.setOnGetFileStream([](const QString &, QStringList &out, int &v) {
        out = QStringList{QStringLiteral("if (x {")};
        v = 1;
        return true;
    }, [](const QString &) { return 1; });
    QVERIFY(p.preprocess(session, path));
    const int parenIndex = indicesOfText(session.tokens, QLatin1String("(")).constFirst();
    const int braceIndex = indicesOfText(session.tokens, QLatin1String("{")).constFirst();
    const int idIndex = indicesOfText(session.tokens, QLatin1String("if")).constFirst();

    QCOMPARE(session.tokens.at(parenIndex).matchingBracketIndex, session.tokens.size());
    QCOMPARE(session.tokens.at(braceIndex).matchingBracketIndex, session.tokens.size());

    TokenCursor cursor(session.tokens);
    cursor.restore(TokenCursor::Checkpoint{braceIndex, 0});
    QCOMPARE(cursor.matchScope(), TokenCursor::MatchScope::FileEnd);
    QCOMPARE(cursor.skipToMatch(), TokenCursor::MatchScope::FileEnd);
    QCOMPARE(cursor.index(), session.tokens.size());
    QVERIFY(cursor.atEnd());

    cursor.restore(TokenCursor::Checkpoint{parenIndex, 0});
    QCOMPARE(cursor.skipToMatch(), TokenCursor::MatchScope::FileEnd);
    QCOMPARE(cursor.index(), session.tokens.size());

    cursor.restore(TokenCursor::Checkpoint{idIndex, 0});
    QCOMPARE(cursor.matchScope(), TokenCursor::MatchScope::Unmatched);
    QCOMPARE(cursor.skipToMatch(), TokenCursor::MatchScope::Unmatched);
    QCOMPARE(cursor.index(), idIndex);

    const QString fn = QStringLiteral("/virtual/nb.cpp");
    const QString braceText = QStringLiteral("{");
    const QString aText = QStringLiteral("a");
    QVector<PreprocessedToken> noBoundaryTokens;
    noBoundaryTokens.append(makeToken(Kind::Operator, braceText, QStringView(), fn, 0, 0));
    noBoundaryTokens.append(makeToken(Kind::Identifier, aText, QStringLiteral(" "), fn, 0, 2));
    TokenCursor noBoundaryCursor(noBoundaryTokens);
    noBoundaryCursor.advanceToFileEnd();
    QCOMPARE(noBoundaryCursor.index(), noBoundaryTokens.size());
}

void TestTokenModel::test_boundary_pairing_and_cursor_stop()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString mainPath = tmp.filePath(QStringLiteral("main.cpp"));
    const QString childPath = tmp.filePath(QStringLiteral("a.h"));
    QVERIFY(writeFile(childPath, QStringLiteral("{\n")));

    {
        QVERIFY(writeFile(mainPath, QStringLiteral("#include \"a.h\"\n}\n")));
        CppPreprocessor p;
        p.addProjectFile(mainPath);
        CppPreprocessor::Session session;
        QVERIFY(p.preprocess(session, mainPath));

        const QVector<int> opens = indicesOfText(session.tokens, QLatin1String("{"));
        const QVector<int> closes = indicesOfText(session.tokens, QLatin1String("}"));
        QCOMPARE(opens.size(), 1);
        QCOMPARE(closes.size(), 1);
        const int openIdx = opens.constFirst();
        const int closeIdx = closes.constFirst();
        QVERIFY(closeIdx > openIdx);
        QCOMPARE(session.tokens.at(openIdx).matchingBracketIndex, closeIdx);
        QCOMPARE(session.tokens.at(closeIdx).matchingBracketIndex, openIdx);

        TokenCursor cursor(session.tokens);
        cursor.restore(TokenCursor::Checkpoint{openIdx, 0});
        QCOMPARE(cursor.matchScope(), TokenCursor::MatchScope::CrossFile);
        QCOMPARE(cursor.skipToMatch(), TokenCursor::MatchScope::CrossFile);
        QVERIFY(cursor.isFileBoundaryToken());

        cursor.restore(TokenCursor::Checkpoint{openIdx, 0});
        cursor.advanceToFileEnd();
        QVERIFY(cursor.isFileBoundaryToken());
    }

    {
        QVERIFY(writeFile(mainPath, QStringLiteral("#include \"a.h\"\n")));
        CppPreprocessor p;
        p.addProjectFile(mainPath);
        CppPreprocessor::Session session;
        QVERIFY(p.preprocess(session, mainPath));

        const QVector<int> opens = indicesOfText(session.tokens, QLatin1String("{"));
        QCOMPARE(opens.size(), 1);
        const int openIdx = opens.constFirst();
        const int boundaryTarget = session.tokens.at(openIdx).matchingBracketIndex;
        QVERIFY(boundaryTarget < session.tokens.size());
        QCOMPARE(session.tokens.at(boundaryTarget).kind, Kind::FileBoundary);

        TokenCursor cursor(session.tokens);
        cursor.restore(TokenCursor::Checkpoint{openIdx, 0});
        QCOMPARE(cursor.matchScope(), TokenCursor::MatchScope::FileEnd);
        QCOMPARE(cursor.skipToMatch(), TokenCursor::MatchScope::FileEnd);
        QVERIFY(cursor.isFileBoundaryToken());
    }
}

void TestTokenModel::test_boundary_metadata_and_whitespace_uniqueness()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString mainPath = tmp.filePath(QStringLiteral("main.cpp"));
    const QString childPath = tmp.filePath(QStringLiteral("a.h"));
    QVERIFY(writeFile(childPath, QStringLiteral(" \tint x;\n")));
    QVERIFY(writeFile(mainPath, QStringLiteral("#include \"a.h\"\nint y;\n")));

    CppPreprocessor p;
    p.addProjectFile(mainPath);
    CppPreprocessor::Session session;
    QVERIFY(p.preprocess(session, mainPath));

    int enterIdx = -1;
    int returnIdx = -1;
    int normalIdx = -1;
    for (int i = 0; i < session.tokens.size(); ++i) {
        const PreprocessedToken &t = session.tokens.at(i);
        if (t.kind == Kind::Identifier && t.text == QLatin1String("int") && t.fileName == childPath)
            normalIdx = i;
    }
    QVERIFY(normalIdx >= 0);
    for (int i = 0; i < session.tokens.size(); ++i) {
        const PreprocessedToken &t = session.tokens.at(i);
        if (t.kind == Kind::FileBoundary && t.fileName == childPath && t.position.line == 0)
            enterIdx = i;
        if (t.kind == Kind::FileBoundary && t.fileName == mainPath && t.position.line > 0 && i > normalIdx)
            returnIdx = i;
    }
    QVERIFY(enterIdx >= 0);
    QVERIFY(returnIdx > normalIdx);

    QCOMPARE(session.tokens.at(enterIdx).text, QStringLiteral(" "));
    QCOMPARE(session.tokens.at(enterIdx).atBol, true);
    QCOMPARE(session.tokens.at(returnIdx).kind, Kind::FileBoundary);
    QCOMPARE(session.tokens.at(returnIdx).fileName, mainPath);
    QCOMPARE(session.tokens.at(normalIdx).kind, Kind::Identifier);
    QCOMPARE(session.tokens.at(normalIdx).leadingSpace, QStringLiteral(" \t"));
    QCOMPARE(session.tokens.at(normalIdx).fileName, childPath);

    TokenCursor cursor(session.tokens);
    int boundaryCount = 0;
    for (int i = 0; i < session.tokens.size(); ++i) {
        if (session.tokens.at(i).kind == Kind::FileBoundary) {
            ++boundaryCount;
            QVERIFY(cursor.isFileBoundaryToken(i));
        } else {
            QVERIFY(!cursor.isFileBoundaryToken(i));
        }
    }
    QCOMPARE(boundaryCount, 3);
}

void TestTokenModel::test_string_view_hash_map_stable_slots()
{
    FixedQStringViewHashMap<int> map(1024);
    map.insert(QStringLiteral("alpha"), 1);
    map.insert(QStringLiteral("beta"), 2);
    const int *betaPtr = map.valuePtr(QStringView(QStringLiteral("beta")), FixedQStringViewHashMap<int>::hashKey(QStringLiteral("beta")));
    QVERIFY(betaPtr != nullptr);
    const int *alphaPtr = map.valuePtr(QStringView(QStringLiteral("alpha")), FixedQStringViewHashMap<int>::hashKey(QStringLiteral("alpha")));
    QVERIFY(alphaPtr != nullptr);
    QCOMPARE(*alphaPtr, 1);

    for (int i = 0; i < 600; ++i)
        map.insert(QStringLiteral("k%1").arg(i), i);
    QVERIFY(map.remove(QStringLiteral("beta")));
    QCOMPARE(map.value(QStringLiteral("beta"), -1), -1);

    const int *alphaPtr2 = map.valuePtr(QStringView(QStringLiteral("alpha")), FixedQStringViewHashMap<int>::hashKey(QStringLiteral("alpha")));
    QCOMPARE(alphaPtr2, alphaPtr);
    QCOMPARE(*alphaPtr, 1);

    map.insert(QStringLiteral("beta"), 42);
    QCOMPARE(map.value(QStringLiteral("beta"), -1), 42);
    QCOMPARE(map.valuePtr(QStringView(QStringLiteral("beta")), FixedQStringViewHashMap<int>::hashKey(QStringLiteral("beta"))), betaPtr);
}

void TestTokenModel::test_string_view_hash_map()
{
    FixedQStringViewHashMap<int> map(4096);
    QVERIFY(map.isEmpty());
    map.insert(QStringLiteral("alpha"), 1);
    map.insert(QStringLiteral("beta"), 2);
    QVERIFY(map.contains(QStringLiteral("alpha")));
    QVERIFY(map.contains(QStringView(QStringLiteral("beta"))));
    QCOMPARE(map.value(QStringLiteral("alpha")), 1);
    QCOMPARE(map.value(QStringView(QStringLiteral("beta")), -1), 2);
    QCOMPARE(map.value(QStringView(QStringLiteral("missing")), -1), -1);
    QVERIFY(!map.contains(QStringView(QStringLiteral("missing"))));

    map.insert(QStringLiteral("alpha"), 10);
    QCOMPARE(map.size(), 2);
    QCOMPARE(map.value(QStringView(QStringLiteral("alpha"))), 10);

    for (int i = 0; i < 500; ++i)
        map.insert(QStringLiteral("key_%1").arg(i), i * 3);
    QCOMPARE(map.size(), 502);
    for (int i = 0; i < 500; ++i) {
        const QString key = QStringLiteral("key_%1").arg(i);
        QCOMPARE(map.value(QStringView(key.data(), key.size()), -1), i * 3);
    }

    QVERIFY(map.remove(QStringLiteral("beta")));
    QVERIFY(!map.remove(QStringView(QStringLiteral("beta"))));
    QVERIFY(!map.contains(QStringView(QStringLiteral("beta"))));
    map.insert(QStringLiteral("beta"), 42);
    QCOMPARE(map.value(QStringLiteral("beta")), 42);

    for (int i = 0; i < 300; ++i)
        QVERIFY(map.remove(QStringLiteral("key_%1").arg(i)));
    for (int i = 300; i < 500; ++i) {
        const QString key = QStringLiteral("key_%1").arg(i);
        QCOMPARE(map.value(QStringView(key), -1), i * 3);
    }

    QHash<QString, int> seen;
    map.forEach([&seen](const QString &key, int value) {
        seen.insert(key, value);
    });
    QCOMPARE(seen.size(), map.size());
    QCOMPARE(seen.value(QStringLiteral("alpha")), 10);
    QCOMPARE(seen.value(QStringLiteral("beta")), 42);
    QVERIFY(!seen.contains(QStringLiteral("key_0")));

    map.clear();
    QVERIFY(map.isEmpty());
    QCOMPARE(map.value(QStringLiteral("alpha"), -5), -5);
    int afterClearCount = 0;
    map.forEach([&afterClearCount](const QString &, int) { ++afterClearCount; });
    QCOMPARE(afterClearCount, 0);
    map.insert(QStringLiteral("alpha"), 77);
    int afterReinsertCount = 0;
    map.forEach([&afterReinsertCount](const QString &, int) { ++afterReinsertCount; });
    QCOMPARE(afterReinsertCount, 1);
}

void TestTokenModel::test_string_view_hash_map_growing()
{
    QStringViewHashMap<int> map;
    QVERIFY(map.isEmpty());
    QCOMPARE(map.size(), 0);

    for (int i = 0; i < 5000; ++i)
        map.insert(QStringLiteral("key_%1").arg(i), i * 7);
    QCOMPARE(map.size(), 5000);
    for (int i = 0; i < 5000; ++i) {
        const QString key = QStringLiteral("key_%1").arg(i);
        QCOMPARE(map.value(key, -1), i * 7);
        QCOMPARE(map.value(QStringView(key), -1), i * 7);
        QVERIFY(map.contains(key));
        QVERIFY(map.contains(QStringView(key)));
    }

    map.insert(QStringLiteral("key_123"), 42);
    QCOMPARE(map.size(), 5000);
    QCOMPARE(map.value(QStringLiteral("key_123"), -1), 42);
    const quint32 h123 = QStringViewHashMap<int>::hashKey(QStringLiteral("key_123"));
    const int *p123 = map.valuePtr(QStringView(QStringLiteral("key_123")), h123);
    QVERIFY(p123 != nullptr);
    QCOMPARE(*p123, 42);
    QVERIFY(map.valuePtr(QStringView(QStringLiteral("missing")), QStringViewHashMap<int>::hashKey(QStringLiteral("missing"))) == nullptr);

    for (int i = 0; i < 2500; ++i) {
        QVERIFY(map.remove(QStringLiteral("key_%1").arg(i * 2)));
        QVERIFY(!map.remove(QStringView(QStringLiteral("key_%1").arg(i * 2))));
    }
    QCOMPARE(map.size(), 2500);
    for (int i = 0; i < 2500; ++i) {
        QVERIFY(!map.contains(QStringLiteral("key_%1").arg(i * 2)));
        const int expected = (i * 2 + 1 == 123) ? 42 : (i * 2 + 1) * 7;
        QCOMPARE(map.value(QStringLiteral("key_%1").arg(i * 2 + 1), -1), expected);
    }

    // Insert new keys into a tombstone-heavy table, forcing both tombstone reuse and rehashes.
    for (int i = 0; i < 8000; ++i)
        map.insert(QStringLiteral("new_%1").arg(i), i - 100);
    QCOMPARE(map.size(), 10500);
    for (int i = 0; i < 2500; ++i) {
        const int expected = (i * 2 + 1 == 123) ? 42 : (i * 2 + 1) * 7;
        QCOMPARE(map.value(QStringLiteral("key_%1").arg(i * 2 + 1), -1), expected);
    }
    for (int i = 0; i < 8000; ++i)
        QCOMPARE(map.value(QStringLiteral("new_%1").arg(i), -1), i - 100);
    QCOMPARE(map.value(QStringLiteral("key_1"), -1), 7);

    int forEachCount = 0;
    map.forEach([&forEachCount](const QString &, int) { ++forEachCount; });
    QCOMPARE(forEachCount, map.size());

    map.clear();
    QVERIFY(map.isEmpty());
    QCOMPARE(map.value(QStringLiteral("new_0"), -1), -1);
    forEachCount = 0;
    map.forEach([&forEachCount](const QString &, int) { ++forEachCount; });
    QCOMPARE(forEachCount, 0);

    map.insert(QStringLiteral("after_clear"), 99);
    QCOMPARE(map.size(), 1);
    QCOMPARE(map.value(QStringView(QStringLiteral("after_clear")), -1), 99);

    QStringViewHashMap<int> moved(std::move(map));
    QCOMPARE(moved.value(QStringLiteral("after_clear"), -1), 99);
    // Moved-from map is reusable after clear().
    map.clear();
    map.insert(QStringLiteral("reused"), 11);
    QCOMPARE(map.size(), 1);
    QCOMPARE(map.value(QStringLiteral("reused"), -1), 11);
}

void TestTokenModel::test_cpp_keyword_table_and_token_field()
{
#if QT_POINTER_SIZE == 8 && QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    QCOMPARE(sizeof(PreprocessedToken), static_cast<size_t>(72));
#endif
    const char *standardKeywords[] = {"alignas", "alignof", "and", "and_eq", "asm", "atomic_cancel", "atomic_commit", "atomic_noexcept", "bitand", "bitor", "bool", "break", "case", "catch", "char", "char8_t", "char16_t", "char32_t", "class", "compl", "concept", "const", "const_cast", "consteval", "constexpr", "constinit", "continue", "co_await", "co_return", "co_yield", "decltype", "default", "delete", "do", "double", "dynamic_cast", "else", "enum", "explicit", "export", "extern", "false", "float", "for", "friend", "goto", "if", "inline", "int", "long", "mutable", "namespace", "new", "noexcept", "not", "not_eq", "nullptr", "operator", "or", "or_eq", "private", "protected", "public", "reflexpr", "register", "reinterpret_cast", "requires", "return", "short", "signed", "sizeof", "static", "static_assert", "static_cast", "struct", "switch", "template", "this", "thread_local", "throw", "true", "try", "typedef", "typeid", "typename", "union", "unsigned", "using", "virtual", "void", "volatile", "wchar_t", "while", "xor", "xor_eq", "_Pragma"};
    for (const char *kw : standardKeywords) {
        const QString s = QString::fromLatin1(kw);
        QVERIFY2(lookupCppKeyword(hashIdentifierText(QStringView(s)), s) != CppKeyword::None, kw);
    }

    struct NamedCase { const char *text; CppKeyword keyword; };
    const NamedCase named[] = {
        {"int", CppKeyword::Int}, {"static", CppKeyword::Static},
        {"const", CppKeyword::Const}, {"alignas", CppKeyword::Alignas},
        {"and", CppKeyword::And}, {"constexpr", CppKeyword::Constexpr},
        {"__inline__", CppKeyword::GnuInlineAlt}, {"__int128", CppKeyword::GnuInt128},
        {"__forceinline", CppKeyword::ForceInlineMs}
    };
    for (const auto &nc : named) {
        const QString s = QString::fromLatin1(nc.text);
        QCOMPARE(lookupCppKeyword(hashIdentifierText(QStringView(s)), s), nc.keyword);
    }

    const QString nonKeywords[] = {
        QString(), QStringLiteral("foo"), QStringLiteral("Class"), QStringLiteral("Int"),
        QStringLiteral("staticx"), QStringLiteral("final"), QStringLiteral("override"),
        QStringLiteral("operatorx"), QStringLiteral("andx"), QStringLiteral("__int128x")
    };
    for (const QString &s : nonKeywords)
        QCOMPARE(lookupCppKeyword(hashIdentifierText(QStringView(s)), s), CppKeyword::None);

    TokenTextArena arena;
    const QStringList lines{QStringLiteral("int x; static const char c; foo;")};
    SourceTokenCursor cursor(arena, lines, QStringLiteral("kw.cpp"));
    bool sawIntKeyword = false;
    while (const PreprocessedToken *t = cursor.nextToken()) {
        if (t->kind == Kind::Identifier) {
            QCOMPARE(t->keyword, lookupCppKeyword(t->identifierHash, t->text));
            if (t->text == QLatin1String("int")) {
                QCOMPARE(t->keyword, CppKeyword::Int);
                sawIntKeyword = true;
            }
        } else {
            QCOMPARE(t->keyword, CppKeyword::None);
        }
    }
    QVERIFY(sawIntKeyword);

    CppTokenizer tokenizer;
    tokenizer.tokenize({QStringLiteral("static int value;")});
    const QVector<PreprocessedToken> converted = toTokenList(tokenizer.tokens());
    for (const PreprocessedToken &t : converted) {
        if (t.kind == Kind::Identifier)
            QCOMPARE(t.keyword, lookupCppKeyword(hashIdentifierText(t.text), t.text));
        else
            QCOMPARE(t.keyword, CppKeyword::None);
    }
}
