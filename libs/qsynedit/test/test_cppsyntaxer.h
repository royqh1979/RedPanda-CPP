#ifndef TESTCPPSYNTAXER_H
#define TESTCPPSYNTAXER_H

#include <QObject>
#include "qsynedit/syntaxer/cpp.h"

class TestCppSyntaxer : public QObject
{
    Q_OBJECT
public:
    explicit TestCppSyntaxer(QObject *parent = nullptr);
private slots:
    void test_integer_literal1();
    void test_identifier_code_point_lengths();
    void test_integer_literal2();
    void test_integer_literal3();

    void test_float_literal1();

    void test_string_literal1();
    void test_string_literal2();
    void test_string_literal3();
    void test_escape_sequence_tokens();
    void test_string_space_and_escape_states();
    void test_format_specifier_tokens();
    void test_format_specifier_invalid_tokens();

    void test_rawstring_literal1();
    void test_rawstring_literal2();
    void test_rawstring_literal3();
    void test_rawstring_literal4();

    void test_backslash_at_line_end1();

    void test_cpp_style_comments();
    void test_ansi_c_comments();
    void test_block_comment_fold_events();
    void test_block_comment_fold_ignores_non_comments();
    void test_directives_and_identifier_classification();

#ifdef QSYNEDIT_PROFILE_TESTS
    void test_profile_file();
#endif
    void test_create_instance_copies_settings();
    void test_get_token_len_contract();
    void test_keyword_slice_lookup_variants();
    void test_line_state_flags();
private:
    QSynedit::CppSyntaxer mSyntaxer;

};

#endif // TESTCPPSYNTAXER_H
