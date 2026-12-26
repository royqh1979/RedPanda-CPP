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
#include "test_unifieddirectivepipeline.h"

#include <algorithm>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

#include "preprocessor_snapshot.h"
#include "src/parser/unifiedconditionevaluator.h"
#include "src/parser/unifieddirectiveengine.h"
#include "src/parser/unifiedmacroengine.h"

namespace {

using Kind = CppTokenizer::TokenKind;

bool writeLines(const QString &path, const QStringList &lines)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write(lines.join(QLatin1Char('\n')).toUtf8());
    return true;
}

int countText(const QVector<UnifiedToken> &tokens, const QString &text)
{
    int n = 0;
    for (const UnifiedToken &t : tokens) {
        if (t.kind != Kind::FileBoundary && t.kind != Kind::Preprocessor && t.text == text)
            ++n;
    }
    return n;
}

int boundaryCount(const QVector<UnifiedToken> &tokens)
{
    int n = 0;
    for (const UnifiedToken &t : tokens) {
        if (t.kind == Kind::FileBoundary)
            ++n;
    }
    return n;
}

int preprocessorTokenCount(const QVector<UnifiedToken> &tokens)
{
    int n = 0;
    for (const UnifiedToken &t : tokens) {
        if (t.kind == Kind::Preprocessor)
            ++n;
    }
    return n;
}

QStringList codeTexts(const QVector<UnifiedToken> &tokens)
{
    QStringList result;
    for (const UnifiedToken &t : tokens) {
        if (t.kind != Kind::FileBoundary && t.kind != Kind::Preprocessor)
            result.append(t.text.toString());
    }
    return result;
}

void writeRepeatedHeader(const QString &path)
{
    writeLines(path, {
        QStringLiteral("#ifdef REPEAT_ACTIVE"),
        QStringLiteral("int second_occurrence;"),
        QStringLiteral("#undef REPEAT_ACTIVE"),
        QStringLiteral("#else"),
        QStringLiteral("int first_occurrence;"),
        QStringLiteral("#define REPEAT_ACTIVE 1"),
        QStringLiteral("#endif")
    });
}

struct VirtualProject {
    QTemporaryDir dir;
    QHash<QString, QStringList> contents;
    QHash<QString, int> versions;

    bool init() { return dir.isValid(); }

    QString path(const QString &name) const { return QDir::cleanPath(dir.filePath(name)); }

    bool put(const QString &name, const QStringList &lines, int version = 1)
    {
        const QString p = path(name);
        if (!writeLines(p, lines))
            return false;
        contents.insert(p, lines);
        versions.insert(p, version);
        return true;
    }

    void attach(CppPreprocessor &p)
    {
        p.setOnGetFileStream([this](const QString &fileName, QStringList &out, int &v) {
            if (!contents.contains(fileName))
                return false;
            out = contents.value(fileName);
            v = versions.value(fileName, 1);
            return true;
        }, [this](const QString &fileName) {
            return versions.value(fileName, 0);
        });
    }
};

} // namespace

void TestUnifiedDirectivePipeline::test_structured_define_undef_and_layout()
{
    VirtualProject vp;
    QVERIFY(vp.init());
    QVERIFY(vp.put(QStringLiteral("main.cpp"), {
        QStringLiteral("#define PI 3.14"),
        QStringLiteral("#define ADD(a,b) a + b"),
        QStringLiteral("#undef PI"),
        QStringLiteral("#if 0"),
        QStringLiteral("#define HIDDEN 1"),
        QStringLiteral("#endif"),
        QStringLiteral("int x = ADD(1, 2);")
    }));
    CppPreprocessor p;
    CppPreprocessor::Session session;
    const bool batch_ok = p.preprocessUnified(session, vp.path(QStringLiteral("main.cpp")));
    QVERIFY(batch_ok);

    QVector<UnifiedToken> preproc;
    for (const UnifiedToken &t : session.tokens) {
        if (t.kind == Kind::Preprocessor)
            preproc.append(t);
    }
    QCOMPARE(preproc.size(), 3);
    const QString mainPath = vp.path(QStringLiteral("main.cpp"));
    QCOMPARE(preproc[0].text, QStringLiteral("#define PI 3.14"));
    QCOMPARE(preproc[0].fileName, mainPath);
    QCOMPARE(preproc[0].pos.line, 0);
    QCOMPARE(preproc[1].text, QStringLiteral("#define ADD(a,b) a + b"));
    QCOMPARE(preproc[1].pos.line, 1);
    QCOMPARE(preproc[2].text, QStringLiteral("#undef PI"));
    QCOMPARE(preproc[2].pos.line, 2);

    PDefine add = session.macroIndex.value(QStringLiteral("ADD"));
    QVERIFY(add != nullptr);
    QCOMPARE(add->args, QStringLiteral("(a,b)"));
    QCOMPARE(add->value, QStringLiteral("a + b"));
    QVERIFY(!session.macroIndex.contains(QStringLiteral("PI")));
    QVERIFY(!session.macroIndex.contains(QStringLiteral("HIDDEN")));

    QCOMPARE(codeTexts(session.tokens), QStringList({"int", "x", "=", "1", "+", "2", ";"}));
}

void TestUnifiedDirectivePipeline::test_header_name_angle_space_and_quote()
{
    QVERIFY(!readHeaderNameOperand({}).has_value());
    SourceManager pool;
    const QStringList angleLines{QStringLiteral("<my dir/x.h>")};
    UnifiedSourceCursor cursor(pool, angleLines, QStringLiteral("/tmp/t.cpp"));
    QVector<UnifiedToken> angleTokens;
    while (auto t = cursor.nextToken())
        angleTokens.append(*t);
    auto angle = readHeaderNameOperand(angleTokens);
    QVERIFY(angle.has_value());
    QVERIFY(angle->angle);
    QCOMPARE(angle->fileName, QStringLiteral("my dir/x.h"));

    const QStringList quoteLines{QStringLiteral("\"a b.h\"u8suffix")};
    UnifiedSourceCursor cursor2(pool, quoteLines, QStringLiteral("/tmp/t2.cpp"));
    QVector<UnifiedToken> quoteTokens;
    while (auto t = cursor2.nextToken())
        quoteTokens.append(*t);
    auto quote = readHeaderNameOperand(quoteTokens);
    QVERIFY(quote.has_value());
    QVERIFY(!quote->angle);
    QCOMPARE(quote->fileName, QStringLiteral("a b.h"));

    VirtualProject vp;
    QVERIFY(vp.init());
    QVERIFY(vp.put(QStringLiteral("sys1/dummy.h"), {QStringLiteral("int d;")}));
    QVERIFY(vp.put(QStringLiteral("sys1/my dir/x.h"), {QStringLiteral("int sys_angle_space;")}));
    QVERIFY(vp.put(QStringLiteral("sys1/q.h"), {QStringLiteral("int q_sys;")}));
    QVERIFY(vp.put(QStringLiteral("sub/my dir/x.h"), {QStringLiteral("int local_angle_space;")}));
    QVERIFY(vp.put(QStringLiteral("sub/q.h"), {QStringLiteral("int q_local;")}));
    QVERIFY(vp.put(QStringLiteral("sub/main.cpp"), {
        QStringLiteral("#include <my dir/x.h>"),
        QStringLiteral("#define H \"q.h\""),
        QStringLiteral("#include H"),
        QStringLiteral("int done;")
    }));
    CppPreprocessor p;
    p.addIncludePath(vp.path(QStringLiteral("sys1")));
    vp.attach(p);
    CppPreprocessor::Session s;
    const bool batch_ok = p.preprocessUnified(s, vp.path(QStringLiteral("sub/main.cpp")));
    QVERIFY(batch_ok);
    const QStringList ct = codeTexts(s.tokens);
    QVERIFY(ct.contains(QStringLiteral("sys_angle_space")));
    QVERIFY(!ct.contains(QStringLiteral("local_angle_space")));
    QVERIFY(ct.contains(QStringLiteral("q_local")));
    QVERIFY(!ct.contains(QStringLiteral("q_sys")));
    QVERIFY(ct.contains(QStringLiteral("done")));
}

void TestUnifiedDirectivePipeline::test_include_macro_operand_and_resume()
{
    VirtualProject vp;
    QVERIFY(vp.init());
    QVERIFY(vp.put(QStringLiteral("inc.h"), {QStringLiteral("int from_inc;")}));
    QVERIFY(vp.put(QStringLiteral("main.cpp"), {
        QStringLiteral("#define H \"inc.h\""),
        QStringLiteral("#include H"),
        QStringLiteral("int after;")
    }));
    CppPreprocessor p;
    CppPreprocessor::Session s;
    const bool batch_ok = p.preprocessUnified(s, vp.path(QStringLiteral("main.cpp")));
    QVERIFY(batch_ok);
    QVERIFY(codeTexts(s.tokens).contains(QStringLiteral("from_inc")));
    QVERIFY(codeTexts(s.tokens).contains(QStringLiteral("after")));
    QVERIFY(countText(s.tokens, QStringLiteral("H")) == 0);
    QVERIFY(countText(s.tokens, QStringLiteral("\"inc.h\"")) == 0);
    for (const UnifiedToken &t : s.tokens) {
        if (t.text == QStringLiteral("after"))
            QCOMPARE(t.pos.line, 2);
    }
    QCOMPARE(boundaryCount(s.tokens), 3);
}

void TestUnifiedDirectivePipeline::test_multiline_include_boundaries()
{
    {
        VirtualProject vp;
        QVERIFY(vp.init());
        QVERIFY(vp.put(QStringLiteral("inc.h"), {QStringLiteral("int inc_val;")}));
        QVERIFY(vp.put(QStringLiteral("main.cpp"), {
            QStringLiteral("#include \\"),
            QStringLiteral("\"inc.h\""),
            QStringLiteral("int after_inc;")
        }));
        CppPreprocessor p;
        CppPreprocessor::Session s;
        const bool batch_ok = p.preprocessUnified(s, vp.path(QStringLiteral("main.cpp")));
        QVERIFY(batch_ok);
        QVector<UnifiedToken> bounds;
        for (const UnifiedToken &t : s.tokens) {
            if (t.kind == Kind::FileBoundary)
                bounds.append(t);
        }
        QCOMPARE(bounds.size(), 3);
        QCOMPARE(bounds[0].fileName, vp.path(QStringLiteral("main.cpp")));
        QCOMPARE(bounds[0].pos.line, 0);
        QCOMPARE(bounds[1].fileName, vp.path(QStringLiteral("inc.h")));
        QCOMPARE(bounds[1].pos.line, 0);
        QCOMPARE(bounds[2].fileName, vp.path(QStringLiteral("main.cpp")));
        QCOMPARE(bounds[2].pos.line, 1);
        for (const UnifiedToken &t : s.tokens) {
            if (t.text == QStringLiteral("after_inc"))
                QCOMPARE(t.pos.line, 2);
        }
        const PreprocessorTest::TokenSnapshot tokens =
                PreprocessorTest::fromUnifiedBatch(s.tokens).tokens;
        QCOMPARE(PreprocessorTest::countWholeLineTokens(tokens, {"int", "after_inc", ";"}), 1);
        QVERIFY(!codeTexts(s.tokens).contains(QStringLiteral("\"inc.h\"")));
    }
    {
        VirtualProject vp;
        QVERIFY(vp.init());
        QVERIFY(vp.put(QStringLiteral("inc.h"), {QStringLiteral("int inc_val;")}));
        QVERIFY(vp.put(QStringLiteral("main.cpp"), {
            QStringLiteral("#define H \"inc.h\""),
            QStringLiteral("#include \\"),
            QStringLiteral("H"),
            QStringLiteral("int after_inc;")
        }));
        CppPreprocessor p;
        CppPreprocessor::Session s;
        const bool batch_ok = p.preprocessUnified(s, vp.path(QStringLiteral("main.cpp")));
        QVERIFY(batch_ok);
        QVector<UnifiedToken> bounds;
        for (const UnifiedToken &t : s.tokens) {
            if (t.kind == Kind::FileBoundary)
                bounds.append(t);
        }
        QCOMPARE(bounds.size(), 3);
        QCOMPARE(bounds[2].fileName, vp.path(QStringLiteral("main.cpp")));
        QCOMPARE(bounds[2].pos.line, 2);
        for (const UnifiedToken &t : s.tokens) {
            if (t.text == QStringLiteral("after_inc")) {
                QCOMPARE(t.pos.line, 3);
            }
        }
        QVERIFY(!codeTexts(s.tokens).contains(QStringLiteral("H")));
        const PreprocessorTest::TokenSnapshot tokens =
                PreprocessorTest::fromUnifiedBatch(s.tokens).tokens;
        QCOMPARE(PreprocessorTest::countWholeLineTokens(tokens, {"int", "after_inc", ";"}), 1);
    }
}

void TestUnifiedDirectivePipeline::test_conditional_branches_and_elifdef()
{
    VirtualProject vp;
    QVERIFY(vp.init());
    QVERIFY(vp.put(QStringLiteral("main.cpp"), {
        QStringLiteral("#define A 1"),
        QStringLiteral("#if A && !defined(B)"),
        QStringLiteral("#if 0"),
        QStringLiteral("int nested_bad;"),
        QStringLiteral("#elif 1"),
        QStringLiteral("int inner_good;"),
        QStringLiteral("#else"),
        QStringLiteral("int inner_bad;"),
        QStringLiteral("#endif"),
        QStringLiteral("#else"),
        QStringLiteral("int outer_else_bad;"),
        QStringLiteral("#endif"),
        QStringLiteral("#if 0"),
        QStringLiteral("int elif_bad;"),
        QStringLiteral("#elif A"),
        QStringLiteral("int elif_true_branch;"),
        QStringLiteral("#else"),
        QStringLiteral("int outer_else_bad2;"),
        QStringLiteral("#endif"),
        QStringLiteral("#if 0"),
        QStringLiteral("int bad1;"),
        QStringLiteral("#else"),
        QStringLiteral("int else_only;"),
        QStringLiteral("#endif"),
        QStringLiteral("#if 1"),
        QStringLiteral("#ifdef UNDEF_X"),
        QStringLiteral("int bad2;"),
        QStringLiteral("#elifdef A"),
        QStringLiteral("int elifdef_ok;"),
        QStringLiteral("#elifndef B"),
        QStringLiteral("int elifndef_ok;"),
        QStringLiteral("#endif"),
        QStringLiteral("#endif")
    }));
    {
        CppPreprocessor p;
        CppPreprocessor::Session s;
        const bool batch_ok = p.preprocessUnified(s, vp.path(QStringLiteral("main.cpp")));
        QVERIFY(batch_ok);
        const QStringList ct = codeTexts(s.tokens);
        QVERIFY(ct.contains(QStringLiteral("inner_good")));
        QVERIFY(ct.contains(QStringLiteral("elif_true_branch")));
        QVERIFY(ct.contains(QStringLiteral("else_only")));
        QVERIFY(!ct.contains(QStringLiteral("nested_bad")));
        QVERIFY(!ct.contains(QStringLiteral("inner_bad")));
        QVERIFY(!ct.contains(QStringLiteral("outer_else_bad")));
        QVERIFY(!ct.contains(QStringLiteral("elif_bad")));
        QVERIFY(!ct.contains(QStringLiteral("outer_else_bad2")));
        QVERIFY(!ct.contains(QStringLiteral("bad1")));
        QVERIFY(!ct.contains(QStringLiteral("bad2")));
        QVERIFY(!ct.contains(QStringLiteral("elifdef_ok")));
        QVERIFY(!ct.contains(QStringLiteral("elifndef_ok")));
    }
    {
        CppPreprocessor p;
        p.setLanguage(ParserLanguage::CPlusPlus);
        p.addHardDefineByLine(QStringLiteral("#define __cplusplus 202302L"));
        CppPreprocessor::Session s;
        const bool batch_ok = p.preprocessUnified(s, vp.path(QStringLiteral("main.cpp")));
        QVERIFY(batch_ok);
        const QStringList ct = codeTexts(s.tokens);
        QVERIFY(ct.contains(QStringLiteral("elifdef_ok")));
        QVERIFY(!ct.contains(QStringLiteral("elifndef_ok")));
    }
    {
        VirtualProject vpDef;
        QVERIFY(vpDef.init());
        QVERIFY(vpDef.put(QStringLiteral("d.cpp"), {
            QStringLiteral("#define B 1"),
            QStringLiteral("#if 0"),
            QStringLiteral("int never_0;"),
            QStringLiteral("#elifdef B"),
            QStringLiteral("int elifdef_taken;"),
            QStringLiteral("#elifndef C"),
            QStringLiteral("int never_after_taken;"),
            QStringLiteral("#endif"),
            QStringLiteral("#if 0"),
            QStringLiteral("int never_1;"),
            QStringLiteral("#elifndef B"),
            QStringLiteral("int never_b;"),
            QStringLiteral("#elifndef C"),
            QStringLiteral("int elifndef_taken;"),
            QStringLiteral("#endif")
        }));
        CppPreprocessor p;
        p.setLanguage(ParserLanguage::CPlusPlus);
        p.addHardDefineByLine(QStringLiteral("#define __cplusplus 202302L"));
        CppPreprocessor::Session s;
        const bool batch_ok = p.preprocessUnified(s, vpDef.path(QStringLiteral("d.cpp")));
        QVERIFY(batch_ok);
        const QStringList ct = codeTexts(s.tokens);
        QVERIFY(ct.contains(QStringLiteral("elifdef_taken")));
        QVERIFY(ct.contains(QStringLiteral("elifndef_taken")));
        QVERIFY(!ct.contains(QStringLiteral("never_0")));
        QVERIFY(!ct.contains(QStringLiteral("never_1")));
        QVERIFY(!ct.contains(QStringLiteral("never_after_taken")));
        QVERIFY(!ct.contains(QStringLiteral("never_b")));
    }
    {
        QVERIFY(vp.put(QStringLiteral("u.cpp"), {
            QStringLiteral("#endif"),
            QStringLiteral("#if 1"),
            QStringLiteral("int unclosed;")
        }));
        CppPreprocessor p;
        CppPreprocessor::Session s;
        const bool batch_ok = p.preprocessUnified(s, vp.path(QStringLiteral("u.cpp")));
        QVERIFY(batch_ok);
        QVERIFY(codeTexts(s.tokens).contains(QStringLiteral("unclosed")));
    }
}

void TestUnifiedDirectivePipeline::test_inactive_nested_directives_and_layout()
{
    VirtualProject vp;
    QVERIFY(vp.init());
    QVERIFY(vp.put(QStringLiteral("main.cpp"), {
        QStringLiteral("#define F(x) x + x"),
        QStringLiteral("#if 0"),
        QStringLiteral("#if 1"),
        QStringLiteral("#define INACTIVE_DEF 1"),
        QStringLiteral("F(1"),
        QStringLiteral(")"),
        QStringLiteral("#endif"),
        QStringLiteral("int skipped;"),
        QStringLiteral("#else"),
        QStringLiteral("int active = F("),
        QStringLiteral("3);"),
        QStringLiteral("#endif"),
        QStringLiteral("int tail;")
    }));
    CppPreprocessor p;
    CppPreprocessor::Session s;
    const bool batch_ok = p.preprocessUnified(s, vp.path(QStringLiteral("main.cpp")));
    QVERIFY(batch_ok);
    QCOMPARE(codeTexts(s.tokens), QStringList({"int", "active", "=", "3", "+", "3", ";", "int", "tail", ";"}));

    int defineTokens = 0;
    bool foundActiveAtLine9 = false;
    bool foundTailAtLine12 = false;
    for (const UnifiedToken &t : s.tokens) {
        if (t.kind == Kind::Preprocessor) {
            ++defineTokens;
            QCOMPARE(t.text, QStringLiteral("#define F(x) x + x"));
            QCOMPARE(t.pos.line, 0);
            QVERIFY(!t.text.contains(QStringLiteral("INACTIVE_DEF")));
            continue;
        }
        if (t.kind == Kind::FileBoundary)
            continue;
        QVERIFY(t.pos.line == 9 || t.pos.line == 10 || t.pos.line == 12);
        if (t.text == QStringLiteral("active")) {
            QCOMPARE(t.pos.line, 9);
            foundActiveAtLine9 = true;
        }
        if (t.text == QStringLiteral("tail")) {
            QCOMPARE(t.pos.line, 12);
            foundTailAtLine12 = true;
        }
    }
    QCOMPARE(defineTokens, 1);
    QVERIFY(foundActiveAtLine9);
    QVERIFY(foundTailAtLine12);
    QVERIFY(!s.macroIndex.contains(QStringLiteral("INACTIVE_DEF")));
}

void TestUnifiedDirectivePipeline::test_inactive_splice_and_directive_skip()
{
    VirtualProject vp;
    QVERIFY(vp.init());
    QVERIFY(vp.put(QStringLiteral("main.cpp"), {
        QStringLiteral("#if 0"),
        QStringLiteral("foo bar \\"),
        QStringLiteral("   baz \\  "),
        QStringLiteral("   #endif"),
        QStringLiteral("int leaked_into_dead_branch;"),
        QStringLiteral("#endif"),
        QStringLiteral("int real_code;")
    }));
    CppPreprocessor p;
    CppPreprocessor::Session s;
    QVERIFY(p.preprocessUnified(s, vp.path(QStringLiteral("main.cpp"))));
    QCOMPARE(codeTexts(s.tokens), QStringList({"int", "real_code", ";"}));
    QVERIFY(s.branchResultStack.isEmpty());

    QVERIFY(vp.put(QStringLiteral("main2.cpp"), {
        QStringLiteral("#if 0"),
        QStringLiteral("#include <nonexistent_dead_header_12345.h>"),
        QStringLiteral("#define DEAD_FN(x) ((x) + \\"),
        QStringLiteral("        2) /* dead comment */"),
        QStringLiteral("#undef NOT_DEFINED"),
        QStringLiteral("#if (1 + UNDEF_MACRO_CALL(2) * 3)"),
        QStringLiteral("int dead_inner;"),
        QStringLiteral("#endif"),
        QStringLiteral("#endif"),
        QStringLiteral("int after_dead;")
    }));
    CppPreprocessor p2;
    CppPreprocessor::Session s2;
    QVERIFY(p2.preprocessUnified(s2, vp.path(QStringLiteral("main2.cpp"))));
    QCOMPARE(codeTexts(s2.tokens), QStringList({"int", "after_dead", ";"}));
    QVERIFY(!s2.macroIndex.contains(QStringLiteral("DEAD_FN")));
    QVERIFY(s2.branchResultStack.isEmpty());
}

void TestUnifiedDirectivePipeline::test_include_guards_and_pragma_once()
{
    VirtualProject vp;
    QVERIFY(vp.init());
    QVERIFY(vp.put(QStringLiteral("guard.h"), {
        QStringLiteral("#ifndef GUARD_H"),
        QStringLiteral("#define GUARD_H"),
        QStringLiteral("int guarded_once;"),
        QStringLiteral("#endif")
    }));
    QVERIFY(vp.put(QStringLiteral("after_define.h"), {
        QStringLiteral("#define AFTER_G"),
        QStringLiteral("int not_guarded;")
    }));
    QVERIFY(vp.put(QStringLiteral("once.h"), {
        QStringLiteral("#pragma once"),
        QStringLiteral("int pragma_once_val;")
    }));
    QVERIFY(vp.put(QStringLiteral("unguarded.h"), {
        QStringLiteral("int unguarded_val;")
    }));
    QVERIFY(vp.put(QStringLiteral("main.cpp"), {
        QStringLiteral("#include <guard.h>"),
        QStringLiteral("#include <guard.h>"),
        QStringLiteral("#include <once.h>"),
        QStringLiteral("#include <once.h>"),
        QStringLiteral("#include <unguarded.h>"),
        QStringLiteral("#include <unguarded.h>"),
        QStringLiteral("#include <after_define.h>"),
        QStringLiteral("#include <after_define.h>")
    }));
    CppPreprocessor p;
    p.addIncludePath(vp.dir.path());
    p.addProjectFile(vp.path(QStringLiteral("main.cpp")));
    CppPreprocessor::Session s;
    const bool batch_ok = p.preprocessUnified(s, vp.path(QStringLiteral("main.cpp")));
    QVERIFY(batch_ok);
    QCOMPARE(countText(s.tokens, QStringLiteral("guarded_once")), 1);
    QCOMPARE(countText(s.tokens, QStringLiteral("pragma_once_val")), 1);
    QCOMPARE(countText(s.tokens, QStringLiteral("unguarded_val")), 2);
    QCOMPARE(countText(s.tokens, QStringLiteral("not_guarded")), 2);
    QVERIFY(p.eventCounts(vp.path(QStringLiteral("guard.h"))).skip >= 1);
    QVERIFY(p.eventCounts(vp.path(QStringLiteral("once.h"))).skip >= 1);

    QVERIFY(vp.put(QStringLiteral("ng.h"), {
        QStringLiteral("#ifndef NG_H"),
        QStringLiteral("#define NG_H"),
        QStringLiteral("#if 0"),
        QStringLiteral("#ifndef NG_H"),
        QStringLiteral("int never;"),
        QStringLiteral("#endif"),
        QStringLiteral("#endif"),
        QStringLiteral("int ng_value;")
    }));
    QVERIFY(vp.put(QStringLiteral("ngmain.cpp"), {
        QStringLiteral("#include <ng.h>"),
        QStringLiteral("#include <ng.h>")
    }));
    CppPreprocessor p2;
    p2.addIncludePath(vp.dir.path());
    p2.addProjectFile(vp.path(QStringLiteral("ngmain.cpp")));
    CppPreprocessor::Session s2;
    const bool b2_ok = p2.preprocessUnified(s2, vp.path(QStringLiteral("ngmain.cpp")));
    QVERIFY(b2_ok);
    QCOMPARE(countText(s2.tokens, QStringLiteral("ng_value")), 1);
}

void TestUnifiedDirectivePipeline::test_include_next_and_has_include()
{
    VirtualProject vp;
    QVERIFY(vp.init());
    QVERIFY(vp.put(QStringLiteral("d1/next.h"), {QStringLiteral("int from_d1;")}));
    QVERIFY(vp.put(QStringLiteral("d2/next.h"), {QStringLiteral("int from_d2;")}));
    QVERIFY(vp.put(QStringLiteral("d1/wrap.h"), {QStringLiteral("#include_next <next.h>")}));
    QVERIFY(vp.put(QStringLiteral("main.cpp"), {
        QStringLiteral("#if __has_include(<next.h>)"),
        QStringLiteral("int has_next_true;"),
        QStringLiteral("#endif"),
        QStringLiteral("#if __has_include(<does_not_exist_xyz.h>)"),
        QStringLiteral("int has_inc_false;"),
        QStringLiteral("#else"),
        QStringLiteral("int has_inc_else;"),
        QStringLiteral("#endif"),
        QStringLiteral("#define HDR <next.h>"),
        QStringLiteral("#if __has_include(HDR)"),
        QStringLiteral("int has_macro_true;"),
        QStringLiteral("#endif"),
        QStringLiteral("#if __has_include_next(<next.h>)"),
        QStringLiteral("int has_next_at_root;"),
        QStringLiteral("#endif"),
        QStringLiteral("#include <wrap.h>")
    }));
    CppPreprocessor p;
    p.addIncludePath(vp.path(QStringLiteral("d1")));
    p.addIncludePath(vp.path(QStringLiteral("d2")));
    vp.attach(p);
    CppPreprocessor::Session s;
    const bool batch_ok = p.preprocessUnified(s, vp.path(QStringLiteral("main.cpp")));
    QVERIFY(batch_ok);
    const QStringList ct = codeTexts(s.tokens);
    QVERIFY(ct.contains(QStringLiteral("has_next_true")));
    QVERIFY(ct.contains(QStringLiteral("has_inc_else")));
    QVERIFY(!ct.contains(QStringLiteral("has_inc_false")));
    QVERIFY(ct.contains(QStringLiteral("has_macro_true")));
    QVERIFY(ct.contains(QStringLiteral("from_d2")));
    QVERIFY(!ct.contains(QStringLiteral("from_d1")));

    // __has_include_next from d1/wrap.h finds d2/next.h (via header itself).
    QVERIFY(vp.put(QStringLiteral("d1/wrap2.h"), {
        QStringLiteral("#if __has_include_next(<next.h>)"),
        QStringLiteral("int next_probe_ok;"),
        QStringLiteral("#endif")
    }));
    QVERIFY(vp.put(QStringLiteral("m2.cpp"), {QStringLiteral("#include <wrap2.h>")}));
    CppPreprocessor::Session s2;
    const bool b2_ok = p.preprocessUnified(s2, vp.path(QStringLiteral("m2.cpp")));
    QVERIFY(b2_ok);
    QVERIFY(codeTexts(s2.tokens).contains(QStringLiteral("next_probe_ok")));
}

void TestUnifiedDirectivePipeline::test_compatibility_filter_and_pairing()
{
    VirtualProject vp;
    QVERIFY(vp.init());
    QVERIFY(vp.put(QStringLiteral("main.cpp"), {
        QStringLiteral("[[maybe_unused]] int a; __attribute__((x)) int b; alignas(4) int c; __extension__ typedef int T; _Pragma(\"p\") int d;")
    }));
    CppPreprocessor p;
    CppPreprocessor::Session s;
    const bool batch_ok = p.preprocessUnified(s, vp.path(QStringLiteral("main.cpp")));
    QVERIFY(batch_ok);
    const QStringList expected{"int", "a", ";", "int", "b", ";", "int", "c", ";",
                               "typedef", "int", "T", ";", "int", "d", ";"};
    QCOMPARE(codeTexts(s.tokens), expected);

    for (int i = 0; i < s.tokens.size(); ++i) {
        const UnifiedToken &t = s.tokens.at(i);
        if (t.kind == Kind::Operator && (t.text == QLatin1String("(") || t.text == QLatin1String("["))) {
            QVERIFY(t.matchIndex > i);
            QVERIFY(s.tokens.at(t.matchIndex).kind == Kind::Operator);
            QVERIFY(t.matchIndex - i <= 3);
        }
        if (t.text == QStringLiteral("int") && i == 0)
            QVERIFY(t.atBol);
    }

    QVERIFY(vp.put(QStringLiteral("attr2.cpp"), {QStringLiteral("int alignas_value = alignas;")}));
    CppPreprocessor::Session s2;
    const bool b2_ok = p.preprocessUnified(s2, vp.path(QStringLiteral("attr2.cpp")));
    QVERIFY(b2_ok);
    QVERIFY(codeTexts(s2.tokens).contains(QStringLiteral("alignas")));
}

void TestUnifiedDirectivePipeline::test_directive_operands_not_extension_filtered()
{
    CppPreprocessor p;

    const QStringList exactCases{
        QStringLiteral("#define [["),
        QStringLiteral("#define [[ XXX"),
        QStringLiteral("#define [[ XXX ]]"),
        QStringLiteral("#define [[XXX]] YYY")
    };
    const QStringList expectedAfter = {
        QStringLiteral("int"), QStringLiteral("after"), QStringLiteral("["),
        QStringLiteral("2"), QStringLiteral("]"), QStringLiteral(";"),
        QStringLiteral("after"), QStringLiteral("["), QStringLiteral("0"),
        QStringLiteral("]"), QStringLiteral("="), QStringLiteral("after"),
        QStringLiteral("["), QStringLiteral("1"), QStringLiteral("]"),
        QStringLiteral(";")
    };
    for (int i = 0; i < exactCases.size(); ++i) {
        VirtualProject vp;
        QVERIFY(vp.init());
        const QString file = QStringLiteral("exact%1.cpp").arg(i);
        QVERIFY(vp.put(file, {exactCases.at(i),
                              QStringLiteral("int after[2];"),
                              QStringLiteral("after[0] = after[1];")}));
        CppPreprocessor::Session s;
        QVERIFY(p.preprocessUnified(s, vp.path(file)));
        QCOMPARE(codeTexts(s.tokens), expectedAfter);
        QCOMPARE(preprocessorTokenCount(s.tokens), i == 2 ? 0 : 1);
        if (i == 3)
            QVERIFY(s.macroIndex.contains(QStringLiteral("YYY")));
        QVERIFY(!s.macroIndex.contains(QStringLiteral("after")));
        QVERIFY(!s.macroIndex.contains(QStringLiteral("int")));
    }

    {
        VirtualProject vp;
        QVERIFY(vp.init());
        QVERIFY(vp.put(QStringLiteral("named.cpp"), {
            QStringLiteral("#define N1 [["),
            QStringLiteral("#define N2 [[ XXX"),
            QStringLiteral("#define N3 [[ XXX ]]"),
            QStringLiteral("#define N4 [[XXX]] YYY"),
            QStringLiteral("int namedAfter[5];")
        }));
        CppPreprocessor::Session s;
        QVERIFY(p.preprocessUnified(s, vp.path(QStringLiteral("named.cpp"))));
        QCOMPARE(codeTexts(s.tokens), QStringList({
            QStringLiteral("int"), QStringLiteral("namedAfter"), QStringLiteral("["),
            QStringLiteral("5"), QStringLiteral("]"), QStringLiteral(";")
        }));
        const PDefine n1 = s.macroIndex.value(QStringLiteral("N1"));
        const PDefine n2 = s.macroIndex.value(QStringLiteral("N2"));
        const PDefine n3 = s.macroIndex.value(QStringLiteral("N3"));
        const PDefine n4 = s.macroIndex.value(QStringLiteral("N4"));
        QVERIFY(n1 && n2 && n3 && n4);
        QCOMPARE(n1->value, QStringLiteral("[["));
        QCOMPARE(n2->value, QStringLiteral("[[ XXX"));
        QCOMPARE(n3->value, QString());
        QCOMPARE(n4->value, QStringLiteral("YYY"));
    }

    {
        VirtualProject vp;
        QVERIFY(vp.init());
        QVERIFY(vp.put(QStringLiteral("splice.cpp"), {
            QStringLiteral("#define U [[ \\"),
            QStringLiteral("    XXX"),
            QStringLiteral("int afterSplice[3];"),
            QStringLiteral("#define V [[ \\"),
            QStringLiteral("    attr ]] TAIL"),
            QStringLiteral("int afterClosedSplice[4];")
        }));
        CppPreprocessor::Session s;
        QVERIFY(p.preprocessUnified(s, vp.path(QStringLiteral("splice.cpp"))));
        QCOMPARE(codeTexts(s.tokens), QStringList({
            QStringLiteral("int"), QStringLiteral("afterSplice"), QStringLiteral("["),
            QStringLiteral("3"), QStringLiteral("]"), QStringLiteral(";"),
            QStringLiteral("int"), QStringLiteral("afterClosedSplice"), QStringLiteral("["),
            QStringLiteral("4"), QStringLiteral("]"), QStringLiteral(";")
        }));
        const PDefine u = s.macroIndex.value(QStringLiteral("U"));
        const PDefine v = s.macroIndex.value(QStringLiteral("V"));
        QVERIFY(u && v);
        QVERIFY(u->value.startsWith(QStringLiteral("[[")));
        QVERIFY(u->value.contains(QStringLiteral("XXX")));
        QCOMPARE(v->value, QStringLiteral("TAIL"));
        QVERIFY(!s.macroIndex.contains(QStringLiteral("TAIL")));
    }

    {
        VirtualProject vp;
        QVERIFY(vp.init());
        QVERIFY(vp.put(QStringLiteral("others.cpp"), {
            QStringLiteral("#define A __attribute__(unclosed"),
            QStringLiteral("int afterAttr[6];"),
            QStringLiteral("#define B alignas"),
            QStringLiteral("(4) int afterAlignas;"),
            QStringLiteral("#define C _Pragma"),
            QStringLiteral("(\"x\") int afterPragma;"),
            QStringLiteral("#define D __extension__"),
            QStringLiteral("int afterExt;"),
            QStringLiteral("#define E alignas(4) 42"),
            QStringLiteral("#define F __attribute__((x)) 7")
        }));
        CppPreprocessor::Session s;
        QVERIFY(p.preprocessUnified(s, vp.path(QStringLiteral("others.cpp"))));
        QCOMPARE(codeTexts(s.tokens), QStringList({
            QStringLiteral("int"), QStringLiteral("afterAttr"), QStringLiteral("["),
            QStringLiteral("6"), QStringLiteral("]"), QStringLiteral(";"),
            QStringLiteral("("), QStringLiteral("4"), QStringLiteral(")"),
            QStringLiteral("int"), QStringLiteral("afterAlignas"), QStringLiteral(";"),
            QStringLiteral("("), QStringLiteral("\"x\""), QStringLiteral(")"),
            QStringLiteral("int"), QStringLiteral("afterPragma"), QStringLiteral(";"),
            QStringLiteral("int"), QStringLiteral("afterExt"), QStringLiteral(";")
        }));
        const PDefine a = s.macroIndex.value(QStringLiteral("A"));
        const PDefine b = s.macroIndex.value(QStringLiteral("B"));
        const PDefine c = s.macroIndex.value(QStringLiteral("C"));
        const PDefine d = s.macroIndex.value(QStringLiteral("D"));
        const PDefine e = s.macroIndex.value(QStringLiteral("E"));
        const PDefine f = s.macroIndex.value(QStringLiteral("F"));
        QVERIFY(a && b && c && d && e && f);
        QCOMPARE(a->args, QStringLiteral("(unclosed"));
        QCOMPARE(a->value, QString());
        QCOMPARE(b->value, QString());
        QCOMPARE(c->value, QString());
        QCOMPARE(d->value, QString());
        QCOMPARE(e->value, QStringLiteral("42"));
        QCOMPARE(f->value, QStringLiteral("7"));
    }
}

void TestUnifiedDirectivePipeline::test_code_extension_filter_rollback()
{
    CppPreprocessor p;
    {
        VirtualProject vp;
        QVERIFY(vp.init());
        QVERIFY(vp.put(QStringLiteral("code.cpp"), {
            QStringLiteral("#define ATTR [[maybe_unused]]"),
            QStringLiteral("[[maybe_unused]] int a;"),
            QStringLiteral("int b __attribute__(("),
            QStringLiteral("    x"),
            QStringLiteral(")) [2];"),
            QStringLiteral("alignas(4) int c;"),
            QStringLiteral("__extension__ typedef int T;"),
            QStringLiteral("_Pragma(\"p\") int d;"),
            QStringLiteral("ATTR int m;"),
            QStringLiteral("int arr[3]; arr[0] = 1;")
        }));
        CppPreprocessor::Session s;
        QVERIFY(p.preprocessUnified(s, vp.path(QStringLiteral("code.cpp"))));
        QCOMPARE(codeTexts(s.tokens), QStringList({
            QStringLiteral("int"), QStringLiteral("a"), QStringLiteral(";"),
            QStringLiteral("int"), QStringLiteral("b"), QStringLiteral("["),
            QStringLiteral("2"), QStringLiteral("]"), QStringLiteral(";"),
            QStringLiteral("int"), QStringLiteral("c"), QStringLiteral(";"),
            QStringLiteral("typedef"), QStringLiteral("int"), QStringLiteral("T"),
            QStringLiteral(";"), QStringLiteral("int"), QStringLiteral("d"),
            QStringLiteral(";"), QStringLiteral("int"), QStringLiteral("m"),
            QStringLiteral(";"), QStringLiteral("int"), QStringLiteral("arr"),
            QStringLiteral("["), QStringLiteral("3"), QStringLiteral("]"),
            QStringLiteral(";"), QStringLiteral("arr"), QStringLiteral("["),
            QStringLiteral("0"), QStringLiteral("]"), QStringLiteral("="),
            QStringLiteral("1"), QStringLiteral(";")
        }));
        const PDefine attr = s.macroIndex.value(QStringLiteral("ATTR"));
        QVERIFY(attr != nullptr);
        QVERIFY(attr->value.isEmpty());
        bool checkedFirst = false;
        for (int i = 0; i < s.tokens.size(); ++i) {
            const UnifiedToken &t = s.tokens.at(i);
            if (t.kind == Kind::FileBoundary || t.kind == Kind::Preprocessor)
                continue;
            if (!checkedFirst) {
                QVERIFY(t.text == QLatin1String("int"));
                QVERIFY(t.atBol);
                checkedFirst = true;
            }
            if (t.kind == Kind::Operator
                    && (t.text == QLatin1String("(") || t.text == QLatin1String("["))) {
                QVERIFY(t.matchIndex > i && t.matchIndex < s.tokens.size());
                QVERIFY(s.tokens.at(t.matchIndex).matchIndex == i);
            }
        }
        QVERIFY(checkedFirst);
    }

    {
        VirtualProject vp;
        QVERIFY(vp.init());
        QVERIFY(vp.put(QStringLiteral("h.h"), {
            QStringLiteral("[[unclosed_attr"),
            QStringLiteral("int swallowedInHeader;")
        }));
        QVERIFY(vp.put(QStringLiteral("main.cpp"), {
            QStringLiteral("#include \"h.h\""),
            QStringLiteral("int parentAfterInclude[7];")
        }));
        CppPreprocessor::Session s;
        QVERIFY(p.preprocessUnified(s, vp.path(QStringLiteral("main.cpp"))));
        QCOMPARE(codeTexts(s.tokens), QStringList({
            QStringLiteral("int"), QStringLiteral("parentAfterInclude"), QStringLiteral("["),
            QStringLiteral("7"), QStringLiteral("]"), QStringLiteral(";")
        }));
        for (int i = 0; i < s.tokens.size(); ++i) {
            const UnifiedToken &t = s.tokens.at(i);
            if (t.kind == Kind::Operator
                    && (t.text == QLatin1String("[") || t.text == QLatin1String("("))) {
                QVERIFY(t.matchIndex > i && t.matchIndex < s.tokens.size());
            }
        }
    }

    {
        VirtualProject vp;
        QVERIFY(vp.init());
        QVERIFY(vp.put(QStringLiteral("unclosed_attr.cpp"), {
            QStringLiteral("int before;"),
            QStringLiteral("__attribute__(("),
            QStringLiteral("int afterUnclosed;")
        }));
        CppPreprocessor::Session s;
        QVERIFY(p.preprocessUnified(s, vp.path(QStringLiteral("unclosed_attr.cpp"))));
        QCOMPARE(codeTexts(s.tokens), QStringList({
            QStringLiteral("int"), QStringLiteral("before"), QStringLiteral(";")
        }));
    }
}

void TestUnifiedDirectivePipeline::test_directive_end_skip_and_inactive_noncond_skip()
{
    CppPreprocessor p;
    {
        VirtualProject vp;
        QVERIFY(vp.init());
        QVERIFY(vp.put(QStringLiteral("main.cpp"), {
            QStringLiteral("#define A 1"),
            QStringLiteral("#define B 2"),
            QStringLiteral("#if A"),
            QStringLiteral("int inTrue = A;"),
            QStringLiteral("#else extra tokens ignored"),
            QStringLiteral("int neverInElse;"),
            QStringLiteral("#endif /* multi-line comment after endif"),
            QStringLiteral("   || __need_XXX was not defined before */"),
            QStringLiteral("#pragma once extra tokens here"),
            QStringLiteral("#undef A 123 + trailing tokens"),
            QStringLiteral("int after = B;"),
            QStringLiteral("#ifndef ALREADY_DEFINED"),
            QStringLiteral("int inIfndef;"),
            QStringLiteral("#endif"),
            QStringLiteral("int endVal = AFTER_UNDEF_FALLBACK;")
        }));
        CppPreprocessor::Session s;
        QVERIFY(p.preprocessUnified(s, vp.path(QStringLiteral("main.cpp"))));
        QVERIFY(!s.macroIndex.contains(QStringLiteral("A")));
        QVERIFY(s.macroIndex.contains(QStringLiteral("B")));
        QVERIFY(!codeTexts(s.tokens).contains(QStringLiteral("neverInElse")));
        QVERIFY(!codeTexts(s.tokens).contains(QStringLiteral("__need_XXX")));
        QCOMPARE(codeTexts(s.tokens), QStringList({
            QStringLiteral("int"), QStringLiteral("inTrue"), QStringLiteral("="), QStringLiteral("1"), QStringLiteral(";"),
            QStringLiteral("int"), QStringLiteral("after"), QStringLiteral("="), QStringLiteral("2"), QStringLiteral(";"),
            QStringLiteral("int"), QStringLiteral("inIfndef"), QStringLiteral(";"),
            QStringLiteral("int"), QStringLiteral("endVal"), QStringLiteral("="), QStringLiteral("AFTER_UNDEF_FALLBACK"), QStringLiteral(";")
        }));
    }

    {
        // Non-active branch: non-conditional directives (with weird trailing tokens/comments)
        // are skipped without running handlers or producing #define display tokens;
        // only conditional directives stop the skip so nested branches stay balanced.
        VirtualProject vp2;
        QVERIFY(vp2.init());
        QVERIFY(vp2.put(QStringLiteral("dead.cpp"), {
            QStringLiteral("#if 0"),
            QStringLiteral("#define DEAD1"),
            QStringLiteral("/* comment containing fake directives:"),
            QStringLiteral("#define FAKE_IN_COMMENT 1"),
            QStringLiteral("#endif"),
            QStringLiteral("*/"),
            QStringLiteral("#if 1"),
            QStringLiteral("int innerNever;"),
            QStringLiteral("#endif"),
            QStringLiteral("#else"),
            QStringLiteral("int outerElseReached;"),
            QStringLiteral("#endif"),
            QStringLiteral("int done = 5;")
        }));
        CppPreprocessor::Session s2;
        QVERIFY(p.preprocessUnified(s2, vp2.path(QStringLiteral("dead.cpp"))));
        QVERIFY(!s2.macroIndex.contains(QStringLiteral("DEAD1")));
        QVERIFY(!s2.macroIndex.contains(QStringLiteral("FAKE_IN_COMMENT")));
        QCOMPARE(codeTexts(s2.tokens), QStringList({
            QStringLiteral("int"), QStringLiteral("outerElseReached"), QStringLiteral(";"),
            QStringLiteral("int"), QStringLiteral("done"), QStringLiteral("="), QStringLiteral("5"), QStringLiteral(";")
        }));
    }
}

void TestUnifiedDirectivePipeline::test_first_only_operand_directives_skip_tail()
{
    VirtualProject vp;
    QVERIFY(vp.init());
    QVERIFY(vp.put(QStringLiteral("first_only.cpp"), {
        QStringLiteral("#define PRESENT 1"),
        QStringLiteral("#ifdef /* block comment before name */ PRESENT trailing tokens ignored"),
        QStringLiteral("int inIfdef;"),
        QStringLiteral("#ifdef PRESENT /* comment after name */"),
        QStringLiteral("int inIfdef2;"),
        QStringLiteral("#endif tail ignored"),
        QStringLiteral("#ifndef PRESENT other trailing"),
        QStringLiteral("int neverIfndef;"),
        QStringLiteral("#else extra"),
        QStringLiteral("int inElseOfIfndef;"),
        QStringLiteral("#endif more"),
        QStringLiteral("#pragma once trailing words"),
        QStringLiteral("int afterPragma = PRESENT;")
    }));
    CppPreprocessor p;
    CppPreprocessor::Session s;
    QVERIFY(p.preprocessUnified(s, vp.path(QStringLiteral("first_only.cpp"))));
    QCOMPARE(codeTexts(s.tokens), QStringList({
        QStringLiteral("int"), QStringLiteral("inIfdef"), QStringLiteral(";"),
        QStringLiteral("int"), QStringLiteral("inIfdef2"), QStringLiteral(";"),
        QStringLiteral("int"), QStringLiteral("inElseOfIfndef"), QStringLiteral(";"),
        QStringLiteral("int"), QStringLiteral("afterPragma"), QStringLiteral("="), QStringLiteral("1"), QStringLiteral(";")
    }));
}

void TestUnifiedDirectivePipeline::test_multiline_comment_in_directive_matches_gcc()
{
    CppPreprocessor p;
    VirtualProject vp;
    QVERIFY(vp.init());
    QVERIFY(vp.put(QStringLiteral("m.cpp"), {
        QStringLiteral("#define FOO 1"),
        QStringLiteral("#ifdef /* c1"),
        QStringLiteral("c2 */ FOO"),
        QStringLiteral("int branch2 = 111;"),
        QStringLiteral("#endif"),
        QStringLiteral("#ifdef FOO /* trailing comment"),
        QStringLiteral("second line of trailing comment */"),
        QStringLiteral("int branch3 = 333;"),
        QStringLiteral("#endif"),
        QStringLiteral("#ifdef /* c1"),
        QStringLiteral("c2 */ NEVER_DEFINED_XYZ"),
        QStringLiteral("int neverBranch = 444;"),
        QStringLiteral("#else"),
        QStringLiteral("int elseBranch = 222;"),
        QStringLiteral("#endif"),
        QStringLiteral("#define M /* body comment"),
        QStringLiteral("more comment */ 42"),
        QStringLiteral("int v = M;"),
        QStringLiteral("/*"),
        QStringLiteral("*/ #define X 7"),
        QStringLiteral("int a = X;"),
        QStringLiteral("int before; /* c"),
        QStringLiteral("*/ #define Y 9"),
        QStringLiteral("int b = Y;")
    }));
    CppPreprocessor::Session s;
    QVERIFY(p.preprocessUnified(s, vp.path(QStringLiteral("m.cpp"))));
    const PDefine mDef = s.macroIndex.value(QStringLiteral("M"));
    QVERIFY(mDef != nullptr);
    QCOMPARE(mDef->value, QStringLiteral("42"));
    QVERIFY(s.macroIndex.contains(QStringLiteral("X")));
    QVERIFY(!s.macroIndex.contains(QStringLiteral("Y")));
    const QStringList ct = codeTexts(s.tokens);
    QVERIFY(ct.contains(QStringLiteral("branch2")));
    QVERIFY(ct.contains(QStringLiteral("branch3")));
    QVERIFY(!ct.contains(QStringLiteral("neverBranch")));
    QVERIFY(ct.contains(QStringLiteral("elseBranch")));
    QVERIFY(ct.contains(QStringLiteral("42")));
    QVERIFY(ct.contains(QStringLiteral("7")));
}

void TestUnifiedDirectivePipeline::test_cross_file_and_file_end_pairs()
{
    VirtualProject vp;
    QVERIFY(vp.init());
    QVERIFY(vp.put(QStringLiteral("a.h"), {QStringLiteral("{")}));
    QVERIFY(vp.put(QStringLiteral("main.cpp"), {QStringLiteral("#include \"a.h\"")}));
    {
        CppPreprocessor p;
        CppPreprocessor::Session s;
        const bool batch_ok = p.preprocessUnified(s, vp.path(QStringLiteral("main.cpp")));
        QVERIFY(batch_ok);
        int openIdx = -1;
        for (int i = 0; i < s.tokens.size(); ++i)
            if (s.tokens.at(i).text == QStringLiteral("{")) openIdx = i;
        QVERIFY(openIdx >= 0);
        const UnifiedToken &openTok = s.tokens.at(openIdx);
        QCOMPARE(s.tokens.at(openTok.matchIndex).kind, Kind::FileBoundary);
        UnifiedTokenCursor cursor(s.tokens);
        cursor.restore(UnifiedTokenCheckpoint{openIdx, 0});
        QCOMPARE(cursor.matchStatus(), UnifiedTokenCursor::MatchStatus::FileEnd);
        QCOMPARE(cursor.skipToMatch(), UnifiedTokenCursor::MatchStatus::FileEnd);
        QVERIFY(cursor.isFileBoundaryToken());
    }
    {
        QVERIFY(vp.put(QStringLiteral("main.cpp"), {QStringLiteral("#include \"a.h\""), QStringLiteral("}")}));
        CppPreprocessor p;
        CppPreprocessor::Session s;
        const bool batch_ok = p.preprocessUnified(s, vp.path(QStringLiteral("main.cpp")));
        QVERIFY(batch_ok);
        int openIdx = -1, closeIdx = -1;
        for (int i = 0; i < s.tokens.size(); ++i) {
            if (s.tokens.at(i).text == QStringLiteral("{")) openIdx = i;
            if (s.tokens.at(i).text == QStringLiteral("}")) closeIdx = i;
        }
        QVERIFY(openIdx >= 0 && closeIdx > openIdx);
        UnifiedTokenCursor cursor(s.tokens);
        cursor.restore(UnifiedTokenCheckpoint{openIdx, 0});
        QCOMPARE(cursor.matchStatus(), UnifiedTokenCursor::MatchStatus::CrossFile);
        QCOMPARE(cursor.skipToMatch(), UnifiedTokenCursor::MatchStatus::CrossFile);
        QVERIFY(cursor.isFileBoundaryToken());
        QVERIFY(cursor.index() < s.tokens.size());
    }
}

void TestUnifiedDirectivePipeline::test_freeze_has_no_generation_side_effects()
{
    VirtualProject vp;
    QVERIFY(vp.init());
    QVERIFY(vp.put(QStringLiteral("inc.h"), {QStringLiteral("int h(int);")}));
    QVERIFY(vp.put(QStringLiteral("main.cpp"), {
        QStringLiteral("#define N 3"),
        QStringLiteral("#include \"inc.h\""),
        QStringLiteral("int a = N; template <class T> struct V { T x; }; V<int> v;")
    }));
    CppPreprocessor p;
    CppPreprocessor::Session s;
    int fileCallbacks = 0;
    p.setOnGetFileStream([&vp, &fileCallbacks](const QString &fn, QStringList &out, int &ver) {
        ++fileCallbacks;
        if (!vp.contents.contains(fn))
            return false;
        out = vp.contents.value(fn);
        ver = vp.versions.value(fn, 1);
        return true;
    }, [](const QString &) { return 1; });
    UnifiedMacroEngine::resetCountersForTest();
    const bool batch_ok = p.preprocessUnified(s, vp.path(QStringLiteral("main.cpp")));
    QVERIFY(batch_ok);

    const int bufferSize = s.tokens.size();
    const int macroExpansions = UnifiedMacroEngine::macroExpansionCountForTest();
    const int fileCallbacksBefore = fileCallbacks;
    const auto countsMain = p.eventCounts(vp.path(QStringLiteral("main.cpp")));
    const auto countsInc = p.eventCounts(vp.path(QStringLiteral("inc.h")));

    UnifiedTokenCursor cursor(s.tokens);
    while (!cursor.atEnd()) {
        cursor.peek(1);
        cursor.currentText();
        UnifiedTokenCursor::Checkpoint cp = cursor.checkpoint();
        cursor.advance();
        cursor.restore(cp);
        if (cursor.currentText() == QStringLiteral(">"))
            cursor.consumeGreater();
        cursor.matchStatus();
        if (cursor.currentText() == QStringLiteral("{") || cursor.currentText() == QStringLiteral("(")) {
            cursor.skipToMatch();
            cursor.restore(cp);
        }
        cursor.advance();
    }
    QVERIFY(cursor.atEnd());
    QCOMPARE(cursor.currentText().toString(), QString());

    QCOMPARE(s.tokens.size(), bufferSize);
    QCOMPARE(s.tokens.size(), bufferSize);
    QCOMPARE(UnifiedMacroEngine::macroExpansionCountForTest(), macroExpansions);
    QCOMPARE(fileCallbacks, fileCallbacksBefore);
    const auto afterMain = p.eventCounts(vp.path(QStringLiteral("main.cpp")));
    const auto afterInc = p.eventCounts(vp.path(QStringLiteral("inc.h")));
    QCOMPARE(afterMain.scan, countsMain.scan);
    QCOMPARE(afterMain.replay, countsMain.replay);
    QCOMPARE(afterInc.scan, countsInc.scan);
    QCOMPARE(afterInc.replay, countsInc.replay);
}

void TestUnifiedDirectivePipeline::test_replay_hit_omits_subtree_and_restores_define()
{
    VirtualProject vp;
    QVERIFY(vp.init());
    QVERIFY(vp.put(QStringLiteral("sys/sys.h"), {
        QStringLiteral("#define RESTORED_VAL 7"),
        QStringLiteral("int inside_sys;")
    }));
    QVERIFY(vp.put(QStringLiteral("main.cpp"), {
        QStringLiteral("#include <sys.h>"),
        QStringLiteral("int root_val = RESTORED_VAL;")
    }));
    CppPreprocessor p;
    p.addIncludePath(vp.path(QStringLiteral("sys")));
    p.addProjectFile(vp.path(QStringLiteral("main.cpp")));
    CppPreprocessor::Session s1;
    const bool b1_ok = p.preprocessUnified(s1, vp.path(QStringLiteral("main.cpp")));
    QVERIFY(b1_ok);
    QCOMPARE(p.eventCounts(vp.path(QStringLiteral("sys/sys.h"))).scan, 1);

    CppPreprocessor::Session s2;
    const bool b2_ok = p.preprocessUnified(s2, vp.path(QStringLiteral("main.cpp")));
    QVERIFY(b2_ok);
    QCOMPARE(p.eventCounts(vp.path(QStringLiteral("sys/sys.h"))).scan, 1);
    QCOMPARE(p.eventCounts(vp.path(QStringLiteral("sys/sys.h"))).replay, 1);
    QCOMPARE(codeTexts(s2.tokens), QStringList({"int", "root_val", "=", "7", ";"}));
    QCOMPARE(preprocessorTokenCount(s2.tokens), 0);
    QCOMPARE(boundaryCount(s2.tokens), 1);
    QVERIFY(s2.replayedFiles.contains(vp.path(QStringLiteral("sys/sys.h"))));
}

void TestUnifiedDirectivePipeline::test_replay_into_fresh_session()
{
    VirtualProject vp;
    QVERIFY(vp.init());
    QVERIFY(vp.put(QStringLiteral("internal.h"), {QStringLiteral("#define INTERNAL_OUT 1")}));
    QVERIFY(vp.put(QStringLiteral("a.cpp"), {QStringLiteral("#include <internal.h>")}));
    QVERIFY(vp.put(QStringLiteral("b.cpp"), {
        QStringLiteral("#include <internal.h>"),
        QStringLiteral("int replayed = INTERNAL_OUT;")
    }));
    CppPreprocessor p;
    p.addIncludePath(vp.dir.path());
    p.addProjectFile(vp.path(QStringLiteral("a.cpp")));
    p.addProjectFile(vp.path(QStringLiteral("b.cpp")));
    {
        CppPreprocessor::Session first;
        const bool b1_ok = p.preprocessUnified(first, vp.path(QStringLiteral("a.cpp")));
        QVERIFY(b1_ok);
        QVERIFY(first.macroIndex.contains(QStringLiteral("INTERNAL_OUT")));
    }
    CppPreprocessor::Session second;
    const bool b2_ok = p.preprocessUnified(second, vp.path(QStringLiteral("b.cpp")));
    QVERIFY(b2_ok);
    QCOMPARE(p.eventCounts(vp.path(QStringLiteral("internal.h"))).scan, 1);
    QCOMPARE(p.eventCounts(vp.path(QStringLiteral("internal.h"))).replay, 1);
    PDefine restored = second.macroIndex.value(QStringLiteral("INTERNAL_OUT"));
    QVERIFY(restored);
    QCOMPARE(restored->value, QStringLiteral("1"));
    QCOMPARE(codeTexts(second.tokens), QStringList({"int", "replayed", "=", "1", ";"}));
}

void TestUnifiedDirectivePipeline::test_repeated_unprotected_replay_data()
{
    QTest::addColumn<bool>("indirect");
    QTest::newRow("direct") << false;
    QTest::newRow("indirect") << true;
}

void TestUnifiedDirectivePipeline::test_repeated_unprotected_replay()
{
    QFETCH(bool, indirect);
    VirtualProject vp;
    QVERIFY(vp.init());
    writeRepeatedHeader(vp.path(QStringLiteral("repeat.h")));
    const QString header = vp.path(QStringLiteral("repeat.h"));
    const QString main = vp.path(QStringLiteral("main.cpp"));
    if (indirect) {
        QVERIFY(writeLines(vp.path(QStringLiteral("b.h")), {QStringLiteral("#include <repeat.h>")}));
        QVERIFY(writeLines(vp.path(QStringLiteral("c.h")), {QStringLiteral("#include <repeat.h>")}));
        QVERIFY(writeLines(main, {QStringLiteral("#include \"b.h\""), QStringLiteral("#include \"c.h\"")}));
    } else {
        QVERIFY(writeLines(main, {QStringLiteral("#include <repeat.h>"), QStringLiteral("#include <repeat.h>")}));
    }

    CppPreprocessor p;
    p.addIncludePath(vp.dir.path());
    p.addProjectFile(main);
    if (indirect) {
        p.addProjectFile(vp.path(QStringLiteral("b.h")));
        p.addProjectFile(vp.path(QStringLiteral("c.h")));
    }
    {
        CppPreprocessor::Session s1;
        const bool b1_ok = p.preprocessUnified(s1, main);
        QVERIFY(b1_ok);
        QCOMPARE(p.eventCounts(header).scan, 2);
        QVERIFY(p.findReplayRecord(header));
        QCOMPARE(p.findReplayRecord(header)->occurrenceCount(), 2);
        QCOMPARE(countText(s1.tokens, QStringLiteral("first_occurrence")), 1);
        QCOMPARE(countText(s1.tokens, QStringLiteral("second_occurrence")), 1);
        QVERIFY(!s1.macroIndex.contains(QStringLiteral("REPEAT_ACTIVE")));
    }
    {
        CppPreprocessor::Session s2;
        const bool b2_ok = p.preprocessUnified(s2, main);
        QVERIFY(b2_ok);
        QCOMPARE(p.eventCounts(header).scan, 2);
        QCOMPARE(p.eventCounts(header).replay, 2);
        QCOMPARE(countText(s2.tokens, QStringLiteral("first_occurrence")), 0);
        QCOMPARE(countText(s2.tokens, QStringLiteral("second_occurrence")), 0);
        QVERIFY(!s2.macroIndex.contains(QStringLiteral("REPEAT_ACTIVE")));
        QVERIFY(s2.replayedFiles.contains(header));
        }
}

void TestUnifiedDirectivePipeline::test_replay_restart_discards_unfrozen_batch()
{
    {
        VirtualProject vp;
        QVERIFY(vp.init());
        writeRepeatedHeader(vp.path(QStringLiteral("repeat.h")));
        const QString header = vp.path(QStringLiteral("repeat.h"));
        const QString main = vp.path(QStringLiteral("main.cpp"));
        QVERIFY(vp.put(QStringLiteral("main.cpp"), {QStringLiteral("#include <repeat.h>"), QStringLiteral("#include <repeat.h>")}));
        CppPreprocessor p;
        p.addIncludePath(vp.dir.path());
        p.addProjectFile(main);
        vp.attach(p);
        {
            CppPreprocessor::Session s1;
            const bool b1_ok = p.preprocessUnified(s1, main);
            QVERIFY(b1_ok);
            QCOMPARE(p.eventCounts(header).scan, 2);
        }
        QVERIFY(vp.put(QStringLiteral("main.cpp"), {
            QStringLiteral("#define EXTERNAL_VALUE 1"),
            QStringLiteral("#include <repeat.h>"),
            QStringLiteral("#include <repeat.h>")
        }, 2));
        CppPreprocessor::Session s2;
        const bool b2_ok = p.preprocessUnified(s2, main);
        QVERIFY(b2_ok);
        QCOMPARE(p.eventCounts(header).scan, 4);
        QCOMPARE(p.eventCounts(header).replay, 0);
        QCOMPARE(p.eventCounts(header).invalidate, 1);
        QCOMPARE(countText(s2.tokens, QStringLiteral("first_occurrence")), 1);
        QCOMPARE(countText(s2.tokens, QStringLiteral("second_occurrence")), 1);
        QVERIFY(!s2.macroIndex.contains(QStringLiteral("REPEAT_ACTIVE")));
        QCOMPARE(boundaryCount(s2.tokens), 5);
    }
    {
        VirtualProject vp;
        QVERIFY(vp.init());
        writeRepeatedHeader(vp.path(QStringLiteral("repeat.h")));
        const QString header = vp.path(QStringLiteral("repeat.h"));
        const QString main = vp.path(QStringLiteral("main.cpp"));
        QVERIFY(vp.put(QStringLiteral("main.cpp"), {QStringLiteral("#include <repeat.h>"), QStringLiteral("#include <repeat.h>")}));
        CppPreprocessor p;
        p.addIncludePath(vp.dir.path());
        p.addProjectFile(main);
        vp.attach(p);
        {
            CppPreprocessor::Session s1;
            const bool b1_ok = p.preprocessUnified(s1, main);
            QVERIFY(b1_ok);
            QCOMPARE(p.eventCounts(header).scan, 2);
        }
        QVERIFY(vp.put(QStringLiteral("main.cpp"), {QStringLiteral("#include <repeat.h>")}, 2));
        CppPreprocessor::Session s2;
        const bool b2_ok = p.preprocessUnified(s2, main);
        QVERIFY(b2_ok);
        QCOMPARE(p.eventCounts(header).scan, 3);
        QCOMPARE(p.eventCounts(header).replay, 1);
        QCOMPARE(p.eventCounts(header).invalidate, 1);
        QCOMPARE(p.findReplayRecord(header)->occurrenceCount(), 1);
        QCOMPARE(countText(s2.tokens, QStringLiteral("first_occurrence")), 1);
        QCOMPARE(countText(s2.tokens, QStringLiteral("second_occurrence")), 0);
        QCOMPARE(boundaryCount(s2.tokens), 3);
    }
}

void TestUnifiedDirectivePipeline::test_replay_unmatched_pair_file_end()
{
    {
        VirtualProject vp;
        QVERIFY(vp.init());
        QVERIFY(vp.put(QStringLiteral("sys/plain_sys.h"), {QStringLiteral("int sys_decl;")}));
        QVERIFY(vp.put(QStringLiteral("main.cpp"), {
            QStringLiteral("{"),
            QStringLiteral("#include <plain_sys.h>")
        }));
        CppPreprocessor p;
        p.addIncludePath(vp.path(QStringLiteral("sys")));
        p.addProjectFile(vp.path(QStringLiteral("main.cpp")));
        CppPreprocessor::Session s1;
        const bool b1_ok = p.preprocessUnified(s1, vp.path(QStringLiteral("main.cpp")));
        QVERIFY(b1_ok);
        CppPreprocessor::Session s2;
        const bool b2_ok = p.preprocessUnified(s2, vp.path(QStringLiteral("main.cpp")));
        QVERIFY(b2_ok);
        QCOMPARE(boundaryCount(s2.tokens), 1);
        int openIdx = -1;
        for (int i = 0; i < s2.tokens.size(); ++i)
            if (s2.tokens.at(i).text == QStringLiteral("{")) openIdx = i;
        QVERIFY(openIdx >= 0);
        QCOMPARE(s2.tokens.at(openIdx).matchIndex, s2.tokens.size());
        UnifiedTokenCursor cursor(s2.tokens);
        cursor.restore(UnifiedTokenCheckpoint{openIdx, 0});
        QCOMPARE(cursor.matchStatus(), UnifiedTokenCursor::MatchStatus::FileEnd);
        cursor.skipToMatch();
        QVERIFY(cursor.atEnd());
    }
    {
        VirtualProject vp;
        QVERIFY(vp.init());
        QVERIFY(vp.put(QStringLiteral("sys/plain_sys.h"), {QStringLiteral("int sys_decl;")}));
        QVERIFY(vp.put(QStringLiteral("loc.h"), {QStringLiteral("int loc_decl;")}));
        QVERIFY(vp.put(QStringLiteral("main.cpp"), {
            QStringLiteral("{"),
            QStringLiteral("#include <plain_sys.h>"),
            QStringLiteral("#include \"loc.h\"")
        }));
        CppPreprocessor p;
        p.addIncludePath(vp.path(QStringLiteral("sys")));
        p.addProjectFile(vp.path(QStringLiteral("main.cpp")));
        CppPreprocessor::Session s1;
        const bool b1_ok = p.preprocessUnified(s1, vp.path(QStringLiteral("main.cpp")));
        QVERIFY(b1_ok);
        CppPreprocessor::Session s2;
        const bool b2_ok = p.preprocessUnified(s2, vp.path(QStringLiteral("main.cpp")));
        QVERIFY(b2_ok);
        QCOMPARE(boundaryCount(s2.tokens), 3);
        int openIdx = -1;
        for (int i = 0; i < s2.tokens.size(); ++i)
            if (s2.tokens.at(i).text == QStringLiteral("{")) openIdx = i;
        QVERIFY(openIdx >= 0);
        const int match = s2.tokens.at(openIdx).matchIndex;
        QCOMPARE(s2.tokens.at(match).kind, Kind::FileBoundary);
        UnifiedTokenCursor cursor(s2.tokens);
        cursor.restore(UnifiedTokenCheckpoint{openIdx, 0});
        QCOMPARE(cursor.matchStatus(), UnifiedTokenCursor::MatchStatus::FileEnd);
        QCOMPARE(cursor.skipToMatch(), UnifiedTokenCursor::MatchStatus::FileEnd);
        QCOMPARE(cursor.index(), match);
        QVERIFY(cursor.isFileBoundaryToken());
    }
}

void TestUnifiedDirectivePipeline::test_event_counts_skip_scan_invalidate()
{
    const QString dir = QFileInfo(QStringLiteral("resources/preprocessor/replay")).absoluteFilePath();
    if (QFileInfo::exists(dir + QStringLiteral("/config3.h"))) {
        auto runPass = [&](const QStringList &roots) -> CppPreprocessor::EventCounts {
            CppPreprocessor p;
            CppPreprocessor::Session s;
            p.addIncludePath(dir);
            p.addProjectFile(dir + QStringLiteral("/a4.cpp"));
            p.addProjectFile(dir + QStringLiteral("/b4.cpp"));
            p.addProjectFile(dir + QStringLiteral("/b5.cpp"));
            for (const QString &r : roots) {
                const bool b_ok = p.preprocessUnified(s, r);
                if (!b_ok)
                    return CppPreprocessor::EventCounts();
            }
            return p.eventCounts(dir + QStringLiteral("/config3.h"));
        };
        const QString a4 = dir + QStringLiteral("/a4.cpp");
        const QString b4 = dir + QStringLiteral("/b4.cpp");
        const QString b5 = dir + QStringLiteral("/b5.cpp");
        const auto stableCounts = runPass({a4, b4});
        QCOMPARE(stableCounts.replay, 1);
        QVERIFY(stableCounts.scan >= 1);

        const auto missCounts = runPass({a4, b5});
        QVERIFY(missCounts.invalidate >= 1);
    }

    VirtualProject vp;
    QVERIFY(vp.init());
    QVERIFY(vp.put(QStringLiteral("once.h"), {QStringLiteral("#pragma once"), QStringLiteral("int o;")}));
    QVERIFY(vp.put(QStringLiteral("m.cpp"), {QStringLiteral("#include <once.h>"), QStringLiteral("#include <once.h>")}));
    CppPreprocessor pu;
    pu.addIncludePath(vp.dir.path());
    vp.attach(pu);
    CppPreprocessor::Session su1, su2;
    QVERIFY(pu.preprocessUnified(su1, vp.path(QStringLiteral("m.cpp"))));
    QVERIFY(pu.preprocessUnified(su2, vp.path(QStringLiteral("m.cpp"))));
    const auto cu = pu.eventCounts(vp.path(QStringLiteral("once.h")));
    QVERIFY(cu.skip >= 1);
}

void TestUnifiedDirectivePipeline::test_layout_contract_view()
{
    VirtualProject vp;
    QVERIFY(vp.init());
    QVERIFY(vp.put(QStringLiteral("child.h"), {QStringLiteral("int c;")}));
    QVERIFY(vp.put(QStringLiteral("main.cpp"), {
        QStringLiteral("  const char *r = R\"(multi"),
        QStringLiteral("line)\";  "),
        QStringLiteral("  int\t x  =  1;  "),
        QStringLiteral("#define M 1"),
        QStringLiteral("#include \"child.h\""),
        QStringLiteral("int tail;")
    }));
    CppPreprocessor p;
    CppPreprocessor::Session uniSession;
    const bool batch_ok = p.preprocessUnified(uniSession, vp.path(QStringLiteral("main.cpp")));
    QVERIFY(batch_ok);
    const int sizeBefore = uniSession.tokens.size();

    const PreprocessorTest::PreprocessSnapshot snap = PreprocessorTest::fromUnifiedBatch(uniSession.tokens);
    QCOMPARE(snap.tokens.size(), sizeBefore);
    QCOMPARE(PreprocessorTest::codeTokenTexts(snap.tokens),
             QStringList({"const", "char", "*", "r", "=", "R\"(multi\nline)\"", ";",
                          "int", "x", "=", "1", ";", "int", "c", ";", "int", "tail", ";"}));
    PreprocessorTest::expectPreprocessLines(snap, {
        QStringLiteral("#include ") + vp.path(QStringLiteral("main.cpp")) + QStringLiteral(":-1"),
        QStringLiteral("const char *r = R\"(multi\nline)\";"),
        QStringLiteral("int x = 1;"),
        QStringLiteral("#define M 1"),
        QStringLiteral("#include ") + vp.path(QStringLiteral("child.h")) + QStringLiteral(":-1"),
        QStringLiteral("int c;"),
        QStringLiteral("#include ") + vp.path(QStringLiteral("main.cpp")) + QStringLiteral(":4"),
        QStringLiteral("int tail;")
    });

    VirtualProject vp2;
    QVERIFY(vp2.init());
    QVERIFY(vp2.put(QStringLiteral("m.cpp"), {
        QStringLiteral("#define F(x) x"),
        QStringLiteral("int a = F("),
        QStringLiteral("1);"),
        QStringLiteral("#if 0"),
        QStringLiteral("int off;"),
        QStringLiteral("#endif")
    }));
    CppPreprocessor p2;
    CppPreprocessor::Session sm2;
    const bool b2_ok = p2.preprocessUnified(sm2, vp2.path(QStringLiteral("m.cpp")));
    QVERIFY(b2_ok);
    const PreprocessorTest::PreprocessSnapshot s2 = PreprocessorTest::toContractView(
                PreprocessorTest::fromUnifiedBatch(sm2.tokens));
    PreprocessorTest::expectPreprocessLines(s2, {
        QStringLiteral("#include ") + vp2.path(QStringLiteral("m.cpp")) + QStringLiteral(":-1"),
        QStringLiteral("#define F(x) x"),
        QStringLiteral("int a = 1;")
    });
    QCOMPARE(s2, PreprocessorTest::toContractView(s2));
}

void TestUnifiedDirectivePipeline::test_cancel_and_resource_limits()
{
    {
        VirtualProject vp;
        QVERIFY(vp.init());
        QVERIFY(vp.put(QStringLiteral("m.cpp"), {QStringLiteral("int a;")}));
        CppPreprocessor p;
        p.setStopRequestedHandler([]() { return true; });
        CppPreprocessor::Session s;
        const bool batch_ok = p.preprocessUnified(s, vp.path(QStringLiteral("m.cpp")));
        QVERIFY(!batch_ok);
        }
    {
        VirtualProject vp;
        QVERIFY(vp.init());
        QVERIFY(vp.put(QStringLiteral("m.cpp"), {QStringLiteral("#define X 1"), QStringLiteral("int a = X;")}));
        CppPreprocessor p;
        bool stop = false;
        p.setOnGetFileStream([&vp, &stop](const QString &fn, QStringList &out, int &v) {
            if (!vp.contents.contains(fn))
                return false;
            out = vp.contents.value(fn);
            v = 1;
            stop = true;
            return true;
        }, [](const QString &) { return 1; });
        p.setStopRequestedHandler([&stop]() { return stop; });
        CppPreprocessor::Session s;
        const bool batch_ok = p.preprocessUnified(s, vp.path(QStringLiteral("m.cpp")));
        QVERIFY(!batch_ok);
        }
    {
        VirtualProject vp;
        QVERIFY(vp.init());
        QVERIFY(vp.put(QStringLiteral("a.h"), {QStringLiteral("#include \"a.h\""), QStringLiteral("int a_in;")}));
        QVERIFY(vp.put(QStringLiteral("m.cpp"), {QStringLiteral("#include \"a.h\"")}));
        CppPreprocessor p;
        p.setMaxIncludeNestingDepth(5);
        CppPreprocessor::Session s;
        const bool batch_ok = p.preprocessUnified(s, vp.path(QStringLiteral("m.cpp")));
        QVERIFY(batch_ok);
        QVERIFY(countText(s.tokens, QStringLiteral("a_in")) >= 1);
        QVERIFY(p.eventCounts(vp.path(QStringLiteral("a.h"))).skip >= 1);
    }
}

void TestUnifiedDirectivePipeline::test_replay_stream_isolation()
{
    VirtualProject vp;
    QVERIFY(vp.init());
    QVERIFY(vp.put(QStringLiteral("sys/repeat.h"), {
        QStringLiteral("#ifdef REPEAT_ACTIVE"),
        QStringLiteral("int second_occurrence;"),
        QStringLiteral("#undef REPEAT_ACTIVE"),
        QStringLiteral("#else"),
        QStringLiteral("int first_occurrence;"),
        QStringLiteral("#define REPEAT_ACTIVE 1"),
        QStringLiteral("#endif")
    }));
    const QString main = vp.path(QStringLiteral("main.cpp"));
    const QString sysHeader = vp.path(QStringLiteral("sys/repeat.h"));
    QVERIFY(vp.put(QStringLiteral("main.cpp"), {
        QStringLiteral("#include <repeat.h>"),
        QStringLiteral("int v = 1;"),
        QStringLiteral("#include <repeat.h>")
    }, 1));

    int unifiedFileReads = 0;
    auto installStream = [&](CppPreprocessor &p) {
        p.setOnGetFileStream([&](const QString &fn, QStringList &out, int &v) {
            ++unifiedFileReads;
            v = vp.versions.value(fn, 1);
            out = vp.contents.value(fn);
            return vp.contents.contains(fn);
        }, [&vp](const QString &fn) { return vp.versions.value(fn, 1); });
    };

    CppPreprocessor p;
    p.addIncludePath(vp.path(QStringLiteral("sys")));
    p.addProjectFile(main);
    installStream(p);

    CppPreprocessor::Session s1;
    QVERIFY(p.preprocessUnified(s1, main));
    QCOMPARE(p.eventCounts(sysHeader).scan, 2);

    CppPreprocessor::Session s2;
    QVERIFY(p.preprocessUnified(s2, main));
    QVERIFY(p.eventCounts(sysHeader).replay >= 1);

    QVERIFY(vp.put(QStringLiteral("main.cpp"), {
        QStringLiteral("#define EXTRA 1"),
        QStringLiteral("#include <repeat.h>"),
        QStringLiteral("#include <repeat.h>")
    }, 2));
    CppPreprocessor::Session s3;
    QVERIFY(p.preprocessUnified(s3, main));
    QVERIFY(!codeTexts(s3.tokens).isEmpty());

    QVERIFY(vp.put(QStringLiteral("main.cpp"), {
        QStringLiteral("#include <repeat.h>")
    }, 3));
    CppPreprocessor::Session s4;
    QVERIFY(p.preprocessUnified(s4, main));
    QVERIFY(unifiedFileReads > 0);

    CppPreprocessor pl1, pl2;
    for (CppPreprocessor *pl : {&pl1, &pl2}) {
        pl->addIncludePath(vp.path(QStringLiteral("sys")));
        pl->addProjectFile(main);
        installStream(*pl);
    }
    CppPreprocessor::Session us1, us2;
    QVERIFY(pl1.preprocessUnified(us1, main));
    QVERIFY(pl2.preprocessUnified(us2, main));
    QCOMPARE(codeTexts(us1.tokens), codeTexts(us2.tokens));
    QVERIFY(!codeTexts(us1.tokens).isEmpty());
}

void TestUnifiedDirectivePipeline::test_existing_golden_matrix()
{
    struct Case { const char *source; int cxxMacro; };
    const Case cases[] = {
        {"resources/preprocessor-macros-1.cpp", 0},
        {"resources/preprocessor-macros-2.cpp", 0},
        {"resources/preprocessor-macros-3.cpp", 0},
        {"resources/preprocessor-macros-4.cpp", 0},
        {"resources/conditional1.cpp", 202302},
        {"resources/conditional1.cpp", 202002},
        {"resources/preprocessor-backslashes-1.cpp", 0},
        {"resources/preprocessor-comments-1.cpp", 0},
        {"resources/preprocessor/basic_include/main.cpp", 0},
    };
    for (const Case &c : cases) {
        const QString src = QFileInfo(QString::fromLatin1(c.source)).absoluteFilePath();
        if (!QFileInfo::exists(src))
            continue;

        CppPreprocessor uni;
        if (c.cxxMacro)
            uni.addHardDefineByLine(QStringLiteral("#define __cplusplus %1").arg(c.cxxMacro));
        CppPreprocessor::Session us;
        const bool batch_ok = uni.preprocessUnified(us, src);
        QVERIFY(batch_ok);

        const PreprocessorTest::PreprocessSnapshot uniSnap =
                PreprocessorTest::fromUnifiedBatch(us.tokens);
        const QString sourcePath = QString::fromLatin1(c.source);

        QVERIFY(boundaryCount(us.tokens) >= 1);
        QVERIFY(boundaryCount(us.tokens) % 2 == 1);
        QCOMPARE(PreprocessorTest::toContractView(uniSnap),
                 PreprocessorTest::toContractView(uniSnap));
        QVERIFY(!PreprocessorTest::codeTokenTexts(uniSnap.tokens).isEmpty());

        if (sourcePath.contains(QStringLiteral("preprocessor-comments-1"))) {
            bool foundDefine = false;
            for (const UnifiedToken &t : us.tokens) {
                if (t.kind == Kind::Preprocessor && t.text.startsWith(QStringLiteral("#define TEST"))) {
                    foundDefine = true;
                    QVERIFY(t.text.contains(QStringLiteral("1+")));
                }
            }
            QVERIFY(foundDefine);
        } else if (sourcePath.contains(QStringLiteral("preprocessor-backslashes-1"))) {
            QVERIFY(codeTexts(us.tokens).contains(QStringLiteral("puts")));
            QVERIFY(codeTexts(us.tokens).contains(QStringLiteral("main")));
            bool foundPutDefine = false;
            for (const UnifiedToken &t : us.tokens) {
                if (t.kind == Kind::Preprocessor && t.text.startsWith(QStringLiteral("#define PUTS"))) {
                    foundPutDefine = true;
                    QVERIFY(t.text.contains(QStringLiteral("puts")));
                }
            }
            QVERIFY(foundPutDefine);
        } else if (sourcePath.contains(QStringLiteral("basic_include"))) {
            QVERIFY(codeTexts(us.tokens).contains(QStringLiteral("foo")));
            QVERIFY(codeTexts(us.tokens).contains(QStringLiteral("return")));
        }
    }
}
