# QSynEdit 词法结果缓存与长行处理外部调研（Qt RichText / Scintilla）

> 文档性质：调研记录。描述 Qt、Scintilla 现有源码中的真实机制、数据结构和边界条件，供方案评审时对照提问；文中的“启示”小节只列候选方向与取舍依据，不替代实施方案。
> 关联方案稿（已实施归档）：[history/qsynedit-token-cache-design-2026-12-31.md](history/qsynedit-token-cache-design-2026-12-31.md)（第一阶段 token 缓存方案）。

## 1. 调研问题与源码版本

### 1.1 关注的六个问题

围绕“是否/如何把 syntaxer 的 token 分割结果放进 Document，以解决长行 log/数据文件重绘和查询从行首重复切分”的问题，本次调研对照 Qt 与 Scintilla 回答：

1. **词法/着色结果存在哪一层**：文档模型持久持有，还是视图临时持有？
2. **结果的数据形态**：逐 token 对象、偏移列表、每位置样式字节，还是样式 run 区间？是否包含颜色/字体对象本身？
3. **跨行上下文与失效**：跨行注释/字符串状态如何表示，文本或上下文变化后如何传播重算？
4. **绘制时如何消费**：每帧是否重跑词法器；超长单行横向滚动或停在行尾时是否仍扫描行首到可视区？折行布局缓存怎么做？
5. **内存与缓存边界**：大文件全量常驻还是按需/分页驻留？有没有时间或数量预算？
6. **线程与锁**：谁在什么锁下读文本、算词法、测字宽、写缓存？后台任务如何避免读悬垂数据或与 GUI 锁顺序反转？

### 1.2 源码版本与本地位置

- **Qt 5.15.18**：来自本机 `D:\qt\source\qt5.15.18\qtbase-everywhere-opensource-src-5.15.18.zip`（与项目 Qt5 profile 基线同版本系列）。
  - 相关 `.cpp`/`.h` 已提取到 `E:\workspaces\sources\qt5.15.18-qtext\` 下的 `gui/text/` 与 `widgets/widgets/`。下文 Qt 路径相对 `E:\workspaces\sources\qt5.15.18-qtext\`。
- **Scintilla 5.7.0**：官方发布 zip `https://www.scintilla.org/scintilla570.zip`（下载页 <https://www.scintilla.org/ScintillaDownload.html>）。
  - 解压位置：`E:\workspaces\sources\scintilla-5.7.0\scintilla`。下文 Scintilla 路径相对该目录。
  - 注意：Scintilla 5 起词法器（lexers）及通用词法辅助库从主仓库拆分到独立项目 Lexilla，故 Scintilla 主包 `src/` 主要是编辑器核心，`lexlib/` 在 Lexilla 包中。
- **Lexilla 5.5.1**：官方发布 zip `https://www.scintilla.org/lexilla551.zip`（下载页 <https://www.scintilla.org/LexillaDownload.html>）。
  - 解压位置：`E:\workspaces\sources\lexilla-5.5.1\lexilla`。下文 Lexilla 路径相对该目录。
  - 另：Scintilla 主包内也有官方 Qt 平台适配层 `E:\workspaces\sources\scintilla-5.7.0\scintilla\qt\`（本次调研的核心机制均在跨平台无关的 `src/` 与 Lexilla `lexlib/` 中）。

## 2. QSynEdit 对照基准（现状速览）

仅列与调研问题相关的现状事实（详见 `qsynedit-design.md`）：

- **Document 每行存什么**：`DocumentLine` 存 `QString mLineText`、与字体无关的 `mGlyphStartCharList`（glyph 起始字符下标）和 `PSyntaxState mSyntaxState`（行末状态，含 `state` 词法 range、`braceLevel`/`bracketLevel`/`parenthesisLevel`、`blockLevel`、block 事件、`indents` 等）。**不存 token 边界或 token 属性列表**（`libs/qsynedit/qsynedit/document.h:104–128`）。
- **Syntaxer 实例归属**：Document 有一个裸 `mSyntaxer` 专供编辑时 `reparseLines`/`reparseAll` 计算每行 `PSyntaxState`（用 `nextToEol()` 扫到行尾，不取 token 字符串）；每个 `QSynEdit` 视图另有带配色的 `mSyntaxer`；外部点查询用 `createInstance()` 克隆。
- **布局缓存**：视图侧 `mWrapLayouts` 按 `lineSeq` 缓存 `WrapLayout`（`segmentStartChars`、`segmentStartXs`、逐 glyph 像素左缘 `glyphStartXList`、`totalWidth`），已按样式字体精确计算；首次/失效时由 `computeWrapLayoutForLine` 跑一遍 syntaxer 确定 token 的粗斜体样式后逐 glyph 测宽。
- **绘制取 token**：`Editor` 默认设置 `mPaintHighlightTokensPreparer`，painter 走 prepared 路径：`prepareHighlightTokens` 从行首 `while (!eol())` 扫整行，逐 token `getToken()`（新建 `QString`）、括号处 `getState()`（`make_shared` 新建状态对象），再把整行列表交给 `Editor::preparePaintHighlightTokens`，最后只在屏幕窗口内循环绘制。非 prepared 路径则在 `tokenLeft >= tokenClipRight` 提前停，但 `tokenLeft` 从行首累加，横向滚远或停在行尾时仍从行首扫到目标像素位置。
- **点查询**：`getTokenAttr` 每次 `createInstance()` 并从行首扫到 `pos.ch`；`getMatchingBracket` 跨行用 syntaxer 逐 token 扫，匹配不到时扫至文件头/尾。

## 3. Qt 5.15 RichText / Document 机制

### 3.1 文档文本与格式存储

- **连续文本缓冲 + fragment 红黑树**：
  - `QTextDocumentPrivate` 持有连续 `QString text`（`gui/text/qtextdocument_p.h:308`），块边界与格式区间由 `BlockMap blocks`（基于 `QFragmentMap` 的红黑树，见 `qfragmentmap_p.h:61–72, 116–128`）描述。`QFragment` 节点记录 `parent/left/right/color` 和 `size_array`/`size_left_array`（模板参数 `N` 支持多个尺寸域：field 0 为字符位置，field 1 可用于块/对象编号维度），修改文本通过红黑树区间尺寸更新定位 block，不按行存独立 `QString`。
- **格式集中去重，整数索引引用，格式值隐式共享**：
  - `QTextFormatCollection`（`gui/text/qtextformat_p.h:60–100`）持有 `QVector<QTextFormat> formats` 和哈希表 `hashes`；`indexForFormat(const QTextFormat&)` 返回去重后的整数索引，重复格式不会无限复制对象。`QTextCharFormat` 内部是 `QSharedDataPointer<QTextFormatPrivate> d`（`gui/text/qtextformat.h:399`），传值拷贝只是引用计数增减。

### 3.2 `QPlainTextDocumentLayout`：按块懒布局

- **坐标与高度按块/行**：文档高度直接取 `document()->lineCount()`（`widgets/widgets/qplaintextedit.cpp:177–181`），类注释明确它面向纯文本/代码、不处理表格或嵌套 frame（`qplaintextedit.cpp:119–131`）。
- **按需生成 `QTextLine`**：`ensureBlockLayout` 与 `blockBoundingRect` 在 `block.layout()->lineCount() == 0` 时才调 `layoutBlock`（`qplaintextedit.cpp:198–200, 218–225`）。`layoutBlock` 用 `QTextLayout::beginLayout()` + 循环 `createLine()`、`setLineWidth()` + `endLayout()` 创建该块所有行（`qplaintextedit.cpp:362–397`）。
- **宽度变化只清布局**：`relayout()` 遍历所有块调 `clearLayout()` 并把行数设为可见 `1`/隐藏 `0`，重算留给后续按需触发（`qplaintextedit.cpp:274–284`）。`layoutBlock` 内维护最长块宽度 `maximumWidth` 与对应块号 `maximumWidthBlockNumber`；仅当最长块本身变窄时才遍历所有已布局块重找最大宽度（`qplaintextedit.cpp:404–441`）。

### 3.3 `QSyntaxHighlighter`：高亮格式叠层与状态收敛

- **不写入文档文本格式**：`QSyntaxHighlighter` 的格式通过 `layout->setFormats(...)` 写到每个 block 的 `QTextLayout` 额外格式表（`gui/text/qsyntaxhighlighter.cpp:96–157`），`setFormat` 文档注释明确“the document itself remains unmodified”（`qsyntaxhighlighter.cpp:436–439`）；更换高亮器时对各块 `layout()->clearFormats()`（`qsyntaxhighlighter.cpp:338–343`）。
- **平铺缓冲 → 合并区间 → 变化才写回**：
  - `reformatBlock` 先 `formatChanges.fill(QTextCharFormat(), block.length() - 1)` 生成块长平铺数组，再回调子类 `highlightBlock(block.text())`（`qsyntaxhighlighter.cpp:193–206`）。
  - `applyFormatChanges` 把相邻相等的 `QTextCharFormat` 合并为 `QTextLayout::FormatRange { int start; int length; QTextCharFormat format; }`（结构定义见 `gui/text/qtextlayout.h:143–152`），并清除旧的非 preedit 语法 ranges（`qsyntaxhighlighter.cpp:118–151`）。
  - 只有 `formatsChanged == true` 才调用 `layout->setFormats(ranges)` 和 `doc->markContentsDirty`（`qsyntaxhighlighter.cpp:153–156`）。
- **行末状态 `userState` 控制级联范围**：`reformatBlocks` 循环每块前记录 `stateBeforeHighlight = block.userState()`，高亮后只有 `block.userState()` 发生变化才设置 `forceHighlightOfNextBlock = true` 继续处理下一行（`qsyntaxhighlighter.cpp:180–187`）。`userState` 由 `setCurrentBlockState(int)` 写入，默认可用 `QTextBlockUserData`（`setCurrentBlockUserData`）给块挂自定义数据对象——官方文档建议它用于“缓存块解析过程中算出的信息”（`qsyntaxhighlighter.cpp:278–286`）。
- **IME preedit 区间保护**：`applyFormatChanges` 保留 preedit 区之外的既有格式段，并把语法 `FormatRange` 按 `preeditAreaPosition()`/`preeditAreaText().length()` 做位置偏移（跨 preedit 起点的 range 加长），避免语法格式盖住预编辑文本（`qsyntaxhighlighter.cpp:104–147`）。

### 3.4 Qt5 绘制与长行横向裁剪的真实行为

- **`QPlainTextEdit::paintEvent` 流程**（`widgets/widgets/qplaintextedit.cpp:1924–2050`）：
  - 从 `firstVisibleBlock()` 开始按块向后走；块矩形与 `er`（paintEvent 裁剪矩形）无交集则跳过，块底超过视口底部则 `break`（`1961–1972, 2047–2049`）。
  - 每块只收集与该块相交的选区/caret 样式形成临时 `QVector<QTextLayout::FormatRange> selections`（`1984–2030`），然后调 `layout->draw(&painter, offset, selections, er)`（`2032`）。**绘制路径不调用 `QSyntaxHighlighter`、不切 token**，直接消费已挂在 `QTextLayout` 上的 `formats()` 和已建好的 `QTextLine`。
- **`QTextLayout::draw` 只用 `clip` 做纵向裁剪**：内部根据 `clip.y()` 和 `clip.height()` 换算 `clipy`/`clipe`，线性扫 `d->lines` 找出 `[firstLine, lastLine)` 行下标区间（`gui/text/qtextlayout.cpp:1118–1139`），随后对这些行调用 `QTextLine::draw`。没有按 `clip.x()` 跳过行内左侧 item 的步骤。
- **`QTextLine::draw` 遍历该 `QTextLine` 全部 item**（`qtextlayout.cpp:2542–2754`）：
  - 用 `QTextLineItemIterator` 从 `firstItem = eng->findItem(line.from)` 到 `lastItem` 遍历该行包含的所有 item（`gui/text/qtextengine.cpp:4064–4091`）；
  - `next()` 每次都从 `glyphsStart` 到 `glyphsEnd` 循环累加 `glyphs.effectiveAdvance(g)` 得到 `itemWidth`（`qtextengine.cpp:4125–4127`）；
  - 循环里除了 `selection`（选区 overlay 场景）的跳过外，对正常文本**没有按屏幕 x 边界 break/continue 的逻辑**（`qtextlayout.cpp:2579–2583`），而是逐项构造 `QTextItemInt`（`glyphs.mid(...)` 不拷贝 glyph 缓冲，但构造 item/设字体/调 `drawTextItem` 仍逐项发生，见 `qtextlayout.cpp:2684–2734`），最终屏幕外绘制靠 `QPainter` clip 丢弃。
  - 折行关闭时，一条 1 MB 单行就是一个只有 1 条 `QTextLine` 的块，因此横向滚动到深处或停在行尾时，Qt5 这层仍会对该 `QTextLine` 的所有 item 做迭代和宽度累加。Qt 的强项在于“多行块、块级懒布局、格式区间缓存复用”，而非极端单行的横向定位裁剪。

## 4. Scintilla 5.7 / Lexilla 5.5.1 机制

### 4.1 文本、样式、行状态三层分开存

- **文本 gap buffer**：`CellBuffer::substance` 是 `SplitVector<char>`（`src/CellBuffer.h:96`），插入/删除只在 gap 附近移动元素。
- **每字符字节的样式编号 gap 数组**：`CellBuffer::style` 也是 `SplitVector<char>`（`src/CellBuffer.h:97`），每个文本字节对应 1 个样式字节（0–255）。`StyleAt(pos)` 常数时间读取，`GetStyleRange` 批量拷贝（`src/Document.h:535–540`），`SetStyles` / `SetStyleFor` 按区间写入并返回实际变化的范围（`CellBuffer.h:161–163`）。
- **每行词法状态独立数组**：`Document` 的 `perLineData` 包含 `LineState`（`src/Document.cxx:194`、`src/PerLine.h:79–89`），接口为 `GetLineState` / `SetLineState`。词法器用它在任意起始行恢复跨行词法上下文，行末状态与每行样式字节互不混用。
- **样式编号查预建样式表**：绘制时由 `vs.styles[style]` 取得 `Style`（内含预构建的 `Font` 指针、前景/背景色、`monospaceCharacterWidth` 等，`src/PositionCache.cxx:1177–1184`），不在行缓存里存颜色/字体对象副本。

### 4.2 词法接口：输入区间，输出样式段而非 token 对象

- `LexInterface::Colourise(start, end)`（`src/Document.cxx:76–102`）调用 `ILexer5::Lex(start, len, styleStart, pdoc)` 和 `Fold(...)`：
  - 起始样式从已存样式的上一字节 `pdoc->StyleAt(start - 1)` 取得（`Document.cxx:91–93`）；
  - 用 `performingStyle` 布尔位防重入（注释明确说明折叠计算查子行时可能重入触发 styling，`Document.cxx:78–81`）。
- **`LexAccessor` 缓冲读与批量样式写**（`lexlib/LexAccessor.h`）：
  - 文本侧维护 4000 字节滑动窗口 `buf[bufferSize+1]`，`slopSize = 500` 预留在目标位置之前用于回溯（`LexAccessor.h:23–48`）；`operator[](position)` 命中窗口内直接读数组，出窗才 `Fill` 通过 `GetCharRange` 批量拷贝（`LexAccessor.h:46–47, 77–82`）。对 lexer 来说绝大多数字符访问退化为普通内存读。
  - 样式侧维护 `styleBuf[4000]`：lexer 用 `StartSegment(pos)` 记段起点、`ColourTo(pos, attr)` 标定一段结束并写入样式值（`LexAccessor.h:183–204`）。段累计接近 4000 字节时 `Flush()` 一次性调 `pAccess->SetStyles(validLen, styleBuf)`；超 4000 字节的大段直接 `SetStyleFor` 发送（`LexAccessor.h:159–165, 189–202`）。**词法过程中不创建任何 token 字符串对象**。

### 4.3 增量着色推进、时间预算与空闲补全

- **`endStyled` 单调游标**：`Document` 记录已着色边界 `endStyled`，`EnsureStyledTo(pos)` 仅当 `pos > endStyled` 时从 `LineStartPosition(GetEndStyled())`（行首对齐）开始 `Colourise` 并推进 `endStyled`（`src/Document.cxx:2652–2666`），同时递增 `styleClock`（用于视图缓存版本识别）。
- **交互预算（5 ms / 20 ms）与平滑耗时估计**：
  - `PositionAfterMaxStyling(posMax, scrolling)`：滚动中预算 **0.005 s**，非滚动 **0.02 s**；按 `pdoc->durationStyleOneByte`（指数平滑，α=0.25，单位字节预计耗时初值 1 µs、钳在 0.1–10 µs，`src/Document.cxx:117–151`）估算本次可着色的字节数，并夹在 `[0x200, 0x20000]` 字节之间（`src/Editor.cxx:5394–5411`）。
  - `StyleAreaBounded`：如果视口末尾超出预算边界，先着色预算内的范围，剩余部分交给 idle 任务（`IdleStyling`），在 `IdleStyle()` 中继续按时间预算分片推进直到追完（`src/Editor.cxx:5413–5452`）。
  - `StyleToPositionInView`：着色到目标位置 `pos` 后，比较着色前后 `StyleIndexAt(pos-1)`；若样式变了（可能是行首开启了多行注释/字符串），说明窗口内视觉样式可能被改变，立刻把着色范围扩到整个窗口末尾并 `DiscardOverdraw()` 丢弃缓存位图（`src/Editor.cxx:5378–5391`）。

### 4.4 括号匹配和词操作直接读样式表/字符类，不调词法器

- **`BraceMatch`**（`src/Document.cxx:3059–3090`）：
  - 起始位置字符若不是 `()[]{}<>` 则返回 `-1`；记下 `styBrace = StyleIndexAt(position)`；
  - 按开/闭方向逐字符步进，仅当当前字符是目标开/闭括号且 `(position > GetEndStyled()) || StyleIndexAt(position) == styBrace` 时更新嵌套深度（`position > GetEndStyled()` 表示尚未着色的区域）。
  - 结果：字符串、注释里样式号不同的括号自动被过滤；全程没有任何 lexer 调用，也不依赖特殊 token 列表，只依赖已存样式字节和简单的未着色区策略。
- 词边界判断（`IsWordStartAt` / `IsWordEndAt`）基于 `CharClassify` 字符分类表直接判断字符，不重跑 syntaxer。

### 4.5 `LineLayout`、`LineLayoutCache` 与分级有效性

- **`LineLayout`（行级布局缓存对象，`src/PositionCache.h:82–138`）**：
  - 持有自己分配的一块 `chars[]`、`styles[]` 和位置数组（`Resize` 按容量只增分配，`src/PositionCache.cxx:129–141`），因此可以把文本和样式从 Document 批量拷进来后在锁外反复使用。
  - 包含 `numCharsInLine`、`numCharsBeforeEOL`、`lineStarts`（word-wrap 子行起始下标数组）、`lines`、以及彩虹/折叠/括号高亮用的临时状态；括号配对高亮信息也存在每行固定小数组 `bracePreviousStyles[2]` 中。
- **位置数组编码 `XPositions`**（`src/PositionCache.h:54–78`、`src/PositionCache.cxx:108–114`）：
  - 每个元素用 `float`（`XWidth`）存“相对于期望平均字宽×下标”的偏移量 `positions[i]`，读绝对位置时算 `positions[index] + characterWidthMean * index`。
  - 动机：直接存 1 MB 行长行末的绝对像素 x 时，单精度浮点尾数（约 7 位十进制）在较大数值处会丢整数像素精度；存偏移后同量级精度大幅提升，且仍只占 4 字节/字符。读区间跨度 `Span(end, start)` 用两端 `GetPosition` 差值。
- **缓存驻留策略 `LineLayoutCache`**（`src/PositionCache.h:170–203`、`src/PositionCache.cxx:549–695`）：
  - 4 档 `LineCache`：
    - `None`：缓存为空，每次返回新 `shared_ptr<LineLayout>`；
    - `Caret`：只 1 条槽位（`EntryForLine` 恒 0），服务光标行；
    - `Page`：槽位数约为对齐后的一屏行数，普通行按 `1 + line % (cache.size() - 1)` 定位，slot 0 专门留给光标行（切换光标行时把原 slot 0 换到它自己的哈希槽或顶替同槽项，`PositionCache.cxx:648–671`）；
    - `Document`：按文档行数分配，每行一个槽位。
  - `styleClock` 不一致时把所有缓存项降为 `checkTextAndStyle`（`PositionCache.cxx:642–645`）；`Invalidate(ValidLevel)` 取 `std::min` 单调降低有效性（`PositionCache.cxx:162–164`）。
  - **分级有效性与惰性核验**：有效性枚举为 `invalid < checkTextAndStyle < positions < lines`（`PositionCache.h:94–95`）。`LayoutLine` 在 `checkTextAndStyle` 级先对比行长度，再逐元素比对 `chars`（考虑 `caseForce` 大小写变换）和 `styles`；若全部相同，则不重建布局，只把 `validity` 升回更高级别（`src/EditView.cxx:462–480`）。
- **瞬态括号高亮用后恢复**：绘制循环里 `ll->SetBracesHighlight(...)` 临时修改缓存里的 styles，画完该行立刻 `ll->RestoreBracesHighlight(...)` 还原（`src/EditView.cxx:2608–2610, 2624–2625`），以免临时高亮泄漏进后续缓存帧。

### 4.6 长行分段测宽、并行测量与字宽缓存

- **`BreakFinder` 长行切段**（`src/PositionCache.h:259–296`）：
  - `TextSegment { int start; int length; const Representation* representation; }` 只存行内整数偏移和可选表示指针，不存字符串。
  - 长样式 run（> `lengthStartSubdivision = 300`）在空白或标点处再细分为不超过 `lengthEachSubdivision = 100` 字节的段，避免单个超长 run 阻碍并行和局部裁剪。
- **`LayoutSegments` 与并行测量**（`src/EditView.cxx:380–425, 553–573`、`src/RunThreads.h`）：
  - 先检查 `surface->SupportsFeature(Supports::ThreadSafeMeasureWidths)` 以及需要线程数（`bytesPerLayoutThread = 1000`，`src/EditView.h:88`），不满足就单线程跑；
  - 多线程时通过 `RunThreads`（`std::async(std::launch::async, ...)`）启动 N 个线程，用 `std::atomic<uint32_t> nextIndex` 的 `fetch_add` 动态领取 segment 下标（动态负载均衡，谁快谁多拿）；
  - worker 只写自己 segment 对应的相对宽度/位置槽位 `ll->PositionsFor(ts.start)`；所有 worker `future.get()` 汇合后，主线程统一 `ll->CalculatePositions(...)` 顺序累加出绝对位置和展开 Tab（Tab 宽度依赖绝对 x）。
- **绘制时的屏幕相交过滤**：`DrawForeground` 里对每个 `ts` 直接 `ll->Span(ts.start, ts.end()).Offset(horizontalOffset)` 得像素区间，并 `if (rcLine.Intersects(horizontal))` 判断与当前行可视矩形相交才往下画（`src/EditView.cxx:2170–2178`）。
- **`PositionCache` 短串字宽缓存**（`src/PositionCache.cxx:1046–1230`）：
  - 固定大小 `pces`（默认 `positionCacheDefaultSize = 0x400`，约 1024 项，可按 API 调整）存 `(styleNumber, unicode, len, clock)` 与逐字符 `XYPOSITION` 宽度数组；
  - 只缓存长度 `< 40` 字节的短串（注释：避免只出现一次的长注释把缓存冲掉，`PositionCache.cxx:1190–1194`）；**两路组相联探测**（`hash % size` 与 `(hash*37) % size`），未命中时替换两者中较旧的项，clock 达上限整体重置；
  - 等宽 ASCII 且样式 `monospaceASCII` 为真时直接按固定字宽算出所有位置，不进哈希缓存也不问字体引擎（`PositionCache.cxx:1180–1188`）；
  - 自带 `std::mutex`，由参数 `needsLocking` 决定是否加锁（单线程路径传 false 避免锁开销，`PositionCache.cxx:1199–1202, 1224–1227`）。

### 4.7 多线程折行预处理与缓存锁分工（`Editor::WrapBlock`）

`src/Editor.cxx:1560–1610` 展示了它怎样组织后台/并行预处理：

- 计算本次折行范围行数，限制线程数并同样检查 `ThreadSafeMeasureWidths`（`Editor.cxx:1562–1571`）。
- 定义 `SignificantLines { lineCaret, lineTop, linesOnScreen, llcLevel }` 并调 `LineMayCache(lineNumber)` 判断一行是否值得进入常驻布局缓存（主要是光标行、视口顶部/屏内行，`src/PositionCache.h:170–176`）。**大量不会被再次查看的行不进常驻缓存**。
- 每个 worker 线程创建一个 `llTemporary`（`make_shared<LineLayout>`）反复复用：非 `SignificantLines` 行直接用临时对象计算，不往缓存里写，也不反复分配内存（`Editor.cxx:1592–1606`）。
- 对要取/写常驻缓存 `view.llc` 的操作，用一个**专用短临界区 `std::mutex mutexRetrieve`** 保护（`std::lock_guard<std::mutex> guard(mutexRetrieve)` 包住 `RetrieveLineLayout` 即释放），其余文本读取、折行计算、测宽都在锁外执行（`Editor.cxx:1587–1606`）。

### 4.8 行起始位置分区 `Partitioning` 的惰性平移

`src/Partitioning.h` 用于存有序区间边界（典型为行首字节位置）：

- 底层用 `SplitVector<T> body`（带 gap 的数组），并且维护一个惰性步长区间：`stepPartition` 和 `stepLength`。
- 插入文本导致 `partitionInsert` 之后的所有行首偏移都加上 `delta` 时，不立刻遍历全数组相加，只更新 `stepPartition`/`stepLength`（若插入点离已有 step 范围很近则局部移动 step，否则平移 step 起点），摊销为 O(1)（`Partitioning.h:130–151`）。
- 读取 `PositionFromPartition` 时若 `partition > stepPartition` 现场加 `stepLength`；二分 `PartitionFromPosition(pos)` 在中间值大于 step 时也现场加 `stepLength` 再比较（`Partitioning.h:163–196`）。连续编辑时只有真正访问到对应分区才逐步落实累加。

## 5. 横向对比

| 维度 | QSynEdit 现状 | Qt 5.15 RichText / PlainText | Scintilla 5.7 |
|---|---|---|---|
| 文本存储 | 每行独立 `QString` + `lineSeq` | 连续 `QString` + 红黑树 fragment 块映射 | `SplitVector<char>` gap buffer（字节偏移） |
| 词法/样式持久结果 | 每行 `PSyntaxState`（行末状态），无 token/样式表 | `QTextLayout::formats()` 上存 `FormatRange`（每块区间列表） | `CellBuffer::style` 每字节样式编号 gap 数组 + 每行 `LineState` |
| 词法器输出形式 | `next()` 游标式逐 token 产出，消费者 `getToken()` 得新 `QString` | `highlightBlock(text)` 回调里 `setFormat(start,len)` 写平铺格式缓冲 | `ILexer::Lex` + `ColourTo` 写 4 KB 样式缓冲批量 `SetStyles` |
| 颜色/字体存放 | 视图 `mSyntaxer` 的 `TokenAttribute`（含配色） | `QTextFormatCollection` 去重格式表 + `QSharedDataPointer` | `ViewStyle::styles[style]` 预建样式表 |
| 跨行状态收敛 | `reparseLines` 比较 `SyntaxState::equals` 提前停 | `block.userState()` 变化才继续下一行 | `EnsureStyledTo` 从 `endStyled` 行首继续；UI 层检查末尾样式字节是否变化决定扩窗 |
| 绘制时是否跑词法器 | **每帧跑**（prepared 扫整行；非 prepared 扫到右裁剪位置） | **不跑**（消费块上已存 `formats()`） | **不跑**（消费 `LineLayout` 拷贝的 `styles[]`） |
| 可视裁剪粒度 | 非 prepared 按像素右缘 break 但 `tokenLeft` 从 0 累加；prepared 连 break 都没有 | `QTextLayout::draw` 按 Y 裁 `QTextLine`，行内遍历全部 item | `BreakFinder` + `ll->Span` 按像素区间 `Intersects` 跳过屏幕外段 |
| 布局缓存 | `WrapLayout` 按 `lineSeq` 全文档键控，像素 x 列表 | 每 `QTextBlock` 挂 `QTextLayout`（懒创建行），宽度失效清布局 | `LineLayoutCache` 可选 None/Caret/Page/Document 四档驻留，`shared_ptr` |
| 大文件交互预算 | 重解析同步收敛；`WrapLayoutJob` 后台补全布局 | `QPlainTextEdit` 高亮 `reformatBlocks` 同步跑至收敛；初始全量延迟 singleShot | 词法着色本身有 5/20 ms 时间预算 + idle 补全 |
| 括号匹配 | `getMatchingBracket` 起 syntaxer 逐 token 跨行扫 | 由调用方查字符/文档接口 | 字符 + 相同样式字节比对，不调 lexer |

## 6. 对 QSynEdit 的启示与不适配边界（供讨论）

以下分三类列出，便于逐项讨论取舍，不作为已确认决定。

### 6.1 与第一阶段 token 缓存方案一致或可直接吸收的做法

1. **缓存词法事实，样式表在消费侧查**
   - 对应 Qt 的 `FormatRange`（存区间+格式引用）和 Scintilla 的样式编号 → `ViewStyle::styles[]`。
   - 映射到 QSynEdit 即 `LineToken` 存 `attrSlot`（细粒度属性槽位）和彩虹色层级下标（0..3），不存 `PTokenAttribute` 或颜色值；配色/粗斜体样式/彩虹开关变化不使 token 缓存失效。
2. **缓存挂在行生命周期上，对象不可变、读取方持 `shared_ptr`**
   - 对应 Qt `QTextBlockUserData` 挂块缓存的思路和 Scintilla `shared_ptr<LineLayout>` 的所有权传递。
   - QSynEdit 的 `PDocumentLine` 本身就是 `shared_ptr<DocumentLine>`，在其上挂不可变 token 列表天然支持“读者拿快照、写者换指针”，不需要读者长时间占锁。
3. **瞬态高亮不污染缓存**
   - Scintilla 用“画完恢复”保证这一点，说明它是真实踩过的坑；QSynEdit 若让缓存不可变、preparer 只改窗口内新建的 token 包装副本（或结果叠加表），就从结构上避免了忘记恢复导致缓存污染的可能。
4. **零字符串物化的扫描循环**
   - Scintilla 的 `ColourTo` 直接写段区间与样式字节，证明切分结果本身足以服务绘制；QSynEdit 构建缓存时也应走 `getTokenPos/getTokenLen` 与轻量元数据接口，不在构建循环里调 `getToken()` 或 `getState()`（两者都会分配堆内存）。
   - 但 `LexAccessor` 的 4 KB 文本滑窗本身对 QSynEdit **没有额外收益**：它是为解决跨 `IDocument` 虚接口随机读字符的开销而设，而 QSynEdit syntaxer 在行内已经持有连续 `QString` 裸指针顺序读，套滑窗反而多一次拷贝。

### 6.2 值得作为后续独立议题考虑的机制（不建议混进第一阶段 token 缓存本体）

1. **Scintilla 的缓存驻留分级与“非重要行临时对象复用”**
   - 若未来长行/大文件 `WrapLayout` 或 token 缓存驻留内存成为问题，可以参考 `LineCache::Page` / `Caret` 的优先级（光标行、视口行优先常驻，其它行用临时对象算完即弃），替代按 `lineSeq` 全文档无上限键控。当前第一阶段先用“惰性构建 + token 数软上限”已足够简单。
2. **Scintilla 的短串字宽缓存 `PositionCache`**
   - 针对 CSV/log 大量重复的短字段（如固定宽度前缀、数字、常见标识符），按 `(attrSlot, 样式字体版本, text)` 缓存 `<40` 字节的测量宽度能省大量 `horizontalAdvance` 调用，加速 `WrapLayout` 的**首次冷构建**。这优化的是布局测宽阶段，与 token 缓存正交，适合单独 profile 立项。
3. **`BreakFinder` 长 run 细分与多线程测量**
   - 对 MB 级单行，把长 run 在标点/空白处切成百字节级小段后可以局部跳过屏外段、甚至并行测宽。但 Scintilla 明确依赖平台 `ThreadSafeMeasureWidths` 能力开关；Qt 的 `QFontMetrics` 跨线程测量在不同平台（尤其 Windows DirectWrite/GDI 与 Linux FreeType）下线程安全性需先验证，不适合未经基线验证直接并行化。
4. **`Partitioning` 的 `stepLength` 惰性范围平移**
   - 对“插入一行导致后续几万行坐标统一加 delta”的场景，把逐行偏移更新变成记录一个懒 delta、查询时现场相加，能降低大批量行平移的维护成本。不过 QSynEdit 已有 `RowIndex` 树和 `lineSeq` 映射，是否需要在其他位置引入这类懒偏移需结合具体热点看。

### 6.3 明确不适配或不建议照搬的机制

1. **不照搬 Scintilla 的未着色区“先画默认色、idle 补色”到 Document 的 `SyntaxState`**
   - Scintilla 能这么做是因为 `endStyled` 之外只是颜色暂时不对，字符位置/样式字节可随时重算且它的缩进不依赖高亮状态；而 QSynEdit 的 `SyntaxState` 同时承载 `blockLevel`、括号嵌套、自动缩进栈 `indents` 等编辑决策依据。若允许编辑后状态未收敛就先返回给编辑命令，会破坏缩进、拆行和折叠正确性。
   - 所以 QSynEdit 必须维持 `reparseLines` 同步收敛 `SyntaxState` 的契约；token 缓存本身只是它的派生加速层，未命中时当次切分即可，不需要“先给假 token/假颜色”。
2. **不把 Scintilla 的每字节 `style[]` 当作唯一缓存替代 `LineToken` 列表**
   - `style[]` 只能回答“这个位置是什么样式角色”，回答不了 token 边界（`pos, len`）、精确 token 类型（`isRawStringEnd` 需要区分同为 String 属性的 `TokenId` 细分）以及词边界。QSynEdit 的 `getTokenAttr`、补全和表达式提取确实需要边界；16B/token 比 1B/字符略大，但仍比每 token `QString` 小一个数量级，换来的是查询和匹配都不再碰 syntaxer。
3. **不用 `BraceMatch` 的“相同样式号”策略直接替换 QSynEdit 现有括号匹配语义而不验证**
   - Scintilla 判断括号是否在代码区靠的是“与起始括号样式字节相等”（粗略有效，例如在普通字符串与 raw string 或不同高亮属性样式号不同也能避开，但两个相邻代码段样式号相同即可比）。QSynEdit 现有 `getMatchingBracket` 是按 `tokenType` 排除 String/Character/Comment 并支持 `<>` 等 4 类括号（`qsynedit.cpp:911`），若改走缓存，应保持现有过滤语义而不是换一套更松的样式相等判定。
4. **不采用 Qt 的“全行/全块先展开 `FormatRange` 再交绘制”来处理超长行，也不学 `QTextLine` 行内不横向跳过的遍历**
   - `QSyntaxHighlighter` 每块 `block.length()` 的 `formatChanges` 平铺 `QTextCharFormat` 对 MB 级单行代价很高（每元素是一个带 `QSharedDataPointer` 的 64B 级对象）；`QTextLine` 每帧遍历所有 item 累加宽度的问题在 11.2（本调研 3.4 节）已用源码证实。
   - QSynEdit 要真正解决长行每帧从行首扫的问题，关键是**二分跳过非可视前缀**并**直接用 `glyphStartXList` 拿 token 起始像素 x**，而不只是把每帧的 syntaxer 循环换成每帧的 `FormatRange`/全量 token 遍历。
5. **不为了拆锁而引入多把嵌套锁**
   - Scintilla 用独立 `mutexRetrieve` 是因为它的布局缓存在独立 map 里。QSynEdit 的 token 缓存若挂在 `DocumentLine` 上，文本 `mLineText` 也在同一行对象上、同由 `mMutex` 保护，那么“一次短锁内同时浅拷 `QString` + 拷 `shared_ptr` token 列表”只需要一把已有的锁、几十纳秒即可同时保证版本一致和生命周期安全；锁外再做所有扫描与消费。这比“先放 `mMutex` 再抢 `mTokenCacheMutex`”的两段式取快照更不容易出现版本错配，也不会引入锁顺序问题。若未来缓存变成独立哈希表结构再考虑独立小锁。
