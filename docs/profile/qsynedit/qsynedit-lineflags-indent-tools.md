# C++ lineFlags 缩进与 state diff 级联基准工具说明

本文说明 `qsynedit-lineflags-indent-result.md` 所用基准与差分工具的源码、依赖、输入输出和运行命令。配套文件存放在 `libs/qsynedit/test/resources/`（随 `copy_test_qsynedit_resources` 复制到构建目录 `libs/qsynedit/resources/`）：

- `auto_indent_lineflags_bench.cpp` — 单一 C++ 探针，内含性能 `bench` 模式和缩进结果差分 `dump` 模式；
- `run_auto_indent_lineflags_bench.py` — Python 运行脚本，负责临时注册/构建探针目标、按轮次交替执行 BASE/CAND 并汇总中位数与比值。

两者均为**手动按需运行**的独立工具，**不注册进 CTest**，不给 `all-test-targets` 或正常回归门禁增加任何计时开销；不含超长单行场景，也不用超长行拖慢门禁。临时结果日志请写到 R: 专用临时目录，不要提交进仓库。

## 1. 用途与测量内容

### `bench` 模式（性能）

直接运行 Release 探针可执行文件，参数形式为 `auto_indent_lineflags_bench bench [root]`。`root` 指向提供输入文本的源码目录，探针读取 `<root>/libs/qsynedit/test/resources/miniaudio.h`（约 9.5 万行真实 C 头文件）和 `<root>/libs/qsynedit/qsynedit/syntaxer/cpp.cpp` 两个真实文件作为词法输入（只按文本读入，不链接被测语法器源码文件）。

输出指标行：

- **`AI_AVG` / `AI_AVG_WEIGHTED`（单次 auto-indent 平均耗时）**：在文件上先按固定种子采样 5 组位置（`EnterNormal` 普通代码行上限 2000、`Input}` 上限 800、`Input{` 上限 600、`Else` 上限 500、`ParenCont` 括号续行上限 400）。每组 9 轮（前 3 轮预热），每行测一对 `shouldRecalcIndent + calcIndentSpaces`（计入 `pair_us`）和单独一次 `calcIndentSpaces`（计入 `calc_us`）；`AI_AVG` 给各组 9 轮均值的中位数，`AI_AVG_WEIGHTED` 给各组总调用量加权的平均耗时（脚本只把 `warm=1` 分组放进汇总表，加权均值 warm=0/1 都汇总）。每组分 `warm=0`（未预热 token 缓存）和 `warm=1`（预先对全文件调一次 `getLineTokenSnapshot` 建缓存）两种条件分别打印。
- **`REPARSE_ALL`**：对两个文件分别新建编辑器装载内容后，测 `document()->reparseAll()` 全量重解析耗时，15 次取中位数，输出 `median_us`（脚本汇总 `miniaudio` 项为 `REPARSE_ALL_miniaudio_ms`）。`runBenchAll` 后面固定接着 `runPutlineBench`。
- **`PASTE_SCALE`**：多行 `setSelText` 粘贴到固定上下文 `void target() {\n    int base = 0;\n}` 的 `}` 行行首，内容分三组（`hash<N>` 连续 `#define`、`code<N>` 普通赋值行、`ifelse<N>` 6 行循环的 `if`/`x=1;`/`else`/`y=2;`/`int k=3;`/`z=4;`），行数 `N ∈ {100, 200, 400, 800}`；`hash` 额外测 `ai=0` 对照底噪，其余只测 `ai=1`。每场景 9 次取总耗时中位数 `medTotal_us`。
- **`PUT_BENCH`（增量 `putLine` 编辑重扫）**：纯 `Document`（不挂 `QSynEdit` 视图）装载前 20,000 行切片（另有一组全文 `miniaudio.h` 切片），取固定种子伪随机 12 个位置保存原文，每组 7 轮计时、每次把目标行替换成 payload 再改回原文，按 24 次 `putLine` 均值计单次微秒，取 7 轮中位数 `med_us` 与最小值 `min_us`。5 个场景：`20k_plain`（普通代码行替换）、`20k_open_brace`（插 `if (cond) {`）、`20k_preproc_if`（插 `#if defined(FEATURE)`）、`20k_preproc_else`（插 `#else`）、`full_open_brace`（全文切片插 `if (cond) {`）。

### `dump` 模式（缩进结果差分）

命令行形式：`auto_indent_lineflags_bench dump <outPath> <root>`。输出 UTF-8 TSV 行，用于和 master 基线可执行文件逐项比对：

- `M`：32 段合成 C++ 片段（另含每行加 4 前导空格的变体）× 每行前位置 × 12 个假想输入文本（`""`、`}`、`{`、`else`、`else if (c)`、`if (d)`、`for (;;)`、`int z = 1;`、`public:`、`case 2:`、`#define X 1` 等），直接调 `calcIndentSpaces` 记录 `(addIndent=1, addIndent=0)` 两组值；
- `P`：32 段合成片段粘贴进 4 种上下文（空、`void f() {`、含 `\tif (q)` 的函数、含 `\t` 行）后的完整文档文本（base64）；
- `E`：在合成片段各行尾真实按 `Return` 键后的文档文本（base64）；
- `K`：在合成片段各行行首真实按 `{`、`}`、`:` 键后的文档文本（base64）；
- `R`：`miniaudio.h` 与 `cpp.cpp` 真实代码行按固定种子抽样约 8000 点/文件，分别用本行 trim 文本、`}`、`{`、`else` 作假想输入的 `calcIndentSpaces` 结果值。

差分注意：master 的 `indents` 栈通过 `lineSeq`（`procBraceOpen` 会复用控制头行或括号的 `lineSeq`）反查行首缩进，在部分行上会解析到邻近非 `{` 行；新实现按真实 token/`blockEvents` 定位 `{` 行。因此 `M`/`R` 差分里 `else`/`else if`/`}` 等输入的差异包含 master 旧取值怪癖与本实现合理差异，不能简单把“与 master 100% 相同”当验收线；硬正确性以 `test-qsynedit` 全量测试和增量 vs `reparseAll` 状态等价断言为准。

## 2. 依赖与运行环境

- Python 3（只用标准库 `argparse`/`os`/`pathlib`/`statistics`/`subprocess`/`sys`）。
- 已用 CMake 配置好的 Qt 构建目录（测性能必须用 **Release** 构建，如 `-G Ninja -DCMAKE_BUILD_TYPE=Release`）。A/B 对比时基线构建目录需配置自固定基线 commit 的源码树（如 detached git worktree），候选构建目录配置自被测分支工作区。
- 运行前 `PATH` 前置匹配构建的 64 位 MinGW `bin`（如 `D:/qt/mingw64/bin` 与 `D:/qt/mingw64-13.2/bin`），确保探针 exe 能解析 MinGW 运行库依赖。脚本会移除 `QT_QPA_PLATFORM`（Windows 桌面直接用原生平台插件，不设 offscreen）。
- 计时必须直接运行 Release 探针 exe（脚本内部用 `subprocess.check_output` 直接调用），**不在 gdb 下计时**；A/B 每轮按 BASE→CAND 顺序交替运行，跑分期间避免并发编译、测试或其它重负载任务，否则基线与候选都会被拖慢（比值仍可能一致，但绝对微秒数不可跨负载条件混比）。
- 基线可执行文件需编译自固定基线源码，**输入文本通过同一个 `--root` 参数同时传给 BASE 和 CAND**（脚本默认取候选仓库根目录作为共同 `--root`），保证两边读到的 `miniaudio.h`/`cpp.cpp` 文本字节完全一致，不因为 `cpp.cpp` 在分支上被改而读到不同输入。

## 3. 脚本参数、流程与输出

脚本参数：

| 参数 | 必填 | 说明 |
|---|---|---|
| `--build-dir` | 是 | 候选已配置 CMake 构建目录（Release） |
| `--repo-root` | 否 | 候选仓库源码根；默认从脚本位置向上找含 `RedPanda` 的 `CMakeLists.txt` 自动探测 |
| `--baseline-build-dir` | 否 | 基线已配置 CMake 构建目录；给了则进入 A/B 交替模式 |
| `--baseline-repo-root` | 条件必填 | 基线源码根（`--baseline-build-dir` 指定时必填，供 cmake 配置基线源码） |
| `--root` | 否 | 输入 `miniaudio.h`/`cpp.cpp` 所在源码根，BASE 和 CAND 共用；默认取候选 `--repo-root` |
| `--rounds` | 否 | 交替轮数，默认 3 |

运行命令示例（在仓库根目录 Git Bash，门禁跑完、无并发负载时执行）：

```bash
export PATH="/d/qt/mingw64/bin:/d/qt/mingw64-13.2/bin:$PATH"
# 单侧独立运行
python libs/qsynedit/test/resources/run_auto_indent_lineflags_bench.py --build-dir R:/qtc-bench-cand --rounds 3

# 基线 vs 候选交替 A/B（基线源码在固定 worktree）
python libs/qsynedit/test/resources/run_auto_indent_lineflags_bench.py \
  --build-dir R:/qtc-bench-cand --repo-root E:/workspaces/contributes/RedPanda-CPP/Red_Panda_CPP \
  --baseline-build-dir R:/qtc-bench-base --baseline-repo-root R:/qtc-base-wt \
  --root E:/workspaces/contributes/RedPanda-CPP/Red_Panda_CPP --rounds 3
```

脚本内部流程：
1. 对每个构建树：以二进制原样备份对应 `libs/qsynedit/CMakeLists.txt`，在末尾临时追加 `add_executable(<target> <脚本同目录 auto_indent_lineflags_bench.cpp>)` 与 `target_link_libraries(<target> PRIVATE qsynedit Qt::Core Qt::Gui Qt::Widgets Qt::Test)`（A/B 模式两个目标名分别固定为 `auto_indent_lineflags_bench_base` 与 `auto_indent_lineflags_bench`，两个可执行文件可同时保留互不覆盖）；执行 `cmake -S -B` 和 `cmake --build --target <target>`。
2. `finally` 块无条件原字节写回 `CMakeLists.txt` 并重新执行 `cmake -S -B`，清除 `build.ninja` 里的临时 target。注意不要用任务管理器强杀运行中的 Python 脚本（强杀会跳过 Python `finally`）；正常中断或异常退出会走恢复逻辑。若曾遭强杀，检查 `git diff --exit-code libs/qsynedit/CMakeLists.txt` 确认无残留。
3. 按轮交替调用 `<exe> bench <root>`（默认单轮超时上限 300 秒）收集标准输出，解析各行键值对，取 `--rounds` 轮的中位数。
4. 汇总打印格式（A/B 模式按指标名排序输出）：

```text
<metric_key>    BASE=<中位数>  CAND=<中位数>  ratio=<CAND/BASE>
```

无 `--baseline-build-dir` 时打印 `MEDIAN=<中位数>`。指标键命名：`AI_WEIGHTED_<miniaudio|cpp.cpp>_warm<0|1>_pair_us`、`AI_WEIGHTED_..._calc_us`、`AI_GROUP_<file>_<group>_pair_us`（仅 warm=1 分组）、`REPARSE_ALL_miniaudio_ms`、`PASTE_<tag>_ms`（ai=1 项）、`PUTLINE_<case>_us`。
