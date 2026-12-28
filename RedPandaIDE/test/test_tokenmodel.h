#ifndef TEST_TOKENMODEL_H
#define TEST_TOKENMODEL_H

#include <QObject>

class TestTokenModel : public QObject
{
    Q_OBJECT
private slots:
    void test_snapshot_kind_diff_and_code_filter();
    void test_source_text_ownership();
    void test_token_list_and_file_end();
    void test_cursor_consume_and_checkpoint();
    void test_greater_split_checkpoint_and_range();
    void test_balanced_and_mismatched_pairs();
    void test_unmatched_pairs_use_file_end();
    void test_boundary_pairing_and_cursor_stop();
    void test_boundary_metadata_and_whitespace_uniqueness();
    void test_string_view_hash_map();
    void test_string_view_hash_map_growing();
    void test_string_view_hash_map_stable_slots();
    void test_cpp_keyword_table_and_token_field();
};

#endif // TEST_TOKENMODEL_H
