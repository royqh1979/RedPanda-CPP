# 代码重排（Code Reformat）现状设计

状态：现行设计（2027-01-02 落地核实现状）。实施方案与决策留痕见 `history/code-reformat-plan-2027-01-02.md`。

## 1. 职责与模块边界

- 内置 C/C++ 代码重排引擎在主程序侧 `RedPandaIDE/src/formatter/codeformatter.{h,cpp}`（`namespace CodeFormat`），是纯函数式批处理排版器；不在 QSynEdit 库中。
- QSynEdit 原有 auto-indent 类已更名为 `Indenter`/`CppIndenter`/`PIndenter`（`libs/qsynedit/qsynedit/formatter/indenter.*`、`cppindenter.*`），只负责敲代码时的自动缩进 `calcIndentSpaces`；批量重排不复用 `Indenter` 实例，两者只共享编辑器缩进参数。
- `Editor::reformat(bool doReparse)` 是唯一调用入口：菜单 `MainWindow::on_actionReformat_Code_triggered` 调 `reformat()`（默认 `doReparse=true`），`save()`/`saveAs()` 在 `autoFormatWhenSaved` 时调 `reformat(false)`。
- 外部 astyle 旁路已移除：`src/reformatter/*`、`FormatterPathWidget`、`EnvironmentSettings::AStylePath`、`EditorManager::createReformatterForEditor`/`setGetReformatterFunc`、`ASTYLE_PROGRAM` 宏均已删除；发行版打包脚本中的 astyle 依赖尚未在本功能范围内清理。

## 2. 调用链与数据流（`Editor::reformat`）

1. 前置守卫：`readOnly()`、无 `document()`、无 `syntaxer()` 或 `syntaxer()->language() != ProgrammingLanguage::CPP` 时直接返回。不要求 `indenter()` 非空（重排本身不调用 `Indenter`）。
2. 快照输入：在 `QSynedit::Document::LockGuard` 单次持锁下遍历全部行，调用 `doc->getLineTokenSnapshot(i)` 取得 `text`、`tokens` 与 `cacheable`（作为 `LineTokensInput::tokensComplete`），并记录 `contentVersion()`。`tokensComplete=false` 的行 FSM 完全不改写。
3. 缩进与风格选项：`pSettings->codeFormatter().formatOptions()`（`pSettings` 为空时用 `FormatOptions::defaults()`），然后统一经 `CodeFormat::applyIndentSettings(opt, useTabs, indentWidth, tabWidth)` 填入缩进参数：
   - `indentFromEditor=true`（默认）：用当前文档/编辑器缩进参数（`indentType()==Tab`、`indentWidth()`、`tabSize()`），与 auto indent 在该文档上的规则一致。
   - `indentFromEditor=false`：用全局默认缩进（`EditorSettings::defaultIndentType()`/`defaultIndentWidth()`/`tabWidth()`），即与新建文件的默认缩进设置完全同源。
   - `applyIndentSettings` 把 `continuationIndent` 置为 `indentWidth`；**Tab 模式下 `indentWidth`（一级缩进列数 `mStep`）取 `tabWidth` 而非 Spaces 的 `indentWidth` 参数**（`Document::setIndentStyle` 不改 `tabSize()`，auto indent 的 `indentStepWidth()` 在 Tab 下也是取 `tabSize()`），保证 Tab 下一级缩进恰好一个 Tab 列宽，与 `indentString`/`genSpaces` 的 Tab 折算一致。
4. 语义提示快照：当 `opt.useParserSemantics && mParser && !mParser->parsing() && !mModifiedYetNotReparse` 时调用 `buildParserSemanticHints(mParser, filename(), lines)`；否则 `req.hints = nullptr` 走纯 token FSM。
5. 行范围：有选区内容（`hasSelContent()`）时取 `[min(selectionBeginLine, selectionEndLine), max(...)]`（0 基闭区间）写入 `LineRange`；无选区时 `LineRange{0, -1}` 表示全文。范围外行不做空白替换。
6. 计算与回写：`formatLines(req)` 生成 `TextReplacement` 列表，`applyReplacementsToLines(lines, edits)` 拼成 `newContent`（行分隔 `\n`）。先复核 `doc->contentVersion()` 未变；只有当 `newContent` 与快照原文逐行 `\n` 拼接结果不同才调用 `QSynEdit::replaceContent(newContent)`——内容未变时不重写 Document、不产生空 undo、不把文档标脏。
7. `QSynEdit::replaceContent` 只产生一条 `ReplaceContent` undo，内部保留 caret/topLine 并做单次文档 setText/reparse。断点、书签集合不做 toggle 恢复、不主动增删。
8. 重解析：若 `doReparse && mReparseRequestCount` 未变，则调用 `reparse()`、`checkSyntaxInBack()`、`reparseTodo()`；`reparse()`/`checkSyntaxInBack()` 自身遵守 `mAutoReparseEnabled`。`save(force, doReparse)` 末尾在 `doReparse && isVisible()` 且期间未触发重解析时也会补一次 `reparse()`。整个重排过程不切换 `autoReparseEnabled`。

## 3. FSM 排版模型与不变式

### 不变式（测试强制断言）

- 所有 `TextReplacement` 区间互不重叠且按位置升序；被替换的原文区间与 `newText` 都必须是纯空白（空格/Tab/换行）。非空白 token 序列在排版前后完全一致。
- 对纯 token 输入（无 hints），同一选项重复排版满足幂等；给定固定 hints 时对同一输入结果确定。

### token 收集与指令行保护

- `BatchFSM` 从每行 `LineTokensInput.tokens` 跳过 `Space` 收集扁平 `FTok`；`end` 取下一个 token 的 `pos` 或行尾，与 `mTokens` 平铺不变式一致，不重跑词法。
- 预处理指令行保护：先按 `TokenType::Preprocessor` 或 `isDirectiveStateValue(lexState)` 标记 `dir`，再做行级传播（含以 `\` 结尾的续行宏后续行）把 `dir` 扩展到该行所有 token。因为 `CppSyntaxer` 会把 `#include "..."` 内的头文件名拆成多个 `rsString` 状态 String token、右引号为 `rsUnknown` 状态，单靠 token 自身 `lexState` 会漏判并在引号内插空格。指令行默认不改行首缩进（`indentPreprocessor` 开启时只改行首 `[0, firstToken.start)` 空白），相邻间距一律保持。

### 三层互不重叠的空白编辑片

每对相邻非空白 token `(prev, cur)` 至多发下列互不重叠的编辑之一：

- **Piece B（跨行空白）**：仅当 `cur` 是某行第一个非空白 token 时考虑，区间 `[prev.end, (cur.line, 0))`。`preserveBraces` 为 true 时 `decideBreak` 一律 `keep`；非保留花括号模式下按块类别（Function/Control/Namespace/Extern/Class/Enum）、`else`/`catch`/闭合 `}` 等规则输出换行或空格，支持 `keepOneLineBlocks`、`keepOneLineStatements`、括号配对 `match`。
- **Piece A（行首缩进）**：`[0, cur.start)`，仅当与 Piece B 不冲突（Piece B 未插入空格连接）时发出；缩进宽度来自 `computeIndent` 的块栈与缩进开关（`indentNamespaces`/`indentClasses`/`indentSwitchCase`/`indentAccessModifiers`/`indentPreprocessor`），`indentType` 由 `useTabs` 决定，续行缩进由 `continuationIndent`/`alignAfterOpenBracket` 决定。字符串/字符/注释开头的行首空白不改。
- **Piece C（行内空白）**：仅当 `!prev.dir && !cur.dir` 且区间为水平空白时发出，区间 `[prev.end, cur.start)`。`decideInline` 处理指针/引用对齐（`PointerAlign` 三种：`LeftStar`=`int* p`、`MiddleStar`=`int * p`、`RightStar`=`int *p`）、单目/后缀运算符、二元运算符、`::`、模板尖括号保守判断、括号内空格、初始化列表花括号、逗号/分号/冒号、注释相邻空白（相邻 Comment 强制 Keep）、`columnLimit`/`ReflowMode` 超限折行。`canNoSpace` 防止去空格后重词法化成另一个 token（标识符粘连、`++` 合并、`/` 拼接成注释等）。

## 4. Parser 语义提示（`SemanticHints` 与 `buildParserSemanticHints`）

### 结构与作用

- `braceKinds: QHash<qint64, uint8_t>`：key 为 `hintKey(line, ch)`（`(qint64(line)<<32)|quint32(ch)`），值为 `HintBraceKind`（Function/Control/Namespace/Extern/Class/Enum/InitList），供 FSM 在非保留花括号模式下给难分类块 `{` 归类。
- `identifierIsType: QHash<qint64, bool>`：key 为标识符 token 的 `(line, pos)`，`true` 表示类型名，`false` 表示值/变量名。FSM 在 `*`/`&`/`&&` 前紧邻 `Identifier` token 时查此表决定 `RolePointer`（解决 `A*B;` 是变量指针声明还是乘法的二义；`false` 也阻止把 `f(a*b)` 中 `(` 后的 `a` 误当类型参数）。未命中时走 FSM 原启发式。

### 提取规则与容错

- `buildParserSemanticHints` 内部调用 `parser->freeze()`（返回 false 即直接返回空表），RAII guard 在退出时 `unFreeze()`，不依赖调用方预先 freeze。
- 只采纳 `tokensComplete` 行；先对非 Space token 建扁平索引与 `()`/`[]`/`{}` 括号配对 `bracketMatch` 及按行索引 `lineToFlat`（避免语句数×token 数平方查找）。
- 过滤 `st->definition.fileName != fileName` 及越界/无效 `definition.range` 的 statement。注意 `fileName` 必须与 parser 中 `definition.fileName` 字符串一致（`Editor` 传 `filename()`）。
- 花括号提示不取“范围内第一个 `{`”，而是在 `r.end.line` 上找不超过 `r.end.column + 4` 的最后一个 `}`，通过 `bracketMatch` 反查配对的 `{`；配不到（未闭合/错位括号）就不写该提示，从而避开构造初始化列表 `Foo() : x{1} {}` 或前面嵌套 `{` 的干扰。`braceKinds` 上限 5 万条。
- 类型名提示：
  - 类型声明（`Class`/`Typedef`/`EnumType`/`EnumClassType`/`Alias`）把 `st->command` 标识符标为 `true`。
  - 值声明（`Variable`/`GlobalVariable`/`LocalVariable`/`Parameter`）把声明符名 `command` 标为 `false`，并从其位置向前跳过 `*`/`&`/`&&`/`const`/`volatile`/`typename`/`class` 与 `::` 链，把遇到的类型标识符（如 `A*B;` 中的 `A`）标为 `true`（上限 24 token 回走步数）。
  - 函数参数遍历 `FunctionStatement::parameters`：按 `ParameterInfo::position`（声明符名位置，宏展开可能偏移列）在同名 `Identifier` token 中取距 `position.column` 最近者，标 `false` 并同样回走标记参数类型标识符。
- 提示是“建议”而非语义权威：FSM 所有替换仍只覆盖空白，错误/过期/部分 hints 也不会改变非空白 token 序列。

### Parser 缺失/异常时的行为（有正式测试覆盖）

- 无 parser（`mParser == nullptr`）、parser 正在后台解析（`mParser->parsing()`）、文件已修改尚未重解析（`mModifiedYetNotReparse`）或 `parser->freeze()` 失败：均不传 hints 或得到空 hints，直接走纯 token FSM 排版。
- `#include` 头文件不存在：parser 预处理器记录缺失 include 但可继续解析后续声明时，仍提取能匹配到真实 token 的提示；匹配不到的位置回退 FSM 启发式。
- 语法错误（未闭合括号、`(` 未配对、多余 `}`）：括号配对失败的 scope 不写 `{` hint；未闭合 `(` 可能使后续行 continuation 缩进变大，但 token 序列不变、仅空白替换的不变式始终成立，未出错行的常规空格规范化照常完成。

## 5. 设置、预设与持久化

- `FormatOptions` 字段与默认值见 `codeformatter.h`；`defaults()`（预设名 `Red Panda`，`preserveBraces=true`）、`presetLLVM()`、`presetGoogle()`、`presetAllman()`、`presetAttach()`、`presetLinux()`、`presetStroustrup()`、`presetMozilla()`、`presetWebKit()`、`presetMicrosoft()`。
- `CodeFormatterSettings`（组名 `CodeFormatter`）持久化 `format_version=1` 与 `format_*` 键；`format_version < 1` 时按旧 `brace_style`（`FormatterBraceStyle` 0..16，与 `types.h` 枚举顺序一致）映射到最接近的预设，并读取旧 `indent_namespaces`/`indent_cases`/`indent_modifiers`/`align_pointer_style`/`break_max_code_length`/`max_code_length`，`presetName` 置为 `"Custom"`。
- **与 auto indent 的选项边界**：重排的结构开关（`indentNamespaces`/`indentSwitchCase`/`indentAccessModifiers` 等）不与交互式 auto indent 共享（`CppIndenter` 不读 `FormatOptions`）；**缩进方式与宽度只在全局默认层共用**：重排的 Tab/Spaces 与宽度控件直接读写 `EditorSettings::defaultIndentType()`/`defaultIndentWidth()`（键 `Editor/default_indent_type`、`Editor/default_indent_width`，与新建文件默认缩进、`Editor Misc` 页同一份数据）。`CodeFormatterSettings` 不保存 `format_use_tabs`/`format_indent_width`/`format_tab_width`/`format_cont_indent`，只保存布尔 `format_indent_from_editor`。
- 设置页缩进控件行为：`chkIndentFromEditor`（Follow document indent style）只控制重排是否跟随当前文档缩进；旁边的共享默认 Tab 与宽度控件始终可编辑，Tab 勾选时禁用宽度输入框（与 `EditorMiscWidget` 一致），修改它们只更新预览和共享默认值，不把花括号预设名改成 `Custom`。`SettingsWidget::showEvent` 每次显示都会 `load()`，因此两个设置页之间切换会自动重读共享默认值，不会用旧控件值覆盖。`FormatterGeneralWidget::doSave()` 先 `editor().save()` 保存共享默认缩进，再 `codeFormatter().save()`。
- 设置页 `FormatterGeneralWidget`（`src/settingsdialog/formattergeneralwidget.*`）：预设下拉 + 常用缩进/指针对齐/空格/单行块开关 + `editDemo` 本地实时预览（250 ms `QTimer` 去抖，预览直接本地跑 `formatLines` 不启动外部进程）。`doSave()` 调 `setFormatOptions` 后必须调 `codeFormatter().save()` 落盘。

## 6. 测试位置与验证

- `test-editor` / `TestCodeFormatter`（`RedPandaIDE/test/test_codeformatter.{h,cpp}`，18 个用例，含 `test_apply_indent_settings_mapping` 验证 Tab 步长取 `tabWidth` 及对应排版结果）：基础/预设、花括号、初始化列表/lambda/指针、for 分号/预处理/注释、无花括号控制体缩进、`tokensComplete=false` 行不动、行范围限制、列宽折行、合成 hints、跨预设不变式与幂等，以及：
  - `test_pointer_decl_vs_multiplication_semantic_hints`；
  - `test_syntax_error_and_missing_include_fallback`（缺失头文件+语法错误+无 hints，宏字符串化与续行宏空白不动）；
  - `test_partial_and_wrong_hints_keep_token_invariants`（部分/错误 hints 不变式）；
  - `test_real_parser_hints_with_missing_header_and_errors`（真实 `CppParser` 阻塞解析 + 缺失头文件下提取 `A*B` 类型提示与 hints 排版，及语法错误代码 hints/无 hints 两路径）。
- `test-editor` / `TestEditorManagerReparse`：`test_reformat_and_save_reparse_once_without_switch`（reparse 次数、`autoReparse` 不切换、无变化不重写 Document、保存格式化只重解析一次）与 `test_reformat_with_missing_header_and_syntax_errors`（`Editor` 端到端：缺失头文件+语法错误下带 parser 与无 parser 两条路径、单步 undo 精确恢复原文、token 序列不变）。
- `test-editor` / `TestEditorDisplay::test_reformat_restores_view_state`：排版改变空白后 caret 与滚动位置保持。
- `test-widgets` / `TestWidgets::test_reformat_shares_default_indent_options`：验证 `Editor::reformat` 在 `indentFromEditor=false` 时取共享全局默认 Spaces 宽度而非文档宽度、在 `indentFromEditor=true` 时取文档宽度、Tab 全局默认忽略过期的 Spaces 宽度而用 `tabWidth` 生成 `\t`；并验证 `FormatterGeneralWidget` 与 `EditorSettings` 默认值双向读写、跨页重载刷新及 ini 中无重复 `format_use_tabs`/`format_indent_width` 键。
