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

## 3. 交互触发策略与局部自动排版

### 配置模型与持久化（`InputFormatOptions`）

- 在 `QSynedit::InputFormatOptions`（`libs/qsynedit/qsynedit/types.h`）中定义 **6 个独立场景**，每个场景各有独立的启用开关 `on*` 与动作 `*Action`（`InputFormatAction`：`AutoIndent = 0` 自动缩进、`AutoFormat = 1` 自动排版、`KeepUnchanged = 2` 不变），互不依赖，各场景之间也互不以另一场景的开关为前提（仅在 QSynEdit 库级 `AutoIndent` 主标志开启时生效，见下）：
  - `onEnter`（默认 true）+ `enterAction`（默认 `AutoFormat`）：回车换行；
  - `onPaste`（默认 true）+ `pasteAction`（默认 `AutoFormat`）：剪贴板粘贴；
  - `onDrop`（默认 true）+ `dropAction`（默认 `AutoIndent`）：鼠标拖放文本插入（非 self-drop 早退路径）；
  - `onBraceHash`（默认 true）+ `braceHashAction`（默认 `AutoIndent`）：键入 `{`、`}`、`#`；
  - `onColon`（默认 true）+ `colonAction`（默认 `AutoIndent`）：键入 `:`；
  - `onStar`（默认 true）+ `starAction`（默认 `AutoIndent`）：键入 `*`。
- **与库级 `AutoIndent` 主标志的关系**：QSynEdit 公开 API `setAutoIndent(bool)` / `EditorOption::AutoIndent` 位仍是库级自动缩进主开关（保持 QSynEdit 既有契约：`setAutoIndent(false)` 或外部 `setOptions` 清该位时，回车、粘贴、特殊字符、拖放都不做自动缩进/排版）。在 IDE 内，支撑该位的 `EditorSettings::autoIndent`（`auto_indent`）默认为 true，且 Editor General 与 Auto Format 页均不再提供重复勾选框；普通用户只由 6 个场景开关互相独立地控制，各场景入口计算 `run*Action` 时会先与进入处理块前的 `mOptions` `AutoIndent` 位相与，再在内部用临时覆盖/恢复执行对应动作。
- 持久化在 `EditorSettings` 的 `Editor` 组：6 组键 `input_format_on_<suffix>` 与 `input_format_<suffix>_action`（`<suffix>` 依次为 `enter`、`paste`、`drop`、`brace_hash`、`colon`、`star`）。通过成员指针表（`bool InputFormatOptions::* const` / `InputFormatAction InputFormatOptions::* const` 数组）循环读写；动作值 `qBound(0..2)`。前两项（`i < 2`）的动作键缺失时回退读中间版旧键 `input_format_action` 再回退默认值，保存只写 6 对正式新键。
- 同步路径：`Editor::applySettings()` 调 `QSynEdit::setInputFormatOptions(...)` 推送到视图。`EditorSettings::autoIndent`（`auto_indent`）与 `EditorOption::AutoIndent` 仍作为选项位保留，但**不再由任何设置页提供“总开关”复选框**（`Editor General` 与 `Auto Format` 页顶部的重复 `Auto Indent` 复选框均已移除，避免双处抢同一布尔导致用户误解）；6 个场景在各自处理块内按场景结果临时覆盖 `AutoIndent` 标志并在结束时恢复。代码片段、`setSelText` 等内部插入、代码补全、查找替换及 undo/redo 保持原行为，不套新触发规则。

### `leftSpaces` 与 `AutoIndent` 标志解耦（前置修正）

- 原 `QSynEdit::leftSpaces(const QString&)` 在 `if (mOptions.testFlag(AutoIndent))` 内才统计行首空白列数，导致临时关闭 `AutoIndent` 时返回值恒为 0，后续缩进/空格差值计算错乱。
- 现 `leftSpaces` 无条件如实统计空格与 Tab（按 `tabSize()` 折列）；是否执行自动缩进改由各处理块显式决定（临时设置/恢复 `EditorOption::AutoIndent` 标志位），两者职责分离。

### 触发执行点（QSynEdit 内部，均用 `finally` 恢复临时 `AutoIndent` 标志）

- **回车 `doBreakLine`**：`runEnterAction = mOptions 的 AutoIndent 位 && onEnter && enterAction != KeepUnchanged`，在本次 `doBreakLine` 期间把 `AutoIndent` 临时设为 `runEnterAction`，走原换行/缩进计算。末尾 `!mUndoing && runEnterAction && enterAction == AutoFormat && notInComment` 时以刚结束的上一行 `mCaretLine - 1` 调 `autoFormatLineRange(completedLine, completedLine, true)`。
- **粘贴 `doPasteFromClipboard(bool forceVerbatim = false)`**：`runPasteAction = !forceVerbatim && mOptions 的 AutoIndent 位 && onPaste && pasteAction != KeepUnchanged`；插入期间 `AutoIndent = runPasteAction`（`AutoIndent` 时由 `doInsertTextByNormalMode` 的逐行缩进逻辑完成自动缩进）。若 `runPasteAction && pasteAction == AutoFormat && 非列模式 && !mUndoing`，在 `endEditing()` 前对 `[firstLine..caretPos().line]` 调 `autoFormatLineRange(..., false)`（`firstLine` 取选区起点行或插入前光标行）。
- **原样粘贴命令**：新增公开 `pasteFromClipboardKeepOriginal()`（调 `doPasteFromClipboard(true)`），`MainWindow::on_actionPaste_indentation_triggered` 直接调用它，不再临时 `setAutoIndent(false)` toggle 全局开关。
- **特殊字符 `doInputStr`（`:`、`*`、`{`、`}`、`#`）**：按字符选对应场景（`:`→Colon、`*`→Star、其余→BraceHash），`specialOn = onX && xAction != KeepUnchanged`；临时设 `AutoIndent = runSpecialAction` 包住原特殊字符缩进块并恢复；块后 `runSpecialAction && specialAction == AutoFormat && language == CPP` 时对 `oldCaretY` 单行调 `autoFormatLineRange(oldCaretY, oldCaretY, true)`。
- **拖放 `dropEvent`**：对非列模式插入，`runDropAction = onDrop && dropAction != KeepUnchanged`，`doDropAutoFormat = runDropAction && dropAction == AutoFormat && 非列模式`；临时设 `AutoIndent = runDropAction`（`finally` 恢复）包住 `beginEditing()` 到文本插入块，在 `endEditing()` 前若 `doDropAutoFormat` 对目标插入范围 `[pos.line .. pos.line + text.size() - 1]` 调 `autoFormatLineRange`（列模式仅做 `AutoIndent` 开关控制的插入不跑自动排版）。

### `Editor::autoFormatLineRange`（局部、快路径、光标映射）

- 前置守卫：只读、无 document/syntaxer 或非 C++ 语言直接返回。
- **基于 `evalExpression` 的类型消歧提示（`CodeFormat::buildExprTypeHints`）**：当 `useParserSemantics && mParser && !mParser->parsing()` 时，对目标区间（`lineRange`，通常为 1 到数行，而非整个上下文窗口）内 `*`/`&`/`&&` 左侧紧邻的标识符或 `A::B` 限定名链（跳过 `.`/`->` 后成员名与 `tokensComplete=false` 行）调用 `parser->evalExpression`，把结果按当前窗口内 token 位置写入 `identifierIsType`（`EvalStatementKind::Type` 写 `true`，`isValid()` 的其它结果如 `Variable` 写 `false` 覆盖旧 `::` 尾启发式，无法求值则不写）。
  - 不使用基于 AST 行列范围的 `braceKinds` 或 `buildParserSemanticHints` 位置提示（回车插入换行后下方行号相对 AST 已偏移），也不调 `freeze()`：`evalExpression` 和 `findScopeStatement` 内部自带 `mMutex` 锁并在 `mParsing` 时立即返回空结果，非阻塞、不等待后台解析、不触发 reparse。
  - 单次调用最多 `maxQueries=64` 次 `evalExpression`（超出即停），同行内相同限定名经 `QHash` 去重缓存；`findScopeStatement` 每行最多查一次。由此未 parse 的新行上 `ns::Foo *p1` / 嵌套类型 `A::B* C` 与静态成员/变量乘法 `ns::MAX*count` / `A::B * C` 都能按 parser 语义区分；`Foo bar(a*b)` 双普通标识符仍按纯词法保守处理。
- 上下文窗口：取 `[max(0, firstLine - 200), min(count-1, lastLine + 1)]` 作为 `req.lines` 快照 token，同时把 `req.lineRange` 设为 `[firstLine-winStart, lastLine-winStart]`。上方上下文行给 FSM 提供括号栈缩进基准，而 FSM 三层 Piece A/B/C 编辑区间严格只落在 `lineInRange` 内，上下文行与下一行绝不改动。
- `singleLineOnly=true`（回车与单行特殊字符触发）强制 `preserveBraces=true`、`ReflowMode::KeepUserBreaks`、`compressBlankLines=false` 且所有 `afterDefBlank` 置为 `Keep`。契约：单行自动排版**只改目标行的行首缩进和行内空格**，不断行、不并行、不自动增删行，也不应用空行压缩/定义后空行规则。
- 目标片段提取：`applyReplacementsToLines` 得到窗口输出文本后，按输出各行起始偏移截取第一个目标行到目标末行末尾的子串 `outSpan`（不含尾换行）。所有编辑都在目标区间内部，窗口外的行在输出文本与最终文档中逐行对齐。
- 光标映射：用 `mapOffsetThroughEdits` 把原光标在窗口原文中的偏移按替换区间映射到输出文本偏移，再换算成 `(winStart + outLine, ch)` 得到最终文档中的精确光标列行（粘贴后光标仍跟在粘贴内容后）。
- 写入与撤销：若 `outSpan` 与目标行原拼接文本相同则直接返回；否则调用 `QSynEdit::replaceLineSpan(firstLine, lastLine, outSpan)`（内部临时关 `AutoIndent` 用 `setSelText` 局部替换行内容）再 `setCaretPos(mappedCaret)`。排版在外层触发命令的 `beginEditing` 块内执行，与本次输入/粘贴合并为**一次 undo**。

### 设置页（Editor 组 → Auto Format）

- 页面 `AutoFormatWidget`（`src/settingsdialog/autoformatwidget.{h,cpp,ui}`），在 `SettingsDialog::optionDialog` 注册在 **Editor** 组、名称 `tr("Auto Format")`，紧挨 `Editor General`。顶部无主 `Auto indent` 总开关。
- 顶部第 0 行复选框 `chkIndentFromEditor`（源串 `Use document indent style to calculate indentation`，中文“使用文档原有缩进方式计算缩进”）：读写 `CodeFormatterSettings::formatOptions().indentFromEditor`（键 `CodeFormatter/format_indent_from_editor`，手动重排与交互式 `autoFormatLineRange` 经 `effectiveFormatOptions` 共用此字段）。`doSave` 在 `pSettings->codeFormatter().formatOptions()` 最新值上只改该字段后保存，不覆盖其它 `CodeFormatter` 字段。
- 触发网格 `grpTriggers` 下使用 `QGridLayout`（`triggersGrid`）：第 0 行表头 `Trigger` / `Action`，第 1–6 行依次为 6 个场景（objectName 固定 `chkOnEnter/cbEnterAction`、`chkOnPaste/cbPasteAction`、`chkOnDrop/cbDropAction`、`chkOnBraceHash/cbBraceHashAction`、`chkOnColon/cbColonAction`、`chkOnStar/cbStarAction`），下拉用 `itemData` 存 `InputFormatAction` 值。每个勾选框 `toggled` 以对应 `combo` 为 receiver context 连接 `combo->setEnabled`，只控制本行下拉启停。下方提示标签说明三个动作含义、各场景独立、以及代码片段/补全/查找替换不套用这些规则。
- `doSave()` 写回 `inputFormatOptions`（6 个开关与 6 个动作）后调 `editor().save()`，并写回上述 `indentFromEditor` 调 `codeFormatter().save()`，并在 `pMainWindow` 非空时调 `updateEditorSettings()`（内部 `mEditorManager->applySettings()` 立即刷新已打开编辑器）。

### 格式化选中区域命令（Reformat Selection）

- `MainWindow` 新增 `actionReformat_Selection`（文本 `Reformat Selection`，无默认快捷键），放在 Code 菜单 `actionReformat_Code` 下方和编辑器右键菜单 `Reformat Code` 下方（不加入工具栏，避免挤占图标栏）。
- 槽 `on_actionReformat_Selection_triggered` 调 `e->reformatSelection()`（默认 `doReparse=true`）。无编辑器分支禁用；有编辑器时与右键菜单均要求 C/C++ 后缀文件且 `hasSelContent()` 才启用；`reformatSelection` 自身在无选区时也是 no-op。
- 回写沿用 `QSynEdit::replaceContent`（选区跨多行排版需要时整条替换），结果只有一条 `ReplaceContent` undo，保留 caret 与 topLine，断点/书签集合不做 toggle。

## 4. FSM 排版模型与不变式

### 不变式（测试强制断言）

- 所有 `TextReplacement` 区间互不重叠且按位置升序；被替换的原文区间与 `newText` 都必须是纯空白（空格/Tab/换行）。所有编辑区间与替换文本均为纯空白，因此非空白字符序列在排版前后完全一致；除 `AfterHash` 预处理指令外（见 Piece D），`mTokens` 中非空白 token 的文本也逐字一致（测试对 `TokenType::Preprocessor` 指令头 token `#  if` 剥离内部空格后按 token 顺序比对，其它 token 逐字节比对，并断言所有编辑区间/新文本均为纯空白且升序不重叠）。
- 对纯 token 输入（无 hints），同一选项重复排版满足幂等；给定固定 hints 时对同一输入结果确定。

### token 收集与指令行保护

- `BatchFSM` 从每行 `LineTokensInput.tokens` 跳过 `Space` 收集扁平 `FTok`；`end` 取下一个 token 的 `pos` 或行尾，与 `mTokens` 平铺不变式一致，不重跑词法。
- 预处理指令行保护：先按 `TokenType::Preprocessor` 或 `isDirectiveStateValue(lexState)` 标记 `dir`，再做行级传播（含以 `\` 结尾的续行宏后续行）把 `dir` 扩展到该行所有 token（防止在 `#include "..."` 内插空格）。`PreprocessorIndentMode` 共 4 值：`None=0`（UI `保持不变`，对应 `PPDIS_Leave`）完全保留指令行原有空白，`BeforeHash=1` 按 `#if` 条件层级在 `#` 前缩进，`AfterHash=2` 在 `#` 后按条件层级缩进，`FlushLeft=3`（对应 clang-format `PPDIS_None` 顶格语义，UI `让 '#' 顶格到行首`）清空指令行首空白让 `#` 位于第 0 列、不动 `#` 后原有空白（实现复用 Piece A 清空行首且不触发 Piece D）。开启 `BeforeHash`/`AfterHash` 时仅对行首以 `#` 开头的指令首 token 调整空白（见 Piece A/D），其它相邻间距一律保持。注意 `CppSyntaxer::procDirective` 把 `#  if`（含 `#`、内部空格、指令关键字）合并为一个 `Preprocessor` token。

### 三层互不重叠的空白编辑片

每对相邻非空白 token `(prev, cur)` 至多发下列互不重叠的编辑之一：

- **Piece B（跨行空白）**：仅当 `cur` 是某行第一个非空白 token 时考虑，区间 `[prev.end, (cur.line, 0))`。`preserveBraces` 为 true 时 `decideBreak` 一律 `keep`；非保留花括号模式下按块类别、`else`/`catch`/闭合 `}` 等规则输出换行或空格，随后再叠加结构预计算的边界策略（`mPairAct`/`mPairGap`，见下）。跨行拼接（`joinB`）时 Piece A 对原行首空白发出空串替换以清掉遗留空格（避免拼接后出现双空格）。
- **Piece A（行首缩进）**：`[0, cur.start)`，仅当 Piece B 未插入空格连接时发出。普通行缩进取 `computeIndent`（块栈 `indentNamespaces`/`indentClasses`/`indentSwitchCase`/`accessModifierIndent`）；**续行识别**：首行 token 且非收尾 `)`/`]`/`}`，前一行非空 token 为非指针/非单目二元运算符、或逗号且最内层栈帧为 `Paren`/`Bracket`（逗号续行只用于括号参数/实参列表，枚举 `{}` 内成员逗号与收尾 `};` 均走普通块缩进），或本行首 token 为二元运算符时，行首缩进改用 `computeContinuationIndent`（与 Piece C 折行续行缩进一致，保证折行输出在 PASS 2 不被 Piece A 抹回块基缩进）。字符串/字符/注释行首不改。对于 `preprocessorIndent=BeforeHash` 的 `#` 行首 token，行首空白改为按 `#if` 条件嵌套深度计算的 `indentString(depth * mStep)`；`AfterHash` 时改为空串让 `#` 顶格。
- **Piece D（AfterHash 指令内 `#` 后空白，唯一特例）**：当 `preprocessorIndent=AfterHash` 且 `cur` 是行首指令 token 时，取 `[cur.start + 1, kwStart)`（`#` 后到指令关键字前的纯空格/Tab 区间），在 Piece A 之后、Piece C 之前发出替换为 `lineDepth * mStep` 个空格（`kwStart` 之前扫描连续空格/Tab 并用 `isHorizontalWs` 校验）。该区间与 Piece A `[0, cur.start)` 不相交、首 token 行不发 Piece C，因此所有编辑仍升序不重叠且纯空白替换，不改动任何非空白字符。条件层级 `mPpLineDepth` 在 `collectTokens` 后预计算：`#if/#ifdef/#ifndef` 后深度 +1，`#endif` 先 -1 再取本行层级，`#else/#elif` 本行层级取 `max(0, ppDepth-1)`（其后续行内容仍处于 `ppDepth` 层），其它指令取当前 `ppDepth`——即缩进由预处理条件层级决定，与所在 C++ 函数块缩进解耦。
- **Piece C（行内空白）**：仅当 `!prev.dir && !cur.dir` 且区间为水平空白时发出，区间 `[prev.end, cur.start)`。`decideInline` 处理指针/引用对齐（`PointerAlign` 三种：`LeftStar`=`int* p`、`MiddleStar`=`int * p`、`RightStar`=`int *p`）、单目/后缀运算符、二元运算符、`::`、模板尖括号保守判断、括号内空格、初始化列表花括号、逗号/分号/冒号、注释相邻空白（相邻 Comment 强制 Keep）、`columnLimit`/`ReflowMode` 超限折行。`canNoSpace` 防止去空格后重词法化成另一个 token（标识符粘连、`++` 合并、`/` 拼接成注释等）。三态空格（`SpaceMode`：`Keep=0` 保持原空白、`Space=1` 加空格、`NoSpace=2` 去空格，统一经 `spacingForMode` 映射）作用于 6 项（另加初始化列表内侧）：控制头 `(` 前 `spaceBeforeParenControl`、圆括号内侧 `spaceInsideParens`（仅 LParen/RParen 相邻边界，NoSpace 仍走 `canNoSpace` 保护）、初始化列表 `{` 前 `spaceBeforeInitListBrace`、初始化列表内侧 `spaceInsideInitBrace`（非空 `{...}` 的 `{` 后与 `}` 前；空 `{}` 恒不插空格）、二元运算符两侧 `spaceAroundBinaryOps`（`isBinarySymbolOp` 表含 `=`/`+`/`*`/二元 `&`/比较/逻辑/位运算/移位/复合赋值等符号；未标 `RolePointer` 的 `&`/`*` 在此处理）与逗号后 `spaceAfterComma`。
- **访问标签偏移与折行运算符方向**：访问标签（`isAccessWord` 且后跟 `:`）缩进列数取 `classCol + max(0, accessModifierIndent)`（`classCol` 为最内层 `Class` 块帧以下的外层块缩进累计，即外层 `class` 关键字所在列；`accessModifierIndent=0` 与类对齐、`1` 对应 Google 1 空格、`mStep` 对应完整成员缩进）。折行（`ReflowMode::ReflowToColumnLimit` 且 `columnLimit > 0`）默认在超限处逗号或二元运算符后换行；`breakBeforeBinaryOperators=true` 时改为在非指针/非单目二元运算符 `c` 前换行（`breakBefore` 操作符放下一行首，符合 WebKit 左运算符规范）。

### 空行压缩与定义后空行规则（空行专门配置）

- `FormatOptions` 字段与持久化（均在 `CodeFormatter` 组）：
  - `compressBlankLines`（键 `format_compress_blank_lines`，默认 false）与 `maxBlankLines`（键 `format_max_blank_lines`，1..10，默认 1）：压缩非指令行 token 之间的连续空行到最多 `maxBlankLines` 个空行。
  - `afterDefBlank`（`std::array<AfterDefBlankMode, size_t(DefBlankCategory::Count)>`，`AfterDefBlankMode`：`Keep=0` 保持原样、`Ensure=1` 加空行、`Remove=2` 去空行；默认全部 `Keep`），4 个键 `format_after_blank_{function,type,namespace,extern}` 由固定 `kAfterBlankKeys` 表循环读写，加载时 `qBound(0..2)`。
- **4 个独立类别（`DefBlankCategory`）**：`Function`（非 lambda 函数体定义，排除 lambda 表达式体以免在 `};` 内/前插空行）、`Type`（**class / struct / union / enum 合并为一族统一设置**，含 `typedef` 类型定义）、`Namespace`（含匿名 namespace）、`ExternBlock`（`extern "C"` 等链接块）。控制块（`if/for/while` 等）和普通变量声明不在类别内。
- **分类与锚点预计算（`computeAfterDefCategories`，在 `annotate` 后调用一次）**：
  - 候选只取匹配开括号 `open` 带 `RoleBlockBrace` 的 `RBrace` token（注意 `RoleBlockBrace` 标志在 `{` token 上，不在 `}` token 上）；`open.bcat` 为 `Enum` 或 `Class` 统一归为 `Type` 一族，不再细分 struct/class 关键字（无 `classHeaderCategory`）。lambda 通过表头回扫捕获括号 `]`（排除标识符/数字/`(`/`[`/`>` 后的下标括号）识别并排除出 `Function`。
  - `Type` 类别的锚点是整个类型定义收尾的 `;`（含 `} a, *b;` 声明符列表之后的 `;`）：从 `}` 向后在 `()`/`[]` 深度 0 且未遇 `{}` 的 64 token 窗口内找 `;`；找不到则保守不写锚点。这样空行加在 `};` 之后，绝不会插到 `}` 与 `;` 之间（`}` 与 `;` 分行时也保持相邻）。
  - `Function`/`Namespace`/`ExternBlock` 的锚点是收尾 `}`（若 token 流中紧邻下一个 token 就是 `;` 则取该 `;`）。锚点记录为 `mAfterDefCat[anchorTokenIdx] = category`（同一下标已写入时不重复覆盖）。
- **作用区间与定点幂等公式**：空行数 `origBlank = cur.line - prev.line - 1`（跨行非空白 token 对 Piece B 的空白跨度，不含 `cur` 行首缩进——`cur` 行首缩进仍由 Piece A 负责，`joinB` 因换行文本恒为 false 而互不重叠）：
  - `Keep`：类别本身不改动边界；若全局压缩开启且 `decideBreak` 选择保留原空白（`!bDec.change`）且 `origBlank > maxB`，把 Piece B 文本设为 `"\n"*(maxB+1)`。`decideBreak` 自己选择的换行/并行文本最多 1 个换行符（不超过 `maxB`），不覆盖以免和 `decideBreak` 在花括号边界打架。
  - `Remove`：恒把 Piece B 文本设为 `"\n"`（0 空行但保留换行，不并行）。
  - `Ensure`：目标空行数 `want = max(origBlank, 1)`，若全局压缩开启再取 `min(want, maxB)`（`maxB >= 1` 故仍 ≥1），恒把 Piece B 文本设为 `"\n"*(want+1)`——重算时 `origBlank` 已是 `want`，算出的文本与上一遍逐字相同，构成定点。`Ensure` 的语义是“至少保证一个空行”（原有多余空行在全局压缩关闭时保留）。
  - **Piece C 对称处理（保证跨预设幂等）**：嵌套定义中内层函数 `}` 与外层 `}` 在原输入同一行时，`preserveBraces=false` 预设会先由 Piece C（`decideInline`）拆成两行。若 Piece C 的 `cDec` 含 `\n` 且左 token 锚点类别为 `Ensure`，在 Piece C 换行文本里同步展开 `want`（`Ensure` 在 Piece C 恒为 1 并按压缩上限截断）个换行前缀，保留 `cDec` 原有缩进后缀。PASS1 即产出最终空行布局，PASS2 转为 Piece B 处理后输出与 PASS1 完全一致。
  - 指令行保护：边界任一端 `dir` 为 true 时跳过上述空行覆盖，预处理行相邻空白保持原策略。替换区间与文本仍全部只含空白，非空白 token 序列不变。
- **触发范围**：手动重排（`reformat`）、选区重排（`reformatSelection`）以及 `AutoFormat` 粘贴（`singleLineOnly=false`）按用户设置应用这些规则；**回车单行自动排版（`singleLineOnly=true`）显式禁用这些规则**，只改缩进与行内空格。

### 指针/引用共享对齐与形参表消歧

- **指针 `*` 与引用 `&`/`&&` 共用 `pointerAlignment`**（不单独设引用对齐下拉），但必须正确识别引用声明并应用该设置。FSM 补强：
  - `isTypeCtxWord` 已含 `const`/`volatile` 等限定词；模板闭合 `>`/`>>` 带 `RoleTemplate` 且后跟 `*`/`&`/`&&` 时标 `RolePointer`；`decideInline` 的 `p.role & RoleTemplate` 模板间距分支加守卫 `!(c.role & RolePointer)`，使模板右尖括号后的 `*`/`&` 落入 `RolePointer` 分支按对齐设置排距（修掉 `Foo<int>&r` 在 RightStar 下被模板块粘成 `Foo<int>&r` 的问题）。
  - 限定类型名 `ns::Foo& r` 无提示时，要求 `::` 后跟标识符且再往后是 `;`/`=`/`[`/`(`/`{`/`,` 声明符尾才认 `RolePointer`，避免误伤 `ns::x & y` 变量位运算；类型关键字后的括号声明符 `int (&r)` 标 `RolePointer`（括号后直接跟 `&` 无空格规则保留 `(&` 贴合）。
  - `RolePointer` token 后紧跟 `)`/`,`/`;` 时强制无空格（无名指针参数 `void f(A*)` 不输出 `A* )`）。一元地址 `&x`（`expectOperand` 且无 ptr 角色）保持 `RoleUnary` 后无空格；`a & b`、`a*b`、`a&&b` 等二元运算保持二元空格不受指针对齐影响。

- **纯词法形参表识别（`computeParamParens`，在 `annotate` 括号配对与模板尖括号标记后、主 role 循环前运行）**：给无歧义的参数列表开括号 `(` 标 `parenParam=true`：
  - 函数名标识符 `p` 前一个是类型关键字（`void f(`、`int f(`）、指针/引用符号（`A* f(`）或带 `RoleTemplate` 的 `>`/`>>`（模板返回类型/模板函数名）；
  - lambda 捕获后 `](`、函数指针声明符 `(*fp)(` 的内层形参 `(`（前一对括号后紧跟 `*`）、限定名 `void ns::f(`（作用域前是类型/指针符号）与构造 `C::C(`（作用域标识符与函数名相同）、`operator*` 等 `operator...` 关键字后的 `(`；
  - 控制语句 `if/for/while/catch/switch` 的 `(` 明确排除。两个普通标识符紧邻的 `Foo bar(` **不标 `parenParam`**（与变量直接初始化 `Foo bar(a*b)` 词法不可区分）。
- 主 role 循环用 `openParenIdx` 维护最内层未闭合 `(` 栈：当 `*`/`&`/`&&` 左邻是 `Identifier` 且无 `identifierIsType` 提示、最内层括号是 `parenParam` 时，只有处于参数类型位置（`p` 紧跟形参 `(`、形参分隔逗号后或带限定词的参数类型位）才置 `RolePointer`。因此 `void f(A*B)` 无 parser 也排成 `A* B`（随对齐），而 `f(a*b)`、`ns::g(a*b)`、`obj.m(a*b)` 保持 `a * b`；嵌套默认参数 `void f(A* p = g(a*b))` 内层最内层 `(` 是调用 `g(` 时 `a*b` 仍按乘法。删除了 `p` 为 Identifier 时永不成立的死分支 `else if (pp && expectOperand && ...)`（Identifier 处理后 `expectOperand` 恒为 false）。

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
  - 函数参数遍历 `FunctionStatement::parameters`：按 `ParameterInfo::position`（声明符名位置，宏展开可能偏移列）在同名 `Identifier` token 中取距 `position.column` 最近者，标 `false` 并同样回走标记参数类型标识符；`statementIsValueDecl` 也包含 `StatementKind::Parameter`（`statementList()` 的 `forEachStatement` 会为函数原型列出参数 `Parameter` 节点——原型本体的 `Function` 节点不一定在该遍历顶层出现，实测原型对应的参数节点命令名为形参名，`Parameter` 分支即可把参数名标 `false` 并回走标出参数类型名 `A`）。
  - 对 `Function` 族语句额外从函数名标识符回走调用 `markTypeBeforeDeclarator` 标记函数返回类型标识符为类型（仅限 `Function` 族，不会把普通变量的类型名当函数返回类型混淆）。
  - **parser 判定与格式化的关系**：parser 通常能把函数原型和变量定义区分开（如 `Foo varEq = a*b` 为变量声明节点、`Foo proto(A*B)` 有对应参数节点），提示驱动 FSM 输出一致结果；但 parser 对本身语法可双解的 `Foo varParen(a*b)` 可能判成原型（产生形参类型 `a` 的提示），此时排版忠实跟随 parser 分类。所有提示只影响间距，不改变非空白 token。
- 提示是“建议”而非语义权威：FSM 所有替换仍只覆盖空白，错误/过期/部分 hints 也不会改变非空白 token 序列。

### Parser 缺失/异常时的行为（有正式测试覆盖）

- 无 parser（`mParser == nullptr`）、parser 正在后台解析（`mParser->parsing()`）、文件已修改尚未重解析（`mModifiedYetNotReparse`）或 `parser->freeze()` 失败：均不传 hints 或得到空 hints，直接走纯 token FSM 排版。
- `#include` 头文件不存在：parser 预处理器记录缺失 include 但可继续解析后续声明时，仍提取能匹配到真实 token 的提示；匹配不到的位置回退 FSM 启发式。
- 语法错误（未闭合括号、`(` 未配对、多余 `}`）：括号配对失败的 scope 不写 `{` hint；未闭合 `(` 可能使后续行 continuation 缩进变大，但 token 序列不变、仅空白替换的不变式始终成立，未出错行的常规空格规范化照常完成。

## 6. 设置、预设与持久化

- 预设数值来源（已逐项按官方规范核对，不再照搬 AStyle 默认；`indentNamespaces` 为 false 的 LLVM/Google/WebKit/Mozilla 均有官方依据）：
  - `LLVM`：`getLLVMStyle` 与 [LLVM Coding Standards](https://llvm.org/docs/CodingStandards.html)（`preserveBraces=false` 全 Attach、`RightStar`、`indentSwitchCase=false`、`indentNamespaces=false`、`accessModifierIndent=0`、列宽 80）。
  - `Google`：[Google C++ Style Guide](https://google.github.io/styleguide/cppguide.html) 与 `getGoogleStyle(LK_Cpp)`（`LeftStar`、case 缩进、namespace 不缩进、`accessModifierIndent=1` 即官方“缩进 1 空格”条款、列宽 80）。
  - `WebKit`：[WebKit Code Style Guidelines](https://webkit.org/code-style-guidelines/) 与 [WebKit 官方 `.clang-format`](https://raw.githubusercontent.com/WebKit/WebKit/main/.clang-format)（仅函数 `{` Break，其余块 Attach；`indentNamespaces=false`、`indentSwitchCase=false`；`spaceBeforeInitListBrace=Space` + `spaceInsideInitBrace=Space` 对应 `Foo foo { bar };`；`columnLimit=0` 无上限；`breakBeforeBinaryOperators=true`）。注意 clang-format 内建 `getWebKitStyle` 的 `NI_Inner` 与官方规范矛盾，本预设以官方为准。
  - `Mozilla`：现行 [Firefox 官方 `.clang-format`](https://raw.githubusercontent.com/mozilla-firefox/firefox/main/.clang-format)（`BasedOnStyle: Google` → 全 Attach、`LeftStar`、case 缩进、namespace 不缩进、`accessModifierIndent=1`；覆盖 `ColumnLimit: 80` 与 `IndentPPDirectives: AfterHash` → `columnLimit=80`、`preprocessorIndent=AfterHash`）。
  - `Linux`：[Linux kernel coding-style.rst](https://github.com/torvalds/linux/blob/master/Documentation/process/coding-style.rst)（函数 `{` Break，控制/结构体/else 等 Attach；`*` 随变量名 `RightStar`；`case` 与 `switch` 同列 `indentSwitchCase=false`；列宽 80）。内核规范为 C 规范，namespace 规则不作规定保持 `false`。
  - `Stroustrup`：[Stroustrup C++ Style and Technique FAQ](https://www.stroustrup.com/bs_faq2.html) `<pre>` 示例与 clang-format `BS_Stroustrup`（类/控制块 `{` Attach，函数 `{` Break，`else`/`catch` Break，`int* p` → `LeftStar`）。
  - `Microsoft`：clang-format `getMicrosoftStyle`（Allman 式各块 Break 与 else/catch Break、列宽 120、`spaceBeforeParenControl=Space`、`RightStar`、`indentSwitchCase=false`、`indentNamespaces=false`、`accessModifierIndent=2` 对应 `-2` offset 在 4 空格成员缩进下距类 2 列）。
  - `Allman`/`Attach`：`indentNamespaces=true`（按块风格直觉设定的约定值，非官方 namespace 条款）；其余花括号位置按各自命名风格（Allman 全 Break、Attach 全 Attach）。
- **结构边界策略（`computeBoundaryPolicies`，在 `annotate()` 后运行；仅当 `!preserveBraces` 时启用，交互式回车单行自动排版强制 `preserveBraces=true` 故不受影响）**：预计算数组 `mPairAct`（以左 token 索引 `pi` 标记边界 `(pi, pi+1)` 的动作：`ActInline` 行内间隙、`ActNewlineBlock` 换行用块基缩进 `lineIndent`、`ActNewlineCont` 换行用 `lineBlockBase + mContIndent` 续行缩进、`ActBlank` 空一行）与 `mPairGap`（`ActInline` 的统一间隙文本，Piece B 与 Piece C 共用同一来源保证跨行/同行同结果）。区间合格性只依赖 token 索引/结构/文本长度，不依赖原输入行号（跨行或同行输入收敛到同一结果）：
  - 单行策略字段：`shortBlockRule`（`bcat==Control` 控制块花括号内部）、`shortFunctionRule`（`bcat==Function` 函数/lambda 体）、`shortStatementRule`（无花括号控制语句体 `if/for/while` 的 `)` 到 `;` 段），类型均为 `ShortLineRule {Keep, Expand, Merge}`（`shortStatementRule` 额外有 `ShortStatementRule::MergeIfNoElse`）。`Keep`（UI 标签 `Default brace rules`）= 不加覆盖、纯跟随常规花括号/语句规则。`Expand` 把非空块拆多行（`{` 后、`}` 前及块内顶层 `;` 后换行；空 `{}` 保持紧凑；无花括号体在 `)` 后换行）；`Merge` 把符合条件的区间压成一行（间隙取 `decideInline` 算出的行内间距，块边缘为 `{ ` 与 ` }`、空块 `{}` 或 `)` 后空格，并把 `{` 前边界一并设为行内空格使整块与头行真正合并为一行、不留半合并状态）。合并限制：区间 token 数 ≤64、不含注释/预处理/含换行 token/嵌套块花括号、圆括号方括号配对平衡且 `{` 前 token 行在范围内、估算字符预算 `chars <= limit`（`limit = columnLimit>0 ? columnLimit : 120`）。`MergeIfNoElse` 对带紧随 `else` 的 `if` 体不合并，对无 `else` 的 `if` 与 `for/while` 体合并。
  - `ctorInitBreak`（`CtorInitBreak`：`Keep`/`BeforeColon`/`BeforeComma`/`AfterColon`）：识别函数参数 `)` 与函数体 `{`、声明 `;` 或文件末尾之间的初始化列表 `:` 与顶层逗号（扫描跳过配对 `()`/`[]`/`{}`），对区间内 `[beforeColon .. bodyOpen-2]` 的**所有**相邻边界施加确定性覆盖（成员表达式内部统一 `inlineGap` 行内空格，因此输入任意断行位置都会收敛到同一布局）：`BeforeColon` 在 `:` 前换行（`:` 行缩进取 `lineBlockBase + mContIndent`，动作为 `ActNewlineCont`）、逗号后换行且成员行缩进再 +2 列对齐到 `: ` 之后的首个成员列（`ActNewlineColonAlign`，与 clang-format `BCIS_BeforeColon` 官方示例一致）、`:` 后空格；`BeforeComma` 在 `:` 前及逗号前换行、逗号后空格（`,` 在行首）；`AfterColon` 在 `:` 前空格、`:` 后及逗号后换行。换行缩进统一由纯块帧 `baseIndent` 累计（`lineBlockBase + mContIndent` 及固定 +2 偏移，不依赖括号 `alignCol`），且覆盖边界不走依赖 `firstOnLine` 的通用 `prevEndsCont` 规则。区间 token 跨度上限 80。
  - `breakAfterReturnType`（布尔，默认 false）：函数定义（由 `Function` 体 `{` 反查参数 `(` 与声明符起点 `fnStart`，跳过 `const`/`noexcept` 限定，支持 `ns::` 链与析构 `~`）在返回类型末 token 与声明符起点之间强制换行（`ActNewlineBlock`，与外层函数行同缩进）；构造函数（前邻 `{`/`:`/`;` 等）不触发。
  - `accessBlankBefore`（`AccessBlankBefore`：`Keep`/`BeforeEachExceptFirst`/`Remove`）：非紧跟类 `{` 之后的访问标签（`isAccessWord` 后跟 `:`）在标签前边界设 `ActBlank`（前加一空行）或 `ActNewlineBlock`（不留空行）；紧跟类 `{` 的首个标签前从不加空行；标签**后**的空行不受此选项影响。
  - 持久化键（`CodeFormatter` 组）：`format_short_block_rule`（缺键回退旧布尔 `format_keep_one_line_blocks`：true→Keep(0)、false→Expand(1)）、`format_short_function_rule`、`format_short_stmt_rule`（回退旧 `format_keep_one_line_stmts`）、`format_ctor_init_break`、`format_break_after_return_type`、`format_access_blank_before`；保存只写新键，不再写 `format_keep_one_line_*`。
  - 预设映射：`LLVM` 设 `shortFunctionRule=Merge`、`shortStatementRule=Expand`；`Google` 设 `shortFunctionRule=Merge`、`shortStatementRule=MergeIfNoElse`；`WebKit` 设 `shortFunctionRule=Merge`、`shortStatementRule=Expand`。
  - 预处理缩进预设值：LLVM/Google（继承 LLVM）/WebKit/Microsoft/Linux 均显式 `FlushLeft`（`#` 一律顶格第 1 列：Google 官方指南明文要求即使函数内部 `#` 也在行首，clang-format `PPDIS_None` 即顶格而非保留原样）；Mozilla 为官方 `AfterHash`；Red Panda/Allman/Attach/Stroustrup 默认 `None`（规范无统一 `#` 位置条款，保持原样）。
  - 连续 `=` 对齐（`alignConsecutiveAssignments`）：FSM 主循环先产生 `edits` 得 Phase 1 输出，再对候选赋值行计算 `=` 前 LHS token 在 Phase 1 输出中的精确显示列（左亲和 `mapOff`：`b < off || (b == off && a < b)`，避免零宽插入偏移；Tab 按 `tabWidth` 展开列宽）。分组条件：按 Phase 1 输出文本的行号相邻（对应原行号无空行且未被 Phase 1 合并到同一输出行，`=` 与其 LHS 末尾仍处同一输出行——防止把已合并到一行内的多个赋值 `=` 当多行对齐）、行首花括号深度一致、行首/行尾不直接是 `{`/`}`、非指令/注释开头行、`tokensComplete` 且行在 `lineRange` 内；每行需恰好 1 个括号/方括号深度为 0 的 Symbol `=`，其左 token 为 Identifier/`)`/`]`（排除 `=default`/`=delete`）。每组 ≥2 行时目标列 `target = max(lhsEndCol + 1)`，新间隙统一为纯空格 `spaces(target - lhsEndCol)`（≥1 空格）；把每组间隙区间直接写回已有同区间 edit 的 `newText` 或在不与任何已有 edit 重叠时按升序插入新 edit（范围不重叠性质不变）。目标列只依赖 LHS 末列，PASS 2 严格定点。仍未支持的后续项：`AllowShortBlocks` 与 `ShortBlock` 的 Empty-only/Inline-only 细分、lambda 独立短行选项、`EmptyLineAfterAccessModifier` 与 `EmptyLineBeforeAccessModifier::LogicalBlock`、penalty 最优折行规划、`IndentWidth` 随预设固定（宽度仍跟随文档或共享默认缩进）。
- `FormatOptions` 字段与默认值见 `codeformatter.h`；`defaults()`（预设名 `Red Panda`，`preserveBraces=true`）、`presetLLVM()`、`presetGoogle()`、`presetAllman()`、`presetAttach()`、`presetLinux()`、`presetStroustrup()`、`presetMozilla()`、`presetWebKit()`、`presetMicrosoft()`。
- `CodeFormatterSettings`（组名 `CodeFormatter`）持久化 `format_version=1` 与 `format_*` 键；`format_version < 1` 时按旧 `brace_style`（`FormatterBraceStyle` 0..16，与 `types.h` 枚举顺序一致）映射到最接近的预设，并读取旧 `indent_namespaces`/`indent_cases`/`indent_modifiers`/`align_pointer_style`/`break_max_code_length`/`max_code_length`，`presetName` 置为 `"Custom"`。
- 5 个空格三态字段用整数键 `format_space_mode_{paren_control,in_parens,init_brace,binary_ops,comma_after}`（0=Keep、1=Space、2=NoSpace）持久化，保存只写这 5 个新键；加载用 `-1` 哨兵判断是否缺键，前 3 项缺键时分别回退旧布尔键 `format_space_before_paren`/`format_space_in_parens`/`format_space_before_init`（true→Space、false→NoSpace）。
- **与 auto indent 的选项边界**：重排的结构开关（`indentNamespaces`/`indentSwitchCase`/`accessModifierIndent` 等）不与交互式 auto indent 共享（`CppIndenter` 不读 `FormatOptions`）；**缩进方式与宽度只在全局默认层共用**：Tab/Spaces 与宽度控件直接读写 `EditorSettings::defaultIndentType()`/`defaultIndentWidth()`（键 `Editor/default_indent_type`、`Editor/default_indent_width`，与新建文件默认缩进、`Editor Misc` 页同一份数据）。`CodeFormatterSettings` 不保存 `format_use_tabs`/`format_indent_width`/`format_tab_width`/`format_cont_indent`，只保存布尔 `format_indent_from_editor`。其它持久化键：`accessModifierIndent` 存整数列数键 `format_access_indent_cols`（缺键时回退旧布尔键 `format_indent_access`：true→`indentWidth`、false→0）；`preprocessorIndent` 存整数键 `format_pp_indent`（0..3，加载上限 clamp 到 3，缺键回退旧布尔 `format_indent_pp`：true→`BeforeHash`、false→`None`）；`spaceInsideInitBrace` 存 `format_space_mode_in_init_brace`；`breakBeforeBinaryOperators` 存布尔键 `format_break_before_binary_ops`（旧 `format_version<1` 迁移块中 `indent_modifiers` 映射为 0 或 4）。`alignConsecutiveAssignments`（布尔，默认 false，所有预设均 false）存 `format_align_consecutive_assignments`。
- **设置页组织：单页 + 顶部样式预设 + 页内 4 个 Tab + 共享底部高亮预览**。`optionDialog` 在 `Code Formatter` 组下只注册 1 个页面：`CodeFormatterWidget`（`src/settingsdialog/codeformatterwidget.{h,cpp,ui}`，名称 `tr("General")`，组名 `tr("Code Formatter")`）。原 4 个独立 `SettingsWidget` 页面类（`formattergeneralwidget` 等 12 个文件）已删除；`Editor` 组下的 `Auto Format` 触发策略页仍保持独立。
  - 布局自上而下：`.ui` 中的 `formPreset`（`QFormLayout`，第 0 行放 `Style preset` 标签和 `cbPreset`，预设名存 `itemData`）→ `QTabWidget`（objectName `tabWidget`，4 个 Tab 依次为 `General`、`Braces`、`Indentation`、`Blank Lines`，面板均为普通 `QWidget` 非 `SettingsWidget`）→ `Preview` 标签 → 共享的 `editDemo`（`.ui` 提升的 `Editor`）。
  - **单一 `mOptions` 数据源与原子保存**：整个页面只有一个 `FormatOptions mOptions` 和一套 `doLoad`/`doSave`。切 Tab 只切换显示面板和示例代码（`currentChanged` 触发立即 `updateDemo()`），**不重读设置、不覆盖未保存改动**。`collectOptions()` 从全部 4 个 Tab 的控件收集完整 `FormatOptions`（Mixed 的 `cbWrapType` 项 `itemData<0` 时跳过 `class_`/`enum_`）；`doSave` 把全部 `format_*` 与共享默认缩进一次性写回并保存（先 `editor().save()` 后 `codeFormatter().save()`），`codeFormatter().save()` 所有 `format_*` 键写盘一次完成。点 Apply/OK 保存当前页，Cancel 不写盘。
  - **预设与分项的关系（一次性模板填充，非持续继承）**：选 `cbPreset` 非 `Custom` 项时按工厂生成整套样式字段写入 `mOptions`（保留当前 `indentFromEditor`、`useParserSemantics`、`compressBlankLines`/`maxBlankLines`/`afterDefBlank` 和共享默认缩进），随后 `applyWidgets()` **立即刷新全部 4 个 Tab 的控件**，无需保存或切换页即可在任意 Tab 看到预设对应值；落盘仍在 Apply/OK。手动改动预设拥有的样式字段（指针对齐 `cbPointerAlign`、6 个空格三态 `cbSpace*`、`cbReflowMode`/`spinColumnLimit`、`chkPreserveBraces`、7 个花括号位置下拉、`chkKeepOneLineBlocks`/`chkKeepOneLineStatements`、6 个缩进风格开关）时 `presetName` 置 `"Custom"` 并同步顶部下拉（`QSignalBlocker` 防回环）；手动改动非样式字段（`chkUseParserSemantics`、共享默认 Tab/宽度 `chkUseTabs`/`spinIndentWidth`、空行规则控件）时只更新 `mOptions` 与预览，不改 `presetName`。
  - 各 Tab 字段：
    - `General`：指针/引用对齐 `cbPointerAlign`（`Pointer/reference alignment`）、6 个三态空格下拉（`cbSpaceBeforeParen`/`cbSpaceInsideParens`/`cbSpaceBeforeInitBrace`/`cbSpaceInsideInitBrace`/`cbSpaceAroundBinaryOps`/`cbSpaceAfterComma`，`itemData` 存 `SpaceMode`）、`chkBreakBeforeBinaryOperators`（折行运算符前断开关）、`chkAlignConsecutiveAssignments`（连续 `=` 对齐开关）、折行模式 `cbReflowMode`（选 `ReflowToColumnLimit` 才启用 `spinColumnLimit`）与 `spinColumnLimit`、普通复选框 `chkUseParserSemantics`（`useParserSemantics`）。
    - `Braces`：`chkPreserveBraces`（勾选即保留花括号行位置、禁用 `grpWrap`）、7 个位置下拉（`cbWrapFunction`/`cbWrapControl`/`cbWrapType`/`cbWrapNamespace`/`cbWrapExtern`/`cbWrapElse`/`cbWrapCatch`，Type 下拉统一写 `class_`/`enum_` 并支持 `Mixed` 保留）+ 3 个短行策略下拉（`cbShortBlockRule`/`cbShortStatementRule`/`cbShortFunctionRule`）+ `cbCtorInitBreak` 构造初始化断行下拉 + `chkBreakAfterReturnType` 返回类型换行复选框（均走 `onStyleEdited` 置 Custom）。
    - `Indentation`：首行标签为 `Indent style`（中文“缩进方式”）的 Tab/Spaces + 宽度行（`chkUseTabs`/`spinIndentWidth`，不带“默认”字样；Tab 时禁用宽度框，宽度 spin 绑定 `EditorSettings::defaultIndentWidth`）+ `spinAccessModifierIndent`（0..64 整数列偏移 `accessModifierIndent`） + `cbAccessBlankBefore`（访问标签前空行三态 `accessBlankBefore`）+ 各缩进复选框（`alignAfterOpenBracket`、`indentNamespaces`、`indentClasses`、`indentSwitchCase`）+ `cbIndentPreprocessor`（三态下拉：Keep unchanged / Indent before `#` / Indent after `#` → `PreprocessorIndentMode`）。`indentFromEditor` 勾选框在 `Editor → Auto Format` 页，本页 `collectOptions` 保留 `mOptions.indentFromEditor`。
    - `Blank Lines`：`grpCompress` 下 `chkCompressBlankLines` + `spinMaxBlankLines` + `labelBlankUnit`（勾选才启用后两者），`grpAfterDefs` 下 4 类下拉（objectName `cbAfterBlankFunction`/`cbAfterBlankType`/`cbAfterBlankNamespace`/`cbAfterBlankExtern`）。
  - **共享高亮预览**：`editDemo` 构造时设 `ColorManager`/`IconsManager`、`EditorSettings`+`applySettings()`、`CppSyntaxer` 与当前配色，关闭 autoReparse 与折叠、`readOnly(true)`（不建 parser）。示例文本随当前 Tab 切换（Tab 0 指针/空格/运算；Tab 1 花括号各块；Tab 2 namespace/class/switch 缩进；Tab 3 连续空行与各类型定义后空行），250 ms `QTimer` 去抖调用 `CodeFormat::scanTextForFormat` + `formatLines` + `applyReplacementsToLines` 后 `loadContent(out)`，Tab 切换立即刷新。
  - 所有新增 `tr()` 和 `.ui` `<string>` 源串已补齐到 `RedPandaIDE_zh_CN.ts` 与 `RedPandaIDE_zh_TW.ts`（运行时 context 为 `CodeFormatterWidget`（含 `fillWrapCombo` 的 `QCoreApplication::translate("CodeFormatterWidget", ...)`）、`AutoFormatWidget`、`SettingsDialog`、`MainWindow`；废弃的 3 个本次新增 context 已从 `.ts` 清理，HEAD 遗留的同名旧 context 原样保留），词条无重复，lrelease 编译后已验证全部 97 个 `(context, source)` 在构建产出的简中 `.qm` 中均有非 unfinished 译文。

## 7. 测试位置与验证

- `test-editor` / `TestCodeFormatter`（`RedPandaIDE/test/test_codeformatter.{h,cpp}`）：基础/预设、花括号、初始化列表/lambda/指针、for 分号/预处理/注释、无花括号控制体缩进、`tokensComplete=false` 行不动、行范围限制、列宽折行、合成 hints、跨预设不变式与幂等、`test_apply_indent_settings_mapping`、空行测试，以及语义提示与新增消歧用例：
  - `test_pointer_decl_vs_multiplication_semantic_hints`；
  - `test_syntax_error_and_missing_include_fallback`（缺失头文件+语法错误+无 hints，宏字符串化与续行宏空白不动）；
  - `test_partial_and_wrong_hints_keep_token_invariants`（部分/错误 hints 不变式）；
  - `test_real_parser_hints_with_missing_header_and_errors`（真实 `CppParser` 阻塞解析 + 缺失头文件下提取 `A*B` 类型提示与 hints 排版，及语法错误代码 hints/无 hints 两路径）。
- `test-editor` / `TestEditorManagerReparse`：`test_enter_auto_format_eval_type_hints_unparsed`（真实 parser 基线解析后，在未重解析的新内容行上回车自动排版：`ns::Foo *p1` → `ns::Foo* p1`、`Outer::Word *p2` → `Outer::Word* p2`，而 `ns::MAX*count` / `Outer::scale*x` 静态成员保持 `*` 乘法空格；断言期间 `parseFinished` 触发 0 次且 parser 不在解析，结束后解析器重置清理）；`test_special_char_and_drop_scenarios`（`#`/`:` 在各自开关关闭与 `setAutoIndent(false)` 下按场景配置执行缩进、`KeepUnchanged` 不动、DropEvent 拖放默认缩进/可选 `AutoFormat`/`KeepUnchanged` 三态、`leftSpaces` 在 `AutoIndent=false` 下仍如实返回列数）；`test_reformat_and_save_reparse_once_without_switch`（reparse 次数、`autoReparse` 不切换、无变化不重写 Document、保存格式化只重解析一次）与 `test_reformat_with_missing_header_and_syntax_errors`（`Editor` 端到端：缺失头文件+语法错误下带 parser 与无 parser 两条路径、单步 undo 精确恢复原文、token 序列不变）。
- `test-editor` / `TestEditorDisplay::test_reformat_restores_view_state`：排版改变空白后 caret 与滚动位置保持。
- `test-widgets` / `TestWidgets::test_reformat_shares_default_indent_options`：验证 `Editor::reformat` 在 `indentFromEditor=false` 时取共享全局默认 Spaces 宽度而非文档宽度、在 `indentFromEditor=true` 时取文档宽度、Tab 全局默认忽略过期的 Spaces 宽度而用 `tabWidth` 生成 `\t`；并验证合并后 `CodeFormatterWidget` 的共享默认缩进控件与 `EditorSettings` 默认值双向读写、重载刷新及 ini 中无重复 `format_use_tabs`/`format_indent_width` 键。
- 回车/粘贴/选区分支补齐覆盖（`TestEditorManagerReparse`）：
  - `test_auto_format_line_on_enter_and_policy` 显式独立覆盖：`enterAction=AutoIndent`（`onEnter=true`、库级主开关开）新行精确缩进 4 空格且上一行 `    int a=1;` 内部空格不变、一次 undo 恢复；`enterAction=KeepUnchanged` 且 `onEnter=true` 新行为空（不缩进不排版）且上一行不变、一次 undo 恢复；`onEnter=false` 且 `enterAction=AutoFormat` 开关独立关闭同样不动上一行且不缩进。
  - `test_paste_auto_indent_and_column_paste`：此前零覆盖的 `pasteAction=AutoIndent` 端到端分支（开启时粘贴行得到 4 空格缩进但 `x=1` 内部空格不排版、主开关 `setAutoIndent(false)` 关闭时完全原样粘贴，均一次 undo 恢复）；`AutoFormat` 粘贴后光标精确落在最后一个格式化粘贴行末尾；列模式粘贴（`SelectionMode::Column`）与 `TextSyntaxer` 非 C++ 语法器下即使 `pasteAction=AutoFormat` 也不插入行内空格（不跑 FSM）。
  - `test_reformat_selection_edges_and_reparse`：反向选区、半行起止选区按整行范围格式化且一次 undo、无选区 no-op（原有）、`readOnly` 完整 no-op、非 C++ 语法器完整 no-op，以及默认 `doReparse=true` 下 `parseStarted` 恰好触发 1 次并完成重解析。
  - `MainWindow` 菜单 `actionReformat_Selection` 的启用状态薄胶水未在测试目标链接（测试目标以 `pMainWindow=nullptr` 桩链接），其底层全部条件已由上述 Editor 级测试覆盖。

- `test-editor` / `TestEditorManagerReparse` 新增：
  - `test_reformat_selection_only_formats_selected_lines`：选区行范围只排选中行、选区末端第 0 列排除下一行、无选区 no-op、一次 undo 恢复。
  - `test_auto_format_line_on_enter_and_policy`：新 `EditorSettings` 默认值（`enterAction`/`pasteAction` 均 AutoFormat）、上下文窗口下 4 空格缩进保持与单行不拆行、回车+排版一次 undo 恢复、真实 parser + autoReparse 下回车自动排版完成、动作 `AutoIndent`（在 `setAutoIndent(false)` 下仍按场景开关生效）/`KeepUnchanged`、未勾选 `onEnter`、非 CPP syntaxer（配套正确 indenter 夹具）均不改上一行。
  - `test_auto_format_on_paste_and_policy`：默认粘贴自动排版（含函数内缩进、光标落在粘贴块内、一次 undo 恢复）；`KeepUnchanged`/`onPaste=false`/`setAutoIndent(false)` 库级主开关关闭时原样粘贴及 `pasteFromClipboardKeepOriginal()` 不受粘贴动作影响原样插入。
- `test-widgets` / `TestWidgets::test_input_format_options_widget`：`AutoFormatWidget` 含 `chkIndentFromEditor`（勾选/取消写回 `CodeFormatter/format_indent_from_editor` 且不覆盖其它 `CodeFormatter` 字段，含 ini 往返），无顶部主开关、6 行场景控件 objectName 与顺序正确、勾选只禁用本行下拉，6 个开关与 6 个动作加载/保存到 `Editor/input_format_on_*` 与 `input_format_<suffix>_action` ini 键并往返一致、重载刷新；`test_space_mode_settings_persistence`：6 个 `format_space_mode_*` 键与 `accessModifierIndent`/`preprocessorIndent`/`breakBeforeBinaryOperators` 往返一致、旧布尔键（含 `format_indent_access`/`format_indent_pp`）回退映射正确、General 页下拉读写 `mOptions` 一致。

- 空行规则与边界测试覆盖（`test-editor` 与 `test-widgets`）：
- `TestCodeFormatter::test_compress_blank_lines_option`：默认关闭完全保留原空行、压缩到 1/2 空行精确文本断言、跨 4 个预设（含 `preserveBraces=false` 预设）不变式与幂等。
- `TestCodeFormatter::test_after_definition_blank_rules_each_category`：4 类逐一单独 `Ensure`（其中 Type 族验证 class/struct/union/enum 四行一起同时加空行）（零空行输入下只在该类锚点后精确多 1 空行、其它行逐字不变、lambda 行不加）、4 类逐一单独 `Remove`（Type 族四行一起同时去空行）（其余类别 2 空行保留、目标类别 0 空行但换行保留）、Ensure 最少 1 语义与全局压缩上限叠加优先级、Remove 优先于较大上限。
- `TestCodeFormatter::test_blank_rules_edge_cases_and_cross_presets`：`typedef struct` 归 `Type` 而非 Function、`} a,b;` 声明符列表锚点（在第 1 组内）、`}` 与 `;` 分行时不插到 `}`/`;` 中间、匿名 namespace、类内成员函数体；多组跨预设混合 Ensure/Remove/Keep/压缩组合的不变式与幂等（含 Piece C/Piece B 同边界跨行转换定点场景）以及带 parser hints 的确定性。
- `TestWidgets::test_enter_auto_format_ignores_blank_line_options`：在 Allman（`preserveBraces=false`）+ 全局压缩 + 全类别 Remove/Ensure 配置下，回车自动排版只改目标行缩进与内部空格，总行数严格只 +1，去掉 Enter 新行后其余每一行与原文逐字相等（上方 3 连空行原样保留、目标后函数/语句行不变）。
- `TestWidgets::test_paste_applies_blank_line_options_and_undo`：`AutoFormat` 粘贴路径应用压缩与 Function Ensure（空行数精确、无连续多空行、内部空格规范化），一次 undo 同时撤销粘贴与空行排版。
- `TestWidgets::test_blank_lines_settings_and_widget`：`CodeFormatterSettings` 在独立临时 ini 上的读写往返（4 类枚举值与压缩字段全量校验、默认值校验）、合并页 `CodeFormatterWidget`（切到 `tabWidget` 第 3 个 Tab）的 `Blank Lines` 控件与全局 `pSettings` 及 `CodeFormatter/format_*` ini 键双向一致、spin 启用联动、250 ms 去抖预览实际反映压缩规则。
- 其余本轮新增覆盖：
  - `TestCodeFormatter::test_authoritative_preset_values`：`expectSameFormatOptions` 对全部 `FormatOptions` 字段（含 8 个 `braceWrap` 子字段、6 个 `SpaceMode`、5 个短行/断行/空行字段及 4 个 `afterDefBlank` 子项等约 50 个标量项）逐一比对 10 个预设（`defaults()` 加 9 个命名预设），期望值独立从 `FormatOptions{}` 基础字段显式构造，未预设差异项不得由继承意外漂移。
- `TestCodeFormatter::test_official_style_examples`：官方原例 golden 测试（注释注明来源）：逐字官方示例包括 clang-format `Format.h` 的 `BCIS_BeforeColon`/`BeforeComma`/`AfterColon`（官方原布局与单行输入两种输入均精确等于官方期望文本）、WebKit 官方 `switch/case` Wrong→Right 原段与两个初始化列表 Wrong→Right、Linux 内核 `sizeof` Bad→Good、`switch/case` 原块（去缩进输入→官方 Tab 原例及官方定点）与指针声明三行原块、clang-format `BS_Attach` 官方块摘录（去 `baz` 段避免未支持的 `case {` 标签花括号，设块基底 `indentNamespaces=false`）固定点与去缩进输入恢复；官方片段按已声明规则规范化后精确匹配包括 LLVM 官方 namespace 示例（去纯占位 `...` 行及紧邻闭合括号空行，因闭合块前空行属花括号布局规则）、Stroustrup 官方 FAQ `<pre>`（仅把 `i<max` 预先规范为 `i < max`，Tabs 缩进下整段精确不动）、Google 官方预处理 Bad `#` 块（去 2 空格文档边距，`FlushLeft` 下精确输出）。所有用例先过 `runFormatAndVerify` 不变式与幂等，再做整串精确比对。
- `TestCodeFormatter::test_enum_and_assign_alignment_edge_cases`：枚举尾逗号成员与 `};` 同行块缩进精确断言（防逗号续行误用回归）；连续 `=` 在 `spaceAroundBinaryOps=Keep` 下对齐、空行/花括号边界分组断开、`lineRange` 外行不改。连续 `=` 也已并入跨组合幂等 sweep（`round % 2` 交替开关），并在 `test_space_mode_settings_persistence` 做 ini 往返测试。
- `TestCodeFormatter::test_new_spacing_pp_access_and_wrap_options`：`spaceInsideInitBrace` 三态精确文本与幂等（含空 `{}` 不插空格、与前空格独立组合）；namespace 内类 `accessModifierIndent` 0/1/2 列相对 `class` 列精确缩进与幂等；`None`/`BeforeHash`/`AfterHash` 三态在多层嵌套 `#if/#else/#endif/#include/#define` 下精确输出与幂等、脏空格输入归一化、`FlushLeft` 强制 `#` 顶格但保留 `#` 后空白（含 `#  define`）且保留幂等、函数内 `#if` 不受代码块缩进影响；`breakBeforeBinaryOperators` false/true 对长表达式的折行方向与 `runFormatAndVerify` 不变式/幂等；WebKit 预设 `{ x }` 内侧空格验证。
- `TestCodeFormatter::test_short_and_special_rules_exact`：短函数 Merge 收敛成单行/列宽超限不合并、Expand 拆多行精确文本；`MergeIfNoElse` 对无 else 的 if 及 for 体合并且不合并有 else 的 if（独立用例）、语句 Expand 精确文本；ctor-init 三种模式在两种完全不同输入换行下收敛到同一精确文本；`breakAfterReturnType` 对成员/命名空间函数换行而构造函数不拆 `C()`；`accessBlankBefore` 两种模式精确文本（含标签后空行不动）；`preserveBraces=true` 下不产生含 `\n` 的覆盖替换。
- `TestCodeFormatter::test_short_and_special_cross_combination_invariants`：5 个预设 × `shortBlockRule`（3）× `shortStatementRule`（4）× `shortFunctionRule`（3）全交叉，并轮转 ctorInit/返回类型/访问空行/60 列宽预算，在 3 段复杂片段上逐一跑 `runFormatAndVerify`（纯空白升序不重叠替换、token 序列不变、PASS 2 幂等）。
- `TestCodeFormatter::test_expr_eval_type_hints_qualifiers_and_static_vars`：`buildExprTypeHints` 对未 parse 行中 `ns::Foo`、`Outer::Word` 类型判定为指针而 `ns::MAX`、`Outer::scale`、`globalA` 值判定为乘法，验证三种对齐之一与 RightStar 输出、`maxQueries=0` 与 `nullptr` parser 边界，且无 hints 时输出确实不同。
- `TestCodeFormatter::test_reference_and_param_disambiguation`：`void f(A*B,A* q,A*)` 纯词法在三种 `pointerAlignment` 下精确输出；`f(a*b)`/`ns::g(a*b)`/`obj.m(a*b)`/`int x=a*b` 在三种对齐下均保持 `a * b`；`int&`/`const int&`/`Foo<int>&`/`ns::Foo&`/`int (&r)`/`&x` 引用与地址随对齐正确排距且二元 `&`/`&&`/`*` 不受影响；lambda 形参表；`Foo bar(a*b)` 无提示保守乘法、有提示按提示处理。
  - `TestCodeFormatter::test_parser_prototype_vs_variable_init`：真实 `CppParser` 阻塞解析后，直接用 `statementList` 验证原型产生对应 `Parameter` 语句且变量 `varEq` 产生变量声明节点且其行无参数节点；hints 驱动排版后原型 `*` 按指针对齐而 `=` 初始化与 `int z = a*b` 保持 `a * b`。
  - `TestEditorManagerReparse::test_enter_and_paste_actions_are_independent`：双向交叉验证 `enterAction=AutoFormat, pasteAction=KeepUnchanged` 与 `enterAction=KeepUnchanged, pasteAction=AutoFormat` 两组独立组合互不影响。
  - `TestWidgets::test_formatter_option_pages_coverage`：合并页只有一个共享只读 CPP `Editor` 预览、顶部 `formPreset` 第 0 行为预设下拉、`tabWidget` 4 个 Tab；`useParserSemantics` 改动不置 Custom 而指针对齐改动立即置 Custom；选 Allman/LLVM 预设后**未保存即立即刷新 Braces/Indentation Tab 控件**、切 Tab 不丢内存预设状态且下拉仍显示该预设；预设保留空行规则/parser 提示/`mOptions.indentFromEditor` 但重置预设样式字段；Braces 改分项也置 Custom 且 Type 下拉统一写 `class_`/`enum_` 与 `Mixed` 不动即保留；Indentation 与 Braces 字段一次保存原子写回 `EditorSettings` 与 `CodeFormatter` 互不覆盖。
