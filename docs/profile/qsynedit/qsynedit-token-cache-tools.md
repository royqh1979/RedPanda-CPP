# QSynEdit Token 缓存与超长行 Profile 工具说明

本文说明 token 缓存优化（第一阶段）配套的 profile 测试场景、汇总/对比脚本、输入输出格式、依赖和运行命令。测试代码在 `libs/qsynedit/test/test_document_profile.cpp` 的 `TestDocumentProfile` 中，仅在 CMake 开启 `QSYNEDIT_BUILD_PROFILE_TESTS=ON` 时编译；脚本随测试资源存放在 `libs/qsynedit/test/resources/analyze_token_cache_profile.py`，构建 `test-qsynedit` 时由 `copy_test_qsynedit_resources` 自动复制到构建目录的 `resources/` 下。

## 1. 依赖与运行环境约定

- Python 3（仅使用标准库 `argparse`/`csv`/`statistics`/`pathlib`/`collections`），无第三方包依赖。
- C++ 测试依赖 `test-qsynedit` 目标与 `QSYNEDIT_BUILD_PROFILE_TESTS=ON`。
- Windows 桌面运行测试/profile **不要设置 `QT_QPA_PLATFORM=offscreen`**（offscreen 仅用于无头 Linux CI）。
- 运行前确保 64 位 MinGW 工具链 `bin`（`g++.exe`/`windres.exe` 同目录，如 `D:/qt/mingw64/bin`）在 `PATH` 最前；Release 计时直接运行可执行文件，不在 gdb 下计时。
- 所有临时日志与 CSV 放在临时盘专用目录（本机约定 `R:/qtc-tmp/` 下的专用子目录），不提交原始日志。

## 2. 测试槽与环境变量

两个 profile 测试均为 Qt Test 数据驱动测试（`_data` 提供多行），检查 `QSYNEDIT_TOKEN_PROFILE == "1"`，未设置时 `QSKIP`。采用数据驱动行的原因：QTest 默认单测试函数超时为 300 秒（Qt 5.15 无 `-timeout` 命令行参数），拆成数据行后每行只做一次冷布局并执行该行内的组合，远低于单函数超时。注意 `TestDocumentProfile::initTestCase` 不再按 `QSYNEDIT_EDIT_PROFILE` 整类跳过；`test_edit_matrix` 自身仍检查 `QSYNEDIT_EDIT_PROFILE == "1"`（原有行为不变）。

公共环境变量：

| 变量 | 默认 | 作用 |
|---|---|---|
| `QSYNEDIT_TOKEN_PROFILE` | 未设（跳过） | 设为 `1` 启用 token 相关 profile 槽 |
| `QSYNEDIT_TOKEN_PROFILE_LABEL` | `candidate` | 输出 CSV 行中的标签列（基线建议传 `base`，候选传 `candidate`） |
| `QSYNEDIT_TOKEN_PROFILE_SAMPLES` | 0（默认 15 次） | 显式覆盖绘制 `warm` 模式的采样次数（不指定时默认 15） |
| `QSYNEDIT_TOKEN_PROFILE_BUDGET_MS` | `1500` | 查询 profile 每行单次运行的目标时间预算（毫秒） |
| `QSYNEDIT_TOKEN_PROFILE_SCENARIO` | 空（不过滤） | 只运行指定场景名（如 `csv_1048576`）对应的数据行，其它行 `QSKIP`，便于调试单场景 |

### 2.1 `test_longline_paint_profile`

行长参数统一为 **UTF-16 码元字符数**（不是字节 MiB 单位，场景名数字即 CSV 中的 `lineChars`）：

- `csv_1048576`：CSV 样式碎 token 行，`1,048,576` 个码元（1048576），重复单元 `12345,6789.01,"abcdef",-42.5e2,true:` 后截断；
- `csv_2097152`：同上，`2,097,152` 个码元；
- `blob_2097152`：`2,097,152` 个码元的连续 `'x'`（无空格/断字符，产生单个超长 token）。

为什么只测 `warm`（已建立 `WrapLayout` 后的连续重绘）：实测 1,048,576 码元单行的首次冷布局（`WrapLayout` 建立）在本机 Release 就要约 14 秒，2,097,152 码元更长，而这块逻辑不受 token 缓存影响。把冷布局放进每轮计时既淹没 token 重扫的对比收益，又让基线耗时不可接受。因此每个 `(场景, 语言)` 数据行只建一个视图并在计时外预热一次 `WrapLayout`，随后在同一视图上切换横向偏移（`setLeftPos`）与 preparer 回调——这两者都不会使 `WrapLayout` 失效（已核对 `onHScrolled` 与 `setPaintHighlightTokensPreparer` 源码）。

每行内部的默认组合：

- CSV 场景（`csv_1048576`、`csv_2097152`）：
  - `prepared=0`（未设 preparer）在 `scrollPct ∈ {0, 50, 100}` 三点；
  - `prepared=1`（设 preparer，回调把 Identifier 前景色改为固定色）只在行尾 `scrollPct=100`；
- `blob_2097152`：只测 `scrollPct=100` 的 `prepared=0` 与 `prepared=1` 两组。

默认数据行共 6 行（3 个场景 × `TextSyntaxer`/`CppSyntaxer` 两种 syntaxer），6 行合计输出 **20 行** `TOKEN_PAINT_PROFILE` 记录。固定参数：视图尺寸 `1000 x 400`，测试自带等宽字体 `defaultMonoFont()`（10pt，`NoAntialias`），关闭代码折叠和 word-wrap。横向偏移按 `lineChars * 7.0 * pct / 100` 估算目标像素后调用公开 `setLeftPos(target)`，CSV 记录实际生效的 `leftPx`。

计时方式：预热渲染后每次计时仅包含 `warmEditor.viewport()->render(&image)`（渲染到 `QImage`），跑 `samples` 次取中位数。

原始输出格式（共 11 个字段，前缀后 10 个值，`mode` 固定 `warm`）：

```text
TOKEN_PAINT_PROFILE,label,scenario,syntaxer,prepared,lineChars,scrollPct,leftPx,mode,samples,medianMs
```

### 2.2 `test_token_query_profile`

- 场景：CSV 行长 `1048576` / `2097152` 码元，与绘制 CSV 场景长度一致；
- 查询位置固定在行长 95% 处（`CharPos{ch, 1}`）；
- 查询接口两种：`plain`（`getTokenAttr(pos, token, attr, &type)`）和 `state`（带 `PSyntaxState&` 的重载）；
- 数据行共 8 行（2 种行长 × 2 种 syntaxer × 2 种接口），每行输出一行 `TOKEN_QUERY_PROFILE`。
- 每行采用**固定时间预算（默认 `BUDGET_MS=1500`）+ 自适应批次大小**计时：单轮循环持续到累计耗时达到预算（或累计查询数达两千万），批次耗时 <1 ms 则批次翻倍、>20 ms 则减半。每行跑 3 轮取每轮 `avgUs`（`批次总耗时ms * 1000 / 查询数`）的中位数。这样慢基线（单次查询可达上百毫秒）与快速缓存（微秒级）都能测准且单轮时长有上界。

原始输出格式（共 10 个字段，前缀后 9 个值）：

```text
TOKEN_QUERY_PROFILE,label,scenario,syntaxer,queryKind,lineChars,posPct,runs,avgUs,budgetMs
```

### 2.3 核心场景：普通代码绘制与查询（优先验收）

超长单行只是附加场景；普通代码才是核心场景。以下两个槽复用上述 `TOKEN_PAINT_PROFILE` / `TOKEN_QUERY_PROFILE` 前缀和列结构，直接使用第 3 节汇总/对比脚本：

1. `test_code_paint_profile`：读取真实 `miniaudio.h` 全文件建 Document（Cpp syntaxer），对 4 个 80 行普通代码窗口（起始行 10000/30000/50000/80000）各建视图并预热布局一次，分别在 `prepared=0/1` 下测量 15 次连续重绘中位数（`mode=warm_code`，`lineChars=0`，`scrollPct=0`，`scenario=miniaudio_w80_<startLine>`，共 8 行 `TOKEN_PAINT_PROFILE`）。
2. `test_code_query_profile`：在 `miniaudio.h` 普通非预处理代码行上用固定种子 LCG 生成约 2000 个 `(line, ch)` 位置，复用带 Cpp 的 `QSynEdit` 循环调用 `getTokenAttr`（`plain` 与带 `state` 两种接口），自适应批次、每个接口跑 5 轮时间预算循环（预算变量 `QSYNEDIT_CODE_PROFILE_BUDGET_MS`，默认 400 ms），取 5 轮 `avgUs` 中位数。输出 2 行 `TOKEN_QUERY_PROFILE`（`scenario=miniaudio_code_rnd`，`lineChars=0`，`posPct=0`）。这直接衡量普通代码上 `getTokenAttr` 点查询的吞吐。

### 2.4 普通代码保护基线

- 编辑矩阵：`QSYNEDIT_EDIT_PROFILE=1 QSYNEDIT_EDIT_PROFILE_REPEAT=3 ./test-qsynedit.exe --suite=TestDocumentProfile test_edit_matrix`（输出前缀 `DOCUMENT_EDIT_PROFILE`，用现有 `analyze_edit_profile.py` 汇总）；
- 单屏 STL 绘制基线：IDE 测试 `test-editor` 的 `TestEditorDisplay::test_stl_paint_profile`（按其现有运行条件执行）。

## 3. 汇总与对比脚本 `analyze_token_cache_profile.py`

用途：从 QTest 文本日志（兼容带 `QINFO : ...` 前缀的行）中提取上述两种记录，按场景 key 聚合多次运行的中位数，支持单集合汇总与基线/候选对比。

### 单集合汇总模式

```bash
python resources/analyze_token_cache_profile.py \
  --output R:/qtc-tmp/token-summary.csv \
  R:/qtc-tmp/base-run1.log R:/qtc-tmp/base-run2.log R:/qtc-tmp/base-run3.log
```

### 基线/候选对比模式

```bash
python resources/analyze_token_cache_profile.py \
  --base R:/qtc-tmp/base-run1.log R:/qtc-tmp/base-run2.log R:/qtc-tmp/base-run3.log \
  --candidate R:/qtc-tmp/cand-run1.log R:/qtc-tmp/cand-run2.log R:/qtc-tmp/cand-run3.log \
  --output R:/qtc-tmp/token-compare.csv
```

行为约定：

- 分组 key：
  - 绘制：`(scenario, syntaxer, prepared, lineChars, scrollPct, mode)`（`leftPx` 不放进 key，另列 `leftPx` 供核对位置一致性）；
  - 查询：`(scenario, syntaxer, queryKind, lineChars, posPct)`（对比两侧应使用相同的 `BUDGET_MS`）。
- 同一 key 出现在多个日志/多行时，对各行 `medianMs`（绘制）或 `avgUs`（查询）再取**中位数**。
- 标准输出打印 Markdown 表格：
  - 对比模式列：`base`、`candidate`、`speedup`（`base / candidate`，越大越好）、`delta`（`(candidate-base)/base*100%`，负值表示耗时下降）；
  - 单集合模式列：`median value`、`unit`、`runs`、`leftPx`。
- `--output` 非空时写 CSV 文件（UTF-8，不带 BOM）：
  - 对比模式列：`metric,key,base_value,candidate_value,unit,speedup_ratio,delta_percent,base_runs,candidate_runs`；
  - 单集合模式列：`metric,key,index,value,unit,runs,leftPx`。
- 只在某一侧出现的场景会打印 WARNING 到 stderr，不强行对齐；字段数与声明格式不符会抛 `ValueError` 报错退出（非零返回码）。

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

cmake --build /r/qtc-prof --target test-qsynedit --parallel

cd /r/qtc-prof/libs/qsynedit
for i in 1 2; do
  QSYNEDIT_TOKEN_PROFILE=1 QSYNEDIT_TOKEN_PROFILE_LABEL=base \
    ./test-qsynedit.exe --suite=TestDocumentProfile \
    test_longline_paint_profile test_token_query_profile \
    > /r/qtc-tmp/tok-prof/base-$i.log 2>&1
done
```

把标签换成 `candidate`、日志文件名换成 `cand-$i.log` 即可测候选版本；随后用第 3 节脚本对比 `base-*.log` 和 `cand-*.log`。脚本冒烟验证（如设 `QSYNEDIT_TOKEN_PROFILE_SAMPLES=3 QSYNEDIT_TOKEN_PROFILE_BUDGET_MS=200`）应放在非正式测量阶段，正式基线/结果须使用默认采样与预算参数。
