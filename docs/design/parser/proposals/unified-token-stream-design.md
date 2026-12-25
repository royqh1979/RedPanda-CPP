# 统一 Token 流设计

状态：设计待评审，步骤 1/2 已实现。核心算法见 `unified-token-stream-core-algorithms.md`；步骤 1–2 接口见 `unified-token-stream-step1-2-interfaces.md`；步骤 3 生成器、宏与 Replay 接口见 `unified-token-stream-step3-directive-macro-design.md`。

## 0. 已确认设计约束

### 0.1 架构与生命周期

1. **测试先行**：先完成现有测试的无损迁移、缺失场景补充和旧实现表征，全部通过后才能开始生产实现。测试源码、预期数据、旧用例到新断言的映射及验收门禁必须先于新组件落地；不得以删除、跳过或放宽断言换取新实现通过。
2. **生成与解析分阶段**：Preprocess 与 Tokenize 合并为同一个生成阶段，完整结束后才能开始 Parse。Replay 整体重启只丢弃并重建尚未交给 Parser 的 TokenBatch。只有最终 TokenBatch、文件元数据和失效信息冻结后，才清理旧 Statement，并由 Parser 只读消费。Parser 的 peek、回溯和 skipToMatch 不得驱动宏、include、文件读取或 Replay，不引入 StatementModel 事务或 Parser/预处理并发构建。
3. **Define 跨 Session 自持文本**：ReplayOccurrence 会持有并恢复 PDefine（`parserutils.h:592-627`、`cpppreprocessor.cpp:1402-1410`），因此持久 Define 自己拥有 replacement Token 文本，不得引用 Session 文本存储。普通展开 Token 可以引用 Define 自有文本。
4. **不使用全量 QChar arena**：现有文件输入、编辑器回调和预处理缓存以 QStringList 为主。SourceFile 持有载入后不可变的 QStringList，普通 Token 使用非 owning spelling view，避免为每个标识符构造 QString，也避免把全部源字符再复制一份。跨行拼接、字符串化和粘贴等无法直接引用原始行的少量合成文本由 Session 持有 QString；只有 profile 证明其分配成本显著后，才可单独评估合成文本 arena。
5. **精确空白和有效位置**：Token 必须能重建现有宏算法所需的精确前导空白，不能只保存“是否有空白”标志。宏生成的 Statement 使用调用点的有效文件、位置和 boundary ancestor；`#define` 等源码指令使用源码 spelling location。行拼接同时保留物理位置和旧 golden 所需逻辑行契约。
   - **文件边界接口**：最终统一 Token 流中不再产生文本为 `#include ...` 的 Token。文件边界使用新增的 `Whitespace` Token 类型表示，Token 本身是空白分隔语义（spelling 为空白文本）。`UnifiedToken.boundaryIndex` 指向 Buffer/Batch 侧表 `UnifiedFileBoundary`，其 `targetFileId` 和独立 `targetLine` 给出目标文件与 0-based 起始行（进入子文件为 `0`，返回父文件为 include 逻辑指令起始物理行 + 1；后续代码 Token 的物理行号由各自 Token 的位置直接给出），Enter/Return、occurrence 与 boundaryAncestor 也在该侧表。测试快照适配时映射为 fileName/boundaryTargetLine。
   - **字面量保留原值**：最终 TokenBuffer 中的 `StringLiteral`（含普通字符串、各编码前缀和 raw string）和 `CharacterLiteral` 的 Token 文本保留完整原始字面量 spelling，`kind` 保持不变，不做统一替换；生成期内部、Parser 常量求值、显示拼接和持久 TokenList 都使用同一原始字面量文本。
6. **语义字段分类迁移**：保留 `fullName/qualifiedName/normalizedArgs` 和已求值常量等规范语义 QString；能立即建立结构的类型信息直接结构化；只有后续仍需按 Token 求值的字段才选择性持久化 TokenList；auto/range-for/lambda return 等构建期表达式只保留 Session Range。本次不重做 StatementModel 签名体系。
7. **保留现有生产兼容行为**：统一流水线必须覆盖 header-name 和宏产生的 include 操作数，以及原第二次 CppTokenizer 负责的 attributes、`__extension__`、`_Pragma` 跳过行为。括号配对使用全局打开符栈并保留 CrossFile/FileEnd 语义。临时宏参数 Buffer 与最终输出 Buffer 分离。
8. **独立组件不捆绑重写**：独立 CppTokenizer 保留现有生产接口和行为，本次只退出完整 TU 的第二次扫描；不把其底层复用或 Evaluator 全面改写作为主路径切换前提。后续复用须有独立测试、profile 和方案。

### 0.2 测试门禁

- 旧 `CppTokenizer::Token` 不含精确前导空白（`cpptokenizer.h:43-49`），不能仅凭 Legacy TokenList 表征全部 golden 空白。TokenSnapshot 负责 Token 类型、精确 spelling、逻辑行、文件和必要位置；普通布局及字符串化空白由独立 golden/测试适配器断言。
- 必须定义哪些结构化 Directive 属于旧 `session.result` 的可观察输出，避免新实现额外输出 `#if/#endif` 等事件后与既有 golden 失去同口径。
- 必须补齐 Replay 重启、Replay Define 跨 Session、宏生成声明位置、行拼接内标识符、跨文件配对、持久 TokenList、无效粘贴、header-name、attribute 兼容和取消路径。
- Replay、失效和 Statement 清理验证与 Parser 主路径切换属于同一个验收单元。
- 实施顺序固定为：**测试迁移与完善并全部通过 → 基础模型 → SourceCursor → Directive/MacroEngine → 完整生成并冻结 TokenBatch → Parser/Replay/失效统一切换 → 全量验证后删除旧 expanded-text 主路径**。任何生产实现阶段都不得回头削弱已确定的测试预期。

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
SourceManager（不可变 QStringList）
→ UnifiedLexer / DirectiveEngine / MacroEngine
→ 完成 Replay 重启并冻结 UnifiedTokenBatch
→ 按文件快照清理旧 Statement
→ CppParser / DeclarationParser / StatementBuilder 只读消费
```

同时实现：

- 标识符保留非 owning QChar spelling view，宏按文本直接查 Define，不为每个 Token 构造 QString；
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

### 2.3 DeclarationParser 保留 Token 序列

已确认不再要求 DeclarationParser 从 `CppTokenizer::sourceLines()` 截取完整原始文本，也不要求把待求值的模板实参、默认实参、requires/noexcept 等输入先拼成字符串再重新 Tokenize。解析期间 DeclarationInfo 保存 UnifiedTokenRange；只有确需跨 Session 的语义输入才物化为自持 QString TokenList。

持久字段按语义分为四类：

1. **规范语义 QString**：`fullName`、`qualifiedName`、`normalizedArgs`、已求值的常量结果，以及宏/alias 等已经以规范名字或值表示的字段。`normalizedArgs` 继续由结构化参数生成并用于声明合并和重载，本次不改成另一套结构化签名体系。
2. **直接结构化语义**：`TypeInfo`、模板实参、`templatePattern`、trailing return 和 base class 在 Statement 建立时形成结构；`qualifiedNameText` 等仍被查询使用的规范文本可以保留，但不得冒充仅用于 pretty print 的文本。
3. **持久待求值 TokenList**：函数和模板默认实参、继承后的默认实参、template/function requires、`noexcept(expr)`、未求值的 constexpr 初始化器、非类型模板实参及参与模板推导的数组边界。默认实参继承和标识符替换直接处理 TokenList，不再拼字符串后分词。
4. **Session 内 UnifiedTokenRange**：auto、range-for、lambda return、普通初始化器和 enum 构建期表达式，在 StatementBuilder 完成所需求值后不持久保存 Range。

只有 pretty print、parser hint、function tip、class browser 等显示路径才按 Token 拼接普通显示文本。显示拼接直接使用 Token 的原始 spelling（含字符串/字符字面量原值），不访问 `sourceLines()`。规范语义 QString、待求值 TokenList 和显示文本是不同视图，不得相互替代（显示文本不用于常量求值或特化匹配键）。

CppTokenizer 的独立 `sourceLines()` 保留给独立文本分词场景，但主路径 UnifiedTokenCursor 和 DeclarationParser 不再依赖它。

### 2.4 内部组件调整边界

`CppTokenizer` 是持续保留的生产组件，不是待删除旧实现。它继续服务 Editor、Refactor、Resolver、Evaluator 等独立文本分词和 TokenList 场景；`TokenKind`、`Token`、`TokenList`、`tokenize()`、`setTokens()`、`numberTokenKind()`、`relocateTokens()`、下标/`tokenCount()`/`tokens()`、`sourceLines()`、`fileEndToken()` 和停止处理器的行为均须保留。它只退出完整 TU 的“预处理后第二次扫描”路径。

PpTokenizer、PpExpander 及其私有 Token/Frame 结构当前只见于预处理器内部和测试，但仍须在切换前重新生成生产消费清单。确认没有其它生产消费者、对应测试已迁移且新路径全部通过后，才能删除；否则保留必要实现或适配。最终不得无条件以“内部类”为由删除任何 Tokenizer。

### 2.5 设计决策的代码核实记录

以下只记录已经核实的现状；新组件名称和新数据结构属于提案，不冒充当前实现事实。

- **CppParser 消费展开文本**：`RedPandaIDE/src/parser/cppparser.cpp:115` 调用 `preprocess(session, fileName)`，`:122` 对 `session.result` 再 Tokenize，`:128` 使用 `previousFileInfos`，`:137` 使用 `boundaryAncestors`。因此 TokenBatch 必须替代文本输出，同时继续提供失效和边界元数据。
- **DeclarationParser 依赖 sourceLines**：`RedPandaIDE/src/parser/cpptokencursor.cpp:19-20` 保存 `tokens()` 和 `sourceLines()`；`RedPandaIDE/src/parser/cppdeclarationparser.cpp:1281-1304` 按 Token 位置从行表截取原文。已确认改为保留 UnifiedTokenRange、按字段分类结构化或选择性物化 TokenList，只有显示时拼接；这不是声称当前已经如此。
- **独立 CppTokenizer 有生产消费者**：`RedPandaIDE/src/editor/editor.cpp:2872-2875` 对声明文本分词并建立 Cursor，`RedPandaIDE/src/refactor/cpprefactor.cpp:76-80` 读取分词结果，Resolver/Evaluator 也存在 TokenList 消费。因此 CppTokenizer 必须保留。
- **Replay 不保存预处理内容**：`RedPandaIDE/src/parser/parserutils.h:592-645` 的 ReplayOccurrence/ReplayRecord 只有条件、prefix、includes、define/undef 和 occurrence 列表；`RedPandaIDE/src/parser/cpppreprocessor.cpp:1395-1411` 只恢复 processed 与聚合宏。`RedPandaIDE/src/parser/cppparser.cpp:127-128` 的既有结果清理由文件快照驱动，不能把 Replay 描述为 Token 输出重放。
- **PpTokenizer/PpExpander 的当前生产使用范围**：生产搜索命中 `cpppreprocessor.cpp` 和 `ppexpander.cpp/.h`，例如 `cpppreprocessor.cpp:838-839`、`:1642-1643`、`:1685-1686`；其它命中在 `RedPandaIDE/test/`。这只是当前审计结果，删除前仍须复核，不能据此删除 CppTokenizer。
- **Preprocess golden 测试确实存在**：例如 `RedPandaIDE/test/test_cpppreprocessor.cpp:33-43` 直接比较 `session.result` 与结果资源，`:100-110` 等场景同样如此。因此测试必须迁移到 TokenList 断言，不能假定它们只验证 Parser 最终结果。

SourceManager 的不可变 QStringList/spelling view、UnifiedTokenBuffer 和结构化 Directive 都属于新提案。IdentifierPool 的暂缓结论见 3.2。必须先完成消费清单、测试迁移和旧实现表征，测试门禁通过后再以原型验证性能可行性；不能仅凭命名或类访问级别作出删除/兼容结论。

## 3. 核心数据模型

### 3.1 SourceManager 与文本所有权

每次 Parse Session 拥有一个 SourceManager，负责：

- 磁盘文件和编辑器内存文件的统一输入；
- 文件身份 SourceFileId、规范路径和文件版本；
- 持有载入后不可变的 UTF-16 `QStringList`，不为统一 Token 流额外 join 或复制完整文件；
- 原生 0-based `line/ch`、物理行与逻辑行映射；
- include occurrence、boundary ancestor 和文件依赖元数据。

磁盘输入按既有编码规则一次解码为 QStringList，编辑器 QStringList 直接隐式共享，不增加 UTF-8 中转。Token 的字符位置和 QSynEdit 的 `ch` 都使用 UTF-16 code unit；ASCII 仅作为扫描快路径。标识符起点/后续 code point 判断直接调用 QSynEdit 已有的 `cppIdStartCodePointLen()` / `cppIdPartCodePointLen()`，不另写代理对或 Unicode 分类逻辑。

文本所有权固定为：

- 步骤 1 的公开类型为 `SourceFileId`、`UnifiedSourceLocation`、`SourceFile`、`SourceManager`；SourceManager 以 `std::deque<SourceFile>` 和 `std::deque<QString>` 分别保持文件与合成文本引用稳定，`storeSyntheticText()` 返回 QStringView；
- **普通源码 Token**：引用 SourceFile 持有的不可变行文本；
- **宏 replacement Token**：引用唯一 `Define/PDefine` 自己拥有的不可变 value 文本；步骤 3 扩展旧 Define 增加 unifiedReplacement，删除极简 UnifiedDefine。硬 Define、Session 和 Replay 共用同一宏对象，不引用旧 Session 文本；
- **合成 Token**：跨行拼接、字符串化、粘贴等无法直接引用原始行的文本，由 Session 持有 QString；
- **跨 Session 语义 Token**：选择性物化为自持 QString TokenList。

非 owning spelling view 只能在所有者存活且文本不可变时使用，不得写入 Statement、FileInfo、Registry 或 ReplayRecord。初版不建立全量 QChar arena，也不建立全局可变字符串池。

### 3.2 标识符文本与宏表（IdentifierPool 暂缓）

当前方案不引入 IdentifierPool/IdentifierId。UnifiedToken 的标识符只保存非 owning QChar spelling view；MacroEnv 直接按标识符文本查找 Define，查找时可用 `QString::fromRawData()` 避免复制字符。Define 自身持有名字、replacement Token、参数和来源，活动宏状态由 Session 按 Define 身份维护。Statement 创建时从 Token spelling 取得自持 QString，StatementMap 继续以 QString 为 key。

保留以下讨论结论，作为以后重新评估的前置条件：

- 当前 Resolver、补全和导航大量围绕持久 StatementMap 查询；StatementMap 使用 QString 时，Session IdentifierId 的收益主要止于 Statement 创建，Pool 插入可能是负收益。
- Session IdentifierId 不能直接作为跨 Session 的 Statement/StatementMap key，Statement 也不得持有 Pool/Session。
- “先查 Pool 得 ID，再按 ID 查宏表”会形成两次查找，不是合理实现。
- 若未来统一引入 Pool，Define/currentMacro 应直接保存在 Pool Entry 内，一次驻留查找同时得到宏绑定，不另设 Define 数组或第二次哈希查找。
- 只有在 StatementModel 也形成持久 NameId 体系、跨 Session 生命周期清晰且 profile 证明收益后，才统一重评 IdentifierPool，不在本方案中做半套 ID 化。

### 3.3 UnifiedToken

步骤 1 固定为以下字段（完整声明见步骤 1–2 接口文档）：

```text
kind: CppTokenizer::TokenKind
spelling: QStringView
spellingLocation / effectiveLocation: UnifiedSourceLocation{SourceFileId,SourcePosition}
logicalLine: int
matchIndex: int
leadingWhitespace: QStringView
atBol / noExpand: bool
boundaryIndex: int（仅 Whitespace 边界 Token 指向 UnifiedFileBoundary 侧表）
```

`UnifiedFileBoundary` 是 Buffer 内、随 Batch 冻结的侧表项，字段固定为 `tokenIndex`、`kind(Enter/Return)`、`targetFileId`、独立 `targetLine`、`occurrence`、`boundaryAncestor`。普通 Token 不携带路径 QString 或边界 payload；步骤 3 才增加结构化 Directive payload。

表示要求：

- 标识符和普通字面量不保存独立 QString；
- 标点统一为 `kind == Operator`，spelling 仍用 QStringView 保存精确文本；不另建 PunctKind 枚举或重复 QString；
- 前导空白必须保留宏字符串化所需的精确内容；位标志只表达 BOL、`NO_EXPAND` 等状态，不能代替空白文本；
- 文件边界不再使用 `FileBoundary` 文本 Token，也不编码 `#include path:line` 字符串：统一为 `kind == Whitespace` 的边界 Token，spelling 为空白（如 `" "`），`boundaryIndex` 指向 `UnifiedFileBoundary`，从侧表读取 `targetFileId`、0-based `targetLine`、Enter/Return、occurrence 和 boundaryAncestor；它在 Buffer 中占独立下标并承担 matchIndex 边界锚点作用。Parser 原有的 FileBoundary 分支改为经 `isFileBoundaryToken()` 检查并读取侧表，通用 TokenSequence 子序列/求值视图跳过它；
- **Token kind 与边界判别唯一性**：`CppTokenizer::TokenKind` 在实现步骤只在枚举末尾追加 `Whitespace` 一个值（既有枚举数值不变；独立 `CppTokenizer` 不发出该值，仍发 `FileBoundary`）。最终 Buffer 的普通空白只保存在普通 Token 的 `leadingWhitespace`/`atBol` 属性中，绝不单独发出 `Whitespace` Token，因此 `kind == Whitespace` 在最终 Buffer 中唯一标识文件边界。结构化指令 Token 的 `kind` 沿用 `CppTokenizer::TokenKind::Preprocessor`，Parser 指令分支读取其 Directive payload（`#define` 名/参数/值等结构化数据）而不解析 `token.text` 指令字符串；TokenSequence 求值视图同样跳过 `Preprocessor` 指令 Token；
- 字符串/字符字面量在最终 Buffer 与生成期内部使用同一精确原始 spelling（含前缀、raw string 分隔符和用户定义后缀）；跨行 raw string 扫描精确定位结束 delimiter 并推进后续 Token 的物理行列，多行 raw string 文本以 `\n` 连接各行后由 Session 持有；
- 宏定义等指令保留结构化 Directive 数据，供 CppParser 创建 Preprocessor Statement；
- Statement occurrence 使用最外层调用点的 effective location 和当前 occurrence/ancestor，源码 Preprocessor Statement 使用指令自身 spelling location。

生成阶段向 TokenBuffer 追加 Token，并在冻结前完成括号配对。Parser 只读访问冻结 Buffer，支持整数下标和 Cursor checkpoint，不触发生成行为。

### 3.4 UnifiedTokenBatch

CppPreprocessor 向 CppParser 输出：

- 已完成并冻结的 UnifiedTokenBuffer；
- SourceManager 的只读视图；
- previousFileInfos 和本轮 FileInfo；
- boundary/occurrence/ancestor 信息；
- Replay 和失效所需依赖；
- 停止或失败状态。

生成阶段必须处理完 Replay 整体重启。被重启丢弃的 Batch 不得交给 Parser，不得触发 Statement 清理或构建。最终 Batch 冻结后，先按文件快照清理旧 Statement，再由 CppParser、DeclarationParser 和 StatementBuilder 只读消费。

Batch、SourceManager、合成文本所有者、UnifiedTokenBuffer 和临时宏参数 Buffer 只在 Parse Session 内共同存活。DeclarationInfo、auto/range-for UnifiedTokenRange、Lambda return UnifiedTokenRange 和 StatementBuilder 只在 Session 内保存轻量范围，不持久保存裸 Token 指针或 spelling view。

Session 结束前，需要长期保留的语义 Token 序列必须物化为自持 QString TokenList，并重设子范围 matchIndex。Registry、ReplayRecord 和 FileInfo 不保存 SourceManager、UnifiedTokenRange 或 TokenBuffer；Statement/FileInfo 只持有自持 TokenList、规范语义键和文本。

### 3.5 术语与生命周期

**UnifiedTokenRange** 是冻结 TokenBuffer 中的一段 checkpoint 视图，通常为 `[start,end)`；起止 `UnifiedTokenCheckpoint` 都包含 `index/greaterConsumed`，以处理 `>>` 拆分。Legacy `CppTokenizer` 使用的现有 `TokenRange{start,end}` 不在步骤 1 修改。UnifiedTokenRange 只用于 Session 内避免复制，例如模板实参、初始化器和 lambda return 表达式；它不是文本，也不拥有 TokenBuffer，Session 结束后失效。

**持久 TokenList** 是一组真正拥有数据的 Token 值。每个 Token 自持 QString 文本、文件名和 SourcePosition，截取时 matchIndex 重新映射到子范围；半消费的 `>>` 必须转换成一个或两个明确的 `>` Token，不能把 Cursor 临时状态伪装成持久 Token 状态。Statement/FileInfo 只以这种方式保存跨 Session 的语义 Token。

StatementBuilder、Resolver 等工作对象可以在 Parse 执行期间持有 Session/Batch 的只读引用，但它们创建的 Statement、持久 TypeInfo 和 FileInfo 不得持有 Session、Batch、SourceManager、合成文本所有者、TokenBuffer、UnifiedTokenRange 或 spelling view。之前讨论的 Statement 持有 TokenBundle 方案不采用；IdentifierPool 暂缓结论见 3.2。

## 4. 统一流水线

### 4.1 SourceCursor

SourceCursor 的公开类型名为 `UnifiedSourceCursor`，是单文件底层源码扫描器，负责：

- 反斜杠换行拼接及无法直接引用原始行时的合成 spelling；
- 块注释、`//` 注释和注释空白；
- 字符串、字符字面量、raw string、用户定义后缀及其跨行状态；
- BOL、指令起始和普通 Token 边界；BOL `#` 本身发 Operator，指令名与操作数继续由同一词法流输出，后续 DirectiveEngine 用 logicalLine 与 peekToken 界定逻辑指令行，不二次扫描文本；
- 非活动分支中只定位指令所需的最小扫描；
- 物理位置、有效位置和逻辑输出行的映射；逐物理行只保存 trailingWhitespace 布局侧表，不生成完整清理后源文件。空白段延迟提交：同逻辑行后随 Token 接收 leadingWhitespace，未拼接换行或 EOF 才归入对应物理行 trailingWhitespace，每个真实空白/注释分隔段只记录一次；

活跃分支不为注释单独生成一份清理后的文件；非活跃分支不生成普通源码文本。

### 4.2 DirectiveEngine

DirectiveEngine 从 SourceCursor 消费逻辑行：

- 识别 define/undef/include/if/elif/else/endif/pragma 等指令；
- 直接解析 `<...>` 和 `"..."` header-name；唯一起点/宏展开共用 `readHeaderNameOperand()`，按 Token spelling 和 Token 间精确 leadingWhitespace 读取操作数，不调用显示拼接，也不回读另一套原始行区间；
- 对宏形式的 include 操作数先按宏规则展开，再按既有 header-name 规则解析；`__has_include*` 复用同一路径解析接口；
- 管理 include 栈、header guard 和 once-only 文件；
- 维护宏环境、条件栈和 include occurrence；
- 生成结构化 Directive 数据，并明确哪些 Directive 属于旧 `session.result` 的可观察输出；
- 编译 define replacement 时保持既有 GCC attribute 清理行为；
- 保留现有最大嵌套深度、循环防护和停止请求语义。

### 4.3 MacroEngine

MacroEngine 使用统一 Token 表示：

- replacement list 在 define 时编译为 Token/Argument 项，并由持久 Define 自持文本；
- 对象宏和函数宏通过 expansion context 引用 replacement，不复制 QString；
- 活动宏使用 Define/Expansion 身份计数，不扫描字符串 Frame 名称；
- `#`、`##`、可变参数和 `__VA_OPT__` 在同一 Token 层处理；
- 参数预展开结果只在当前调用内复用；
- 合成文本由 Session 持有，不产生每行 expanded QString。

宏语义必须遵循现有测试和标准规则；此前发现的 `__has_builtin`、`__FILE__`、`__LINE__` 等差异是独立正确性工作，不夹带在本性能重写中批量改变行为。动态宏位置支持的修正不得借“兼容”名义暗中混入；若重写必须触及同一入口，应单独列测试和提交。

### 4.4 条件表达式

条件求值器直接读取 MacroEngine 输出 Cursor：

- `defined`、`__has_include`、`__has_builtin` 在指令语境处理；
- 未定义标识符按条件规则处理；
- 整数解析和运算使用统一 TokenRef；
- 不构造“输入 Token 数组 → 展开 Token 数组 → 表达式 Token 数组”的重复容器；
- Replay 继续使用进入边界时的完整用户宏快照、include 闭包和有序 boundaryPrefix，不在本方案中虚构或新引入逐标识符依赖索引。

### 4.5 TokenBatch 冻结

统一生成阶段处理完全部源码、include、宏和条件后：

- 完成所有 Replay 整体重启，被丢弃轮次不产生或清理 Statement；
- 完成 `Whitespace` 边界 Token 的 `boundaryIndex` 及 `UnifiedFileBoundary{targetFileId,targetLine,kind,occurrence,boundaryAncestor}` 侧表、结构化 Directive 和失效元数据；
- 普通代码 Token 在进入最终 Buffer 前完成 CppCompatibilityFilter；字面量 spelling 在生成期、条件求值和最终 Buffer 中始终为同一原始文本；
- 完成全局括号配对及 SameFile/CrossFile/FileEnd/Unmatched 状态（`Whitespace` 边界 Token 作为跨文件/未配对括号的边界锚点参与 matchIndex）；
- 冻结 TokenBuffer 和 Batch，之后不再允许 Parser 触发文件读取或宏展开。

### 4.6 Parser 消费

CppParser 在冻结 Batch 上建立 UnifiedTokenCursor：

- 先按 previousFileInfos 和最终 Replay 元数据清理旧 Statement，再开始构建；
- `Whitespace` 边界 Token 直接经 `boundaryIndex` 从 `UnifiedFileBoundary` 提供 targetFileId、targetLine、occurrence、boundaryAncestor 和 Enter/Return，不解析任何 `#include` 文本；
- 生成阶段的 CppCompatibilityFilter 已在普通 Token 进入最终 Buffer 前完成（`[[...]]`、`__attribute__`、`alignas`、`__extension__`、`_Pragma` 过滤）；Parser 不再隐藏、跳过或重新提取被过滤文本；
- Preprocessor Statement 从结构化 Directive 数据生成，不为收集 define 再完整扫描一遍 TokenBuffer；
- Declaration occurrence 使用宏最外层调用点的 effective location 和当前 occurrence/ancestor；源码 define 使用指令 spelling location；
- DeclarationParser 和 StatementBuilder 看到的字符串/字符字面量文本就是原始字面量 spelling（与 Legacy `CppTokenizer` Token 文本一致）；常量表达式求值直接按既有规则解析 TokenSequence 中的 Token 文本，现有常量求值器对字符字面量的取值口径保持不变，不在本次重构中顺带改动；
- DeclarationParser 使用 UnifiedTokenRange；只有跨 Session 待求值字段选择性物化 TokenList；
- auto、range-for、lambda return expression 继续引用原 Token 范围，StatementBuilder 不再为这些表达式拼字符串后重新分词。

## 5. Legacy TokenList 适配

现有大量生产接口使用 `CppTokenizer::Token` / `TokenList`。主路径通过只读输入适配复用语义实现，不建立第二套解析或求值规则，也不把独立组件的内部重写作为本次前置条件。

### 5.1 独立文本分词

独立 `CppTokenizer::tokenize(QStringList)` 本次保留现有实现和完整生产行为，继续服务 Editor、Refactor、Resolver 等调用；它只是不再参与完整 TU 的第二次扫描。若以后要让独立 CppTokenizer 复用 UnifiedLexer，必须另立方案并重新验证位置、matchIndex、文件边界、注释、attribute、停止处理和错误恢复。

### 5.2 Evaluator 输入适配

保留现有 Evaluator 语义和公开 TokenList 入口。StatementBuilder 所需的统一范围求值通过只读 `TokenSequence` 输入抽象适配 Legacy TokenList 与 UnifiedTokenBuffer，提供文本、kind、位置、matchIndex 访问；不得拼成 QString 后重新 Tokenize，也不维护两套表达式语法。字面量值直接从 Token 原始文本按既有规则解析，Legacy TokenList 与 UnifiedTokenBuffer 在 TokenSequence 上的字面量文本一致，保证求值行为不变。

公开 QString/TokenList 求值入口可以继续使用独立 CppTokenizer，再经 Legacy 适配进入同一 Evaluator。输入访问层调整不得顺带改变重载、模板、约束或导航语义；若适配无法避免明显复制或大范围改写，应先暂停并提交原型数据，而不是默认全面重写 Evaluator。

### 5.3 持久 TokenList 的选择性物化

只有 2.3 中确需跨 Session 的待求值字段从 UnifiedTokenBuffer 物化 TokenList：

- 标识符和文件路径 QString 由生成的 Token 自持，不引用 SourceFile、Define 或合成文本所有者；字面量 Token 的 `text` 物化为原始字面量 spelling 的自持 QString（与原 Token 文本一致），可直接支持跨 Session 的常量求值、模板实参拼接与显示拼接；
- 子范围 matchIndex 重新映射，外部配对按既有 FileEnd/Unmatched 规则处理；
- 起止 checkpoint 半消费的 `>>` 转成明确数量的 `>` Token，不在 Legacy Token 中保存临时 Cursor 状态；
- 完整 TU 不物化 Legacy TokenList，CppParser 直接读取 UnifiedTokenBuffer；
- Session 结束后，持久 TokenList 可独立用于 Resolver 和显示。

## 6. Replay、失效与生命周期

### 6.1 Replay 不缓存 Preprocess/Token 内容

ReplayRecord 继续保持现有职责，不增加 Token 范围或预处理输出缓存。每条 occurrence 只保存：

- 进入边界时的用户宏条件和有序 boundaryPrefix；
- 该 occurrence 的 include 闭包；
- 聚合 define/undef。

命中时只恢复文本完全自持的聚合 Define/undef、标记本轮逻辑生效文件并复用 StatementModel 中既有 Statement；不重新读取或扫描系统子树，也不向 UnifiedTokenBuffer 重放该子树的 Declaration、Directive 或 Enter/Return `Whitespace` 边界 Token。最终 TokenBatch 需携带本轮生效 FileInfo/Replay 元数据，使 CppParser 不错误清理或重复构建这些 Statement。

后续边界的宏快照必须基于已恢复的 define/undef。任一 occurrence 校验失败仍按现有整体重启规则处理。稳定 reparse 的验收是无全扫、无重复 Statement、宏和可见性一致，而不是 Token 缓存命中。

### 6.2 失效

文件失效仍以 FileInfo、include 闭包、occurrence 和 Statement 来源为准：

- 文件内容变化使相关 FileInfo/ReplayRecord 失效；本轮 SourceManager/TokenBuffer 只随 Session 存在，不进入 Registry；
- 宏依赖变化使相关 ReplayRecord 失效；
- Statement 按 definition/declaration occurrence 两阶段清理；
- 清理 Session Source/Token 缓存不得提前删除仍被其它 occurrence 使用的 Statement；持久 TokenList 随其 Statement/FileInfo 生命周期释放。

### 6.3 生命周期与线程

- 生成阶段由 Session 独占可变 SourceManager、MacroEngine 和 TokenBuffer；冻结后 Parse/StatementBuilder/Resolver 只读访问 Batch；
- Parse 结束后销毁 Session 文本和 TokenBuffer，后续 Resolver 只使用持久 Statement、规范语义键和自持 TokenList，不接收 Session 视图；
- 无全局可变宏状态；
- StopRequested 在 SourceCursor、include 和宏循环中检查；
- Editor 关闭和应用退出继续沿用现有 Session/Registry 生命周期规则。

## 7. 测试先行的迁移顺序

最终实现不保留双流水线。**测试迁移和完善是独立的第一阶段，必须先完成并通过，之后才能开始任何生产实现。**

0. **测试先行阶段（生产实现前置门禁）**：
   - 完成生产消费者清单、语义字段迁移矩阵、旧测试到新断言的一一映射和数据驱动分支清单；
   - 引入测试用 TokenSnapshot、布局/golden 适配器、Token 子序列查询及其自身小样本测试；
   - 把现有 expanded QStringList、PpTokenizer/PpExpander、CppParser 查询、位置、失效、独立 Tokenizer 和 Evaluator 测试完整迁移或补充到稳定测试契约；
   - 补齐本方案 8.2–8.5 的新增场景、输入和预期；旧实现能够执行的表征测试必须全部通过，只有新内部结构才能执行的用例必须先固定测试契约和预期，不得等实现后再反推断言；
   - Release、Debug 全量 CTest 通过，确认没有删除、跳过或放宽旧断言。上述工作未完成，不进入步骤 1。
1. **基础模型实现**：SourceManager、不可变 SourceFile、QStringView spelling、UnifiedToken、UnifiedTokenBuffer、冻结 UnifiedTokenBatch、UnifiedTokenRange 和 UnifiedTokenCursor。步骤 1 的极简 UnifiedDefine 只作当时文本所有权原型，步骤 3 已明确删除并扩展共享 Define/PDefine。临时宏参数在步骤 3 使用独立 UnifiedTokenBuffer 实例，TokenSequence、持久物化和显示拼接在步骤 4 实现。
2. **SourceCursor 实现**：`UnifiedSourceCursor` 完成行拼接、注释、字面量、raw string、Unicode、精确空白、合成文本、逐行 trailingWhitespace 和位置映射。BOL `#` 及指令操作数由同一词法流输出，DirectiveEngine 后续按 logicalLine 消费；通过 P-SC-01..16 和取消测试。
3. **Directive/MacroEngine 实现**：header-name、include、条件、宏、Replay、结构化 Directive 和 CppCompatibilityFilter，生成完整 TokenBatch 并冻结，通过预先落地的预处理测试。新测试纯增量加入，旧槽位零退役；旧 PpTokenizer/PpExpander 与 expandMacros 测试保护到步骤 5。
4. **Parser/Replay/失效统一切换**：先冻结最终 Batch，再清理旧 Statement；CppParser 消费 TokenBatch，DeclarationParser 使用 UnifiedTokenRange，持久字段按矩阵物化，Builder/Evaluator 使用只读 TokenSequence。多 occurrence、失效、Statement 保留和无全扫验证与本步骤同时完成。
5. **删除旧主路径**：全部新测试及 Release、Debug 全量 CTest 通过后，删除 expanded Session.result 和完整 TU 的 CppTokenizer 二次扫描，不引入运行时功能开关。独立 CppTokenizer 完整保留；PpTokenizer/PpExpander 只有在生产消费复核和测试迁移完成后才能删除。

开发中的内部组件可以分步提交，但最终合入边界必须包含主路径切换和旧路径删除。实现过程中发现新问题时必须先报告并补充复现测试，不得修改既有预期来迎合当前实现，也不得未经讨论打补丁继续。

## 8. 测试设计

### 8.1 Preprocess 正确性测试的无损迁移

原有 Preprocess 结果正确性测试必须完整保留并先迁移。不得因为主路径不再生成 expanded QStringList 而删除 golden、宏、include、条件分支或 Replay 测试，也不能只保留“CppParser 最终能解析”作为替代。

测试辅助层引入与生产私有结构无关的两类表征：

```text
TokenSnapshot:
    TokenKind（含统一流的 Whitespace 边界 Token；无旧伪 #include 文本）
    Token spelling（所有 Token 均为精确原始 spelling，含字符串/字符字面量原值）
    BOL / 逻辑输出行
    文件身份与物理/effective line-ch（位置相关场景）
    边界属性（Whitespace Token 的 boundaryIndex；侧表 targetFileId/targetLine/Enter-Return/occurrence/boundaryAncestor，快照映射为 fileName/boundaryTargetLine）与 Directive payload
    matchIndex（配对相关场景）

LayoutSnapshot:
    普通 golden 所需的精确前导空白和行布局
```

旧 `CppTokenizer::Token` 不含精确前导空白，因此：

- 旧实现的 TokenSnapshot 由 Legacy TokenList 生成（旧表征适配器保留原始 Token 形式）；在最终与新契约比较时通过契约比较视图把旧 FileBoundary 映射为边界 Whitespace Token（新侧从 UnifiedFileBoundary 侧表映射 fileName/boundaryTargetLine）；字面量 Token 在新旧两侧同为原始 spelling，直接比较精确 text、kind 与位置；
- 旧实现的 LayoutSnapshot 由测试适配器读取旧 expanded QStringList/golden 布局生成，不能假装从 Legacy Token 恢复空白；
- 新实现的 TokenSnapshot 和 LayoutSnapshot 分别由 UnifiedTokenBuffer、精确 whitespace view、逻辑行及必要布局侧表生成；边界行不再以 `#include path:line` 字符串表示，而以边界 Whitespace Token 属性断言，**Legacy toContractView 与新 fromUnifiedBatch 的 Boundary 布局行统一为固定空串 `""`**；空行和行尾空白不能只靠 Token 前导空白推导，也不需要重新生成完整 expanded QStringList；
- 私有 PpToken/PpExpander Frame 不作为跨实现测试契约。

迁移方式：

- 现有 golden 文本继续作为独立预期来源，由测试辅助器转换为预期 TokenSnapshot/LayoutSnapshot，不要求手工改写为另一种私有格式。
- 词法和 golden 转换器自身先有独立小样本测试，避免实际与预期使用同一错误路径后相互抵消。
- 旧 `session.result` 只输出特定 define/undef 和文件边界；TokenSnapshot 只纳入这些可观察 Directive。新实现用于内部管理的其它指令事件通过独立元数据断言，不直接混入同一 golden 序列。
- 全部迁移后的测试先在旧实现上通过，形成生产实现开始前必须冻结的表征基线。

`test_macro_replace_1/6/7/8`、条件 golden 等原 `QCOMPARE(QStringList, QStringList)` 改为完整 TokenSnapshot 加必要 LayoutSnapshot 比较。比较不能只保留标识符文本：

- Token 粘贴和标识符/运算符必须比较精确 spelling；字符串化直接在最终 Buffer（或 MacroEngine 内部 Token）上比较完整字符串 spelling，保留内部精确空白断言；
- 原 golden 中有意义的空格、换行和行对齐由 LayoutSnapshot、BOL/逻辑行断言保留；
- raw string 作为单个 Token 比较完整原始 spelling，不做 trim 或重排版；
- 必要的文件、行列和括号配对继续单独断言。

原 `session.result.contains/count("int value;")` 改为对同一 `logicalLine` 内完整代码 Token 序列的整行相等查询（如整行恰好为 `{int, value, ;}` 的出现次数/存在性），不跨行、不跨边界、不做行长于期望的子串匹配；也不能只数 `value` 标识符。`result.isEmpty()` 改为检查有效代码 Token 是否为空，边界 `Whitespace` Token/Directive 是否允许存在由各场景明确指定。

include 测试分别断言有效代码 Token、边界 Whitespace Token 经侧表映射的 fileName/boundaryTargetLine 与进入/返回顺序、occurrence、include guard/once-only skip、Replay 事件，以及 header-name/宏操作数路径。

原 PpTokenizer/PpExpander 测试逐场景迁移到稳定测试适配器，不因类被删除而删除用例。递归宏、空宏、字符串化、粘贴、参数预展开、可变参数、条件模式和惰性扫描等场景建立一一对应清单；性能计数断言改为新实现的测试计数器，语义断言仍检查输出 Token。

生产实现开始前必须提交旧测试到新断言的映射，数据驱动分支数量不得减少。不得以更新 golden、跳过用例或放宽断言掩盖未解释的语义变化。

### 8.2 词法、宏与主路径兼容

覆盖：

- 行拼接、行尾空白、拼接内标识符/宏名、物理位置与逻辑输出行的对应；
- 块/行注释及注释中的伪指令；
- 字符串、字符、raw string、多行 raw string、用户定义后缀及精确 spelling；
- `#`、`##`、递归/互递归宏、空宏、可变参数、`__VA_OPT__` 和精确前导空白；
- 直接 header-name、宏产生的 include 操作数、`__has_include*`、include guard、pragma once、include-next 和深度限制；
- 主路径中的 `[[...]]`、`__attribute__`、`alignas`、`__extension__`、`_Pragma` 过滤及过滤后的括号配对；
- 边界 Whitespace Token 的 boundaryIndex、侧表 targetFileId/targetLine（0-based 起始行、Enter/Return）、occurrence/boundaryAncestor、空白 spelling 及其作为括号边界锚点的行为；
- 字符串/raw string/字符字面量在最终 Buffer 中保留完整原始 spelling 且 `kind` 不变；跨行 raw string 后 Token 物理位置正确；`#if 'a' == 97`、条件内字符串语义与 `sizeof("abc")`、`'\n'` 等常量求值直接基于原始字面量文本，结果与旧实现一致；
- Unicode/XID、`$`、UTF-16 列映射；
- UnifiedTokenRange 的 `>>`、嵌套括号、CrossFile/FileEnd 配对和跨行位置；
- Batch 冻结后 Parser 的 peek/restore/skipToMatch 不触发文件、宏或 Replay 副作用。

### 8.3 Parser 对外行为

保持并运行：

- Statement 类型、fullName、位置、定义/声明和 class browser 所需信息；
- 头文件定义宏、主文件调用并生成声明时，Statement 的 effective file/range/ancestor 指向调用点；源码 define 自身仍指向定义行；
- Parser hint、function tip、goto、Rename 和语义高亮；
- auto、lambda、range-for、模板和运算符重载；
- 独立 CppTokenizer 与 Evaluator 的现有生产入口；
- Parse Session 销毁后，持久 TokenList 仍能独立完成模板/默认实参求值、导航和显示（字面量保留原始 spelling，常量求值与模板实参文本键和 Legacy TokenList 一致），且不引用 SourceFile、Define、合成文本所有者、Session、TokenBuffer 或 UnifiedTokenRange；
- 半消费 `>>` 的持久物化、内部/外部 matchIndex 重映射；
- GCC 15.3 和 Clang/libc++ 标准库公开 API 基线。

模板实参、默认实参和 requires/noexcept 等字段应同时验证语义 Token 序列和最终显示文本；Resolver 不得再经过“拼文本→重新 Tokenize”。`qualifiedName/fullName/normalizedArgs` 等语义键必须保持名字、签名和模板结构一致，普通源码空白布局不再作为语义断言。规范语义 QString、结构化类型和持久 TokenList 按 2.3 的矩阵分别验证。

### 8.4 Replay 与失效

完整保留并补充：

- 稳定 bits/stdc++.h 重解析不重新扫描；
- 多 root、多 occurrence 和重复无保护 include；
- 宏/include 顺序变化、undef、文件触摸和编辑器版本变化；
- Replay 整体重启只丢弃未冻结 Batch，不产生、清理或重复 Statement；
- 第一 Session 销毁后，Replay 恢复的 Define replacement 仍能独立展开并处理后续边界；
- Replay 命中不生成子树 Declaration、Directive 或 Enter/Return `Whitespace` 边界 Token；
- 文件失效后 Statement 和作用域树恢复；
- 取消、关闭和退出不遗留悬空 spelling view、Token 或 SourceManager 指针。

### 8.5 生产实现前的完成标准

只有以下项目全部完成，测试先行阶段才算结束：

1. 旧用例、数据分支、golden 和性能语义计数都有明确的新断言映射，没有无解释减少；
2. 所有旧实现可执行的迁移测试和新增生产行为测试通过；
3. 只能由新内部结构执行的测试已经固定输入、输出、位置、生命周期和错误恢复预期，并建立对应清单；
4. 测试辅助器自身测试通过，TokenSnapshot 与 LayoutSnapshot 不依赖同一生产私有实现互为预期；
5. Release、Debug 全量 CTest 通过；
6. 此阶段只修改测试、测试资源和设计文档，尚未开始生产实现。

### 8.6 语义对照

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
- 不引入全量源文件 QChar arena，不为合成文本优化预先增加自定义分配器；
- 不做 Parser 与预处理并发构建、Parser 驱动生成或 StatementModel 事务回滚；
- 不重写独立 CppTokenizer 内部，不把 Evaluator 全面改写作为本次前提；
- 不为兼容保留 expanded QStringList 主路径；
- 不保留 PpTokenizer/PpExpander 双实现；
- 不在本次设计中引入持久 PCH、IdentifierPool/NameId 体系或跨进程缓存；Pool 的未来重评条件保留在 3.2。
