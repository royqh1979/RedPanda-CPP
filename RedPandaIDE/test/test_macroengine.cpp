/*
 * Copyright (C) 2026 Roy Qu (royqh1979@gmail.com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
#include "test_macroengine.h"

#include <QTest>

#include "src/parser/cpppreprocessor.h"
#include "src/parser/conditionevaluator.h"
#include "src/parser/macroengine.h"
#include "src/parser/sourcetokencursor.h"

namespace {

using Kind = CppTokenizer::TokenKind;
using DefineMap = QHash<QString, PDefine>;

PDefine makeDef(const QString &name, const QString &args, const QString &value)
{
    PDefine d = std::make_shared<Define>();
    d->name = name;
    d->args = args;
    d->value = value;
    MacroEngine::compileReplacementList(d);
    return d;
}

TokenTextArena &testPool()
{
    static TokenTextArena s_pool;
    return s_pool;
}

QVector<PreprocessedToken> lexLines(const QStringList &lines)
{
    SourceTokenCursor cursor(testPool(), lines, QStringLiteral("/virtual/macro_input.cpp"));
    QVector<PreprocessedToken> tokens;
    while (const PreprocessedToken *t = cursor.nextToken())
        tokens.append(*t);
    return tokens;
}

QVector<PreprocessedToken> lexLine(const QString &line)
{
    return lexLines({line});
}

QStringList texts(const QVector<PreprocessedToken> &tokens)
{
    QStringList result;
    for (const PreprocessedToken &t : tokens)
        result.append(t.text.toString());
    return result;
}

void expectTokens(const QVector<PreprocessedToken> &actual, const QString &expectedExpr)
{
    const QVector<PreprocessedToken> expected = lexLine(expectedExpr);
    QCOMPARE(texts(actual), texts(expected));
    QCOMPARE(actual.size(), expected.size());
    for (int i = 0; i < actual.size(); ++i)
        QCOMPARE(actual.at(i).kind, expected.at(i).kind);
}

MacroEngine makeEngine(const DefineMap &defs)
{
    return MacroEngine(testPool(), [&defs](QStringView name) -> PDefine {
        return defs.value(QString::fromRawData(name.data(), name.size()), PDefine());
    });
}

QStringList dumpReplacementList(const MacroReplacementList &entries)
{
    QStringList result;
    for (const MacroReplacementEntry &entry : entries) {
        switch (entry.kind) {
        case MacroReplacementEntry::Kind::VarOptBegin:
            result.append(QStringLiteral("voB"));
            continue;
        case MacroReplacementEntry::Kind::VarOptEnd:
            result.append(QStringLiteral("voE"));
            continue;
        default:
            break;
        }
        if (entry.kind == MacroReplacementEntry::Kind::Text) {
            QString kindName;
            switch (entry.token.kind) {
            case Kind::Identifier: kindName = QStringLiteral("id"); break;
            case Kind::IntegerLiteral:
            case Kind::FloatingLiteral: kindName = QStringLiteral("num"); break;
            case Kind::StringLiteral: kindName = QStringLiteral("str"); break;
            case Kind::CharacterLiteral: kindName = QStringLiteral("chr"); break;
            default: kindName = QStringLiteral("pun"); break;
            }
            result.append(QStringLiteral("%1%2%3:%4")
                          .arg(kindName)
                          .arg(entry.pasteBefore ? QStringLiteral("##") : QString())
                          .arg(entry.token.leadingSpace.isEmpty() ? QString() : QStringLiteral("+"))
                          .arg(entry.token.text.toString()));
        } else {
            result.append(QStringLiteral("arg%1%2%3:%4")
                          .arg(entry.stringize ? QStringLiteral("#") : QString())
                          .arg(entry.pasteBefore ? QStringLiteral("##") : QString())
                          .arg(entry.leadingSpace.isEmpty() ? QString() : QStringLiteral("+"))
                          .arg(entry.argumentIndex));
        }
    }
    return result;
}

bool evalCondition(MacroEngine &engine,
                   const QString &expr, qlonglong &value)
{
    ConditionTokenCursor cursor(engine, lexLine(expr));
    ConditionEvaluator evaluator(cursor);
    const bool ok = evaluator.evaluate(value);
    if (ok && !evaluator.atEnd())
        return false;
    return ok;
}

} // namespace

void TestMacroEngine::test_define_parameter_cells()
{
    QCOMPARE(dumpReplacementList(makeDef(QStringLiteral("M"), QStringLiteral("(...)"),
                                     QStringLiteral("f() __VA_OPT__(, )"))->replacementEntries),
             QStringList({"id:f", "pun:(", "pun:)", "voB", "pun:,", "voE"}));
    QCOMPARE(dumpReplacementList(makeDef(QStringLiteral("M"), QStringLiteral("(...)"),
                                     QStringLiteral("__VA_OPT__(call(a, b))"))->replacementEntries),
             QStringList({"voB", "id:call", "pun:(", "id:a", "pun:,",
                          "id+:b", "pun:)", "voE"}));

    PDefine spaced = makeDef(QStringLiteral("M"), QStringLiteral("(x, y)"),
                             QStringLiteral(" x  + y "));
    QVERIFY(spaced->paramNames == QStringList({"x", "y"}));
    for (const MacroReplacementEntry &e : spaced->replacementEntries) {
        if (e.kind == MacroReplacementEntry::Kind::Text) {
            QVERIFY(!e.token.text.isEmpty());
            QVERIFY(spaced->value.contains(e.token.text.toString()));
            QVERIFY(e.token.fileName.isEmpty());
        }
    }
}

void TestMacroEngine::test_compile_replacement_entries()
{
    QCOMPARE(dumpReplacementList(makeDef(QStringLiteral("M"), QStringLiteral("(x)"),
                                     QStringLiteral("x+1"))->replacementEntries),
             QStringList({"arg:0", "pun:+", "num:1"}));
    QCOMPARE(dumpReplacementList(makeDef(QStringLiteral("M"), QStringLiteral("(a,b)"),
                                     QStringLiteral("a ## b"))->replacementEntries),
             QStringList({"arg:0", "arg##:1"}));
    QCOMPARE(dumpReplacementList(makeDef(QStringLiteral("M"), QStringLiteral("(a,b,c)"),
                                     QStringLiteral("a##b ## c"))->replacementEntries),
             QStringList({"arg:0", "arg##:1", "arg##:2"}));
    QCOMPARE(dumpReplacementList(makeDef(QStringLiteral("M"), QStringLiteral("(name,a)"),
                                     QStringLiteral("int fun_##name() { return a; }"))->replacementEntries),
             QStringList({
                 "id:int", "id+:fun_", "arg##:0",
                 "pun:(", "pun:)", "pun+:{", "id+:return",
                 "arg+:1", "pun:;", "pun+:}"}));
    QCOMPARE(dumpReplacementList(makeDef(QStringLiteral("M"), QStringLiteral("(x)"),
                                     QStringLiteral("#x"))->replacementEntries),
             QStringList({"arg#:0"}));
    QCOMPARE(dumpReplacementList(makeDef(QStringLiteral("M"), QStringLiteral("(...)"),
                                     QStringLiteral("WORD #__VA_ARGS__"))->replacementEntries),
             QStringList({"id:WORD", "arg#+:0"}));
    QCOMPARE(dumpReplacementList(makeDef(QStringLiteral("M"), QString(),
                                     QStringLiteral("100% done"))->replacementEntries),
             QStringList({"num:100", "pun:%", "id+:done"}));
    QCOMPARE(dumpReplacementList(makeDef(QStringLiteral("M"),
                                     QStringLiteral("(p0,p1,p2,p3,p4,p5,p6,p7,p8,p9,p10)"),
                                     QStringLiteral("p10"))->replacementEntries),
             QStringList({"arg:10"}));
    QCOMPARE(dumpReplacementList(makeDef(QStringLiteral("M"), QStringLiteral("(a)"),
                                     QStringLiteral("##a"))->replacementEntries),
             QStringList({"arg##:0"}));
    QCOMPARE(dumpReplacementList(makeDef(QStringLiteral("M"), QStringLiteral("(...)"),
                                     QStringLiteral("f() __VA_OPT__(, )"))->replacementEntries),
             QStringList({"id:f", "pun:(", "pun:)", "voB", "pun:,", "voE"}));
    QCOMPARE(dumpReplacementList(makeDef(QStringLiteral("M"), QStringLiteral("(...)"),
                                     QStringLiteral("__VA_OPT__(call(a, b))"))->replacementEntries),
             QStringList({"voB", "id:call", "pun:(", "id:a", "pun:,",
                          "id+:b", "pun:)", "voE"}));

    PDefine spaced = makeDef(QStringLiteral("M"), QStringLiteral("(x, y)"),
                             QStringLiteral(" x  + y "));
    QVERIFY(spaced->paramNames == QStringList({"x", "y"}));
    for (const MacroReplacementEntry &e : spaced->replacementEntries) {
        if (e.kind == MacroReplacementEntry::Kind::Text) {
            QVERIFY(!e.token.text.isEmpty());
            QVERIFY(spaced->value.contains(e.token.text.toString()));
            QVERIFY(e.token.fileName.isEmpty());
        }
    }
}

void TestMacroEngine::test_object_replacement_reuse_positions_and_paint()
{
    DefineMap defs{
        {QStringLiteral("N"), makeDef(QStringLiteral("N"), QString(), QStringLiteral("a+b"))},
        {QStringLiteral("PAIR"), makeDef(QStringLiteral("PAIR"), QString(), QStringLiteral("N + N"))},
        {QStringLiteral("E"), makeDef(QStringLiteral("E"), QString(), QString())},
        {QStringLiteral("SELF"), makeDef(QStringLiteral("SELF"), QString(), QStringLiteral("SELF + 1"))},
    };
    MacroEngine engine = makeEngine(defs);

    const QVector<PreprocessedToken> twice = engine.expandTokens(lexLine(QStringLiteral("N  N")));
    expectTokens(twice, QStringLiteral("a+b  a+b"));
    QCOMPARE(twice.at(0).leadingSpace, QStringView());
    QCOMPARE(twice.at(3).leadingSpace, QStringView(QStringLiteral("  ")));
    QVERIFY(twice.at(0).position.column != twice.at(3).position.column);
    QCOMPARE(twice.at(3).position.column, 5);
    QCOMPARE(twice.at(0).fileName, QStringLiteral("/virtual/macro_input.cpp"));

    expectTokens(engine.expandTokens(lexLine(QStringLiteral("PAIR"))),
                 QStringLiteral("a+b + a+b"));
    const QVector<PreprocessedToken> emptyExpand = engine.expandTokens(lexLine(QStringLiteral("E x E")));
    QCOMPARE(texts(emptyExpand), QStringList({QStringLiteral("x")}));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("SELF"))),
                 QStringLiteral("SELF + 1"));
    QCOMPARE(defs.value(QStringLiteral("SELF"))->activeExpansionDepth, 0);
}

void TestMacroEngine::test_object_function_empty_and_word_boundaries()
{
    DefineMap defs{
        {QStringLiteral("N"), makeDef(QStringLiteral("N"), QString(), QStringLiteral("12"))},
        {QStringLiteral("OP"), makeDef(QStringLiteral("OP"), QString(), QStringLiteral("+"))},
        {QStringLiteral("E"), makeDef(QStringLiteral("E"), QString(), QString())},
        {QStringLiteral("F"), makeDef(QStringLiteral("F"), QStringLiteral("(x)"), QStringLiteral("x+1"))},
        {QStringLiteral("Z"), makeDef(QStringLiteral("Z"), QStringLiteral("()"), QStringLiteral("42"))},
    };
    MacroEngine engine = makeEngine(defs);
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("x N y"))),
                 QStringLiteral("x 12 y"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("N N"))),
                 QStringLiteral("12 12"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("1 OP 2"))),
                 QStringLiteral("1 + 2"));

    const QVector<PreprocessedToken> aEb = engine.expandTokens(lexLine(QStringLiteral("a E b")));
    QCOMPARE(texts(aEb), QStringList({"a", "b"}));
    QCOMPARE(aEb.at(1).leadingSpace, QStringLiteral("  "));
    QVERIFY(engine.expandTokens(lexLine(QStringLiteral("E"))).isEmpty());

    expectTokens(engine.expandTokens(lexLine(QStringLiteral("F(5)"))),
                 QStringLiteral("5+1"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("Z()"))),
                 QStringLiteral("42"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("Z(1)"))),
                 QStringLiteral("Z(1)"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("NxN"))),
                 QStringLiteral("NxN"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("N12"))),
                 QStringLiteral("N12"));

    defs.insert(QStringLiteral("X"), makeDef(QStringLiteral("X"), QString(), QStringLiteral("1")));
    MacroEngine redefineEngine = makeEngine(defs);
    expectTokens(redefineEngine.expandTokens(lexLine(QStringLiteral("X"))),
                 QStringLiteral("1"));
    defs.insert(QStringLiteral("X"), makeDef(QStringLiteral("X"), QString(), QStringLiteral("2")));
    expectTokens(redefineEngine.expandTokens(lexLine(QStringLiteral("X"))),
                 QStringLiteral("2"));

    DefineMap rawDefs{
        {QStringLiteral("N"), makeDef(QStringLiteral("N"), QString(), QStringLiteral("12"))},
    };
    MacroEngine rawEngine = makeEngine(rawDefs);
    const QVector<PreprocessedToken> rawOut = rawEngine.expandTokens(
                lexLine(QStringLiteral("auto s = R\"(N)\"; N")));
    expectTokens(rawOut, QStringLiteral("auto s = R\"(N)\"; 12"));
    QCOMPARE(rawOut.at(3).text, QStringLiteral("R\"(N)\""));
    QCOMPARE(rawOut.last().leadingSpace, QStringLiteral(" "));
}

void TestMacroEngine::test_rescan_and_no_expand()
{
    DefineMap defs{
        {QStringLiteral("A"), makeDef(QStringLiteral("A"), QString(), QStringLiteral("B"))},
        {QStringLiteral("B"), makeDef(QStringLiteral("B"), QStringLiteral("(x)"), QStringLiteral("x+1"))},
        {QStringLiteral("F"), makeDef(QStringLiteral("F"), QStringLiteral("(x)"), QStringLiteral("G(x)"))},
        {QStringLiteral("G"), makeDef(QStringLiteral("G"), QStringLiteral("(x)"), QStringLiteral("F(x)"))},
        {QStringLiteral("N"), makeDef(QStringLiteral("N"), QString(), QStringLiteral("TEST"))},
        {QStringLiteral("TEST"), makeDef(QStringLiteral("TEST"), QString(), QStringLiteral("N"))},
        {QStringLiteral("EMPTY"), makeDef(QStringLiteral("EMPTY"), QString(), QString())},
        {QStringLiteral("SCAN"), makeDef(QStringLiteral("SCAN"), QStringLiteral("(x)"), QStringLiteral("x"))},
        {QStringLiteral("EXAMPLE_"), makeDef(QStringLiteral("EXAMPLE_"), QStringLiteral("()"), QStringLiteral("EXAMPLE"))},
        {QStringLiteral("EXAMPLE"), makeDef(QStringLiteral("EXAMPLE"), QStringLiteral("(n)"), QStringLiteral("EXAMPLE_ EMPTY()(n-1) (n)"))},
    };
    MacroEngine engine = makeEngine(defs);
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("A(5)"))),
                 QStringLiteral("5+1"));

    const QVector<PreprocessedToken> mutual = engine.expandTokens(lexLine(QStringLiteral("F(1)")));
    expectTokens(mutual, QStringLiteral("F(1)"));
    QVERIFY(mutual.first().noExpand);

    expectTokens(engine.expandTokens(lexLine(QStringLiteral("ttt TEST TEST"))),
                 QStringLiteral("ttt TEST TEST"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("ttt N N"))),
                 QStringLiteral("ttt N N"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("EXAMPLE(5)"))),
                 QStringLiteral("EXAMPLE_ ()(5-1) (5)"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("SCAN(EXAMPLE(5))"))),
                 QStringLiteral("EXAMPLE_ ()(5-1-1) (5-1) (5)"));

    DefineMap fDefs{{QStringLiteral("F"),
                     makeDef(QStringLiteral("F"), QStringLiteral("(x)"), QStringLiteral("x+1"))}};
    MacroEngine fEngine = makeEngine(fDefs);
    expectTokens(fEngine.expandTokens(lexLine(QStringLiteral("F + 1"))),
                 QStringLiteral("F + 1"));
    expectTokens(fEngine.expandTokens(lexLine(QStringLiteral("F + F(1)"))),
                 QStringLiteral("F + 1+1"));
    expectTokens(fEngine.expandTokens(lexLine(QStringLiteral("F(1)"))),
                 QStringLiteral("1+1"));

    // Blue-painted token from pre-expanded argument survives into outer rescan.
    DefineMap paintDefs{
        {QStringLiteral("f"), makeDef(QStringLiteral("f"), QStringLiteral("(x)"), QStringLiteral("x f"))},
        {QStringLiteral("g"), makeDef(QStringLiteral("g"), QStringLiteral("(x)"), QStringLiteral("x (2)"))},
    };
    MacroEngine paintEngine = makeEngine(paintDefs);
    const QVector<PreprocessedToken> painted = paintEngine.expandTokens(
                lexLine(QStringLiteral("g(f(1))")));
    expectTokens(painted, QStringLiteral("1 f (2)"));
    QCOMPARE(painted.at(1).text, QStringLiteral("f"));
    QVERIFY(painted.at(1).noExpand);
}

void TestMacroEngine::test_multiline_invocation()
{
    DefineMap defs{{QStringLiteral("F"),
                    makeDef(QStringLiteral("F"), QStringLiteral("(x)"), QStringLiteral("x+1"))}};
    MacroEngine engine = makeEngine(defs);
    const QVector<PreprocessedToken> all = lexLines({QStringLiteral("int a = F("),
                                                    QStringLiteral("2);"),
                                                    QStringLiteral("int b;")});
    QVector<PreprocessedToken> callInput;
    for (const PreprocessedToken &t : all) {
        if (t.position.line >= 2)
            break;
        callInput.append(t);
    }
    const QVector<PreprocessedToken> out = engine.expandTokens(callInput);
    expectTokens(out, QStringLiteral("int a = 2+1;"));
    int prevLine = 0;
    for (const PreprocessedToken &t : out) {
        QVERIFY(t.position.line >= prevLine && t.position.line <= 2);
        prevLine = t.position.line;
    }
}

void TestMacroEngine::test_stringize_whitespace_collapse()
{
    DefineMap defs{{QStringLiteral("S"),
                    makeDef(QStringLiteral("S"), QStringLiteral("(x)"), QStringLiteral("#x"))}};
    MacroEngine engine = makeEngine(defs);
    const struct { const char *in; const char *out; } cases[] = {
        {"S(abc)", "\"abc\""},
        {"S(a  b)", "\"a b\""},
        {"S(a/*c*/b)", "\"a b\""},
        {"S(a /*c*/ b)", "\"a b\""},
        {"S(  abc  )", "\"abc\""},
        {"S(a\tb)", "\"a b\""},
        {"S(  a   +   b  )", "\"a + b\""},
    };
    for (const auto &c : cases) {
        const QVector<PreprocessedToken> out = engine.expandTokens(lexLine(QLatin1String(c.in)));
        QCOMPARE(out.size(), 1);
        QCOMPARE(out.first().kind, Kind::StringLiteral);
        QCOMPARE(out.first().text, QLatin1String(c.out));
    }
}

void TestMacroEngine::test_stringize_escaping()
{
    DefineMap defs{{QStringLiteral("S"),
                    makeDef(QStringLiteral("S"), QStringLiteral("(x)"), QStringLiteral("#x"))}};
    MacroEngine engine = makeEngine(defs);
    QVector<PreprocessedToken> out = engine.expandTokens(lexLine(QStringLiteral("S(a\\b)")));
    QCOMPARE(out.size(), 1);
    QCOMPARE(out.first().text, QStringLiteral("\"a\\\\b\""));

    out = engine.expandTokens(lexLine(QStringLiteral("S(\"q\")")));
    QCOMPARE(out.size(), 1);
    QCOMPARE(out.first().text, QStringLiteral("\"\\\"q\\\"\""));

    out = engine.expandTokens(lexLine(QStringLiteral("S(a\"b)")));
    expectTokens(out, QStringLiteral("S(a\"b)"));
}

void TestMacroEngine::test_paste_and_rescan()
{
    DefineMap defs{
        {QStringLiteral("P"), makeDef(QStringLiteral("P"), QStringLiteral("(a,b)"), QStringLiteral("a##b"))},
        {QStringLiteral("F"), makeDef(QStringLiteral("F"), QStringLiteral("(name,a)"), QStringLiteral("int fun_##name() { return a; }"))},
        {QStringLiteral("A"), makeDef(QStringLiteral("A"), QString(), QStringLiteral("X"))},
        {QStringLiteral("C"), makeDef(QStringLiteral("C"), QStringLiteral("(a,b,c)"), QStringLiteral("a##b##c"))},
        {QStringLiteral("CAT"), makeDef(QStringLiteral("CAT"), QStringLiteral("(a,b)"), QStringLiteral("CAT_IMPL(a,b)"))},
        {QStringLiteral("CAT_IMPL"), makeDef(QStringLiteral("CAT_IMPL"), QStringLiteral("(a,b)"), QStringLiteral("a##b"))},
    };
    MacroEngine engine = makeEngine(defs);
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("P(x,y)"))),
                 QStringLiteral("xy"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("F(abcd, 12)"))),
                 QStringLiteral("int fun_abcd() { return 12; }"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("P(A,y)"))),
                 QStringLiteral("Ay"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("P(x,A)"))),
                 QStringLiteral("xA"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("C(A,b,A)"))),
                 QStringLiteral("AbA"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("CAT(A,y)"))),
                 QStringLiteral("Xy"));

    DefineMap rescanDefs{
        {QStringLiteral("A"), makeDef(QStringLiteral("A"), QString(), QStringLiteral("X"))},
        {QStringLiteral("Ay"), makeDef(QStringLiteral("Ay"), QString(), QStringLiteral("joined"))},
        {QStringLiteral("P"), makeDef(QStringLiteral("P"), QStringLiteral("(a,b)"), QStringLiteral("a##b"))},
    };
    MacroEngine rescanEngine = makeEngine(rescanDefs);
    expectTokens(rescanEngine.expandTokens(lexLine(QStringLiteral("P(A,y)"))),
                 QStringLiteral("joined"));
}

void TestMacroEngine::test_paste_edges_chain_and_invalid()
{
    DefineMap defs{
        {QStringLiteral("L"), makeDef(QStringLiteral("L"), QStringLiteral("(a)"), QStringLiteral("##a"))},
        {QStringLiteral("R"), makeDef(QStringLiteral("R"), QStringLiteral("(a)"), QStringLiteral("a##"))},
        {QStringLiteral("C"), makeDef(QStringLiteral("C"), QStringLiteral("(a,b,c)"), QStringLiteral("a##b##c"))},
        {QStringLiteral("MOD"), makeDef(QStringLiteral("MOD"), QString(), QStringLiteral("7%3"))},
        {QStringLiteral("P"), makeDef(QStringLiteral("P"), QStringLiteral("(a,b)"), QStringLiteral("a##b"))},
    };
    MacroEngine engine = makeEngine(defs);
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("L(x)"))), QStringLiteral("x"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("R(x)"))), QStringLiteral("x"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("C(x,y,z)"))), QStringLiteral("xyz"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("MOD"))), QStringLiteral("7%3"));

    const QVector<PreprocessedToken> invalid = engine.expandTokens(lexLine(QStringLiteral("P(+,*)")));
    QCOMPARE(invalid.size(), 1);
    QCOMPARE(invalid.first().kind, Kind::Operator);
    QCOMPARE(invalid.first().text, QStringLiteral("+*"));
}

void TestMacroEngine::test_varargs_gnu_and_va_opt()
{
    DefineMap defs{
        {QStringLiteral("M"), makeDef(QStringLiteral("M"), QStringLiteral("(...)"), QStringLiteral("f(__VA_ARGS__)"))},
        {QStringLiteral("L"), makeDef(QStringLiteral("L"), QStringLiteral("(fmt, ...)"), QStringLiteral("printf(fmt, __VA_ARGS__)"))},
        {QStringLiteral("LOG"), makeDef(QStringLiteral("LOG"), QStringLiteral("(fmt, ...)"), QStringLiteral("printf(fmt, ##__VA_ARGS__)"))},
        {QStringLiteral("MO"), makeDef(QStringLiteral("MO"), QStringLiteral("(fmt, ...)"), QStringLiteral("printf(fmt __VA_OPT__(, __VA_ARGS__))"))},
        {QStringLiteral("V"), makeDef(QStringLiteral("V"), QStringLiteral("(...)"), QStringLiteral("__VA_ARGS__"))},
        {QStringLiteral("OUTER"), makeDef(QStringLiteral("OUTER"), QStringLiteral("(...)"), QStringLiteral("f(__VA_OPT__(g(__VA_ARGS__)) __VA_ARGS__)"))},
    };
    MacroEngine engine = makeEngine(defs);
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("M(1,2,3)"))),
                 QStringLiteral("f(1,2,3)"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("L(\"%d\", 1)"))),
                 QStringLiteral("printf(\"%d\", 1)"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("LOG(\"x\")"))),
                 QStringLiteral("printf(\"x\")"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("LOG(\"x\", 1, 2)"))),
                 QStringLiteral("printf(\"x\", 1, 2)"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("MO(\"x\")"))),
                 QStringLiteral("printf(\"x\")"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("MO(\"x\", 7)"))),
                 QStringLiteral("printf(\"x\", 7)"));
    QVERIFY(engine.expandTokens(lexLine(QStringLiteral("V()"))).isEmpty());
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("V(1,2)"))),
                 QStringLiteral("1,2"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("OUTER()"))),
                 QStringLiteral("f()"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("OUTER(1,2)"))),
                 QStringLiteral("f(g(1,2)1,2)"));
}

void TestMacroEngine::test_argument_collection_and_mismatch()
{
    DefineMap defs{
        {QStringLiteral("F"), makeDef(QStringLiteral("F"), QStringLiteral("(a,b)"), QStringLiteral("a+b"))},
        {QStringLiteral("SECOND"), makeDef(QStringLiteral("SECOND"), QStringLiteral("(a,b)"), QStringLiteral("b"))},
        {QStringLiteral("Z"), makeDef(QStringLiteral("Z"), QStringLiteral("()"), QStringLiteral("42"))},
        {QStringLiteral("S"), makeDef(QStringLiteral("S"), QStringLiteral("(x)"), QStringLiteral("#x"))},
        {QStringLiteral("ID"), makeDef(QStringLiteral("ID"), QStringLiteral("(x)"), QStringLiteral("x"))},
    };
    MacroEngine engine = makeEngine(defs);
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("F((1,2),3)"))),
                 QStringLiteral("(1,2)+3"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("SECOND({1,2})"))),
                 QStringLiteral("2}"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("SECOND([1,2])"))),
                 QStringLiteral("2]"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("SECOND((1,2),3)"))),
                 QStringLiteral("3"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("F(std::pair<int,int>, 3)"))),
                 QStringLiteral("F(std::pair<int,int>, 3)"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("F(1)"))),
                 QStringLiteral("F(1)"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("F(1,2,3)"))),
                 QStringLiteral("F(1,2,3)"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("Z(1)"))),
                 QStringLiteral("Z(1)"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("F("))),
                 QStringLiteral("F("));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("F(,)"))),
                 QStringLiteral("+"));
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("F"))),
                 QStringLiteral("F"));

    const QVector<PreprocessedToken> multiS = engine.expandTokens(
                lexLines({QStringLiteral("S(a"), QStringLiteral("b)")}));
    QCOMPARE(multiS.size(), 1);
    QCOMPARE(multiS.first().kind, Kind::StringLiteral);
    QCOMPARE(multiS.first().text, QStringLiteral("\"a b\""));

    const QVector<PreprocessedToken> multiRaw = engine.expandTokens(
                lexLines({QStringLiteral("ID(R\"(multi"), QStringLiteral("line)\")")}));
    QCOMPARE(multiRaw.size(), 1);
    QCOMPARE(multiRaw.first().kind, Kind::StringLiteral);
    QCOMPARE(multiRaw.first().text, QStringLiteral("R\"(multi line)\""));

    const QVector<PreprocessedToken> multiRawBlank = engine.expandTokens(
                lexLines({QStringLiteral("ID(R\"(a"), QString(), QStringLiteral("b)\")")}));
    QCOMPARE(multiRawBlank.size(), 1);
    QCOMPARE(multiRawBlank.first().text, QStringLiteral("R\"(a b)\""));

    const QVector<PreprocessedToken> outsideRaw = lexLines({QStringLiteral("R\"(multi"), QStringLiteral("line)\"")});
    QCOMPARE(outsideRaw.size(), 1);
    QCOMPARE(outsideRaw.first().text, QStringLiteral("R\"(multi\nline)\""));
    const QVector<PreprocessedToken> outsideExpanded = engine.expandTokens(outsideRaw);
    QCOMPARE(outsideExpanded.first().text, QStringLiteral("R\"(multi\nline)\""));
}

void TestMacroEngine::test_argument_preexpansion_counts()
{
    DefineMap defs{
        {QStringLiteral("F"), makeDef(QStringLiteral("F"), QStringLiteral("(x)"), QStringLiteral("x+x"))},
        {QStringLiteral("E"), makeDef(QStringLiteral("E"), QStringLiteral("(x)"), QStringLiteral("x+x"))},
        {QStringLiteral("G"), makeDef(QStringLiteral("G"), QStringLiteral("(x)"), QStringLiteral("x*2"))},
        {QStringLiteral("M"), makeDef(QStringLiteral("M"), QStringLiteral("(...)"), QStringLiteral("f(__VA_ARGS__, __VA_ARGS__)"))},
        {QStringLiteral("S"), makeDef(QStringLiteral("S"), QStringLiteral("(x)"), QStringLiteral("#x + x"))},
        {QStringLiteral("P"), makeDef(QStringLiteral("P"), QStringLiteral("(a,b)"), QStringLiteral("a##b"))},
        {QStringLiteral("A"), makeDef(QStringLiteral("A"), QString(), QStringLiteral("X"))},
        {QStringLiteral("CAT"), makeDef(QStringLiteral("CAT"), QStringLiteral("(a,b)"), QStringLiteral("CAT_IMPL(a,b)"))},
        {QStringLiteral("CAT_IMPL"), makeDef(QStringLiteral("CAT_IMPL"), QStringLiteral("(a,b)"), QStringLiteral("a##b"))},
    };
    MacroEngine engine = makeEngine(defs);

    MacroEngine::resetCountersForTest();
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("F(G(2))"))),
                 QStringLiteral("2*2+2*2"));
    QCOMPARE(MacroEngine::argumentPreExpansionCountForTest(), 2);

    MacroEngine::resetCountersForTest();
    expectTokens(engine.expandConditionTokens(lexLine(QStringLiteral("F(G(2))"))),
                 QStringLiteral("2*2+2*2"));
    QCOMPARE(MacroEngine::argumentPreExpansionCountForTest(), 2);

    MacroEngine::resetCountersForTest();
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("E()"))), QStringLiteral("+"));
    QCOMPARE(MacroEngine::argumentPreExpansionCountForTest(), 1);

    MacroEngine::resetCountersForTest();
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("M(G(1),2)"))),
                 QStringLiteral("f(1*2,2, 1*2,2)"));
    QCOMPARE(MacroEngine::argumentPreExpansionCountForTest(), 2);

    MacroEngine::resetCountersForTest();
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("S(G(2))"))),
                 QStringLiteral("\"G(2)\" + 2*2"));
    QCOMPARE(MacroEngine::argumentPreExpansionCountForTest(), 2);

    MacroEngine::resetCountersForTest();
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("P(A,y)"))), QStringLiteral("Ay"));
    QCOMPARE(MacroEngine::argumentPreExpansionCountForTest(), 0);

    MacroEngine::resetCountersForTest();
    expectTokens(engine.expandTokens(lexLine(QStringLiteral("CAT(A,y)"))), QStringLiteral("Xy"));
    QCOMPARE(MacroEngine::argumentPreExpansionCountForTest(), 2);
}

void TestMacroEngine::test_lookup_counts_and_define_lifetime()
{
    DefineMap defs{{QStringLiteral("N"), makeDef(QStringLiteral("N"), QString(), QStringLiteral("12"))}};
    MacroEngine engine = makeEngine(defs);

    MacroEngine::resetCountersForTest();
    const QVector<PreprocessedToken> out = engine.expandTokens(
                lexLine(QStringLiteral("int before = 1; N int after;")));
    expectTokens(out, QStringLiteral("int before = 1; 12 int after;"));
    QCOMPARE(MacroEngine::macroLookupCountForTest(), 5);
    QCOMPARE(MacroEngine::macroExpansionCountForTest(), 1);
    QCOMPARE(MacroEngine::macroLookupKeyStringAllocationsForTest(), 0);

    MacroEngine::resetCountersForTest();
    const QVector<PreprocessedToken> plain = engine.expandTokens(
                lexLine(QStringLiteral("int before = 1;")));
    expectTokens(plain, QStringLiteral("int before = 1;"));
    QCOMPARE(MacroEngine::macroExpansionCountForTest(), 0);

    PDefine persisted = makeDef(QStringLiteral("P"), QString(), QStringLiteral("1 + 2"));
    DefineMap lifeDefs{{QStringLiteral("P"), persisted}};
    MacroEngine lifeEngine = makeEngine(lifeDefs);
    expectTokens(lifeEngine.expandTokens(lexLine(QStringLiteral("P"))),
                 QStringLiteral("1 + 2"));
    for (const MacroReplacementEntry &e : persisted->replacementEntries) {
        if (e.kind == MacroReplacementEntry::Kind::Text) {
            QVERIFY(!e.token.text.isEmpty());
            QVERIFY(persisted->value.contains(e.token.text.toString()));
        }
    }

    CppPreprocessor preprocessor;
    preprocessor.addHardDefineByLine(QStringLiteral("#define HARD(x) x*3"));
    const PDefine hard = preprocessor.hardDefines().value(QStringLiteral("HARD"));
    QVERIFY(hard != nullptr);
    QVERIFY(!hard->replacementEntries.isEmpty());
}

void TestMacroEngine::test_precomputed_hash_index_lookup()
{
    QStringViewHashMap<PDefine> index(1024);
    PDefine obj = makeDef(QStringLiteral("BASE"), QString(), QStringLiteral("7"));
    PDefine fn = makeDef(QStringLiteral("TWICE"), QStringLiteral("(x)"), QStringLiteral("(x) + (x)"));
    index.insert(obj->name, obj);
    index.insert(fn->name, fn);

    QVector<PreprocessedToken> input = lexLine(QStringLiteral("BASE TWICE(BASE) missing"));
    for (const PreprocessedToken &t : input) {
        if (t.kind == CppTokenizer::TokenKind::Identifier)
            QCOMPARE(t.identifierHash, hashIdentifierText(t.text));
    }

    bool callbackUsed = false;
    MacroEngine engine(testPool(), [&callbackUsed](QStringView) -> PDefine {
        callbackUsed = true;
        return PDefine();
    }, &index);
    const QVector<PreprocessedToken> out = engine.expandTokens(input);
    QCOMPARE(texts(out), QStringList({
        QStringLiteral("7"), QStringLiteral("("), QStringLiteral("7"), QStringLiteral(")"),
        QStringLiteral("+"), QStringLiteral("("), QStringLiteral("7"), QStringLiteral(")"),
        QStringLiteral("missing")
    }));
    QVERIFY(!callbackUsed);
}

void TestMacroEngine::test_condition_token_stream()
{
    DefineMap defs{
        {QStringLiteral("X"), makeDef(QStringLiteral("X"), QString(), QStringLiteral("1"))},
        {QStringLiteral("MIN"), makeDef(QStringLiteral("MIN"), QStringLiteral("(a,b)"), QStringLiteral("((a)<(b)?(a):(b))"))},
    };
    MacroEngine engine = makeEngine(defs);
    engine.setCompilerType(CppCompilerType::GCC);

    const struct { const char *in; const char *out; } cases[] = {
        {"defined(X)", "1"},
        {"defined(Y)", "0"},
        {"defined X", "1"},
        {"defined Y", "0"},
        {"UNDEFINED", "0"},
        {"UNDEFINED == 0", "0 == 0"},
        {"true", "1"},
        {"1 and 1", "1 && 1"},
        {"1 not_eq 0", "1 != 0"},
        {"compl 0", "~ 0"},
        {"1 and_eq 3", "1 &= 3"},
        {"1 bitand 3", "1 & 3"},
        {"1 bitor 2", "1 | 2"},
        {"1 or 0", "1 || 0"},
        {"1 or_eq 2", "1 |= 2"},
        {"1 xor 3", "1 ^ 3"},
        {"1 xor_eq 3", "1 ^= 3"},
    };
    for (const auto &c : cases)
        expectTokens(engine.expandConditionTokens(lexLine(QLatin1String(c.in))),
                     QString::fromLatin1(c.out));

    DefineMap paintCondDefs{
        {QStringLiteral("N"), makeDef(QStringLiteral("N"), QString(), QStringLiteral("N"))},
        {QStringLiteral("f"), makeDef(QStringLiteral("f"), QStringLiteral("(x)"), QStringLiteral("f"))},
        {QStringLiteral("g"), makeDef(QStringLiteral("g"), QStringLiteral("(x)"), QStringLiteral("x"))},
    };
    MacroEngine paintCondEngine = makeEngine(paintCondDefs);
    expectTokens(paintCondEngine.expandConditionTokens(lexLine(QStringLiteral("!N"))),
                 QStringLiteral("! 0"));
    expectTokens(paintCondEngine.expandConditionTokens(lexLine(QStringLiteral("!g(f(1))"))),
                 QStringLiteral("! 0"));
    qlonglong paintValue = -1;
    QVERIFY(evalCondition(paintCondEngine, QStringLiteral("!N"), paintValue) && paintValue == 1);
    paintValue = -1;
    QVERIFY(evalCondition(paintCondEngine, QStringLiteral("!g(f(1))"), paintValue) && paintValue == 1);

    const QVector<PreprocessedToken> minTokens = engine.expandConditionTokens(
                lexLine(QStringLiteral("MIN(1,2)")));
    QCOMPARE(minTokens.size(), 17);
    expectTokens(engine.expandConditionTokens(lexLine(QStringLiteral("X && MIN(1,2)"))),
                 QStringLiteral("1 && ((1)<(2)?(1):(2))"));

    qlonglong value = 0;
    QVERIFY(evalCondition(engine, QStringLiteral("X && MIN(1,2)"), value) && value != 0);
}

void TestMacroEngine::test_condition_short_circuit_and_characters()
{
    MacroEngine engine = makeEngine({});
    qlonglong value = -1;

    QVERIFY(evalCondition(engine, QStringLiteral("0 && (1/0)"), value) && value == 0);
    ConditionTokenCursor c1(engine, lexLine(QStringLiteral("0 && (1/0)")));
    ConditionEvaluator e1(c1);
    QVERIFY(e1.evaluate(value) && value == 0);
    QVERIFY(e1.atEnd());
    QVERIFY(c1.atEnd());

    ConditionTokenCursor c2(engine, lexLine(QStringLiteral("1 || (1/0)")));
    ConditionEvaluator e2(c2);
    QVERIFY(e2.evaluate(value) && value == 1);
    QVERIFY(c2.atEnd());

    ConditionTokenCursor c3(engine, lexLine(QStringLiteral("1 ? 1 : (1/0)")));
    ConditionEvaluator e3(c3);
    QVERIFY(e3.evaluate(value) && value == 1);
    QVERIFY(c3.atEnd());

    QVERIFY(evalCondition(engine, QStringLiteral("'\\n' == 10"), value) && value == 1);
    QVERIFY(evalCondition(engine, QStringLiteral("'ab' == 24930"), value) && value == 1);
    QVERIFY(evalCondition(engine, QStringLiteral("1/0 == 0"), value) && value == 1);
    QVERIFY(evalCondition(engine, QStringLiteral("10 % 0 == 0"), value) && value == 1);
    QVERIFY(evalCondition(engine, QStringLiteral("7 / 2 == 3"), value) && value == 1);
    QVERIFY(!evalCondition(engine, QStringLiteral("1.5"), value));
}

void TestMacroEngine::test_condition_builtins()
{
    const CppCompilerType gcc = CppCompilerType::GCC;
    const CppCompilerType clang = CppCompilerType::Clang;

    QVERIFY(ConditionEvaluator::isConditionOperatorSupported(gcc, QStringLiteral("__has_builtin")));
    QVERIFY(ConditionEvaluator::isConditionOperatorSupported(gcc, QStringLiteral("__has_include")));
    QVERIFY(ConditionEvaluator::isConditionOperatorSupported(gcc, QStringLiteral("__has_include_next")));
    QVERIFY(!ConditionEvaluator::isConditionOperatorSupported(gcc, QStringLiteral("__has_feature")));
    QVERIFY(!ConditionEvaluator::isConditionOperatorSupported(gcc, QStringLiteral("__building_module")));
    QVERIFY(ConditionEvaluator::isConditionOperatorSupported(clang, QStringLiteral("__has_feature")));
    QVERIFY(ConditionEvaluator::isConditionOperatorSupported(clang, QStringLiteral("__building_module")));

    const QStringList gccBuiltins{
        QStringLiteral("__is_aggregate"), QStringLiteral("__has_unique_object_representations"),
        QStringLiteral("__builtin_launder")
    };
    const QStringList gccTypeBuiltins{
        QStringLiteral("__add_lvalue_reference"), QStringLiteral("__add_rvalue_reference"),
        QStringLiteral("__add_pointer"), QStringLiteral("__remove_extent"),
        QStringLiteral("__remove_reference"), QStringLiteral("__remove_cv"),
        QStringLiteral("__remove_cvref"), QStringLiteral("__remove_pointer"),
        QStringLiteral("__remove_all_extents")
    };
    for (const QString &name : gccTypeBuiltins) {
        QVERIFY(ConditionEvaluator::isBuiltinSupportedInHasBuiltin(gcc, name));
    }
    const QStringList clangExtra{
        QStringLiteral("__is_array"), QStringLiteral("__is_trivially_destructible"),
        QStringLiteral("__is_trivially_constructible"), QStringLiteral("__is_trivially_assignable"),
        QStringLiteral("__is_trivially_copyable"),
        QStringLiteral("__remove_reference_t"), QStringLiteral("__remove_cv_t")
    };
    for (const QString &name : gccBuiltins) {
        QVERIFY(ConditionEvaluator::isBuiltinSupportedInHasBuiltin(gcc, name));
        QVERIFY(ConditionEvaluator::isBuiltinSupportedInHasBuiltin(clang, name));
    }
    for (const QString &name : clangExtra) {
        QVERIFY(!ConditionEvaluator::isBuiltinSupportedInHasBuiltin(gcc, name));
        QVERIFY(ConditionEvaluator::isBuiltinSupportedInHasBuiltin(clang, name));
    }
    for (const QString &name : {QStringLiteral("__is_pointer"), QStringLiteral("__is_reference"),
                                QStringLiteral("__is_const"), QStringLiteral("__is_volatile"),
                                QStringLiteral("__is_function"), QStringLiteral("__is_object"),
                                QStringLiteral("__is_convertible"), QStringLiteral("__decay"),
                                QStringLiteral("__array_rank"),
                                QStringLiteral("__is_member_pointer"),
                                QStringLiteral("__is_member_object_pointer"),
                                QStringLiteral("__is_member_function_pointer")}) {
        QVERIFY(ConditionEvaluator::isBuiltinSupportedInHasBuiltin(gcc, name));
    }
    for (const QString &name : {QStringLiteral("__type_pack_element")}) {
        QVERIFY(!ConditionEvaluator::isBuiltinSupportedInHasBuiltin(gcc, name));
    }
    QVERIFY(!ConditionEvaluator::isBuiltinSupportedInHasBuiltin(clang, QStringLiteral("__has_cpp_attribute")));
    MacroEngine engine = makeEngine({});
    engine.setCompilerType(gcc);
    expectTokens(engine.expandConditionTokens(lexLine(QStringLiteral("__has_builtin(__is_aggregate)"))),
                 QStringLiteral("1"));
    expectTokens(engine.expandConditionTokens(lexLine(QStringLiteral("__has_builtin(__is_array)"))),
                 QStringLiteral("0"));

    engine.setCompilerType(clang);
    expectTokens(engine.expandConditionTokens(lexLine(QStringLiteral("__has_builtin(__is_array)"))),
                 QStringLiteral("1"));
    qlonglong value = -1;
    QVERIFY(evalCondition(engine, QStringLiteral("__has_feature(cxx_rvalue_references)"), value) && value == 0);
    QVERIFY(evalCondition(engine, QStringLiteral("__building_module(Foo)"), value) && value == 0);
}

void TestMacroEngine::test_macro_expansion_keyword_field_invariant()
{
    DefineMap defs;
    PDefine kw = std::make_shared<Define>();
    kw->name = QStringLiteral("KW");
    kw->value = QStringLiteral("static");
    MacroEngine::compileReplacementList(kw);
    defs.insert(kw->name, kw);

    PDefine cat = std::make_shared<Define>();
    cat->name = QStringLiteral("CAT");
    cat->args = QStringLiteral("(a,b)");
    cat->value = QStringLiteral("a##b");
    MacroEngine::compileReplacementList(cat);
    defs.insert(cat->name, cat);

    MacroEngine engine = makeEngine(defs);
    const QVector<PreprocessedToken> input = lexLine(QStringLiteral("KW x; CAT(sta,tic) y; and b;"));
    const QVector<PreprocessedToken> out = engine.expandTokens(input);
    int staticKeywords = 0;
    for (const PreprocessedToken &t : out) {
        if (t.kind == Kind::Identifier) {
            QCOMPARE(t.keyword, lookupCppKeyword(hashIdentifierText(t.text), t.text));
            if (t.keyword == CppKeyword::Static)
                ++staticKeywords;
        } else {
            QCOMPARE(t.keyword, CppKeyword::None);
        }
    }
    QCOMPARE(staticKeywords, 2); // one from macro body copy, one from ## paste

    const QVector<PreprocessedToken> condOut = engine.expandConditionTokens(
            lexLine(QStringLiteral("static and unknown_kw")));
    QVERIFY(!condOut.isEmpty());
    for (const PreprocessedToken &t : condOut) {
        if (t.kind == Kind::Identifier)
            QCOMPARE(t.keyword, lookupCppKeyword(hashIdentifierText(t.text), t.text));
        else
            QCOMPARE(t.keyword, CppKeyword::None);
    }
}
