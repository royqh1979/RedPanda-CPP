# 代码重排（Code Reformat）现状设计

状态：现行设计（2027-01-02 落地核实现状）。实施方案与决策留痕见 `history/code-reformat-plan-2027-01-02.md`。

## 1. 职责与模块边界

- 内置 C/C++ 代码重排引擎在主程序侧 `RedPandaIDE/src/formatter/codeformatter.{h,cpp}`（`namespace CodeFormat`），是纯函数式批处理排版器；不在 QSynEdit 库中。
- QSynEdit 原有 auto-indent 类已更名为 `Indenter`/`CppIndenter`/`PIndenter`（`libs/qsynedit/qsynedit/formatter/indenter.*`、`cppindenter.*`），只负责敲代码时的自动缩进 `calcIndentSpaces`；批量重排不复用 `Indenter` 实例，两者只共享编辑器缩进参数。
- 手动重排入口：`Editor::reformat(bool doReparse=true)`（菜单 `Reformat Code`（快捷键 `Ctrl+Shift+A`）、`save()`/`saveAs()` 的 `autoFormatWhenSaved` 调 `reformat(false)`）与 `Editor::reformatSelection(bool doReparse=true)`（菜单/右键 `Reformat Selection`）。两者共用私有 `reformatImpl`。
- 交互式自动排版入口：QSynEdit 在回车换行与粘贴命令末尾调用受保护虚函数 `QSynEdit::autoFormatLineRange(int firstLine, int lastLine, bool singleLineOnly)`（基类默认空实现），由 `Editor` 覆写调用 `CodeFormat` FSM，不经过 `Editor::reformat` 的全文替换路径。
- 外部 astyle 旁路已移除：`src/reformatter/*`、`FormatterPathWidget`、`EnvironmentSettings::AStylePath`、`EditorManager::createReformatterForEditor`/`setGetReformatterFunc`、`ASTYLE_PROGRAM` 宏均已删除；发行版打包脚本中的 astyle 依赖尚未在本功能范围内清理。

## 2. 手动重排调用链与数据流（`reformat` / `reformatSelection`）

1. 前置守卫：`readOnly()`、无 `document()`、无 `syntaxer()` 或 `syntaxer()->language() != ProgrammingLanguage::CPP` 时直接返回。不要求 `indenter()` 非空（重排本身不调用 `Indenter`）。
2. 快照输入：在 `QSynedit::Document::LockGuard` 单次持锁下遍历全部行，调用 `doc->getLineTokenSnapshot(i)` 取得 `text`、`tokens` 与 `cacheable`（作为 `LineTokensInput::tokensComplete`），并记录 `contentVersion()`。`tokensComplete=false` 的行 FSM 完全不改写。
3. 缩进与风格选项：`pSettings->codeFormatter().formatOptions()`（`pSettings` 为空时用 `FormatOptions::defaults()`），然后统一经 `CodeFormat::applyIndentSettings(opt, useTabs, indentWidth, tabWidth)` 填入缩进参数：
   - `indentFromEditor=true`（默认）：用当前文档/编辑器缩进参数（`indentType()==Tab`、`indentWidth()`、`tabSize()`），与 auto indent 在该文档上的规则一致。
   - `indentFromEditor=false`：用全局默认缩进（`EditorSettings::defaultIndentType()`/`defaultIndentWidth()`/`tabWidth()`），即与新建文件的默认缩进设置完全同源。
   - `applyIndentSettings` 把 `continuationIndent` 置为 `indentWidth`；**Tab 模式下 `indentWidth`（一级缩进列数 `mStep`）取 `tabWidth` 而非 Spaces 的 `indentWidth` 参数**（`Document::setIndentStyle` 不改 `tabSize()`，auto indent 的 `indentStepWidth()` 在 Tab 下也是取 `tabSize()`），保证 Tab 下一级缩进恰好一个 Tab 列宽，与 `indentString`/`genSpaces` 的 Tab 折算一致。
4. 语义提示快照：当 `opt.useParserSemantics && mParser && !mParser->parsing() && !mModifiedYetNotReparse` 时调用 `buildParserSemanticHints(mParser, filename(), lines)`；否则 `req.hints = nullptr` 走纯 token FSM。
5. 行范围：`reformatImpl` 的 `selectionOnly` 为 true（`reformatSelection`）时要求 `hasSelContent()` 否则直接返回；`selectionOnly` 为 false（`reformat`）时有选区则排选区、无选区排全文。选区行范围取规范化后的 `[a.line, b.line]`，若末端 `b.ch == 0 && b.line > a.line`（选到下一行第 0 列）则末行减 1 排除下一行，写入 `LineRange`（0 基闭区间）。范围外行不做空白替换。
6. 计算与回写：`formatLines(req)` 生成 `TextReplacement` 列表，`applyReplacementsToLines(lines, edits)` 拼成 `newContent`（行分隔 `\n`）。先复核 `doc->contentVersion()` 未变；只有当 `newContent` 与快照原文逐行 `\n` 拼接结果不同才调用 `QSynEdit::replaceContent(newContent)`——内容未变时不重写 Document、不产生空 undo、不把文档标脏。
7. `QSynEdit::replaceContent` 只产生一条 `ReplaceContent` undo，内部保留 caret/topLine 并做单次文档 setText/reparse。断点、书签集合不做 toggle 恢复、不主动增删。
8. 重解析：若 `doReparse && mReparseRequestCount` 未变，则调用 `reparse()`、`checkSyntaxInBack()`、`reparseTodo()`；`reparse()`/`checkSyntaxInBack()` 自身遵守 `mAutoReparseEnabled`。`save(force, doReparse)` 末尾在 `doReparse && isVisible()` 且期间未触发重解析时也会补一次 `reparse()`。整个重排过程不切换 `autoReparseEnabled`。

## 3. 输入/粘贴触发策略与局部自动排版

### 配置模型与持久化（`InputFormatOptions`）

- 在现有 Auto Indent 体系上扩展：主开关沿用 `EditorSettings::autoIndent()` / `EditorOption::AutoIndent`（默认 true），新增 QSynEdit 命名空间下的小结构 `QSynedit::InputFormatOptions`（定义于 `qsynedit/types.h`）：
  - `onEnter`（默认 true）、`onPaste`（默认 true）：触发时机，可多选；未勾选的时机不执行任何动作。
  - `action`（`InputFormatAction`：`AutoIndent = 0` 自动缩进、`AutoFormat = 1` 自动排版、`KeepUnchanged = 2` 不变）：所有勾选时机共用的动作，**默认 `AutoFormat`**（因此回车与粘贴自动排版默认均开启；主开关 `autoIndent` 关闭时一律不变）。
- 持久化在 `EditorSettings` 的 `Editor` 组：`input_format_on_enter`、`input_format_on_paste`、`input_format_action`（`qBound` 0..2 防越界枚举）。
- 同步路径：`Editor::applySettings()` 调 `QSynEdit::setInputFormatOptions(mEditorSettings->inputFormatOptions())` 推送到视图。`QSynEdit::inputFormatOptions()` / `setInputFormatOptions` 为公开接口（测试可直接设置）。

### 触发执行点（QSynEdit 内部，与触发命令共用外层 undo 块）

- **回车 `doBreakLine`**：
  - `onEnter=false` 或动作 `KeepUnchanged`（或主开关 `autoIndent` 本就 false）：仅在本次 `doBreakLine` 期间临时把 `EditorOption::AutoIndent` 置 false（`finally` 恢复原标志），新行不做自动缩进、不排版上一行。
  - 动作 `AutoIndent`：完全走原有回车自动缩进。
  - 动作 `AutoFormat`：先正常执行原有回车自动缩进（新行拿到缩进、光标落到新行），末尾在 `notInComment`（不在未闭合注释/字符串内）且主开关开启时，以刚结束的上一行号 `mCaretLine - 1` 调 `autoFormatLineRange(..., true)`。`mOptions` 的恢复 guard 在函数末尾才析构，因此光标行号已更新。
- **粘贴 `doPasteFromClipboard`**：
  - 主开关开且 `onPaste=true` 且动作 `AutoIndent`：保留原逐行 `CppIndenter` 粘贴缩进，不调用排版钩子。
  - 主开关开且 `onPaste=true` 且动作 `AutoFormat` 且非列模式：保留原逐行 `CppIndenter` 自动缩进完成插入，再在目标范围 `[首行..caretPos().line]` 上调 `autoFormatLineRange(..., false)` 做行内空格与缩进的 FSM 精修（基类 `QSynEdit` 钩子为空实现时退化为纯原 auto-indent，因此独立 `QSynEdit` 的既有粘贴行为完全不变），再 `endEditing()`。
  - 其余（`KeepUnchanged`/`onPaste=false`/主开关关/列模式粘贴）：插入期间临时关 `AutoIndent` 原样插入。旧右键菜单 `Paste indentation`（临时 `setAutoIndent(false)`）因主开关为 false 继续原样插入，行为兼容。
- 单字符 `{`、`}`、`:` 等键入时的行首自动缩进仍由原逻辑与主开关控制，不在 `onEnter`/`onPaste` 两个触发时机内。

### `Editor::autoFormatLineRange`（局部、快路径、光标映射）

- 前置守卫：只读、无 document/syntaxer 或非 C++ 语言直接返回；不使用 parser 语义 hints（避免每次输入交互都 freeze parser，保持微秒级延迟）。
- 上下文窗口：取 `[max(0, firstLine - 200), min(count-1, lastLine + 1)]` 作为 `req.lines` 快照 token，同时把 `req.lineRange` 设为 `[firstLine-winStart, lastLine-winStart]`。上方上下文行给 FSM 提供括号栈缩进基准（解决单独传一行时缩进被算成 0 的问题），而 FSM 三层 Piece A/B/C 编辑区间严格只落在 `lineInRange` 内，上下文行与下一行绝不改动。
- `singleLineOnly=true`（回车场景）强制 `preserveBraces=true`、`ReflowMode::KeepUserBreaks`、`compressBlankLines=false` 且所有 `afterDefBlank` 置为 `Keep`（并在 FSM 外检查输出行数不变）。契约：回车自动排版**只改已完成行的行首缩进和行内空格**，不断行、不并行、不自动增删行，也不应用下文的空行压缩/定义后空行规则；总行数只来自用户按的那一次 Enter。
- 目标片段提取：`applyReplacementsToLines` 得到窗口输出文本后，按输出各行起始偏移截取第一个目标行到目标末行末尾的子串 `outSpan`（不含尾换行）。由于所有编辑都在目标区间内部（Piece B 要求相邻两行都在范围内），窗口外的行在输出文本与最终文档中逐行对齐。
- 光标映射：用 `mapOffsetThroughEdits` 把原光标在窗口原文中的偏移按替换区间映射到输出文本偏移，再换算成 `(winStart + outLine, ch)` 得到最终文档中的精确光标列行（粘贴后光标仍跟在粘贴内容后，而不是跳到最后行尾）。
- 写入与撤销：若 `outSpan` 与目标行原拼接文本相同则直接返回（不产生空修改/脏标记）；否则调用 `QSynEdit::replaceLineSpan(firstLine, lastLine, outSpan)`（QSynEdit 公开方法，内部临时关 `AutoIndent` 用 `setSelText` 局部替换行内容，不触发全文 `replaceContent`/`reparseAll`）再 `setCaretPos(mappedCaret)`。钩子本身在外层 `doBreakLine`/`doPasteFromClipboard` 的 `beginEditing` 块内执行，因此排版与本次回车/粘贴合并为**一次 undo**。

### 设置页（Editor 组 → Auto Format）

- 新页面 `AutoFormatWidget`（`src/settingsdialog/autoformatwidget.{h,cpp,ui}`），在 `SettingsDialog::optionDialog` 注册在 **Editor** 组、名称 `tr("Auto Format")`，位置紧挨 `Editor General`（`tr("Auto Format")`, `tr("Editor")`）。
- 控件：`chkAutoIndent` 主开关（读写同一个 `EditorSettings::autoIndent`，与 Editor General 的 `chkAutoIndent` 经 `showEvent -> load()` 保持同步）、触发时机复选框 `chkOnEnter`/`chkOnPaste`、动作下拉 `cbAction`（用 `itemData` 存 `InputFormatAction` 整数值，不依赖下拉顺序），提示标签说明各动作含义与未勾选时机不变。主开关取消勾选时禁用整个触发组。
- `doSave()` 写回 `autoIndent` 与 `inputFormatOptions` 后调 `editor().save()`，并在 `pMainWindow` 非空时调 `updateEditorSettings()`（内部 `mEditorManager->applySettings()` 把所有已打开编辑器的 `InputFormatOptions` 立即刷新）。`Editor General` 的 `chkAutoIndent` 加了 tooltip 指向 `Options - Editor - Auto Format`。
- 默认设置下，新建编辑器自动缩进主开关默认开、`onEnter`/`onPaste` 默认开、动作默认 `AutoFormat`。

### 格式化选中区域命令（Reformat Selection）

- `MainWindow` 新增 `actionReformat_Selection`（文本 `Reformat Selection`，无默认快捷键），放在 Code 菜单 `actionReformat_Code` 下方和编辑器右键菜单 `Reformat Code` 下方（不加入工具栏，避免挤占图标栏）。
- 槽 `on_actionReformat_Selection_triggered` 调 `e->reformatSelection()`（默认 `doReparse=true`）。无编辑器分支禁用；有编辑器时与右键菜单均要求 C/C++ 后缀文件且 `hasSelContent()` 才启用；`reformatSelection` 自身在无选区时也是 no-op。
- 回写沿用 `QSynEdit::replaceContent`（选区跨多行排版需要时整条替换），结果只有一条 `ReplaceContent` undo，保留 caret 与 topLine，断点/书签集合不做 toggle。

## 4. FSM 排版模型与不变式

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

### 空行压缩与定义后空行规则（空行专门配置）

- `FormatOptions` 字段与持久化（均在 `CodeFormatter` 组）：
  - `compressBlankLines`（键 `format_compress_blank_lines`，默认 false）与 `maxBlankLines`（键 `format_max_blank_lines`，1..10，默认 1）：压缩非指令行 token 之间的连续空行到最多 `maxBlankLines` 个空行。
  - `afterDefBlank`（`std::array<AfterDefBlankMode, size_t(DefBlankCategory::Count)>`，`AfterDefBlankMode`：`Keep=0` 保持原样、`Ensure=1` 加空行、`Remove=2` 去空行；默认全部 `Keep`），键 `format_after_blank_{function,class,struct,union,enum,namespace,extern}`，加载时 `qBound(0..2)`。
- **7 个独立类别（`DefBlankCategory`）**：`Function`（非 lambda 函数体定义，排除 lambda 表达式体以免在 `};` 内/前插空行）、`Class`（仅 `class` 关键字的类型定义）、`Struct`（`struct` 关键字，含 `typedef struct`）、`Union`（`union` 关键字）、`Enum`（`enum`/`enum class`）、`Namespace`（含匿名 namespace）、`ExternBlock`（`extern "C"` 等链接块）。控制块（`if/for/while` 等）和普通变量声明不在类别内。
- **分类与锚点预计算（`computeAfterDefCategories`，在 `annotate` 后运行一次）**：
  - 候选只取匹配开括号 `open` 带 `RoleBlockBrace` 的 `RBrace` token（注意 `RoleBlockBrace` 标志在 `{` token 上，不在 `}` token 上）；`class/struct/union` 区分靠从 `{` 向前扫到头关键字（遇 `;`/`{`/`}` 停），`class` 提示的 `bcat` 为 `Class` 但找不到关键字时默认 `Class`；lambda 通过表头回扫捕获括号 `]`（排除标识符/数字/`(` 后下标误认）识别并排除出 `Function`。
  - 类型类别（Class/Struct/Union/Enum）的作用锚点是整个类型定义收尾的 `;`（含 `} a, *b;` 声明符列表之后的 `;`）：从 `}` 向后在 `()`/`[]` 深度 0 且未遇 `{}` 的 64 token 窗口内找 `;`；找不到则保守不写提示锚点。这样空行加在 `};` 之后，绝不会插到 `}` 与 `;` 之间（`}` 与 `;` 分行时也保持相邻）。
  - 函数/Namespace/ExternBlock 的锚点是收尾 `}`（若 token 流中紧邻下一个 token 就是 `;` 则取该 `;`）。锚点记录为 `mAfterDefCat[anchorTokenIdx] = category`。
- **作用区间与定点幂等公式**：空行数 `origBlank = cur.line - prev.line - 1`（跨行非空白 token 对 Piece B 的空白跨度，不含 `cur` 行首缩进——`cur` 行首缩进仍由 Piece A 负责，`joinB` 因换行文本恒为 false 而互不重叠）：
  - `Keep`：类别本身不改动边界；若全局压缩开启且 `decideBreak` 选择保留原空白（`!bDec.change`）且 `origBlank > maxB`，把 Piece B 文本设为 `"
"*(maxB+1)`。`decideBreak` 自己选择的换行/并行文本已不超过 `maxB`（其文本最多 1 个换行符），不覆盖以免和 `decideBreak` 在花括号边界打架。
  - `Remove`：恒把 Piece B 文本设为 `"
"`（0 空行但保留换行，不并行）。
  - `Ensure`：目标空行数 `want = max(origBlank, 1)`，若全局压缩开启再取 `min(want, maxB)`（`maxB >= 1` 故仍 ≥1），恒把 Piece B 文本设为 `"
"*(want+1)`——重算时 `origBlank` 已是 `want`，算出的文本与上一遍逐字相同，构成定点。`Ensure` 的语义是“至少保证一个空行”（原有多余空行在全局压缩关闭时保留）。
  - **Piece C 对称处理（保证跨预设幂等）**：嵌套定义中内层函数 `}` 与外层 `}` 在原输入同一行时，`preserveBraces=false` 预设会先由 Piece C（`decideInline`）拆成两行。若 Piece C 的 `cDec` 含 `\n` 且左 token 锚点类别为 `Ensure`，在 Piece C 换行文本里同步展开相同数量 `want` 的换行前缀、保留 `cDec` 原有缩进后缀。PASS1 即产出最终空行布局，PASS2 转为 Piece B 处理后输出与 PASS1 完全一致。
  - 指令行保护：边界任一端 `dir` 为 true 时跳过上述空行覆盖，预处理行相邻空白保持原策略。替换区间与文本仍全部只含空白，非空白 token 序列不变。
- **触发范围**：手动重排（`reformat`）、选区重排（`reformatSelection`）以及 `AutoFormat` 粘贴（`singleLineOnly=false`）按用户设置应用这些规则；**回车单行自动排版（`singleLineOnly=true`）显式禁用这些规则**，只改缩进与行内空格。

## 5. Parser 语义提示（`SemanticHints` 与 `buildParserSemanticHints`）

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

## 6. 设置、预设与持久化

- `FormatOptions` 字段与默认值见 `codeformatter.h`；`defaults()`（预设名 `Red Panda`，`preserveBraces=true`）、`presetLLVM()`、`presetGoogle()`、`presetAllman()`、`presetAttach()`、`presetLinux()`、`presetStroustrup()`、`presetMozilla()`、`presetWebKit()`、`presetMicrosoft()`。
- `CodeFormatterSettings`（组名 `CodeFormatter`）持久化 `format_version=1` 与 `format_*` 键；`format_version < 1` 时按旧 `brace_style`（`FormatterBraceStyle` 0..16，与 `types.h` 枚举顺序一致）映射到最接近的预设，并读取旧 `indent_namespaces`/`indent_cases`/`indent_modifiers`/`align_pointer_style`/`break_max_code_length`/`max_code_length`，`presetName` 置为 `"Custom"`。
- **与 auto indent 的选项边界**：重排的结构开关（`indentNamespaces`/`indentSwitchCase`/`indentAccessModifiers` 等）不与交互式 auto indent 共享（`CppIndenter` 不读 `FormatOptions`）；**缩进方式与宽度只在全局默认层共用**：重排的 Tab/Spaces 与宽度控件直接读写 `EditorSettings::defaultIndentType()`/`defaultIndentWidth()`（键 `Editor/default_indent_type`、`Editor/default_indent_width`，与新建文件默认缩进、`Editor Misc` 页同一份数据）。`CodeFormatterSettings` 不保存 `format_use_tabs`/`format_indent_width`/`format_tab_width`/`format_cont_indent`，只保存布尔 `format_indent_from_editor`。
- 设置页缩进控件行为：`chkIndentFromEditor`（Follow document indent style）只控制重排是否跟随当前文档缩进；旁边的共享默认 Tab 与宽度控件始终可编辑，Tab 勾选时禁用宽度输入框（与 `EditorMiscWidget` 一致），修改它们只更新预览和共享默认值，不把花括号预设名改成 `Custom`。`SettingsWidget::showEvent` 每次显示都会 `load()`，因此两个设置页之间切换会自动重读共享默认值，不会用旧控件值覆盖。`FormatterGeneralWidget::doSave()` 先 `editor().save()` 保存共享默认缩进，再 `codeFormatter().save()`。
- 设置页 `FormatterGeneralWidget`（`src/settingsdialog/formattergeneralwidget.*`）：预设下拉 + 常用缩进/指针对齐/空格/单行块开关 + `editDemo` 本地实时预览（250 ms `QTimer` 去抖，预览直接本地跑 `formatLines` 不启动外部进程）。`doSave()` 调 `setFormatOptions` 后必须调 `codeFormatter().save()` 落盘。
- 空行选项独立放在 `Code Formatter` 组的第二页 `Blank Lines`（`FormatterBlankLinesWidget`，`src/settingsdialog/formatterblanklineswidget.{h,cpp,ui}`）：上半部分“连续空行”复选框+最大空行数 spin（复选框关闭时禁用 spin），下半部分 7 类定义各自的“保持原样 / 加空行 / 去空行”下拉（用 `itemData` 存枚举值），底部 `editDemo` 带 250 ms 去抖本地预览（明确标注不在回车自动排版时应用）。`doSave()` 保存 `codeFormatter().save()` 落盘；`CodeFormatterSettings` 的 7 个类别键用固定键名表循环读写。

## 7. 测试位置与验证

- `test-editor` / `TestCodeFormatter`（`RedPandaIDE/test/test_codeformatter.{h,cpp}`，21 个用例）：基础/预设、花括号、初始化列表/lambda/指针、for 分号/预处理/注释、无花括号控制体缩进、`tokensComplete=false` 行不动、行范围限制、列宽折行、合成 hints、跨预设不变式与幂等、`test_apply_indent_settings_mapping`，以及本节末列出的空行规则与边界测试。其中语义提示相关原有专项用例为：
  - `test_pointer_decl_vs_multiplication_semantic_hints`；
  - `test_syntax_error_and_missing_include_fallback`（缺失头文件+语法错误+无 hints，宏字符串化与续行宏空白不动）；
  - `test_partial_and_wrong_hints_keep_token_invariants`（部分/错误 hints 不变式）；
  - `test_real_parser_hints_with_missing_header_and_errors`（真实 `CppParser` 阻塞解析 + 缺失头文件下提取 `A*B` 类型提示与 hints 排版，及语法错误代码 hints/无 hints 两路径）。
- `test-editor` / `TestEditorManagerReparse`：`test_reformat_and_save_reparse_once_without_switch`（reparse 次数、`autoReparse` 不切换、无变化不重写 Document、保存格式化只重解析一次）与 `test_reformat_with_missing_header_and_syntax_errors`（`Editor` 端到端：缺失头文件+语法错误下带 parser 与无 parser 两条路径、单步 undo 精确恢复原文、token 序列不变）。
- `test-editor` / `TestEditorDisplay::test_reformat_restores_view_state`：排版改变空白后 caret 与滚动位置保持。
- `test-widgets` / `TestWidgets::test_reformat_shares_default_indent_options`：验证 `Editor::reformat` 在 `indentFromEditor=false` 时取共享全局默认 Spaces 宽度而非文档宽度、在 `indentFromEditor=true` 时取文档宽度、Tab 全局默认忽略过期的 Spaces 宽度而用 `tabWidth` 生成 `\t`；并验证 `FormatterGeneralWidget` 与 `EditorSettings` 默认值双向读写、跨页重载刷新及 ini 中无重复 `format_use_tabs`/`format_indent_width` 键。
- `test-editor` / `TestEditorManagerReparse` 新增：
  - `test_reformat_selection_only_formats_selected_lines`：选区行范围只排选中行、选区末端第 0 列排除下一行、无选区 no-op、一次 undo 恢复。
  - `test_auto_format_line_on_enter_and_policy`：新 `EditorSettings` 默认值、上下文窗口下 4 空格缩进保持与单行不拆行、回车+排版一次 undo 恢复、真实 parser + autoReparse 下回车自动排版完成、动作 `AutoIndent`/`KeepUnchanged`、未勾选 `onEnter`、主开关关闭、非 CPP syntaxer（配套正确 indenter 夹具）均不改上一行。
  - `test_auto_format_on_paste_and_policy`：默认粘贴自动排版（含函数内缩进、光标落在粘贴块内、一次 undo 恢复）；`KeepUnchanged`/`onPaste=false`/主开关关闭三种原样粘贴。
- `test-widgets` / `TestWidgets::test_input_format_options_widget`：`AutoFormatWidget` 控件加载与保存到 `EditorSettings` 与 `Editor/input_format_*` ini 键、主开关切换组禁用、重载刷新。

- 空行规则与边界测试覆盖（`test-editor` 与 `test-widgets`）：
- `TestCodeFormatter::test_compress_blank_lines_option`：默认关闭完全保留原空行、压缩到 1/2 空行精确文本断言、跨 4 个预设（含 `preserveBraces=false` 预设）不变式与幂等。
- `TestCodeFormatter::test_after_definition_blank_rules_each_category`：7 类逐一单独 `Ensure`（零空行输入下只在该类锚点后精确多 1 空行、其它行逐字不变、lambda 行不加）、7 类逐一单独 `Remove`（其余类别 2 空行保留、目标类别 0 空行但换行保留）、Ensure 最少 1 语义与全局压缩上限叠加优先级、Remove 优先于较大上限。
- `TestCodeFormatter::test_blank_rules_edge_cases_and_cross_presets`：`typedef struct`（Struct 而非 Class）、`} a,b;` 声明符列表锚点（在第 1 组内）、`}` 与 `;` 分行时不插到 `}`/`;` 中间、匿名 namespace、类内成员函数体；多组跨预设混合 Ensure/Remove/Keep/压缩组合的不变式与幂等（含 Piece C/Piece B 同边界跨行转换定点场景）以及带 parser hints 的确定性。
- `TestWidgets::test_enter_auto_format_ignores_blank_line_options`：在 Allman（`preserveBraces=false`）+ 全局压缩 + 全类别 Remove/Ensure 配置下，回车自动排版只改目标行缩进与内部空格，总行数严格只 +1，去掉 Enter 新行后其余每一行与原文逐字相等（上方 3 连空行原样保留、目标后函数/语句行不变）。
- `TestWidgets::test_paste_applies_blank_line_options_and_undo`：`AutoFormat` 粘贴路径应用压缩与 Function Ensure（空行数精确、无连续多空行、内部空格规范化），一次 undo 同时撤销粘贴与空行排版。
- `TestWidgets::test_blank_lines_settings_and_widget`：`CodeFormatterSettings` 在独立临时 ini 上的读写往返（7 类枚举值与压缩字段全量校验、默认值校验）、`FormatterBlankLinesWidget` 控件与全局 `pSettings` 及 `CodeFormatter/format_*` ini 键双向一致、spin 启用联动、250 ms 去抖预览实际反映压缩规则。
