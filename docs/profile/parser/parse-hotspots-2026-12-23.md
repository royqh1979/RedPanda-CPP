# 2026-12-23 Parser 完整 Parse 热点分析

> **2026-12-24 复核：** 本文第 2 节的 `Parse declarations`/`Build statements` 以及所有基于旧分项差值的缺口判断已失效，根因是逐声明整数毫秒截断。顶层失败、析构和循环控制也已在后续复核中排除，不要重复测量。真实结构和后续顺序见 `declaration-stage-analysis-2026-12-24.md`；Preprocess、Tokenize、Declaration 合计和完整 Parse 仍有效。

## 1. 场景与方法

- 当前工作区包含 C/C++ typedef 身份处理和 Builder 不解析 alias RHS 的实现。
- GCC 15.3 + libstdc++，C++17，Qt 5 Release。
- 输入为 `TestCppParserStandardLibrary::test_standard_library_parse_baseline`，主文件包含 `<bits/stdc++.h>`。
- 直接运行测试，设置 `LC_ALL=C`，不在 gdb 下计时。
- 无插桩基线来自第 14 节：完整 Parse 中位数 **1016 ms**，Statement **61356**。
- 详细 profile 设置 `REDPANDA_PARSER_PROFILE=1`；声明 self-time 使用单独的 `REDPANDA_PARSER_DECLARATION_PROFILE=ON` Release 构建。
- 插桩会放大 Tokenize 等阶段耗时，只用于分析相对结构，不与无插桩总时间作收益计算。各 inclusive 时间包含子调用，不能相加。

## 2. 阶段结构

| 测量 | Preprocess | Tokenize | Parse declarations | Build statements | 完整 Parse |
| --- | ---: | ---: | ---: | ---: | ---: |
| 无插桩中位数 | 314 | 115 | 293 | 86 | 1016 |
| 通用详细 profile | 317 | 192 | 316 | 87 | 1119 |
| 声明 self-time 构建 | 314 | 200 | 337 | 87 | 1149 |

单位均为 ms。三次 Statement 数量均保持 61356。

单文件 inclusive 耗时较高的包括 `bits/hashtable.h`、`bits/stl_algobase.h`、`bits/hashtable_policy.h`、`bits/shared_ptr_base.h` 和 `sstream`。这些时间包含各自子文件和子阶段，不能跨文件求和。

## 3. 声明解析 self-time

| 产生式/操作 | Self-time（ms） | 调用/备注 |
| --- | ---: | --- |
| `parseDeclarator` | 42.0 | 尚需继续拆分具体循环和字符串操作 |
| `parseDeclSpecifierSeq` | 41.1 | 不包含子产生式 |
| `parseTypeName` | 21.2 | inclusive 27.5 ms |
| `parseSimpleDeclaration` | 20.7 | 38247 次，失败 13663 次 |
| 构造函数识别 | 15.3 | 128475 次调用 |
| 模板原文处理 | 9.9 | 12362 次 source、11708 次 normalized |
| 参数解析 | 9.7 | inclusive 53.7 ms |
| 模板实参 | 5.0 | inclusive 7.3 ms |

声明试探失败占 `parseSimpleDeclaration` 调用的约 35.7%。失败主要可能来自函数体内表达式与声明的区分，但当前没有按失败位置拆分耗时，不能直接把全部失败当成浪费，也不能为提高成功率而放宽声明识别。

## 4. Statement 构建与 Resolver

- `createStatement`：67.8 ms，其中 `autoType` 41.9 ms。
- 声明合并：32.8 ms，尚未区分候选查找和属性合并。
- Scope 插入：2.2 ms；父作用域查找：13.2 ms，14661 次插入。
- StatementModel add：10.2 ms，61356 项。
- Resolver `resolveType` inclusive：111.3 ms / 3657 次；`resolveSegments` inclusive 98.8 ms。

Resolver self-time 较分散：类型分段 8.0 ms、`resolveType` 5.3 ms、`resolveSegments` 5.1 ms、声明查找 3.4 ms、绑定 2.5 ms。没有一个 self-time 热点占总 Parse 大头。构建期模型仍在变化，不能直接把查询期 memo 复制到 auto 推导路径。

## 5. Preprocessor 与 Tokenizer

Preprocessor 的 inclusive 时间：

- `handleInclude` 88.3 ms，`openInclude` 77.1 ms；
- `expandLine` 80.9 ms / 176216 次；
- `evaluateIf` 53.2 ms / 27229 次，其中 `expandCondition` 36.8 ms；
- `readFile` 40.5 ms / 333 次；
- `replaceComments` 23.6 ms；
- `handleDefine` 10.9 ms / 32069 次。

这些阶段互相嵌套，当前没有 Preprocessor self-time，不宜据此选择单点优化。

Tokenizer 插桩下：`addToken` 43.5 ms / 677948 次、Preprocessor token 27.5 ms、identifier 22.4 ms、operator 18.7 ms、advance 15.4 ms、startsWith 8.6 ms。`addToken` 同时包含括号配对、Token/QString 构造和向量追加；需要分配/扩容专项测量，不能把 43.5 ms 全归为 vector 成本。

## 6. 优化候选与顺序

### A. Scope 父节点查找（已实施）

原实现按 parent Statement 正向扫描全部节点。最终方案没有只做反向扫描，而是利用 Builder 的递归构建关系直接传递 `parentScopeIndex`，并统一祖先先登记、后代后构建的顺序；Lambda 的登记顺序错误也一并修正。

- 插桩测得原父查找成本为 13.2 ms / 14661 次插入，只用于确定优化上限。
- 旧记录中的 Build statements 减少 12 ms 使用错误累计口径，已撤回；完整 Parse 中位数减少 11 ms 仍区间重叠，不能证明固定收益。
- Statement 数量保持 61356，Release/Debug 全量回归通过。
- 结果见 `scope-build-stack-result.md`，已实施方案见 `../../design/parser/history/scope-build-stack-2026-12-23.md`。

### B. 减少构造函数识别调用

`parseDeclSpecifierSeq()` 每轮都调用 `isConstructorDeclaration()`，共 128475 次，self-time 15.3 ms。可研究在已经取得类型或当前 token 明显不可能是构造函数名时跳过试探。

- 上限约 15 ms，但实际收益取决于前置判断成本。
- 必须覆盖 `explicit`、`constexpr`、类内/类外、限定名、模板、析构函数、操作符及 deduction guide。
- 不与 Scope 优化合在同一提交，否则无法区分收益和回归。

### C. 后续测量（2026-12-24 更新）

- 声明分项先改为纳秒累计；旧“缺口”已证明主要来自整数毫秒截断，不再重复排查。
- 顶层失败路径已测得约 0.74 ms，不再把 13659 次内部失败作为优化候选。
- 下一步拆 `CppSyntaxParser` 和 `parseDeclarator` 内部 self-time，不再重复 Parser/DeclarationInfo 析构或循环控制。
- Preprocessor 增加 self-time，区分 include、宏展开、条件表达式和文件读取的直接成本。
- 声明合并拆分为候选查找与属性合并；auto 分开测 Tokenize/Eval。
- Tokenizer 测量分配、扩容和 QString 拷贝后再考虑 reserve 或存储结构调整。

暂不建议：跳过 auto 推导、在构建期直接复用查询期缓存、按 STL 名称特判、减少必要 Statement 或放宽错误声明识别。这些做法可能降低数字，但会直接破坏正确性。

## 7. 验收约束

每项优化单独实施：设计审核 → 回归测试 → Release/Debug 全量通过 → 同场景无插桩交替 A/B → Statement 和公开 API 一致性检查。没有可重复收益时不合入；任何性能收益都不得以减少必要语义信息为代价。
