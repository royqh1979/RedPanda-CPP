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
