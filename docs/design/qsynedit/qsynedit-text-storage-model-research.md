# 代码编辑器文本存储模型调研（行模型、扁平流、Piece Tree 与快照体系）

> 文档性质：调研记录。对比编辑器文本存储的几种底层数据体系及其在现代主流编辑器中的真实选型；分析“按行阈值 gap”混合方案的机理与边界。
> 已确认的选型结论（经讨论达成一致）：
> 1. **当前不为 token 缓存问题更换底层文本模型**（不引入 Piece Tree / Rope 重做 QSynEdit 的 `Document`）；
> 2. **当前保留普通行的连续 `QString` 存储**（现代 CPU 缓存对小行块的直接复制/读取友好），行内不做 gap；
> 3. **“行字符数超过阈值才引入行内 gap”作为后续可选优化推迟**，不纳入当前 token 缓存阶段；当前 token 缓存只依赖行文本的 `QString` 快照接口，与这一推迟项解耦。
> 相关文档：
> - 当前执行方案（已实施归档）：[history/qsynedit-token-cache-design-2026-12-31.md](history/qsynedit-token-cache-design-2026-12-31.md)
> - Qt/Scintilla 的词法结果存储与绘制消费机制调研：[qsynedit-token-cache-research.md](qsynedit-token-cache-research.md)

## 1. 四个纯存储模型（不考虑重构/迁移成本）

抽象掉具体项目接口后，文本缓冲底层主要有四类模型：

- **模型 A：按行独立缓冲（行是一等存储单元）**。每行一个独立字符串/字符缓冲；行数组保存各行的指针或行对象；行级派生状态（语法状态、token、字形分段）依附在行上。
- **模型 B：扁平字符流（流是一等存储单元，行只是区间）**。所有字符放在一整块字符数组里，用行首偏移表划分行。分为两小类：
  - B1：无 gap 的纯连续流（`QString`/`std::vector<QChar>` + 行首偏移数组）；
  - B2：带 gap 的流（Scintilla 的 `SplitVector<char>` + `Partitioning`）。
- **模型 C：Piece Table / Piece Tree（多缓冲分片 + 树索引）**。原文本 `original`（只读）与编辑追加文本 `added`（只追加）等缓冲存原始字符；树（如红黑树）的节点是 Piece（引用某缓冲的一段区间，并缓存该区间内的换行位置 `lineStarts`），子树聚合字符总长与换行总数。代表：VS Code `PieceTreeTextBuffer`、Atom `text-buffer`。
- **模型 D：Rope / 不可变分块树 / 不可变行块树**。
  - Rope / SumTree：平衡二叉树（常带子树字符权重/和）挂不可变字符串块，编辑路径复制、未改子树共享（Helix 的 Ropey、Zed 的 SumTree 等）。
  - 不可变行块树：叶子块里存一组完整行字符串，行间树索引；每行在物理上仍是连续字符串，但行间由树组织并支持持久化快照（CodeMirror 6 的 `Text` 属此类）。

## 2. 主流编辑器真实实现对照（附可核查出处）

| 编辑器 / 组件 | 底层文本存储模型 | 行级数据组织 | 证据与出处 |
|---|---|---|---|
| **Scintilla 5.7**（Notepad++、SciTE 等） | B2：字节 `SplitVector<char>` gap 流（`substance`）+ 等长样式字节 gap 流（`style`） | `LineVector`（内部 `Partitioning`）存行首字节偏移，带 `stepLength` 懒平移；`LineState` 等平行数组按行号随结构平移 | 本地源码 `E:\workspaces\sources\scintilla-5.7.0\scintilla\src\CellBuffer.h:92–117`、`CellBuffer.cxx:158–185`；官方发布包 <https://www.scintilla.org/scintilla570.zip> |
| **GNU Emacs** | B2：经典 gap buffer | 行方向通过双向字符扫描；内部维护字符位置与字节位置两套偏移 | <https://github.com/emacs-mirror/emacs/blob/master/src/insdel.c>、<https://github.com/emacs-mirror/emacs/blob/master/src/buffer.c>（参见综述 [Text Editor Data Structures](https://0xkiire.com/text_editor_data_structures(1)/)） |
| **Vim / Neovim** | 按行分块 + B-tree 索引（`memline`），不是连续字节 gap 流 | 行块（内存块 + swap 文件块）内打包行文本，行号寻址 | <https://github.com/vim/vim/blob/master/src/memline.c>；综述 <https://noamlewis.com/blog/2025/12/09/how-fresh-loads-huge-files-fast> |
| **早期 VS Code / Monaco（1.21 之前）** | A：按行对象数组（`ModelLine`） | 行数组本身；实测 35 MB / 1370 万行文件仅 `ModelLine` 对象（每个 40–60B）就占约 600 MB（约原文件 20 倍）而 OOM | VS Code 官方博客 <https://code.visualstudio.com/blogs/2018/03/23/text-buffer-reimplementation> |
| **现代 VS Code / Monaco** | C：`PieceTreeTextBuffer`（多只读/只追加字符串 buffer + 红黑树 Piece 节点；节点存 `bufferIndex/start/length` 与对应 buffer 的 `lineStarts` 区间，子树缓存字符总长与换行数） | 树子树聚合换行数实现 O(log N) 按行/按偏移查找；对上层暴露按行接口 `getLineContent` | 同上官方博客；源码 [`pieceTreeBase.ts`](https://github.com/microsoft/vscode/blob/main/src/vs/editor/common/model/pieceTreeTextBuffer/pieceTreeBase.ts) |
| **Atom** | C：独立 `text-buffer` 包（Piece Table/Piece Tree 系） | 文本缓冲树 + 行索引 | <https://github.com/atom/text-buffer> |
| **Helix / Zed** | D：Rope（Helix 用 Ropey）/ 持久化 SumTree（Zed） | 树子树权重索引偏移与行 | 综述 <https://noamlewis.com/blog/2025/12/09/how-fresh-loads-huge-files-fast> |
| **CodeMirror 6** | D：不可变 `Text` 树（叶子为行块/行片段字符串） | 不可变持久化结构支持廉价快照与撤销状态共享 | CodeMirror System Guide <https://codemirror.net/docs/guide/> |
| **IntelliJ IDEA（2026 主干代码）** | 不可变 `DocumentText` 快照对象：`ImmutableCharSequence chars`（片段可复用/替换）+ 懒加载且不可变的 `DocumentLines` 行偏移索引；`replace()` 返回新对象，`DocumentCore.snapshot()`/`freeze()` 提供锁外不可变快照 | `DocumentLines` 懒构建，靠 Java final 字段安全发布做无锁并发读；支持其 lock-free typing 目标 | [`DocumentImpl.java`](https://github.com/JetBrains/intellij-community/blob/master/platform/core-impl/src/com/intellij/openapi/editor/impl/DocumentImpl.java)、[`DocumentTextImpl.kt`](https://github.com/JetBrains/intellij-community/blob/master/platform/core-impl/src/com/intellij/openapi/editor/impl/DocumentTextImpl.kt) |
| **Qt `QTextDocument` / `QPlainTextEdit`** | 连续 `QString text` + fragment 红黑树 `BlockMap`（段落块区间映射） | 块级 `QTextLayout` 按需布局并缓存 `formats()`；`QPlainTextDocumentLayout` 按块管理高度 | 本地 Qt 5.15.18 提取源码 `E:\workspaces\sources\qt5.15.18-qtext\gui\text\qtextdocument_p.h:218–330`、`widgets/widgets/qplaintextedit.cpp:177–225, 362–429`（详见 `qsynedit-token-cache-research.md` 第 3 节） |

**“主流”结论**：代码编辑器没有单一统一的底层容器。Scintilla/Emacs 式的单块可变 gap 流是传统原生控件流派；VS Code/Monaco 早期用过行对象数组但因其在百万/千万行文件上的内存与分配问题换成了 Piece Tree；近年现代编辑器明显向**不可变/分块文本 + 树索引 + 廉价快照**（Piece Tree、Rope、不可变行块树、不可变 `DocumentText`）收敛，同时 Vim 的行块树、Qt 的块模型说明按行/块组织在工程上依然成立。

## 3. 纯体系优劣对比（忽略重构与迁移成本）

下表只比较数据结构本身的性质（模型 B 以带 gap 的 Scintilla 式流为主，纯连续无 gap 流的差异单独注明）：

| 维度 | A. 按行缓冲模型 | B. 扁平字符流（带 gap） | C. Piece Tree | D. Rope / 不可变行块树 |
|---|---|---|---|---|
| 单行内连续打字/删除 | 行内无 gap 时 O(行内受影响字符数)；行内小块 memcpy 对 cache 友好 | **O(1) 摊销**，单行再长也不搬后面字符 | **O(log N) + 片段追加**：只追加新增字符到缓冲并在树中分片，不搬旧字符 | O(log N) 路径节点分配与重平衡；不搬旧字符 |
| 远距离跳跃编辑（文件头尾交替改） | **互不影响**，各改各行字符串 | gap 来回搬移，最坏每次 O(跳动距离字节数) | **稳定 O(log N)**，无 gap 搬家问题 | 稳定 O(log N) |
| 插入/删除整行对后续行的影响 | `mLines` 行指针数组平移 O(后续行数)（或块化后更低），其他行文本与行内列不变 | `stepLength` 懒平移行首偏移，后续行首不必立即逐个改写 | 只更新树上子树行数/长度聚合，O(log N) | 只更新路径节点权重，O(log N) |
| 全局偏移 ↔ 行号换算 | 行号 O(1) 下标到行，行内 `ch` 直接索引行缓冲；无需全局偏移换算 | 全局位置是标量；行→偏移 O(1)，偏移→行号 O(log N)（`Partitioning` 二分） | 子树权重索引 O(log N)，`getLineContent` 常需跨 Piece 拼接出临时字符串 | 权重索引 O(log N)；行块树取单行通常是 O(log N) 找到所在叶块后取下标 |
| 跨行连续区间视图 | 单行连续；跨行需逐行视图或拼接 | 无 gap 流跨行零拷贝连续；带 gap 流跨 gap 物理两段，连续视图需拷贝或挪 gap | 跨 Piece 区间不连续，拼串产生临时分配 | 跨块区间不连续（行块树若行不跨块则单行始终连续） |
| 元数据内存与分配数 | 每行独立缓冲 + 可能的行对象/状态对象分配，海量短行时内存与分配数膨胀明显 | 最省：文本一个缓冲，行偏移一个整数数组 | 初次加载接近文件大小；编辑后元数据正比于 Piece 节点数（多次编辑后节点增多） | 与块大小相关，块越小树节点越多；不可变节点共享避免重复拷贝文本 |
| 行稳定身份（跨编辑不变 ID） | 可天然携带（如 `lineSeq`），缓存随行绑定 | 行只是位置，无内在 ID，需额外平行 ID 表 | 无内在行 ID（Piece 片段身份不等于逻辑行身份） | 节点 ID 是块身份，逻辑行跨块/合拆时同样无稳定逻辑行 ID |
| 后台无锁快照读（GUI 同时编辑） | **强**：行级 COW `QString` 或不可变缓冲可在短锁内交出独立保活副本 | **弱**：可变 gap 原地重排使裸视图失效，需全程读锁或先拷区间 | **强**（只读/只追加缓冲 + 持久化红黑树可持久快照）；IntelliJ/VS Code 方向正是利用这点 | **强**：不可变节点天然支持持久快照 |
| 词法器读取形态 | 按行喂入；跨行 token 需要专门跨行状态与拼接处理 | 顺流连续读，换行只是普通字符，跨行 token 自然 | 跨 Piece 字符访问经 `CharAt`/块迭代间接层（词法器需适配 `ITextBuffer`） | 跨块字符访问需块迭代器或 rope cursor，常数开销略高 |

### 三条关键机理补充

1. **单点驻留编辑 vs 分散编辑的成本曲线不同**
   - gap 流的优势区间是“光标附近连续输入与删除”（人的普通键盘输入）；一旦操作变成多光标分散输入或首尾交替修改，gap 不断搬家，退化明显。
   - 按行缓冲把文本的物理隔离单位定为“行”，正好让行间操作彼此不搬文本；它的代价只发生在同一超长行内部的修改和跨行增删时的行数组移动上。
2. **COW 行缓冲提供了极便宜的“按行只读快照”**
   - 在 C++ `QString` 这类隐式共享字符串下，按行返回 `QString` 只是引用计数 +1，既给了一整行连续只读内存，又保证后续编辑自动 detach。这个性质让 painter、`getTokenAttr`、后台布局任务和 token 缓存都能以几十纳秒成本拿到锁外安全视图。
   - Piece Tree 的分片树同样能做持久化快照（VS Code 的 `pieceTreeBase.ts` 注释中有 readonly snapshot 支持），但它牺牲了“一行就是一段连续内存”这一性质。
3. **行查询频率远高于随机编辑频率**
   - VS Code 官方博客的实测经验值得直接引用：piece tree 集成后最热的接口不是 `insert/delete/search`，而是 `getLineContent`；piece tree 在 `getLineContent` 上比行数组慢，只是相比绘制/tokenize 的后处理占比很小才被接受（[官方博客](https://code.visualstudio.com/blogs/2018/03/23/text-buffer-reimplementation)）。此外他们还提到非原生实现被迫走 `getLineContent` 产生子串、用完即扔的 GC 浪费。

## 4. 行内 gap 与“按行字符数阈值引入行内 gap”专题分析

本节记录讨论中提出的方案及**推迟到后续阶段**的决定。

### 4.1 混合策略的思想

在按行模型内做折中：

- **普通行（`len <= T`）**：保持纯 `QString mLineText`，无 gap、无间接层。小行文本在现代 CPU L1/L2 缓存内复制/拼接极快，并且 `getLine` 天然 COW 浅拷贝。
- **超长行（`len > T`）**：行内部切换为**行内字符 gap 缓冲**（UTF-16 `QChar` 两段区间 + `part1Length` / `gapLength`），用于吸收该行局部的插入与删除；同时维护一份**惰性连续 `QString` 快照缓存**供所有读取者获取。

### 4.2 若不破坏读路径，需要什么配套机制

单加内部 gap 结构并不能自动带来收益，至少需要三个配套不变式：

1. **读取侧永远物化连续 `QString` 快照，外部接口仍是 `QString`**：
   - 当行处于 gap 模式且文本快照被标记 dirty 时，第一次 `doGetLine`/`getLine` 在持有 Document 锁期间把 gap 两段一次性拷入一个连续 `QString`（两次 `memcpy`，无反复拼接分配），缓存该行并清除 dirty；
   - 之后同一版本的任意多次读取都只是 `QString` COW 浅拷贝（原子引用计数递增）；下一次编辑使缓存失效时，旧读者已持有的 COW 副本仍保活旧 buffer（detach 保护），不会读到被改的字节。
   - 这样 `getLine()` 的接口、后台线程读取方式、以及 token 缓存拿到的 `text` 快照**全部不变**。这是它优于全局可变流的关键点：连续快照是**按版本缓存**的，而不是每次读都现拷。
2. **Document 内部文本读取必须全部收敛到内部接口**：
   - 只要内部某处绕过接口直接读裸文本成员，就可能拿到未物化的旧快照。必须让所有内部取文本路径走统一的内部读取函数（内部做按需物化）。QSynEdit 的 `document.cpp` 当前直接读 `mLines[...]->lineText()` 的点约十余处（`reparseAll`、`putLine`、`getLine`、`getTextStr`、字符/glyph 换算等），规模可控。
3. **必须有字符级增量编辑原语喂数据进 gap**：
   - 如果上层仍然先 `left(ch)`、`mid(ch)` 拼出整行新 `QString` 再调 `putLine(index, const QString&, ...)`，那拼接和堆分配在上层已经完成，Document 里的 gap 完全省不到钱（这也是对全行改 gap 最主要质疑的根因）。
   - 因此要配套 `insertChars(line, ch, text)` / `removeChars(line, ch, len)` 增量原语，直接作用于 `DocumentLine` 的字符串或 gap； undo 记录本身存的就是插入/删除文本片段（`changeText`），与增量原语契合。

### 4.3 阈值、滞回与预期收益边界

- **阈值与防抖**：设进入阈值 `kEnterGapChars`（如 32K UTF-16 码元，约 64 KB）和更低的退出阈值 `kExitGapChars`（如 24K 码元），中间留滞回带，避免行长在阈值附近波动时反复转换表示。初始空槽容量可取行长的一定比例并设上下限（如行长 1/16，限在 1K～64K 码元）。
- **真实收益（诚实评估，不夸大）**：
  - 减少大行编辑时 `left`/`mid`/拼接的三次堆分配与字符复制；把同一批次内多次局部修改合并为**一次连续快照物化**（尤其是多步原语组合、宏编辑、批量插入替换序列）；
  - 纯本地字符写入到 gap 本身接近 O(1)。
- **仍然存在的 O(行长) 步骤**：
  - 只要同步 `SyntaxState` 重解析仍是编辑原语内建步骤（QSynEdit 的设计硬约束），单行重解析需要把本行文本交给 syntaxer，就会在该步触发一次连续快照物化，并重跑本行 syntaxer；
  - 本行 glyph 分段（`mGlyphStartCharList`）和视图侧整行 `WrapLayout` 在文本变化后仍需重建；
  - 因此阈值 gap **不会把 1 MB 长行打字变成端到端 O(1)**，它主要省的是“文本缓冲层的重复分配/复制”。真正要消除长行打字卡顿还得另做增量 glyph/增量布局（本方案不涉及）。
- **与 token 缓存完全解耦**：token 缓存只调用 `doGetLine`/`getLine` 拿 `QString` 文本快照、缓存偏移 `(pos,len)`。将来是否给超长行内部加 gap、gap 何时物化快照，token 缓存代码一行都不用改。

### 4.4 推迟决定与将来启动条件

- **决定**：按讨论结论推迟到后续阶段，**不放进当前 token 缓存执行方案**。当前所有行统一使用纯 `QString`。
- **推迟理由**：当前核心痛点是**只读**查看超长行时绘制和查询每帧重扫 token；只读场景 gap 几乎没有被编辑的机会，现在加 gap 只会增加 Document 内部状态与物化复杂度、增加第一阶段测试面。而 token 缓存的收益在只读长行上完全独立成立。
- **将来重新启动的条件**：若后续 profile 证明在超长行/大段编辑时，行文本的 `left/mid/拼接` 分配与复制（而不是 syntaxer、glyph 分段或 `WrapLayout`）占据主要同步耗时，再单独写“阈值行内 gap + 字符级增量原语”设计稿，带 A/B 基线评审后独立分支实施。

## 5. 若未来要重审底层存储模型，建议的比较框架

本调研支持当前不换底层，但把候选框架留档。若未来因海量行加载内存/时间或编辑期快照问题需要重审底层存储，应在独立分支用同一负载实测以下三候选（不预设 Piece Tree 胜出）：

- **候选 1（行模型内改进）**：保留 `DocumentLine` 与 `QString` 行文本，但把每行 `PSyntaxState`、`mGlyphStartCharList` 等重派生数据改为惰性/按需构建，削减加载期的分配和状态物化。成本最小，保留全部行快照优势。
- **候选 2（不可变行块树，CodeMirror 路线）**：叶子存连续行字符串块，持久化平衡树连接。保留单行连续字符串性质（token 偏移与 `QStringView` 友好），同时获得树级 O(log N) 行增删和结构共享快照。
- **候选 3（Piece Tree）**：多缓冲分片 + 红黑树，主流方案，但要接受逻辑行跨 Piece 与 `getLineContent` 拼串/树查找的成本；若采用，必须配套行内容缓存层。

统一比较指标：百万行短行日志与单长行数据文件两类负载下的**加载耗时、加载峰值 RSS、每行对象/分配开销**；`getLine` 单行查询吞吐（热/冷缓存）；随机位置与顺序输入的编辑延迟；不可变快照获取成本与多线程读吞吐。先把测量场景和数据做扎实，再决定是否动底层存储。
