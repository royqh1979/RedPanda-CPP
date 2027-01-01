# Document 内存与编辑性能探针说明

本文说明 `doc_mem_perf_probe.cpp` 与 `run_doc_mem_perf.py` 的用途、依赖、输入输出和运行方法。配套结果记录在 `qsynedit-document-memory-result.md`。

文件位置（均随测试 resource 管理，但**不注册进 CTest**，不影响 `all-test-targets` 或回归门禁耗时）：

- `libs/qsynedit/test/resources/doc_mem_perf_probe.cpp` — C++ 探针，含 `mem`（内存）与 `perf`（耗时）两种模式；
- `libs/qsynedit/test/resources/run_doc_mem_perf.py` — Python 构建/运行/汇总脚本，对任意多个 git ref 各建临时 detached worktree 和独立 Release 构建目录编译同一探针源码。

不含超长单行场景；默认输入为 `libs/qsynedit/test/resources/miniaudio.h`。

## 1. 测量内容

### `mem` 模式（内存）

命令行：`doc_mem_perf_<tag> mem <输入文件路径>`。

启动 `QApplication` 并先把输入文件按 UTF-8 读成 `QStringList`（去掉行尾 `\r`）后记录一次基线 `PrivateBytes`（`GetProcessMemoryInfo` 的 `PagefileUsage`）和 `WorkingSetSize`。随后：

1. `Document` + `CppSyntaxer` 执行 `setContents(lines)` 并 `lines.clear()`，记录 `loadPrivDelta` / `loadWsDelta` 与 `loadMs`（`setContents` 内含 `reparseAll`，因此此时每行 `mTokens`、语法状态、`mGlyphStartCharList` 和 `lineSeq` 索引均已就绪）；
2. 显式再调一次 `reparseAll()`，记录 `parsePrivDelta` 与 `reparseMs`；
3. 对全部行调用 `computeWrapLayoutForLine(doc, i, syn, glyphCalc, font, 800, true)`（`QFont("Consolas", 10)`），把返回的 `WrapLayout` 全部存入 `std::vector<WrapLayout>` 保留，记录全量布局保留后的 `wrapAllPrivDelta` / `wrapAllWsDelta` 与 `wrapAllMs`。累加 `segmentStartChars.last()` 与 `totalWidth` 写入 `volatile` sink 防死代码消除。随后在保留的全部 `WrapLayout` 上测量 `wrapGlyphXReadMs`：遍历每行 `glyphStartXList` 的全部像素位置元素累加求和（写入 sink），重复 3 次取中位数（ms），用于对比 `glyphStartXList` 紧凑像素数组与 `QVector<int>` 的完整读取成本。

### `perf` 模式（耗时）

命令行：`doc_mem_perf_<tag> perf <输入文件路径>`。单次运行内部各项取重复测量中位数，脚本外层再跑多轮取跨进程中位数：

- `setContentsMs`：7 个新 `Document` 各 `setContents` 一次取中位数（含非 lazy token 与状态解析）；
- `reparseMs`：已装载文档重复 `reparseAll` 5 次取中位数；
- `put1kNoParseMs`：`beginUpdate` 内对第 20000 行做 500 次替换为 `"int value = 123;"` + 500 次改回原文（`parseToEnd=false`），共 1000 次 `putLine` 的总毫秒，5 轮取中位数；
- `put400ParseMs`：200 对 `putLine`（`parseToEnd=true`）在两种文本间切换的总毫秒，5 轮取中位数；
- `brace40EditsMs`：对第 100 行交替 `putLine` 原文+`{` 与原文（`parseToEnd=true`），20 对共 40 次的总毫秒，5 轮取中位数；
- `insDel4kMs`：非批量在文件中部（第 50000 行）`insertLine` 再 `deleteLine`（`parseToEnd=false`）2000 对（含 `mLines` 数组中段搬移），5 轮取中位数；
- `bulkDef20kMs`：`insertLinesDeferred(100, 20000)` 后 `deleteLines(100, 20000, false)`（触发序号位图空洞压缩路径），5 轮取中位数；
- `wrap20kMs`：前 20,000 行 `computeWrapLayoutForLine`（`wordWrap=true`，wrapWidth=800）耗时，5 轮取中位数；
- `glyphFetchOnlyMs`：对全部行各调一次 `doc->getGlyphStartCharList(i)` 并累加 `.size()`（结果写入 `volatile` sink），测按值返回列表接口本身的成本（`QVector<int>` 或 COW `PackedIntList` 浅拷贝），5 轮取中位数；
- `glyphAllMs`：对全部行调用 `doc->getGlyphStartCharList(i)` 并逐元素读取求和累加 `size()`，测全文件取列表+完整读元素的总成本（含旧解包接口的展开成本对比），5 轮取中位数；
- `seqQueryNs`：脚本按各 ref 的 `document.h` 自动设定 `SEQ_LOOKUP_MODE`（有 `isLineSeqExistsNoLock` 时为 2，有旧加锁版 `isLineSeqExists` 时为 1，都无则为 0 输出 `-1.00`）。固定生成 5 万存活 seq 和种子随机无效 seq 共 50 万个目标，查 10 遍算平均单次耗时（ns）：模式 2 在单个 `Document::LockGuard` 内调 `isLineSeqExistsNoLock`（一次加锁，批量纯位测试），模式 1 逐次调加锁版 `isLineSeqExists`（每次含 `QMutex` 加解锁），因此可直接对比“一次加锁批量判活”与“逐次加锁判活”的单位成本差异。

### Python 汇总

- `--refs` 每个 ref 单独建 worktree 和构建目录（避免同进程多次测量互相影响 PrivateBytes），各跑 `--rounds` 轮 `mem`（默认 5 轮，每次新进程）与 `perf`（每轮 1 个进程，内部已取中位数），最终输出各指标跨轮中位数表格。
- 输出为纯文本表格到 stdout；临时 worktree 在结束时通过 `git worktree remove --force` 清理（`--keep-temp` 可保留），`--work-dir` 下的构建目录保留以便重复运行时增量构建。

## 2. 依赖与运行环境

- Windows，Python 3（仅标准库），CMake + Ninja，能构建本仓库 Release 的 MinGW `g++` 与 Qt（Qt5 或 Qt6，探针只用共有接口）。
- 探针链接 `qsynedit`、`Qt::Core`、`Qt::Gui`、`Qt::Widgets` 和系统库 `psapi`。
- 性能对比必须在 **Release**（`-O3 -DNDEBUG`）下直接运行可执行文件，不在 gdb 下计时；各 ref 使用同一 Qt 安装和同一输入文件（默认脚本把候选仓库里的 `miniaudio.h` 路径传给所有 ref 的可执行文件）。
- 跑分阶段避免并发编译、测试或其它重负载任务。`--work-dir` 建议放在 R: 内存盘。

脚本每次都会重新执行一次 `cmake -S/-B` configure（约 1 秒）再构建目标探针，避免上次失败的半成品 `CMakeCache.txt` 导致跳过配置；configure 会从 `--cache-from` 提取 `Qt5_DIR`/`Qt6_DIR` 并推导 `CMAKE_PREFIX_PATH`、`SDCC`、编译器与 Ninja 路径。

## 3. 运行命令

在本机把临时构建放到 R:、复用 `R:/qtc-gate-rel` 的 Qt/编译器配置：

```bash
export PATH="/d/qt/mingw64/bin:/d/qt/mingw64-13.2/bin:$PATH"
python libs/qsynedit/test/resources/run_doc_mem_perf.py \
  --refs 9ecfa64c HEAD \
  --work-dir R:/doc-mem-prof \
  --cache-from R:/qtc-gate-rel \
  --rounds 5 > R:/qtc-tmp/doc_mem_perf.log 2>&1
```

常用参数：

| 参数 | 说明 |
|---|---|
| `--refs` | 要比较的 git ref 列表（默认 `master HEAD`），每个 ref 独立 worktree + 构建目录 |
| `--work-dir` | 临时 worktree 和 Release 构建目录的根目录（必填，建议 R:） |
| `--cache-from` | 提供 `Qt5_DIR`/`Qt6_DIR`、`CMAKE_CXX_COMPILER`、`CMAKE_GENERATOR`、`CMAKE_MAKE_PROGRAM` 的现有构建目录（默认自动在仓库内查找） |
| `--input` | 所有 ref 共读的输入文本（默认仓库内 `miniaudio.h`） |
| `--rounds` | 内存/性能外层次数（默认 5） |
| `--keep-temp` | 保留临时 worktree 便于调试（默认自动清理 worktree，构建目录始终保留在 `--work-dir`） |
