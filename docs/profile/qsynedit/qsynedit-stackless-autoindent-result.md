# 无 indents 栈 auto-indent 方案评估结果（已否定，2026-12-31）

## 1. 结论

不实施“从 `SyntaxState` 删除 `indents`/`lastUnindent`/`ancestorsForIf` 并改用缓存 token 反向计算 auto-indent”。保留经 S1–S4 精简后的现有设计：词法器扫 token 时维护精简缩进栈并持久化到行尾 `SyntaxState`，`CppFormatter::calcIndentSpaces` 直接读栈项 O(1) 计算。

## 2. 评估环境与方法

- 基点：本地 `master` 合并 S1–S4 后（`1d36d136`），并叠加去除 token 缓存 200 万软上限的改动（保证 visited 行都能进入常驻缓存）。评估用的无栈代码未合并，已在独立临时 worktree 中测量后丢弃。
- 构建：MinGW 64 位（GCC 8.1）Release（`-O3 -DNDEBUG`）、Qt 5.15.18 静态 64 位；直接运行 Release 可执行文件计时，不在 gdb 下计时，A/B 交替两轮减少机器抖动。
- 大文件输入：`miniaudio.h`（95,845 行）。主对照基准只抽取**行尾状态为 `rsUnknown`（普通代码状态，排除块注释、字符串、宏体、预处理行）**的行，均匀跨文件取 **2000 个位置**，`lineText` 传各位置真实行文本 `trimmed()`（`addIndent=true`）。基线与无栈各自链接自己的 `qsynedit` 静态库、跑同一个探针源码。
- 同时对照了全量 `reparseAll` 中位耗时（15 次采样）。

## 3. 实测数据

### 稳态普通代码 `calcIndentSpaces`（2000 次调用，Token 已预热入常驻缓存）

| 版本 | 冷缓存首轮中位 | 热缓存多轮中位 | 热缓存最快轮 | 与基线结果不一致位置数 / 2000 |
| --- | --- | --- | --- | --- |
| 基线（读 `indents` 栈） | 22.4–26.0 ms | **21.6–23.1 ms** | ~21.1 ms | — |
| 无栈 token 反推（`getLineTokenSnapshot` 正常回填缓存） | 230–232 ms | **72–74 ms** | ~62 ms | **30** |

- 有栈基线重复两轮结果 0 差异；无栈实现自身重复两轮结果也 0 差异（结果确定，但原型规则给出错误结果）。
- 无栈实现的 30 处差异样例（多行函数签名后首列 `{`、`typedef struct`、块内 `}` 等）：例如 `miniaudio.h` 多行函数声明参数列表结束后的 `{` 行，基线给 0，无栈给 24；块内一行 `}` 基线给 8，无栈给 12。
- **归因边界（重要）**：这 30 处差异来自本次手写原型的具体规则缺陷，**不构成“扁平 token 回扫本身无法精确计算 C++ 缩进”的结论**。原型具体错误在：把“上一语句边界后的最后一个控制关键字”近似等同于未闭合控制体头（未严格按语句边界与嵌套括号配对判定归属）、用全局标量 `*Level` 与括号位置拼 inner 上下文在宏残留层级下会选错参考行，并且对所有位置都硬返回数值而没有“规则未覆盖”出口。反例如 IntelliJ `JavaLineIndentProvider` / `JavaLikeLangLineIndentProvider`：打字缩进同样不在每行存缩进栈，而是基于高亮器 `HighlighterIterator` token 游标按嵌套括号跳转与明确语句边界匹配局部规则，匹配不到时返回 `null` 交给格式化器兜底（源码末尾 `return null; /* TO CHECK UNCOVERED CASES */`），因此可做到高准确率——前提是具备连续随机访问 token 游标与格式化兜底链。本次结论否定的是“在 QSynEdit 现有逐行快照接口上重写一套近似反推规则替换 O(1) 栈读取”，不是否定一切 token 驱动缩进方案。

### 全量 `reparseAll`（95,845 行全量词法）

- 基线代表中位 ~104.9 ms（多轮范围 ~93.6–111.2 ms），去掉 C++ 缩进栈维护的无栈词法器代表中位 ~88.6 ms（多轮范围 ~79.8–96.2 ms），全扫约快 12–17%。该收益只体现在全量重解析上，不改变热缩进调用慢约 3 倍的结论。

### 冷缓存/未回填缓存的早期误导数据（记录以免误读）

- 在更早一轮试验中，给 formatter 传了随机行号（大量命中 `miniaudio.h` 头部上百行文档注释块内的示例代码行）且 `lineText` 传空串，并使用了“只读缓存、不在本地分词后回填常驻缓存”的 `TokenProvider`——2000 次调用耗时高达 ~490 ms，还出现了 24 空格差异。后续核实：
  - `LineToken.tokenType` 本身完全正常（`test_document.cpp` 的 `verifyCachedLineEqualsExpected` 已严格断言 `pos/len/tokenType/rainbowAttrIndex/attrName`；那些命中注释内部的行按词法状态本来就是 Comment token）。
  - 494 ms 主要是 `TokenProvider` 跨调用零回填缓存导致的重复现场分词，不是预热缓存后的回扫成本；第 3 节正常回填缓存后的热缓存耗时已降到 72–74 ms。

## 4. 收敛提前引发的既有折叠缝合窗口问题

从 `equals`/`currentStateEquals` 去掉 `indents`/`lastUnindent`/`ancestorsForIf` 后重解析提前收敛，导致 `test_partial_fold_rescan` 失败（Release 出 `(92,91)` 倒置块区间、5 处 partial 与 full 块列表不一致，Debug 触发 `Q_ASSERT(newStack.count() <= oldStackAtL.count())`），另有 8 个测试的 `mReparseCounts` 期望因提前收敛变成更少行数。

经基线同随机种子对照日志确认机理：
- 在 120 行删除 2 行（删掉块 `B` 的闭合 `}`）时，`processFoldsOnLinesDeleted` 保留块 `B` 且不改 `toLine`（`toLine=120 < L`）；
- 基线同一次 `reparseLines(120,121)` 因 `indents` 栈差异继续扫到 **132 行**才收敛（`L=133` 落在 `B` 的新闭合行之后），`B` 在扫描中已正常关闭，恰好避开窗口；
- 去掉 `indents` 后第 **121 行**即收敛（`L=122`），`L` 落在 `B` 的旧 `toLine`(120) 与新闭合行之间：`B` 在初始链 `stack` 和 `newStack` 里仍开着，却被 `oldStackAtL`（按 `toLine >= L`）漏掉，后续按位置错位配对。

另外试过的 `mSyntaxStateLine`（记录状态计算行号并要求收敛行等于当前行号）无效且副作用更大：下方整体平移的 insert/delete 使后续每行重扫前都满足 `mSyntaxStateLine != line`，导致无法收敛一直扫到 EOF，并破坏 `test_delete_lines_reparse_scope`/`test_insert_lines_deferred_reparse` 的范围断言。

## 5. 对后续方向的建议

- 不删除 `indents` 栈；若要优化 syntaxer 内 `if/else` 缩进状态本身，优先做**纯等价、不改栈输出语义**的优化：
  1. syntaxer 内用非共享工作栈跑一行、行末净变化才写回 `mRange.indents`，消除 `foo(x);` 这类平衡行因中间 push/pop 引起的 `QVector` COW detach 与堆分配（未变行继续与前一行隐式共享 `QVector` 数据块，收敛比较也走指针同一快路径）；
  2. `IndentInfo` 由 `size_t lineSeq + 枚举`（16B）改为 `int lineIndex + uint8 type + uint8 keyword`（8B），formatter 直接 `lineText(lineIndex)` 省去 `lineSeq` 映射查询（栈内行号必 `< 当前行`，编辑点之上行号不平移）。
- 已写入 `LineToken.kind`（复用原闲置 `flags` 字节，零尺寸增长）承载 17 个 `LineTokenKind` 角色码，可供 auto-indent 或局部 token 扫描按整数比较快速识别常见符号与控制关键字。
