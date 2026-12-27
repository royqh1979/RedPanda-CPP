#include "test_sourcetokencursor.h"

#include <QTest>

#include "src/parser/sourcetokencursor.h"

namespace {

using K = CppTokenizer::TokenKind;

struct E {
    K kind;
    QString text;
    int line;
    int ch;
    int logLine;
    QString ws;
    bool bol;
};

E makeE(K kind, const QString &text, int line, int ch, int logLine,
        const QString &ws = QString(), bool bol = false)
{
    return E{kind, text, line, ch, logLine, ws, bol};
}

void expectTokens(const QStringList &lines, SourcePosition start,
                  const QVector<E> &expected,
                  const QStringList &expectedTrailing = QStringList(),
                  bool checkTrailing = false,
                  SourcePosition expectedEof = SourcePosition{-1, -1})
{
    Q_UNUSED(expectedTrailing);
    Q_UNUSED(checkTrailing);
    const QString fileName = QStringLiteral("/virtual/main.cpp");
    TokenTextArena pool;
    SourceTokenCursor cursor(pool, lines, fileName, start);

    QVector<PreprocessedToken> actual;
    QVector<int> logicalLines;
    while (const PreprocessedToken *token = cursor.nextToken()) {
        logicalLines.append(cursor.lastTokenLogicalLine());
        actual.append(*token);
    }

    QCOMPARE(actual.size(), expected.size());
    for (int i = 0; i < expected.size(); ++i) {
        const PreprocessedToken &t = actual.at(i);
        const E &e = expected.at(i);
        QCOMPARE(t.kind, e.kind);
        QCOMPARE(t.text.toString(), e.text);
        QCOMPARE(t.position.line, e.line);
        QCOMPARE(t.position.column, e.ch);
        QCOMPARE(logicalLines.at(i), e.logLine);
        QCOMPARE(t.leadingSpace.toString(), e.ws);
        QCOMPARE(t.atBol, e.bol);
        QCOMPARE(t.fileName, fileName);
    }

    QCOMPARE(cursor.nextToken() != nullptr, false);
    QCOMPARE(cursor.nextToken() != nullptr, false);
    if (expectedEof.line >= 0)
        QCOMPARE(cursor.physicalPosition(), expectedEof);
}

QString deseretChar()
{
    return QString::fromUcs4(U"\U00010400");
}

void expectSimple(const QStringList &lines, const QVector<E> &expected)
{
    expectTokens(lines, SourcePosition{0, 0}, expected);
}

} // namespace

void TestSourceTokenCursor::test_backslashes_resource()
{
    const QStringList lines{
        "#include <stdio.h>",
        " ",
        "#define PUTS p\\",
        "u\\",
        "t\\",
        "s",
        "/* Line splicing is in phase 2 while macros",
        " * are tokenized in phase 3 and expanded in phase 4,",
        " * so the above is equivalent to #define PUTS puts",
        " */",
        " ",
        "int main(void)",
        "{",
        " /* Use line splicing to call puts */ PUT\\",
        "S\\",
        "(\"Output ends here\\\\",
        "0Not printed\" /* After line splicing, the remaining backslash",
        "               * escapes the 0, ending the string early.",
        "               */",
        ");",
        "}"
    };
    const QVector<E> expected{
        makeE(K::Operator, QStringLiteral("#"), 0, 0, 0, QString(), true),
        makeE(K::Identifier, QStringLiteral("include"), 0, 1, 0),
        makeE(K::Operator, QStringLiteral("<"), 0, 9, 0, QStringLiteral(" ")),
        makeE(K::Identifier, QStringLiteral("stdio"), 0, 10, 0),
        makeE(K::Operator, QStringLiteral("."), 0, 15, 0),
        makeE(K::Identifier, QStringLiteral("h"), 0, 16, 0),
        makeE(K::Operator, QStringLiteral(">"), 0, 17, 0),
        makeE(K::Operator, QStringLiteral("#"), 2, 0, 2, QString(), true),
        makeE(K::Identifier, QStringLiteral("define"), 2, 1, 2),
        makeE(K::Identifier, QStringLiteral("PUTS"), 2, 8, 2, QStringLiteral(" ")),
        makeE(K::Identifier, QStringLiteral("puts"), 2, 13, 2, QStringLiteral(" ")),
        makeE(K::Identifier, QStringLiteral("int"), 11, 0, 11, QString(), true),
        makeE(K::Identifier, QStringLiteral("main"), 11, 4, 11, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral("("), 11, 8, 11),
        makeE(K::Identifier, QStringLiteral("void"), 11, 9, 11),
        makeE(K::Operator, QStringLiteral(")"), 11, 13, 11),
        makeE(K::Operator, QStringLiteral("{"), 12, 0, 12, QString(), true),
        makeE(K::Identifier, QStringLiteral("PUTS"), 13, 38, 13, QStringLiteral("   "), true),
        makeE(K::Operator, QStringLiteral("("), 15, 0, 13),
        makeE(K::StringLiteral, QStringLiteral("\"Output ends here\\0Not printed\""), 15, 1, 13),
        makeE(K::Operator, QStringLiteral(")"), 19, 0, 19, QString(), true),
        makeE(K::Operator, QStringLiteral(";"), 19, 1, 19),
        makeE(K::Operator, QStringLiteral("}"), 20, 0, 20, QString(), true),
    };
    QStringList trailing;
    for (int i = 0; i < 21; ++i)
        trailing.append(QString());
    trailing[1] = QStringLiteral(" ");
    trailing[6] = QStringLiteral(" ");
    trailing[10] = QStringLiteral(" ");
    trailing[16] = QStringLiteral("  ");
    expectTokens(lines, SourcePosition{0, 0}, expected, trailing, true, SourcePosition{20, 1});

    expectTokens({"int abc\\  ", "def;"}, SourcePosition{0, 0}, {
        makeE(K::Identifier, QStringLiteral("int"), 0, 0, 0, QString(), true),
        makeE(K::Identifier, QStringLiteral("abcdef"), 0, 4, 0, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral(";"), 1, 3, 0),
    }, {"", ""}, true, SourcePosition{1, 4});

    expectTokens({"int a\\", "b\\", "c;"}, SourcePosition{0, 0}, {
        makeE(K::Identifier, QStringLiteral("int"), 0, 0, 0, QString(), true),
        makeE(K::Identifier, QStringLiteral("abc"), 0, 4, 0, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral(";"), 2, 1, 0),
    }, {"", "", ""}, true, SourcePosition{2, 2});
}

void TestSourceTokenCursor::test_comments_resource()
{
    const QStringList lines{
        "#define TEST 1+/*",
        "test*/2/* test",
        "sadfasdf",
        "*/4",
        "",
        "int foo = 1;",
        "// int bar = 0xE+foo; // error: invalid preprocessing number 0xE+foo",
        "int bar = 0xE/*Comment expands",
        " to a space*/+foo; // OK: 0xE + foo",
        "int baz = 0xE + foo; // OK: 0xE + foo",
        "int pub = bar+++baz; // OK: bar++ + baz",
        "int ham = bar++-++baz; // OK: bar++ - ++baz",
        "// int qux = bar+++++baz; // error: bar++ ++ +baz, not bar++ + ++baz",
        "int qux = bar+++/*Saving comment*/++baz; // OK: bar++ + ++baz"
    };
    const QVector<E> expected{
        makeE(K::Operator, QStringLiteral("#"), 0, 0, 0, QString(), true),
        makeE(K::Identifier, QStringLiteral("define"), 0, 1, 0),
        makeE(K::Identifier, QStringLiteral("TEST"), 0, 8, 0, QStringLiteral(" ")),
        makeE(K::IntegerLiteral, QStringLiteral("1"), 0, 13, 0, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral("+"), 0, 14, 0),
        makeE(K::IntegerLiteral, QStringLiteral("2"), 1, 6, 0, QString(), false), // same logical line as #define (block comment is one space)
        makeE(K::IntegerLiteral, QStringLiteral("4"), 3, 2, 0, QString(), false),
        makeE(K::Identifier, QStringLiteral("int"), 5, 0, 5, QString(), true),
        makeE(K::Identifier, QStringLiteral("foo"), 5, 4, 5, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral("="), 5, 8, 5, QStringLiteral(" ")),
        makeE(K::IntegerLiteral, QStringLiteral("1"), 5, 10, 5, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral(";"), 5, 11, 5),
        makeE(K::Identifier, QStringLiteral("int"), 7, 0, 7, QString(), true),
        makeE(K::Identifier, QStringLiteral("bar"), 7, 4, 7, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral("="), 7, 8, 7, QStringLiteral(" ")),
        makeE(K::IntegerLiteral, QStringLiteral("0xE"), 7, 10, 7, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral("+"), 8, 13, 7, QString(), false),
        makeE(K::Identifier, QStringLiteral("foo"), 8, 14, 7),
        makeE(K::Operator, QStringLiteral(";"), 8, 17, 7),
        makeE(K::Identifier, QStringLiteral("int"), 9, 0, 9, QString(), true),
        makeE(K::Identifier, QStringLiteral("baz"), 9, 4, 9, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral("="), 9, 8, 9, QStringLiteral(" ")),
        makeE(K::IntegerLiteral, QStringLiteral("0xE"), 9, 10, 9, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral("+"), 9, 14, 9, QStringLiteral(" ")),
        makeE(K::Identifier, QStringLiteral("foo"), 9, 16, 9, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral(";"), 9, 19, 9),
        makeE(K::Identifier, QStringLiteral("int"), 10, 0, 10, QString(), true),
        makeE(K::Identifier, QStringLiteral("pub"), 10, 4, 10, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral("="), 10, 8, 10, QStringLiteral(" ")),
        makeE(K::Identifier, QStringLiteral("bar"), 10, 10, 10, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral("++"), 10, 13, 10),
        makeE(K::Operator, QStringLiteral("+"), 10, 15, 10),
        makeE(K::Identifier, QStringLiteral("baz"), 10, 16, 10),
        makeE(K::Operator, QStringLiteral(";"), 10, 19, 10),
        makeE(K::Identifier, QStringLiteral("int"), 11, 0, 11, QString(), true),
        makeE(K::Identifier, QStringLiteral("ham"), 11, 4, 11, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral("="), 11, 8, 11, QStringLiteral(" ")),
        makeE(K::Identifier, QStringLiteral("bar"), 11, 10, 11, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral("++"), 11, 13, 11),
        makeE(K::Operator, QStringLiteral("-"), 11, 15, 11),
        makeE(K::Operator, QStringLiteral("++"), 11, 16, 11),
        makeE(K::Identifier, QStringLiteral("baz"), 11, 18, 11),
        makeE(K::Operator, QStringLiteral(";"), 11, 21, 11),
        makeE(K::Identifier, QStringLiteral("int"), 13, 0, 13, QString(), true),
        makeE(K::Identifier, QStringLiteral("qux"), 13, 4, 13, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral("="), 13, 8, 13, QStringLiteral(" ")),
        makeE(K::Identifier, QStringLiteral("bar"), 13, 10, 13, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral("++"), 13, 13, 13),
        makeE(K::Operator, QStringLiteral("+"), 13, 15, 13),
        makeE(K::Operator, QStringLiteral("++"), 13, 34, 13, QStringLiteral(" ")),
        makeE(K::Identifier, QStringLiteral("baz"), 13, 36, 13),
        makeE(K::Operator, QStringLiteral(";"), 13, 39, 13),
    };
    const QStringList trailing{
        " ", " ", "", "", "", "", "", " ", " ", " ", " ", " ", "", " "
    };
    expectTokens(lines, SourcePosition{0, 0}, expected, trailing, true, SourcePosition{13, (int)lines.last().size()});
}

void TestSourceTokenCursor::test_last_line_backslash()
{
    expectTokens({"int abc\\"}, SourcePosition{0, 0}, {
        makeE(K::Identifier, QStringLiteral("int"), 0, 0, 0, QString(), true),
        makeE(K::Identifier, QStringLiteral("abc"), 0, 4, 0, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral("\\"), 0, 7, 0),
    }, {""}, true, SourcePosition{0, 8});
    expectTokens({QStringLiteral("ab\\"), QStringLiteral("\\"), QStringLiteral("cdef")}, SourcePosition{0, 0}, {
        makeE(K::Identifier, QStringLiteral("abcdef"), 0, 0, 0, QStringLiteral(""), true)
    }, {QStringLiteral(""), QStringLiteral(""), QStringLiteral("")}, true, SourcePosition{2, 4});

}

void TestSourceTokenCursor::test_block_comment_splice_layout()
{
    expectTokens({"/* com\\", "ment */ int x;"}, SourcePosition{0, 0}, {
        makeE(K::Identifier, QStringLiteral("int"), 1, 8, 0, QStringLiteral("  "), true),
        makeE(K::Identifier, QStringLiteral("x"), 1, 12, 0, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral(";"), 1, 13, 0),
    }, {"", ""}, true, SourcePosition{1, 14});
    expectTokens({QStringLiteral("/\\"), QStringLiteral("* c */ int a;")}, SourcePosition{0, 0}, {
        makeE(K::Identifier, QStringLiteral("int"), 1, 7, 0, QStringLiteral("  "), true),
        makeE(K::Identifier, QStringLiteral("a"), 1, 11, 0, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral(";"), 1, 12, 0),
    }, {"", ""}, true, SourcePosition{1, 13});

    expectTokens({QStringLiteral("/\\"), QStringLiteral("/ ignored"), QStringLiteral("int x;")},
                 SourcePosition{0, 0}, {
        makeE(K::Identifier, QStringLiteral("int"), 2, 0, 2, QString(), true),
        makeE(K::Identifier, QStringLiteral("x"), 2, 4, 2, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral(";"), 2, 5, 2),
    }, {"", "", ""}, true, SourcePosition{2, 6});

    expectTokens({QStringLiteral("/* a \\"), QStringLiteral("b */"), QStringLiteral("int y;")},
                 SourcePosition{0, 0}, {
        makeE(K::Identifier, QStringLiteral("int"), 2, 0, 2, QString(), true),
        makeE(K::Identifier, QStringLiteral("y"), 2, 4, 2, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral(";"), 2, 5, 2),
    }, {"", " ", ""}, true, SourcePosition{2, 6});

    expectTokens({QStringLiteral("/* a *\\"), QStringLiteral("/ int x;")}, SourcePosition{0, 0}, {
        makeE(K::Identifier, QStringLiteral("int"), 1, 2, 0, QStringLiteral("  "), true),
        makeE(K::Identifier, QStringLiteral("x"), 1, 6, 0, QStringLiteral(" "), false),
        makeE(K::Operator, QStringLiteral(";"), 1, 7, 0, QStringLiteral(""), false)
    }, {QStringLiteral(""), QStringLiteral("")}, true, SourcePosition{1, 8});

    expectTokens({QStringLiteral("int a; // x \\"), QStringLiteral("int b;")}, SourcePosition{0, 0}, {
        makeE(K::Identifier, QStringLiteral("int"), 0, 0, 0, QStringLiteral(""), true),
        makeE(K::Identifier, QStringLiteral("a"), 0, 4, 0, QStringLiteral(" "), false),
        makeE(K::Operator, QStringLiteral(";"), 0, 5, 0, QStringLiteral(""), false)
    }, {QStringLiteral(""), QStringLiteral(" ")}, true, SourcePosition{1, 6});

}

void TestSourceTokenCursor::test_raw_prefix_after_identifier()
{
    expectSimple({"const char* b = COLORR\"(y)\";"}, {
        makeE(K::Identifier, QStringLiteral("const"), 0, 0, 0, QString(), true),
        makeE(K::Identifier, QStringLiteral("char"), 0, 6, 0, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral("*"), 0, 10, 0),
        makeE(K::Identifier, QStringLiteral("b"), 0, 12, 0, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral("="), 0, 14, 0, QStringLiteral(" ")),
        makeE(K::Identifier, QStringLiteral("COLORR"), 0, 16, 0, QStringLiteral(" ")),
        makeE(K::StringLiteral, QStringLiteral("\"(y)\""), 0, 22, 0),
        makeE(K::Operator, QStringLiteral(";"), 0, 27, 0),
    });
}

void TestSourceTokenCursor::test_unicode_and_udl()
{
    expectSimple({"$name na$me 变量"}, {
        makeE(K::Identifier, QStringLiteral("$name"), 0, 0, 0, QString(), true),
        makeE(K::Identifier, QStringLiteral("na$me"), 0, 6, 0, QStringLiteral(" ")),
        makeE(K::Identifier, QStringLiteral("变量"), 0, 12, 0, QStringLiteral(" ")),
    });

    const QString deseret = deseretChar();
    expectSimple({deseret + QStringLiteral("value x")}, {
        makeE(K::Identifier, deseret + QStringLiteral("value"), 0, 0, 0, QString(), true),
        makeE(K::Identifier, QStringLiteral("x"), 0, 8, 0, QStringLiteral(" ")),
    });

    const QString u2118 = QString(1, QChar(0x2118));
    const QString u0301 = QString(1, QChar(0x0301));
    const QString u00b7 = QString(1, QChar(0x00B7));
    const QString u00a9 = QString(1, QChar(0x00A9));
    const QString s3 = QStringLiteral("$name na$me name$1 变量 ") + u2118 + QStringLiteral("value ")
            + QStringLiteral("a") + u0301 + QStringLiteral(" a") + u00b7 + QStringLiteral(" ") + deseret + QStringLiteral("value");
    const QVector<int> chs{0, 6, 12, 19, 22, 29, 32, 35};
    const QVector<QString> words{
        QStringLiteral("$name"), QStringLiteral("na$me"), QStringLiteral("name$1"),
        QStringLiteral("变量"), u2118 + QStringLiteral("value"),
        QStringLiteral("a") + u0301, QStringLiteral("a") + u00b7,
        deseret + QStringLiteral("value")
    };
    QVector<E> expected3;
    for (int i = 0; i < words.size(); ++i)
        expected3.append(makeE(K::Identifier, words.at(i), 0, chs.at(i), 0,
                               i == 0 ? QString() : QStringLiteral(" "), i == 0));
    expectSimple({s3}, expected3);

    expectSimple({u0301 + QStringLiteral("abc")}, {
        makeE(K::Operator, u0301, 0, 0, 0, QString(), true),
        makeE(K::Identifier, QStringLiteral("abc"), 0, 1, 0),
    });
    expectSimple({QStringLiteral("a") + u00a9 + QStringLiteral("b")}, {
        makeE(K::Identifier, QStringLiteral("a"), 0, 0, 0, QString(), true),
        makeE(K::Operator, u00a9, 0, 1, 0),
        makeE(K::Identifier, QStringLiteral("b"), 0, 2, 0),
    });

    expectSimple({QStringLiteral("auto value = \"text\"$suffix; auto number=42变量;")}, {
        makeE(K::Identifier, QStringLiteral("auto"), 0, 0, 0, QString(), true),
        makeE(K::Identifier, QStringLiteral("value"), 0, 5, 0, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral("="), 0, 11, 0, QStringLiteral(" ")),
        makeE(K::StringLiteral, QStringLiteral("\"text\"$suffix"), 0, 13, 0, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral(";"), 0, 26, 0),
        makeE(K::Identifier, QStringLiteral("auto"), 0, 28, 0, QStringLiteral(" ")),
        makeE(K::Identifier, QStringLiteral("number"), 0, 33, 0, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral("="), 0, 39, 0),
        makeE(K::IntegerLiteral, QStringLiteral("42变量"), 0, 40, 0, QString()),
        makeE(K::Operator, QStringLiteral(";"), 0, 44, 0),
    });

    expectSimple({QStringLiteral("\"text\"") + deseret + QStringLiteral(" 42") + deseret}, {
        makeE(K::StringLiteral, QStringLiteral("\"text\"") + deseret, 0, 0, 0, QString(), true),
        makeE(K::IntegerLiteral, QStringLiteral("42") + deseret, 0, 9, 0, QStringLiteral(" ")),
    });
}

void TestSourceTokenCursor::test_strings_and_unterminated_string()
{
    expectSimple({QStringLiteral("\"a\\\"b\" \"x\"")}, {
        makeE(K::StringLiteral, QStringLiteral("\"a\\\"b\""), 0, 0, 0, QString(), true),
        makeE(K::StringLiteral, QStringLiteral("\"x\""), 0, 7, 0, QStringLiteral(" ")),
    });
    expectSimple({QStringLiteral("'\\'' 'ab' '\\n'")}, {
        makeE(K::CharacterLiteral, QStringLiteral("'\\''"), 0, 0, 0, QString(), true),
        makeE(K::CharacterLiteral, QStringLiteral("'ab'"), 0, 5, 0, QStringLiteral(" ")),
        makeE(K::CharacterLiteral, QStringLiteral("'\\n'"), 0, 10, 0, QStringLiteral(" ")),
    });
    expectTokens({QStringLiteral("\"abc"), QStringLiteral("int x;")}, SourcePosition{0, 0}, {
        makeE(K::StringLiteral, QStringLiteral("\"abc"), 0, 0, 0, QString(), true),
        makeE(K::Identifier, QStringLiteral("int"), 1, 0, 1, QString(), true),
        makeE(K::Identifier, QStringLiteral("x"), 1, 4, 1, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral(";"), 1, 5, 1),
    }, {"", ""}, true, SourcePosition{1, 6});
    expectTokens({QStringLiteral("L\\"), QStringLiteral("\"x\"")}, SourcePosition{0, 0}, {
        makeE(K::StringLiteral, QStringLiteral("L\"x\""), 0, 0, 0, QString(), true),
    }, {"", ""}, true, SourcePosition{1, 3});

    expectTokens({QStringLiteral("u8\\"), QStringLiteral("\"s\"")}, SourcePosition{0, 0}, {
        makeE(K::StringLiteral, QStringLiteral("u8\"s\""), 0, 0, 0, QString(), true),
    }, {"", ""}, true, SourcePosition{1, 3});

    expectTokens({QStringLiteral("\"x\"s\\"), QStringLiteral("v")}, SourcePosition{0, 0}, {
        makeE(K::StringLiteral, QStringLiteral("\"x\"sv"), 0, 0, 0, QStringLiteral(""), true)
    }, {QStringLiteral(""), QStringLiteral("")}, true, SourcePosition{1, 1});

    expectTokens({QStringLiteral("\"x\"s\\"), QStringLiteral("\\"), QStringLiteral("v")}, SourcePosition{0, 0}, {
        makeE(K::StringLiteral, QStringLiteral("\"x\"sv"), 0, 0, 0, QStringLiteral(""), true)
    }, {QStringLiteral(""), QStringLiteral(""), QStringLiteral("")}, true, SourcePosition{2, 1});

}

void TestSourceTokenCursor::test_sharp_tokens()
{
    expectSimple({QStringLiteral("a # b ## c")}, {
        makeE(K::Identifier, QStringLiteral("a"), 0, 0, 0, QString(), true),
        makeE(K::Operator, QStringLiteral("#"), 0, 2, 0, QStringLiteral(" ")),
        makeE(K::Identifier, QStringLiteral("b"), 0, 4, 0, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral("##"), 0, 6, 0, QStringLiteral(" ")),
        makeE(K::Identifier, QStringLiteral("c"), 0, 9, 0, QStringLiteral(" ")),
    });

    const QStringList lines{QStringLiteral("  # ##a#b")};
    expectSimple(lines, {
        makeE(K::Operator, QStringLiteral("#"), 0, 2, 0, QStringLiteral("  "), true),
        makeE(K::Operator, QStringLiteral("##"), 0, 4, 0, QStringLiteral(" ")),
        makeE(K::Identifier, QStringLiteral("a"), 0, 6, 0),
        makeE(K::Operator, QStringLiteral("#"), 0, 7, 0),
        makeE(K::Identifier, QStringLiteral("b"), 0, 8, 0),
    });

    TokenTextArena pool;
    SourceTokenCursor cursor(pool, lines, QStringLiteral("/virtual/main.cpp"));
    const PreprocessedToken *peeked = cursor.peekToken();
    QVERIFY(peeked != nullptr);
    const QString peekText = peeked->text.toString();
    const PreprocessedToken *first = cursor.nextToken();
    QVERIFY(first != nullptr);
    QCOMPARE(first->text.toString(), peekText);
    QCOMPARE(first->position.column, 2);
    const PreprocessedToken *secondPeek = cursor.peekToken();
    QVERIFY(secondPeek != nullptr);
    QCOMPARE(secondPeek->text, QStringLiteral("##"));
}

void TestSourceTokenCursor::test_raw_delimiter_validation()
{
    expectSimple({QStringLiteral("R\"abcdefghijklmnop(x)abcdefghijklmnop\"")}, {
        makeE(K::StringLiteral, QStringLiteral("R\"abcdefghijklmnop(x)abcdefghijklmnop\""), 0, 0, 0, QString(), true),
    });
    expectSimple({QStringLiteral("R\"abcdefghijklmnopq(x)abcdefghijklmnopq\"")}, {
        makeE(K::Identifier, QStringLiteral("R"), 0, 0, 0, QString(), true),
        makeE(K::StringLiteral, QStringLiteral("\"abcdefghijklmnopq(x)abcdefghijklmnopq\""), 0, 1, 0),
    });
    expectSimple({QStringLiteral("R\"a b(x)a b\"")}, {
        makeE(K::Identifier, QStringLiteral("R"), 0, 0, 0, QString(), true),
        makeE(K::StringLiteral, QStringLiteral("\"a b(x)a b\""), 0, 1, 0),
    });
    expectSimple({QStringLiteral("R\"abc\"")}, {
        makeE(K::Identifier, QStringLiteral("R"), 0, 0, 0, QString(), true),
        makeE(K::StringLiteral, QStringLiteral("\"abc\""), 0, 1, 0),
    });
    expectSimple({QStringLiteral("R\"(//x/*y*/)\"")}, {
        makeE(K::StringLiteral, QStringLiteral("R\"(//x/*y*/)\""), 0, 0, 0, QString(), true),
    });
    expectSimple({QStringLiteral("LR\"(x)\"")}, {
        makeE(K::StringLiteral, QStringLiteral("LR\"(x)\""), 0, 0, 0, QString(), true),
    });
    expectSimple({QStringLiteral("uR\"(y)\"")}, {
        makeE(K::StringLiteral, QStringLiteral("uR\"(y)\""), 0, 0, 0, QString(), true),
    });
    expectSimple({QStringLiteral("UR\"(z)\"")}, {
        makeE(K::StringLiteral, QStringLiteral("UR\"(z)\""), 0, 0, 0, QString(), true),
    });
    expectSimple({QStringLiteral("u8R\"(w)\"")}, {
        makeE(K::StringLiteral, QStringLiteral("u8R\"(w)\""), 0, 0, 0, QString(), true),
    });
    expectSimple({QStringLiteral("R\"(x)\"sv")}, {
        makeE(K::StringLiteral, QStringLiteral("R\"(x)\"sv"), 0, 0, 0, QString(), true),
    });
    expectTokens({QStringLiteral("R\\"), QStringLiteral("\"(x)\"")}, SourcePosition{0, 0}, {
        makeE(K::StringLiteral, QStringLiteral("R\"(x)\""), 0, 0, 0, QString(), true),
    }, {"", ""}, true, SourcePosition{1, 5});

    expectSimple({QStringLiteral("LR\"abc\"")}, {
        makeE(K::Identifier, QStringLiteral("LR"), 0, 0, 0, QString(), true),
        makeE(K::StringLiteral, QStringLiteral("\"abc\""), 0, 2, 0),
    });
    expectSimple({QStringLiteral("u8R\"abc\"")}, {
        makeE(K::Identifier, QStringLiteral("u8R"), 0, 0, 0, QString(), true),
        makeE(K::StringLiteral, QStringLiteral("\"abc\""), 0, 3, 0),
    });

}

void TestSourceTokenCursor::test_exact_whitespace_and_empty_lines()
{
    expectTokens({" \t ", " \t a  b \t", ""}, SourcePosition{0, 0}, {
        makeE(K::Identifier, QStringLiteral("a"), 1, 3, 1, QStringLiteral(" \t "), true),
        makeE(K::Identifier, QStringLiteral("b"), 1, 6, 1, QStringLiteral("  ")),
    }, {" \t ", " \t", ""}, true, SourcePosition{2, 0});

    expectTokens({}, SourcePosition{0, 0}, {}, {}, true);
    expectTokens({""}, SourcePosition{0, 0}, {}, {""}, true, SourcePosition{0, 0});
    expectTokens({"a", "", "b"}, SourcePosition{0, 0}, {
        makeE(K::Identifier, QStringLiteral("a"), 0, 0, 0, QString(), true),
        makeE(K::Identifier, QStringLiteral("b"), 2, 0, 2, QString(), true),
    }, {"", "", ""}, true, SourcePosition{2, 1});
    expectSimple({QStringLiteral("a  b\tc")}, {
        makeE(K::Identifier, QStringLiteral("a"), 0, 0, 0, QString(), true),
        makeE(K::Identifier, QStringLiteral("b"), 0, 3, 0, QStringLiteral("  ")),
        makeE(K::Identifier, QStringLiteral("c"), 0, 5, 0, QStringLiteral("\t")),
    });
}

void TestSourceTokenCursor::test_pp_numbers()
{
    expectSimple({QStringLiteral("1e+2 0x1p-2 1+2 1'e+3")}, {
        makeE(K::FloatingLiteral, QStringLiteral("1e+2"), 0, 0, 0, QString(), true),
        makeE(K::FloatingLiteral, QStringLiteral("0x1p-2"), 0, 5, 0, QStringLiteral(" ")),
        makeE(K::IntegerLiteral, QStringLiteral("1"), 0, 12, 0, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral("+"), 0, 13, 0),
        makeE(K::IntegerLiteral, QStringLiteral("2"), 0, 14, 0),
        makeE(K::FloatingLiteral, QStringLiteral("1'e+3"), 0, 16, 0, QStringLiteral(" ")),
    });
    expectSimple({QStringLiteral("0x10UL 3.14e-10 1.5f 010")}, {
        makeE(K::IntegerLiteral, QStringLiteral("0x10UL"), 0, 0, 0, QString(), true),
        makeE(K::FloatingLiteral, QStringLiteral("3.14e-10"), 0, 7, 0, QStringLiteral(" ")),
        makeE(K::FloatingLiteral, QStringLiteral("1.5f"), 0, 16, 0, QStringLiteral(" ")),
        makeE(K::IntegerLiteral, QStringLiteral("010"), 0, 21, 0, QStringLiteral(" ")),
    });
    expectTokens({QStringLiteral("0\\"), QStringLiteral("x1p-2")}, SourcePosition{0, 0}, {
        makeE(K::FloatingLiteral, QStringLiteral("0x1p-2"), 0, 0, 0, QStringLiteral(""), true)
    }, {QStringLiteral(""), QStringLiteral("")}, true, SourcePosition{1, 5});

    expectTokens({QStringLiteral(".\\"), QStringLiteral("5")}, SourcePosition{0, 0}, {
        makeE(K::FloatingLiteral, QStringLiteral(".5"), 0, 0, 0, QStringLiteral(""), true)
    }, {QStringLiteral(""), QStringLiteral("")}, true, SourcePosition{1, 1});

    expectTokens({QStringLiteral("0x1\\"), QStringLiteral("\\"), QStringLiteral("p-2")}, SourcePosition{0, 0}, {
        makeE(K::FloatingLiteral, QStringLiteral("0x1p-2"), 0, 0, 0, QStringLiteral(""), true)
    }, {QStringLiteral(""), QStringLiteral(""), QStringLiteral("")}, true, SourcePosition{2, 3});

}

void TestSourceTokenCursor::test_operators()
{
    const QString single = QStringLiteral("+ - * / % ^ & | ~ ! = < > [ ] ( ) { } , ; : . ?");
    const QStringList singleList = single.split(QLatin1Char(' '));
    QVector<E> expectedSingle;
    for (int i = 0; i < singleList.size(); ++i)
        expectedSingle.append(makeE(K::Operator, singleList.at(i), 0, 2 * i, 0,
                                    i == 0 ? QString() : QStringLiteral(" "), i == 0));
    expectSimple({single}, expectedSingle);

    expectSimple({QStringLiteral("_x x1 中文")}, {
        makeE(K::Identifier, QStringLiteral("_x"), 0, 0, 0, QString(), true),
        makeE(K::Identifier, QStringLiteral("x1"), 0, 3, 0, QStringLiteral(" ")),
        makeE(K::Identifier, QStringLiteral("中文"), 0, 6, 0, QStringLiteral(" ")),
    });

    const QStringList multiOps{
        "<<=", ">>=", "<=>", "...", "->*", "::", "++", "--", "+=", "-=",
        "*=", "/=", "%=", "==", "!=", "<=", ">=", "&&", "||", "&=",
        "|=", "^=", "<<", ">>", "->", ".*"
    };
    QCOMPARE(multiOps.size(), 26);
    QVector<E> expectedMulti;
    int ch = 0;
    for (int i = 0; i < multiOps.size(); ++i) {
        expectedMulti.append(makeE(K::Operator, multiOps.at(i), 0, ch, 0,
                                   i == 0 ? QString() : QStringLiteral(" "), i == 0));
        ch += multiOps.at(i).size() + 1;
    }
    expectSimple({multiOps.join(QLatin1Char(' '))}, expectedMulti);

    expectSimple({QStringLiteral("<== >>==")}, {
        makeE(K::Operator, QStringLiteral("<="), 0, 0, 0, QString(), true),
        makeE(K::Operator, QStringLiteral("="), 0, 2, 0),
        makeE(K::Operator, QStringLiteral(">>="), 0, 4, 0, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral("="), 0, 7, 0),
    });
    expectSimple({QStringLiteral("value>>=1;")}, {
        makeE(K::Identifier, QStringLiteral("value"), 0, 0, 0, QString(), true),
        makeE(K::Operator, QStringLiteral(">>="), 0, 5, 0),
        makeE(K::IntegerLiteral, QStringLiteral("1"), 0, 8, 0),
        makeE(K::Operator, QStringLiteral(";"), 0, 9, 0),
    });
    expectTokens({QStringLiteral("+\\"), QStringLiteral("+")}, SourcePosition{0, 0}, {
        makeE(K::Operator, QStringLiteral("++"), 0, 0, 0, QString(), true),
    }, {"", ""}, true, SourcePosition{1, 1});
    expectTokens({QStringLiteral("<\\"), QStringLiteral("=")}, SourcePosition{0, 0}, {
        makeE(K::Operator, QStringLiteral("<="), 0, 0, 0, QString(), true),
    }, {"", ""}, true, SourcePosition{1, 1});
    expectTokens({QStringLiteral(">\\"), QStringLiteral(">= ")}, SourcePosition{0, 0}, {
        makeE(K::Operator, QStringLiteral(">>="), 0, 0, 0, QString(), true),
    }, {"", " "}, true, SourcePosition{1, 3});

}

void TestSourceTokenCursor::test_unterminated_escapes()
{
    expectTokens({QStringLiteral("\"abc\\x"), QStringLiteral("'x\\y")}, SourcePosition{0, 0}, {
        makeE(K::StringLiteral, QStringLiteral("\"abc\\x"), 0, 0, 0, QString(), true),
        makeE(K::CharacterLiteral, QStringLiteral("'x\\y"), 1, 0, 1, QString(), true),
    }, {"", ""}, true, SourcePosition{1, 4});

    expectTokens({QStringLiteral("\"abc\\")}, SourcePosition{0, 0}, {
        makeE(K::StringLiteral, QStringLiteral("\"abc\\"), 0, 0, 0, QString(), true),
    }, {""}, true, SourcePosition{0, 5});
    expectTokens({QStringLiteral("'x\\")}, SourcePosition{0, 0}, {
        makeE(K::CharacterLiteral, QStringLiteral("'x\\"), 0, 0, 0, QString(), true),
    }, {""}, true, SourcePosition{0, 3});
}

void TestSourceTokenCursor::test_raw_empty_multiline_unterminated()
{
    expectTokens({QStringLiteral("R\"()\"")}, SourcePosition{0, 0}, {
        makeE(K::StringLiteral, QStringLiteral("R\"()\""), 0, 0, 0, QString(), true),
    }, {""}, true, SourcePosition{0, 5});

    expectTokens({QStringLiteral("R\"(a"), QString(), QStringLiteral("b)\"")}, SourcePosition{0, 0}, {
        makeE(K::StringLiteral, QStringLiteral("R\"(a\n\nb)\""), 0, 0, 0, QString(), true),
    }, {"", "", ""}, true, SourcePosition{2, 3});

    expectTokens({QStringLiteral("R\"(abc"), QStringLiteral("def")}, SourcePosition{0, 0}, {
        makeE(K::StringLiteral, QStringLiteral("R\"(abc\ndef"), 0, 0, 0, QString(), true),
    }, {"", ""}, true, SourcePosition{1, 3});
    expectTokens({QStringLiteral("R\"(abc\\"), QStringLiteral("def)\"")}, SourcePosition{0, 0}, {
        makeE(K::StringLiteral, QStringLiteral("R\"(abcdef)\""), 0, 0, 0, QStringLiteral(""), true)
    }, {QStringLiteral(""), QStringLiteral("")}, true, SourcePosition{1, 5});

    expectTokens({QStringLiteral("R\"tag(x\\"), QStringLiteral(")tag\""), QStringLiteral("int y;")}, SourcePosition{0, 0}, {
        makeE(K::StringLiteral, QStringLiteral("R\"tag(x)tag\""), 0, 0, 0, QStringLiteral(""), true),
        makeE(K::Identifier, QStringLiteral("int"), 2, 0, 2, QStringLiteral(""), true),
        makeE(K::Identifier, QStringLiteral("y"), 2, 4, 2, QStringLiteral(" "), false),
        makeE(K::Operator, QStringLiteral(";"), 2, 5, 2, QStringLiteral(""), false)
    }, {QStringLiteral(""), QStringLiteral(""), QStringLiteral("")}, true, SourcePosition{2, 6});

    expectTokens({QStringLiteral("R\"(a\\"), QStringLiteral("\\"), QStringLiteral("b)\"")}, SourcePosition{0, 0}, {
        makeE(K::StringLiteral, QStringLiteral("R\"(ab)\""), 0, 0, 0, QStringLiteral(""), true)
    }, {QStringLiteral(""), QStringLiteral(""), QStringLiteral("")}, true, SourcePosition{2, 3});

}

void TestSourceTokenCursor::test_start_position()
{
    const QStringList lines{QStringLiteral("skip"), QStringLiteral("  int x")};
    expectTokens(lines, SourcePosition{1, 2}, {
        makeE(K::Identifier, QStringLiteral("int"), 1, 2, 1, QString(), true),
        makeE(K::Identifier, QStringLiteral("x"), 1, 6, 1, QStringLiteral(" ")),
    }, {""}, true, SourcePosition{1, 7});
}

void TestSourceTokenCursor::test_utf16_positions_after_literals()
{
    const QString deseret = deseretChar();
    expectSimple({deseret + QStringLiteral(" x;")}, {
        makeE(K::Identifier, deseret, 0, 0, 0, QString(), true),
        makeE(K::Identifier, QStringLiteral("x"), 0, 3, 0, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral(";"), 0, 4, 0),
    });
    expectSimple({deseret + QStringLiteral("value x;")}, {
        makeE(K::Identifier, deseret + QStringLiteral("value"), 0, 0, 0, QString(), true),
        makeE(K::Identifier, QStringLiteral("x"), 0, 8, 0, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral(";"), 0, 9, 0),
    });
    expectTokens({QStringLiteral("R\"tag(first"), QStringLiteral("second)tag\"; int after;")},
                 SourcePosition{0, 0}, {
        makeE(K::StringLiteral, QStringLiteral("R\"tag(first\nsecond)tag\""), 0, 0, 0, QString(), true),
        makeE(K::Operator, QStringLiteral(";"), 1, 11, 1, QString(), true),
        makeE(K::Identifier, QStringLiteral("int"), 1, 13, 1, QStringLiteral(" ")),
        makeE(K::Identifier, QStringLiteral("after"), 1, 17, 1, QStringLiteral(" ")),
        makeE(K::Operator, QStringLiteral(";"), 1, 22, 1),
    }, {"", ""}, true, SourcePosition{1, 23});
}

void TestSourceTokenCursor::test_skip_logical_line_peek_and_idempotent()
{
    TokenTextArena pool;
    const QStringList lines{
        QStringLiteral("one two"),
        QStringLiteral("int nextLine;"),
        QStringLiteral("after")
    };
    SourceTokenCursor cursor(pool, lines, QStringLiteral("/virtual/skip.cpp"));
    cursor.skipRestOfLogicalLine(0);
    cursor.skipRestOfLogicalLine(0); // idempotent: must not skip line 1
    const PreprocessedToken *t1 = cursor.nextToken();
    QVERIFY(t1 != nullptr);
    QCOMPARE(t1->text.toString(), QStringLiteral("int"));
    QCOMPARE(t1->position.line, 1);

    // Peeked token on current logical line is skipped past; cursor already beyond it.
    const QStringList lines2{QStringLiteral("a b"), QStringLiteral("c d")};
    SourceTokenCursor c2(pool, lines2, QString());
    QVERIFY(c2.peekToken() != nullptr); // peeked 'a'
    c2.skipRestOfLogicalLine(0);
    const PreprocessedToken *cToken = c2.nextToken();
    QVERIFY(cToken != nullptr);
    QCOMPARE(cToken->text.toString(), QStringLiteral("c"));
    QCOMPARE(cToken->position.line, 1);

    // Peeked token already on next logical line is preserved without being dropped or duplicated.
    const QStringList lines3{QStringLiteral("x"), QStringLiteral("y z")};
    SourceTokenCursor c3(pool, lines3, QString());
    QCOMPARE(c3.nextToken()->text.toString(), QStringLiteral("x"));
    const PreprocessedToken *peeked = c3.peekToken();
    QVERIFY(peeked != nullptr);
    QCOMPARE(peeked->text.toString(), QStringLiteral("y"));
    c3.skipRestOfLogicalLine(0);
    const PreprocessedToken *gotY = c3.nextToken();
    QVERIFY(gotY != nullptr);
    QCOMPARE(gotY->text.toString(), QStringLiteral("y"));
    QCOMPARE(gotY->position.line, 1);
}

void TestSourceTokenCursor::test_multiline_comment_keeps_logical_line()
{
    TokenTextArena pool;
    {
        const QStringList lines{QStringLiteral("#define M /* a"),
                                QStringLiteral("b */ 42"),
                                QStringLiteral("int after;")};
        SourceTokenCursor c(pool, lines, QString(), SourcePosition{0, 0}, {}, true);
        const PreprocessedToken *head = c.nextToken();
        QVERIFY(head != nullptr);
        QVERIFY(head->kind == CppTokenizer::TokenKind::DirectiveHead);
        const PreprocessedToken *name = c.nextToken();
        QVERIFY(name != nullptr);
        QCOMPARE(name->text.toString(), QStringLiteral("M"));
        const PreprocessedToken *val = c.nextToken();
        QVERIFY(val != nullptr);
        QCOMPARE(val->text.toString(), QStringLiteral("42"));
        QCOMPARE(val->position.line, 1); // physical position preserved
        QCOMPARE(c.lastTokenLogicalLine(), 0);
        const PreprocessedToken *after = c.nextToken();
        QVERIFY(after != nullptr);
        QCOMPARE(after->text.toString(), QStringLiteral("int"));
        QCOMPARE(after->position.line, 2);
        QCOMPARE(c.lastTokenLogicalLine(), 2);
        QVERIFY(after->atBol);
    }
    {
        const QStringList lines{QStringLiteral("/*"), QStringLiteral("*/ #define X 7")};
        SourceTokenCursor c(pool, lines, QString(), SourcePosition{0, 0}, {}, true);
        const PreprocessedToken *hash = c.nextToken();
        QVERIFY(hash != nullptr);
        QVERIFY(hash->kind == CppTokenizer::TokenKind::DirectiveHead);
        QVERIFY(hash->atBol); // comment-only prefix replaced by one space: '#' is BOL
        QCOMPARE(hash->text.toString(), QStringLiteral("#define"));
    }
    {
        const QStringList lines{QStringLiteral("int before; /*"), QStringLiteral("*/ #define Y 9")};
        SourceTokenCursor c(pool, lines, QString(), SourcePosition{0, 0}, {}, true);
        while (const PreprocessedToken *t = c.nextToken()) {
            if (t->text == QLatin1String("#")) {
                QVERIFY(t->kind != CppTokenizer::TokenKind::DirectiveHead || !t->atBol);
            }
        }
    }
    {
        const QStringList lines{QStringLiteral("#define Z 1")};
        SourceTokenCursor c(pool, lines, QString(), SourcePosition{0, 0}, {}, true);
        const PreprocessedToken *h = c.nextToken();
        QVERIFY(h != nullptr && h->kind == CppTokenizer::TokenKind::DirectiveHead);
        QCOMPARE(h->text.toString(), QStringLiteral("#define"));
        const PreprocessedToken *n = c.nextToken();
        QVERIFY(n != nullptr && n->kind == CppTokenizer::TokenKind::Identifier);
        QCOMPARE(n->text.toString(), QStringLiteral("Z"));
    }
}

void TestSourceTokenCursor::test_stop_requested()
{
    const QStringList lines{QStringLiteral("int value;")};
    const SourcePosition start{0, 2};
    TokenTextArena pool;
    SourceTokenCursor cursor(pool, lines, QStringLiteral("/virtual/main.cpp"), start, []() { return true; });
    QVERIFY(cursor.nextToken() == nullptr);
    QVERIFY(cursor.peekToken() == nullptr);
    QVERIFY(cursor.nextToken() == nullptr);
    QVERIFY(cursor.stopped());
    QCOMPARE(cursor.physicalPosition(), start);
}
