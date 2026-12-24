# 普通行惰性 Token 物化实验设计

## 1. 状态与目标

完成：2026-12-24。本方案已实施并通过 Release/Debug 全量回归；性能数据和限制见 `docs/profile/parser/preprocessor-lazy-tokenization-result.md`。目标是在不改变预处理和宏展开语义的前提下，减少普通源码行在第一个已定义宏之前的 Token、`QString` 文本和空白字符串构造。

现有 `expandLine` 计时包含普通行词法扫描、宏名查找、宏展开和输出拼接，不能全部归为宏替换成本。本实验只优化其中的普通行前缀扫描，不同时实施条件缓存、宏表重构或展开帧优化。

## 2. 范围

包含：

- `PpTokenizer` 内部扫描结果先表示为源码位置和 Token 类型；
- 普通行第一个已定义宏之前不构造 `PpToken`；
- 标识符使用 `QString::fromRawData()` 查询现有 `QHash<QString, PDefine>`，避免复制 UTF-16 字符内容；
- 命中宏后物化当前 Token，后续沿用现有完整 Tokenizer 和 `PpExpander`；
- 测试验证位置扫描与完整物化等价，并验证无宏行不物化 Token。

不包含：

- `QStringView` Token、含自引用 View 的 Token 所有权设计；
- `DefineMap`、宏名哈希结构或异构查找改造；
- `PpToken`、`valueTokens`、`replacementList`、展开帧和参数替换结构改造；
- `#if`/`#elif` 条件展开、求值和条件结果缓存；
- 宏展开结果缓存、短路跳过宏替换或其它语义变化。

`QString::fromRawData()` 只避免字符内容复制，不声称 QString 管理对象完全无分配。若宏名查询仍是热点，应另行设计和测量，不在本实验中顺手扩大范围。

## 3. Tokenizer 接口

`PpTokenizer` 增加内部轻量位置表示 `PpTokenLocation`，保存：

- `PpTokenKind kind`；
- Token 所在行、起始 UTF-16 位置和长度；
- 前置空白在同一源码行中的起始位置和长度。

位置对象不持有字符串指针，不拥有或引用 Token 文本，可以安全复制。它只在输入行表保持不变时用于立即物化，不作为持久 Statement 或 Define 数据保存。

Tokenizer 提供三层操作：

1. `nextLocation()`：完成与现有 `next()` 相同的词法扫描，只推进状态并返回位置；
2. `textForLookup(location)`：用 `QString::fromRawData()` 返回当前标识符的临时查询字符串；
3. `materialize(location)`：从原行复制文本和空白，生成现有拥有数据的 `PpToken`。

现有 `next()` 变为 `nextLocation()` 加 `materialize()` 的包装，完整 Token 的调用方和词法行为保持不变。`prefixBefore()` 使用位置中的标识符/空白起点计算原行前缀。

Tokenizer 内部的空白状态改为源码位置范围，不再在每次扫描时累积 `mWhitespace` 字符串。字符串、字符、raw string、pp-number、最长匹配运算符、Unicode 标识符和行边界仍由同一套扫描实现处理，不另写一套“快速宏名扫描器”。

## 4. 普通行展开流程

`PpExpander::expandLine()` 在尚未进入展开后缀时：

1. 调用 `nextLocation()`；非标识符直接继续，不构造 Token。
2. 标识符通过 `textForLookup()` 查询宏表；未定义则继续。
3. 找到第一个已定义宏时，保存其前的原始行前缀，物化该 Token，并进入现有 `processToken()`。
4. 此后所有输入和替换结果均由现有完整展开路径处理，包括多行参数、重扫和 blue paint。
5. 整行未找到宏时直接返回原行，不构造输入 Token。

首个宏在预扫描和 `processToken()` 中允许各查询一次宏表，以避免为省一次查询扩展替换器接口。宏替换为另一宏名后仍必须重扫，例如 `A → B → 123`；本实验不得把宏展开退化为一次字符串替换。

条件模式继续使用 `expandTokens()`，不进入上述普通行快速路径。

## 5. 正确性约束

- 预处理结果的逐行文本、空行和空白必须与现有实现一致。
- 字符串、字符和 raw string 中与宏同名的内容不得触发展开。
- pp-number 内部的字母不得被误认为独立宏标识符。
- 函数宏即使最终没有 `(`，也在发现其名字后进入现有后缀路径，保持当前回退行为。
- 多行宏调用继续消费原始 `QStringList`，不得通过新建后缀字符串破坏行号和消费行数。
- `#`、`##`、参数预展开、递归抑制和空宏行为不变。
- Replay、文件归属、Statement 和条件可见性不变。

## 6. 测试设计

### Tokenizer

- 对位置扫描后立即物化的结果与现有 `next()` 逐 Token 比较，覆盖所有 Token 类型、空白、raw string、多行和起始终止位置。
- 验证 `textForLookup()` 内容等于实际标识符，且物化后的 Token 不依赖该临时查询字符串。
- 保留现有全部 Tokenizer 测试作为词法回归。

### Expander

在 `REDPANDA_PARSER_TEST` 下记录 Tokenizer 物化次数，Release 不保留测试计数开销：

- 无宏普通行物化次数为 0，输出保持原行；
- 宏前缀中的普通 Token 不物化，只有首个宏及其后缀进入完整路径；
- 对象宏、函数宏、空宏、多行调用、链式重扫和递归宏结果与现状一致；
- 字符串、字符、raw string、pp-number、Unicode/`$` 标识符不误触发；
- 条件模式仍按原路径运行，既有条件测试全部通过。

## 7. 性能验收

基线为当前 `56c588a7` 的 GCC 15.3 + libstdc++、C++17、Qt 5 Release 标准库场景：同机交替 A/B 完整 Parse 中位数约 952 ms，Statement 为 61321；插桩普通行 `expandLine` 约 80.5 ms / 176216 次。历史环境不同的数据不作精确归因。

实施后：

1. 先运行 Tokenizer、Expander、Preprocessor 专项测试。
2. 使用同一基线和候选 Release 可执行文件，预热后交替执行 9 轮 `test_standard_library_parse_baseline`，比较完整 Parse 和各阶段中位数。
3. 分别采集详细 profile，报告普通行扫描、物化次数和 Statement 变化；插桩数据只分析结构，不与无插桩总耗时混算。
4. Statement 和标准库公开接口必须保持一致；Replay 和重扫测试必须通过。
5. 完整回归先 Release 后 Debug，分别构建 `all-test-targets` 并运行 CTest。
6. 只有重复测量显示稳定收益且无正确性回退时才保留并申请合并；没有可辨识收益则撤回实现，不继续叠加其它优化。
