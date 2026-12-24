# Resolver 单次求值缓存结果

## 结论

空 TemplateBindings 现在直接表示为空绑定帧，同一 EvaluationContext 中重复的无绑定类型解析可以命中 ResolvedType 缓存。Builder 的每次 auto 初始化求值使用独立、模型只读的 EvaluationContext，因此启用既有 Declaration、Member 和 ResolvedType 缓存；不跨不同 auto 声明共享结果。

新增测试在旧实现上失败：相同无绑定类型第二次 `resolveInstance()` 后，缓存项由 1 增至 2；修改后连续两次 `resolveInstance()` 和一次 `resolve()` 均复用同一缓存项，声明结果不变。

详细插桩确认重复工作减少，但 9 轮无插桩 A/B 没有显示稳定端到端提速。结论应表述为**修正缓存身份并减少重复操作，整体性能基本持平**，不能把 Parse 中位数波动归为优化收益。

## 正确性

- 新增 `test_type_resolution_cache_reuses_empty_bindings`：旧实现失败，新实现通过。
- 非空绑定、缓存开关和模型变化测试通过。
- auto/range-for、局部 using 和 Lambda 返回类型定向测试通过。
- Release 全量 CTest：7/7 通过。
- Debug 全量 CTest：7/7 通过。
- 所有 Parse/Eval A/B 运行均通过测试自身的类型与声明断言，Statement 始终为 **61356**。

## Parse A/B

环境：Windows，Qt 5.15.18 static Release，GCC 15.3 + libstdc++，C++17。基线为 `8d4f0fb2`，候选为 `perf/resolver-evaluation-cache` 工作区。两边各预热一次，再交替运行 9 轮；直接运行 Release，设置 `LC_ALL=C`，不启用详细 profile。

> 下列声明解析/构建分项为旧整数毫秒累计低估值；1 ms 的 Build statements 差异不得用于归因。完整 Parse 和独立 Eval 结论不受此问题影响。见 `declaration-stage-analysis-2026-12-24.md`。

| 轮次 | 基线完整 Parse | 候选完整 Parse | 基线 Build statements | 候选 Build statements |
| --- | ---: | ---: | ---: | ---: |
| 1 | 1038 | 1019 | 64 | 68 |
| 2 | 1042 | 1028 | 76 | 70 |
| 3 | 999 | 1004 | 69 | 71 |
| 4 | 1034 | 993 | 69 | 71 |
| 5 | 1004 | 1006 | 70 | 73 |
| 6 | 1018 | 975 | 72 | 68 |
| 7 | 1028 | 1019 | 73 | 78 |
| 8 | 1056 | 1050 | 75 | 78 |
| 9 | 1056 | 1037 | 75 | 77 |
| **中位数** | **1034** | **1019** | **72** | **71** |

单位均为 ms。各阶段中位数如下：

| 版本 | Preprocess | Tokenize | Parse declarations | Build statements | Declaration 合计 | 完整 Parse |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 基线 | 324 | 116 | 307 | 72 | 592 | 1034 |
| 候选 | 311 | 111 | 306 | 71 | 589 | 1019 |

Build statements 仅相差 1 ms，且采样区间重叠；完整 Parse 的 15 ms 中位数差主要伴随 Preprocess/Tokenize 波动，不能全部归于本次缓存修改。

## STL Eval A/B

每组同样预热并交替运行 9 轮。下表是各场景中位数之和，用于汇总整组趋势，不表示一次用户操作耗时。

| 场景组 | 基线 | 候选 | 变化 |
| --- | ---: | ---: | ---: |
| 容器，39 个表达式 | 18.4704 ms | 18.6779 ms | +1.12% |
| 运算符，7 个表达式 | 1.5812 ms | 1.5981 ms | +1.07% |
| 传统 algorithm，95 个表达式 | 62.2700 ms | 61.3743 ms | -1.44% |

逐场景结果有正有负，三组变化方向不一致，均未形成可宣称的稳定收益。容器中的部分解引用表达式变快，但 vector/deque 等若干部件访问略慢；algorithm 的 array 场景总体较快，部分 int 和无序容器场景略慢。详细 profile 只用于确认操作次数，不能用其插桩耗时替代上述正式结果。

## 重复操作变化

单次详细插桩 Parse 的调用计数：

| 操作 | 基线 | 候选 | 变化 |
| --- | ---: | ---: | ---: |
| `resolveType` | 3657 | 3495 | -162 |
| `resolveSegments` | 2673 | 2499 | -174 |
| 声明查找 | 5827 | 5566 | -261 |
| 成员候选查找 | 597 | 566 | -31 |
| 特化选择 | 868 | 784 | -84 |
| 绑定建立 | 1813 | 1668 | -145 |

对应插桩 `autoType` 为 40.44 → 40.96 ms，未缩短；这进一步说明减少调用次数不等于端到端收益，可能受到缓存键生成、哈希和测量波动影响。

## 保留范围与后续

本次保留有确定语义边界和调用次数证据的实现，但不宣称性能提升。文件失效的全模型遍历、static_cast 重复解析和继承成员签名遍历均不在本次扩大处理。后续优化应继续以无插桩交替 A/B 判断实际价值。

已实施方案见 `../../design/parser/history/resolver-evaluation-cache-2026-12-23.md`。
