# QSynEdit C++ lineFlags 缩进与 state diff 级联优化结果

记录日期：2027-01-01。

分支：`qsynedit-flag-indent-cache`（从 master `18ce79c4` 切出）。本文数据对应 `LineToken` 不存彩虹索引、state diff 级联行原样保留 `mTokens` 指针的版本。方案与机制细节见 `../../design/qsynedit/qsynedit-design.md` 4.1/4.5，实施与已否定方案记录见 `../../design/qsynedit/history/qsynedit-lineflags-state-diff-indent-design-2027-01-01.md`，测量工具与命令见 `qsynedit-lineflags-indent-tools.md`。

## 1. 改了什么（用户可感知角度）

- 普通 C++ 代码编辑（行尾回车、普通字符输入、块外编辑）的增量重解析级联更快：纯层级平移的级联行直接用行尾层级加本行原始净差得到新行尾状态，不再逐行重扫文本；token 缓存只在文本或词法状态真的变化时失效，级联跳过的行连同已切分的 token 列表原封不动保留。
- C++ auto-indent 去掉语法器内部的 `indents` 缩进栈反查，改用行尾标量层级、`lineFlags` 位标志和已缓存 token 的 `kind` 定位内层 `{`、配对 `(` 和 `else` 对应的 `if`；查找过程用 `lineFlags` 位跳过纯注释/字符串行和普通无关行。
- 彩虹括号颜色不再预存进每个缓存 token（`rainbowAttrIndex` 字段已移除），绘制时由 painter 按行首层级和 `kind` 现场计算；因此级联 diff 行保留的 token 列表无需因彩虹颜色变化而复制或重建。
- `reparseAll` 全量重解析与多行粘贴也比 master 更快，且多行粘贴耗时保持线性增长。

## 2. 测试环境与方法

- Windows 64 位，Qt 5.15 静态库（`D:/qt/qt5-static-64`），MinGW GCC 8.1（`D:/qt/mingw64/bin/g++.exe`），Ninja Release 构建；直接运行 Release 探针可执行文件计时（不挂调试器），运行前移除 `QT_QPA_PLATFORM`。
- 基线（BASE）：master `18ce79c4` 独立 worktree 构建目录；候选（CAND）：本分支工作区构建目录。两边共用同一个 `--root` 输入源码目录读取 `miniaudio.h`（约 9.5 万行）与 `cpp.cpp`，保证词法输入字节完全一致。
- 使用仓库正式脚本 `libs/qsynedit/test/resources/run_auto_indent_lineflags_bench.py` 以 `--rounds 3` 做 3 轮 BASE→CAND 交替执行，表中取 3 轮中位数。比值 `ratio = CAND / BASE`，小于 1 表示 CAND 更快。
- 机器重启后绝对微秒基线会随系统负载漂移，跨批次只看同一轮交替的比值。

## 3. 实测结果

### 3.1 增量 `putLine` 编辑（级联重扫场景，`med_us`）

| 场景 | BASE (µs) | CAND (µs) | ratio | 变化 |
|---|---:|---:|---:|---:|
| `20k_plain`（2 万行切片普通行替换） | 1685.3 | 430.9 | 0.256 | 快 74.4% |
| `20k_open_brace`（插 `if (cond) {`） | 9874.1 | 4090.3 | 0.414 | 快 58.6% |
| `20k_preproc_if`（插 `#if defined(FEATURE)`） | 8665.2 | 3736.8 | 0.431 | 快 56.9% |
| `20k_preproc_else`（插 `#else`） | 1807.8 | 442.9 | 0.245 | 快 75.5% |
| `full_open_brace`（全文切片插 `{`） | 39997.9 | 14454.3 | 0.361 | 快 63.9% |

### 3.2 `reparseAll` 全量重解析与多行粘贴

- `reparseAll`（miniaudio.h）：`99.504 ms → 88.444 ms`，ratio `0.889`（快约 11.1%）。
- 多行粘贴 `setSelText`（`ai=1` 开启 auto-indent，`medTotal_us` 换算 ms）：

| 场景 | BASE (ms) | CAND (ms) | ratio | 变化 |
|---|---:|---:|---:|---:|
| `hash` 连续 `#define` 100 / 800 行 | 0.449 / 2.728 | 0.407 / 2.402 | 0.907 / 0.880 | 快约 9%–12% |
| `code` 普通赋值 100 / 800 行 | 0.421 / 2.636 | 0.387 / 2.302 | 0.920 / 0.873 | 快约 8%–13% |
| `ifelse` 控制结构 100 / 800 行 | 0.368 / 2.465 | 0.310 / 2.169 | 0.842 / 0.880 | 快约 12%–16% |

三组从 100 到 800 行均随 N 近似线性增长（800 行约为 100 行的 6–6.5 倍，含固定编辑器开销底噪），`code`/`ifelse`/`hash` 中间 200/400 行比值均在 `0.789`–`0.920` 区间。

### 3.3 auto-indent 加权平均耗时（单次 `shouldRecalcIndent + calcIndentSpaces`）

| 文件 / 条件 | `pair_us` BASE→CAND | ratio | `calc_us` BASE→CAND | ratio |
|---|---|---:|---|---:|
| miniaudio `warm=0` | 3.113 → 1.967 µs | 0.632 | 1.259 → 0.750 µs | 0.596 |
| miniaudio `warm=1` | 3.278 → 2.175 µs | 0.664 | 1.401 → 0.844 µs | 0.602 |
| cpp.cpp `warm=0` | 1.459 → 1.137 µs | 0.779 | 1.068 → 0.914 µs | 0.856 |
| cpp.cpp `warm=1` | 1.310 → 1.049 µs | 0.801 | 0.917 → 0.871 µs | 0.950 |

加权平均上 miniaudio 的完整 `pair` 快约 34%–37%，cpp.cpp 快约 20%–22%。

`warm=1` 分组 `pair_us` 明细：

| 文件 | 分组 | BASE (µs) | CAND (µs) | ratio |
|---|---|---:|---:|---:|
| miniaudio | `EnterNormal` | 3.248 | 2.340 | 0.720 |
| miniaudio | `Input{` | 3.117 | 2.361 | 0.757 |
| miniaudio | `Input}` | 3.948 | 1.780 | 0.451 |
| miniaudio | `Else` | 1.458 | 0.405 | 0.278 |
| miniaudio | `ParenCont` | 0.637 | 0.489 | 0.768 |
| cpp.cpp | `EnterNormal` | 1.285 | 0.959 | 0.746 |
| cpp.cpp | `Input{` | 1.343 | 5.111 | **3.806（变慢）** |
| cpp.cpp | `Input}` | 1.683 | 0.512 | 0.304 |
| cpp.cpp | `Else` | 1.367 | 0.380 | 0.278 |
| cpp.cpp | `ParenCont` | 0.558 | 0.974 | **1.746（变慢）** |

已知仍慢子组及原因：
- `cpp.cpp` 的 `Input{`（在假想 `{` 输入位置求 auto-indent）：CAND 约 5.1 µs，master 约 1.3 µs。原因是 C++ 源文件 Allman 风格函数体 `{` 的假想输入点所在内层未闭合 `{` 距离较远，CAND 的 `findInnermostOpenBraceLine` 需回扫更多行才能用 `lineFlags`/`braceLevel` 差定位到开 `{`；master 读 `indents` 栈顶 O(1) 拿到锚行但存在锚错行情况。因 `EnterNormal`/`Input}`/`Else` 大幅更快，`cpp.cpp` 加权平均仍比 master 快约 20%–22%。
- `cpp.cpp` 的 `ParenCont`（括号续行）：CAND 约 0.97 µs vs master 约 0.56 µs，绝对差约 0.4 µs/次（权重 400 次采样中占比小，不拉低整体加权收益）。

## 4. 正确性验证

- 全量门禁（Release 与 Debug 分别 `all-test-targets` + `ctest --output-on-failure`）：`Release 与 Debug 均 7/7 套件 100% 通过（日志末尾 `ALL_GATES_PASSED`）。`
- 相对 master，既有测试仅 `test_qsynedit_cpp.cpp` 的 37 行 `mReparseCounts` 期望变小（级联跳过文本重扫导致重扫行数减少），无既有功能断言被删除或放宽；`test_keyword_slice_lookup_variants` 保留全部原输入场景改为断言关键字 token 序列与 `indents.isEmpty()`。
- 新增单测：
  - `TestDocument::test_level_diff_cascade_matches_full_reparse`：覆盖纯层级 diff 行 `mTokens` 指针不变（任意净差，非仅 `%4==0`）及全部字段与全新 `reparseAll` 逐字段一致；4 个随机种子 × 300 步（含批量编辑混合）单步 `putLine`/`insertLine`/`deleteLine`/`moveLine` 后与全新 `reparseAll` 文档比对所有行 `equals` + `lineFlags` 以及已物化 token 缓存的 7 个字段，0 差异。
  - `test_line_state_flags`（10 个 `lineFlags` 位含 `#define` 宏体屏蔽断言）、`test_indent_calc_cache_multiline`、彩虹窗口绘制测试 `test_qsynedit_display` 增补非零 `lineStartNesting` 行裁剪用例（`buildCachedWindowTokens` 现场算的彩虹颜色与逐 token `getState()` 参考颜色完全一致）。

## 5. 与 master 缩进结果的差分说明（`dump` 模式）

两可执行文件对同一 `dump` 输入各输出 46,402 行 TSV（按记录主键去重后 43,423 个唯一键，两边键集合 100% 重合，以下统计按唯一键精确比对）：

- `M` 中 `addIndent=false`（`r2`）：**0 / 4,466 差异（100% 与 master 相同）**。
- `M` 中 `addIndent=true`（`r1`）：**376 / 4,466 差异（91.58% 相同）**。差异集中在 `else`（111/406）和 `else if (c)`（111/406），其次 `}`（37）、`public:`/`case 2:`（各 36）；`""`、`{`、`if (d)`、`for (;;)`、`int z = 1;` 各只有 9/406 差异，`#define X 1` 1/406。
- `K`（真实键入 `{`/`}`/`:`）：6 / 609 差异（99.01% 相同），6 处全部是 `{` 紧跟控制头或跨行注释尾的场景（如 `if (a)\n// comment\n{x = 1;` 中 master 给 `{` 0 缩进，CAND 给 1 tab 块体缩进）。
- `E`（真实在各行尾按 Return）：5 / 203 差异（97.54% 相同），全部是原片段中 0 缩进的 `else`：master 在回车重算时把原行 `else` 改写成 `\telse`（1 tab，比其上方 0 缩进的 `if (a)` 还多一层），CAND 保持原行文本不动并把新插入空行设为该 `else` 行 `leftSpaces + step`（`\t`）。
- `P`（粘贴进 4 种上下文后的整文档文本）：43 / 120 场景文本不同，差异源于 `else`/`}`/`{` 行的 `r1` 缩进差在后续粘贴行上的累积，以及下述锚行定位差异。
- `R`（真实文件抽样约 8,000 点/文件 × 4 种假想输入）：输入为本行 trim 文本时 99.40%（miniaudio）/ 98.37%（cpp.cpp）与 master 相同；假想输入为 `}`/`{`/`else` 时相同率约 94%–99%。

差异根因：master 的 `indents` 栈通过 `lineSeq`（`procBraceOpen` 会复用控制头行或括号的 `lineSeq`）反查开 `{` 行或控制头行首缩进，在 `void f() {\n\tif (q)\n` 这类上下文里会把内层 `{` 或闭 `}` 的缩进锚到外层行（例如 master 在粘贴结果里给内层 `void f() {` 2 tab 缩进，却给其配对闭 `}` 1 tab 缩进；对 `if (a)\nx = 1;\nelse` 原片段给 `else` 1 tab 而它上方的 `if (a)` 为 0 tab）。CAND 按实际 `{` 块位置与 `leftSpaces` 配对（同一 `{` 的开行与闭行缩进一致、`else` 锚到对应 `if` 行 `leftSpaces`），因此在上述锚点场景与 master 数值不同但自洽。硬正确性以全量单测与“增量 vs `reparseAll` 状态/token 逐字段等价”断言为准。
