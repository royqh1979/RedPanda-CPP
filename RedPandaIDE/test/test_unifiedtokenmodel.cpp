#include "test_unifiedtokenmodel.h"

#include <QTest>

#include "preprocessor_snapshot.h"
#include "src/parser/unifiedtokenbuffer.h"

namespace {

UnifiedToken makeToken(SourceManager &owner, CppTokenizer::TokenKind kind,
                       const QString &text, SourceFileId fileId,
                       int line, int ch, int logicalLine = -1,
                       const QString &ws = QString(), bool atBol = false)
{
    UnifiedToken token;
    token.kind = kind;
    token.spelling = owner.storeSyntheticText(text);
    token.spellingLocation = UnifiedSourceLocation{fileId, SourcePosition{line, ch}};
    token.effectiveLocation = token.spellingLocation;
    token.logicalLine = logicalLine >= 0 ? logicalLine : line;
    token.leadingWhitespace = owner.storeSyntheticText(ws);
    token.atBol = atBol;
    return token;
}

int appendToken(UnifiedTokenBuffer &buffer, SourceManager &owner,
                CppTokenizer::TokenKind kind, const QString &text,
                SourceFileId fileId, int line, int ch, int logicalLine = -1)
{
    return buffer.append(makeToken(owner, kind, text, fileId, line, ch, logicalLine));
}

int appendBoundary(UnifiedTokenBuffer &buffer, SourceManager &owner,
                   UnifiedBoundaryKind kind, SourceFileId targetFileId,
                   int targetLine, int occurrence, const QString &ancestor)
{
    UnifiedToken token = makeToken(owner, CppTokenizer::TokenKind::Whitespace,
                                   QStringLiteral(" "), targetFileId,
                                   0, 0, 0);
    UnifiedFileBoundary boundary;
    boundary.kind = kind;
    boundary.targetFileId = targetFileId;
    boundary.targetLine = targetLine;
    boundary.occurrence = occurrence;
    boundary.boundaryAncestor = ancestor;
    return buffer.appendBoundary(token, boundary);
}

} // namespace

void TestUnifiedTokenModel::test_token_kind_and_snapshot_compatibility()
{
    using Kind = CppTokenizer::TokenKind;
    QCOMPARE(static_cast<int>(Kind::Identifier), 0);
    QCOMPARE(static_cast<int>(Kind::IntegerLiteral), 1);
    QCOMPARE(static_cast<int>(Kind::FloatingLiteral), 2);
    QCOMPARE(static_cast<int>(Kind::StringLiteral), 3);
    QCOMPARE(static_cast<int>(Kind::CharacterLiteral), 4);
    QCOMPARE(static_cast<int>(Kind::Operator), 5);
    QCOMPARE(static_cast<int>(Kind::Preprocessor), 6);
    QCOMPARE(static_cast<int>(Kind::FileBoundary), 7);
    QCOMPARE(static_cast<int>(Kind::FileEnd), 8);
    QCOMPARE(static_cast<int>(Kind::Whitespace), 9);

    PreprocessorTest::TokenItem boundary;
    boundary.kind = Kind::Whitespace;
    boundary.text = QStringLiteral(" ");
    PreprocessorTest::TokenItem identifier;
    identifier.kind = Kind::Identifier;
    identifier.text = QStringLiteral("int");

    const PreprocessorTest::TokenSnapshot tokens{boundary, identifier};
    QCOMPARE(PreprocessorTest::codeTokenTexts(tokens), QStringList({"int"}));

    PreprocessorTest::TokenSnapshot other = tokens;
    other[0].kind = Kind::FileBoundary;
    const QString diff = PreprocessorTest::compareTokenSnapshots(tokens, other);
    QVERIFY(!diff.isEmpty());
    QVERIFY2(diff.contains(QStringLiteral("Whitespace")), qPrintable(diff));
}

void TestUnifiedTokenModel::test_source_and_define_text_ownership()
{
    SourceManager manager;
    const SourceFileId first = manager.addFile(
                QStringLiteral("/virtual/a.cpp"), {QStringLiteral("line0"), QStringLiteral("line1")}, 7);
    const SourceFileId second = manager.addFile(
                QStringLiteral("/virtual/b.cpp"), {QStringLiteral("other")}, 0);
    QCOMPARE(first, 0);
    QCOMPARE(second, 1);
    QCOMPARE(manager.fileCount(), 2);
    QCOMPARE(manager.file(first).canonicalPath(), QStringLiteral("/virtual/a.cpp"));
    QCOMPARE(manager.file(first).contentVersion(), 7);
    QCOMPARE(manager.file(first).lines(), QStringList({"line0", "line1"}));

    const QStringView view = manager.storeSyntheticText(QStringLiteral("first-token"));
    for (int i = 0; i < 100; ++i)
        manager.storeSyntheticText(QStringLiteral("other-%1").arg(i));
    QCOMPARE(view.toString(), QStringLiteral("first-token"));
    QVERIFY(manager.storeSyntheticText(QString()).isEmpty());

    UnifiedDefine define(QStringLiteral("X"), QStringLiteral("1 + 2"));
    {
        SourceManager localManager;
        localManager.storeSyntheticText(QStringLiteral("local"));
    }
    QCOMPARE(define.name(), QStringLiteral("X"));
    QCOMPARE(define.replacementText(), QStringLiteral("1 + 2"));
    QCOMPARE(define.replacementView().toString(), QStringLiteral("1 + 2"));
}

void TestUnifiedTokenModel::test_append_freeze_and_file_end()
{
    UnifiedTokenBatch batch;
    SourceManager &sources = batch.sources();
    const SourceFileId fileId = sources.addFile(
                QStringLiteral("/virtual/a.cpp"), {QStringLiteral("int value ;")});
    UnifiedTokenBuffer &buffer = batch.buffer();
    appendToken(buffer, sources, CppTokenizer::TokenKind::Identifier, QStringLiteral("int"), fileId, 0, 0, 0);
    appendToken(buffer, sources, CppTokenizer::TokenKind::Identifier, QStringLiteral("value"), fileId, 0, 4, 0);
    appendToken(buffer, sources, CppTokenizer::TokenKind::Operator, QStringLiteral(";"), fileId, 0, 10, 0);
    QVERIFY(!batch.isFrozen());
    batch.freeze();
    QVERIFY(batch.isFrozen());
    QVERIFY(buffer.isFrozen());
    QCOMPARE(buffer.size(), 3);

    UnifiedTokenCursor cursor(buffer);
    QVERIFY(!cursor.atEnd());
    QCOMPARE(cursor.peek(0).spelling.toString(), QStringLiteral("int"));
    QCOMPARE(cursor.peek().spelling.toString(), QStringLiteral("value"));
    QCOMPARE(cursor.peek(100).kind, CppTokenizer::TokenKind::FileEnd);
    QCOMPARE(cursor.peek(-5).kind, CppTokenizer::TokenKind::FileEnd);

    const UnifiedTokenCursor::Checkpoint start = cursor.checkpoint();
    cursor.advance();
    QCOMPARE(cursor.index(), 1);
    cursor.advance();
    cursor.advance();
    QVERIFY(cursor.atEnd());
    QCOMPARE(cursor.current().kind, CppTokenizer::TokenKind::FileEnd);
    QCOMPARE(cursor.peek().kind, CppTokenizer::TokenKind::FileEnd);
    QVERIFY(cursor.currentText().isEmpty());
    cursor.advance();
    QCOMPARE(cursor.index(), 3);

    cursor.restore(start);
    QCOMPARE(cursor.index(), 0);
    QCOMPARE(cursor.greaterConsumed(), 0);
    QCOMPARE(buffer.size(), 3);
    QCOMPARE(sources.fileCount(), 1);
    cursor.restore(UnifiedTokenCursor::Checkpoint{-1, 0});
    QCOMPARE(cursor.current().kind, CppTokenizer::TokenKind::FileEnd);
    QVERIFY(cursor.currentText().isEmpty());
}

void TestUnifiedTokenModel::test_cursor_consume_and_checkpoint()
{
    SourceManager sources;
    const SourceFileId fileId = sources.addFile(QStringLiteral("/virtual/a.cpp"), {QStringLiteral("value + 1")});
    UnifiedTokenBuffer buffer;
    appendToken(buffer, sources, CppTokenizer::TokenKind::Identifier, QStringLiteral("value"), fileId, 0, 0);
    appendToken(buffer, sources, CppTokenizer::TokenKind::Operator, QStringLiteral("+"), fileId, 0, 6);
    appendToken(buffer, sources, CppTokenizer::TokenKind::IntegerLiteral, QStringLiteral("1"), fileId, 0, 8);
    buffer.freeze();

    UnifiedTokenCursor cursor(buffer);
    QVERIFY(cursor.consume("value"));
    QCOMPARE(cursor.currentText().toString(), QStringLiteral("+"));
    const UnifiedTokenCursor::Checkpoint plusCp = cursor.checkpoint();
    cursor.advance();
    QCOMPARE(cursor.index(), 2);
    cursor.restore(plusCp);
    QCOMPARE(cursor.currentText().toString(), QStringLiteral("+"));

    QVERIFY(!cursor.consume("wrong"));
    QCOMPARE(cursor.index(), 1);
    QCOMPARE(cursor.greaterConsumed(), 0);
    QVERIFY(cursor.consume(QStringView(QStringLiteral("+"))));
    QCOMPARE(cursor.index(), 2);
    QVERIFY(cursor.consume("1"));
    QVERIFY(cursor.atEnd());
    QVERIFY(!cursor.consume("1"));
}

void TestUnifiedTokenModel::test_greater_split_checkpoint_and_range()
{
    SourceManager sources;
    const SourceFileId fileId = sources.addFile(QStringLiteral("/virtual/a.cpp"), {QStringLiteral("vector < vector < int >> x ;")});
    UnifiedTokenBuffer buffer;
    appendToken(buffer, sources, CppTokenizer::TokenKind::Identifier, QStringLiteral("vector"), fileId, 0, 0);
    appendToken(buffer, sources, CppTokenizer::TokenKind::Operator, QStringLiteral("<"), fileId, 0, 7);
    appendToken(buffer, sources, CppTokenizer::TokenKind::Identifier, QStringLiteral("vector"), fileId, 0, 9);
    appendToken(buffer, sources, CppTokenizer::TokenKind::Operator, QStringLiteral("<"), fileId, 0, 16);
    appendToken(buffer, sources, CppTokenizer::TokenKind::Identifier, QStringLiteral("int"), fileId, 0, 18);
    const int gtIndex = appendToken(buffer, sources, CppTokenizer::TokenKind::Operator, QStringLiteral(">>"), fileId, 0, 22);
    const int xIndex = appendToken(buffer, sources, CppTokenizer::TokenKind::Identifier, QStringLiteral("x"), fileId, 0, 25);
    appendToken(buffer, sources, CppTokenizer::TokenKind::Operator, QStringLiteral(";"), fileId, 0, 27);
    buffer.freeze();

    UnifiedTokenCursor cursor(buffer);
    cursor.restore(UnifiedTokenCursor::Checkpoint{gtIndex, 0});
    const UnifiedTokenCursor::Checkpoint initial = cursor.checkpoint();
    QVERIFY(cursor.consumeGreater());
    QCOMPARE(cursor.index(), gtIndex);
    QCOMPARE(cursor.greaterConsumed(), 1);
    QCOMPARE(cursor.currentText().toString(), QStringLiteral(">"));
    QCOMPARE(cursor.current().spelling.toString(), QStringLiteral(">>"));
    cursor.restore(initial);
    QCOMPARE(cursor.greaterConsumed(), 0);
    QCOMPARE(cursor.currentText().toString(), QStringLiteral(">>"));

    cursor.restore(initial);
    QVERIFY(cursor.consume(">"));
    QCOMPARE(cursor.index(), gtIndex);
    QCOMPARE(cursor.greaterConsumed(), 1);
    QCOMPARE(cursor.currentText().toString(), QStringLiteral(">"));
    QVERIFY(cursor.consume(">"));
    QCOMPARE(cursor.index(), xIndex);
    QCOMPARE(cursor.greaterConsumed(), 0);
    QCOMPARE(cursor.currentText().toString(), QStringLiteral("x"));

    UnifiedTokenRange range;
    range.start = UnifiedTokenCheckpoint{gtIndex, 1};
    range.end = UnifiedTokenCheckpoint{xIndex, 0};
    QVERIFY(range.isValid());
    QVERIFY(!(UnifiedTokenRange{UnifiedTokenCheckpoint{-1, 0}, UnifiedTokenCheckpoint{1, 0}}).isValid());
    QVERIFY(!(UnifiedTokenRange{UnifiedTokenCheckpoint{3, 0}, UnifiedTokenCheckpoint{2, 0}}).isValid());
    QVERIFY(!(UnifiedTokenRange{UnifiedTokenCheckpoint{1, 2}, UnifiedTokenCheckpoint{2, 0}}).isValid());
    QVERIFY(!(UnifiedTokenRange{UnifiedTokenCheckpoint{2, 1}, UnifiedTokenCheckpoint{2, 0}}).isValid());
}

void TestUnifiedTokenModel::test_balanced_and_mismatched_pairs()
{
    SourceManager sources;
    const SourceFileId fileId = sources.addFile(QStringLiteral("/virtual/a.cpp"), {QString()});
    UnifiedTokenBuffer buffer;
    const QStringList words{QStringLiteral("int"), QStringLiteral("main"), QStringLiteral("("), QStringLiteral(")"),
                            QStringLiteral("{"), QStringLiteral("auto"), QStringLiteral("x"), QStringLiteral("="),
                            QStringLiteral("("), QStringLiteral("values"), QStringLiteral("["), QStringLiteral("0"),
                            QStringLiteral("]"), QStringLiteral(")"), QStringLiteral(";"), QStringLiteral("}")};
    int ch = 0;
    for (const QString &word : words) {
        const bool isPunct = word.size() == 1 && !word.at(0).isLetterOrNumber();
        appendToken(buffer, sources, isPunct ? CppTokenizer::TokenKind::Operator : CppTokenizer::TokenKind::Identifier,
                    word, fileId, 0, ch);
        ch += word.size();
    }
    buffer.freeze();
    QCOMPARE(buffer.at(2).matchIndex, 3);
    QCOMPARE(buffer.at(3).matchIndex, 2);
    QCOMPARE(buffer.at(4).matchIndex, 15);
    QCOMPARE(buffer.at(15).matchIndex, 4);
    QCOMPARE(buffer.at(8).matchIndex, 13);
    QCOMPARE(buffer.at(13).matchIndex, 8);
    QCOMPARE(buffer.at(10).matchIndex, 12);
    QCOMPARE(buffer.at(12).matchIndex, 10);

    UnifiedTokenCursor cursor(buffer);
    cursor.restore(UnifiedTokenCursor::Checkpoint{4, 0});
    QCOMPARE(cursor.matchStatus(), UnifiedTokenCursor::MatchStatus::SameFile);
    QCOMPARE(cursor.skipToMatch(), UnifiedTokenCursor::MatchStatus::SameFile);
    QCOMPARE(cursor.index(), 15);

    UnifiedTokenBuffer mismatched;
    appendToken(mismatched, sources, CppTokenizer::TokenKind::Operator, QStringLiteral("{"), fileId, 0, 0);
    appendToken(mismatched, sources, CppTokenizer::TokenKind::Operator, QStringLiteral(")"), fileId, 0, 2);
    appendToken(mismatched, sources, CppTokenizer::TokenKind::Operator, QStringLiteral("]"), fileId, 0, 4);
    appendToken(mismatched, sources, CppTokenizer::TokenKind::Operator, QStringLiteral("}"), fileId, 0, 6);
    mismatched.freeze();
    QCOMPARE(mismatched.at(0).matchIndex, 3);
    QCOMPARE(mismatched.at(3).matchIndex, 0);
    QCOMPARE(mismatched.at(1).matchIndex, -1);
    QCOMPARE(mismatched.at(2).matchIndex, -1);
}

void TestUnifiedTokenModel::test_unmatched_pairs_use_file_end()
{
    SourceManager sources;
    const SourceFileId fileId = sources.addFile(QStringLiteral("/virtual/a.cpp"), {QString()});
    UnifiedTokenBuffer buffer;
    appendToken(buffer, sources, CppTokenizer::TokenKind::Identifier, QStringLiteral("if"), fileId, 0, 0);
    const int parenIndex = appendToken(buffer, sources, CppTokenizer::TokenKind::Operator, QStringLiteral("("), fileId, 0, 3);
    appendToken(buffer, sources, CppTokenizer::TokenKind::Identifier, QStringLiteral("x"), fileId, 0, 5);
    const int braceIndex = appendToken(buffer, sources, CppTokenizer::TokenKind::Operator, QStringLiteral("{"), fileId, 0, 7);
    buffer.freeze();

    QCOMPARE(buffer.at(parenIndex).matchIndex, buffer.size());
    QCOMPARE(buffer.at(braceIndex).matchIndex, buffer.size());

    UnifiedTokenCursor cursor(buffer);
    cursor.restore(UnifiedTokenCursor::Checkpoint{braceIndex, 0});
    QCOMPARE(cursor.matchStatus(), UnifiedTokenCursor::MatchStatus::FileEnd);
    QCOMPARE(cursor.skipToMatch(), UnifiedTokenCursor::MatchStatus::FileEnd);
    QCOMPARE(cursor.index(), buffer.size());
    QVERIFY(cursor.atEnd());

    cursor.restore(UnifiedTokenCursor::Checkpoint{parenIndex, 0});
    QCOMPARE(cursor.skipToMatch(), UnifiedTokenCursor::MatchStatus::FileEnd);
    QCOMPARE(cursor.index(), buffer.size());

    cursor.restore(UnifiedTokenCursor::Checkpoint{0, 0});
    QCOMPARE(cursor.matchStatus(), UnifiedTokenCursor::MatchStatus::Unmatched);
    QCOMPARE(cursor.skipToMatch(), UnifiedTokenCursor::MatchStatus::Unmatched);
    QCOMPARE(cursor.index(), 0);

    UnifiedTokenBuffer noBoundary;
    appendToken(noBoundary, sources, CppTokenizer::TokenKind::Operator, QStringLiteral("{"), fileId, 0, 0);
    appendToken(noBoundary, sources, CppTokenizer::TokenKind::Identifier, QStringLiteral("a"), fileId, 0, 2);
    noBoundary.freeze();
    UnifiedTokenCursor noBoundaryCursor(noBoundary);
    noBoundaryCursor.advanceToFileEnd();
    QCOMPARE(noBoundaryCursor.index(), noBoundary.size());
}

void TestUnifiedTokenModel::test_boundary_pairing_and_cursor_stop()
{
    SourceManager sources;
    const SourceFileId rootId = sources.addFile(QStringLiteral("/virtual/root.cpp"), {QString()});
    const SourceFileId childId = sources.addFile(QStringLiteral("/virtual/a.h"), {QString()});

    auto build = [&](UnifiedTokenBatch &batch, bool withCloseBrace) {
        UnifiedTokenBuffer &buffer = batch.buffer();
        appendBoundary(buffer, sources, UnifiedBoundaryKind::Enter, rootId, 0, 0, QString());
        appendBoundary(buffer, sources, UnifiedBoundaryKind::Enter, childId, 0, 0, sources.file(childId).canonicalPath());
        appendToken(buffer, sources, CppTokenizer::TokenKind::Operator, QStringLiteral("{"), childId, 0, 0, 1);
        appendBoundary(buffer, sources, UnifiedBoundaryKind::Return, rootId, 3, 0, QString());
        if (withCloseBrace)
            appendToken(buffer, sources, CppTokenizer::TokenKind::Operator, QStringLiteral("}"), rootId, 3, 0, 2);
        batch.freeze();
    };

    UnifiedTokenBatch crossBatch;
    build(crossBatch, true);
    const UnifiedTokenBuffer &crossBuffer = crossBatch.buffer();
    QCOMPARE(crossBuffer.at(2).matchIndex, 4);
    QCOMPARE(crossBuffer.at(4).matchIndex, 2);
    UnifiedTokenCursor crossCursor(crossBuffer);
    crossCursor.restore(UnifiedTokenCursor::Checkpoint{2, 0});
    QCOMPARE(crossCursor.matchStatus(), UnifiedTokenCursor::MatchStatus::CrossFile);
    QCOMPARE(crossCursor.skipToMatch(), UnifiedTokenCursor::MatchStatus::CrossFile);
    QCOMPARE(crossCursor.index(), 3);
    QVERIFY(crossCursor.isFileBoundaryToken());
    crossCursor.restore(UnifiedTokenCursor::Checkpoint{2, 0});
    crossCursor.advanceToFileEnd();
    QCOMPARE(crossCursor.index(), 3);

    UnifiedTokenBatch unclosedBatch;
    build(unclosedBatch, false);
    const UnifiedTokenBuffer &unclosedBuffer = unclosedBatch.buffer();
    QCOMPARE(unclosedBuffer.at(2).matchIndex, 3);
    UnifiedTokenCursor cursor(unclosedBuffer);
    cursor.restore(UnifiedTokenCursor::Checkpoint{2, 0});
    QCOMPARE(cursor.matchStatus(), UnifiedTokenCursor::MatchStatus::FileEnd);
    QCOMPARE(cursor.skipToMatch(), UnifiedTokenCursor::MatchStatus::FileEnd);
    QCOMPARE(cursor.index(), 3);
    if (!cursor.atEnd() && !cursor.isFileBoundaryToken())
        cursor.advance();
    QCOMPARE(cursor.index(), 3);
}

void TestUnifiedTokenModel::test_boundary_metadata_and_whitespace_uniqueness()
{
    SourceManager sources;
    const SourceFileId rootId = sources.addFile(QStringLiteral("/virtual/root.cpp"), {QString()});
    const SourceFileId childId = sources.addFile(QStringLiteral("/virtual/a.h"), {QString()});
    UnifiedTokenBuffer buffer;
    const int enterIdx = appendBoundary(buffer, sources, UnifiedBoundaryKind::Enter, childId, 0, 2,
                                        QStringLiteral("/virtual/root.cpp"));
    UnifiedToken normal = makeToken(sources, CppTokenizer::TokenKind::Identifier,
                                    QStringLiteral("x"), childId, 0, 4, 0,
                                    QStringLiteral(" \t"), true);
    const int normalIdx = buffer.append(normal);
    const int returnIdx = appendBoundary(buffer, sources, UnifiedBoundaryKind::Return, rootId, 3, 5, QString());
    buffer.freeze();

    QCOMPARE(buffer.boundaries().size(), 2);
    QCOMPARE(enterIdx, 0);
    QCOMPARE(normalIdx, 1);
    QCOMPARE(returnIdx, 2);

    const UnifiedToken &enterToken = buffer.at(enterIdx);
    const UnifiedToken &returnToken = buffer.at(returnIdx);
    QCOMPARE(enterToken.kind, CppTokenizer::TokenKind::Whitespace);
    QCOMPARE(enterToken.spelling.toString(), QStringLiteral(" "));
    QCOMPARE(enterToken.boundaryIndex, 0);
    QCOMPARE(returnToken.boundaryIndex, 1);
    QCOMPARE(buffer.at(normalIdx).boundaryIndex, -1);
    QCOMPARE(buffer.at(normalIdx).leadingWhitespace.toString(), QStringLiteral(" \t"));

    const UnifiedFileBoundary *enter = buffer.boundaryForToken(enterIdx);
    QVERIFY(enter != nullptr);
    QCOMPARE(enter->tokenIndex, enterIdx);
    QCOMPARE(enter->kind, UnifiedBoundaryKind::Enter);
    QCOMPARE(enter->targetFileId, childId);
    QCOMPARE(enter->targetLine, 0);
    QCOMPARE(enter->occurrence, 2);
    QCOMPARE(enter->boundaryAncestor, QStringLiteral("/virtual/root.cpp"));

    const UnifiedFileBoundary *ret = buffer.boundaryForToken(returnIdx);
    QVERIFY(ret != nullptr);
    QCOMPARE(ret->tokenIndex, returnIdx);
    QCOMPARE(ret->kind, UnifiedBoundaryKind::Return);
    QCOMPARE(ret->targetFileId, rootId);
    QCOMPARE(ret->targetLine, 3);
    QCOMPARE(ret->occurrence, 5);
    QVERIFY(ret->boundaryAncestor.isEmpty());

    QVERIFY(buffer.boundaryForToken(normalIdx) == nullptr);
    QVERIFY(buffer.boundaryForToken(-1) == nullptr);
    QVERIFY(buffer.boundaryForToken(buffer.size()) == nullptr);
    QVERIFY(buffer.boundaryForToken(999) == nullptr);
    UnifiedTokenCursor cursor(buffer);
    int whitespaceCount = 0;
    for (int i = 0; i < buffer.size(); ++i) {
        if (buffer.at(i).kind == CppTokenizer::TokenKind::Whitespace) {
            ++whitespaceCount;
            QVERIFY(cursor.isFileBoundaryToken(i));
        }
    }
    QCOMPARE(whitespaceCount, 2);
}
