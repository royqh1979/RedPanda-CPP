# 统一 Token 流设计

状态：设计待评审，尚未实施。

## 1. 目标

用一条统一的词法、预处理、宏展开和声明解析流水线，替代以下主路径：

```text
源文件 QStringList
→ 注释清理和宏展开
→ expanded QStringList
→ join / 再扫描
→ CppTokenizer::TokenList
→ 声明解析
```

目标主路径为：

```text
SourceManager
→ UnifiedLexer / DirectiveEngine / MacroEngine
→ UnifiedTokenBuffer
→ CppParser / DeclarationParser / StatementBuilder
```

同时实现：

- 不为每个 Token 构造 QString；
- 标识符在一次解析会话内驻留，宏和关键字按稳定身份处理；
- 注释、行拼接、指令识别、include 和宏展开共享词法状态，不重复扫描中间文本；
- 条件表达式直接消费 Token，不生成多轮中间 QString/QVector；
- Replay 继续只恢复宏环境和生效 include 集合并复用既有 Statement，不缓存或重放 Preprocess/Token 内容；
- 保持现有生产代码可见的解析、导航、求值、失效和取消语义。

本方案是内部整体重写，不以保留 PpTokenizer、PpExpander、旧 Session.result 或现有私有实现结构为目标。

## 2. 已确认的接口决策

### 2.1 接口按生产消费关系认定

不以 `public/private` 或 `friend` 关键字判断接口。CppParser、DeclarationParser、Builder、Resolver、Editor、Refactor 等生产消费者实际依赖的方法和字段语义，都必须显式审查。

测试不构成保留旧接口的理由；测试应随新契约调整，但不能通过删除断言降低覆盖。

### 2.2 CppParser 不再消费 expanded QStringList

已确认可以修改 CppParser 与 CppPreprocessor 之间的接口。`Session.result` 不再是主路径输出，CppParser 直接消费统一 TokenBatch 及其文件/失效元数据。

因此不再保留：

```cpp
tokenizer.tokenize(session.result);
```

CppPreprocessor 不生成完整 expanded QStringList，CppTokenizer 也不参与完整 TU 的第二次词法扫描。

### 2.3 DeclarationParser 按 Token 拼接原文

已确认不再要求 DeclarationParser 从 `CppTokenizer::sourceLines()` 截取完整原始文本。

类型限定名、模板原文、参数和其它需要文本的声明信息统一通过 Token 范围拼接：

- 只拼接实际需要的范围；
- 使用统一的 token 间分隔规则，避免相邻标识符/数字粘连；
- `>>` 的拆分状态由 Cursor 处理；
- 不再为了可能使用原文而保存完整 sourceLines。

这意味着 `qualifiedNameText` 等字段保存**规范化 Token 文本**，不保证保留原源码中的多余空白、注释或换行布局。语义、名字和显示结果必须保持既有约定。

CppTokenizer 的独立 `sourceLines()` 可以保留给独立文本分词场景，但 CppTokenCursor 和 DeclarationParser 不再依赖它。

### 2.4 内部组件调整边界

`CppTokenizer` 是持续保留的生产组件，不是待删除旧实现。它继续服务 Editor、Refactor、Resolver、Evaluator 等独立文本分词和 TokenList 场景；`TokenKind`、`Token`、`TokenList`、`tokenize()`、`setTokens()`、`numberTokenKind()`、`relocateTokens()`、下标/`tokenCount()`/`tokens()`、`sourceLines()`、`fileEndToken()` 和停止处理器的行为均须保留。它只退出完整 TU 的“预处理后第二次扫描”路径。

PpTokenizer、PpExpander 及其私有 Token/Frame 结构当前只见于预处理器内部和测试，但仍须在切换前重新生成生产消费清单。确认没有其它生产消费者、对应测试已迁移且新路径全部通过后，才能删除；否则保留必要实现或适配。最终不得无条件以“内部类”为由删除任何 Tokenizer。

### 2.5 设计决策的代码核实记录

以下只记录已经核实的现状；新组件名称和新数据结构属于提案，不冒充当前实现事实。

- **CppParser 消费展开文本**：`RedPandaIDE/src/parser/cppparser.cpp:115` 调用 `preprocess(session, fileName)`，`:122` 对 `session.result` 再 Tokenize，`:128` 使用 `previousFileInfos`，`:137` 使用 `boundaryAncestors`。因此 TokenBatch 必须替代文本输出，同时继续提供失效和边界元数据。
- **DeclarationParser 依赖 sourceLines**：`RedPandaIDE/src/parser/cpptokencursor.cpp:19-20` 保存 `tokens()` 和 `sourceLines()`；`RedPandaIDE/src/parser/cppdeclarationparser.cpp:1281-1304` 按 Token 位置从行表截取原文。改为 Token 范围拼接是已确认的接口变化，不是声称当前已经如此。
- **独立 CppTokenizer 有生产消费者**：`RedPandaIDE/src/editor/editor.cpp:2872-2875` 对声明文本分词并建立 Cursor，`RedPandaIDE/src/refactor/cpprefactor.cpp:76-80` 读取分词结果，Resolver/Evaluator 也存在 TokenList 消费。因此 CppTokenizer 必须保留。
- **Replay 不保存预处理内容**：`RedPandaIDE/src/parser/parserutils.h:592-645` 的 ReplayOccurrence/ReplayRecord 只有条件、prefix、includes、define/undef 和 occurrence 列表；`RedPandaIDE/src/parser/cpppreprocessor.cpp:1395-1411` 只恢复 processed 与聚合宏。`RedPandaIDE/src/parser/cppparser.cpp:127-128` 的既有结果清理由文件快照驱动，不能把 Replay 描述为 Token 输出重放。
- **PpTokenizer/PpExpander 的当前生产使用范围**：生产搜索命中 `cpppreprocessor.cpp` 和 `ppexpander.cpp/.h`，例如 `cpppreprocessor.cpp:838-839`、`:1642-1643`、`:1685-1686`；其它命中在 `RedPandaIDE/test/`。这只是当前审计结果，删除前仍须复核，不能据此删除 CppTokenizer。
- **Preprocess golden 测试确实存在**：例如 `RedPandaIDE/test/test_cpppreprocessor.cpp:33-43` 直接比较 `session.result` 与结果资源，`:100-110` 等场景同样如此。因此测试必须迁移到 TokenList 断言，不能假定它们只验证 Parser 最终结果。

SourceManager 的 UTF-8 存储、IdentifierPool、UnifiedTokenBuffer 和结构化 Directive 都属于新提案。实施前仍须通过消费清单、原型和测试证明可行性，不能仅凭命名或类访问级别作出删除/兼容结论。

## 3. 核心数据模型

### 3.1 SourceManager

每次 Parse Session 拥有一个 SourceManager，负责：

- 磁盘文件和编辑器内存文件的统一输入；
- 文件身份 FileId、规范路径和文件版本；
- 编码处理及统一 UTF-8 字节存储；
- 行起点、原始行列和 0-based `line/ch` 映射；
- include occurrence、boundary ancestor 和文件依赖元数据。

ASCII 快路径不需要额外列映射。含非 ASCII 内容时，行映射负责把 UTF-8 字节偏移转换为 QSynEdit 使用的 UTF-16 `ch`，不得把字节列直接暴露给编辑器。

文件内容、Token spelling 和合成文本由 Session 级 arena 持有，不使用全局可变字符串池。

### 3.2 IdentifierPool

IdentifierPool 属于 Parse Session：

- 首次遇到标识符时按 UTF-8 字节计算哈希并驻留；
- 每个唯一标识符分配 IdentifierId，并保存一份可供现有 Statement/Resolver 使用的 QString；
- 常见关键字在驻留时分类为 KeywordId；
- 宏表、参数名和条件运算符使用 IdentifierId；
- Statement 名称只在实际创建 Statement 时取得 QString，不在每个 Token 中复制。

池的 Lifetime 不超过其 TokenBuffer、DeclarationInfo 和求值上下文的最后使用者。Replay 不跨 Session 保存或重放 TokenBuffer，因此也不要求 IdentifierPool 跨 Session 持久化；Statement 和持久求值结果拥有各自所需文本，不持有裸会话 ID。

### 3.3 UnifiedToken

逻辑字段：

```text
kind
spelling / IdentifierId / literal range
spelling location: FileId + line + ch
expansion location（仅宏展开需要）
leading whitespace / flags
matchIndex
directive 或 FileBoundary 所需 payload
```

表示要求：

- 标识符不保存独立 QString；
- 标点使用枚举，不保存重复文本；
- 字面量、数字和合成 Token 使用 arena range；
- `NO_EXPAND`、BOL、前导空白等状态使用位标志；
- FileBoundary 是结构化 Token，不编码为特殊 `#include path:line` 字符串；
- 宏定义等指令可保留结构化 DirectiveId，供 CppParser 创建 Preprocessor Statement。

TokenBuffer 支持整数下标、前向生成和 Cursor checkpoint。括号配对信息在 Token 产生或最终确定时登记，不能通过重新扫描文本来恢复。

### 3.4 UnifiedTokenBatch

CppPreprocessor 向 CppParser 输出：

- UnifiedTokenBuffer；
- SourceManager / IdentifierPool 的共享只读视图；
- previousFileInfos 和本轮 FileInfo；
- boundary/occurrence 信息；
- Replay 和失效所需依赖；
- 停止或失败状态。

Batch 的所有组件共同存活。DeclarationInfo、auto/range-for TokenRange、Lambda return TokenRange 和 StatementBuilder 只保存轻量范围，不在外层续存裸 Token 指针。

## 4. 统一流水线

### 4.1 SourceCursor

SourceCursor 是底层唯一源码扫描器，负责：

- 反斜杠换行拼接；
- 块注释、`//` 注释和注释空白；
- 字符串、字符字面量、raw string 及其跨行状态；
- BOL、指令起始和普通 Token 边界；
- 非活动分支中只定位指令所需的最小扫描。

活跃分支不为注释单独生成一份清理后的文件；非活跃分支不生成普通源码文本。

### 4.2 DirectiveEngine

DirectiveEngine 从 SourceCursor 消费逻辑行：

- 识别 define/undef/include/if/elif/else/endif/pragma 等指令；
- 管理 include 栈、header guard 和 once-only 文件；
- 维护宏环境、条件栈和 include occurrence；
- 生成结构化 Directive Token 或侧表；
- 保留现有最大嵌套深度、循环防护和停止请求语义。

### 4.3 MacroEngine

MacroEngine 使用统一 Token 表示：

- replacement list 在 define 时编译为 Token/Argument 项；
- 对象宏和函数宏通过 expansion context 引用 replacement，不复制 QString；
- 活动宏使用 Define/Expansion 身份计数，不扫描字符串 Frame 名称；
- `#`、`##`、可变参数和 `__VA_OPT__` 在同一 Token 层处理；
- 参数预展开结果只在当前调用内复用；
- 动态宏使用调用位置的文件/行信息；
- 不产生每行 expanded QString。

宏语义必须遵循现有测试和标准规则；此前发现的 `__has_builtin`、`__FILE__`、`__LINE__` 等差异是独立正确性工作，不夹带在本性能重写中批量改变行为。若重写必须触及同一入口，应单独列测试和提交。

### 4.4 条件表达式

条件求值器直接读取 MacroEngine 输出 Cursor：

- `defined`、`__has_include`、`__has_builtin` 在指令语境处理；
- 未定义标识符按条件规则处理；
- 整数解析和运算使用统一 TokenRef；
- 不构造“输入 Token 数组 → 展开 Token 数组 → 表达式 Token 数组”的重复容器；
- Replay 依赖在读取标识符时记录。

### 4.5 Parser 消费

CppParser 直接建立 UnifiedTokenCursor：

- FileBoundary 提供结构化 FileId、occurrence 和 ancestor；
- Preprocessor Statement 从结构化 Directive 数据生成；
- DeclarationParser 使用 TokenRange 和规范化拼接；
- auto、range-for、lambda return expression 继续引用原 Token 范围；
- StatementBuilder 不再为这些表达式重新分词。

## 5. Legacy TokenList 适配

现有大量生产接口使用 `CppTokenizer::Token` / `TokenList`。采用“一个语义核心、边界适配”的方式，而不是维护第二套解析器。

### 5.1 独立文本分词

`CppTokenizer::tokenize(QStringList)` 使用同一 UnifiedLexer 的独立文本模式：

- 不执行 include 和宏展开；
- 生成现有 TokenKind、位置、matchIndex 和文件边界视图；
- 返回既有 TokenList，供 Editor、Refactor、Resolver 等调用。

### 5.2 旧 TokenList 进入统一求值

对仍接受 TokenList 的公开求值入口，在边界一次性转换为 UnifiedTokenBuffer，之后复用同一 Evaluator。短表达式转换成本可接受，完整 TU 主路径不发生该转换。

不允许长期保留“UnifiedToken 求值”和“Legacy TokenList 求值”两套语法规则。

### 5.3 旧 TokenList 输出

确有需要时，可从 UnifiedTokenBuffer 物化 TokenList：

- 标识符文本共享 IdentifierPool 中的 QString；
- 文件路径共享 SourceManager 中的 QString；
- 仅在旧接口被调用时执行；
- CppParser 完整 Parse 不调用该适配器。

## 6. Replay、失效与生命周期

### 6.1 Replay 不缓存 Preprocess/Token 内容

ReplayRecord 继续保持现有职责，不增加 Token 范围或预处理输出缓存。每条 occurrence 只保存：

- 进入边界时的用户宏条件和有序 boundaryPrefix；
- 该 occurrence 的 include 闭包；
- 聚合 define/undef。

命中时只恢复聚合宏环境、标记本轮逻辑生效文件并复用 StatementModel 中既有 Statement；不重新读取或扫描系统子树，也不向 UnifiedTokenBuffer 重放该子树的 Declaration Token。TokenBatch 需携带本轮生效 FileInfo/Replay 元数据，使 CppParser 不错误清理或重复构建这些 Statement。

后续边界的宏快照必须基于已恢复的 define/undef。任一 occurrence 校验失败仍按现有整体重启规则处理。稳定 reparse 的验收是无全扫、无重复 Statement、宏和可见性一致，而不是 Token 缓存命中。

### 6.2 失效

文件失效仍以 FileInfo、include 闭包、occurrence 和 Statement 来源为准：

- 文件内容变化使对应 SourceManager/Token 范围失效；
- 宏依赖变化使相关 ReplayRecord 失效；
- Statement 按 definition/declaration occurrence 两阶段清理；
- 删除 Token 缓存不得提前删除仍被其它 occurrence 使用的 Statement。

### 6.3 生命周期与线程

- Session 独占可变 SourceManager、IdentifierPool、MacroEngine 和 TokenBuffer；
- Parse 完成后交给 Resolver 的视图只读；
- 无全局可变 IdentifierPool 或宏状态；
- StopRequested 在 SourceCursor、include 和宏循环中检查；
- Editor 关闭和应用退出继续沿用现有 Session/Registry 生命周期规则。

## 7. 迁移顺序

最终实现不保留双流水线。开发期间各组件先独立验证，CppParser 主路径一次性切换后删除旧实现。

1. **生产契约与 Preprocess 结果表征**：先引入测试用 TokenSnapshot 和 golden 转换器，把现有 expanded QStringList 正确性断言完整迁移为 TokenList/Token 子序列断言，并证明它们在旧实现上通过；同时补齐 CppParser 查询、位置、失效、独立 Tokenizer 和 Evaluator 测试，不以私有 PpToken 结构作为契约。
2. **基础模型**：SourceManager、IdentifierPool、UnifiedToken、TokenBuffer、Cursor 和 Legacy 适配。
3. **SourceCursor**：行拼接、注释、字面量、raw string 和 Unicode 标识符。
4. **Directive/MacroEngine**：include、条件、宏、动态位置及结构化 Directive。
5. **Parser 主路径切换**：CppParser 消费 TokenBatch；DeclarationParser 全文改为 Token 范围拼接；Builder/Evaluator 使用统一范围。
6. **Replay 语义迁移**：ReplayRecord 继续只保存条件、include 闭包和聚合 define/undef，不增加 Token 内容缓存；完成多 occurrence、失效、Statement 保留和无全扫验证。
7. **删除旧主路径**：删除 expanded Session.result 和完整 TU 的 CppTokenizer 二次扫描，不引入运行时功能开关。独立 CppTokenizer 完整保留；PpTokenizer/PpExpander 只有在生产消费复核和测试迁移完成后才能删除。

每一步可以有内部新组件，但最终合入边界必须包含主路径切换和旧路径删除，避免长期维护两套实现。

## 8. 测试设计

### 8.1 Preprocess 正确性测试的无损迁移

原有 Preprocess 结果正确性测试必须完整保留，并迁移为统一 TokenList 检查。不得因为主路径不再生成 expanded QStringList 而删除 golden、宏、include、条件分支或 Replay 测试，也不能只保留“CppParser 最终能解析”作为替代。

测试辅助层引入与生产私有结构无关的 TokenSnapshot：

```text
TokenKind
精确 Token 文本
前导分隔/必要空白、BOL 和逻辑行
文件身份与 line/ch（位置相关场景）
FileBoundary / Directive payload
```

迁移方式：

- 现有 golden 文本文件继续作为独立预期来源，由测试辅助器转换为预期 TokenSnapshot；不要求把大批 golden 手工改写为另一种私有格式。
- 旧实现先通过 Legacy TokenList 生成实际 TokenSnapshot，完成全部断言迁移并跑通，形成切换前表征。
- 新实现直接由 UnifiedTokenBuffer 生成实际 TokenSnapshot，与同一批 golden 比较，不经过 expanded QStringList。
- 词法和 golden 转换器自身有独立小样本测试，避免实际与预期使用同一错误路径后相互抵消。

`test_macro_replace_1/6/7/8`、条件 golden 等原 `QCOMPARE(QStringList, QStringList)` 改为完整 TokenSnapshot 序列比较。比较不能只保留标识符文本：

- 字符串化、Token 粘贴和字面量必须比较精确文本；
- 原 golden 中有意义的空格、换行和行对齐通过前导分隔、BOL/逻辑行断言保留；
- raw string 内容逐 Token 比较，不做 trim 或重排版；
- 必要的文件、行列和括号配对继续单独断言。

原 `session.result.contains/count("int value;")` 改为 Token 子序列查询，例如 `{int, value, ;}` 的存在性和出现次数；不能只数 `value` 标识符，以免丢失声明结构。`result.isEmpty()` 改为检查有效代码 Token 是否为空，FileBoundary/Directive 是否允许为空则由各场景明确指定。

include 测试分别断言：

- 有效代码 TokenList；
- FileBoundary 的文件、进入/返回顺序和 occurrence；
- include guard/once-only skip 与 Replay 事件。

原 PpTokenizer/PpExpander 测试逐场景迁移到 UnifiedLexer/MacroEngine/TokenBuffer，不因类被删除而删除用例。递归宏、空宏、字符串化、粘贴、参数预展开、可变参数、条件模式和惰性扫描等场景建立一一对应清单；性能计数断言改为新实现的测试计数器，语义断言仍检查输出 Token。

合入前必须提供旧测试到新断言的映射，数据驱动用例的每个分支数量不得减少。旧引擎删除前，新 TokenList 断言必须全部通过；不得以更新 golden 的方式掩盖未解释的语义变化。

### 8.2 词法和宏语义

覆盖：

- 行拼接、行尾空白、块/行注释及注释中的伪指令；
- 字符串、字符、raw string、多行 raw string；
- `#`、`##`、递归/互递归宏、空宏、可变参数和 `__VA_OPT__`；
- 条件表达式、include guard、pragma once、include-next 和深度限制；
- Unicode/XID、`$`、UTF-16 列映射；
- TokenRange 的 `>>`、嵌套括号和跨行位置。

### 8.3 Parser 对外行为

保持并运行：

- Statement 类型、fullName、位置、定义/声明和 class browser 所需信息；
- Parser hint、function tip、goto、Rename 和语义高亮；
- auto、lambda、range-for、模板和运算符重载；
- 独立 CppTokenizer 与 Evaluator 的现有生产入口；
- GCC 15.3 和 Clang/libc++ 标准库公开 API 基线。

`qualifiedNameText` 改为规范化 Token 拼接后，对源码空白布局的断言应改为语义文本断言，不得接受名字或模板结构变化。

### 8.4 Replay 与失效

完整保留现有场景：

- 稳定 bits/stdc++.h 重解析不重新扫描；
- 多 root、多 occurrence 和重复无保护 include；
- 宏/include 顺序变化、undef、文件触摸和编辑器版本变化；
- 文件失效后 Statement 和作用域树恢复；
- 取消、关闭和退出不遗留悬空 Token/SourceManager 指针。

### 8.5 语义对照

`E:/workspaces/source/preprocess-semantic-diff-gcc15.3/` 保存 GCC 15.3 对照中间结果。重写可复用其语义 Token dump 方法，但临时 dump 代码不进入生产路径。

已知语义差异应建立独立正确性任务，不用本性能重写掩盖或扩大差异。

## 9. 性能与验收

基线为合并后 master 的 GCC 15.3/C++17 Release 完整 Parse，当前约 0.9–1.0 秒，Statement 61321。正式测量直接运行 Release、关闭详细插桩、预热后交替 A/B。

新阶段计时建议：

- Source read/decode；
- Lex/Directive/Macro 合计；
- Declaration parse；
- Statement build；
- Replay hit；
- 完整 Parse。

不得把旧 Preprocess 与新 Lex/Macro 单项直接作等口径收益，主要验收完整 Parse、内存分配和稳定 reparse。

每项必须：

1. Parser 与 Editor 专项通过；
2. Release、Debug 全量 CTest 通过；
3. Statement、公开 API、导航和失效结果一致；
4. 报告原始样本、中位数和异常负载，不删异常样本制造收益；
5. 未经明确要求不提交、合并或推送。

## 10. 非目标

- 不生成完整 C/C++ AST；
- 不同时重写 StatementModel 或 Resolver 的语义规则；
- 不批量修正已知预处理语义差异；
- 不为兼容保留 expanded QStringList 主路径；
- 不保留 PpTokenizer/PpExpander 双实现；
- 不在本次设计中引入持久 PCH、全局 IdentifierPool 或跨进程缓存。
