# Declaration 阶段计时复核与热点分析

## 1. 结论

2026-12-24 复核发现，`PARSE_TIMING` 的 `parseDeclarations` 和 `buildStatements` 分项长期使用“每次顶层声明取整数毫秒、再累加”的口径，存在严重向下截断。此前多次看到的“Declaration 合计减去成功解析和构建后还有约 180–200 ms 缺口”主要是计时假象，不是尚未找到的运行时热点。

- `Preprocess`、`Tokenize`、`Declaration 合计` 和 `完整 Parse` 是一次计时区间，不受该分项截断影响。
- 所有历史 `Parse declarations`/`Build statements` 数值都只能视为低估值，不得用于阶段占比、缺口分析或精确收益归因。
- 分项累计已在增量性能优化分支改为纳秒；后续 Declaration 工作不得再使用逐次整数毫秒累加，也不应再重复排查已经解释的时间缺口。

## 2. 根因与证据

原实现对每个顶层声明执行：

```cpp
parseDeclarationsMs += stepTimer.restart();
buildStatementsMs += stepTimer.restart();
```

`QElapsedTimer::restart()` 返回整数毫秒。大量声明不足 1 ms，每次都被截断为 0 或向下取整，累计后丢失大量实际时间。

诊断构建改为用 `nsecsElapsed()` 累加纳秒、最后统一换算毫秒后，同类运行中：

- 成功声明解析由旧口径约 280–305 ms 修正为约 409 ms；
- Statement 构建由旧口径约 71–77 ms 修正为约 150 ms；
- Declaration 合计和完整 Parse 没有相应增加，说明变化来自分项口径，而不是新增工作。

## 3. 修正后的无插桩结构

环境：GCC 15.3 + libstdc++、C++17、Qt 5 Release，输入 `<bits/stdc++.h>`。连续三次完整 Parse 为 **910 / 911 / 921 ms**，Statement 均为 **61321**。下表为中位数，单位 ms：

| 阶段 | 耗时 | 占完整 Parse |
| --- | ---: | ---: |
| Preprocess | 266 | 29% |
| Tokenize | 100 | 11% |
| 成功声明解析 | 383 | 42% |
| Statement 构建 | 144 | 16% |
| Declaration 其它工作 | 约 18 | 2% |
| Declaration 合计 | 545 | 60% |
| **完整 Parse** | **911** | **100%** |

这组数据使用纳秒累计的诊断实现测得；总耗时与当前实现同场景一致。旧报告中的声明解析约 280 ms、构建约 65 ms 不代表真实结构。

## 4. 已排除的“缺口”候选

详细插桩逐项测量得到：

| 项目 | 结果 |
| --- | ---: |
| 顶层声明尝试 / 失败 | 2960 / 817 次 |
| 顶层失败解析 | 约 0.74 ms |
| 预处理 Statement 收集 | 约 11 ms |
| 旧 Statement 清理 | 约 1.7 ms |
| Parser 构造 | 约 0.13 ms |
| 构建上下文准备 | 约 0.3 ms |
| `DeclarationInfo` 重置 | 约 2.8 ms |
| Parser 析构 | 约 0.1 ms |
| 循环控制 | 约 0.45 ms |
| 特殊 Token 处理 | 约 0.9 ms |

这些项目合计解释不了旧缺口，纳秒累计则使缺口消失，形成完整证据链。

`parseSimpleDeclaration` 总调用约 38243 次、失败约 13659 次，但很多失败发生在嵌套声明识别中。顶层失败成本已经证明很低，因此 **35.7% 的内部失败率不能作为性能问题或优化依据**，不得再通过放宽声明识别来追求数字。

## 5. 当前已知热点与优化边界

### 声明语法解析

self-time 较高的项目：

- `parseDeclarator`：约 41 ms；
- `parseDeclSpecifierSeq`：约 38 ms；
- `parseSimpleDeclaration`：约 20 ms；
- `parseTypeName`：约 20 ms；
- 构造函数识别：约 14 ms / 128471 次；
- 模板文本、参数解析：各约 9 ms。

这些 self-time 分散在多个产生式。构造函数识别全部消除的理论上限也只有完整 Parse 的约 1.6%，不是大收益来源。下一步应拆 `parseDeclarator` 内部操作和尚未覆盖的 `CppSyntaxParser` self-time，不应再测顶层失败或 DeclarationInfo 析构。

### Statement 构建与 Resolver

- `createStatement` inclusive：约 65 ms，其中 auto 初始化表达式处理约 40 ms；
- 声明合并：约 31 ms；
- `resolveType` inclusive：约 104 ms / 3495 次；
- StatementModel add：约 8 ms；
- Scope 插入：约 2.4 ms。

inclusive 时间存在嵌套，不能相加。可继续拆 auto 的 Tokenize/Eval，以及声明合并的候选查找/属性合并；不能跳过必要 auto 推导或必要 Statement 来降低数字。

## 6. 对历史结论的影响

- `bits-stdcpp-parse-baseline.md` 的历史总耗时仍可用于同环境趋势参考，但所有声明解析/构建分项不再作为准确基线。
- `scope-build-stack-result.md` 的 **88 → 76 ms、13.6% Build statements 收益**来自截断累计，已撤回其作为有效阶段证据的地位；完整 Parse 的 11 ms 中位数变化仍只是区间重叠的历史观测。
- 其它 A/B 报告中的声明分项同样不得用于精确归因。以完整 Parse、Preprocess、Tokenize、Statement、Eval 或独立计时器得到的主要结论不受此项影响。
- `preprocessor-lazy-tokenization-result.md` 的优化收益由 Preprocess 和完整 Parse 支撑，仍然有效；其中声明分项列仅作旧口径历史记录。

## 7. 不再重复的工作与后续顺序

不再重复：猜测并测量 Declaration 时间缺口、顶层失败成本、Parser/DeclarationInfo 析构和循环控制。

后续顺序：

1. 将 `parseDeclarations` 和 `buildStatements` 分项改为纳秒累计，并保留总阶段计时不变。
2. 补 `CppSyntaxParser` self-time，以及 `parseDeclarator` 内部循环、文本生成和表达式跳过成本。
3. Builder 分开测 auto Tokenize/Eval、声明候选查找和属性合并。
4. 任何优化以同场景无插桩完整 Parse 和修正后的分项共同验收。
