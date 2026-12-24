# Statement 作用域树所有权与失效清理结果

## 结论

StatementModel 的全局扁平 `StatementList mStatements`、`statements()` 和 `dumpAll()` 已删除，没有替代全局 Statement 容器。Statement 由根 StatementMap 和 children 组成的 owning scope tree 唯一持有；parentScope、InlineAlias target、FileInfo、TypeInfo 和位置索引继续使用弱引用。

文件失效不再扫描全模型。Preprocessor 替换 FileInfo 时保留本轮旧 FileInfo 快照，Parser 按 include 闭包和快照取得候选，先移除匹配 occurrence，再从子到父删除无剩余来源的节点。Parser 显式重建头文件层级时同步失效旧 include 闭包，修复嵌套 replay 与 Statement 状态不一致。

## 正确性

- 全仓库无 StatementModel 全局 StatementList、`StatementModel::statements()` 或 `statementList().statements()` 调用。
- StatementBuilder：35/35，通过；新增强制删除 owned 子树后 weak 引用失效且 count 归零的测试。
- ParserInvalidation：32/32，通过；覆盖部分 declaration/definition 失效、跨 TU 切换、namespace 和 include 闭包。
- 新增 `test_standard_library_bits_invalidation_rebuild`：直接失效 bits/stdc++.h 后完整重扫，Statement 数量与声明身份恢复。
- Release 全量 CTest：7/7 通过。
- Debug 全量 CTest：7/7 通过。
- Refactor、widgets、Editor 和 PreprocessorInclude 的独立 replay 场景均通过。

## Parse A/B

环境：Windows，Qt 5.15.18 static Release，GCC 15.3 + libstdc++，C++17。基线为 `3654ac1f`，候选为 `refactor/statement-ownership-tree` 工作区。两边预热后交替运行 9 轮，设置 `LC_ALL=C`，关闭详细 profile。Statement 每轮均为 **61356**。

> 下列 `Parse declarations`/`Build statements` 为旧整数毫秒累计低估值，只保留为历史记录，不用于精确归因；完整 Parse 基本持平的结论不受影响。见 `declaration-stage-analysis-2026-12-24.md`。

| 轮次 | 基线完整 Parse | 候选完整 Parse | 基线 Build statements | 候选 Build statements |
| --- | ---: | ---: | ---: | ---: |
| 1 | 996 | 972 | 76 | 63 |
| 2 | 1009 | 1008 | 69 | 66 |
| 3 | 992 | 995 | 68 | 68 |
| 4 | 998 | 1021 | 70 | 67 |
| 5 | 1014 | 984 | 73 | 65 |
| 6 | 1001 | 977 | 69 | 72 |
| 7 | 994 | 1001 | 68 | 70 |
| 8 | 988 | 1003 | 77 | 67 |
| 9 | 1028 | 1025 | 76 | 66 |
| **中位数** | **998** | **1001** | **70** | **67** |

单位均为 ms。各阶段中位数：

| 版本 | Preprocess | Tokenize | Parse declarations | Build statements | Declaration 合计 | 完整 Parse |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 基线 | 311 | 113 | 293 | 70 | 578 | 998 |
| 候选 | 318 | 103 | 298 | 67 | 573 | 1001 |

Build statements 中位数减少 3 ms，但完整 Parse 增加 3 ms，阶段波动方向不一致。结论是 **Parse 总体基本持平**，不宣称首扫提速。

## STL Eval A/B

容器 39 个表达式的场景中位数总和为 **19.1465 → 18.6371 ms（-2.66%）**。逐场景有正有负，可报告小幅改善，但不能外推为所有表达式固定收益。

传统 algorithm 95 个表达式的场景中位数总和为 **63.0717 → 47.0370 ms（-25.42%）**。该测试计时区域原先包含一次全模型 Statement 扫描来定位 Lambda，本次按删除全局列表的要求改成主文件 FileInfo；因此这项变化主要反映**测试装置本身的开销修正**，不得作为生产 Resolver/Evaluator 的 25% 提速宣传。两组测试的类型与声明断言全部通过。

## bits/stdc++.h 失效与重建

每个版本独立运行 3 次。旧实现使用原全局列表；候选使用 FileInfo 候选、两阶段删除和显式层级失效。

| 轮次 | 基线失效 | 候选失效 | 基线重扫 | 候选重扫 |
| --- | ---: | ---: | ---: | ---: |
| 1 | 322 | 123 | 980 | 971 |
| 2 | 347 | 131 | 985 | 959 |
| 3 | 334 | 141 | 980 | 985 |
| **中位数** | **334** | **131** | **980** | **971** |

单位均为 ms。失效中位数减少 **203 ms（60.8%）**；重扫中位数差 9 ms，不作为独立收益。

旧实现三次重扫后均由 61356 增至 **65210**，测试失败；候选三次均恢复 **61356**，并能继续找到 `std::vector` 和主文件变量 `lst`。因此本项同时是正确性修复和失效清理收益。

## 复现与限制

- Parse：`TestCppParserStandardLibrary::test_standard_library_parse_baseline`。
- 容器/algorithm：对应 `*_eval_profile` 测试，使用现有 `RedPandaIDE/test/resources/stdlib/compare_eval_profiles.py` 比较日志。
- 失效：`test_standard_library_bits_invalidation_rebuild`，记录 `invalidateBitsMs` 和 `reparseAfterBitsInvalidationMs`。
- 所有正式测量直接运行 Release，设置 `LC_ALL=C`，不在 gdb 下计时。

已实施方案见 `../../design/parser/history/statement-ownership-tree-2026-12-23.md`。
