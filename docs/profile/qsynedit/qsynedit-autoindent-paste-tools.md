# 多行粘贴 auto-indent 缩放探针工具说明

本文说明 `qsynedit-autoindent-avg-cost-result.md` 第 6 节多行粘贴缩放数据的配套探针源码、构建运行脚本、依赖、输入输出和运行命令。脚本与探针源码随测试资源存放在 `libs/qsynedit/test/resources/`（`auto_indent_paste_bench.cpp` 与 `run_auto_indent_paste_bench.py`），构建 `test-qsynedit` 时由 `copy_test_qsynedit_resources` 一并复制到构建目录 `libs/qsynedit/resources/`。

两者均为**手动按需运行的独立基准**，不接入 `ctest`，不影响正常全量门禁耗时；探针只测多行粘贴（100–800 行块），不含超长单行场景。

## 1. 用途与原理

测量不同规模的多行文本块经 `QSynEdit::setSelText` 粘贴到含上下文的 C++ 编辑器视图时的总耗时中位数，以及其中 `CppFormatter::calcIndentSpaces` 的累计耗时中位数（通过 `TimingFormatter` 子类转发计时，并把 `IndentCalcCache *cache` 原样透传给基类实现，不干预缓存逻辑）。

固定覆盖三组块内容（行数 `N ∈ {100, 200, 400, 800}`）：

- `hash<N>`：`#define MACRO_ITEM_<i> 1` 连续 N 行。用于观察查找上方非 `#` 非空白参照行 `startLine` 是否出现 O(N²) 回扫；同时跑 `ai=1`（AutoIndent 开）与 `ai=0`（关，作不调用缩进计算的对照底噪）。
- `code<N>`：`int value_<i> = <i>;` 连续 N 行普通代码（仅 `ai=1`）。观察普通行预筛与缓存复用是否随 N 线性缩放。
- `mixed<N>`：每 5 行循环为 `#define MIX_<i>`、纯空白 `"    "`、普通 `int mixed_<i> = 1;`（其余 3 行）的混合块（仅 `ai=1`）。覆盖混合块中跳行/连续交替调用。

每个场景独立新建 `QSynEdit`：选项仅 `GroupUndo`（及 `ai=1` 时的 `AutoIndent`），`CppSyntaxer` + `TimingFormatter`，`tabSize=4`；初始文档三行 `void target() {`、`    int base = 0;`、`}`，光标 `(ch=0, line=2)`（即 `}` 行行首），计时区间只含 `edit.setSelText(blockText)`（不含文档装载与词法器构建）。每场景跑 9 次取中位数。

## 2. 依赖与运行环境约定

- Python 3（仅用标准库 `argparse`/`os`/`pathlib`/`subprocess`）。
- 一个已配置好的 CMake 构建目录（计时须用 Release 构建，例如 `-G Ninja -DCMAKE_BUILD_TYPE=Release`），脚本通过在该构建目录追加临时 target 复用工程内 `qsynedit` 静态库与 Qt 链接设置。
- 运行前确保与构建匹配的 64 位 MinGW 工具链 `bin`（如 `D:/qt/mingw64/bin`、`D:/qt/mingw64-13.2/bin`）在 `PATH` 最前；脚本会移除环境变量 `QT_QPA_PLATFORM`（Windows 桌面直接跑 GUI 平台插件）。
- 计时直接运行 Release 可执行文件，不在 gdb 下计时；跑分时避免并发构建/测试抢占 CPU。

## 3. 输入、输出与命令

输入全部内置在探针源码中，无外部输入文件。脚本参数：

| 参数 | 必填 | 说明 |
|---|---|---|
| `--build-dir` | 是 | 已配置的 CMake 构建目录路径（可复用 `R:/` 临时构建目录） |
| `--repo-root` | 否 | 仓库根目录；默认从脚本所在位置向上找含 `RedPanda` 的顶层 `CMakeLists.txt` 自动探测（在源码树或构建目录 `resources/` 下均可正确定位） |
| `--runs` | 否 | 完整探针重复运行轮数，默认 2 |

运行命令（在仓库根目录，Git Bash）：

```bash
export PATH="/d/qt/mingw64/bin:/d/qt/mingw64-13.2/bin:$PATH"
python libs/qsynedit/test/resources/run_auto_indent_paste_bench.py --build-dir R:/qtc-ai-bench --runs 2
```

脚本流程：以二进制原样备份 `libs/qsynedit/CMakeLists.txt`，在末尾临时追加 `add_executable(auto_indent_paste_bench <脚本同目录探针路径>)` 与 `target_link_libraries(... PRIVATE qsynedit Qt::Core Qt::Gui Qt::Widgets)`；执行 `cmake -S -B` 配置与 `--target auto_indent_paste_bench` 构建；随后运行 `<build>/libs/qsynedit/auto_indent_paste_bench.exe` 指定轮数。`finally` 块中无条件原字节恢复 `CMakeLists.txt` 并重新执行一次 `cmake -S -B`，把临时 target 从 `build.ninja` 中清除，不污染后续正常构建。

每轮输出到标准输出的文本行格式：

```text
=== auto_indent_paste run <k> ===
SCALE <tag> ai=<0|1> medTotal_us=<浮点微秒> medCalcSum_us=<浮点微秒>
```

共每轮 20 行 `SCALE` 记录（`hash<N>` 的 `ai=1/0` 各 4 组共 8 行，加 `code<N>`、`mixed<N>` 各 4 行）。如需留存对照日志，由调用方重定向到临时目录（如 `R:/qtc-tmp/` 下专用子目录），不将原始日志提交入库。
