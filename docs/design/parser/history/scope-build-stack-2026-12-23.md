# 构建期作用域栈方案

## 目标

移除 `CppScopes::addScope(range, statement, parentScope)` 按 Statement 全表扫描父节点的实现。Builder 的递归构建顺序已经提供词法包含关系，应直接传递 parentScopeIndex。

本方案不改变按源码位置排序的 `mScopes`、`findScopeAt()` 或 Statement 所有权，只改变构建期父索引的来源，并修正 Lambda scope 登记顺序。

## 不变量

1. 进入词法 scope 时先登记自身，再构建后代。
2. 祖先 scope 起点不晚于后代：`ancestor.range.start <= descendant.range.start`。
3. 因而后代的sorted insertion不会移动当前构建祖先的索引。
4. parentScopeIndex 只属于当前 `ParsedFileInfo`；文件切换后不得沿用。
5. CppScope 包含父节点与 Statement parentScope 是不同概念。类外定义的位置包含父节点必须按源码范围确定，不能直接把 Class Statement 当包含祖先。
6. 重开 namespace 复用 Statement，但每次 body 都有独立 scope occurrence 和索引。

上述条件作为 Debug 断言和测试不变量，不为错误的构建顺序保留全表查找回退。

## 实现

- `CppScopes::addScope(range, statement, int parentIndex)` 返回新节点索引。
- 删除接收 parent Statement 并重扫全表的 overload。
- `StatementBuildContext` 增加 `parentScopeIndex = -1`。
- Block、Class、Namespace、Function 登记 scope 后，把返回索引写入 childContext。
- `buildChildren()` 接收父 scope 索引并传递；文件变化且 fileInfo 清空时重置索引。
- Lambda 先登记 `operator()` body scope，再构建 children，最后补返回类型。
- 保留现有 sorted insertion 和其它 parentIndex 调整，用于非活动、历史节点；当前祖先由不变量保证不移动。
- 既有 `lastScope()` 不代表构建栈，本方案不使用它。

## 验收

- 直接 CppScopes 嵌套、兄弟和同起点 scope。
- Namespace/Class/Method、Block、for/catch、同一行 scope 和文件尾恢复。
- Lambda 内嵌套 Block 后仍能返回 operator() scope。
- Include、重开 namespace、类外定义和语义引用查询不回归。
- Release/Debug 全量通过；GCC 15.3 `bits/stdc++.h` 完整 Parse 与父提交做 9 轮交替 A/B，Statement 和公开 API 保持一致。

## 实施结果（2026-12-23）

- Release/Debug 全量 CTest 均 7/7 通过，StatementBuilder 均 34/34 通过。
- 9 轮中 Statement 均为 61356；旧记录中的 Build statements 88 → 76 ms 使用逐声明整数毫秒累计，2026-12-24 已撤回其阶段收益结论，不作为有效性能证据。
- 完整 Parse 中位数由 1045 ms 降至 1034 ms；总耗时区间重叠，不宣称固定端到端收益。分项计时问题见 `../../../profile/parser/declaration-stage-analysis-2026-12-24.md`。
- 原始样本、阶段中位数和测量限制见 `../../../profile/parser/scope-build-stack-result.md`。
