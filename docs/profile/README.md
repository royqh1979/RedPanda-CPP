# Red Panda C++ 性能文档总览

## 1. 文档职责

本文是性能基线、分析报告、优化结果和配套工具的总入口。`AGENTS.md` 只链接本文，不再逐项罗列性能文档。

性能数据应记录测试环境、场景、采样方法和限制；不同提交和机器的数值不得直接混为同一基线。

## 2. QSynEdit 编辑性能

### 基线与分析

- `qsynedit/qsynedit-edit-performance-baseline.md` — Document 与 Document+View 完整基线。
- `qsynedit/qsynedit-edit-performance-report.md` — 热点分析与优化建议。
- `qsynedit/qsynedit-edit-performance-tools.md` — profile 脚本、输入输出与使用方法。
- `qsynedit/qsynedit-token-cache-tools.md` — token 缓存与超长行绘制/查询 profile 场景、汇总脚本与运行方法。
- `qsynedit/qsynedit-token-cache-baseline.md` — token 缓存优化前的普通代码核心场景、超长行附加场景与编辑保护基线。
- `qsynedit/qsynedit-token-cache-result.md` — token 缓存第一阶段结果（普通代码查询/绘制核心收益、内存与编辑保护、一次性长行测量留档）。
- `qsynedit/qsynedit-syntax-state-slim-result.md` — SyntaxState/IndentInfo 精简与收敛比较优化结果，附跨行复用、op 重放与栈缓冲被否原型的实测依据。
- `qsynedit/qsynedit-stackless-autoindent-result.md` — 从 SyntaxState 移除 indents 栈改用预热缓存 token 反推 auto-indent 的评估否定结果（普通代码热缩进慢约 3 倍且仍有差异，并提前暴露折叠冻结缝合窗口缺陷）。
- `qsynedit/qsynedit-autoindent-avg-cost-result.md` — 保留 `indents` 栈下去除每行 syntaxer 克隆与多行粘贴 `startLine` 增量复用的 auto-indent 平均耗时优化结果（完整调用平均 ~11 µs → ~2.5 µs/次结果 100% 一致；800 行连续 `#define` 块粘贴 ~15.8 ms → ~2.9–3.0 ms 恢复线性）。
- `qsynedit/qsynedit-autoindent-paste-tools.md` — 多行粘贴 auto-indent 缩放探针源码、临时构建运行脚本与输出格式说明。
- `qsynedit/qsynedit-lineflags-indent-result.md` — C++ lineFlags/层级净差级联与去 indents 栈 auto-indent 结果（putLine 快约 57%–76%，含已知 Input{ 子组与差分说明）。
- `qsynedit/qsynedit-lineflags-indent-tools.md` — lineFlags/级联缩进基准与缩进差分 dump 探针源码、交替 A/B 脚本与运行说明。

### 导出

- `qsynedit/qsynedit-exporter-baseline.md` — HTML/RTF 输出尺寸与导出耗时基线。
- `qsynedit/qsynedit-exporter-result.md` — HTML 尺寸优化、RTF 兼容处理、逐行语义高亮统一及复测结果。

### 优化结果

- `qsynedit/qsynedit-pending-layout-incremental-result.md` — pending 调度优化。
- `qsynedit/qsynedit-bulk-setline-layout-result.md` — 大批量 SetLine 布局优化。
- `qsynedit/qsynedit-delete-reparse-result.md` — 删除后的重解析范围优化。
- `qsynedit/qsynedit-bulk-insert-deferred-result.md` — 批量插入 deferred 重解析优化。
- `qsynedit/qsynedit-bulk-fold-delete-result.md` — 折叠块批量删除优化。
- `qsynedit/qsynedit-reparse-loop-result.md` — 重解析内循环优化。
- `qsynedit/qsynedit-semantic-highlight-identity-result.md` — 语义高亮终端成员身份求值的绘制、Parse 与完整 Eval 对照。
- `qsynedit/qsynedit-document-memory-tools.md` — Document 内存与编辑/折行/序号查询探针与跨 ref 对比脚本说明（不注册 CTest）。
- `qsynedit/qsynedit-document-memory-result.md` — lineSeq 存活位图、字形/布局 `QVector<int>` 与字形起始位置 `PackedIntList`（2B/4B 紧凑 COW 列表）的内存与性能对照结果（含解包视图与逐次 resize 中间方案被否依据）。

## 3. C++ Parser

- `parser/declaration-pattern-baseline.md` — 声明期特化模式范围的 parse/eval 对照。
- `parser/std-function-eval-baseline.md` — `std::function` 调用与赋值的求值基线、热点和复现方法。
- `parser/bits-stdcpp-parse-baseline.md` — GCC 15.3 与 Clang 23.1.5 分开测量的 `bits/stdc++.h` 完整解析基线、阶段成本与头文件热点。
- `parser/declaration-stage-analysis-2026-12-24.md` — Declaration 整数毫秒累计缺陷、纳秒复核后的真实结构、已排除候选及历史结论影响。
- `parser/incremental-performance-result.md` — GCC 实现对照、分项计时修正及 auto/声明/宏展开增量优化的分阶段验收记录。
- `parser/parse-hotspots-2026-12-23.md` — 当前完整 Parse 的声明 self-time、预处理器、Tokenizer、Statement/Resolver 热点及分步优化候选。
- `parser/preprocessor-lazy-tokenization-result.md` — 普通行位置扫描、首个宏后才物化 Token 的 9 轮交替 A/B 与收益边界。
- `parser/macro-argument-preexpansion-reuse-result.md` — 单次函数宏调用内复用参数预展开结果的调用次数验证及性能持平结论。
- `parser/scope-build-stack-result.md` — Builder 构建栈传递 parentScopeIndex 的 9 轮交替 A/B、Lambda 顺序修复及 Release/Debug 验收。
- `parser/resolver-evaluation-cache-result.md` — 空绑定缓存身份与 auto 只读求值缓存的 Parse/Eval 对照、调用次数变化及“性能基本持平”的限制。
- `parser/statement-ownership-tree-result.md` — 删除全局 Statement 列表的作用域树所有权、两阶段失效、bits 重建正确性与 Parse/Eval 对照。
- `parser/windows-invalidation-result.md` — windows.h 失效/重扫对照、FileBoundary 返回标记归属修正及 bits Parse 验收。
- `parser/parse-time-declaration-merge.md` — Parse 阶段声明/定义合并的 9 次对照、Statement 变化与测量脚本。
- `parser/replay-undef-invalidation-result.md` — Replay undef 恢复、重复失效清理热点及真实 IDE 复测结果。
- `parser/nonmember-operator-evaluation.md` — 非成员二元运算符求值的 Parse/Eval 对照和模板推导一致性修正。
- `parser/parser-hint-alias-display.md` — parser hint 别名显示元数据的 Parse 验收。

## 4. 试题集

- `problems/problemset-validator-baseline.md` — 大期望输出文件比对基线、场景和运行方法。
- `problems/problemset-validator-result.md` — 无分配逐行比对的优化结果与限制。

## 5. 搜索与重构

- `search/optimization-results.md` — Find References、Find in Files 进度节流、BasicSearcher 与 baseCommand 的 A/B profile 数据、已撤回负优化记录与复现工具。

## 6. 关联文档

- 总体设计：`../design/architecture.md`。
- QSynEdit 设计：`../design/qsynedit/qsynedit-design.md`。
- 环境模板：`../env/template/local-development.md`。
