#include <QTest>
#include <QCoreApplication>
#include <QApplication>
#include <QClipboard>
#include <QSignalSpy>
#include <atomic>
#include <thread>
#include <QThread>

#include "test_qsynedit_cpp.h"
#include "test_utils.h"
#include "qsynedit/qsynedit.h"
#include "qsynedit/document.h"
#include "qsynedit/syntaxer/cpp.h"
#include "qsynedit/syntaxer/textfile.h"
#include "qsynedit/formatter/cppformatter.h"

namespace QSynedit {

namespace {

struct TokenQueryCounters {
    std::atomic<int> instances{0};
    std::atomic<int> nextCalls{0};
};

class CountingCppSyntaxer : public CppSyntaxer
{
public:
    explicit CountingCppSyntaxer(const std::shared_ptr<TokenQueryCounters> &c)
        : mCounters(c) {}
    PSyntaxer createInstance() const override
    {
        if (QThread::currentThread() == QCoreApplication::instance()->thread())
            ++mCounters->instances;
        return std::make_shared<CountingCppSyntaxer>(mCounters, true);
    }
    void next() override
    {
        if (mIsClone && QThread::currentThread() == QCoreApplication::instance()->thread())
            ++mCounters->nextCalls;
        CppSyntaxer::next();
    }
    CountingCppSyntaxer(const std::shared_ptr<TokenQueryCounters> &c, bool isClone)
        : mCounters(c), mIsClone(isClone) {}
private:
    std::shared_ptr<TokenQueryCounters> mCounters;
    bool mIsClone = false;
};

struct ExpectedTokenInfo {
    bool found = false;
    QString token;
    int start = -1;
    PTokenAttribute attr;
    TokenType type = TokenType::Default;
    PSyntaxState state;
};

ExpectedTokenInfo referenceTokenAt(const PDocument &doc, int line, int ch, const PSyntaxer &syn)
{
    ExpectedTokenInfo r;
    const QString lineText = doc->getLine(line);
    if (line < 0 || line >= doc->count() || ch < 0 || ch >= lineText.length())
        return r;
    syn->resetState();
    if (line > 0)
        syn->setState(doc->getSyntaxState(line - 1));
    syn->setLine(line, lineText, doc->getLineSeq(line));
    while (!syn->eol()) {
        const int start = syn->getTokenPos();
        const QString t = syn->getToken();
        if (ch >= start && ch < start + t.length()) {
            r.found = true;
            r.token = t;
            r.start = start;
            r.attr = syn->getTokenAttribute();
            r.type = syn->getTokenType();
            r.state = syn->getState();
            return r;
        }
        syn->next();
    }
    return r;
}

} // namespace

void TestQSyneditCpp::test_get_token_attr_matches_uncached()
{
    const QStringList lines = {
        QStringLiteral("/* open comment"),
        QStringLiteral("   still ( in [ comment ] )"),
        QStringLiteral("*/ int x = 0xff; float y = 1.5f;"),
        QStringLiteral("const char *s = \"a\\nb\"; char c = '\\'';"),
        QStringLiteral("const char *r = R\"tag(a(b)c)tag\";"),
        QStringLiteral("int main() { return arr[2] + f(x); }"),
        QStringLiteral(""),
    };

    {
        auto counters = std::make_shared<TokenQueryCounters>();
        QSynEdit editor;
        editor.document()->setSyntaxer(std::make_shared<CountingCppSyntaxer>(counters));
        editor.document()->setContents(lines);
        PSyntaxer refSyn = std::make_shared<CppSyntaxer>();

        for (int line = 0; line < lines.size(); ++line) {
            const int len = lines.at(line).size();
            for (int ch = -1; ch <= len + 1; ++ch) {
                const CharPos pos{ch, line};
                const ExpectedTokenInfo exp = referenceTokenAt(editor.document(), line, ch, refSyn);

                QString token;
                PTokenAttribute attr;
                TokenType type = TokenType::Default;
                const bool found1 = editor.getTokenAttr(pos, token, attr, &type);
                QCOMPARE(found1, exp.found);
                if (exp.found) {
                    QCOMPARE(token, exp.token);
                    QCOMPARE(type, exp.type);
                    QCOMPARE(bool(attr), bool(exp.attr));
                    if (exp.attr && attr)
                        QCOMPARE(attr->name(), exp.attr->name());
                } else {
                    QCOMPARE(token, QString());
                    QVERIFY(!attr);
                }

                int start = -123;
                PSyntaxState state;
                const bool found2 = editor.getTokenAttr(pos, token, start, attr, state, &type);
                QCOMPARE(found2, exp.found);
                if (exp.found) {
                    QCOMPARE(start, exp.start);
                    QCOMPARE(token, exp.token);
                    QCOMPARE(state->state, exp.state->state);
                    const CppSyntaxer *cs = static_cast<const CppSyntaxer *>(editor.syntaxer().get());
                    QVERIFY(cs != nullptr);
                    QCOMPARE(editor.syntaxer()->isCommentNotFinished(state),
                             editor.syntaxer()->isCommentNotFinished(exp.state));
                }

                int start3 = -1;
                PTokenAttribute attr3;
                const bool found3 = editor.getTokenAttr(pos, token, start3, attr3, &type);
                QCOMPARE(found3, exp.found);
                const bool found4 = editor.getTokenAttr(pos, token, attr, &type);
                QCOMPARE(found4, exp.found);
            }
        }

        counters->instances = 0;
        counters->nextCalls = 0;
        QString token;
        PTokenAttribute attr;
        for (int i = 0; i < 200; ++i) {
            QVERIFY(editor.getTokenAttr(CharPos{5, 5}, token, attr, nullptr));
        }
        QCOMPARE(counters->instances.load(), 0);
        QCOMPARE(counters->nextCalls.load(), 0);
    }

    {
        QSynEdit textEdit;
        textEdit.setSyntaxer(std::make_shared<TextSyntaxer>());
        const QStringList textLines{QStringLiteral("alpha beta, gamma: delta"),
                                    QStringLiteral("second line with (braces) and 123")};
        textEdit.document()->setContents(textLines);
        PSyntaxer refText = std::make_shared<TextSyntaxer>();
        for (int line = 0; line < textLines.size(); ++line) {
            for (int ch = 0; ch < textLines.at(line).size(); ++ch) {
                ExpectedTokenInfo exp = referenceTokenAt(textEdit.document(), line, ch, refText);
                QString token;
                PTokenAttribute attr;
                TokenType type = TokenType::Default;
                const bool found = textEdit.getTokenAttr(CharPos{ch, line}, token, attr, &type);
                QCOMPARE(found, exp.found);
                if (found) {
                    QCOMPARE(token, exp.token);
                    QCOMPARE(type, exp.type);
                }
            }
        }
    }

    {
        QSynEdit mtEditor;
        mtEditor.setSyntaxer(std::make_shared<CppSyntaxer>());
        QStringList bigLines;
        for (int i = 0; i < 200; ++i)
            bigLines << QStringLiteral("int value_%1 = compute(a, b[3]) + f(1, 2); // line").arg(i);
        PDocument doc = std::make_shared<Document>();
        doc->setContents(bigLines);
        doc->setSyntaxer(std::make_shared<CppSyntaxer>());
        mtEditor.setDocument(doc);

        std::vector<std::thread> workers;
        for (int w = 0; w < 4; ++w) {
            workers.emplace_back([&mtEditor]() {
                QString token;
                PTokenAttribute attr;
                TokenType type = TokenType::Default;
                PSyntaxState state;
                for (int i = 0; i < 300; ++i) {
                    const int line = (i * 17) % 200;
                    const int ch = (i * 7) % 35;
                    mtEditor.getTokenAttr(CharPos{ch, line}, token, attr, &type);
                    mtEditor.getTokenAttr(CharPos{ch, line}, token, attr, state, &type);
                }
            });
        }
        for (int i = 0; i < 120; ++i) {
            doc->putLine(i % 180 + 5, QStringLiteral("float changed_%1 = x * 2.0;").arg(i), true);
        }
        for (auto &t : workers)
            t.join();
    }
}

void TestQSyneditCpp::initTestCase()
{
    mEdit = std::make_shared<QSynEdit>();
    QSynedit::EditorOptions options = QSynedit::EditorOption::AltSetsColumnMode
            | QSynedit::EditorOption::DragDropEditing | QSynedit::EditorOption::DropFiles
            | QSynedit::EditorOption::EnhanceHomeKey | QSynedit::EditorOption::EnhanceEndKey
            | QSynedit::EditorOption::RightMouseMovesCursor
            | QSynedit::EditorOption::TabIndent
            | QSynedit::EditorOption::GroupUndo
            | QSynedit::EditorOption::AutoIndent
            | QSynedit::EditorOption::SelectWordByDblClick;
    mDefaultOptions = options;
    mEdit->setOptions(options);
    mEdit->setSyntaxer(std::make_shared<CppSyntaxer>());
    mEdit->setFormatter(std::make_shared<CppFormatter>());

    QFont defaultFont;
    defaultFont.setFamily(defaultMonoFont());
    defaultFont.setPointSize(14);
    mEdit->setFont(defaultFont);

    connectEditSignals();
}

void TestQSyneditCpp::cleanup()
{
    mEdit->setOptions(mDefaultOptions);
    mEdit->setTabSize(4);
    QFont defaultFont;
    defaultFont.setFamily(defaultMonoFont());
    defaultFont.setPointSize(14);
    mEdit->setFont(defaultFont);
    mEdit->setInsertMode(true);
    mEdit->setReadOnly(false);
    mEdit->setActiveSelectionMode(SelectionMode::Normal);
    mEdit->setIndentStyle(IndentStyleType::Tab, 4);
}

void TestQSyneditCpp::loadDemoFile()
{
    QByteArray encoding;
    mEdit->loadFromFile("resources/queue1.cpp",ENCODING_AUTO_DETECT,encoding);

    clearSignalDatas();
}

void TestQSyneditCpp::test_multi_line_modified_status()
{
    clearContent();
    mEdit->setSelText("int a;\nint b;\nint c;");
    QList<StatusChanges> seen;
    QObject signalContext;
    connect(mEdit.get(), &QSynEdit::statusChanged, &signalContext,
            [&](StatusChanges changes) { seen.append(changes); });
    seen.clear();

    mEdit->replaceLine(0, "int single;");
    for (StatusChanges changes : seen)
        QVERIFY(!changes.testFlag(StatusChange::MultiLineModified));
    seen.clear();

    mEdit->beginEditing();
    mEdit->replaceLine(0, "int batch0;");
    mEdit->replaceLine(1, "int batch1;");
    mEdit->endEditing();
    bool multiFlagSeen = false;
    for (StatusChanges changes : seen)
        multiFlagSeen = multiFlagSeen || changes.testFlag(StatusChange::MultiLineModified);
    QVERIFY(multiFlagSeen);
    seen.clear();

    mEdit->setCaretPos(CharPos{1, 2});
    for (StatusChanges changes : seen)
        QVERIFY(!changes.testFlag(StatusChange::MultiLineModified));
    seen.clear();

    mEdit->setCaretAndSelection(CharPos{2, 2}, CharPos{0, 0}, CharPos{4, 2});
    mEdit->toggleComment();
    QVERIFY(mEdit->lineText(0).startsWith("//"));
    QVERIFY(mEdit->lineText(1).startsWith("//"));
    bool commentFlagSeen = false;
    for (StatusChanges changes : seen)
        commentFlagSeen = commentFlagSeen || changes.testFlag(StatusChange::MultiLineModified);
    QVERIFY(commentFlagSeen);
    clearContent();
}

void TestQSyneditCpp::test_next_char()
{

}

void TestQSyneditCpp::test_get_token_data()
{
    QTest::addColumn<QString>("word");
    QTest::addColumn<QString>("expect");

    clearContent();
    QTest::newRow("empty document 1")<<mEdit->tokenAt(CharPos{0,0})<<"";

    loadDemoFile();
    QTest::newRow("document begin")<<mEdit->tokenAt(CharPos{0,0})<<"#include";
    QTest::newRow("after document begin")<<mEdit->tokenAt(CharPos{1,0})<<"#include";
    QTest::newRow("before document end")<<mEdit->tokenAt(CharPos{0,76})<<"}";
    QTest::newRow("document end")<<mEdit->tokenAt(CharPos{1,76})<<"";
    QTest::newRow("line begin")<<mEdit->tokenAt(CharPos{0,10})<<"#define";
    QTest::newRow("before word")<<mEdit->tokenAt(CharPos{5,12})<<" ";
    QTest::newRow("word begin")<<mEdit->tokenAt(CharPos{6,12})<<"ThreadPool";
    QTest::newRow("word end")<<mEdit->tokenAt(CharPos{15,12})<<"ThreadPool";
    QTest::newRow("line end")<<mEdit->tokenAt(CharPos{16,12})<<"";
}

void TestQSyneditCpp::test_get_token()
{
    QFETCH(QString, word);
    QFETCH(QString, expect);

    QCOMPARE(word, expect);
}

void TestQSyneditCpp::test_token_begin_data()
{
    QTest::addColumn<CharPos>("begin");
    QTest::addColumn<CharPos>("expect");

    clearContent();
    QTest::newRow("empty doc")<<mEdit->getTokenBegin(CharPos{0,0})<<CharPos{0,0};

    loadDemoFile();
    QTest::newRow("doc begin")<<mEdit->getTokenBegin(CharPos{0,0})<<CharPos{0,0};
    QTest::newRow("after doc begin")<<mEdit->getTokenBegin(CharPos{1,0})<<CharPos{0,0};
    QTest::newRow("before doc end")<<mEdit->getTokenBegin(CharPos{0,76})<<CharPos{0,76};
    QTest::newRow("doc end")<<mEdit->getTokenBegin(CharPos{1,76})<<CharPos{1,76};

    QTest::newRow("line begin")<<mEdit->getTokenBegin(CharPos{0,10})<<CharPos{0,10};
    QTest::newRow("after line begin")<<mEdit->getTokenBegin(CharPos{1,10})<<CharPos{0,10};
    QTest::newRow("before line end")<<mEdit->getTokenBegin(CharPos{15,10})<<CharPos{13,10};
    QTest::newRow("line end")<<mEdit->getTokenBegin(CharPos{16,10})<<CharPos{16,10};
    QTest::newRow("before word begin")<<mEdit->getTokenBegin(CharPos{3,15})<<CharPos{0,15};
    QTest::newRow("at word begin")<<mEdit->getTokenBegin(CharPos{4,15})<<CharPos{4,15};
    QTest::newRow("in word")<<mEdit->getTokenBegin(CharPos{10,15})<<CharPos{4,15};
    QTest::newRow("before word end")<<mEdit->getTokenBegin(CharPos{13,15})<<CharPos{4,15};
    QTest::newRow("at word end")<<mEdit->getTokenBegin(CharPos{14,15})<<CharPos{14,15};
}

void TestQSyneditCpp::test_token_begin()
{
    QFETCH(CharPos, begin);
    QFETCH(CharPos, expect);
    QCOMPARE(begin, expect);
}

void TestQSyneditCpp::test_token_end_data()
{
    QTest::addColumn<CharPos>("end");
    QTest::addColumn<CharPos>("expect");

    clearContent();
    QTest::newRow("empty doc")<<mEdit->getTokenEnd(CharPos{0,0})<<CharPos{0,0};

    loadDemoFile();
    QTest::newRow("doc begin")<<mEdit->getTokenEnd(CharPos{0,0})<<CharPos{8,0};
    QTest::newRow("after doc begin")<<mEdit->getTokenEnd(CharPos{1,0})<<CharPos{8,0};
    QTest::newRow("before doc end")<<mEdit->getTokenEnd(CharPos{0,76})<<CharPos{1,76};
    QTest::newRow("doc end")<<mEdit->getTokenEnd(CharPos{1,76})<<CharPos{1,76};
    QTest::newRow("line begin")<<mEdit->getTokenEnd(CharPos{0,10})<<CharPos{7,10};
    QTest::newRow("line end")<<mEdit->getTokenEnd(CharPos{16,10})<<CharPos{16,10};
    QTest::newRow("before word begin")<<mEdit->getTokenEnd(CharPos{3,15})<<CharPos{4,15};
    QTest::newRow("at word begin")<<mEdit->getTokenEnd(CharPos{4,15})<<CharPos{14,15};
    QTest::newRow("in word")<<mEdit->getTokenEnd(CharPos{10,15})<<CharPos{14,15};
    QTest::newRow("before word end")<<mEdit->getTokenEnd(CharPos{13,15})<<CharPos{14,15};
    QTest::newRow("at word end")<<mEdit->getTokenEnd(CharPos{14,15})<<CharPos{15,15};
}

void TestQSyneditCpp::test_token_end()
{
    QFETCH(CharPos, end);
    QFETCH(CharPos, expect);
    QCOMPARE(end,expect);
}

void TestQSyneditCpp::test_previous_word_begin_data()
{
    QTest::addColumn<CharPos>("pos");
    QTest::addColumn<CharPos>("expect");

    clearContent();
    QTest::newRow("empty doc")<<mEdit->prevWordBegin(CharPos{0,0})<<CharPos{0,0};

    loadDemoFile();
    QTest::newRow("doc begin")<<mEdit->prevWordBegin(CharPos{0,0})<<CharPos{0,0};
    QTest::newRow("after doc begin")<<mEdit->prevWordBegin(CharPos{1,0})<<CharPos{0,0};
    QTest::newRow("before doc end")<<mEdit->prevWordBegin(CharPos{0,76})<<CharPos{4,75};
    QTest::newRow("doc end")<<mEdit->prevWordBegin(CharPos{1,76})<<CharPos{0,76};
    QTest::newRow("line begin")<<mEdit->prevWordBegin(CharPos{0,10})<<CharPos{16,8};
    QTest::newRow("word begin")<<mEdit->prevWordBegin(CharPos{13,10})<<CharPos{8,10};
    QTest::newRow("word end")<<mEdit->prevWordBegin(CharPos{12,10})<<CharPos{8,10};
    QTest::newRow("word mid")<<mEdit->prevWordBegin(CharPos{11,10})<<CharPos{8,10};
    QTest::newRow("end of first word in line")<<mEdit->prevWordBegin(CharPos{8,10})<<CharPos{0,10};
    QTest::newRow("line end")<<mEdit->prevWordBegin(CharPos{16,10})<<CharPos{13,10};
    QTest::newRow("in space")<<mEdit->prevWordBegin(CharPos{4,19})<<CharPos{39,18};
    QTest::newRow("begin of word after symbol")<<mEdit->prevWordBegin(CharPos{25,21})<<CharPos{23,21};
    QTest::newRow("mid of word after symbol")<<mEdit->prevWordBegin(CharPos{26,21})<<CharPos{25,21};
    QTest::newRow("begin of symbol after word")<<mEdit->prevWordBegin(CharPos{58,21})<<CharPos{54,21};
    QTest::newRow("mid of symbol after word")<<mEdit->prevWordBegin(CharPos{59,21})<<CharPos{58,21};
}

void TestQSyneditCpp::test_previous_word_begin()
{
    QFETCH(CharPos, pos);
    QFETCH(CharPos, expect);
    QCOMPARE(pos, expect);
}

void TestQSyneditCpp::test_next_word_begin_data()
{
    QTest::addColumn<CharPos>("pos");
    QTest::addColumn<CharPos>("expect");

    clearContent();
    QTest::newRow("empty doc")<<mEdit->nextWordBegin(CharPos{0,0})<<CharPos{0,0};

    loadDemoFile();
    QTest::newRow("doc begin")<<mEdit->nextWordBegin(CharPos{0,0})<<CharPos{9,0};
    QTest::newRow("doc end")<<mEdit->nextWordBegin(CharPos{1,76})<<CharPos{1,76};
    QTest::newRow("line begin")<<mEdit->nextWordBegin(CharPos{0,10})<<CharPos{8,10};
    QTest::newRow("line end")<<mEdit->nextWordBegin(CharPos{17,8})<<CharPos{0,10};
    QTest::newRow("word begin")<<mEdit->nextWordBegin(CharPos{8,10})<<CharPos{13,10};
    QTest::newRow("word mid")<<mEdit->nextWordBegin(CharPos{10,10})<<CharPos{13,10};
    QTest::newRow("word end")<<mEdit->nextWordBegin(CharPos{12,10})<<CharPos{13,10};
    QTest::newRow("in space")<<mEdit->nextWordBegin(CharPos{4,19})<<CharPos{16,19};
    QTest::newRow("start of word before symbol")<<mEdit->nextWordBegin(CharPos{37,21})<<CharPos{40,21};
    QTest::newRow("mid of word before symbol")<<mEdit->nextWordBegin(CharPos{38,21})<<CharPos{40,21};
    QTest::newRow("start of symbol before word")<<mEdit->nextWordBegin(CharPos{40,21})<<CharPos{42,21};
    QTest::newRow("mid of symbol before word")<<mEdit->nextWordBegin(CharPos{41,21})<<CharPos{42,21};
}

void TestQSyneditCpp::test_next_word_begin()
{
    QFETCH(CharPos, pos);
    QFETCH(CharPos, expect);
    QCOMPARE(pos, expect);
}

void TestQSyneditCpp::test_next_word_end_data()
{
    QTest::addColumn<CharPos>("pos");
    QTest::addColumn<CharPos>("expect");

    clearContent();
    QTest::newRow("empty doc")<<mEdit->nextWordEnd(CharPos{0,0})<<CharPos{0,0};

    loadDemoFile();
    QTest::newRow("doc begin")<<mEdit->nextWordEnd(CharPos{0,0})<<CharPos{8,0};
    QTest::newRow("doc end")<<mEdit->nextWordEnd(CharPos{1,76})<<CharPos{1,76};
    QTest::newRow("line begin")<<mEdit->nextWordEnd(CharPos{0,10})<<CharPos{7,10};
    QTest::newRow("line end")<<mEdit->nextWordEnd(CharPos{17,8})<<CharPos{7,10};
    QTest::newRow("word start")<<mEdit->nextWordEnd(CharPos{8,10})<<CharPos{12,10};
    QTest::newRow("word mid")<<mEdit->nextWordEnd(CharPos{10,10})<<CharPos{12,10};
    QTest::newRow("word end")<<mEdit->nextWordEnd(CharPos{12,10})<<CharPos{16,10};
    QTest::newRow("in space")<<mEdit->nextWordEnd(CharPos{4,19})<<CharPos{21,19};
    QTest::newRow("start of word before symbol")<<mEdit->nextWordEnd(CharPos{37,21})<<CharPos{40,21};
    QTest::newRow("mid of word before symbol")<<mEdit->nextWordEnd(CharPos{38,21})<<CharPos{40,21};
    QTest::newRow("start of symbol before word")<<mEdit->nextWordEnd(CharPos{40,21})<<CharPos{42,21};
    QTest::newRow("mid of symbol before word")<<mEdit->nextWordEnd(CharPos{41,21})<<CharPos{42,21};
}

void TestQSyneditCpp::test_next_word_end()
{
    QFETCH(CharPos, pos);
    QFETCH(CharPos, expect);
    QCOMPARE(pos, expect);
}

void TestQSyneditCpp::test_prev_word_end_data()
{
    loadDemoFile();
    QTest::addColumn<CharPos>("pos");
    QTest::addColumn<CharPos>("expect");

    clearContent();
    QTest::newRow("empty doc")<<mEdit->prevWordEnd(CharPos{0,0})<<CharPos{0,0};

    loadDemoFile();
    QTest::newRow("doc begin")<<mEdit->prevWordEnd(CharPos{0,0})<<CharPos{0,0};
    QTest::newRow("doc end")<<mEdit->prevWordEnd(CharPos{1,76})<<CharPos{5,75};
    QTest::newRow("line begin")<<mEdit->prevWordEnd(CharPos{0,10})<<CharPos{17,8};
    QTest::newRow("line end")<<mEdit->prevWordEnd(CharPos{16,10})<<CharPos{12,10};
    QTest::newRow("word mid")<<mEdit->prevWordEnd(CharPos{15,10})<<CharPos{12,10};
    QTest::newRow("word begin")<<mEdit->prevWordEnd(CharPos{13,10})<<CharPos{12,10};
    QTest::newRow("word end")<<mEdit->prevWordEnd(CharPos{12,10})<<CharPos{7,10};
    QTest::newRow("in space")<<mEdit->prevWordEnd(CharPos{4,19})<<CharPos{40,18};
}

void TestQSyneditCpp::test_prev_word_end()
{
    QFETCH(CharPos, pos);
    QFETCH(CharPos, expect);
    QCOMPARE(pos, expect);
}

void TestQSyneditCpp::test_move_caret_x_data()
{
    QTest::addColumn<CharPos>("pos");
    QTest::addColumn<CharPos>("expect");
    QTest::addColumn<QList<int>>("statusChanges");
    QTest::addColumn<QList<int>>("expect_statusChange");

    clearContent();
    {
        mEdit->setCaretPos(CharPos{0,0});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::Left);
        QTestData& td = QTest::newRow("backward in empty doc")<<mEdit->caretPos()<<CharPos{0,0};
        td << mStatusChanges << QList<int>{};
    }
    {
        mEdit->setCaretPos(CharPos{0,0});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::Right);
        QTestData& td = QTest::newRow("forward in empty doc")<<mEdit->caretPos()<<CharPos{0,0};
        td << mStatusChanges << QList<int>{};
    }

    loadDemoFile();
    {
        mEdit->setCaretPos(CharPos{0,0});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::Left);
        QTestData& td = QTest::newRow("backward at file start")<<mEdit->caretPos()<<CharPos{0,0};
        td << mStatusChanges << QList<int>{};
    }
    {
        mEdit->setCaretPos(CharPos{1,76});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::Right);
        QTestData& td = QTest::newRow("forward at file end")<<mEdit->caretPos()<<CharPos{1,76};
        td << mStatusChanges << QList<int>{};
    }
    {
        mEdit->setCaretPos(CharPos{0,15});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::Left);
        QTestData& td = QTest::newRow("backward at line start")<<mEdit->caretPos()<<CharPos{7,14};
        td << mStatusChanges << QList<int>{(StatusChange::CaretX | StatusChange::CaretY)};
    }
    {
        mEdit->setCaretPos(CharPos{0,15});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::Right);
        QTestData& td = QTest::newRow("forward at line start")<<mEdit->caretPos()<<CharPos{1,15};
        td << mStatusChanges << QList<int>{StatusChange::CaretX};
    }
    {
        mEdit->setCaretPos(CharPos{40,15});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::Left);
        QTestData& td = QTest::newRow("backward at line end")<<mEdit->caretPos()<<CharPos{39,15};
        td << mStatusChanges << QList<int>{StatusChange::CaretX};
    }
    {
        mEdit->setCaretPos(CharPos{40,15});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::Right);
        QTestData& td = QTest::newRow("forward at line end")<<mEdit->caretPos()<<CharPos{0,16};
        td << mStatusChanges << QList<int>{StatusChange::CaretX | StatusChange::CaretY};
    }
}

void TestQSyneditCpp::test_move_caret_x()
{
    QFETCH(CharPos, pos);
    QFETCH(CharPos, expect);
    QFETCH(QList<int>, statusChanges);
    QFETCH(QList<int>, expect_statusChange);
    QCOMPARE(pos, expect);
    QCOMPARE(statusChanges, expect_statusChange);
}

void TestQSyneditCpp::test_move_caret_y_data()
{
    QTest::addColumn<CharPos>("pos");
    QTest::addColumn<CharPos>("expect");
    QTest::addColumn<QList<int>>("statusChanges");
    QTest::addColumn<QList<int>>("expect_statusChange");

    clearContent();
    {
        mEdit->setCaretPos(CharPos{0,0});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::Up);
        QTestData& td = QTest::newRow("Up in empty doc")<<mEdit->caretPos()<<CharPos{0,0};
        td << mStatusChanges << QList<int>{};
    }
    {
        mEdit->setCaretPos(CharPos{0,0});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::Down);
        QTestData& td = QTest::newRow("Down in empty doc")<<mEdit->caretPos()<<CharPos{0,0};
        td << mStatusChanges << QList<int>{};
    }
    {
        mEdit->setCaretPos(CharPos{0,0});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::PageUp);
        QTestData& td = QTest::newRow("Page Up in empty doc")<<mEdit->caretPos()<<CharPos{0,0};
        td << mStatusChanges << QList<int>{};
    }
    {
        mEdit->setCaretPos(CharPos{0,0});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::PageDown);
        QTestData& td = QTest::newRow("Page Down in empty doc")<<mEdit->caretPos()<<CharPos{0,0};
        td << mStatusChanges << QList<int>{};
    }

    loadDemoFile();
    //up/down
    {
        mEdit->setCaretPos(CharPos{0,0});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::Up);
        QTestData& td = QTest::newRow("Up at file start")<<mEdit->caretPos()<<CharPos{0,0};
        td << mStatusChanges << QList<int>{};
    }
    {
        mEdit->setCaretPos(CharPos{4,0});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::Up);
        QTestData& td = QTest::newRow("Up at first line")<<mEdit->caretPos()<<CharPos{4,0};
        td << mStatusChanges << QList<int>{};
    }
    {
        mEdit->setCaretPos(CharPos{4,0});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::SelUp);
        QTestData& td = QTest::newRow("Up at first line with selection")<<mEdit->caretPos()<<CharPos{0,0};
        td << mStatusChanges << QList<int>{StatusChange::CaretX | StatusChange::Selection};
    }
    {
        mEdit->setCaretPos(CharPos{4,15});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::Up);
        QTestData& td = QTest::newRow("Normal Up")<<mEdit->caretPos()<<CharPos{4,14};
        td << mStatusChanges << QList<int>{StatusChange::CaretY};
    }
    {
        mEdit->setCaretPos(CharPos{10,15});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::Up);
        QTestData& td = QTest::newRow("Up but prev line not long enough")<<mEdit->caretPos()<<CharPos{7,14};
        td << mStatusChanges << QList<int>{StatusChange::CaretX | StatusChange::CaretY};
    }
    {
        mEdit->setCaretPos(CharPos{1,76});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::Down);
        QTestData& td = QTest::newRow("Down at file end")<<mEdit->caretPos()<<CharPos{1,76};
        td << mStatusChanges << QList<int>{};
    }
    {
        mEdit->setCaretPos(CharPos{0,76});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::Down);
        QTestData& td = QTest::newRow("Down at lastline")<<mEdit->caretPos()<<CharPos{0,76};
        td << mStatusChanges << QList<int>{};
    }
    {
        mEdit->setCaretPos(CharPos{0,76});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::SelDown);
        QTestData& td = QTest::newRow("Down at lastline with selection")<<mEdit->caretPos()<<CharPos{1,76};
        td << mStatusChanges << QList<int>{StatusChange::CaretX | StatusChange::Selection};
    }
    {
        mEdit->setCaretPos(CharPos{26,61});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::Down);
        QTestData& td = QTest::newRow("Normal Down")<<mEdit->caretPos()<<CharPos{26,62};
        td << mStatusChanges << QList<int>{StatusChange::CaretY};
    }
    {
        mEdit->setCaretPos(CharPos{45,61});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::Down);
        QTestData& td = QTest::newRow("Down but next line not long enough")<<mEdit->caretPos()<<CharPos{37,62};
        td << mStatusChanges << QList<int>{ StatusChange::CaretX | StatusChange::CaretY };
    }
    // page up/down
    {
        mEdit->setCaretPos(CharPos{0,0});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::PageUp);
        QTestData& td = QTest::newRow("Page Up at file start")<<mEdit->caretPos()<<CharPos{0,0};
        td << mStatusChanges << QList<int>{};
    }
    {
        mEdit->setCaretPos(CharPos{4,0});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::PageUp);
        QTestData& td = QTest::newRow("Page Up at first line")<<mEdit->caretPos()<<CharPos{4,0};
        td << mStatusChanges << QList<int>{};
    }
    {
        mEdit->setCaretPos(CharPos{4,0});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::SelPageUp);
        QTestData& td = QTest::newRow("Page Up at first line with selection")<<mEdit->caretPos()<<CharPos{0,0};
        td << mStatusChanges << QList<int>{StatusChange::CaretX | StatusChange::Selection};
    }
    {
        mEdit->setCaretPos(CharPos{0,75});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::PageUp);
        CharPos newPos=CharPos{0,75-mEdit->linesInWindow()};
        if (newPos.line<0)
            newPos.line = 0;
        QTestData& td = QTest::newRow("Normal Page Up")<<mEdit->caretPos()<<newPos;
        td << mStatusChanges << QList<int>{StatusChange::CaretY};
    }
    {
        mEdit->setCaretPos(CharPos{0,1});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::PageDown);
        CharPos newPos=CharPos{0,1+mEdit->linesInWindow()};
        if (newPos.line > 76)
            newPos.line = 76;
        QTestData& td = QTest::newRow("Normal Page Down")<<mEdit->caretPos()<<newPos;
        td << mStatusChanges << QList<int>{StatusChange::CaretY};
    }
    {
        mEdit->setCaretPos(CharPos{1,76});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::PageDown);
        QTestData& td = QTest::newRow("Page Down at file end")<<mEdit->caretPos()<<CharPos{1,76};
        td << mStatusChanges << QList<int>{};
    }
    {
        mEdit->setCaretPos(CharPos{0,76});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::Down);
        QTestData& td = QTest::newRow("Page Down at lastline")<<mEdit->caretPos()<<CharPos{0,76};
        td << mStatusChanges << QList<int>{};
    }
    {
        mEdit->setCaretPos(CharPos{0,76});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::SelDown);
        QTestData& td = QTest::newRow("Page Down at lastline with selection")<<mEdit->caretPos()<<CharPos{1,76};
        td << mStatusChanges << QList<int>{StatusChange::CaretX | StatusChange::Selection};
    }
}

void TestQSyneditCpp::test_move_caret_y()
{
    QFETCH(CharPos, pos);
    QFETCH(CharPos, expect);
    QFETCH(QList<int>, statusChanges);
    QFETCH(QList<int>, expect_statusChange);
    QCOMPARE(pos, expect);
    QCOMPARE(statusChanges, expect_statusChange);

}

void TestQSyneditCpp::test_move_caret_to_line_begin_data()
{
    QTest::addColumn<CharPos>("pos");
    QTest::addColumn<CharPos>("expect");
    QTest::addColumn<QList<int>>("statusChanges");
    QTest::addColumn<QList<int>>("expect_statusChange");

    loadDemoFile();
    {
        mEdit->setCaretPos(CharPos{0,0});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::LineStart);
        QTestData& td = QTest::newRow("doc begin")<<mEdit->caretPos()<<CharPos{0,0};
        td << mStatusChanges << QList<int>{};
    }
    {
        mEdit->setCaretPos(CharPos{1,76});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::LineStart);
        QTestData& td = QTest::newRow("doc end")<<mEdit->caretPos()<<CharPos{0,76};
        td << mStatusChanges << QList<int>{ StatusChange::CaretX };
    }
    {
        mEdit->setCaretPos(CharPos{0,15});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::LineStart);
        QTestData& td = QTest::newRow("begin of line")<<mEdit->caretPos()<<CharPos{4,15};
        td << mStatusChanges << QList<int>{ StatusChange::CaretX};
    }
    {
        mEdit->setCaretPos(CharPos{2,15});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::LineStart);
        QTestData& td = QTest::newRow("in leading spaces")<<mEdit->caretPos()<<CharPos{0,15};
        td << mStatusChanges << QList<int>{ StatusChange::CaretX};
    }
    {
        mEdit->setCaretPos(CharPos{4,15});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::LineStart);
        QTestData& td = QTest::newRow("end of leading spaces")<<mEdit->caretPos()<<CharPos{0,15};
        td << mStatusChanges << QList<int>{ StatusChange::CaretX};
    }
    {
        mEdit->setCaretPos(CharPos{3,15});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::LineStart);
        QTestData& td = QTest::newRow("end of leading spaces - 1")<<mEdit->caretPos()<<CharPos{0,15};
        td << mStatusChanges << QList<int>{ StatusChange::CaretX};
    }
    {
        mEdit->setCaretPos(CharPos{5,15});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::LineStart);
        QTestData& td = QTest::newRow("end of leading spaces + 1")<<mEdit->caretPos()<<CharPos{4,15};
        td << mStatusChanges << QList<int>{ StatusChange::CaretX};
    }
    {
        mEdit->setCaretPos(CharPos{10,15});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::LineStart);
        QTestData& td = QTest::newRow("mid of line")<<mEdit->caretPos()<<CharPos{4,15};
        td << mStatusChanges << QList<int>{ StatusChange::CaretX};
    }
}

void TestQSyneditCpp::test_move_caret_to_line_begin()
{
    QFETCH(CharPos, pos);
    QFETCH(CharPos, expect);
    QFETCH(QList<int>, statusChanges);
    QFETCH(QList<int>, expect_statusChange);
    QCOMPARE(pos, expect);
    QCOMPARE(statusChanges, expect_statusChange);
}

void TestQSyneditCpp::test_move_caret_to_line_end_data()
{
    QTest::addColumn<CharPos>("pos");
    QTest::addColumn<CharPos>("expect");
    QTest::addColumn<QList<int>>("statusChanges");
    QTest::addColumn<QList<int>>("expect_statusChange");

    loadDemoFile();
    {
        mEdit->setCaretPos(CharPos{25,70});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::LineEnd);
        QTestData& td = QTest::newRow("start of trailing spaces")<<mEdit->caretPos()<<CharPos{34,70};
        td << mStatusChanges << QList<int>{ StatusChange::CaretX};
    }
    {
        mEdit->setCaretPos(CharPos{26,70});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::LineEnd);
        QTestData& td = QTest::newRow("start of trailing spaces + 1")<<mEdit->caretPos()<<CharPos{34,70};
        td << mStatusChanges << QList<int>{ StatusChange::CaretX};
    }
    {
        mEdit->setCaretPos(CharPos{24,70});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::LineEnd);
        QTestData& td = QTest::newRow("start of trailing spaces - 1")<<mEdit->caretPos()<<CharPos{25,70};
        td << mStatusChanges << QList<int>{ StatusChange::CaretX};
    }
    {
        mEdit->setCaretPos(CharPos{29,70});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::LineEnd);
        QTestData& td = QTest::newRow("middle of trailing spaces")<<mEdit->caretPos()<<CharPos{34,70};
        td << mStatusChanges << QList<int>{ StatusChange::CaretX};
    }
    {
        mEdit->setCaretPos(CharPos{15,70});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::LineEnd);
        QTestData& td = QTest::newRow("mid of line")<<mEdit->caretPos()<<CharPos{25,70};
        td << mStatusChanges << QList<int>{ StatusChange::CaretX};
    }
    {
        mEdit->setCaretPos(CharPos{34,70});
        mStatusChanges.clear();
        mEdit->processCommand(EditCommand::LineEnd);
        QTestData& td = QTest::newRow("end of line")<<mEdit->caretPos()<<CharPos{25,70};
        td << mStatusChanges << QList<int>{ StatusChange::CaretX};
    }
}

void TestQSyneditCpp::test_move_caret_to_line_end()
{
    QFETCH(CharPos, pos);
    QFETCH(CharPos, expect);
    QFETCH(QList<int>, statusChanges);
    QFETCH(QList<int>, expect_statusChange);
    QCOMPARE(pos, expect);
    QCOMPARE(statusChanges, expect_statusChange);
}

void TestQSyneditCpp::test_match_brackets_data()
{
    QTest::addColumn<CharPos>("pos");
    QTest::addColumn<CharPos>("expect");
    loadDemoFile();
    {
        QTest::addRow("at bracket open 1")<<mEdit->getMatchingBracket({0,13})<<CharPos{0,63};
    }
    {
        QTest::addRow("at bracket close 1")<<mEdit->getMatchingBracket({0,63})<<CharPos{0,13};
    }
    {
        QTest::addRow("at parenthesis open 1")<<mEdit->getMatchingBracket({29,22})<<CharPos{21,24};
    }
    {
        QTest::addRow("at parenthesis close 1")<<mEdit->getMatchingBracket({21,24})<<CharPos{29,22};
    }
    {
        QTest::addRow("at parenthesis open 2")<<mEdit->getMatchingBracket({39,72})<<CharPos{63,72};
    }
    {
        QTest::addRow("at parenthesis close 2")<<mEdit->getMatchingBracket({63,72})<<CharPos{39,72};
    }
}

void TestQSyneditCpp::test_match_brackets()
{
    QFETCH(CharPos, pos);
    QFETCH(CharPos, expect);
    QCOMPARE(pos, expect);
}

void TestQSyneditCpp::test_match_brackets_extended()
{
    const QStringList lines = {
        QStringLiteral("void f() {"),
        QStringLiteral("    int a[3] = {1, (2), 3};"),
        QStringLiteral("    // } fake comment brace [ ( }"),
        QStringLiteral("    const char *s = \"}]\"; char c = '}';"),
        QStringLiteral("/*"),
        QStringLiteral("   { } ( ) comment block"),
        QStringLiteral("*/"),
        QStringLiteral("    if (a[0] < 3 && a[2] > 0) {"),
        QStringLiteral("        a[1] = (a[2] + (1));"),
        QStringLiteral("    }"),
        QStringLiteral("}"),
        QStringLiteral("#define F(x) (x)"),
        QStringLiteral("int unmatched = (1;"),
        QStringLiteral("int angle = a < b;"),
    };
    mEdit->loadContent(lines);
    mEdit->document()->reparseAll();

    auto chPos = [&lines](int line, QChar ch, int from = 0) {
        return CharPos{lines.at(line).indexOf(ch, from), line};
    };
    auto lastPos = [&lines](int line, QChar ch) {
        return CharPos{lines.at(line).lastIndexOf(ch), line};
    };
    const CharPos none{-1, -1};

    // Square brackets on line 1.
    QCOMPARE(mEdit->getMatchingBracket(chPos(1, QLatin1Char('['))),
             chPos(1, QLatin1Char(']'), chPos(1, QLatin1Char('[')).ch));
    QCOMPARE(mEdit->getMatchingBracket(chPos(1, QLatin1Char(']'))),
             chPos(1, QLatin1Char('[')));

    // Braces on line 1 skip comment/string braces below.
    const CharPos openInit = chPos(1, QLatin1Char('{'));
    const CharPos closeInit = chPos(1, QLatin1Char('}'));
    QCOMPARE(mEdit->getMatchingBracket(openInit), closeInit);
    QCOMPARE(mEdit->getMatchingBracket(closeInit), openInit);

    // Outer function braces skip block-comment and string braces across lines.
    const CharPos openFn = chPos(0, QLatin1Char('{'));
    const CharPos closeFn = chPos(10, QLatin1Char('}'));
    QCOMPARE(mEdit->getMatchingBracket(openFn), closeFn);
    QCOMPARE(mEdit->getMatchingBracket(closeFn), openFn);

    // Inner open brace on line 7 to close brace on line 9.
    const CharPos openInner = chPos(7, QLatin1Char('{'));
    const CharPos closeInner = chPos(9, QLatin1Char('}'));
    QCOMPARE(mEdit->getMatchingBracket(openInner), closeInner);
    QCOMPARE(mEdit->getMatchingBracket(closeInner), openInner);

    // Paren pair on line 8: outer ( ... ) and inner (1).
    const int outerOpen = lines.at(8).indexOf(QLatin1Char('('));
    const int innerOpen = lines.at(8).lastIndexOf(QLatin1Char('('));
    const int outerClose = lines.at(8).lastIndexOf(QLatin1Char(')'));
    const int innerClose = lines.at(8).lastIndexOf(QLatin1Char(')'), outerClose - 1);
    QCOMPARE(mEdit->getMatchingBracket(CharPos{outerOpen, 8}), (CharPos{outerClose, 8}));
    QCOMPARE(mEdit->getMatchingBracket(CharPos{outerClose, 8}), (CharPos{outerOpen, 8}));
    QCOMPARE(mEdit->getMatchingBracket(CharPos{innerOpen, 8}), (CharPos{innerClose, 8}));
    QCOMPARE(mEdit->getMatchingBracket(CharPos{innerClose, 8}), (CharPos{innerOpen, 8}));

    // Macro body parens stay inside unsplit Directive tokens (kind == None), same as before.
    const int macroParamOpen = lines.at(11).indexOf(QLatin1Char('('));
    const int macroBodyOpen = lines.at(11).lastIndexOf(QLatin1Char('('));
    QCOMPARE(mEdit->getMatchingBracket(CharPos{macroParamOpen, 11}), none);
    QCOMPARE(mEdit->getMatchingBracket(CharPos{macroBodyOpen, 11}), none);

    // Angle brackets and non-brackets are not matched.
    QCOMPARE(mEdit->getMatchingBracket(chPos(7, QLatin1Char('<'))), none);
    QCOMPARE(mEdit->getMatchingBracket(chPos(7, QLatin1Char('>'))), none);
    QCOMPARE(mEdit->getMatchingBracket(CharPos{0, 0}), none);
    QCOMPARE(mEdit->getMatchingBracket(CharPos{lines.at(0).size(), 0}), none);
    QVERIFY(!mEdit->getMatchingBracket(chPos(12, QLatin1Char('('))).isValid());

    loadDemoFile();
}

void TestQSyneditCpp::test_match_brackets_cache_sync()
{
    auto counters = std::make_shared<TokenQueryCounters>();
    QSynEdit editor;
    editor.setSyntaxer(std::make_shared<CountingCppSyntaxer>(counters));
    const QStringList lines = {
        QStringLiteral("void f() {"),
        QStringLiteral("    foo(bar(1));"),
        QStringLiteral("}"),
    };
    editor.loadContent(lines);
    editor.document()->reparseAll();

    const CharPos openBrace{lines.at(0).indexOf(QLatin1Char('{')), 0};
    const CharPos closeBrace{0, 2};
    const CharPos openParen{lines.at(1).indexOf(QLatin1Char('(')), 1};
    const CharPos closeParen{lines.at(1).lastIndexOf(QLatin1Char(')')), 1};
    const QList<CharPos> queries{openBrace, closeBrace, openParen, closeParen};

    QList<CharPos> coldResults;
    for (const CharPos &q : queries)
        coldResults.append(editor.getMatchingBracket(q));
    QCOMPARE(coldResults.at(0), closeBrace);
    QCOMPARE(coldResults.at(2), closeParen);

    for (int i = 0; i < lines.size(); ++i)
        editor.document()->getLineTokenSnapshot(i);

    counters->instances = 0;
    counters->nextCalls = 0;
    for (int i = 0; i < 8; ++i) {
        for (int q = 0; q < queries.size(); ++q)
            QCOMPARE(editor.getMatchingBracket(queries.at(q)), coldResults.at(q));
    }
    QCOMPARE(counters->instances.load(), 0);
    QCOMPARE(counters->nextCalls.load(), 0);

    PDocument doc = editor.document();
    // Opening a block comment on line 1 turns line 2's '}' into comment text.
    doc->putLine(1, QStringLiteral("/*"), true);
    QVERIFY(!editor.getMatchingBracket(openBrace).isValid());
    // Closing the block comment restores code tokenization of line 2.
    doc->putLine(1, QStringLiteral("*/"), true);
    QCOMPARE(editor.getMatchingBracket(openBrace), closeBrace);

    // Editing line 2's text moves its '}' and invalidates the cached positions.
    doc->putLine(2, QStringLiteral("    }"), true);
    QCOMPARE(editor.getMatchingBracket(openBrace), (CharPos{4, 2}));
    QCOMPARE(editor.getMatchingBracket(CharPos{4, 2}), openBrace);
}

void TestQSyneditCpp::test_auto_indent_cold_warm_cache_consistency()
{
    const QStringList lines = {
        QStringLiteral("void f() {"),
        QStringLiteral("    const char *s = \"if (x else \";"),
        QStringLiteral("    // ( if ( else"),
        QStringLiteral("    if (a > 0)"),
        QStringLiteral("    int v = 1;"),
        QStringLiteral("    int t = (foo("),
        QStringLiteral("    const char *q = \"bar(\";"),
        QStringLiteral("        int z = 2;"),
        QStringLiteral("} else {"),
        QStringLiteral("    return;"),
        QStringLiteral("}"),
    };
    QSynEdit editor;
    editor.setSyntaxer(std::make_shared<CppSyntaxer>());
    editor.setFormatter(std::make_shared<CppFormatter>());
    editor.setTabSize(4);
    editor.loadContent(lines);
    editor.document()->reparseAll();
    PFormatter fmt = editor.formatter();

    std::vector<int> coldIndents;
    for (int i = 0; i < lines.size(); ++i)
        coldIndents.push_back(fmt->calcIndentSpaces(i, lines.at(i).trimmed(), true, &editor));

    for (int i = 0; i < editor.lineCount(); ++i)
        editor.document()->getLineTokenSnapshot(i);

    for (int i = 0; i < lines.size(); ++i)
        QCOMPARE(fmt->calcIndentSpaces(i, lines.at(i).trimmed(), true, &editor), coldIndents[i]);
    QCOMPARE(coldIndents[4], 8);
    QCOMPARE(coldIndents[3], 4);
}


void TestQSyneditCpp::test_get_block_start_end_data()
{
    QTest::addColumn<CharPos>("pos");
    QTest::addColumn<CharPos>("expect");
    loadDemoFile();
    {
        CharPos blockStart,blockEnd;
        QVERIFY(mEdit->getContainingBlockStart({12,18},blockStart));
        QVERIFY(mEdit->getContainingBlockEnd({12,18},blockEnd));

        QTest::addRow("Block Start 1")<<blockStart<<CharPos{42,17};
        QTest::addRow("Block End 1")<<blockEnd<<CharPos{8,35};
    }
    {
        CharPos blockStart,blockEnd;
        QVERIFY(mEdit->getContainingBlockStart({14,34},blockStart));
        QVERIFY(mEdit->getContainingBlockEnd({14,34},blockEnd));

        QTest::addRow("Block Start 2")<<blockStart<<CharPos{42,17};
        QTest::addRow("Block End 2")<<blockEnd<<CharPos{8,35};
    }
}

void TestQSyneditCpp::test_get_block_start_end()
{
    QFETCH(CharPos, pos);
    QFETCH(CharPos, expect);
    QCOMPARE(pos, expect);
}

void TestQSyneditCpp::test_containing_block_cache_consistency()
{
    auto counters = std::make_shared<TokenQueryCounters>();
    QSynEdit editor;
    editor.setSyntaxer(std::make_shared<CountingCppSyntaxer>(counters));
    const QStringList lines = {
        QStringLiteral("void f() {"),
        QStringLiteral("    int a[2] = {1, 2};"),
        QStringLiteral("    // } { in comment"),
        QStringLiteral("#define M(x) \\"),
        QStringLiteral("        { \\"),
        QStringLiteral("            (void)(x); \\"),
        QStringLiteral("        }"),
        QStringLiteral("    if (a[0]) {"),
        QStringLiteral("        a[1] = 3;"),
        QStringLiteral("    }"),
        QStringLiteral("}"),
    };
    editor.loadContent(lines);
    editor.document()->reparseAll();

    const CharPos innerOpen{lines.at(7).indexOf(QLatin1Char('{')), 7};
    const CharPos innerClose{lines.at(9).indexOf(QLatin1Char('}')), 9};
    const CharPos outerOpen{lines.at(0).indexOf(QLatin1Char('{')), 0};
    const CharPos outerClose{lines.at(10).indexOf(QLatin1Char('}')), 10};


    auto queryAll = [](QSynEdit &e) {
        QVector<CharPos> out;
        for (const CharPos &p : {CharPos{8, 8}, CharPos{5, 2}}) {
            CharPos bs, be;
            const bool okS = e.getContainingBlockStart(p, bs);
            const bool okE = e.getContainingBlockEnd(p, be);
            out.append(okS ? bs : CharPos{-1, -1});
            out.append(okE ? be : CharPos{-1, -1});
        }
        return out;
    };

    const QVector<CharPos> coldResults = queryAll(editor);
    QCOMPARE(coldResults, QVector<CharPos>({innerOpen, innerClose, outerOpen, outerClose}));

    for (int i = 0; i < editor.lineCount(); ++i)
        editor.document()->getLineTokenSnapshot(i);

    counters->instances = 0;
    counters->nextCalls = 0;
    for (int round = 0; round < 5; ++round)
        QCOMPARE(queryAll(editor), coldResults);
    QCOMPARE(counters->instances.load(), 0);
    QCOMPARE(counters->nextCalls.load(), 0);
}

void TestQSyneditCpp::test_select_data()
{
    QTest::addColumn<CharPos>("selBegin");
    QTest::addColumn<CharPos>("expect_selBegin");
    QTest::addColumn<CharPos>("selEnd");
    QTest::addColumn<CharPos>("expect_selEnd");
    QTest::addColumn<QString>("selText");
    QTest::addColumn<QString>("expect_selText");
    QTest::addColumn<int>("selCount");
    QTest::addColumn<int>("expect_selCount");
    QTest::addColumn<QList<int>>("statusChanges");
    QTest::addColumn<QList<int>>("expect_statusChanges");
    {
        clearContent();
        mEdit->clearSelection();
        QTestData& td = QTest::addRow("empty doc 1")<<mEdit->selBegin()<<CharPos{0,0};
        td<<mEdit->selEnd()<<CharPos{0,0};
        td<<mEdit->selText()<<"";
        td<<mEdit->selCount()<<0;
        td<<mStatusChanges<<QList<int>{};
    }
    {
        clearContent();
        mEdit->setSelBeginEnd(mEdit->fileBegin(),mEdit->fileBegin());
        QTestData& td = QTest::addRow("empty doc 2")<<mEdit->selBegin()<<CharPos{0,0};
        td<<mEdit->selEnd()<<CharPos{0,0};
        td<<mEdit->selText()<<"";
        td<<mEdit->selCount()<<0;
        td<<mStatusChanges<<QList<int>{};
    }
    {
        loadDemoFile();
        mEdit->setCaretAndSelection(CharPos{5,0},CharPos{0,0}, CharPos{5,0});
        QTestData& td = QTest::addRow("select in line")<<mEdit->selBegin()<<CharPos{0,0};
        td<<mEdit->selEnd()<<CharPos{5,0};
        td<<mEdit->selText()<<"#incl";
        td<<mEdit->selCount()<<5;
        td<<mStatusChanges<<QList<int>{StatusChange::CaretX | StatusChange::Selection};
    }
    {
        loadDemoFile();
        mEdit->setCaretAndSelection(CharPos{16,1},CharPos{0,1}, CharPos{16,1});
        QTestData& td = QTest::addRow("select from line begin to end")<<mEdit->selBegin()<<CharPos{0,1};
        td<<mEdit->selEnd()<<CharPos{16,1};
        td<<mEdit->selText()<<"#include <mutex>";
        td<<mEdit->selCount()<<16;
        td<<mStatusChanges<<QList<int>{StatusChange::CaretX | StatusChange::CaretY | StatusChange::Selection};
    }
    {
        loadDemoFile();
        mEdit->setCaretAndSelection(CharPos{0,2},CharPos{0,1}, CharPos{0,2});
        QTestData& td = QTest::addRow("select one whole line")<<mEdit->selBegin()<<CharPos{0,1};
        td<<mEdit->selEnd()<<CharPos{0,2};
        td<<mEdit->selText()<<"#include <mutex>" + mEdit->lineBreak();
        td<<mEdit->selCount()<<16+mEdit->lineBreak().length();
        td<<mStatusChanges<<QList<int>{ StatusChange::CaretY | StatusChange::Selection};
    }
    {
        loadDemoFile();
        mEdit->setCaretAndSelection(CharPos{11,1},CharPos{4,0}, CharPos{11,1});
        QTestData& td = QTest::addRow("select two lines")<<mEdit->selBegin()<<CharPos{4,0};
        td<<mEdit->selEnd()<<CharPos{11,1};
        td<<mEdit->selText()<<"lude <iostream>" + mEdit->lineBreak() + "#include <m";
        td<<mEdit->selCount()<<15+mEdit->lineBreak().length()+11;
        td<<mStatusChanges<<QList<int>{StatusChange::CaretX | StatusChange::CaretY | StatusChange::Selection};
    }
    {
        loadDemoFile();
        mEdit->selectAll();
        QTestData& td = QTest::addRow("select whole doc")<<mEdit->selBegin()<<mEdit->fileBegin();
        td<<mEdit->selEnd()<<mEdit->fileEnd();
        td<<mEdit->selText()<<mEdit->text();
        td<<mEdit->selCount()<<mEdit->text().length();
        td<<mStatusChanges<<QList<int>{ StatusChange::Selection};
    }
    {
        loadDemoFile();
        mEdit->setCaretPos(mEdit->fileBegin());
        mEdit->setSelBeginEnd(CharPos{0,0}, CharPos{0,5});
        mStatusChanges.clear();
        mEdit->clearSelection();
        QTestData& td = QTest::addRow("clear selection")<<mEdit->selBegin()<<mEdit->caretPos();
        td<<mEdit->selEnd()<<mEdit->caretPos();
        td<<mEdit->selText()<<"";
        td<<mEdit->selCount()<<0;
        td<<mStatusChanges<<QList<int>{StatusChange::Selection};
    }
    {
        loadDemoFile();
        mEdit->setSelBeginEnd(CharPos{0,0}, CharPos{0,5});
        mStatusChanges.clear();
        mEdit->setCaretPos(CharPos{0,10});
        QTestData& td = QTest::addRow("set caret would clear selection")<<mEdit->selBegin()<<CharPos{0,10};
        td<<mEdit->selEnd()<<CharPos{0,10};
        td<<mEdit->selText()<<"";
        td<<mEdit->selCount()<<0;
        td<<mStatusChanges<<QList<int>{StatusChange::Selection | StatusChange::CaretY};
    }
}

void TestQSyneditCpp::test_select()
{
    QFETCH(CharPos, selBegin);
    QFETCH(CharPos, expect_selBegin);
    QFETCH(CharPos, selEnd);
    QFETCH(CharPos, expect_selEnd);
    QFETCH(QString, selText);
    QFETCH(QString, expect_selText);
    QFETCH(int, selCount);
    QFETCH(int, expect_selCount);
    QFETCH(QList<int>, statusChanges);
    QFETCH(QList<int>, expect_statusChanges);
    QCOMPARE(selBegin, expect_selBegin);
    QCOMPARE(selEnd, expect_selEnd);
    QCOMPARE(selText, expect_selText);
    QCOMPARE(selCount, expect_selCount);
    QCOMPARE(statusChanges, expect_statusChanges);
}

void TestQSyneditCpp::test_clear()
{
    clearContent();
    QTest::keyPress(mEdit.get(), Qt::Key_A);
    QTest::keyPress(mEdit.get(), Qt::Key_Enter);
    QTest::keyPress(mEdit.get(), Qt::Key_B);
    QCOMPARE(mEdit->content(),QStringList({"a","b"}));
    mEdit->undo();
    QVERIFY(mEdit->canUndo());
    QVERIFY(mEdit->canRedo());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->processCommand(EditCommand::ClearAll);
    // clear deletes all lines but the last, which becomes the empty line
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{0});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mReparseStarts, QList<int>{0});
    QCOMPARE(mReparseCounts, QList<int>{1});
    QCOMPARE(mStatusChanges, QList<int>{StatusChange::ModifyChanged | StatusChange::CaretY});
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->canRedo());
    QVERIFY(!mEdit->modified());
    QVERIFY(mEdit->empty());
}

void TestQSyneditCpp::test_load_file()
{
    clearContent();
    QTest::keyPress(mEdit.get(), Qt::Key_A);
    QTest::keyPress(mEdit.get(), Qt::Key_Enter);
    QTest::keyPress(mEdit.get(), Qt::Key_B);
    QCOMPARE(mEdit->content(),QStringList({"a","b"}));
    mEdit->undo();
    QVERIFY(mEdit->canUndo());
    QVERIFY(mEdit->canRedo());
    QVERIFY(mEdit->modified());

    QCOMPARE(mEdit->codeBlockCount(), 0);

    clearSignalDatas();
    QByteArray encoding;
    mEdit->loadFromFile("resources/queue1.cpp",ENCODING_AUTO_DETECT,encoding);
    QCOMPARE(mInsertStartLines, QList<int>({0}));
    QCOMPARE(mInsertLineCounts, QList<int>({77}));
    QCOMPARE(mDeleteStartLines, QList<int>({0}));
    QCOMPARE(mDeleteLineCounts, QList<int>({2}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({77}));
    QCOMPARE(mStatusChanges,
             QList<int>{StatusChange::ModifyChanged | StatusChange::CaretY
                        | StatusChange::FileLoaded});
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->canRedo());
    QVERIFY(!mEdit->modified());
    QVERIFY(!mEdit->empty());

    QCOMPARE(mEdit->codeBlockCount(), 11);
    QVERIFY(mEdit->hasCodeBlock(13, 63));
    QCOMPARE(mEdit->subBlockCounts(13,63),3);
    QVERIFY(mEdit->hasCodeBlock(16, 36));
    QCOMPARE(mEdit->subBlockCounts(16,36),1);
    QVERIFY(mEdit->hasCodeBlock(17, 35));
    QCOMPARE(mEdit->subBlockCounts(17,35),1);
    QVERIFY(mEdit->hasCodeBlock(18, 34));
    QCOMPARE(mEdit->subBlockCounts(18,34),1);
    QVERIFY(mEdit->hasCodeBlock(20, 33));
    QCOMPARE(mEdit->subBlockCounts(20,33),1);
    QVERIFY(mEdit->hasCodeBlock(22, 24));
    QCOMPARE(mEdit->subBlockCounts(22,24),0);
    QVERIFY(mEdit->hasCodeBlock(39, 46));
    QCOMPARE(mEdit->subBlockCounts(39,46),0);
    QVERIFY(mEdit->hasCodeBlock(48, 55));
    QCOMPARE(mEdit->subBlockCounts(48,55),0);
    QVERIFY(mEdit->hasCodeBlock(66, 76));
    QCOMPARE(mEdit->subBlockCounts(66,76),1);
    QVERIFY(mEdit->hasCodeBlock(69, 75));
    QCOMPARE(mEdit->subBlockCounts(69,75),1);
    QVERIFY(mEdit->hasCodeBlock(70, 74));
    QCOMPARE(mEdit->subBlockCounts(70,74),0);
}

void TestQSyneditCpp::test_clear_all()
{
    clearContent();
    QTest::keyPress(mEdit.get(), Qt::Key_A);
    QTest::keyPress(mEdit.get(), Qt::Key_Enter);
    QTest::keyPress(mEdit.get(), Qt::Key_B);
    QCOMPARE(mEdit->content(),QStringList({"a","b"}));
    mEdit->undo();
    QVERIFY(mEdit->canUndo());
    QVERIFY(mEdit->canRedo());
    QVERIFY(mEdit->modified());

    QCOMPARE(mEdit->codeBlockCount(), 0);

    clearSignalDatas();
    mEdit->processCommand(EditCommand::ClearAll);
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->canRedo());
    QVERIFY(!mEdit->modified());
    QCOMPARE(mEdit->codeBlockCount(),0);
    QCOMPARE(mEdit->lineCount(),1);
    QCOMPARE(mEdit->lineText(),"");
    QCOMPARE(mEdit->content(), QStringList{""});
    QVERIFY(mEdit->empty());
    QCOMPARE(mEdit->caretPos(),CharPos({0,0}));
    QCOMPARE(mEdit->selBegin(),CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,0}));
    QVERIFY(!mEdit->selAvail());
    QCOMPARE(mEdit->selCount(),0);
    QCOMPARE(mEdit->selText(),QString{});
}

void TestQSyneditCpp::test_set_content_qstring()
{
    clearContent();
    QTest::keyPress(mEdit.get(), Qt::Key_A);
    QTest::keyPress(mEdit.get(), Qt::Key_Enter);
    QTest::keyPress(mEdit.get(), Qt::Key_B);
    QCOMPARE(mEdit->content(),QStringList({"a","b"}));
    mEdit->undo();
    QVERIFY(mEdit->canUndo());
    QVERIFY(mEdit->canRedo());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    QByteArray encoding;
    mEdit->loadContent("123\nabc\n456");
    QCOMPARE(mEdit->content(),QStringList({"123","abc","456"}));
    QCOMPARE(mInsertStartLines, QList<int>({0}));
    QCOMPARE(mInsertLineCounts, QList<int>({3}));
    QCOMPARE(mDeleteStartLines, QList<int>({0}));
    QCOMPARE(mDeleteLineCounts, QList<int>({2}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({3}));
    QCOMPARE(mStatusChanges, QList<int>{ StatusChange::ModifyChanged | StatusChange::CaretY});
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->canRedo());
    QVERIFY(!mEdit->modified());
    QVERIFY(!mEdit->empty());
}

void TestQSyneditCpp::test_set_content_qstringlist()
{
    clearContent();
    QTest::keyPress(mEdit.get(), Qt::Key_A);
    QTest::keyPress(mEdit.get(), Qt::Key_Enter);
    QTest::keyPress(mEdit.get(), Qt::Key_B);
    QCOMPARE(mEdit->content(),QStringList({"a","b"}));
    mEdit->undo();
    QVERIFY(mEdit->canUndo());
    QVERIFY(mEdit->canRedo());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->loadContent({"123","456","789"});
    QCOMPARE(mEdit->content(),QStringList({"123","456","789"}));
    QCOMPARE(mInsertStartLines, QList<int>({0}));
    QCOMPARE(mInsertLineCounts, QList<int>({3}));
    QCOMPARE(mDeleteStartLines, QList<int>({0}));
    QCOMPARE(mDeleteLineCounts, QList<int>({2}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({3}));
    QCOMPARE(mStatusChanges, QList<int>{ StatusChange::ModifyChanged | StatusChange::CaretY});
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->canRedo());
    QVERIFY(!mEdit->modified());
    QVERIFY(!mEdit->empty());
}

void QSynedit::TestQSyneditCpp::test_input_chars_in_empty_file()
{
    clearContent();
    QTest::keyPress(mEdit.get(),'a');
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    clearReparseDatas();
    QTest::keyPress(mEdit.get(),'b');
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QTest::keyPress(mEdit.get(),'c');
    QTest::keyPress(mEdit.get(),' ');
    QTest::keyPress(mEdit.get(),' ');
    QTest::keyPress(mEdit.get(),'a');
    QTest::keyPress(mEdit.get(),'b');
    QTest::keyPress(mEdit.get(),'c');
    QCOMPARE(mEdit->content(),QStringList{"abc  abc"});
    QCOMPARE(mEdit->caretPos(),CharPos(8,0));
    QCOMPARE(mEdit->selBegin(),CharPos(8,0));
    QCOMPARE(mEdit->selEnd(),CharPos(8,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified | StatusChange::ModifyChanged),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    //undo to end
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{"abc  "});
    QCOMPARE(mEdit->caretPos(),CharPos(5,0));
    QCOMPARE(mEdit->selBegin(),CharPos(5,0));
    QCOMPARE(mEdit->selEnd(),CharPos(5,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{"abc"});
    QCOMPARE(mEdit->caretPos(),CharPos(3,0));
    QCOMPARE(mEdit->selBegin(),CharPos(3,0));
    QCOMPARE(mEdit->selEnd(),CharPos(3,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->undo();
    QVERIFY(!mEdit->canUndo());
    QCOMPARE(mEdit->content(),QStringList{""});
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::ModifyChanged),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));
    QVERIFY(mEdit->empty());
    QVERIFY(!mEdit->modified());

    //redo to end
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),QStringList{"abc"});
    QCOMPARE(mEdit->caretPos(),CharPos(3,0));
    QCOMPARE(mEdit->selBegin(),CharPos(3,0));
    QCOMPARE(mEdit->selEnd(),CharPos(3,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::ModifyChanged | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),QStringList{"abc  "});
    QCOMPARE(mEdit->caretPos(),CharPos(5,0));
    QCOMPARE(mEdit->selBegin(),CharPos(5,0));
    QCOMPARE(mEdit->selEnd(),CharPos(5,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->redo();
    QVERIFY(!mEdit->canRedo());
    QCOMPARE(mEdit->content(),QStringList{"abc  abc"});
    QCOMPARE(mEdit->caretPos(),CharPos(8,0));
    QCOMPARE(mEdit->selBegin(),CharPos(8,0));
    QCOMPARE(mEdit->selEnd(),CharPos(8,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    //undo to end again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{"abc  "});
    QCOMPARE(mEdit->caretPos(),CharPos(5,0));
    QCOMPARE(mEdit->selBegin(),CharPos(5,0));
    QCOMPARE(mEdit->selEnd(),CharPos(5,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{"abc"});
    QCOMPARE(mEdit->caretPos(),CharPos(3,0));
    QCOMPARE(mEdit->selBegin(),CharPos(3,0));
    QCOMPARE(mEdit->selEnd(),CharPos(3,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->undo();
    QVERIFY(!mEdit->canUndo());
    QCOMPARE(mEdit->content(),QStringList{""});
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::ModifyChanged),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));
    QVERIFY(mEdit->empty());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_input_chars_in_empty_file_overwrite_mode()
{
    mEdit->setInsertMode(false);
    clearContent();
    QTest::keyPress(mEdit.get(),'a');
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    clearReparseDatas();
    QTest::keyPress(mEdit.get(),'b');
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QTest::keyPress(mEdit.get(),'c');
    QTest::keyPress(mEdit.get(),' ');
    QTest::keyPress(mEdit.get(),' ');
    QTest::keyPress(mEdit.get(),'a');
    QTest::keyPress(mEdit.get(),'b');
    QTest::keyPress(mEdit.get(),'c');
    QCOMPARE(mEdit->content(),QStringList{"abc  abc"});
    QCOMPARE(mEdit->caretPos(),CharPos(8,0));
    QCOMPARE(mEdit->selBegin(),CharPos(8,0));
    QCOMPARE(mEdit->selEnd(),CharPos(8,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified | StatusChange::ModifyChanged),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    //undo to end
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{"abc  "});
    QCOMPARE(mEdit->caretPos(),CharPos(5,0));
    QCOMPARE(mEdit->selBegin(),CharPos(5,0));
    QCOMPARE(mEdit->selEnd(),CharPos(5,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{"abc"});
    QCOMPARE(mEdit->caretPos(),CharPos(3,0));
    QCOMPARE(mEdit->selBegin(),CharPos(3,0));
    QCOMPARE(mEdit->selEnd(),CharPos(3,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->undo();
    QVERIFY(!mEdit->canUndo());
    QCOMPARE(mEdit->content(),QStringList{""});
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::ModifyChanged),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));
    QVERIFY(mEdit->empty());
    QVERIFY(!mEdit->modified());

    //redo to end
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),QStringList{"abc"});
    QCOMPARE(mEdit->caretPos(),CharPos(3,0));
    QCOMPARE(mEdit->selBegin(),CharPos(3,0));
    QCOMPARE(mEdit->selEnd(),CharPos(3,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::ModifyChanged | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),QStringList{"abc  "});
    QCOMPARE(mEdit->caretPos(),CharPos(5,0));
    QCOMPARE(mEdit->selBegin(),CharPos(5,0));
    QCOMPARE(mEdit->selEnd(),CharPos(5,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->redo();
    QVERIFY(!mEdit->canRedo());
    QCOMPARE(mEdit->content(),QStringList{"abc  abc"});
    QCOMPARE(mEdit->caretPos(),CharPos(8,0));
    QCOMPARE(mEdit->selBegin(),CharPos(8,0));
    QCOMPARE(mEdit->selEnd(),CharPos(8,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    //undo to end again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{"abc  "});
    QCOMPARE(mEdit->caretPos(),CharPos(5,0));
    QCOMPARE(mEdit->selBegin(),CharPos(5,0));
    QCOMPARE(mEdit->selEnd(),CharPos(5,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{"abc"});
    QCOMPARE(mEdit->caretPos(),CharPos(3,0));
    QCOMPARE(mEdit->selBegin(),CharPos(3,0));
    QCOMPARE(mEdit->selEnd(),CharPos(3,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->undo();
    QVERIFY(!mEdit->canUndo());
    QCOMPARE(mEdit->content(),QStringList{""});
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::ModifyChanged),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));
    QVERIFY(mEdit->empty());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_input_char_when_select_all()
{
    QStringList text1({
                          "#include <iostream>",
                          "int main() {",
                          " return 0;",
                          "}"
                      });
    QStringList text2({
                          "#",
                      });

    mEdit->loadContent(text1);
    mEdit->setCaretPos(mEdit->fileEnd());
    mEdit->selectAll();
    clearSignalDatas();
    QTest::keyPress(mEdit.get(), '#');
    QCOMPARE(mEdit->content(),text2);
    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);

}

void TestQSyneditCpp::test_input_chars_at_file_begin_end()
{
    QStringList text1({
                          "#include <iostream>",
                          "int main() {",
                          " return 0;",
                          "}"
                      });
    QStringList text2({
                          "ab#include <iostream>",
                          "int main() {",
                          " return 0;",
                          "}cd"
                      });
    QStringList text3({
                          "ab#include <iostream>",
                          "int main() {",
                          " return 0;",
                          "}"
                      });
    mEdit->loadContent(text1);
    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_A);
    QTest::keyPress(mEdit.get(), Qt::Key_B);
    mEdit->setCaretPos(mEdit->fileEnd());
    QTest::keyPress(mEdit.get(), Qt::Key_C);
    QTest::keyPress(mEdit.get(), Qt::Key_D);
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(3,3));
    QCOMPARE(mEdit->selBegin(),CharPos(3,3));
    QCOMPARE(mEdit->selEnd(),CharPos(3,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified | StatusChange::ModifyChanged),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::CaretY),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,0,3,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1,1}));
    QCOMPARE(mEdit->codeBlockCount(),1);
    QVERIFY(mEdit->hasCodeBlock(1,3));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(),CharPos(1,3));
    QCOMPARE(mEdit->selBegin(),CharPos(1,3));
    QCOMPARE(mEdit->selEnd(),CharPos(1,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::CaretY | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
    QCOMPARE(mEdit->codeBlockCount(),1);
    QVERIFY(mEdit->hasCodeBlock(1,3));

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(),CharPos(2,0));
    QCOMPARE(mEdit->selBegin(),CharPos(2,0));
    QCOMPARE(mEdit->selEnd(),CharPos(2,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX  | StatusChange::Modified | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(3,3));
    QCOMPARE(mEdit->selBegin(),CharPos(3,3));
    QCOMPARE(mEdit->selEnd(),CharPos(3,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX  | StatusChange::Modified | StatusChange::CaretY),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(!mEdit->canRedo());
    QCOMPARE(mEdit->codeBlockCount(),1);
    QVERIFY(mEdit->hasCodeBlock(1,3));
    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(),CharPos(1,3));
    QCOMPARE(mEdit->selBegin(),CharPos(1,3));
    QCOMPARE(mEdit->selEnd(),CharPos(1,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::CaretY | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
    QCOMPARE(mEdit->codeBlockCount(),1);
    QVERIFY(mEdit->hasCodeBlock(1,3));
}

void TestQSyneditCpp::test_input_chars_at_file_begin_end_overwrite_mode()
{
    mEdit->setInsertMode(false);
    QStringList text1({
                          "#include <iostream>",
                          "int main() {",
                          " return 0;",
                          "}"
                      });
    QStringList text2({
                          "abnclude <iostream>",
                          "int main() {",
                          " return 0;",
                          "}"
                      });
    QStringList text3({
                          "abnclude <iostream>",
                          "int main() {",
                          " return 0;",
                          "cd"
                      });
    QStringList text4({
                          "abnclude <iostream>",
                          "int main() {",
                          " return 0   ",
                          "cd"
                      });
    mEdit->loadContent(text1);
    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_A);
    QTest::keyPress(mEdit.get(), Qt::Key_B);
    QCOMPARE(mEdit->content(), text2);
    QCOMPARE(mEdit->caretPos(),CharPos(2,0));
    QCOMPARE(mEdit->selBegin(),CharPos(2,0));
    QCOMPARE(mEdit->selEnd(),CharPos(2,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified | StatusChange::ModifyChanged),
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    mEdit->setCaretPos(CharPos{0,3});
    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_C);
    QTest::keyPress(mEdit.get(), Qt::Key_D);
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(),CharPos(2,3));
    QCOMPARE(mEdit->selBegin(),CharPos(2,3));
    QCOMPARE(mEdit->selEnd(),CharPos(2,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    mEdit->setCaretPos(CharPos{9,2});
    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_Space);
    QTest::keyPress(mEdit.get(), Qt::Key_Space);
    QTest::keyPress(mEdit.get(), Qt::Key_Space);
    QCOMPARE(mEdit->content(),text4);
    QCOMPARE(mEdit->caretPos(),CharPos(12,2));
    QCOMPARE(mEdit->selBegin(),CharPos(12,2));
    QCOMPARE(mEdit->selEnd(),CharPos(12,2));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({2,2,2}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(),CharPos(9,2));
    QCOMPARE(mEdit->selBegin(),CharPos(9,2));
    QCOMPARE(mEdit->selEnd(),CharPos(9,2));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({2,2,2}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(0,3));
    QCOMPARE(mEdit->selBegin(),CharPos(0,3));
    QCOMPARE(mEdit->selEnd(),CharPos(0,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::CaretY | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretY | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(), text2);
    QCOMPARE(mEdit->caretPos(),CharPos(2,0));
    QCOMPARE(mEdit->selBegin(),CharPos(2,0));
    QCOMPARE(mEdit->selEnd(),CharPos(2,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(),CharPos(2,3));
    QCOMPARE(mEdit->selBegin(),CharPos(2,3));
    QCOMPARE(mEdit->selEnd(),CharPos(2,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretY | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text4);
    QCOMPARE(mEdit->caretPos(),CharPos(12,2));
    QCOMPARE(mEdit->selBegin(),CharPos(12,2));
    QCOMPARE(mEdit->selEnd(),CharPos(12,2));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::CaretY | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({2,2,2}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));

    QVERIFY(!mEdit->canRedo());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(),CharPos(9,2));
    QCOMPARE(mEdit->selBegin(),CharPos(9,2));
    QCOMPARE(mEdit->selEnd(),CharPos(9,2));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({2,2,2}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(0,3));
    QCOMPARE(mEdit->selBegin(),CharPos(0,3));
    QCOMPARE(mEdit->selEnd(),CharPos(0,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::CaretY | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretY | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void QSynedit::TestQSyneditCpp::test_input_chars_in_file()
{
    QStringList text1{
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        "int main() {ab{}",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    mEdit->loadContent(text1);
    QCOMPARE(mEdit->codeBlockCount(),3);
    QVERIFY(mEdit->hasCodeBlock(0,5));
    QCOMPARE(mEdit->subBlockCounts(0,5),1);
    QVERIFY(mEdit->hasCodeBlock(2,4));
    QCOMPARE(mEdit->subBlockCounts(2,4),0);
    QVERIFY(mEdit->hasCodeBlock(6,8));

    mEdit->setCaretPos(CharPos{12,0});
    clearSignalDatas();
    QTest::keyPress(mEdit.get(),'a');
    QCOMPARE(mEdit->lineText(0),"int main() {a");
    QCOMPARE(mEdit->caretPos(),CharPos(13,0));
    QCOMPARE(mEdit->selBegin(),CharPos(13,0));
    QCOMPARE(mEdit->selEnd(),CharPos(13,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QTest::keyPress(mEdit.get(),'b');
    QCOMPARE(mEdit->codeBlockCount(),3);
    QVERIFY(mEdit->hasCodeBlock(0,5));
    QVERIFY(mEdit->hasCodeBlock(2,4));
    QVERIFY(mEdit->hasCodeBlock(6,8));

    clearSignalDatas();
    QTest::keyPress(mEdit.get(),'{');
    QCOMPARE(mEdit->lineText(0),"int main() {ab{");
    QCOMPARE(mEdit->caretPos(),CharPos(15,0));
    QCOMPARE(mEdit->selBegin(),CharPos(15,0));
    QCOMPARE(mEdit->selEnd(),CharPos(15,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({9}));
    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,5));
    QVERIFY(mEdit->hasCodeBlock(2,4));
    QVERIFY(mEdit->hasCodeBlock(6,8));

    clearSignalDatas();
    QTest::keyPress(mEdit.get(),'}');
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(16,0));
    QCOMPARE(mEdit->selBegin(),CharPos(16,0));
    QCOMPARE(mEdit->selEnd(),CharPos(16,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({9}));
    QCOMPARE(mEdit->codeBlockCount(),3);
    QVERIFY(mEdit->hasCodeBlock(0,5));
    QVERIFY(mEdit->hasCodeBlock(2,4));
    QVERIFY(mEdit->hasCodeBlock(6,8));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->lineText(0),"int main() {ab");
    QCOMPARE(mEdit->caretPos(),CharPos(14,0));
    QCOMPARE(mEdit->selBegin(),CharPos(14,0));
    QCOMPARE(mEdit->selEnd(),CharPos(14,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({9,9}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(12,0));
    QCOMPARE(mEdit->selBegin(),CharPos(12,0));
    QCOMPARE(mEdit->selEnd(),CharPos(12,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(!mEdit->canUndo());

    //Redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->lineText(0),"int main() {ab");
    QCOMPARE(mEdit->caretPos(),CharPos(14,0));
    QCOMPARE(mEdit->selBegin(),CharPos(14,0));
    QCOMPARE(mEdit->selEnd(),CharPos(14,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->lineText(0),"int main() {ab{}");
    QCOMPARE(mEdit->caretPos(),CharPos(16,0));
    QCOMPARE(mEdit->selBegin(),CharPos(16,0));
    QCOMPARE(mEdit->selEnd(),CharPos(16,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                  }));
     QCOMPARE(mReparseStarts, QList<int>({0,0}));
     QCOMPARE(mReparseCounts, QList<int>({9,9}));
     QCOMPARE(mEdit->codeBlockCount(),3);
     QVERIFY(mEdit->hasCodeBlock(0,5));
     QVERIFY(mEdit->hasCodeBlock(2,4));
     QVERIFY(mEdit->hasCodeBlock(6,8));

     //undo agin
     clearSignalDatas();
     mEdit->undo();
     QCOMPARE(mEdit->lineText(0),"int main() {ab");
     QCOMPARE(mEdit->caretPos(),CharPos(14,0));
     QCOMPARE(mEdit->selBegin(),CharPos(14,0));
     QCOMPARE(mEdit->selEnd(),CharPos(14,0));
     QCOMPARE(mInsertStartLines, QList<int>{});
     QCOMPARE(mInsertLineCounts, QList<int>{});
     QCOMPARE(mDeleteStartLines, QList<int>{});
     QCOMPARE(mLineMovedFroms, QList<int>{});
     QCOMPARE(mStatusChanges,
              QList<int>({
                                       (StatusChange::CaretX | StatusChange::Modified),
              }));
     QCOMPARE(mReparseStarts, QList<int>({0,0}));
     QCOMPARE(mReparseCounts, QList<int>({9,9}));

     clearSignalDatas();
     mEdit->undo();
     QCOMPARE(mEdit->content(),text1);
     QCOMPARE(mEdit->caretPos(),CharPos(12,0));
     QCOMPARE(mEdit->selBegin(),CharPos(12,0));
     QCOMPARE(mEdit->selEnd(),CharPos(12,0));
     QCOMPARE(mInsertStartLines, QList<int>{});
     QCOMPARE(mInsertLineCounts, QList<int>{});
     QCOMPARE(mDeleteStartLines, QList<int>{});
     QCOMPARE(mLineMovedFroms, QList<int>{});
     QCOMPARE(mStatusChanges,
              QList<int>({
                                       (StatusChange::CaretX | StatusChange::ModifyChanged),
              }));
     QCOMPARE(mReparseStarts, QList<int>({0,0}));
     QCOMPARE(mReparseCounts, QList<int>({1,1}));
     QVERIFY(!mEdit->canUndo());
     QCOMPARE(mEdit->codeBlockCount(),3);
     QVERIFY(mEdit->hasCodeBlock(0,5));
     QVERIFY(mEdit->hasCodeBlock(2,4));
     QVERIFY(mEdit->hasCodeBlock(6,8));
}

void TestQSyneditCpp::test_input_char_at_end_of_first_line_of_collapsed_block()
{
    QStringList text1{
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    mEdit->loadContent(text1);
    QCOMPARE(mEdit->codeBlockCount(),3);
    QVERIFY(mEdit->hasCodeBlock(0,5));
    QCOMPARE(mEdit->subBlockCounts(0,5),1);
    QVERIFY(mEdit->hasCodeBlock(2,4));
    QCOMPARE(mEdit->subBlockCounts(2,4),0);
    QVERIFY(mEdit->hasCodeBlock(6,8));
    QCOMPARE(mEdit->subBlockCounts(6,8),0);

    mEdit->collapse(0,5);
    mEdit->collapse(2,4);
    QVERIFY(mEdit->isCollapsed(0,5));
    QVERIFY(mEdit->isCollapsed(2,4));
    QVERIFY(!mEdit->isCollapsed(6,8));

    QTest::keyPress(mEdit.get(),Qt::Key_End);
    QTest::keyPress(mEdit.get(),'}');
    QCOMPARE(mEdit->codeBlockCount(),2);
    QVERIFY(mEdit->hasCodeBlock(2,4));
    QCOMPARE(mEdit->subBlockCounts(2,4),0);
    QVERIFY(mEdit->hasCodeBlock(6,8));
    QCOMPARE(mEdit->subBlockCounts(6,8),0);
    QVERIFY(!mEdit->isCollapsed(0,5));
    QVERIFY(mEdit->isCollapsed(2,4));
    QVERIFY(!mEdit->isCollapsed(6,8));
}

void TestQSyneditCpp::test_input_string_in_empty_file()
{
    clearContent();
    mEdit->processCommand(EditCommand::ImeStr, "你好呀");
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    clearReparseDatas();
    mEdit->processCommand(EditCommand::ImeStr,"小N");
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QTest::keyPress(mEdit.get(),' ');
    QTest::keyPress(mEdit.get(),' ');
    mEdit->processCommand(EditCommand::ImeStr,"天天");
    mEdit->processCommand(EditCommand::ImeStr,"天晴");
    QTest::keyPress(mEdit.get(),'a');
    QTest::keyPress(mEdit.get(),'b');
    mEdit->processCommand(EditCommand::ImeStr,"小米");
    mEdit->processCommand(EditCommand::ImeStr,"爱吃");
    QCOMPARE(mEdit->content(),QStringList{"你好呀小N  天天天晴ab小米爱吃"});
    QCOMPARE(mEdit->caretPos(),CharPos(17,0));
    QCOMPARE(mEdit->selBegin(),CharPos(17,0));
    QCOMPARE(mEdit->selEnd(),CharPos(17,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified | StatusChange::ModifyChanged),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{"你好呀小N  天天天晴ab"});
    QCOMPARE(mEdit->caretPos(),CharPos(13,0));
    QCOMPARE(mEdit->selBegin(),CharPos(13,0));
    QCOMPARE(mEdit->selEnd(),CharPos(13,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{"你好呀小N  天天天晴"});
    QCOMPARE(mEdit->caretPos(),CharPos(11,0));
    QCOMPARE(mEdit->selBegin(),CharPos(11,0));
    QCOMPARE(mEdit->selEnd(),CharPos(11,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{"你好呀小N  "});
    QCOMPARE(mEdit->caretPos(),CharPos(7,0));
    QCOMPARE(mEdit->selBegin(),CharPos(7,0));
    QCOMPARE(mEdit->selEnd(),CharPos(7,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{"你好呀小N"});
    QCOMPARE(mEdit->caretPos(),CharPos(5,0));
    QCOMPARE(mEdit->selBegin(),CharPos(5,0));
    QCOMPARE(mEdit->selEnd(),CharPos(5,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{""});
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::ModifyChanged),
             }));

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),QStringList{"你好呀小N"});
    QCOMPARE(mEdit->caretPos(),CharPos(5,0));
    QCOMPARE(mEdit->selBegin(),CharPos(5,0));
    QCOMPARE(mEdit->selEnd(),CharPos(5,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified | StatusChange::ModifyChanged),
             }));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),QStringList{"你好呀小N  "});
    QCOMPARE(mEdit->caretPos(),CharPos(7,0));
    QCOMPARE(mEdit->selBegin(),CharPos(7,0));
    QCOMPARE(mEdit->selEnd(),CharPos(7,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),QStringList{"你好呀小N  天天天晴"});
    QCOMPARE(mEdit->caretPos(),CharPos(11,0));
    QCOMPARE(mEdit->selBegin(),CharPos(11,0));
    QCOMPARE(mEdit->selEnd(),CharPos(11,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),QStringList{"你好呀小N  天天天晴ab"});
    QCOMPARE(mEdit->caretPos(),CharPos(13,0));
    QCOMPARE(mEdit->selBegin(),CharPos(13,0));
    QCOMPARE(mEdit->selEnd(),CharPos(13,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),QStringList{"你好呀小N  天天天晴ab小米爱吃"});
    QCOMPARE(mEdit->caretPos(),CharPos(17,0));
    QCOMPARE(mEdit->selBegin(),CharPos(17,0));
    QCOMPARE(mEdit->selEnd(),CharPos(17,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{"你好呀小N  天天天晴ab"});
    QCOMPARE(mEdit->caretPos(),CharPos(13,0));
    QCOMPARE(mEdit->selBegin(),CharPos(13,0));
    QCOMPARE(mEdit->selEnd(),CharPos(13,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{"你好呀小N  天天天晴"});
    QCOMPARE(mEdit->caretPos(),CharPos(11,0));
    QCOMPARE(mEdit->selBegin(),CharPos(11,0));
    QCOMPARE(mEdit->selEnd(),CharPos(11,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{"你好呀小N  "});
    QCOMPARE(mEdit->caretPos(),CharPos(7,0));
    QCOMPARE(mEdit->selBegin(),CharPos(7,0));
    QCOMPARE(mEdit->selEnd(),CharPos(7,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{"你好呀小N"});
    QCOMPARE(mEdit->caretPos(),CharPos(5,0));
    QCOMPARE(mEdit->selBegin(),CharPos(5,0));
    QCOMPARE(mEdit->selEnd(),CharPos(5,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{""});
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::ModifyChanged),
                                  }));
}

void TestQSyneditCpp::test_input_string_in_overwrite_mode()
{
    mEdit->setInsertMode(false);
    QStringList text1({
                          "#include <iostream>",
                          "int main() {",
                          " return 0;",
                          "}"
                      });
    QStringList text2({
                          "张三李四lude <iostream>",
                          "int main() {",
                          " return 0;",
                          "}"
                      });
    QStringList text3({
                          "张三李四lude <iostream>",
                          "int main() {",
                          " return 0;",
                          "王五孙六"
                      });

    mEdit->loadContent(text1);
    clearSignalDatas();
    mEdit->processCommand(EditCommand::ImeStr, "张三");
    mEdit->processCommand(EditCommand::ImeStr, "李四");
    QCOMPARE(mEdit->content(), text2);
    QCOMPARE(mEdit->caretPos(),CharPos(4,0));
    QCOMPARE(mEdit->selBegin(),CharPos(4,0));
    QCOMPARE(mEdit->selEnd(),CharPos(4,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified | StatusChange::ModifyChanged),
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    mEdit->setCaretPos(CharPos{0,3});
    clearSignalDatas();
    mEdit->processCommand(EditCommand::ImeStr, "王五");
    mEdit->processCommand(EditCommand::ImeStr, "孙六");
    QCOMPARE(mEdit->content(), text3);
    QCOMPARE(mEdit->caretPos(),CharPos(4,3));
    QCOMPARE(mEdit->selBegin(),CharPos(4,3));
    QCOMPARE(mEdit->selEnd(),CharPos(4,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->caretPos(),CharPos(0,3));
    QCOMPARE(mEdit->selBegin(),CharPos(0,3));
    QCOMPARE(mEdit->selEnd(),CharPos(0,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(), text1);
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretY | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(), text2);
    QCOMPARE(mEdit->caretPos(),CharPos(4,0));
    QCOMPARE(mEdit->selBegin(),CharPos(4,0));
    QCOMPARE(mEdit->selEnd(),CharPos(4,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(), text3);
    QCOMPARE(mEdit->caretPos(),CharPos(4,3));
    QCOMPARE(mEdit->selBegin(),CharPos(4,3));
    QCOMPARE(mEdit->selEnd(),CharPos(4,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretY | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    QVERIFY(!mEdit->canRedo());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->caretPos(),CharPos(0,3));
    QCOMPARE(mEdit->selBegin(),CharPos(0,3));
    QCOMPARE(mEdit->selEnd(),CharPos(0,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(), text1);
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretY | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_input_input_chars_undo()
{
    QStringList text {
        "01234",
    };
    QStringList text1 {
        "0abc1234",
    };
    QStringList text2 {
        "0abc1efg234",
    };
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretPos(CharPos{1,0});
    QTest::keyPress(mEdit.get(),'a');
    QTest::keyPress(mEdit.get(),'b');
    QTest::keyPress(mEdit.get(),'c');
    QCOMPARE(mEdit->content(),text1);
    QTest::keyPress(mEdit.get(),Qt::Key_Right);
    QTest::keyPress(mEdit.get(),'e');
    QTest::keyPress(mEdit.get(),'f');
    QTest::keyPress(mEdit.get(),'g');
    QCOMPARE(mEdit->content(),text2);

    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    mEdit->undo();
    QCOMPARE(mEdit->content(),text);
}

void TestQSyneditCpp::test_input_tab_in_empty_file()
{
    clearContent();
    mEdit->processCommand(EditCommand::Tab);
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    clearReparseDatas();
    QTest::keyPress(mEdit.get(),'b');
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QTest::keyPress(mEdit.get(),'c');
    mEdit->processCommand(EditCommand::Tab);
    mEdit->processCommand(EditCommand::Tab);
    QTest::keyPress(mEdit.get(),'a');
    QTest::keyPress(mEdit.get(),'b');
    QTest::keyPress(mEdit.get(),'c');
    QCOMPARE(mEdit->content(),QStringList{"\tbc\t\tabc"});
    QCOMPARE(mEdit->caretPos(),CharPos(8,0));
    QCOMPARE(mEdit->selBegin(),CharPos(8,0));
    QCOMPARE(mEdit->selEnd(),CharPos(8,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified | StatusChange::ModifyChanged),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    //undo to end
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{"\tbc\t\t"});
    QCOMPARE(mEdit->caretPos(),CharPos(5,0));
    QCOMPARE(mEdit->selBegin(),CharPos(5,0));
    QCOMPARE(mEdit->selEnd(),CharPos(5,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{"\tbc"});
    QCOMPARE(mEdit->caretPos(),CharPos(3,0));
    QCOMPARE(mEdit->selBegin(),CharPos(3,0));
    QCOMPARE(mEdit->selEnd(),CharPos(3,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{"\t"});
    QCOMPARE(mEdit->caretPos(),CharPos(1,0));
    QCOMPARE(mEdit->selBegin(),CharPos(1,0));
    QCOMPARE(mEdit->selEnd(),CharPos(1,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->undo();
    QVERIFY(!mEdit->canUndo());
    QCOMPARE(mEdit->content(),QStringList{""});
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::ModifyChanged),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->empty());
    QVERIFY(!mEdit->modified());

    //redo to end
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),QStringList{"\t"});
    QCOMPARE(mEdit->caretPos(),CharPos(1,0));
    QCOMPARE(mEdit->selBegin(),CharPos(1,0));
    QCOMPARE(mEdit->selEnd(),CharPos(1,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::ModifyChanged | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),QStringList{"\tbc"});
    QCOMPARE(mEdit->caretPos(),CharPos(3,0));
    QCOMPARE(mEdit->selBegin(),CharPos(3,0));
    QCOMPARE(mEdit->selEnd(),CharPos(3,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),QStringList{"\tbc\t\t"});
    QCOMPARE(mEdit->caretPos(),CharPos(5,0));
    QCOMPARE(mEdit->selBegin(),CharPos(5,0));
    QCOMPARE(mEdit->selEnd(),CharPos(5,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->redo();
    QVERIFY(!mEdit->canRedo());
    QCOMPARE(mEdit->content(),QStringList{"\tbc\t\tabc"});
    QCOMPARE(mEdit->caretPos(),CharPos(8,0));
    QCOMPARE(mEdit->selBegin(),CharPos(8,0));
    QCOMPARE(mEdit->selEnd(),CharPos(8,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    //undo to end again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{"\tbc\t\t"});
    QCOMPARE(mEdit->caretPos(),CharPos(5,0));
    QCOMPARE(mEdit->selBegin(),CharPos(5,0));
    QCOMPARE(mEdit->selEnd(),CharPos(5,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{"\tbc"});
    QCOMPARE(mEdit->caretPos(),CharPos(3,0));
    QCOMPARE(mEdit->selBegin(),CharPos(3,0));
    QCOMPARE(mEdit->selEnd(),CharPos(3,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{"\t"});
    QCOMPARE(mEdit->caretPos(),CharPos(1,0));
    QCOMPARE(mEdit->selBegin(),CharPos(1,0));
    QCOMPARE(mEdit->selEnd(),CharPos(1,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(!mEdit->empty());
    QVERIFY(mEdit->modified());

    clearSignalDatas();
    mEdit->undo();
    QVERIFY(!mEdit->canUndo());
    QCOMPARE(mEdit->content(),QStringList{""});
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::ModifyChanged),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->empty());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_block_indent()
{

    QStringList text1({
                          "#include <iostream>",
                          "int main() {",
                          " return 0;",
                          "}"
                      });
    QStringList text2({
                          "\t#include <iostream>",
                          "\tint main() {",
                          "\t return 0;",
                          "\t}"
                      });
    mEdit->loadContent(text1);
    mEdit->setCaretPos(mEdit->fileEnd());
    mEdit->selectAll();
    clearSignalDatas();
    mEdit->processCommand(EditCommand::BlockIndent);
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(2,3));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(2,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                            (StatusChange::CaretX | StatusChange::Modified | StatusChange::ModifyChanged | StatusChange::Selection),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,1,2,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1,1}));
    QCOMPARE(mEdit->codeBlockCount(),1);
    QVERIFY(mEdit->hasCodeBlock(1,3));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(1,3));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(1,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::ModifyChanged | StatusChange::Selection),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,2,1,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1,1}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(2,3));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(2,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                            (StatusChange::CaretX | StatusChange::Modified | StatusChange::ModifyChanged | StatusChange::Selection),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,1,2,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1,1}));
    QVERIFY(!mEdit->canRedo());
    QVERIFY(mEdit->modified());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(1,3));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(1,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::ModifyChanged | StatusChange::Selection),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,2,1,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1,1}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_block_unindent()
{
    QStringList text1({
                          "\t#include <iostream>",
                          "\tint main() {",
                          "\t return 0;",
                          "\t}"
                      });
    QStringList text2({
                          "#include <iostream>",
                          "int main() {",
                          " return 0;",
                          "}"
                      });
    mEdit->loadContent(text1);
    mEdit->setCaretPos(mEdit->fileEnd());
    mEdit->selectAll();
    clearSignalDatas();
    mEdit->processCommand(EditCommand::BlockUnindent);
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(1,3));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(1,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                            (StatusChange::CaretX | StatusChange::Modified | StatusChange::ModifyChanged | StatusChange::Selection),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,1,2,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1,1}));
    QCOMPARE(mEdit->codeBlockCount(),1);
    QVERIFY(mEdit->hasCodeBlock(1,3));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(2,3));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(2,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::ModifyChanged | StatusChange::Selection),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,2,1,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1,1}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(1,3));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(1,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                            (StatusChange::CaretX | StatusChange::Modified | StatusChange::ModifyChanged | StatusChange::Selection),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,1,2,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1,1}));
    QVERIFY(!mEdit->canRedo());
    QVERIFY(mEdit->modified());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(2,3));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(2,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::ModifyChanged | StatusChange::Selection),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,2,1,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1,1}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

}

void TestQSyneditCpp::test_replace_line_in_empty_file()
{
    clearContent();

    clearSignalDatas();
    mEdit->replaceLine(0,"1123");
    QCOMPARE(mEdit->content(),QStringList{"1123"});
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{""});
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),QStringList{"1123"});
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    QVERIFY(!mEdit->canRedo());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList{""});
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_replace_line_at_file_begin_end()
{
    QStringList text1{
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "lalalala"
    };
    QStringList text3{
        "123",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "lalalala"
    };
    mEdit->loadContent(text1);
    QCOMPARE(mEdit->codeBlockCount(), 3);

    mEdit->setCaretAndSelection(CharPos{1,8},CharPos{0,8},CharPos{1,8});
    clearSignalDatas();
    mEdit->replaceLine(8,"lalalala");
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(1,8));
    QCOMPARE(mEdit->selBegin(),CharPos(1,8));
    QCOMPARE(mEdit->selEnd(),CharPos(1,8));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::Selection),
             }));
    QCOMPARE(mReparseStarts, QList<int>({8}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QCOMPARE(mEdit->codeBlockCount(),3);

    mEdit->setCaretAndSelection(CharPos{12,0},CharPos{0,0},CharPos{12,0});
    clearSignalDatas();
    mEdit->replaceLine(0,"123");
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(),CharPos(3,0));
    QCOMPARE(mEdit->selBegin(),CharPos(3,0));
    QCOMPARE(mEdit->selEnd(),CharPos(3,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified | StatusChange::Selection | StatusChange::CaretX),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({5}));
    QCOMPARE(mEdit->codeBlockCount(),2);

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(12,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(12,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified | StatusChange::Selection | StatusChange::CaretX),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({5}));
    QCOMPARE(mEdit->codeBlockCount(),3);

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(1,8));
    QCOMPARE(mEdit->selBegin(),CharPos(0,8));
    QCOMPARE(mEdit->selEnd(),CharPos(1,8));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::CaretY | StatusChange::Selection),
             }));
    QCOMPARE(mReparseStarts, QList<int>({8}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QCOMPARE(mEdit->codeBlockCount(), 3);

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(1,8));
    QCOMPARE(mEdit->selBegin(),CharPos(1,8));
    QCOMPARE(mEdit->selEnd(),CharPos(1,8));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::Selection),
             }));
    QCOMPARE(mReparseStarts, QList<int>({8}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QCOMPARE(mEdit->codeBlockCount(),3);

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(),CharPos(3,0));
    QCOMPARE(mEdit->selBegin(),CharPos(3,0));
    QCOMPARE(mEdit->selEnd(),CharPos(3,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified | StatusChange::CaretY | StatusChange::CaretX),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({5}));
    QCOMPARE(mEdit->codeBlockCount(),2);

    QVERIFY(!mEdit->canRedo());

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(12,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(12,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified | StatusChange::Selection | StatusChange::CaretX),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({5}));
    QCOMPARE(mEdit->codeBlockCount(),3);

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(1,8));
    QCOMPARE(mEdit->selBegin(),CharPos(0,8));
    QCOMPARE(mEdit->selEnd(),CharPos(1,8));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::CaretY | StatusChange::Selection),
             }));
    QCOMPARE(mReparseStarts, QList<int>({8}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QCOMPARE(mEdit->codeBlockCount(), 3);

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_delete_chars_in_empty_file()
{
    clearContent();

    QTest::keyPress(mEdit.get(), Qt::Key_Delete);
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->canRedo());
    QVERIFY(!mEdit->modified());
    QVERIFY(mEdit->empty());
}

void QSynedit::TestQSyneditCpp::test_delete_chars_in_file()
{
    QStringList text1{
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx+",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    mEdit->loadContent(text1);
    QCOMPARE(mEdit->codeBlockCount(),3);
    QVERIFY(mEdit->hasCodeBlock(0,5));
    QVERIFY(mEdit->hasCodeBlock(2,4));
    QVERIFY(mEdit->hasCodeBlock(6,8));

    mEdit->setCaretPos(CharPos{4,3});
    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_Delete); //'+'
    QCOMPARE(mEdit->lineText(3),"\t\tx+;");
    QCOMPARE(mEdit->caretPos(),CharPos(4,3));
    QCOMPARE(mEdit->selBegin(),CharPos(4,3));
    QCOMPARE(mEdit->selEnd(),CharPos(4,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_Delete); //';'
    QCOMPARE(mEdit->lineText(3),"\t\tx+");
    QCOMPARE(mEdit->caretPos(),CharPos(4,3));
    QCOMPARE(mEdit->selBegin(),CharPos(4,3));
    QCOMPARE(mEdit->selEnd(),CharPos(4,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_Delete); //linebreak
    QCOMPARE(mEdit->lineText(3),"\t\tx+\t}");
    QCOMPARE(mEdit->caretPos(),CharPos(4,3));
    QCOMPARE(mEdit->selBegin(),CharPos(4,3));
    QCOMPARE(mEdit->selEnd(),CharPos(4,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{3});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QCOMPARE(mEdit->codeBlockCount(),3);
    QVERIFY(mEdit->hasCodeBlock(0,4));
    QVERIFY(mEdit->hasCodeBlock(2,3));
    QVERIFY(mEdit->hasCodeBlock(5,7));

    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_Delete); //'\t'
    QCOMPARE(mEdit->lineText(3),"\t\tx+}");
    QTest::keyPress(mEdit.get(), Qt::Key_Delete); //'}'
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(4,3));
    QCOMPARE(mEdit->selBegin(),CharPos(4,3));
    QCOMPARE(mEdit->selEnd(),CharPos(4,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified),
                                      (StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,5}));
    QCOMPARE(mEdit->codeBlockCount(),3);
    QVERIFY(mEdit->hasCodeBlock(2,4));
    QVERIFY(mEdit->hasCodeBlock(5,7));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->lineText(3),"\t\tx+}");
    QCOMPARE(mEdit->caretPos(),CharPos(4,3));
    QCOMPARE(mEdit->selBegin(),CharPos(4,3));
    QCOMPARE(mEdit->selEnd(),CharPos(4,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3}));
    QCOMPARE(mReparseCounts, QList<int>({5}));
    QCOMPARE(mEdit->codeBlockCount(),3);
    QVERIFY(mEdit->hasCodeBlock(0,4));
    QVERIFY(mEdit->hasCodeBlock(2,3));
    QVERIFY(mEdit->hasCodeBlock(5,7));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->lineText(3),"\t\tx+\t}");
    QCOMPARE(mEdit->caretPos(),CharPos(4,3));
    QCOMPARE(mEdit->selBegin(),CharPos(4,3));
    QCOMPARE(mEdit->selEnd(),CharPos(4,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3}));
    QCOMPARE(mReparseCounts, QList<int>({1}));


    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->lineText(3),"\t\tx+");
    QCOMPARE(mEdit->caretPos(),CharPos(4,3));
    QCOMPARE(mEdit->selBegin(),CharPos(4,3));
    QCOMPARE(mEdit->selEnd(),CharPos(4,3));
    QCOMPARE(mInsertStartLines, QList<int>{3});
    QCOMPARE(mInsertLineCounts, QList<int>{1});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,4}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QCOMPARE(mEdit->codeBlockCount(),3);
    QVERIFY(mEdit->hasCodeBlock(0,5));
    QVERIFY(mEdit->hasCodeBlock(2,4));
    QVERIFY(mEdit->hasCodeBlock(6,8));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->lineText(3),"\t\tx++;");
    QCOMPARE(mEdit->caretPos(),CharPos(4,3));
    QCOMPARE(mEdit->selBegin(),CharPos(4,3));
    QCOMPARE(mEdit->selEnd(),CharPos(4,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    QVERIFY(!mEdit->canUndo());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->lineText(3),"\t\tx+");
    QCOMPARE(mEdit->caretPos(),CharPos(4,3));
    QCOMPARE(mEdit->selBegin(),CharPos(4,3));
    QCOMPARE(mEdit->selEnd(),CharPos(4,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->lineText(3),"\t\tx+\t}");
    QCOMPARE(mEdit->caretPos(),CharPos(4,3));
    QCOMPARE(mEdit->selBegin(),CharPos(4,3));
    QCOMPARE(mEdit->selEnd(),CharPos(4,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{3});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QCOMPARE(mEdit->codeBlockCount(),3);
    QVERIFY(mEdit->hasCodeBlock(0,4));
    QVERIFY(mEdit->hasCodeBlock(2,3));
    QVERIFY(mEdit->hasCodeBlock(5,7));

    clearSignalDatas();
    mEdit->redo(); //'\t'
    QCOMPARE(mEdit->lineText(3),"\t\tx+}");
    QCOMPARE(mEdit->caretPos(),CharPos(4,3));
    QCOMPARE(mEdit->selBegin(),CharPos(4,3));
    QCOMPARE(mEdit->selEnd(),CharPos(4,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(4,3));
    QCOMPARE(mEdit->selBegin(),CharPos(4,3));
    QCOMPARE(mEdit->selEnd(),CharPos(4,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3}));
    QCOMPARE(mReparseCounts, QList<int>({5}));

    QVERIFY(!mEdit->canRedo());
    QCOMPARE(mEdit->codeBlockCount(),3);
    QVERIFY(mEdit->hasCodeBlock(2,4));
    QVERIFY(mEdit->hasCodeBlock(5,7));

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->lineText(3),"\t\tx+}");
    QCOMPARE(mEdit->caretPos(),CharPos(4,3));
    QCOMPARE(mEdit->selBegin(),CharPos(4,3));
    QCOMPARE(mEdit->selEnd(),CharPos(4,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3}));
    QCOMPARE(mReparseCounts, QList<int>({5}));
    QCOMPARE(mEdit->codeBlockCount(),3);
    QVERIFY(mEdit->hasCodeBlock(0,4));
    QVERIFY(mEdit->hasCodeBlock(2,3));
    QVERIFY(mEdit->hasCodeBlock(5,7));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->lineText(3),"\t\tx+\t}");
    QCOMPARE(mEdit->caretPos(),CharPos(4,3));
    QCOMPARE(mEdit->selBegin(),CharPos(4,3));
    QCOMPARE(mEdit->selEnd(),CharPos(4,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->lineText(3),"\t\tx+");
    QCOMPARE(mEdit->caretPos(),CharPos(4,3));
    QCOMPARE(mEdit->selBegin(),CharPos(4,3));
    QCOMPARE(mEdit->selEnd(),CharPos(4,3));
    QCOMPARE(mInsertStartLines, QList<int>{3});
    QCOMPARE(mInsertLineCounts, QList<int>{1});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,4}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QCOMPARE(mEdit->codeBlockCount(),3);
    QVERIFY(mEdit->hasCodeBlock(0,5));
    QVERIFY(mEdit->hasCodeBlock(2,4));
    QVERIFY(mEdit->hasCodeBlock(6,8));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->lineText(3),"\t\tx++;");
    QCOMPARE(mEdit->caretPos(),CharPos(4,3));
    QCOMPARE(mEdit->selBegin(),CharPos(4,3));
    QCOMPARE(mEdit->selEnd(),CharPos(4,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    QVERIFY(!mEdit->canUndo());
}

void QSynedit::TestQSyneditCpp::test_delete_chars_at_file_begin_end()
{
    QStringList text1({
                          "#include <iostream>",
                          "int main() {",
                          " return 0;",
                          "}"
                      });
    QStringList text2({
                          "include <iostream>",
                          "int main() {",
                          " return 0;",
                          "}"
                      });
    QStringList text3({
                          "clude <iostream>",
                          "int main() {",
                          " return 0;",
                          "}"
                      });
    mEdit->loadContent(text1);
    QCOMPARE(mEdit->codeBlockCount(),1);
    QVERIFY(mEdit->hasCodeBlock(1,3));
    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_Delete);
    QTest::keyPress(mEdit.get(), Qt::Key_Delete);
    QTest::keyPress(mEdit.get(), Qt::Key_Delete);
    mEdit->setCaretPos(mEdit->fileEnd());
    QTest::keyPress(mEdit.get(), Qt::Key_Delete);
    QTest::keyPress(mEdit.get(), Qt::Key_Delete);
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(),CharPos(1,3));
    QCOMPARE(mEdit->selBegin(),CharPos(1,3));
    QCOMPARE(mEdit->selEnd(),CharPos(1,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified | StatusChange::ModifyChanged),
                                      (StatusChange::Modified),
                                      (StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::CaretY),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::CaretY | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(!mEdit->canRedo());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_delete_chars_undo()
{
    QStringList text {
        "0abc1efg234",
    };
    QStringList text1 {
        "01efg234",
    };
    QStringList text2 {
        "01234",
    };
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretPos(CharPos{1,0});
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QCOMPARE(mEdit->content(),text1);
    QTest::keyPress(mEdit.get(),Qt::Key_Right);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QCOMPARE(mEdit->content(),text2);

    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    mEdit->undo();
    QCOMPARE(mEdit->content(),text);
}

void TestQSyneditCpp::test_delete_chars_undo2()
{
    QStringList text {
        "0abc efg234",
    };
    QStringList text1 {
        "0 efg234",
    };
    QStringList text2 {
        "0efg234",
    };
    QStringList text3 {
        "0234",
    };
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretPos(CharPos{1,0});
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QCOMPARE(mEdit->content(),text1);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QCOMPARE(mEdit->content(),text2);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QCOMPARE(mEdit->content(),text3);

    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    mEdit->undo();
    QCOMPARE(mEdit->content(),text);
}

void TestQSyneditCpp::test_merge_with_next_line_with_collapsed_block()
{
    //merge one line before '{'
    //merge before '{'
    //the changing block should keep collapsed
    QStringList text1{
        "int t()",
        "{",
        " ttt;",
        "}",
        "int main()",
        "{",
        "\tint x;",
        "\tif (x>0)",
        "\t{",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        "int t()",
        "{",
        " ttt;",
        "}",
        "int main()",
        "{",
        "\tint x;\tif (x>0)",
        "\t{",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text3{
        "int t()",
        "{",
        " ttt;",
        "}",
        "int main()",
        "{",
        "\tint x;\tif (x>0)\t{",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };

    mEdit->loadContent(text1);
    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,11));
    QVERIFY(mEdit->hasCodeBlock(8,10));
    QVERIFY(mEdit->hasCodeBlock(12,14));
    mEdit->collapse(1,3);
    mEdit->collapse(8,10);
    mEdit->collapse(12,14);
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,11));
    QVERIFY(mEdit->isCollapsed(8,10));
    QVERIFY(mEdit->isCollapsed(12,14));

    mEdit->setCaretPos(CharPos{7,6});
    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_Delete);
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(7,6));
    QCOMPARE(mEdit->selBegin(),CharPos(7,6));
    QCOMPARE(mEdit->selEnd(),CharPos(7,6));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{6});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({6}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,10));
    QVERIFY(mEdit->hasCodeBlock(7,9));
    QVERIFY(mEdit->hasCodeBlock(11,13));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,10));
    QVERIFY(mEdit->isCollapsed(7,9));
    QVERIFY(mEdit->isCollapsed(11,13));

    mEdit->setCaretPos(CharPos{16,6});
    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_Delete);
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(),CharPos(16,6));
    QCOMPARE(mEdit->selBegin(),CharPos(16,6));
    QCOMPARE(mEdit->selEnd(),CharPos(16,6));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{6});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({6}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,9));
    QVERIFY(mEdit->hasCodeBlock(6,8));
    QVERIFY(mEdit->hasCodeBlock(10,12));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,9));
    QVERIFY(mEdit->isCollapsed(6,8));
    QVERIFY(mEdit->isCollapsed(10,12));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(16,6));
    QCOMPARE(mEdit->selBegin(),CharPos(16,6));
    QCOMPARE(mEdit->selEnd(),CharPos(16,6));
    QCOMPARE(mInsertStartLines, QList<int>{6});
    QCOMPARE(mInsertLineCounts, QList<int>{1});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({6,7}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,10));
    QVERIFY(mEdit->hasCodeBlock(7,9));
    QVERIFY(mEdit->hasCodeBlock(11,13));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,10));
    QVERIFY(!mEdit->isCollapsed(7,9));
    QVERIFY(mEdit->isCollapsed(11,13));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(7,6));
    QCOMPARE(mEdit->selBegin(),CharPos(7,6));
    QCOMPARE(mEdit->selEnd(),CharPos(7,6));
    QCOMPARE(mInsertStartLines, QList<int>{6});
    QCOMPARE(mInsertLineCounts, QList<int>{1});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::CaretX),
             }));
    QCOMPARE(mReparseStarts, QList<int>({6,7}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,11));
    QVERIFY(mEdit->hasCodeBlock(8,10));
    QVERIFY(mEdit->hasCodeBlock(12,14));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,11));
    QVERIFY(!mEdit->isCollapsed(8,10));
    QVERIFY(mEdit->isCollapsed(12,14));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(7,6));
    QCOMPARE(mEdit->selBegin(),CharPos(7,6));
    QCOMPARE(mEdit->selEnd(),CharPos(7,6));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{6});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({6}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,10));
    QVERIFY(mEdit->hasCodeBlock(7,9));
    QVERIFY(mEdit->hasCodeBlock(11,13));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,10));
    QVERIFY(!mEdit->isCollapsed(7,9));
    QVERIFY(mEdit->isCollapsed(11,13));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(),CharPos(16,6));
    QCOMPARE(mEdit->selBegin(),CharPos(16,6));
    QCOMPARE(mEdit->selEnd(),CharPos(16,6));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{6});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified | StatusChange::CaretX),
             }));
    QCOMPARE(mReparseStarts, QList<int>({6}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,9));
    QVERIFY(mEdit->hasCodeBlock(6,8));
    QVERIFY(mEdit->hasCodeBlock(10,12));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,9));
    QVERIFY(!mEdit->isCollapsed(6,8));
    QVERIFY(mEdit->isCollapsed(10,12));

    QVERIFY(!mEdit->canRedo());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(16,6));
    QCOMPARE(mEdit->selBegin(),CharPos(16,6));
    QCOMPARE(mEdit->selEnd(),CharPos(16,6));
    QCOMPARE(mInsertStartLines, QList<int>{6});
    QCOMPARE(mInsertLineCounts, QList<int>{1});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({6,7}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,10));
    QVERIFY(mEdit->hasCodeBlock(7,9));
    QVERIFY(mEdit->hasCodeBlock(11,13));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,10));
    QVERIFY(!mEdit->isCollapsed(7,9));
    QVERIFY(mEdit->isCollapsed(11,13));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(7,6));
    QCOMPARE(mEdit->selBegin(),CharPos(7,6));
    QCOMPARE(mEdit->selEnd(),CharPos(7,6));
    QCOMPARE(mInsertStartLines, QList<int>{6});
    QCOMPARE(mInsertLineCounts, QList<int>{1});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::CaretX),
             }));
    QCOMPARE(mReparseStarts, QList<int>({6,7}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,11));
    QVERIFY(mEdit->hasCodeBlock(8,10));
    QVERIFY(mEdit->hasCodeBlock(12,14));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,11));
    QVERIFY(!mEdit->isCollapsed(8,10));
    QVERIFY(mEdit->isCollapsed(12,14));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_merge_with_next_line_with_collapsed_block2()
{
    //merge after '}'
    //the changing block should keep collapsed
    QStringList text1{
        "int t()",
        "{",
        " ttt;",
        "}",
        "int main()",
        "{",
        "\tint x;",
        "\tif (x>0)",
        "\t{",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        "int t()",
        "{",
        " ttt;",
        "}",
        "int main()",
        "{",
        "\tint x;",
        "\tif (x>0)",
        "\t{",
        "\t\tx++;",
        "\t}}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    mEdit->loadContent(text1);
    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,11));
    QVERIFY(mEdit->hasCodeBlock(8,10));
    QVERIFY(mEdit->hasCodeBlock(12,14));
    mEdit->collapse(1,3);
    mEdit->collapse(8,10);
    mEdit->collapse(12,14);
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,11));
    QVERIFY(mEdit->isCollapsed(8,10));
    QVERIFY(mEdit->isCollapsed(12,14));

    mEdit->setCaretPos(CharPos{2,10});
    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_Delete);
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(2,10));
    QCOMPARE(mEdit->selBegin(),CharPos(2,10));
    QCOMPARE(mEdit->selEnd(),CharPos(2,10));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{11});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({10}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,10));
    QVERIFY(mEdit->hasCodeBlock(8,10));
    QVERIFY(mEdit->hasCodeBlock(11,13));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,10));
    QVERIFY(!mEdit->isCollapsed(8,10));
    QVERIFY(mEdit->isCollapsed(11,13));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(2,10));
    QCOMPARE(mEdit->selBegin(),CharPos(2,10));
    QCOMPARE(mEdit->selEnd(),CharPos(2,10));
    QCOMPARE(mInsertStartLines, QList<int>{11});
    QCOMPARE(mInsertLineCounts, QList<int>{1});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({10,11}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,11));
    QVERIFY(mEdit->hasCodeBlock(8,10));
    QVERIFY(mEdit->hasCodeBlock(12,14));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,11));
    QVERIFY(!mEdit->isCollapsed(8,10));
    QVERIFY(!mEdit->isCollapsed(12,14));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(2,10));
    QCOMPARE(mEdit->selBegin(),CharPos(2,10));
    QCOMPARE(mEdit->selEnd(),CharPos(2,10));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{11});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({10}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,10));
    QVERIFY(mEdit->hasCodeBlock(8,10));
    QVERIFY(mEdit->hasCodeBlock(11,13));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,10));
    QVERIFY(!mEdit->isCollapsed(8,10));
    QVERIFY(!mEdit->isCollapsed(11,13));
    QVERIFY(!mEdit->canRedo());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(2,10));
    QCOMPARE(mEdit->selBegin(),CharPos(2,10));
    QCOMPARE(mEdit->selEnd(),CharPos(2,10));
    QCOMPARE(mInsertStartLines, QList<int>{11});
    QCOMPARE(mInsertLineCounts, QList<int>{1});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({10,11}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,11));
    QVERIFY(mEdit->hasCodeBlock(8,10));
    QVERIFY(mEdit->hasCodeBlock(12,14));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,11));
    QVERIFY(!mEdit->isCollapsed(8,10));
    QVERIFY(!mEdit->isCollapsed(12,14));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

}

void TestQSyneditCpp::test_merge_with_next_line_with_collapsed_block3()
{
    //merge after '{'
    //the changing block should uncollapse
    QStringList text1{
        "int t()",
        "{",
        " ttt;",
        "}",
        "int main()",
        "{",
        "\tint x;",
        "\tif (x>0)",
        "\t{",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        "int t()",
        "{",
        " ttt;",
        "}",
        "int main()",
        "{",
        "\tint x;",
        "\tif (x>0)",
        "\t{\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    mEdit->loadContent(text1);
    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,11));
    QVERIFY(mEdit->hasCodeBlock(8,10));
    QVERIFY(mEdit->hasCodeBlock(12,14));
    mEdit->collapse(1,3);
    mEdit->collapse(8,10);
    mEdit->collapse(12,14);
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,11));
    QVERIFY(mEdit->isCollapsed(8,10));
    QVERIFY(mEdit->isCollapsed(12,14));

    mEdit->setCaretPos(CharPos{2,8});
    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_Delete);
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(2,8));
    QCOMPARE(mEdit->selBegin(),CharPos(2,8));
    QCOMPARE(mEdit->selEnd(),CharPos(2,8));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{9});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({8}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,10));
    QVERIFY(mEdit->hasCodeBlock(8,9));
    QVERIFY(mEdit->hasCodeBlock(11,13));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,10));
    QVERIFY(!mEdit->isCollapsed(8,9));
    QVERIFY(mEdit->isCollapsed(11,13));

    mEdit->collapse(8,9);
    QVERIFY(mEdit->isCollapsed(8,9));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(2,8));
    QCOMPARE(mEdit->selBegin(),CharPos(2,8));
    QCOMPARE(mEdit->selEnd(),CharPos(2,8));
    QCOMPARE(mInsertStartLines, QList<int>{9});
    QCOMPARE(mInsertLineCounts, QList<int>{1});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({8,9}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,11));
    QVERIFY(mEdit->hasCodeBlock(8,10));
    QVERIFY(mEdit->hasCodeBlock(12,14));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,11));
    QVERIFY(!mEdit->isCollapsed(8,10));
    QVERIFY(mEdit->isCollapsed(12,14));

    mEdit->collapse(8,10);
    QVERIFY(mEdit->isCollapsed(8,10));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(2,8));
    QCOMPARE(mEdit->selBegin(),CharPos(2,8));
    QCOMPARE(mEdit->selEnd(),CharPos(2,8));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{9});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({8}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,10));
    QVERIFY(mEdit->hasCodeBlock(8,9));
    QVERIFY(mEdit->hasCodeBlock(11,13));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,10));
    QVERIFY(!mEdit->isCollapsed(8,9));
    QVERIFY(mEdit->isCollapsed(11,13));

    mEdit->collapse(8,9);
    QVERIFY(mEdit->isCollapsed(8,9));
    QVERIFY(!mEdit->canRedo());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(2,8));
    QCOMPARE(mEdit->selBegin(),CharPos(2,8));
    QCOMPARE(mEdit->selEnd(),CharPos(2,8));
    QCOMPARE(mInsertStartLines, QList<int>{9});
    QCOMPARE(mInsertLineCounts, QList<int>{1});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({8,9}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,11));
    QVERIFY(mEdit->hasCodeBlock(8,10));
    QVERIFY(mEdit->hasCodeBlock(12,14));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,11));
    QVERIFY(!mEdit->isCollapsed(8,10));
    QVERIFY(mEdit->isCollapsed(12,14));

    mEdit->collapse(8,10);
    QVERIFY(mEdit->isCollapsed(8,10));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_delete_prev_chars_in_empty_file()
{
    clearContent();
    QTest::keyPress(mEdit.get(), Qt::Key_Backspace);
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->canRedo());
    QVERIFY(mEdit->empty());
}

void QSynedit::TestQSyneditCpp::test_delete_prev_chars_at_file_begin_end()
{
    QStringList text1({
                          "#include <iostream>",
                          "int main() {",
                          " return 0;",
                          "}"
                      });
    QStringList text2({
                          "#include <iostream>",
                          "int main() {",
                          " return 0",
                      });
    QStringList text3({
                          "#include <iostream>",
                          "int main() {",
                          " return 0;",
                      });
    QStringList text4({
                          "#include <iostream>",
                          "int main() {",
                          " return 0;",
                          ""
                      });
    mEdit->loadContent(text1);
    QCOMPARE(mEdit->codeBlockCount(),1);
    QVERIFY(mEdit->hasCodeBlock(1,3));
    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_Backspace); //done nothing
    QTest::keyPress(mEdit.get(), Qt::Key_Backspace); //done nothing
    QCOMPARE(mEdit->content(),text1);

    mEdit->setCaretPos(mEdit->fileEnd());
    QTest::keyPress(mEdit.get(), Qt::Key_Backspace); // delete last '}'
    QCOMPARE(mEdit->codeBlockCount(),1);
    QTest::keyPress(mEdit.get(), Qt::Key_Backspace);
    QTest::keyPress(mEdit.get(), Qt::Key_Backspace);
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(9,2));
    QCOMPARE(mEdit->selBegin(),CharPos(9,2));
    QCOMPARE(mEdit->selEnd(),CharPos(9,2));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{3});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::CaretY),
                                      (StatusChange::CaretX | StatusChange::ModifyChanged | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::CaretY | StatusChange::Modified),
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,2,2}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(),CharPos(10,2));
    QCOMPARE(mEdit->selBegin(),CharPos(10,2));
    QCOMPARE(mEdit->selEnd(),CharPos(10,2));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({2}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text4);
    QCOMPARE(mEdit->caretPos(),CharPos(0,3));
    QCOMPARE(mEdit->selBegin(),CharPos(0,3));
    QCOMPARE(mEdit->selEnd(),CharPos(0,3));
    QCOMPARE(mInsertStartLines, QList<int>{3});
    QCOMPARE(mInsertLineCounts, QList<int>{1});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::CaretY | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({2,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(1,3));
    QCOMPARE(mEdit->selBegin(),CharPos(1,3));
    QCOMPARE(mEdit->selEnd(),CharPos(1,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
    QCOMPARE(mEdit->codeBlockCount(),1);
    QVERIFY(mEdit->hasCodeBlock(1,3));

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text4);
    QCOMPARE(mEdit->caretPos(),CharPos(0,3));
    QCOMPARE(mEdit->selBegin(),CharPos(0,3));
    QCOMPARE(mEdit->selEnd(),CharPos(0,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QCOMPARE(mEdit->codeBlockCount(),1);

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(),CharPos(10,2));
    QCOMPARE(mEdit->selBegin(),CharPos(10,2));
    QCOMPARE(mEdit->selEnd(),CharPos(10,2));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{3});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified | StatusChange::CaretY),
             }));
    QCOMPARE(mReparseStarts, QList<int>({2}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(9,2));
    QCOMPARE(mEdit->selBegin(),CharPos(9,2));
    QCOMPARE(mEdit->selEnd(),CharPos(9,2));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified)
             }));
    QCOMPARE(mReparseStarts, QList<int>({2}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(!mEdit->canRedo());

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(),CharPos(10,2));
    QCOMPARE(mEdit->selBegin(),CharPos(10,2));
    QCOMPARE(mEdit->selEnd(),CharPos(10,2));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({2}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text4);
    QCOMPARE(mEdit->caretPos(),CharPos(0,3));
    QCOMPARE(mEdit->selBegin(),CharPos(0,3));
    QCOMPARE(mEdit->selEnd(),CharPos(0,3));
    QCOMPARE(mInsertStartLines, QList<int>{3});
    QCOMPARE(mInsertLineCounts, QList<int>{1});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::CaretY | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({2,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(1,3));
    QCOMPARE(mEdit->selBegin(),CharPos(1,3));
    QCOMPARE(mEdit->selEnd(),CharPos(1,3));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
    QCOMPARE(mEdit->codeBlockCount(),1);
    QVERIFY(mEdit->hasCodeBlock(1,3));
}

void TestQSyneditCpp::test_delete_prev_chars_undo()
{
    QStringList text {
        "0abc1efg234",
    };
    QStringList text1 {
        "01efg234",
    };
    QStringList text2 {
        "01234",
    };
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretPos(CharPos{4,0});
    QTest::keyPress(mEdit.get(),Qt::Key_Backspace);
    QTest::keyPress(mEdit.get(),Qt::Key_Backspace);
    QTest::keyPress(mEdit.get(),Qt::Key_Backspace);
    QCOMPARE(mEdit->content(),text1);
    QTest::keyPress(mEdit.get(),Qt::Key_Right);
    QTest::keyPress(mEdit.get(),Qt::Key_Right);
    QTest::keyPress(mEdit.get(),Qt::Key_Right);
    QTest::keyPress(mEdit.get(),Qt::Key_Right);

    QTest::keyPress(mEdit.get(),Qt::Key_Backspace);
    QTest::keyPress(mEdit.get(),Qt::Key_Backspace);
    QTest::keyPress(mEdit.get(),Qt::Key_Backspace);
    QCOMPARE(mEdit->content(),text2);

    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    mEdit->undo();
    QCOMPARE(mEdit->content(),text);
}

void TestQSyneditCpp::test_merge_with_prev_line_with_collapsed_block()
{
    //merge one line before '{'
    //merge before '{'
    //the changing block should keep collapsed
    QStringList text1{
        "int t()",
        "{",
        " ttt;",
        "}",
        "int main()",
        "{",
        "\tint x;",
        "\tif (x>0)",
        "\t{",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        "int t()",
        "{",
        " ttt;",
        "}",
        "int main()",
        "{",
        "\tint x;\tif (x>0)",
        "\t{",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text3{
        "int t()",
        "{",
        " ttt;",
        "}",
        "int main()",
        "{",
        "\tint x;\tif (x>0)\t{",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };

    mEdit->loadContent(text1);
    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,11));
    QVERIFY(mEdit->hasCodeBlock(8,10));
    QVERIFY(mEdit->hasCodeBlock(12,14));
    mEdit->collapse(1,3);
    mEdit->collapse(8,10);
    mEdit->collapse(12,14);
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,11));
    QVERIFY(mEdit->isCollapsed(8,10));
    QVERIFY(mEdit->isCollapsed(12,14));

    mEdit->setCaretPos(CharPos{0,7});
    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_Backspace);
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(7,6));
    QCOMPARE(mEdit->selBegin(),CharPos(7,6));
    QCOMPARE(mEdit->selEnd(),CharPos(7,6));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{6});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretX | StatusChange::CaretY),
             }));
    QCOMPARE(mReparseStarts, QList<int>({6}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,10));
    QVERIFY(mEdit->hasCodeBlock(7,9));
    QVERIFY(mEdit->hasCodeBlock(11,13));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,10));
    QVERIFY(mEdit->isCollapsed(7,9));
    QVERIFY(mEdit->isCollapsed(11,13));

    mEdit->setCaretPos(CharPos{0,7});
    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_Backspace);
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(),CharPos(16,6));
    QCOMPARE(mEdit->selBegin(),CharPos(16,6));
    QCOMPARE(mEdit->selEnd(),CharPos(16,6));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{6});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified | StatusChange::CaretX | StatusChange::CaretY),
             }));
    QCOMPARE(mReparseStarts, QList<int>({6}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,9));
    QVERIFY(mEdit->hasCodeBlock(6,8));
    QVERIFY(mEdit->hasCodeBlock(10,12));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,9));
    QVERIFY(mEdit->isCollapsed(6,8));
    QVERIFY(mEdit->isCollapsed(10,12));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(0,7));
    QCOMPARE(mEdit->selBegin(),CharPos(0,7));
    QCOMPARE(mEdit->selEnd(),CharPos(0,7));
    QCOMPARE(mInsertStartLines, QList<int>{6});
    QCOMPARE(mInsertLineCounts, QList<int>{1});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified | StatusChange::CaretX | StatusChange::CaretY),
             }));
    QCOMPARE(mReparseStarts, QList<int>({6,7}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,10));
    QVERIFY(mEdit->hasCodeBlock(7,9));
    QVERIFY(mEdit->hasCodeBlock(11,13));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,10));
    QVERIFY(!mEdit->isCollapsed(7,9));
    QVERIFY(mEdit->isCollapsed(11,13));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(0,7));
    QCOMPARE(mEdit->selBegin(),CharPos(0,7));
    QCOMPARE(mEdit->selEnd(),CharPos(0,7));
    QCOMPARE(mInsertStartLines, QList<int>{6});
    QCOMPARE(mInsertLineCounts, QList<int>{1});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({6,7}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,11));
    QVERIFY(mEdit->hasCodeBlock(8,10));
    QVERIFY(mEdit->hasCodeBlock(12,14));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,11));
    QVERIFY(!mEdit->isCollapsed(8,10));
    QVERIFY(mEdit->isCollapsed(12,14));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(7,6));
    QCOMPARE(mEdit->selBegin(),CharPos(7,6));
    QCOMPARE(mEdit->selEnd(),CharPos(7,6));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{6});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretX | StatusChange::CaretY),
             }));
    QCOMPARE(mReparseStarts, QList<int>({6}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,10));
    QVERIFY(mEdit->hasCodeBlock(7,9));
    QVERIFY(mEdit->hasCodeBlock(11,13));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,10));
    QVERIFY(!mEdit->isCollapsed(7,9));
    QVERIFY(mEdit->isCollapsed(11,13));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(),CharPos(16,6));
    QCOMPARE(mEdit->selBegin(),CharPos(16,6));
    QCOMPARE(mEdit->selEnd(),CharPos(16,6));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{6});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified | StatusChange::CaretX),
             }));
    QCOMPARE(mReparseStarts, QList<int>({6}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,9));
    QVERIFY(mEdit->hasCodeBlock(6,8));
    QVERIFY(mEdit->hasCodeBlock(10,12));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,9));
    QVERIFY(!mEdit->isCollapsed(6,8));
    QVERIFY(mEdit->isCollapsed(10,12));

    QVERIFY(!mEdit->canRedo());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(0,7));
    QCOMPARE(mEdit->selBegin(),CharPos(0,7));
    QCOMPARE(mEdit->selEnd(),CharPos(0,7));
    QCOMPARE(mInsertStartLines, QList<int>{6});
    QCOMPARE(mInsertLineCounts, QList<int>{1});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::Modified | StatusChange::CaretX | StatusChange::CaretY),
             }));
    QCOMPARE(mReparseStarts, QList<int>({6,7}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,10));
    QVERIFY(mEdit->hasCodeBlock(7,9));
    QVERIFY(mEdit->hasCodeBlock(11,13));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,10));
    QVERIFY(!mEdit->isCollapsed(7,9));
    QVERIFY(mEdit->isCollapsed(11,13));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(0,7));
    QCOMPARE(mEdit->selBegin(),CharPos(0,7));
    QCOMPARE(mEdit->selEnd(),CharPos(0,7));
    QCOMPARE(mInsertStartLines, QList<int>{6});
    QCOMPARE(mInsertLineCounts, QList<int>{1});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({6,7}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,11));
    QVERIFY(mEdit->hasCodeBlock(8,10));
    QVERIFY(mEdit->hasCodeBlock(12,14));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,11));
    QVERIFY(!mEdit->isCollapsed(8,10));
    QVERIFY(mEdit->isCollapsed(12,14));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_merge_with_prev_line_with_collapsed_block2()
{
    //merge after '}'
    //the changing block should keep collapsed
    QStringList text1{
        "int t()",
        "{",
        " ttt;",
        "}",
        "int main()",
        "{",
        "\tint x;",
        "\tif (x>0)",
        "\t{",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        "int t()",
        "{",
        " ttt;",
        "}",
        "int main()",
        "{",
        "\tint x;",
        "\tif (x>0)",
        "\t{",
        "\t\tx++;",
        "\t}}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    mEdit->loadContent(text1);
    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,11));
    QVERIFY(mEdit->hasCodeBlock(8,10));
    QVERIFY(mEdit->hasCodeBlock(12,14));
    mEdit->collapse(1,3);
    mEdit->collapse(8,10);
    mEdit->collapse(12,14);
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,11));
    QVERIFY(mEdit->isCollapsed(8,10));
    QVERIFY(mEdit->isCollapsed(12,14));

    mEdit->setCaretPos(CharPos{0,11});
    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_Backspace);
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(2,10));
    QCOMPARE(mEdit->selBegin(),CharPos(2,10));
    QCOMPARE(mEdit->selEnd(),CharPos(2,10));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{11});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretX | StatusChange::CaretY),
             }));
    QCOMPARE(mReparseStarts, QList<int>({10}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,10));
    QVERIFY(mEdit->hasCodeBlock(8,10));
    QVERIFY(mEdit->hasCodeBlock(11,13));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,10));
    QVERIFY(!mEdit->isCollapsed(8,10));
    QVERIFY(mEdit->isCollapsed(11,13));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(0,11));
    QCOMPARE(mEdit->selBegin(),CharPos(0,11));
    QCOMPARE(mEdit->selEnd(),CharPos(0,11));
    QCOMPARE(mInsertStartLines, QList<int>{11});
    QCOMPARE(mInsertLineCounts, QList<int>{1});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::CaretY),
             }));
    QCOMPARE(mReparseStarts, QList<int>({10,11}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,11));
    QVERIFY(mEdit->hasCodeBlock(8,10));
    QVERIFY(mEdit->hasCodeBlock(12,14));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,11));
    QVERIFY(!mEdit->isCollapsed(8,10));
    QVERIFY(!mEdit->isCollapsed(12,14));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(2,10));
    QCOMPARE(mEdit->selBegin(),CharPos(2,10));
    QCOMPARE(mEdit->selEnd(),CharPos(2,10));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{11});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::Modified  | StatusChange::CaretX | StatusChange::CaretY),
             }));
    QCOMPARE(mReparseStarts, QList<int>({10}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,10));
    QVERIFY(mEdit->hasCodeBlock(8,10));
    QVERIFY(mEdit->hasCodeBlock(11,13));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,10));
    QVERIFY(!mEdit->isCollapsed(8,10));
    QVERIFY(!mEdit->isCollapsed(11,13));
    QVERIFY(!mEdit->canRedo());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(0,11));
    QCOMPARE(mEdit->selBegin(),CharPos(0,11));
    QCOMPARE(mEdit->selEnd(),CharPos(0,11));
    QCOMPARE(mInsertStartLines, QList<int>{11});
    QCOMPARE(mInsertLineCounts, QList<int>{1});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::CaretY),
             }));
    QCOMPARE(mReparseStarts, QList<int>({10,11}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,11));
    QVERIFY(mEdit->hasCodeBlock(8,10));
    QVERIFY(mEdit->hasCodeBlock(12,14));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,11));
    QVERIFY(!mEdit->isCollapsed(8,10));
    QVERIFY(!mEdit->isCollapsed(12,14));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

}

void TestQSyneditCpp::test_merge_with_prev_line_with_collapsed_block3()
{
    //merge after '{'
    //the changing block should uncollapse
    QStringList text1{
        "int t()",
        "{",
        " ttt;",
        "}",
        "int main()",
        "{",
        "\tint x;",
        "\tif (x>0)",
        "\t{",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        "int t()",
        "{",
        " ttt;",
        "}",
        "int main()",
        "{",
        "\tint x;",
        "\tif (x>0)",
        "\t{\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    mEdit->loadContent(text1);
    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,11));
    QVERIFY(mEdit->hasCodeBlock(8,10));
    QVERIFY(mEdit->hasCodeBlock(12,14));
    mEdit->collapse(1,3);
    mEdit->collapse(8,10);
    mEdit->collapse(12,14);
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,11));
    QVERIFY(mEdit->isCollapsed(8,10));
    QVERIFY(mEdit->isCollapsed(12,14));

    mEdit->setCaretPos(CharPos{0,9});
    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_Backspace);
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(2,8));
    QCOMPARE(mEdit->selBegin(),CharPos(2,8));
    QCOMPARE(mEdit->selEnd(),CharPos(2,8));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{9});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretX | StatusChange::CaretY),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({8}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,10));
    QVERIFY(mEdit->hasCodeBlock(8,9));
    QVERIFY(mEdit->hasCodeBlock(11,13));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,10));
    QVERIFY(!mEdit->isCollapsed(8,9));
    QVERIFY(mEdit->isCollapsed(11,13));

    mEdit->collapse(8,9);
    QVERIFY(mEdit->isCollapsed(8,9));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(0,9));
    QCOMPARE(mEdit->selBegin(),CharPos(0,9));
    QCOMPARE(mEdit->selEnd(),CharPos(0,9));
    QCOMPARE(mInsertStartLines, QList<int>{9});
    QCOMPARE(mInsertLineCounts, QList<int>{1});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::CaretY),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({8,9}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,11));
    QVERIFY(mEdit->hasCodeBlock(8,10));
    QVERIFY(mEdit->hasCodeBlock(12,14));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,11));
    QVERIFY(!mEdit->isCollapsed(8,10));
    QVERIFY(mEdit->isCollapsed(12,14));

    mEdit->collapse(8,10); // caret set to (2,8) here
    QVERIFY(mEdit->isCollapsed(8,10));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(),CharPos(2,8));
    QCOMPARE(mEdit->selBegin(),CharPos(2,8));
    QCOMPARE(mEdit->selEnd(),CharPos(2,8));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{9});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::Modified),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({8}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,10));
    QVERIFY(mEdit->hasCodeBlock(8,9));
    QVERIFY(mEdit->hasCodeBlock(11,13));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,10));
    QVERIFY(!mEdit->isCollapsed(8,9));
    QVERIFY(mEdit->isCollapsed(11,13));

    mEdit->collapse(8,9);
    QVERIFY(mEdit->isCollapsed(8,9));
    QVERIFY(!mEdit->canRedo());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(),CharPos(0,9));
    QCOMPARE(mEdit->selBegin(),CharPos(0,9));
    QCOMPARE(mEdit->selEnd(),CharPos(0,9));
    QCOMPARE(mInsertStartLines, QList<int>{9});
    QCOMPARE(mInsertLineCounts, QList<int>{1});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::CaretY),
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({8,9}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,11));
    QVERIFY(mEdit->hasCodeBlock(8,10));
    QVERIFY(mEdit->hasCodeBlock(12,14));
    QVERIFY(mEdit->isCollapsed(1,3));
    QVERIFY(!mEdit->isCollapsed(5,11));
    QVERIFY(!mEdit->isCollapsed(8,10));
    QVERIFY(mEdit->isCollapsed(12,14));

    mEdit->collapse(8,10);
    QVERIFY(mEdit->isCollapsed(8,10));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_delete_and_backspace_chars_undo()
{
    QStringList text {
        "0abcefg234",
    };
    QStringList text1 {
        "0efg234",
    };
    QStringList text2 {
        "0234",
    };
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretPos(CharPos{4,0});
    QTest::keyPress(mEdit.get(),Qt::Key_Backspace);
    QTest::keyPress(mEdit.get(),Qt::Key_Backspace);
    QTest::keyPress(mEdit.get(),Qt::Key_Backspace);
    QCOMPARE(mEdit->content(),text1);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QCOMPARE(mEdit->content(),text2);

    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    mEdit->undo();
    QCOMPARE(mEdit->content(),text);
}

void TestQSyneditCpp::test_delete_undo_caret_position()
{
    // the undo of every delete variant restores the caret to its pre-edit
    // position (and redo to the post-edit one); this pins the observable
    // contract behind doUndoItem's Delete* caret branches
    QStringList text{"abcde"};

    // DeleteChar (Delete key): the caret stays over the gap
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretPos(CharPos{1,0});
    QTest::keyPress(mEdit.get(), Qt::Key_Delete);
    QCOMPARE(mEdit->content(), QStringList{"acde"});
    QCOMPARE(mEdit->caretPos(), CharPos(1,0));
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    QCOMPARE(mEdit->caretPos(), CharPos(1,0));
    mEdit->redo();
    QCOMPARE(mEdit->content(), QStringList{"acde"});
    QCOMPARE(mEdit->caretPos(), CharPos(1,0));
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    QCOMPARE(mEdit->caretPos(), CharPos(1,0));

    // DeletePreviousChar (Backspace): undo puts the caret back behind the
    // restored char
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretPos(CharPos{2,0});
    QTest::keyPress(mEdit.get(), Qt::Key_Backspace);
    QCOMPARE(mEdit->content(), QStringList{"acde"});
    QCOMPARE(mEdit->caretPos(), CharPos(1,0));
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    QCOMPARE(mEdit->caretPos(), CharPos(2,0));
    mEdit->redo();
    QCOMPARE(mEdit->content(), QStringList{"acde"});
    QCOMPARE(mEdit->caretPos(), CharPos(1,0));
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    QCOMPARE(mEdit->caretPos(), CharPos(2,0));

    // MergeWithNextLine (Delete at end of line): undo splits the lines back
    // and returns the caret to the merge point
    clearContent();
    mEdit->loadContent(QStringList{"ab","cd"});
    mEdit->setCaretPos(CharPos{2,0});
    QTest::keyPress(mEdit.get(), Qt::Key_Delete);
    QCOMPARE(mEdit->content(), QStringList{"abcd"});
    QCOMPARE(mEdit->caretPos(), CharPos(2,0));
    mEdit->undo();
    QCOMPARE(mEdit->content(), QStringList({"ab","cd"}));
    QCOMPARE(mEdit->caretPos(), CharPos(2,0));
    mEdit->redo();
    QCOMPARE(mEdit->content(), QStringList{"abcd"});
    QCOMPARE(mEdit->caretPos(), CharPos(2,0));
    mEdit->undo();
    QCOMPARE(mEdit->content(), QStringList({"ab","cd"}));
    QCOMPARE(mEdit->caretPos(), CharPos(2,0));
}

void TestQSyneditCpp::test_undo_added_signal()
{
    // contract: exactly one addedUndo emission per completed non-empty edit
    // block; GroupBreak markers (inserted when the char class changes) never
    // emit on their own; undo emits nothing, redo emits once per restored
    // block (the undo stack grew back)
    clearContent();
    mEdit->loadContent(QStringList{""});
    QSignalSpy spy(mEdit->mUndoList.get(), &UndoList::addedUndo);
    QVERIFY(spy.isValid());

    QTest::keyPress(mEdit.get(), Qt::Key_A);
    QCOMPARE(spy.count(), 1);
    QTest::keyPress(mEdit.get(), Qt::Key_B);
    QCOMPARE(spy.count(), 2);
    // word -> space transition inserts a GroupBreak item: the emission count
    // must still grow by exactly one per block
    QTest::keyPress(mEdit.get(), Qt::Key_Space);
    QCOMPARE(spy.count(), 3);
    QTest::keyPress(mEdit.get(), Qt::Key_C);
    QCOMPARE(spy.count(), 4);

    mEdit->undo();
    QCOMPARE(spy.count(), 4);
    // redo restores the block onto the undo stack: exactly one emission per
    // restored block (restoreChange dedups multiple items of one block)
    mEdit->redo();
    QCOMPARE(spy.count(), 5);
}

void QSynedit::TestQSyneditCpp::test_break_line_in_empty_file()
{
    clearContent();
    QTest::keyPress(mEdit.get(), Qt::Key_Enter);
    QCOMPARE(mEdit->content(),QStringList({"",""}));
    QCOMPARE(mEdit->caretPos(),CharPos(0,1));
    QCOMPARE(mEdit->selBegin(),CharPos(0,1));
    QCOMPARE(mEdit->selEnd(),CharPos(0,1));
    QCOMPARE(mInsertStartLines, QList<int>{1});
    QCOMPARE(mInsertLineCounts, QList<int>{1});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretY | StatusChange::Modified | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,1}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList({""}));
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{1});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretY | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(!mEdit->canUndo());
    QVERIFY(mEdit->empty());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),QStringList({"",""}));
    QCOMPARE(mEdit->caretPos(),CharPos(0,1));
    QCOMPARE(mEdit->selBegin(),CharPos(0,1));
    QCOMPARE(mEdit->selEnd(),CharPos(0,1));
    QCOMPARE(mInsertStartLines, QList<int>{1});
    QCOMPARE(mInsertLineCounts, QList<int>{1});
    QCOMPARE(mDeleteStartLines, QList<int>{});
    QCOMPARE(mDeleteLineCounts, QList<int>{});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretY | StatusChange::Modified | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,1}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(!mEdit->canRedo());
    QVERIFY(mEdit->modified());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList({""}));
    QCOMPARE(mEdit->caretPos(),CharPos(0,0));
    QCOMPARE(mEdit->selBegin(),CharPos(0,0));
    QCOMPARE(mEdit->selEnd(),CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>{});
    QCOMPARE(mInsertLineCounts, QList<int>{});
    QCOMPARE(mDeleteStartLines, QList<int>{1});
    QCOMPARE(mDeleteLineCounts, QList<int>{1});
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretY | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(!mEdit->canUndo());
    QVERIFY(mEdit->empty());
    QVERIFY(!mEdit->modified());
}

void QSynedit::TestQSyneditCpp::test_break_lines()
{
    QStringList text1({
                         " /* */",
                         "int main() {  }",
                         "return 0;"
                      });
    QStringList text2({
                         " /*",
                         "",
                         "*/",
                         "int main() {  }",
                         "return 0;"
                      });
    QStringList text3({
                         " /*",
                         "",
                         "*/",
                         "int main() { ",
                         "\t",
                         "}",
                         "return 0;"
                      });
    QStringList text4({
                         " /*",
                         "",
                         "*/",
                         "int main() { ",
                         "\t",
                         "}",
                         "ret",
                         "urn 0;"
                      });
    clearContent();
    mEdit->loadContent(text1);
    QCOMPARE(mEdit->codeBlockCount(),0);
    mEdit->setCaretPos(CharPos{3,0});
    clearSignalDatas();
    QTest::keyPress(mEdit.get(),Qt::Key_Enter);
    QCOMPARE(mEdit->content(), text2);
    QCOMPARE(mEdit->caretPos(), CharPos(0,1));
    QCOMPARE(mEdit->selBegin(), CharPos(0,1));
    QCOMPARE(mEdit->selEnd(), CharPos(0,1));
    QCOMPARE(mInsertStartLines, QList<int>({1,1}));
    QCOMPARE(mInsertLineCounts, QList<int>({1,1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretY | StatusChange::CaretX | StatusChange::ModifyChanged | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,1,1}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));

    mEdit->setCaretPos(CharPos{13,3});
    clearSignalDatas();
    QTest::keyPress(mEdit.get(),Qt::Key_Enter);
    QCOMPARE(mEdit->content(), text3);
    QCOMPARE(mEdit->caretPos(), CharPos(1,4));
    QCOMPARE(mEdit->selBegin(), CharPos(1,4));
    QCOMPARE(mEdit->selEnd(), CharPos(1,4));
    QCOMPARE(mInsertStartLines, QList<int>({4,4}));
    QCOMPARE(mInsertLineCounts, QList<int>({1,1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretY | StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,4,4}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));
    QCOMPARE(mEdit->codeBlockCount(),2);
    QVERIFY(mEdit->hasCodeBlock(3,5));

    mEdit->setCaretPos(CharPos{3,6});
    clearSignalDatas();
    QTest::keyPress(mEdit.get(),Qt::Key_Enter);
    QCOMPARE(mEdit->content(), text4);
    QCOMPARE(mEdit->caretPos(), CharPos(0,7));
    QCOMPARE(mEdit->selBegin(), CharPos(0,7));
    QCOMPARE(mEdit->selEnd(), CharPos(0,7));
    QCOMPARE(mInsertStartLines, QList<int>({6}));
    QCOMPARE(mInsertLineCounts, QList<int>({1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretY | StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({6,7}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(), text3);
    QCOMPARE(mEdit->caretPos(), CharPos(3,6));
    QCOMPARE(mEdit->selBegin(), CharPos(3,6));
    QCOMPARE(mEdit->selEnd(), CharPos(3,6));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({6}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretY | StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({6}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(), text2);
    QCOMPARE(mEdit->caretPos(), CharPos(13,3));
    QCOMPARE(mEdit->selBegin(), CharPos(13,3));
    QCOMPARE(mEdit->selEnd(), CharPos(13,3));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({4}));
    QCOMPARE(mDeleteLineCounts, QList<int>({2}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretY | StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QCOMPARE(mEdit->codeBlockCount(),1);

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(), text1);
    QCOMPARE(mEdit->caretPos(), CharPos(3,0));
    QCOMPARE(mEdit->selBegin(), CharPos(3,0));
    QCOMPARE(mEdit->selEnd(), CharPos(3,0));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({1}));
    QCOMPARE(mDeleteLineCounts, QList<int>({2}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretY | StatusChange::CaretX | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(), text2);
    QCOMPARE(mEdit->caretPos(), CharPos(0,1));
    QCOMPARE(mEdit->selBegin(), CharPos(0,1));
    QCOMPARE(mEdit->selEnd(), CharPos(0,1));
    QCOMPARE(mInsertStartLines, QList<int>({1,1}));
    QCOMPARE(mInsertLineCounts, QList<int>({1,1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretY | StatusChange::CaretX | StatusChange::ModifyChanged | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,1,0,1}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1,1}));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(), text3);
    QCOMPARE(mEdit->caretPos(), CharPos(1,4));
    QCOMPARE(mEdit->selBegin(), CharPos(1,4));
    QCOMPARE(mEdit->selEnd(), CharPos(1,4));
    QCOMPARE(mInsertStartLines, QList<int>({4,4}));
    QCOMPARE(mInsertLineCounts, QList<int>({1,1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretY | StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,4,3,4}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1,1}));
    QCOMPARE(mEdit->codeBlockCount(),2);
    QVERIFY(mEdit->hasCodeBlock(3,5));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(), text4);
    QCOMPARE(mEdit->caretPos(), CharPos(0,7));
    QCOMPARE(mEdit->selBegin(), CharPos(0,7));
    QCOMPARE(mEdit->selEnd(), CharPos(0,7));
    QCOMPARE(mInsertStartLines, QList<int>({6}));
    QCOMPARE(mInsertLineCounts, QList<int>({1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretX | StatusChange::CaretY | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({6,7}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(!mEdit->canRedo());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(), text3);
    QCOMPARE(mEdit->caretPos(), CharPos(3,6));
    QCOMPARE(mEdit->selBegin(), CharPos(3,6));
    QCOMPARE(mEdit->selEnd(), CharPos(3,6));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({6}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretY | StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({6}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(), text2);
    QCOMPARE(mEdit->caretPos(), CharPos(13,3));
    QCOMPARE(mEdit->selBegin(), CharPos(13,3));
    QCOMPARE(mEdit->selEnd(), CharPos(13,3));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({4}));
    QCOMPARE(mDeleteLineCounts, QList<int>({2}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretY | StatusChange::CaretX | StatusChange::Modified),
             }));
    QCOMPARE(mReparseStarts, QList<int>({3,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QCOMPARE(mEdit->codeBlockCount(),1);

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(), text1);
    QCOMPARE(mEdit->caretPos(), CharPos(3,0));
    QCOMPARE(mEdit->selBegin(), CharPos(3,0));
    QCOMPARE(mEdit->selEnd(), CharPos(3,0));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({1}));
    QCOMPARE(mDeleteLineCounts, QList<int>({2}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      (StatusChange::CaretY | StatusChange::CaretX | StatusChange::ModifyChanged),
             }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_break_lines_with_collapsed_block()
{
    //break line after leading space
    //break line before '{'
    //collapse state should be keeped
    QStringList text1{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\t",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text3{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\t",
        "\tif (x>0)",
        "\t{",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    mEdit->loadContent(text1);
    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));
    mEdit->collapse(0,2);
    mEdit->collapse(5,7);
    mEdit->collapse(9,11);
    QVERIFY(mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,8));
    QVERIFY(mEdit->isCollapsed(5,7));
    QVERIFY(mEdit->isCollapsed(9,11));


    mEdit->setCaretPos(CharPos{1,5}); //caret between "\t" and "if (x>0) {"
    clearSignalDatas();
    QTest::keyPress(mEdit.get(),Qt::Key_Enter);
    QCOMPARE(mEdit->content(), text2);
    QCOMPARE(mEdit->caretPos(), CharPos(1,6));
    QCOMPARE(mEdit->selBegin(), CharPos(1,6));
    QCOMPARE(mEdit->selEnd(), CharPos(1,6));
    QCOMPARE(mInsertStartLines, QList<int>({5}));
    QCOMPARE(mInsertLineCounts, QList<int>({1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({ StatusChange::Modified | StatusChange::ModifyChanged | StatusChange::CaretY}));
    QCOMPARE(mReparseStarts, QList<int>({5,6}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,9));
    QVERIFY(mEdit->hasCodeBlock(6,8));
    QVERIFY(mEdit->hasCodeBlock(10,12));
    QVERIFY(mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(!mEdit->isCollapsed(6,8));
    QVERIFY(mEdit->isCollapsed(10,12));

    mEdit->setCaretPos(CharPos{9,6}); //caret between "if (x>0)" and " {"
    clearSignalDatas();
    QTest::keyPress(mEdit.get(),Qt::Key_Enter);
    QCOMPARE(mEdit->content(), text3);
    QCOMPARE(mEdit->caretPos(), CharPos(1,7));
    QCOMPARE(mEdit->selBegin(), CharPos(1,7));
    QCOMPARE(mEdit->selEnd(), CharPos(1,7));
    QCOMPARE(mInsertStartLines, QList<int>({6}));
    QCOMPARE(mInsertLineCounts, QList<int>({1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({ StatusChange::Modified | StatusChange::CaretX | StatusChange::CaretY}));
    QCOMPARE(mReparseStarts, QList<int>({6,7}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,10));
    QVERIFY(mEdit->hasCodeBlock(7,9));
    QVERIFY(mEdit->hasCodeBlock(11,13));
    QVERIFY(mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,10));
    QVERIFY(!mEdit->isCollapsed(7,9));
    QVERIFY(mEdit->isCollapsed(11,13));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(), text2);
    QCOMPARE(mEdit->caretPos(), CharPos(9,6));
    QCOMPARE(mEdit->selBegin(), CharPos(9,6));
    QCOMPARE(mEdit->selEnd(), CharPos(9,6));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({6}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({ StatusChange::Modified |StatusChange::CaretY | StatusChange::CaretX}));
    QCOMPARE(mReparseStarts, QList<int>({6}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,9));
    QVERIFY(mEdit->hasCodeBlock(6,8));
    QVERIFY(mEdit->hasCodeBlock(10,12));
    QVERIFY(mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(!mEdit->isCollapsed(6,8));
    QVERIFY(mEdit->isCollapsed(10,12));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(), text1);
    QCOMPARE(mEdit->caretPos(), CharPos(1,5));
    QCOMPARE(mEdit->selBegin(), CharPos(1,5));
    QCOMPARE(mEdit->selEnd(), CharPos(1,5));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({5}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({ StatusChange::ModifyChanged |StatusChange::CaretY | StatusChange::CaretX}));
    QCOMPARE(mReparseStarts, QList<int>({5}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));
    QVERIFY(mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,8));
    QVERIFY(!mEdit->isCollapsed(5,7));
    QVERIFY(mEdit->isCollapsed(9,11));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(), text2);
    QCOMPARE(mEdit->caretPos(), CharPos(1,6));
    QCOMPARE(mEdit->selBegin(), CharPos(1,6));
    QCOMPARE(mEdit->selEnd(), CharPos(1,6));
    QCOMPARE(mInsertStartLines, QList<int>({5}));
    QCOMPARE(mInsertLineCounts, QList<int>({1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({ StatusChange::Modified | StatusChange::ModifyChanged | StatusChange::CaretY}));
    QCOMPARE(mReparseStarts, QList<int>({5,6}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,9));
    QVERIFY(mEdit->hasCodeBlock(6,8));
    QVERIFY(mEdit->hasCodeBlock(10,12));
    QVERIFY(mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(!mEdit->isCollapsed(6,8));
    QVERIFY(mEdit->isCollapsed(10,12));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(), text3);
    QCOMPARE(mEdit->caretPos(), CharPos(1,7));
    QCOMPARE(mEdit->selBegin(), CharPos(1,7));
    QCOMPARE(mEdit->selEnd(), CharPos(1,7));
    QCOMPARE(mInsertStartLines, QList<int>({6}));
    QCOMPARE(mInsertLineCounts, QList<int>({1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({ StatusChange::Modified | StatusChange::CaretY}));
    QCOMPARE(mReparseStarts, QList<int>({6,7}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,10));
    QVERIFY(mEdit->hasCodeBlock(7,9));
    QVERIFY(mEdit->hasCodeBlock(11,13));
    QVERIFY(mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,10));
    QVERIFY(!mEdit->isCollapsed(7,9));
    QVERIFY(mEdit->isCollapsed(11,13));

    QVERIFY(!mEdit->canRedo());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(), text2);
    QCOMPARE(mEdit->caretPos(), CharPos(9,6));
    QCOMPARE(mEdit->selBegin(), CharPos(9,6));
    QCOMPARE(mEdit->selEnd(), CharPos(9,6));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({6}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({ StatusChange::Modified |StatusChange::CaretY | StatusChange::CaretX}));
    QCOMPARE(mReparseStarts, QList<int>({6}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,9));
    QVERIFY(mEdit->hasCodeBlock(6,8));
    QVERIFY(mEdit->hasCodeBlock(10,12));
    QVERIFY(mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(!mEdit->isCollapsed(6,8));
    QVERIFY(mEdit->isCollapsed(10,12));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(), text1);
    QCOMPARE(mEdit->caretPos(), CharPos(1,5));
    QCOMPARE(mEdit->selBegin(), CharPos(1,5));
    QCOMPARE(mEdit->selEnd(), CharPos(1,5));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({5}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({ StatusChange::ModifyChanged |StatusChange::CaretY | StatusChange::CaretX}));
    QCOMPARE(mReparseStarts, QList<int>({5}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));
    QVERIFY(mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,8));
    QVERIFY(!mEdit->isCollapsed(5,7));
    QVERIFY(mEdit->isCollapsed(9,11));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_break_lines_with_collapsed_block2()
{
    //break after '}'
    //collapse state should be keeped
    QStringList text1{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "\t",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };

    mEdit->loadContent(text1);
    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));
    mEdit->collapse(0,2);
    mEdit->collapse(5,7);
    mEdit->collapse(9,11);
    QVERIFY(mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,8));
    QVERIFY(mEdit->isCollapsed(5,7));
    QVERIFY(mEdit->isCollapsed(9,11));

    mEdit->setCaretPos(CharPos{2,7});
    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_Return);
    QCOMPARE(mEdit->content(), text2);
    QCOMPARE(mEdit->caretPos(), CharPos(1,8));
    QCOMPARE(mEdit->selBegin(), CharPos(1,8));
    QCOMPARE(mEdit->selEnd(), CharPos(1,8));
    QCOMPARE(mInsertStartLines, QList<int>({8}));
    QCOMPARE(mInsertLineCounts, QList<int>({1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({ StatusChange::Modified | StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::CaretY}));
    QCOMPARE(mReparseStarts, QList<int>({7,8}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,9));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(10,12));
    QVERIFY(mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(mEdit->isCollapsed(5,7));
    QVERIFY(mEdit->isCollapsed(10,12));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(), text1);
    QCOMPARE(mEdit->caretPos(), CharPos(2,7));
    QCOMPARE(mEdit->selBegin(), CharPos(2,7));
    QCOMPARE(mEdit->selEnd(), CharPos(2,7));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({8}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({ StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::CaretY}));
    QCOMPARE(mReparseStarts, QList<int>({7}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));
    QVERIFY(mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,8));
    QVERIFY(mEdit->isCollapsed(5,7));
    QVERIFY(mEdit->isCollapsed(9,11));
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(), text2);
    QCOMPARE(mEdit->caretPos(), CharPos(1,8));
    QCOMPARE(mEdit->selBegin(), CharPos(1,8));
    QCOMPARE(mEdit->selEnd(), CharPos(1,8));
    QCOMPARE(mInsertStartLines, QList<int>({8}));
    QCOMPARE(mInsertLineCounts, QList<int>({1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({ StatusChange::Modified | StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::CaretY}));
    QCOMPARE(mReparseStarts, QList<int>({7,8}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,9));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(10,12));
    QVERIFY(mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(mEdit->isCollapsed(5,7));
    QVERIFY(mEdit->isCollapsed(10,12));
    QVERIFY(!mEdit->canRedo());

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(), text1);
    QCOMPARE(mEdit->caretPos(), CharPos(2,7));
    QCOMPARE(mEdit->selBegin(), CharPos(2,7));
    QCOMPARE(mEdit->selEnd(), CharPos(2,7));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({8}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({ StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::CaretY}));
    QCOMPARE(mReparseStarts, QList<int>({7}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));
    QVERIFY(mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,8));
    QVERIFY(mEdit->isCollapsed(5,7));
    QVERIFY(mEdit->isCollapsed(9,11));
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_break_lines_with_collapsed_block3()
{
    //break after '}'
    //the changing block should be uncollapsed
    QStringList text1{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\t",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    mEdit->loadContent(text1);
    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));
    mEdit->collapse(0,2);
    mEdit->collapse(5,7);
    mEdit->collapse(9,11);
    QVERIFY(mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,8));
    QVERIFY(mEdit->isCollapsed(5,7));
    QVERIFY(mEdit->isCollapsed(9,11));

    mEdit->setCaretPos(CharPos{11,5});
    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_Return);
    QCOMPARE(mEdit->content(), text2);
    QCOMPARE(mEdit->caretPos(), CharPos(2,6));
    QCOMPARE(mEdit->selBegin(), CharPos(2,6));
    QCOMPARE(mEdit->selEnd(), CharPos(2,6));
    QCOMPARE(mInsertStartLines, QList<int>({6}));
    QCOMPARE(mInsertLineCounts, QList<int>({1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({ StatusChange::Modified | StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::CaretY}));
    QCOMPARE(mReparseStarts, QList<int>({5,6}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,9));
    QVERIFY(mEdit->hasCodeBlock(5,8));
    QVERIFY(mEdit->hasCodeBlock(10,12));
    QVERIFY(mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(!mEdit->isCollapsed(5,8));
    QVERIFY(mEdit->isCollapsed(10,12));

    mEdit->collapse(5,8); //Caret at (5,11) after collapse
    QVERIFY(mEdit->isCollapsed(5,8));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(), text1);
    QCOMPARE(mEdit->caretPos(), CharPos(11,5));
    QCOMPARE(mEdit->selBegin(), CharPos(11,5));
    QCOMPARE(mEdit->selEnd(), CharPos(11,5));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({6}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({ StatusChange::ModifyChanged, }));
    QCOMPARE(mReparseStarts, QList<int>({5}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));
    QVERIFY(mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,8));
    QVERIFY(!mEdit->isCollapsed(5,7));
    QVERIFY(mEdit->isCollapsed(9,11));

    mEdit->collapse(5,7);
    QVERIFY(mEdit->isCollapsed(5,7));
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(), text2);
    QCOMPARE(mEdit->caretPos(), CharPos(2,6));
    QCOMPARE(mEdit->selBegin(), CharPos(2,6));
    QCOMPARE(mEdit->selEnd(), CharPos(2,6));
    QCOMPARE(mInsertStartLines, QList<int>({6}));
    QCOMPARE(mInsertLineCounts, QList<int>({1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({ StatusChange::Modified | StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::CaretY}));
    QCOMPARE(mReparseStarts, QList<int>({5,6}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,9));
    QVERIFY(mEdit->hasCodeBlock(5,8));
    QVERIFY(mEdit->hasCodeBlock(10,12));
    QVERIFY(mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(!mEdit->isCollapsed(5,8));
    QVERIFY(mEdit->isCollapsed(10,12));

    mEdit->collapse(5,8); //Caret at (5,11) after collapse
    QVERIFY(mEdit->isCollapsed(5,8));

    QVERIFY(!mEdit->canRedo());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(), text1);
    QCOMPARE(mEdit->caretPos(), CharPos(11,5));
    QCOMPARE(mEdit->selBegin(), CharPos(11,5));
    QCOMPARE(mEdit->selEnd(), CharPos(11,5));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({6}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({ StatusChange::ModifyChanged,}));
    QCOMPARE(mReparseStarts, QList<int>({5}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));
    QVERIFY(mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,8));
    QVERIFY(!mEdit->isCollapsed(5,7));
    QVERIFY(mEdit->isCollapsed(9,11));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_if_else_indent()
{
    QStringList text1({
                          "int main() { int x; if (x>0) if (x<0) x++; else	y--; if (y==0) for (int i=0;i<10;i++) x=10;	else y=10; return 0; }"
                      });
    QStringList text2({
                          "int main() {",
                          "\tint x; if (x>0) if (x<0) x++; else	y--; if (y==0) for (int i=0;i<10;i++) x=10;	else y=10; return 0; }"
                      });
    QStringList text3({
                          "int main() {",
                          "\tint x;",
                          "\tif (x>0) if (x<0) x++; else	y--; if (y==0) for (int i=0;i<10;i++) x=10;	else y=10; return 0; }"
                      });
    QStringList text4({
                          "int main() {",
                          "\tint x;",
                          "\tif (x>0)",
                          "\t\tif (x<0) x++; else	y--; if (y==0) for (int i=0;i<10;i++) x=10;	else y=10; return 0; }"
                      });
    QStringList text5({
                          "int main() {",
                          "\tint x;",
                          "\tif (x>0)",
                          "\t\tif (x<0)",
                          "\t\t\tx++; else	y--; if (y==0) for (int i=0;i<10;i++) x=10;	else y=10; return 0; }"
                      });
    QStringList text6({
                          "int main() {",
                          "\tint x;",
                          "\tif (x>0)",
                          "\t\tif (x<0)",
                          "\t\t\tx++;",
                          "\t\telse	y--; if (y==0) for (int i=0;i<10;i++) x=10;	else y=10; return 0; }"
                      });
    QStringList text7({
                          "int main() {",
                          "\tint x;",
                          "\tif (x>0)",
                          "\t\tif (x<0)",
                          "\t\t\tx++;",
                          "\t\telse",
                          "\t\t\ty--; if (y==0) for (int i=0;i<10;i++) x=10;	else y=10; return 0; }"
                      });
    QStringList text8({
                          "int main() {",
                          "\tint x;",
                          "\tif (x>0)",
                          "\t\tif (x<0)",
                          "\t\t\tx++;",
                          "\t\telse",
                          "\t\t\ty--;",
                          "\tif (y==0) for (int i=0;i<10;i++) x=10;	else y=10; return 0; }"
                      });
    QStringList text9({
                          "int main() {",
                          "\tint x;",
                          "\tif (x>0)",
                          "\t\tif (x<0)",
                          "\t\t\tx++;",
                          "\t\telse",
                          "\t\t\ty--;",
                          "\tif (y==0)",
                          "\t\tfor (int i=0;i<10;i++) x=10;	else y=10; return 0; }"
                      });
    QStringList text10({
                          "int main() {",
                          "\tint x;",
                          "\tif (x>0)",
                          "\t\tif (x<0)",
                          "\t\t\tx++;",
                          "\t\telse",
                          "\t\t\ty--;",
                          "\tif (y==0)",
                          "\t\tfor (int i=0;i<10;i++)",
                          "\t\t\tx=10;	else y=10; return 0; }"
                      });
    QStringList text11({
                          "int main() {",
                          "\tint x;",
                          "\tif (x>0)",
                          "\t\tif (x<0)",
                          "\t\t\tx++;",
                          "\t\telse",
                          "\t\t\ty--;",
                          "\tif (y==0)",
                          "\t\tfor (int i=0;i<10;i++)",
                          "\t\t\tx=10;",
                          "\telse y=10; return 0; }"
                      });
    QStringList text12({
                          "int main() {",
                          "\tint x;",
                          "\tif (x>0)",
                          "\t\tif (x<0)",
                          "\t\t\tx++;",
                          "\t\telse",
                          "\t\t\ty--;",
                          "\tif (y==0)",
                          "\t\tfor (int i=0;i<10;i++)",
                          "\t\t\tx=10;",
                          "\telse",
                          "\t\ty=10; return 0; }"
                      });
    QStringList text13({
                          "int main() {",
                          "\tint x;",
                          "\tif (x>0)",
                          "\t\tif (x<0)",
                          "\t\t\tx++;",
                          "\t\telse",
                          "\t\t\ty--;",
                          "\tif (y==0)",
                          "\t\tfor (int i=0;i<10;i++)",
                          "\t\t\tx=10;",
                          "\telse",
                          "\t\ty=10;",
                          "\treturn 0; }"
                      });
    QStringList text14({
                          "int main() {",
                          "\tint x;",
                          "\tif (x>0)",
                          "\t\tif (x<0)",
                          "\t\t\tx++;",
                          "\t\telse",
                          "\t\t\ty--;",
                          "\tif (y==0)",
                          "\t\tfor (int i=0;i<10;i++)",
                          "\t\t\tx=10;",
                          "\telse",
                          "\t\ty=10;",
                          "\treturn 0;",
                          "}"
                      });
    mEdit->loadContent(text1);
    QCOMPARE(mEdit->codeBlockCount(),0);

    mEdit->setCaretPos(CharPos{12,0});
    QTest::keyPress(mEdit.get(), Qt::Key_Return);
    QCOMPARE(mEdit->content(), text2);

    mEdit->setCaretPos(CharPos{7,1});
    QTest::keyPress(mEdit.get(), Qt::Key_Return);
    QCOMPARE(mEdit->content(), text3);

    mEdit->setCaretPos(CharPos{9,2});
    QTest::keyPress(mEdit.get(), Qt::Key_Return);
    QCOMPARE(mEdit->content(), text4);

    mEdit->setCaretPos(CharPos{10,3});
    QTest::keyPress(mEdit.get(), Qt::Key_Return);
    QCOMPARE(mEdit->content(), text5);

    mEdit->setCaretPos(CharPos{7,4});
    QTest::keyPress(mEdit.get(), Qt::Key_Return);
    QCOMPARE(mEdit->content(), text6);

    mEdit->setCaretPos(CharPos{6,5});
    QTest::keyPress(mEdit.get(), Qt::Key_Return);
    QCOMPARE(mEdit->content(), text7);

    mEdit->setCaretPos(CharPos{7,6});
    QTest::keyPress(mEdit.get(), Qt::Key_Return);
    QCOMPARE(mEdit->content(), text8);

    mEdit->setCaretPos(CharPos{10,7});
    QTest::keyPress(mEdit.get(), Qt::Key_Return);
    QCOMPARE(mEdit->content(), text9);

    mEdit->setCaretPos(CharPos{24,8});
    QTest::keyPress(mEdit.get(), Qt::Key_Return);
    QCOMPARE(mEdit->content(), text10);

    mEdit->setCaretPos(CharPos{8,9});
    QTest::keyPress(mEdit.get(), Qt::Key_Return);
    QCOMPARE(mEdit->content(), text11);

    mEdit->setCaretPos(CharPos{5,10});
    QTest::keyPress(mEdit.get(), Qt::Key_Return);
    QCOMPARE(mEdit->content(), text12);

    mEdit->setCaretPos(CharPos{7,11});
    QTest::keyPress(mEdit.get(), Qt::Key_Return);
    QCOMPARE(mEdit->content(), text13);

    mEdit->setCaretPos(CharPos{10,12});
    QTest::keyPress(mEdit.get(), Qt::Key_Return);
    QCOMPARE(mEdit->content(), text14);

    //undo
    mEdit->undo();
    QCOMPARE(mEdit->content(), text13);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text12);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text11);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text10);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text9);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text8);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text7);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text6);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text5);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text4);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text3);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text2);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text1);
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    mEdit->redo();
    QCOMPARE(mEdit->content(),text3);
    mEdit->redo();
    QCOMPARE(mEdit->content(),text4);
    mEdit->redo();
    QCOMPARE(mEdit->content(),text5);
    mEdit->redo();
    QCOMPARE(mEdit->content(),text6);
    mEdit->redo();
    QCOMPARE(mEdit->content(),text7);
    mEdit->redo();
    QCOMPARE(mEdit->content(),text8);
    mEdit->redo();
    QCOMPARE(mEdit->content(),text9);
    mEdit->redo();
    QCOMPARE(mEdit->content(),text10);
    mEdit->redo();
    QCOMPARE(mEdit->content(),text11);
    mEdit->redo();
    QCOMPARE(mEdit->content(),text12);
    mEdit->redo();
    QCOMPARE(mEdit->content(),text13);
    mEdit->redo();
    QCOMPARE(mEdit->content(),text14);
    QVERIFY(!mEdit->canRedo());

    //undo
    mEdit->undo();
    QCOMPARE(mEdit->content(), text13);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text12);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text11);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text10);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text9);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text8);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text7);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text6);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text5);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text4);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text3);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text2);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text1);
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_delete_current_line_in_empty_file()
{
    clearContent();
    mEdit->processCommand(EditCommand::DeleteLine);
    QCOMPARE(mEdit->content(), QStringList{""});
    QCOMPARE(mEdit->caretPos(), CharPos(0,0));
    QCOMPARE(mEdit->selBegin(), CharPos(0,0));
    QCOMPARE(mEdit->selEnd(), CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({}));
    QCOMPARE(mReparseStarts, QList<int>({}));
    QCOMPARE(mReparseCounts, QList<int>({}));
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_delete_current_line()
{
    QStringList text1({
                          "#include <iostream>",
                          "int main() {",
                          " return 0;",
                          "}"
                      });
    QStringList text2({
                          "#include <iostream>",
                          " return 0;",
                          "}"
                      });
    QStringList text3({
                          "#include <iostream>",
                          " return 0;",
                      });

    mEdit->loadContent(text1);
    QCOMPARE(mEdit->codeBlockCount(),1);
    QVERIFY(mEdit->hasCodeBlock(1,3));

    mEdit->setCaretPos(CharPos{0,1});
    clearSignalDatas();
    mEdit->processCommand(EditCommand::DeleteLine);
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos(0,1));
    QCOMPARE(mEdit->selBegin(), CharPos(0,1));
    QCOMPARE(mEdit->selEnd(), CharPos(0,1));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({1}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::ModifyChanged
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QCOMPARE(mEdit->codeBlockCount(),0);


    mEdit->setCaretPos(CharPos{0,2});
    clearSignalDatas();
    mEdit->processCommand(EditCommand::DeleteLine);
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(), CharPos(10,1));
    QCOMPARE(mEdit->selBegin(), CharPos(10,1));
    QCOMPARE(mEdit->selEnd(), CharPos(10,1));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({2}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::CaretY | StatusChange::CaretX
                                  }));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos(0,2));
    QCOMPARE(mEdit->selBegin(), CharPos(0,2));
    QCOMPARE(mEdit->selEnd(), CharPos(0,2));
    QCOMPARE(mInsertStartLines, QList<int>({2}));
    QCOMPARE(mInsertLineCounts, QList<int>({1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::CaretY | StatusChange::CaretX
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1,2}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos(0,1));
    QCOMPARE(mEdit->selBegin(), CharPos(0,1));
    QCOMPARE(mEdit->selEnd(), CharPos(0,1));
    QCOMPARE(mInsertStartLines, QList<int>({1}));
    QCOMPARE(mInsertLineCounts, QList<int>({1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::CaretY | StatusChange::ModifyChanged
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1,2}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
    QCOMPARE(mEdit->codeBlockCount(),1);
    QVERIFY(mEdit->hasCodeBlock(1,3));

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos(0,1));
    QCOMPARE(mEdit->selBegin(), CharPos(0,1));
    QCOMPARE(mEdit->selEnd(), CharPos(0,1));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({1}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QCOMPARE(mEdit->codeBlockCount(),0);

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(), CharPos(10,1));
    QCOMPARE(mEdit->selBegin(), CharPos(10,1));
    QCOMPARE(mEdit->selEnd(), CharPos(10,1));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({2}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::CaretX
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(!mEdit->canRedo());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos(0,2));
    QCOMPARE(mEdit->selBegin(), CharPos(0,2));
    QCOMPARE(mEdit->selEnd(), CharPos(0,2));
    QCOMPARE(mInsertStartLines, QList<int>({2}));
    QCOMPARE(mInsertLineCounts, QList<int>({1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::CaretY | StatusChange::CaretX
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1,2}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos(0,1));
    QCOMPARE(mEdit->selBegin(), CharPos(0,1));
    QCOMPARE(mEdit->selEnd(), CharPos(0,1));
    QCOMPARE(mInsertStartLines, QList<int>({1}));
    QCOMPARE(mInsertLineCounts, QList<int>({1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::CaretY | StatusChange::ModifyChanged
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1,2}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
    QCOMPARE(mEdit->codeBlockCount(),1);
    QVERIFY(mEdit->hasCodeBlock(1,3));
}

void TestQSyneditCpp::test_duplicate_current_line_in_empty_file()
{
    clearContent();
    mEdit->processCommand(EditCommand::Duplicate);
    QCOMPARE(mEdit->content(),QStringList({"",""}));
    QCOMPARE(mEdit->caretPos(), CharPos(0,1));
    QCOMPARE(mEdit->selBegin(), CharPos(0,1));
    QCOMPARE(mEdit->selEnd(), CharPos(0,1));
    QCOMPARE(mInsertStartLines, QList<int>({1}));
    QCOMPARE(mInsertLineCounts, QList<int>({1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::ModifyChanged | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList({""}));
    QCOMPARE(mEdit->caretPos(), CharPos(0,0));
    QCOMPARE(mEdit->selBegin(), CharPos(0,0));
    QCOMPARE(mEdit->selEnd(), CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({1}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({}));
    QCOMPARE(mReparseCounts, QList<int>({}));
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),QStringList({"",""}));
    QCOMPARE(mEdit->caretPos(), CharPos(0,1));
    QCOMPARE(mEdit->selBegin(), CharPos(0,1));
    QCOMPARE(mEdit->selEnd(), CharPos(0,1));
    QCOMPARE(mInsertStartLines, QList<int>({1}));
    QCOMPARE(mInsertLineCounts, QList<int>({1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::ModifyChanged | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),QStringList({""}));
    QCOMPARE(mEdit->caretPos(), CharPos(0,0));
    QCOMPARE(mEdit->selBegin(), CharPos(0,0));
    QCOMPARE(mEdit->selEnd(), CharPos(0,0));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({1}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({}));
    QCOMPARE(mReparseCounts, QList<int>({}));
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_duplicate_current_line()
{
    QStringList text1({
                          "#include <iostream>",
                          "int main() {",
                          " return 0;",
                          "}"
                      });
    QStringList text2({
                          "#include <iostream>",
                          "int main() {",
                          "int main() {",
                          " return 0;",
                          "}"
                      });
    QStringList text3({
                          "#include <iostream>",
                          "int main() {",
                          "int main() {",
                          " return 0;",
                          " return 0;",
                          "}"
                      });

    mEdit->loadContent(text1);
    QCOMPARE(mEdit->codeBlockCount(),1);
    QVERIFY(mEdit->hasCodeBlock(1,3));
    mEdit->setCaretPos(CharPos{1,1});
    clearSignalDatas();
    mEdit->processCommand(EditCommand::Duplicate);
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos(1,2));
    QCOMPARE(mEdit->selBegin(), CharPos(1,2));
    QCOMPARE(mEdit->selEnd(), CharPos(1,2));
    QCOMPARE(mInsertStartLines, QList<int>({2}));
    QCOMPARE(mInsertLineCounts, QList<int>({1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({2}));
    QCOMPARE(mReparseCounts, QList<int>({3}));
    QCOMPARE(mEdit->codeBlockCount(),2);
    QVERIFY(mEdit->hasCodeBlock(2,4));

    mEdit->setCaretPos(CharPos{3,3});
    clearSignalDatas();
    mEdit->processCommand(EditCommand::Duplicate);
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(), CharPos(3,4));
    QCOMPARE(mEdit->selBegin(), CharPos(3,4));
    QCOMPARE(mEdit->selEnd(), CharPos(3,4));
    QCOMPARE(mInsertStartLines, QList<int>({4}));
    QCOMPARE(mInsertLineCounts, QList<int>({1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({4}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QCOMPARE(mEdit->codeBlockCount(),2);
    QVERIFY(mEdit->hasCodeBlock(2,5));
    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos(3,3));
    QCOMPARE(mEdit->selBegin(), CharPos(3,3));
    QCOMPARE(mEdit->selEnd(), CharPos(3,3));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({4}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({4}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QCOMPARE(mEdit->codeBlockCount(),2);
    QVERIFY(mEdit->hasCodeBlock(2,4));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos(1,1));
    QCOMPARE(mEdit->selBegin(), CharPos(1,1));
    QCOMPARE(mEdit->selEnd(), CharPos(1,1));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({2}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                       StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({2}));
    QCOMPARE(mReparseCounts, QList<int>({2}));
    QVERIFY(!mEdit->canUndo());
    QCOMPARE(mEdit->codeBlockCount(),1);
    QVERIFY(mEdit->hasCodeBlock(1,3));

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos(1,2));
    QCOMPARE(mEdit->selBegin(), CharPos(1,2));
    QCOMPARE(mEdit->selEnd(), CharPos(1,2));
    QCOMPARE(mInsertStartLines, QList<int>({2}));
    QCOMPARE(mInsertLineCounts, QList<int>({1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({2}));
    QCOMPARE(mReparseCounts, QList<int>({3}));
    QCOMPARE(mEdit->codeBlockCount(),2);
    QVERIFY(mEdit->hasCodeBlock(2,4));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(), CharPos(3,4));
    QCOMPARE(mEdit->selBegin(), CharPos(3,4));
    QCOMPARE(mEdit->selEnd(), CharPos(3,4));
    QCOMPARE(mInsertStartLines, QList<int>({4}));
    QCOMPARE(mInsertLineCounts, QList<int>({1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::CaretX | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({4}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(!mEdit->canRedo());
    QCOMPARE(mEdit->codeBlockCount(),2);
    QVERIFY(mEdit->hasCodeBlock(2,5));

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos(3,3));
    QCOMPARE(mEdit->selBegin(), CharPos(3,3));
    QCOMPARE(mEdit->selEnd(), CharPos(3,3));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({4}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({4}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QCOMPARE(mEdit->codeBlockCount(),2);
    QVERIFY(mEdit->hasCodeBlock(2,4));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos(1,1));
    QCOMPARE(mEdit->selBegin(), CharPos(1,1));
    QCOMPARE(mEdit->selEnd(), CharPos(1,1));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({2}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                       StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({2}));
    QCOMPARE(mReparseCounts, QList<int>({2}));
    QVERIFY(!mEdit->canUndo());
    QCOMPARE(mEdit->codeBlockCount(),1);
    QVERIFY(mEdit->hasCodeBlock(1,3));
}

void TestQSyneditCpp::test_duplicate_selection()
{
    QStringList text1({
                          "#include <iostream>",
                          "int main() {",
                          " return 0;",
                          "}"
                      });
    QStringList text2({
                          "#includeinclude <iostream>",
                          "int main() {",
                          " return 0;",
                          "}"
                      });
    QStringList text3({
                          "#includeinclude <iostream>",
                          "int main() {",
                          " rain() {",
                          " return 0;",
                          "}"
                      });

    mEdit->loadContent(text1);
    mEdit->setCaretAndSelection(CharPos{1,0}, CharPos{1,0},CharPos{8,0});
    clearSignalDatas();
    mEdit->processCommand(EditCommand::Duplicate);
    QCOMPARE(mEdit->content(), text2);
    QCOMPARE(mEdit->caretPos(), CharPos(15,0));
    QCOMPARE(mEdit->selBegin(), CharPos(8,0));
    QCOMPARE(mEdit->selEnd(), CharPos(15,0));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                       StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::Modified | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    mEdit->setCaretAndSelection(CharPos{2,2}, CharPos{5,1},CharPos{2,2});
    clearSignalDatas();
    mEdit->processCommand(EditCommand::Duplicate);
    QCOMPARE(mEdit->content(), text3);
    QCOMPARE(mEdit->caretPos(), CharPos(2,3));
    QCOMPARE(mEdit->selBegin(), CharPos(2,2));
    QCOMPARE(mEdit->selEnd(), CharPos(2,3));
    QCOMPARE(mInsertStartLines, QList<int>({3}));
    QCOMPARE(mInsertLineCounts, QList<int>({1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                       StatusChange::CaretY | StatusChange::Modified | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({2,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,2}));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(), text2);
    QCOMPARE(mEdit->caretPos(), CharPos(2,2));
    QCOMPARE(mEdit->selBegin(), CharPos(5,1));
    QCOMPARE(mEdit->selEnd(), CharPos(2,2));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({3}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                       StatusChange::CaretY | StatusChange::Modified | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({2}));
    QCOMPARE(mReparseCounts, QList<int>({2}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(), text1);
    QCOMPARE(mEdit->caretPos(), CharPos(1,0));
    QCOMPARE(mEdit->selBegin(), CharPos(1,0));
    QCOMPARE(mEdit->selEnd(), CharPos(8,0));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                       StatusChange::CaretX | StatusChange::CaretY | StatusChange::ModifyChanged | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(), text2);
    QCOMPARE(mEdit->caretPos(), CharPos(15,0));
    QCOMPARE(mEdit->selBegin(), CharPos(8,0));
    QCOMPARE(mEdit->selEnd(), CharPos(15,0));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                       StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::Modified | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(), text3);
    QCOMPARE(mEdit->caretPos(), CharPos(2,3));
    QCOMPARE(mEdit->selBegin(), CharPos(2,2));
    QCOMPARE(mEdit->selEnd(), CharPos(2,3));
    QCOMPARE(mInsertStartLines, QList<int>({3}));
    QCOMPARE(mInsertLineCounts, QList<int>({1}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                       StatusChange::CaretY | StatusChange::CaretX | StatusChange::Modified | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({2,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,2}));

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(), text2);
    QCOMPARE(mEdit->caretPos(), CharPos(2,2));
    QCOMPARE(mEdit->selBegin(), CharPos(5,1));
    QCOMPARE(mEdit->selEnd(), CharPos(2,2));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({3}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                       StatusChange::CaretY | StatusChange::Modified | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({2}));
    QCOMPARE(mReparseCounts, QList<int>({2}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(), text1);
    QCOMPARE(mEdit->caretPos(), CharPos(1,0));
    QCOMPARE(mEdit->selBegin(), CharPos(1,0));
    QCOMPARE(mEdit->selEnd(), CharPos(8,0));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                       StatusChange::CaretX | StatusChange::CaretY | StatusChange::ModifyChanged | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_delete_selection_in_empty_file()
{
    clearContent();
    mEdit->selectAll();
    QTest::keyPress(mEdit.get(), Qt::Key_Delete);
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->canRedo());
    QVERIFY(!mEdit->modified());
    QVERIFY(mEdit->empty());
}

void TestQSyneditCpp::test_delete_while_select_all()
{
    QStringList text1({
                          "#include <iostream>",
                          "int main() {",
                          " return 0;",
                          "}"
                      });
    mEdit->loadContent(text1);

    mEdit->setCaretPos(CharPos{3,2});
    clearSignalDatas();
    mEdit->selectAll();
    QCOMPARE(mEdit->caretPos(), CharPos({3,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,3}));

    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_Delete);
    QCOMPARE(mEdit->content(),QStringList{""});
    QCOMPARE(mEdit->caretPos(), CharPos({0,0}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,0}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({0}));
    QCOMPARE(mDeleteLineCounts, QList<int>({3}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::Selection
                                      | StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({3,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,3}));
    QCOMPARE(mInsertStartLines, QList<int>({0}));
    QCOMPARE(mInsertLineCounts, QList<int>({3}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Selection
                                      | StatusChange::CaretX | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,1,2,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1,1}));

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),QStringList{""});
    QCOMPARE(mEdit->caretPos(), CharPos({0,0}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,0}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({0}));
    QCOMPARE(mDeleteLineCounts, QList<int>({3}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::Selection
                                      | StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({3,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,3}));
    QCOMPARE(mInsertStartLines, QList<int>({0}));
    QCOMPARE(mInsertLineCounts, QList<int>({3}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Selection
                                      | StatusChange::CaretX | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,1,2,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1,1}));
}

void TestQSyneditCpp::test_delete_selection_in_line()
{
    QStringList text1({
                          "#include <iostream>",
                          "int main() {",
                          " return 0;",
                          "}",
                          "int xxx;"
                      });
    QStringList text2({
                          "iostream>",
                          "int main() {",
                          " return 0;",
                          "}",
                          "int xxx;"
                      });
    mEdit->loadContent(text1);

    mEdit->setCaretAndSelection(CharPos({10,0}),CharPos({0,0}),CharPos({10,0}));
    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_Delete);
    QCOMPARE(mEdit->content(), text2);
    QCOMPARE(mEdit->caretPos(), CharPos({0,0}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,0}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Selection
                                      | StatusChange::CaretX  | StatusChange::Modified
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(), text1);
    QCOMPARE(mEdit->caretPos(), CharPos({10,0}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({10,0}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Selection
                                      | StatusChange::CaretX
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(), text2);
    QCOMPARE(mEdit->caretPos(), CharPos({0,0}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,0}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Selection
                                      | StatusChange::CaretX  | StatusChange::Modified
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    QVERIFY(!mEdit->canRedo());


    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(), text1);
    QCOMPARE(mEdit->caretPos(), CharPos({10,0}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({10,0}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Selection
                                      | StatusChange::CaretX
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

}

void TestQSyneditCpp::test_backspace_selection_in_empty_file()
{
    clearContent();
    mEdit->selectAll();
    QTest::keyPress(mEdit.get(), Qt::Key_Backspace);
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->canRedo());
    QVERIFY(!mEdit->modified());
    QVERIFY(mEdit->empty());
}

void TestQSyneditCpp::test_backspace_while_select_all()
{
    QStringList text1({
                          "#include <iostream>",
                          "int main() {",
                          " return 0;",
                          "}"
                      });
    mEdit->loadContent(text1);

    mEdit->setCaretPos(CharPos{3,2});
    clearSignalDatas();
    mEdit->selectAll();
    QCOMPARE(mEdit->caretPos(), CharPos({3,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,3}));

    clearSignalDatas();
    QTest::keyPress(mEdit.get(), Qt::Key_Backspace);
    QCOMPARE(mEdit->content(),QStringList{""});
    QCOMPARE(mEdit->caretPos(), CharPos({0,0}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,0}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({0}));
    QCOMPARE(mDeleteLineCounts, QList<int>({3}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::Selection
                                      | StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({3,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,3}));
    QCOMPARE(mInsertStartLines, QList<int>({0}));
    QCOMPARE(mInsertLineCounts, QList<int>({3}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Selection
                                      | StatusChange::CaretX | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,1,2,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1,1}));

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),QStringList{""});
    QCOMPARE(mEdit->caretPos(), CharPos({0,0}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,0}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({0}));
    QCOMPARE(mDeleteLineCounts, QList<int>({3}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::Selection
                                      | StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({3,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,3}));
    QCOMPARE(mInsertStartLines, QList<int>({0}));
    QCOMPARE(mInsertLineCounts, QList<int>({3}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Selection
                                      | StatusChange::CaretX | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,1,2,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1,1}));
}

void TestQSyneditCpp::test_input_char_while_select_all()
{
    QStringList text1({
                          "#include <iostream>",
                          "int main() {",
                          " return 0;",
                          "}"
                      });
    mEdit->loadContent(text1);

    mEdit->setCaretPos(CharPos{3,2});
    clearSignalDatas();
    mEdit->selectAll();
    QCOMPARE(mEdit->caretPos(), CharPos({3,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,3}));

    clearSignalDatas();
    QTest::keyPress(mEdit.get(), 'a');
    QCOMPARE(mEdit->content(),QStringList{"a"});
    QCOMPARE(mEdit->caretPos(), CharPos({1,0}));
    QCOMPARE(mEdit->selBegin(), CharPos({1,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,0}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({0}));
    QCOMPARE(mDeleteLineCounts, QList<int>({3}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::Selection
                                      | StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({3,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,3}));
    QCOMPARE(mInsertStartLines, QList<int>({0}));
    QCOMPARE(mInsertLineCounts, QList<int>({3}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Selection
                                      | StatusChange::CaretX | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0,0,1,2,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1,1,1,1}));

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),QStringList{"a"});
    QCOMPARE(mEdit->caretPos(), CharPos({1,0}));
    QCOMPARE(mEdit->selBegin(), CharPos({1,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,0}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({0}));
    QCOMPARE(mDeleteLineCounts, QList<int>({3}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::Selection
                                      | StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0}));
    QCOMPARE(mReparseCounts, QList<int>({1,1}));

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({3,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,3}));
    QCOMPARE(mInsertStartLines, QList<int>({0}));
    QCOMPARE(mInsertLineCounts, QList<int>({3}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Selection
                                      | StatusChange::CaretX | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0,0,0,1,2,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1,1,1,1}));
}

void TestQSyneditCpp::test_toggle_comment_in_empty_file()
{
    clearContent();

    mEdit->processCommand(EditCommand::ToggleComment);
    mEdit->processCommand(EditCommand::ToggleComment);
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->canRedo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_toggle_comment_at_file_begin()
{
    QStringList text1{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        "//int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };

    mEdit->loadContent(text1);

    //comment at doc begin and no selection
    mEdit->setCaretPos(CharPos{0,0});
    clearSignalDatas();
    mEdit->toggleComment();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({2,0}));
    QCOMPARE(mEdit->selBegin(), CharPos({2,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({2,0}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::Modified
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({2}));
    QCOMPARE(mEdit->codeBlockCount(),3);

    mEdit->setCaretPos(CharPos{0,0});
    clearSignalDatas();
    mEdit->toggleComment();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,0}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,0}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified,
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({2}));
    QCOMPARE(mEdit->codeBlockCount(),4);

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({0,0}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,0}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified,
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({2}));
    QCOMPARE(mEdit->codeBlockCount(),3);

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,0}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,0}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged,
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({2}));
    QCOMPARE(mEdit->codeBlockCount(),4);

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({2,0}));
    QCOMPARE(mEdit->selBegin(), CharPos({2,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({2,0}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::Modified
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({2}));
    QCOMPARE(mEdit->codeBlockCount(),3);

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,0}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,0}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::CaretX
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({2}));
    QCOMPARE(mEdit->codeBlockCount(),4);

    QVERIFY(!mEdit->canRedo());

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({0,0}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,0}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified,
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({2}));
    QCOMPARE(mEdit->codeBlockCount(),3);

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,0}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,0}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged,
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({2}));
    QCOMPARE(mEdit->codeBlockCount(),4);

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_toggle_comment_at_file_end()
{
    QStringList text1{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "//}"
    };

    mEdit->loadContent(text1);
    mEdit->setCaretPos(CharPos{1,11});
    clearSignalDatas();
    mEdit->toggleComment();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({3,11}));
    QCOMPARE(mEdit->selBegin(), CharPos({3,11}));
    QCOMPARE(mEdit->selEnd(), CharPos({3,11}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::Modified
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({11}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QCOMPARE(mEdit->codeBlockCount(),4);

    clearSignalDatas();
    mEdit->toggleComment();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({1,11}));
    QCOMPARE(mEdit->selBegin(), CharPos({1,11}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,11}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                       StatusChange::CaretX | StatusChange::Modified
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({11}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QCOMPARE(mEdit->codeBlockCount(),4);

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({3,11}));
    QCOMPARE(mEdit->selBegin(), CharPos({3,11}));
    QCOMPARE(mEdit->selEnd(), CharPos({3,11}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                       StatusChange::CaretX | StatusChange::Modified
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({11}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QCOMPARE(mEdit->codeBlockCount(),4);

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({1,11}));
    QCOMPARE(mEdit->selBegin(), CharPos({1,11}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,11}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                       StatusChange::CaretX | StatusChange::ModifyChanged
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({11}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QCOMPARE(mEdit->codeBlockCount(),4);

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({3,11}));
    QCOMPARE(mEdit->selBegin(), CharPos({3,11}));
    QCOMPARE(mEdit->selEnd(), CharPos({3,11}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::Modified
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({11}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QCOMPARE(mEdit->codeBlockCount(),4);

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({1,11}));
    QCOMPARE(mEdit->selBegin(), CharPos({1,11}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,11}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                       StatusChange::CaretX | StatusChange::Modified
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({11}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QCOMPARE(mEdit->codeBlockCount(),4);

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({3,11}));
    QCOMPARE(mEdit->selBegin(), CharPos({3,11}));
    QCOMPARE(mEdit->selEnd(), CharPos({3,11}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                       StatusChange::CaretX | StatusChange::Modified
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({11}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QCOMPARE(mEdit->codeBlockCount(),4);

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({1,11}));
    QCOMPARE(mEdit->selBegin(), CharPos({1,11}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,11}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                       StatusChange::CaretX | StatusChange::ModifyChanged
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({11}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QCOMPARE(mEdit->codeBlockCount(),4);

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_toggle_comment_select_line_end_to_line_begin()
{
    QStringList text1{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        "int t() {",
        "// ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    mEdit->loadContent(text1);
    mEdit->setCaretAndSelection(CharPos{0,2},CharPos{9,0},CharPos{0,2});
    clearSignalDatas();
    mEdit->toggleComment();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({9,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->toggleComment();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({9,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified,
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({9,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified,
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({9,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged,
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({9,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::ModifyChanged
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({9,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified,
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    QVERIFY(!mEdit->canRedo());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({9,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified,
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({9,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged,
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_toggle_comment_select_line_begin_to_line_end()
{
    QStringList text1{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        "int t() {",
        "// ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    mEdit->loadContent(text1);
    mEdit->setCaretAndSelection(CharPos{5,1},CharPos{0,1},CharPos{5,1});
    clearSignalDatas();
    mEdit->toggleComment();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({7,1}));
    QCOMPARE(mEdit->selBegin(), CharPos({2,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({7,1}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::Selection | StatusChange::CaretX
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->toggleComment();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({5,1}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({5,1}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::Selection | StatusChange::CaretX
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({7,1}));
    QCOMPARE(mEdit->selBegin(), CharPos({2,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({7,1}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::Selection | StatusChange::CaretX
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({5,1}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({5,1}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QList<int>({
                             StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::Selection
                         });
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({7,1}));
    QCOMPARE(mEdit->selBegin(), CharPos({2,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({7,1}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                     StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretX | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({5,1}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({5,1}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QList<int>({
                             StatusChange::Modified |StatusChange::CaretX | StatusChange::Selection
                         });
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(!mEdit->canRedo());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({7,1}));
    QCOMPARE(mEdit->selBegin(), CharPos({2,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({7,1}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::Selection | StatusChange::CaretX
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({5,1}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({5,1}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QList<int>({
                             StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::Selection
                         });
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_toggle_comment_select_line_begin_to_line_begin()
{
    QStringList text1{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        "int t() {",
        "// ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    mEdit->loadContent(text1);
    mEdit->setCaretAndSelection(CharPos{0,2},CharPos{0,1},CharPos{0,2});
    clearSignalDatas();
    mEdit->toggleComment();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({2,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->toggleComment();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({2,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QList<int>({
                             StatusChange::ModifyChanged | StatusChange::Selection
                         });
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({2,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                     StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QList<int>({
                             StatusChange::Modified |StatusChange::Selection
                         });
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(!mEdit->canRedo());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({2,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QList<int>({
                             StatusChange::ModifyChanged | StatusChange::Selection
                         });
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_toggle_comment_select_line_end_to_line_end()
{
    QStringList text1{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        "int t() {",
        "// ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    mEdit->loadContent(text1);
    mEdit->setCaretAndSelection(CharPos{5,1},CharPos{9,0},CharPos{5,1});
    clearSignalDatas();
    mEdit->toggleComment();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({7,1}));
    QCOMPARE(mEdit->selBegin(), CharPos({9,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({7,1}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::Selection | StatusChange::CaretX
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->toggleComment();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({5,1}));
    QCOMPARE(mEdit->selBegin(), CharPos({9,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({5,1}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::Selection | StatusChange::CaretX
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({7,1}));
    QCOMPARE(mEdit->selBegin(), CharPos({9,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({7,1}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::Selection | StatusChange::CaretX
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({5,1}));
    QCOMPARE(mEdit->selBegin(), CharPos({9,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({5,1}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                             StatusChange::ModifyChanged |StatusChange::CaretX | StatusChange::Selection
                         }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({7,1}));
    QCOMPARE(mEdit->selBegin(), CharPos({9,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({7,1}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                     StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretX | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({5,1}));
    QCOMPARE(mEdit->selBegin(), CharPos({9,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({5,1}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QList<int>({
                             StatusChange::Modified | StatusChange::CaretX | StatusChange::Selection
                         });
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(!mEdit->canRedo());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({7,1}));
    QCOMPARE(mEdit->selBegin(), CharPos({9,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({7,1}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::Selection | StatusChange::CaretX
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({5,1}));
    QCOMPARE(mEdit->selBegin(), CharPos({9,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({5,1}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                             StatusChange::ModifyChanged |StatusChange::CaretX | StatusChange::Selection
                         }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({1}));
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_toggle_comment_select_multiple_lines()
{
    QStringList text1{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        "int t() {",
        "// ttt;",
        "//}",
        "//int main() {",
        "//\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text3{
        "int t() {",
        "// ttt;",
        "//}",
        "//int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };

    mEdit->loadContent(text1);
    mEdit->setCaretAndSelection(CharPos{2,4},CharPos{1,1},CharPos{2,4});
    clearSignalDatas();
    mEdit->toggleComment();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({4,4}));
    QCOMPARE(mEdit->selBegin(), CharPos({3,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({4,4}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretX | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1,2,3,4}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1,1}));

    QCOMPARE(mEdit->codeBlockCount(),3);
    QVERIFY(mEdit->hasCodeBlock(0,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    mEdit->setCaretAndSelection(CharPos{6,4},CharPos{1,4},CharPos{7,4});
    clearSignalDatas();
    mEdit->toggleComment();
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(), CharPos({4,4}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,4}));
    QCOMPARE(mEdit->selEnd(), CharPos({5,4}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::CaretX | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({4}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    QCOMPARE(mEdit->codeBlockCount(),3);
    QVERIFY(mEdit->hasCodeBlock(0,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    mEdit->setCaretAndSelection(CharPos{0,2},CharPos{3,1},CharPos{1,3});
    clearSignalDatas();
    mEdit->toggleComment();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({1,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,3}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1,2,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,1,1}));

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({3,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,3}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({3,2,1}));
    QCOMPARE(mReparseCounts, QList<int>({5,6,1}));

    QCOMPARE(mEdit->codeBlockCount(),3);
    QVERIFY(mEdit->hasCodeBlock(0,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({6,4}));
    QCOMPARE(mEdit->selBegin(), CharPos({1,4}));
    QCOMPARE(mEdit->selEnd(), CharPos({7,4}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::Selection | StatusChange::CaretX | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({4}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    QCOMPARE(mEdit->codeBlockCount(),3);
    QVERIFY(mEdit->hasCodeBlock(0,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({2,4}));
    QCOMPARE(mEdit->selBegin(), CharPos({1,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({2,4}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Selection | StatusChange::CaretX
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({4,3,2,1}));
    QCOMPARE(mReparseCounts, QList<int>({1,9,10,1}));

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({4,4}));
    QCOMPARE(mEdit->selBegin(), CharPos({3,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({4,4}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretX | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1,2,3,4}));
    QCOMPARE(mReparseCounts, QList<int>({1,10,9,1}));

    QCOMPARE(mEdit->codeBlockCount(),3);
    QVERIFY(mEdit->hasCodeBlock(0,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(), CharPos({4,4}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,4}));
    QCOMPARE(mEdit->selEnd(), CharPos({5,4}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({4}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    QCOMPARE(mEdit->codeBlockCount(),3);
    QVERIFY(mEdit->hasCodeBlock(0,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({1,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,3}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::Selection | StatusChange::CaretX | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1,2,3}));
    QCOMPARE(mReparseCounts, QList<int>({1,6,5}));

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    QVERIFY(!mEdit->canRedo());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text3);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({3,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,3}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({3,2,1}));
    QCOMPARE(mReparseCounts, QList<int>({5,6,1}));

    QCOMPARE(mEdit->codeBlockCount(),3);
    QVERIFY(mEdit->hasCodeBlock(0,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({6,4}));
    QCOMPARE(mEdit->selBegin(), CharPos({1,4}));
    QCOMPARE(mEdit->selEnd(), CharPos({7,4}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::Modified | StatusChange::Selection | StatusChange::CaretX | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({4}));
    QCOMPARE(mReparseCounts, QList<int>({1}));

    QCOMPARE(mEdit->codeBlockCount(),3);
    QVERIFY(mEdit->hasCodeBlock(0,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({2,4}));
    QCOMPARE(mEdit->selBegin(), CharPos({1,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({2,4}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Selection | StatusChange::CaretX
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({4,3,2,1}));
    QCOMPARE(mReparseCounts, QList<int>({1,9,10,1}));

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_move_up_selection_in_empty_file()
{
    clearContent();
    mEdit->processCommand(EditCommand::MoveSelUp);
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_move_up_current_line_at_file_begin()
{
    QStringList text1{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    mEdit->loadContent(text1);
    clearSignalDatas();
    mEdit->processCommand(EditCommand::MoveSelUp);
    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_move_up_current_line_at_file_end()
{
    QStringList text1{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}",
    };
    QStringList text2{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "}",
        "\treturn 0;",
    };
    mEdit->loadContent(text1);
    mEdit->setCaretPos(mEdit->fileEnd());
    clearSignalDatas();
    mEdit->processCommand(EditCommand::MoveSelUp);
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({1,10}));
    QCOMPARE(mEdit->selBegin(), CharPos({1,10}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,10}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{10});
    QCOMPARE(mLineMovedTos, QList<int>{11});
    QList<int>({
                             StatusChange::ModifyChanged |StatusChange::Modified | StatusChange::CaretY
                         });
    QCOMPARE(mReparseStarts, QList<int>({10}));
    QCOMPARE(mReparseCounts, QList<int>({2}));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({1,11}));
    QCOMPARE(mEdit->selBegin(), CharPos({1,11}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,11}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{11});
    QCOMPARE(mLineMovedTos, QList<int>{10});
    QList<int>({
                             StatusChange::ModifyChanged | StatusChange::CaretY
                         });
    QCOMPARE(mReparseStarts, QList<int>({10}));
    QCOMPARE(mReparseCounts, QList<int>({2}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({1,10}));
    QCOMPARE(mEdit->selBegin(), CharPos({1,10}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,10}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{10});
    QCOMPARE(mLineMovedTos, QList<int>{11});
    QList<int>({
                             StatusChange::ModifyChanged | StatusChange::Modified
                         });
    QCOMPARE(mReparseStarts, QList<int>({10}));
    QCOMPARE(mReparseCounts, QList<int>({2}));
    QVERIFY(!mEdit->canRedo());

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({1,11}));
    QCOMPARE(mEdit->selBegin(), CharPos({1,11}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,11}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{11});
    QCOMPARE(mLineMovedTos, QList<int>{10});
    QList<int>({
                             StatusChange::ModifyChanged | StatusChange::CaretY
                         });
    QCOMPARE(mReparseStarts, QList<int>({10}));
    QCOMPARE(mReparseCounts, QList<int>({2}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_move_up_select_line_end_to_line_begin()
{
    QStringList text1{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        " ttt;",
        "}",
        "int t() {",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    mEdit->loadContent(text1);

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    mEdit->setCaretAndSelection(CharPos{0,3},CharPos{9,0},CharPos{0,3});
    clearSignalDatas();
    mEdit->moveSelUp();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{0});
    QCOMPARE(mLineMovedTos, QList<int>{2});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretY | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({12}));

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,3}));
    QCOMPARE(mEdit->selBegin(), CharPos({9,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,3}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{2});
    QCOMPARE(mLineMovedTos, QList<int>{0});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::CaretY | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({12}));

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{0});
    QCOMPARE(mLineMovedTos, QList<int>{2});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretY | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({12}));

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,3}));
    QCOMPARE(mEdit->selBegin(), CharPos({9,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,3}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{2});
    QCOMPARE(mLineMovedTos, QList<int>{0});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::CaretY | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({12}));

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));
}

void TestQSyneditCpp::test_move_up_select_line_begin_to_line_end()
{
    QStringList text1{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        " ttt;",
        "}",
        "int t() {",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    mEdit->loadContent(text1);
    mEdit->setCaretAndSelection(CharPos{1,2},CharPos{0,1},CharPos{1,2});
    clearSignalDatas();
    mEdit->moveSelUp();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({1,1}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,1}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{0});
    QCOMPARE(mLineMovedTos, QList<int>{2});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretY | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({12}));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({1,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{2});
    QCOMPARE(mLineMovedTos, QList<int>{0});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::CaretY | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({12}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({1,1}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,1}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{0});
    QCOMPARE(mLineMovedTos, QList<int>{2});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretY | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({12}));

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({1,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{2});
    QCOMPARE(mLineMovedTos, QList<int>{0});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::CaretY | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({12}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_move_up_select_line_begin_to_line_begin()
{
    QStringList text1{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        " ttt;",
        "}",
        "int t() {",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    mEdit->loadContent(text1);
    mEdit->setCaretAndSelection(CharPos{0,3},CharPos{0,1},CharPos{0,3});
    clearSignalDatas();
    mEdit->moveSelUp();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{0});
    QCOMPARE(mLineMovedTos, QList<int>{2});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretY | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({12}));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,3}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,3}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{2});
    QCOMPARE(mLineMovedTos, QList<int>{0});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::CaretY | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({12}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({0,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{0});
    QCOMPARE(mLineMovedTos, QList<int>{2});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretY | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({12}));

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,3}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,3}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{2});
    QCOMPARE(mLineMovedTos, QList<int>{0});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::CaretY | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({12}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_move_up_select_line_end_to_line_end()
{
    QStringList text1{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        " ttt;",
        "}",
        "int t() {",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    mEdit->loadContent(text1);
    mEdit->setCaretAndSelection(CharPos{1,2},CharPos{9,0},CharPos{1,2});
    clearSignalDatas();
    mEdit->moveSelUp();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({1,1}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,1}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{0});
    QCOMPARE(mLineMovedTos, QList<int>{2});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretY | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({12}));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({1,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({9,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{2});
    QCOMPARE(mLineMovedTos, QList<int>{0});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::CaretY | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({12}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({1,1}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,1}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{0});
    QCOMPARE(mLineMovedTos, QList<int>{2});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretY | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({12}));

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({1,2}));
    QCOMPARE(mEdit->selBegin(), CharPos({9,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,2}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{2});
    QCOMPARE(mLineMovedTos, QList<int>{0});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::CaretY | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({0}));
    QCOMPARE(mReparseCounts, QList<int>({12}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_move_up_after_collapsed_block()
{
    QStringList text1{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "\t();",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t();",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };


    mEdit->loadContent(text1);

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,9));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(10,12));
    mEdit->collapse(5,7);
    mEdit->collapse(10,12);
    QVERIFY(!mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(mEdit->isCollapsed(5,7));
    QVERIFY(mEdit->isCollapsed(10,12));

    mEdit->setCaretPos(CharPos{0,8});
    clearSignalDatas();
    mEdit->moveSelUp();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({0,7}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,7}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,7}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{7});
    QCOMPARE(mLineMovedTos, QList<int>{8});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({7}));
    QCOMPARE(mReparseCounts, QList<int>({2}));

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,9));
    QVERIFY(mEdit->hasCodeBlock(5,8));
    QVERIFY(mEdit->hasCodeBlock(10,12));
    QVERIFY(!mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(!mEdit->isCollapsed(5,8));
    QVERIFY(mEdit->isCollapsed(10,12));

    mEdit->collapse(5,8); // caret changed here
    QVERIFY(!mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(mEdit->isCollapsed(5,8));
    QVERIFY(mEdit->isCollapsed(10,12));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,8}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,8}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,8}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{8});
    QCOMPARE(mLineMovedTos, QList<int>{7});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::CaretY | StatusChange::CaretX
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({7}));
    QCOMPARE(mReparseCounts, QList<int>({2}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,9));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(10,12));
    QVERIFY(!mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(!mEdit->isCollapsed(5,7));
    QVERIFY(mEdit->isCollapsed(10,12));

    mEdit->collapse(5,7);
    QVERIFY(!mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(mEdit->isCollapsed(5,7));
    QVERIFY(mEdit->isCollapsed(10,12));

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({0,7}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,7}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,7}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{7});
    QCOMPARE(mLineMovedTos, QList<int>{8});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({7}));
    QCOMPARE(mReparseCounts, QList<int>({2}));

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,9));
    QVERIFY(mEdit->hasCodeBlock(5,8));
    QVERIFY(mEdit->hasCodeBlock(10,12));
    QVERIFY(!mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(!mEdit->isCollapsed(5,8));
    QVERIFY(mEdit->isCollapsed(10,12));

    mEdit->collapse(5,8); // caret changed here
    QVERIFY(!mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(mEdit->isCollapsed(5,8));
    QVERIFY(mEdit->isCollapsed(10,12));

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,8}));
    QCOMPARE(mEdit->selBegin(), CharPos({0,8}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,8}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{8});
    QCOMPARE(mLineMovedTos, QList<int>{7});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::CaretY | StatusChange::CaretX
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({7}));
    QCOMPARE(mReparseCounts, QList<int>({2}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,9));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(10,12));
    QVERIFY(!mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(!mEdit->isCollapsed(5,7));
    QVERIFY(mEdit->isCollapsed(10,12));

    mEdit->collapse(5,7);
    QVERIFY(!mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(mEdit->isCollapsed(5,7));
    QVERIFY(mEdit->isCollapsed(10,12));
}

void TestQSyneditCpp::test_move_down_select_line_end_to_line_begin()
{
    QStringList text1{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        "int t() {",
        "int main() {",
        " ttt;",
        "}",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };

    mEdit->loadContent(text1);

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    mEdit->setCaretAndSelection(CharPos{0,3},CharPos{9,0},CharPos{0,3});
    clearSignalDatas();
    mEdit->moveSelDown();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({0,4}));
    QCOMPARE(mEdit->selBegin(), CharPos({12,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,4}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{3});
    QCOMPARE(mLineMovedTos, QList<int>{1});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretY | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({3}));

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,8));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,3}));
    QCOMPARE(mEdit->selBegin(), CharPos({9,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,3}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{1});
    QCOMPARE(mLineMovedTos, QList<int>{3});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::CaretY | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({3}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({0,4}));
    QCOMPARE(mEdit->selBegin(), CharPos({12,1}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,4}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{3});
    QCOMPARE(mLineMovedTos, QList<int>{1});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretY | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({3}));

    QVERIFY(!mEdit->canRedo());

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,8));
    QVERIFY(mEdit->hasCodeBlock(1,3));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,3}));
    QCOMPARE(mEdit->selBegin(), CharPos({9,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,3}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{1});
    QCOMPARE(mLineMovedTos, QList<int>{3});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::CaretY | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({1}));
    QCOMPARE(mReparseCounts, QList<int>({3}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));
}

void TestQSyneditCpp::test_move_down_select_line_end_to_line_begin2()
{
    QStringList text1{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        "int test() {",
        "\treturn 0;",
        " }"
    };
    QStringList text2{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "}",
        " }",
        "int test() {",
        "\treturn 0;",
    };

    mEdit->loadContent(text1);

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    mEdit->setCaretAndSelection(CharPos{0,11},CharPos{1,8},CharPos{0,11});
    clearSignalDatas();
    mEdit->moveSelDown();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({10,11}));
    QCOMPARE(mEdit->selBegin(), CharPos({2,9}));
    QCOMPARE(mEdit->selEnd(), CharPos({10,11}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{11});
    QCOMPARE(mLineMovedTos, QList<int>{9});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretX | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({9}));
    QCOMPARE(mReparseCounts, QList<int>({3}));

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,11}));
    QCOMPARE(mEdit->selBegin(), CharPos({1,8}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,11}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{9});
    QCOMPARE(mLineMovedTos, QList<int>{11});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({9}));
    QCOMPARE(mReparseCounts, QList<int>({3}));

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({10,11}));
    QCOMPARE(mEdit->selBegin(), CharPos({2,9}));
    QCOMPARE(mEdit->selEnd(), CharPos({10,11}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{11});
    QCOMPARE(mLineMovedTos, QList<int>{9});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretX | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({9}));
    QCOMPARE(mReparseCounts, QList<int>({3}));

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));

    //undo again
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({0,11}));
    QCOMPARE(mEdit->selBegin(), CharPos({1,8}));
    QCOMPARE(mEdit->selEnd(), CharPos({0,11}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{9});
    QCOMPARE(mLineMovedTos, QList<int>{11});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::CaretX | StatusChange::Selection
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({9}));
    QCOMPARE(mReparseCounts, QList<int>({3}));

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,8));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(9,11));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());
}

void TestQSyneditCpp::test_move_down_before_collapsed_block()
{
    QStringList text1{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tint x;",
        "\tif (x>0) {",
        "\t\tx++;",
        "\t}",
        "\t();",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };
    QStringList text2{
        "int t() {",
        " ttt;",
        "}",
        "int main() {",
        "\tif (x>0) {",
        "\tint x;",
        "\t\tx++;",
        "\t}",
        "\t();",
        "}",
        "int test() {",
        "\treturn 0;",
        "}"
    };


    mEdit->loadContent(text1);

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,9));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(10,12));
    mEdit->collapse(5,7);
    mEdit->collapse(10,12);
    QVERIFY(!mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(mEdit->isCollapsed(5,7));
    QVERIFY(mEdit->isCollapsed(10,12));

    mEdit->setCaretPos(CharPos{5,4});
    clearSignalDatas();
    mEdit->moveSelDown();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({5,5}));
    QCOMPARE(mEdit->selBegin(), CharPos({5,5}));
    QCOMPARE(mEdit->selEnd(), CharPos({5,5}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{5});
    QCOMPARE(mLineMovedTos, QList<int>{4});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({4}));
    QCOMPARE(mReparseCounts, QList<int>({2}));

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,9));
    QVERIFY(mEdit->hasCodeBlock(4,7));
    QVERIFY(mEdit->hasCodeBlock(10,12));
    QVERIFY(!mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(!mEdit->isCollapsed(4,7));
    QVERIFY(mEdit->isCollapsed(10,12));

    mEdit->collapse(4,7); // caret changed here
    QVERIFY(!mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(mEdit->isCollapsed(4,7));
    QVERIFY(mEdit->isCollapsed(10,12));

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({5,4}));
    QCOMPARE(mEdit->selBegin(), CharPos({5,4}));
    QCOMPARE(mEdit->selEnd(), CharPos({5,4}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{4});
    QCOMPARE(mLineMovedTos, QList<int>{5});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::CaretX
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({4}));
    QCOMPARE(mReparseCounts, QList<int>({2}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,9));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(10,12));
    QVERIFY(!mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(!mEdit->isCollapsed(5,7));
    QVERIFY(mEdit->isCollapsed(10,12));

    mEdit->collapse(5,7);
    QVERIFY(!mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(mEdit->isCollapsed(5,7));
    QVERIFY(mEdit->isCollapsed(10,12));

    //redo
    clearSignalDatas();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    QCOMPARE(mEdit->caretPos(), CharPos({5,5}));
    QCOMPARE(mEdit->selBegin(), CharPos({5,5}));
    QCOMPARE(mEdit->selEnd(), CharPos({5,5}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{5});
    QCOMPARE(mLineMovedTos, QList<int>{4});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::Modified | StatusChange::CaretY
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({4}));
    QCOMPARE(mReparseCounts, QList<int>({2}));

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,9));
    QVERIFY(mEdit->hasCodeBlock(4,7));
    QVERIFY(mEdit->hasCodeBlock(10,12));
    QVERIFY(!mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(!mEdit->isCollapsed(4,7));
    QVERIFY(mEdit->isCollapsed(10,12));

    mEdit->collapse(4,7); // caret changed here
    QVERIFY(!mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(mEdit->isCollapsed(4,7));
    QVERIFY(mEdit->isCollapsed(10,12));

    QVERIFY(!mEdit->canRedo());

    //undo
    clearSignalDatas();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    QCOMPARE(mEdit->caretPos(), CharPos({5,4}));
    QCOMPARE(mEdit->selBegin(), CharPos({5,4}));
    QCOMPARE(mEdit->selEnd(), CharPos({5,4}));
    QCOMPARE(mInsertStartLines, QList<int>({}));
    QCOMPARE(mInsertLineCounts, QList<int>({}));
    QCOMPARE(mDeleteStartLines, QList<int>({}));
    QCOMPARE(mDeleteLineCounts, QList<int>({}));
    QCOMPARE(mLineMovedFroms, QList<int>{4});
    QCOMPARE(mLineMovedTos, QList<int>{5});
    QCOMPARE(mStatusChanges,
             QList<int>({
                                      StatusChange::ModifyChanged | StatusChange::CaretX
                                  }));
    QCOMPARE(mReparseStarts, QList<int>({4}));
    QCOMPARE(mReparseCounts, QList<int>({2}));

    QVERIFY(!mEdit->canUndo());
    QVERIFY(!mEdit->modified());

    QCOMPARE(mEdit->codeBlockCount(),4);
    QVERIFY(mEdit->hasCodeBlock(0,2));
    QVERIFY(mEdit->hasCodeBlock(3,9));
    QVERIFY(mEdit->hasCodeBlock(5,7));
    QVERIFY(mEdit->hasCodeBlock(10,12));
    QVERIFY(!mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(!mEdit->isCollapsed(5,7));
    QVERIFY(mEdit->isCollapsed(10,12));

    mEdit->collapse(5,7);
    QVERIFY(!mEdit->isCollapsed(0,2));
    QVERIFY(!mEdit->isCollapsed(3,9));
    QVERIFY(mEdit->isCollapsed(5,7));
    QVERIFY(mEdit->isCollapsed(10,12));
}

void TestQSyneditCpp::test_copy_paste_rawstring()
{
    QStringList text({
        "int main() {",
        "const char* s = R\"(",
        "aa",
        "\t\tab",
        "  aa",
        ")\";",
        "int x=0;",
        "}"
    });
    QStringList text1({
        "int main() {",
        "\tconst char* s = R\"(",
        "aa",
        "\t\tab",
        "  aa",
        ")\";",
        "\tint x=0;",
        "}"
    });
    QSynEdit edit;
    edit.loadContent(text);
    QCOMPARE(edit.content(), text);
    edit.selectAll();
    edit.copyToClipboard();

    clearContent();
    mEdit->pasteFromClipboard();
    QCOMPARE(mEdit->content(), text1);

    mEdit->undo();
    QVERIFY(mEdit->empty());

    mEdit->redo();
    QCOMPARE(mEdit->content(), text1);

    mEdit->undo();
    QCOMPARE(mEdit->content(), QStringList(""));
}

void TestQSyneditCpp::test_paste_multiline_auto_indent()
{
    QStringList initial{"void f() {", "    ", "}"};
    QStringList expected{
        "void f() {",
        "\tif (x) {",
        "\t\tint y = 1;",
        "\t}",
        "\tint z = 2;",
        "}"
    };
    mEdit->loadContent(initial);
    mEdit->setCaretPos(CharPos{4, 1});
    QGuiApplication::clipboard()->setText(QStringList{
        "if (x) {", "int y = 1;", "}", "int z = 2;"
    }.join('\n'));
    mEdit->pasteFromClipboard();
    QCOMPARE(mEdit->content(), expected);
    QCOMPARE(mEdit->document()->braceLevel(0), 1);
    QCOMPARE(mEdit->document()->braceLevel(1), 2);
    QCOMPARE(mEdit->document()->braceLevel(2), 2);
    QCOMPARE(mEdit->document()->braceLevel(3), 1);
    QCOMPARE(mEdit->document()->braceLevel(4), 1);
    QCOMPARE(mEdit->document()->braceLevel(5), 0);

    mEdit->undo();
    QCOMPARE(mEdit->content(), initial);
    mEdit->redo();
    QCOMPARE(mEdit->content(), expected);
    QCOMPARE(mEdit->document()->braceLevel(1), 2);
    QCOMPARE(mEdit->document()->braceLevel(3), 1);
    QCOMPARE(mEdit->document()->braceLevel(5), 0);
}

void TestQSyneditCpp::test_indent_calc_cache_multiline()
{
    PFormatter fmt = mEdit->formatter();
    QVERIFY(fmt != nullptr);

    mEdit->loadContent(QStringList{"#define TOP 1", "", "void f() {", "    int a = 0;"});
    mEdit->document()->reparseAll();

    const QStringList appended{
        "", "#define M1 1", "#define M2 2", "   ", "int b = 2;",
        "#define M3 3", "if (b) {", "#define M4 4", "", "int c = 3;", "}"
    };
    IndentCalcCache cache;
    for (const QString &s : appended) {
        int line = mEdit->lineCount();
        int expected = fmt->calcIndentSpaces(line, s, true, mEdit.get());
        int actual = fmt->calcIndentSpaces(line, s, true, mEdit.get(), &cache);
        QCOMPARE(actual, expected);
        mEdit->document()->insertLine(line, s, true);
    }

    const int count = mEdit->lineCount();
    const int probes[] = {count, count - 1, 1, 1, 3, 0, count - 2, 2, count, count - 5, 4};
    for (int line : probes) {
        QString text = mEdit->lineText(std::max(0, std::min(line, count - 1)));
        QCOMPARE(fmt->calcIndentSpaces(line, text, true, mEdit.get(), &cache),
                 fmt->calcIndentSpaces(line, text, true, mEdit.get()));
    }

    mEdit->loadContent(QStringList{"void f() {", "    ", "}"});
    mEdit->setCaretPos(CharPos{4, 1});
    QStringList block;
    QStringList expected;
    expected << "void f() {";
    for (int i = 0; i < 200; ++i) {
        block << QStringLiteral("#define M_%1 %1").arg(i);
        expected << QStringLiteral("#define M_%1 %1").arg(i);
    }
    block << "int after = 1;" << "if (after) {" << "int inner = 2;" << "}";
    expected << "\tint after = 1;" << "\tif (after) {" << "\t\tint inner = 2;" << "\t}" << "}";
    QGuiApplication::clipboard()->setText(block.join('\n'));
    mEdit->pasteFromClipboard();
    QCOMPARE(mEdit->content(), expected);

    mEdit->loadContent(QStringList{"", ""});
    mEdit->setCaretPos(CharPos{0, 0});
    QStringList topBlock{"#define A 1", "#define B 2", "", "#define C 3", "int top = 0;"};
    QGuiApplication::clipboard()->setText(topBlock.join('\n'));
    mEdit->pasteFromClipboard();
    QStringList topExpected{"#define A 1", "#define B 2", "", "#define C 3", "int top = 0;", ""};
    QCOMPARE(mEdit->content(), topExpected);
}

void TestQSyneditCpp::test_copy_paste_ending_with_backslash()
{
    QStringList text({
        "int main() {",
        "const char* s = \"\\",
        "aa\\",
        "\t\tab\\",
        "  aa\\",
        "\";",
        "int x=0;",
        "}"
    });
    QStringList text1({
        "int main() {",
        "\tconst char* s = \"\\",
        "aa\\",
        "\t\tab\\",
        "  aa\\",
        "\";",
        "\tint x=0;",
        "}"
    });
    QSynEdit edit;
    edit.loadContent(text);
    QCOMPARE(edit.content(), text);
    edit.selectAll();
    edit.copyToClipboard();

    clearContent();
    mEdit->pasteFromClipboard();
    QCOMPARE(mEdit->content(), text1);

    mEdit->undo();
    QVERIFY(mEdit->empty());

    mEdit->redo();
    QCOMPARE(mEdit->content(), text1);

    mEdit->undo();
    QCOMPARE(mEdit->content(), QStringList(""));
}

void TestQSyneditCpp::test_cut_selection()
{
    QStringList text({
        "int main() {",
        "    return 0;",
        "}"
    });
    QStringList textCut({
        "int main() {",
        "     0;",
        "}"
    });
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretAndSelection(CharPos{10,1}, CharPos{4,1}, CharPos{10,1});
    mEdit->cutToClipboard();
    QCOMPARE(mEdit->content(), textCut);
    QCOMPARE(QApplication::clipboard()->text(), QString("return"));
    QCOMPARE(mEdit->caretPos(), CharPos({4,1}));

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textCut);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textCut);

    mEdit->setModified(false);
    mEdit->setReadOnly(true);
    mEdit->setCaretAndSelection(CharPos{10,1}, CharPos{4,1}, CharPos{10,1});
    mEdit->cutToClipboard();
    QCOMPARE(mEdit->content(), textCut);
    QVERIFY(!mEdit->modified());
    mEdit->setReadOnly(false);
}

void TestQSyneditCpp::test_cut_current_line_without_selection()
{
    QStringList text({
        "int main() {",
        "    return 0;",
        "}"
    });
    QStringList textCut({
        "int main() {",
        "}"
    });
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretPos(CharPos{2,1});
    clearSignalDatas();
    mEdit->cutToClipboard();
    QCOMPARE(mEdit->content(), textCut);
    QVERIFY(QApplication::clipboard()->text().contains("    return 0;"));
    QCOMPARE(mDeleteStartLines, QList<int>({1}));
    QCOMPARE(mDeleteLineCounts, QList<int>({1}));

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textCut);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textCut);

    mEdit->setModified(false);
    mEdit->setReadOnly(true);
    mEdit->setCaretPos(CharPos{2,1});
    mEdit->cutToClipboard();
    QCOMPARE(mEdit->content(), textCut);
    QVERIFY(!mEdit->modified());
    mEdit->setReadOnly(false);
}

void TestQSyneditCpp::test_paste_replaces_selection()
{
    QStringList text({
        "int main() {",
        "    return 0;",
        "}"
    });
    QStringList textPasted({
        "int main() {",
        "    1 0;",
        "}"
    });
    clearContent();
    mEdit->loadContent(text);
    mEdit->setOptions(mEdit->getOptions() & ~EditorOptions(EditorOption::AutoIndent));
    QApplication::clipboard()->setText("1");
    mEdit->setCaretAndSelection(CharPos{10,1}, CharPos{4,1}, CharPos{10,1});
    mEdit->pasteFromClipboard();
    QCOMPARE(mEdit->content(), textPasted);
    QCOMPARE(mEdit->caretPos(), CharPos({5,1}));

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textPasted);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textPasted);

    mEdit->setModified(false);
    mEdit->setReadOnly(true);
    mEdit->setCaretAndSelection(CharPos{10,1}, CharPos{4,1}, CharPos{10,1});
    mEdit->pasteFromClipboard();
    QCOMPARE(mEdit->content(), textPasted);
    QVERIFY(!mEdit->modified());
    mEdit->setReadOnly(false);
}

void TestQSyneditCpp::test_grouped_editing_undo_redo()
{
    QStringList text({
        "int main() {",
        "}"
    });
    QStringList textEdited({
        "int main() {x",
        "y}"
    });
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretPos(CharPos{12,0});
    mEdit->beginEditing();
    QTest::keyPress(mEdit.get(),'x');
    mEdit->setCaretPos(CharPos{0,1});
    QTest::keyPress(mEdit.get(),'y');
    mEdit->endEditing();
    QCOMPARE(mEdit->content(), textEdited);

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    QCOMPARE(mEdit->caretPos(), CharPos({12,0}));
    mEdit->redo();
    QCOMPARE(mEdit->content(), textEdited);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textEdited);

    mEdit->setModified(false);
    mEdit->setReadOnly(true);
    mEdit->beginEditing();
    QTest::keyPress(mEdit.get(),'q');
    mEdit->endEditing();
    QCOMPARE(mEdit->content(), textEdited);
    QVERIFY(!mEdit->modified());
    mEdit->setReadOnly(false);
}

void TestQSyneditCpp::test_nested_grouped_editing()
{
    QStringList text({
        "int main() {"
    });
    QStringList textEdited({
        "int main() {xyz"
    });
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretPos(CharPos{12,0});
    QVERIFY(!mEdit->editing());
    mEdit->beginEditing();
    QTest::keyPress(mEdit.get(),'x');
    mEdit->beginEditing();
    QVERIFY(mEdit->editing());
    QTest::keyPress(mEdit.get(),'y');
    mEdit->endEditing();
    QVERIFY(mEdit->editing());
    QTest::keyPress(mEdit.get(),'z');
    mEdit->endEditing();
    QVERIFY(!mEdit->editing());
    QCOMPARE(mEdit->content(), textEdited);

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textEdited);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textEdited);
}

void TestQSyneditCpp::test_grouped_editing_keeps_selection_mode()
{
    QStringList text({
        "abcde",
        "fghij",
        "klmno"
    });
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretAndSelection(CharPos{3,2}, CharPos{1,0}, CharPos{3,2});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    mEdit->beginEditing();
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Column);
    mEdit->endEditing();
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Column);
}

void TestQSyneditCpp::test_column_select_content()
{
    QStringList text({
        "abcde",
        "fghij",
        "klmno"
    });
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretAndSelection(CharPos{3,2}, CharPos{1,0}, CharPos{3,2});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    QVERIFY(mEdit->hasSelContent());
    QCOMPARE(mEdit->selContent(), QStringList({"bc","gh","lm"}));
    // in normal mode, selection content == selection state
    mEdit->setActiveSelectionMode(SelectionMode::Normal);
    QVERIFY(mEdit->hasSelContent());
    // a zero-width column selection exists, but has no content
    mEdit->setCaretAndSelection(CharPos{1,2}, CharPos{1,0}, CharPos{1,2});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    QVERIFY(mEdit->selAvail());
    QVERIFY(!mEdit->hasSelContent());
    QCOMPARE(mEdit->selText(), QString());
    QCOMPARE(mEdit->selContent(), QStringList());
}

void TestQSyneditCpp::test_column_input_char()
{
    // typing with a column band replaces the band's content on every line
    QStringList text({
        "abcde",
        "fghij",
        "klmno"
    });
    QStringList textInput({
        "axde",
        "fxij",
        "kxno"
    });
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretAndSelection(CharPos{3,2}, CharPos{1,0}, CharPos{3,2});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    QTest::keyPress(mEdit.get(),'x');
    QCOMPARE(mEdit->content(), textInput);
    // same string on every line, so the column cursor stays aligned:
    // keep column mode with the cursor after the inserted text
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Column);
    QCOMPARE(mEdit->selBegin(), CharPos({2,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({2,2}));

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Column);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textInput);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textInput);

    mEdit->setModified(false);
    mEdit->setReadOnly(true);
    QTest::keyPress(mEdit.get(),'y');
    QCOMPARE(mEdit->content(), textInput);
    QVERIFY(!mEdit->modified());
    mEdit->setReadOnly(false);
}

void TestQSyneditCpp::test_column_input_at_column_cursor()
{
    // typing at a zero-width column selection (column cursor) inserts
    // the string at the cursor column on every line
    QStringList text({
        "abcde",
        "fghij",
        "klmno"
    });
    QStringList textInput({
        "axbcde",
        "fxghij",
        "kxlmno"
    });
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretAndSelection(CharPos{1,2}, CharPos{1,0}, CharPos{1,2});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    QTest::keyPress(mEdit.get(),'x');
    QCOMPARE(mEdit->content(), textInput);
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Column);
    QCOMPARE(mEdit->selBegin(), CharPos({2,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({2,2}));

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textInput);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textInput);
}

void TestQSyneditCpp::test_column_backspace()
{
    QStringList text({
        "abcde",
        "fghij",
        "klmno"
    });
    QStringList textDeleted({
        "ade",
        "fij",
        "kno"
    });
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretAndSelection(CharPos{3,2}, CharPos{1,0}, CharPos{3,2});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    QTest::keyPress(mEdit.get(),Qt::Key_Backspace);
    QCOMPARE(mEdit->content(), textDeleted);
    // column deletion leaves a zero-width column selection (column cursor)
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Column);

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textDeleted);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textDeleted);

    mEdit->setModified(false);
    mEdit->setReadOnly(true);
    QTest::keyPress(mEdit.get(),Qt::Key_Backspace);
    QCOMPARE(mEdit->content(), textDeleted);
    QVERIFY(!mEdit->modified());
    mEdit->setReadOnly(false);
}

void TestQSyneditCpp::test_column_cut()
{
    QStringList text({
        "abcde",
        "fghij",
        "klmno"
    });
    QStringList textCut({
        "ade",
        "fij",
        "kno"
    });
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretAndSelection(CharPos{3,2}, CharPos{1,0}, CharPos{3,2});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    mEdit->cutToClipboard();
    QCOMPARE(mEdit->content(), textCut);
    // column deletion leaves a zero-width column selection (column cursor)
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Column);
    QString clipboardText = QApplication::clipboard()->text();
    clipboardText.replace("\r\n","\n");
    QCOMPARE(clipboardText, QString("bc\ngh\nlm"));

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textCut);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textCut);

    mEdit->setModified(false);
    mEdit->setReadOnly(true);
    mEdit->cutToClipboard();
    QCOMPARE(mEdit->content(), textCut);
    QVERIFY(!mEdit->modified());
    mEdit->setReadOnly(false);
}

void TestQSyneditCpp::test_column_mode_alt_selection()
{
    QStringList text({
        "abcde",
        "fghij",
        "klmno"
    });
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretPos(CharPos{1,0});
    QTest::keyPress(mEdit.get(),Qt::Key_Down,Qt::AltModifier|Qt::ShiftModifier);
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Column);
    QCOMPARE(mEdit->selBegin(), CharPos({1,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,1}));
    QTest::keyPress(mEdit.get(),Qt::Key_Down,Qt::AltModifier|Qt::ShiftModifier);
    QCOMPARE(mEdit->selBegin(), CharPos({1,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({1,2}));
    QTest::keyPress(mEdit.get(),Qt::Key_Right,Qt::AltModifier|Qt::ShiftModifier);
    QVERIFY(mEdit->hasSelContent());
    QCOMPARE(mEdit->selEnd(), CharPos({2,2}));
    QCOMPARE(mEdit->selContent(), QStringList({"b","g","l"}));

    QTest::keyPress(mEdit.get(),Qt::Key_Right,Qt::ShiftModifier);
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Normal);
}

void TestQSyneditCpp::test_column_delete_char()
{
    QStringList text({
        "abcde",
        "fghij",
        "klmno"
    });
    QStringList textDeleted({
        "ade",
        "fij",
        "kno"
    });
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretAndSelection(CharPos{3,2}, CharPos{1,0}, CharPos{3,2});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QCOMPARE(mEdit->content(), textDeleted);
    // column deletion leaves a zero-width column selection (column cursor)
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Column);

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    // undo restores the pre-edit state: column mode with the selection
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Column);
    QCOMPARE(mEdit->selBegin(), CharPos({1,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({3,2}));
    mEdit->redo();
    QCOMPARE(mEdit->content(), textDeleted);
    // redo restores the post-edit state: column mode with a zero-width
    // column selection (column cursor)
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Column);

    mEdit->setModified(false);
    mEdit->setReadOnly(true);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QCOMPARE(mEdit->content(), textDeleted);
    QVERIFY(!mEdit->modified());
    mEdit->setReadOnly(false);
}

void TestQSyneditCpp::test_column_overwrite_input()
{
    QStringList text({
        "abcde",
        "fghij",
        "klmno"
    });
    QStringList textInput({
        "axde",
        "fxij",
        "kxno"
    });
    clearContent();
    mEdit->loadContent(text);
    mEdit->setInsertMode(false);
    mEdit->setCaretAndSelection(CharPos{3,2}, CharPos{1,0}, CharPos{3,2});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    QTest::keyPress(mEdit.get(),'x');
    // overwrite mode with a band: the typed text replaces the band,
    // just like in insert mode
    QCOMPARE(mEdit->content(), textInput);
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Column);
    QCOMPARE(mEdit->selBegin(), CharPos({2,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({2,2}));

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textInput);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textInput);
}

void TestQSyneditCpp::test_column_overwrite_at_column_cursor()
{
    // overwrite mode at a zero-width column selection: overwrite the
    // glyph under the cursor on every line
    QStringList text({
        "abcde",
        "fghij",
        "klmno"
    });
    QStringList textInput({
        "axcde",
        "fxhij",
        "kxmno"
    });
    clearContent();
    mEdit->loadContent(text);
    mEdit->setInsertMode(false);
    mEdit->setCaretAndSelection(CharPos{1,2}, CharPos{1,0}, CharPos{1,2});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    QTest::keyPress(mEdit.get(),'x');
    QCOMPARE(mEdit->content(), textInput);
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Column);
    QCOMPARE(mEdit->selBegin(), CharPos({2,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({2,2}));

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textInput);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textInput);
}

void TestQSyneditCpp::test_column_overwrite_at_eol()
{
    // overwriting with the cursor at a short line's end falls back to
    // appending on that line
    QStringList text({
        "abcde",
        "fg",
        "klmno"
    });
    QStringList textInput({
        "abxde",
        "fgx",
        "klxno"
    });
    clearContent();
    mEdit->loadContent(text);
    mEdit->setInsertMode(false);
    mEdit->setCaretAndSelection(CharPos{2,2}, CharPos{2,0}, CharPos{2,2});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    QTest::keyPress(mEdit.get(),'x');
    QCOMPARE(mEdit->content(), textInput);
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Column);
    QCOMPARE(mEdit->selBegin(), CharPos({3,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({3,2}));

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textInput);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textInput);
}

void TestQSyneditCpp::test_column_select_content_cjk()
{
    clearContent();
    mEdit->loadContent({"abcde","ab中文de","klmno"});
    mEdit->setOptions(mDefaultOptions | QSynedit::EditorOption::ForceMonospace);
    // select ch1..ch3 on the ASCII lines: the band is x = [1,3) cells
    mEdit->setCaretAndSelection(CharPos{3,2}, CharPos{1,0}, CharPos{3,2});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    QVERIFY(mEdit->hasSelContent());
    // line 1 layout: a[0,1) b[1,2) 中[2,4) 文[4,6) d[6,7) e[7,8)
    // x=1 -> 'b' (ch1); x=3 falls inside 中 -> snaps left to its start (ch2)
    QCOMPARE(mEdit->selContent(), QStringList({"bc","b","lm"}));
}

void TestQSyneditCpp::test_column_delete_cjk()
{
    QStringList text({"abcde","ab中文de","klmno"});
    QStringList textDeleted({"ade","a中文de","kno"});
    clearContent();
    mEdit->loadContent(text);
    mEdit->setOptions(mDefaultOptions | QSynedit::EditorOption::ForceMonospace);
    // band x=[1,3): on line 1 only 'b' is removed; 中[2,4) is spared by the left snap
    mEdit->setCaretAndSelection(CharPos{3,2}, CharPos{1,0}, CharPos{3,2});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QCOMPARE(mEdit->content(), textDeleted);
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Column);

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textDeleted);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textDeleted);

    // band x=[1,4): its right edge is exactly the start of 文, so 中 is fully covered
    QStringList textDeleted2({"ae","a文de","ko"});
    mEdit->undo();
    mEdit->setCaretAndSelection(CharPos{4,2}, CharPos{1,0}, CharPos{4,2});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QCOMPARE(mEdit->content(), textDeleted2);

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textDeleted2);

    mEdit->setModified(false);
    mEdit->setReadOnly(true);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QCOMPARE(mEdit->content(), textDeleted2);
    QVERIFY(!mEdit->modified());
    mEdit->setReadOnly(false);
}

void TestQSyneditCpp::test_column_delete_tab_snap()
{
    // default tabSize is 4
    QStringList text({"abcde","a\tbcde","klmno"});
    clearContent();
    mEdit->loadContent(text);
    mEdit->setOptions(mDefaultOptions | QSynedit::EditorOption::ForceMonospace);
    // line 1 layout: a[0,1) \t[1,4) b[4,5) c[5,6) d[6,7) e[7,8)
    // band x=[1,4): the right edge is exactly the start of 'b', only the tab is removed
    QStringList textDeleted({"ae","abcde","ko"});
    mEdit->setCaretAndSelection(CharPos{4,2}, CharPos{1,0}, CharPos{4,2});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QCOMPARE(mEdit->content(), textDeleted);
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Column);

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textDeleted);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textDeleted);

    // band x=[2,3) lies fully inside the tab: line 1 is left untouched
    QStringList textDeleted2({"abde","a\tbcde","klno"});
    mEdit->undo();
    mEdit->setCaretAndSelection(CharPos{3,2}, CharPos{2,0}, CharPos{3,2});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QCOMPARE(mEdit->content(), textDeleted2);

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textDeleted2);

    mEdit->setModified(false);
    mEdit->setReadOnly(true);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QCOMPARE(mEdit->content(), textDeleted2);
    QVERIFY(!mEdit->modified());
    mEdit->setReadOnly(false);
}

void TestQSyneditCpp::test_column_has_content_cjk_layout()
{
    // the content check only examines the begin/end lines' display x (design doc 8.1)
    clearContent();
    mEdit->loadContent({"abcde","中lmno"});
    mEdit->setOptions(mDefaultOptions | QSynedit::EditorOption::ForceMonospace);
    // same ch on both lines, but 中 is 2 cells wide:
    // begin x = 1 cell, end x = 2 cells -> the band has content
    mEdit->setCaretAndSelection(CharPos{1,1}, CharPos{1,0}, CharPos{1,1});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    QVERIFY(mEdit->hasSelContent());
    // line 0: x=[1,2) -> "b"; line 1: x=1 falls inside 中[0,2) -> snaps to ch0,
    // x=2 is the start of 'l' -> content is "中"
    QCOMPARE(mEdit->selContent(), QStringList({"b","中"}));
}

void TestQSyneditCpp::test_column_delete_prop_font()
{
    // cover the forceMonospace=false path with the bundled proportional
    // test font (deterministic but non-uniform glyph widths)
    QFont propFont(testProportionalFont());
    propFont.setPointSize(14);
    mEdit->setFont(propFont);
    auto restoreFont = finally([this](){
        QFont monoFont(defaultMonoFont());
        monoFont.setPointSize(14);
        mEdit->setFont(monoFont);
    });
    QStringList text({"abcde","fghij","klmno"});
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretAndSelection(CharPos{3,2}, CharPos{1,0}, CharPos{3,2});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    QTest::keyPress(mEdit.get(),Qt::Key_Delete);
    QStringList textDeleted = mEdit->content();
    // with non-uniform widths the snapped boundaries differ per line,
    // so don't assert exact contents; column deletion must remove one
    // contiguous span per line, preserving what is left of the band
    QVERIFY(textDeleted != text);
    for (int i=0;i<text.size();i++) {
        const QString &orig = text[i];
        const QString &cur = textDeleted[i];
        int removed = orig.length()-cur.length();
        QVERIFY(removed >= 0);
        int prefix = 0;
        while (prefix < cur.length() && cur[prefix]==orig[prefix])
            prefix++;
        QCOMPARE(orig.mid(prefix+removed), cur.mid(prefix));
    }
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Column);

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textDeleted);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textDeleted);
}

void TestQSyneditCpp::test_column_paste_single_line()
{
    // a single-line clipboard is broadcast to every line of the band
    QStringList text({"abcde","fghij","klmno"});
    QStringList textPasted({"aXde","fXij","kXno"});
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretAndSelection(CharPos{3,2}, CharPos{1,0}, CharPos{3,2});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    QApplication::clipboard()->setText("X");
    mEdit->pasteFromClipboard();
    QCOMPARE(mEdit->content(), textPasted);
    // pasted widths are equal: stay in column mode with the column
    // cursor after the pasted text
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Column);
    QCOMPARE(mEdit->selBegin(), CharPos({2,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({2,2}));

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textPasted);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textPasted);

    mEdit->setModified(false);
    mEdit->setReadOnly(true);
    mEdit->pasteFromClipboard();
    QCOMPARE(mEdit->content(), textPasted);
    QVERIFY(!mEdit->modified());
    mEdit->setReadOnly(false);
}

void TestQSyneditCpp::test_column_paste_multi_line()
{
    // each clipboard line goes to the corresponding selection line
    QStringList text({"abcde","fghij","klmno"});
    QStringList textPasted({"a11de","f22ij","k33no"});
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretAndSelection(CharPos{3,2}, CharPos{1,0}, CharPos{3,2});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    QApplication::clipboard()->setText("11\n22\n33");
    mEdit->pasteFromClipboard();
    QCOMPARE(mEdit->content(), textPasted);
    // equal pasted widths: stay in column mode, column cursor after
    // the pasted text
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Column);
    QCOMPARE(mEdit->selBegin(), CharPos({3,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({3,2}));

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textPasted);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textPasted);

    // fewer clipboard lines than selection lines: repeat the last one
    QStringList textPasted2({"a11de","f22ij","k22no"});
    mEdit->undo();
    QApplication::clipboard()->setText("11\n22");
    mEdit->pasteFromClipboard();
    QCOMPARE(mEdit->content(), textPasted2);
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Column);

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textPasted2);
}

void TestQSyneditCpp::test_column_paste_multi_line_unequal()
{
    // pasted lines with different display widths: no aligned column
    // cursor exists, so leave column mode with a normal caret after
    // the pasted text on the caret's line
    QStringList text({"abcde","fghij","klmno"});
    QStringList textPasted({"a1de","f22ij","k333no"});
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretAndSelection(CharPos{3,2}, CharPos{1,0}, CharPos{3,2});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    QApplication::clipboard()->setText("1\n22\n333");
    mEdit->pasteFromClipboard();
    QCOMPARE(mEdit->content(), textPasted);
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Normal);
    QCOMPARE(mEdit->caretPos(), CharPos({2,0}));
    QVERIFY(!mEdit->selAvail());

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textPasted);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textPasted);
}

void TestQSyneditCpp::test_column_paste_short_line()
{
    // lines shorter than the band are padded with spaces up to the column
    QStringList text({"abcde","fg","klmno"});
    QStringList textPasted({"abcX","fg X","klmX"});
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretAndSelection(CharPos{5,2}, CharPos{3,0}, CharPos{5,2});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    QApplication::clipboard()->setText("X");
    mEdit->pasteFromClipboard();
    QCOMPARE(mEdit->content(), textPasted);
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Column);
    QCOMPARE(mEdit->selBegin(), CharPos({4,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({4,2}));

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textPasted);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textPasted);
}

void TestQSyneditCpp::test_column_paste_at_column_cursor()
{
    // pasting at a zero-width column selection (column cursor) inserts
    // on every line without deleting anything
    QStringList text({"abcde","fghij","klmno"});
    QStringList textPasted({"aXbcde","fXghij","kXlmno"});
    clearContent();
    mEdit->loadContent(text);
    mEdit->setCaretAndSelection(CharPos{1,2}, CharPos{1,0}, CharPos{1,2});
    mEdit->setActiveSelectionMode(SelectionMode::Column);
    QApplication::clipboard()->setText("X");
    mEdit->pasteFromClipboard();
    QCOMPARE(mEdit->content(), textPasted);
    QCOMPARE(mEdit->activeSelectionMode(), SelectionMode::Column);
    QCOMPARE(mEdit->selBegin(), CharPos({2,0}));
    QCOMPARE(mEdit->selEnd(), CharPos({2,2}));

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textPasted);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textPasted);
}

void TestQSyneditCpp::test_overwrite_input_with_selection()
{
    QStringList text({
        "int main() {",
        "}"
    });
    QStringList textEdited({
        "int x() {",
        "}"
    });
    clearContent();
    mEdit->loadContent(text);
    mEdit->setInsertMode(false);
    mEdit->setCaretAndSelection(CharPos{8,0}, CharPos{4,0}, CharPos{8,0});
    QTest::keyPress(mEdit.get(),'x');
    QCOMPARE(mEdit->content(), textEdited);
    QCOMPARE(mEdit->caretPos(), CharPos({5,0}));

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textEdited);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textEdited);

    mEdit->setModified(false);
    mEdit->setReadOnly(true);
    mEdit->setCaretAndSelection(CharPos{8,0}, CharPos{4,0}, CharPos{8,0});
    QTest::keyPress(mEdit.get(),'y');
    QCOMPARE(mEdit->content(), textEdited);
    QVERIFY(!mEdit->modified());
    mEdit->setReadOnly(false);
}

void TestQSyneditCpp::test_no_auto_indent_break_line()
{
    QStringList text({
        "int main() {",
        "}"
    });
    QStringList textBroken({
        "int main() {",
        "",
        "}"
    });
    clearContent();
    mEdit->loadContent(text);
    mEdit->setOptions(mEdit->getOptions() & ~EditorOptions(EditorOption::AutoIndent));
    mEdit->setCaretPos(CharPos{12,0});
    QTest::keyPress(mEdit.get(),Qt::Key_Return);
    QCOMPARE(mEdit->content(), textBroken);
    QCOMPARE(mEdit->caretPos(), CharPos({0,1}));

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textBroken);
    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
    mEdit->redo();
    QCOMPARE(mEdit->content(), textBroken);

    mEdit->setModified(false);
    mEdit->setReadOnly(true);
    mEdit->setCaretPos(CharPos{12,0});
    QTest::keyPress(mEdit.get(),Qt::Key_Return);
    QCOMPARE(mEdit->content(), textBroken);
    QVERIFY(!mEdit->modified());
    mEdit->setReadOnly(false);
}

void TestQSyneditCpp::test_setseltext_and_indent()
{
    QStringList text({
        "int main() {",
        "\tif (x>0)",
        "\t\tx=10;",
        "}",
    });
    QStringList text1({
        "int main() {",
        "\tif (x>0)",
        "\t{}x=10;",
        "}",
    });
    mEdit->loadContent(text);
    mEdit->setCaretPos({2,2});
    mEdit->setSelText("{}");
    QCOMPARE(mEdit->content(), text1);

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);

    mEdit->redo();
    QCOMPARE(mEdit->content(), text1);

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
}

void TestQSyneditCpp::test_setseltext_and_indent2()
{
    QStringList text({
        "int main() {",
        "\tif (x>0)",
        "\t\tx=10;",
        "}",
    });
    QStringList text1({
        "int main() {",
        "\tif (x>0)",
        "\t{",
        "\t\ttest",
        "\t}x=10;",
        "}",
    });
    mEdit->loadContent(text);
    mEdit->setCaretPos({2,2});
    mEdit->setSelText("{\ntest\n}");
    QCOMPARE(mEdit->content(), text1);

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);

    mEdit->redo();
    QCOMPARE(mEdit->content(), text1);

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
}

void TestQSyneditCpp::test_setseltext_and_indent3_line_comment()
{
    QStringList text({
        "int main() {",
        "\tint xxx;",
        "\t",
        "\tint yyy;",
        "}",
    });
    QStringList text1({
        "int main() {",
        "\tint xxx;",
        "\t// test",
        "\tint yyy;",
        "}",
    });
    mEdit->loadContent(text);
    mEdit->setCaretPos({1,2});
    mEdit->setSelText("// test");
    QCOMPARE(mEdit->content(), text1);

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);

    mEdit->redo();
    QCOMPARE(mEdit->content(), text1);

    mEdit->undo();
    QCOMPARE(mEdit->content(), text);
}

void TestQSyneditCpp::test_auto_indent_for_parenthesis()
{
    QStringList text({
        "(",
        " (",
        "  (",
        "   (",
        "\t(",
        "\t (",
    });
    QStringList text1({
        "(",
    });
    QStringList text2({
        "(",
        " (",
    });
    QStringList text3({
        "(",
        " (",
        "  (",
    });
    QStringList text4({
        "(",
        " (",
        "  (",
        "   (",
    });
    QStringList text5({
        "(",
        " (",
        "  (",
        "   (",
        "\t(",
    });
    clearContent();
    QTest::keyPress(mEdit.get(),'(');
    QCOMPARE(mEdit->content(),text1);
    QTest::keyPress(mEdit.get(),Qt::Key_Enter);
    QTest::keyPress(mEdit.get(),'(');
    QCOMPARE(mEdit->content(),text2);
    QTest::keyPress(mEdit.get(),Qt::Key_Enter);
    QTest::keyPress(mEdit.get(),'(');
    QCOMPARE(mEdit->content(),text3);
    QTest::keyPress(mEdit.get(),Qt::Key_Enter);
    QTest::keyPress(mEdit.get(),'(');
    QCOMPARE(mEdit->content(),text4);
    QTest::keyPress(mEdit.get(),Qt::Key_Enter);
    QTest::keyPress(mEdit.get(),'(');
    QCOMPARE(mEdit->content(),text5);
    QTest::keyPress(mEdit.get(),Qt::Key_Enter);
    QTest::keyPress(mEdit.get(),'(');
    QCOMPARE(mEdit->content(),text);

    mEdit->undo();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text5);
    mEdit->undo();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text4);
    mEdit->undo();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text3);
    mEdit->undo();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    mEdit->undo();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    mEdit->undo();
    QVERIFY(mEdit->empty());
    QVERIFY(!mEdit->canUndo());

    mEdit->redo();
    QCOMPARE(mEdit->content(),text1);
    mEdit->redo();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text2);
    mEdit->redo();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text3);
    mEdit->redo();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text4);
    mEdit->redo();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text5);
    mEdit->redo();
    mEdit->redo();
    QCOMPARE(mEdit->content(),text);
    QVERIFY(!mEdit->canRedo());

    mEdit->undo();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text5);
    mEdit->undo();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text4);
    mEdit->undo();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text3);
    mEdit->undo();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text2);
    mEdit->undo();
    mEdit->undo();
    QCOMPARE(mEdit->content(),text1);
    mEdit->undo();
    QVERIFY(mEdit->empty());
    QVERIFY(!mEdit->canUndo());
}

void TestQSyneditCpp::test_auto_indent_for_brace_after_closing_parenthesis()
{
    QStringList text({
        "void test() {",
        "",
        "}",
    });
    QStringList text1({
        "void test() {",
        "\t{",
        "}",
    });
    mEdit->loadContent(text);
    mEdit->setCaretPos({0,1});
    QTest::keyPress(mEdit.get(),'{');
    QCOMPARE(mEdit->content(),text1);
}

void TestQSyneditCpp::test_auto_indent_for_if_else()
{
    QStringList text({
        "int main {",
        "if () {",
        "x=10;",
        "} else {",
        "y=10",
        "}",
        "}"
    });
    QStringList text1({
        "int main {",
        "\tif () {",
        "\t\tx=10;",
        "\t} else {",
        "\t\ty=10",
        "\t}",
        "}"
    });
    mEdit->clear();
    mEdit->setSelText(text.join("\n"));
    QCOMPARE(mEdit->content(),text1);
}

void TestQSyneditCpp::test_auto_indent_for_if_else_2()
{
    QStringList text({
        "int main {",
        "if ()",
        "x=10;",
        "else",
        "y=10;",
        "z=10;",
        "}"
    });
    QStringList text1({
        "int main {",
        "\tif ()",
        "\t\tx=10;",
        "\telse",
        "\t\ty=10;",
        "\tz=10;",
        "}"
    });
    mEdit->clear();
    mEdit->setSelText(text.join("\n"));
    QCOMPARE(mEdit->content(),text1);
}

void TestQSyneditCpp::test_auto_indent_for_if_else_3()
{
    QStringList text({
        "int main {",
        "if ()",
        "if ()",
        "x=10;",
        "else",
        "y=10;",
        "z=10;"
        "}"
    });
    QStringList text1({
        "int main {",
        "\tif ()",
        "\t\tif ()",
        "\t\t\tx=10;",
        "\t\telse",
        "\t\t\ty=10;",
        "\tz=10;"
        "}"
    });
    mEdit->clear();
    mEdit->setSelText(text.join("\n"));
    QCOMPARE(mEdit->content(),text1);
}

void TestQSyneditCpp::test_auto_indent_edit_matrix_data()
{
    QTest::addColumn<QStringList>("initial");
    QTest::addColumn<int>("line");
    QTest::addColumn<int>("ch");
    QTest::addColumn<QString>("operation");
    QTest::addColumn<QString>("input");
    QTest::addColumn<QStringList>("indented");
    QTest::addColumn<QStringList>("plain");

    QTest::newRow("break after open brace")
            << QStringList{"void f() {", "}"}
            << 0 << -1 << "break" << QString()
            << QStringList{"void f() {", "\t", "}"}
            << QStringList{"void f() {", "", "}"};
    QTest::newRow("break between braces")
            << QStringList{"void f() {}"}
            << 0 << 10 << "break" << QString()
            << QStringList{"void f() {", "\t", "}"}
            << QStringList{"void f() {", "", "}"};
    QTest::newRow("input closing brace")
            << QStringList{"void f() {", "\twork();", "\t"}
            << 2 << -1 << "input" << "}"
            << QStringList{"void f() {", "\twork();", "}"}
            << QStringList{"void f() {", "\twork();", "\t}"};
    QTest::newRow("input preprocessor")
            << QStringList{"void f() {", "\t"}
            << 1 << -1 << "input" << "#"
            << QStringList{"void f() {", "#"}
            << QStringList{"void f() {", "\t#"};
    QTest::newRow("input access specifier")
            << QStringList{"class C {", "\tpublic"}
            << 1 << -1 << "input" << ":"
            << QStringList{"class C {", "public:"}
            << QStringList{"class C {", "\tpublic:"};
    QTest::newRow("input case label")
            << QStringList{"void f() {", "\tswitch (x) {", "\t\tcase 1"}
            << 2 << -1 << "input" << ":"
            << QStringList{"void f() {", "\tswitch (x) {", "\tcase 1:"}
            << QStringList{"void f() {", "\tswitch (x) {", "\t\tcase 1:"};
    QTest::newRow("input docstring star")
            << QStringList{"void f() {", "\t/**", "\t"}
            << 2 << -1 << "input" << "*"
            << QStringList{"void f() {", "\t/**", "\t *"}
            << QStringList{"void f() {", "\t/**", "\t*"};
    QTest::newRow("insert multiline text")
            << QStringList{"void f() {", "\t", "}"}
            << 1 << 1 << "insert" << "if (x) {\nint y = 1;\n}\nint z = 2;"
            << QStringList{"void f() {", "\tif (x) {", "\t\tint y = 1;", "\t}", "\tint z = 2;", "}"}
            << QStringList{"void f() {", "\tif (x) {", "int y = 1;", "}", "int z = 2;", "}"};
}

void TestQSyneditCpp::test_auto_indent_edit_matrix()
{
    QFETCH(QStringList, initial);
    QFETCH(int, line);
    QFETCH(int, ch);
    QFETCH(QString, operation);
    QFETCH(QString, input);
    QFETCH(QStringList, indented);
    QFETCH(QStringList, plain);

    for (bool autoIndent : {false, true}) {
        EditorOptions options = mDefaultOptions;
        options.setFlag(EditorOption::AutoIndent, autoIndent);
        mEdit->setOptions(options);
        mEdit->loadContent(initial);
        int caretCh = ch >= 0 ? ch : mEdit->lineText(line).length();
        mEdit->setCaretPos(CharPos{caretCh, line});
        if (operation == "break") {
            QTest::keyPress(mEdit.get(), Qt::Key_Return);
        } else if (operation == "input") {
            QCOMPARE(input.length(), 1);
            QTest::keyPress(mEdit.get(), input.at(0).toLatin1());
        } else if (operation == "insert") {
            mEdit->setSelText(input);
        } else {
            QFAIL("Unknown edit operation");
        }
        const QStringList &expected = autoIndent ? indented : plain;
        QVERIFY2(mEdit->content() == expected,
                 qPrintable(QString("autoIndent=%1\nactual:\n%2")
                            .arg(autoIndent).arg(mEdit->content().join("\n"))));
        mEdit->undo();
        QCOMPARE(mEdit->content(), initial);
        mEdit->redo();
        QCOMPARE(mEdit->content(), expected);
    }
}

void TestQSyneditCpp::test_shared_document_basics()
{
    mEdit->loadContent({"int main() {", "    return 0;", "}"});
    auto edit2 = std::make_shared<QSynEdit>();
    edit2->setSyntaxer(std::make_shared<CppSyntaxer>());
    edit2->setDocument(mEdit->document());
    QCOMPARE(edit2->content(), mEdit->content());
    QCOMPARE(edit2->codeBlockCount(), 1);

    // editing in view 1 syncs content to view 2; view 2's caret/selection
    // shift marker-style with the changed lines (the caret sits on line 0,
    // the inserted line goes before it, so it moves to line 1)
    mEdit->setCaretPos(CharPos{0,0});
    QTest::keyPress(mEdit.get(), Qt::Key_Enter);
    QCOMPARE(edit2->content(), mEdit->content());
    QCOMPARE(edit2->caretPos(), CharPos(0,1));
    QVERIFY(!edit2->selAvail());

    // selection in view 1 does not affect view 2
    mEdit->setCaretPos(CharPos{0,0});
    QTest::keyPress(mEdit.get(), Qt::Key_Right, Qt::ShiftModifier);
    QVERIFY(mEdit->selAvail());
    QVERIFY(!edit2->selAvail());

    // readOnly is per-view: it does not block content sync from view 1
    edit2->setReadOnly(true);
    QTest::keyPress(mEdit.get(), 'x');
    QCOMPARE(edit2->content(), mEdit->content());
    edit2->setReadOnly(false);
    QStringList contentAfterX = mEdit->content();

    // undo history is shared (document-level): view 2 can undo view 1's
    // edit; the caret snapshot is applied to the view triggering the undo
    QVERIFY(edit2->canUndo());
    edit2->undo();
    QCOMPARE(mEdit->content(), edit2->content());
    QVERIFY(mEdit->content() != contentAfterX);
    // both views re-sync their modified status on undo/redo
    QVERIFY(mEdit->modified());
    QVERIFY(edit2->modified());
    // redo from view 1, then undo from view 1 and redo from view 2
    QVERIFY(mEdit->canRedo());
    mEdit->redo();
    QCOMPARE(mEdit->content(), contentAfterX);
    QCOMPARE(edit2->content(), contentAfterX);
    mEdit->undo();
    QCOMPARE(edit2->content(), mEdit->content());
    edit2->redo();
    QCOMPARE(mEdit->content(), contentAfterX);
    QCOMPARE(edit2->content(), contentAfterX);
}

void TestQSyneditCpp::test_shared_document_fold_shift()
{
    mEdit->loadContent({"void f() {", "}", "int main() {", "    return 0;", "}"});
    auto edit2 = std::make_shared<QSynEdit>();
    edit2->setSyntaxer(std::make_shared<CppSyntaxer>());
    edit2->setDocument(mEdit->document());
    QVERIFY(mEdit->hasCodeBlock(0,1));
    QVERIFY(mEdit->hasCodeBlock(2,4));
    QVERIFY(edit2->hasCodeBlock(0,1));
    QVERIFY(edit2->hasCodeBlock(2,4));

    // deleting line 0 in view 1: view 2's fold map maintains itself
    // (incremental shift + rescan from the shared syntax states)
    mEdit->setCaretPos(CharPos{0,0});
    mEdit->processCommand(EditCommand::DeleteLine);
    QCOMPARE(mEdit->content(), QStringList({"}", "int main() {", "    return 0;", "}"}));
    QVERIFY(!edit2->hasCodeBlock(0,1));
    QVERIFY(edit2->hasCodeBlock(1,3));

    // collapsing in view 2 does not collapse in view 1
    QVERIFY(edit2->collapse(1,3));
    QVERIFY(edit2->isCollapsed(1,3));
    QVERIFY(edit2->foldHidesLine(2));
    QVERIFY(!mEdit->foldHidesLine(2));
}

void TestQSyneditCpp::test_shared_document_syntaxer()
{
    mEdit->loadContent({"int main() {", "    return 0;", "}"});
    // the document owns a bare syntaxer instance: the single writer of the
    // shared per-line syntax states
    QCOMPARE(mEdit->document()->syntaxerLanguage(), ProgrammingLanguage::CPP);
    QCOMPARE(mEdit->document()->braceLevel(0), 1);
    QCOMPARE(mEdit->document()->braceLevel(2), 0);

    // a view attaching to a shared document adopts its language
    auto edit2 = std::make_shared<QSynEdit>();
    QCOMPARE(edit2->syntaxer()->language(), ProgrammingLanguage::Textfile);
    edit2->setDocument(mEdit->document());
    QCOMPARE(edit2->syntaxer()->language(), ProgrammingLanguage::CPP);
    QCOMPARE(edit2->document()->braceLevel(0), 1);

    // editing from view 2: the cascade runs on the document's instance and
    // the shared states stay correct
    edit2->setCaretPos(CharPos{0,0});
    QTest::keyPress(edit2.get(), Qt::Key_Enter);
    QCOMPARE(edit2->content(), QStringList({"", "int main() {", "    return 0;", "}"}));
    QCOMPARE(mEdit->document()->braceLevel(1), 1);

    // changing the language from one view propagates to the document and the
    // other view; the shared states are recomputed with the new language
    edit2->setSyntaxer(std::make_shared<TextSyntaxer>());
    QCOMPARE(edit2->syntaxer()->language(), ProgrammingLanguage::Textfile);
    QCOMPARE(mEdit->document()->syntaxerLanguage(), ProgrammingLanguage::Textfile);
    QCOMPARE(mEdit->syntaxer()->language(), ProgrammingLanguage::Textfile);
    QCOMPARE(mEdit->document()->braceLevel(1), 0);

    // restore the fixture state
    mEdit->setSyntaxer(std::make_shared<CppSyntaxer>());
}

void TestQSyneditCpp::test_shared_document_caret_shift()
{
    mEdit->loadContent({"int a;", "int b;", "int c;", "int d;", "int e;"});
    auto edit2 = std::make_shared<QSynEdit>();
    edit2->setSyntaxer(std::make_shared<CppSyntaxer>());
    edit2->setDocument(mEdit->document());

    // insert above view 2's positions: caret and selection shift down
    edit2->setCaretAndSelection(CharPos{2,2}, CharPos{1,1}, CharPos{4,3});
    mEdit->setCaretPos(CharPos{0,0});
    QTest::keyPress(mEdit.get(), Qt::Key_Enter);
    QCOMPARE(mEdit->caretPos(), CharPos(0,1));
    QCOMPARE(edit2->caretPos(), CharPos(2,3));
    QCOMPARE(edit2->selBegin(), CharPos(1,2));
    QCOMPARE(edit2->selEnd(), CharPos(4,4));
    QVERIFY(edit2->selAvail());

    // insert below view 2's positions: unchanged
    mEdit->setCaretPos(mEdit->fileEnd());
    QTest::keyPress(mEdit.get(), Qt::Key_Enter);
    QCOMPARE(edit2->caretPos(), CharPos(2,3));
    QCOMPARE(edit2->selBegin(), CharPos(1,2));
    QCOMPARE(edit2->selEnd(), CharPos(4,4));

    // delete the caret's line: the caret lands at the deletion point (same
    // line index, now holding the following content); selEnd shifts up
    mEdit->setCaretPos(CharPos{0,3});
    mEdit->processCommand(EditCommand::DeleteLine);
    QCOMPARE(mEdit->lineText(3), QString("int d;"));
    QCOMPARE(edit2->caretPos(), CharPos(2,3));
    QCOMPARE(edit2->selBegin(), CharPos(1,2));
    QCOMPARE(edit2->selEnd(), CharPos(4,3));

    // SetLine shortening the caret's line clamps the char index
    edit2->setCaretPos(CharPos{5,2});
    mEdit->setCaretAndSelection(CharPos{0,2}, CharPos{0,2}, CharPos{4,2});
    QTest::keyPress(mEdit.get(), Qt::Key_Delete);
    QCOMPARE(mEdit->lineText(2), QString("b;"));
    QCOMPARE(edit2->caretPos(), CharPos(2,2));

    // Move: a caret on the moved line follows it
    edit2->setCaretPos(CharPos{2,4});
    mEdit->setCaretPos(CharPos{0,4});
    mEdit->processCommand(EditCommand::MoveSelUp);
    QCOMPARE(mEdit->lineText(3), QString("int e;"));
    QCOMPARE(edit2->caretPos(), CharPos(2,3));

    // deleting a band shifts both selection endpoints to the deletion point
    edit2->setCaretAndSelection(CharPos{1,1}, CharPos{1,1}, CharPos{2,2});
    mEdit->setCaretAndSelection(CharPos{0,1}, CharPos{0,1}, CharPos{0,3});
    QTest::keyPress(mEdit.get(), Qt::Key_Delete);
    QCOMPARE(edit2->caretPos(), CharPos(1,1));
    QCOMPARE(edit2->selBegin(), CharPos(1,1));
    QCOMPARE(edit2->selEnd(), CharPos(2,1));
}

void TestQSyneditCpp::test_shared_document_close_first_view()
{
    auto edit1 = std::make_shared<QSynEdit>();
    edit1->setSyntaxer(std::make_shared<CppSyntaxer>());
    edit1->loadContent({"int main() {", "    return 0;", "}"});
    auto edit2 = std::make_shared<QSynEdit>();
    edit2->setSyntaxer(std::make_shared<CppSyntaxer>());
    edit2->setDocument(edit1->document());
    PDocument doc = edit1->document();
    // the document's lifetime is shared_ptr-managed, not QObject-parented
    // to a view: destroying the first view must not destroy the document
    QVERIFY(doc->parent() == nullptr);

    edit1.reset();
    QCOMPARE(edit2->content(), (QStringList{"int main() {", "    return 0;", "}"}));

    // the surviving view still edits, with the shared undo/redo history
    edit2->setCaretPos(CharPos{0,0});
    QTest::keyPress(edit2.get(), Qt::Key_Enter);
    QCOMPARE(edit2->lineCount(), 4);
    QCOMPARE(doc->count(), 4);
    edit2->undo();
    QCOMPARE(edit2->lineCount(), 3);
    edit2->redo();
    QCOMPARE(edit2->lineCount(), 4);
    edit2->undo();
    QCOMPARE(edit2->lineCount(), 3);
}

void TestQSyneditCpp::test_shared_document_modified_sync()
{
    // the fixture editor is shared across the suite: establish a clean
    // save point first
    mEdit->setModified(false);
    auto edit2 = std::make_shared<QSynEdit>();
    edit2->setSyntaxer(std::make_shared<CppSyntaxer>());
    edit2->setDocument(mEdit->document());
    QVERIFY(!mEdit->modified());
    QVERIFY(!edit2->modified());

    // an edit in one view marks the document modified in every view
    // (loadContent itself is a load-style reset and stays unmodified)
    mEdit->loadContent(QStringList{"int main() {}"});
    QVERIFY(!mEdit->modified());
    QTest::keyPress(mEdit.get(), 'x');
    QVERIFY(mEdit->modified());
    QVERIFY(edit2->modified());

    // a view attached while the document is modified shows it, too
    auto edit3 = std::make_shared<QSynEdit>();
    edit3->setSyntaxer(std::make_shared<CppSyntaxer>());
    edit3->setDocument(mEdit->document());
    QVERIFY(edit3->modified());

    // saving from either view clears the modified flag in every view
    edit2->setModified(false);
    QVERIFY(!mEdit->modified());
    QVERIFY(!edit2->modified());
    QVERIFY(!edit3->modified());

    // undo/redo across the save point re-marks/unmarks every view
    // (loadContent is not undoable, so make a real edit first; use Enter
    // here so this edit is not merged with the previous 'x' into one
    // group-undo block)
    QTest::keyPress(mEdit.get(), Qt::Key_Enter);
    QVERIFY(mEdit->modified());
    QVERIFY(edit2->modified());
    QVERIFY(edit3->modified());
    mEdit->undo();
    QVERIFY(!mEdit->modified());
    QVERIFY(!edit2->modified());
    QVERIFY(!edit3->modified());
    mEdit->redo();
    QVERIFY(mEdit->modified());
    QVERIFY(edit2->modified());
    QVERIFY(edit3->modified());
    mEdit->undo();
    QVERIFY(!mEdit->modified());
    QVERIFY(!edit2->modified());
    QVERIFY(!edit3->modified());
}
}

namespace QSynedit {
void TestQSyneditCpp::test_edit_operations_are_batched()
{
    // batch contract: every view-level edit operation must run inside
    // exactly one begin/endEditing batch: contentChanged fires once, the
    // document is quiescent afterwards, and a fold-dirty batch always
    // carried out a reparse (reparseToLine >= 0)
    int contentChangedCount = 0;
    bool lastDirty = false;
    int lastReparseToLine = -2;
    // a dedicated context object: the connection dies with the test.
    // (mEdit outlives it; a dead lambda would keep writing to these
    // stack variables on every later contentChanged and corrupt memory)
    QObject connContext;
    connect(mEdit->document().get(), &Document::contentChanged, &connContext,
            [&](const DocumentChangeSet &, bool dirty, int reparseToLine, bool) {
        contentChangedCount++;
        lastDirty = dirty;
        lastReparseToLine = reparseToLine;
    });
    auto verifyOp = [&](const char *name, const std::function<void()> &op) {
        contentChangedCount = 0;
        lastDirty = false;
        lastReparseToLine = -2;
        op();
        QVERIFY2(contentChangedCount == 1, name);
        QVERIFY2(!mEdit->document()->inUpdate(), name);
        QVERIFY2(!lastDirty || lastReparseToLine >= 0, name);
    };

    mEdit->loadContent({
        "int main() {",
        "    int x = 1;",
        "    if (x) {",
        "        x++;",
        "    }",
        "    return 0;",
        "}",
    });

    verifyOp("input char", [&]{
        mEdit->setCaretPos(CharPos{8, 1});
        QTest::keyPress(mEdit.get(), 'a');
    });
    verifyOp("break line", [&]{
        mEdit->setCaretPos(CharPos{8, 1});
        QTest::keyPress(mEdit.get(), Qt::Key_Enter);
    });
    verifyOp("delete char", [&]{
        QTest::keyPress(mEdit.get(), Qt::Key_Delete);
    });
    verifyOp("delete line", [&]{
        mEdit->processCommand(EditCommand::DeleteLine);
    });
    verifyOp("move sel up", [&]{
        mEdit->processCommand(EditCommand::MoveSelUp);
    });
    verifyOp("move sel down", [&]{
        mEdit->processCommand(EditCommand::MoveSelDown);
    });
    verifyOp("duplicate", [&]{
        mEdit->processCommand(EditCommand::Duplicate);
    });
    verifyOp("undo", [&]{
        mEdit->undo();
    });
    verifyOp("redo", [&]{
        mEdit->redo();
    });
    verifyOp("load content", [&]{
        mEdit->loadContent({"int x;", "int y;"});
    });
}

void TestQSyneditCpp::test_tab_input_variants_data()
{
    QTest::addColumn<int>("tabSize");
    QTest::addColumn<bool>("tabsToSpaces");
    QTest::addColumn<QString>("prefix");
    QTest::addColumn<QString>("expected");
    QTest::addColumn<int>("expectedCaretCh");

    for (int tabSize : {2, 3, 4, 8}) {
        for (bool tabsToSpaces : {false, true}) {
            for (bool existingTab : {false, true}) {
                for (int offset = 0; offset < tabSize; ++offset) {
                    QString prefix = QString(existingTab ? "\t" : "") + QString(offset, 'x');
                    QString inserted = tabsToSpaces
                            ? QString(tabSize - offset, ' ') : QString('\t');
                    QString name = QString("size%1-%2-existingTab%3-offset%4")
                            .arg(tabSize).arg(tabsToSpaces).arg(existingTab).arg(offset);
                    QTest::newRow(qPrintable(name))
                            << tabSize << tabsToSpaces << prefix
                            << prefix + inserted + "z" << prefix.length() + inserted.length();
                }
            }
        }
    }
}

void TestQSyneditCpp::test_tab_input_variants()
{
    QFETCH(int, tabSize);
    QFETCH(bool, tabsToSpaces);
    QFETCH(QString, prefix);
    QFETCH(QString, expected);
    QFETCH(int, expectedCaretCh);

    clearContent();
    mEdit->setTabSize(tabSize);
    EditorOptions options = mDefaultOptions;
    options.setFlag(EditorOption::TabIndent, false);
    mEdit->setIndentStyle(tabsToSpaces ? IndentStyleType::Spaces : IndentStyleType::Tab, tabSize);
    mEdit->setOptions(options);
    mEdit->loadContent(prefix + "z");
    mEdit->setCaretPos(CharPos{(int)prefix.length(), 0});
    mEdit->processCommand(EditCommand::Tab);

    QCOMPARE(mEdit->content(), QStringList{expected});
    QCOMPARE(mEdit->caretPos(), CharPos(expectedCaretCh, 0));
    mEdit->undo();
    QCOMPARE(mEdit->content(), QStringList{prefix + "z"});
    mEdit->redo();
    QCOMPARE(mEdit->content(), QStringList{expected});
}

void TestQSyneditCpp::test_block_indent_variants_data()
{
    QTest::addColumn<int>("tabSize");
    QTest::addColumn<bool>("tabsToSpaces");
    QTest::addColumn<bool>("multiLine");
    QTest::addColumn<bool>("endAtLineStart");
    QTest::addColumn<QStringList>("expected");

    const QStringList original{"a", " b", "", "c"};
    for (int tabSize : {2, 3, 4, 8}) {
        for (bool tabsToSpaces : {false, true}) {
            for (bool multiLine : {false, true}) {
                for (bool endAtLineStart : {false, true}) {
                    if (!multiLine && endAtLineStart)
                        continue;
                    QString indent = tabsToSpaces ? QString(tabSize, ' ') : QString('\t');
                    QStringList expected = original;
                    if (multiLine) {
                        int lastLine = endAtLineStart ? 1 : 3;
                        for (int i = 0; i <= lastLine; ++i)
                            expected[i].prepend(indent);
                    } else {
                        expected[1].prepend(indent);
                    }
                    QString name = QString("size%1-%2-multi%3-endAtStart%4")
                            .arg(tabSize).arg(tabsToSpaces).arg(multiLine).arg(endAtLineStart);
                    QTest::newRow(qPrintable(name))
                            << tabSize << tabsToSpaces << multiLine << endAtLineStart << expected;
                }
            }
        }
    }
}

void TestQSyneditCpp::test_block_indent_variants()
{
    QFETCH(int, tabSize);
    QFETCH(bool, tabsToSpaces);
    QFETCH(bool, multiLine);
    QFETCH(bool, endAtLineStart);
    QFETCH(QStringList, expected);

    const QStringList original{"a", " b", "", "c"};
    clearContent();
    mEdit->setTabSize(tabSize);
    EditorOptions options = mDefaultOptions;
    mEdit->setIndentStyle(tabsToSpaces ? IndentStyleType::Spaces : IndentStyleType::Tab, tabSize);
    mEdit->setOptions(options);
    mEdit->loadContent(original);
    if (multiLine) {
        CharPos end = endAtLineStart ? CharPos{0, 2} : CharPos{1, 3};
        mEdit->setCaretAndSelection(end, CharPos{0, 0}, end);
    } else {
        mEdit->setCaretPos(CharPos{1, 1});
    }
    mEdit->processCommand(EditCommand::BlockIndent);

    QCOMPARE(mEdit->content(), expected);
    mEdit->undo();
    QCOMPARE(mEdit->content(), original);
    mEdit->redo();
    QCOMPARE(mEdit->content(), expected);
}

void TestQSyneditCpp::test_block_unindent_variants_data()
{
    QTest::addColumn<int>("tabSize");
    QTest::addColumn<bool>("tabsToSpaces");
    QTest::addColumn<bool>("multiLine");
    QTest::addColumn<bool>("endAtLineStart");
    QTest::addColumn<QStringList>("original");
    QTest::addColumn<QStringList>("expected");

    for (int tabSize : {2, 3, 4, 8}) {
        QStringList original{
            QString(tabSize, ' ') + "a",
            QString(tabSize - 1, ' ') + "b",
            "\tc",
            "",
            "d"
        };
        QStringList fullyUnindented = original;
        fullyUnindented[0] = "a";
        fullyUnindented[1] = "b";
        fullyUnindented[2] = "c";
        for (bool tabsToSpaces : {false, true}) {
            for (bool multiLine : {false, true}) {
                for (bool endAtLineStart : {false, true}) {
                    if (!multiLine && endAtLineStart)
                        continue;
                    QStringList expected = original;
                    if (multiLine) {
                        int lastLine = endAtLineStart ? 1 : 4;
                        for (int i = 0; i <= lastLine; ++i)
                            expected[i] = fullyUnindented[i];
                    } else {
                        expected[0] = "a";
                    }
                    QString name = QString("size%1-%2-multi%3-endAtStart%4")
                            .arg(tabSize).arg(tabsToSpaces).arg(multiLine).arg(endAtLineStart);
                    QTest::newRow(qPrintable(name))
                            << tabSize << tabsToSpaces << multiLine << endAtLineStart
                            << original << expected;
                }
            }
        }
    }
}

void TestQSyneditCpp::test_block_unindent_variants()
{
    QFETCH(int, tabSize);
    QFETCH(bool, tabsToSpaces);
    QFETCH(bool, multiLine);
    QFETCH(bool, endAtLineStart);
    QFETCH(QStringList, original);
    QFETCH(QStringList, expected);

    clearContent();
    mEdit->setTabSize(tabSize);
    EditorOptions options = mDefaultOptions;
    mEdit->setIndentStyle(tabsToSpaces ? IndentStyleType::Spaces : IndentStyleType::Tab, tabSize);
    mEdit->setOptions(options);
    mEdit->loadContent(original);
    if (multiLine) {
        CharPos end = endAtLineStart ? CharPos{0, 2} : CharPos{1, 4};
        mEdit->setCaretAndSelection(end, CharPos{0, 0}, end);
    } else {
        mEdit->setCaretPos(CharPos{0, 0});
    }
    mEdit->processCommand(EditCommand::BlockUnindent);

    QCOMPARE(mEdit->content(), expected);
    mEdit->undo();
    QCOMPARE(mEdit->content(), original);
    mEdit->redo();
    QCOMPARE(mEdit->content(), expected);
}

void TestQSyneditCpp::test_backspace_tab_boundaries_data()
{
    QTest::addColumn<int>("tabSize");
    QTest::addColumn<bool>("tabsToSpaces");
    QTest::addColumn<QString>("initial");
    QTest::addColumn<int>("caretCh");
    QTest::addColumn<QString>("expected");
    QTest::addColumn<int>("expectedCaretCh");

    for (int tabSize : {2, 3, 4, 8}) {
        for (bool tabsToSpaces : {false, true}) {
            for (bool existingTab : {false, true}) {
                for (int spaceCount = 0; spaceCount <= tabSize; ++spaceCount) {
                    QString prefix = QString(existingTab ? "\t" : "")
                            + QString(tabSize - spaceCount, 'x');
                    QString spaces = QString(spaceCount, ' ');
                    int caretCh = prefix.length() + spaceCount;
                    QString expected;
                    int expectedCaretCh;
                    if (spaceCount > 0 && tabsToSpaces) {
                        expected = prefix + "z";
                        expectedCaretCh = prefix.length();
                    } else {
                        expected = prefix + spaces.left(spaceCount - 1) + "z";
                        expectedCaretCh = caretCh - 1;
                        if (spaceCount == 0) {
                            expected = prefix.left(prefix.length() - 1) + "z";
                        }
                    }
                    QString name = QString("size%1-%2-existingTab%3-spaces%4")
                            .arg(tabSize).arg(tabsToSpaces).arg(existingTab).arg(spaceCount);
                    QTest::newRow(qPrintable(name))
                            << tabSize << tabsToSpaces << prefix + spaces + "z"
                            << caretCh << expected << expectedCaretCh;
                }
            }
        }
        for (bool existingTab : {false, true}) {
            QString prefix = existingTab ? "\t" : "";
            QString spaces = QString(2 * tabSize, ' ');
            QString name = QString("size%1-longRun-existingTab%2").arg(tabSize).arg(existingTab);
            QTest::newRow(qPrintable(name))
                    << tabSize << true << prefix + spaces + "z"
                    << prefix.length() + spaces.length()
                    << prefix + QString(tabSize, ' ') + "z" << prefix.length() + tabSize;
        }
        for (int offset = 1; offset < tabSize; ++offset) {
            QString prefix = QString(tabSize, 'x');
            QString spaces = QString(offset, ' ');
            QString name = QString("size%1-nonBoundary-offset%2").arg(tabSize).arg(offset);
            QTest::newRow(qPrintable(name))
                    << tabSize << true << prefix + spaces + "z"
                    << prefix.length() + offset
                    << prefix + spaces.left(offset - 1) + "z"
                    << prefix.length() + offset - 1;
        }
    }
}

void TestQSyneditCpp::test_backspace_tab_boundaries()
{
    QFETCH(int, tabSize);
    QFETCH(bool, tabsToSpaces);
    QFETCH(QString, initial);
    QFETCH(int, caretCh);
    QFETCH(QString, expected);
    QFETCH(int, expectedCaretCh);

    clearContent();
    mEdit->setTabSize(tabSize);
    EditorOptions options = mDefaultOptions;
    mEdit->setIndentStyle(tabsToSpaces ? IndentStyleType::Spaces : IndentStyleType::Tab, tabSize);
    mEdit->setOptions(options);
    mEdit->loadContent(initial);
    mEdit->setCaretPos(CharPos{caretCh, 0});
    mEdit->processCommand(EditCommand::DeleteLastChar);

    QCOMPARE(mEdit->content(), QStringList{expected});
    QCOMPARE(mEdit->caretPos(), CharPos(expectedCaretCh, 0));
    mEdit->undo();
    QCOMPARE(mEdit->content(), QStringList{initial});
    QCOMPARE(mEdit->caretPos(), CharPos(caretCh, 0));
    mEdit->redo();
    QCOMPARE(mEdit->content(), QStringList{expected});
    QCOMPARE(mEdit->caretPos(), CharPos(expectedCaretCh, 0));
}

void TestQSyneditCpp::test_delete_tab_boundaries_data()
{
    QTest::addColumn<int>("tabSize");
    QTest::addColumn<bool>("tabsToSpaces");
    QTest::addColumn<QString>("initial");
    QTest::addColumn<int>("caretCh");
    QTest::addColumn<QString>("expected");

    for (int tabSize : {2, 3, 4, 8}) {
        for (bool tabsToSpaces : {false, true}) {
            for (bool existingTab : {false, true}) {
                for (int spaceCount = 1; spaceCount <= tabSize; ++spaceCount) {
                    QString prefix = existingTab ? "\t" : "";
                    QString spaces = QString(spaceCount, ' ');
                    QString expected = tabsToSpaces
                            ? prefix + "z" : prefix + spaces.left(spaceCount - 1) + "z";
                    QString name = QString("size%1-%2-existingTab%3-spaces%4")
                            .arg(tabSize).arg(tabsToSpaces).arg(existingTab).arg(spaceCount);
                    QTest::newRow(qPrintable(name))
                            << tabSize << tabsToSpaces << prefix + spaces + "z"
                            << prefix.length() << expected;
                }
            }
        }
        for (bool existingTab : {false, true}) {
            QString prefix = existingTab ? "\t" : "";
            QString spaces = QString(2 * tabSize, ' ');
            QString name = QString("size%1-longRun-existingTab%2").arg(tabSize).arg(existingTab);
            QTest::newRow(qPrintable(name))
                    << tabSize << true << prefix + spaces + "z"
                    << prefix.length() << prefix + QString(tabSize, ' ') + "z";
        }
        for (int offset = 1; offset < tabSize; ++offset) {
            QString prefix = QString(tabSize, 'x');
            QString spaces = QString(tabSize, ' ');
            QString name = QString("size%1-nonBoundary-offset%2").arg(tabSize).arg(offset);
            QTest::newRow(qPrintable(name))
                    << tabSize << true << prefix + spaces + "z"
                    << prefix.length() + offset
                    << prefix + spaces.left(tabSize - 1) + "z";
        }
    }
}

void TestQSyneditCpp::test_delete_tab_boundaries()
{
    QFETCH(int, tabSize);
    QFETCH(bool, tabsToSpaces);
    QFETCH(QString, initial);
    QFETCH(int, caretCh);
    QFETCH(QString, expected);

    clearContent();
    mEdit->setTabSize(tabSize);
    EditorOptions options = mDefaultOptions;
    mEdit->setIndentStyle(tabsToSpaces ? IndentStyleType::Spaces : IndentStyleType::Tab, tabSize);
    mEdit->setOptions(options);
    mEdit->loadContent(initial);
    mEdit->setCaretPos(CharPos{caretCh, 0});
    mEdit->processCommand(EditCommand::DeleteChar);

    QCOMPARE(mEdit->content(), QStringList{expected});
    QCOMPARE(mEdit->caretPos(), CharPos(caretCh, 0));
    mEdit->undo();
    QCOMPARE(mEdit->content(), QStringList{initial});
    QCOMPARE(mEdit->caretPos(), CharPos(caretCh, 0));
    mEdit->redo();
    QCOMPARE(mEdit->content(), QStringList{expected});
    QCOMPARE(mEdit->caretPos(), CharPos(caretCh, 0));
}

void TestQSyneditCpp::test_tab_input_unicode_data()
{
    QTest::addColumn<int>("tabSize");
    QTest::addColumn<QString>("prefix");
    QTest::addColumn<QString>("expected");
    QTest::addColumn<int>("expectedCaretCh");

    struct UnicodeTabCase {
        const char *name;
        const char *prefix;
        int column;
    };
    const QList<UnicodeTabCase> cases{
        {"precomposed-accent", "é", 1},
        {"combining-accent", "e\u0301", 1},
        {"cjk", "中", 2},
        {"cjk-ascii", "中a", 3},
        {"emoji", "😀", 2},
        {"emoji-zwj", "👨‍👩‍👧‍👦", 2},
        {"flag", "🇨🇳", 2},
        {"ambiguous", "·", 1},
    };
    for (int tabSize : {2, 3, 4, 8}) {
        for (bool existingTab : {false, true}) {
            for (const UnicodeTabCase &testCase : cases) {
                QString prefix = QString(existingTab ? "\t" : "")
                        + QString::fromUtf8(testCase.prefix);
                int column = (existingTab ? tabSize : 0) + testCase.column;
                QString inserted = QString(tabSize - column % tabSize, ' ');
                QString name = QString("size%1-existingTab%2-%3")
                        .arg(tabSize).arg(existingTab).arg(testCase.name);
                QTest::newRow(qPrintable(name))
                        << tabSize << prefix << prefix + inserted + "z"
                        << prefix.length() + inserted.length();
            }
        }
    }
}

void TestQSyneditCpp::test_tab_input_unicode()
{
    QFETCH(int, tabSize);
    QFETCH(QString, prefix);
    QFETCH(QString, expected);
    QFETCH(int, expectedCaretCh);

    const QStringList fontFamilies{defaultMonoFont(), testProportionalFont()};
    for (const QString &fontFamily : fontFamilies) {
        clearContent();
        mEdit->setTabSize(tabSize);
        QFont font;
        font.setFamily(fontFamily);
        font.setPointSize(14);
        mEdit->setFont(font);
        EditorOptions options = mDefaultOptions;
        options.setFlag(EditorOption::TabIndent, false);
        mEdit->setIndentStyle(IndentStyleType::Spaces, tabSize);
        mEdit->setOptions(options);
        mEdit->loadContent(prefix + "z");
        mEdit->setCaretPos(CharPos{(int)prefix.length(), 0});
        mEdit->processCommand(EditCommand::Tab);

        QCOMPARE(mEdit->content(), QStringList{expected});
        QCOMPARE(mEdit->caretPos(), CharPos(expectedCaretCh, 0));
        mEdit->undo();
        QCOMPARE(mEdit->content(), QStringList{prefix + "z"});
        mEdit->redo();
        QCOMPARE(mEdit->content(), QStringList{expected});
    }
}

void TestQSyneditCpp::test_tab_boundaries_font_independent()
{
    const QStringList fontFamilies{defaultMonoFont(), testProportionalFont()};
    const QList<QPair<QString, int>> prefixes{
        {QString::fromUtf8("中"), 2},
        {QString::fromUtf8("😀"), 2},
        {"iiii", 4},
    };
    for (const QString &fontFamily : fontFamilies) {
        QFont font;
        font.setFamily(fontFamily);
        font.setPointSize(14);
        mEdit->setFont(font);
        EditorOptions options = mDefaultOptions;
        mEdit->setOptions(options);
        for (int tabSize : {4, 8}) {
            mEdit->setTabSize(tabSize);
            mEdit->setIndentStyle(IndentStyleType::Spaces, tabSize);
            for (const auto &prefix : prefixes) {
                if (prefix.second >= tabSize)
                    continue;
                QString spaces = QString(tabSize - prefix.second, ' ');
                QString initial = prefix.first + spaces + "z";
                QString expected = prefix.first + "z";

                clearContent();
                mEdit->loadContent(initial);
                mEdit->setCaretPos(CharPos{(int)prefix.first.length() + (int)spaces.length(), 0});
                mEdit->processCommand(EditCommand::DeleteLastChar);
                QCOMPARE(mEdit->content(), QStringList{expected});
                QCOMPARE(mEdit->caretPos(), CharPos(prefix.first.length(), 0));

                QString deletePrefix = prefix.first.repeated(tabSize / prefix.second);
                clearContent();
                mEdit->loadContent(deletePrefix + spaces + "z");
                mEdit->setCaretPos(CharPos{(int)deletePrefix.length(), 0});
                mEdit->processCommand(EditCommand::DeleteChar);
                QCOMPARE(mEdit->content(), QStringList{deletePrefix + "z"});
                QCOMPARE(mEdit->caretPos(), CharPos(deletePrefix.length(), 0));
            }
        }
    }
}


void TestQSyneditCpp::test_indent_style_editing_cross_width_data()
{
    QTest::addColumn<int>("tabSizeValue");
    QTest::addColumn<int>("indentTypeValue");
    QTest::addColumn<int>("indentWidthValue");

    QTest::newRow("spaces3_T4") << 4 << int(IndentStyleType::Spaces) << 3;
    QTest::newRow("spaces2_T4") << 4 << int(IndentStyleType::Spaces) << 2;
    QTest::newRow("spaces3_T8") << 8 << int(IndentStyleType::Spaces) << 3;
    QTest::newRow("tab_T4") << 4 << int(IndentStyleType::Tab) << 3;
    QTest::newRow("tab_T8") << 8 << int(IndentStyleType::Tab) << 5;
}

void TestQSyneditCpp::test_indent_style_editing_cross_width()
{
    QFETCH(int, tabSizeValue);
    QFETCH(int, indentTypeValue);
    QFETCH(int, indentWidthValue);

    const IndentStyleType type = static_cast<IndentStyleType>(indentTypeValue);
    const int width = indentWidthValue;
    auto levelStr = [&](int levels) {
        if (type == IndentStyleType::Spaces)
            return QString(levels * width, ' ');
        QString result;
        for (int i = 0; i < levels; ++i)
            result += QLatin1Char('\t');
        return result;
    };

    // 1) Autoindent on Return uses document indent style
    {
        clearContent();
        mEdit->setTabSize(tabSizeValue);
        mEdit->setIndentStyle(type, width);
        EditorOptions options = mDefaultOptions;
        options.setFlag(EditorOption::AutoIndent, true);
        options.setFlag(EditorOption::TabIndent, true);
        mEdit->setOptions(options);

        const QStringList initial{"if (a) {", levelStr(1) + "if (b) {", "}"};
        mEdit->loadContent(initial);
        mEdit->setCaretPos(CharPos{int(QString("if (a) {").length()), 0});
        QTest::keyPress(mEdit.get(), Qt::Key_Return);
        QCOMPARE(mEdit->lineText(1), levelStr(1));
        mEdit->undo();
        QCOMPARE(mEdit->content(), initial);

        mEdit->setCaretPos(CharPos{int(mEdit->lineText(1).length()), 1});
        QTest::keyPress(mEdit.get(), Qt::Key_Return);
        QCOMPARE(mEdit->lineText(2), levelStr(2));
        mEdit->undo();
        QCOMPARE(mEdit->content(), initial);
    }

    // 2) Tab key in body (canDoBlockIndent false): Spaces(x) completes to x column, Tab writes '\t'
    {
        clearContent();
        mEdit->setTabSize(tabSizeValue);
        mEdit->setIndentStyle(type, width);
        EditorOptions options = mDefaultOptions;
        options.setFlag(EditorOption::TabIndent, true);
        mEdit->setOptions(options);

        const QString prefix = QString::fromUtf8("\xe4\xb8\xad") + "a"; // logical column 3
        mEdit->loadContent(prefix + "z");
        mEdit->setCaretPos(CharPos{int(prefix.length()), 0});
        mEdit->processCommand(EditCommand::Tab);
        if (type == IndentStyleType::Spaces) {
            const int expectedSpaces = width - (3 % width);
            QCOMPARE(mEdit->lineText(0), prefix + QString(expectedSpaces, ' ') + "z");
            QCOMPARE(mEdit->caretPos().ch, int(prefix.length()) + expectedSpaces);
        } else {
            QCOMPARE(mEdit->lineText(0), prefix + "\t" + "z");
        }
        mEdit->undo();
        QCOMPARE(mEdit->lineText(0), prefix + "z");
    }

    // 3) Tab / ShiftTab block indent & unindent roundtrip with selection
    {
        clearContent();
        mEdit->setTabSize(tabSizeValue);
        mEdit->setIndentStyle(type, width);
        EditorOptions options = mDefaultOptions;
        options.setFlag(EditorOption::TabIndent, true);
        mEdit->setOptions(options);
        const QStringList original{"a", "b"};
        mEdit->loadContent(original);
        mEdit->setCaretAndSelection(CharPos{1, 1}, CharPos{0, 0}, CharPos{1, 1});
        mEdit->processCommand(EditCommand::Tab);
        QCOMPARE(mEdit->lineText(0), levelStr(1) + "a");
        QCOMPARE(mEdit->lineText(1), levelStr(1) + "b");
        mEdit->processCommand(EditCommand::ShiftTab);
        QCOMPARE(mEdit->content(), original);
    }

    // 4) Tab pixel display width stays governed by tabSize regardless of indent style
    {
        clearContent();
        mEdit->setTabSize(4);
        mEdit->setIndentStyle(IndentStyleType::Spaces, 3);
        mEdit->loadContent("\tfoo");
        const int glyphLeftBefore = mEdit->charToGlyphLeft(0, 1);
        mEdit->setIndentStyle(IndentStyleType::Tab, 3);
        QCOMPARE(mEdit->charToGlyphLeft(0, 1), glyphLeftBefore);
        mEdit->setTabSize(8);
        QVERIFY(mEdit->charToGlyphLeft(0, 1) != glyphLeftBefore);
        mEdit->setTabSize(4);
        QCOMPARE(mEdit->charToGlyphLeft(0, 1), glyphLeftBefore);
    }

    // 5) Backspace group deletion uses Spaces width x (Tab style deletes one space)
    {
        clearContent();
        mEdit->setTabSize(4);
        mEdit->setIndentStyle(IndentStyleType::Spaces, 3);
        const QString sixSpaces = QString(6, ' ');
        mEdit->loadContent(sixSpaces + "z");
        mEdit->setCaretPos(CharPos{6, 0});
        mEdit->processCommand(EditCommand::DeleteLastChar);
        QCOMPARE(mEdit->lineText(0), QString(3, ' ') + "z");

        mEdit->setIndentStyle(IndentStyleType::Tab, 3);
        mEdit->loadContent(sixSpaces + "z");
        mEdit->setCaretPos(CharPos{6, 0});
        mEdit->processCommand(EditCommand::DeleteLastChar);
        QCOMPARE(mEdit->lineText(0), QString(5, ' ') + "z");
    }
}

void TestQSyneditCpp::test_convert_indentation()
{
    auto runCase = [&](const QStringList &initial, IndentStyleType oldType, int oldWidth,
                      IndentStyleType newType, int newWidth, int tabSizeValue,
                      const QStringList &expected) {
        clearContent();
        mEdit->setReadOnly(false);
        mEdit->setTabSize(tabSizeValue);
        mEdit->setIndentStyle(oldType, oldWidth);
        mEdit->loadContent(initial);
        mEdit->setModified(false);
        mEdit->convertIndentation(newType, newWidth);
        QCOMPARE(mEdit->content(), expected);
        QCOMPARE(mEdit->indentType(), newType);
        QCOMPARE(mEdit->indentWidth(), newWidth);
        mEdit->undo();
        QCOMPARE(mEdit->content(), initial);
        mEdit->redo();
        QCOMPARE(mEdit->content(), expected);
        mEdit->setModified(false);
    };

    runCase({"if (a) {", "   f();", "      g();", "", "   ", "}"},
            IndentStyleType::Spaces, 3, IndentStyleType::Spaces, 4, 4,
            {"if (a) {", "    f();", "        g();", "", "   ", "}"});

    runCase({QString(4, ' ') + "a", QString(14, ' ') + "b"},
            IndentStyleType::Spaces, 4, IndentStyleType::Spaces, 2, 4,
            {QString(2, ' ') + "a", QString(8, ' ') + "b"});

    runCase({"\tfoo", "\t\tbar"},
            IndentStyleType::Tab, 4, IndentStyleType::Spaces, 3, 4,
            {QString(3, ' ') + "foo", QString(6, ' ') + "bar"});

    runCase({"    foo", "        bar"},
            IndentStyleType::Spaces, 4, IndentStyleType::Tab, 4, 4,
            {"\tfoo", "\t\tbar"});

    runCase({"    foo", "        bar"},
            IndentStyleType::Spaces, 4, IndentStyleType::Tab, 4, 8,
            {"\tfoo", "\t\tbar"});

    // No text change (all top-level lines): no modification, no extra undo item
    {
        clearContent();
        mEdit->loadContent({"a", "b"});
        mEdit->setIndentStyle(IndentStyleType::Spaces, 4);
        mEdit->setModified(false);
        const bool canUndoBefore = mEdit->canUndo();
        mEdit->convertIndentation(IndentStyleType::Spaces, 3);
        QCOMPARE(mEdit->content(), QStringList({"a", "b"}));
        QVERIFY(!mEdit->modified());
        QCOMPARE(mEdit->canUndo(), canUndoBefore);
        QCOMPARE(mEdit->indentWidth(), 3);
    }

    // CRLF newline type and read-only behavior
    {
        clearContent();
        mEdit->setTabSize(4);
        mEdit->setNewlineType(NewlineType::Windows);
        mEdit->loadContent("    a\r\n        b");
        mEdit->setIndentStyle(IndentStyleType::Spaces, 4);
        mEdit->setModified(false);
        mEdit->setReadOnly(true);
        mEdit->convertIndentation(IndentStyleType::Tab, 4);
        QCOMPARE(mEdit->content(), QStringList({"    a", "        b"}));
        QVERIFY(!mEdit->modified());
        mEdit->setReadOnly(false);
        mEdit->convertIndentation(IndentStyleType::Tab, 4);
        QCOMPARE(mEdit->getNewlineType(), NewlineType::Windows);
        QCOMPARE(mEdit->content(), QStringList({"\ta", "\t\tb"}));
        QVERIFY(mEdit->modified());
    }
}

void TestQSyneditCpp::test_shared_document_indent_style()
{
    PDocument doc = std::make_shared<Document>();
    QSynEdit view1;
    QSynEdit view2;
    view1.setDocument(doc);
    view2.setDocument(doc);
    view2.setTabSize(8);
    QSignalSpy spy1(&view1, &QSynEdit::indentStyleChanged);
    QSignalSpy spy2(&view2, &QSynEdit::indentStyleChanged);

    view1.setIndentStyle(IndentStyleType::Spaces, 3);
    QCOMPARE(view2.indentType(), IndentStyleType::Spaces);
    QCOMPARE(view2.indentWidth(), 3);
    QVERIFY(spy1.count() >= 1);
    QVERIFY(spy2.count() >= 1);
    QCOMPARE(view2.indentStepWidth(), 3);
    QCOMPARE(view2.tabSize(), 8);

    view2.setIndentStyle(IndentStyleType::Tab, 2);
    QCOMPARE(view1.indentType(), IndentStyleType::Tab);
    QCOMPARE(view1.indentStepWidth(), 4);
}

}
