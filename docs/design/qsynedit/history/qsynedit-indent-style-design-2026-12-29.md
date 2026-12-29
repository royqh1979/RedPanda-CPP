# QSynEdit 按文档的缩进类型与宽度设计

> 状态：已完成（2026-12-29）。本文为实现时确认的设计方案归档留痕；现行规则已并入 `../qsynedit-indent-tab-design.md` 与 `../qsynedit-design.md`。

## 1. 背景与目标

`tabSize`（IDE 中为 `tab_width` / `spTabWidth`）与 `TabsToSpaces`（`tab_to_spaces` / `chkTabToSpaces`）目前同时决定 Tab 显示宽度、autoindent 步长与生成字符、Tab/Shift+Tab 与块缩进/反缩进、Backspace/Delete 成组删空格以及缩进参考线间距（见 `qsynedit-indent-tab-design.md`）。

当文件实际使用非默认宽度（例如 3 空格）缩进、而全局 `tabSize=4` 时：文件第 168 行 `if` 前导 3 空格、第 170 行 `printf` 前导 6 空格，参考线仍按 4 网格画在 0、4 列（`painter.cpp` `paintFoldAttributes` 引导线循环 `tabSteps += mEdit->tabSize()`），导致第 6 列内容行上方的层级参考线画在列 4 而不是与 `if` 对齐的列 3；autoindent 和 Tab/块缩进也会按 4 列步进生成 4/8 空格。

本方案引入随 `Document` 保存的**缩进类型**（`Tab` 或 `Spaces`）与 **Spaces 缩进宽度** `x`（默认 4），约定如下：

1. **Tab 字符的像素显示宽度不变**：继续由视图 `tabSize()`（IDE `tabWidth`）决定，不改 `GlyphCalculator`、不改 painter/布局/caret/命中的 Tab 像素规则。
2. **所有与缩进相关的编辑与引导线统一使用文档缩进风格**：autoindent（`CppFormatter` 步长与 `genSpaces` 生成）、Tab/Shift+Tab、块缩进/反缩进、Backspace/Delete 空格成组删除、缩进参考线步长。
3. **像 CR/LF 换行风格一样随文档生效**：打开磁盘文件时自动检测，状态栏显示并可手动切换（Edit 菜单和状态栏共用同一菜单）；手动切换时弹出询问是否同时把文档已有行首缩进替换为新风格（用户可选仅切换风格、转换替换或取消）；新建文档使用编辑器通用设置中的「默认缩进方式」，**默认值为 `Tab`**（用户指定）。
4. **单一事实来源**：缩进风格只存在 `Document` 上，消除 `TabsToSpaces` 与文档缩进类型并存的双口径。

## 2. 非目标

- 不改 Tab 字符的像素宽度、行内 Tab 布局、`spaceWidth()`、`setTabSize()`/`tabSize()`。
  - **已确认方案 A（与方案 B 的边界）**：Tab 缩进类型的层级步长恒为 `tabSize()`（一级 = 一个 `	` 的视觉宽度）；`indentWidth`（`x`）**只表示 `Spaces` 类型的空格缩进宽度**，Tab 类型下不生效。
  - 明确不做方案 B（即 2026-11-19 `qsynedit-indent-tab-size-plan.md` 的行首/正文双 Tab 像素宽度拆分：行首 `	` 按 `indentWidth` 像素宽、正文 `	` 按 `tabSize` 像素宽）。因此 `GlyphCalculator`、glyph 布局、`WrapLayout` 及其后台快照、`stringWidth`、caret 矩形、鼠标命中、`calcGlyphPositionList`/`updateGlyphStartPositionList` 均**零改动**；改文档缩进风格不需要失效任何行布局缓存或最大行宽，只需重绘 viewport。
- 不改写已有文件内容、不做全文件 Tab/空格互转、不做「保存时统一缩进」。
- 不引入项目级、`.editorconfig` 或语言级缩进配置；不为 QSynEdit 通用层引入 IDE `EditorSettings` 依赖。
- 不调整 AStyle 代码格式化器的独立缩进设置（`CodeFormatterSettings`），也不改 HTML/RTF exporter 的 `tabSize` 参数。
- 不改 `calcLogicalColumn`、`leftSpaces`、`getLineIndent` 的空白计量规则，不改括号对齐 `+1`、块注释 `* ` 对齐 `+2` 等非层级偏移。
- 不为本功能新增独立 C++ 类或 `.cpp/.h` 文件（无需改 CMakeLists / xmake 源文件清单）。

## 3. 术语与不变式

- `T = editor->tabSize()`：Tab 字符像素宽度基数，也是已有行首 `\t` 折算视觉列数的步长。
- `type = document->indentType()`：`QSynedit::IndentStyleType`，取值 `Tab` 或 `Spaces`。
- `x = document->indentWidth()`：`Spaces` 类型的缩进空格宽度（一级几个空格），合法范围 `1..16`，默认 `4`；`type == Tab` 时不参与宽度计算。
- **缩进层级步长** `step = (type == Spaces) ? x : T`（由 `QSynEdit::indentStepWidth()` 提供）：
  - `Spaces` 类型：一级 = `x` 个空格，步长 `x`；
  - `Tab` 类型：一级 = 1 个 Tab 字符 `\t`，步长 `T`（与 `\t` 的显示宽度一致，保证 `\t` 生成规则整除自洽）。
- 不变式：
  1. 任何缩进编辑操作的结果文本只依赖 Document 内容、Document 缩进风格、view 的 `tabSize`（`T`）和字体无关逻辑列，不读取 `charToGlyphLeft()`、`spaceWidth()` 或像素 X。
  2. `setIndentStyle`（纯设置修改）只改变后续编辑与参考线绘制，不修改已有行文本，不置 `mModified`，不清空 undo/redo 栈，不触发 parser 重解析；只有用户在手动切换询问中明确选「是」时调用的 `convertIndentation` 才改写行首空白（此时属正常文本编辑，走单次撤销与正常 modified/reparse 流程）。
  3. 同一 `Document` 的多个分屏视图共享同一缩进风格；手动切换和磁盘检测对所有挂接视图与当前 Editor 状态栏一致可见。
  4. `tabSize()`（Tab 显示宽度）在任何缩进风格切换前后保持不变。

## 4. 数据模型与接口设计

### 4.1 枚举与 Document 状态

在 `libs/qsynedit/qsynedit/types.h`（`BlankLineIndentGuideMode` 所在的 `namespace QSynedit` 中，该头已被 `editorsettings.h` 直接包含）新增：

```cpp
enum class IndentStyleType {
    Tab,
    Spaces
};
```

`Document`（`libs/qsynedit/qsynedit/document.h`）在 `mNewlineType`（`document.h:560`）旁新增字段，并在构造函数（`document.cpp:39` `mNewlineType` 初始化处）初始化为库级默认值：

```cpp
IndentStyleType mIndentType;   // 初始化为 IndentStyleType::Tab
int mIndentWidth;         // 初始化为 4（Spaces 宽度）
```

公开接口（紧挨 `getNewlineType`/`setNewlineType`，`document.h:471` 旁）：

```cpp
IndentStyleType getIndentType() const;
int getIndentWidth() const;                     // Spaces 宽度 x（1..16）
void setIndentStyle(IndentStyleType type, int width); // width 内部 qBound(1, width, 16)
```

信号（`document.h` `Document` 的 `signals:` 区，约 480–495 行，紧挨 `modifiedChanged`/`syntaxerChanged`）：

```cpp
void indentStyleChanged();
```

实现规则（完全复用 `Document::setSyntaxer`（`document.cpp:105`）的锁与信号模式）：

- `getIndentType`/`getIndentWidth` 在 `QMutexLocker locker(&mMutex)` 下读。
- `setIndentStyle` 在锁内把 `width` 钳制到 `1..16`，若 `mIndentType == type && mIndentWidth == newWidth` 直接返回（幂等，不发信号）；否则在锁内更新两个字段，**出锁后** `emit indentStyleChanged();`。
- 不调用 `recordChange`、不调用 `setModified`、不动 `beginUpdate/endUpdate`（它不属于文本批次变更），因此不会触发 `contentChanged` 或 editor 自动 reparse。

### 4.4 `convertIndentation`（手动切换确认后的可选文本替换）

放在 `QSynEdit`（直接操作 Document 行文本并复用自身 `replaceContent`），职责单一、可无界面单测：

- **先取旧参数**：`oldType = indentType()`、`oldWidth = indentWidth()`，以及旧层级步长 `stepOld = (oldType == Spaces) ? oldWidth : T`、新层级步长 `stepNew = (type == Spaces) ? qBound(1, width, 16) : T`（其中 `T = qMax(1, tabSize())`）。
- **逐行计算目标行首前缀**（遍历 `mDocument->content()` 快照，结果放入新 `QStringList newLines`）：
  - 纯空白行（`lineText.trimmed().isEmpty()`）原样保留，不动空行上的空白字符。
  - 其余行扫描行首 `' '`/`'\t'` 前缀长度 `prefixLen`，累计视觉列 `col`（`' '` 加 1，`'\t'` 加 `T - col % T` 前进到下一个 Tab 显示宽度列——Tab 显示宽度不变，所以 `col` 就是当前屏幕上该行首字符所在的视觉列）。
  - 按「层级数 + 不足一级余量列」折算：`level = col / stepOld; rem = col % stepOld; newCol = level * stepNew + rem;`。
  - 生成目标前缀文本：`type == Spaces` 时 `QString(newCol, ' ')`；`type == Tab` 时 `QString(newCol / T, '\t') + QString(newCol % T, ' ')`。接上新行非空白正文部分（原文 `lineText.mid(prefixLen)` 原样拼接，不动任何正文内部空白）。
- **落盘到编辑缓冲**：
  - 先 `setIndentStyle(type, width)` 写入新风格（此时后续任何编辑立即用新风格）。
  - 用 `mDocument->lineBreak()` 连接 `newLines` 得到 `converted`（`getTextStr` 本来就是行间插 `lineBreak()`，见 `document.cpp:735–747`，连接方式与 `text()` 完全一致）。
  - 若 `converted == text()`（没有任何一行的行首发生变化）：直接返回——只改风格，不产生 undo 项、不标 `modified`、不重解析。
  - 若 `converted != text()`：调用 `QSynEdit::replaceContent(converted)`（现有 `qsynedit.cpp:851` 方法）。它自带：`mReadOnly` 守卫、`beginEditing/endEditing` 批次、临时关闭 `EditorOption::AutoIndent`（防止替换文本被二次 autoindent 改乱）、单条 `ChangeReason::ReplaceContent` undo（一次 Ctrl+Z 恢复全部原文本）、保留原 caret 与滚动行（`setCaretPos(ensureCharPosValid(oldCaret))` 与 `setTopLineSegment`）、整批 `reparseAll` 与正常 `modified`/`statusChanged` 通知（与代码格式化 `Editor::reformat` 回写完全同路径，`Document::replaceContent` 内部走 `setText`，`internalClear` 只清行列表不动 Document 的 `mIndentType`/`mIndentWidth`/`mNewlineType`）。
  - Undo 边界约定：Ctrl+Z 撤销的是文本转换本身，已切换的 `indentType/width` 保持在用户刚选的新值（与 `reformat` 等文本操作一致）。

折算示例（`T = tabSize = 4`）：

| 旧 → 新 | 原文本行首 | 计算 | 转换后行首 |
| --- | --- | --- | --- |
| `Spaces(3)` → `Spaces(4)` | `"   "`（col=3） | `level=1, rem=0` | 4 个空格 |
| `Spaces(3)` → `Spaces(4)` | `"      "`（col=6） | `level=2, rem=0` | 8 个空格 |
| `Spaces(3)` → `Spaces(2)` | `"      "`（col=6） | `level=2, rem=0` | 4 个空格 |
| `Spaces(4)` → `Spaces(2)` 续行余量（col=14） | 14 空格 | `level=3, rem=2` → `newCol=8` | 8 个空格 |
| `Tab`（T=4）→ `Spaces(3)` | `"\t\t"`（col=8） | `level=2, rem=0` | 6 个空格 |
| `Spaces(4)` → `Tab`（T=4） | 8 空格（col=8） | `level=2, newCol=8` | `"\t\t"` |
| `Spaces(4)` → `Tab`（T=8） | 4 空格（col=4） | `stepNew=8, level=1, newCol=8` | 1 个 `"\t"` |

（这里必须按「旧步长层级 + 余量」折算而不是直接保留 `col` 列数：否则纯 3 空格文件切到 `Spaces(4)` 选「替换」会原样输出 3 个空格，看起来转换没生效。）

### 4.2 QSynEdit 委托接口与多视图转发

`QSynEdit`（`qsynedit.h` `getNewlineType`/`setNewlineType` 声明旁，约 570 行；实现放 `qsynedit.cpp:6181` `getNewlineType`/`setNewlineType` 附近）：

```cpp
IndentStyleType indentType() const;        // return mDocument->getIndentType();
int indentWidth() const;              // return mDocument->getIndentWidth();
void setIndentStyle(IndentStyleType type, int width); // mDocument->setIndentStyle(type, width);
int indentStepWidth() const;          // indentType() == IndentStyleType::Spaces ? indentWidth() : tabSize();
void convertIndentation(IndentStyleType type, int width); // 用户确认「替换已有缩进」时调用：改文本 + 更新风格
```

信号与连接：

- `QSynEdit` 新增对外信号 `void indentStyleChanged();`（`qsynedit.h:661` `newlineTypeChanged()` 旁）。
- 新增私有槽 `void onDocumentIndentStyleChanged();`：`viewport()->update(); emit indentStyleChanged();`（只重绘，不重建 glyph 布局缓存，因为字符像素宽度没有变化）。
- 在构造函数 Document 信号连接块（`qsynedit.cpp:93–102`）与 `setDocument` 的连接块（`qsynedit.cpp:6308–6317`）各加一行 `connect(mDocument.get(), &Document::indentStyleChanged, this, &QSynEdit::onDocumentIndentStyleChanged);`（`setDocument` 开头已有 `disconnect(mDocument.get(), nullptr, this, nullptr)`，换文档自动解绑旧连接）。

### 4.3 移除 `EditorOption::TabsToSpaces`（消除双口径）

删除 `EditorOption::TabsToSpaces`（`qsynedit.h:82`，`0x00040000` 位值留空不复用、不顺移其它枚举值），原 6 处生产引用（全部在 `qsynedit.cpp`）全部改读 `indentType() == IndentStyleType::Spaces`：

| 位置 | 原判断 | 新判断 |
| --- | --- | --- |
| `genSpaces`（1243） | `!mOptions.testFlag(TabsToSpaces) && tabSize()>0` | `indentType() == IndentStyleType::Tab && tabSize() > 0` |
| Backspace 成组删空格（2866） | `mOptions.testFlag(TabsToSpaces) && ...` | `indentType() == IndentStyleType::Spaces && ...` |
| Delete 成组删空格（2958） | `mOptions.testFlag(TabsToSpaces) && ...` | `indentType() == IndentStyleType::Spaces && ...` |
| `doTabKey`（3495） | `mOptions.testFlag(TabsToSpaces)` | `indentType() == IndentStyleType::Spaces` |
| `doBlockIndent`（3646、3652） | `mOptions.testFlag(TabsToSpaces)` | `indentType() == IndentStyleType::Spaces` |

保留它并与 Document `indentType` 同时存在的方案被否决：两者都会回答「生成 Tab 还是空格」，必然需要定义谁覆盖谁、何时同步，产生双轨状态。测试里直接设置 `TabsToSpaces` 的场景按第 9 节等价迁移到 `setIndentStyle`，场景与断言全部保留。

## 5. 自动检测算法与触发边界

### 5.1 触发位置（覆盖全部编码与回退路径）

磁盘加载在 `Document::loadFromFile`（`document.cpp:902`）中完成，其内部成功返回点分散在多处：

1. UTF-32 BOM 分支 `loadUTF32BOMFile(file); return;`（约 965 行）；
2. UTF-16 BOM 分支 `loadUTF16BOMFile(file); return;`（约 971 行）；
3. `ENCODING_AUTO_DETECT` 且 UTF-8/ASCII 试行成功 `if (!needReread) { ...; return; }`（约 984 行）；
4. `tryLoadFileByEncoding` 默认编码与 locale 候选回退成功后的多个 `return`（约 996–1008 行）；
5. 显式编码或上述回退末尾的公共尾部 `addItem` 循环结束（1043 行）；
6. 空文件提前 `return`（约 927 行 `if (file.atEnd())`）。

为避免在 6 个出口手工插桩漏掉未来新增路径，采用**公开包装 + 原实现改名**：

- 原 `Document::loadFromFile` 函数体原样改名为私有 `void loadFromFileImpl(const QString &filename, const QByteArray &encoding, QByteArray &realEncoding);`（内部一行不动）。
- 公开 `Document::loadFromFile` 改为：

```cpp
void Document::loadFromFile(const QString &filename, const QByteArray &encoding,
                            QByteArray &realEncoding)
{
    loadFromFileImpl(filename, encoding, realEncoding); // 抛异常时不执行后续检测
    IndentStyleType type;
    int width;
    {
        QMutexLocker locker(&mMutex);
        if (!detectIndentStyle(type, width))
            return; // 无缩进证据（含空文件）：保持当前 Document 值（上层预置的全局默认）
    }
    setIndentStyle(type, width); // 出锁后写并视变化发 indentStyleChanged()
}
```

- `detectIndentStyle(IndentStyleType &type, int &width)` 是私有内部辅助函数，约定调用方持有 `mMutex`（与 `updateNewlineTypeFromText` 一致），直接从 `mLines` 读 `lineText()`，不重复加锁，只写输出参数、不发信号。
- 优点：所有编码、BOM、回退编码与直接调用 `mDoc->loadFromFile` 的测试（`test_document.cpp`）一次覆盖；加载抛 `FileError`/`BinaryFileError` 时不做半加载文档的检测；空文件自然走「无证据保持原值」。检测在 `loadFromFileImpl` 的 `endUpdate()` 与 `reparseAll()` 之后执行，不改变文本批次语义。

**`setText`/`loadContent`/`setContents` 不触发检测**（与 `Document::setText` 不更新 `newlineType` 的既有事实一致）。这样 `loadContent` 的使用方（`cpprefactor.cpp:1313`、设置页代码片段/模板/格式化预览编辑器、`cpudialog.cpp:139` 以及所有单元测试）的缩进风格保持显式值/默认值，不被加载文本隐式改写。

### 5.2 检测算法（KISS、确定性、抗块注释星号行噪声）

实现于私有 `bool Document::detectIndentStyle(IndentStyleType &type, int &width) const`（调用方持 `mMutex`）：

- 按顺序扫描 `mLines`，最多取 **200** 个非空白代码行计入采样数 `sampled`：跳过纯空白行与注释行。注释行判断直接用文档 syntaxer（`mSyntaxer->createInstance()` 建独立游标，第 `i` 行起始状态取 `mLines[i-1]->syntaxState()`、第 0 行 `resetState()`，`setLine` 后跳过 `TokenType::Space` 直至非 Space token；若 `eol()` 或 `getTokenType() == TokenType::Comment` 则整行跳过）。`sampled` 只对计入的代码行递增。
- 对每个计入代码行：以 `'\t'` 开头的行 `tabLines++`；以空格开头的行 `spaceLines++`，累计前导空格数 `spaces` 并更新 `lastSpaceIndent`（上一个空格缩进代码行）与 `hasLastSpaceIndent`。用相邻（沿空格缩进链）差值 `diff = qAbs(spaces - lastSpaceIndent)` 中落在 `2..8` 的差值累加频次到局部 `QMap<int,int> diffFreq`（QMap 按 key 升序遍历，取 `it.value() > bestCount` 即天然实现频数相同取较小差值）。

判定规则：

1. 若 `tabLines > spaceLines && tabLines > 0`：`type = Tab`，`width` 写 4（Tab 不使用宽度），返回 `true`。
2. 若 `spaceLines > tabLines && spaceLines > 0`：`type = Spaces`；取 `diffFreq` 众数为 `x`；若 `diffFreq` 为空（例如只有一个缩进层级，或所有差值 <2）则计算 `spaceIndents` 的 GCD `g`，`g` 在 `2..8` 内取 `g`，否则回退 `x = 4`。返回 `true`。
3. 若 `tabLines == spaceLines`（含全为 0 的顶格/空文件，以及 Tab/空格行数平局）：返回 `false`，不调用 `setIndentStyle`，保持 Document 原值（即上层预置的全局默认）。

实测验证：3 空格文件 `R:\DeviceManagerDemo.c` 顶部包含多段 ` * ...` 1 空格注释行（前 200 代码行内 1 空格缩进 16 行、`3` 空格 80 行、`6` 空格 16 行），若按「排序唯一前导值两两差」计算会出现 `3-1=2` 的假差值与 3 平分而误选 `2`；改用「跳过 `*` 注释续行 + 空格缩进链相邻差众数」后稳定得 `x = 3`（真实 GUI 截图验证状态栏显示 `Spaces: 3`）。

## 6. 各缩进相关操作的统一规则

下表中 `type`/`x` 来自 `mDocument`，`T = tabSize()`，`step = indentStepWidth()`（`Spaces` 为 `x`，`Tab` 为 `T`）。除特别说明外，现有控制流、选区边界处理（`blockEnd.ch == 0 && blockEnd.line != blockBegin.line`）、undo `addChangeToUndo` 记录顺序均保持不变。

| 操作与位置 | `Spaces` 类型规则 | `Tab` 类型规则 | 与旧行为关系 |
| --- | --- | --- | --- |
| 行首前缀计量 `leftSpaces`（`qsynedit.cpp:1225`） | 不变：`' '` +1，`'\t'` 前进到下一个 `T` 倍数 | 同左（不变） | 与 `\t` 实际像素宽度一致 |
| `CppFormatter` 新增一级步长（`cppformatter.cpp:146,157,167` 共 3 处 `editor->tabSize()`） | 改为 `+ editor->indentStepWidth()`（即 `+ x`） | `+ editor->indentStepWidth()`（即 `+ T`） | `Spaces` 且 `x==T` 时与旧完全一致；对齐 `+1/+2` 不动 |
| autoindent 文本生成 `genSpaces(n)`（仅 `doBreakLine`、`doInputStr` 的 `:`/`*`/`{}`/`#` 重排、多行粘贴共 10 个 autoindent 调用点） | `QString(n, ' ')` | `T > 0` 时 `QString(n / T, '\t') + QString(n % T, ' ')`，否则 `QString(n, ' ')` | 与原 `TabsToSpaces` 开/关一一对应，仅边界参数化 |
| Tab 键非块缩进 `doTabKey`（3495–3500） | `col = calcLogicalColumn(getDisplayStringAtLine(mCaretLine), mCaretCh, T)`，插入 `x - col % x` 个空格（已在边界时插入完整 `x` 个） | 插入 `"\t"` | `x == T` 时与原 `TabsToSpaces` 开完全等价（含 CJK/emoji 逻辑列规则） |
| 块缩进 `doBlockIndent`（3624） | 每行行首插 `x` 个空格；非末行 0 列分支 `newCaretX = caretCh() + spaces.length()`（即 `+ x`） | 每行行首插 `"\t"`；`newCaretX = caretCh() + 1` | 把原两分支的 `caretCh() + tabSize()`/`+1` 统一成 `caretCh() + spaces.length()`，结果精确等价 |
| 块反缩进 `doBlockUnindent`（3716–3725） | 行首是 `\t` 则删 1 个字符；否则最多删 `x` 个连续前导空格（上限改 `step`） | 行首是 `\t` 则删 1 个字符；否则最多删 `T` 个连续前导空格（上限 `step`） | 保留「混合行行首 `\t` 先删一个 Tab」，旧测试 `"\tc"` 场景原断言不变；caret/selection 减法逻辑不动 |
| Backspace 成组删空格（2866）与 Delete（2958） | 开启条件 `indentType()==Spaces`；边界条件 `calcLogicalColumn(tempStr, mCaretCh, T) % x == 0`；最多删 `x` 个连续空格 | 不启用（按单 glyph 普通删除） | 保持原作用范围（不额外收窄行首）；`x == T` 时与原 `TabsToSpaces` 完全等价 |
| 缩进参考线 `painter.cpp` `while (tabSteps < lineIndent)` 循环（约 1113–1114） | `tabSteps += mEdit->indentStepWidth()`（即 `x`） | `tabSteps += mEdit->indentStepWidth()`（即 `T`） | 像素公式 `x = tabSteps * spaceWidth() + textOffset - segmentStartX - 1` 不变 |

### 6.1 为什么 `leftSpaces` 与 `getLineIndent` 不需要改

`leftSpaces` 与 `getLineIndent` 回答的是「这行已有行首空白占了多少视觉列」。既然 Tab 显示宽度不变（`T`），一个前导 `\t` 在屏幕上仍占 `T` 列宽，因此 `\t` 仍按 `T` 折算，空格按 1 列计。`CppFormatter` 在此视觉列基准上叠加一层 `step`（`Spaces` 为 `x`），`genSpaces` 在 `Spaces` 下输出恰好 `charCount` 个空格——列坐标纯空间自洽，没有 Tab 字符混入 `Spaces` 生成结果。例如 `Spaces(3)`、`T=4` 时：

- 参考行 `"int a"`（缩进 0）下一级自动缩进 = `0 + 3 = 3` → `genSpaces(3)` = `"   "`（3 空格）。
- 3 空格参考行 `"   if (...) {"` 下一级 = `3 + 3 = 6` → `"      "`（6 空格），与第 170 行 `printf` 完全一致。
- 参考行为混合 `"\tfoo"`（`\t` 视觉宽 4）下一级 = `4 + 3 = 7` → `genSpaces(7)` 在 `Spaces` 下生成 7 个空格，视觉列仍落在 7，不会少 1 列或退回 Tab。
- `Tab` 类型下 `step = T`，参考行 `"\tfoo"` 下一级 = `4 + 4 = 8` → `genSpaces(8)` = `"\t\t"`（2 个 Tab）。

### 6.2 缩进参考线逐模式核对

`getLineIndent` 对纯空格行返回精确空格数，`Spaces(3)` 时步长也是 3：

- 3 空格行 `if`：`lineIndent = 3`，循环 `tabSteps=0` 画列 0，`tabSteps` 变为 3 后结束 → 画 1 根（列 0）。
- 6 空格行 `printf`：`lineIndent = 6`，画列 0 与列 3 两根引导线——**列 3 那根正好对齐 `if` 的第 3 列**，不再偏到列 4。

四种 `BlankLineIndentGuideMode` 在步长改为 `indentStepWidth()` 后的行为：

- `OwnIndent`：按各行实际 `lineIndent` 与 `step` 画，3 空格文件落在 0、3、6 网格。
- `FollowNonBlankLineStart`（默认）：纯空行分支把有效 `lineIndent` 设为 `1` 或 `0`（`prevNonBlankIndent > 0 ? 1 : 0`）。循环从 `tabSteps=0` 起画 1 根列 0 引导线后 `tabSteps` 变为 `step >= 1`，恒在第二次迭代前退出，因此仍然精确画 0 或 1 根列 0 线，与 `x` 是 3、2 还是 8 无关；非空行与普通逻辑一致。
- `PreviousNonBlank`：沿用上一非空行 `prevNonBlankIndent`（列数值，非层级计数），步长变为 `x` 后 3 空格行的 3、6 列值都落在 3 网格上，继承一致。
- `Hide`：`lineIndent = 0`，循环不执行，不画线，不变。

切换 `indentStyle` 后视图只调用 `viewport()->update()` 即可立即按新步长重画参考线，不需要 `invalidateWidth` 或重建 `WrapLayout`（文本与字符像素宽度均未改变）。

## 7. 全局默认缩进设置与旧配置迁移

设计对齐现有 `default_newline_type`（`EditorSettings::defaultNewlineType`）：全局默认用于**新文件**与**检测不到缩进证据的已打开文件**，不会在设置页保存时覆盖所有已打开文档的已检测/已手动切换风格。

### 7.1 `EditorSettings`（`editorsettings.h/.cpp`）

- 移除 `mTabToSpaces`、`tabToSpaces()`、`setTabToSpaces()`（`editorsettings.h:37–38,324`），删除 `saveValue("tab_to_spaces", ...)`（`editorsettings.cpp:941`）与 `mTabToSpaces = boolValue("tab_to_spaces", false)`（`1077`）。
- 新增（`editorsettings.h` 已包含 `"qsynedit/types.h"`，可直接用 `QSynedit::IndentStyleType`）：

```cpp
QSynedit::IndentStyleType defaultIndentType() const;
void setDefaultIndentType(QSynedit::IndentStyleType type);
int defaultIndentWidth() const;                  // Spaces 宽度 x
void setDefaultIndentWidth(int width);
```

- 私有成员：`QSynedit::IndentStyleType mDefaultIndentType; int mDefaultIndentWidth;`。
- 持久化（在 `load`/`save` 现有 `tab_width` 附近）：
  - ini `default_indent_type`：字符串 `"Tab"` 或 `"Spaces"`，默认 `"Tab"`。读入时若键不存在（迁移旧用户），检查旧键 `tab_to_spaces`：若 `boolValue("tab_to_spaces", false)` 为真则取 `Spaces`，否则 `Tab`。任何非 `"Spaces"` 字符串都规整为 `Tab`。
  - ini `default_indent_width`：整数，默认 `4`，读取与 setter 统一钳制 `1..16`；保存时只写新键 `default_indent_type` 与 `default_indent_width`。
- `tabWidth`/`mTabWidth`（ini `tab_width`，默认 4，UI `spTabWidth`）**完全保留**：继续设置 `setTabSize` 控制 Tab 显示宽度。

### 7.2 设置页 UI

1. 通用页 `editorgeneralwidget.ui` / `.cpp`：
   - 删除 `chkTabToSpaces`（`editorgeneralwidget.ui:48` 附近 `"Replace tab with spaces"`），同步删除 `editorgeneralwidget.cpp` `doLoad`（65 行）与 `doSave`（约 104 行）中的 `chkTabToSpaces` 两行，并从 `.ui` `<tabstops>`（约 616 行）移除 `<tabstop>chkTabToSpaces</tabstop>`。
   - 保留 `Auto Indent` 与 `Tab Width`（`spTabWidth` 范围 `1..16` 不动）。旧复选框的位置空缺由其下方 `Tab Width` 自然上移，不新增占位控件。
2. Misc 页 `editormiscwidget.ui` / `.cpp`（现有「Default line ending for new files」`groupBoxDefaultNewline` 在 `editormiscwidget.ui:189`）：
   - 紧挨 `groupBoxDefaultNewline` 下方新增 `QGroupBox` `groupBoxDefaultIndent`，标题 `tr("Default indentation for new files")`，水平布局包含：
     - `QRadioButton` `rbIndentTab`，文本 `tr("Tab")`；
     - `QRadioButton` `rbIndentSpaces`，文本 `tr("Spaces")`；
     - `QLabel` `lbIndentWidth`，文本 `tr("Width:")`；
     - `QSpinBox` `spIndentWidth`，`minimum=1`、`maximum=16`；
     - 末尾一个水平弹簧（参照 `horizontalLayoutNewline` 的 spacer 写法）。
   - `<tabstops>` 在 `rbNewlineUnix`、`rbNewlineMac`、`rbNewlineWindows`（258–260 行）之后插入 `rbIndentTab`、`rbIndentSpaces`、`spIndentWidth`。
   - `editormiscwidget.cpp`：
     - 构造函数用 `connect(ui->rbIndentSpaces, &QRadioButton::toggled, ui->spIndentWidth, &QWidget::setEnabled); connect(ui->rbIndentSpaces, &QRadioButton::toggled, ui->lbIndentWidth, &QWidget::setEnabled);`（sender 与 context 均为 UI 内部生命周期控件，或显式传 `this` 作 context），并调用一次初始 enabled 同步。
     - `doLoad`：`rbIndentTab`/`rbIndentSpaces` 按 `defaultIndentType()` 勾选，`spIndentWidth->setValue(defaultIndentWidth())`，同步 `spIndentWidth`/`lbIndentWidth` 的 enabled 为 `rbIndentSpaces->isChecked()`。
     - `doSave`：`setDefaultIndentType(ui->rbIndentSpaces->isChecked() ? QSynedit::IndentStyleType::Spaces : QSynedit::IndentStyleType::Tab)` 与 `setDefaultIndentWidth(ui->spIndentWidth->value())`。

### 7.3 应用默认值的时机

- `Editor::applySettings()`（`RedPandaIDE/src/editor/editor.cpp:5511`）：
  - 删除第 5531 行 `options.setFlag(QSynedit::EditorOption::TabsToSpaces, mEditorSettings->tabToSpaces());`。
  - 保留第 5552 行 `setTabSize(mEditorSettings->tabWidth())`。
  - **不得**在这里给 Document 写 `defaultIndentType`：该函数会被 `EditorManager::applySettings()` 对所有已打开编辑器调用，写进去会把已检测/已手动切换的文档风格全部重置（与 `defaultNewlineType` 不在 `applySettings` 里重置已有文档同理）。
- `EditorManager::newEditor`（`RedPandaIDE/src/editormanager.cpp`，在约 107 行 `e->applySettings()` 之后、约 110 行 `if (!newFile) e->loadFile(...)` 之前）统一加一行预置：

```cpp
e->setIndentStyle(pSettings->editor().defaultIndentType(),
                  pSettings->editor().defaultIndentWidth());
```

  - `newFile == true`：不执行 `loadFile`，Document 保持预置的全局默认（默认 `Tab`）；随后的新文件代码模板 `insertCodeSnippet(fileTemplate)` 中的 autoindent 自然使用这套默认。模板字面量自带的空格保持模板原样（不强制转换模板字符）。
  - `newFile == false`：先以全局默认作底；`loadFile` → `QSynEdit::loadFromFile` → `Document::loadFromFile` 若检测到明确缩进则覆盖为检测值，检测不到（空文件/全顶格）则保持全局默认。
  - 另外两处 `QSynEdit::loadFromFile` 直接调用（multiview demo）也自动获得文档级检测；分屏新视图通过 `setDocument` 共享 Document 时已自带文档的缩进风格。

### 7.4 新建头文件/类向导中的残留死变量

`mainwindow.cpp:9696` 与 `9750`（`on_actionNew_Header_triggered` / `on_actionNew_Class_triggered`）计算了局部 `QString indents`，但通读 9690–9840 行确认**后续拼接 header/source 字符串的代码从未使用 `indents`**（死代码，模板行内也没写缩进）。本功能顺手把这两处对已删除的 `tabToSpaces()` 的引用清掉（直接删除未使用的 `indents` 局部变量与 `if` 块），不改变这两个向导现有生成文本。

## 8. 状态栏、Edit 菜单与刷新链路

完全镜像 CR/LF（`mLineEndingStatus` / `mMenuNewline`）的既有结构。`LabelWithMenu::mousePressEvent`（`labelwithmenu.cpp:31`）在鼠标左键按下时也会投递 `QContextMenuEvent`，因此左键点击和右键点击都能触发现有 `customContextMenuRequested` → 弹出菜单路径，无需改 `LabelWithMenu`。

### 8.1 状态栏控件与菜单

- 成员（`mainwindow.h` 约 914 行 `mLineEndingStatus` 旁）：`LabelWithMenu *mIndentStatus = nullptr;`、`QMenu *mMenuIndent = nullptr;`（同处现有 `mMenuNewline` 在 917 行）。
- 创建与样式：
  - 在 `mainwindow.cpp:210–220` `mLineEndingStatus` 创建之后，用相同 parent/样式表（`"margin-left:5px; margin-right:5px"`）创建 `mIndentStatus`，调用 `ui->statusbar->insertPermanentWidget(1, mIndentStatus)`（紧邻 LineEnding 右侧，保持编码等原有 permanent widget 顺序不被挤到最前——实现时读一下 210–225 行确认现有 insert 索引序列，选紧挨 LineEnding 的位置插入）。
  - 在调色板设置处（`mainwindow.cpp:1244` 附近）加 `mIndentStatus->setPalette(appTheme->palette());`。
- 构建菜单 `buildIndentMenu()`（声明在 `mainwindow.h` 307 行 `buildNewlineMenu` 旁；实现放 `mainwindow.cpp:4006` `buildNewlineMenu` 旁；在构造函数第 334 行 `buildNewlineMenu()` 后立即调用）：
  - `mMenuIndent = new QMenu(this); mMenuIndent->setTitle(tr("Indentation"));`
  - 预设项放进独占 `QActionGroup`（`group->setExclusive(true)`，parent 为 `mMenuIndent`），全部 `setCheckable(true)`：
    - `tr("Tab")`：`data = int(IndentStyleType::Tab)`
    - `tr("Spaces: 2")`、`tr("Spaces: 3")`、`tr("Spaces: 4")`、`tr("Spaces: 8")`：`data = int(IndentStyleType::Spaces)`，另设 `action->setProperty("indentWidth", w)`（避免解析字符串或定义新编码常量）
  - 然后 `mMenuIndent->addSeparator();` 加一个**非 checkable**普通 `QAction` `tr("Custom Spaces...")`（不放进独占 group，避免选中自定义宽度后勾选态无处可落），触发时弹 `QInputDialog::getInt(this, tr("Indent Width"), tr("Spaces per indent level:"), currentSpacesWidth, 1, 16)`，用户 Accept 后调 `applyIndentStyleToCurrentEditor(IndentStyleType::Spaces, value)`（取消则不变；`currentSpacesWidth` 取当前 editor 的 `indentWidth()`，无 editor 时不弹——菜单此时已被禁用）。
  - 预设 action 的 `triggered` 各自连接 lambda `[this, type, w]() { applyIndentStyleToCurrentEditor(type, w); }`（context 传 `this`）。
  - 挂到 Edit 菜单：`ui->menuEdit->insertMenu(ui->actionFoldAll, mMenuIndent);`。由于 `buildNewlineMenu()` 先执行、已把 `mMenuNewline` 插到 `ui->actionFoldAll` 前，紧接插入 `mMenuIndent` 后其位置正好在 `Newline` 菜单之后、`actionFoldAll` 之前。标题与静态 action 文本由 `ui->retranslateUi` 之外自管理的菜单参照 `mMenuNewline` 现状处理（现有 `mMenuNewline` 也未做运行时语言切换重建，不额外扩大范围）。

### 8.2 状态与菜单同步函数

声明（`mainwindow.h` `updateForLineEndingInfo`（129 行）旁）：

```cpp
void updateForIndentInfo(const Editor* editor);
void applyIndentStyleToCurrentEditor(QSynedit::IndentStyleType type, int width);
```

`updateForIndentInfo`（镜像 `mainwindow.cpp:633` `updateForLineEndingInfo`）：

- 若 `mQuitting || mMenuIndent == nullptr || mIndentStatus == nullptr` 直接返回。
- 当 `editor != nullptr && editor->isVisible()`：
  - `type == IndentStyleType::Tab` → `mIndentStatus->setText(" Tab ")`；`Spaces` → `mIndentStatus->setText(QString(" Spaces: %1 ").arg(editor->indentWidth()))`（label 文本与 `LineEnding` 的 `" CRLF "` 一样用不翻译的格式串）。
  - 遍历预设 checkable actions（非 checkable 的 `Custom Spaces...` 跳过）：仅当 action 的 `data` 类型等于 `type` 且（`type == Tab` 或 `action->property("indentWidth").toInt() == editor->indentWidth()`）时 `setChecked(true)`，否则 `false`。因此自定义宽度如 `5` 时预设项全部不勾、标签明确显示 `" Spaces: 5 "`。
  - `mMenuIndent->setEnabled(true)`。
- 否则：label 清空文本、全部 action `setChecked(false)`、`mMenuIndent->setEnabled(false)`。

`applyIndentStyleToCurrentEditor`（手动切换交互入口，供 `mMenuIndent` 各 action 调用）：

1. `Editor *editor = mEditorManager->getEditor();` 为 `nullptr` 直接返回；若目标 `(type, width)`（Tab 类型忽略 width）与当前文档相同，直接 `updateForIndentInfo(editor)` 返回，不弹窗。
2. 若 `editor->readOnly()`：只读文档不允许改写文本，不弹转换询问，直接 `editor->setIndentStyle(type, width)` 后刷新并返回。
3. 普通文档弹出 `QMessageBox`（parent `this`）：
   - `windowTitle`：`tr("Indentation Style")`
   - `text`：`tr("Convert existing indentation to the new indent style?")`
   - `informativeText`：`tr("Yes: replace leading indentation in all lines and switch to the new style.\nNo: switch the style only for future edits.")`（英文源串实现时用单行空格或规范换行，保持 `tr()` 常量）
   - 按钮：`QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel`，`setDefaultButton(QMessageBox::No)`（默认保守，不默认批量改文本）。
4. 分支处理：
   - `Yes` → `editor->convertIndentation(type, width);`（更新文档风格并替换已有行首空白；若文本有变化则标 `modified`、单次 undo、走现有文本变更通知链路）
   - `No` → `editor->setIndentStyle(type, width);`（只改风格；不 `setModified(true)`、不改文本、不触发 reparse）
   - `Cancel` → 不改 Document 任何状态；**必须调用 `updateForIndentInfo(editor)`**，把菜单里已经被用户点亮的 radio 勾选恢复回当前文档真实风格（QAction checkable 点击时 UI 先自勾，Cancel 后靠这里纠正回来）。
5. 所有分支结尾统一调用 `updateForIndentInfo(editor)`。

`editor->setIndentStyle` 内部经 `Document` 发 `indentStyleChanged`，即使改的是共享 `Document`，两个分屏 view 都会重绘；状态栏文本经 8.3 的 `Editor::indentStyleChanged` 连接同步。

### 8.3 菜单弹出与刷新挂接点

- 右键/左键菜单弹出（镜像 `mainwindow.cpp:3914–3916` 与 `4327–4331`）：
  - 构造中 `mIndentStatus->setContextMenuPolicy(Qt::CustomContextMenu);` 并 `connect(mIndentStatus, &QWidget::customContextMenuRequested, this, &MainWindow::onIndentContextMenu);`
  - 槽 `onIndentContextMenu(const QPoint &pos)`（声明放 `mainwindow.h` 382 行 `onLineEndingContextMenu` 旁）：`if (mMenuIndent->isEnabled()) mMenuIndent->exec(mIndentStatus->mapToGlobal(pos));`
- 状态刷新调用点：在每一处 `updateForLineEndingInfo(...)` 调用旁并列调用 `updateForIndentInfo(...)`：
  - `MainWindow::refreshInfosForEditor`（`mainwindow.cpp:1473`，连同 `updateForEncodingInfo` 的各分支一起核对）
  - `MainWindow::removeInfosForEditor`（`mainwindow.cpp:1481`，传 `nullptr`）
  - `mainwindow.cpp:3774`（`updateForLineEndingInfo(focusedEditor)` 处）
- 编辑器信号连接（`RedPandaIDE/src/editormanager.cpp` 约 180–184 行 `newlineTypeChanged` 连接旁）：

```cpp
connect(e, &Editor::indentStyleChanged, mw, [mw, guard = QPointer<Editor>(e)]() {
    if (guard)
        mw->updateForIndentInfo(guard);
});
```

  （符合 AGENTS.md Lambda 寿命规则：有 context `mw`、值捕获 `QPointer<Editor>`，无局部引用捕获。`Editor` 直接继承 `QSynEdit` 的 `indentStyleChanged` 信号。）

## 9. 测试计划与既有测试迁移映射

原则：不删除任何既有测试场景、不删除/弱化既有断言（`QCOMPARE`/`QVERIFY` 原样保留）、不用 `Q_ASSERT` 替代测试断言。所有新用例用 Qt Test 数据驱动放在职责所属 Suite。

### 9.1 既有测试无损迁移映射

迁移关键：让映射后的 `x` 与原 `tabSize` 相等（对 `Spaces` 组设 `width = tabSize`），则第 6 节每条规则在数学上与旧 `TabsToSpaces` 规则逐字等价，因此原期望文本、caret 位置和 undo/redo 断言**一个字都不用改**。

| 文件与测试 | 原设置方式 | 迁移后设置方式 | 断言变化 |
| --- | --- | --- | --- |
| `test_qsynedit_cpp.cpp` `test_tab_input_variants`（约 12669） | `setTabSize(tabSize)` + `options.setFlag(TabsToSpaces, tabsToSpaces)`，`TabIndent=false` | 保留 `setTabSize(tabSize)` 与列 `tabsToSpaces`；把 `options.setFlag(TabsToSpaces,...)` 换成 `mEdit->setIndentStyle(tabsToSpaces ? IndentStyleType::Spaces : IndentStyleType::Tab, tabSize);`（`options` 里其余 flag 不变） | 原 `QCOMPARE(content)`、`caretPos`、undo/redo 断言全保留 |
| 同上 `test_block_indent_variants`（约 12722） | 同上（含 `TabIndent`） | 同上，`width = tabSize` | 全保留 |
| 同上 `test_block_unindent_variants`（约 12788，含 `"\tc"` 混合前缀、不足一级空格） | 同上 | 同上，`width = tabSize` | 全保留 |
| 同上 `test_backspace_tab_boundaries`（约 12866，含 longRun 与 nonBoundary offset 附加行） | 同上 | 同上，`width = tabSize` | 全保留 |
| 同上 `test_delete_tab_boundaries`（约 12960，含 longRun 与 nonBoundary offset） | 同上 | 同上，`width = tabSize` | 全保留 |
| 同上 `test_tab_input_unicode`（约 13058）与 `test_tab_boundaries_font_independent`（约 13096） | `TabsToSpaces = true` + `tabSize` | `setIndentStyle(IndentStyleType::Spaces, tabSize)`（后者 `mEdit` 默认值即 Tab 风格，显式设 `Spaces(tabSize)`） | 全保留（`x == tabSize`） |
| `test_qsynedit_display.cpp` `test_public_edit_fold_rescan`（2632 行） | `options.setFlag(TabsToSpaces, false)` | 直接去掉这一行（新默认即 `IndentStyleType::Tab`，行为相同） | 该测试只断言折叠区间一致性，全部保留 |
| `test_qsynedit_display.cpp` `test_rainbow_indent_guides`、`test_blank_line_indent_guide_modes`（3751–3950） | `setTabSize(4)`，默认 Tab 风格 | 不动 | 默认 `Tab` 下步长仍为 4，全部原断言自动通过 |
| `RedPandaIDE/test/test_editor_symbol_completion.cpp` `configureIndentation`（32 行）与 `addIndentationCases`（22 行） | `options.setFlag(TabsToSpaces, tabsToSpaces)` | 去掉该 flag，改调 `mEditor->setIndentStyle(tabsToSpaces ? QSynedit::IndentStyleType::Spaces : QSynedit::IndentStyleType::Tab, 4);` | 4 行用例 `manual_tabs`/`manual_spaces`/`auto_tabs`/`auto_spaces` 的 `indent` 与内容断言全保留 |

`grep` 收尾核对项：迁移完成后全仓库搜索 `TabsToSpaces`、`tabToSpaces`、`tab_to_spaces`（除文档迁移说明与 `EditorSettings` 中迁移兼容读取 `tab_to_spaces` 的那一行外）应为 0 残留。

### 9.2 新增测试用例

1. **Document 检测与加载边界（`libs/qsynedit/test/test_document.cpp`）**
   - 直接调 `mDoc->loadFromFile`（走公开包装）验证：
     - 纯 Tab 缩进（`tabLines > spaceLines`）→ `IndentStyleType::Tab`；
     - 3 空格文件（如 `"if (x) {\n   int a;\n      int b;\n}\n"`）→ `Spaces` 且 `getIndentWidth() == 3`；
     - 2、4、8 空格文件 → `Spaces` 且 `x` 分别为 2、4、8；
     - 单一层级 3 空格小文件（所有非空行要么顶格要么 3 空格）→ `Spaces(3)`（GCD 分支）；
     - 续行对齐噪声（4、8 及 17 空格）→ `Spaces(4)`；
     - 空文件、纯顶格代码、不规则单空格缩进 → 检测不改写预置值（先 `mDoc->setIndentStyle(IndentStyleType::Spaces, 2)` 再 `loadFromFile` 这类文件，验证仍为 `Spaces(2)`）；
     - 检测后 `mDoc->modified()` 为 `false`，文本逐行与文件一致。
   - 编码路径覆盖：`ENCODING_AUTO_DETECT` 的 ASCII、UTF-8、UTF-8 BOM、UTF-16 BOM、UTF-32 BOM；显式 `ENCODING_UTF8`；非 UTF-8 编码经 `tryLoadFileByEncoding` 成功回退的分支（可用 Latin1/GBK 测试字节串构造非 ASCII 行验证回退后仍检测到 3 空格）。
   - `loadContent` / `setText` 不触发检测：先设 `Spaces(3)`，`loadContent("\tfoo\n\t\tbar")` 后仍为 `Spaces(3)`。
   - `setIndentStyle`：宽度钳制（0 → 1，99 → 16）、同值重复设置不发射信号、不同值发射 `indentStyleChanged`（用 `QSignalSpy` 断言 `count() == 1`，该信号语义简单不受合并影响）；保存/重开文件不写入风格元数据但再次加载会重新检测。
2. **编辑行为矩阵（`libs/qsynedit/test/test_qsynedit_cpp.cpp`）**——重点覆盖 `tabSize != x` 交叉组合（默认 `T=4` 与 `x=3` 是主角，另加 `T=8, Spaces(3)`、`T=4, Spaces(2)`、`T=8, Tab`）：
   - autoindent（`processCommand` 换行/`doBreakLine`，以及 C++ `autoIndent` 下输入 `{`/`:`/`*`/`}` 和粘贴多行）：3 空格缩进 `if` 块内按 Enter 新行生成 6 个空格（不是 4 或 7）；`if` 行按 Enter 生成 3 个空格；`}` 回退到参考行的 3 列而非 4 列；参考行为 `"\t"` 前缀混合行时按视觉列计算一致。
   - Tab 键（`EditCommand::Tab`，`TabIndent` 关）：`Spaces(3)` 在列 0 插 3 空格、列 1 插 2 空格、列 3 边界插完整 3 空格、正文含 CJK `"中"`（逻辑列 2）后插 1 空格；`Tab` 类型任意位置插 `"\t"`。
   - 块缩进/反缩进（`BlockIndent`/`BlockUnindent`/`ShiftTab`）：`Spaces(3)` 单行/多行插 3 空格、删 1–3 空格（2 空格行删 2、5 空格行删 3 余 2）、首字符为 `\t` 的行删 1 个 `\t`、caret 和 selection 位置同步正确（补上 caret/selection 断言，undo/redo 后文本与选区恢复）；`Tab` 类型插 1 个 `\t`。
   - Backspace/Delete：交叉宽度下边界 `k*x` 处一次删到上级边界/删一组，非边界只删 1 个空格；`Tab` 类型下空格逐个删；`x=1` 时按单个空格边界行为不卡死（`calcLogicalColumn` 与取模正常，`x` 已被钳 ≥1，无除零）。
   - Tab 显示宽度不变硬断言：同一 `\tfoo` 内容下记录 `mEdit->setTabSize(4)` 时 `charToGlyphLeft(0, 1)`（`\t` 后字符左缘像素 x）在 `setIndentStyle(Spaces, 3)` 前后完全相同；改 `setTabSize(8)` 时像素位置仍按 `T=8` 变化。同样断言 `spaceWidth()` 不受 `setIndentStyle` 影响。
3. **缩进参考线像素位置（`libs/qsynedit/test/test_qsynedit_display.cpp`）**
   - 复用 `test_blank_line_indent_guide_modes` 的 `guideXsAtRow` 像素扫描 lambda（独立函数或同文件 helper），固定 `guideColor`、关闭抗锯齿、单色 `tabSize=4`：
     - `Spaces(3)` 文本 `{"if (a) {", "   if (b) {", "      f();", "   }", "}"}` 时，在 `"      f();"` 行解析出的引导线像素 x 列表（2 根）应等于 `"   if (b) {"` 行（1 根，列 0）加一根偏移 `3 * spaceWidth()` 的线——具体断言两根 x 分别等于列 0 线 x 与 `textOffset + 3*spaceWidth - ...` 对应像素位置（直接取列 0 线 x 并比较 `x[1] - x[0] == 3 * editor.spaceWidth()`，避免硬编码 textOffset 常量，并断言 `x[1] - x[0] != 4 * editor.spaceWidth()`）。这根线位于 `if`（第 3 列）正下方。
     - 四种 `BlankLineIndentGuideMode` 在 `Spaces(3)` 与 `Tab`（`tabSize=4`）下各跑一遍：尤其验证 `FollowNonBlankLineStart` 在 `Spaces(2)`/`Spaces(3)`/`Spaces(8)` 下仍只画列 0 那一根线（`lineIndent=1` 不被大步长多画）。
   - 共享 Document 多视图：两个 `QSynEdit` 用 `setDocument` 指向同一 `PDocument`，对其中一个调 `setIndentStyle(Spaces, 3)`，断言另一个的 `indentType()`/`indentWidth()` 同步、另一个视图也收到 `indentStyleChanged`（`QSignalSpy`）且文本不变。
   - `convertIndentation`（直接单测 `QSynEdit` 方法，不需要弹窗/事件循环定时器）：
     - 按 4.4 示例表逐项断言转换后文本（`Spaces(3)`→`Spaces(4)` 的 3→4、6→8，`Spaces(4)`→`Spaces(2)` 含 col=14 余量折算，Tab→Spaces，Spaces→Tab 含 `T=4` 与 `T=8`）；
     - 纯空白行（空串、全空格、全 Tab 空白行）与正文内部空格/Tab 保持逐字符不变；
     - CRLF 与 LF 文档转换后行尾风格（`getNewlineType()`）与行数不变；
     - 转换后 `indentType()`/`indentWidth()` 已是新值；
     - 一次 `mEdit->undo()` 完整恢复原 `content()`（断言只撤一次即全恢复，第二次 undo 不改变或回到转换前的用户前一操作），redo 恢复转换后文本；
     - 转换结果与原文完全相同时（例如全顶格文档切 `Spaces(3)`）不新增 undo 项（`canUndo()` 状态与转换前一致）且不置 `modified`（用 `mEdit->setModified(false)` 先复位再断言）；
     - `setReadOnly(true)` 时 `convertIndentation` 不改文本（由 `replaceContent` 守卫），需要测纯风格切换走 `setIndentStyle`。
4. **IDE 设置、迁移、状态栏与菜单（`RedPandaIDE/test/`，先 grep 现有设置测试文件再落点，不硬造新目标）**
   - 默认设置：`defaultIndentType() == IndentStyleType::Tab`、`defaultIndentWidth() == 4`；保存后读回 `Spaces(3)` 往返一致；宽度边界钳制。
   - 迁移：预写旧 ini 只有 `tab_to_spaces=true`（无 `default_indent_type`）→ 加载后 `defaultIndentType() == Spaces`；`tab_to_spaces=false` → `Tab`；已有 `default_indent_type="Tab"` 时忽略旧 `tab_to_spaces=true`（新键优先）。
   - `Editor::applySettings()` 不覆盖文档缩进风格：先 `editor->setIndentStyle(Spaces, 3)`，调用 `editor->applySettings()` 后仍为 `Spaces(3)`，`tabSize()` 等于 `tabWidth` 设置。（对话框的 Yes/No/Cancel 分支逻辑在 `MainWindow` 菜单动作里保持薄封装，核心行为已由上面 `setIndentStyle` 与 `convertIndentation` 无界面测试覆盖；如写弹窗分支测试，把选择结果抽成纯分支参数辅助函数再测，不用定时器点模态框。）
   - `EditorManager::newEditor` / `openFile`：新建文件 Document 为全局默认（默认 `Tab`）；打开 3 空格磁盘临时文件自动变为 `Spaces(3)` 且 `editor->modified() == false`；打开顶格文件保持全局默认。
   - 状态栏与菜单：`MainWindow` 层若已有测试夹具则测 `mIndentStatus` 文本（`" Tab "` / `" Spaces: 3 "`）、预设 action 勾选与 Custom 项宽度不勾预设、点击菜单项后 `editor->modified()` 不变、文本不变；无 editor/不可见 editor 时 label 清空且菜单禁用。

## 10. 实施顺序与验证

### 10.1 单次内聚实施（不建议拆成半迁移阶段）

`TabsToSpaces` 的生产引用点（6 处）与测试引用点（`test_qsynedit_cpp`、display 一处、symbol completion 一处）必须在同一改动里一起切到 Document 缩进风格：若拆成「先加 Document 字段、后改引用」两个提交，中间提交会出现 Document 字段没人读、`TabsToSpaces` 仍生效的假双轨状态，或旧测试中途大面积失败。因此在一个内聚步骤内按下列顺序完成并一次跑通验证：

1. `types.h` 加 `IndentStyleType`；`Document` 加字段、getter、`setIndentStyle`、`indentStyleChanged` 信号、`loadFromFile`/`loadFromFileImpl` 包装与 `detectIndentStyle`。
2. `QSynEdit` 加委托接口、`indentStepWidth`、`indentStyleChanged` 转发（构造与 `setDocument` 两处连接）；`qsynedit.cpp` 6 处替换 `TabsToSpaces`，删 `EditorOption::TabsToSpaces`；改 `cppformatter.cpp` 3 处步长与 `painter.cpp` 引导线步长。
3. 迁移第 9.1 节全部既有测试并补齐第 9.2 节 QSynEdit/Document 测试，先编跑 `test-qsynedit` 确认 QSynEdit 层自洽。
4. `EditorSettings` 换默认缩进配置与迁移；`editorgeneralwidget`、`editormiscwidget` UI 与 `.cpp`；`Editor::applySettings` 与 `EditorManager::newEditor`；`mainwindow.cpp` 删死变量 `indents`、加状态栏/菜单/信号刷新；同步迁移 `test_editor_symbol_completion.cpp` 与新增 IDE 测试。
5. 用户可见文案翻译与文档收尾：
   - 运行项目惯用的 `lupdate` 更新 `RedPandaIDE/translations/` 下 `.ts`（或按现有翻译维护流程补齐新增 `tr()` 字符串：英文原文 `Default indentation for new files`、`Tab`、`Spaces`、`Width:`、`Indentation`、`Spaces: %1`、`Custom Spaces...`、`Indent Width` 等；删除不再用的 `"Replace tab with spaces"` 译文条目）。简体中文/繁体中文补齐对应译文（繁简与现有编辑器设置术语一致）。
   - 更新 `NEWS.md` 当前版本节（英文，记新增按文件缩进风格检测与默认缩进设置、缩进编辑与参考线统一使用文档缩进风格）。
   - 实施完成、测试通过后按 `AGENTS.md` 归并设计文档：把本方案已生效的规则写入 `docs/design/qsynedit/qsynedit-design.md`（2.1 Document 字段、3.5 标题与 `TabsToSpaces` 段落改为 Document 缩进风格、5.5 参考线步长说明、6.2 信号清单加 `indentStyleChanged`）和 `qsynedit-indent-tab-design.md`（更新第 1–5 节现行规则，去掉「没有修改必要」的旧结论）；本方案文档加完成时间戳 `YYYY-MM-DD` 并移入 `docs/design/qsynedit/history/`，同步更新 `docs/design/architecture.md` 索引。

### 10.2 验证门禁（实施时执行，设计阶段不跑构建）

按 `AGENTS.md` 第 4 节与 `BUILD.md`：

- Qt5 Release（`/r/build-redpanda-qt5-release`）构建 `all-test-targets` 并执行 `ctest --output-on-failure`；先单跑 `test-qsynedit`、`test-editor`（含 `test_editor_symbol_completion.cpp`）快速收敛，再跑全量 CTest。
- Qt5 Debug（`/r/build-redpanda-qt5-debug`）同样 `all-test-targets` + `ctest --output-on-failure`。
- Qt6 narrowing 检查：本地 `/r/build-qt6-off`（带 `-Werror=narrowing`）编译本次改动的全部 `.cpp.obj`（含 Qt6 特有 `QString`/`QInputDialog` 重载差异与 `qsizetype` 窄化，不用 `static_cast<int>` 掩盖可改类型的数值）。
- `QSynEdit` 默认行为对照：未显式设置 `indentType` 的新文档默认 `Tab`、`tabSize=4`，与旧默认 `TabsToSpaces=false, tabSize=4` 行为一致。

## 11. 提交前自审要点（主 Agent 自审清单）

- 通读完整 diff：范围仅限本功能文件、相关测试、`.ts` 与指定文档；无 sub-agent 生成物、无临时日志/脚本。
- 全仓 grep 确认 `TabsToSpaces`/`tabToSpaces` 零残留，`tab_to_spaces` 只剩 `EditorSettings` 迁移读取分支。
- 检查 `setIndentStyle` 与 `loadFromFile` 检测没有改 `mModified`、没有发出 `contentChanged`/`statusChanged` 触发的自动 reparse；`convertIndentation` 只在确认 Yes 且文本确有变化时经 `replaceContent` 修改文本；菜单 Cancel 分支正确恢复 action 勾选。
- 核对 lambda 连接都有正确 context、无引用捕获局部变量。
- 核对测试场景计数：第 9.1 节每一组数据循环参数与迭代次数与原文件完全一致（除映射字段名外），无 `QSKIP`/删行缩期望。

## 12. 实施偏差记录（归档补充）

实施相对前文草稿有两处明确落点调整，以上现行文档已按实际实现记录：

1. 枚举定名 `IndentStyleType`（`types.h`），而非草稿早期的 `IndentType`：后者与 `syntaxer/syntaxer.h` 已存在的块语法枚举 `enum class IndentType { Brace, Parenthesis, ..., None }` 重名冲突。Document 访问器沿用现有 `get*` 命名：`getIndentType()`/`getIndentWidth()`/`setIndentStyle()`；`QSynEdit` 侧为 `indentType()`/`indentWidth()`/`setIndentStyle()`/`indentStepWidth()`/`convertIndentation()`。
2. `convertIndentation` 在 `mReadOnly` 时在最开头直接返回（文本和缩进风格均不变）；`MainWindow` 手动切换入口本身对只读文档也只做 `setIndentStyle`、不弹替换询问。`test-editor` 通过 `test_editor_manager_stubs.cpp` 桩接 `MainWindow::updateForIndentInfo` 与共享 stub `EditorSettings`（成员类内默认值 `Tab`/`4` 保证未 `load()` 也安全）。
3. 测试隔离：`TestQSyneditCpp` 共享 `mEdit`，在既有 `cleanup()` 中复位 `setIndentStyle(Tab, 4)`；`TestQSyneditDisplay::init()` 同样先复位默认 Tab 缩进风格，防止前面 `loadFromFile` 自动检测结果泄漏给后续用例。
4. 状态栏位置：`mIndentStatus` 紧接在 `mLineEndingStatus` 后以 `insertPermanentWidget(1, mIndentStatus)` 插入，其它原有状态项仍以 0 索引前插，最终左起顺序为 `FileInfo`、`Encoding`、`LineEnding`、`Indent`、`FileMode`。
