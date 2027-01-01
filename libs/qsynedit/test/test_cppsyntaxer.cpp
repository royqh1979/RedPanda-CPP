#include <QTest>
#include <qt_utils/utils.h>
#include <qsynedit/cppidentifier.h>
#include <qsynedit/syntaxer/glsl.h>
#include "test_cppsyntaxer.h"
#include "test_utils.h"

using QSynedit::CppSyntaxer;
TestCppSyntaxer::TestCppSyntaxer(QObject *parent) : QObject(parent)
{

}

void TestCppSyntaxer::test_identifier_code_point_lengths()
{
    QString text = "int $na变量me+next";
    int startCh = 4;
    const QChar *start = text.constData() + startCh;
    QCOMPARE(cppIdStartCodePointLen(start), 1);
    QCOMPARE(cppIdStartCodePointLen(text, startCh), 1);
    int plusCh = text.indexOf('+');
    QCOMPARE(cppIdStartCodePointLen(text.constData() + plusCh), 0);
    QCOMPARE(cppIdStartCodePointLen(text, plusCh), 0);

    QChar digit = '1';
    QCOMPARE(cppIdStartCodePointLen(&digit), 0);
    QCOMPARE(cppIdPartCodePointLen(&digit), 1);
    QChar combining = QChar(0x0301);
    QCOMPARE(cppIdStartCodePointLen(&combining), 0);
    QCOMPARE(cppIdPartCodePointLen(&combining), 1);
    QChar otherIdStart = QChar(0x2118);
    QCOMPARE(cppIdStartCodePointLen(&otherIdStart), 1);

    QString supplementary = QString::fromUcs4(U"\U00010400");
    QCOMPARE(cppIdStartCodePointLen(supplementary.constData()), 2);
    QCOMPARE(cppIdStartCodePointLen(supplementary, 0), 2);
    QCOMPARE(cppIdPartCodePointLen(supplementary.constData()), 2);
    QCOMPARE(cppIdPartCodePointLen(supplementary, 0), 2);
    QCOMPARE(cppIdStartCodePointLen(supplementary.constData() + 1), 0);
    QCOMPARE(cppIdPartCodePointLen(supplementary.constData() + 1), 0);
    QCOMPARE(cppIdStartCodePointLen(text, text.size()), 0);
    QCOMPARE(cppIdPartCodePointLen(text, text.size()), 0);

    QVERIFY(isValidCppIdentifier("$na变量me"));
    QVERIFY(isValidCppIdentifier("$" + supplementary + "value"));
    QVERIFY(!isValidCppIdentifier(QString()));
    QVERIFY(!isValidCppIdentifier("1name"));
    QVERIFY(!isValidCppIdentifier(combining + QString("name")));
    QVERIFY(!isValidCppIdentifier("bad©"));
    QVERIFY(!isValidCppIdentifier(QString(1, QChar(0xD800))));
    QVERIFY(!isValidCppIdentifier(QString(1, QChar(0xDC00))));
}

void TestCppSyntaxer::test_integer_literal1()
{
    QStringList example{
        "int d = 42;",
        "int o = 052;",
        "int x = 0x2a;",
        "int X = 0X2A;",
        "int b = 0b101010; // C++14"
    };


    QList<TokenInfoList> tokenInfos = parseLines(&mSyntaxer,example);
    QCOMPARE(tokenInfos[0][0]->token, "int");
    QCOMPARE(tokenInfos[0][1]->token, " ");
    QCOMPARE(tokenInfos[0][2]->token, "d");
    QCOMPARE(tokenInfos[0][3]->token, " ");
    QCOMPARE(tokenInfos[0][4]->token, "=");
    QCOMPARE(tokenInfos[0][5]->token, " ");
    QCOMPARE(tokenInfos[0][6]->token, "42");
    QCOMPARE(tokenInfos[0][6]->attribute, mSyntaxer.numberAttribute());
    QCOMPARE(tokenInfos[0][7]->token, ";");

    QCOMPARE(tokenInfos[1][6]->token, "052");
    QCOMPARE(tokenInfos[1][6]->attribute, mSyntaxer.octAttribute());

    QCOMPARE(tokenInfos[2][6]->token, "0x2a");
    QCOMPARE(tokenInfos[2][6]->attribute, mSyntaxer.hexAttribute());

    QCOMPARE(tokenInfos[3][6]->token, "0X2A");
    QCOMPARE(tokenInfos[3][6]->attribute, mSyntaxer.hexAttribute());

    QCOMPARE(tokenInfos[4][6]->token, "0b101010");
    QCOMPARE(tokenInfos[4][6]->attribute, mSyntaxer.binAttribute());

}

void TestCppSyntaxer::test_integer_literal2()
{
    QStringList example{
        "unsigned long long l1 = 18446744073709550592ull;       // C++11 ",
        "unsigned long long l2 = 18'446'744'073'709'550'592llu; // C++14 ",
        "unsigned long long l3 = 1844'6744'0737'0955'0592uLL;   // C++14 ",
        "unsigned long long l4 = 184467'440737'0'95505'92LLU;   // C++14 "
    };
    QList<TokenInfoList> tokenInfos = parseLines(&mSyntaxer,example);

    QCOMPARE(tokenInfos[0][10]->token, "18446744073709550592ull");
    QCOMPARE(tokenInfos[0][10]->attribute, mSyntaxer.numberAttribute());

    QCOMPARE(tokenInfos[1][10]->token, "18'446'744'073'709'550'592llu");
    QCOMPARE(tokenInfos[1][10]->attribute, mSyntaxer.numberAttribute());

    QCOMPARE(tokenInfos[2][10]->token, "1844'6744'0737'0955'0592uLL");
    QCOMPARE(tokenInfos[2][10]->attribute, mSyntaxer.numberAttribute());

    QCOMPARE(tokenInfos[3][10]->token, "184467'440737'0'95505'92LLU");
    QCOMPARE(tokenInfos[3][10]->attribute, mSyntaxer.numberAttribute());

}

void TestCppSyntaxer::test_integer_literal3()
{
    QStringList text = readFileToLines("resources/int_literal.cpp");
    QVERIFY(!text.isEmpty());
    QList<TokenInfoList> tokenInfos = parseLines(&mSyntaxer,text);
    QCOMPARE(filterTokens(tokenInfos,
                          {
                              mSyntaxer.numberAttribute(),
                              mSyntaxer.hexAttribute(),
                              mSyntaxer.octAttribute(),
                              mSyntaxer.binAttribute()
                          }),
             QStringList({
                 "123","0123","0x123",
                             "0b10","12345678901234567890ull",
                             "12345678901234567890u",
                             "9223372036854775808u",
                             "9223372036854775807",
                             "1","202011L","0UZ","0Z"
             }));
}

void TestCppSyntaxer::test_float_literal1()
{
    QStringList text = readFileToLines("resources/float_literal.cpp");
    QVERIFY(!text.isEmpty());
    QList<TokenInfoList> tokenInfos = parseLines(&mSyntaxer,text);
    QCOMPARE(filterTokens(tokenInfos, mSyntaxer.floatAttribute()),
             QStringList({
                             "58.","4e2","123.456e-67",
                             "123.456e-67f",".1E4f",
                             "0x10.1p0",
                             "0x1p5",
                             // "0x1e5", /* integer, not a float */
                             "3.14'15'92","1.18e-4932l",
                             "3.4028234e38f",
                             "3.4028234e38",
                             "3.4028234e38l",
                             "3.4028234e38f",
                             "3.4028234e38f","3.4028235e38f",
                             "3.4028234e38","3.4028235e38",
                             "3.4028234e38f","3.4028234e38"
             }));
    QCOMPARE(filterTokens(tokenInfos, mSyntaxer.hexAttribute()),
             QStringList({
                             "0x1e5"
                         }));
}

void TestCppSyntaxer::test_string_literal1()
{
    TokenInfoList tokenInfos = parseLine(&mSyntaxer,"\"Hello World\";");
    PTokenInfo tokenInfo;
    tokenInfo = tokenInfos[0];
    QCOMPARE(tokenInfo->token, "\"");
    QCOMPARE(tokenInfo->attribute, mSyntaxer.stringAttribute());
    QVERIFY(mSyntaxer.isStringNotFinished(tokenInfo->state));
    tokenInfo = tokenInfos[1];
    QCOMPARE(tokenInfo->token, "Hello");
    QCOMPARE(tokenInfo->attribute, mSyntaxer.stringAttribute());
    QVERIFY(mSyntaxer.isStringNotFinished(tokenInfo->state));
    tokenInfo = tokenInfos[2];
    QCOMPARE(tokenInfo->token, " ");
    QCOMPARE(tokenInfo->attribute, mSyntaxer.whitespaceAttribute());
    QVERIFY(mSyntaxer.isStringNotFinished(tokenInfo->state));
    tokenInfo = tokenInfos[3];
    QCOMPARE(tokenInfo->token, "World");
    QCOMPARE(tokenInfo->attribute, mSyntaxer.stringAttribute());
    QVERIFY(mSyntaxer.isStringNotFinished(tokenInfo->state));
    tokenInfo = tokenInfos[4];
    QCOMPARE(tokenInfo->token, "\"");
    QCOMPARE(tokenInfo->attribute, mSyntaxer.stringAttribute());
    QVERIFY(!mSyntaxer.isStringNotFinished(tokenInfo->state));

    tokenInfo = tokenInfos[5];
    QCOMPARE(tokenInfo->token, ";");
    QCOMPARE(tokenInfo->attribute, mSyntaxer.symbolAttribute());
}

void TestCppSyntaxer::test_string_literal2()
{
    QStringList text{
        "char array1[] = \"Foo\" \"bar\";"
    };
    QList<TokenInfoList> tokenInfos = parseLines(&mSyntaxer,text);
    QStringList strings = filterTokens(tokenInfos, mSyntaxer.stringAttribute());
    QCOMPARE(strings,QStringList({
                 "\"",
                 "Foo",
                 "\"",
                 "\"",
                 "bar",
                 "\""
                                 }));
}

void TestCppSyntaxer::test_string_literal3()
{
    //string not correctly enclosed at line end
    QStringList text{
        "char array1[] = \"Foo\" \"bar;",
        "test test\";"
    };
    QList<TokenInfoList> tokenInfos = parseLines(&mSyntaxer,text);
    QStringList strings = filterTokens(tokenInfos, mSyntaxer.stringAttribute());
    QCOMPARE(strings,QStringList({
                 "\"",
                 "Foo",
                 "\"",
                 "\"",
                 "bar",
                 ";",
                 "\"",
                 ";"
                                 }));
}

void TestCppSyntaxer::test_escape_sequence_tokens()
{
    TokenInfoList tokens = parseLine(&mSyntaxer, "\"a\\\\b\"");
    QStringList texts;
    for (const PTokenInfo &token : tokens)
        texts.append(token->token);
    QCOMPARE(texts, QStringList({"\"", "a", "\\\\", "b", "\""}));
}

void TestCppSyntaxer::test_string_space_and_escape_states()
{
    TokenInfoList tokens = parseLine(&mSyntaxer, "\"a b\tc\\n\\\"d\"");
    QCOMPARE(tokens.count(), 10);
    QStringList texts;
    for (const PTokenInfo &token : tokens)
        texts.append(token->token);
    QCOMPARE(texts, QStringList({"\"", "a", " ", "b", "\t", "c", "\\n", "\\\"", "d", "\""}));
    for (int i = 0; i < 9; ++i)
        QVERIFY(mSyntaxer.isStringNotFinished(tokens[i]->state));
    QVERIFY(!mSyntaxer.isStringNotFinished(tokens[9]->state));
    QCOMPARE(tokens[2]->attribute, mSyntaxer.whitespaceAttribute());
    QCOMPARE(tokens[4]->attribute, mSyntaxer.whitespaceAttribute());
    QCOMPARE(tokens[2]->type, QSynedit::TokenType::Space);
    QCOMPARE(tokens[4]->type, QSynedit::TokenType::Space);
    QCOMPARE(tokens[6]->attribute, mSyntaxer.stringEscapeSequenceAttribute());
    QCOMPARE(tokens[7]->attribute, mSyntaxer.stringEscapeSequenceAttribute());
    QCOMPARE(tokens[6]->type, QSynedit::TokenType::String);
    QCOMPARE(tokens[7]->type, QSynedit::TokenType::String);
}

void TestCppSyntaxer::test_format_specifier_tokens()
{
    TokenInfoList tokens = parseLine(
            &mSyntaxer, "\"%d|%s|%3.2f|%03d|%#x|%zu|%2$s|%.*f|%I64d|% d|%%\";");
    QStringList formats = filterTokens({tokens}, mSyntaxer.stringFormatSpecifierAttribute());
    QCOMPARE(formats, QStringList({"%d", "%s", "%3.2f", "%03d", "%#x", "%zu",
                                   "%2$s", "%.*f", "%I64d", "% d", "%%"}));
    QVERIFY(mSyntaxer.stringFormatSpecifierAttribute() != mSyntaxer.stringAttribute());
    QVERIFY(mSyntaxer.stringFormatSpecifierAttribute() != mSyntaxer.stringEscapeSequenceAttribute());
    QVERIFY(mSyntaxer.stringFormatSpecifierAttribute() != mSyntaxer.numberAttribute());
    for (const PTokenInfo &token : tokens) {
        if (token->attribute == mSyntaxer.stringFormatSpecifierAttribute()) {
            QCOMPARE(token->type, QSynedit::TokenType::String);
            QVERIFY(mSyntaxer.isStringNotFinished(token->state));
        }
    }
    QVERIFY(!mSyntaxer.isStringNotFinished(tokens[tokens.count() - 2]->state));

    QList<TokenInfoList> multiline = parseLines(&mSyntaxer, {"\"first %d\\", "second %s\""});
    QCOMPARE(filterTokens(multiline, mSyntaxer.stringFormatSpecifierAttribute()),
             QStringList({"%d", "%s"}));
    for (const TokenInfoList &line : multiline) {
        for (const PTokenInfo &token : line) {
            if (token->attribute == mSyntaxer.stringFormatSpecifierAttribute())
                QVERIFY(mSyntaxer.isStringNotFinished(token->state));
        }
    }
}

void TestCppSyntaxer::test_format_specifier_invalid_tokens()
{
    for (const QString &lineText : {
             "\"100% ready|%q|%|%*$d|%.*$f\"", "R\"raw(%d)raw\"", "'%'",
             "int value = a % d;"}) {
        TokenInfoList tokens = parseLine(&mSyntaxer, lineText);
        QVERIFY2(filterTokens({tokens}, mSyntaxer.stringFormatSpecifierAttribute()).isEmpty(),
                 qPrintable(lineText));
    }
}

void TestCppSyntaxer::test_rawstring_literal1()
{
    //multiline
    QStringList text{
        "const char* s1 = R\"foo(",
        "Hello",
        "  World",
        ")foo\";"
    };
    QList<TokenInfoList> tokenInfos = parseLines(&mSyntaxer,text);
    PTokenInfo tokenInfo;
    tokenInfo = tokenInfos[0][9];
    QCOMPARE(tokenInfo->token,"R\"foo(");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.stringAttribute());
    QVERIFY(mSyntaxer.isRawStringStart(tokenInfo->state));
    QVERIFY(!mSyntaxer.isRawStringNoEscape(tokenInfo->state));
    QVERIFY(!mSyntaxer.isRawStringEnd(tokenInfo->state));

    tokenInfo = tokenInfos[1][0];
    QCOMPARE(tokenInfo->token,"Hello");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.stringAttribute());
    QVERIFY(!mSyntaxer.isRawStringStart(tokenInfo->state));
    QVERIFY(mSyntaxer.isRawStringNoEscape(tokenInfo->state));
    QVERIFY(!mSyntaxer.isRawStringEnd(tokenInfo->state));

    tokenInfo = tokenInfos[2][0];
    QCOMPARE(tokenInfo->token,"  ");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.whitespaceAttribute());
    QVERIFY(!mSyntaxer.isRawStringStart(tokenInfo->state));
    QVERIFY(mSyntaxer.isRawStringNoEscape(tokenInfo->state));
    QVERIFY(!mSyntaxer.isRawStringEnd(tokenInfo->state));

    tokenInfo = tokenInfos[2][1];
    QCOMPARE(tokenInfo->token,"World");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.stringAttribute());
    QVERIFY(!mSyntaxer.isRawStringStart(tokenInfo->state));
    QVERIFY(mSyntaxer.isRawStringNoEscape(tokenInfo->state));
    QVERIFY(!mSyntaxer.isRawStringEnd(tokenInfo->state));

    tokenInfo = tokenInfos[3][0];
    QCOMPARE(tokenInfo->token,")foo\"");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.stringAttribute());
    QVERIFY(!mSyntaxer.isRawStringStart(tokenInfo->state));
    QVERIFY(!mSyntaxer.isRawStringNoEscape(tokenInfo->state));
    QVERIFY(mSyntaxer.isRawStringEnd(tokenInfo->state));
}

void TestCppSyntaxer::test_rawstring_literal2()
{
    QStringList text{
        "R\"foo(asdfsdfoo()foo)foo\"",
    };
    QList<TokenInfoList> tokenInfos = parseLines(&mSyntaxer,text);
    PTokenInfo tokenInfo;
    tokenInfo = tokenInfos[0][0];
    QCOMPARE(tokenInfo->token,"R\"foo(");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.stringAttribute());
    QVERIFY(mSyntaxer.isRawStringStart(tokenInfo->state));
    QVERIFY(!mSyntaxer.isRawStringNoEscape(tokenInfo->state));
    QVERIFY(!mSyntaxer.isRawStringEnd(tokenInfo->state));
    tokenInfo = tokenInfos[0][1];
    QCOMPARE(tokenInfo->token,"asdfsdfoo()foo");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.stringAttribute());
    QVERIFY(!mSyntaxer.isRawStringStart(tokenInfo->state));
    QVERIFY(mSyntaxer.isRawStringNoEscape(tokenInfo->state));
    QVERIFY(!mSyntaxer.isRawStringEnd(tokenInfo->state));
    tokenInfo = tokenInfos[0][2];
    QCOMPARE(tokenInfo->token,")foo\"");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.stringAttribute());
    QVERIFY(!mSyntaxer.isRawStringStart(tokenInfo->state));
    QVERIFY(!mSyntaxer.isRawStringNoEscape(tokenInfo->state));
    QVERIFY(mSyntaxer.isRawStringEnd(tokenInfo->state));
}

void TestCppSyntaxer::test_rawstring_literal3()
{
    //not enclosed at line end(no crash)
    QStringList text{
        "R\"foo(asdfsdfoo()foo)foo",
    };
    QList<TokenInfoList> tokenInfos = parseLines(&mSyntaxer,text);
    PTokenInfo tokenInfo;
    tokenInfo = tokenInfos[0][0];
    QCOMPARE(tokenInfo->token,"R\"foo(");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.stringAttribute());
    QVERIFY(mSyntaxer.isRawStringStart(tokenInfo->state));
    QVERIFY(!mSyntaxer.isRawStringNoEscape(tokenInfo->state));
    QVERIFY(!mSyntaxer.isRawStringEnd(tokenInfo->state));
    tokenInfo = tokenInfos[0][1];
    QCOMPARE(tokenInfo->token,"asdfsdfoo()foo)foo");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.stringAttribute());
    QVERIFY(!mSyntaxer.isRawStringStart(tokenInfo->state));
    QVERIFY(mSyntaxer.isRawStringNoEscape(tokenInfo->state));
    QVERIFY(!mSyntaxer.isRawStringEnd(tokenInfo->state));
}

void TestCppSyntaxer::test_rawstring_literal4()
{
    //github issue #657
    QStringList text{
        "#include<bits/stdc++.h>",
        "int main(){",
        "  std::cout<<R\"(()a\")\";",
        "  std::cout<<\"123\";",
        "  return 0;",
        "}"
    };
    QList<TokenInfoList> tokenInfos = parseLines(&mSyntaxer,text);
    PTokenInfo tokenInfo;
    tokenInfo = tokenInfos[2][5];
    QCOMPARE(tokenInfo->token,"R\"(");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.stringAttribute());
    QVERIFY(mSyntaxer.isRawStringStart(tokenInfo->state));
    QVERIFY(!mSyntaxer.isRawStringNoEscape(tokenInfo->state));
    QVERIFY(!mSyntaxer.isRawStringEnd(tokenInfo->state));
    tokenInfo = tokenInfos[2][6];
    QCOMPARE(tokenInfo->token,"()a\"");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.stringAttribute());
    QVERIFY(!mSyntaxer.isRawStringStart(tokenInfo->state));
    QVERIFY(mSyntaxer.isRawStringNoEscape(tokenInfo->state));
    QVERIFY(!mSyntaxer.isRawStringEnd(tokenInfo->state));
    tokenInfo = tokenInfos[2][7];
    QCOMPARE(tokenInfo->token,")\"");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.stringAttribute());
    QVERIFY(!mSyntaxer.isRawStringStart(tokenInfo->state));
    QVERIFY(!mSyntaxer.isRawStringNoEscape(tokenInfo->state));
    QVERIFY(mSyntaxer.isRawStringEnd(tokenInfo->state));
}

void TestCppSyntaxer::test_backslash_at_line_end1()
{
    //backslash at line end, see: https://cppreference.com/w/c/language/translation_phases.html#Phase_2
    QStringList text = readFileToLines("resources/backslash.cpp");
    QVERIFY(!text.isEmpty());
    QList<TokenInfoList> tokenInfos = parseLines(&mSyntaxer,text);
    PTokenInfo tokenInfo;
    tokenInfo = tokenInfos[2][4];
    QCOMPARE(tokenInfo->token,"p");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.preprocessorAttribute());
    tokenInfo = tokenInfos[2][5];
    QCOMPARE(tokenInfo->token,"\\");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.symbolAttribute());
    QVERIFY(mSyntaxer.mergeWithNextLine(tokenInfo->state));
    tokenInfo = tokenInfos[3][0];
    QCOMPARE(tokenInfo->token,"u");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.preprocessorAttribute());
    tokenInfo = tokenInfos[3][1];
    QCOMPARE(tokenInfo->token,"\\");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.symbolAttribute());
    QVERIFY(mSyntaxer.mergeWithNextLine(tokenInfo->state));
    tokenInfo = tokenInfos[4][0];
    QCOMPARE(tokenInfo->token,"t");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.preprocessorAttribute());
    tokenInfo = tokenInfos[4][1];
    QCOMPARE(tokenInfo->token,"\\");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.symbolAttribute());
    QVERIFY(mSyntaxer.mergeWithNextLine(tokenInfo->state));
    tokenInfo = tokenInfos[5][0];
    QCOMPARE(tokenInfo->token,"s");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.preprocessorAttribute());
    QVERIFY(!mSyntaxer.mergeWithNextLine(tokenInfo->state));


    tokenInfo = tokenInfos[13][17];
    QCOMPARE(tokenInfo->token,"PUT");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.identifierAttribute());
    tokenInfo = tokenInfos[13][18];
    QCOMPARE(tokenInfo->token,"\\");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.symbolAttribute());
    QVERIFY(mSyntaxer.mergeWithNextLine(tokenInfo->state));
    tokenInfo = tokenInfos[14][0];
    QCOMPARE(tokenInfo->token,"S");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.identifierAttribute());
    tokenInfo = tokenInfos[14][1];
    QCOMPARE(tokenInfo->token,"\\");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.symbolAttribute());
    QVERIFY(mSyntaxer.mergeWithNextLine(tokenInfo->state));
    tokenInfo = tokenInfos[15][0];
    QCOMPARE(tokenInfo->token,"(");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.symbolAttribute());
    tokenInfo = tokenInfos[15][7];
    QCOMPARE(tokenInfo->token,"\\");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.stringEscapeSequenceAttribute());
    tokenInfo = tokenInfos[15][8];
    QCOMPARE(tokenInfo->token,"\\");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.symbolAttribute());
    QVERIFY(mSyntaxer.mergeWithNextLine(tokenInfo->state));
    tokenInfo = tokenInfos[16][0];
    QCOMPARE(tokenInfo->token,"0");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.stringEscapeSequenceAttribute());
    tokenInfo = tokenInfos[16][1];
    QCOMPARE(tokenInfo->token,"Not");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.stringAttribute());
    tokenInfo = tokenInfos[16].last();
    QCOMPARE(tokenInfo->token,"backslash");
    QCOMPARE(tokenInfo->attribute,mSyntaxer.commentAttribute());
    QVERIFY(!mSyntaxer.mergeWithNextLine(tokenInfo->state));
}

void TestCppSyntaxer::test_cpp_style_comments()
{
    QStringList text{
        "int x=10; // const char * s=\"sdfsa sadfsadf\"; int y=10; ",
        "int y=10; const char * s=\"sdfsa sadfsadf\";",
    };
    QList<TokenInfoList> tokenInfos = parseLines(&mSyntaxer,text);
    QStringList tokens = filterTokens(tokenInfos, mSyntaxer.commentAttribute());
    QCOMPARE(tokens, QStringList({
                                     "//",
                                     "const",
                                     "char",
                                     "*",
                                     "s",
                                     "=\"",
                                     "sdfsa",
                                     "sadfsadf",
                                     "\";",
                                     "int",
                                     "y",
                                     "=",
                                     "10",
                                     ";"
                                 }));
}

void TestCppSyntaxer::test_ansi_c_comments()
{
    QStringList text{
        "int x=10; /* const char * s=\"sdfsa sadfsadf\";",
        "int y=10; */int y=10;",
        "const char * s=\"sdfsa sadfsadf\";",
    };
    QList<TokenInfoList> tokenInfos = parseLines(&mSyntaxer,text);
    QStringList tokens = filterTokens(tokenInfos, mSyntaxer.commentAttribute());
    QCOMPARE(tokens, QStringList({
                                     "/*",
                                     "const",
                                     "char",
                                     "*",
                                     "s",
                                     "=\"",
                                     "sdfsa",
                                     "sadfsadf",
                                     "\";",
                                     "int",
                                     "y",
                                     "=",
                                     "10",
                                     ";",
                                     "*/"
                                 }));
}

void TestCppSyntaxer::test_block_comment_fold_events()
{
    const QStringList text{
        "/* first",
        "*/ int value; /* second",
        "continued",
        "*/",
        "#define VALUE 1 /* directive",
        "continued",
        "*/",
        "/* single */"
    };
    QList<TokenInfoList> lines = parseLines(&mSyntaxer, text);
    const auto commentEvent = [](int ch, bool started) {
        return QSynedit::BlockDelimiterEvent{
            ch, started, QSynedit::CodeBlockKind::Comment};
    };

    QVERIFY(lines[0].last()->state->blockEvents == QVector<QSynedit::BlockDelimiterEvent>{
                commentEvent(0, true)});
    QVERIFY((lines[1].last()->state->blockEvents == QVector<QSynedit::BlockDelimiterEvent>{
                commentEvent(0, false), commentEvent(text[1].indexOf("/*"), true)}));
    QVERIFY(lines[2].last()->state->blockEvents.isEmpty());
    QVERIFY(lines[3].last()->state->blockEvents == QVector<QSynedit::BlockDelimiterEvent>{
                commentEvent(0, false)});
    QVERIFY(lines[4].last()->state->blockEvents == QVector<QSynedit::BlockDelimiterEvent>{
                commentEvent(text[4].indexOf("/*"), true)});
    QVERIFY(lines[6].last()->state->blockEvents == QVector<QSynedit::BlockDelimiterEvent>{
                commentEvent(0, false)});
    QVERIFY((lines[7].last()->state->blockEvents == QVector<QSynedit::BlockDelimiterEvent>{
                commentEvent(0, true), commentEvent(text[7].lastIndexOf("*/"), false)}));
    for (const TokenInfoList &line : lines) {
        for (const PTokenInfo &token : line) {
            QCOMPARE(token->state->blockStarted, 0);
            QCOMPARE(token->state->blockEnded, 0);
        }
    }
}

void TestCppSyntaxer::test_block_comment_fold_ignores_non_comments()
{
    QList<TokenInfoList> lines = parseLines(&mSyntaxer, {
        "const char *text = \"/* not a comment */\";",
        "char slash = '/'; // /* not a comment",
        "const char *raw = R\"tag(",
        "/* still raw text */",
        ")tag\";"
    });
    for (const TokenInfoList &line : lines)
        QVERIFY(line.last()->state->blockEvents.isEmpty());
}

void TestCppSyntaxer::test_directives_and_identifier_classification()
{
    mSyntaxer.setCustomTypeKeywords(QSet<QString>{"Widget"});
    QList<TokenInfoList> lines = parseLines(&mSyntaxer, {
        "#define VALUE 1",
        "#if defined(VALUE)",
        "#else",
        "#endif",
        "int value = 0x2AU;",
        "Widget widget;",
        "$value 变量 á 𐐀value;"
    });

    QCOMPARE(filterTokens(lines, mSyntaxer.preprocessorAttribute()).join("|"),
             "#define|1|#if|#else|#endif");
    QCOMPARE(lines[0][2]->type, QSynedit::TokenType::Identifier);
    QCOMPARE(lines[0][4]->type, QSynedit::TokenType::Default);
    QCOMPARE(lines[0][4]->attribute, mSyntaxer.preprocessorAttribute());
    QCOMPARE(lines[1][2]->type, QSynedit::TokenType::Identifier);
    QCOMPARE(filterTokens(lines, mSyntaxer.keywordAttribute()),
             QStringList({"int", "Widget"}));
    QCOMPARE(filterTokens(lines, mSyntaxer.hexAttribute()),
             QStringList({"0x2AU"}));
    QCOMPARE(lines[4][2]->token, "value");
    QCOMPARE(lines[4][2]->attribute, mSyntaxer.identifierAttribute());
    QCOMPARE(lines[5][2]->token, "widget");
    QCOMPARE(lines[5][2]->attribute, mSyntaxer.identifierAttribute());
    QCOMPARE(filterTokens({lines[6]}, mSyntaxer.identifierAttribute()),
             QStringList({"$value", "变量", "á", QString::fromUcs4(U"\U00010400") + "value"}));
}

#ifdef QSYNEDIT_PROFILE_TESTS
void TestCppSyntaxer::test_profile_file()
{
    QString fileName = qEnvironmentVariable("QSYNEDIT_PROFILE_FILE");
    if (fileName.isEmpty())
        QSKIP("Set QSYNEDIT_PROFILE_FILE to run syntaxer profiling");
    profileSyntaxerFile(&mSyntaxer, fileName, "cpp");
}
#endif

void TestCppSyntaxer::test_create_instance_copies_settings()
{
    // createInstance copies ALL configuration: attribute color/style values
    // and subclass options; the clone owns its attribute objects, so later
    // changes on either side do not leak across (they are used from
    // different threads)
    mSyntaxer.keywordAttribute()->setForeground(QColor(1, 2, 3));
    mSyntaxer.keywordAttribute()->setBackground(QColor(4, 5, 6));
    mSyntaxer.keywordAttribute()->setStyles(
                QSynedit::FontStyle::fsBold | QSynedit::FontStyle::fsItalic);
    mSyntaxer.setCustomTypeKeywords(QSet<QString>{"foo", "bar"});
    mSyntaxer.setHandleLastBackSlash(false);

    auto clone = std::dynamic_pointer_cast<CppSyntaxer>(mSyntaxer.createInstance());
    QVERIFY(clone);
    QCOMPARE(clone->keywordAttribute()->foreground(), QColor(1, 2, 3));
    QCOMPARE(clone->keywordAttribute()->background(), QColor(4, 5, 6));
    QVERIFY(clone->keywordAttribute()->styles()
            == (QSynedit::FontStyle::fsBold | QSynedit::FontStyle::fsItalic));
    QVERIFY(clone->customTypeKeywords() == QSet<QString>({"foo", "bar"}));
    QVERIFY(!clone->handleLastBackSlash());

    // the clone's attribute objects are its own
    QVERIFY(clone->keywordAttribute() != mSyntaxer.keywordAttribute());
    clone->keywordAttribute()->setForeground(QColor(7, 8, 9));
    QCOMPARE(mSyntaxer.keywordAttribute()->foreground(), QColor(1, 2, 3));
}

void TestCppSyntaxer::test_keyword_slice_lookup_variants()
{
    QSynedit::CppSyntaxer syntaxer;
    for (const QString &kw : {QStringLiteral("if"), QStringLiteral("for"), QStringLiteral("try"),
                              QStringLiteral("catch"), QStringLiteral("else"), QStringLiteral("while"),
                              QStringLiteral("do")}) {
        QVERIFY2(QSynedit::CppSyntaxer::Keywords.contains(kw), qPrintable(kw));
    }

    for (const QString &kw : QSynedit::CppSyntaxer::Keywords) {
        QVERIFY2(syntaxer.isKeyword(kw), qPrintable(kw));
        syntaxer.setLine(0, kw + " x;", 1);
        QCOMPARE(syntaxer.getTokenType(), QSynedit::TokenType::Keyword);
    }
    for (const QString &nonKw : {QStringLiteral("elsewhere"), QStringLiteral("ifa"),
                                 QStringLiteral("dose"), QStringLiteral("catch2"),
                                 QStringLiteral("for_"), QStringLiteral("while2"),
                                 QStringLiteral("variable"), QStringLiteral("myint")}) {
        QVERIFY(!syntaxer.isKeyword(nonKw));
        syntaxer.setLine(0, nonKw, 1);
        QCOMPARE(syntaxer.getTokenType(), QSynedit::TokenType::Identifier);
    }

    syntaxer.setCustomTypeKeywords({"mytype", "elsex"});
    QVERIFY(syntaxer.isKeyword("mytype"));
    syntaxer.setLine(0, "mytype value;", 1);
    QCOMPARE(syntaxer.getTokenType(), QSynedit::TokenType::Keyword);
    syntaxer.setLine(0, "elsex value;", 1);
    QCOMPARE(syntaxer.getTokenType(), QSynedit::TokenType::Keyword);
    syntaxer.setLine(0, "plainVar value;", 1);
    QCOMPARE(syntaxer.getTokenType(), QSynedit::TokenType::Identifier);
    syntaxer.setCustomTypeKeywords({});

    // Larger custom keyword set exercises hash index sizing/collisions and clone rebuild
    QSet<QString> customWords;
    for (int i = 0; i < 80; ++i)
        customWords.insert(QString("custom_kw_%1").arg(i));
    syntaxer.setCustomTypeKeywords(customWords);
    QVERIFY(syntaxer.customTypeKeywords() == customWords);
    for (int i = 0; i < 80; ++i) {
        syntaxer.setLine(0, QString("custom_kw_%1").arg(i), 1);
        QCOMPARE(syntaxer.getTokenType(), QSynedit::TokenType::Keyword);
        syntaxer.setLine(0, QString("custom_kw_%1x").arg(i), 1);
        QCOMPARE(syntaxer.getTokenType(), QSynedit::TokenType::Identifier);
    }
    auto clone = std::dynamic_pointer_cast<QSynedit::CppSyntaxer>(syntaxer.createInstance());
    QVERIFY(clone);
    QVERIFY(clone->customTypeKeywords() == customWords);
    clone->setLine(0, "custom_kw_37 x;", 1);
    QCOMPARE(clone->getTokenType(), QSynedit::TokenType::Keyword);

    // Replacing custom keyword set must drop all previously indexed keys
    syntaxer.setCustomTypeKeywords({"replacement_only", "other_key"});
    syntaxer.setLine(0, "replacement_only", 1);
    QCOMPARE(syntaxer.getTokenType(), QSynedit::TokenType::Keyword);
    syntaxer.setLine(0, "custom_kw_37", 1);
    QCOMPARE(syntaxer.getTokenType(), QSynedit::TokenType::Identifier);
    syntaxer.setLine(0, "mytype", 1);
    QCOMPARE(syntaxer.getTokenType(), QSynedit::TokenType::Identifier);
    syntaxer.setCustomTypeKeywords({});
    syntaxer.setLine(0, "replacement_only", 1);
    QCOMPARE(syntaxer.getTokenType(), QSynedit::TokenType::Identifier);

    // C++ indent keywords are carried by keyword tokens, not a Statement indent stack
    auto statementKeywords = [](const QString &text) {
        QSynedit::CppSyntaxer s;
        s.setLine(0, text, 1);
        QList<TokenInfoList> parsed = parseLines(&s, {text});
        QStringList keywords;
        for (const auto &info : parsed.first()) {
            if (info->type == QSynedit::TokenType::Keyword)
                keywords.append(info->token);
        }
        return keywords;
    };
    QCOMPARE(statementKeywords(QStringLiteral("else if (a)")),
             QStringList({QStringLiteral("else"), QStringLiteral("if")}));
    QCOMPARE(statementKeywords(QStringLiteral("else   if (a)")),
             QStringList({QStringLiteral("else"), QStringLiteral("if")}));
    QCOMPARE(statementKeywords(QStringLiteral("else\tif (a)")),
             QStringList({QStringLiteral("else"), QStringLiteral("if")}));
    QCOMPARE(statementKeywords(QStringLiteral("else foo if (a)")),
             QStringList({QStringLiteral("else"), QStringLiteral("if")}));
    QCOMPARE(statementKeywords(QStringLiteral("else /*c*/ if (a)")),
             QStringList({QStringLiteral("else"), QStringLiteral("if")}));

    // C++ syntaxer no longer maintains per-state Statement indent stacks
    QSynedit::CppSyntaxer multiLine;
    multiLine.setLine(0, "else", 1);
    multiLine.nextToEol();
    QSynedit::PSyntaxState line0State = multiLine.getState();
    QVERIFY(line0State->indents.isEmpty());
    multiLine.setState(line0State);
    multiLine.setLine(1, "if (a)", 2);
    multiLine.nextToEol();
    QVERIFY(multiLine.getState()->indents.isEmpty());
}

void TestCppSyntaxer::test_get_token_len_contract()
{
    QSynedit::CppSyntaxer cpp;
    cpp.setHandleLastBackSlash(true);
    verifyTokenLengthContract(cpp, {
        QStringLiteral("int a = 1;"),
        QString(),
        QStringLiteral("   \t  "),
        QStringLiteral("foo\\"),
        QStringLiteral("   bar();"),
        QStringLiteral("#define M(x) \\   "),
        QStringLiteral("  ((x)+1)"),
        QStringLiteral("/* multi"),
        QStringLiteral(" * line \\ comment"),
        QStringLiteral(" */ int after = 0;"),
        QStringLiteral("std::vector<std::pair<int,int>> v;"),
        QStringLiteral("int 变量 = 0;")
    });
    verifyTokenLengthContract(cpp, {
        QStringLiteral("auto s = R\"(raw \\ content)\";"),
        QStringLiteral("auto r = u8R\"tag(line1"),
        QStringLiteral("line2 )tag\";"),
        QStringLiteral("const char *u = \"unclosed"),
        QStringLiteral("char c = '\\n';"),
        QStringLiteral("int x = a < b && c >> d;"),
        QStringLiteral("// single line comment"),
        QStringLiteral("/* closed */ tail")
    });
    cpp.setHandleLastBackSlash(false);
    verifyTokenLengthContract(cpp, {
        QStringLiteral("cont\\"),
        QStringLiteral("next"),
        QStringLiteral("a = b;")
    });

    QSynedit::GLSLSyntaxer glsl;
    verifyTokenLengthContract(glsl, {
        QStringLiteral("#version 330 core"),
        QStringLiteral("layout(location = 0) in vec3 pos; // comment"),
        QStringLiteral("/* multi"),
        QStringLiteral("   line */ vec4 c = vec4(1.0, 0.5, 0.25, 1.0);"),
        QString(),
        QStringLiteral("int 变量 = 3;")
    });
}

void TestCppSyntaxer::test_line_state_flags()
{
    CppSyntaxer syntaxer;
    const QList<QString> lines{
        QStringLiteral("void f() {"),
        QStringLiteral("if (a"),
        QStringLiteral("x = arr[0"),
        QStringLiteral("]);"),
        QStringLiteral("} else {"),
        QStringLiteral("}"),
        QStringLiteral("/* comment"),
        QStringLiteral("body text"),
        QStringLiteral("end */ (a[0"),
        QStringLiteral("const char* r = R\"x("),
        QStringLiteral("} ( ] inside raw"),
        QStringLiteral(")x\";"),
        QStringLiteral("if (x)"),
        QStringLiteral("else"),
        QStringLiteral("const char* p = \"if else\";"),
        QStringLiteral("#define M if (x)")
    };
    QList<QSynedit::PSyntaxState> states;
    QSynedit::PSyntaxState prev;
    for (int i = 0; i < lines.size(); ++i) {
        syntaxer.setState(prev);
        syntaxer.setLine(i, lines[i], static_cast<size_t>(i + 1));
        while (!syntaxer.eol()) {
            syntaxer.getToken();
            syntaxer.next();
        }
        QSynedit::PSyntaxState st = syntaxer.getState();
        states.append(st);
        prev = st;
    }

    const uint32_t allBrackets = QSynedit::LineFlagHasOpenBrace | QSynedit::LineFlagHasCloseBrace
            | QSynedit::LineFlagHasOpenParen | QSynedit::LineFlagHasCloseParen
            | QSynedit::LineFlagHasOpenBracket | QSynedit::LineFlagHasCloseBracket;
    auto check = [&states](int i, uint32_t mustHave, uint32_t mustNotHave) {
        const uint32_t fl = states[i]->lineFlags;
        QVERIFY2((fl & mustHave) == mustHave, qPrintable(QStringLiteral("line %1 missing bits %2 (flags %3)").arg(i).arg(mustHave).arg(fl)));
        QVERIFY2((fl & mustNotHave) == 0, qPrintable(QStringLiteral("line %1 unexpected bits %2 (flags %3)").arg(i).arg(mustNotHave).arg(fl)));
    };

    check(0, QSynedit::LineFlagHasOpenBrace, QSynedit::LineFlagHasCloseBrace | QSynedit::LineFlagPureNonCode);
    check(1, QSynedit::LineFlagHasOpenParen, QSynedit::LineFlagHasCloseParen | QSynedit::LineFlagPureNonCode);
    check(2, QSynedit::LineFlagHasOpenBracket, QSynedit::LineFlagHasCloseBracket | QSynedit::LineFlagPureNonCode);
    check(3, QSynedit::LineFlagHasCloseParen | QSynedit::LineFlagHasCloseBracket,
          QSynedit::LineFlagHasOpenParen | QSynedit::LineFlagHasOpenBracket | QSynedit::LineFlagPureNonCode);
    check(4, QSynedit::LineFlagHasOpenBrace | QSynedit::LineFlagHasCloseBrace, QSynedit::LineFlagPureNonCode);
    check(5, QSynedit::LineFlagHasCloseBrace, QSynedit::LineFlagHasOpenBrace | QSynedit::LineFlagPureNonCode);
    check(6, 0, QSynedit::LineFlagPureNonCode | allBrackets);
    check(7, QSynedit::LineFlagPureNonCode, allBrackets);
    check(8, QSynedit::LineFlagHasOpenParen | QSynedit::LineFlagHasOpenBracket, QSynedit::LineFlagPureNonCode);
    check(9, 0, QSynedit::LineFlagPureNonCode | allBrackets);
    check(10, QSynedit::LineFlagPureNonCode, allBrackets);
    check(11, 0, allBrackets);
    const uint32_t kwFlags = QSynedit::LineFlagHasIfKw | QSynedit::LineFlagHasElseKw
            | QSynedit::LineFlagEndsOpenHeader;
    QVERIFY((states[12]->lineFlags & QSynedit::LineFlagHasIfKw) != 0);
    QVERIFY((states[12]->lineFlags & QSynedit::LineFlagEndsOpenHeader) != 0);
    QVERIFY(!(states[12]->lineFlags & QSynedit::LineFlagHasElseKw));
    QVERIFY((states[13]->lineFlags & QSynedit::LineFlagHasElseKw) != 0);
    QVERIFY((states[13]->lineFlags & QSynedit::LineFlagEndsOpenHeader) != 0);
    QVERIFY((states[14]->lineFlags & kwFlags) == 0);
    QVERIFY((states[15]->lineFlags & kwFlags) == 0); // macro body if doesn't set code flags
}
