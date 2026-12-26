#ifndef TEST_UNIFIEDSOURCECURSOR_H
#define TEST_UNIFIEDSOURCECURSOR_H

#include <QObject>

class TestUnifiedSourceCursor : public QObject
{
    Q_OBJECT
private slots:
    void test_backslashes_resource();
    void test_comments_resource();
    void test_last_line_backslash();
    void test_block_comment_splice_layout();
    void test_raw_prefix_after_identifier();
    void test_unicode_and_udl();
    void test_strings_and_unterminated_string();
    void test_sharp_tokens();
    void test_raw_delimiter_validation();
    void test_exact_whitespace_and_empty_lines();
    void test_pp_numbers();
    void test_operators();
    void test_unterminated_escapes();
    void test_raw_empty_multiline_unterminated();
    void test_start_position();
    void test_utf16_positions_after_literals();
    void test_stop_requested();
    void test_skip_logical_line_peek_and_idempotent();
    void test_multiline_comment_keeps_logical_line();
};

#endif // TEST_UNIFIEDSOURCECURSOR_H
