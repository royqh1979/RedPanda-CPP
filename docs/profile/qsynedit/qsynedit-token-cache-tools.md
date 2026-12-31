# QSynEdit Token 缓存 Profile 工具说明

本文说明 token 缓存优化配套的普通代码 profile 测试场景、汇总/对比脚本、输入输出格式、依赖和运行命令。测试代码在 `libs/qsynedit/test/test_document_profile.cpp` 的 `TestDocumentProfile` 中，仅在 CMake 开启 `QSYNEDIT_BUILD_PROFILE_TESTS=ON` 时编译；脚本随测试资源存放在 `libs/qsynedit/test/resources/analyze_token_cache_profile.py`，构建 `test-qsynedit` 时由 `copy_test_qsynedit_resources` 自动复制到构建目录的 `resources/` 下。

超长单行场景曾作为一次性探索测量用于验证附带收益；为避免冷 `WrapLayout` 等开销拖慢整体测试与 profile 门禁，**超长单行槽位不保留在仓库测试/profile 中**（相关一次性数据只在结果文档留痕说明）。

## 1. 依赖与运行环境约定

- Python 3（仅使用标准库 `argparse`/`csv`/`statistics`/`pathlib`/`collections`），无第三方包依赖。
- C++ 测试依赖 `test-qsynedit` 目标与 `QSYNEDIT_BUILD_PROFILE_TESTS=ON`。
- Windows 桌面运行测试/profile **不要设置 `QT_QPA_PLATFORM=offscreen`**（offscreen 仅用于无头 Linux CI）。
- 运行前确保 64 位 MinGW 工具链 `bin`（如 `D:/qt/mingw64/bin`）在 `PATH` 最前；Release 计时直接运行可执行文件，不在 gdb 下计时。
- 所有临时日志与 CSV 放在临时盘专用目录（本机约定 `R:/qtc-tmp/` 下的专用子目录），不提交原始日志。

## 2. 测试槽与环境变量

`test_code_paint_profile` 与 `test_code_query_profile` 检查 `QSYNEDIT_TOKEN_PROFILE == "1"`，未设置时 `QSKIP`（常规 `ctest` 下不执行，零耗时）。`test_edit_matrix` 自身检查 `QSYNEDIT_EDIT_PROFILE == "1"`（原有行为不变）。`TestDocumentProfile::initTestCase` 不按 `QSYNEDIT_EDIT_PROFILE` 整类跳过。

公共环境变量：

| 变量 | 默认 | 作用 |
|---|---|---|
| `QSYNEDIT_TOKEN_PROFILE` | 未设（跳过） | 设为 `1` 启用普通代码 token profile 槽 |
| `QSYNEDIT_TOKEN_PROFILE_LABEL` | `candidate` | 输出 CSV 行中的标签列（基线传 `base`，候选传 `cand`/`candidate`） |
| `QSYNEDIT_TOKEN_PROFILE_SAMPLES` | 0（默认 15 次） | 显式覆盖普通代码绘制的采样次数（不指定时默认 15） |
| `QSYNEDIT_CODE_PROFILE_BUDGET_MS` | `400` | 普通代码查询 profile 每个接口单轮运行的目标时间预算（毫秒） |

### 2.1 `test_code_paint_profile`（核心绘制场景）

读取真实 `resources/miniaudio.h`（去掉各行尾部 `\r`）建 Document + CppSyntaxer，对 4 个 80 行普通代码窗口（起始行 `10000/30000/50000/80000`）各建视图并在计时外预热布局一次；分别在 `prepared=0/1` 下测量连续 `viewport()->render(&image)`（渲染到 `QImage`）15 次取中位数。视图尺寸 `1200 x (textHeight*82)`，10pt 等宽 `NoAntialias` 字体，关闭 word-wrap 和代码折叠，`leftPos=0`。

输出复用 `TOKEN_PAINT_PROFILE` 前缀与列结构（共 8 行记录，`lineChars=0`、`scrollPct=0`、`mode=warm_code`、`scenario=miniaudio_w80_<startLine>`、`syntaxer=cpp`）：

```text
TOKEN_PAINT_PROFILE,label,scenario,syntaxer,prepared,lineChars,scrollPct,leftPx,mode,samples,medianMs
```

### 2.2 `test_code_query_profile`（核心点查询场景）

在 `miniaudio.h` 第 100–90100 行非空、非 `#` 预处理行上，用固定种子 LCG 生成约 1600–2000 个合法 `(line, ch)` 位置（循环外先验证非空 token 命中率 > 60%，防止基准失效）。复用同一 `QSynEdit` 循环调用 `getTokenAttr`，接口分 `plain`（`getTokenAttr(pos, token, attr, &type)`）和 `state`（带 `PSyntaxState&` 的重载）两种；循环内用 `volatile` 累加 sink 防死存储消除。

计时采用固定时间预算（`QSYNEDIT_CODE_PROFILE_BUDGET_MS` 默认 400 ms）+ 自适应批次大小（批次 <2 ms 翻倍、>40 ms 减半，累计查询上限两千万次）。每个接口跑 5 轮取 `avgUs` 中位数，输出 2 行 `TOKEN_QUERY_PROFILE`（`scenario=miniaudio_code_rnd`、`lineChars=0`、`posPct=0`）：

```text
TOKEN_QUERY_PROFILE,label,scenario,syntaxer,queryKind,lineChars,posPct,runs,avgUs,budgetMs
```

正式对比建议**交替 A/B**（`base, cand, base, cand, base, cand` 各跑 3 轮）消除机器频率与负载随时间的漂移。

### 2.3 普通代码编辑保护基线

- 编辑矩阵：`QSYNEDIT_EDIT_PROFILE=1 QSYNEDIT_EDIT_PROFILE_REPEAT=3 ./test-qsynedit.exe --suite=TestDocumentProfile test_edit_matrix`（输出前缀 `DOCUMENT_EDIT_PROFILE`，用现有 `analyze_edit_profile.py` 汇总）；
- 单屏 STL 绘制基线：IDE 测试 `test-editor` 的 `TestEditorDisplay::test_stl_paint_profile`（需构建开启 `REDPANDA_PARSER_STDLIB_TEST` 才会运行，否则自动跳过）。

## 3. 汇总与对比脚本 `analyze_token_cache_profile.py`

用途：从 QTest 文本日志（兼容带 `QINFO : ...` 前缀的行）中提取 `TOKEN_PAINT_PROFILE` 与 `TOKEN_QUERY_PROFILE` 记录，按场景 key 聚合多次运行的中位数，支持单集合汇总与基线/候选对比。

```bash
# 单集合汇总
python resources/analyze_token_cache_profile.py \
  --output R:/qtc-tmp/token-summary.csv \
  R:/qtc-tmp/base-run1.log R:/qtc-tmp/base-run2.log

# 基线/候选对比
python resources/analyze_token_cache_profile.py \
  --base R:/qtc-tmp/base-1.log R:/qtc-tmp/base-2.log R:/qtc-tmp/base-3.log \
  --candidate R:/qtc-tmp/cand-1.log R:/qtc-tmp/cand-2.log R:/qtc-tmp/cand-3.log \
  --output R:/qtc-tmp/token-compare.csv
```

行为约定：

- 分组 key：绘制 `(scenario, syntaxer, prepared, lineChars, scrollPct, mode)`（`leftPx` 另列供核对）；查询 `(scenario, syntaxer, queryKind, lineChars, posPct)`（对比两侧应使用相同 `QSYNEDIT_CODE_PROFILE_BUDGET_MS`）。
- 同一 key 多行时对 `medianMs` 或 `avgUs` 再取中位数。
- 标准输出打印 Markdown 表：对比模式含 `base`、`candidate`、`speedup`（`base / candidate`）、`delta`（`(candidate-base)/base*100%`，负值表示耗时下降）。
- `--output` 非空时写 CSV（UTF-8 无 BOM）；仅单侧出现的场景打印 WARNING 到 stderr；字段数不符抛 `ValueError` 非零退出。

## 4. 推荐完整构建与运行步骤（Windows Git Bash，日志与 CSV 均在 R:/qtc-tmp）

```bash
export PATH="/d/qt/mingw64/bin:/d/qt/mingw64-13.2/bin:$PATH"
mkdir -p /r/qtc-tmp/tok-prof

cmake -S . -B /r/qtc-prof -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH=D:/qt/qt5-static-64 \
  -DFORCE_QT5=ON \
  -DCMAKE_C_COMPILER=D:/qt/mingw64/bin/gcc.exe \
  -DCMAKE_CXX_COMPILER=D:/qt/mingw64/bin/g++.exe \
  -DCMAKE_MAKE_PROGRAM=D:/qt/mingw64-13.2/bin/ninja.exe \
  -DQSYNEDIT_BUILD_PROFILE_TESTS=ON

cmake --build /r/qtc-prof --target test-qsynedit --parallel 8

cd /r/qtc-prof/libs/qsynedit
for r in 1 2 3; do
  QSYNEDIT_TOKEN_PROFILE=1 QSYNEDIT_TOKEN_PROFILE_LABEL=base \
    ./test-qsynedit.exe --suite=TestDocumentProfile \
    test_code_paint_profile test_code_query_profile \
    > /r/qtc-tmp/tok-prof/base-$r.log 2>&1
done
```

把标签换成 `cand`、日志文件名换成 `cand-$r.log` 即可测候选版本（推荐与基线交替执行）；随后用第 3 节脚本对比。
