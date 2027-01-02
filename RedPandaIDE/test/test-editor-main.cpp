#include <QTest>
#include <QGuiApplication>
#include "test_cppexpressionextractor.h"
#include "test_codeformatter.h"
#include "test_editor_symbol_completion.h"
#include "test_editor_display.h"
#include "test_editor_general.h"
#include "test_editor_auto_save.h"
#include "test_editor_manager_reparse.h"

int main(int argc, char *argv[]) {
    int status = 0;
    QTest::setMainSourcePath(__FILE__, QT_TESTCASE_BUILDDIR); // Optional: for source path resolution

    QApplication app(argc,argv);
    QString suite = "all";
    QVector<char *> qtArgs;
    qtArgs.push_back(argv[0]);
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == "--suite") {
            if (i + 1 >= argc) {
                qWarning("--suite requires a name");
                return 2;
            }
            suite = QString::fromLocal8Bit(argv[++i]);
        } else if (arg.startsWith("--suite=")) {
            suite = arg.mid(QString("--suite=").size());
        } else {
            qtArgs.push_back(argv[i]);
        }
    }
    argc = qtArgs.length();
    argv = qtArgs.data();

    {
        TestCodeFormatter tc;
        if (suite == "all" || suite == tc.metaObject()->className())
            status |= QTest::qExec(&tc, argc, argv);
    }
    {
        TestCppExpressionExtractor tc;
        if (suite == "all" || suite == tc.metaObject()->className())
            status |= QTest::qExec(&tc, argc, argv);
    }
    {
        TestEditorSymbolCompletion tc;
        if (suite == "all" || suite == tc.metaObject()->className())
            status |= QTest::qExec(&tc, argc, argv);
    }
    {
        TestEditorDisplay tc;
        if (suite == "all" || suite == tc.metaObject()->className())
            status |= QTest::qExec(&tc, argc, argv);
    }
    {
        TestEditorGeneral tc;
        if (suite == "all" || suite == tc.metaObject()->className())
            status |= QTest::qExec(&tc, argc, argv);
    }
    {
        TestEditorManagerAutoSave tc;
        if (suite == "all" || suite == tc.metaObject()->className())
            status |= QTest::qExec(&tc, argc, argv);
    }
    {
        TestEditorManagerReparse tc;
        if (suite == "all" || suite == tc.metaObject()->className())
            status |= QTest::qExec(&tc, argc, argv);
    }

    return status;
}
