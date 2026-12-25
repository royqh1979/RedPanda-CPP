#ifndef TEST_PPTOKEN_H
#define TEST_PPTOKEN_H
#include <QObject>
#include <QStringList>
#include "src/parser/pptoken.h"

class TestPpTokenizer: public QObject
{
    Q_OBJECT
public:
    TestPpTokenizer(QObject *parent=nullptr);
private slots:
    void test_split_macro_params();
    void test_compile_replacement_list();
private:
    // tokenize all input and return "kind:text" pairs for comparison
    static QStringList dumpRepl(const ReplTokenList& entries);
};

#endif // TEST_PPTOKEN_H
