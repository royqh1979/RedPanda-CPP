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
#ifndef TEST_MACROENGINE_H
#define TEST_MACROENGINE_H

#include <QObject>

class TestMacroEngine : public QObject
{
    Q_OBJECT
private slots:
    void test_macro_expansion_keyword_field_invariant();
    void test_define_parameter_cells();
    void test_compile_replacement_entries();
    void test_object_function_empty_and_word_boundaries();
    void test_object_replacement_reuse_positions_and_paint();
    void test_rescan_and_no_expand();
    void test_multiline_invocation();
    void test_stringize_whitespace_collapse();
    void test_stringize_escaping();
    void test_paste_and_rescan();
    void test_paste_edges_chain_and_invalid();
    void test_varargs_gnu_and_va_opt();
    void test_argument_collection_and_mismatch();
    void test_argument_preexpansion_counts();
    void test_lookup_counts_and_define_lifetime();
    void test_precomputed_hash_index_lookup();
    void test_condition_token_stream();
    void test_condition_short_circuit_and_characters();
    void test_condition_builtins();
};

#endif // TEST_MACROENGINE_H
