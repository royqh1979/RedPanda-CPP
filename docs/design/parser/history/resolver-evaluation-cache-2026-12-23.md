# Resolver 单次求值缓存方案

## 目标

消除同一 EvaluationContext 中由空绑定帧身份造成的重复类型解析，并让 Builder 的 auto 推导在单次表达式只读期间使用既有缓存。不改变名称查找、模板绑定、重载选择或 Statement 持久数据。

## 不变量

1. 空绑定表示“没有任何模板绑定”，不应因每次 API 调用新建空帧而产生不同 ResolvedType 缓存身份。
2. 非空 TemplateBindings 仍保留显式绑定帧及其 revision 语义，本方案不做跨帧结构等价合并。
3. EvaluationContext 的 Declaration、Member 和 ResolvedType 缓存只在模型只读期间有效。
4. Builder 每次 auto 初始化表达式使用独立 EvaluationContext；求值期间 Eval、Resolver 和 TypeOperationRegistry 不向 StatementModel 增删 Statement。
5. 不跨不同 auto 声明共享查询缓存，避免后续声明或合并改变结果后复用旧命中。
6. Lambda 返回类型等其它求值路径继续沿用现有上下文，不扩大本方案范围。

## 实现

- `CppTypeResolver::resolve()` 和 `resolveInstance()` 在 TemplateBindings 为空时直接向内部实现传空帧；非空时保持当前创建帧并复制值的行为。
- 删除 Builder auto 推导中无差别设置 `allowModelChanges = true` 的代码，使用 EvaluationContext 默认的只读缓存策略。
- 保留 `allowModelChanges` 给确实会在上下文生命周期内修改模型的调用方；成员缓存回归测试继续覆盖该行为。

## 验收

- 同一 EvaluationContext 重复 resolveInstance/resolve 相同无绑定类型，第二次不得增加 ResolvedType 缓存项，声明和类型结果不变。
- 非空绑定、缓存开关、模型变化和既有 auto/range-for/Lambda 测试不回归。
- Release/Debug 全量测试通过。
- GCC 15.3 `bits/stdc++.h` 完整 Parse 做 9 轮交替 A/B，Statement 数量一致。
- 标准库 STL Eval 做交替 A/B，结果类型与公开接口测试保持一致；分别记录 Parse 和 Eval，不用插桩时间代替正式收益。

## 实施结果（2026-12-23）

- 新增缓存命中测试在旧实现上失败，新实现通过；Release/Debug 全量 CTest 均 7/7 通过。
- 9 轮 Statement 均为 61356；旧 Build statements 中位数 72 → 71 ms 使用低估分项口径，不用于归因；完整 Parse 没有稳定收益。
- 容器、运算符、algorithm 三组 Eval 的场景中位数总和分别变化 +1.12%、+1.07%、-1.44%，方向不一致，整体性能基本持平。
- 详细插桩确认 `resolveType` 3657 → 3495 次、声明查找 5827 → 5566 次、绑定建立 1813 → 1668 次；结论限于减少重复操作，不宣称端到端提速。
- 原始数据、阶段中位数和限制见 `../../../profile/parser/resolver-evaluation-cache-result.md`。
