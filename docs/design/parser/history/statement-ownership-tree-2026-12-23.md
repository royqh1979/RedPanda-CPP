# Statement 作用域树所有权方案

## 目标

删除 StatementModel 的全局扁平 `StatementList mStatements`、`statements()` 接口及所有全量列表副本。不得用另一种全局 Statement 容器替代，也不得在文件失效时回退为全模型扫描。

## 所有权与索引

1. Statement 由既有作用域树唯一持有：根 StatementMap 和各 Statement 的 children 保存强引用，parentScope 继续保存弱引用，避免父子循环。
2. StatementMap 是按 command 索引的作用域内 owning map；ParsedFileInfo 的 statements 改为独立 WeakStatementMap，仅作实际文件索引，不承担所有权。
3. StatementModel 只保存根作用域 map 和 count，不保存全量 Statement 列表或按指针排列的全局表。
4. InlineAlias 的 target 继续为弱引用，不形成第二所有权。
5. clear 沿作用域树清理后代和 occurrence；deleteStatement 只从所属作用域 map 删除，不再对全量列表 removeOne，强制删除父节点时 count 同步扣除整棵 owned 子树。
6. dump 等诊断也不得复制全量 Statement 列表。

## 调用点迁移

- 文件失效：由当前 FileInfo、include 闭包及 Preprocessor 保存的旧 FileInfo 快照收集实际文件候选，再按 occurrence/boundaryAncestor 过滤；局部去重，不扫描根作用域树。
- 两阶段清理：先移除所有匹配 declaration/definition，再从子到父删除无剩余来源的节点，避免父节点提前释放仍有效的 children。
- Parser 显式 invalidateFileAndDependents 额外失效旧 include 闭包，保证嵌套 ReplayRecord 与 Statement 同步重建；Preprocessor 的自动依赖失效规则不扩大。
- Refactor：确需当前 TU 全模型匹配时，通过 StatementModel 的作用域树递归 visitor 直接处理，不生成全量列表。
- public-api 和普通测试：使用同一 visitor 或 FileInfo，不复制 StatementList。
- algorithm 测试的 Lambda 定位：只遍历主文件 FileInfo。
- count 保留整数值，不通过容器大小计算。

## 验收

- 全仓库不存在 StatementModel::mStatements、StatementModel::statements() 或 statementList().statements()。
- StatementModel 清空、局部删除、weak 引用失效、InlineAlias、namespace 合并和重扫测试通过。
- Refactor 多 TU、override、类/构造函数与继承重命名测试通过。
- Release/Debug 全量回归通过。
- GCC 15.3 bits/stdc++.h Parse/Eval 做交替 A/B，Statement 数量与类型结果一致。
- 直接测量 bits/stdc++.h 失效和重扫，确认无全局 Statement 扫描，并记录清理正确性与耗时。

## 实施结果（2026-12-23）

- Release/Debug 全量 CTest 均 7/7 通过；StatementBuilder 35/35、ParserInvalidation 32/32。
- 9 轮 Statement 均为 61356；完整 Parse 中位数 998 → 1001 ms，总体基本持平。
- 容器 Eval 场景中位数总和下降 2.66%；algorithm 的 25.42% 主要来自测试装置移除全模型扫描，不作为生产 Eval 收益。
- bits 失效中位数 334 → 131 ms；旧实现重扫后 Statement 为 65210，新实现恢复 61356。
- 原始数据、限制和复现入口见 `../../../profile/parser/statement-ownership-tree-result.md`。
