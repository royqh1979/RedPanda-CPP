/*
 * Copyright (C) 2026 Roy Qu (royqh1979@gmail.com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */
#ifndef TEST_UNIFIEDDIRECTIVEPIPELINE_H
#define TEST_UNIFIEDDIRECTIVEPIPELINE_H

#include <QObject>

class TestUnifiedDirectivePipeline : public QObject
{
    Q_OBJECT
private slots:
    void test_structured_define_undef_and_layout();
    void test_header_name_angle_space_and_quote();
    void test_include_macro_operand_and_resume();
    void test_multiline_include_boundaries();
    void test_conditional_branches_and_elifdef();
    void test_inactive_nested_directives_and_layout();
    void test_inactive_splice_and_directive_skip();
    void test_include_guards_and_pragma_once();
    void test_include_next_and_has_include();
    void test_compatibility_filter_and_pairing();
    void test_directive_end_skip_and_inactive_noncond_skip();
    void test_first_only_operand_directives_skip_tail();
    void test_multiline_comment_in_directive_matches_gcc();
    void test_directive_operands_not_extension_filtered();
    void test_code_extension_filter_rollback();
    void test_cross_file_and_file_end_pairs();
    void test_freeze_has_no_generation_side_effects();
    void test_replay_hit_omits_subtree_and_restores_define();
    void test_replay_into_fresh_session();
    void test_repeated_unprotected_replay_data();
    void test_repeated_unprotected_replay();
    void test_replay_restart_discards_unfrozen_batch();
    void test_replay_unmatched_pair_file_end();
    void test_event_counts_skip_scan_invalidate();
    void test_layout_contract_view();
    void test_cancel_and_resource_limits();
    void test_replay_stream_isolation();
    void test_existing_golden_matrix();
};

#endif // TEST_UNIFIEDDIRECTIVEPIPELINE_H
