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
    void test_words_and_punct();
    void test_unicode_and_dollar_identifiers();
    void test_space_before_flags();
    void test_numbers();
    void test_strings();
    void test_char_literals();
    void test_unterminated_string();
    void test_sharp_tokens();
    void test_raw_string_single_line();
    void test_raw_string_delimiter();
    void test_raw_string_multiline();
    void test_raw_string_ill_formed();
    void test_end_of_line_markers();
    void test_empty_and_whitespace_only_lines();
    void test_exact_whitespace();
    void test_number_exponents_and_separators();
    void test_identifiers_and_punctuation();
    void test_multi_character_operators();
    void test_unterminated_escape();
    void test_raw_string_prefixes_and_delimiter_validation();
    void test_raw_string_empty_and_unterminated();
    void test_start_position_and_line_text();
    void test_prefix_before();
    void test_location_materialization();
    void test_end_of_input_is_stable_and_predicates();
    void test_split_macro_params();
    void test_compile_replacement_list();
private:
    // tokenize all input and return "kind:text" pairs for comparison
    static QStringList dumpTokens(const QStringList& lines);
    static QString dumpToken(const PpToken& token);
    static QStringList dumpRepl(const ReplTokenList& entries);
};

#endif // TEST_PPTOKEN_H
