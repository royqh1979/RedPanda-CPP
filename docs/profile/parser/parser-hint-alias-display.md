# Parser Hint 别名显示的 Parse 验收

## 场景

- 日期：2026-12-09。
- 工具链：GCC 15.3 + libstdc++，Qt 5.15.18 静态 Release。
- 修改：`TypeInfo` 增加弱引用别名显示元数据，parser hint 选择性保留或展开别名。
- 测试：`TestCppParserStandardLibrary::test_standard_library_parse_baseline`，完整包含 `<bits/stdc++.h>`；直接运行时设置 `LC_ALL=C`。
- 原始日志：`R:/parser-hint-alias-parse-{1,2,3}.log`。

## 结果

三次完整 Parse 分别为 **1020、955、955 ms**，中位数 **955 ms**；Statement 数均为 **61363**。
与本功能合入前同机近期对照 996 ms 相比没有负向趋势，但两次运行不是相邻提交交替 A/B，不作精确收益归因。

Release、Debug 全量回归均为 7/7 通过。Debug 还覆盖并修正了空文档硬编码宏提示的非法位置访问。

## Function tooltip 候选绑定

随后将 receiver 绑定和各候选绑定接入 function tooltip。相同 Parse 用例三次为 **970、967、968 ms**，
中位数 **968 ms**，Statement 数仍为 **61363**。原始日志为
`R:/function-tip-binding-parse-{1,2,3}.log`。该变化不改变 Parse 语义，测量用于排除意外开销。

## 显示内容生成 profile

测试 `test_standard_library_call_display_profile` 使用同一 GCC 15.3 + libstdc++ Release 环境，
覆盖 parser hint 和 function tooltip。Parse、表达式求值、候选查找和实参匹配均在计时前完成；
`prettyPrintCall()` 只负责 hover 的显示内容，`functionCallDisplay()` 负责 function tooltip 每个候选的
结构化显示内容。Editor 的其它工作不纳入此 profile。

每个场景重复 20 次并取中位数，再执行 3 轮；下表为三轮中位数的代表值，单位换算为微秒。

| 场景 | 显示生成耗时（μs） |
|---|---:|
| parser：list::remove | 19.3 |
| parser：list::size | 4.2 |
| parser：map::at | 15.3 |
| function：remove（有实参，全部候选） | 63.8 |
| function：remove（空实参，全部候选） | 62.5 |
| function：list::begin（全部候选） | 574.8 |
| function：map::at（全部候选） | 54.5 |

`begin()` 是明显高项，成本集中在生成 `iterator/const_iterator` 的实际返回类型；其它候选组目前均
低于约 70 μs。该结果只用于显示生成，不代表完整 Editor 响应时间。若后续优化该场景，应进一步拆分
返回值解析与文本格式化，不预先引入跨调用缓存。

原始日志为 `R:/call-display-profile-{1,2,3}.log`。测试由现有 `REDPANDA_PARSER_STDLIB_TEST` 开关控制，
默认 OFF。Editor 末尾只拼接文件和行号，控件只做 HTML 转义与排版，因此无需为此显示规则单独测量；
如需评估完整交互延迟，应另行测量表达式提取、求值、候选匹配和绘制，不能与本文数据混用。

可用 `REDPANDA_CALL_DISPLAY_CASE` 按场景名过滤，`REDPANDA_CALL_DISPLAY_REPEAT` 修改重复次数；
配合 `REDPANDA_PARSER_PROFILE=1` 和 `REDPANDA_PARSER_TRACE=1` 可采集单场景 Resolver 数据。

## 候选间共享 EvaluationContext

初版 function tooltip 为每个候选分别创建 Resolver/EvaluationContext，且临时 `EvalResult.type` 为空，
因此每个候选都要重新展开返回类型。`begin()` 的 iterator/const_iterator 链尤其明显。

改为 `functionCallDisplays()` 批量入口后，同一批候选共享一次加锁、一个 Resolver 和一个
EvaluationContext，但保留各自的 Statement 和绑定帧。前后使用同一 Release 场景对照：

| 场景 | 共享前（μs） | 共享后（μs） | 变化 |
|---|---:|---:|---:|
| function：remove | 63.7 | 60.5 | -5.0% |
| function：remove（空实参） | 63.5 | 60.6 | -4.6% |
| function：begin | 580.8 | 356.5 | -38.6% |
| function：map::at | 52.8 | 47.5 | -10.0% |

`begin()` 两个候选的 `resolveType` 从 56 降为 37，`resolveSegments` 从 32 降为 21，特化选择从 37
降为 21，绑定从 65 降为 40，声明查找从 72 降为 44。收益来自共享 allocator/_Node_traits 等中间链；
iterator 与 const_iterator 的最终结果仍分别计算，并通过集合断言防止串结果。

原始日志为 `R:/call-display-shared-{1,2,3}.log`，插桩对照为
`R:/call-display-begin{,-shared}-trace.log`。
