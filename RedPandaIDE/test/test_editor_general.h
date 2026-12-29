#ifndef TEST_EDITOR_GENERAL_H
#define TEST_EDITOR_GENERAL_H

#include "test_editor_base.h"

class TestEditorGeneral : public TestEditorBase
{
    Q_OBJECT
private slots:
    void cleanup();
    void test_syntax_check_target_editor();
    void test_hard_define_statement_visibility_and_hint();
    void test_predefined_func_hint();
    void test_hide_stops_parsing_and_allows_reparse_after_show();
    void test_auto_backup_lifecycle();
    void test_auto_backup_disabled_and_read_only();
    void test_auto_backup_throttles_recent_changes();
    void test_copy_mime_data_selection();
    void test_copy_mime_data_plain_text();
    void test_export_files();
    void test_export_semantic_highlight();
    void test_completion_after_member_operator();
    void test_completion_after_using_includes_namespaces();
    void test_completion_using_declaration_member_operator();
    void test_completion_using_namespace_member_operator();
    void test_completion_context_analysis();
    void test_completion_literal_operator_suffix();
    void test_completion_after_type_is_suppressed();
    void test_parser_hint_resolved_call_signature();
    void test_completion_of_cplusplus_macro_after_ifdef();
#ifdef REDPANDA_PARSER_STDLIB_TEST
    void test_parser_hint_standard_library_remove();
    void test_parser_hint_standard_library_nested_return_type();
    void test_parser_hint_unqualified_std_remove_data();
    void test_parser_hint_unqualified_std_remove();
    void test_completion_using_string_member();
    void test_completion_confirm_abort_from_standard_library();
    void test_completion_confirm_const_noarg_function();
#endif
    void test_completion_usage_count_increments_persistent_value();
    void test_semantic_export_profile();
    void test_load_file_skips_duplicate_reparse();
    void test_blank_line_indent_guide_settings();
    void test_default_indent_style_settings();
};

#endif // TEST_EDITOR_GENERAL_H
