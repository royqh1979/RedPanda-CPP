#include <type_traits>
#include <QTest>
#include <QCoreApplication>
#include <QSignalSpy>
#include <climits>
#include <atomic>
#include <thread>
#include "test_document.h"
#include <QHash>
#include "qsynedit/document.h"
#include "qsynedit/glyphcalculator.h"
#include "qsynedit/syntaxer/asm.h"
#include "qsynedit/syntaxer/cpp.h"
#include "qsynedit/syntaxer/gas.h"
#include "qsynedit/syntaxer/glsl.h"
#include "qsynedit/syntaxer/lua.h"
#include "qsynedit/syntaxer/makefile.h"
#include "qsynedit/syntaxer/nasm.h"
#include "qsynedit/syntaxer/textfile.h"

namespace QSynedit {

namespace {

QByteArray utf16LeBytes(const QString& text)
{
    QByteArray data;
    for (QChar ch : text) {
        data.append(char(ch.unicode() & 0xFF));
        data.append(char(ch.unicode() >> 8));
    }
    return data;
}

QByteArray utf32LeBytes(const QString& text)
{
    QByteArray data;
    for (char32_t ch : text.toUcs4()) {
        data.append(char(ch & 0xFF));
        data.append(char((ch >> 8) & 0xFF));
        data.append(char((ch >> 16) & 0xFF));
        data.append(char((ch >> 24) & 0xFF));
    }
    return data;
}

bool gbkCodecAvailable()
{
    TextEncoder encoder("GBK");
    return encoder.isValid();
}

}

TestDocument::TestDocument()
{
}

TestDocument::~TestDocument()
{

}

void TestDocument::init()
{
    mDoc=std::make_shared<Document>();
}

void TestDocument::cleanup()
{
    disconnect(this);
}

void TestDocument::initTestCase()
{
    {
        QFileInfo file("resources/test1.cpp");
        QVERIFY(file.exists());
    }
    {
        QFileInfo file("resources/emoji.txt");
        QVERIFY(file.exists());
    }
    QVERIFY(mTempDir.isValid());
    writeFixture("utf8_bom.txt",
                 QByteArray("\xEF\xBB\xBF") + QString("中文第一行\nsecond line\n").toUtf8());
    writeFixture("utf16_bom.txt",
                 QByteArray("\xFF\xFE") + utf16LeBytes("中文第一行\r\nsecond line\r\n"));
    writeFixture("utf32_bom.txt",
                 QByteArray("\xFF\xFE\x00\x00",4) + utf32LeBytes("abc\ndef\n"));
    writeFixture("newline_unix.txt", "abc\ndef\n");
    writeFixture("no_trailing_newline.txt", "abc\ndef");
    writeFixture("mixed_newlines.txt", "a\r\nb\nc\r\n");
    writeFixture("binary.bin", QByteArray("abc\0def\n", 8));
    writeFixture("utf8_plain.txt", QString("中文测试\n第二行\n").toUtf8());
    if (gbkCodecAvailable()) {
        TextEncoder encoder("GBK");
        writeFixture("gbk.txt", encoder.encodeUnchecked("中文测试\r\n第二行\r\n"));
    }
}

QString TestDocument::writeFixture(const QString& name, const QByteArray& data)
{
    QString path = fixturePath(name);
    QFile file(path);
    if (!file.open(QFile::WriteOnly | QFile::Truncate))
        return QString();
    if (file.write(data) != data.size())
        return QString();
    return path;
}

QString TestDocument::fixturePath(const QString& name) const
{
    return mTempDir.filePath(name);
}

void TestDocument::cleanupTestCase()
{

}

void TestDocument::test_load_from_file()
{
    QByteArray encoding;

    mDoc->loadFromFile("resources/test1.cpp",ENCODING_AUTO_DETECT,encoding);
    QCOMPARE(mDoc->count(),6);
    QCOMPARE(mDoc->content(), QStringList({"#include <stdio.h>",
                                           "",
                                           "int main() {",
                                           "\tprintf(\"lala\\n\");",
                                           "\treturn 0;",
                                           "}"}));
    QCOMPARE(mDoc->charToGlyphIndex(0,0),0);
    QCOMPARE(mDoc->charToGlyphIndex(0,1),1);
    QCOMPARE(mDoc->charToGlyphIndex(0,2),2);
    QCOMPARE(mDoc->charToGlyphIndex(0,3),3);
    QCOMPARE(mDoc->charToGlyphIndex(0,4),4);
    QCOMPARE(mDoc->charToGlyphIndex(0,5),5);
    QCOMPARE(mDoc->charToGlyphIndex(0,6),6);
    QCOMPARE(mDoc->charToGlyphIndex(0,7),7);
    QCOMPARE(mDoc->charToGlyphIndex(0,8),8);
    QCOMPARE(mDoc->charToGlyphIndex(0,9),9);
    QCOMPARE(mDoc->charToGlyphIndex(0,10),10);
    QCOMPARE(mDoc->charToGlyphIndex(0,11),11);
    QCOMPARE(mDoc->charToGlyphIndex(0,12),12);
    QCOMPARE(mDoc->charToGlyphIndex(0,13),13);
    QCOMPARE(mDoc->charToGlyphIndex(0,14),14);
    QCOMPARE(mDoc->charToGlyphIndex(0,15),15);
    QCOMPARE(mDoc->charToGlyphIndex(0,16),16);
    QCOMPARE(mDoc->charToGlyphIndex(0,17),17);
    QCOMPARE(mDoc->charToGlyphIndex(0,18),18);
    QCOMPARE(mDoc->charToGlyphIndex(0,19),18);
    QCOMPARE(mDoc->charToGlyphIndex(1,0),0);
    QCOMPARE(mDoc->charToGlyphIndex(1,1),0);

}

void TestDocument::test_load_from_file2()
{
    QByteArray encoding;

    mDoc->loadFromFile("resources/queue1.cpp",ENCODING_AUTO_DETECT,encoding);

    QCOMPARE(mDoc->getLine(0), "#include <iostream>");
    QCOMPARE(mDoc->getGlyphStartCharListForTest(0),
             QVector<int>({0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18}));
}

void TestDocument::test_load_from_empty_file()
{
    QByteArray encoding;

    mDoc->loadFromFile("resources/empty.txt",ENCODING_AUTO_DETECT,encoding);
    QCOMPARE(mDoc->count(),1);
    QCOMPARE(mDoc->content(), QStringList({""}));

    QVERIFY(mDoc->empty());
}

void TestDocument::test_load_utf8_bom()
{
    QByteArray encoding;

    mDoc->loadFromFile(fixturePath("utf8_bom.txt"),ENCODING_AUTO_DETECT,encoding);
    QCOMPARE(encoding, ENCODING_UTF8_BOM);
    QCOMPARE(mDoc->content(), QStringList({"中文第一行","second line"}));
}

void TestDocument::test_load_utf16_bom()
{
    QByteArray encoding;

    mDoc->loadFromFile(fixturePath("utf16_bom.txt"),ENCODING_AUTO_DETECT,encoding);
    QCOMPARE(encoding, ENCODING_UTF16_BOM);
    QCOMPARE(mDoc->content(), QStringList({"中文第一行","second line"}));
}

void TestDocument::test_load_utf32_bom()
{
    QByteArray encoding;

    mDoc->loadFromFile(fixturePath("utf32_bom.txt"),ENCODING_AUTO_DETECT,encoding);
    QCOMPARE(encoding, ENCODING_UTF32_BOM);
    QCOMPARE(mDoc->content(), QStringList({"abc","def"}));
}

void TestDocument::test_load_newline_unix()
{
    QByteArray encoding;

    mDoc->loadFromFile(fixturePath("newline_unix.txt"),ENCODING_AUTO_DETECT,encoding);
    QCOMPARE(mDoc->getNewlineType(), NewlineType::Unix);
    QCOMPARE(mDoc->content(), QStringList({"abc","def"}));
}

void TestDocument::test_load_no_trailing_newline()
{
    QByteArray encoding;

    mDoc->loadFromFile(fixturePath("no_trailing_newline.txt"),ENCODING_AUTO_DETECT,encoding);
    QCOMPARE(mDoc->content(), QStringList({"abc","def"}));
}

void TestDocument::test_load_mixed_newlines()
{
    QByteArray encoding;

    mDoc->loadFromFile(fixturePath("mixed_newlines.txt"),ENCODING_AUTO_DETECT,encoding);
    QCOMPARE(mDoc->getNewlineType(), NewlineType::Windows);
    QCOMPARE(mDoc->content(), QStringList({"a","b","c"}));
}

void TestDocument::test_load_newline_explicit_encoding()
{
    const QString lfPath = writeFixture("explicit_lf.txt",
                                       QString("abc\ndef\n").toUtf8());
    QByteArray encoding;
    mDoc->loadFromFile(lfPath, ENCODING_UTF8, encoding);
    QCOMPARE(mDoc->getNewlineType(), NewlineType::Unix);
    QCOMPARE(mDoc->lineBreak(), QString("\n"));

    const QString savedLf = fixturePath("explicit_lf_saved.txt");
    {
        QFile out(savedLf);
        mDoc->saveToFile(out, ENCODING_UTF8, encoding);
    }
    {
        QFile in(savedLf);
        QVERIFY(in.open(QFile::ReadOnly));
        QCOMPARE(in.readAll(), QByteArray("abc\ndef\n"));
    }

    const QString crlfPath = writeFixture("explicit_crlf.txt",
                                          QByteArray("abc\r\ndef\r\n"));
    mDoc->loadFromFile(crlfPath, ENCODING_UTF8, encoding);
    QCOMPARE(mDoc->getNewlineType(), NewlineType::Windows);
    QCOMPARE(mDoc->lineBreak(), QString("\r\n"));

    const QString noEolPath = writeFixture("explicit_no_eol.txt", QByteArray("abc"));
    mDoc->loadFromFile(noEolPath, ENCODING_UTF8, encoding);
    QCOMPARE(mDoc->getNewlineType(), NewlineType::Windows);
}

void TestDocument::test_load_newline_utf16_utf32_bom()
{
    const QString utf16Lf = writeFixture("utf16_lf.txt",
                                         QByteArray("\xFF\xFE", 2) + utf16LeBytes("abc\ndef\n"));
    QByteArray encoding;
    mDoc->loadFromFile(utf16Lf, ENCODING_AUTO_DETECT, encoding);
    QCOMPARE(encoding, ENCODING_UTF16_BOM);
    QCOMPARE(mDoc->getNewlineType(), NewlineType::Unix);

    const QString utf16Saved = fixturePath("utf16_lf_saved.txt");
    {
        QFile out(utf16Saved);
        mDoc->saveToFile(out, ENCODING_UTF16_BOM, encoding);
    }
    {
        QFile in(utf16Saved);
        QVERIFY(in.open(QFile::ReadOnly));
        const QByteArray saved = in.readAll();
        QVERIFY(saved.contains(QByteArray::fromHex("0a00")));
        QVERIFY(!saved.contains(QByteArray::fromHex("0d000a00")));
    }

    const QString utf32Lf = writeFixture("utf32_lf.txt",
                                         QByteArray("\xFF\xFE\x00\x00", 4) + utf32LeBytes("abc\ndef\n"));
    mDoc->loadFromFile(utf32Lf, ENCODING_AUTO_DETECT, encoding);
    QCOMPARE(encoding, ENCODING_UTF32_BOM);
    QCOMPARE(mDoc->getNewlineType(), NewlineType::Unix);

    mDoc->setNewlineType(NewlineType::MacOld);
    QCOMPARE(mDoc->getNewlineType(), NewlineType::MacOld);
}

void TestDocument::test_load_nonexistent_file()
{
    QByteArray encoding;

    QVERIFY_EXCEPTION_THROWN(
                mDoc->loadFromFile(fixturePath("no_such_file.txt"),ENCODING_AUTO_DETECT,encoding),
                FileError);
}

void TestDocument::test_load_binary_file()
{
    QByteArray encoding;

    QVERIFY_EXCEPTION_THROWN(
                mDoc->loadFromFile(fixturePath("binary.bin"),ENCODING_AUTO_DETECT,encoding),
                BinaryFileError);
}

void TestDocument::test_load_with_utf8_encoding()
{
    QByteArray encoding;

    mDoc->loadFromFile(fixturePath("utf8_plain.txt"),ENCODING_UTF8,encoding);
    QCOMPARE(encoding, ENCODING_UTF8);
    QCOMPARE(mDoc->content(), QStringList({"中文测试","第二行"}));
}

void TestDocument::test_load_with_gbk_encoding()
{
    if (!gbkCodecAvailable())
        QSKIP("GBK codec not available in this Qt build");
    QByteArray encoding;

    mDoc->loadFromFile(fixturePath("gbk.txt"),"GBK",encoding);
    QCOMPARE(encoding, "GBK");
    QCOMPARE(mDoc->content(), QStringList({"中文测试","第二行"}));
}

void TestDocument::test_save_utf8_roundtrip()
{
    mDoc->setContents({"中文第一行","second line"});
    mDoc->setNewlineType(NewlineType::Unix);
    QString path = fixturePath("save_utf8.txt");
    QByteArray encoding;
    {
        QFile file(path);
        mDoc->saveToFile(file,ENCODING_UTF8,encoding);
    }
    QCOMPARE(encoding, ENCODING_UTF8);
    {
        QFile file(path);
        QVERIFY(file.open(QFile::ReadOnly));
        QCOMPARE(file.readAll(), QString("中文第一行\nsecond line\n").toUtf8());
    }
    QByteArray loadEncoding;
    mDoc->loadFromFile(path,ENCODING_AUTO_DETECT,loadEncoding);
    QCOMPARE(loadEncoding, ENCODING_UTF8);
    QCOMPARE(mDoc->content(), QStringList({"中文第一行","second line"}));
}

void TestDocument::test_save_utf8_bom()
{
    mDoc->setContents({"中文第一行","second line"});
    mDoc->setNewlineType(NewlineType::Unix);
    QString path = fixturePath("save_utf8_bom.txt");
    QByteArray encoding;
    {
        QFile file(path);
        mDoc->saveToFile(file,ENCODING_UTF8_BOM,encoding);
    }
    {
        QFile file(path);
        QVERIFY(file.open(QFile::ReadOnly));
        QVERIFY(file.readAll().startsWith("\xEF\xBB\xBF"));
    }
    QByteArray loadEncoding;
    mDoc->loadFromFile(path,ENCODING_AUTO_DETECT,loadEncoding);
    QCOMPARE(loadEncoding, ENCODING_UTF8_BOM);
    QCOMPARE(mDoc->content(), QStringList({"中文第一行","second line"}));
}

void TestDocument::test_save_utf16_bom()
{
    mDoc->setContents({"中文第一行","second line"});
    mDoc->setNewlineType(NewlineType::Unix);
    QString path = fixturePath("save_utf16_bom.txt");
    QByteArray encoding;
    {
        QFile file(path);
        mDoc->saveToFile(file,ENCODING_UTF16_BOM,encoding);
    }
    {
        QFile file(path);
        QVERIFY(file.open(QFile::ReadOnly));
        QCOMPARE(file.readAll(),
                 QByteArray("\xFF\xFE",2) + utf16LeBytes("中文第一行\nsecond line\n"));
    }
    QByteArray loadEncoding;
    mDoc->loadFromFile(path,ENCODING_AUTO_DETECT,loadEncoding);
    QCOMPARE(loadEncoding, ENCODING_UTF16_BOM);
    QCOMPARE(mDoc->content(), QStringList({"中文第一行","second line"}));
}

void TestDocument::test_save_utf16_no_bom()
{
    mDoc->setContents({"中文第一行","second line"});
    mDoc->setNewlineType(NewlineType::Unix);
    QString path = fixturePath("save_utf16.txt");
    QByteArray encoding;
    {
        QFile file(path);
        mDoc->saveToFile(file,ENCODING_UTF16,encoding);
    }
    {
        QFile file(path);
        QVERIFY(file.open(QFile::ReadOnly));
        QCOMPARE(file.readAll(), utf16LeBytes("中文第一行\nsecond line\n"));
    }
    QByteArray loadEncoding;
    mDoc->loadFromFile(path,ENCODING_UTF16,loadEncoding);
    QCOMPARE(mDoc->content(), QStringList({"中文第一行","second line"}));
}

void TestDocument::test_save_utf32_bom()
{
    mDoc->setContents({"abc","def"});
    mDoc->setNewlineType(NewlineType::Unix);
    QString path = fixturePath("save_utf32_bom.txt");
    QByteArray encoding;
    {
        QFile file(path);
        mDoc->saveToFile(file,ENCODING_UTF32_BOM,encoding);
    }
    {
        QFile file(path);
        QVERIFY(file.open(QFile::ReadOnly));
        QCOMPARE(file.readAll(),
                 QByteArray("\xFF\xFE\x00\x00",4) + utf32LeBytes("abc\ndef\n"));
    }
    QByteArray loadEncoding;
    mDoc->loadFromFile(path,ENCODING_AUTO_DETECT,loadEncoding);
    QCOMPARE(loadEncoding, ENCODING_UTF32_BOM);
    QCOMPARE(mDoc->content(), QStringList({"abc","def"}));
}

void TestDocument::test_save_utf32_no_bom()
{
    mDoc->setContents({"abc","def"});
    mDoc->setNewlineType(NewlineType::Unix);
    QString path = fixturePath("save_utf32.txt");
    QByteArray encoding;
    {
        QFile file(path);
        mDoc->saveToFile(file,ENCODING_UTF32,encoding);
    }
    {
        QFile file(path);
        QVERIFY(file.open(QFile::ReadOnly));
        QCOMPARE(file.readAll(), utf32LeBytes("abc\ndef\n"));
    }
    QByteArray loadEncoding;
    mDoc->loadFromFile(path,ENCODING_UTF32,loadEncoding);
    QCOMPARE(mDoc->content(), QStringList({"abc","def"}));
}

void TestDocument::test_save_gbk()
{
    if (!gbkCodecAvailable())
        QSKIP("GBK codec not available in this Qt build");
    mDoc->setContents({"中文测试","第二行"});
    mDoc->setNewlineType(NewlineType::Unix);
    QString path = fixturePath("save_gbk.txt");
    QByteArray encoding;
    {
        QFile file(path);
        mDoc->saveToFile(file,"GBK",encoding);
    }
    {
        TextEncoder encoder("GBK");
        QFile file(path);
        QVERIFY(file.open(QFile::ReadOnly));
        QCOMPARE(file.readAll(), encoder.encodeUnchecked("中文测试\n第二行\n"));
    }
    QByteArray loadEncoding;
    mDoc->loadFromFile(path,"GBK",loadEncoding);
    QCOMPARE(mDoc->content(), QStringList({"中文测试","第二行"}));
}

void TestDocument::test_save_all_ascii_reports_ascii()
{
    mDoc->setContents({"abc","def"});
    mDoc->setNewlineType(NewlineType::Unix);
    QString path = fixturePath("save_ascii.txt");
    QByteArray encoding;
    {
        QFile file(path);
        mDoc->saveToFile(file,ENCODING_UTF8,encoding);
    }
    QCOMPARE(encoding, ENCODING_ASCII);
}

void TestDocument::test_save_newline_windows()
{
    mDoc->setContents({"abc","def"});
    mDoc->setNewlineType(NewlineType::Windows);
    QString path = fixturePath("save_crlf.txt");
    QByteArray encoding;
    {
        QFile file(path);
        mDoc->saveToFile(file,ENCODING_UTF8,encoding);
    }
    QFile file(path);
    QVERIFY(file.open(QFile::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("abc\r\ndef\r\n"));
}

void TestDocument::test_save_newline_unix()
{
    mDoc->setContents({"abc","def"});
    mDoc->setNewlineType(NewlineType::Unix);
    QString path = fixturePath("save_lf.txt");
    QByteArray encoding;
    {
        QFile file(path);
        mDoc->saveToFile(file,ENCODING_UTF8,encoding);
    }
    QFile file(path);
    QVERIFY(file.open(QFile::ReadOnly));
    QCOMPARE(file.readAll(), QByteArray("abc\ndef\n"));
}

void TestDocument::test_emoji_glyphs()
{
    QByteArray encoding;
    mDoc->loadFromFile("resources/emoji.txt",ENCODING_AUTO_DETECT,encoding);
    QCOMPARE(encoding, ENCODING_UTF8);

    QCOMPARE(mDoc->glyphCount(0),11);
    QCOMPARE(mDoc->glyphCount(1),7);
    QCOMPARE(mDoc->glyphCount(2),7);

    QCOMPARE(mDoc->glyph(0,0),"🌴");
    QCOMPARE(mDoc->glyph(0,1),"🌳");
    QCOMPARE(mDoc->glyph(0,2),"🌵");
    QCOMPARE(mDoc->glyph(0,3),"🌶");

    QCOMPARE(mDoc->charToGlyphIndex(0,0),0);
    QCOMPARE(mDoc->charToGlyphIndex(0,1),0);
    QCOMPARE(mDoc->charToGlyphIndex(0,2),1);
    QCOMPARE(mDoc->charToGlyphIndex(0,3),1);
    QCOMPARE(mDoc->charToGlyphIndex(0,4),2);

    QCOMPARE(mDoc->glyphAt(0,0),"🌴");
    QCOMPARE(mDoc->glyphAt(0,1),"🌴");
    QCOMPARE(mDoc->glyphAt(0,2),"🌳");
    QCOMPARE(mDoc->glyphAt(0,3),"🌳");
    QCOMPARE(mDoc->glyphAt(0,4),"🌵");
    QCOMPARE(mDoc->glyphAt(0,5),"🌵");
    QCOMPARE(mDoc->glyphAt(0,6),"🌶");
    QCOMPARE(mDoc->glyphAt(0,7),"🌶");

}

void TestDocument::test_set_text()
{
    initSignalTest();
    mDoc->setText("int x;\nint y;\n");

    QCOMPARE(mDoc->count(),2);
    QCOMPARE(mDoc->getLine(0),"int x;");
    QCOMPARE(mDoc->getLine(1),"int y;");

    //signals
    QCOMPARE(mChangedCount,1);
}

void TestDocument::test_set_empty_text()
{
    initSignalTest();
    mDoc->setText("");

    QCOMPARE(mDoc->count(),1);
    QCOMPARE(mDoc->getLine(0),"");

    QVERIFY(mDoc->empty());

    //signals
    QCOMPARE(mChangedCount,1);
}

void TestDocument::test_set_contents()
{
    initSignalTest();
    mDoc->setContents({"int x1;","int y1;"});

    QCOMPARE(mDoc->count(),2);
    QCOMPARE(mDoc->getLine(0),"int x1;");
    QCOMPARE(mDoc->getLine(1),"int y1;");

    //signals
    QCOMPARE(mChangedCount,1);
}

void TestDocument::test_set_empty_contents()
{
    initSignalTest();
    mDoc->setContents({});

    QCOMPARE(mDoc->count(),1);
    QCOMPARE(mDoc->getLine(0),"");

    QVERIFY(mDoc->empty());

    //signals
    QCOMPARE(mChangedCount,1);
}

void TestDocument::test_add_line()
{
    mDoc->setContents({"int x1;","int y1;"});

    initSignalTest();
    mDoc->addLine("int z;");

    QCOMPARE(mDoc->count(),3);
    QCOMPARE(mDoc->content(),
             QStringList({"int x1;",
                          "int y1;",
                          "int z;"}));

    //signals
    QCOMPARE(mChangedCount,1);
}

void TestDocument::test_add_lines()
{
    mDoc->setContents({"int x1;","int y1;"});

    initSignalTest();
    mDoc->addLines({"int z;","int q;"});

    QCOMPARE(mDoc->count(),4);
    QCOMPARE(mDoc->content(),
             QStringList({"int x1;",
                          "int y1;",
                          "int z;",
                          "int q;"}));

    //signals
    QCOMPARE(mChangedCount,1);
}

void TestDocument::test_search_segment_index()
{
    QString lineText = "#include <iostream>";
    QVector<int> glyphStartCharList({0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18});
    QCOMPARE(searchForSegmentIdx(glyphStartCharList,lineText.length(),0),0);

}

void TestDocument::test_insert_line()
{
    mDoc->setContents({"int x1;","int y1;"});

    initSignalTest();
    mDoc->insertLine(0,"int p;", true);

    QCOMPARE(mDoc->count(),3);
    QCOMPARE(mDoc->content(),
             QStringList({"int p;",
                          "int x1;",
                          "int y1;"}));

    //signals
    QCOMPARE(mChangedCount,1);
}

void TestDocument::test_insert_line1()
{
    mDoc->setContents({"int x1;","int y1;"});

    initSignalTest();
    mDoc->insertLine(1,"int p;", true);

    QCOMPARE(mDoc->count(),3);
    QCOMPARE(mDoc->content(),
             QStringList({"int x1;",
                          "int p;",
                          "int y1;"}));

    //signals
    QCOMPARE(mChangedCount,1);
}

void TestDocument::test_insert_line2()
{
    mDoc->setContents({"int x1;","int y1;"});

    initSignalTest();
    mDoc->insertLine(2,"int p;", true);

    QCOMPARE(mDoc->count(),3);
    QCOMPARE(mDoc->getLine(0),"int x1;");
    QCOMPARE(mDoc->getLine(1),"int y1;");
    QCOMPARE(mDoc->getLine(2),"int p;");

    //signals
    QCOMPARE(mChangedCount,1);
}

void TestDocument::test_insert_lines()
{
    mDoc->setContents({"int x1;","int y1;"});

    initSignalTest();
    mDoc->insertLines(0,2, true);

    QCOMPARE(mDoc->count(),4);
    QCOMPARE(mDoc->getLine(0),"");
    QCOMPARE(mDoc->getLine(1),"");
    QCOMPARE(mDoc->getLine(2),"int x1;");
    QCOMPARE(mDoc->getLine(3),"int y1;");

    //signals
    QCOMPARE(mChangedCount,1);
}

void TestDocument::test_insert_lines1()
{
    mDoc->setContents({"int x1;","int y1;"});

    initSignalTest();
    mDoc->insertLines(1,2, true);

    QCOMPARE(mDoc->count(),4);
    QCOMPARE(mDoc->getLine(0),"int x1;");
    QCOMPARE(mDoc->getLine(1),"");
    QCOMPARE(mDoc->getLine(2),"");
    QCOMPARE(mDoc->getLine(3),"int y1;");

    //signals
    QCOMPARE(mChangedCount,1);
}

void TestDocument::test_insert_lines2()
{
    mDoc->setContents({"int x1;","int y1;"});

    initSignalTest();
    mDoc->insertLines(2,2, true);

    QCOMPARE(mDoc->count(),4);
    QCOMPARE(mDoc->getLine(0),"int x1;");
    QCOMPARE(mDoc->getLine(1),"int y1;");
    QCOMPARE(mDoc->getLine(2),"");
    QCOMPARE(mDoc->getLine(3),"");

    //signals
    QCOMPARE(mChangedCount,1);
}

void TestDocument::test_delete_line()
{
    mDoc->setContents({"int x1;","int y1;","int z1;"});

    initSignalTest();
    mDoc->deleteLine(0, true);

    QCOMPARE(mDoc->count(),2);
    QCOMPARE(mDoc->getLine(0),"int y1;");
    QCOMPARE(mDoc->getLine(1),"int z1;");

    //signals
    QCOMPARE(mChangedCount,1);
}

void TestDocument::test_delete_line1()
{
    mDoc->setContents({"int x1;","int y1;","int z1;"});

    initSignalTest();
    mDoc->deleteLine(1, true);

    QCOMPARE(mDoc->count(),2);
    QCOMPARE(mDoc->getLine(0),"int x1;");
    QCOMPARE(mDoc->getLine(1),"int z1;");

    //signals
    QCOMPARE(mChangedCount,1);
}

void TestDocument::test_delete_line2()
{
    mDoc->setContents({"int x1;","int y1;","int z1;"});

    initSignalTest();
    mDoc->deleteLine(2, true);

    QCOMPARE(mDoc->count(),2);
    QCOMPARE(mDoc->getLine(0),"int x1;");
    QCOMPARE(mDoc->getLine(1),"int y1;");

    //signals
    QCOMPARE(mChangedCount,1);
}

void TestDocument::test_delete_lines()
{
    mDoc->setContents({"int x1;","int y1;","int z1;"});

    initSignalTest();
    mDoc->deleteLines(0,2, true);

    QCOMPARE(mDoc->count(),1);
    QCOMPARE(mDoc->getLine(0),"int z1;");

    //signals
    QCOMPARE(mChangedCount,1);
}

void TestDocument::test_delete_lines1()
{
    mDoc->setContents({"int x1;","int y1;","int z1;"});

    initSignalTest();
    mDoc->deleteLines(1,2, true);

    QCOMPARE(mDoc->count(),1);
    QCOMPARE(mDoc->getLine(0),"int x1;");

    //signals
    QCOMPARE(mChangedCount,1);
}

void TestDocument::test_delete_all()
{
    mDoc->setContents({"int x1;","int y1;","int z1;"});

    initSignalTest();
    mDoc->deleteLines(0,3, true);

    QCOMPARE(mDoc->count(),1);
    QCOMPARE(mDoc->getLine(0),"");

    QVERIFY(mDoc->empty());

    //signals
    QCOMPARE(mChangedCount,1);
}

void TestDocument::test_put_line()
{
    mDoc->setContents({"int x1;","int y1;","int z1;"});

    initSignalTest();
    mDoc->putLine(0,"test", true);

    QCOMPARE(mDoc->count(),3);
    QCOMPARE(mDoc->getLine(0),"test");
    QCOMPARE(mDoc->getLine(1),"int y1;");
    QCOMPARE(mDoc->getLine(2),"int z1;");

    //signals
    QCOMPARE(mChangedCount,1);
}

void TestDocument::test_put_line1()
{
    mDoc->setContents({"int x1;","int y1;","int z1;"});

    initSignalTest();
    mDoc->putLine(2,"test", true);

    QCOMPARE(mDoc->count(),3);
    QCOMPARE(mDoc->getLine(0),"int x1;");
    QCOMPARE(mDoc->getLine(1),"int y1;");
    QCOMPARE(mDoc->getLine(2),"test");
    //signals
    QCOMPARE(mChangedCount,1);
}

void TestDocument::test_move_line_to1()
{
    mDoc->setContents({"int a;","int b;","int c;","int d;","int e;"});

    initSignalTest();
    mDoc->moveLine(2,4, true);

    QCOMPARE(mDoc->count(),5);
    QCOMPARE(mDoc->content(),
             QStringList({"int a;",
                          "int b;",
                          "int d;",
                          "int e;",
                          "int c;"}));
    //signals
    QCOMPARE(mChangedCount,1);
}

void TestDocument::test_move_line_to2()
{
    mDoc->setContents({"int a;","int b;","int c;","int d;","int e;"});

    initSignalTest();
    mDoc->moveLine(4,2, true);

    QCOMPARE(mDoc->count(),5);
    QCOMPARE(mDoc->content(),
             QStringList({"int a;",
                          "int b;",
                          "int e;",
                          "int c;",
                          "int d;",
                          }));
    //signals
    QCOMPARE(mChangedCount,1);
}

void TestDocument::test_clear()
{
    QByteArray encoding;

    mDoc->loadFromFile("resources/test1.cpp",ENCODING_AUTO_DETECT,encoding);

    initSignalTest();
    mDoc->clear();

    QCOMPARE(1, mDoc->count());

    QVERIFY(mDoc->empty());

    QCOMPARE(mChangedCount, 1);
}

void TestDocument::test_content_changed()
{
    QList<DocumentChangeSet> batches;
    connect(mDoc.get(), &Document::contentChanged, this,
            [&batches](const DocumentChangeSet &changes, bool, int, bool){
        batches.append(changes);
    });
    auto checkEntry = [](const DocumentChange &change, DocumentChangeKind kind,
                         int line, int count) {
        return change.kind == kind && change.line == line && change.count == count;
    };

    // setText on a fresh doc: delete the initial empty line + insert all,
    // one batch, inserts coalesced
    mDoc->setText("a\nb\nc");
    QCOMPARE(batches.count(), 1);
    QCOMPARE(batches[0].count(), 2);
    QVERIFY(checkEntry(batches[0][0], DocumentChangeKind::Delete, 0, 1));
    QVERIFY(checkEntry(batches[0][1], DocumentChangeKind::Insert, 0, 3));

    // setText again: delete all + insert all, still one batch
    batches.clear();
    mDoc->setText("x\ny");
    QCOMPARE(batches.count(), 1);
    QCOMPARE(batches[0].count(), 2);
    QVERIFY(checkEntry(batches[0][0], DocumentChangeKind::Delete, 0, 3));
    QVERIFY(checkEntry(batches[0][1], DocumentChangeKind::Insert, 0, 2));

    // clear: delete all lines but the last, then set the last one empty
    mDoc->setContents({"a","b","c"});
    batches.clear();
    mDoc->clear();
    QCOMPARE(batches.count(), 1);
    QCOMPARE(batches[0].count(), 2);
    QVERIFY(checkEntry(batches[0][0], DocumentChangeKind::Delete, 0, 2));
    QVERIFY(checkEntry(batches[0][1], DocumentChangeKind::SetLine, 0, 1));

    // clear on an already-empty doc: no changes, no signal
    batches.clear();
    mDoc->clear();
    QCOMPARE(batches.count(), 0);

    // putLine with unchanged text: not recorded
    batches.clear();
    mDoc->putLine(0, "", true);
    QCOMPARE(batches.count(), 0);

    // putLine with changed text: SetLine
    batches.clear();
    mDoc->putLine(0, "hello", true);
    QCOMPARE(batches.count(), 1);
    QVERIFY(checkEntry(batches[0][0], DocumentChangeKind::SetLine, 0, 1));

    // same-index consecutive deletes coalesce within one batch
    mDoc->setText("a\nb\nc\nd");
    batches.clear();
    mDoc->beginUpdate();
    mDoc->deleteLine(1, true);
    mDoc->deleteLine(1, true);
    mDoc->endUpdate();
    QCOMPARE(batches.count(), 1);
    QCOMPARE(batches[0].count(), 1);
    QVERIFY(checkEntry(batches[0][0], DocumentChangeKind::Delete, 1, 2));

    // no cross-kind merging: insert then delete stay separate entries
    batches.clear();
    mDoc->beginUpdate();
    mDoc->insertLine(0, "new", true);
    mDoc->deleteLine(0, true);
    mDoc->endUpdate();
    QCOMPARE(batches.count(), 1);
    QCOMPARE(batches[0].count(), 2);
    QVERIFY(checkEntry(batches[0][0], DocumentChangeKind::Insert, 0, 1));
    QVERIFY(checkEntry(batches[0][1], DocumentChangeKind::Delete, 0, 1));

    // Move entry: line=from, count=to
    batches.clear();
    mDoc->moveLine(0, 1, true);
    QCOMPARE(batches.count(), 1);
    QVERIFY(checkEntry(batches[0][0], DocumentChangeKind::Move, 0, 1));
}

void TestDocument::test_reparse()
{
    QSignalSpy reparseSpy(mDoc.get(), &Document::linesReparsed);

    // setSyntaxer reparses the whole (empty) document itself
    mDoc->setSyntaxer(std::make_shared<CppSyntaxer>());
    QCOMPARE(reparseSpy.count(), 1);

    // the edit primitives reparse synchronously: the document manages its
    // syntax states without any view attached
    reparseSpy.clear();
    mDoc->putLine(0, "int main() {", false);
    QCOMPARE(mDoc->braceLevel(0), 1);
    QCOMPARE(reparseSpy.count(), 1);
    QCOMPARE(reparseSpy.takeFirst().at(0).toInt(), 0);

    reparseSpy.clear();
    mDoc->insertLine(1, "}", false);
    QCOMPARE(mDoc->braceLevel(1), 0);
    QCOMPARE(reparseSpy.count(), 1);
    QCOMPARE(reparseSpy.takeFirst().at(0).toInt(), 1);

    // an unchanged putLine still reparses (and emits): its job is also to
    // repair syntax states from this line onward, which may be stale after
    // earlier edits even when this line's text is unchanged
    reparseSpy.clear();
    mDoc->putLine(1, "}", false);
    QCOMPARE(reparseSpy.count(), 1);

    // parseToEnd: editing line 0 reparses forward until the states converge
    reparseSpy.clear();
    mDoc->putLine(0, "void f() {}", true);
    QCOMPARE(mDoc->braceLevel(0), 0);
    QCOMPARE(reparseSpy.count(), 1);
}

void TestDocument::test_delete_lines_reparse_scope()
{
    mDoc->setSyntaxer(std::make_shared<CppSyntaxer>());
    mDoc->setContents({"0", "1", "2", "3", "4", "5", "6", "7"});
    QSignalSpy reparseSpy(mDoc.get(), &Document::linesReparsed);

    mDoc->deleteLines(2, 3, true);
    QCOMPARE(reparseSpy.count(), 1);
    QList<QVariant> args = reparseSpy.takeFirst();
    QCOMPARE(args.at(0).toInt(), 2);
    QCOMPARE(args.at(1).toInt(), 3);

    reparseSpy.clear();
    mDoc->deleteLines(1, 1, true);
    QCOMPARE(reparseSpy.count(), 1);
    args = reparseSpy.takeFirst();
    QCOMPARE(args.at(0).toInt(), 1);
    QCOMPARE(args.at(1).toInt(), 2);

    reparseSpy.clear();
    int eof = mDoc->count();
    mDoc->deleteLines(eof - 1, 1, true);
    QCOMPARE(reparseSpy.count(), 1);
    args = reparseSpy.takeFirst();
    QCOMPARE(args.at(0).toInt(), eof - 1);
    QCOMPARE(args.at(1).toInt(), INT_MAX);

    mDoc->setText("int before;\n"
                  "/* comment\n"
                  "deleted 1\n"
                  "deleted 2\n"
                  "*/\n"
                  "int after;\n"
                  "int tail;");
    reparseSpy.clear();
    mDoc->deleteLines(2, 3, true);
    QCOMPARE(reparseSpy.count(), 1);
    args = reparseSpy.takeFirst();
    QCOMPARE(args.at(0).toInt(), 2);
    QCOMPARE(args.at(1).toInt(), mDoc->count());
    auto syntaxer = mDoc->createSyntaxerInstance();
    QVERIFY(syntaxer->isCommentNotFinished(mDoc->getSyntaxState(2)));
    QVERIFY(syntaxer->isCommentNotFinished(mDoc->getSyntaxState(3)));
}

void TestDocument::test_insert_lines_deferred_reparse()
{
    mDoc->setSyntaxer(std::make_shared<CppSyntaxer>());
    mDoc->setContents({"int a;", "int b;"});
    QSignalSpy reparseSpy(mDoc.get(), &Document::linesReparsed);

    mDoc->insertLines(1, 2, false);
    QCOMPARE(reparseSpy.count(), 1);
    QList<QVariant> args = reparseSpy.takeFirst();
    QCOMPARE(args.at(0).toInt(), 1);
    QCOMPARE(args.at(1).toInt(), 3);

    mDoc->setContents({"int a;", "int b;"});
    reparseSpy.clear();
    int reparsedLines = 0;
    QObject context;
    connect(mDoc.get(), &Document::linesReparsed, &context,
            [&](int firstLine, int endLine) {
        reparsedLines += endLine - firstLine;
    });
    mDoc->beginUpdate();
    mDoc->insertLinesDeferred(1, 3);
    mDoc->putLine(1, "int one;", false);
    mDoc->putLine(2, "", false);
    mDoc->putLine(3, "int three;", true);
    mDoc->endUpdate();

    QCOMPARE(mDoc->content(), QStringList({"int a;", "int one;", "", "int three;", "int b;"}));
    QCOMPARE(reparsedLines, 3);
    QCOMPARE(reparseSpy.count(), 3);
    for (int line = 0; line < mDoc->count(); ++line)
        QVERIFY(mDoc->getSyntaxState(line));
}

void TestDocument::test_gas_directive_state_cascade()
{
    mDoc->setSyntaxer(std::make_shared<GASSyntaxer>());
    mDoc->setText("mov eax, ebx\n"
                  ".intel_syntax noprefix\n"
                  "mov ecx, edx\n"
                  "mov esi, edi");
    auto checkState = [&](int line, GASSyntaxer::SyntaxMode mode, bool prefix) {
        auto state = std::dynamic_pointer_cast<GASSyntaxer::GASSyntaxState>(
                    mDoc->getSyntaxState(line));
        QVERIFY(state);
        QCOMPARE(state->syntaxMode, mode);
        QCOMPARE(state->prefixRegisterNames, prefix);
    };
    checkState(0, GASSyntaxer::SyntaxMode::ATT, true);
    checkState(2, GASSyntaxer::SyntaxMode::Intel, false);
    checkState(3, GASSyntaxer::SyntaxMode::Intel, false);

    mDoc->deleteLine(1, true);
    checkState(1, GASSyntaxer::SyntaxMode::ATT, true);
    checkState(2, GASSyntaxer::SyntaxMode::ATT, true);

    mDoc->insertLine(1, ".intel_syntax noprefix", true);
    checkState(2, GASSyntaxer::SyntaxMode::Intel, false);
    checkState(3, GASSyntaxer::SyntaxMode::Intel, false);

    mDoc->putLine(1, ".att_syntax prefix", true);
    checkState(2, GASSyntaxer::SyntaxMode::ATT, true);
    checkState(3, GASSyntaxer::SyntaxMode::ATT, true);

    mDoc->setText("mov eax, ebx\n"
                  ".intel_syntax noprefix\n"
                  "mov ecx, edx\n"
                  ".att_syntax prefix\n"
                  "mov esi, edi");
    mDoc->deleteLines(1, 2, true);
    checkState(1, GASSyntaxer::SyntaxMode::ATT, true);
    checkState(2, GASSyntaxer::SyntaxMode::ATT, true);
}

void TestDocument::test_find_last_line_by_seq()
{
    mDoc=std::make_shared<Document>();
    QByteArray encoding;

    mDoc->loadFromFile("resources/test1.cpp",ENCODING_AUTO_DETECT,encoding);
    QCOMPARE(mDoc->count(),6);
    size_t seq = mDoc->getLineSeq(1);
    {
        Document::LockGuard guard(mDoc.get());
        QVERIFY(mDoc->isLineSeqExistsNoLock(seq));
        QVERIFY(!mDoc->isLineSeqExistsNoLock(seq + 1000000));
    }
    const size_t nextSeq = mDoc->getLineSeq(2);
    mDoc->deleteLine(1, false);
    {
        Document::LockGuard guard(mDoc.get());
        QVERIFY(!mDoc->isLineSeqExistsNoLock(seq));
        QVERIFY(mDoc->isLineSeqExistsNoLock(nextSeq));
    }
}

void TestDocument::test_line_seq_index_compaction()
{
    mDoc = std::make_shared<Document>();
    {
        Document::LockGuard guard(mDoc.get());
        QVERIFY(!mDoc->isLineSeqExistsNoLock(0));
    }
    QStringList lines;
    const int total = 3000;
    for (int i = 0; i < total; ++i)
        lines.append(QStringLiteral("line %1").arg(i));
    mDoc->setContents(lines);
    QCOMPARE(mDoc->count(), total);

    QVector<size_t> seqs;
    seqs.reserve(total);
    {
        Document::LockGuard guard(mDoc.get());
        for (int i = 0; i < total; ++i) {
            seqs.append(mDoc->getLineSeq(i));
            QVERIFY(mDoc->isLineSeqExistsNoLock(seqs.last()));
        }
        QVERIFY(!mDoc->isLineSeqExistsNoLock(seqs.first() - 1));
    }

    mDoc->deleteLines(400, 2400, false);
    QCOMPARE(mDoc->count(), 600);
    {
        Document::LockGuard guard(mDoc.get());
        for (int i = 0; i < total; ++i) {
            const bool expected = i < 400 || i >= 2800;
            QCOMPARE(mDoc->isLineSeqExistsNoLock(seqs[i]), expected);
        }
    }

    const size_t firstSurviving = seqs[10];
    mDoc->insertLine(1, "inserted", false);
    {
        Document::LockGuard guard(mDoc.get());
        QVERIFY(mDoc->isLineSeqExistsNoLock(mDoc->getLineSeq(1)));
        QVERIFY(mDoc->isLineSeqExistsNoLock(firstSurviving));
    }

    mDoc->moveLine(1, 100, false);
    {
        Document::LockGuard guard(mDoc.get());
        QVERIFY(mDoc->isLineSeqExistsNoLock(mDoc->getLineSeq(100)));
    }

    const int countBeforeDeferred = mDoc->count();
    mDoc->insertLinesDeferred(0, 150);
    QCOMPARE(mDoc->count(), countBeforeDeferred + 150);
    {
        Document::LockGuard guard(mDoc.get());
        for (int i = 0; i < 150; ++i)
            QVERIFY(mDoc->isLineSeqExistsNoLock(mDoc->getLineSeq(i)));
        QVERIFY(mDoc->isLineSeqExistsNoLock(mDoc->getLineSeq(150)));
    }

    mDoc->setText("only one line");
    QCOMPARE(mDoc->count(), 1);
    {
        Document::LockGuard guard(mDoc.get());
        for (size_t seq : seqs)
            QVERIFY(!mDoc->isLineSeqExistsNoLock(seq));
    }
}

void TestDocument::test_glyph_char_list_packed_widths()
{
    mDoc = std::make_shared<Document>();
    QString pattern;
    pattern.append(QLatin1Char('a'));
    pattern.append(QChar(QChar::highSurrogate(0x1F642)));
    pattern.append(QChar(QChar::lowSurrogate(0x1F642)));
    pattern.append(QLatin1Char('e'));
    pattern.append(QChar(0x0301));

    const QList<int> lengths{0, 1, 2, 200, 255, 256, 257, 65534, 65535, 65536, 70000};
    for (int targetLen : lengths) {
        QString text;
        while (text.length() + pattern.length() <= targetLen)
            text.append(pattern);
        if (text.length() < targetLen)
            text.append(QString(targetLen - text.length(), QLatin1Char('z')));
        QCOMPARE(text.length(), targetLen);

        if (mDoc->count() == 0)
            mDoc->setContents(QStringList{text});
        else
            mDoc->putLine(0, text, false);

        const PackedIntList expectedList = calcGlyphStartCharList(text);
        const QVector<int> expected = expectedList.toVector();
        QCOMPARE(mDoc->getGlyphStartCharList(0).toVector(), expected);
        QCOMPARE(mDoc->getGlyphStartCharList(0, text).toVector(), expected);
        QCOMPARE(mDoc->glyphCount(0), expected.size());

        const int glyphSteps = qMax(1, expected.size() / 40);
        for (int gi = 0; gi < expected.size(); gi += glyphSteps) {
            QCOMPARE(mDoc->glyphStartChar(0, gi), expected[gi]);
            const int expectedLen = (gi + 1 < expected.size())
                    ? expected[gi + 1] - expected[gi]
                    : targetLen - expected[gi];
            QCOMPARE(mDoc->glyphLength(0, gi), expectedLen);
            QCOMPARE(mDoc->glyphEndChar(0, gi), expected[gi] + expectedLen);
        }

        QList<int> charPositions{0, qMax(0, targetLen - 1), targetLen};
        for (int ch = 0; ch <= targetLen; ch += qMax(1, targetLen / 60))
            charPositions.append(ch);
        for (int ch : charPositions) {
            const int gIdx = searchForSegmentIdx(expected, targetLen, ch);
            QCOMPARE(mDoc->charToGlyphIndex(0, ch), gIdx);
            QCOMPARE(mDoc->charToGlyphStartChar(0, ch), expected.value(gIdx, targetLen));
        }
    }

    // COW detach on plain append into reserved capacity
    PackedIntList plainA;
    for (int i = 0; i < 50; ++i)
        plainA.append(i * 2);
    PackedIntList plainB = plainA;
    plainB.append(200);
    QCOMPARE(plainA.length(), 50);
    QCOMPARE(plainA[49], 98);
    QCOMPARE(plainB.length(), 51);
    QCOMPARE(plainB[50], 200);
    QVERIFY(plainB != plainA);
    plainB.set(0, 77);
    QCOMPARE(plainB[0], 77);
    QCOMPARE(plainA[0], 0);
    plainB.set(1, 300); // set() also widens from 1B to 2B on a separate COW buffer
    QCOMPARE(plainB[1], 300);
    QCOMPARE(plainA[1], 2);
    plainA.append(100);
    QCOMPARE(plainA.length(), 51);
    plainB.clear();
    QVERIFY(plainB.isEmpty());

    // COW snapshots and append auto-widening stay value-independent
    mDoc->putLine(0, QString(70000, QLatin1Char('x')), false);
    PackedIntList docCopy = mDoc->getGlyphStartCharList(0);
    PackedIntList narrow = calcGlyphStartCharList(QString(100, QLatin1Char('a')));
    PackedIntList narrowCopy = narrow;
    expandGlyphStartCharList(QString(70000, QLatin1Char('b')), 70000, narrow);
    QCOMPARE(narrowCopy.length(), 100);
    QCOMPARE(narrowCopy[99], 99);
    QCOMPARE(narrow.length(), narrowCopy.length() + 70000);
    for (int i = narrowCopy.length(); i < narrow.length(); i += 5000)
        QCOMPARE(narrow[i], 70000 + i - narrowCopy.length());
    expandGlyphStartCharList(QString(), 0, narrow);
    PackedIntList singleAppend;
    singleAppend.append(10);
    singleAppend.append(255);
    singleAppend.append(256);
    singleAppend.append(65535);
    singleAppend.append(65536);
    QCOMPARE(singleAppend.length(), 5);
    QCOMPARE(singleAppend[0], 10);
    QCOMPARE(singleAppend[1], 255);
    QCOMPARE(singleAppend[2], 256);
    QCOMPARE(singleAppend[3], 65535);
    QCOMPARE(singleAppend[4], 65536);

    // Mid-loop 1B -> 2B widening in expandGlyphStartCharList
    PackedIntList cross256 = calcGlyphStartCharList(QString(10, QLatin1Char('a')));
    expandGlyphStartCharList(QString(600, QLatin1Char('b')), 200, cross256);
    QCOMPARE(cross256.length(), 610);
    for (int i = 0; i < cross256.length(); ++i) {
        const int expected = (i < 10) ? i : 200 + (i - 10);
        QCOMPARE(cross256[i], expected);
    }

    // Logical equality holds across different storage widths
    PackedIntList narrowEq;
    narrowEq.append(1);
    narrowEq.append(2);
    PackedIntList wideEq;
    wideEq.append(1);
    wideEq.append(70000);
    wideEq.set(1, 2);
    QVERIFY(narrowEq == wideEq);
    mDoc->putLine(0, QString(10, QLatin1Char('y')), false);
    QCOMPARE(docCopy.length(), 70000);
    QCOMPARE(docCopy[69999], 69999);

    mDoc->setText("");
    QVERIFY(mDoc->getGlyphStartCharList(0).isEmpty());
    QCOMPARE(mDoc->glyphCount(0), 0);
}

void TestDocument::test_crash_on_debian_amd_64()
{
    mDoc=std::make_shared<Document>();
    QByteArray encoding;

    mDoc->loadFromFile("resources/queue1.cpp",ENCODING_AUTO_DETECT,encoding);

    QCOMPARE(mDoc->getLine(0), "#include <iostream>");
    QCOMPARE(mDoc->charToGlyphIndex(0, 0),0);
}

void TestDocument::test_fold_state_dirty()
{
    // foldStateDirty is delivered as a contentChanged parameter
    bool foldStateDirty = false;
    connect(mDoc.get(), &Document::contentChanged, this,
            [&](const DocumentChangeSet &, bool dirty, int){
        foldStateDirty = dirty;
    });

    mDoc->setSyntaxer(std::make_shared<CppSyntaxer>());
    mDoc->setText("int main() {\n    int x = 1;\n}\n");
    // reparseAll is wholesale: always dirty
    QVERIFY(foldStateDirty);

    // an edit that cannot change the block pairing leaves the flag clear
    mDoc->putLine(1, "    int x = 2;", false);
    QVERIFY(!foldStateDirty);

    // inserting a plain line: still clear
    mDoc->insertLine(2, "    int y = 3;", false);
    QVERIFY(!foldStateDirty);

    // inserting a line that opens a block: dirty (its fresh state carries
    // a blockStarted delta)
    mDoc->insertLine(2, "    if (x) {", false);
    QVERIFY(foldStateDirty);

    // editing inside the new block without touching braces: clear again
    mDoc->putLine(3, "    int z = 4;", false);
    QVERIFY(!foldStateDirty);

    // deleting a plain line without reparse: clear
    mDoc->deleteLine(1, false);
    QVERIFY(!foldStateDirty);

    // deleting a line that opens a block without reparse: dirty via the
    // deleted line's stored state
    mDoc->deleteLine(1, false); // deletes "    if (x) {"
    QVERIFY(foldStateDirty);

    // replacing a brace line via putLine: dirty
    mDoc->putLine(2, "    int w = 5;", false); // replaces "}"
    QVERIFY(foldStateDirty);

    // moving a plain line among plain lines: clear
    mDoc->setText("int main() {\n    int a;\n    int b;\n    int c;\n}\n");
    mDoc->moveLine(1, 2, false); // moves "    int a;" after "    int b;"
    QVERIFY(!foldStateDirty);

    // moving a brace line: dirty via the moved line's stored state
    mDoc->moveLine(0, 1, false); // moves "int main() {"
    QVERIFY(foldStateDirty);
}

void TestDocument::test_reparse_freeze_line_follows_edits()
{
    mDoc->setSyntaxer(std::make_shared<TextSyntaxer>());
    int freezeLine = -1;
    connect(mDoc.get(), &Document::contentChanged, this,
            [&](const DocumentChangeSet &, bool, int line, bool) {
        freezeLine = line;
    });

    mDoc->setText("0\n1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n11\n12\n13\n14\n15");
    mDoc->beginUpdate();
    mDoc->putLine(5, "changed", false);
    mDoc->insertLines(2, 3, false);
    mDoc->endUpdate();
    QCOMPARE(freezeLine, 9);

    mDoc->setText("0\n1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n11\n12\n13\n14\n15");
    mDoc->beginUpdate();
    mDoc->putLine(5, "changed", false);
    mDoc->deleteLines(2, 2, false);
    mDoc->endUpdate();
    QCOMPARE(freezeLine, 4);

    mDoc->setSyntaxer(std::make_shared<CppSyntaxer>());
    mDoc->setText("void f() {\n}");
    mDoc->deleteLine(1, true);
    QCOMPARE(freezeLine, mDoc->count());
}

void TestDocument::test_edit_operations_are_batched()
{
    // contract: every public content edit operation runs inside exactly
    // one update batch: changing() once, contentChanged() once (with the
    // change set), changed() once, and inUpdate() is false afterwards
    int changingCount = 0;
    int contentChangedCount = 0;
    int changedCount = 0;
    connect(mDoc.get(), &Document::changing, this, [&]{
        changingCount++;
    });
    connect(mDoc.get(), &Document::contentChanged, this,
            [&](const DocumentChangeSet &changes, bool, int, bool){
        contentChangedCount++;
        QVERIFY(!changes.isEmpty());
    });
    connect(mDoc.get(), &Document::changed, this, [&]{
        changedCount++;
    });

    QString fixture = writeFixture("batch_fixture.txt", "line0\nline1\nline2\nline3\n");
    auto verify = [&](const char *name, const auto &op) {
        mDoc->setText("line0\nline1\nline2\nline3");
        changingCount = 0;
        contentChangedCount = 0;
        changedCount = 0;
        op();
        QVERIFY2(changingCount == 1, name);
        QVERIFY2(contentChangedCount == 1, name);
        QVERIFY2(changedCount == 1, name);
        QVERIFY2(!mDoc->inUpdate(), name);
    };

    verify("setText", [&]{ mDoc->setText("a\nb"); });
    verify("setContents", [&]{ mDoc->setContents({"a", "b"}); });
    verify("putLine", [&]{ mDoc->putLine(0, "changed", false); });
    verify("addLine", [&]{ mDoc->addLine("new"); });
    verify("addLines", [&]{ mDoc->addLines({"a", "b"}); });
    verify("insertLine", [&]{ mDoc->insertLine(1, "ins", false); });
    verify("insertLines", [&]{ mDoc->insertLines(1, 2, false); });
    verify("deleteLine", [&]{ mDoc->deleteLine(1, false); });
    verify("deleteLines", [&]{ mDoc->deleteLines(1, 2, false); });
    verify("moveLine", [&]{ mDoc->moveLine(0, 2, false); });
    verify("clear", [&]{ mDoc->clear(); });
    verify("loadFromFile", [&]{
        QByteArray encoding;
        mDoc->loadFromFile(fixture, ENCODING_AUTO_DETECT, encoding);
    });

    // an explicit outer batch coalesces several operations into one
    // notification round
    mDoc->setText("line0\nline1\nline2\nline3");
    changingCount = 0;
    contentChangedCount = 0;
    changedCount = 0;
    mDoc->beginUpdate();
    mDoc->insertLine(1, "a", false);
    mDoc->putLine(2, "b", false);
    mDoc->deleteLine(3, false);
    mDoc->endUpdate();
    QCOMPARE(changingCount, 1);
    QCOMPARE(contentChangedCount, 1);
    QCOMPARE(changedCount, 1);
    QVERIFY(!mDoc->inUpdate());
}

void TestDocument::test_content_version()
{
    // the content version is bumped once per batch that changes content;
    // background wrap-layout workers use it to abort stale computations
    Document initialDocument;
    QCOMPARE(initialDocument.contentVersion(), 1);
    int v0 = mDoc->contentVersion();
    mDoc->setText("line0\nline1\nline2\nline3");
    QCOMPARE(mDoc->contentVersion(), v0 + 1);

    mDoc->putLine(0, "changed", false);
    QCOMPARE(mDoc->contentVersion(), v0 + 2);

    // several edits inside one outer batch bump it only once
    mDoc->beginUpdate();
    mDoc->insertLine(1, "a", false);
    mDoc->putLine(2, "b", false);
    mDoc->deleteLine(3, false);
    mDoc->endUpdate();
    QCOMPARE(mDoc->contentVersion(), v0 + 3);

    // a batch without content changes does not bump it
    mDoc->beginUpdate();
    mDoc->endUpdate();
    QCOMPARE(mDoc->contentVersion(), v0 + 3);
}


void TestDocument::initSignalTest()
{
    mChangedCount=0;
    connect(mDoc.get(), &Document::changed, this, &TestDocument::onChanged);
}

void TestDocument::onChanged()
{
    mChangedCount++;
}

void TestDocumentHelpers::test_calcGlyphStartCharList()
{
    QString s{"int 测试();"};
    QVector<int> startChars = calcGlyphStartCharList(s).toVector();
    QVector<int> expects{0,1,2,3,4,5,6,7,8};
    QCOMPARE(startChars, expects);
}

void TestDocumentHelpers::test_calcSegmentInterval()
{
    QVector<int> segments{0,3,11,20};
    int maxVal=25;
    QVector<int> expects{3,8,9,5};
    for(int i=0;i<segments.length();i++) {
        QCOMPARE(calcSegmentInterval(segments,maxVal,i), expects[i]);
    }
}

void TestDocumentHelpers::test_segmentIntervalStart()
{
    QVector<int> segments{0,3,11,20};
    int maxVal=25;
    QVector<int> expects{0,3,11,20,25};
    for(int i=0;i<expects.length();i++) {
        QCOMPARE(segmentIntervalStart(segments,maxVal,i), expects[i]);
    }
}

void TestDocumentHelpers::test_searchForSegmentIdx()
{
    QVector<int> segments{0,3,11};
    int maxVal=15;
    QCOMPARE(searchForSegmentIdx(segments,maxVal,0), 0);
    QCOMPARE(searchForSegmentIdx(segments,maxVal,1), 0);
    QCOMPARE(searchForSegmentIdx(segments,maxVal,2), 0);
    QCOMPARE(searchForSegmentIdx(segments,maxVal,3), 1);
    QCOMPARE(searchForSegmentIdx(segments,maxVal,4), 1);
    QCOMPARE(searchForSegmentIdx(segments,maxVal,5), 1);
    QCOMPARE(searchForSegmentIdx(segments,maxVal,6), 1);
    QCOMPARE(searchForSegmentIdx(segments,maxVal,7), 1);
    QCOMPARE(searchForSegmentIdx(segments,maxVal,8), 1);
    QCOMPARE(searchForSegmentIdx(segments,maxVal,9), 1);
    QCOMPARE(searchForSegmentIdx(segments,maxVal,10), 1);
    QCOMPARE(searchForSegmentIdx(segments,maxVal,11), 2);
    QCOMPARE(searchForSegmentIdx(segments,maxVal,12), 2);
    QCOMPARE(searchForSegmentIdx(segments,maxVal,13), 2);
    QCOMPARE(searchForSegmentIdx(segments,maxVal,14), 2);
    QCOMPARE(searchForSegmentIdx(segments,maxVal,15), 3);
    QCOMPARE(searchForSegmentIdx(segments,maxVal,16), 3);
}

}

namespace QSynedit {
void TestDocument::test_code_block_delta_lexical_context()
{
    mDoc->setSyntaxer(std::make_shared<CppSyntaxer>());

    // braces inside block comments don't count
    mDoc->setText("/* { */\nint main() {\n/* {\n*/\n}");
    QCOMPARE(mDoc->blockStarted(0), 0);
    QCOMPARE(mDoc->blockEnded(0), 0);
    QCOMPARE(mDoc->blockStarted(1), 1);
    QCOMPARE(mDoc->blockStarted(2), 0);
    QCOMPARE(mDoc->blockEnded(4), 1);

    // line comment doesn't affect the next line
    mDoc->setText("// {\nint x;");
    QCOMPARE(mDoc->blockStarted(0), 0);
    QCOMPARE(mDoc->blockStarted(1), 0);

    // braces in string/char literals don't count
    mDoc->setText("const char *s = \"{\";\nchar c = '}';");
    QCOMPARE(mDoc->blockStarted(0), 0);
    QCOMPARE(mDoc->blockEnded(0), 0);
    QCOMPARE(mDoc->blockStarted(1), 0);
    QCOMPARE(mDoc->blockEnded(1), 0);

    // same-line {} cancels out; }{ yields one ended plus one started
    mDoc->setText("int main() {}\n}{");
    QCOMPARE(mDoc->blockStarted(0), 0);
    QCOMPARE(mDoc->blockEnded(0), 0);
    QCOMPARE(mDoc->blockStarted(1), 1);
    QCOMPARE(mDoc->blockEnded(1), 1);

    // an unclosed block comment swallows the braces below...
    mDoc->setText("int a;\nvoid f() {\n    x++;\n}");
    QCOMPARE(mDoc->blockStarted(1), 1);
    mDoc->insertLine(1, "/*", true);
    QCOMPARE(mDoc->blockStarted(2), 0); // swallowed by the comment
    QCOMPARE(mDoc->blockStarted(1), 0); // "/*" itself has no brace
    QCOMPARE(mDoc->blockEnded(4), 0);   // "}" is inside the comment too
    // ...and completing the comment makes them count again
    mDoc->insertLine(2, "*/", true);
    QCOMPARE(mDoc->blockStarted(3), 1);
    QCOMPARE(mDoc->blockEnded(5), 1);
}


void TestDocument::test_indent_style_default_and_setter()
{
    QCOMPARE(mDoc->getIndentType(), IndentStyleType::Tab);
    QCOMPARE(mDoc->getIndentWidth(), 4);
    QVERIFY(!mDoc->modified());

    QSignalSpy spy(mDoc.get(), &Document::indentStyleChanged);
    mDoc->setIndentStyle(IndentStyleType::Spaces, 3);
    QCOMPARE(mDoc->getIndentType(), IndentStyleType::Spaces);
    QCOMPARE(mDoc->getIndentWidth(), 3);
    QCOMPARE(spy.count(), 1);
    QVERIFY(!mDoc->modified());

    mDoc->setIndentStyle(IndentStyleType::Spaces, 3);
    QCOMPARE(spy.count(), 1);

    mDoc->setIndentStyle(IndentStyleType::Spaces, 0);
    QCOMPARE(mDoc->getIndentWidth(), 1);
    mDoc->setIndentStyle(IndentStyleType::Spaces, 99);
    QCOMPARE(mDoc->getIndentWidth(), 16);
    QVERIFY(!mDoc->modified());
}

void TestDocument::test_indent_style_detection()
{
    mDoc->setSyntaxer(std::make_shared<CppSyntaxer>());
    QByteArray realEncoding;
    auto loadText = [&](const QString &name, const QString &text) {
        const QString path = writeFixture(name, text.toUtf8());
        mDoc->loadFromFile(path, ENCODING_AUTO_DETECT, realEncoding);
    };

    loadText("indent_tabs.txt", "int f() {\n\tif (a) {\n\t\treturn 1;\n\t}\n\treturn 0;\n}\n");
    QCOMPARE(mDoc->getIndentType(), IndentStyleType::Tab);
    QVERIFY(!mDoc->modified());

    loadText("indent_sp3.txt", "if (a) {\n   f();\n   if (b) {\n      g();\n   }\n}\n");
    QCOMPARE(mDoc->getIndentType(), IndentStyleType::Spaces);
    QCOMPARE(mDoc->getIndentWidth(), 3);
    QVERIFY(!mDoc->modified());

    loadText("indent_sp2.txt", "if (a) {\n  f();\n  if (b) {\n    g();\n  }\n}\n");
    QCOMPARE(mDoc->getIndentType(), IndentStyleType::Spaces);
    QCOMPARE(mDoc->getIndentWidth(), 2);

    loadText("indent_sp8.txt", "if (a) {\n        f();\n        if (b) {\n                g();\n        }\n}\n");
    QCOMPARE(mDoc->getIndentType(), IndentStyleType::Spaces);
    QCOMPARE(mDoc->getIndentWidth(), 8);

    const QString sp4 = QString(4, ' ');
    const QString align17 = QString(17, ' ');
    loadText("indent_sp4_align.txt", "void f() {\n" + sp4 + "a(\n" + align17 + "x);\n" + sp4 + "b();\n}\n");
    QCOMPARE(mDoc->getIndentType(), IndentStyleType::Spaces);
    QCOMPARE(mDoc->getIndentWidth(), 4);

    loadText("indent_sp3_single_level.txt", "int f() {\n   return 1;\n}\n");
    QCOMPARE(mDoc->getIndentType(), IndentStyleType::Spaces);
    QCOMPARE(mDoc->getIndentWidth(), 3);

    // No leading indentation anywhere -> keep pre-existing style
    mDoc->setIndentStyle(IndentStyleType::Spaces, 2);
    loadText("indent_flat.txt", "int a = 1;\nint b = 2;\n");
    QCOMPARE(mDoc->getIndentType(), IndentStyleType::Spaces);
    QCOMPARE(mDoc->getIndentWidth(), 2);

    // Tie between Tab and Spaces -> undetectable, keep pre-existing style
    mDoc->setIndentStyle(IndentStyleType::Spaces, 6);
    loadText("indent_tie.txt", "\tfoo\n  bar\n");
    QCOMPARE(mDoc->getIndentType(), IndentStyleType::Spaces);
    QCOMPARE(mDoc->getIndentWidth(), 6);

    // Pure 1-space indentation -> fallback width 4
    loadText("indent_one_noise.txt", "x {\n a();\n b();\n}\n");
    QCOMPARE(mDoc->getIndentType(), IndentStyleType::Spaces);
    QCOMPARE(mDoc->getIndentWidth(), 4);

    // Block comment lines (with or without leading '*') mixed with 3-space code -> Spaces(3)
    loadText("indent_sp3_with_star_comments.txt",
             "/*\n * 1\n * 2\n */\nvoid f() {\n   /*\n    * 3\n    */\n   if (type == 1) {\n      printf(\"x\");\n   }\n}\n");
    QCOMPARE(mDoc->getIndentType(), IndentStyleType::Spaces);
    QCOMPARE(mDoc->getIndentWidth(), 3);

    // Non-'*' block comment bodies, '/*' lines, and tabs inside block comments are all skipped
    loadText("indent_sp3_nonstar_comments.txt",
             "/* top header\n  two spaces comment text\n\tcomment tab line\n      six spaces text\n*/\n"
             "int f() {\n   /* one-line block comment with arbitrary text */\n   if (a) {\n"
             "\t\t/* leading tab inside comment line */\n      plain_value = 2;\n   }\n   // // not block /*\n   return 1;\n}\n");
    QCOMPARE(mDoc->getIndentType(), IndentStyleType::Spaces);
    QCOMPARE(mDoc->getIndentWidth(), 3);

    // Empty file -> keep pre-existing style
    mDoc->setIndentStyle(IndentStyleType::Tab, 4);
    const QString emptyPath = writeFixture("indent_empty.txt", QByteArray());
    mDoc->loadFromFile(emptyPath, ENCODING_AUTO_DETECT, realEncoding);
    QCOMPARE(mDoc->getIndentType(), IndentStyleType::Tab);

    // Whitespace-only lines do not consume the 200 non-blank sample budget
    QString blanksThenSpaces;
    for (int i = 0; i < 250; ++i)
        blanksThenSpaces += "\n";
    blanksThenSpaces += "   a();\n      b();\n";
    loadText("indent_blanks_budget.txt", blanksThenSpaces);
    QCOMPARE(mDoc->getIndentType(), IndentStyleType::Spaces);
    QCOMPARE(mDoc->getIndentWidth(), 3);

    // Nonexistent file throws and leaves indent style unchanged
    mDoc->setIndentStyle(IndentStyleType::Spaces, 7);
    QVERIFY_EXCEPTION_THROWN(
                mDoc->loadFromFile(fixturePath("no_such_indent_file.txt"), ENCODING_AUTO_DETECT, realEncoding),
                FileError);
    QCOMPARE(mDoc->getIndentType(), IndentStyleType::Spaces);
    QCOMPARE(mDoc->getIndentWidth(), 7);
}

void TestDocument::test_indent_style_load_encodings()
{
    mDoc->setSyntaxer(std::make_shared<CppSyntaxer>());
    QByteArray encoding;
    const QString utf16Path = writeFixture("indent_utf16.txt",
        QByteArray("\xFF\xFE", 2) + utf16LeBytes("if (a) {\n   f();\n      g();\n}\n"));
    mDoc->loadFromFile(utf16Path, ENCODING_AUTO_DETECT, encoding);
    QCOMPARE(encoding, ENCODING_UTF16_BOM);
    QCOMPARE(mDoc->getIndentType(), IndentStyleType::Spaces);
    QCOMPARE(mDoc->getIndentWidth(), 3);

    const QString utf32Path = writeFixture("indent_utf32.txt",
        QByteArray("\xFF\xFE\x00\x00", 4) + utf32LeBytes("if (a) {\n  f();\n    g();\n}\n"));
    mDoc->loadFromFile(utf32Path, ENCODING_AUTO_DETECT, encoding);
    QCOMPARE(encoding, ENCODING_UTF32_BOM);
    QCOMPARE(mDoc->getIndentType(), IndentStyleType::Spaces);
    QCOMPARE(mDoc->getIndentWidth(), 2);

    const QString explicitUtf8 = writeFixture("indent_explicit_utf8.txt",
        QString("if (a) {\n\tf();\n\t\tg();\n}\n").toUtf8());
    mDoc->loadFromFile(explicitUtf8, ENCODING_UTF8, encoding);
    QCOMPARE(mDoc->getIndentType(), IndentStyleType::Tab);

    if (gbkCodecAvailable()) {
        TextEncoder encoder("GBK");
        const QString gbkPath = writeFixture("indent_gbk.txt",
            encoder.encodeUnchecked("中文测试 {\n   值();\n}\n"));
        mDoc->loadFromFile(gbkPath, "GBK", encoding);
        QCOMPARE(mDoc->getIndentType(), IndentStyleType::Spaces);
        QCOMPARE(mDoc->getIndentWidth(), 3);
    }

    // loadContent / setText do not auto-detect indent style
    mDoc->setIndentStyle(IndentStyleType::Spaces, 3);
    mDoc->setText("\tfoo\n\t\tbar");
    QCOMPARE(mDoc->getIndentType(), IndentStyleType::Spaces);
    QCOMPARE(mDoc->getIndentWidth(), 3);
}

void TestDocument::test_token_scan_meta_contract_all_languages()
{
    QVector<QPair<PSyntaxer, QStringList>> cases = {
        {std::make_shared<CppSyntaxer>(), {
            "/* open", "comment ( [ { still } ] )", "*/ int x = 0xff + 0b101 + 0755 + 1.5f;",
            QStringLiteral("#define M(a) ") + QChar('\\'), QStringLiteral("  ((a) + 1)"), "const char *s = " + QString(QChar(34)) + "esc" + QString(QChar(92)) + "n" + QString(QChar(34)),
            "const char *r = R\"tag(raw ( { )\" ;", "int f() { return (x[1] * 2); }"}},
        {std::make_shared<TextSyntaxer>(), {
            "plain text, with: punctuation; (and) [brackets] {braces}", "second line", ""}},
        {std::make_shared<ASMSyntaxer>(), {
            ".text", "label:", "    mov eax, ebx", "    db 10, 0x10, 077", "; comment"}},
        {std::make_shared<GASSyntaxer>(), {
            ".text", ".intel_syntax noprefix", "mov rax, rbx", ".att_syntax", "pushq %rax"}},
        {std::make_shared<NASMSyntaxer>(), {
            "section .text", "global _start", "_start:", "    mov eax, 1", "    ret"}},
        {std::make_shared<GLSLSyntaxer>(), {
            "#version 330", "void main() {", "    float f = 0.5; int h = 0x10;", "    if (f > 0.0) { f = -f; }", "}"}},
        {std::make_shared<LuaSyntaxer>(), {
            "local x = 10 + 0xff", "-- comment ( [", "local s = \"a\\n\"", "function f(a) return (a) end"}},
        {std::make_shared<MakefileSyntaxer>(), {
            "VAR = 1", "target: dep", "\tcc -c x.c", "include Makefile", "# comment"}},
    };

    for (const auto &item : cases) {
        PSyntaxer syn = item.first;
        const QStringList &lines = item.second;
        PSyntaxer clone = syn->createInstance();
        PSyntaxState prevState;
        for (int i = 0; i < lines.size(); ++i) {
            if (i == 0 || !syn->needsLineState())
                syn->resetState();
            else if (prevState)
                syn->setState(prevState);
            syn->setLine(i, lines.at(i), size_t(i + 1));
            while (!syn->eol()) {
                const TokenScanMeta meta = syn->currentTokenScanMeta();
                QVERIFY2(meta.attrSlot >= 0 && syn->hasAttributeSlot(meta.attrSlot),
                         qPrintable(QString("unmapped attr for %1 token %2").arg(syn->languageName(), syn->getToken())));
                QCOMPARE(syn->attributeForSlot(meta.attrSlot).get(), syn->getTokenAttribute().get());
                QCOMPARE(meta.tokenType, syn->getTokenType());

                PSyntaxState realState = syn->getState();
                QCOMPARE(meta.lexState, realState->state);
                QCOMPARE(meta.bracketNestingSum,
                         realState->bracketLevel + realState->braceLevel + realState->parenthesisLevel);

                PSyntaxState rebuilt = syn->makeStateFromTokenMeta(meta.lexState, meta.tokenDetail);
                QVERIFY(rebuilt != nullptr);
                QCOMPARE(rebuilt->state, realState->state);
                QCOMPARE(syn->isCommentNotFinished(rebuilt), syn->isCommentNotFinished(realState));
                QCOMPARE(syn->isStringNotFinished(rebuilt), syn->isStringNotFinished(realState));
                QCOMPARE(syn->isDocstringNotFinished(rebuilt), syn->isDocstringNotFinished(realState));
                if (syn->language() == ProgrammingLanguage::CPP) {
                    const CppSyntaxer *cs = static_cast<const CppSyntaxer *>(syn.get());
                    QCOMPARE(cs->isRawStringEnd(rebuilt), cs->isRawStringEnd(realState));
                    QCOMPARE(cs->isRawStringStart(rebuilt), cs->isRawStringStart(realState));
                }

                QVERIFY(clone->hasAttributeSlot(meta.attrSlot));
                QCOMPARE(clone->attributeForSlot(meta.attrSlot)->name(),
                         syn->attributeForSlot(meta.attrSlot)->name());
                syn->next();
            }
            prevState = syn->getState();
        }
        QVERIFY(!syn->hasAttributeSlot(-1));
    }
}

namespace {

struct ExpectedTok {
    int pos;
    int len;
    TokenType type;
    QString attrName;
};

QVector<ExpectedTok> scanExpectedTokens(const PDocument &doc, int line)
{
    QVector<ExpectedTok> out;
    PSyntaxer s = doc->createSyntaxerInstance();
    const QString text = doc->getLine(line);
    if (line > 0)
        s->setState(doc->getSyntaxState(line - 1));
    else
        s->resetState();
    s->setLine(line, text, doc->getLineSeq(line));
    while (!s->eol()) {
        const QString tok = s->getToken();
        const int pos = s->getTokenPos();
        const int len = s->getTokenLen();
        const TokenType type = s->getTokenType();
        if (len > 0) {
            const PTokenAttribute attr = s->getTokenAttribute();
            ExpectedTok e{pos, len, type, attr ? attr->name() : QString()};
            out.append(e);
        }
        s->next();
    }
    return out;
}

void verifyCachedLineEqualsExpected(const PDocument &doc, int line)
{
    LineTokenSnapshot snap = doc->getLineTokenSnapshot(line);
    QVERIFY(snap.cacheable);
    QVERIFY(snap.cacheable);
    const QVector<ExpectedTok> exp = scanExpectedTokens(doc, line);
    QCOMPARE(snap.tokens.size(), exp.size());
    PSyntaxer attrChecker = doc->createSyntaxerInstance();
    for (int i = 0; i < exp.size(); ++i) {
        const LineToken &t = snap.tokens.at(i);
        QCOMPARE(t.pos, exp.at(i).pos);
        QCOMPARE(lineTokenEnd(snap.tokens, i, int(snap.text.size())) - t.pos, exp.at(i).len);
        QCOMPARE(static_cast<TokenType>(t.tokenType()), exp.at(i).type);
        QVERIFY(attrChecker->hasAttributeSlot(t.attrSlot()));
        const PTokenAttribute &mapped = attrChecker->attributeForSlot(t.attrSlot());
        QVERIFY(mapped != nullptr);
        QCOMPARE(mapped->name(), exp.at(i).attrName);
    }
}

}

void TestDocument::test_line_token_kind_field()
{
    PDocument doc = std::make_shared<Document>();
    doc->setSyntaxer(std::make_shared<CppSyntaxer>());
    doc->setContents(QStringList{
        QStringLiteral("if (a) { foo[0], bar: x = 1; } else while (b) for (;c;) do try catch"),
        QStringLiteral("const char *s = \"if ({ else\";")
    });

    const QHash<QString, LineTokenKind> expected{
        {QStringLiteral("if"), LineTokenKind::If},
        {QStringLiteral("("), LineTokenKind::LParen},
        {QStringLiteral(")"), LineTokenKind::RParen},
        {QStringLiteral("{"), LineTokenKind::LBrace},
        {QStringLiteral("}"), LineTokenKind::RBrace},
        {QStringLiteral("["), LineTokenKind::LBracket},
        {QStringLiteral("]"), LineTokenKind::RBracket},
        {QStringLiteral(","), LineTokenKind::Comma},
        {QStringLiteral(":"), LineTokenKind::Colon},
        {QStringLiteral(";"), LineTokenKind::Semicolon},
        {QStringLiteral("else"), LineTokenKind::Else},
        {QStringLiteral("while"), LineTokenKind::While},
        {QStringLiteral("for"), LineTokenKind::For},
        {QStringLiteral("do"), LineTokenKind::Do},
        {QStringLiteral("try"), LineTokenKind::Try},
        {QStringLiteral("catch"), LineTokenKind::Catch},
        {QStringLiteral("a"), LineTokenKind::None},
        {QStringLiteral("b"), LineTokenKind::None},
        {QStringLiteral("c"), LineTokenKind::None},
        {QStringLiteral("foo"), LineTokenKind::None},
        {QStringLiteral("bar"), LineTokenKind::None},
        {QStringLiteral("x"), LineTokenKind::None},
        {QStringLiteral("="), LineTokenKind::None},
        {QStringLiteral("0"), LineTokenKind::None},
        {QStringLiteral("1"), LineTokenKind::None}
    };

    auto verifyLine = [](LineTokenSnapshot snap, const QHash<QString, LineTokenKind> &exp) {
        QVERIFY(snap.cacheable);
        QVERIFY(snap.cacheable);
        for (int ti = 0; ti < snap.tokens.size(); ++ti) {
            const LineToken &t = snap.tokens.at(ti);
            if (t.tokenType() == static_cast<uint8_t>(TokenType::Space))
                continue;
            const QString tokText = snap.text.mid(t.pos, lineTokenEnd(snap.tokens, ti, int(snap.text.size())) - t.pos);
            auto it = exp.constFind(tokText);
            QVERIFY2(it != exp.constEnd(), qPrintable(tokText));
            QCOMPARE(static_cast<LineTokenKind>(t.kind()), it.value());
        }
    };

    // First call builds cache; second call hits resident cache.
    verifyLine(doc->getLineTokenSnapshot(0), expected);
    verifyLine(doc->getLineTokenSnapshot(0), expected);
    LineTokenSnapshot line1 = doc->getLineTokenSnapshot(1);
    QVERIFY(line1.cacheable);
    for (const LineToken &t : line1.tokens) {
        if (t.tokenType() == static_cast<uint8_t>(TokenType::String)
                || t.tokenType() == static_cast<uint8_t>(TokenType::Keyword)
                || t.tokenType() == static_cast<uint8_t>(TokenType::Identifier)
                || t.tokenType() == static_cast<uint8_t>(TokenType::Number)) {
            QCOMPARE(t.kind(), static_cast<uint8_t>(LineTokenKind::None));
        }
    }
}

void TestDocument::test_line_token_cursor_matches_cache()
{
    const QStringList lines = {
        QStringLiteral("void f() {"),
        QStringLiteral("    if (x > 0 && (y < 2 || z >= 3)) { arr[0] = f(a, b); }"),
        QStringLiteral("/* multi-line { ( [ comment"),
        QStringLiteral("   } ) ] inside */ int s = 1;"),
        QStringLiteral("const char *str = \"} ) ]\\\" {\" ; char c = '{' ;"),
        QStringLiteral("#define M(x) \\"),
        QStringLiteral("    do { (void)(x); } while (0) \\"),
        QStringLiteral("#if defined(FOO) && (BAR > 1)"),
        QStringLiteral("    return arr[i] + (j * (k + 1));"),
        QStringLiteral("#endif"),
        QStringLiteral("}"),
        QStringLiteral("auto raw = R\"tag({ [ ( raw ) ] })tag\";"),
        QStringLiteral(""),
    };
    PDocument doc = std::make_shared<Document>();
    doc->setSyntaxer(std::make_shared<CppSyntaxer>());
    doc->setContents(lines);
    doc->reparseAll();

    const QList<int> order{0, 6, 2, 8, 1, 10, 4, 6, 12, 0, 5, 3, 9};
    QMap<int, QString> coldText;
    QMap<int, QVector<LineToken>> coldTokens;
    {
        Document::LockGuard guard(doc.get());
        DocumentLineTokenCursor cursor(doc.get());
        // Calling an ordinary locking getter while holding LockGuard must work (recursive mutex).
        QCOMPARE(doc->getLine(1), lines.at(1));
        for (int l : order) {
            const LineTokensView v = cursor.get(l);
            QVERIFY(v.tokens != nullptr);
            QVERIFY(v.tokens->size() > 0 || lines.at(l).isEmpty());
            coldText[l] = v.text;
            coldTokens[l] = *v.tokens;
        }
    }

    auto compareLine = [](const QVector<LineToken> &a, const QVector<LineToken> &b) {
        QCOMPARE(a.size(), b.size());
        for (int i = 0; i < a.size(); ++i) {
            QCOMPARE(a.at(i).pos, b.at(i).pos);
            QCOMPARE(a.at(i).meta, b.at(i).meta);
        }
    };

    // Now materialize real cache and compare cold cursor output field by field.
    for (int l = 0; l < doc->count(); ++l) {
        LineTokenSnapshot snap = doc->getLineTokenSnapshot(l);
        QVERIFY(snap.cacheable);
        if (coldTokens.contains(l)) {
            QCOMPARE(coldText.value(l), lines.at(l));
            compareLine(coldTokens.value(l), snap.tokens);
        }
    }

    // Warm cursor takes the cached branch and returns identical tokens.
    {
        Document::LockGuard guard(doc.get());
        DocumentLineTokenCursor cursor(doc.get());
        for (int l = 0; l < doc->count(); ++l) {
            const LineTokensView v = cursor.get(l);
            QVERIFY(v.tokens != nullptr);
            compareLine(*v.tokens, doc->getLineTokenSnapshot(l).tokens);
        }
    }

    // Out-of-range lines handled cleanly while holding lock.
    {
        Document::LockGuard guard(doc.get());
        DocumentLineTokenCursor cursor(doc.get());
        QVERIFY(cursor.get(-1).tokens == nullptr);
        QVERIFY(cursor.get(doc->count() + 5).tokens == nullptr);
    }
}

void TestDocument::test_document_token_cache_basic_equivalence()
{
    PDocument doc = std::make_shared<Document>();
    doc->setSyntaxer(std::make_shared<CppSyntaxer>());
    doc->setContents(QStringList{
        QStringLiteral("int a = 0x1f + 0b10 + 077 + 3.25f; const char *s = \"a\\tb\";"),
        QStringLiteral("((((((x))))))"),
        QStringLiteral("/* comment with { } ( ) */ int y = arr[1];"),
        QStringLiteral("#define FOO(x) ((x) + 1)"),
        QString(),
    });
    for (int line = 0; line < doc->count(); ++line)
        verifyCachedLineEqualsExpected(doc, line);

    LineTokenSnapshot first = doc->getLineTokenSnapshot(1);
    LineTokenSnapshot second = doc->getLineTokenSnapshot(1);
    QCOMPARE(first.tokens.constData(), second.tokens.constData());

    PSyntaxer clone = doc->createSyntaxerInstance();
    QCOMPARE(first.language, clone->language());

    LineTokenSnapshot oob = doc->getLineTokenSnapshot(-1);
    QVERIFY(!oob.cacheable);
    LineTokenSnapshot oob2 = doc->getLineTokenSnapshot(doc->count() + 5);
    QVERIFY(!oob2.cacheable);
}

void TestDocument::test_document_token_cache_context_invalidation()
{
    PDocument doc = std::make_shared<Document>();
    doc->setSyntaxer(std::make_shared<CppSyntaxer>());
    doc->setContents(QStringList{
        QStringLiteral("int head = 1;"),
        QStringLiteral("int body_a = foo(x, 1);"),
        QStringLiteral("float body_b = bar(a, 2);"),
        QStringLiteral("int tail = 3;"),
    });
    LineTokenSnapshot s1 = doc->getLineTokenSnapshot(1);
    LineTokenSnapshot s2 = doc->getLineTokenSnapshot(2);
    QVERIFY(s1.cacheable && s2.cacheable);

    // Open an unclosed block comment on line 0: downstream text unchanged,
    // but their lexical classification must become Comment after reparse.
    doc->putLine(0, QStringLiteral("int head = 1; /*"), true);
    LineTokenSnapshot afterOpen1 = doc->getLineTokenSnapshot(1);
    LineTokenSnapshot afterOpen2 = doc->getLineTokenSnapshot(2);
    QVERIFY(afterOpen1.cacheable && afterOpen2.cacheable);
    QVERIFY(afterOpen1.tokens.constData() != s1.tokens.constData());
    verifyCachedLineEqualsExpected(doc, 1);
    verifyCachedLineEqualsExpected(doc, 2);
    bool hasCommentToken = false;
    for (const LineToken &t : afterOpen1.tokens) {
        if (static_cast<TokenType>(t.tokenType()) == TokenType::Comment)
            hasCommentToken = true;
    }
    QVERIFY(hasCommentToken);

    // Close the comment again -> code tokens restored.
    doc->putLine(0, QStringLiteral("int head = 1;"), true);
    verifyCachedLineEqualsExpected(doc, 1);
    verifyCachedLineEqualsExpected(doc, 2);

    // Raw string delimiter and backslash continuation across lines.
    doc->putLine(0, QStringLiteral("auto r = R\"tag("), true);
    verifyCachedLineEqualsExpected(doc, 1);
    verifyCachedLineEqualsExpected(doc, 2);
    doc->putLine(0, QStringLiteral("auto r = 1;"), true);
    verifyCachedLineEqualsExpected(doc, 1);

    doc->putLine(0, QStringLiteral("#define X(a) ") + QLatin1Char('\\'), false);
    verifyCachedLineEqualsExpected(doc, 1);

    // Inside an update batch with parseToEnd=false intermediate state, reads must
    // return self-consistent tokens for the moment and not publish mid-batch state.
    doc->beginUpdate();
    doc->putLine(0, QStringLiteral("/* mid-batch"), false);
    LineTokenSnapshot mid = doc->getLineTokenSnapshot(1);
    QVERIFY(mid.cacheable);
    doc->putLine(1, QStringLiteral(" */ int body_a = 1;"), true);
    doc->endUpdate();
    verifyCachedLineEqualsExpected(doc, 1);
    verifyCachedLineEqualsExpected(doc, 2);
}

void TestDocument::test_document_token_cache_structural_edits_and_syntaxer_switch()
{
    PDocument doc = std::make_shared<Document>();
    doc->setSyntaxer(std::make_shared<CppSyntaxer>());
    doc->setContents(QStringList{
        "int a0 = f(0);", "int a1 = f(1);", "int a2 = f(2);", "int a3 = f(3);",
        "int a4 = f(4);", "int a5 = f(5);", "int a6 = f(6);", "int a7 = f(7);",
    });
    for (int i = 0; i < doc->count(); ++i)
        verifyCachedLineEqualsExpected(doc, i);

    auto verifyAll = [&]() {
        for (int i = 0; i < doc->count(); ++i)
            verifyCachedLineEqualsExpected(doc, i);
    };

    doc->insertLine(2, QStringLiteral("int inserted = g(1);"), true);
    verifyAll();
    doc->beginUpdate();
    doc->insertLinesDeferred(1, 2);
    for (int i = 0; i < 2; ++i)
        doc->putLine(1 + i, QStringLiteral("int deferred_%1 = h(%1);").arg(i), i == 1);
    doc->endUpdate();
    verifyAll();

    doc->moveLine(1, 6, true);
    verifyAll();
    doc->moveLine(5, 1, false);
    doc->putLine(1, doc->getLine(1), true);
    verifyAll();

    doc->deleteLine(3, true);
    verifyAll();
    doc->deleteLines(2, 2, false);
    doc->beginUpdate();
    doc->putLine(1, doc->getLine(1), true);
    doc->endUpdate();
    verifyAll();

    doc->replaceContent(QStringLiteral("int r0 = 1;\nif (r0) { int r1 = 2; }\n"));
    verifyAll();

    doc->setSyntaxer(std::make_shared<TextSyntaxer>());
    verifyAll();
    doc->setSyntaxer(std::make_shared<LuaSyntaxer>());
    verifyAll();
    doc->setSyntaxer(std::make_shared<CppSyntaxer>());
    verifyAll();
    for (int i = 0; i < doc->count(); ++i)
        QVERIFY(doc->getLineTokenSnapshot(i).language == doc->syntaxerLanguage());
}

void TestDocument::test_document_token_cache_special_tokens_and_fallback()
{
    PDocument doc = std::make_shared<Document>();
    doc->setSyntaxer(std::make_shared<CppSyntaxer>());
    QString nulLine = QStringLiteral("int a = 1; ") + QChar(QChar::Null) + QStringLiteral(" int b = 2;");
    doc->setContents(QStringList{
        QStringLiteral("#define CALL(x) ") + QLatin1Char('\\') + QStringLiteral("   "),
        QStringLiteral("    (x) + 1"),
        QStringLiteral("const char *s = \"unterminated string"),
        QStringLiteral("more string\"; float f = 0x7p2;"),
        nulLine,
        QStringLiteral("int clean = g((1), [2]);"),
    });
    for (int i = 0; i < doc->count(); ++i) {
        LineTokenSnapshot snap = doc->getLineTokenSnapshot(i);
        if (snap.cacheable) {
            verifyCachedLineEqualsExpected(doc, i);
        } else {
            // Fallback path must be sticky for unchanged text and clear on edit.
            LineTokenSnapshot again = doc->getLineTokenSnapshot(i);
            QCOMPARE(again.cacheable, snap.cacheable);
            QVERIFY(!again.cacheable || snap.cacheable);
        }
        const DocumentTokenInfo info = doc->getTokenInfoAt(i, 1, true);
        if (info.cacheUsable && info.found) {
            QVERIFY(!info.text.isEmpty());
            QVERIFY(info.attr != nullptr);
            QVERIFY(info.syntaxState != nullptr);
            QCOMPARE(info.text, doc->getLine(i).mid(info.start, info.text.length()));
        }
    }

    // Clean line edited from cacheable to special and back clears Uncacheable mark.
    doc->putLine(5, QStringLiteral("int clean = 123;"), true);
    LineTokenSnapshot cleanSnap = doc->getLineTokenSnapshot(5);
    QVERIFY(cleanSnap.cacheable);
    verifyCachedLineEqualsExpected(doc, 5);
}

void TestDocument::test_document_token_cache_concurrent_snapshot_reads()
{
    PDocument doc = std::make_shared<Document>();
    doc->setSyntaxer(std::make_shared<CppSyntaxer>());
    QStringList baseLines;
    for (int i = 0; i < 80; ++i)
        baseLines << QStringLiteral("int value_%1 = foo(bar[2], {1, 2, 3});").arg(i);
    doc->setContents(baseLines);
    for (int i = 0; i < doc->count(); ++i)
        (void)doc->getLineTokenSnapshot(i);

    std::atomic<bool> ok{true};
    std::vector<std::thread> workers;
    for (int w = 0; w < 4; ++w) {
        workers.emplace_back([&, w]() {
            for (int i = 0; i < 400; ++i) {
                const int line = (i * 13 + w * 7) % 100;
                LineTokenSnapshot snap = doc->getLineTokenSnapshot(line);
                if (snap.cacheable) {
                    int prevEnd = 0;
                    for (int ti = 0; ti < snap.tokens.size(); ++ti) {
                        const LineToken &t = snap.tokens.at(ti);
                        const int endPos = lineTokenEnd(snap.tokens, ti, int(snap.text.size()));
                        if (t.pos != prevEnd || endPos <= t.pos || endPos > snap.text.size()
                                || snap.text.mid(t.pos, endPos - t.pos).size() != endPos - t.pos) {
                            ok.store(false);
                            return;
                        }
                        prevEnd = endPos;
                    }
                    if (prevEnd != int(snap.text.size())) {
                        ok.store(false);
                        return;
                    }
                }
                DocumentTokenInfo info = doc->getTokenInfoAt(line % 80, (i * 3) % 25, (i % 2) == 0);
                if (info.cacheUsable && info.found) {
                    if (info.text.isEmpty() || !info.attr
                            || ((i % 2) == 0 && !info.syntaxState)) {
                        ok.store(false);
                        return;
                    }
                }
            }
        });
    }

    for (int i = 0; i < 80; ++i) {
        if (i % 4 == 0) {
            doc->putLine(i % 70, QStringLiteral("/* open ") + QString::number(i), true);
        } else if (i % 4 == 1) {
            doc->putLine(i % 70, QStringLiteral("int reopened = {1};"), true);
        } else if (i % 4 == 2) {
            doc->beginUpdate();
            doc->insertLine(i % 40, QStringLiteral("int ins = 1;"), false);
            doc->putLine((i % 40) + 1, QStringLiteral("float after = 2.0f;"), true);
            doc->endUpdate();
        } else {
            doc->moveLine(i % 50, (i % 50) + 2 < doc->count() ? (i % 50) + 2 : i % 50, true);
        }
    }

    for (auto &t : workers)
        t.join();
    QVERIFY(ok.load());
    QVERIFY(!doc->inUpdate());
    for (int i = 0; i < doc->count(); ++i)
        verifyCachedLineEqualsExpected(doc, i);
}

void TestDocument::test_level_diff_cascade_matches_full_reparse()
{
    const QStringList base{
        QStringLiteral("int t() {"), QStringLiteral(" int x;"), QStringLiteral("}"),
        QStringLiteral("int main() {"), QStringLiteral("\tint a;"), QStringLiteral("\tif (a>0) {"),
        QStringLiteral("\t\ta++;"), QStringLiteral("\t}"), QStringLiteral("}"),
        QStringLiteral("void g() {"), QStringLiteral(" if (a)"), QStringLiteral("  a++;"),
        QStringLiteral(" else"), QStringLiteral("  a--;"), QStringLiteral("}"),
        QStringLiteral("/* multi"), QStringLiteral(" comment"), QStringLiteral("*/"), QStringLiteral("}")
    };
    const QStringList pool{
        QStringLiteral("{"), QStringLiteral("}"), QStringLiteral("}}"), QStringLiteral("} {"),
        QStringLiteral("} else {"), QStringLiteral("if (x) {"), QStringLiteral("/* open"),
        QStringLiteral("close */"), QStringLiteral("const char* s = R\"d("), QStringLiteral(")d\";"),
        QStringLiteral("#if X"), QStringLiteral("#else"), QStringLiteral("#endif"),
        QStringLiteral("for (int i=0;"), QStringLiteral("i<10; i++)"), QStringLiteral("foo(a,"),
        QStringLiteral("b);"), QStringLiteral("int v = 0;"), QStringLiteral(")"),
        QStringLiteral("]"), QStringLiteral("("), QStringLiteral("["), QString()
    };

    // Pure level-diff lines must reuse the resident token cache pointer unchanged
    // (for any level shift) and stay field-identical to fresh tokens.
    {
        PDocument doc = std::make_shared<Document>();
        doc->setSyntaxer(std::make_shared<CppSyntaxer>());
        doc->setContents(QStringList{
            QStringLiteral("void f() {"),
            QStringLiteral("int a = 0;"),
            QStringLiteral("int b = (a[0] + 1);"),
            QStringLiteral("}")
        });
        doc->reparseAll();
        for (int l = 0; l < doc->count(); ++l)
            doc->getLineTokenSnapshot(l);
        const QVector<LineToken> beforeLine2 = doc->getLineTokenSnapshot(2).tokens;

        for (const QString &replacement : {QStringLiteral("{ { { {"), QStringLiteral("{")}) {
            doc->putLine(1, replacement, true);
            const LineTokenSnapshot snap = doc->getLineTokenSnapshot(2);
            QVERIFY(snap.cacheable);
            QCOMPARE(snap.tokens.constData(), beforeLine2.constData());

            PDocument ref = std::make_shared<Document>();
            ref->setSyntaxer(std::make_shared<CppSyntaxer>());
            ref->setContents(doc->content());
            ref->reparseAll();
            for (int l = 0; l < doc->count(); ++l) {
                const auto t1 = doc->getLineTokenSnapshot(l).tokens;
                const auto t2 = ref->getLineTokenSnapshot(l).tokens;
                    QCOMPARE(t1.size(), t2.size());
                for (int i = 0; i < t1.size(); ++i) {
                    QCOMPARE(t1[i].pos, t2[i].pos);
                    QCOMPARE(t1[i].meta, t2[i].meta);
                }
            }
        }
    }

    for (quint32 seedInit = 1; seedInit <= 4; ++seedInit) {
        quint32 seed = 246813579u * seedInit + 12345u;
        PDocument inc = std::make_shared<Document>();
        inc->setSyntaxer(std::make_shared<CppSyntaxer>());
        inc->setContents(base);
        inc->reparseAll();
        for (int l = 0; l < inc->count(); ++l)
            inc->getLineTokenSnapshot(l);

        for (int step = 1; step <= 300; ++step) {
            const bool batch = (step % 3 == 0);
            if (batch)
                inc->beginUpdate();
            const int nOps = batch ? (2 + int(step % 4)) : 1;
            for (int k = 0; k < nOps; ++k) {
                seed = seed * 1664525u + 1013904223u;
                const int op = (seed >> 28) % 5;
                const int line = 1 + int((seed >> 8) % quint32(std::max(1, inc->count() - 1)));
                if (op == 0 || op == 4) {
                    inc->putLine(line, pool[(seed >> 12) % quint32(pool.size())], true);
                } else if (op == 1) {
                    inc->insertLine(line, pool[step % quint32(pool.size())], true);
                } else if (op == 2 && inc->count() > 3) {
                    inc->deleteLine(line, true);
                } else if (inc->count() > 3) {
                    const int to = 1 + int((seed >> 20) % quint32(std::max(1, inc->count() - 2)));
                    inc->moveLine(line, to, true);
                }
            }
            if (batch)
                inc->endUpdate();

            QStringList textLines;
            for (int i = 0; i < inc->count(); ++i)
                textLines << inc->getLine(i);
            PDocument ref = std::make_shared<Document>();
            ref->setSyntaxer(std::make_shared<CppSyntaxer>());
            ref->setContents(textLines);
            ref->reparseAll();

            for (int l = 0; l < inc->count(); ++l) {
                PSyntaxState a = inc->getSyntaxState(l);
                PSyntaxState b = ref->getSyntaxState(l);
                QVERIFY2(a && b && a->equals(b) && a->lineFlags == b->lineFlags,
                         qPrintable(QStringLiteral("seed %1 step %2 line %3 state mismatch").arg(seedInit).arg(step).arg(l)));
                const auto t1 = inc->getLineTokenSnapshot(l).tokens;
                const auto t2 = ref->getLineTokenSnapshot(l).tokens;
                QCOMPARE(t1.size(), t2.size());
                for (int i = 0; i < t1.size(); ++i) {
                    const LineToken &x = t1[i];
                    const LineToken &y = t2[i];
                    QVERIFY2(x.pos == y.pos && x.meta == y.meta,
                             qPrintable(QStringLiteral("seed %1 step %2 line %3 token %4 mismatch").arg(seedInit).arg(step).arg(l).arg(i)));
                }
            }
        }
    }
}


void TestDocument::test_syntax_state_immutable_and_shared()
{
    static_assert(std::is_const<decltype(SyntaxState::state)>::value,
                  "SyntaxState snapshot fields must be immutable");
    static_assert(std::is_const<decltype(SyntaxState::lineFlags)>::value,
                  "SyntaxState snapshot flags must be immutable");
    static_assert(std::is_const<decltype(SyntaxState::blockEvents)>::value,
                  "SyntaxState block events must be immutable");

    PDocument doc = std::make_shared<Document>();
    doc->setSyntaxer(std::make_shared<CppSyntaxer>());
    doc->setContents(QStringList{
        QStringLiteral("void f() {"),
        QStringLiteral("    int a = 1;"),
        QStringLiteral("    int b = 2;"),
        QStringLiteral("    int c = 3;"),
        QStringLiteral("}"),
    });
    PSyntaxState s1 = doc->getSyntaxState(1);
    PSyntaxState s2 = doc->getSyntaxState(2);
    PSyntaxState s3 = doc->getSyntaxState(3);
    QVERIFY(s1 && s2 && s3);
    QCOMPARE(s1.get(), s2.get());
    QCOMPARE(s2.get(), s3.get());
    QVERIFY(s1.get() != doc->getSyntaxState(0).get());

    doc->putLine(2, QStringLiteral("    int b = {"), true);
    PSyntaxState changed = doc->getSyntaxState(2);
    QVERIFY(changed.get() != s1.get());
    QCOMPARE(changed->braceLevel, s1->braceLevel + 1);

    PDocument ref = std::make_shared<Document>();
    ref->setSyntaxer(std::make_shared<CppSyntaxer>());
    ref->setContents(doc->content());
    for (int i = 0; i < doc->count(); ++i) {
        PSyntaxState a = doc->getSyntaxState(i);
        PSyntaxState b = ref->getSyntaxState(i);
        QVERIFY(a && b && a->equals(b) && a->lineFlags == b->lineFlags);
    }
}

}
