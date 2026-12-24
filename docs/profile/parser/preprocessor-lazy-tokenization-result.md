# 普通行惰性 Token 物化优化结果

> 表中 `Parse declarations`/`Build statements` 是旧整数毫秒累计口径的低估值，不参与本优化归因；Preprocess、Declaration 合计、完整 Parse 和 Statement 不受影响。详见 `declaration-stage-analysis-2026-12-24.md`。

## 1. 场景与方法

- 基线：`56c588a7`；候选：`feature/preprocessor-lazy-tokenization`。
- GCC 15.3 + libstdc++，C++17，Qt 5 Release；完整解析 `<bits/stdc++.h>`。
- 修改前保留基线可执行文件，候选构建后各预热一次，再交替执行 9 轮；奇数轮基线先运行，偶数轮候选先运行。
- 直接运行 `test_standard_library_parse_baseline`，设置 `LC_ALL=C`，不在 gdb 下计时。
- 无插桩数据用于性能结论；另各运行一次 `REDPANDA_PARSER_PROFILE=1` 分析阶段结构，插桩数据不与无插桩数据混算。

## 2. 完整 Parse 交替 A/B

| 轮次 | 基线（ms） | 候选（ms） |
| --- | ---: | ---: |
| 1 | 932 | 921 |
| 2 | 960 | 921 |
| 3 | 947 | 884 |
| 4 | 938 | 895 |
| 5 | 934 | 913 |
| 6 | 933 | 895 |
| 7 | 920 | 886 |
| 8 | 926 | 914 |
| 9 | 925 | 895 |
| **中位数** | **933** | **895** |

候选完整 Parse 中位数减少 **38 ms（约 4.1%）**。基线和候选 9 轮 Statement 均为 **61321**，解析结果数量不变。

阶段中位数：

| 阶段 | 基线（ms） | 候选（ms） | 变化（ms） |
| --- | ---: | ---: | ---: |
| Preprocess | 299 | 262 | -37 |
| Tokenize | 98 | 99 | +1 |
| Parse declarations | 281 | 283 | +2 |
| Build statements | 66 | 64 | -2 |
| Declaration 阶段合计 | 535 | 532 | -3 |
| **完整 Parse** | **933** | **895** | **-38** |

收益集中在 Preprocess，后续阶段差异属于本轮波动，没有证据表明成本被转移到 Tokenize 或声明解析。

## 3. 详细 Profile

| 项目 | 基线 | 候选 |
| --- | ---: | ---: |
| 完整 Parse | 1073 ms | 1029 ms |
| Preprocess | 310 ms | 282 ms |
| `expandLine` | 80.4 ms | 50.8 ms |
| `expandLine` 调用 | 176216 | 176216 |
| `evaluateIf` | 53.2 ms | 52.5 ms |
| `expandCondition` | 36.9 ms | 35.8 ms |
| 后续 Tokenize | 186 ms | 185 ms |
| Statement | 61321 | 61321 |

普通行处理减少约 **29.6 ms**，调用次数不变；条件展开和后续 Tokenize 基本持平。位置扫描仍执行完整词法规则和标识符宏表查询，只省去首个宏之前的 `PpToken` 及文本/空白物化，因此收益不能解释为“无宏行不再扫描”。

当前 profile 没有统计无宏行比例，不能假设或声称绝大多数标准库行均走零物化路径。`fromRawData` 避免复制字符内容，但仍保留 QString 管理对象和 QHash 查询成本。总体 4.1% 是稳定的小幅工程收益，不构成明显的交互体感提升。

## 4. 正确性与回归

- Tokenizer 位置扫描后立即物化与原 `next()` 逐 Token 等价，覆盖空白、raw string、多行、Unicode 和所有 Token 类型。
- 无宏普通行物化次数为 0；首个宏之前不物化，宏及后缀仍走原展开路径。
- 对象/函数/空宏、多行调用、链式重扫、递归抑制、字符串化和 Token 粘贴测试通过。
- Preprocessor、include、Replay、完整标准库公开接口和重扫测试通过。
- Release 与 Debug 均构建 `all-test-targets`，CTest 均为 **7/7** 通过。

## 5. 复现

```sh
LC_ALL=C QT_FORCE_STDERR_LOGGING=1 ./test-cppparser \
  --suite=TestCppParserStandardLibrary test_standard_library_parse_baseline
```

将基线和候选各自日志传给 `RedPandaIDE/test/resources/stdlib/compare_parse_baseline.py`，可复核完整 Parse 中位数和 Statement 变化。设计与正确性约束见 `../../design/parser/history/preprocessor-lazy-tokenization-2026-12-24.md`。
