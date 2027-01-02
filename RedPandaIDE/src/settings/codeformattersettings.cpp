/*
 * Copyright (C) 2020-2026 Roy Qu (royqh1979@gmail.com)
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
#include "codeformattersettings.h"

using namespace CodeFormat;

namespace {
const char *const kAfterBlankKeys[int(DefBlankCategory::Count)] = {
    "format_after_blank_function",
    "format_after_blank_type",
    "format_after_blank_namespace",
    "format_after_blank_extern"
};
}

CodeFormatterSettings::CodeFormatterSettings(SettingsPersistor *persistor):
    BaseSettings{persistor, SETTING_CODE_FORMATTER},
    mOptions(FormatOptions::defaults())
{
}

void CodeFormatterSettings::doLoad()
{
    mOptions = FormatOptions::defaults();
    if (intValue("format_version", 0) < 1) {
        // One-time migration from legacy astyle settings
        const int braceStyle = intValue("brace_style", -1);
        switch (braceStyle) {
        case 0: mOptions = FormatOptions::defaults(); break; // preserve braces (NONE_MODE)
        case 1: mOptions = FormatOptions::presetAllman(); break;
        case 2: mOptions = FormatOptions::presetAttach(); break; // Java/Attach
        case 3: mOptions = FormatOptions::presetLinux(); break;  // kr -> LINUX_MODE
        case 4: mOptions = FormatOptions::presetStroustrup(); break;
        case 5: // whitesmith -> closest brace-break fallback
        case 6: mOptions = FormatOptions::presetAllman(); break; // vtk
        case 7: mOptions = FormatOptions::presetAttach(); break; // ratliff
        case 8: mOptions = FormatOptions::presetAllman(); break; // gnu brace positions
        case 9: mOptions = FormatOptions::presetLinux(); break;
        case 10: mOptions = FormatOptions::presetLinux(); break; // horstmann -> Linux
        case 11: mOptions = FormatOptions::presetLinux(); break; // 1tbs (add-braces not supported)
        case 12: mOptions = FormatOptions::presetGoogle(); break;
        case 13: mOptions = FormatOptions::presetMozilla(); break;
        case 14: mOptions = FormatOptions::presetWebKit(); break;
        case 15: mOptions = FormatOptions::presetLinux(); break; // pico
        case 16: mOptions = FormatOptions::presetAttach(); break; // lisp
        default: mOptions = FormatOptions::defaults(); break;
        }
        mOptions.presetName = QStringLiteral("Custom");

        mOptions.indentNamespaces = boolValue("indent_namespaces", mOptions.indentNamespaces);
        mOptions.indentSwitchCase = boolValue("indent_cases", mOptions.indentSwitchCase);
        mOptions.accessModifierIndent = boolValue("indent_modifiers", false) ? 4 : 0;
        const int pa = intValue("align_pointer_style", 0);
        if (pa == 1) mOptions.pointerAlignment = PointerAlign::LeftStar;
        else if (pa == 2) mOptions.pointerAlignment = PointerAlign::MiddleStar;
        else if (pa == 3) mOptions.pointerAlignment = PointerAlign::RightStar;
        if (boolValue("break_max_code_length", false))
            mOptions.columnLimit = intValue("max_code_length", mOptions.columnLimit);
        return;
    }

    mOptions.presetName = stringValue("format_preset", mOptions.presetName);
    mOptions.preserveBraces = boolValue("format_preserve_braces", mOptions.preserveBraces);
    mOptions.braceWrap.function = static_cast<BraceWrap>(intValue("format_wrap_function", int(mOptions.braceWrap.function)));
    mOptions.braceWrap.control = static_cast<BraceWrap>(intValue("format_wrap_control", int(mOptions.braceWrap.control)));
    mOptions.braceWrap.namespace_ = static_cast<BraceWrap>(intValue("format_wrap_ns", int(mOptions.braceWrap.namespace_)));
    mOptions.braceWrap.extern_ = static_cast<BraceWrap>(intValue("format_wrap_extern", int(mOptions.braceWrap.extern_)));
    mOptions.braceWrap.class_ = static_cast<BraceWrap>(intValue("format_wrap_class", int(mOptions.braceWrap.class_)));
    mOptions.braceWrap.enum_ = static_cast<BraceWrap>(intValue("format_wrap_enum", int(mOptions.braceWrap.enum_)));
    mOptions.braceWrap.else_ = static_cast<BraceWrap>(intValue("format_wrap_else", int(mOptions.braceWrap.else_)));
    mOptions.braceWrap.catch_ = static_cast<BraceWrap>(intValue("format_wrap_catch", int(mOptions.braceWrap.catch_)));
    mOptions.indentFromEditor = boolValue("format_indent_from_editor", mOptions.indentFromEditor);
    mOptions.alignAfterOpenBracket = boolValue("format_align_after_paren", mOptions.alignAfterOpenBracket);
    mOptions.alignConsecutiveAssignments = boolValue("format_align_consecutive_assignments", false);
    mOptions.accessModifierIndent = qBound(0, intValue("format_access_indent_cols",
                boolValue("format_indent_access", false) ? mOptions.indentWidth : 0), 64);
    mOptions.indentNamespaces = boolValue("format_indent_ns", mOptions.indentNamespaces);
    mOptions.indentClasses = boolValue("format_indent_class", mOptions.indentClasses);
    mOptions.indentSwitchCase = boolValue("format_indent_case", mOptions.indentSwitchCase);
    mOptions.preprocessorIndent = static_cast<PreprocessorIndentMode>(qBound(0,
                intValue("format_pp_indent", boolValue("format_indent_pp", false) ? 1 : 0), 3));
    mOptions.columnLimit = qBound(0, intValue("format_column_limit", mOptions.columnLimit), 500);
    mOptions.reflowMode = static_cast<ReflowMode>(intValue("format_reflow_mode", int(mOptions.reflowMode)));
    mOptions.pointerAlignment = static_cast<PointerAlign>(intValue("format_pointer_align", int(mOptions.pointerAlignment)));
    auto loadSpaceMode = [this](const char *key, const char *legacyBoolKey, SpaceMode defMode) -> SpaceMode {
        const int v = intValue(key, -1);
        if (v >= 0 && v <= int(SpaceMode::NoSpace))
            return static_cast<SpaceMode>(v);
        if (legacyBoolKey) {
            const bool b = boolValue(legacyBoolKey, defMode == SpaceMode::Space);
            return b ? SpaceMode::Space : SpaceMode::NoSpace;
        }
        return defMode;
    };
    mOptions.spaceBeforeParenControl = loadSpaceMode("format_space_mode_paren_control",
            "format_space_before_paren", mOptions.spaceBeforeParenControl);
    mOptions.spaceInsideParens = loadSpaceMode("format_space_mode_in_parens",
            "format_space_in_parens", mOptions.spaceInsideParens);
    mOptions.spaceBeforeInitListBrace = loadSpaceMode("format_space_mode_init_brace",
            "format_space_before_init", mOptions.spaceBeforeInitListBrace);
    mOptions.spaceAroundBinaryOps = loadSpaceMode("format_space_mode_binary_ops",
            nullptr, mOptions.spaceAroundBinaryOps);
    mOptions.spaceAfterComma = loadSpaceMode("format_space_mode_comma_after",
            nullptr, mOptions.spaceAfterComma);
    mOptions.spaceInsideInitBrace = loadSpaceMode("format_space_mode_in_init_brace",
            nullptr, mOptions.spaceInsideInitBrace);
    mOptions.breakBeforeBinaryOperators = boolValue("format_break_before_binary_ops",
            mOptions.breakBeforeBinaryOperators);
    mOptions.shortBlockRule = static_cast<ShortLineRule>(qBound(0, intValue("format_short_block_rule",
                boolValue("format_keep_one_line_blocks", false) ? 0 : 1), 2));
    mOptions.shortFunctionRule = static_cast<ShortLineRule>(qBound(0, intValue("format_short_function_rule", 0), 2));
    mOptions.shortStatementRule = static_cast<ShortStatementRule>(qBound(0, intValue("format_short_stmt_rule",
                boolValue("format_keep_one_line_stmts", true) ? 0 : 1), 3));
    mOptions.ctorInitBreak = static_cast<CtorInitBreak>(qBound(0, intValue("format_ctor_init_break", 0), 3));
    mOptions.breakAfterReturnType = boolValue("format_break_after_return_type", false);
    mOptions.accessBlankBefore = static_cast<AccessBlankBefore>(qBound(0, intValue("format_access_blank_before", 0), 2));
    mOptions.useParserSemantics = boolValue("format_use_parser_semantics", mOptions.useParserSemantics);
    mOptions.compressBlankLines = boolValue("format_compress_blank_lines", mOptions.compressBlankLines);
    mOptions.maxBlankLines = qBound(1, intValue("format_max_blank_lines", mOptions.maxBlankLines), 10);
    for (int i = 0; i < int(DefBlankCategory::Count); ++i) {
        const int m = qBound(0, intValue(kAfterBlankKeys[i], int(mOptions.afterDefBlank[size_t(i)])), 2);
        mOptions.afterDefBlank[size_t(i)] = static_cast<AfterDefBlankMode>(m);
    }
}

void CodeFormatterSettings::doSave()
{
    saveValue("format_version", 1);
    saveValue("format_preset", mOptions.presetName);
    saveValue("format_preserve_braces", mOptions.preserveBraces);
    saveValue("format_wrap_function", int(mOptions.braceWrap.function));
    saveValue("format_wrap_control", int(mOptions.braceWrap.control));
    saveValue("format_wrap_ns", int(mOptions.braceWrap.namespace_));
    saveValue("format_wrap_extern", int(mOptions.braceWrap.extern_));
    saveValue("format_wrap_class", int(mOptions.braceWrap.class_));
    saveValue("format_wrap_enum", int(mOptions.braceWrap.enum_));
    saveValue("format_wrap_else", int(mOptions.braceWrap.else_));
    saveValue("format_wrap_catch", int(mOptions.braceWrap.catch_));
    saveValue("format_indent_from_editor", mOptions.indentFromEditor);
    saveValue("format_align_after_paren", mOptions.alignAfterOpenBracket);
    saveValue("format_align_consecutive_assignments", mOptions.alignConsecutiveAssignments);
    saveValue("format_access_indent_cols", mOptions.accessModifierIndent);
    saveValue("format_indent_ns", mOptions.indentNamespaces);
    saveValue("format_indent_class", mOptions.indentClasses);
    saveValue("format_indent_case", mOptions.indentSwitchCase);
    saveValue("format_pp_indent", int(mOptions.preprocessorIndent));
    saveValue("format_column_limit", mOptions.columnLimit);
    saveValue("format_reflow_mode", int(mOptions.reflowMode));
    saveValue("format_pointer_align", int(mOptions.pointerAlignment));
    saveValue("format_space_mode_paren_control", int(mOptions.spaceBeforeParenControl));
    saveValue("format_space_mode_in_parens", int(mOptions.spaceInsideParens));
    saveValue("format_space_mode_init_brace", int(mOptions.spaceBeforeInitListBrace));
    saveValue("format_space_mode_binary_ops", int(mOptions.spaceAroundBinaryOps));
    saveValue("format_space_mode_comma_after", int(mOptions.spaceAfterComma));
    saveValue("format_space_mode_in_init_brace", int(mOptions.spaceInsideInitBrace));
    saveValue("format_break_before_binary_ops", mOptions.breakBeforeBinaryOperators);
    saveValue("format_short_block_rule", int(mOptions.shortBlockRule));
    saveValue("format_short_function_rule", int(mOptions.shortFunctionRule));
    saveValue("format_short_stmt_rule", int(mOptions.shortStatementRule));
    saveValue("format_ctor_init_break", int(mOptions.ctorInitBreak));
    saveValue("format_break_after_return_type", mOptions.breakAfterReturnType);
    saveValue("format_access_blank_before", int(mOptions.accessBlankBefore));
    saveValue("format_use_parser_semantics", mOptions.useParserSemantics);
    saveValue("format_compress_blank_lines", mOptions.compressBlankLines);
    saveValue("format_max_blank_lines", mOptions.maxBlankLines);
    for (int i = 0; i < int(DefBlankCategory::Count); ++i)
        saveValue(kAfterBlankKeys[i], int(mOptions.afterDefBlank[size_t(i)]));
}
