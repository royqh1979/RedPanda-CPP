# Parser 增量性能优化结果

状态：实施中。设计与各阶段验收约束见 `../../design/parser/proposals/parser-incremental-performance-plan.md`。

## 1. 测量环境

- Windows，Qt 5.15.18 Static Release，GCC 15.3/libstdc++，C++17。
- 输入为 `TestCppParserStandardLibrary::test_standard_library_parse_baseline`。
- 直接运行 `test-cppparser`，设置 `LC_ALL=C`，正式基线不启用详细 profile。
- 日志保存在 R: 内存盘；不同负载和不同构建中的单次耗时只作结构参考，正式优化收益使用预热后的交替 A/B。

## 2. GCC 实现对照与计时口径复核

同机当前实现五次完整 Parse 为 949、970、961、973、1338 ms，Statement 均为 61321。GCC 15.3 的 `-fsyntax-only` 和完整静态链接没有复现“静态链接始终只需 0.641 秒”的固定差距，因此不把不同命令或计时口径的直接差值作为优化收益。

GCC 15.3 源码确认的主要结构差异：

- libcpp 在 UTF-8 字节缓冲区上扫描，标识符在词法阶段驻留为 `cpp_hashnode`，宏状态直接保存在节点/Token 标志中。
- include、宏展开和 Token 输出由统一的 `cpp_get_token` 流水线连接；C++ parser 再缓存紧凑的 `cp_token`。
- 两边声明解析均为递归下降并使用 tentative parsing，不存在“GCC 不回溯、本方完全试探”的本质差异。
- 本方的文件读取、UTF-8 解码和按行拆分合计约 39 ms / 333 个文件；ByteArray→QString 不是主要成本。
- 本方仍存在 expanded QStringList、join、再次分词、auto 初始化器重新分词和文本化宏状态等累计成本。

## 3. 阶段一：Declaration 分项纳秒累计

`parseDeclarations` 和 `buildStatements` 已改为累计 `nsecsElapsed()`，输出前统一换算毫秒；总阶段计时不变。

首次 Release 验收：

| Preprocess | Tokenize | 成功声明解析 | Statement 构建 | Declaration 合计 | 完整 Parse | Statement |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 277 | 101 | 390.470 | 146.352 | 554 | 933 | 61321 |

单位除 Statement 外均为 ms。分项之和与 Declaration 合计合理对应，旧“时间缺口”不再出现。本阶段只修正测量，不宣称性能收益。

原始日志：`R:/parser-incremental-stage1-release.log`。

## 4. 阶段二：auto 初始化器 Token 范围复用

声明解析保存普通初始化器、结构化绑定和 range-for 的 end-exclusive TokenRange；Builder 持有同一 Tokenizer 的只读引用，Evaluator 的递归入口显式传递表达式终点。已删除 auto 求值专用 `initializerEvaluationText`、lambda 文本占位、split、重新 Tokenize 和 relocate。原始 initializerText 继续用于常量值和展示。

新增测试先在旧实现上通过，覆盖嵌套 `>>`、多 declarator 和 lambda auto 推导；既有 range-for、局部 using、lambda 位置、模板和运算符测试保持不变。StatementBuilder 38 项、ExpressionEvaluator 19 项、DeclarationParser 42 项、TypeResolver 52 项专项均通过。

一次详细 profile 中，C++ Token 创建由 677945 降为 675379，减少 2566 个重复 Token。六轮交替详细测量的 autoType：

- 基线：41.2508、40.7673、40.3660、44.1402、43.2912、44.2731 ms，中位数 **42.2710 ms**；
- 候选：40.1777、40.1507、40.6486、43.3377、41.2249、41.0680 ms，中位数 **40.8583 ms**。

目标阶段中位数减少约 **1.41 ms**。九轮无插桩 A/B 受到两轮系统干扰，完整 Parse 中位数为 **969 → 966 ms**，只支持“端到端基本持平”，不宣称稳定总收益。Statement 均为 61321。该改造同时删除重复求值路径，收益限制已保留。

原始日志：`R:/parser-auto-baseline-ab2.log`、`R:/parser-auto-candidate-ab2.log` 及 autoType 交替测量输出。

## 5. 阶段三：构造函数识别语境门控

`parseDeclSpecifierSeq()` 新增 `allowConstructor` 语境参数，只有 `parseSimpleDeclaration()` 传入 true；参数、alias RHS、类型名等默认 false。允许时仍要求尚未取得类型且非 typedef，保留 constexpr、explicit、inline 构造函数行为。

DeclarationParser 42 项和 StatementBuilder 38 项专项通过。相同详细 profile 结构下：

- 识别调用由 **128471 → 38666 次**；
- self-time 由约 **14.8 → 4.8 ms**；
- Statement 均为 61321。

当前二进制同时包含 auto 范围复用，因此上述调用次数和 self-time 用于验证本阶段直接效果，不把累计端到端差异全部归因于门控。

原始日志：`R:/parser-constructor-gating-detailed.log`。

## 6. 回归与后续阶段

计时修正后的 Release 全量 CTest 为 **7/7**。auto 和构造函数门控合入后的 Release/Debug 全量回归在宏展开阶段结束后统一执行。

宏展开局部优化尚未形成最终结果。完成后追加测试、原始样本、Statement/类型一致性和收益限制；不得用详细插桩运行替代无插桩 A/B。
