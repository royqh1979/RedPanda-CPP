#ifndef TEST_CODE_FORMATTER_H
#define TEST_CODE_FORMATTER_H

#include <QObject>

class TestCodeFormatter : public QObject
{
    Q_OBJECT
private slots:
    void test_preserve_default_basic();
    void test_attach_preset_blocks_and_else();
    void test_allman_preset_blocks();
    void test_init_lists_lambdas_and_pointers();
    void test_for_semicolons_preprocessor_and_comments();
    void test_unbraced_control_body_indent();
    void test_tokens_incomplete_line_untouched();
    void test_line_range_only_changes_selected_lines();
    void test_column_reflow();
    void test_semantic_hints_braces_and_types();
    void test_pointer_decl_vs_multiplication_semantic_hints();
    void test_syntax_error_and_missing_include_fallback();
    void test_partial_and_wrong_hints_keep_token_invariants();
    void test_real_parser_hints_with_missing_header_and_errors();
    void test_apply_indent_settings_mapping();
    void test_compress_blank_lines_option();
    void test_after_definition_blank_rules_each_category();
    void test_blank_rules_edge_cases_and_cross_presets();
    void test_reference_and_param_disambiguation();
    void test_parser_prototype_vs_variable_init();
    void test_expr_eval_type_hints_qualifiers_and_static_vars();

    void test_short_and_special_rules_exact();
    void test_short_and_special_cross_combination_invariants();

    void test_authoritative_preset_values();
    void test_official_style_examples();
    void test_enum_and_assign_alignment_edge_cases();
    void test_new_spacing_pp_access_and_wrap_options();

    void test_space_modes_keep_add_remove();
    void test_cross_preset_invariants_and_idempotence();
};

#endif // TEST_CODE_FORMATTER_H
