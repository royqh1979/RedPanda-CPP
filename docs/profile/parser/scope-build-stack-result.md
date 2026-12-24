# 构建期作用域栈优化结果

## 结论

Builder 直接沿递归构建关系传递 `parentScopeIndex`，移除了按 parent Statement 全表查找父作用域的实现；Lambda 同时改为先登记 `operator()` body scope，再构建 children。该顺序修复保证离开 Lambda 内的嵌套 Block 后，后续位置仍能沿父索引查回 Lambda 作用域。

GCC 15.3 `bits/stdc++.h` 的 9 轮交替 A/B 曾记录 `Build statements` 中位数 **88 → 76 ms**。2026-12-24 复核发现该分项使用逐声明整数毫秒累加，存在截断，因此 **12 ms / 13.6% 的阶段收益结论撤回，不再作为有效证据**。完整 Parse 中位数 **1045 → 1034 ms** 仍是历史观测，但两边总耗时范围重叠，不能证明固定端到端收益；独立插桩测得的父查找 self-time 约 13.2 ms 仅说明原操作成本上限。详见 `declaration-stage-analysis-2026-12-24.md`。

## 测量方法

- 基线：父提交 `5c497727`；候选：`perf/scope-build-stack` 当前工作区。
- Windows，Qt 5.15.18 static Release，GCC 15.3 + libstdc++，C++17。
- 输入：`TestCppParserStandardLibrary::test_standard_library_parse_baseline`，主文件包含 `<bits/stdc++.h>`。
- 两边各预热一次，再运行 9 轮；奇数轮候选先运行，偶数轮基线先运行。
- 直接运行 Release，设置 `LC_ALL=C` 和 `QT_QPA_PLATFORM=offscreen`，不设置 `REDPANDA_PARSER_PROFILE`，不在 gdb 下计时。
- 下表单位均为 ms；每轮 Statement 数量均为 **61356**。

| 轮次 | 基线完整 Parse | 候选完整 Parse | 基线 Build statements | 候选 Build statements |
| --- | ---: | ---: | ---: | ---: |
| 1 | 1024 | 1022 | 83 | 76 |
| 2 | 1045 | 1034 | 88 | 76 |
| 3 | 1051 | 1020 | 91 | 73 |
| 4 | 1053 | 1040 | 87 | 78 |
| 5 | 1033 | 1032 | 86 | 75 |
| 6 | 1049 | 1034 | 92 | 77 |
| 7 | 1032 | 1031 | 88 | 79 |
| 8 | 1040 | 1048 | 88 | 76 |
| 9 | 1063 | 1052 | 93 | 74 |
| **中位数** | **1045** | **1034** | **88** | **76** |

候选在 8/9 轮中当轮完整 Parse 较快，第 8 轮慢 8 ms。旧 Build statements 分项使用截断累计，不再作为主结论；完整 Parse 只报告实际中位数，不外推固定节省比例。

## 各阶段中位数

| 版本 | Preprocess | Tokenize | Parse declarations | Build statements | Declaration 合计 | 完整 Parse |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 基线 | 326 | 115 | 299 | 88 | 604 | 1045 |
| 候选 | 317 | 119 | 304 | 76 | 595 | 1034 |

单位均为 ms。阶段各自取 9 次样本的中位数，不能将各列中位数相加后当作某一次实际运行的总时间。

## 正确性与回归

- Release 全量 CTest：7/7 通过。
- Debug 全量 CTest：7/7 通过，新增的 parentIndex、包含关系和构建顺序断言未触发。
- `TestCppStatementBuilder`：Release/Debug 均 34/34 通过。
- 新增 `test_lambda_scope_registration_precedes_body`：旧实现无法在内嵌 Block 后的 `after` 位置查回 Lambda `operator()` scope，新实现通过。
- 标准库公开声明、跨 root 重扫一致性由 Release 全量 Parser 测试覆盖并通过；9 轮 Statement 数量没有变化。

已实施方案见 `../../design/parser/history/scope-build-stack-2026-12-23.md`。
