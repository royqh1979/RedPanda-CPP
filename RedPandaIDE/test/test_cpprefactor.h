#ifndef TEST_CPPREFACTOR_H
#define TEST_CPPREFACTOR_H

#include <QObject>
#include "src/refactor/cpprefactor.h"
#include "src/colorscheme.h"
#include "src/settings.h"

class TestCppRefactor : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void cleanupTestCase();
    void init();
    void test_find_occurrences_current_file();
    void test_find_occurrences_excludes_inactive_preprocessor_lines();
    void test_find_occurrences_same_line_distinct_declarations();
    void test_find_occurrences_comments_strings_and_adjacent_tokens();
    void test_find_occurrences_project_macro_branch_and_shared_header();
    void test_find_occurrences_project_dense_references_dedup_order();
    void test_find_occurrences_project_disk_without_provider();
    void test_rename_unopened_files_preserves_encoding_and_newlines();
    void test_rename_unopened_legacy_encoding_and_project_default();
    void test_rename_fails_on_undetermined_file_encoding();
    void test_rename_c_parameter_device_demo();
    void test_rename_parameters_positions_and_multiline();
    void test_rename_scopes_same_name_boundaries();
    void test_rename_brace_line_scope_boundaries();
    void test_rename_member_access_and_access_levels();
    void test_rename_cursor_column_boundaries();
    void test_rename_overloads_and_ctor_dtor_positions();
    void test_rename_operator_parameters_and_rejections();
    void test_rename_destructor_rejected_and_ctor_class_family();
    void test_rename_complex_realistic_scenario();
    void test_rename_control_statement_variables();
    void test_keyword_cleanup_regressions();
    void test_find_occurrences_project_unsaved_content();
    void test_find_occurrences_project_shared_occurrences();
    void test_find_occurrences_project_repeated_external_declarations();
    void test_find_occurrences_project_overloads_and_scopes();
    void test_find_occurrences_project_kind_and_linkage();
    void test_find_occurrences_project_local_extern_and_const();
    void test_same_name_isolation_across_scopes();
    void test_rename_rejects_project_external_declaration();
    void test_rename_rejects_project_external_reference();
    void test_rename_same_class_defined_in_multiple_tus();
    void test_rename_project_open_editor_undo_and_stale();
    void test_rename_project_after_tu_macro_replay_mismatch();
    void test_rename_project_after_partial_occurrence_replay();
    void test_rename_project_after_include_order_replay_mismatch();
    void test_rename_class_constructor_destructor();
    void test_rename_elaborated_struct_type();
    void test_rename_cpp_named_struct_typedef_project();
    void test_rename_c_struct_tag_preserves_typedef();
    void test_rename_c_typedef_preserves_struct_tag();
    void test_rename_anonymous_typedef_pointer_alias();
    void test_rename_overload_subset();
    void test_rename_overload_name_conflict_uses_signature();
    void test_rename_name_conflict_checks_all_targets();
    void test_rename_overrides_both_directions();
    void test_rename_template_specializations();
    void test_rename_partial_template_specialization();
    void test_rename_visibility_and_using_declaration();
    void test_rename_namespace_alias_and_enum();
    void test_rename_type_alias_preserves_target();
    void test_rename_member_through_alias_preserves_alias();
    void test_rename_local_lambda_and_structured_binding();
    void test_rename_undefined_local_conflict_and_scope();
    void test_rename_invalid_and_cross_file();
    void test_rename_dollar_and_unicode_identifier();
    void test_rename_prepare_apply_and_stale_content();
    void test_rename_undo_redo();
    void test_rename_scope_boundary_and_prototype_cases();
    void test_rename_switch_suppresses_reparse();
    void test_rename_unit_unopened_editor_safe();
    void test_find_occurrences_class_family_from_dtor_and_ctors();
    void test_find_occurrences_nonvirtual_overloads_at_all_sites();
    void test_rename_nonvirtual_hiding_isolated();
    void test_internal_linkage_shared_header_across_tus();
    void test_refactor_parser_lock_released_on_paths();
    void test_symbol_at_cursor_and_virtual_chain_modes();

private:
    std::shared_ptr<Editor> makeEditor(const QString &fileName);
    void setProjectFiles(const QStringList &fileNames);
    int contentVersion(const QString &fileName);

private:
    std::unique_ptr<Settings> mSettings;
    std::unique_ptr<ColorManager> mColorManager;
    std::shared_ptr<IconsManager> mIconsManager;
    PCppParser mParser;
    QHash<QString, QStringList> mFiles;
    QHash<QString, QStringList> mVersionedContents;
    QHash<QString, int> mContentVersions;
    QString mMainFile;
    std::shared_ptr<Project> mProject;
};

#endif // TEST_CPPREFACTOR_H
