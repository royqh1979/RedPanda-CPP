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
