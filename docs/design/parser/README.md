# Parser 设计文档

## 阅读顺序

1. `cppparser-design.md`：声明解析、Statement、作用域、导航和项目引用查找。
2. `cpppreprocessor-design.md`：预处理、边界、ReplayRecord、文件变化和缓存。
3. `cpptype-evaluation-design.md`：类型解析、模板绑定、表达式求值和重载选择。
4. `statement-design.md`：Statement 类系、所有权、occurrence、失效、namespace 和可见性。
5. `parser-lifecycle-design.md`：Configuration/Session/Registry、并发、Editor 关闭和应用退出。

这些文档描述当前设计和实现约束，不按提交记录重复堆砌修改过程。

`implementation-review.md` 单独记录已经核实的文档/实现不一致及待讨论项；审查结论未确认前，不直接改写对应设计语义。

## 核心解析

### CppParser

`cppparser-design.md` 覆盖：

- Token、TokenCursor 和声明级递归下降；
- DeclarationInfo、StatementBuilder 和声明/定义合并；
- StatementModel、作用域和源码位置；
- 普通表达式中的 lambda 导航；
- 当前主文件正确性与逐 TU Refactor 边界；
- 基本 profile 约定。

### CppPreprocessor

`cpppreprocessor-design.md` 覆盖：

- Session 与跨轮 Registry 的职责；
- 边界内外、跨边界祖先和 ReplayRecord；
- include 处理、宏环境、有序前缀和文件变化；
- Statement 的声明/定义归属及失效；
- 缓存与性能约束。

### 类型与表达式求值

`cpptype-evaluation-design.md` 覆盖：

- 有限模板实例化、别名和模板绑定；
- 主模板与特化选择；
- 类型转换、函数调用和重载候选；
- Eval 上下文、缓存、终止和失败语义。

### Statement 与 namespace

`statement-design.md` 统一原来的 namespace 唯一实体与透明性文档，并扩展为 Statement 通用设计，覆盖：

- Statement 类系、StatementModel 所有权和 StatementFactory；
- StatementOccurrence、declaration/definition 来源与部分失效；
- 命名/匿名/inline namespace；
- InlineAliasStatement 和直接父级投影；
- 直接 children、InlineAlias、补全和视图；不另设 namespace 专用索引。

### 状态与生命周期

`parser-lifecycle-design.md` 统一原来的状态分类、并发审查和关闭/退出文档，覆盖：

- Configuration、Session、Registry；
- clear/reset/reconfigure/invalidate 契约；
- Parser 的 shared_ptr/weak_ptr 所有权；
- public 查询与 private `do*` 的并发分工；
- Editor 隐藏、批量打开关闭、Close All 和应用退出。

## 测试与验收

- `testing/syntax-coverage.md`：按语法类别记录支持、部分支持、不支持、未覆盖及测试证据。
- `testing/replay-scenarios.md`：预处理边界、Replay、失效、Statement 生命周期和缓存命中的场景清单。
- `testing/public-api-baseline.md`：C/C++ 公开接口独立基准、生成来源、编译开关和 eval profile。
- `testing/compiler-extension-audit.md`：GCC/Clang 扩展 token 审计工具、已验证形式和语义边界。

性能基线与结果不放设计文档，统一由 `docs/profile/README.md` 索引。

## 方案与历史材料

- `history/statement-hierarchy-2026-12-28.md`：Statement 单继承叶子类系、`familyMask`、字段下沉、`templatePattern` 指针化、去 downcast helper（第一批）与补全临时字段移出 AST、`usageCount` 持久计数修复（第二批）的已实施归档（含内存、Parse 与补全微基准 A/B 实测摘要；第三批 `StatementKind` 双轨收敛计划未实施）。
- `history/refactor-scope-and-keyword-cleanup-2026-12-29.md`：参数重命名与作用域/光标边界覆盖矩阵、类/构造连带析构与不可改符号显式拒绝、旧 `CppKeywords`/`KeywordType` 表删除与 `lookupCppKeyword` 扶正、`findScopeAtLine` 删除并统一 `(line, ch)` 查询的已实施归档。
- `history/nonmember-operator-evaluation-2026-12-09.md`：非成员二元运算符查找、统一候选评分和模板推导一致性的已实施方案。
- `proposals/cpp17-support-plan.md`：按能力分层扩展 C++17 的后续计划，不代表所有列举能力已经实现。
- `history/gcc-triviality-builtins-2026-12-27.md`：GCC triviality 内建与 `std::is_trivially_*` 标准 trait 短路求值的实施方案、GCC 15.3 实测基准及 533 项差分对拍结论（结论为保留 GCC 侧这 3 个内建的 `__has_builtin` 为 0）。
- `proposals/parser-incremental-performance-plan.md`：以独立 A/B 验收的计时修正、auto Token 范围复用、构造函数识别和宏展开局部优化；统一 Token 流另行设计。
- `proposals/unified-token-stream-design.md`：统一 Token 流当前已实施设计（Session 内 `QStringView` `PreprocessedToken` 列表、`FileBoundary` 边界、`preprocess` 直接生成、Parser 用 `TokenCursor` 直接消费、仅小段持久 Token 物化、Replay/失效清理与测试快照口径）。
- `proposals/unified-token-stream-test-migration.md`：测试先行的生产消费者审计、语义字段矩阵、旧测试到新 Token 输出断言的逐槽位映射及步骤 5 退役矩阵。
- `proposals/virtual-override-and-reference-reuse-design.md`：已确认的两步方案（步骤 A 先修 parser 语义 `Virtual`/`Override` 属性、合并与 triviality/abstract 消费；步骤 B 再做 CppRefactor Find/Rename 目标集合统一、锁与快照一致性、internal linkage 跨 TU 身份和 MainWindow 入口收敛）。
- `history/unified-token-stream-core-algorithms-2026-12-25.md`、`history/unified-token-stream-step1-2-interfaces-2026-12-25.md`、`history/unified-token-stream-step3-directive-macro-design-2026-12-25.md`：已实施步骤的历史算法与接口方案归档（其中侧表/Layout/Whitespace/冻结 Batch 等设想已被当前实现取代，现状见上方主设计文档）。
- `history/macro-argument-preexpansion-reuse-2026-12-24.md`：函数宏实参在单次调用内最多预展开一次、各普通替换位置复用结果的已实施方案及性能限制。
- `history/preprocessor-lazy-tokenization-2026-12-24.md`：普通行只扫描位置、标识符以 `fromRawData` 查宏、命中后才物化 Token 的已实施方案及验收。
- `history/statement-ownership-tree-2026-12-23.md`：删除全局扁平 Statement 容器，由作用域树持有实体，并按 FileInfo 快照执行两阶段 occurrence 失效；含 bits 重建验收。
- `history/include-return-boundary-ancestor-2026-12-23.md`：进入与返回 FileBoundary 均记录 boundaryAncestor，修复嵌套 include 后声明归属错位及 windows.h 失效残留。
- `history/resolver-evaluation-cache-2026-12-23.md`：统一空绑定的 ResolvedType 缓存身份，并在 Builder 单次 auto 只读求值期间启用局部缓存；含实测限制。
- `history/scope-build-stack-2026-12-23.md`：使用 Builder 递归构建栈直接传递 parentScopeIndex，移除父 Statement 全表查找，并统一 Lambda 先登记祖先再构建后代的顺序；含实施验收入口。
- `history/elaborated-type-and-typedef-2026-12-23.md`：elaborated type、C/C++ typedef 身份、多 declarator、匿名类型内部名称及 Rename 的已实施规则与验收矩阵。
- `history/parsing-options-2026-12-23.md`：统一 C/C++ 语言、语言标准和 GCC/Clang 配置快照的已实施记录，为后续按语言区分的声明规则提供单一输入。
- `history/statement-identity-query-2026-12-10.md`：当前符号直接 Statement、按需前缀解析和逐符号 Trace 的已实施方案。
- `history/repeated-unprotected-boundary-replay-2026-12-04.md`：boundary 多 occurrence replay、逐次条件校验和整体重启的已实施方案及验收范围。
- `history/parser-reparse-unification-2026-11-25.md`：统一重解析、多 TU 和 include paths 的已实施方案及审核记录。
- `history/implementation-review-2026-11-25.md`：D01–D12 已解决的设计/实现一致性审查。
- `history/cppparser-rewrite-design.md`：声明级递归下降重写前的方案比较、现状问题与历史实施记录。
- `history/parse-time-declaration-merge.md`：Parse 阶段声明/定义合并实验及验收过程。
- `history/parser-rewrite-handoff.md`：Parser 重写阶段交接与历史性能记录。

proposal 和历史材料不得覆盖核心文档中已经核实的现状；新方案被接受并实施后，先把规则合并到对应核心文档，再以完成日期归档方案和实施记录。
