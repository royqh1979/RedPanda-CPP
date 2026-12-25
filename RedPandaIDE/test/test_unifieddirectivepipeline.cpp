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
        if (t.kind != Kind::Whitespace && t.kind != Kind::Preprocessor && t.spelling.toString() == text)
            ++n;
    }
    return n;
}

QStringList codeTexts(const UnifiedTokenBatch &batch)
{
    QStringList result;
    for (const UnifiedToken &t : batch.buffer().tokens()) {
        if (t.kind != Kind::Whitespace && t.kind != Kind::Preprocessor)
            result.append(t.spelling.toString());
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
    auto batch = p.generateUnifiedBatch(session, vp.path(QStringLiteral("main.cpp")));
    QVERIFY(batch != nullptr);
    QVERIFY(batch->isFrozen());
    QVERIFY(session.result.isEmpty());

    const auto &dirs = batch->directives();
    QCOMPARE(dirs.size(), 3);
    QCOMPARE(dirs[0].kind, UnifiedDirective::Kind::Define);
    QCOMPARE(dirs[0].name, QStringLiteral("PI"));
    QCOMPARE(dirs[0].args, QString());
    QCOMPARE(dirs[0].value, QStringLiteral("3.14"));
    QCOMPARE(dirs[0].displayText, QStringLiteral("#define PI 3.14"));
    QCOMPARE(dirs[0].sourceLocation.position.line, 0);
    QVERIFY(dirs[0].sourceEndCh >= 0);

    QCOMPARE(dirs[1].name, QStringLiteral("ADD"));
    QCOMPARE(dirs[1].args, QStringLiteral("(a,b)"));
    QCOMPARE(dirs[1].value, QStringLiteral("a + b"));
    QCOMPARE(dirs[1].displayText, QStringLiteral("#define ADD(a,b) a + b"));

    QCOMPARE(dirs[2].kind, UnifiedDirective::Kind::Undef);
    QCOMPARE(dirs[2].name, QStringLiteral("PI"));
    QCOMPARE(dirs[2].displayText, QStringLiteral("#undef PI"));

    int preprocTokens = 0;
    for (const UnifiedToken &t : batch->buffer().tokens()) {
        if (t.kind != Kind::Preprocessor)
            continue;
        QCOMPARE(t.directiveIndex, preprocTokens);
        QCOMPARE(t.spelling.toString(), dirs.at(preprocTokens).displayText);
        ++preprocTokens;
    }
    QCOMPARE(preprocTokens, 3);

    const PreprocessorTest::PreprocessSnapshot snap =
            PreprocessorTest::fromUnifiedBatch(*batch);
    QCOMPARE(snap.layout.lines.value(0), QString());
    QCOMPARE(snap.layout.lines.value(1), QStringLiteral("#define PI 3.14"));
    QCOMPARE(snap.layout.lines.value(2), QStringLiteral("#define ADD(a,b) a + b"));
    QCOMPARE(snap.layout.lines.value(3), QStringLiteral("#undef PI"));
    QCOMPARE(snap.layout.lines.value(4), QStringLiteral(""));
    QCOMPARE(snap.layout.lines.value(5), QStringLiteral(""));
    QCOMPARE(snap.layout.lines.value(6), QStringLiteral(""));
    QCOMPARE(PreprocessorTest::codeTokenTexts(snap.tokens),
             QStringList({"int", "x", "=", "1", "+", "2", ";"}));
}

void TestUnifiedDirectivePipeline::test_header_name_angle_space_and_quote()
{
    QVERIFY(!readHeaderNameOperand({}).has_value());
    SourceManager sm;
    const SourceFileId id = sm.addFile(QStringLiteral("/tmp/t.cpp"), {QStringLiteral("<my dir/x.h>")});
    UnifiedSourceCursor cursor(sm, id);
    QVector<UnifiedToken> angleTokens;
    while (auto t = cursor.nextToken())
        angleTokens.append(*t);
    auto angle = readHeaderNameOperand(angleTokens);
    QVERIFY(angle.has_value());
    QVERIFY(angle->angle);
    QCOMPARE(angle->fileName, QStringLiteral("my dir/x.h"));

    SourceManager sm2;
    const SourceFileId id2 = sm2.addFile(QStringLiteral("/tmp/t2.cpp"), {QStringLiteral("\"a b.h\"u8suffix")});
    UnifiedSourceCursor cursor2(sm2, id2);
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
    auto batch = p.generateUnifiedBatch(s, vp.path(QStringLiteral("sub/main.cpp")));
    QVERIFY(batch);
    const QStringList ct = codeTexts(*batch);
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
    auto batch = p.generateUnifiedBatch(s, vp.path(QStringLiteral("main.cpp")));
    QVERIFY(batch);
    QVERIFY(codeTexts(*batch).contains(QStringLiteral("from_inc")));
    QVERIFY(codeTexts(*batch).contains(QStringLiteral("after")));
    QVERIFY(countText(batch->buffer().tokens(), QStringLiteral("H")) == 0);
    QVERIFY(countText(batch->buffer().tokens(), QStringLiteral("\"inc.h\"")) == 0);
    for (const UnifiedToken &t : batch->buffer().tokens()) {
        if (t.spelling.toString() == QStringLiteral("after"))
            QCOMPARE(t.effectiveLocation.position.line, 2);
    }
    QCOMPARE(batch->buffer().boundaries().size(), 3);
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
        auto batch = p.generateUnifiedBatch(s, vp.path(QStringLiteral("main.cpp")));
        QVERIFY(batch);
        const auto &bs = batch->buffer().boundaries();
        QCOMPARE(bs.size(), 3);
        QCOMPARE(bs[0].kind, UnifiedBoundaryKind::Enter);
        QCOMPARE(bs[0].targetLine, 0);
        QCOMPARE(bs[1].kind, UnifiedBoundaryKind::Enter);
        QCOMPARE(bs[1].targetLine, 0);
        QCOMPARE(bs[2].kind, UnifiedBoundaryKind::Return);
        QCOMPARE(bs[2].targetLine, 1);
        for (const UnifiedToken &t : batch->buffer().tokens()) {
            if (t.spelling.toString() == QStringLiteral("after_inc"))
                QCOMPARE(t.spellingLocation.position.line, 2);
        }
        const PreprocessorTest::TokenSnapshot tokens =
                PreprocessorTest::fromUnifiedBatch(*batch).tokens;
        QCOMPARE(PreprocessorTest::countWholeLineTokens(tokens, {"int", "after_inc", ";"}), 1);
        QVERIFY(!codeTexts(*batch).contains(QStringLiteral("\"inc.h\"")));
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
        auto batch = p.generateUnifiedBatch(s, vp.path(QStringLiteral("main.cpp")));
        QVERIFY(batch);
        const auto &bs = batch->buffer().boundaries();
        QCOMPARE(bs.size(), 3);
        QCOMPARE(bs[2].kind, UnifiedBoundaryKind::Return);
        QCOMPARE(bs[2].targetLine, 2);
        for (const UnifiedToken &t : batch->buffer().tokens()) {
            if (t.spelling.toString() == QStringLiteral("after_inc")) {
                QCOMPARE(t.spellingLocation.position.line, 3);
                QCOMPARE(t.effectiveLocation.position.line, 3);
            }
        }
        QVERIFY(!codeTexts(*batch).contains(QStringLiteral("H")));
        const PreprocessorTest::TokenSnapshot tokens =
                PreprocessorTest::fromUnifiedBatch(*batch).tokens;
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
        auto batch = p.generateUnifiedBatch(s, vp.path(QStringLiteral("main.cpp")));
        QVERIFY(batch);
        const QStringList ct = codeTexts(*batch);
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
        auto batch = p.generateUnifiedBatch(s, vp.path(QStringLiteral("main.cpp")));
        QVERIFY(batch);
        const QStringList ct = codeTexts(*batch);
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
        auto batch = p.generateUnifiedBatch(s, vpDef.path(QStringLiteral("d.cpp")));
        QVERIFY(batch);
        const QStringList ct = codeTexts(*batch);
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
        auto batch = p.generateUnifiedBatch(s, vp.path(QStringLiteral("u.cpp")));
        QVERIFY(batch);
        QVERIFY(codeTexts(*batch).contains(QStringLiteral("unclosed")));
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
    auto batch = p.generateUnifiedBatch(s, vp.path(QStringLiteral("main.cpp")));
    QVERIFY(batch);
    const QStringList ct = codeTexts(*batch);
    QVERIFY(!ct.contains(QStringLiteral("INACTIVE_DEF")));
    QVERIFY(!ct.contains(QStringLiteral("skipped")));
    QVERIFY(ct.contains(QStringLiteral("active")));
    QVERIFY(ct.contains(QStringLiteral("tail")));
    QCOMPARE(countText(batch->buffer().tokens(), QStringLiteral("3")), 2);
    for (const UnifiedDirective &d : batch->directives())
        QVERIFY(d.name != QStringLiteral("INACTIVE_DEF"));

    const PreprocessorTest::PreprocessSnapshot snap = PreprocessorTest::fromUnifiedBatch(*batch);
    QCOMPARE(snap.layout.lines.size(), 14);
    QCOMPARE(snap.layout.lines.at(0), QString());
    QCOMPARE(snap.layout.lines.at(1), QStringLiteral("#define F(x) x + x"));
    for (int row = 2; row <= 9; ++row)
        QCOMPARE(snap.layout.lines.at(row), QString());
    QCOMPARE(snap.layout.lines.at(10), QStringLiteral("int active = 3 + 3;"));
    QCOMPARE(snap.layout.lines.at(11), QString());
    QCOMPARE(snap.layout.lines.at(12), QString());
    QCOMPARE(snap.layout.lines.at(13), QStringLiteral("int tail;"));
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
    auto batch = p.generateUnifiedBatch(s, vp.path(QStringLiteral("main.cpp")));
    QVERIFY(batch);
    QCOMPARE(countText(batch->buffer().tokens(), QStringLiteral("guarded_once")), 1);
    QCOMPARE(countText(batch->buffer().tokens(), QStringLiteral("pragma_once_val")), 1);
    QCOMPARE(countText(batch->buffer().tokens(), QStringLiteral("unguarded_val")), 2);
    QCOMPARE(countText(batch->buffer().tokens(), QStringLiteral("not_guarded")), 2);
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
    auto b2 = p2.generateUnifiedBatch(s2, vp.path(QStringLiteral("ngmain.cpp")));
    QVERIFY(b2);
    QCOMPARE(countText(b2->buffer().tokens(), QStringLiteral("ng_value")), 1);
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
    auto batch = p.generateUnifiedBatch(s, vp.path(QStringLiteral("main.cpp")));
    QVERIFY(batch);
    const QStringList ct = codeTexts(*batch);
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
    auto b2 = p.generateUnifiedBatch(s2, vp.path(QStringLiteral("m2.cpp")));
    QVERIFY(b2);
    QVERIFY(codeTexts(*b2).contains(QStringLiteral("next_probe_ok")));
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
    auto batch = p.generateUnifiedBatch(s, vp.path(QStringLiteral("main.cpp")));
    QVERIFY(batch);
    const QStringList expected{"int", "a", ";", "int", "b", ";", "int", "c", ";",
                               "typedef", "int", "T", ";", "int", "d", ";"};
    QCOMPARE(codeTexts(*batch), expected);

    for (int i = 0; i < batch->buffer().size(); ++i) {
        const UnifiedToken &t = batch->buffer().at(i);
        if (t.kind == Kind::Operator && (t.spelling.toString() == "(" || t.spelling.toString() == "[")) {
            QVERIFY(t.matchIndex > i);
            QVERIFY(batch->buffer().at(t.matchIndex).kind == Kind::Operator);
            QVERIFY(t.matchIndex - i <= 3);
        }
        if (t.spelling.toString() == QStringLiteral("int") && i == 0)
            QVERIFY(t.atBol);
    }

    QVERIFY(vp.put(QStringLiteral("attr2.cpp"), {QStringLiteral("int alignas_value = alignas;")}));
    CppPreprocessor::Session s2;
    auto b2 = p.generateUnifiedBatch(s2, vp.path(QStringLiteral("attr2.cpp")));
    QVERIFY(b2);
    QVERIFY(codeTexts(*b2).contains(QStringLiteral("alignas")));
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
        auto batch = p.generateUnifiedBatch(s, vp.path(QStringLiteral("main.cpp")));
        QVERIFY(batch);
        int openIdx = -1;
        for (int i = 0; i < batch->buffer().size(); ++i)
            if (batch->buffer().at(i).spelling.toString() == QStringLiteral("{")) openIdx = i;
        QVERIFY(openIdx >= 0);
        const UnifiedToken &openTok = batch->buffer().at(openIdx);
        QVERIFY(batch->buffer().boundaryForToken(openTok.matchIndex) != nullptr);
        UnifiedTokenCursor cursor(batch->buffer());
        cursor.restore(UnifiedTokenCheckpoint{openIdx, 0});
        QCOMPARE(cursor.matchStatus(), UnifiedTokenCursor::MatchStatus::FileEnd);
        QCOMPARE(cursor.skipToMatch(), UnifiedTokenCursor::MatchStatus::FileEnd);
        QVERIFY(cursor.isFileBoundaryToken());
    }
    {
        QVERIFY(vp.put(QStringLiteral("main.cpp"), {QStringLiteral("#include \"a.h\""), QStringLiteral("}")}));
        CppPreprocessor p;
        CppPreprocessor::Session s;
        auto batch = p.generateUnifiedBatch(s, vp.path(QStringLiteral("main.cpp")));
        QVERIFY(batch);
        int openIdx = -1, closeIdx = -1;
        for (int i = 0; i < batch->buffer().size(); ++i) {
            if (batch->buffer().at(i).spelling.toString() == QStringLiteral("{")) openIdx = i;
            if (batch->buffer().at(i).spelling.toString() == QStringLiteral("}")) closeIdx = i;
        }
        QVERIFY(openIdx >= 0 && closeIdx > openIdx);
        UnifiedTokenCursor cursor(batch->buffer());
        cursor.restore(UnifiedTokenCheckpoint{openIdx, 0});
        QCOMPARE(cursor.matchStatus(), UnifiedTokenCursor::MatchStatus::CrossFile);
        QCOMPARE(cursor.skipToMatch(), UnifiedTokenCursor::MatchStatus::CrossFile);
        QVERIFY(cursor.isFileBoundaryToken());
        QCOMPARE(cursor.index(), batch->buffer().boundaryForToken(cursor.index())->tokenIndex);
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
    auto batch = p.generateUnifiedBatch(s, vp.path(QStringLiteral("main.cpp")));
    QVERIFY(batch);
    QVERIFY(batch->isFrozen());

    const int sourcesCount = batch->sources().fileCount();
    const int bufferSize = batch->buffer().size();
    const int directivesSize = batch->directives().size();
    const int layoutSize = batch->layoutLines().size();
    const int macroExpansions = UnifiedMacroEngine::macroExpansionCountForTest();
    const int fileCallbacksBefore = fileCallbacks;
    const auto countsMain = p.eventCounts(vp.path(QStringLiteral("main.cpp")));
    const auto countsInc = p.eventCounts(vp.path(QStringLiteral("inc.h")));

    UnifiedTokenCursor cursor(batch->buffer());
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

    QCOMPARE(batch->sources().fileCount(), sourcesCount);
    QCOMPARE(batch->buffer().size(), bufferSize);
    QCOMPARE(batch->directives().size(), directivesSize);
    QCOMPARE(batch->layoutLines().size(), layoutSize);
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
    auto b1 = p.generateUnifiedBatch(s1, vp.path(QStringLiteral("main.cpp")));
    QVERIFY(b1);
    QCOMPARE(p.eventCounts(vp.path(QStringLiteral("sys/sys.h"))).scan, 1);

    CppPreprocessor::Session s2;
    auto b2 = p.generateUnifiedBatch(s2, vp.path(QStringLiteral("main.cpp")));
    QVERIFY(b2);
    QCOMPARE(p.eventCounts(vp.path(QStringLiteral("sys/sys.h"))).scan, 1);
    QCOMPARE(p.eventCounts(vp.path(QStringLiteral("sys/sys.h"))).replay, 1);
    QCOMPARE(codeTexts(*b2), QStringList({"int", "root_val", "=", "7", ";"}));
    QVERIFY(b2->directives().isEmpty());
    QCOMPARE((b2)->buffer().boundaries().size(), 1);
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
        auto b1 = p.generateUnifiedBatch(first, vp.path(QStringLiteral("a.cpp")));
        QVERIFY(b1);
        QVERIFY(p.getDefine(first, QStringLiteral("INTERNAL_OUT")));
    }
    CppPreprocessor::Session second;
    auto b2 = p.generateUnifiedBatch(second, vp.path(QStringLiteral("b.cpp")));
    QVERIFY(b2);
    QCOMPARE(p.eventCounts(vp.path(QStringLiteral("internal.h"))).scan, 1);
    QCOMPARE(p.eventCounts(vp.path(QStringLiteral("internal.h"))).replay, 1);
    PDefine restored = p.getDefine(second, QStringLiteral("INTERNAL_OUT"));
    QVERIFY(restored);
    QCOMPARE(restored->value, QStringLiteral("1"));
    QCOMPARE(codeTexts(*b2), QStringList({"int", "replayed", "=", "1", ";"}));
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
        auto b1 = p.generateUnifiedBatch(s1, main);
        QVERIFY(b1);
        QCOMPARE(p.eventCounts(header).scan, 2);
        QVERIFY(p.findReplayRecord(header));
        QCOMPARE(p.findReplayRecord(header)->occurrenceCount(), 2);
        QCOMPARE(countText(b1->buffer().tokens(), QStringLiteral("first_occurrence")), 1);
        QCOMPARE(countText(b1->buffer().tokens(), QStringLiteral("second_occurrence")), 1);
        QVERIFY(!p.getDefine(s1, QStringLiteral("REPEAT_ACTIVE")));
    }
    {
        CppPreprocessor::Session s2;
        auto b2 = p.generateUnifiedBatch(s2, main);
        QVERIFY(b2);
        QCOMPARE(p.eventCounts(header).scan, 2);
        QCOMPARE(p.eventCounts(header).replay, 2);
        QCOMPARE(countText(b2->buffer().tokens(), QStringLiteral("first_occurrence")), 0);
        QCOMPARE(countText(b2->buffer().tokens(), QStringLiteral("second_occurrence")), 0);
        QVERIFY(!p.getDefine(s2, QStringLiteral("REPEAT_ACTIVE")));
        QVERIFY(s2.replayedFiles.contains(header));
        QVERIFY(s2.result.isEmpty());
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
            auto b1 = p.generateUnifiedBatch(s1, main);
            QVERIFY(b1);
            QCOMPARE(p.eventCounts(header).scan, 2);
        }
        QVERIFY(vp.put(QStringLiteral("main.cpp"), {
            QStringLiteral("#define EXTERNAL_VALUE 1"),
            QStringLiteral("#include <repeat.h>"),
            QStringLiteral("#include <repeat.h>")
        }, 2));
        CppPreprocessor::Session s2;
        auto b2 = p.generateUnifiedBatch(s2, main);
        QVERIFY(b2);
        QVERIFY(b2->isFrozen());
        QCOMPARE(p.eventCounts(header).scan, 4);
        QCOMPARE(p.eventCounts(header).replay, 0);
        QCOMPARE(p.eventCounts(header).invalidate, 1);
        QCOMPARE(countText(b2->buffer().tokens(), QStringLiteral("first_occurrence")), 1);
        QCOMPARE(countText(b2->buffer().tokens(), QStringLiteral("second_occurrence")), 1);
        QVERIFY(!p.getDefine(s2, QStringLiteral("REPEAT_ACTIVE")));
        QCOMPARE((b2)->buffer().boundaries().size(), 5);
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
            auto b1 = p.generateUnifiedBatch(s1, main);
            QVERIFY(b1);
            QCOMPARE(p.eventCounts(header).scan, 2);
        }
        QVERIFY(vp.put(QStringLiteral("main.cpp"), {QStringLiteral("#include <repeat.h>")}, 2));
        CppPreprocessor::Session s2;
        auto b2 = p.generateUnifiedBatch(s2, main);
        QVERIFY(b2);
        QCOMPARE(p.eventCounts(header).scan, 3);
        QCOMPARE(p.eventCounts(header).replay, 1);
        QCOMPARE(p.eventCounts(header).invalidate, 1);
        QCOMPARE(p.findReplayRecord(header)->occurrenceCount(), 1);
        QCOMPARE(countText(b2->buffer().tokens(), QStringLiteral("first_occurrence")), 1);
        QCOMPARE(countText(b2->buffer().tokens(), QStringLiteral("second_occurrence")), 0);
        QCOMPARE((b2)->buffer().boundaries().size(), 3);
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
        auto b1 = p.generateUnifiedBatch(s1, vp.path(QStringLiteral("main.cpp")));
        QVERIFY(b1);
        CppPreprocessor::Session s2;
        auto b2 = p.generateUnifiedBatch(s2, vp.path(QStringLiteral("main.cpp")));
        QVERIFY(b2);
        QCOMPARE((b2)->buffer().boundaries().size(), 1);
        int openIdx = -1;
        for (int i = 0; i < b2->buffer().size(); ++i)
            if (b2->buffer().at(i).spelling.toString() == QStringLiteral("{")) openIdx = i;
        QVERIFY(openIdx >= 0);
        QCOMPARE(b2->buffer().at(openIdx).matchIndex, b2->buffer().size());
        UnifiedTokenCursor cursor(b2->buffer());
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
        auto b1 = p.generateUnifiedBatch(s1, vp.path(QStringLiteral("main.cpp")));
        QVERIFY(b1);
        CppPreprocessor::Session s2;
        auto b2 = p.generateUnifiedBatch(s2, vp.path(QStringLiteral("main.cpp")));
        QVERIFY(b2);
        QCOMPARE((b2)->buffer().boundaries().size(), 3);
        int openIdx = -1;
        for (int i = 0; i < b2->buffer().size(); ++i)
            if (b2->buffer().at(i).spelling.toString() == QStringLiteral("{")) openIdx = i;
        QVERIFY(openIdx >= 0);
        const int match = b2->buffer().at(openIdx).matchIndex;
        QVERIFY(b2->buffer().boundaryForToken(match) != nullptr);
        UnifiedTokenCursor cursor(b2->buffer());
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
        auto runPair = [&](const QStringList &roots, bool useUnified) -> CppPreprocessor::EventCounts {
            CppPreprocessor p;
            CppPreprocessor::Session s;
            p.addIncludePath(dir);
            p.addProjectFile(dir + QStringLiteral("/a4.cpp"));
            p.addProjectFile(dir + QStringLiteral("/b4.cpp"));
            p.addProjectFile(dir + QStringLiteral("/b5.cpp"));
            for (const QString &r : roots) {
                if (useUnified) {
                    auto b = p.generateUnifiedBatch(s, r);
                    if (!b) return CppPreprocessor::EventCounts();
                } else {
                    p.preprocess(s, r);
                }
            }
            return p.eventCounts(dir + QStringLiteral("/config3.h"));
        };
        const QString a4 = dir + QStringLiteral("/a4.cpp");
        const QString b4 = dir + QStringLiteral("/b4.cpp");
        const QString b5 = dir + QStringLiteral("/b5.cpp");
        const auto legacyStable = runPair({a4, b4}, false);
        const auto unifiedStable = runPair({a4, b4}, true);
        QCOMPARE(unifiedStable.scan, legacyStable.scan);
        QCOMPARE(unifiedStable.replay, legacyStable.replay);
        QCOMPARE(unifiedStable.skip, legacyStable.skip);
        QCOMPARE(unifiedStable.invalidate, legacyStable.invalidate);
        QCOMPARE(unifiedStable.replay, 1);

        const auto legacyMiss = runPair({a4, b5}, false);
        const auto unifiedMiss = runPair({a4, b5}, true);
        QCOMPARE(unifiedMiss.scan, legacyMiss.scan);
        QCOMPARE(unifiedMiss.replay, legacyMiss.replay);
        QCOMPARE(unifiedMiss.invalidate, legacyMiss.invalidate);
        QVERIFY(unifiedMiss.invalidate >= 1);
    }

    VirtualProject vp;
    QVERIFY(vp.init());
    QVERIFY(vp.put(QStringLiteral("once.h"), {QStringLiteral("#pragma once"), QStringLiteral("int o;")}));
    QVERIFY(vp.put(QStringLiteral("m.cpp"), {QStringLiteral("#include <once.h>"), QStringLiteral("#include <once.h>")}));
    CppPreprocessor pu;
    pu.addIncludePath(vp.dir.path());
    vp.attach(pu);
    CppPreprocessor::Session su1, su2;
    auto u1 = pu.generateUnifiedBatch(su1, vp.path(QStringLiteral("m.cpp")));
    QVERIFY(u1);
    auto u2 = pu.generateUnifiedBatch(su2, vp.path(QStringLiteral("m.cpp")));
    QVERIFY(u2);

    CppPreprocessor pl;
    pl.addIncludePath(vp.dir.path());
    vp.attach(pl);
    CppPreprocessor::Session sl1, sl2;
    pl.preprocess(sl1, vp.path(QStringLiteral("m.cpp")));
    pl.preprocess(sl2, vp.path(QStringLiteral("m.cpp")));
    const auto cu = pu.eventCounts(vp.path(QStringLiteral("once.h")));
    const auto cl = pl.eventCounts(vp.path(QStringLiteral("once.h")));
    QCOMPARE(cu.scan, cl.scan);
    QCOMPARE(cu.replay, cl.replay);
    QCOMPARE(cu.skip, cl.skip);
    QCOMPARE(cu.invalidate, cl.invalidate);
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
    auto batch = p.generateUnifiedBatch(uniSession, vp.path(QStringLiteral("main.cpp")));
    QVERIFY(batch);
    CppPreprocessor pl;
    CppPreprocessor::Session sl;
    pl.preprocess(sl, vp.path(QStringLiteral("main.cpp")));

    const PreprocessorTest::PreprocessSnapshot uniSnap = PreprocessorTest::fromUnifiedBatch(*batch);
    QCOMPARE(uniSnap.layout.lines.size(), 9);
    QCOMPARE(uniSnap.layout.lines.at(0), QString());
    QCOMPARE(uniSnap.layout.lines.at(1), QStringLiteral("  const char *r = R\"(multi"));
    QCOMPARE(uniSnap.layout.lines.at(2), QStringLiteral("line)\";  "));
    QCOMPARE(uniSnap.layout.lines.at(3), QStringLiteral("  int\t x  =  1;  "));
    QCOMPARE(uniSnap.layout.lines.at(4), QStringLiteral("#define M 1"));
    QCOMPARE(uniSnap.layout.lines.at(5), QString());

    QVector<int> boundaryLayoutIndices;
    const auto &bl = batch->layoutLines();
    QCOMPARE(bl.at(0).kind, UnifiedLayoutKind::Boundary);
    QCOMPARE(bl.at(1).kind, UnifiedLayoutKind::Code);
    QCOMPARE(bl.at(2).kind, UnifiedLayoutKind::Code);
    QCOMPARE(bl.at(3).kind, UnifiedLayoutKind::Code);
    QCOMPARE(bl.at(4).kind, UnifiedLayoutKind::Directive);
    for (int i = 0; i < bl.size(); ++i) {
        if (bl.at(i).kind == UnifiedLayoutKind::Boundary) {
            boundaryLayoutIndices.append(i);
            QCOMPARE(bl.at(i).payloadIndex, boundaryLayoutIndices.size() - 1);
            QCOMPARE(uniSnap.layout.lines.at(i), QString());
        }
    }
    QCOMPARE(boundaryLayoutIndices.size(), batch->buffer().boundaries().size());
    int lastTokenIndex = -1;
    for (const UnifiedFileBoundary &b : batch->buffer().boundaries()) {
        QVERIFY(b.tokenIndex > lastTokenIndex);
        lastTokenIndex = b.tokenIndex;
    }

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
    auto b2 = p2.generateUnifiedBatch(sm2, vp2.path(QStringLiteral("m.cpp")));
    QVERIFY(b2);
    const PreprocessorTest::PreprocessSnapshot s2 = PreprocessorTest::toContractView(
                PreprocessorTest::fromUnifiedBatch(*b2));
    QCOMPARE(s2.layout.lines.size(), 7);
    QCOMPARE(s2.layout.lines.at(0), QString());
    QCOMPARE(s2.layout.lines.at(1), QStringLiteral("#define F(x) x"));
    QCOMPARE(s2.layout.lines.at(2), QStringLiteral("int a = 1;"));
    QCOMPARE(s2.layout.lines.at(3), QString());
    QCOMPARE(s2.layout.lines.at(4), QString());
    QCOMPARE(s2.layout.lines.at(5), QString());
    QCOMPARE(s2.layout.lines.at(6), QString());

    const PreprocessorTest::PreprocessSnapshot legacySnap = PreprocessorTest::fromLegacyResult(sl.result);
    const PreprocessorTest::PreprocessSnapshot cv1 = PreprocessorTest::toContractView(legacySnap);
    const PreprocessorTest::PreprocessSnapshot cv2 = PreprocessorTest::toContractView(cv1);
    QVERIFY(cv1 == cv2);

    // Leading and inter-directive whitespace-only lines preserve trailing trivia verbatim.
    VirtualProject vpGap;
    QVERIFY(vpGap.init());
    QVERIFY(vpGap.put(QStringLiteral("gap.cpp"), {
        QStringLiteral(" \t "),
        QString(),
        QStringLiteral("#if 1"),
        QStringLiteral(" \t"),
        QStringLiteral("int x;"),
        QString()
    }));
    CppPreprocessor pGapU, pGapL;
    CppPreprocessor::Session sGapU, sGapL;
    auto bGap = pGapU.generateUnifiedBatch(sGapU, vpGap.path(QStringLiteral("gap.cpp")));
    QVERIFY(bGap);
    pGapL.preprocess(sGapL, vpGap.path(QStringLiteral("gap.cpp")));
    const PreprocessorTest::LayoutSnapshot uGap =
            PreprocessorTest::fromUnifiedBatch(*bGap).layout;
    const PreprocessorTest::LayoutSnapshot lGap =
            PreprocessorTest::toContractView(PreprocessorTest::fromLegacyResult(sGapL.result)).layout;
    QCOMPARE(uGap.lines, lGap.lines);
    QVERIFY(uGap.lines.at(1) == QStringLiteral(" \t "));
    QVERIFY(uGap.lines.at(4) == QStringLiteral(" \t"));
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
        auto batch = p.generateUnifiedBatch(s, vp.path(QStringLiteral("m.cpp")));
        QVERIFY(batch == nullptr);
        QVERIFY(s.result.isEmpty());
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
        auto batch = p.generateUnifiedBatch(s, vp.path(QStringLiteral("m.cpp")));
        QVERIFY(batch == nullptr);
        QVERIFY(s.result.isEmpty());
    }
    {
        VirtualProject vp;
        QVERIFY(vp.init());
        QVERIFY(vp.put(QStringLiteral("a.h"), {QStringLiteral("#include \"a.h\""), QStringLiteral("int a_in;")}));
        QVERIFY(vp.put(QStringLiteral("m.cpp"), {QStringLiteral("#include \"a.h\"")}));
        CppPreprocessor p;
        p.setMaxIncludeNestingDepth(5);
        CppPreprocessor::Session s;
        auto batch = p.generateUnifiedBatch(s, vp.path(QStringLiteral("m.cpp")));
        QVERIFY(batch);
        QVERIFY(countText(batch->buffer().tokens(), QStringLiteral("a_in")) >= 1);
        QVERIFY(p.eventCounts(vp.path(QStringLiteral("a.h"))).skip >= 1);
    }
}

void TestUnifiedDirectivePipeline::test_legacy_text_isolation()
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

    CppPreprocessor::Session *activeSession = nullptr;
    int dirtyReadsDuringUnified = 0;
    int unifiedFileReads = 0;
    auto installStream = [&](CppPreprocessor &p) {
        p.setOnGetFileStream([&](const QString &fn, QStringList &out, int &v) {
            ++unifiedFileReads;
            if (activeSession && !activeSession->result.isEmpty())
                ++dirtyReadsDuringUnified;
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
    activeSession = &s1;
    auto b1 = p.generateUnifiedBatch(s1, main);
    QVERIFY(b1);
    QVERIFY(s1.result.isEmpty());
    QCOMPARE(p.eventCounts(sysHeader).scan, 2);

    // Replay-hit pass.
    CppPreprocessor::Session s2;
    activeSession = &s2;
    auto b2 = p.generateUnifiedBatch(s2, main);
    QVERIFY(b2);
    QVERIFY(s2.result.isEmpty());
    QVERIFY(p.eventCounts(sysHeader).replay >= 1);

    // Mismatch restart pass (adds user macro before includes -> replay userMacros mismatch).
    QVERIFY(vp.put(QStringLiteral("main.cpp"), {
        QStringLiteral("#define EXTRA 1"),
        QStringLiteral("#include <repeat.h>"),
        QStringLiteral("#include <repeat.h>")
    }, 2));
    CppPreprocessor::Session s3;
    activeSession = &s3;
    auto b3 = p.generateUnifiedBatch(s3, main);
    QVERIFY(b3);
    QVERIFY(b3->isFrozen());
    QVERIFY(s3.result.isEmpty());

    // Removed-occurrence restart pass (only one include remains).
    QVERIFY(vp.put(QStringLiteral("main.cpp"), {
        QStringLiteral("#include <repeat.h>")
    }, 3));
    CppPreprocessor::Session s4;
    activeSession = &s4;
    auto b4 = p.generateUnifiedBatch(s4, main);
    QVERIFY(b4);
    QVERIFY(b4->isFrozen());
    QVERIFY(s4.result.isEmpty());
    QCOMPARE(dirtyReadsDuringUnified, 0);
    QVERIFY(unifiedFileReads > 0);

    // Same Legacy callback fixture produces non-empty identical result on repeat runs.
    CppPreprocessor pl1, pl2;
    for (CppPreprocessor *pl : {&pl1, &pl2}) {
        pl->addIncludePath(vp.path(QStringLiteral("sys")));
        pl->addProjectFile(main);
        installStream(*pl);
    }
    activeSession = nullptr;
    CppPreprocessor::Session ls1, ls2;
    pl1.preprocess(ls1, main);
    pl2.preprocess(ls2, main);
    QVERIFY(!ls1.result.isEmpty());
    QCOMPARE(ls1.result, ls2.result);
    QVERIFY(ls1.result.first().startsWith(QStringLiteral("#include ")));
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

        CppPreprocessor legacy;
        if (c.cxxMacro)
            legacy.addHardDefineByLine(QStringLiteral("#define __cplusplus %1").arg(c.cxxMacro));
        CppPreprocessor::Session ls;
        legacy.preprocess(ls, src);
        QVERIFY(!ls.result.isEmpty());

        CppPreprocessor uni;
        if (c.cxxMacro)
            uni.addHardDefineByLine(QStringLiteral("#define __cplusplus %1").arg(c.cxxMacro));
        CppPreprocessor::Session us;
        auto batch = uni.generateUnifiedBatch(us, src);
        QVERIFY(batch != nullptr);

        // Legacy layout replaces #include lines with "" via toContractView; compare layout lines.
        const PreprocessorTest::PreprocessSnapshot legacySnap =
                PreprocessorTest::toContractView(PreprocessorTest::fromLegacyResult(ls.result));
        const PreprocessorTest::PreprocessSnapshot uniSnap =
                PreprocessorTest::toContractView(PreprocessorTest::fromUnifiedBatch(*batch));
        const QString sourcePath = QString::fromLatin1(c.source);
        if (!sourcePath.contains(QStringLiteral("backslashes"))) {
            QCOMPARE(uniSnap.layout.lines, legacySnap.layout.lines);
        } else {
            // Contract for spliced/multi-line-comment fixtures (see design §7.4):
            // all non-blank content rows right-trimmed and all tokens/boundaries match.
            const auto contentRows = [](const QStringList &rows) {
                QStringList out;
                for (QString r : rows) {
                    if (r.trimmed().isEmpty())
                        continue;
                    while (!r.isEmpty() && (r.endsWith(QLatin1Char(' ')) || r.endsWith(QLatin1Char('\t'))))
                        r.chop(1);
                    out.append(r);
                }
                return out;
            };
            QCOMPARE(contentRows(uniSnap.layout.lines), contentRows(legacySnap.layout.lines));
        }

        QStringList uniTokens, legacyTokens;
        for (const auto &t : uniSnap.tokens)
            if (t.kind != Kind::Whitespace)
                uniTokens.append(t.text);
        for (const auto &t : legacySnap.tokens)
            if (t.kind != Kind::Whitespace)
                legacyTokens.append(t.text);
        QCOMPARE(uniTokens, legacyTokens);
        QCOMPARE(PreprocessorTest::codeTokenTexts(uniSnap.tokens),
                 PreprocessorTest::codeTokenTexts(legacySnap.tokens));

        if (sourcePath.contains(QStringLiteral("preprocessor-comments-1"))) {
            bool foundDefine = false;
            for (const UnifiedDirective &d : batch->directives()) {
                if (d.kind == UnifiedDirective::Kind::Define && d.name == QStringLiteral("TEST")) {
                    foundDefine = true;
                    QCOMPARE(d.displayText, QStringLiteral("#define TEST 1+ "));
                }
            }
            QVERIFY(foundDefine);
        } else if (sourcePath.contains(QStringLiteral("preprocessor-backslashes-1"))) {
            int legacyBoundaryCount = 0;
            for (const auto &t : legacySnap.tokens)
                if (t.kind == Kind::Whitespace)
                    ++legacyBoundaryCount;
            QCOMPARE(batch->buffer().boundaries().size(), legacyBoundaryCount);
            int layoutBoundaryCount = 0;
            for (const UnifiedLayoutLine &l : batch->layoutLines())
                if (l.kind == UnifiedLayoutKind::Boundary)
                    ++layoutBoundaryCount;
            QCOMPARE(layoutBoundaryCount, legacyBoundaryCount);
            QVERIFY(codeTexts(*batch).contains(QStringLiteral("puts")));
            QVERIFY(uniSnap.layout.lines.contains(QStringLiteral("int main(void)")));
            QVERIFY(uniSnap.layout.lines.contains(QStringLiteral(");")));
            bool foundPutDefine = false;
            for (const UnifiedDirective &d : batch->directives()) {
                if (d.kind == UnifiedDirective::Kind::Define && d.name == QStringLiteral("PUTS")) {
                    foundPutDefine = true;
                    QCOMPARE(d.displayText, QStringLiteral("#define PUTS puts"));
                }
            }
            QVERIFY(foundPutDefine);
        } else if (sourcePath.contains(QStringLiteral("basic_include"))) {
            QVERIFY(codeTexts(*batch).contains(QStringLiteral("foo")));
            QVERIFY(uniSnap.layout.lines.contains(QStringLiteral("int foo() { return 42; }")));
        }
    }
}
