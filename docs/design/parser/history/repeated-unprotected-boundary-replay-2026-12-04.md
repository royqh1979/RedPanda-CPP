# Boundary 多 Occurrence Replay 与整体重启方案

> 本文是独立的新设计基线，不是对旧方案的增量修订。核心目标是重扫描时尽量避免不必要的 Statement 重建，同时保证重复无保护 include 的预处理语义和算法终止性。
>
> 实施完成：2026-12-04。当前约定已合并到 `../cpppreprocessor-design.md` 和 `../testing/replay-scenarios.md`；本文归档保留设计推导和验收范围。

## 1. 目标与不变量

### 1.1 正确性

- 重复无保护 include、宏变化、include 顺序、保护 no-op 和文件编辑必须符合实际预处理语义。
- StatementModel 始终是 Statement 的唯一所有权中心。
- Statement 的 declaration/definition 按来源分别失效；仍有有效来源时保留实体。
- 不使用宏去重、directIncludes 去重或 FileInfo include 并集掩盖来源错误。

### 1.2 缓存

- 每个 occurrence 自己保存用户宏、boundaryPrefix、include 闭包、聚合 define/undef 和 Statement 清理索引。
- Replay 只读取 ReplayRecord，不递归读取 FileInfo 恢复宏。
- FileInfo 负责实际文件的当前属性和查询索引，不承担 occurrence replay 状态。
- 上次快照中的 Record 在本次校验期间保持只读；本轮新建 Record 不得被误认为上次已有 Record。

### 1.3 终止性

- 只有上次已有 Record 的校验路径可以请求整体重启。
- 上次不存在的文件只实际扫描并追加结果，不能请求 replay 重启。
- 整体重启后上次快照为空，所有文件自然走实际扫描路径，不会再次发生旧条件不一致。
- 真实 stop、读取失败和深度/扫描上限不得转化为 replay 重启。

## 2. 数据模型

每个 boundary 文件仍只有一个 ReplayRecord，内部按顺序保存各次实际生效的 occurrence：

```text
ReplayRecord
  occurrences[]
    userMacros
    boundaryPrefix
    includeClosure
    defines / undefines
    statementRefs
```

第 N 次实际 include 对应 `occurrences[N-1]`。保护 no-op 不占 occurrence 序号，也不追加 boundaryPrefix。

IncludeOccurrence 在预处理 include 入口确定；StatementOccurrence 在 tokenize 和声明解析后产生。Preprocessor 不查询 StatementOccurrence 来决定 replay。

本方案不引入 occurrence 树、StatementOccurrence 的持久 OccurrenceId 或多来源 definition 重构。

## 3. 上次快照与本次 Session

在任何失效或修改之前，保存当前 root 上次扫描的只读快照：

- 当前 root 及其边界外 include 集合；
- 上次 root 涉及的 ReplayRecord 及其 occurrence 数量；
- 各 Record 的只读校验条件。

其它 root 的 Record 不参与当前 root 的尾部 occurrence 数量比较。

本次 Session 维护每个 boundary 文件的当前 occurrence 数量和 `restartRequested`。所有 replay 判断使用上次快照，而不是当前 Registry 中同名 Record 是否已经存在。

## 4. 单次扫描算法

每次实际 include boundary 文件 F：

1. 取得本次序号 `i = currentOccurrenceCount[F]++`。
2. 若上次快照中没有 F：
   - 创建本次 ReplayRecord；
   - 实际扫描；
   - 追加第 i 条条件、include、define/undef 和 Statement 索引；
   - 追加 boundaryPrefix。
3. 若上次快照中存在 F：
   - 旧 `occurrences[i]` 不存在时请求整体重启；
   - 文件、宏、前缀或依赖条件不同则请求整体重启；
   - 否则 replay 该 occurrence：聚合 define/undef 只应用一次，用 Record 自己的 include 闭包标记逻辑生效文件，追加 boundaryPrefix，并保留旧 Statement。

预处理结束时，只对上次 root 快照范围内的 Record 比较 occurrence 数量。上次有多余 occurrence 即请求整体重启；上次没有的新 Record 不参与旧数量比较。

不比较命中次数，不遍历 StatementOccurrence，不做全模型 diff。

## 5. 整体重启

任一旧 occurrence 校验不一致时：

1. 设置 `restartRequested`，有序退出当前预处理；
2. 使用上次快照失效当前 root、其边界外 include 文件、所有系统 include 的 ReplayRecord 及相关 Statement 贡献；
3. 丢弃当前 Session 中部分 replay 的宏和前缀效果；
4. 清空上次快照；
5. 从当前 root 从头扫描。

第二次扫描时上次快照为空，每个文件都走实际扫描并追加的路径，因此结构上不会再次请求 replay 重启，不需要全局 BuildFresh 模式或重启计数器。

其它 root 的无关边界外本地 Statement 保留。其它 root 的系统贡献失效后，在后续解析时按需重建。

## 6. Statement 生命周期

- 全部命中：保留旧 Statement，不清理、不重建。
- 新增文件而其它文件命中：只为实际扫描的新 occurrence 构建 Statement，已有命中结果保留。
- 新增内容影响后续旧 occurrence 的宏或前缀时，后续校验失败并触发整体重启。
- 整体重启：先统一清理规定范围内的旧 declaration/definition、宏、namespace、scope 和派生索引，再从空的新 Session 构建。
- 共享 Statement 在全部有效来源消失后才删除；declaration 不提升为 definition；没有有效 definition 时清除 HasDefinition。
- 不使用 shared_ptr::use_count() 判断来源有效性。

同一轮中真实重复宏定义可以保留现有语义；整体重启不会把上一轮结果叠加进来，因此不需要宏 Statement 去重。

## 7. 复杂度约束

- 校验次数随实际边界 occurrence 数量增长，不随 StatementOccurrence 数量增长。
- 文件 stamp 检查在 Session 内按文件复用。
- 不为每个内部文件复制完整宏表。
- 聚合 define/undef 每次 replay 只应用一次；include 闭包直接用于逻辑生效标记，不递归读取 FileInfo。
- 全部命中时不遍历或重建 Statement；不一致时接受一次完整重建，避免反复局部失效。

## 8. 验证场景

- A 直接重复包含无保护 S；
- A 经 B/C 间接重复包含 S；
- 不同 occurrence 产生不同 define/undef、声明和子 include；
- 新文件首次扫描及重复包含均实际构建，其它旧 Record 仍可 replay；
- 稳定 reparse 分别命中所有 occurrence，Statement 数量和身份稳定；
- 修改任一 occurrence 的进入宏、顺序或子头，只整体重启一次；
- 尾部 occurrence 增加、删除和保护 no-op；
- 重启后宏在重复包含之间交替变化也能正常结束，不再重启；
- 真实 stop、读取失败和深度上限不触发 replay 重启；
- 当前 root 的边界外 include 与无关 root 的本地 Statement 分别验证；
- 所有系统 Record 失效后，共享声明、定义、namespace、宏和继承结果正确重建；
- 真实 `bits/stdc++.h` 的直接和间接重复包含，并提供 GCC 15.3 Parse profile。

Statement 数量增长只能作为旧结果残留的症状。新增 Statement 的文件、range、文本和 occurrence 必须可解释，不得为了固定数量断言而引入宏去重。
