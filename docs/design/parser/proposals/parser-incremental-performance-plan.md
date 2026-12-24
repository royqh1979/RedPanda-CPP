# Parser 增量性能优化计划

状态：实施中。本计划只覆盖可独立验收的局部优化；统一预处理/C++ Token 流是后续单独设计的中期改造，不与本计划混作一次重写。

## 1. 目标与原则

当前 GCC 15.3 `bits/stdc++.h` 完整 Parse 约 0.9–1.0 秒，没有证据表明某个单点造成数量级退化。主要成本来自文件解码、预处理、文本再分词、宏状态维护、声明语法分析、auto 求值和 Statement 构建的累计。

实施遵循：

- 保持解析语义、Statement 身份、位置、公开查询和 Replay 行为不变。
- 每项优化先说明数据依据和成本上限，再补测试，最后修改实现。
- 一次只改一类问题；不为追求数字跳过必要类型解析、auto 推导或 Statement 构建。
- 不按 STL 名称特判，不放宽错误声明识别，不增加另一套语义路径。
- 遵守 KISS：优先复用现有 Token、Cursor、Evaluator 和 StatementModel，不为单项优化引入通用框架。
- 局部实现必须服从统一 Token 流的长期方向，不增加新的中间文本协议。
- 每项先做 Parser 专项和 Release/Debug 全量回归，再做同场景无插桩 A/B。没有稳定收益时不合入。

## 2. 基线与验收口径

环境：Windows、Qt 5 Release、GCC 15.3/libstdc++、C++17，直接运行 `test-cppparser`，设置 `LC_ALL=C`，不在 gdb 下计时。

入口：

```sh
./test-cppparser --suite=TestCppParserStandardLibrary \
  test_standard_library_parse_baseline
```

正式对比关闭 `REDPANDA_PARSER_PROFILE`。基线和候选各自预热后交替运行，报告完整 Parse、Preprocess、Tokenize、修正后的 Declaration 分项和 Statement 数量。详细插桩只分析结构，不用于端到端收益计算。

2026-12-24 当前无插桩五次样本为 949、970、961、973、1338 ms；剔除冷启动不能作为默认规则，正式 A/B 使用预热后的交替样本。当前 Statement 均为 61321。

## 3. 阶段一：修正分项计时与补数据

### 修改

- `parseDeclarations` 和 `buildStatements` 改为逐次累计 `nsecsElapsed()`，输出前统一换算为毫秒。
- Preprocess、Tokenize、Declaration 合计和完整 Parse 的一次区间计时保持不变。
- 不为修正计时重排 Parser、Builder 或文件失效逻辑。

### 数据补充

按后续阶段需要，在现有 profile 开关下增加：

- auto 初始化器重新分词的次数和 Token 数；
- 宏查找及活动宏 Frame 扫描次数；
- 仅在确有必要时统计标识符总出现次数和唯一标识符数量。

默认构建和正式基线不得承担这些统计成本。

### 验收

- 修正后的成功声明解析与 Statement 构建之和应合理落在 Declaration 合计内。
- Statement、公开接口和全量测试不变。
- 本阶段是测量修正，不宣称性能收益。

## 4. 阶段二：复用 auto 初始化器 Token 范围

### 当前问题

`CppStatementBuilder::createStatement()` 对 auto 初始化器执行：

```text
主 Token 流 → initializerText → split → 新 CppTokenizer → relocate → Eval
```

这重复构造文本和 Token，并丢失“表达式本来已经分词”的事实。

### 设计

- 声明解析时记录初始化器在主 Token 流中的范围，Evaluator 可直接读取该范围。
- Token 流所有者在 Declaration 解析和 Statement 构建期间存活；范围不拥有 Token，也不得逃逸到异步查询或长期 Statement 缓存。`CppStatementBuilder` 显式持有该 Tokenizer 的只读引用，测试解析辅助函数与 Builder 使用同一实例，不在 `DeclarationInfo` 内隐藏所有者指针。
- 范围必须正确处理 `>>` 拆分状态、嵌套括号、逗号、分号、lambda、结构化绑定和 range-for。
- 现有 `initializerText` 继续服务常量值、提示和其它必要功能；本阶段只移除 auto Eval 的重复分词，不顺手重写所有初始化器存储。
- Evaluator 增加基于现有 Token 范围的统一入口，生产与测试走同一实现，不保留一套文本求值和一套范围求值并行的语义分支。
- Lambda return expression 已持有 Token 的路径继续复用，不重复包装。

### 测试

覆盖：

- 内置类型、字符串、容器和运算符重载的 auto 推导；
- 多个 declarator、结构化绑定和 range-for；
- 嵌套模板实参中的 `>>`；
- lambda、初始化列表和带逗号表达式；
- include 文件中的位置、Statement 定义和失效；
- 失败表达式不崩溃、不越界，保持原推导结果。

### 验收

`autoTypeMs` 当前约 42 ms，是 inclusive 上限而非预计收益。比较重新分词 Token 数、autoType、Declaration 合计和完整 Parse；结果类型必须逐项一致。

## 5. 阶段三：收紧构造函数识别条件

参考 GCC 的 `constructor_possible_p`，只在语法上仍可能出现构造函数的位置调用 `isConstructorDeclaration()`：

- 尚未找到 decl-specifier；
- 不处于 declarator 内部；
- typedef 等明确排除构造函数的上下文之外。

门控条件必须由声明状态表达，不使用一串脆弱的当前 Token 文本特判。

测试覆盖：

- 类内、类外构造函数和析构函数；
- `explicit`、`constexpr`、friend、static、typedef；
- 限定名、模板、嵌套类、operator 和 deduction guide；
- 函数体内表达式与声明的既有分派。

当前 self-time 约 14.8 ms，这是本阶段成本上限。若没有可重复收益，保留正确性更清晰的最小实现或放弃候选，不宣称优化成功。

## 6. 阶段四：宏展开局部优化

先拆出 `isPainted()`、对象宏 replacement 复制和宏查找的 self-time，再决定实施顺序。

候选方向：

- 用活动宏计数替代逐 Frame 的宏名扫描；身份在一次行展开内使用稳定的 Define 实体，不另建全局标识符系统。
- 对象宏 Frame 只读引用 `valueTokens`；参数展开和 push-back Frame 仍持有自有 Token。Frame 移动时不得出现指向自身旧地址的指针。
- 只有数据证明值得时才复用 Expander 或改变宏查找结构。

测试覆盖直接/间接递归、嵌套参数、空宏、字符串化、`#`/`##`、可变参数、push-back、不可用宏和条件表达式。

本阶段不引入统一 IdentifierPool，避免在旧文本流水线上增加第二次哈希而不消除后续扫描。

## 7. 中期方向：统一 Token 流

后续单独设计并评审：

```text
源文件 → 预处理/宏展开 → 统一 Token 流 → 声明解析与 Statement 构建
```

统一 Token 可携带标识符 ID、`fileId + line + ch`、前导空白、宏标志和括号匹配信息。原始源码仍用于 Replay、源码提取和诊断，但不再生成 expanded QStringList 后 join 并重新分词。

标识符驻留应在统一 Token 首次产生时完成，使宏查找、关键字分派和后续名称比较共享结果。不能在局部优化阶段提前引入另一套全局身份系统。

## 8. 完成标准

每个阶段均须：

1. 新测试先在旧实现上证明能覆盖目标行为，新实现或测试写错时直接纠正。
2. Parser 专项通过。
3. Release、Debug 全量 CTest 通过。
4. 同场景无插桩 A/B 记录原始样本、中位数、Statement 和必要公开 API 对照。
5. 性能与限制写入 `docs/profile/parser/`，核心语义变化同步到对应设计文档。
6. 未经明确要求，不提交、合并或推送。
