#ifndef TEST_EDITOR_MANAGER_REPARSE_H
#define TEST_EDITOR_MANAGER_REPARSE_H

#include "test_editor_base.h"
#include "src/parser/cppparser.h"
#include <QSplitter>
#include <QTabWidget>

class CodeCompletionSettings;
class EditorManager;
class QSignalSpy;

class TestEditorManagerReparse : public TestEditorBase
{
    Q_OBJECT
private slots:
    void init();
    void cleanup();
    void test_shared_parser_switches_editors();
    void test_split_panels_use_their_own_parsers();
    void test_batch_update_reparses_only_final_editor();
    void test_auto_reparse_switch_blocks_all_reparse_paths();
    void test_reformat_and_save_reparse_once_without_switch();
    void test_reformat_with_missing_header_and_syntax_errors();
    void test_reformat_selection_only_formats_selected_lines();
    void test_auto_format_line_on_enter_and_policy();
    void test_auto_format_on_paste_and_policy();
    void test_paste_auto_indent_and_column_paste();
    void test_reformat_selection_edges_and_reparse();
    void test_enter_and_paste_actions_are_independent();
    void test_enter_auto_format_eval_type_hints_unparsed();

    void test_special_char_and_drop_scenarios();
    void test_multi_line_modified_auto_reparse_frequency();
    void test_trim_trailing_spaces_no_reparse();
    void test_begin_update_restores_saved_auto_reparse_states();
    void test_new_editor_assigns_panel_shared_parser();
    void test_open_files_parses_only_final_editor_once();
    void test_open_files_requests_layout_focus_and_parse_once();
    void test_open_files_requests_already_open_and_default_target();
    void test_open_files_requests_split_panels_readonly_and_parse_once();
    void test_open_file_activation_and_single_file_reparse_counts();
    void test_open_file_hidden_panel_parses_when_shown();
    void test_refresh_non_project_parsers_reset_and_show_reparse();
    void test_set_file_type_swaps_parser_via_manager_once();
    void test_update_parser_for_editor_only_on_change();
    void test_refresh_analysis_respects_individual_toggles();

    void test_new_editor_default_indent_style();

private:
    Editor *addEditor(const QString &fileName, const QStringList &content,
                      QTabWidget *page, const PCppParser &parser);
    void showAndWait(Editor *editor, const PCppParser &parser,
                     QSignalSpy &finished, int expectedCount, const QString &symbol);

    QTabWidget mLeftTabs;
    QTabWidget mRightTabs;
    QSplitter mSplitter;
    QWidget mPanel;
    EditorManager *mManager = nullptr;
    CodeCompletionSettings *mCompletionSettings = nullptr;
    bool mSavedStubShareParser = false;
    bool mSavedStubCompletionEnabled = false;
};

#endif // TEST_EDITOR_MANAGER_REPARSE_H
