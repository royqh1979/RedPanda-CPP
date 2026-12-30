# bits/stdc++.h 完整解析性能基线

> **2026-12-24 分项口径警告：** 本文历史表格中的 `Parse declarations` 和 `Build statements` 使用逐声明整数毫秒累加，均为低估值，不得用于阶段占比或收益归因；`Declaration 合计`、其它阶段和完整 Parse 不受此问题影响。修正证据与真实结构见 `declaration-stage-analysis-2026-12-24.md`。

## 1. 场景与方法

- 第 5 节旧对照提交：`48119372 Fix std::function evaluation`；最新验收工作区见第 9 节。
- 工具链：GCC 15.3 + libstdc++ 与 Clang 23.1.5 + libc++ 分别测量，C++17，Qt 5 Release；直接运行 `test-cppparser`，不使用 gdb。
- 测试入口：`TestCppParserStandardLibrary::test_standard_library_parse_baseline`。
- 输入主文件包含 `<bits/stdc++.h>`，并声明、使用 `std::vector<std::string>`。
- 正式基线为连续三次完整解析；`completeParseMs` 不包含测试初始化和清理。

```sh
LC_ALL=C QT_FORCE_STDERR_LOGGING=1 ./test-cppparser \
  --suite=TestCppParserStandardLibrary test_standard_library_parse_baseline
```

直接运行时必须设置 `LC_ALL=C`，确保编译器以英文输出 include 搜索路径标记；否则测试可能在 parse 前因无法提取路径而失败。

另设 `REDPANDA_PARSER_PROFILE=1` 采集一次详细调用结构。详细插桩会明显放大 tokenize 等阶段耗时，不能与正式基线直接比较。

## 2. 2026-12-04 多 Occurrence Replay 验收

- 对照工作区：`e5759187` 及 boundary 多 occurrence replay 修复。
- 工具链和测试方法不变；Release、Debug 全量回归均为 7/7 通过。
- 三次 Statement 数量均为 **61348**。真实重复包含用例在两个 occurrence 上均 replay，Statement 数量稳定。

| 次数 | Preprocess | Tokenize | Parse declarations | Build statements | Declaration 合计 | 完整解析 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 315 | 102 | 302 | 75 | 586 | 1006 |
| 2 | 308 | 103 | 337 | 76 | 623 | 1036 |
| 3 | 309 | 102 | 289 | 78 | 575 | 987 |
| **中位数** | **309** | **102** | **302** | **76** | **586** | **1006** |

单位均为 ms。完整解析中位数与上一工作区的 1004 ms 基本一致；该对照不是相邻提交 A/B，不作精确收益归因。

## 3. 2026-12-04 GNU restrict 修复验收

- 对照工作区：`1da6ccad` 及 GNU `__restrict` / `__restrict__` 声明解析修复。
- 工具链和测试方法与下述旧基线一致；Release、Debug 全量回归均为 7/7 通过。
- 三次 Statement 数量均为 **61348**。

| 次数 | Preprocess | Tokenize | Parse declarations | Build statements | Declaration 合计 | 完整解析 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 306 | 98 | 301 | 83 | 590 | 996 |
| 2 | 305 | 101 | 304 | 85 | 596 | 1004 |
| 3 | 325 | 105 | 311 | 86 | 616 | 1048 |
| **中位数** | **306** | **101** | **304** | **85** | **596** | **1004** |

单位均为 ms。本次完整解析中位数比下述旧基线高 35 ms（约 3.6%），但两个工作区之间包含其它主干变化，且未做相邻提交 A/B，不能把差异归因于本次修复。

## 4. 无插桩对照基线

| 次数 | Preprocess | Tokenize | Parse declarations | Build statements | Declaration 合计 | 完整解析 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 308 | 99 | 268 | 88 | 557 | 967 |
| 2 | 301 | 101 | 276 | 92 | 568 | 973 |
| 3 | 299 | 100 | 273 | 93 | 568 | 969 |
| **中位数** | **301** | **100** | **273** | **92** | **568** | **969** |

单位均为 ms。声明合计不包含预处理和 tokenize；完整解析还包含其它工作，因此不等于表中各阶段之和。

文档中 `20925702` 的旧基线为完整解析 930 ms、preprocess 301 ms、tokenize 100 ms、声明解析 245 ms、statement 构建 88 ms。当前中位数相对旧值增加 39 ms（约 4.2%），其中声明解析增加 28 ms、statement 构建增加 4 ms。两个提交之间包含累计功能变化，该差异不能直接归因于 `48119372`；精确回归分析需要另行做相邻提交 A/B 构建。

## 5. 头文件耗时

三次 `PARSE_FILE_TIMING` 的中位数如下。该值是单文件 inclusive 时间，包含其子阶段，不能跨文件求和。

| 文件 | 中位数（ms） | 三次原始值（ms） |
| --- | ---: | --- |
| `bits/hashtable.h` | 55 | 55、58、54 |
| `bits/stl_algobase.h` | 35 | 38、30、35 |
| `bits/hashtable_policy.h` | 22 | 22、19、22 |
| `bits/shared_ptr_base.h` | 17 | 17、19、17 |
| `bits/random.h` | 13 | 13、14、13 |
| `sstream` | 13 | 12、13、13 |
| `bits/random.tcc` | 12 | 11、12、12 |
| `bits/stl_tempbuf.h` | 11.5 | 11、12 |
| `bits/stl_vector.h` | 10 | 9、12、10 |
| `bits/stl_bvector.h` | 10 | 9、11 |

`bits/std_function.h` 不在最高耗时文件中；本轮整体基线不能用来推断 `std::function` 专项修复的收益或代价。

## 6. 详细调用结构

一次 `REDPANDA_PARSER_PROFILE=1` 运行得到：

- 完整解析 1073 ms；preprocess 308 ms、tokenize 186 ms、声明解析 271 ms、statement 构建 103 ms。
- 预处理：`openInclude` 73.2 ms、`handleInclude` 84.7 ms、`expandLine` 80.1 ms、`evaluateIf` 52.9 ms、`readFile` 37.6 ms。以上均包含嵌套工作，不能相加。
- Statement builder：`createStatementMs` 90.9 ms，其中 `autoTypeMs` 38.2 ms；`MERGE_DECLARATION_PROFILE` 31.9 ms。
- Resolver：`resolveType` 103.9 ms / 3897 次，`resolveSegments` 93.0 ms / 2849 次，`declarationLookup` 12.9 ms / 6297 次，`declarationBindings` 6.1 ms / 1870 次。
- Resolver self-time 较分散：`parseTypeNameSegments` 6.9 ms、`resolveSegments` 5.1 ms、`resolveType` 4.2 ms、`findDeclaration` 3.7 ms、`declarationBindings` 2.3 ms。
- Statement model：60753 次 add，共 10.6 ms。

当前没有单一占总耗时多数的 resolver self-time 尖峰。后续优化应先做相邻提交 A/B，区分累计功能成本与具体改动收益；不得用跳过必要类型解析来降低数字。

## 7. 2026-12-04 编译器扩展修复验收

本次使用两个独立 Release 构建目录，GCC 与 Clang 分别运行三次 `test_standard_library_parse_baseline`。两套工具链的耗时和 Statement 数量不合并统计；Release、Debug 全量回归均为 7/7 通过。

### GCC 15.3 + libstdc++

| 次数 | Preprocess | Tokenize | Parse declarations | Build statements | Declaration 合计 | 完整解析 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 316 | 103 | 305 | 79 | 590 | 1011 |
| 2 | 306 | 101 | 282 | 79 | 563 | 972 |
| 3 | 307 | 101 | 272 | 78 | 555 | 965 |
| **中位数** | **307** | **101** | **282** | **79** | **563** | **972** |

单位均为 ms。三次 Statement 数量均为 **61363**。完整解析中位数比第 2 节的 1006 ms 低 34 ms；这不是相邻提交的严格 A/B，不能把差异全部归因于静态集合分派。

Statement 比第 2 节净增 15 项已逐项核对：`numeric_limits<unsigned __int128>` 恢复 9 个合法静态函数及各自 `__func__`，共新增 18 项；同时不再生成 2 个错误的 `__volatile__::__asm__` 局部 Statement 和 1 个误命名的 `__int128` 成员，净变化为 +15。其它文本差异包括 `__inline__` 不再混入返回类型，以及部分共享 Statement 的导航声明位置更新为实际可解析的位置。

### Clang 23.1.5 + libc++

| 次数 | Preprocess | Tokenize | Parse declarations | Build statements | Declaration 合计 | 完整解析 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 332 | 90 | 85 | 102 | 400 | 824 |
| 2 | 330 | 90 | 87 | 105 | 407 | 829 |
| 3 | 337 | 91 | 88 | 105 | 407 | 837 |
| **中位数** | **332** | **90** | **87** | **105** | **407** | **829** |

单位均为 ms。三次 Statement 数量均为 **57135**。两套标准库的 Statement 模型和头文件实现不同，不能用 GCC 的 61363 与 Clang 的 57135 判断解析完整性。

## 8. 2026-12-08 using-namespace 补全修复验收

本次修复只改变查询期的 using 名称查找，不改变声明解析规则。GCC 与 Clang 分别使用独立 Release 构建；Release、Debug 全量回归均为 7/7 通过。

### GCC 15.3 + libstdc++

| 次数 | Preprocess | Tokenize | Parse declarations | Build statements | Declaration 合计 | 完整解析 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 291 | 102 | 280 | 76 | 556 | 950 |
| 2 | 294 | 101 | 300 | 73 | 577 | 974 |
| 3 | 304 | 100 | 298 | 73 | 575 | 981 |
| **中位数** | **294** | **101** | **298** | **73** | **575** | **974** |

单位均为 ms。三次 Statement 数量均为 **61363**。完整解析中位数与第 7 节的 972 ms 基本一致；这不是相邻提交 A/B，不作精确性能归因。

### Clang 23.1.5 + libc++

首次冷运行出现完整解析 4749 ms、preprocess 4273 ms 的离群值。随后连续三次稳定结果如下：

| 次数 | Preprocess | Tokenize | Parse declarations | Build statements | Declaration 合计 | 完整解析 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 315 | 90 | 77 | 100 | 383 | 791 |
| 2 | 310 | 90 | 77 | 98 | 387 | 789 |
| 3 | 308 | 90 | 83 | 101 | 393 | 793 |
| **中位数** | **310** | **90** | **77** | **100** | **387** | **791** |

单位均为 ms。三次 Statement 数量均为 **57135**。完整解析中位数低于第 7 节的 829 ms；这不是相邻提交 A/B，不能将差异归因于本次查询期修复。

## 9. 2026-12-08 函数参数与后缀结构化验收

本次将 `args` 统一为纯参数列表，cv/ref/variadic 由 Statement 属性保存，显示层直接消费结构化字段。Release、Debug 全量回归均为 7/7 通过。

### GCC 15.3 + libstdc++

| 次数 | Preprocess | Tokenize | Parse declarations | Build statements | Declaration 合计 | 完整解析 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 302 | 98 | 285 | 73 | 562 | 964 |
| 2 | 292 | 95 | 294 | 75 | 572 | 961 |
| 3 | 293 | 95 | 281 | 77 | 563 | 953 |
| **中位数** | **293** | **95** | **285** | **75** | **563** | **961** |

单位均为 ms。三次 Statement 数量均为 **61363**。完整解析中位数与第 8 节的 974 ms 接近；这不是相邻提交 A/B，不作精确性能归因。

### Clang 23.1.5 + libc++

| 次数 | Preprocess | Tokenize | Parse declarations | Build statements | Declaration 合计 | 完整解析 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 331 | 89 | 79 | 106 | 394 | 816 |
| 2 | 310 | 87 | 81 | 103 | 392 | 790 |
| 3 | 309 | 89 | 84 | 103 | 396 | 795 |
| **中位数** | **310** | **89** | **81** | **103** | **394** | **795** |

单位均为 ms。三次 Statement 数量均为 **57135**。完整解析中位数与第 8 节的 791 ms 接近；这不是相邻提交 A/B，不能将差异归因于本次结构化调整。

## 10. 2026-12-23 elaborated type 声明修复验收

本次修复 `struct Node value;` 和类体内 `struct Node *next;` 的声明分派，使它们进入普通声明产生式。GCC 15.3 + libstdc++，C++17，Qt 5 Release；三个独立进程各执行一次 `test_standard_library_parse_baseline`，直接运行并设置 `LC_ALL=C`，不使用详细 profile 插桩。

首次冷运行为完整解析 3007 ms、预处理 2306 ms，属于明显离群值，不纳入下表稳定结果。

| 次数 | Preprocess | Tokenize | Parse declarations | Build statements | Declaration 合计 | 完整解析 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 315 | 104 | 339 | 80 | 637 | 1057 |
| 2 | 313 | 104 | 291 | 80 | 580 | 999 |
| 3 | 308 | 101 | 289 | 80 | 572 | 983 |
| **中位数** | **313** | **104** | **291** | **80** | **580** | **999** |

单位均为 ms。三次 Statement 数量均为 **61366**。第 9 节旧记录的完整解析中位数为 961 ms、Statement 为 61363；本次中位数高 38 ms（约 4.0%），Statement 多 3 项，但两个工作区之间包含其它主干变化，不是相邻提交 A/B，不能把耗时或数量差异直接归因于本次修复。

本次专项 StatementBuilder、语法资源、补全/类浏览器和 Rename 测试均通过；Release 与 Debug 全量 CTest 均为 **7/7** 通过。完整标准库目标、根切换和重扫一致性检查随 Release 全量目标通过。

## 11. 2026-12-23 CppParsingOptions 配置统一验收

本次将解析语言、GCC/Clang 家族、C 标准和 C++ 标准统一为 Preprocessor 持有的 `CppParsingOptions`，并迁移既有标准查询。工具链、输入和运行方法与第 10 节相同；三个独立 Release 进程直接运行，设置 `LC_ALL=C`，无详细 profile 插桩和并发构建。

| 次数 | Preprocess | Tokenize | Parse declarations | Build statements | Declaration 合计 | 完整解析 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 320 | 108 | 306 | 88 | 609 | 1038 |
| 2 | 336 | 108 | 301 | 88 | 599 | 1044 |
| 3 | 327 | 107 | 308 | 85 | 604 | 1040 |
| **中位数** | **327** | **108** | **306** | **88** | **604** | **1040** |

单位均为 ms。三次 Statement 数量均为 **61366**，与第 10 节一致，接口重构未改变本场景解析结果。完整解析中位数比第 10 节的 999 ms 高 41 ms（约 4.1%），预处理、tokenize、声明解析和 Statement 构建中位数分别变化 +14、+4、+15、+8 ms；两个工作区不是同进程严格 A/B，不能把这些波动全部归因于配置快照成本。

配置专项覆盖默认 C++17、C/C++ 标准隔离、C 版本宏后缀、Clang 探测、reset 保留语言和 C++23 指令行为。Release 与 Debug 全量 CTest 均为 **7/7** 通过，完整标准库目标随 Release 通过。

## 12. CppParsingOptions 相邻提交交替 A/B

为核对第 11 节单批测量约 4.1% 的差异，使用当前提交 `b0f20b8a` 与父提交 `3149cc38` 建立两个独立 Release 构建。两者使用相同 Qt、GCC 15.3 + libstdc++、C++17 和测试输入；先各预热一次，再交替执行 9 轮，奇数轮当前提交先运行，偶数轮父提交先运行。预热不计入结果，所有轮次均通过，Statement 均为 **61366**。

| 轮次 | 父提交完整 Parse（ms） | 当前提交完整 Parse（ms） |
| --- | ---: | ---: |
| 1 | 1010 | 981 |
| 2 | 978 | 986 |
| 3 | 983 | 968 |
| 4 | 974 | 983 |
| 5 | 1015 | 980 |
| 6 | 974 | 1026 |
| 7 | 1020 | 992 |
| 8 | 994 | 984 |
| 9 | 983 | 985 |
| **中位数** | **983** | **984** |

阶段中位数如下，单位均为 ms：

| 构建 | Preprocess | Tokenize | Parse declarations | Build statements | Declaration 合计 | 完整解析 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 父提交 | 311 | 101 | 278 | 79 | 568 | 983 |
| 当前提交 | 311 | 100 | 282 | 79 | 570 | 984 |

当前提交第 6 轮 tokenize 为 144 ms、完整解析为 1026 ms，是该轮离群值；中位数不受单轮离群值支配。当前与父提交完整解析中位数只差 **1 ms（约 0.1%）**，阶段差异也处于本轮波动范围内。第 11 节的 4.1% 差异在相邻提交交替测量中未复现，因此没有证据表明统一配置快照造成可辨识的 Parse 性能回退，不据此增加额外优化或缓存。

## 13. 2026-12-23 C/C++ typedef 身份与 Rename 验收

本次实现 C/C++ typedef 身份、多 declarator、匿名 derivations、elaborated 查找和 Rename。GCC 15.3 + libstdc++、C++17、Qt 5 Release，三个独立进程直接运行，设置 `LC_ALL=C`，无详细插桩和并发构建。

首版实现为识别同名 using 重新声明，对每条 using alias 都执行完整目标类型解析，导致 Statement 构建达到 170–173 ms、完整 Parse 为 1122/1146/1136 ms。随后先使用声明文本排除目标名不同的 alias，只对可能同名的少数情况执行解析，不改变其它语义。

| 次数 | Preprocess | Tokenize | Parse declarations | Build statements | Declaration 合计 | 完整解析 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 302 | 107 | 305 | 95 | 610 | 1020 |
| 2 | 306 | 108 | 291 | 91 | 595 | 1011 |
| 3 | 309 | 107 | 282 | 92 | 591 | 1008 |
| **中位数** | **306** | **108** | **291** | **92** | **595** | **1011** |

单位均为 ms。按目标名预筛后，Statement 构建中位数从首版约 172 ms 降至 92 ms，完整 Parse 从首版约 1136 ms 降至 1011 ms。与第 12 节配置统一后的 984 ms 相比高 27 ms（约 2.7%）；这不是同进程严格 A/B，且本次包含此前未解析的独立 typedef 和新的身份处理，不把全部差值解释为单一指令成本。

三次 Statement 数量均为 **61356**，比第 12 节净少 10。该值是 C++ 同名冗余别名折叠与此前遗漏的独立 typedef 恢复解析共同形成的净变化，不声称恰好只删除 10 项。完整标准库公开接口、根切换和重扫一致性测试通过。

专项覆盖 `Node, *PNode`、独立前置 typedef、C/C++ 普通与 elaborated 查找、const 前后位置、匿名 struct/union/enum 指针与数组、多 TU Rename、C tag/typedef 独立 Rename 和 Undo/Redo。Release 与 Debug 全量 CTest 均为 **7/7** 通过。

## 14. using alias RHS 构建期解析移除

第 13 节虽通过目标名预筛消除了普遍性能开销，但同名 elaborated using 仍调用完整 Resolver。该操作并非语义所需：`using Node = struct Node` 直接生成 declaration-only Class candidate 并复用 `mergeDeclaration()`；无前置 Class 时同样创建 incomplete Class。普通 typedef/using alias 只保存目标 TypeInfo，Builder 不查找或解析 RHS。

新增测试覆盖无前置 `using Standalone = struct Standalone` 后与后续定义合并，以及 `using UnknownAlias = MissingType` 不依赖目标存在。语法资源同步覆盖无前置 elaborated using。

最终三个独立 Release 进程结果如下，工具链和输入不变，设置 `LC_ALL=C`，无并发构建：

| 次数 | Preprocess | Tokenize | Parse declarations | Build statements | Declaration 合计 | 完整解析 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 309 | 112 | 293 | 83 | 585 | 1009 |
| 2 | 314 | 115 | 293 | 86 | 585 | 1016 |
| 3 | 319 | 115 | 286 | 87 | 588 | 1024 |
| **中位数** | **314** | **115** | **293** | **86** | **585** | **1016** |

单位均为 ms，Statement 三次均为 **61356**。Statement 构建中位数由第 13 节的 92 ms 降至 86 ms；完整 Parse 与第 13 节的 1011 ms 相差 5 ms，属于本轮波动。首版约 172 ms 的构建成本已不再存在，且实现不依赖 RHS 查找或实例化。

## 15. 2026-12-28 C++17 结构化绑定与基础 CTAD 验收

工具链：GCC 15.3.0（`D:/MinGW`）+ libstdc++、C++17、Qt 5 Release，入口 `test_standard_library_parse_baseline`（Tokenize 已并入 Preprocess 故为 0）。CTAD 验收用相邻两个已编译 exe（基线为 CTAD 前的 `master` 合并 `b41aea39`）同目录交错各跑 8 轮，去前 2 轮取后 6 轮中位数，无并发构建；设置 `LC_ALL=C`，无详细插桩。

| 指标 | CTAD 前基线 | CTAD 实现 | 差值 |
| --- | ---: | ---: | ---: |
| Preprocess (ms) | 219.50 | 216.50 | −3.00 |
| Parse declarations (ms) | 96.31 | 97.43 | +1.12 |
| Build statements (ms) | 133.98 | 135.50 | +1.52 |
| 完整 Parse completeParseMs (ms) | 463.50（范围 456–491） | 464.00（范围 456–477） | +0.50 |

完整 Parse 中位数差 **0.5 ms（约 0.1%）**，处于波动范围内；两侧 Statement 数均为 **61,277**（CTAD 不为标准库产生额外 Statement）。为消除普通非模板初始化变量的无效 `findStatement` 查找，CTAD 入口先用首 token 为 `{`/`(` 做零分配预筛；预筛前初版 Build statements 曾达约 140 ms 中位数，预筛后回落到约 135 ms。

测试覆盖 `test_cpp17_ctad`（自定义类模板隐式/显式 guide、`{}`/`()` 初始化、成员类型求值、guide 修改后文件失效重解析替换、未绑定模板形参拒绝回退）与 `test_standard_library_ctad`（真实 libstdc++ `std::pair` 推出 `<int,double>`，tuple/vector/array 的参数包/initializer_list/包大小常量形式回退裸类名且不泄漏未绑定形参）。

## 16. 2026-12-29 作用域列级查询与重命名修复验收

工具链：GCC 15.3.0（`E:/workspaces/contributes/mingw/mingw64-15.3`）+ libstdc++、C++17、Qt 5.15 Release，入口 `test_standard_library_parse_baseline`（Tokenize 已并入 Preprocess 故为 0），设置 `LC_ALL=C` 前台无并发单独运行 5 次取中位数。

| 指标 | 5 次原始值 | 中位数 | 参考前次（第 15 节） |
| --- | --- | ---: | ---: |
| Preprocess (ms) | 195, 198, 201, 195, 200 | 198 | 216.50 |
| Tokenize (ms) | 0, 0, 0, 0, 0 | 0 | 0 |
| Parse declarations (ms) | 89.21, 91.24, 90.56, 96.87, 92.34 | 91.24 | 97.43 |
| Build statements (ms) | 128.63, 130.65, 131.23, 140.32, 131.21 | 131.21 | 135.50 |
| 完整 Parse completeParseMs (ms) | 428, 436, 440, 448, 440 | 440（区间 428–448） | 464.00（区间 456–477） |

完整 Parse 与最近基线（第 15 节 464 ms、statement-hierarchy 记录 432–439 ms）相比处于既有波动区间，无回退。`STDLIB_TEST_STATEMENTS` 为 **62,441**（较 61,231/61,277 增加约 1.2k），来源是 `else {` 现在建立独立 `DeclarationKind::Block` 与作用域（此前 `else` 块未单独成 Block）以及独立 `{}` 块不再被前一条变量声明吞并而正常登记 Block，属于补齐原本缺失的作用域节点而非新增符号；测试内断言全部通过。
## 17. 2026-12-29 声明区间收尾移除与作用域树索引重构验收

工具链：GCC 15.3.0（`E:/workspaces/contributes/mingw/mingw64-15.3`）+ libstdc++、C++17、Qt 5.15 Release，入口 `test_standard_library_parse_baseline`（Tokenize 已并入 Preprocess 故为 0），设置 `LC_ALL=C` 前台无并发单独运行 5 次取中位数，未开启详细 profile 环境变量。

| 指标 | 5 次原始值 | 中位数 | 第 16 节基线中位数 |
| --- | --- | ---: | ---: |
| Preprocess (ms) | 198, 196, 196, 194, 199 | 196 | 198 |
| Tokenize (ms) | 0, 0, 0, 0, 0 | 0 | 0 |
| Parse declarations (ms) | 87.32, 92.36, 91.24, 91.83, 89.33 | 91.24 | 91.24 |
| Build statements (ms) | 125.63, 133.59, 131.09, 131.64, 128.30 | 131.09 | 131.21 |
| 完整 Parse completeParseMs (ms) | 426, 437, 434, 433, 432 | 433（区间 426–437） | 440（区间 428–448） |

完整 Parse 中位数 433 ms 较第 16 节基线 440 ms 低 7 ms，Parse declarations 与 Build statements 中位数均与基线持平（差异 < 0.2 ms），无性能回退。开启 `REDPANDA_PARSER_PROFILE=1` 观测 `SCOPES_PROFILE` 作用域插入耗时约 1.50–1.64 ms（20,337 次插入，含函数原型参数作用域登记）。

`STDLIB_TEST_STATEMENTS` 为 **62,435**（第 16 节为 62,441，净少 6 个 Statement）。函数原型参数作用域只写入 `CppScopes` 查询结构，不额外创建 Statement；数量净变化来自非花括号普通 `else` 以 `Expression` 子语句挂在所属 if Block 下而不再由外层块循环拆成独立的顶层节点，以及函数原型不再把后续独立块并入自身。

回归与测试：Qt 5.15 Release 与 Debug 均 `all-test-targets` 构建成功且 `ctest --output-on-failure` **7/7** 通过；另在本地独立部署的 MSYS2 官方 Qt 6.12.1-3 运行库/头文件构建下完整运行 `test-cppparser`（16 个套件）、`test-editor`（6 个套件）、`test-refactor`、`test-widgets` 全部 0 失败，原 CI 失败场景 `test_completion_after_type_is_suppressed` 在去掉测试侧 `freeze()` 后连跑 30 次全部通过。新增覆盖槽包括 `TestCppStatementBuilder` 的 `test_scope_ranges_contract_and_prototype_blocks`、`test_scope_lookup_position_matrix`、`test_scope_control_bodies_brace_variants`、`test_cpp_scopes_invariants_and_nonmonotonic_handles`、`test_scope_parameter_positions_and_shadowing`、`test_scope_large_sibling_and_nested_blocks`、`TestCppParser::test_find_scope_statement_cross_file_and_boundaries` 与 `TestCppRefactor::test_rename_scope_boundary_and_prototype_cases`。

## 18. 2026-12-29 reparse 职责与批量调度重构验收

- 分支 `refactor/editor-reparse-ownership`（基线提交 `d62de6c5` 之后 11 个线性提交）。测试入口：`TestCppParserStandardLibrary::test_standard_library_parse_baseline`（`<bits/stdc++.h>` + `std::vector<std::string>` 使用）。
- 编译器/标准库：`D:/MinGW` GCC 15.3.0 + libstdc++，C++17，Qt 5.15 静态 Release，`REDPANDA_PARSER_STDLIB_TEST=ON`、`REDPANDA_PARSER_STDLIB_MINGW_ROOT=D:/MinGW`。直接运行 Release `test-cppparser.exe`，不在 gdb 下计时，未开启 `REDPANDA_PARSER_PROFILE`，`LC_ALL=C`。Tokenize 已并入 Preprocess（故 Tokenize 为 0）。
- **完整门禁（先 Release 后 Debug）**：两者均 `all-test-targets` 构建成功并执行全量 `ctest --output-on-failure`（无筛选），Release **7/7 通过**（53.08s），Debug **7/7 通过**（138.27s），覆盖 `test-editor`、`test-widgets`、`test-problemset`、`test-file-search`、`test-refactor`、`test-cppparser`（含标准库测试）、`test-qsynedit`。

当前 HEAD 单独连跑 5 次无插桩完整 Parse 结果：

| 指标 | 5 次原始值 | 中位数 | 第 17 节参考（编译器目录 `E:/.../mingw64-15.3`） |
| --- | --- | ---: | ---: |
| Preprocess (ms) | 213, 219, 209, 221, 221 | 219 | 196 |
| Tokenize (ms) | 0, 0, 0, 0, 0 | 0 | 0 |
| Parse declarations (ms) | 98.28, 96.57, 95.15, 100.74, 99.69 | 98.28 | 91.24 |
| Build statements (ms) | 137.99, 140.99, 135.85, 144.32, 143.29 | 140.99 | 131.09 |
| 完整 Parse completeParseMs (ms) | 466, 474, 458, 483, 482 | 474（区间 458–483） | 433（区间 426–437） |
| Statement 数 | 62,435 × 5 | 62,435 | 62,435 |

第 17 节测量使用的是另一编译器目录 `E:/workspaces/contributes/mingw/mingw64-15.3`，本节为 `D:/MinGW`，跨目录/跨场次中位数偏高不作为回退证据（同 `D:/MinGW` 的第 15 节基线为 464 ms、区间 456–491，与本场重叠）。为判定代码本身是否引起 Parse 变化，另做同机同选项相邻 A/B：用 `git worktree` 构建 `d62de6c5` 基线 `test-cppparser`（同一 `D:/MinGW`、同一 Qt5 静态 Release 配置），与当前 HEAD 各自在自身构建目录下交错运行 **9 轮**，去前 2 轮预热取后 7 轮中位数，两边测试均 0 失败：

| 指标 | 基线 `d62de6c5` 中位数（区间） | 当前 HEAD 中位数（区间） | 差值 |
| --- | ---: | ---: | ---: |
| Preprocess (ms) | 211（203–220） | 207（202–214） | −4.00 |
| Tokenize (ms) | 0 | 0 | 0 |
| Parse declarations (ms) | 96.30（93.52–98.91） | 97.04（94.84–98.58） | +0.74 |
| Build statements (ms) | 139.10（135.56–142.06） | 140.70（136.86–141.37） | +1.60 |
| 完整 Parse completeParseMs (ms) | 464（452–470） | 463（456–471） | −1.00 |
| Statement 数 | 62,435 | 62,435 | 0 |

全 9 轮（不去预热）的 `completeParseMs` 中位数为 461 → 463 ms（+2 ms），同样区间重叠。结论：本次 reparse/调度/开关重构与重构起点相比标准库完整 Parse **基本持平、无性能回退**，Statement 数量完全一致；A/B 的原始日志与测量目录为一次性临时产物，临时 worktree 与基线构建目录测量后已清理，本节表格保留全部原始样本与中位数可复核计算。

## 19. 2026-12-30 语义虚函数属性与 `is_final` 修正 Parse profile

- 工具链/标准库：`D:/mingw` GCC 15.3 + libstdc++（标准库验收固定根目录，测试内 `configureStandardLibraryParser` 配置 C++17），Qt 5.15.18 静态 Release（编译器 GCC 8.1.0），`REDPANDA_PARSER_STDLIB_TEST=ON`、`REDPANDA_PARSER_STDLIB_MINGW_ROOT=D:/mingw`。Tokenize 已并入 Preprocess（故 Tokenize 为 0）。
- 方法：测试入口 `TestCppParserStandardLibrary::test_standard_library_parse_baseline`（输入 `<bits/stdc++.h>` + `std::vector<std::string>`）；修改前源码构建的基线二进制先连跑 5 次（第 1 次含冷启动 IO 预热），实现修改后同一构建目录原地重编再连跑 5 次。直接运行 `test-cppparser.exe` 不开 gdb，不设 `REDPANDA_PARSER_PROFILE`，环境 `LC_ALL=C QT_FORCE_STDERR_LOGGING=1 QT_QPA_PLATFORM=offscreen`。

修改前 5 次原始样本（Run 1 为冷启动）：

| 指标 | Run 1 | Run 2 | Run 3 | Run 4 | Run 5 | 5 次中位数 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Preprocess (ms) | 4402 | 199 | 198 | 197 | 192 | 198 |
| Tokenize (ms) | 0 | 0 | 0 | 0 | 0 | 0 |
| Parse declarations (ms) | 93.49 | 93.73 | 93.81 | 91.67 | 90.11 | 93.49 |
| Build statements (ms) | 131.52 | 138.55 | 133.32 | 130.12 | 129.00 | 131.52 |
| Declaration 合计 (ms) | 240 | 247 | 243 | 238 | 234 | 240 |
| 完整 Parse completeParseMs (ms) | 4643 | 448 | 442 | 435 | 427 | 442 |

修改后 5 次原始样本：

| 指标 | Run 1 | Run 2 | Run 3 | Run 4 | Run 5 | 5 次中位数 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Preprocess (ms) | 199 | 194 | 210 | 205 | 196 | 199 |
| Tokenize (ms) | 0 | 0 | 0 | 0 | 0 | 0 |
| Parse declarations (ms) | 91.08 | 90.46 | 91.51 | 94.76 | 92.26 | 91.51 |
| Build statements (ms) | 135.34 | 135.06 | 135.73 | 139.85 | 132.95 | 135.34 |
| Declaration 合计 (ms) | 242 | 241 | 242 | 250 | 240 | 242 |
| 完整 Parse completeParseMs (ms) | 442 | 436 | 453 | 456 | 437 | 442 |

结论：修改前后完整 Parse 的 5 次中位数均为 **442 ms**，热运行区间重叠（修改前 427–448 ms、修改后 436–456 ms），Build statements 中位数 131.52 → 135.34 ms 在运行波动内，Statement 数两次测量均为 **62,435** 完全一致，标准库 Parse 无性能回退。
