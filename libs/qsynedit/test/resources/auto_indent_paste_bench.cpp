#include <QApplication>
#include <QElapsedTimer>
#include <cstdio>
#include <memory>
#include <vector>
#include <algorithm>
#include "qsynedit/qsynedit.h"
#include "qsynedit/syntaxer/cpp.h"
#include "qsynedit/formatter/cppformatter.h"

using namespace QSynedit;

class TimingFormatter : public CppFormatter
{
public:
    long long calcCalls = 0;
    long long calcNs = 0;

    void resetStats() { calcCalls = calcNs = 0; }

    int calcIndentSpaces(int line, const QString &lineText, bool addIndent,
                         const QSynEdit *editor, IndentCalcCache *cache = nullptr) override
    {
        QElapsedTimer t;
        t.start();
        int r = CppFormatter::calcIndentSpaces(line, lineText, addIndent, editor, cache);
        calcNs += t.nsecsElapsed();
        calcCalls++;
        return r;
    }

    ProgrammingLanguage supportLanguage() override { return CppFormatter::supportLanguage(); }
};

static void runCase(const char *tag, const QString &blockText, bool autoInd)
{
    std::vector<double> tot, calc;
    for (int r = 0; r < 9; ++r) {
        QSynEdit edit;
        auto tf = std::make_shared<TimingFormatter>();
        edit.setOptions(QSynedit::EditorOption::GroupUndo
                        | (autoInd ? QSynedit::EditorOption::AutoIndent : QSynedit::EditorOption(0)));
        edit.setSyntaxer(std::make_shared<CppSyntaxer>());
        edit.setFormatter(tf);
        edit.setTabSize(4);
        edit.loadContent(QStringList{QStringLiteral("void target() {"), QStringLiteral("    int base = 0;"), QStringLiteral("}")});
        edit.setCaretPos(CharPos{0, 2});
        tf->resetStats();
        QElapsedTimer t;
        t.start();
        edit.setSelText(blockText);
        tot.push_back(t.nsecsElapsed() / 1000.0);
        calc.push_back(tf->calcNs / 1000.0);
    }
    std::sort(tot.begin(), tot.end());
    std::sort(calc.begin(), calc.end());
    printf("SCALE %-14s ai=%d medTotal_us=%8.1f medCalcSum_us=%8.1f\n",
           tag, (int)autoInd, tot[tot.size()/2], calc[calc.size()/2]);
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    for (int n : {100, 200, 400, 800}) {
        QString h, code, mixed;
        for (int i = 0; i < n; ++i) {
            if (i) { h.append(QChar(10)); code.append(QChar(10)); mixed.append(QChar(10)); }
            h += QStringLiteral("#define MACRO_ITEM_") + QString::number(i) + QStringLiteral(" 1");
            code += QStringLiteral("int value_") + QString::number(i) + QStringLiteral(" = ") + QString::number(i) + QStringLiteral(";");
            if (i % 5 == 0)
                mixed += QStringLiteral("#define MIX_") + QString::number(i);
            else if (i % 5 == 1)
                mixed += QStringLiteral("    ");
            else
                mixed += QStringLiteral("int mixed_") + QString::number(i) + QStringLiteral(" = 1;");
        }
        char tagBuf[32];
        snprintf(tagBuf, sizeof(tagBuf), "hash%d", n);
        runCase(tagBuf, h, true);
        runCase(tagBuf, h, false);
        snprintf(tagBuf, sizeof(tagBuf), "code%d", n);
        runCase(tagBuf, code, true);
        snprintf(tagBuf, sizeof(tagBuf), "mixed%d", n);
        runCase(tagBuf, mixed, true);
    }
    return 0;
}
