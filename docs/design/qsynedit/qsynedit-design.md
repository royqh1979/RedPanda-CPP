# QSynEdit 设计文档

本文档记录 QSynEdit（`libs/qsynedit/`）当前实现的设计与关键决策依据，内容以代码为准，随实现演进而更新。只写现状与约定；具体修改历史见 git log，不记入本文档。

## 目录

- [1. 撤销/重做（Undo/Redo）](#1-撤销重做undoredo)
- [2. 文档模型](#2-文档模型)
  - [2.5 多视图支持现状（已实现）](#25-多视图支持现状已实现)
- [3. 坐标体系](#3-坐标体系)
- 4. 语法高亮
  - [4.5 行级 token 缓存与绘制/查询消费](#45-行级-token-缓存与绘制查询消费)
- 5. 代码折叠（待补）
- [6. 信号机制](#6-信号机制)
- [7. 文件编码与 BOM](#7-文件编码与-bom)
- [8. 选区模型](#8-选区模型)

## 1. 撤销/重做（Undo/Redo）

> 归属：`UndoList`/`RedoList` 实例由 **Document** 持有（多视图共享同一份历史；
> 各视图经 `QSynEdit::mUndoList`/`mRedoList` 别名访问）。新编辑使 redo 栈失效的清理
> 由 Document 自己完成（`addedUndo` 时按 `insideRedo`/栈顶类型判定）；undo/redo 操作
> 完成后由触发视图调 `Document::notifyUndoRedoStateChanged()`，所有视图据此同步
> modified。块级 caret/选区快照是视图无关的纯数据，恢复时套用到触发 undo/redo 的
> 视图（详见 2.5 与 `qsynedit-multiview-analysis.md` 2.3）。

### 1.1 数据结构

**`UndoItem`**（`document.h`）——一次变更的记录，**immutable**（构造后只读）：

- `changeReason`（`ChangeReason`，`document.h`）：变更类型，决定 undo/redo 的逆操作方式；
- `changeStartPos` / `changeEndPos`（`CharPos`）：变更区间；
- `changeText`（`QStringList`）：变更相关文本（含义随 reason 而变）；
- `changeNumber`：分组编号，同一次逻辑操作（块）内的多个变更共享同一编号；
- `changeSelMode`（`SelectionMode`）：变更发生时的选择模式（普通/列）。

**派生类扩展**：需要额外字段的变更类型通过派生携带（基类只有虚析构，item 经
`shared_ptr` 在 undo/redo 栈间原样往返），避免所有 item 分摊内存。现有：

- **`ColumnDeleteUndoItem`**（`ChangeReason::ColumnDelete`）：列删除的撤销记录。
  列删除的带边缘在**每行独立吸附**字形边界，这些左缘位置在删除后无法从带位置
  重新推导（非等宽字形下信息已丢失），因此在删除时把每行左缘字符索引
  （`perLineLeftChars`，与 `changeText` 平行）记入 item；undo 按记录逐行精确回插，
  redo 仍在恢复后的文档上按带重放（该路径本就精确）。

**`CaretAndSelectionInfo`**（`document.h`）——光标与选区快照，按 `changeNumber` 成对（变更前/变更后）保存。

### 1.2 UndoList 的职责

`UndoList`（`document.h`，实现 `document.cpp`）不只是栈，还承担：

- **变更编号分配**：`mNextChangeNumber` 递增分配，`beginBlock` 时取号（`document.cpp`）；编号是 undo/redo 分组归并的唯一依据；
- **嵌套分组块**：`beginBlock`/`endBlock` 用 `mBlockLock` 计数支持嵌套；块开始时记录"变更前"光标快照，块结束且栈非空时记录"变更后"快照并发出 `addedUndo` 信号（`document.cpp`）；
- **`addedUndo` 信号**：驱动 UI 更新"可撤销"状态。发射契约（`test_undo_added_signal` 验证）：每个非空块结束时由 `endBlock` 恰好发射一次（GroupBreak 项不额外发射）；undo 不发射；**redo 经 `restoreChange` 每恢复一个块发射一次**（undo 栈增长，UI 必须刷新），按 `mLastRestoredItemChangeNumber` 对同块多项去重（`document.cpp`）；
- **保存点追踪**：`mInitialChangeNumber`/`initialState()`/`setInitialState()`，用于"文档未修改"判定（`document.cpp`）；
- **`insideRedo` 标志**：标记当前处于 redo 过程中（见 1.5）；
- **`maxUndoActions`/`mFullUndoImposible`**：声明了深度限制，但裁剪逻辑未实现（半成品，见 1.7）。

### 1.3 RedoList 的职责

`RedoList`（`document.h`，实现 `document.cpp`）是**被动**的：

- 一个变更项栈（peek/pop/clear/lastChangeReason）；
- 按 `changeNumber` 存取 caret/selection 快照（`mCaretInfoBeforeChange`/`mCaretInfoAfterChange`）。

它不分配编号、不分组、不发信号、不追踪保存点——这些都在 UndoList 侧。

### 1.4 协作流程

1. **编辑时**：`QSynEdit::beginEditing`/`endEditing`（`qsynedit.cpp`）包装编辑操作，内部调 `mUndoList->beginBlock/endBlock`；各编辑命令经 `addChangeToUndo`（`qsynedit.cpp`）记录 `UndoItem`。
2. **undo 时**（`doUndo`，`qsynedit.cpp`）：先弹出连续的 `GroupBreak` 项搬入 redo 栈；然后按 `changeNumber` 归并执行（同编号视为一次逻辑操作；`GroupUndo` 选项开启时还会归并相邻同类型变更）；每个 `doUndoItem` 把 redo 所需数据 push 进 `mRedoList`；结束后把 caret/selection 快照从 undo 侧搬到 redo 侧，并按"变更前"快照恢复光标与选区。
3. **redo 时**（`doRedo`，`qsynedit.cpp`）：镜像过程——`GroupBreak` 搬回 undo 栈（`restoreChange`），按编号归并执行 `doRedoItem`，快照搬回 undo 侧，按"变更后"快照恢复光标与选区。
4. **新编辑发生时**：redo 栈清空。

### 1.5 编辑操作的三种实现类型

`doUndoItem`（`qsynedit.cpp`）和 `doRedoItem`（`qsynedit.cpp`）各有一个按 `ChangeReason` 的 switch，每个分支手写逆逻辑。按 redo 的实现策略分三类：

**A 类：数据回放型（undo/redo 对称）**

| 操作 | undo | redo |
|---|---|---|
| `Input` | 共享 `doUndoRedoInput`（`qsynedit.cpp`）：用存储的旧文本逆向替换，被替换文本存进 redo 项 | 同一 helper，方向相反 |
| `ReplaceContent` | `doUndoRedoContentReplacement` 调 `Document::replaceContent` 恢复 item 保存的旧全文，当前全文入 redo 项 | 同一 helper，方向相反 |
| `Insert` | 删除区间，删掉的文本存进 redo 项 | `doInsertText` 回放存储文本 |
| `Delete`/`DeleteChar`/`DeletePreviousChar` | `doInsertText` 回插存储文本 | `doDeleteText(start,end)` |
| `ReplaceLine` | 换回旧行文本（undo 时把当前行文本存进 redo 项） | 换回另一份 |
| `MoveLine` | from/to 行号互换回放 | 同数据正向回放 |
| `InsertLine` | 空文档首行特例，对称 | 对称 |

**A 类变体：`ColumnDelete`（undo 数据回放 + redo 命令重放）**

- undo：按 `ColumnDeleteUndoItem::perLineLeftChars` 逐行精确回插删除文本
  （`qsynedit.cpp`），item 经 `addRedo(PUndoItem)` **原样**入 redo 栈；
- redo：重放 `doDeleteText` 按列带重新删除（`qsynedit.cpp`，恢复后的文档上
  该路径本就精确），item 经 `restoreChange(PUndoItem)` 原样搬回 undo 栈。

item 在两栈间原样往返（不经字段拷贝），`perLineLeftChars` 因此对整个 undo/redo
往返周期可用（见 1.1）。

**B 类：命令重跑型（redo 不是回放数据，而是重跑编辑命令本身）**

- `LineBreak` → redo 重跑 `doBreakLine()`（`qsynedit.cpp`）
- `MergeWithNextLine`/`MergeWithPrevLine` → redo 重跑 `doMergeWithNextLine()`/`doMergeWithPrevLine()`
- `DuplicateLine` → redo 重跑 `doDuplicateCurrentLine()`

这些 redo **完全不用存储的文本**，其正确性依赖：

1. 相同文档状态下命令执行的确定性；
2. `mUndoing`/`mUndoList->setInsideRedo` 标志对重复记录的抑制——重跑会走正常编辑路径，靠 `qsynedit.cpp` 等十余处 `if (!mUndoing)` 避免再次入栈；
3. undo 侧拆分行时的 `shouldInsertAfterCurrentLine`（`qsynedit.cpp`）依赖**语法解析状态**（`calcSyntaxStateAtLine`）——undo 的结果受解析器状态影响。

**C 类：状态项（单项数据不自完备）**

`Caret`/`Selection`/`LeftTop`：undo 时存进 redo 的是原 item 数据而非当前状态；`doRedoItem` 的 Caret/Selection 分支未做恢复（代码中相关行被注释，`qsynedit.cpp`）；`LeftTop` 的 undo/redo 分支设置的是同一个值。单项层面 redo 不完备，正确性靠块级 caret/selection 快照兜底（`doUndo`/`doRedo` 末尾的块级恢复）。

> 注：`LeftTop` 项把滚动像素偏移（`leftPos()`/`topPos()`，均为像素值）存入 `changeStartPos` 的 `ch/line` 字段（`qsynedit.cpp`）。这是**有意复用**——`UndoItem` 只有 `CharPos` 可承载位置信息，undo/redo 两侧约定一致、信息能完整往返；属风格问题而非误用。`CharPos` 字段含义随 `ChangeReason` 而变的多义性详见 3.4。

### 1.6 为什么不能合并 UndoList/RedoList

1. **UndoItem 不是自完备的变更记录**：B 类操作的 redo 依赖重跑命令而非数据回放，C 类依赖块级快照兜底——无法抽象成"统一变更记录 + 方向"的对称模型。
2. **职责不对称**：编号分配、分组块、`addedUndo` 信号、保存点、`insideRedo` 都在 UndoList 侧；RedoList 是被动的。合并会把这些不对称职责塞进一个类，语义反而更模糊。
3. **抑制层脆弱**：B 类 redo 重跑命令时，正确性依赖贯穿十余处编辑路径的 `mUndoing` 抑制；任何合并/重写都必须先理清这层，风险高。

可做的收敛仅限于**存储层**：两个类重复的"栈 + caret/selection info 两张映射"可提取为内部共享组件（如 `ChangeStack`），公共接口与上述语义保持不变。

### 1.7 已知疑点（2026-11 已全部查实并清理）

- ~~`maxUndoActions`/`mFullUndoImposible`~~：**已删除**。是 SynEdit 传承的废弃半成品（只有声明没有实现，标志从未被置真）。设计决定：undo 历史**不设上限**——上限命中的代价（无法继续撤销）是实打实的不便，而现代机器上编辑记录占满内存的可能性微乎其微（Roy 定）。
- ~~`UndoList::addChange` 的 `Q_ASSERT(inBlock())` 与紧随的 `if (!inBlock())` 分支矛盾~~：查实**不变式真实成立**——所有 `addChange` 调用点都在 `beginEditing`/`endEditing` 开启的块内（undo/redo 期间 `mUndoing` 抑制 `beginBlock`，但也同步抑制 `addChangeToUndo`/`addGroupUndoBreak`，不会块外调用）；`addedUndo` 统一由 `endBlock` 发射一次（见 1.2 发射契约）。**已删除** `addChange`/`addColumnDeleteChange` 中的 `!inBlock()` 死分支，断言保留。
- ~~`doUndoItem` 的 `Delete*` 分支判断 `ChangeReason::MergeWithNextLine`~~：确认**不可达**（`MergeWithNextLine` 有独立 case，其 caret 处理 `setCaretPos(changeStartPos)` 与该死分支的意图一致）——是拆出独立分支时的残留，**已删除**；caret 恢复行为由 `test_delete_undo_caret_position` 锁定。

## 2. 文档模型

### 2.1 Document 的职责清单（现状审计）

`Document`（`document.h`，实现 `document.cpp`）实际承担 **6 项职责**：

1. **文本内容**：行存储与编辑（`insertLine`/`deleteLines`/`moveLine`/`putLine`/`setText`/`setContents` 等）、空文档不变式（`ensureHasLine`，`document.cpp`）、行序号（`lineSeq`/`isLineSeqExistsNoLock`（调用方持 `Document::LockGuard` 批量判活）/`mLineSeqBits` 为 `QVector<quint32>` 存活位图，每字 32 位、按 `lineSeq - mLineSeqBase` 相对位下标索引，删除产生大量空洞且超过阈值时按当前 `mLines` 最小/最大存活 seq 重建压缩，不存 `PDocumentLine` 指针）、批量更新（`beginUpdate`/`endUpdate`）。
2. **语法分析结果**：每行 `PSyntaxState` 的存取（`getSyntaxState`/`setSyntaxState`），以及其字段的访问器——`parenthesisLevel`/`bracketLevel`/`braceLevel`/`blockLevel`/`blockStarted`/`blockEnded` 全部直接读 `syntaxState()` 的字段（`document.cpp`）。注意语法状态不只服务高亮：`shouldInsertAfterCurrentLine`（`qsynedit.cpp`）用它做编辑决策，因此它是"模型+编辑"共享的数据。此外按非 lazy 方式持有每行常驻 token 切分列表（`DocumentLine` 内的值成员 `QVector<LineToken> mTokens`，`reparseLines`/`reparseAll` 扫描时同步生成），供绘制窗口化取 token、`getTokenAttr` 点查询以及 `getMatchingBracket`/`getContainingBlockStart`/`getContainingBlockEnd` 括号与块配对使用（见 4.5）。
3. **字形分段**（`mGlyphStartCharList`，类型为 `PackedIntList`——内部以 `QByteArray` 紧凑存 `quint8`/`quint16`/`int32_t` 元素，`mShift`（0/1/2）记录元素宽度（字节宽 `1 << mShift`）和逻辑个数 `mSize`，`mBytes` 字节长度记已分配容量；值域 ≤255 用 1B、≤65535 用 2B、更大用 4B，`append`/`set` 遇超当前值域的值自动升宽（`widenForValue` 一趟直转目标宽度并保持元素容量，1B 可直跳 4B），修改前经 COW detach 不影响共享副本；`PackedIntList` 公开接口只做纯紧凑整数列表，无任何文本分段方法，分段规则保留在 `glyphcalculator.cpp` 的 `calcGlyphStartCharList`/`expandGlyphStartCharList`。`calcGlyphStartCharList` 按文本长度选初始宽度（≤256 字符用 1B、≤65535 用 2B、否则 4B）并预 `reserve(text.length())` 后 `append` 直写紧凑缓冲，`setLineText` 整体赋值。头文件内联 `operator[]`（及 `at`）与 `size`/`searchForSegmentIdx`/`calcSegmentInterval` 按 `mShift` 原地读紧凑数据（内联便于循环外提宽度判断），COW 拷贝/按值返回 O(1) 不解包；Document、折行布局、painter 和输入法缓存均直接消费 `PackedIntList`），**与字体无关**，留在 `DocumentLine`；
   分段工具函数与 `GlyphCalculator` 同在 `glyphcalculator.h/.cpp`）。
   字形像素位置与行宽（**与字体有关**）已完全移到视图侧：QSynEdit 持有
   `GlyphCalculator`（视图字体）与按行 seq 键控的 `WrapLayout` 缓存
   （`mWrapLayouts`），由 `wrapLayout()` 按需同步精算或后台 worker 补算。
   `WrapLayout::glyphStartXList` 用 `PackedIntList` 紧凑存每 glyph 的像素左缘绝对 X（所有值均在 `[0, totalWidth]` 内，构建时 `reserve(glyphCount)` 后 `append`，默认从 1B 起步，某像素 X 超 255 时自动升 2B、超 65535 时自动升 4B，无需预先知道 `totalWidth`）；`segmentStartChars`/`segmentStartXs` 保持 `QVector<int>`（4B 元素、无宽度限制），初始值统一赋同一个 `static const QVector<int>{0}` COW 常量缓冲而非逐行 `append(0)`：约九成 1 段行和空行直接共享这一块缓冲、不分配任何段数组堆块（每行只占两个 8B `QVector` 指针），出现第 2 段 `append` 时由 `QVector` 原子引用计数 COW detach 分配各自缓冲（跨 GUI/worker 线程共享安全）；painter 绘制时的当前像素 X 列表 `glyphStartPositionsList` 与输入法缓存 `GlyphPostionsListCache::glyphPositionList` 也用 `PackedIntList`（与 `WrapLayout` 间 COW 浅拷贝赋值，仅在 `recomputeGlyphPositions` 时经 `set` detach 改写或 `append` 扩展行尾装饰），裁剪窗口二分用 `lowerBoundIndex`/`upperBoundIndex`（等价 `std::lower_bound`/`std::upper_bound` 下标），`QSynEdit::glyphStartXList(line)` 也返回 `PackedIntList`；只有非布局缓存临时字符串的 `GlyphCalculator::calcGlyphPositionList` 仍返回 `QVector<int>`；
   painter 只为含 IME preedit 的行现算位置（preedit 文本不属于文档行，
   结果只供当次绘制与输入法光标定位缓存，**不写回**布局缓存）。
   最长行跟踪（`mMaxLineWidthSeq`）在缓存写入点比较更新；非最长行变长只与当前最大值比较，最长行失效时才从缓存重找。失效期间不刷新水平滚动条，得到有效值后统一通知一次；重找只读缓存，不触发布局计算。
   单行插入和 SetLine 同步计算并更新 RowIndex，不创建重复后台任务；后台 Job 只处理缓存缺失行，结果仍按 seq 回写 RowIndex。
   失效规则：SetLine 按 seq 删缓存项；Delete 的死项不可达、惰性压缩；
   Move 的 seq 随行走、缓存自然有效。**Document 不再持有字体/字号/tabSize
   等任何度量状态**（构造函数不再接收 `QFont`），也不再提供像素 API。
4. **文件 I/O 与编码**：`loadFromFile`/`saveToFile`、UTF-16/32 BOM 处理（`loadUTF16BOMFile` 等，`document.cpp`）、编码探测（`tryLoadFileByEncoding`）、换行风格（`NewlineType`/`lineBreak`）、`appendNewLineAtEOF`。
   - **缩进风格现状**：`mIndentType`（`QSynedit::IndentStyleType`，枚举值 `Tab` / `Spaces`，定义在 `types.h`）构造默认 `Tab`，`mIndentWidth`（Spaces 宽度 `x`，合法范围 `1..16`）构造默认 `4`。`getIndentType`/`getIndentWidth`/`setIndentStyle` 只读写该元数据：钳制宽度、同值幂等不通知、出锁后发 `indentStyleChanged()` 信号，不改行文本、不置 `mModified`、不触发重解析。`loadFromFile` 在内部 `loadFromFileImpl` 成功返回后调用 `detectIndentStyle` 自动检测（异常退出不检测；检测不到证据时保持原值，便于上层预置全局默认）；`setText`/`loadContent` 不检测。规则详见 `qsynedit-indent-tab-design.md`。
   - **换行风格现状**：`mNewlineType` 构造默认 `Windows`（CRLF），`Document::setNewlineType`/`getNewlineType` 与视图侧 `QSynEdit::getNewlineType`/`setNewlineType` 只改该保存行尾类型（类型变化时 `QSynEdit` 发 `newlineTypeChanged` 信号，`Editor` 直接继承这两个接口），不改行内文本；`saveToFile` 每行统一拼 `lineBreak()` 写出。行尾格式为 `\r\n` / `\n` / `\r`（`Unix` / `Windows` / `MacOld`），检测规则取**首个换行序列**，文件中无换行符时保持原值不变。加载各路径覆盖：`ENCODING_AUTO_DETECT` 的 UTF-8/ASCII 分支直接检查首行原始字节；UTF-16/32 BOM（`loadUTF16BOMFile`/`loadUTF32BOMFile`）与非自动编码分支（解码后的完整 `QString`）经 `updateNewlineTypeFromText`（持 `mMutex` 锁内调用）在解码后统一检测；`tryLoadFileByEncoding` 回退路径首行剥行尾前按原始字节行尾判定。
5. **线程同步**：`QRecursiveMutex mMutex` 横切保护上述全部职责。线程访问约定（多视图共享后同样成立）：
   - **文本内容/语法状态/token 缓存**：后台线程会读文档，现有两条路径：(a) CppParser 解析线程经 `EditorManager::getContentFromOpenedEditor`（`editormanager.cpp`，由 `CppFileParserThread` 触发）读全文；(b) 编译器线程构建命令行时取 `WORDXY` 宏（`compiler.cpp` → `macroVariables` → `wordAtCursor` → `tokenAt` → `getTokenAttr`，`qsynedit.cpp`），后者优先查 Document token 缓存（锁内二分定位 + 按槽位取属性），仅在缓存不可用时**克隆局部 syntaxer 扫描**回退，全程不触碰视图 `mSyntaxer`。文档读写都必须过 `mMutex`，且 syntaxer 指针本身的读取也要加锁（`setSyntaxer` 在 GUI 线程写）；token 缓存的首次切分在单把 `mMutex` 锁内用局部克隆扫描后直接发布（快照 `text` 与 `tokens` 同版本，见 4.5）；
   - **UndoList/RedoList 自身无锁**：约定只在 GUI 线程访问（编辑、undo/redo 均由用户操作/快捷键触发，事件循环天然串行化）。多视图共享不产生竞争——两个视图不可能"同时"编辑，所有操作在 GUI 线程排队执行；后台线程不得触碰 undo/redo 栈；
   - **信号连接**：Document/UndoList 的信号只允许直接连接到 GUI 线程对象；跨线程 queued 连接的槽不得再回写文档（不得在持锁状态下引入跨线程重入）。
6. **变更通知**：`changed`/`changing`/`contentChanged`/`linesReparsed`/`syntaxerChanged`/`undoRedoStateChanged` 信号（见 6.2）。

撤销/重做的栈归 Document 持有（多视图共享，见 2.5）；视图经 `QSynEdit::mUndoList`/`mRedoList`
别名访问同一份实例，见第 1 章。

### 2.2 职责间的耦合点

- **失效级联**：文本修改 → 字形分段与宽度缓存失效（`invalidateWidth`）→ 最长行重估；语法状态由 chokepoint 同步重解析更新（见 6.1 顺序约束 1）。目前三层失效在同一对象内就地完成，拆开后需设计跨对象的失效通知链。
- **API 面**（已解除）：像素 API（`lineWidth`/`maxLineWidth`/`stringWidth`/`glyphStartPosition`/`xposToGlyph*`/`fontMetrics`/`setFont`/`setTabSize` 等）已全部从 `Document` 移除，挂在 `QSynEdit` 上（视图字体）；`QSynEditPainter` 不再是 `Document` 的 friend。`Document` 保留的 `glyph*`/`charToGlyph*` 均为**字体无关**的索引类接口。
- **锁粒度**：拆分后文本锁、语法状态锁、度量缓存锁的关系需要重新设计，否则易死锁或丢保护。
- **批处理内锁复用接口（已实现）**：`Document` 的公开 getter 继续各自持 `mMutex` 锁不变；提供公开 `lock()`/`unlock()` 及 RAII `Document::LockGuard`（直接操作 `QRecursiveMutex mMutex`，支持同线程嵌套，析构自动解锁）和一组非加锁读取器（`lineFlagsNoLock`/`lineSyntaxStateNoLock`/`lineTextNoLock`/`lineSeqNoLock`/`lineTokensNoLock`/`syntaxStatePtrNoLock`，其中 `lineFlagsNoLock`/`syntaxStatePtrNoLock` 为头文件 inline 直读避免 `shared_ptr` 原子计数拷贝），约定只在调用方已持锁或 GUI 线程无并发写的同步区间内使用（详见 4.1 C++ auto-indent 锁归属）。`lock()`/`unlock()`/`LockGuard` 为公开接口；private `NoLock` 读取器与内部状态方法经 `friend` 开放给 `QSynEdit`/`CppIndenter`/`DocumentLineTokenCursor`。

### 2.3 拆分思路（讨论稿）

自然的拆分边界：

- **TextBuffer**：纯文本行 + 行序号 + 变更通知——不知道字体、不知道语法；
- **SyntaxStateStore**：每行 `PSyntaxState` 的存取，随高亮/解析管线走；需先理清 `shouldInsertAfterCurrentLine` 等编辑决策的取值路径；
- **LineMetricsCache**：字形像素位置、行宽、最长行，移到视图侧，监听文本变更失效。

注意：`mGlyphStartCharList`（字形分段）与字体无关，可留在文本侧或独立成纯函数模块；只有"位置/宽度"必须跟字体走。

务实的走法是分两步：先移出职责 3 中字体相关的部分（位置/宽度/GlyphCalculator/最长行）——**已完成**（GlyphCalculator 独立为 `glyphcalculator.h/.cpp`，归视图持有；Document/DocumentLine 的度量成员与像素 API 全部移除），字形分段留下；后续再议语法状态与文件 I/O 的归属。

> 历史背景：该拆分是公认的大改动，因此一直未动；本文档先固化职责清单与耦合点，作为动手前的事实基线。

### 2.4 注意事项：测试与字体度量的耦合

- 光标上下移动保持**显示 x 像素位置**，再按目标行的字形宽度换算回字符位置——编辑行为的结果依赖字体度量；
- 为此测试**自带两个机器生成的确定性字体**（`libs/qsynedit/test/fonts/`，由 `gen_test_font.py` 用 fonttools 生成，CMake 复制到测试工作目录）：
  - `qsynedit-test-mono.ttf`：等宽，ASCII 半角 512 单位、CJK/emoji 全角 1024 单位（恒 2×半角）、ZWJ 序列零宽；
  - `qsynedit-test-prop.ttf`：非等宽，宽度按码位确定性生成，用于覆盖 `forceMonospace=false` 的渲染路径；
  - `installTestFonts()`（`test_utils.cpp`）懒安装注入；`defaultMonoFont()`（`test_utils.cpp`）返回 `"QSynedit Test Mono"`，`testProportionalFont()`（`test_utils.cpp`）返回 `"QSynedit Test Prop"`；`TestQSyneditInfra::test_fonts` 验证字体真实安装，字体缺失时尽早失败；
- 即使自带字体，跨平台字体引擎取整仍可能有 ±1 像素差异，宽度断言应尽量运行时现算期望值，不写死像素；
- **运行方式**：Windows 桌面环境跑测试**不要**设 `QT_QPA_PLATFORM=offscreen`（offscreen 仅用于 Linux 无头 CI）；运行前需将 Qt bin 与 mingw64/bin 加入 `PATH`。

自带字体解除了对系统字体环境（字体缺失、回退字体度量随 QPA 平台变化）的依赖。
宽度度量已移到视图侧（见 2.1 职责 3），但编辑行为（如光标上下移动的像素位置
保持）仍经视图字体度量换算，因此行为测试仍与字体度量耦合，只是度量现已可复现。

### 2.5 多视图支持现状（已实现）

目标：多个 QSynEdit 视图共享一个 `Document`（分析见 `qsynedit-multiview-analysis.md`）。
已在分支 `qsynedit-multiview` 上实现：

- **`QSynEdit::setDocument(PDocument)`**：视图可挂接到（共享的）文档；挂接时复位
  视图态（caret/选区到文档头、滚动归零、折叠重建、modified 从共享 undo 状态同步），
  undo/redo 历史随文档继承。`document()` 返回非 const `PDocument` 以便共享。
  **生命周期铁律：Document 不以任何视图为 QObject parent**，由 shared_ptr 管理
  生命周期——否则删除第一个视图时 Qt 父子机制会把共享文档一并删除，其余视图
  悬垂（`test_shared_document_close_first_view` 回归测试）。
- **视图侧维护由 `Document::contentChanged` 驱动**（见第 6 章）：任何视图发起的编辑，
  所有挂接视图各自完成折叠平移/重扫、滚动条修正与重绘。语法状态共享（同一语法器
  类型下结果一致），折叠扫描只读共享状态，安全。
- **语法器归属（已实现，见第 4 章）**：Document 持有裸 syntaxer 实例，是共享
  SyntaxState 的唯一写入者；视图各自持有带配色的实例供绘制/编辑决策；
  `Document::syntaxerChanged` 驱动非发起视图同步语言。
- **undo/redo 栈归 Document 持有（共享）**：视图经 `mUndoList`/`mRedoList` 别名访问
  同一份栈；undo/redo 由触发视图发起，块级 caret/选区快照套用到触发视图（分析文档
  2.3 的语义）；`Document::undoRedoStateChanged` 让全部视图同步 modified；
  新编辑使 redo 栈失效的清理由 Document 自己完成。
- **modified 标志归 Document 持有（共享）**：`Document::modified()` 是唯一权威
  （"内容是否不同于已保存状态"），`setModified` 经任一视图设置都会通过
  `Document::modifiedChanged` 通知全部视图刷新 UI（标题 [*] 等）。视图侧
  `QSynEdit::setModified` 只做委托；`StatusChange::Modified` 的逐视图通知保留
  旧语义（每次编辑都发，不只是跳变）。**`setDocument` 挂接时不得用 undo 栈
  重算文档的 modified 标志**（文档可以在空 undo 历史下处于 modified 状态）。
  `loadContent`（原 `setContent`，面向 widget 的载入式整文档重置、不可撤销、不标 modified，
  在无其它标志位变化时可完全不发 `statusChanged`；自身从不触发解析，挂了 parser 的 owner
  需要 AST 时必须在 `loadContent` 后显式 `reparse()`）
  与 `loadFromFile` 同族；编辑式替换统一走 `QSynEdit::replaceContent`。
- **每视图独立**：caret、选区、滚动、gutter、折叠 collapsed 状态、readOnly、
  字体/字号（字体度量已完全视图化：GlyphCalculator 独立成
  `glyphcalculator.h/.cpp` 归视图持有，LineMetrics 缓存按行 seq 键控；
  Document 不再持有任何度量状态）、配色方案（两个视图可对同一文档
  用不同配色）。
- **非发起视图的 caret/选区平移（已实现）**：其它视图发起编辑时，本视图在
  `onDocumentContentChanged` 里按 changeSet 做 marker 式平移（Insert 行号+n、
  Delete 落入删除带的钳到删除点、Move 跟随被移行、SetLine 所在行 ch 钳到行长）；
  发起视图靠 `mEditingCount>0` 识别并跳过（`endEditing` 把计数递减推迟到
  `endUpdate` 之后，使发起标记在 contentChanged 槽内成立）。平移不滚动本视图
  （`ensureVisible=false`），只钳制实际受影响的坐标（列模式越界 caret 不受
  误钳）。undo/redo 同样生效（发起者恢复快照，其它视图平移）。
- **已知限制**：
  - 非发起视图在语言切换后得到默认配色实例，配色重应用是应用侧的职责
    （IDE 多视图接线时处理）；
  - caret 平移不处理"caret 落在本视图折叠隐藏行上"的既有边界情形
    （单视图时代同样存在）。
  - **拆分视图与项目布局（已定稿，2026-11）**：拆分视图的布局持久化不做
    （Roy：左右视图保存不重要）；布局仍按"左面板优先视图"保存，重启后
    只恢复单视图，属已知取舍。
  - **inProject 派生化（已定稿并实现，2026-11）**："文件是否属于当前项目"
    是文件属性，不再存 per-view 标志（`Editor::mInProject`/`setInProject`
    已删除）。`Editor::inProject()` 改为查询注入的回调——
    `EditorManager::newEditor` 创建时注入 `isProjectFile`（editor 在面板中
    且 `project->inProject(filename)`），未注入者（测试、非管理 editor）恒为
    false；peers 由同一 filename 派生，结构性一致。成员关系转移的副作用
    （切 parser + reparse）由 `Project::associateEditorToUnit` 调
    `EditorManager::updateParserForEditor()` 完成（仅 parser 实际切换时才 reparse；
    `Editor::refreshProjectMembership()` 已删除）。关闭途中/析构中的 unmark 调用全部
    删除（派生后无必要）。`EditorManager::newEditor` 的 `inProject` 参数随之
    删除。
- **IDE 侧拆分视图（RedPandaIDE）**：Window 主菜单与编辑器正文右键菜单的
  Split View 项调用 `EditorManager::splitEditor`——在另一面板新建 Editor 并
  `setDocument` 挂接共享文档（不重读磁盘）；`peerOf` 按 `document()` 在另一
  面板查找对等视图（不变式：两 peer 永不同面板，`swapEditor` 拒绝会破坏
  该不变式的移动）；**Editor 不存 peer 指针**，联动全由 EditorManager 经信号
  完成（filename/isNew 经 fileSaveAsed/fileRenamed，FileType 经新增的
  fileTypeChanged 信号 + `syncFileTypeFromPeer`，编码经 fileEncodingChanged/
  editorEncodingChanged + `syncEncoding`——只同步值，不重载/重存）。
  断点/书签的全局模型平移在对等组中只接一个视图的结构信号
  （`mStructuralWired` 记录接线对象，关闭时移交给留存视图），两视图都刷新
  显示并平移 caret 历史；issue 不共享，外部写入方（onCompileIssue/
  clearIssues）投递到两视图；文件 watcher 仅在该文件无打开视图时移除；
  第二视图禁用自动备份；有 peer 时菜单项禁用。
- 单元测试：`test_shared_document_basics`（含跨视图 undo/redo 两轮往返）/
  `test_shared_document_fold_shift`/`test_shared_document_syntaxer`/
  `test_shared_document_caret_shift`。
- **手工验证程序**：`libs/qsynedit/demos/multiview/`（目标
  `qsynedit-multiview-demo`，CMake 开关 `QSYNEDIT_BUILD_MULTIVIEW_DEMO`，
  默认 OFF）——一窗两视图共享同一 Document，两视图用不同字号；
  带文件菜单（New/Open/Save/Save As/Close，作用于共享文档），
  也可传入文件路径参数；两视图均开启代码折叠（gutter 行号 + 折叠钮，
  折叠状态逐视图）；Ctrl+滚轮只缩放鼠标所在视图的字号（demo 侧
  事件过滤器实现）。用于实际检验双视图编辑、共享 undo/redo、
  逐视图字体度量、折叠与滚动。

## 3. 坐标体系

### 3.1 坐标种类与基数约定

| 坐标 | 载体 | 基数 | 说明 |
|---|---|---|---|
| 缓冲区字符位置 | `CharPos{ch, line}`（`types.h`） | 均 **0 基** | 核心约定；`fileBegin()=CharPos{0,0}` |
| 文档行 | `Document` 全部行接口 | **0 基** | `QSynEdit::validLine`: `line>=0 && line<count()`（`qsynedit.cpp`） |
| 显示位置 | `VisualPos{x, y}`（`types.h`） | 均 **0 基** | 文档大画布的像素坐标：x 画布绝对像素（wrap 下逐段归零=段内相对，no-wrap 即行绝对），y 画布纵向像素（含窗口外）；`displayLineCount()` 返回**行数**而非末行索引 |
| 滚动偏移 | `leftPos()`/`topPos()` | 像素 | `topPos`/`setTopPos` 为私有像素级入口（滚动条/平滑滚动/undo 用）；对外语义定位用锚点 API（`topLine()`/`topSegment()`/`setTopLineSegment()`） |
| Gutter 行号显示 | `Gutter::formatLineNumber` | 入参 1 基 | 调用方 `painter.cpp` 传 `line+1`，函数内再加 `lineNumberStart-1`（`gutter.cpp`）——换算分散在两侧，自洽但易误解 |
| 解析器行号 | token 的 `line` 等 | **0 基** | `Syntaxer::setLine` 直接接收 0 基缓冲区行号（`syntaxer/cpp.cpp`；调用点如 `qsynedit.cpp`），与 `CharPos.line` 一致，跨模块传递无需换算 |
| 导出回调 | `Exporter::FormatTokenHandler(line, ch)` | 均 **0 基** | line 为缓冲区行号，ch 为 token 首字符索引（`exporter/exporter.h`） |

转换路径：`bufferToDisplayPos`/`displayToBufferPos`（折叠/折行映射 + char↔像素换算）、`lineToRow`/`rowToLine`/`lineSegmentToRow`/`rowToLineSegment`（0 基，统一经 RowIndex 树 O(log N)，无 wrap 无折叠时 `line==row`）、`yposToRow`（像素→0 基显示行）。

### 3.2 命名约定

- `CharPos` 变量/参数命名为 `pos`/`xxxPos`（`startPos`/`endPos`/`blockBegin`/`blockEnd` 等）；`VisualPos` 变量用 `coord`/`pos`；
- caret 访问器与 `CharPos{ch,line}` 对齐：`caretCh()`/`caretLine()`/`caretPos()`、`setCaretCh()`/`setCaretLine()`/`setCaretPos()`/`setCaretPosCentered()`，成员 `mCaretCh`/`mCaretLine`；`displayX()`/`displayY()`/`displayXY()` 返回 `VisualPos`（成员为 `x`/`y`），用 X/Y 命名；
- `mLastCaretX` 存的是 `displayX()`（glyph 显示列），不是缓冲区 ch；
- `getWordAtPosition`（RedPandaIDE 侧）的 `p.ch` 是 caret 缝隙索引，语义契约见其声明处注释（`editor.h`）；
- 禁用匈牙利前缀（`v`/`pt`/`i` 等）和 PascalCase 局部变量。

### 3.3 已知不一致（确认的问题）

- `document.h` 注释称 `glyphStartPostion` 返回 "column (starting from 1)"，实现实为 **0 基**（`calcGlyphPositionList` 从 0 累积，`document.cpp`）——注释错误；`document.h` 的 `@param column (starting from 1)` 是同一类错误；
- `charToGlyphIndex` 的文档注释（`document.h`）仍写参数名 `charIdx`，声明实参已统一为 `charPos`（`document.h`）——注释滞后；
- `RedPandaIDE/src/editor/editor.cpp` 的注释 `//BufferCoord::Char starts with 1` 是旧 SynEdit（1 基）时代残留，当前 ch 为 0 基，代码本身正确但注释误导。

### 3.4 CharPos 的多义使用（有意复用，非误用）

`UndoItem` 只有 `CharPos` 字段承载位置信息，其含义随 `ChangeReason` 而变：

- 编辑类项（A/B 类）：缓冲区变更区间 `[changeStartPos, changeEndPos)`；
- `Caret` 项：光标位置；
- `Selection` 项：选区起止；
- `LeftTop` 项：**滚动像素偏移**（`ch`←`leftPos()`、`line`←`topPos()`，均为像素，`qsynedit.cpp`）。

undo/redo 两侧约定一致、信息完整往返，故属风格问题而非误用；但 C 类项的正确性另需块级快照兜底（见 1.5）。改进方向是拆分类型（如独立 `ScrollPos`）或加注释，而非改行为。

### 3.5 逻辑列、视觉制表位与文档缩进风格

除缓冲区字符索引和像素 X 外，Tab 相关编辑还需要**逻辑列**：它是与字体无关的显示单元位置，不是 UTF-16 单元数，也不是 glyph 序号或像素位置。空格和普通半角字符占 1 列，CJK 全角字符及常见 emoji 占 2 列，组合附加符号不额外占列；East Asian Ambiguous 字符固定按 1 列，避免编辑结果随系统区域设置变化。字素簇划分与逻辑列宽度是两个独立步骤，不能按 `QString::length()` 推算列数。

布局扫描 glyph 时可以同步累计逻辑列和像素 X：两者共用同一 glyph 分段，逻辑列按显示单元宽度前进，像素 X 按当前视图字体前进。需要缓存时，可按同一 glyph 索引平行保存两列数据；**不得由像素位置反推逻辑列**。像素数据只服务当前视图的绘制、caret 和鼠标命中，逻辑列只服务编辑决策。

Tab 本身同时具有两种展开方式：

- 逻辑上，Tab 前进到下一个逻辑制表位；
- 显示上，painter 从当前像素 X 前进到下一个视觉制表位，像素制表间距为 `tabSize * spaceWidth()`，且必须保持正向宽度。

等宽字体下两种结果一致；非等宽字体下允许不同。Tab 是可伸缩视觉空白，空格是固定字形，替换后不要求像素位置相同。多视图可用不同字体显示同一 Tab，但任何视图中的编辑都必须产生相同文本。

文档 `indentType()` 为 `Spaces`（宽度 `x = indentWidth()`）时，Tab 键（非块缩进）按逻辑列补到下一个 `x` 边界：

```cpp
count = x - logicalColumn % x;
```

光标已经位于制表边界时插入完整 `x` 个空格，而不是 0 个；插入的每个空格占 1 逻辑列。`indentType()` 为 `Tab` 时 Tab 键插入一个 `\t`（有块缩进条件时优先块缩进）。行首 indent/unindent 是独立的按缩进层级操作，不根据 caret 当前列换算。**仅在 `Spaces` 类型时**，Backspace/Delete 才在逻辑列 `x` 边界分别删除至前/后一边界（每次最多 `x` 个连续空格，不足一级时删光）；非边界或 `Tab` 类型时仍按单个 glyph 删除。`calcLogicalColumn` 中已有 Tab 的逻辑宽度仍按 `tabSize()`（`T`）展开。上述编辑规则均不得读取 `charToGlyphLeft()`、`tabWidth()` 或字体像素度量。

`QSynEdit::indentStepWidth()` 提供统一的缩进层级步长：`Spaces` 返回 `x`，`Tab` 返回 `tabSize()`（Tab 类型一级就是一个显示宽 `T` 的 `\t`）。Tab 字符的像素显示宽度完全由 `tabSize()` 决定，不随 `indentType`/`indentWidth` 改变，因此缩进风格切换不需要使任何 glyph 布局缓存失效，视图只需 `viewport()->update()` 重绘引导线。

### 3.6 改进方向

- 修正 3.3 中的错误/过时注释；
- 中期：引入强类型坐标（`CharIndex`/`BufferLine`/`DisplayRow`/像素类型）；gutter 行号换算收敛到单侧。

## 4. 语法高亮

### 4.0 自动换行（Word Wrap）与后台布局计算

`EditorOption::WordWrap` 开启后，超出视口文本区宽度的行折成多个显示段，
显示 row 从"行"升级为"(行, 段)"。折行宽度 = 视口宽 - gutter 宽 - 2；
折行点用逐 token 样式字体精算（与 painter 同一测量路径，不用基础字体近似），
glyph 不拆，空格/tab/标点处优先折行，CJK 任意位置。短行粗筛（行宽不超宽则
段数恒 1，不做逐 token 扫描）。水平滚动禁用，Home/End 作用于段首尾。
折行是**视图属性**，多视图各自独立。

**布局与缓存**：`WrapLayout`（段起始 char 列表 + 段起始绝对像素 x +
逐 glyph 绝对像素位置 `glyphStartXList` + 行总宽 `totalWidth`）按行 seq
缓存于 `QSynEdit::mWrapLayouts`，失效规则与 `mLineMetrics` 相同：
`invalidateAllLineMetrics()` 全量失效（字体/宽度/gutter/setDocument/选项变化），
`onDocumentContentChanged` 的 SetLine 分支单行失效。`displayLineCount()` =
可见行总段数（折叠隐藏整行全部段）。
布局与 caret 的 x 全部用**绝对行坐标**（`segmentStartXs` 与
`glyphStartXList` 同一坐标系），caret 的 displayX 再减段起始 x 得到段内 x，
不依赖 painter 是否已运行。命名约定：StartChar=字符索引、StartX=像素、
GlyphIndex=glyph 序号。
**WrapLayout 同时取代了旧 LineMetrics**：行宽与逐 glyph 位置统一存一份，
没有基础字体粗估路径（isTemp 已删除）——所有布局都按样式字体精算，
可见行/编辑行同步算、其余行后台补算，不存在"估算值可不可用"的窗口。
无换行模式只复用其位置/宽度（段数恒为 1）。
**滚动定位的对外 API 是锚点制**：`topLine()`/`topSegment()`/
`setTopLineSegment(line, seg)`（越界钳制、折叠行吸附 fold 起始行）；
`setTopPos`/`topPos` 是私有像素级入口（滚动条、平滑滚动、undo 用）。
跨会话持久化滚动位置必须存锚点，不存像素。

**后台补全与同步**（大文件不阻塞 GUI）：
- 可见行的布局由 GUI 同步按需计算；`WrapLayoutJob`（`wraplayoutjob.h/.cpp`，
  `QObject + QRunnable`）在 `QThreadPool` 中补算全文档，经 `layoutsReady`
  信号分批（256 行/批）投递给 `QSynEdit::onWrapLayoutBatch`。
- **缓存只能 GUI 线程写**，worker 只读副本：Document 锁内取文本/glyph 分段、
  `createInstance()` 克隆 syntaxer、值对象的 GlyphCalculator/font。
- **代际失效**：`mWrapGeneration` 在 `invalidateAllLineMetrics()` 时 +1；
  `WrapLayoutBatch.generation` 不一致整批丢弃，worker 循环内检查
  `latestGeneration` 提前中止。
- **单行过期**：`mWrapContentVersion` 与 `mWrapDirtySeqs` 记录 SetLine 的行，
  批次中"任务启动后被编辑的行"被跳过（其它行照收），由后续任务或 GUI 补算。
- **投递纪律（post-and-forget）**：每批新容器，`emit` 后立即 `clear()`，
  worker 投递后绝不再访问该容器（Qt 容器非线程安全，纪律比"传值"重要）。
- **视图退出用 cancel-and-join**：`WrapJobSharedState`（qsynedit.h）持有
  `viewDead/jobsInFlight/jobsDone`。`~QSynEdit` 置 `viewDead` 后等待全部
  worker 退出；计数递减和唤醒只在 worker 的 `run()` 末尾做（唤醒源不依赖
  被等待方，否则死锁）。
- **调度**：`QSynEdit::scheduleWrapLayoutJob` 只拒绝同代际重复调度；
  旧任务靠代际检查自行中止（不做过期任务的显式取消，收益小、生命周期风险大）。
- **滚动范围渐进精确**：`displayLineCount()` 在后台未完成时用"已算行精确 +
  未算行按 1 段"的下界估计，回填后逐步修正。
- **绘制的水平裁剪是两段正交集的交集**（painter）：`QSynEditPainter::mLeft/mRight`
  是**可见区域**（构造时由 paintEvent 的裁剪矩形 + `mLeftPos` 水平滚动算出，
  全程不变，**控件/段内相对坐标**）；`RowPaintContext.segmentStartX/segmentEndX`
  是**当前 wrap 段界**（每行重设，无 wrap 时恒 `[0, INT_MAX]`，**行绝对
  坐标**）。两个坐标系不同：求交前可见区域要先平移 `+segmentStartX`。
  token/选区裁剪一律用这个交集（`tokenClipLeft/tokenClipRight`）：
  wrap 下段界更紧、无 wrap 下可见区域（含水平滚动）生效。两个历史 bug
  都是混了这两个概念/坐标系：段界覆写进 `mLeft/mRight` 导致无 wrap 水平
  滚动后内容不可见；求交漏掉平移导致 wrap 第 2 段起内容不绘制。
- 生命周期：`QPointer` 在对象销毁时自动置空，worker 可据此知道视图已销毁
  （queued 事件也会被 Qt 在对象销毁时丢弃）。

**painter 状态组织（已实现）**：`QSynEditPainter` 是每次 paintEvent 构造的
临时对象；成员只保留构造时设定、行循环中只读的配置（`mLeft/mRight/mClip/
mSelStart/mSelEnd` 等）。逐行暂态（段界、clip 交集、行选区、颜色、
`rcRow/rcToken`、token 累积器等）集中在 `RowPaintContext`，作为局部变量
在 paintLines 的行循环中创建、按引用传给下游方法；只取一两个字段的小方法
（`lineXToWidgetX`/`lineBackgroundColor`）直接传字段值。
painter 经 `const Document *mDocument` 只读访问文档（编译期强制），
不再持有 document 的写路径。

## 4.1 Syntaxer 归属（多视图设计）

### 4.1 Syntaxer 归属（多视图设计）

**核心拆分：语言是文档的属性，配色是视图的属性。**

- **Document 持有一个裸 syntaxer 实例**（`Document::mSyntaxer`，默认构造、不应用配色），
  职责只有一个：编辑级联中重算每行 `PSyntaxState`——多视图共享文档时它是这些共享状态的
  **唯一写入者**。**重解析已下沉为编辑原语的内建步骤**：`putLine`/`insertLine(s)`/
  `deleteLine(s)`/`moveLine` 都带**无默认值的 `parseToEnd` 参数**（它声明的是本次编辑的
  语法状态失效范围，属于正确性假设，必须显式；默认 true 会掩盖级联语义并埋下 O(n²)
  陷阱，默认 false 则是不安全默认），在 `endUpdate` 前、持锁状态下调用私有的
  `reparseLines(startLine, endLine, parseToEnd)`（`parseToEnd` 内部与
  `needsLineState()` 相与；解析至状态收敛）。视图的 chokepoint（`properSetLine` 等）
  只是透传。`reparseAll()` 保持公共（无条件全量，供 `setSyntaxer` 与
  `QSynEdit::reparseDocument` 使用）。完成后发射 `linesReparsed(startLine, endLine)`
  驱动视图重绘（见 6.1/6.2）。
  - **`putLine` 内容不变也重解析**：重解析的职责不只是解析新文本，还是"从本行起修复
    可能过期的语法状态"——`doDeleteText` 的协议就是删行（`parseToEnd=false`）后紧跟
    `setLine(..., true)` 收敛被平移行的状态，而那些行的文本可能没变。
  - **deferred 空行插入是显式例外**：`insertLinesDeferred()` 只创建空行并记录 Insert，
    不解析临时空文本。它仅用于随后会对每个插入行逐次调用 `putLine()` 的批处理（普通多行
    粘贴）；正式内容和自动缩进仍逐行建立 state。普通 `insertLines()` 的解析语义不变。
  - `Document` 的 syntaxer **实例不对外暴露**：外部只有两个加锁接口——
    `createSyntaxerInstance()`（返回默认配置的克隆，线程局部扫描状态；编译线程
    WORDXY 路径 `getTokenAttr` 经此克隆）和 `syntaxerLanguage()`（返回语言值）。
    外界拿不到实例本身，无从触碰它的扫描状态。
  - **文档始终自洽**：构造函数末尾 `reparseAll()`（空文档出生即有状态）；
    `setText`/`setContents`/`loadFromFile` 在批次结束前内建 `reparseAll()`
    （它们走内部 `addItem`/`insertItem`，不经编辑原语）；`clear()` 保证最后一行
    被重解析。因此 `QSynEdit::reparseDocument` 已删除——它的文档侧部分就是
    `reparseAll`，视图侧部分（折叠重扫/重绘）由 `contentChanged`/`linesReparsed`
    信号驱动，`setDocument` 挂接时只需 `rescanCodeBlocks()`。
  - 前一行状态未知（null）时从头解析：`equals` 对 null 安全；各 syntaxer 的
    `setState` 会解引用/向下转型（如 `CppSyntaxer::setState` 的
    `dynamic_pointer_cast`），绝不能收 null。
- **每个 QSynEdit 持有自己的 syntaxer 实例**（`mSyntaxer`，IDE 已应用配色方案），供绘制回退扫描
  （IME preedit 或缓存不可用行才用 `mSyntaxer` 逐 token 扫描；正常缓存命中行按 `attributeForSlot`
  取视图自己的属性对象配色，彩虹括号用视图 `mRainbowAttr0..3`）、编辑决策（自动缩进的
  `startParseLine` 扫描）、元信息（注释符号、`isIdentChar`、`foldString` 等无状态读）使用。
  两个视图可对同一文档用不同配色——配色**不做**文档级同步。
- **C++ auto-indent（`CppIndenter::calcIndentSpaces`）与 syntaxer 实例约定**：所有语法器均**不再维护 `Statement`/`indents`/`lastUnindent`/`ancestorsForIf` 缩进栈**（`indents`/`lastUnindent`/`IndentInfo`/`IndentType` 已从 `SyntaxState` 与 `syntaxer.h` 彻底删除，C++/GLSL/Lua 均不再做缩进栈 push/pop；`lineSeq` 也不再写入 `CppSyntaxer`）。缩进上下文来自三类现成数据：行尾 `SyntaxState` 的标量字段（`state`/`braceLevel`/`parenthesisLevel` 等）与 `lineFlags` 位标志、已缓存 `mTokens` 的 `LineToken.kind`（已解析行直接读常驻 `mTokens`，未覆盖行由只读游标 scratch 补齐，消费方单循环）、以及编辑器行文本的 `leftSpaces`。
  - **`lineFlags` 位标志（`SyntaxState::lineFlags`，`uint32_t`，`syntaxer.h` `LineStateFlagBits`）**：`LineFlagPureNonCode`（bit0，整行都在注释或字符串/raw string 正文内）、`LineFlagHasOpenBrace`/`LineFlagHasCloseBrace`（bit1/bit2，本行开的 `{` 行尾仍未闭合 / 本行 `}` 关更早行的 `{`）、`LineFlagHasOpenParen`/`LineFlagHasCloseParen`（bit3/bit4，`(` / `)` 同规则）、`LineFlagHasOpenBracket`/`LineFlagHasCloseBracket`（bit5/bit6，`[` / `]` 同规则）、`LineFlagEndsOpenHeader`（bit7，本行行尾是等待下一行函数体的无花括号控制头 `if/for/while/else/do/try/catch` 条件）、`LineFlagHasIfKw`/`LineFlagHasElseKw`（bit8/bit9，本行含代码 `if`/`else` 关键字；注释、字符串、宏体里的同名文本不置位）。位在 `CppSyntaxer` 各 `proc*` 扫描函数里增量维护（原始计数在 `setLine` 清零），`getState()` 写入不可变 state；**`lineFlags` 不进 `equalsFields`**（其输入均已由被比较的字段覆盖，不影响状态收敛比较），`PureNonCode` 与各括号位供查找时 O(1) 位跳过非目标行。
  - **`LineToken.kind` 指令屏蔽**：`CppSyntaxer::currentLineTokenKindByte()` 在 directive/宏区间状态（`rsDirective`/`rsMultiLineDirective`/`rsDirectiveComment`/`rsDefineIdentifier`/`rsDefineRemaining`）返回 `0`（`LineTokenKind::None`），保证宏体里的 `if`/`{`/`;` 不以代码 `kind` 码污染缩进相关扫描。
  - **分支规则与只读缓存消费**：早退规则（`\` 续行 `mergeWithNextLine`、未闭合字符串、raw string 结束态）与 master 相同；括号续行判 `parenthesisLevel > 0` 且较上一行增加时调 `findLastParenthesis`（通过只读 `DocumentLineTokenCursor` 统一取 `LParen`/`RParen` `kind`，非 lazy 下命中常驻 `mTokens`，无原文回退分支）。`#` 预处理器行仍用局部 `thread_local` `CppSyntaxer` 只扫首 token 判 `preprocessorAttribute`；docstring 未闭合分支照旧按注释起始行缩进对齐；`}`/label 分支对齐内层未闭合 `{` 行 `leftSpaces`（不加 step）；`{` 分支在 `LineFlagEndsOpenHeader` 置位时对齐控制头行、否则取块体基准；`else` 分支用 `findMatchingIfLineForElse` 找匹配 `if` 行（先按 `lineFlags` 掩码跳过无关行，再统一用 `DocumentLineTokenCursor` 取 token `kind` 倒序配对，无 `blockEvents`/`wordMatches` 文本回退分支）；普通行在 `LineFlagEndsOpenHeader` 置位时取 `leftSpaces(startLine) + step`，否则取块体基准（所在 `{` 行 `leftSpaces` + step）。内层未闭合 `{` 行由 `static` 辅助函数查找：前一行自带 `HasOpenBrace`（无 `HasCloseBrace`）时直接取该行，或复用 `cache->openBraceLine`，否则回扫但用 `lineFlags` 括号位跳过普通行、纯 open 行用相邻 `braceLevel` 差直接结算 `depth`（不读 `blockEvents`），仅双括号位同置行读 `blockEvents` 配对。
  - **`IndentCalcCache`（POD，`formatter.h`）**：除原有 `startLine`/`validLine` 外，增加 `ctxLine`/`ctxLineSeq`/`openBraceLine`——记录上一次调用在 `line - 1` 行尾算出的内层未闭合 `{` 行号。多行普通插入 `doInsertTextByNormalMode` 的 `IndentCalcCache` 仍贯穿整个插入循环，连续行顺序调用且前一行没有 `HasCloseBrace` 时直接复用 `cache->openBraceLine`（O(1) 不回扫）；跳行、乱序探测或前驱 `lineSeq` 不匹配时回退位过滤查找，保证带不带 `cache` 结果一致（`test_indent_calc_cache_multiline` 锁定）。
  - **锁归属（private friend `lock`/`unlock` + `NoLock` getter）**：`calcIndentSpaces` 本身及其辅助函数**内部零加锁**，只调 `Document` 的 `NoLock` 读取器。外层锁由调用它的 `QSynEdit` 编辑函数获取：`doBreakLine`（整段 `beginEditing` 区间）、`doInputStr`（auto-indent 子块）和 `doInsertTextByNormalMode`（多行插入分支整个循环）各自用 `mDocument->lock()` + `finally` 解锁**只拿一次锁**包住整段/整批计算；RAII 解锁 guard 声明在 `endEditing` guard 之后（`doBreakLine`）或位于局部子块内，保证先释放 `mMutex` 再执行 `endEditing`/`endUpdate` 发信号。调用 `PIndenter::calcIndentSpaces` 的单线程测试/探针无并发写者，直接无锁读取。
- **触发策略（`InputFormatOptions`）与自动排版钩子**：`QSynEdit` 持有 `InputFormatOptions mInputFormatOptions`（`onEnter`/`onPaste` 触发时机布尔与 `action`：`AutoIndent`/`AutoFormat`/`KeepUnchanged`），由 IDE 侧 `Editor::applySettings` 从 `EditorSettings` 推送。主开关仍是 `EditorOption::AutoIndent`：`doBreakLine` 在 `onEnter=false` 或 `KeepUnchanged` 时仅本次临时清 `AutoIndent` 标志；`AutoFormat` 在回车末尾（非未闭合注释/字符串）和粘贴末尾（非列模式）于外层 `beginEditing` 块内调用虚函数 `autoFormatLineRange(firstLine, lastLine, singleLineOnly)`（基类默认空实现，`Editor` 用内置 `CodeFormat` FSM 实现局部行范围排版与光标偏移映射）。QSynEdit 另提供公开 `replaceLineSpan(firstLine, lastLine, newText)`：在调用方 undo 块内临时关 `AutoIndent` 用 `setSelText` 局部替换行内容，避免全文 `replaceContent`/`reparseAll`。
  - **`reparseLines` 的 state diff 级联快路径（`Syntaxer::shiftStateByPrevLevelDelta` 虚钩子）**：`Syntaxer` 基类默认返回 `nullptr`（其它语法器行为不变）；`CppSyntaxer` 覆写。C++ `CppSyntaxState` 额外保存本行原始净层级差 `deltaBraceLevel`/`deltaBlockLevel`/`deltaBracketLevel`/`deltaParenthesisLevel`（每开一个记 +1、每关一个记 -1 的原始计数，由 `getState()` 写入；不存行进 `equalsFields`/`sameCppStateFields` 的收敛比较字段）与 `startRangePacked`（行首归一化 `RangeState` 与 `inAttribute` 位）。`reparseLines` 对 `line >= endLine`（本行文本未变的级联行）调钩子传 `(oldState, prevNewState)`（前一行最新结束 state），**不用跨 pass 的旧前一行状态做差**——跨多 `putLine`/`moveLine` pass 的 batch 下仍精确。钩子在以下任一条件不满足时返回 `nullptr` 回退正常扫描：词法入口 `RangeState`（按 `setLine` 非合并分支规则归一化）与 `oldC` 行首状态一致、`inAttribute` 一致、`prevNewC->mergeWithNextLine` 为假、raw string 正文分隔符未变、且本行无跨行闭合括号位（`HasCloseBrace/HasCloseParen/HasCloseBracket` 均 0，避免运行层级中途跌破 0 被钳后纯线性加减失真）。满足条件时直接以 `prevNewC` 的各层级加 `oldC` 对应原始净差并钳到 `>= 0`（`blockLevel` 同样按非负处理）生成新 `CppSyntaxState`，不扫本行文本；`SyntaxState` 层级本身在词法器里保持钳 0（含 `blockLevel` 在 `procBraceClose` 与 `#endif` 分支独立钳 0）。
  - **级联收敛与非 lazy `mTokens` 配合**：`reparseLines` 收敛判断（扫描路径 `currentStateEquals(oldState)`、diff 路径钩子返回 `oldState` 或 `equals(oldState)`）命中即 `break`，**收敛行保留原有 `mTokens`（行内 `QVector` 原缓冲与数据不动）**；diff 快路径写入新 state 的行（本行文本与入口词法状态均未变，`LineToken` 不含彩虹索引，见 4.5）也**原样保留 `mTokens` 不动、零拷贝**；真正扫描的行把 `scanLineCollectTokensNoLock` 收集结果通过 **`mTokens.swap(collected)`** 发布进 `lineObj->mTokens` 并标 `mTokenCacheMark = Valid`（局部 `collected` scratch 接回旧缓冲，跨行双缓冲复用容量），`Uncacheable` 行不缓存。`parseToEnd=false` 截停未收敛时对首个未处理行 `line` 调 `resetLineTokenCache` 清其缓存供后续兜底。`reparseLines` 内直接调 `lineObj->setSyntaxState(newState)` 写状态，不经过会在 state 变化时连带 `resetLineTokenCache(line+1)` 的 `doSetSyntaxState`（公开 `setSyntaxState`/`doSetSyntaxState` 的外部连带失效行为不变）。连续 diff 行通过局部 `needSetState` 标记只在下一行真正需要扫描文本前用 `mSyntaxer->setState(prevNewState)` 同步一次词法器内部状态。`mTokens` 非 lazy 常驻（见 4.5）。
  - 只读谓词（`mergeWithNextLine`/`isStringNotFinished`/`isDocstringNotFinished` 等）直接对 `editor->syntaxer()` 的 const 引用调用；`findLastParenthesis` 经 `DocumentLineTokenCursor` 用 `LParen`/`RParen` `kind` 定位，不自行克隆词法器。C++ 语法器的 `mLineSeq` 死成员已删除（`setLine` 的 `lineSeq` 形参因基类签名保留但不使用）。
- **行尾 `SyntaxState` 表示、不可变共享与收敛比较约定**：状态分两类——可变工作态 `SyntaxStateData`/`CppSyntaxStateData`（非 `const` 字段，供语法器 `mRange` 在扫描中原地读写，`setState` 通过工作态的赋值/构造从快照恢复）与不可变快照 `SyntaxState`/`CppSyntaxState`/`GASSyntaxState`（所有字段声明为 `const`，只由工作态构造；外部 `state->field` 读取接口不变，编译期禁止任何字段改写，`PSyntaxState` 指针类型不变）。`SyntaxState` 只包含行尾词法状态、各级层级与块折叠字段，不含任何缩进栈字段；字段声明按指针对齐聚类、`bool` 紧邻排列。`CppSyntaxer::getState()` 与 `shiftStateByPrevLevelDelta()` 的快照统一经 `internSnapshot` 按**全快照字段**哈希 + 桶内逐字段比较去重（`weak_ptr` 桶，每 4096 次未命中清理过期项），相同快照值的行共享同一个不可变实例；`internSnapshot` 的相等比较 `sameSnapshotFields` **不复用** `equals`（必须额外覆盖 `hasTrailingSpaces`、`lineFlags`、`delta*`、`startRangePacked`、`tokenId` 等差分/级联平移直接读取的字段）。收敛比较 `SyntaxState::equalsFields` 按“廉价标量在前、向量在后”比较且不包含 `hasTrailingSpaces`（与既有收敛语义一致），也不包含派生的 `lineFlags` 与 `CppSyntaxState` 的 `delta*`/`startRangePacked` 辅助字段，供 `equals` 与 `currentStateEquals` 共用。`reparseLines` 扫描路径收敛判断用零堆分配的 `Syntaxer::currentStateEquals`，确认未收敛需要写入 `mSyntaxState` 时才调 `getState()`。
- **C 类一次性扫描**（`getTokenAttr`/`getWordAtPosition` 等）用
  `createInstance()` 的默认新实例，用完即弃——这些路径只要 token 文本和位置，不需要颜色；
  `createInstance` 因此保持"默认构造"语义，不做真克隆（真克隆会引入 attribute 跨实例
  共享/拷贝的复杂性与开销，绘制热路径上不可接受）。
- **语言切换**：`QSynEdit::setSyntaxer` 装视图实例的同时，把 `createInstance()` 出的
  裸实例交给 `Document::setSyntaxer`；文档全量重解析（`reparseAll`）后发
  `syntaxerChanged`；非发起视图在槽 `onDocumentSyntaxerChanged` 中换自己的实例
  （默认配色，配色重应用是应用侧职责）、重扫折叠、重绘。
- `setDocument` 挂接共享文档时视图采用文档的语言（同上，默认配色实例）。
- 已验证的语义前提：`SyntaxState`（括号/块层级）的计算不依赖配色与 `customTypeKeywords`
  （后者只影响 token 分类），故裸实例算出的状态与带配色实例一致。

### 4.2 可重入性约束

Syntaxer 实例持可变扫描状态（当前行、token 位置），不可重入。因此：

- 绘制回退扫描（含 IME preedit 行扫描与 `prepareHighlightTokens` 回调路径）只用视图私有实例；
- 级联重算只用文档实例；两者扫描状态互不干扰；
- token 缓存首次构建在 `getLineTokenSnapshot` 的持锁区间内使用局部克隆（`createInstance()`），`getTokenAttr` 回退扫描与游标冷行扫描也在各自作用域使用局部/游标持有的克隆，
  克隆体与文档实例共享同一套槽位顺序（`mAttributeSlots`），各自持独立 `TokenAttribute` 对象；
  `Syntaxer::copySettingsTo` 为 public virtual（`CppSyntaxer` 覆写并额外同步自定义关键字集合——未变化时不重建索引——与 `handleLastBackSlash`），`createInstance` 复用同一设置同步入口；
- 后台线程只允许用临时克隆或不可变 `LineTokenSnapshot`；
- `CppIndenter::calcIndentSpaces` 内部不得修改视图 `mSyntaxer`（`doEnter` 在第一次调用
  `calcIndentSpaces` 后仍读取 `mSyntaxer->getState()` 计算 `notInComment` 决定插行与注释行为），
  临时切首 token 只能用 `thread_local` 专用实例。

### 4.3 GAS syntax directive 状态

`.intel_syntax` / `.att_syntax` 在扫描时更新 GAS syntaxer 的 syntax mode 和寄存器 prefix 设置；`prefix` / `noprefix` 选项在同一行继续调整 prefix。ASM 基类通过寄存器分类钩子让 GAS 根据当前设置选择带前缀或不带前缀的寄存器集合，指令和 directive 不受该设置影响。

`GASSyntaxState` 保存每行结束时的 syntax mode 和 prefix，并通过 `equals()` 比较二者。完整重解析从默认 ATT 开始；从中间行重解析时由前一行状态恢复环境。directive 前保持默认模式，directive 后才切换。

directive 的新增、修改、覆盖和删除都会改变相应行及其后续行状态，直接复用 Document 已有的级联重解析即可收敛，不需要模式变化通知、directive 行 ID 查询或 Document 的 ASM 专有判断。`moveLine()` 无需特殊处理。`createInstance()` 只复制配置，不复制这些临时扫描状态。

设计上不以单文件多处 syntax directive 为需求，不为此增加额外机制。

### 4.4 Unicode 词法属性与 C/C++ 标识符

`UnicodeLexicalProperties` 统一保存词法字符属性。BMP 使用 64 KiB 字节位图，每个码点一个字节；非 BMP 使用有序区间表。当前位定义为 C/C++ 标识符首字符、C/C++ 标识符后续字符和搜索全词字符。底层 `has()` 只在属性模块及语义包装内部使用，业务代码不得直接依赖位值或表结构。

- `isCppIdStartChar()`：接受 `_`、`$` 和 Unicode `XID_Start`。
- `isCppIdPartChar()`：接受 `$` 和 Unicode `XID_Continue`。
- `isSearchWordCodePoint()`：保留搜索全词匹配的 Letter、Mark、Number 和 Connector Punctuation 语义，不等同于 C++ 标识符。
- `cppIdStartCodePointLen()` / `cppIdPartCodePointLen()` 各提供 `const QChar *` 与 `QString + startCh` 两个版本，供需要按完整码点推进的扫描器使用。返回 1 表示 BMP 匹配，2 表示代理项对匹配，0 表示不匹配；返回值是 UTF-16 代码单元数。QString 直接复用其 NUL 结尾缓冲区，不另做长度检查，`startCh == size()` 自然返回 0。
- `isValidCppIdentifier()` 完整校验已有字符串，供 Rename 新名称等必须拒绝非法整名的场景使用；关键字判断仍由调用方负责。普通 token 边界不得用完整校验代替快速判断。

CppSyntaxer、CppTokenizer、SourceTokenCursor 的标识符与字面量后缀扫描使用码点长度接口；普通边界使用 QChar 快速判断；Rename 使用完整校验。Parser/Preprocessor、Editor 复用同一公共层。`QSynEdit::selTokenAt()` 通过当前 Syntaxer 取词，不把 C++ 规则扩散到其它语言；搜索全词只使用独立的 SearchWord 属性。

属性表由 Python Unicode 数据离线生成，运行时不依赖 Python 或 ICU。更新生成器后执行：

```sh
python libs/qsynedit/tools/generate_unicodelexicalproperties.py
```

### 4.5 行级 token 列表缓存与绘制/查询消费

**核心不变式**：行 `L` 已物化（`mTokenCacheMark == Valid`）的 `mTokens` 严格等价于以 `doGetSyntaxState(L-1)` 为起始状态（`L == 0` 时 `resetState()`）、用文档当前 `mSyntaxer` 扫描 `text[L]` 得到的非空 token 序列，并满足**平铺不变式**：`pos[0] == 0`、相邻 `pos[i+1]` 为前一 token 的结束列、最后结束于 `text.size()`。token `i` 的长度由 `lineTokenEnd(tokens, i, text.size())`（下一个 token 的 `pos`，最后一个取 `text.size()`）减 `pos[i]` 精确给出，token 文本与长度都不落缓存；消费端用同视图的 COW `QString` `mid` 切文本。**非 lazy 物化**：`reparseLines`/`reparseAll` 扫描行时直接在同一趟词法循环里把 token 写进 `mTokens`，正常编辑完成后已解析行的 `mTokens` 总是与当前 `lineText` 同步就绪，消费端无需各自处理“未物化冷缓存”回退。

- **紧凑 `LineToken` 结构（8 字节）**：`int32 pos` + `uint32 meta`（无尾部填充、不存 `len`）。`meta` 显式移位掩码打包：`attrSlot`（bit0–7，8 bit）、`tokenType`（bit8–11，4 bit）、`kind`（bit12–16，5 bit）、`lexState`（bit17–24，8 bit）、`tokenDetail`（bit25–29，5 bit），高 2 bit 恒 0。字段读取用 `attrSlot()`/`tokenType()`/`kind()`/`lexState()`/`tokenDetail()` 内联访问器（不用编译器位域，跨编译器无位域布局歧义），写入用 `packMeta`/`fromScanMeta`（自带掩码隔离）。不预存彩虹括号颜色索引（彩虹索引随行级层级平移会变，现场由 `kind` 计算可让 diff/收敛行缓存原样复用）。
  - `kind` 为 `LineTokenKind` 字节码（`None` 或 9 个单字符结构符号 `()[]{};:,` 与 7 个 C++ 控制关键字 `if/else/for/while/do/try/catch`），经 `Syntaxer::currentLineTokenKindByte()` 钩子与 `TokenScanMeta::kind` 在切 token 时写入；C++ 在 directive/宏区间状态恒为 `None`（0），避免宏体污染。已消费 `kind` 的方：`CppIndenter`（`LParen`/`RParen`/`LBrace`/`RBrace`/`If`/`Else`）与 `matchBracketPair` 括号/块配对，只比整数 `kind` 不比 `tokenType` 或文本；painter 彩虹色用 `LParen..RBrace`。
  - 存储与标记：`DocumentLine::mTokens` 是值成员 `QVector<LineToken>`（COW；对外快照拷贝只复制 QVector 句柄、原子计数 +1，跨线程读安全）。`mTokenCacheMark` 为 `{Unknown, Valid, Uncacheable}`：`Valid` 时 `lineTokensNoLock(line)`（private，持锁调用）返回 `const QVector<LineToken>*` 供无锁读者使用，`Unknown`/`Uncacheable` 返回 `nullptr`。常驻 token 列表不设总数上限。
- **单趟收集与 `Syntaxer::currentCacheTokenMeta` 快路径**：
  - `Document::scanLineCollectTokensNoLock(text, out)` 在当前已就位的 `mSyntaxer` 上跑 `while (!eol())` 到行尾（**单趟扫描**，不额外克隆 syntaxer、不二次扫描）：`out.clear()` 保留容量，仅当 `capacity() < min(max(size/4, 4), 65536)` 时补一次 `reserve`，跳过 `len == 0` token。逐 token 校验连续平铺（`pos == expectedPos`）与打包位宽/槽位有效性（`attrSlot ∈ [0,255]` 且 `hasAttributeSlot`、`lexState ≤ 255`、`tokenType < 16`、`kind < 32`、`tokenDetail < 32`，且结束时 `expectedPos == text.size()`）；不满足则标 `Uncacheable` 不常驻该列表，但**仍继续 `next()` 扫到 EOL** 保证行尾 `SyntaxState` 精确。
  - 为避免每 token 十几次虚调用与重复取值，`Syntaxer` 提供 `virtual TokenScanMeta currentCacheTokenMeta(int &outPos, int &outLen)`：基类默认实现用 `getTokenPos/getTokenLen` + 属性/类型/state 钩子填 `TokenScanMeta`（**不计算缓存不用的 `bracketNestingSum`**，`currentTokenScanMeta()` 原公共契约含 `bracketNestingSum` 保持不变）；`CppSyntaxer` 覆写为直接用成员变量算 `pos`/`len`（与 `getTokenPos/getTokenLen` 各分支逐式一致），`attrSlot` 与基础 `tokenType` 从**构造函数预建的一次性 `TokenId` 索引表**（`mCacheAttrSlot`/`mCacheTokenType` 23 项）查表读取（处理 `rsDefineRemaining` Directive 的 `Default` 特例），`lexState`/`tokenDetail` 直接取 `mRange.state`/`mTokenId`，`kind` 复用 `computeLineTokenKind(len)`（`currentLineTokenKindByte()` 也调同一函数，零规则重复）。`reparseLines`、`reparseAll` 与快照兜底扫描统一走该接口。
- **`getLineTokenSnapshot(line)`（兼容快照接口，单锁）**：`LineTokenSnapshot{text, tokens, language, cacheable}`（`tokens` 为值 `QVector<LineToken>` COW 句柄）。入口一把 `mMutex` 锁到底：`mark == Valid` 直接返回 `{lineObj->lineText(), lineObj->mTokens, lang, true}`（COW 句柄拷贝，无堆分配）；`Uncacheable` 返回 `cacheable=false`；`Unknown`（如 `parseToEnd=false` 截停后未覆盖行等少数情况）在锁内用局部克隆按同一平铺/位宽规则补切并写入 `mTokens` 标 `Valid` 后返回。`slotForAttribute` 带 4 项指针直映射缓存减少槽位查找开销。
- **`DocumentLineTokenCursor`（统一游标视图接口）**：调用方持 `lock()`/`LockGuard`（或遵循 `CppIndenter` 已有的外层锁契约），游标自身不加锁、**不回写 `mTokens`**。`get(line)` 返回 `LineTokensView{text, tokens, line}`：行 `mark == Valid` 时 `tokens` 直接指向 `mTokens` 的 `QVector`（持锁保证对象与缓冲生命周期，`v.tokens` 视图在下次 `get` 前有效）；少数 `Unknown`/`Uncacheable` 行用游标内共享 `mScanSyn` 扫进 `mScratch`，并对词法跳过的空隙/行尾补 `Space` 占位 `LineToken`、过滤重叠 token，使 `mScratch` **同样满足平铺不变式**，因此消费端无论走哪个分支都只用同一个循环 + `lineTokenEnd` 取长度，结果完全一致。支持任意行号跳读（非连续行用 `doGetSyntaxState(line-1)` 重设入口 state，连续未缓存行延续 `mScanSyn` 状态）。
- **消费方现状**：
  - **painter**：IME preedit（`lineTextChanged`）因文本非文档已提交内容，保留视图 `mSyntaxer` 扫描分支；**非 preedit 行统一从 `DocumentLineTokenCursor` 取 `(text, tokens)`**（语言一致性在 `paintLines` 循环外一次核对，行内 `LockGuard` 短锁拷出 COW `QVector` 后解锁），全部走 `buildCachedWindowTokens`（`const QVector<LineToken>&`），不再走非 preedit 的 syntaxer 回退扫描。彩虹色仍现场由 `kind` 与 `lineStartNesting` 计算（不预存彩虹色），`mPaintHighlightTokensPreparer` 批次契约不变（由 `test_batched_highlight_preparation` 等守护）。
  - **`getTokenAttr` / `getTokenInfoAt`**：`getTokenInfoAt` 在 `LockGuard` 内用 `DocumentLineTokenCursor` 取行 token 视图（含少数 `Uncacheable` 行的 scratch 平铺兜底），在 `tokens` 上二分 `pos <= ch` 的最后候选并用 `lineTokenEnd` 判区间，`attr`/`tokenType`/`makeStateFromTokenMeta` 在持锁内从 `mSyntaxer` 取，`cacheUsable` 对有效行恒为 `true`；`doGetTokenAttrImpl` 只查 `info.cacheUsable && info.found`，**已删除原 syntaxer 回退扫描循环**（线程安全由 `LockGuard` 保证，不触碰视图 `mSyntaxer`）。
  - **`CppIndenter` auto-indent**：`findLastParenthesis` 与 `findMatchingIfLineForElse` 均经 `DocumentLineTokenCursor` 取 token `kind` 单循环配对，无原文/`blockEvents`/`wordMatches` 回退分支；`calcIndentSpaces` 内部零加锁契约不变（非 lazy 下已解析行游标直接命中 `mTokens`，不会在多行粘贴回扫中反复触发词法重扫）。
  - **括号/块配对（`matchBracketPair` 供 `getMatchingBracket`/`getContainingBlockStart`/`getContainingBlockEnd`）**：`Document::LockGuard` 覆盖整次搜索，原文 `indexOf`/`lastIndexOf` 按目标括号字符预过滤无括号行，预过滤通过行统一 `cursor.get(line)` 在一个循环里按 `kind` 配对（只配代码区 `()[]{}`，`<`/`>` 与宏体括号不匹配；`getContainingBlock*` 保留原守卫与 `fileBegin()`/`fileEnd()` 默认值）。
  - **Exporter 导出**：`Exporter::exportRange` 共享一个 `DocumentLineTokenCursor` 逐行在短 `LockGuard` 内取 `(text, QVector)` COW 拷出后解锁，用导出 `mSyntaxer->attributeForSlot(attrSlot())` 取属性颜色/样式组 `PaintHighlightTokenList`（非 lazy 下直接命中 `mTokens`，不回写缓存）。
  - **表达式提取（IDE `CppExpressionExtractor`）**：`extractLine` 本行用上游 `input` token；跨行回读及 `extract(editor, ...)` 经 `DocumentLineSource`（内部 `DocumentLineTokenCursor` 短锁拷出）取 `LineToken` 构语义 `Token`，`tokenType` 过滤 `Comment`/`Space`；离线 `QStringList`/`lineEndStates` 重载保留 `thread_local` syntaxer 源。
  - **保留直接 syntaxer 的场景**：`computeWrapLayoutForLine`（代码注释已说明：布局必须逐字形测量全行不能按字符跳行，且需直接用同一 syntaxer `getTokenAttribute()` 样式）、`Document::detectIndentStyle`（首非空白 token 早退，游标会白扫整行）、IME preedit / `doBreakLine` 截断文本 / `calcSyntaxStateAtLine` 假想文本。
- **失效矩阵（编辑时已清缓存的行随 `reparseLines` 同步重建，不做懒等待）**：`doSetLineText` 先 `resetLineTokenCache(line)` 清本行再改文本；`reparseLines` 扫描的非收敛行用 `mTokens.swap(collected)` **立即写回新 `mTokens`**（`collected` 接回旧缓冲复用容量），收敛行与 diff 级联行保留原 `mTokens` 不变，`parseToEnd=false` 未收敛截停时清首个未处理行 `line`；`doSetSyntaxState` 在行结束状态实际变化时清 `line+1` 缓存（外部接口语义）；`insertItem`/`insertLinesDeferred` 插入新行对象并 `resetLineTokenCache` 紧随的平移行；`deleteLine(s)` 清受影响存活行；`moveLine` 由随后的 `reparseLines` 重建平移行；`reparseAll` **逐行直接重写 `mTokens` 并标 `Valid`/`Uncacheable`**（无需额外 `clearTokenCacheFrom(0)` 全清遍历）。由 `test_level_diff_cascade_matches_full_reparse`、游标等价测试与括号/缩进冷暖一致性测试守护。

## 5. 代码折叠

### 5.1 术语与命名约定

- **CodeBlock**：折叠结构单元（`codefolding.h`，含 `fromLine`/`toLine`/`fromCh`/`toCh`/`collapsed`/`parent`/`subBlocks`）。视图侧列表为 `mCodeBlocks`（per-view，多视图各自折叠）。
- **foldState**：折叠相关的状态/标志命名（如 `foldStateDirty`）；特性开关沿用 `useCodeFolding`。
- 两者不混用：结构单元一律 CodeBlock，状态/特性一律 fold。

### 5.2 块列表的维护机制（现状）

折叠结构派生自语法状态：每行 `SyntaxState` 存有 `blockLevel`（嵌套深度）、
`blockStarted`/`blockEnded`（本行开/闭块数）及按源码顺序排列的 `blockEvents`
（分隔符字符位置和开/闭方向）。CodeBlock 保存实际分隔符的 `fromCh/toCh`。
维护分两步（都在 `onDocumentContentChanged`）：

1. **增量平移**：`processCodeBlocksOnLinesInserted`/`processFoldsOnLinesDeleted`/
  `processFoldsOnLineMoved` 按 changeSet 平移块行号；插入行落入已折叠块、删除/
  移动波及块边界时自动展开受影响块。**注意**：`processFoldsOnLinesDeleted` 只移除
  开块在删除带内的块（开块被删则块消失）；闭块行在删除带内的块**保持打开**
  （否则局部重扫丢失其初始栈）。
2. **局部重扫**（`partialScanCodeBlocks(fromLine, reparseToLine)`）：从首个编辑行
  起、以"严格包含该行的旧块链"为初始栈向前扫——编辑行之前的 delta 未被本批次
  改变，所以它与全量重扫从该行继续**同构**；扫到**冻结线** `reparseToLine`
  （语法状态可证明不再变化的行）时，若当前新开块栈深度仍大于 `L` 处旧开块栈深度（`collectOldStackAt(line)`，统计 `fromLine < line` 且 `toLine >= line` 或 `unfinished` 的旧块），说明被删闭合符留下的未闭合旧块尚未对齐，扫描会继续越过初始冻结线直到 `openCount <= collectOldStackAt(line).count()`（或到文档尾），再把 `L` 与 `oldStackAtL` 更新为实际停止线，然后只做**对位修补**：老块（身份保留）
  回挂被剪掉的区域内子块，重建块收养旧对位块的 toLine/collapsed/L 后子块
  （改 parent + 挂 subBlocks）。`rescanCodeBlocks()` ≡ `partialScanCodeBlocks(0,
  count)`（无链块自然退化为全扫）。collapsed 状态在闭块时按
  `CodeBlockRangeKey{from,to}` 回贴（范围未变→保留，变了→自动展开）。

**结束行显示与编辑展开**：实际 `}` 后没有任何字符时隐藏整个结束行并显示 `...}`；
只要其后存在字符（包括空白、注释、`;` 或 `else`），结束行保持完整显示并仅显示 `...`。
每条 DocumentChange 携带字符范围和整行标记；每个视图在平移/重扫前按自己的折叠状态
判断编辑是否触及块内部、分隔符或改变尾部内容存在性，必要时只展开当前视图。
完全位于 `{` 前，或位于 `}` 后且不改变尾部内容存在性的编辑无需展开。虚拟 `}` 后位置
只属于视图光标，Document 操作使用其实际 `toCh+1/toLine` 映射。

**未闭合块（unfinished）**：不再摘除，按"开放到文件尾"保留（`unfinished=true`、
`toLine=count-1`）——后续编辑补上 `}` 时折叠自然复活（日常"敲 `{` → 敲 `}`"
序列下"未闭合→恢复"不再丢失块对象）。`codeBlockCount` 因此计入未闭合块。

**断行/合并的拆行顺序（insert-before vs insert-after）是必需的**：
`shouldInsertAfterCurrentLine` 的语法检查（左半截有无 block 增量）决定哪一半
留在原行对象上——折叠的增量平移与 collapsed 回贴都建立在"块首行身份（行对象
延续）不被无端打断"之上。若拆开块的另一半去了新行对象，局部重扫会把块当成
新块，collapsed 状态丢失（`test_break_lines_with_collapsed_block` /
`test_merge_with_*_with_collapsed_block` 锁定此行为）。曾存在"末行一律
insert-before"的早退（0 基迁移期的防御性绕过，80170a75），它压过了"右半截为空
→ insert-after"的正常规则：在末行按回车时产生 `Insert@锚点行`，被
`shiftAnchorByChange` 误判为"锚点上方插入"而下推视口（ScrollPastEof 下可见症状：
窗口首行后移一行）。已删除该早退，语法检查在全行范围生效。

折叠查询顺序约定：`mCodeBlocks` 与各 `subBlocks` 均按 `fromLine` 非降序排列，但 `toLine`
不保证单调。`foldStartAtLine` 按 `fromLine` 二分精确匹配；`checkFoldRange` 先用二分（按
`acceptFromLine` 选 `upper_bound`/`lower_bound`）确定 `fromLine` 候选前缀终点，再按原条件
在前缀内找首个匹配（`foldAroundLine`/`foldAroundLineEx`/`foldHidesLine` 均走此路径）；`foldEndAtLine`
匹配 `toLine`，保留原有 `fromLine > line` 提前 break 的线性扫描。

### 5.3 foldStateDirty 与 reparseToLine：何时扫、扫到哪

`contentChanged` 携带两个批次级元数据（随通知投递，非带外状态）：

- **`foldStateDirty`**：本批次是否可能改变了块配对。为假则跳过重扫（日常打字
  占绝大多数）。累积规则：`reparseLines` 覆盖行状态前比较新旧 state 的
  `blockStarted/blockEnded/blockEvents`（**行文本固有属性**，刻意不比位置相关的
  `blockLevel`，否则前一批次未收敛状态的修复性重解析会误报）；`deleteLine`/
  `deleteLines`/`moveLine`（可能不重解析）改为检查被删/被移动行**已存状态**的
  增量（`lineHasCodeBlockDelta`，未解析行保守按有增量）；插入行由紧随的重解析
  捕获（旧状态为空 ⇒ 只看新状态增量）；`reparseAll` 整体置脏。
- **`reparseToLine`**（冻结线）：语法状态可证明不再变化的行。收敛的重解析
  （`reparseLines` 提前相等停下，或已到 EOF）按 **line+1** 累积（含该行已验证
  最终）；`parseToEnd=false` 仅跑到范围末的按 **line** 累积（该行**未验证**）。
  局部重扫以此为停止界；`onDocumentContentChanged`（视图侧）含 DEBUG 断言
  `!foldStateDirty || reparseToLine >= 0`（收敛契约：脏批次必有重解析）。
  冻结线是随文档内容移动的位置标记：同批次后续的插行、删行和移行必须同步平移它，
  再与本次重解析得到的新停止行合并，否则停止行会落到无关文本上。
  注意该契约是**视图编辑级**的：QSynEdit 的编辑路径保证同批次内有重解析
  （如 doDeleteText 先 parseToEnd=false 删行、随后 setLine(...,true) 收敛），
  但 Document 原语直驱可以合法产生"脏而无重解析"的批次（如单独的
  `deleteLine(..., false)`）——所以断言只能放在视图侧，不能放在
  `Document::endUpdate`（已在 test_fold_state_dirty 验证过会误伤）。

**词法上下文注意**：`blockStarted/blockEnded` 是行文本固有属性，但**块注释/跨行
字符串会改变下面文本未动行的有效花括号数**（敲入未闭合 `/*` 会把下面行的花括号
吞并）。因此"越过编辑行"不等于"配对影响已尽"——冻结线（`reparseToLine`）才是
安全界（见 `test_code_block_delta_lexical_context` 验证的行为：注释内花括号不计
数、字符串/字符字面量内花括号不计数、同行 `{}` 相抵、`}{` 产生 1 ended +
1 started）。

**配对变化的完备性论证**：配对要变，本批次必有某行的花括号计数变化（文本改动经
重解析比较捕获）或有带增量的行被插入/删除/移动（结构检查捕获）；`blockLevel`
变化只能是这些变化的下游结果，已由同一批次上报。

### 5.4 后续优化方向（记录在案，未做）

- **Scintilla 模型**：不维护块列表，折叠结构按 per-line level 序列按需推导；
  fold 结构上移到 Document（多视图共享结构、视图仅存 collapsed 集合）。
  性价比低，不主动做。

### 5.5 纯空行缩进线（blankLineIndentGuideMode）

`CodeFoldingOptions::blankLineIndentGuideMode`（`BlankLineIndentGuideMode`）控制纯空行（只含空格/Tab 的行，
含完全空行 `""`）的缩进线绘制，默认 `FollowNonBlankLineStart`（枚举整数值仍为 1）；非空行不受该选项影响：

- `PreviousNonBlank`：纯空行沿用上方最近一个**可见且非空**行的缩进宽度（折叠隐藏行跳过，找不到则按 0 不画）。
  `paintFoldAttributes` 在可见行循环前从起始文档行向上扫描一次求缓存初值，循环内遇到非空行更新缓存、
  遇到纯空行直接使用缓存，不做逐空行回扫。
- `FollowNonBlankLineStart`（默认，界面文案 `Follow Previous Non-blank Line Start` /「沿用上一个非空行行首」，
  原 `LineStart`/`仅行首` 的位置与配置值 1）：看上方最近一个可见非空行的行首是否画行首缩进线——
  该非空行 `getLineIndent > 0`（`tabSteps=0` 引导线存在）时纯空行画行首这一条引导线（有效缩进设为 1），
  `getLineIndent == 0` 或上方无非空行时不画（有效缩进设为 0）。预扫描和循环内缓存逻辑与 `PreviousNonBlank`
  共用（同样跳过折叠隐藏行，不在连续纯空行之间更新缓存）。
- `OwnIndent`：按纯空行自身 `getLineIndent` 宽度画（`""` 宽度 0 不画）。
- `Hide`：纯空行不画缩进线，也不做 `fillIndents` 填充。

竖线与 `fillIndents` 仍由 `paintFoldAttributes` 中的同一个循环绘制，总开关仍是 `indentGuides`。
引导线循环步长为 `mEdit->indentStepWidth()`（`Spaces` 为 `x`，`Tab` 为 `tabSize()`），因此 3 空格文件的
参考线落在 0、3、6 列网格上；`getLineIndent` 中 `' '` 计 1、`'\t'` 计 `tabSize()` 不变。`FollowNonBlankLineStart`
把纯空行有效 `lineIndent` 设为 `1` 时，因 `tabSteps=0` 画一根列 0 线后 `tabSteps += step` 必使循环结束，恒只画列 0 一根。

## 6. 信号机制

### 6.1 设计约定

修改内容后的处理分两层：

- **文档内部级联**：语法状态重解析由 Document 的编辑原语内建完成
  （`putLine`/`insertLine(s)`/`deleteLine(s)`/`moveLine` 带显式 `parseToEnd`，
  见 4.1）；undo 记录由视图的 `addChangeToUndo` 完成；视图的 chokepoint
  `properSetLine` / `properInsertLine(s)` / `properDeleteLines` / `properMoveLine`
  只是原语的透传包装；
- **视图侧维护**（折叠映射平移、滚动条修正、重绘、对外结构信号转发）由
  `Document::contentChanged(DocumentChangeSet, bool foldStateDirty)` 信号驱动，
  QSynEdit 在槽 `onDocumentContentChanged`（`qsynedit.cpp`）中完成。多视图下
  每个视图各自挂接、各自维护（见 `qsynedit-multiview-analysis.md`）。
  `foldStateDirty` 是批次级元数据（见 5.3），不是带外状态。

**批次契约（对外编辑操作）**：Document 所有会改内容的公开操作必须在
`beginUpdate/endUpdate` 批次内执行——`setText`/`setContents`/`putLine`/
`addLine`/`addLines`/`clear`/`deleteLine`/`deleteLines`/`moveLine`/
`insertLine`/`insertLines`/`loadFromFile`。受保护的原语（`insertItem`/
`addItem`/`internalClear`）自身也成对包裹，因此公开操作可自由嵌套组合
（`clear` 组合 `deleteLines`+`putLine` 等）；嵌套计数下只有最外层批次发
`changing`/`contentChanged`/`changed`（由 `test_edit_operations_are_batched`
逐一验证）。`setSyntaxState` 只改语法状态不改内容，不在此列。
批次结束语义的消费方：`contentChanged`（视图的全部编辑后维护，含
foldStateDirty 的交付）、`changed`（`onLinesChanged`）、undo 记录的边界
（`addChangeToUndo` 在视图编辑路径按操作记录）。

**批次与发射时机**：`QSynEdit::beginEditing/endEditing` 同时包裹
`Document::beginUpdate/endUpdate`（两者都计数嵌套），文档批次边界 == 编辑操作边界。
`endEditing` 的顺序：`endBlock` 拍"变更后"快照 → 文档 `endUpdate`：先发
`contentChanged`，槽内按 changeSet 做折叠增量平移、局部重扫、caret/选区与普通
锚点维护；再发 `changed`，由 `onLinesChanged` 进入最外层 `endInternalChanges`，
统一兑现视图意图并同步滚动条、状态通知和重绘。`mEditingCount` 的递减推迟到
`endUpdate` 之后，使槽内可用 `mEditingCount>0` 识别发起视图（其 caret/选区已是
终态，跳过平移）。发射时文档静默、发起视图 caret 已是终态。

编辑层不再另套一对 `beginInternalChanges/endInternalChanges`：Document 最外层
`changing/changed` 已经提供唯一的视图批次边界，直接 Document 原语与
`beginEditing/endEditing` 因而共用同一收尾路径。
未走 `beginEditing` 的 Document 直改路径（如测试直接调 document 方法）
按原语自身批次发射，粒度退化为逐原语但语义不变。

**两条顺序硬约束**：

1. **重解析必须与编辑同步交错**（不能 defer 到 `endUpdate`）：批次内后续编辑决策
   要读刚编辑行的语法状态——Enter 换行（`doInsertNewLine`）在 `properSetLine`/
   `properInsertLine` 后立即用该行新状态算下一行的自动缩进；undo 的
   MergeWithNext/PrevLine 重放同构。所以重解析在编辑原语内部、`endUpdate` 之前
   同步完成。
2. **重绘必须在折叠重扫之后**：`invalidateLines` 经 `lineToRow()` 依赖折叠映射。
   因此 `linesReparsed` 在批次内到达时，视图只记录区间
   （`mPendingReparseInvalidateStart/End`），重绘延迟到 `onDocumentContentChanged`
   中 `rescanCodeBlocks` 之后统一执行；Insert/Delete 的 `invalidateFrom→INT_MAX`
   全覆盖天然吞并重解析尾部的 pending 区间，纯 SetLine 批次行号稳定、区间准确。
   无内容变化的批次不发 `contentChanged`，pending 区间由 `onLinesChanged`
   （`changed` 信号）兜底 flush。非批次的 `linesReparsed`（`setSyntaxer`/
   `reparseDocument`）立即重绘。Qt 的 `update()` 自动合并，多次 invalidate
   无性能问题。

**批内视图状态意图延迟与共享视图锚点**：批内（`mDocument->inUpdate()`）
行索引与折叠态都是编辑前的，一切依赖它们的视图状态计算不在批内做，只记录意图。
`setTopLineSegment` 记录 `mPendingTopLine/mPendingTopSegment`；
`ensureCaretVisible` 设置 `StateFlag::EnsureCaretVisible(ForceMiddle)`。
两类意图必须由同一个内部收尾步骤处理，顺序为：应用 pending 锚点（此时按新折叠态
吸附隐藏行）→ 兑现 ensureCaretVisible → 钳制锚点并从锚点重算 `topPos`。
两个 caret-visible 标志互斥：每次延迟请求都覆盖另一个标志，最后一次请求决定普通
可见性检查还是强制居中；收尾时只需消费当前唯一标志，不得把旧请求留给后续批次。

意图只有一个兑现入口：最外层 `endInternalChanges` 的 `mPaintLock == 0` 分支。
Document 的 `changing/changed` 为所有挂接视图配对了 internal-change 计数；最外层
`changed` 到达时 Document 已退出 update，且可能存在的 `contentChanged` 已完成
行索引同步和折叠重扫。无内容变化的批次也发 `changed`，因此不需要第二个兜底入口。
此处以 `Q_ASSERT(!mDocument->inUpdate())` 固化静默点不变量。内层
`endEditing/endInternalChanges` 不得消费 pending；否则后续 `contentChanged` 会把
已经按新文档坐标表达的锚点再次平移。`resetEditState` 清空 pending 与 flag。

`onDocumentContentChanged` 不兑现视图意图，只做 changeSet 驱动的事实维护和普通
锚点的 topPos 重算；pending 锚点、caret 可见性及其派生滚动状态统一留到上述收尾点。

顶部锚点的平移规则按视图角色区分：

- 插入行时保持当前顶部锚点，不主动滚动视图，让新增内容自然进入视口；是否需要跟随光标滚动统一由 `ensureCaretVisible` 决定，不与锚点平移叠加。
- 发起编辑的视图若没有 pending top，保留现有 marker 平移语义；caret/选区靠
  `mEditingCount>0` 获得发起者豁免。pending top 是显式视图指令，以
  `Document::createChangeCheckpoint()` 记录其在 changeSet 中的位置：指令之前的编辑
  不再移动它，指令之后的编辑继续按 marker 规则移动它；后一次 top 指令重新确立
  基准。直接 Document 批次中的显式 top 指令也遵守同一顺序，不依赖 `mEditingCount`。
- **非发起共享视图的 `(topLine, topSegment)` 尽量保持不变**，不做 marker 式
  平移；其他视图在其上方插入、删除或移动行，不应主动滚动该视图。只有坐标越界、
  segment 超出新的行段数或 topLine 被折叠隐藏时才做必要修正。caret/选区仍按
  changeSet 跟踪文本，与顶部锚点的独立视图语义互不混用。
- 保持的是锚点坐标，不是旧像素 `topPos`，也不是原先显示的文本。行索引变化后，
  必须从保持下来的锚点重新推导 `topPos`。

**全量内容替换**：`QSynEdit::replaceContent` 统一负责发起视图的操作语义：保存并恢复
caret/top、批内暂时关闭 AutoIndent，并记录一个 `ChangeReason::ReplaceContent` 项。
实际内容替换由 `Document::replaceContent` 完成；它自己建立批次、调用不写 undo 的
`setText` 原语，并在 `contentChanged` 中交付 `fullContentReplacement` 元数据。
ReplaceContent 项经正常 `addedUndo → onUndoAdded → onChanged` 链路驱动 modified
状态和 IDE 菜单刷新，不额外绕过 undo 发送状态。

全量替换不存在可靠的旧/新文本逐行映射，因此非发起视图收到该元数据后保留
caret/selection 的数值坐标，只做新文档合法性钳制，不执行 Delete/Insert marker 平移，
也不因 caret 可见性而滚动。首次替换、undo 和 redo 都由同一 Document 操作产生该
元数据；普通编辑仍按 changeSet 跟踪文本。

**与滚动条、状态通知和重绘的顺序**：锚点及 caret 可见性处理必须先于垂直滚动条
同步。`recalcTopPosFromAnchor` 只更新内部 `topPos`，不会自行同步 scrollbar 或
触发重绘；因此凡兑现 pending top 或因此改变 `topPos`，即使批次没有内容变化，
也必须进入 `updateVScrollbar` 和重绘流程，不能只更新内部字段。最外层
`endInternalChanges` 中，视图意图兑现必须排在 `VScrollbarChanged` 处理和状态通知
之前；若此前没有设置 `VScrollbarChanged`，兑现步骤也要主动请求垂直滚动条更新。
`doUpdateVScrollbar` 在新行索引对应的新范围内设置 value，并以信号阻塞避免被当成
用户滚动；若最终精确范围仍需钳制，则由它重新推导锚点并重绘。

测试必须覆盖：普通及嵌套批次中的全量替换后 top/caret 恢复；内层结束不消费
pending；无内容变化批次兑现后锚点、`topPos`、滚动条 value 和重绘一致；非编辑
共享视图在其他视图插入、删除、移动行后保持锚点，同时 caret 仍正确跟踪文本；
锚点越界、segment 收缩和折叠隐藏时的必要修正。

**ChangeSet 累积规则**（`Document::recordChange`，`document.cpp`）：

- 原语在批次内按序记录 `(kind, line, count)`（`DocumentChangeKind`：
  `SetLine`/`Insert`/`Delete`/`Move`，Move 的 count 字段承载目标行）；
- 只允许**同类相邻**合并：Insert/SetLine 相邻（`last.line+last.count==line`）、
  Delete 同位置（`last.line==line`）；Move 不合并；**不做跨类合并或抵销**——
  序列必须忠实反映原语实际做了什么，消费者可朴素按序回放；
- `createChangeCheckpoint()` 返回当前 change 下标，并阻止下一次 change 与之前的
  条目合并，保证显式视图指令两侧的编辑不会在回放时失去顺序边界；
- DEBUG 断言：记录时按变更后状态检查范围合法；`endUpdate` 断言批次计数配对；
  槽内 `Q_ASSERT(!inUpdate())`（发射必在静默点，中间态发射在结构上不可能）；
- `putLine` 内容未变时不记录（空写不产生伪变更）；
- `Document::clear()` 语义：删除前 n-1 行并把保留的最后一行置空
  （Delete(n-1) + SetLine），而非全删后插新行——外部观察者看到
  `linesDeleted(0, n-1)`，末行上的断点等标记得以保留。

**信号挂接两条铁律**：

1. `contentChanged` 槽只允许**事实驱动的派生维护**：幂等、只凭"哪几行变了"
   就能做（折叠平移、行索引、普通锚点、非发起视图的 caret/选区平移），不得兑现
   需要完整终态的视图意图；
2. 只有最外层 `changed` 对应的收尾可以兑现 pending top、caret 可见性等跨字段意图，
   因为此时文本、行索引、折叠态和 caret 均已稳定。任何槽都不得回写文档。

历史教训：`onLinesChanged` 曾在批次尚未结束时对列选区做重吸附，光标仍是旧值、
行可能已删短，导致坐标断言崩溃。当前 `changed` 只在最外层 Document 静默点发射，
最终一致性工作集中在该边界，不在中间信号中分散处理。

**编辑的串行性与禁重入**：所有编辑在 GUI 线程事件循环中串行执行——一个编辑操作
从 `beginEditing` 到 `endEditing` 在同一事件处理内同步跑完，多视图共享文档不产生
"同时编辑"（物理上不可能）。真正的风险是**嵌套编辑**：编辑中途发出的同步信号
（`contentChanged` 等）的槽若回写文档，嵌套编辑会被 update/block 计数器并进外层
批次，undo 分组与 ChangeSet 语义被搅浑（不崩溃，但语义错误且难查）。因此约定：
**任何视图或外部组件的槽都不得回写文档**（现有槽已审计：视图侧槽只做平移/重扫/
滚动条/重绘，IDE 侧 `statusChanged` 等只更新 UI 状态）。此风险单视图时代同样存在
（外部槽也能回写），多视图只是挂接的槽变多，机制未变。

### 6.2 信号清单与用途

**Document → 视图（上行通知，听众 = 挂接该文档的所有视图）：**

- `contentChanged(DocumentChangeSet)`：批次内行级变更的有序、合并列表，
  最外层 `endUpdate` 发射一次。QSynEdit 槽据此做折叠平移、滚动条修正、重绘，
  并**转发**对外结构信号（见下）。
- `changing()` / `changed()`：批次边界；QSynEdit 据此配对 internal-change 计数，
  并在最外层 `changed` 做批量收尾（gutter autosize、pending 视图意图、滚动条、
  状态通知与重绘）。注意：编辑被 `beginEditing/endEditing` 包裹后，编辑期间该信号
  **每次编辑一次**，不再是逐原语 N 次；只有这个最终边界可做跨字段一致性收尾。
- `indentStyleChanged()`：文档缩进类型或 Spaces 宽度实际变化时（出锁后）发出。各视图在构造函数与
  `setDocument` 中挂接它（`onDocumentIndentStyleChanged`），收到后重绘 viewport 并转发视图级
  `QSynEdit::indentStyleChanged()` 信号；IDE 侧 `EditorManager` 监听后者刷新状态栏与菜单勾选。
- `syntaxerChanged()`：文档语法器更换且全量重解析完成后发出；非发起视图据此
  换自己的语法器实例（默认配色）、重扫折叠、重绘（见 4.1）。
- `linesReparsed(startLine, endLine)`：编辑原语内建的重解析（或 `reparseAll`）更新
  语法状态后同步发出，endLine 排他、`INT_MAX` 表示到文档末尾。视图用它重绘重解析范围
  （含编辑行之外的状态收敛尾部）；批次内到达时延迟到折叠重扫后应用（见 6.1
  顺序约束 2）。
- `undoRedoStateChanged()`：undo/redo 执行后发出，全部视图同步 modified 状态。
- `modifiedChanged()`：文档的 modified 标志实际跳变时发出（任一视图
  setModified，或 undo/redo 到达/离开保存点）；视图据此刷新标题 [*] 等 UI。

**UndoList / Gutter → QSynEdit（上行通知）：**

- `UndoList::addedUndo()`：QSynEdit 据此更新 modified 状态并清空 redo 栈。
- `Gutter::changed()`：Gutter 各属性 setter 经 `setChanged()` 发出，是标准的属性变更通知。

注意 gutter 宽度有**两个触发源**：Gutter 自身属性（信号路径）和编辑器字体/尺寸变化
（`onSizeOrFontChanged` 直接调用 `onGutterChanged`，因为宽度计算依赖编辑器字体度量，
Gutter 自己感知不到）。两条路径不是冗余。

**QSynEdit → 外部观察者（正当的观察者模式，保留）：**

- `linesInserted(firstLine, count)` / `linesDeleted(firstLine, count)` / `lineMoved(from, to)`：
  行级结构变化，由 `onDocumentContentChanged` 从 changeSet 逐项转发；
  相邻变更已按 6.1 的合并规则聚合（如 undo 一次删除相邻两行 = 一个
  `linesDeleted(line, 2)`）。RedPandaIDE 的 EditorManager 依赖它们平移断点行号，
  语义必须精确。
- `statusChanged(StatusChanges)`：caret/selection/modified/滚动位置等状态位的聚合通知，
  带 `mStatusChanges` 合并机制（一次编辑聚合后只发一次）。用于状态栏更新等。
  其中 `MultiLineModified` 是由 `onDocumentContentChanged` 在批次合并结束后叠加置位的
  正交标志（**与 `Modified` 非互斥，可同时出现在同一次发射里**）：批内 `SetLine` 行号跨度
  跨多行（`minLine < maxLine`）或含 `Move` 时置位；同批对同一行多次 `SetLine` 因合并规则
  保留为多条记录，不算多行（按行号 min/max 判，不按 `changes.size()` 判）；纯 `Insert`/`Delete`
  交给行数变化观察。供 IDE `Editor` 自动 reparse 识别多行批量命令（一次命令一批只触发一次），
  单行敲字符/单行粘贴保持低频启发式，不逐字符解析。
- `changed()`：内容被修改过（如设置对话框标记"已编辑"）。与
  `statusChanged(StatusChange::ModifyChanged)` 语义重叠，前者是简单的"改过"标记，
  后者携带具体状态位。
- `gutterClicked(button, x, y, line)`：gutter 鼠标点击的语义化转发（用于切换断点）。

**行内容修改（不增删行）没有对外行级信号，这是有意为之**：
EditorManager 等外部观察者只需跟踪行号结构变化；行内容的变化通过重绘和语法状态体现。

**测试专用（`QSYNEDIT_TEST` 下才有）：**

- `linesReparesd(start, count)`（拼写保持现状）：`reparseLines`/`reparseDocument` 的观察口，
  用于测试断言"被修改的行有被重解析/刷新"。
- `foldsRescaned()`：折叠重扫描的观察口。

### 6.3 测试断言约定

信号测试不断言发射次数（合并、级联会导致次数随实现细节变化），而是断言**覆盖性**：
被修改的行 ⊆ 通知区间的并集；结构信号（linesInserted/Deleted/Moved）因语义精确，
可断言精确的 (line, count)——注意同一批次的相邻变更已合并（一个信号而非 N 个）。
更本质的断言是修改行及下游行的语法状态内容正确。
Document 层的 `contentChanged` 契约（批次边界、合并规则、clear 语义、空写不通知）
由 `TestDocument::test_content_changed` 锁定。

## 7. 文件编码与 BOM

### 7.1 写出侧约定

- `TextEncoder` 恒不写 BOM：Qt5 下默认带 `IgnoreHeader` 转换标志
  （state 版 `QTextCodec::fromUnicode` 默认每次调用都写 BOM，与 QString 版行为不一致，须显式抑制）；
  Qt6 下用 `Stateless` 构造，LE 变体本就不写 BOM。
- `ENCODING_UTF16` / `ENCODING_UTF32` 写出**无 BOM** 的小端文件；
  `ENCODING_UTF16_BOM` / `ENCODING_UTF32_BOM` = 显式写入 BOM 字节 + 相同内容。
  BOM 由 `Document::saveToFile` 显式写出，不依赖 codec 默认行为。
- 全 ASCII 内容保存后 `realEncoding` 报告为 `ENCODING_ASCII`。
- 换行符按 `Document::newlineType` 写出，每行（含末行）追加换行。

### 7.2 读入侧约定

- 自动检测顺序：UTF-8 BOM → UTF-32 BOM → UTF-16 BOM → UTF-8 试行 →
  失败后回退系统默认编码 → 按 locale 猜测。回退路径的结果依赖系统区域设置。
- 含 `\0` 字节的行按二进制文件拒绝（`BinaryFileError`），故无 BOM 的 UTF-16/32 无法自动检测。

### 7.3 已知疑点

- Qt6 下显式 `UTF-16` 解码无 BOM 内容的默认端序未验证（Qt5 实测按小端处理，与写出侧自洽）。

## 8. 选区模型

### 8.1 两个核心谓词：状态与内容

选区有两个语义不同的谓词，**禁止混用**：

- **选中状态 `selAvail()`**：锚点（selection begin）与活动端（selection end）是否分离，
  即 begin != end。这是纯状态事实，与选区形状、覆盖文本无关。
  列模式下零宽选区（每行选中 0 个字符）也是真实存在的选区：锚点真实存在，
  Shift+方向键必须从锚点扩展。
- **选区内容 `hasSelContent()`**：选区是否覆盖文本，是派生事实。
  Normal 模式下与 `selAvail()` 等价；Column 模式下额外要求选区显示宽度非零
  （begin/end 不同行但显示 x 相同即为零宽，无内容）。

关系：hasSelContent = selAvail ∧ 内容非空。Normal 模式两者等价（历史上因此混用），
分化是列模式引入的。

### 8.2 使用规则

- 问"**是否处于选中状态**"用 `selAvail()`：建立/保留锚点、判断鼠标是否点在选区内、
  重绘选区、菜单"有选区"使能。
- 问"**操作会不会动文本**"用 `hasSelContent()`：删除前是否需扩展零宽选区、
  复制/剪切无内容时退化为操作当前行、`selText()`/`selContent()`/`selCount()` 的返回、
  `doSetSelText` 是否先删除选区。

把 `hasSelContent()` 当状态用会出错（零宽列选区被当作"没选"，锚点丢失）；
把 `selAvail()` 当内容用基本无害（对空内容的删除是 no-op），但语义不符处仍应按规则改写。

### 8.3 推论：列光标

`selAvail() && !hasSelContent()` 在列模式下等价于"每行一个光标、每行选中 0 字符"，
即**列光标**状态。Backspace/Delete 对零宽列选区"先扩一个字符再删"
（`doDeletePrevChar`/`doDeleteCurrentChar` 列分支）就是这一语义的体现；
列模式输入（见 8.6）同样以该状态为入口条件。

**列删除/列插入后保持列模式**：`doDeleteText`/`doInsertText` 的列分支结束后
只设置光标与选区、不触碰选择模式（不能用会重置为 Normal 的 `setCaretAndSelection`），
使列删除留下零宽列选区（列光标），连续 Backspace 等操作保持多光标语义。

### 8.4 `setCaretAndSelection` 与选择模式

`setCaretAndSelection` **不改变选择模式**。历史上它曾无条件重置为 Normal——
2023-03 为修"列模式下格式化（astyle）把文档弄乱"而加（`7a8a239d`），但修在了
API 层而非格式化调用点，此后在列删除/列插入/undo-redo 恢复三处造成模式被意外冲掉。
现行约定：

- 需要 **Normal** 选区的调用方，在调用前显式 `setActiveSelectionMode(SelectionMode::Normal)`
  （IDE 侧 3 处、qsynedit 内列可达的 Normal 语义操作均如此）；
- 需要**保模式**的代码（列编辑、undo/redo 块级恢复）使用内部 setter 序列
  （`internalSetCaretPos`/`internalSetSelBegin`/`internalSetSelEnd`），不经过
  `setCaretAndSelection`（其 `ensureCharPosValid` 还会按当前模式钳制 ch，对行尾之外的
  列位置不忠实）；
- undo/redo 的块级恢复（`caretAndSelBeforeChange`/`caretAndSelAfterChange`）完整恢复
  caret、选区和**模式**：undo 回到编辑前状态，redo 回到编辑后状态。

### 8.5 列模式粘贴语义

**内容分配**：剪贴板单行 → 每行插同一字符串；剪贴板多行 → 选区第 i 行插第 i 行，
选区更高时重复剪贴板末行。目标行短于列带左缘时，先补空格对齐到列再插入。
（剪贴板更高时多余行**丢弃**——现状保留；VS/Emacs 是插入新行，是否跟进待讨论。）

**粘贴后的模式去留**：列选区由 begin/end 两点定义，"列光标"必须两端显示 x 相等，
因此"列光标位于每行粘贴内容之后"只在各行粘贴内容**显示宽度相等**时才可表示：

- 等宽（单行广播、整齐数据）：**保持列模式**，列光标落在粘贴内容之后，
  可继续多行输入（多光标编辑的核心体验）；
- 不等宽：对齐的列光标不存在，**退出列模式**，Normal 光标落在光标行粘贴内容之后。

### 8.6 列模式输入语义

列模式下输入一个字符串 = **对每行执行相同的替换**，逐行位置各自吸附：

- 有内容的列选区：删除带内容（记 `ColumnDeleteUndoItem`），再在带左缘每行插入该字符串；
- 零宽列选区（列光标）：**插入模式**在光标列每行插入该字符串；
  **覆写模式**先把选区扩展覆盖光标下的字形（等效于每行覆写），再按有内容处理
  （行尾不够覆写时自然退化为追加）；
- 输入后：每行插入的是同一字符串，显示宽度恒相等（8.5 的规则），故**保持列模式**，
  列光标落在插入文本之后，可继续输入——这是列光标的核心场景（多光标输入）。

实现与 undo：与列粘贴同路（`doSetSelText` → 删除记 `ColumnDeleteUndoItem`、
插入记逐行 `Insert` item），一次输入是一个 undo 块。
已知限制：连续输入的多个字符**不合并**（Normal 模式的单词级 GroupUndo 合并不覆盖
列输入），每个字符是独立的 undo 步骤；如需合并另行设计。

### 8.7 行号选择与折叠点击

行号点击在 `mousePressEvent` 中处理，不能延迟到 release：此时原选区尚未被后续鼠标逻辑修改。
普通左键把选区设为点击的完整行，选区从 `{0, line}` 到下一行 `{0, line+1}`，末行用行尾。
仅当原选区恰好覆盖一个完整行时，Shift+点击另一行号按两边起止位置扩展为完整区域，
不把“结束行”再加一次，避免反向选择多包一行。Shift 使用精确匹配，Shift+Ctrl 不进入该路径。
Caret 保持点击前位置，只有选区发生变化。用于选择的左键不发送 `gutterClicked`，因此 Editor
不会在同一次点击中切换断点；折叠按钮仍走独立分支，并把 caret 放到折叠块起始行，避免折叠后
落在隐藏区域。

### 8.8 文本拖拽启动阈值

拖放已有选区时，`shouldStartDrag()` 同时检查 `QApplication::startDragDistance()` 和 `startDragTime()`：位移达到系统拖拽距离，且距 mousePress 的时间也达到系统拖拽延时，才启动 QDrag。仅发生小范围或短时间的鼠标抖动不会启动拖拽，普通点击和选择行为不变。

### 8.9 鼠标拖选启动阈值

普通按住左键拖选由滚动定时器更新选区终点。mousePress 时记录起点前后 glyph 的实际宽度，`doMouseScroll()` 按移动方向选择阈值：向左使用前一个 glyph，向右使用后一个 glyph；水平位移达到对应宽度，或垂直位移达到 `textHeight()` 后才更新选区，未达到时继续等待。该阈值只用于尚未 `selAvail()` 的启动阶段；选区一旦形成，缩小和反向拖动不再受阈值限制，因此可以拖回起点形成空选区。

### 8.10 点击后的光标可见性

`computeCaret()` 更新位置后调用 `showCaret()`，使光标立即进入可见阶段。`showCaret()` 会终止旧的闪烁定时器并重新启动 500ms 周期，而不是沿用上一次隐藏阶段或旧的定时器相位；因此点击定位后无需等待下一次闪烁才看到光标。该判断不使用 `startDragDistance()` 或 `startDragTime()`，非等宽字体不使用统一的 `M` 宽度。QDrag 仍独立使用距离加时间条件。
