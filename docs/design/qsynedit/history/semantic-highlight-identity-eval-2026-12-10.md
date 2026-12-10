# 语义高亮终端成员身份求值实验

## 目标与边界

语义高亮只需要每个标识符直接引用的 Statement 及其类别。现有提取器已经把 `s.append(b.begin() + c.end())` 拆成 `s.append`、`b.begin`、`c.end`，但终端成员仍通过 `memberAccess()` 解析返回类型。

本实验只让 Editor 语义高亮对**终端、非调用成员**查询直接 Statement，不解析其返回类型。接收者类型仍正常解析；作为后续成员接收者的调用仍执行完整重载决议。

Parser Hint、Function Tip、goto、Rename、补全和其它调用方保持完整求值。特别是 `basic_string::append` 的 `_If_sv` 返回类型参与 SFINAE，实际重载匹配不得跳过返回类型解析。

不修改表达式拆分规则，不新增一套名称查找或重载匹配逻辑，不优化终端变量和 Alias 的类型解析；后者留待本实验 profile 证明有必要时另行评估。

## 最小实现

1. 为现有 `evalExpression()` 增加求值模式：默认 `Complete`；语义高亮显式使用 `StatementIdentity`。
2. 模式通过现有 `EvaluationContext` 传入 Evaluator，不改变 StatementModel。
3. 当成员名是当前表达式的最后一个 token、没有目标调用括号且模式为 `StatementIdentity` 时，复用 `CppTypeResolver::memberStatement()` 取得直接成员 Statement。
4. 为 `memberStatement()` 增加接收已解析 `ClassInstance` 的重载，避免重复解析接收者。
5. 其它成员访问、实际调用、运算符和返回类型 SFINAE 路径保持原实现。

允许该模式返回“Statement 已知、最终类型为空”的部分结果；`EvalResult::isValid()` 不因此改变含义。语义高亮只消费 trace，不消费最终类型。

## 测试保护

- 提取器：`s.append(b.begin() + c.end())` 必须拆成三个无目标实参的表达式。
- Parser：身份模式与完整模式的终端成员 trace 指向同一 Statement；身份模式不生成最终返回类型。
- Parser：`names.front().append` 中 `front()` 仍完整求值，`names`、`front`、`append` 的 trace 均正确。
- 完整模式继续返回正确函数返回类型，并重载匹配保持既有结果。
- Editor：语义高亮仍按直接 Statement 类别着色，缓存键与 revision 行为不变。

## 验收

先运行 Parser/Editor 专项，再执行 Release、Debug 全量回归。Release 下比较同一分支修改前后的标准库 Parse、表达式 Eval 和 80 行 STL 冷/热绘制；同时检查 resolver 类型解析次数。Parse 必须报告 GCC 15.3 标准库总耗时、阶段耗时和 Statement 数量。

只有 trace/颜色行为一致且 profile 没有不可接受的负收益时保留方案；否则回到本分支起点。

状态：已实施并完成验收（2026-12-10）。结果见 `docs/profile/qsynedit/qsynedit-semantic-highlight-identity-result.md`。
