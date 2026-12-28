#include <QTest>
#include <QTemporaryDir>
#include <qt_utils/utils.h>
#include "test_searchresultreplacer.h"
#include "src/search/searchresultreplacer.h"

static PSearchResults makeResults(
        const QString &keyword, bool useRegex = false, bool matchCase = true)
{
    QSynedit::SearchOptions options = matchCase
            ? QSynedit::ssoMatchCase : QSynedit::ssoNone;
    return std::make_shared<SearchResults>(
                keyword, options, useRegex, SearchFileScope::currentFile,
                SearchType::Search, QString(), QString(), true);
}

static PSearchResultTreeItem addMatch(
        SearchResultTreeItem &file, int line, int ch, int length,
        const QString &matchedText, bool selected = true)
{
    PSearchResultTreeItem item = std::make_shared<SearchResultTreeItem>();
    item->line = line;
    item->start = ch;
    item->len = length;
    item->matchedText = matchedText;
    item->selected = selected;
    file.results.append(item);
    return item;
}

void TestSearchResultReplacer::test_selected_matches_only_and_undo()
{
    QSynedit::QSynEdit editor;
    editor.loadContent({"int int", "int"});
    PSearchResults results = makeResults("int");
    SearchResultTreeItem file;
    addMatch(file, 0, 0, 3, "int");
    addMatch(file, 0, 4, 3, "int", false);
    addMatch(file, 1, 0, 3, "int");

    QCOMPARE(SearchResultReplacer::replaceSelected(editor, *results, file, "long"),
             SearchResultReplaceError::None);
    QCOMPARE(editor.content(), QStringList({"long int", "long"}));
    editor.undo();
    QCOMPARE(editor.content(), QStringList({"int int", "int"}));
    editor.redo();
    QCOMPARE(editor.content(), QStringList({"long int", "long"}));
}

void TestSearchResultReplacer::test_case_insensitive_and_first_column()
{
    QSynedit::QSynEdit editor;
    editor.loadContent(QStringList{"INT int"});
    PSearchResults results = makeResults("int", false, false);
    SearchResultTreeItem file;
    addMatch(file, 0, 0, 3, "INT");

    QCOMPARE(SearchResultReplacer::replaceSelected(editor, *results, file, "value"),
             SearchResultReplaceError::None);
    QCOMPARE(editor.content(), QStringList({"value int"}));
}

void TestSearchResultReplacer::test_regex_captures_and_variable_length()
{
    QSynedit::QSynEdit editor;
    editor.loadContent(QStringList{"a1 bb22"});
    PSearchResults results = makeResults("([a-z]+)(\\d+)", true);
    SearchResultTreeItem file;
    addMatch(file, 0, 0, 2, "a1");
    addMatch(file, 0, 3, 4, "bb22");

    QCOMPARE(SearchResultReplacer::replaceSelected(editor, *results, file, "\\2:\\1"),
             SearchResultReplaceError::None);
    QCOMPARE(editor.content(), QStringList({"1:a 22:bb"}));
}

void TestSearchResultReplacer::test_zero_length_matches()
{
    QSynedit::QSynEdit editor;
    editor.loadContent(QStringList{"ab"});
    PSearchResults results = makeResults("x*", true);
    SearchResultTreeItem file;
    addMatch(file, 0, 0, 0, "");
    addMatch(file, 0, 1, 0, "");
    addMatch(file, 0, 2, 0, "");

    QCOMPARE(SearchResultReplacer::replaceSelected(editor, *results, file, "X"),
             SearchResultReplaceError::None);
    QCOMPARE(editor.content(), QStringList({"XaXbX"}));
}

void TestSearchResultReplacer::test_changed_content_has_no_partial_edit()
{
    QSynedit::QSynEdit editor;
    editor.loadContent(QStringList{"a a"});
    PSearchResults results = makeResults("a");
    SearchResultTreeItem file;
    addMatch(file, 0, 0, 1, "a");
    addMatch(file, 0, 2, 1, "changed");

    QCOMPARE(SearchResultReplacer::replaceSelected(editor, *results, file, "b"),
             SearchResultReplaceError::ContentChanged);
    QCOMPARE(editor.content(), QStringList({"a a"}));
    QVERIFY(!editor.canUndo());
}

void TestSearchResultReplacer::test_unicode_multiline_and_empty_replacements()
{
    QSynedit::QSynEdit editor;
    QString variable = QString::fromUtf8("变量");
    editor.loadContent(QStringList{variable + " " + variable});
    PSearchResults results = makeResults(variable);
    SearchResultTreeItem file;
    addMatch(file, 0, 0, 2, variable);
    addMatch(file, 0, 3, 2, variable);
    QCOMPARE(SearchResultReplacer::replaceSelected(editor, *results, file, ""),
             SearchResultReplaceError::None);
    QCOMPARE(editor.content(), QStringList({" "}));

    editor.loadContent(QStringList{"a a"});
    results = makeResults("a");
    SearchResultTreeItem multilineFile;
    addMatch(multilineFile, 0, 0, 1, "a");
    addMatch(multilineFile, 0, 2, 1, "a");
    QCOMPARE(SearchResultReplacer::replaceSelected(editor, *results, multilineFile, "x\ny"),
             SearchResultReplaceError::None);
    QCOMPARE(editor.content(), QStringList({"x", "y x", "y"}));
}

void TestSearchResultReplacer::test_tab_match()
{
    QSynedit::QSynEdit editor;
    editor.loadContent(QStringList{"\tfoo"});
    PSearchResults results = makeResults("\\t", true);
    SearchResultTreeItem file;
    addMatch(file, 0, 0, 1, "\t");
    QCOMPARE(SearchResultReplacer::replaceSelected(editor, *results, file, "  "),
             SearchResultReplaceError::None);
    QCOMPARE(editor.content(), QStringList({"  foo"}));
}

void TestSearchResultReplacer::test_no_selection_does_not_create_undo()
{
    QSynedit::QSynEdit editor;
    editor.loadContent(QStringList{"a"});
    PSearchResults results = makeResults("a");
    SearchResultTreeItem file;
    addMatch(file, 0, 0, 1, "a", false);
    QCOMPARE(SearchResultReplacer::replaceSelected(editor, *results, file, "b"),
             SearchResultReplaceError::None);
    QCOMPARE(editor.content(), QStringList({"a"}));
    QVERIFY(!editor.canUndo());
}

void TestSearchResultReplacer::test_unopened_disk_file_preserves_encoding_and_newlines()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    auto path = [&tmp](const char *name) { return tmp.filePath(QString::fromLatin1(name)); };
    auto writeBytes = [](const QString &p, const QByteArray &b) {
        QFile f(p);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(f.write(b), qint64(b.size()));
    };
    auto readBytes = [](const QString &p) {
        QFile f(p);
        f.open(QIODevice::ReadOnly);
        return f.readAll();
    };
    const QString chineseComment = QString::fromUtf8("// 中文注释");
    const QString codeLine = QStringLiteral("int value = 1;");
    const QStringList lines{chineseComment, codeLine};

    PSearchResults results = makeResults(QStringLiteral("value"));

    // 1. UTF-8 BOM + CRLF
    const QByteArray utf8Bom("\xEF\xBB\xBF", 3);
    QString bomPath = path("bom.txt");
    QByteArray bomOrig = utf8Bom + lines.join("\r\n").toUtf8();
    writeBytes(bomPath, bomOrig);
    {
        SearchResultTreeItem file;
        addMatch(file, 1, 4, 5, QStringLiteral("value"));
        QCOMPARE(SearchResultReplacer::replaceInUnopenedFile(bomPath, *results, file, QStringLiteral("renamed")),
                 SearchResultReplaceError::None);
        QByteArray got = readBytes(bomPath);
        QVERIFY(got.startsWith(utf8Bom));
        QCOMPARE(got.count('\n'), got.count("\r\n"));
        QString text = QString::fromUtf8(got.mid(3));
        QVERIFY(text.contains(QStringLiteral("renamed = 1;")));
        QVERIFY(text.contains(chineseComment));
    }
    // 2. UTF-8 BOM mismatch must not touch bytes
    {
        SearchResultTreeItem file;
        addMatch(file, 1, 4, 5, QStringLiteral("wrong"));
        QByteArray before = readBytes(bomPath);
        QCOMPARE(SearchResultReplacer::replaceInUnopenedFile(bomPath, *results, file, QStringLiteral("x")),
                 SearchResultReplaceError::ContentChanged);
        QCOMPARE(readBytes(bomPath), before);
    }

    // 3. GBK + LF
    QString gbkPath = path("gbk.txt");
    TextEncoder gbkEnc("GBK");
    QVERIFY(gbkEnc.isValid());
    QByteArray gbkOrig = gbkEnc.encodeUnchecked(lines.join("\n"));
    writeBytes(gbkPath, gbkOrig);
    {
        SearchResultTreeItem file;
        addMatch(file, 1, 4, 5, QStringLiteral("value"));
        QCOMPARE(SearchResultReplacer::replaceInUnopenedFile(gbkPath, *results, file, QStringLiteral("renamed")),
                 SearchResultReplaceError::None);
        QByteArray got = readBytes(gbkPath);
        TextDecoder gbkDec("GBK");
        auto dec = gbkDec.decode(got);
        QVERIFY(dec.first);
        QVERIFY(dec.second.contains(QStringLiteral("renamed = 1;")));
        QVERIFY(dec.second.contains(chineseComment));
        QVERIFY(!got.contains('\r'));
        QVERIFY(got != dec.second.toUtf8());
    }

    // 4. UTF-16 LE BOM + CRLF
    QString u16Path = path("u16.txt");
    const QByteArray u16Bom("\xFF\xFE", 2);
    TextEncoder u16Enc = TextEncoder::encoderForUtf16LE();
    writeBytes(u16Path, u16Bom + u16Enc.encodeUnchecked(lines.join("\r\n")));
    {
        SearchResultTreeItem file;
        addMatch(file, 1, 4, 5, QStringLiteral("value"));
        QCOMPARE(SearchResultReplacer::replaceInUnopenedFile(u16Path, *results, file, QStringLiteral("renamed")),
                 SearchResultReplaceError::None);
        QByteArray got = readBytes(u16Path);
        QVERIFY(got.startsWith(u16Bom));
        QString text = QString::fromUtf16(
                    reinterpret_cast<const char16_t *>(got.constData() + 2),
                    (got.size() - 2) / 2);
        QVERIFY(text.contains(QStringLiteral("renamed = 1;")));
        QCOMPARE(text.count(QLatin1Char('\n')), text.count(QStringLiteral("\r\n")));
        QVERIFY(text.count(QLatin1Char('\n')) >= 1);
    }

    // 5. Plain UTF-8 + LF
    QString lfPath = path("lf.txt");
    writeBytes(lfPath, lines.join("\n").toUtf8());
    {
        SearchResultTreeItem file;
        addMatch(file, 1, 4, 5, QStringLiteral("value"));
        QCOMPARE(SearchResultReplacer::replaceInUnopenedFile(lfPath, *results, file, QStringLiteral("renamed")),
                 SearchResultReplaceError::None);
        QByteArray got = readBytes(lfPath);
        QVERIFY(!got.startsWith(utf8Bom));
        QVERIFY(!got.contains('\r'));
        QVERIFY(QString::fromUtf8(got).contains(QStringLiteral("renamed = 1;")));
    }
}
