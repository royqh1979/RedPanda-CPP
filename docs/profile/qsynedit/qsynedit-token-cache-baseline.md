# QSynEdit Token 缓存优化基线

本文记录 `qsynedit-token-cache` 分支实施 token 缓存前的 Release 基线。场景与脚本说明见 `qsynedit-token-cache-tools.md`，方案归档见 `../../design/qsynedit/history/qsynedit-token-cache-design-2026-12-31.md`。结果汇报时以第 1 节普通代码核心场景为主，第 2 节超长单行为附加场景。

## 0. 测量环境与公共方法

- 日期：2026-12-31；Windows；64 位 MinGW GCC 8.1.0；Qt 5.15.18 static；CMake Ninja Release；`QSYNEDIT_BUILD_PROFILE_TESTS=ON`。
- 构建/临时目录位于 `R:` 内存盘；运行工作目录为对应构建目录的 `libs/qsynedit`（读取 `resources/miniaudio.h` 和 `fonts/`）；Windows 桌面运行，未设 `QT_QPA_PLATFORM=offscreen`；直接运行 Release 可执行文件，不在 gdb 下计时。
- 基线对应父提交 `623b60f6` 的生产代码（`qsynedit` 静态库未做任何修改），各 profile 槽均 `passed`、0 失败；同场景跑 2 轮，表中数值为各轮中位数再取中位数（用 `analyze_token_cache_profile.py` 汇总）。
- 绘制计时只包含已建立 `WrapLayout` 后的 `viewport()->render(&image)`（`QImage` ARGB32，视图尺寸见场景），不含首次冷布局；横向偏移切换不使 `WrapLayout` 失效。查询计时用自适应批次 + 固定时间预算，循环内有 `volatile` 累加 sink 防死存储消除。
- 行长单位均为 UTF-16 码元数。读取 `miniaudio.h` 后按行去掉尾部 `\r`。
- `test_stl_paint_profile`（`test-editor`）需要开启 `REDPANDA_PARSER_STDLIB_TEST` 构建，本轮基线未启用，由 `miniaudio.h` 普通代码窗口绘制覆盖同类核心场景。

## 1. 核心场景基线：普通代码绘制与点查询

### 1.1 普通代码窗口连续重绘（`test_code_paint_profile`）

样本：`resources/miniaudio.h`（约 95,845 行，清理 `\r` 后）整体建 Document + CppSyntaxer。4 个 80 行窗口起始行分别为 10000/30000/50000/80000，视图尺寸 `1200 x (textHeight*82)`，关闭 word-wrap 与代码折叠，`leftPos=0`。`prepared=1` 为把 Identifier 前景改色的测试 preparer。每组合 15 次采样取中位数。

| 场景 | prepared | 帧耗时中位数 (ms) |
|---|---:|---:|
| miniaudio_w80_10000 | 0 | 7.838 |
| miniaudio_w80_10000 | 1 | 8.527 |
| miniaudio_w80_30000 | 0 | 8.950 |
| miniaudio_w80_30000 | 1 | 11.913 |
| miniaudio_w80_50000 | 0 | 7.081 |
| miniaudio_w80_50000 | 1 | 7.780 |
| miniaudio_w80_80000 | 0 | 7.753 |
| miniaudio_w80_80000 | 1 | 8.339 |

### 1.2 普通代码随机点查询（`test_code_query_profile`）

在 `miniaudio.h` 第 100–90100 行非空、非 `#` 预处理行上，用固定种子 LCG 生成约 1600–2000 个合法 `(line, ch)` 位置（循环外验证非空 token 命中率 > 60% 以确认测量有效），复用同一 `QSynEdit` 批量调用 `getTokenAttr`（`plain` 不带 `PSyntaxState&`，`state` 带）。每接口 5 轮，每轮预算 `QSYNEDIT_CODE_PROFILE_BUDGET_MS` 默认 400 ms。

| 查询接口 | avgUs (µs/query) |
|---|---:|
| plain | 10.840 |
| state（带语法状态） | 10.781 |

基线 `getTokenAttr` 每次调用都会克隆一个临时 syntaxer 实例并从行首扫描到目标列；10.8 µs/次主要反映克隆/构造与 `setLine` 开销，这是缓存预期要消除的核心开销。

## 2. 附加场景基线：超长单行（非核心场景，一次性测量留档）

> 注：本节超长单行槽位在一次性基线/候选测量后已从仓库测试/profile 中移除（避免冷布局耗时拖慢门禁），只作历史对照留档；仓库保留的 profile 槽见 `qsynedit-token-cache-tools.md`。

### 2.1 超长单行重绘（`test_longline_paint_profile`）

4 行 Document（`int head = 0;` + 目标长行 + `return 0;` + 空行），视图尺寸 `1000 x 400`，等宽 10pt `NoAntialias`，关闭 word-wrap/代码折叠，预热一次布局后测 15 次连续渲染中位数。

| 场景 | syntaxer | prepared | scrollPct | 帧耗时中位数 (ms) |
|---|---|---:|---:|---:|
| csv_1048576 | text | 0 | 0 | 1.297 |
| csv_1048576 | text | 0 | 50 | 65.643 |
| csv_1048576 | text | 0 | 100 | 131.041 |
| csv_1048576 | text | 1 | 100 | 220.495 |
| csv_1048576 | cpp | 0 | 0 | 1.294 |
| csv_1048576 | cpp | 0 | 50 | 53.570 |
| csv_1048576 | cpp | 0 | 100 | 106.972 |
| csv_1048576 | cpp | 1 | 100 | 168.061 |
| csv_2097152 | text | 0 | 0 | 1.539 |
| csv_2097152 | text | 0 | 50 | 133.008 |
| csv_2097152 | text | 0 | 100 | 266.897 |
| csv_2097152 | text | 1 | 100 | 443.595 |
| csv_2097152 | cpp | 0 | 0 | 1.106 |
| csv_2097152 | cpp | 0 | 50 | 105.411 |
| csv_2097152 | cpp | 0 | 100 | 211.084 |
| csv_2097152 | cpp | 1 | 100 | 313.627 |
| blob_2097152 | text | 0 | 100 | 15.375 |
| blob_2097152 | text | 1 | 100 | 15.292 |
| blob_2097152 | cpp | 0 | 100 | 16.030 |
| blob_2097152 | cpp | 1 | 100 | 16.330 |

### 2.2 超长单行 95% 处点查询（`test_token_query_profile`）

预算 `QSYNEDIT_TOKEN_PROFILE_BUDGET_MS=1500` ms，3 轮取中位数，单位 µs/query。

| 场景 | syntaxer | 接口 | avgUs |
|---|---|---|---:|
| csv_1048576 | text | plain | 109919.5 |
| csv_1048576 | text | state | 109707.6 |
| csv_1048576 | cpp | plain | 101180.8 |
| csv_1048576 | cpp | state | 101641.9 |
| csv_2097152 | text | plain | 223211.2 |
| csv_2097152 | text | state | 222199.3 |
| csv_2097152 | cpp | plain | 206687.3 |
| csv_2097152 | cpp | state | 208335.0 |

## 3. 普通代码编辑保护基线（`test_edit_matrix`）

命令：`QSYNEDIT_EDIT_PROFILE=1 QSYNEDIT_EDIT_PROFILE_REPEAT=3 ./test-qsynedit.exe --suite=TestDocumentProfile test_edit_matrix`，`Totals: 60 passed, 0 failed`（174 行原始 `DOCUMENT_EDIT_PROFILE` 记录，含 begin/middle/end 三种位置共 58 个分组）。`position=middle` 分组的同步耗时中位数如下（其余用 `analyze_edit_profile.py` 汇总）：

| 操作 | 行数 | foldBoundary | 同步耗时中位数 (ms) | 重解析行数 | 变更行数 |
|---|---:|---|---:|---:|---:|
| modify | 1 | plain | 0.008 | 1 | 1 |
| modify | 1 | fold | 65.599 | 47923 | 1 |
| modify | 100 | plain | 0.213 | 100 | 100 |
| modify | 100 | fold | 0.247 | 101 | 100 |
| modify | 10000 | plain | 23.977 | 10000 | 10000 |
| insert | 100 | plain | 0.338 | 101 | 200 |
| insert | 10000 | plain | 27.116 | 10000 | 20000 |
| delete | 100 | plain | 1.425 | 1 | 100 |
| delete | 100 | fold | 1.451 | 1 | 100 |
| delete | 10000 | plain | 7.986 | 1 | 10000 |
| move | 100 | fold | 143.817 | 10101 | 100 |
| move | 10000 | plain | 13576.632 | 1010000 | 10000 |

## 4. 复现命令

```bash
export PATH="/d/qt/mingw64/bin:/d/qt/mingw64-13.2/bin:$PATH"
cd <build-dir>/libs/qsynedit
QSYNEDIT_TOKEN_PROFILE=1 QSYNEDIT_TOKEN_PROFILE_LABEL=base \
  ./test-qsynedit.exe --suite=TestDocumentProfile \
  test_code_paint_profile test_code_query_profile
QSYNEDIT_TOKEN_PROFILE=1 QSYNEDIT_TOKEN_PROFILE_LABEL=base \
  ./test-qsynedit.exe --suite=TestDocumentProfile \
  test_longline_paint_profile test_token_query_profile
QSYNEDIT_EDIT_PROFILE=1 QSYNEDIT_EDIT_PROFILE_REPEAT=3 \
  ./test-qsynedit.exe --suite=TestDocumentProfile test_edit_matrix
```
