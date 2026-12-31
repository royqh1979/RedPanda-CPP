# C++ auto-indent 平均耗时优化结果（2026-12-31）

## 1. 结论

保留 `indents` 缩进栈不变，仅去除 `CppFormatter::calcIndentSpaces` 与 `findLastParenthesis` 中每次调用的 `createInstance()` syntaxer 克隆（改用 const 视图 syntaxer 只读谓词、`thread_local` 独立实例懒扫特殊分支首 token、括号续行读缓存 `LineToken.kind`）：

- **5,288 个真实代码采样位置返回值与基线 100% 一致（0 处差异）**，基线与优化版各自重复两轮也 0 差异。
- 全部采样位置加权平均单次 `shouldRecalcIndent + calcIndentSpaces` 调用耗时从 **11.06–11.45 µs/次降到 2.48–2.67 µs/次（快约 4.2–4.6 倍，降约 77–78%）**；纯 `calcIndentSpaces` 平均从 10.96–11.29 µs 降到 2.33–2.50 µs。
- 优化实现零 `createInstance()` 调用、普通行零首 token 扫描；`test-qsynedit` 及全量 Release/Debug 回归通过。

## 2. 环境与测量方法

- 构建：MinGW 64 位（GCC 8.1）Release（`-O3 -DNDEBUG`）、Qt 5.15.18 静态 64 位。直接运行 Release 可执行文件，不在 gdb 下计时；基线与优化版各在独立构建目录链接对应 `qsynedit` 静态库，跑同一探针源码，交替跑两轮。
- 输入文件：真实代码 `miniaudio.h`（95,845 行）和 QSynEdit 源码 `cpp.cpp`（C++ 类/模板/多行函数声明丰富）。Tab 默认缩进风格，步长默认。
- 场景探针（每组最多均匀抽取 1000 个位置）：
  - `EnterNormal`：前一行行尾状态为 `rsUnknown` 的普通非空代码行，`lineText` 取当前行 `trimmed()`；
  - `Input}` / `Input{`：文本以 `}`/`{` 开头的行，传对应单字符输入；
  - `LabelColon`：`public`/`private`/`protected`/`case`/`default` 开头的 `:` 结尾行，传行 `trimmed()`；
  - `Else`：`trimmed()` 以 `else` 开头的行，传行 `trimmed()`；
  - `ParenCont`：前一行相对更前行净增加未闭合 `parenthesisLevel` 的行（括号续行），传行 `trimmed()`。
- 每组测 `shouldRecalcIndent(line) + calcIndentSpaces(line, text, true)` 完整链与纯 `calcIndentSpaces` 两种口径；各跑 9 轮取每次调用的平均 µs（总时间/调用数）。表中 `pair_avg` 为完整链平均，`calc_avg` 为纯 `calcIndentSpaces` 平均。

## 3. 各场景平均耗时（µs/次，越低越好）

### 两轮总体（按 N 加权，N=5,288）

| 口径 | 基线轮 1 / 轮 2 | 优化后轮 1 / 轮 2 | 提升倍数 |
| --- | --- | --- | --- |
| 完整链 `pair_avg` | 11.057 / 11.450 µs | 2.671 / 2.478 µs | **4.1–4.6×** |
| 纯 `calcIndentSpaces` `calc_avg` | 10.955 / 11.288 µs | 2.498 / 2.329 µs | **4.4–4.8×** |

### 分场景 `pair_avg`（µs/次，括号内为 N）

| 文件 | 场景 (N) | 基线轮 1 / 轮 2 | 优化后轮 1 / 轮 2 | 加速比约 |
| --- | --- | --- | --- | --- |
| miniaudio | EnterNormal (1000) | 11.42 / 11.37 | 2.82 / 2.72 | 4.1× |
| miniaudio | Input} (1000) | 11.37 / 11.59 | 3.63 / 3.56 | 3.2× |
| miniaudio | Input{ (1000) | 11.06 / 11.33 | 3.16 / 3.19 | 3.5× |
| miniaudio | LabelColon (328) | 11.05 / 11.67 | 3.08 / 2.29 | 3.9× |
| miniaudio | Else (156) | 10.64 / 11.10 | 2.59 / 1.67 | 4.6× |
| miniaudio | ParenCont (97) | 18.16 / 19.22 | 2.12 / 1.80 | 9.0× |
| cpp.cpp | EnterNormal (1000) | 10.20 / 11.29 | 1.54 / 1.28 | 7.3× |
| cpp.cpp | Input} (334) | 10.24 / 10.05 | 1.86 / 1.44 | 6.2× |
| cpp.cpp | Input{ (96) | 10.46 / 9.61 | 1.83 / 1.57 | 5.9× |
| cpp.cpp | LabelColon (248) | 10.21 / 11.41 | 2.03 / 1.92 | 5.6× |
| cpp.cpp | Else (13) | 10.18 / 9.32 | 1.97 / 2.54 | 样本少约 4.5× |
| cpp.cpp | ParenCont (16) | 18.33 / 19.37 | 2.05 / 1.86 | 样本少约 9.5× |

### 括号续行纯 `calcIndentSpaces` 对比亮点

- `miniaudio` `ParenCont` 纯 `calcIndentSpaces` 平均从 **17.67 / 19.24 µs** 降到 **0.77 / 0.66 µs**（快约 **25 倍**）：原因是旧 `findLastParenthesis` 每行都 `createInstance()` 并用 `getToken()`（产生 `QString`）逐 token 扫整行，新实现直接按缓存 `LineToken.kind` 整数匹配括号位置。

## 4. 为什么有效（机制核对）

- 基线 `calcIndentSpaces` 每次调用无条件 `createInstance()`（紧循环测一次完整克隆 ~4.7 µs，交错场景 ~8.8–9.2 µs，占整次缩进平均 ~80%）；`Input}`/`Input{` 等分支其实根本不用克隆实例却同样先付了克隆钱。
- 现在 `indents` 栈本身不动，读栈部分仍是亚微秒到 ~1 µs 级；保留克隆级 `thread_local` 实例只为特殊首 token 分支复用，每线程只构造一次 syntaxer 与属性对象。
- 结果等价性由差分逐点核对（5,288 位置 0 差异）与未修改的既有 auto-indent 单测共同保护。

## 5. 验证结果

- 差分一致性：5,288 位置 0 差异（两轮自比也 0 差异）。
- 单测与门禁：`test-qsynedit` 通过；全量 Release 与 Debug `all-test-targets` 及 `ctest --output-on-failure` 各 7/7 通过。

## 6. 多行粘贴批次 `startLine` 上下文复用（消除 `#`/空行块 O(N²) 回扫）

### 6.1 问题与根因

`CppFormatter::calcIndentSpaces` 开头向上找“首个非 `#` 开头且非纯空白的行”作为缩进参照行 `startLine`。原实现每次调用都从 `line - 1` 开始 `while` 向上扫，循环内做 `startsWith('#')` 和 `startLineText.trimmed().isEmpty()`（每次 `.trimmed()` 分配新 QString）。多行普通插入 `QSynEdit::doInsertTextByNormalMode` 逐行调用 `calcIndentSpaces` 时，若粘贴内容是连续 `#define` 宏或空行块，第 k 行向上回扫 k 行，N 行块累计 **O(N²)**。

优化前实测（同一探针、同机同构建类型，9 次取中位数，AutoIndent 开）：粘贴连续 `#define` 行 100/200/400/800 行时总耗时中位数分别为 **0.661–0.688 / 1.571–1.603 / 4.639–4.793 / 15.756–15.987 ms**，其中 800 行时 `calcIndentSpaces` 累计耗时中位数高达 **13.253–13.338 ms（占 84%）**；而 AutoIndent 关闭时严格线性（100→0.320–0.363 ms，800→1.801–1.817 ms），证实瓶颈就在逐行向上回扫。

### 6.2 方案（行为等价的单调增量复用）

- 新增轻量 POD `IndentCalcCache { int startLine = -1; int validLine = -1; }`（`formatter/formatter.h`），`Formatter::calcIndentSpaces`、`CppFormatter::calcIndentSpaces` 与私有 `QSynEdit::calcIndentSpaces` 同步加尾参 `IndentCalcCache *cache = nullptr`；原调用方不传参行为完全不变。
- `QSynEdit::doInsertTextByNormalMode` 在栈上创建一个 `indentCache` 传给本次插入的全部 3 处 `calcIndentSpaces` 调用。
- `calcIndentSpaces` 内计算 `startLine` 时：
  - 仅当 `cache && cache->validLine == line - 1`（上一次恰好为紧邻前一行计算过）走增量分支：只新读 `line - 1` 一行文本；若它以 `#` 开头或纯空白，则 `startLine = cache->startLine`，否则 `startLine = line - 1`。
  - 其他情况（首次、跳号、非单调回跳、中间行 `shouldRecalcIndent` 为 false 未调用）一律执行原向上 `while` 循环；随后写回 `cache->startLine` 与 `cache->validLine`。
- 等价性依据：原 `startLine` 只取决于 `< line` 的行文本；多行插入循环里 `< line` 的行在调用前均已由 `properSetLine` 写入定稿，而 `< line - 1` 区间与上一次为 `line - 1` 计算时相同，故只需判断新增的 `line - 1` 一行。`mergeWithNextLine` / `isStringNotFinished` 两处 early-return 发生在 `startLine` 计算之前且不更新 cache，下一次调用的 `validLine` 必然不等于 `line - 1`，自动回退原全量循环。

### 6.3 实测结果（缩放曲线，µs，9 次取中位数）

探针环境同第 2 节（MinGW GCC 8.1 Release、Qt 5.15.18 静态 64 位），直接运行 Release 可执行文件，每场景独立 `QSynEdit` 在 `}` 行行首 `setSelText` 粘贴。配套工具与复现命令见 `qsynedit-autoindent-paste-tools.md`（`auto_indent_paste_bench.cpp` / `run_auto_indent_paste_bench.py`）。下表为连续两轮实测值：

| 场景 (行数) | 优化前总耗时 | 优化前 `calc` 累计 | 优化后总耗时 轮1 / 轮2 | 优化后 `calc` 累计 轮1 / 轮2 | 优化后关 AI 总耗时 轮1 / 轮2 |
| --- | --- | --- | --- | --- | --- |
| `hash100` | 687.5 / 660.6 | 272.9 / 275.3 | 515.7 / 492.4 | 90.9 / 92.8 | 360.5 / 354.2 |
| `hash200` | 1602.5 / 1570.6 | 924.1 / 916.7 | 851.7 / 840.5 | 193.5 / 186.1 | 564.5 / 580.7 |
| `hash400` | 4793.0 / 4639.1 | 3458.3 / 3388.5 | 1494.5 / 1529.2 | 362.5 / 358.5 | 958.5 / 940.6 |
| `hash800` | 15986.6 / 15755.9 | 13338.3 / 13253.2 | **2919.5 / 3040.7** | **708.8 / 718.2** | 1804.8 / 1789.9 |

- 连续 `#define` 块 800 行粘贴总耗时从 **~15.8–16.0 ms 降到 ~2.9–3.0 ms（快约 5.3–5.5 倍）**，`calcIndentSpaces` 累计耗时从 **13.25–13.34 ms 降到 0.71–0.72 ms（降约 18.6 倍，接近 AutoIndent 关闭水平）**，且总耗时随 N 恢复线性增长（100→200→400→800 总耗时约 0.50→0.85→1.51→2.98 ms，斜率趋近关 AutoIndent 的 ~0.20 ms/百行加每行必要编辑开销）。
- 普通代码块与混合块在优化后也保持线性且低耗时：`code800` 总耗时 2873.6 / 2774.2 µs（`calc` 累计 425.4 / 409.0 µs），`mixed800` 总耗时 2659.8 / 2669.3 µs（`calc` 累计 494.9 / 479.0 µs）；100→800 行均按比例线性增长，无回退。

### 6.4 正确性保护与验证

- 新增单测 `TestQSyneditCpp::test_indent_calc_cache_multiline`（`libs/qsynedit/test/test_qsynedit_cpp.cpp`）：
  - 顺序追加 `#`、纯空白、普通语句、`if`/括号混合行时，共享同一 `IndentCalcCache` 的返回值与每次不传 cache 的结果逐项 `QCOMPARE`；
  - 非连续跳号/重复行号探针下缓存结果与无缓存结果一致（覆盖回退路径）；
  - 真实 200 行连续 `#define` + 后续语句粘贴到 `void f() {` 内的内容精确断言（宏行保持 `indent=0`，后续非宏行跳过整段宏回到函数体缩进 `\t`），以及文件顶部无参照行（`startLine == -1`）宏块粘贴内容断言。
- 本阶段改动后按标准先 Release 后 Debug 全量回归：两边 `all-test-targets` 均构建成功，`ctest --output-on-failure` 各 **7/7 通过**。
