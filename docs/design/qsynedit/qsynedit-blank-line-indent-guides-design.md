# 空白行缩进参考线设计

状态：设计已记录，尚未实施。

## 1. 目标与范围

QSynEdit 当前在 `QSynEditPainter::paintFoldAttributes()` 中直接根据当前行的实际行首空格和 Tab 计算缩进，因此完全空行没有缩进参考线。

本设计增加一个选项：当某行满足 `lineText.trimmed().isEmpty()` 时，缩进参考线沿用前序行的有效缩进。App 同时提供对应的编辑器设置。

本功能只改变绘制，不修改文档内容，也不涉及自动缩进、caret、Undo/Redo、复制或导出。适用于所有文件类型，不限制为 C/C++。

## 2. 行为约定

“空白行”包括完全空行，以及只包含空格、Tab 或其它空白字符的行。

选项开启后：

- 非空行仍根据自身行首空格和 Tab 计算缩进。
- 空白行沿用上一物理行的有效缩进，忽略自身已有的行首空白。
- 连续空白行依次继承，因此整段空白行保持相同的缩进层数。
- 遇到新的非空行后，重新以该行的实际缩进为准；非缩进行会把后续空白行的有效缩进重置为 0。
- 文档开头没有前序非空行时，空白行的有效缩进为 0。
- 选项关闭后完全保持现有行为。

例如，`tabSize=4` 时：

```text
        value    ← 两层
                 ← 两层
    <空白>       ← 仍继承两层，不使用自身空白
value            ← 零层
                 ← 零层
```

Tab 和空格继续通过现有 `QSynEdit::getLineIndent()` 换算，不另建一套缩进计算规则。

## 3. QSynEdit 选项

在 `CodeFoldingOptions`（`libs/qsynedit/qsynedit/codefolding.h`）中增加：

```cpp
bool indentGuidesOnBlankLines;
```

默认值为 `true`，与现有 `indentGuides=true` 一致。关闭该选项可恢复旧行为。

该选项属于现有缩进参考线配置，不加入通用 `EditorOption` 标志集合。

## 4. 绘制设计

修改集中在 `libs/qsynedit/qsynedit/painter.cpp` 的 `paintFoldAttributes()`。

### 4.1 单次绘制状态

只在单次绘制函数内保存：

- 上一物理行编号；
- 上一物理行的有效缩进；
- 有效缩进状态是否可用。

不修改 `Document`，不增加需要随编辑失效的文档级或全局缩进缓存。

正常连续绘制时：

1. 非空行使用 `getLineIndent()` 计算自身缩进。
2. 空白行直接复用上一物理行的有效缩进。
3. 每处理一个新的物理行，更新上述状态。

### 4.2 首个可见行

这里的“首行”指本次绘制的首个可见行，而不是文档首行。

如果首个可见行是空白行， painter 向上寻找最近的非空物理行，用其行首空格和 Tab 计算初始有效缩进。找不到时使用 0。

因此，滚动或局部重绘不会改变同一空白行的缩进参考线。

### 4.3 自动换行与代码折叠

- 同一逻辑行的多个自动换行段复用已经确定的有效缩进，不重复计算，也不重复推进上一行状态。
- 代码折叠可能使相邻可见行的物理行号不连续。此时不能直接把上一可见行当作上一物理行；如果当前行是空白行，应重新向上寻找最近的非空物理行。
- 上述规则同时保证折叠前后的继承结果符合物理行语义。

### 4.4 复杂度

正常逐行绘制时，继承计算为 O(1)。向上查找只发生在首个可见空白行或折叠造成物理行跳跃之后。

极端的大段空白文件可能产生一次较长的向上扫描。相比引入文档级缓存及其编辑失效处理，单次绘制内的简单状态更可靠，先不增加持久缓存。

## 5. 与 Fill Indents 的边界

本功能只改变 `indentGuides`，不改变 `fillIndents`。

当前二者在 `paintFoldAttributes()` 中共用 `lineIndent`。实施时应区分：

- 当前行实际缩进：供 `fillIndents` 使用；
- 缩进参考线有效缩进：允许空白行继承，供 `indentGuides` 使用。

绘制循环覆盖二者所需的最大范围，各自按自己的缩进边界绘制。不能直接把继承结果写回共用变量，否则“空白行缩进参考线”选项会意外改变背景填充行为。

## 6. App 设置

沿用现有编辑器设置链路。

### 6.1 EditorSettings

增加：

```cpp
bool showIndentLinesOnBlankLines() const;
void setShowIndentLinesOnBlankLines(bool value);
```

以及成员 `mShowIndentLinesOnBlankLines`。

配置键为 `show_indent_lines_on_blank_lines`，默认值为 `true`，并纳入现有 `doSave()` / `doLoad()`。

### 6.2 应用到编辑器

在 `Editor::applySettings()` 设置现有 `codeFolding().indentGuides` 的位置，同步：

```cpp
codeFolding().indentGuidesOnBlankLines
```

继续由现有 `applySettings()` 末尾的统一失效和重绘处理刷新编辑器，不增加另一套刷新路径。

### 6.3 设置界面

在 `editorgeneralwidget.ui` 的 **Show Indent Lines** 下增加复选框：

- 控件名：`chkShowIndentLinesOnBlankLines`
- 英文文本：`Show Indent Lines on Blank Lines`
- 中文文本：`空白行显示缩进线`

在 `EditorGeneralWidget::doLoad()` / `doSave()` 中接入现有设置对象。

它作为“显示缩进线”的子选项；主选项关闭时可以禁用该复选框，但保留其配置值。更新现有翻译资源。

## 7. 测试设计

### 7.1 QSynEdit

测试加入现有 `test_qsynedit_display`，通过公开绘制结果验证，不断言 painter 的内部缓存。

覆盖：

1. 选项关闭时保持旧行为。
2. 完全空行继承空格缩进。
3. 纯空白行忽略自身缩进并继承上一行。
4. Tab、空格和混合行首缩进。
5. 连续空白行保持一致，后续非空行能正确重置。
6. 文档首行及没有前序非空行的情况。
7. 滚动后首个可见行位于连续空白行中间时，结果与从头绘制一致。
8. 折叠造成物理行跳跃时结果一致。
9. 自动换行的多个显示段不会重复推进继承状态。
10. `fillIndents` 行为不受新选项影响。
11. 彩虹缩进参考线的颜色层级与普通行一致。

### 7.2 App

覆盖：

- 配置默认值及保存/重新加载；
- `Editor::applySettings()` 正确传递选项；
- 设置页加载和保存该复选框。

### 7.3 回归

实施后运行 QSynEdit 和 App 相关专项测试，再按项目约定运行 Release、Debug 全量测试。该功能不是性能优化，不需要单独建立 profile 基线。
