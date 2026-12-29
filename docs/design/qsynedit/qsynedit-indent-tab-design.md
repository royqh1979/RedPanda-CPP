# QSynEdit 现有缩进与制表符设计

> 状态：现行设计（2026-12-29 起按文档缩进类型与宽度统一缩进行为，替代原全局 `TabsToSpaces`）。

## 1. 设置、Document 状态与职责

缩进风格由 `Document` 持有，随文档在分屏多视图间共享：

- `indentType()`（`IndentStyleType::Tab` 或 `IndentStyleType::Spaces`，枚举在 `types.h`）；
- `indentWidth()`：仅用于 `Spaces` 类型的空格缩进宽度 `x`（`1..16`，默认 `4`）。

视图 `tabSize`（IDE 设置 `tab_width` / `Tab Width`）保持独立且职责收窄为 **Tab 字符像素显示宽度**（以及行首已有 `\t` 折算视觉列的宽度、Tab 类型缩进的一级步长）。`QSynEdit` 提供 `indentStepWidth()`：`Spaces` 返回 `x`，`Tab` 返回 `tabSize()`。

原全局 `EditorOption::TabsToSpaces` 与 `EditorSettings::tabToSpaces` 已移除，避免双口径；原 `tab_to_spaces` 配置在新键 `default_indent_type` 不存在时迁移读取一次。

## 2. Tab 显示（不变）

所有 Tab 使用同一套像素制表位规则，不区分行首和正文：

```text
tabWidth = tabSize * spaceWidth()
glyphWidth = tabWidth - currentPixelX % tabWidth
```

因此 Tab 从当前实际像素位置前进到下一个制表位，宽度始终为正。修改文档的 `indentType`/`indentWidth` 不改变 Tab 或空格的像素宽度，不影响 `GlyphCalculator`、布局、caret 或鼠标命中，也不需要失效 `WrapLayout` 缓存；视图收到 `Document::indentStyleChanged` 后只重绘 viewport。

`leftSpaces` 与 `getLineIndent` 计量行首已有空白占用的视觉列：` ` 计 1、`\t` 前进 `tabSize()` 列（`leftSpaces` 仍受 `EditorOption::AutoIndent` 开关控制）。

## 3. Tab 输入与 Tab 显示分离

有选区或 caret 前全是空白且 `TabIndent` 开启（`canDoBlockIndent`）时，Tab 优先执行块缩进，Shift+Tab 执行块反缩进；否则（`doTabKey`）：

- `Tab` 类型：插入一个 `\t`；
- `Spaces` 类型：按 `calcLogicalColumn(..., tabSize())` 得到逻辑列 `column`，插入 `x - column % x` 个空格（在 `x` 边界上时插入完整 `x` 个）。

正文逻辑列规则（CJK/emoji 2 列、组合字符 0 列、Ambiguous 1 列，不读像素位置）不变。`convertIndentation`（见第 4 节末）在只读文档上直接返回、不改文本也不改风格。

## 4. 自动缩进、块缩进与反缩进

自动缩进先算目标视觉列再生成文本：

- `CppFormatter` 在参考行 `leftSpaces` 基础上新增一级时加 `indentStepWidth()`（`Spaces` 为 `x`，`Tab` 为 `T`），括号对齐 `+1`、注释 `*` 对齐 `+2` 等对齐偏移不变；
- `genSpaces(charCount)`：`Spaces` 输出 `charCount` 个空格；`Tab` 输出 `charCount / T` 个 `\t` 加 `charCount % T` 个空格。所有 `genSpaces` 调用点都在 autoindent 路径（换行 `doBreakLine`、输入 `:`/`*`/`{`/`}`/`#` 的 `doInputStr` 自动重排、多行粘贴 `doInsertTextByNormalMode`）。
- `loadContent`/`setText` 本身不生成缩进也不改缩进风格；插入代码模板走上述编辑/缩进路径。

块缩进（`doBlockIndent`）：`Spaces` 每行行首插 `x` 个空格，`Tab` 插一个 `\t`；caret 列偏移等于插入字符串长度。块反缩进（`doBlockUnindent`）：行首是 `\t` 删 1 个字符（两种类型一致，兼容混合行），否则最多删 `indentStepWidth()` 个连续前导空格。

`QSynEdit::convertIndentation(type, width)` 供用户确认「替换已有缩进」后调用：

- 先将 `indentWidth` 宽度按 `1..16` 钳制后 `setIndentStyle` 更新文档风格；
- 跳过纯空白行，对其它行扫描行首 `' '`/`'\t'` 前缀，按 `tabSize()` 折算视觉列 `col`；
- 按旧层级步长 `stepOld`（旧 `Spaces` 为旧 `x`，旧 `Tab` 为 `T`）与新步长 `stepNew` 做「层级数 + 余量列」换算：`newCol = (col / stepOld) * stepNew + (col % stepOld)`；
- 生成目标前缀（`Spaces` 全空格，`Tab` 为 `newCol / T` 个 `\t` 加余数空格）拼接原正文；拼接换行使用 `mDocument->lineBreak()`；
- 仅当转换后全文与当前 `text()` 不同时调用 `replaceContent(converted)` 回写（自动临时关闭 AutoIndent、单条 `ReplaceContent` undo、保留 caret/滚动、整批重解析并标脏）。无文本差异时只更新风格，不置脏也不新增 undo。

## 5. Backspace 与 Delete 成组删空格

仅当文档 `indentType` 为 `Spaces` 且删除对象处是空格时：

- 逻辑列 `calcLogicalColumn(tempStr, mCaretCh, tabSize())` 位于 `x` 边界（`% x == 0`）时，Backspace 向前 / Delete 向后一次最多删 `x` 个连续空格；
- 非边界或 `Tab` 类型时按单个 glyph 普通删除。作用范围与原 `TabsToSpaces` 一致（不额外收窄到行首）。

## 6. 缩进参考线

`painter.cpp` `paintFoldAttributes` 循环 `while (tabSteps < lineIndent)` 步长为 `mEdit->indentStepWidth()`，像素横坐标公式 `tabSteps * spaceWidth() + textOffset() - segmentStartX - 1` 不变。`Spaces(x)` 文件引导线落在 `0, x, 2x...` 网格（例如 3 空格文件落在 0、3、6 列）；`Tab` 类型落在 `tabSize` 网格。四种 `BlankLineIndentGuideMode` 行为见 `qsynedit-design.md` 5.5。

## 7. 自动检测与 IDE 默认值

自动检测在 `Document::loadFromFile`（包装 `loadFromFileImpl`）成功后执行一次，覆盖 UTF-8/ASCII 自动分支、UTF-16/32 BOM、显式编码及 `tryLoadFileByEncoding` 回退分支；抛异常时不检测。规则：

- 最多取前 200 个非空白代码行：跳过空白行与注释行。判断直接用文档语法器的独立实例（`mSyntaxer->createInstance()`，不污染共享 `mSyntaxer` 游标；每行取上一行缓存的 `syntaxState()` 作起始状态，第 0 行 `resetState()` 后 `setLine`，与视图 `startParseLine` 同款），跳过 `TokenType::Space` 后若到行末或 token 类型为 `TokenType::Comment` 则整行跳过。这由 syntaxer 精确覆盖所有 `/*` 块注释行（不管是否 `*` 开头）、`//` 行注释和 `*` 续行，且不会把字符串字面量里的 `/*` 误当注释；纯代码后的行尾注释不影响该行缩进。被跳过行不计入采样数也不参与宽度统计（非 C 语言 syntaxer 按其自身 token 类型判定；纯文本 `TextSyntaxer` 无注释 token 类型则不额外跳过注释）。
- 统计以 `\t` 起始缩进的行数 `tabLines` 与前导为空格缩进的代码行数 `spaceLines`；`tabLines > spaceLines` 判为 `Tab`；`spaceLines > tabLines` 判为 `Spaces`；平局或都为 0 判为无证据，保持 Document 当前值（即上层预置的全局默认值）。
- `Spaces` 的宽度 `x`：沿空格缩进代码行（用上一个空格缩进代码行的列值作基准）累计相邻正差 `abs(diff)` 落在 `2..8` 的众数（频数相同取较小值）；无候选差时取所有空格缩进的 GCD 若在 `2..8` 则用之，否则回退 `4`。检测与 setter 不置 `modified`，保存不写元数据。

IDE 全局默认在 Misc 设置页 `Default indentation for new files`（`rbIndentTab` 默认选中 / `rbIndentSpaces` + `spIndentWidth` 1–16 默认 4），对应 `EditorSettings::defaultIndentType()` / `defaultIndentWidth()`（ini `default_indent_type` 默认 `"Tab"`、`default_indent_width` 默认 4）。`EditorManager::newEditor` 在 `applySettings` 之后、`loadFile` 之前用全局默认预置 Document；新建文件保持该默认，磁盘文件有检测证据则被检测覆盖。`Editor::applySettings` 不会用全局默认覆盖已打开文档。

IDE 状态栏 `mIndentStatus`（`LabelWithMenu`）与 Edit 菜单 `mMenuIndent`（标题 `Indentation`，位于 `Newline` 菜单后）共用一组 action（`Tab`、`Spaces: 2/3/4/8` 及非 checkable 的 `Custom Spaces...` 自定义 1–16 宽度）。手动切换时若目标与当前不同且非只读，弹出 `QMessageBox`（`Yes` = `convertIndentation` 替换并切换，`No` = 仅 `setIndentStyle` 不标脏，`Cancel` = 不改并恢复菜单勾选；默认按钮 `No`）。

历史留痕方案 `qsynedit-indent-tab-size-plan.md`（行首/正文双宽度拆分）与 `qsynedit-indent-always-use-spaces-plan.md` 仍仅作历史留痕备用，未实施；其中「行首 `\t` 按独立 `indentSize` 像素宽显示」明确不在当前设计内。本次已实施设计的归档记录见 `history/qsynedit-indent-style-design-2026-12-29.md`。
