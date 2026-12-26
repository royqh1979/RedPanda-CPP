# 统一 Token 流测试迁移与消费者审计清单


> **步骤 4 完成状态（2026-12-25）与当前契约口径**：
> - 步骤 4 零旧槽位退役：`TestCppPreprocessor` 62、`TestCppPreprocessorInclude` 78、`TestPpTokenizer` 2、`TestPpExpander` 27 全部原样运行并通过。第 4–5 节的槽位映射矩阵继续作为步骤 5 清理依据。
> - 下文第 0–3 节早期记录中关于 `Whitespace` 边界 kind、`UnifiedFileBoundary`/`boundaryIndex` 侧表、`fileId`/`IdRegistry`、双位置、`logicalLine` 对外字段、`UnifiedDirective` payload、`LayoutSnapshot`、冻结 `UnifiedTokenBatch` 的设想**均未采用，已由当前实现取代**：边界统一为既有 `TokenKind::FileBoundary`（`text=" "`，`fileName` 目标文件，`pos.line` 目标行：Enter 0 / Return 父 include 行+1），`#define`/`#undef` 为 `kind == Preprocessor` 且 `text` 为指令文本的 Token；`UnifiedToken` 仅 8 字段（`kind/text/fileName/pos/matchIndex/leadingSpace/atBol/noExpand`）；`Session` 持有 `QVector<UnifiedToken> tokens`、字符串池 `tokenPool` 和只追加源行池 `fileContents`，无 `freeze`/`UnifiedTokenBuffer`/`UnifiedTokenBatch`。
> - 测试快照与比较实际落地为：`fromUnifiedBatch(const QVector<UnifiedToken>&)` 直接读取 `session.tokens`；`toContractView` 把两侧边界统一规范为 `FileBoundary`、`text=" "`，严格比较普通 Token 的 `kind`/`text`/`matchIndex` 以及边界 Token 的 `fileName`/`boundaryKind`/`boundaryTargetLine`（不比宏虚拟行列或虚拟空白布局），不存在 `LayoutSnapshot`。详细当前设计见 `unified-token-stream-design.md`。

状态：阶段 0、步骤 1/2 已完成；步骤 3 的可编码接口、**纯增量测试与后续退役批次**见 `unified-token-stream-step3-directive-macro-design.md`。本文件继续记录生产消费者审计、语义字段迁移矩阵、旧测试到新断言的逐用例映射和新组件固定测试编号。总体门禁见 `unified-token-stream-design.md` 第 7、8 节。

## 0. 阶段 0 边界与当前验证状态

- 未修改任何生产 `.cpp` 或生产 `.h`；未新增任何生产接口或 friend 声明。生产仓库改动仅限 `RedPandaIDE/CMakeLists.txt` 中 `test-cppparser` 测试目标的源文件/MOC 列表。
- 新增测试辅助层 `RedPandaIDE/test/preprocessor_snapshot.h/.cpp` 和自测 `test_preprocessor_snapshot.h/.cpp`（`TestPreprocessorSnapshot`，10 个测试槽位）。
- 已在旧实现上通过的套件（Qt 5.15.19 Debug 动态与 Qt 5.15.19 Release 静态均全量通过）：
  - `TestPreprocessorSnapshot`：10/10 槽位通过（含 init/cleanup 共 12 passed）；
  - `TestCppPreprocessor`：77 槽位全部通过（含 9 个新增契约槽位）；
  - `TestCppPreprocessorInclude`：78 槽位全部通过（含数据驱动 `direct`/`indirect` 分支和新增跨 Session Replay 槽位）；
  - `TestCppParser::test_macro_generated_declaration_location` 与 `test_macro_location_in_system_header_ancestor`（均新增/扩充）通过；
  - `test-cppparser` 整个 CTest 目标全量通过（未删减其它套件）。
- 阶段 0 完成时断言规模未减少：当时所有原测试槽位均在运行。步骤 2 已执行的私有词法槽位等价退役是历史事实，保持不变；**步骤 3 不删除或修改旧槽位/断言**，TestCppPreprocessor 62、Include 78、TestPpTokenizer 2、TestPpExpander 27 均继续运行。其余映射用于步骤 5 同生产旧代码清理时逐行勾销，不在实现后反推。

## 1. 生产消费者审计（代码核实）

> 阶段 0 提交后的接口补充（已并入两份设计文档）：
> 1. 统一主路径最终 TokenBuffer 不再产生 `#include ...` 文本 Token，文件边界改为新增的 `Whitespace` Token：Token 为空白分隔语义（spelling 为空白如 `" "`），`UnifiedToken.boundaryIndex` 指向 Buffer/Batch 侧表 `UnifiedFileBoundary{targetFileId,targetLine,kind,occurrence,boundaryAncestor}`；目标行 0-based，测试契约视图仍映射为 fileName/boundaryTargetLine。
> 2. 字面量保留原值：最终 TokenBuffer 中的 `StringLiteral`（含 raw string）和 `CharacterLiteral` 的 Token 文本保留完整原始字面量 spelling，`kind` 不变；生成期内部、Parser 常量求值、显示拼接和持久 TokenList 都使用同一原始字面量文本，不设额外的字面值属性字段。
>
> 对阶段 0 测试适配器的影响：步骤 3 实现新 Batch 适配器及自测，步骤 4 才统一切换旧公开管线 helper；当前旧实现断言不预先改期望：
> - `fromLegacyResult` 与 `referenceTokenize` 在阶段 0 继续表征旧实现的 `FileBoundary`（`#include ...` 文本）和字面量 Token；切换时通过统一的**契约比较视图**比较：旧 FileBoundary 与新侧 `UnifiedFileBoundary` 都映射为 Whitespace + fileName/boundaryTargetLine（Layout 的边界行不再比较 `#include` 文本，改比逻辑占位 + 边界属性序列）；字面量 Token 在两侧同为原始 spelling，直接比较精确 kind/text/位置/配对/空白，不做字面量文本替换。契约比较视图辅助函数在阶段 3 切换前先写单元测试。
> - 字符串化精确空白断言（`"a  b"`、含注释分隔空白）直接断言最终 Buffer Token 的精确字符串 spelling（并可同时断言 MacroEngine 生成期内部 Token），不退化为只检查 `kind` 或存在性。
> - 第 5 节中 P-BUF / P-MACRO 涉及 FileBoundary 与字符串 spelling 的条目以本条接口补充为准：`FileBoundary` 均读作 `Whitespace` 边界 Token（从 `UnifiedFileBoundary` 侧表读 targetFileId/targetLine，并映射到测试 fileName/boundaryTargetLine）；字符串/字符字面量在最终 Buffer 的 `text` 断言直接写完整原始 spelling。

测试侧 `TokenItem` 边界字段与契约比较视图的具体规则（已在阶段 0 落实 DTO 与旧侧映射）：
- `TokenItem.kind` 类型保持 `CppTokenizer::TokenKind`；实现步骤给该枚举末尾追加 `Whitespace` 后，新侧统一 Buffer 的边界 Token 直接对应 `kind == Whitespace`（不另造测试专用 kind 枚举）。结构化指令 Token 的 `kind` 为 `Preprocessor`，测试比较时按结构化指令 payload 断言或检查其行列/位置属性。
- `TokenItem` 新增 `BoundaryKind boundaryKind`（`None`/`Enter`/`Return`）和 `int boundaryTargetLine`（普通 Token 为 `-1`），已纳入 `operator==`、`compareTokenSnapshots` 及失败摘要。旧侧 `fromLegacyResult`/`referenceTokenize` 经 `fillLegacyBoundaryFields` 从 `#include <file>:N` 填充：`N == -1`（Enter）→ `boundaryKind = Enter`、`boundaryTargetLine = 0`；`N >= 0`（Return）→ `boundaryKind = Return`、`boundaryTargetLine = N + 1`；`TokenItem.line` 保持旧边界 Token 的扫描起点位置行（`CppTokenizer` 先把当前 `mCurrentPosition` 存给 Token，再执行 `readFileBoundary` 回跳，见 `cpptokenizer.cpp:176,250-260`；例如根边界 `N=-1` 而其 `line` 为 `0`），它不是编码值 `N`，也不与新侧 `UnifiedFileBoundary.targetLine` 同源，契约比较视图不直接比该字段，只比 `boundaryTargetLine`。`boundaryTargetLine` 与新侧 Return `targetLine`（逻辑指令起始物理行 + 1）定义一致。
- `fromUnifiedBatch(batch)`（步骤 3 实现，步骤 4 接入旧公开 helper）对 `kind == Whitespace` 的边界 Token：经 `token.boundaryIndex` 读取 `UnifiedFileBoundary`，填 `boundaryKind = boundary.kind`、`boundaryTargetLine = boundary.targetLine`、`fileName = sources.file(boundary.targetFileId).canonicalPath()`；occurrence 与 boundaryAncestor 也从同一侧表读取。`isCodeToken` 在步骤 1 即补充排除 `kind == Whitespace`。
- 契约比较视图（`toContractView`，步骤 3 实现并在切换断言前先写自测）的精确转换规则：旧快照的 `FileBoundary` 与新快照的 `Whitespace` 统一映射为 `kind = CppTokenizer::TokenKind::Whitespace`；边界 `text` 统一为 `" "`；边界的 `line` 位置字段在两侧统一由 `boundaryTargetLine` 替代（即比较 `fileName`、`boundaryKind`、`boundaryTargetLine`、`matchIndex`（映射后下标）与锚点性质，不比旧编码的 `N` 位置行）；普通 Token 的 `kind`/`text`（含字面量原始 spelling）/`fileName`/`line`/`ch`/`logicalLine`/`leadingWhitespace`/`atBol` 及映射后的 `matchIndex` 全部精确比较。`LayoutSnapshot` 边界行在契约比较视图中统一为固定空串 `""`：Legacy 每个 `#include <path>:N` 行由 toContractView 替换为空串，新 fromUnifiedBatch 的 Boundary 行直接产生空串；两侧 Enter/Return 顺序再与边界 Token 侧表逐项校验，不比较 `#include` 文本。

### 1.1 PpTokenizer / PpExpander

- 生产使用仅出现在 `RedPandaIDE/src/parser/cpppreprocessor.cpp` 和 `ppexpander.cpp` 自身；其它命中均在 `RedPandaIDE/test/`。
- 需要特别注意的静态接口：`PpExpander::supportsConditionBuiltin(CppCompilerType, const QString&)` 在 `cpppreprocessor.cpp:971,988` 用于 `__has_builtin` 判断（定义在 `ppexpander.cpp:549`）。新 `DirectiveEngine` / 条件求值必须迁移该内建支持表及 `defined`/`__has_include*`/`__has_builtin` 条件分支语义，不能随类删除丢失。
- `PpExpander` 的条件模式额外承担 alternative tokens（iso646 关键字）转换（`ppexpander.cpp:211-216`）。新条件求值接口按相同集合处理，已在 `TestCppPreprocessor::test_and_or_keywords` 及 `test_macro_engine_condition_contract` 覆盖。
- 结论：PpTokenizer/PpExpander 可在第 5 步按设计删除，前提是第 4 节 E、F 组中映射到 P-SC / P-MACRO / P-COND 的槽位已全部落地并通过，生产消费复核重新执行。

### 1.2 CppPreprocessor 静态文本函数与 Session.result

- `combineLinesEndingWithBackslash` 与 `replaceCommentsBySpaceChar` 仅由 `cpppreprocessor.cpp:1313-1314`（文件读入缓冲时）及测试调用，无外部生产消费者。旧实现行拼接在文件缓冲层一次性完成（`:1414-1430`），块注释在行首产生一个 `' '`、跳过 `/*...*/` 内部字符（`:1519-1532`），不额外保留注释内字符位置。
- `session.result` 的实际内容（核实 `cpppreprocessor.cpp:859,875,943,1322-1328,1377-1379,1624-1632`）：
  - 根文件进入 `#include <root>:-1`；嵌套进入 `#include <child>:-1` 覆盖预处理器行占位或 append；返回 `#include <parent>:<parentIncludeLineIndex>`。
  - `#define <tokens>`（含硬 define 以外源码 define）、`#undef <name>`；其它指令与 `#if`/`#endif` 不产生指令行，只占位 `""`；非活动分支行是 `""`；多行宏调用吞掉的后续行补 `""` 对齐。
  - CppTokenizer 将 `#include ` 开头的预处理行识别为 `FileBoundary`，其余 `#` 行为 `Preprocessor`（`cpptokenizer.cpp:182-186`）；FileBoundary Token 自身的 `fileName` 是**边界目标文件**（`:258-261`），边界解析出的行号写入位置后由紧随的换行使首代码行落在目标文件 `line = -1 + 1 = 0`（`:550-561`）。

### 1.3 CppParser 及下游对 Tokenizer/文本的依赖

- `CppParser`：`cppparser.cpp:115` `preprocess(session, ...)`，`:120-122` 对 `session.result` 再 `tokenize`，消费 `previousFileInfos`（`:128`）与 `boundaryAncestors`（`:137`），按 `FileBoundary`/`Preprocessor` 分支创建边界和宏 Statement。这些改由冻结 TokenBatch、结构化指令 Token（`kind == Preprocessor` + Directive payload）、`Whitespace` 边界 Token 和 Replay 元数据替代。
- **直接判断 `FileBoundary` 的全部下游消费者（生产代码共 4 个文件 15 处，已全仓 Grep 核实 `libs/` 与其它 `src/parser` 文件无遗漏；`cpptokenizer.*` 自身属于保留的独立词法器不在切换列表）**：
  1. `cppparser.cpp`（2 处）：`:152` 主 `parse` 循环更新 `currentFile`/occurrence/`currentAncestor`；`:215` `collectPreprocessorStatements` 循环更新 `currentFile`/occurrence/`currentAncestor`。
  2. `cppsyntaxparser.cpp`（5 处，均通过 `CppTokenCursor&` 访问）：`:35` `readBalanced` 尾部非边界才消费字符；`:229`、`:329`、`:515`、`:549` 各语法/表达式扫描循环遇边界停止条件。
  3. `cppdeclarationparser.cpp`（6 处）：`:547`、`:1336` 循环遇边界或 `;` 停止；`:1402`、`:1415` 循环非边界继续条件；`:1443` `skipBalancedToken()` 在 `skipToMatch()` 后仅当 `current()` 非边界才 `advance()`（若漏迁移，会多前进一步跨过边界让外层 Parser 丢失边界）；`:1614` 遇边界分支处理。
  4. `cpptokencursor.cpp`（2 处，`CppTokenCursor` 成员）：`:108` `matchStatus()` 将 `matchIndex` 指向边界 Token 的情况判为 `MatchStatus::FileEnd`；`:137` `advanceToFileEnd()` 从当前位置向后找下一个边界下标（CrossFile `skipToMatch` 的落点，若漏迁移会直接走到 EOF）。
  - **统一迁移方式**：上述裸 `kind == FileBoundary` 判断统一收敛为游标边界谓词 `isFileBoundaryToken()`（Legacy `CppTokenCursor` 判 `FileBoundary`，统一游标判 `Whitespace`；`CppSyntaxParser`/`CppDeclarationParser` 当前持有 `CppTokenCursor&`（`cppsyntaxparser.h:51`、`cppdeclarationparser.h:100`），接入统一游标时随游标抽象/模板实例化调用同一谓词接口，不另造分散的 `kind` 特判）。`FileEnd`/`CrossFile`/`SameFile` 的 `matchStatus()` 判定规则在谓词替换后保持原语义。
  - **对应测试要求（P-BUF-06 与 `TestCppParser` 集成用例共同覆盖）**：
    - 游标级断言（直接对游标位置与状态断言，不只测 `matchStatus()`）：构造跨文件未配对 `{` 与文件末尾关闭括号，验证 `skipToMatch()` 后 `skipBalancedToken()` 等价路径的游标 `index()` **停在边界 Token 下标**（不多前进 1），且随后外层读取的第一个代码 Token 属于返回后的文件/正确边界归属；
    - 构造 `matchIndex` 指向边界 Token 的未配对打开符，`matchStatus() == FileEnd` 且 `skipToMatch()` 停在边界下标；构造 `CrossFile` 配对，`skipToMatch()` 内部 `advanceToFileEnd()` 落点精确为**下一个边界 Token 的下标**而非 `tokens.size()`；
    - 统一路径的语法/声明停止点集成断言（在步骤 3–4 于 `TestCppParser` 新增或迁移到统一游标的槽位上运行，**不拿 `TestCppTokenizer` 槽位充当覆盖**）：用源码构造跨头文件未闭合语句/圆括号（触发 `cppsyntaxparser.cpp` 与 `cppdeclarationparser.cpp` 停止条件）和跨头文件未闭合 `{`，断言边界之后主文件声明的 `definition.fileName`、`range.start` 和语句归属与旧实现一致（不被吞并、不重复、不跨文件粘连）。注：`test_include_end_match_skip`/`test_cross_file_match_skip` 位于 `TestCppTokenizer`（`test_cpptokenizer.cpp:319,330`），继续保留用于守护独立 `CppTokenizer`/`CppTokenCursor` 的 Legacy 行为，只作场景模板，不作为 Unified 路径已运行覆盖。
- `CppTokenizer` 独立用途（完整保留）：
  - `editor.cpp:1175-1200`：手工构造 `CppTokenizer::Token` 与 `numberTokenKind`；`editor.cpp:2872-2875`：声明文本分词建立 Cursor。
  - `cpprefactor.cpp:76-80`：分词遍历 `tokens()`。
  - `cppparser.cpp:636-657,823-871,1588` 与 `cpptyperesolver.cpp:173-1352` 多处：对代码片段或待求值字符串调用 `tokenize`，或对表达式 TokenList 调用 `setTokens`（如 `cppparser.cpp:834`、`cppstatementbuilder.cpp:1403`）。
  - `CppExpressionEvaluator` 公开入口接收 `const CppTokenizer&` 与 `TokenRange`（`cppexpressionevaluator.h:30-37`）；内部也有从字符串重新分词的路径（如 `cppexpressionevaluator.cpp:732`）。
- `readSourceText` / `readConsumedText`：`cppdeclarationparser.cpp:1281-1304` 用 `mCursor.sourceLines()` 按起止 Token 的 line/ch 截取原文；`:1255-1260` 处理 `greaterConsumed` 下结束 Token 截取。新主路径按 2.3 分类改为 TokenRange / 物化 TokenList，只有显示路径调用 `spellTokensForDisplay`，不再访问 `sourceLines()`。
- `CppStatementBuilder` 与 `CppExpressionEvaluator` 访问 Token 的 `kind`/`text`/`matchIndex` 和 Cursor 的 `>>` 拆分、`checkpoint`/`restore`/`skipToMatch`。因此 TokenSequence 适配必须提供：TokenKind（或映射到现有 TokenKind 枚举）、精确 spelling 视图、位置、`matchIndex`、有效 fileName 以及 `greaterConsumed` 状态视图。

## 2. 语义字段迁移矩阵（对照实际结构体字段）

| 字段（位置） | 当前类型/形式 | 目标分类（设计 2.3） | 消费点与迁移方式 |
| --- | --- | --- | --- |
| `DeclaratorInfo::name`、`qualifier` | `QString` | 1 规范 QString | 从 Token spelling 自持 `QString`；StatementMap 键不变 |
| `Statement` 的 `fullName` / `normalizedArgs`、`qualifiedNameText` | `QString` | 1 规范 QString | `normalizedArgs` 仍由结构化参数生成（`cppstatementbuilder.cpp:113` 等），用于声明合并/重载；普通显示空白不作为语义键 |
| `FunctionInfo::parameters[].defaultArgumentText`（`ParameterInfo`，`cpptypes.h:152`） | 文本，消费时重新 Tokenize | 3 持久待求值 TokenList | Resolver 使用点 `cpptyperesolver.cpp:1540,1697,3463` 改为直接消费 TokenList/TokenSequence，不再把 QString 重新分词；默认实参继承与替换直接处理 TokenList；`normalizedArgs` 等显示处改用 `spellTokensForDisplay` |
| `TemplateParameterInfo::defaultArgumentText`（`cpptypes.h:304`） | 文本 | 3 持久待求值 TokenList | 模板实参默认推导（`cpptyperesolver.cpp:3404`）与参数替换（`:4830`）改消费 TokenList；模板参数默认值继承合并（`cppstatementbuilder.cpp:543-551`）直接处理 TokenList |
| `FunctionInfo::requiresClause`、`DeclarationInfo::templateRequiresClause`（`parserutils.h:238` 等） | 文本 | 3 持久待求值 TokenList | 合并判等 `sameRequiresClause`（`cppstatementbuilder.cpp:474`）比较规范化 Token 序列/规范键；`evaluateConstraint`（`cpptyperesolver.cpp:4145`）增加/改用 TokenSequence 入口，不再内部重新 Tokenize |
| `FunctionInfo::noexceptExpression`（`parserutils.h:240`） | 文本 | 3 持久待求值 TokenList | `evaluateConstantValue`（`cpptyperesolver.cpp:1374`）改消费 TokenSequence；声明合并复制 `noexceptExpression`（`cppstatementbuilder.cpp:509,944`）改为复制持久 TokenList；显示用 `spellTokensForDisplay` |
| 未求值 constexpr 初始化器、非类型模板实参、参与推导的数组边界 | 表达式文本/TokenList | 3 持久待求值 TokenList | 选择性 `materializeTokenList(range)`；Session 结束后仍可独立求值（对应 `defaultArgumentText`/`initializerText` 被延后求值的路径） |
| `DeclaratorInfo::initializerText` / `initializerTokens`（`cpptypes.h:258-259`） | 文本 + TokenRange | 4 Session TokenRange | 在 StatementBuilder 构建期求值；enum 常量值结果写入 `EnumeratorInfo::value`（规范 QString），不持久保存 Range |
| `DeclarationInfo::rangeExpression` / `rangeExpressionTokens`（`cpptypes.h:377-378`） | 文本 + TokenRange | 4 Session TokenRange | range-for 类型推导完成后丢弃；不重新从文本分词 |
| `LambdaInfo::returnExpression`（`cppdeclarationparser.h:36`） | `TokenList` | 4 Session TokenRange | 构建期 lambda return 推导（`cppstatementbuilder.cpp:1402-1403` 当前 `setTokens`）改为直接读取 Session Range，推导后不持久保存 |
| `EnumeratorInfo::value`（`cpptypes.h:357`） | 已求值结果文本 | 1 规范 QString | 保持规范求值结果字符串 |
| `TypeInfo`、`DeclaratorInfo::templatePattern`、`DeclSpecifierInfo::type` | `TypeInfo` 结构 | 2 直接结构化 | 解析时直接形成结构；`TypeInfo::toString()` 仅用于显示/规范诊断，不作为重新解析输入 |
| `DeclarationInfo::baseClasses` | `QStringList` | 2/1 结构化类型与规范名 | 基类在解析期形成类型结构；类名列表仅作规范名字 |
| `Define` replacement / Preprocessor Statement 的 `value`、`args` | `QString` | Define 自持 replacement Token + 规范文本 | 持久 Define 自持 replacement Token 文本（不引用 SourceFile/Session）；Preprocessor Statement 的 `value`/`args` 显示文本由规范化 Token 拼接产生 |

`TokenRange`（`cpptypes.h:243-248` 当前只有 `start/end`）保持 Legacy 结构不变；统一路径新增 `UnifiedTokenRange`，其 `start/end` 均为 `UnifiedTokenCheckpoint{index,greaterConsumed}`，与算法设计 3.5、14.2 一致。步骤 1–2 的具体声明见 `unified-token-stream-step1-2-interfaces.md`。

## 3. 快照辅助层契约与新实现接入点

### 3.1 TokenSnapshot 与 LayoutSnapshot 定义

`TokenItem`（`preprocessor_snapshot.h`）字段：

- `kind`：沿用稳定的 `CppTokenizer::TokenKind`（`Identifier`、`IntegerLiteral`、`FloatingLiteral`、`StringLiteral`、`CharacterLiteral`、`Operator`、`Preprocessor`、`FileBoundary`、`FileEnd`，步骤 1 末尾追加 `Whitespace`）；新 Token 的标点映射为 `Operator`，宏生成的 Directive 映射为 `Preprocessor`。
- `text`：精确 Token spelling（字符串化结果、raw string 整体文本均逐字符比较）。
- `fileName`：当前文件上下文；FileBoundary Token 为其边界目标文件。
- `line` / `ch`：文件内物理（或 effective）0-based 位置，UTF-16 code unit 列。
- `logicalLine`：在逻辑输出行序列中的 0-based 行索引。
- `matchIndex`：在 `TokenSnapshot` 中的配对下标；无配对 `-1`；未配对且连到 EOF 时等于 `size()`；未配对跨文件时指向其后第一个 FileBoundary 下标。
- `atBol` / `leadingWhitespace`：当前逻辑行内该 Token 前是否只有空白，以及紧邻其前的精确空白文本（空格/Tab 原样保留）。

`LayoutSnapshot` 为精确逻辑行文本列表（保留空行与行尾空白；路径归一化由测试显式完成，如 `<DIR>`/`<PATH>` 替换）。普通代码 Token 间有意义的空白由 `leadingWhitespace` 与 `LayoutSnapshot.lines` 双重检查。

### 3.2 两套独立生成路径与防互证措施

- `fromLegacyResult(resultLines)`：使用 `CppTokenizer` 扫描生成 Token，用独立的行偏移几何公式计算 `logicalLine`/`atBol`/`leadingWhitespace`（不依赖 `readFileBoundary` 后的位置回跳），空白与空行不试图从 Token 恢复，而由原始行文本给出。
- `referenceTokenize(resultLines)`：测试辅助层内独立实现的最小参考词法器（不调用 `CppTokenizer` 扫描），独立计算 Token、位置、前导空白与括号配对栈，并独立执行 attribute/`__extension__` 过滤规则。
- `expectPreprocessLines(actualLines, expectedLines)` 同时比较 `LayoutSnapshot.lines == expectedLines` 与 `TokenSnapshot == referenceTokenize(expectedLines)`；失败信息给出首个不同 Token 的全部字段。手写期望自测（10 槽位）固定了辅助层本身的位置、边界（含 `boundaryKind`/`boundaryTargetLine`）、配对、raw string、attribute 跳过、整行精确计数（含跨行/跨边界/跨指令不匹配负例）以及比较器故障注入检出能力（`test_compare_detects_mutations` 对 text/kind/fileName/line/ch/logicalLine/atBol/leadingWhitespace/matchIndex/boundaryKind/boundaryTargetLine 各字段变异及 Token 增删均要求报错且含首个不同下标）。
- 新实现接入方式：步骤 3 实现 `fromUnifiedBatch(batch)` 与 `toContractView()` 并先做自测，但旧公开管线 helper 仍走 Legacy；步骤 4 才统一切换 `TestCppPreprocessor::runMacroPipeline/preprocessContent` 和 `TestCppPreprocessorInclude::expectLines/countTokens` 的取数来源，测试期望不改动。步骤 4 切换完成后 `fromLegacyResult` 退役，`referenceTokenize` 继续作为独立预期来源。

## 4. 旧测试到新断言的映射

### 4.1 `TestCppPreprocessor`（原 68 槽位 + 新增 9 槽位 = 77）

> 步骤 2 更新：新组件测试 `TestUnifiedTokenModel`、`TestUnifiedSourceCursor` 已落地通过，下列映射中的 15 个旧静态辅助槽位（`combineLinesEndingWithBackslash`/`replaceCommentsBySpaceChar` 等私有词法表征）已按详细接口文档 §8.2 等价退役；当前 `TestCppPreprocessor` 为 **62 槽位**（永久公开管线契约与宏场景全部保留）。各表保留原映射记录备查。

**A 组：已直接切换到 `expectResultSnapshot`（同时断言精确行布局与完整 TokenSnapshot）的原槽位（19 个）**

`test_macro_replace_1`、`test_macro_replace_6`、`test_macro_replace_7`、`test_macro_replace_8`（仍过滤 `#include` 边界行后与各自 `*-result.cpp` golden 比较）、`test_backslash_in_directive_name`、`test_backslash_in_string`、`test_backslash_result_line_alignment`（另保留行数断言）、`test_raw_string_pipeline_canary`、`test_raw_string_macro_not_expanded`、`test_nested_branches`（另保留 `isLineVisible` 断言）、`test_define_in_false_branch`、`test_multiline_macro_call_in_true_branch`、`test_multiline_macro_call_in_false_branch`、`test_unbalanced_directives`、`test_elifdef_elifndef_supported`、`test_elifdef_elifndef_unsupported`、`test_elifdef_cpp23_detection`、`test_undef_local`、`test_leading_space_directive`、`test_unicode_and_dollar_macros` 中的管线部分，以及 `test_conditional1_resource`（`cpp23`/`legacy` 两个 golden 文件均同时做行布局和 TokenSnapshot 比较）。

**B 组：永久保留的公开契约槽位（13 个）**

`test_replace_macros_in_constant_expression_1`、`test_evaluate_constant_expression_1`、`test_evaluate_constant_expression_2`、`test_compare_cpp_version`、`test_cpp_version_value`、`test_c_version_value`、`test_parsing_options`、`test_macro_not_expanded_in_string`（仅含三个 expandMacros 断言，见 C 组映射）、`test_if_undefined_identifier`、`test_and_or_keywords`、`test_char_constant_in_if`、`test_elif_chain`（`getDefine` 检查）以及 `test_elifdef_cpp23_detection` 中的 `evaluateIf` 断言。`evaluateIf`、`addHardDefineByLine`、`parsingOptions` 均为 `CppPreprocessor` 公开接口，完整保留。

**C 组：暂保留旧静态/私有辅助接口断言，但已具备等价的新契约断言的槽位（映射在旧实现已全部通过）**

下表右侧的新契约槽位已在旧实现运行通过。步骤 2 已执行的静态辅助退役记录不变；**步骤 3 对本表所有现存槽位零改动**，旧 expandMacros 包装及其 20 个专属表征槽位统一在步骤 5 与旧文本生产路径清理同批处理：

| 左侧保留中的旧接口断言槽位 | 已运行的稳定契约等价覆盖（右侧） | 新组件专属补充（第 5 节编号） |
| --- | --- | --- |
| `test_combine_lines_ending_with_backslash`（资源 `preprocessor-backslashes-1`） | `test_token_line_splicing`（尾空格拼接、多行拼接） | P-SC-01（含原资源中的拼接字符串与 `PUTS` 场景 token/layout 预期） |
| `test_replace_comments_with_space_char`（资源 `preprocessor-comments-1`） | `test_token_comment_markers_in_literals`、`test_macro_engine_contract_basics` | P-SC-02（指令行 replacement 为 `{1,+}`；跨行块注释后的 `2`/`4` 是普通代码，另覆盖 `0xE`/`+foo` 分隔） |
| `test_combine_backslash_trailing_space`、`test_combine_backslash_multiple` | `test_token_line_splicing`（通过完整管线断言精确行布局） | 已覆盖，步骤 2 随静态断言一起退役 |
| `test_combine_backslash_last_line` | —（纯行拼接末行边界） | P-SC-03 |
| `test_combine_backslash_in_block_comment` | `test_token_line_splicing` + `test_token_comment_markers_in_literals` | P-SC-04（跨反斜杠换行块注释后 BOL 与空行对齐） |
| `test_comment_markers_inside_string`、`test_escaped_quote_in_string`、`test_char_literals`、`test_quote_inside_comment` | `test_token_comment_markers_in_literals`（精确字面量 token spelling 断言） | 已覆盖，步骤 2 退役静态断言 |
| `test_raw_string_basic`、`test_raw_string_delimiter`、`test_raw_string_with_comment_markers`、`test_raw_string_multiline`、`test_raw_string_after_identifier` | `test_token_raw_strings_single_token`（单 Token 精确 spelling，含多行 raw string） | P-SC-05（`COLORR"(y)"` 标识符后 raw 起始规则） |
| `test_macro_not_expanded_in_string` | `test_macro_engine_contract_basics` 中的 `macroInString` 断言 | 步骤 3 原样保留三个旧断言；该槽位无独立管线断言，步骤 5 按映射等价迁移或与其余旧包装槽位同批处理 |
| `test_macro_replace_2`–`5` | `test_macro_engine_contract_rescan_and_recursion`（EXAMPLE 重扫链、F/G 互递归、N/TEST 环、NNN→123 链） | 已覆盖，步骤 5 退役 |
| `test_stringize_with_spaces`、`test_stringize_escaping` | `test_macro_engine_contract_stringize_paste`（双空格、`\b` 转义、引号转义、`S(a"b)` 不展开） | 已覆盖，步骤 5 退役 |
| `test_token_paste_edges`、`test_token_paste_chain` | `test_macro_engine_contract_stringize_paste`（`P`/`Q` 首尾 `##` 退化、`C(x,y,z)` 粘贴链） | 已覆盖，步骤 5 退役 |
| `test_named_args_with_varargs`、`test_args_comma_in_parens`、`test_args_comma_in_braces_and_brackets`、`test_args_comma_in_template_angle`、`test_zero_param_macro`、`test_empty_args`、`test_empty_varargs` | `test_macro_engine_contract_varargs_and_args`（同名输入逐一对应，包括 `SECOND({1,2})`→`2}` 与 `SECOND([1,2])`→`2]` 的既有分参行为） | 已覆盖，步骤 5 退役 |
| `test_chain_rescan_object_to_function`、`test_mutual_recursion_function_macros`、`test_redefine_overwrites`、`test_empty_body_macro`、`test_macro_word_boundaries` | `test_macro_engine_contract_basics` / `test_macro_engine_contract_rescan_and_recursion` | 已覆盖，步骤 5 退役 |

### 4.2 `TestCppPreprocessorInclude`（原 77 槽位 + 新增 1 槽位 = 78）

全部原槽位保留并通过：

- `runScenario`/`normalizedResult` 的 32 处 `expectLines` 调用点（其中 `readGolden` golden 文件调用 1 处，见 `test_cpppreprocessor_include.cpp:92`）改为经 `expectLines` → `expectPreprocessLines`，同时比较精确 `<DIR>` 归一化行布局和完整 TokenSnapshot（含 FileBoundary 进出顺序、`fileName`、边界行号、括号配对 `matchIndex`）。
- `pSession.result.count("...")` / `.contains("...")` 改为经 `countTokens`/`hasTokens` 调用 `countWholeLineTokens`/`hasWholeLineTokens`：按 `logicalLine` 分组，要求该组全部是代码 Token 且完整 Token 文本序列与目标序列（如 `{int, name, ;}`）逐项相等才计 1 次。这与旧 `QStringList::count/contains` 的“整行精确相等”语义一一对应，**不跨行、不跨边界、不允许行长于期望序列的子串匹配**（`test_sequence_queries` 已用负例固定）；通用跨 Token 序列检索与整行断言明确分离（`codeTokenTexts` 扁平拼接视图只用于宏内容检查，不再用于递归 include 等整行计数）。
- 4 处手工遍历结果行的整行计数循环（`recursive_include` 上限、无保护重复包含计数、`iter_cycle` 标记计数、`cycle_depth_cap`）改为 `countTokens`/`hasTokens` 整行精确断言，期望数值不变，计数严格度不低于原整行相等。
- `QVERIFY(!pSession.result.isEmpty())` 改为 `hasCodeTokens`（有效代码 Token 非空）；FileBoundary/Directive 允许存在。
- `test_repeated_unprotected_boundary_replay(direct)/(indirect)` 数据分支、`eventCounts` scan/replay/skip 次数断言、`FileInfo`/include 闭包/ReplayRecord 断言全部原样保留。
- 新增 `test_replay_into_fresh_session`（资源 `internal_b.cpp` 为 `#include "internal_define.h"` + `int replayed = INTERNAL_OUT;`）：第一 Session 析构后，同一 `CppPreprocessor` 对第二 root 触发 Replay，断言 `header` 的 `scan == 1, replay == 1`、恢复的 `INTERNAL_OUT` Define 存在且 `value == "1"`，并断言第二 Session 输出中整行 Token 序列 `{int, replayed, =, 1, ;}` 恰好出现 1 次（证明跨 Session 恢复后的宏替换文本在旧 Session 销毁后仍有效且被实际展开，而非只检查恒非空布局）。该用例在旧实现已通过；在新架构下切换为直接断言统一 Token 输出。

注意（设计 0.2）：Replay、失效与 Statement 清理验证仍必须与 Parser 主路径切换同一验收单元。`TestCppParserInvalidation`（31 槽位，含 init/cleanup 为 33 passed）和本套件的 Replay 断言在第 4 步统一切换时整体运行。

### 4.3 `TestPpTokenizer`（27 槽位）逐槽位映射

`test_pptoken.cpp` 在阶段 0 保留并全部通过；右侧映射断言已存在或在第 5 节固定。删除 PpTokenizer 前必须逐行勾销并运行右侧测试：

> 步骤 2 更新：下表中 25 个纯词法槽位已由 `TestUnifiedSourceCursor`（P-SC）等价替代并退役；`TestPpTokenizer` 当前保留 `test_split_macro_params`、`test_compile_replacement_list` **2 槽位**。步骤 3 仍原样运行，步骤 5 删除生产 pptoken 时再同批退役。

| PpTokenizer 槽位 | 映射到稳定契约（已运行或第 5 节固定） |
| --- | --- |
| `test_words_and_punct` | 已运行：`expectResultSnapshot` 各用例（`kind`/`text`/`leadingWhitespace`） |
| `test_unicode_and_dollar_identifiers` | 已运行：`test_unicode_and_dollar_macros`（含 `$`、中文、Deseret）+ `TestPreprocessorSnapshot` 标识符用例；SourceCursor 的 U+2118/U+0301/U+00B7/非法起点/非 BMP 后缀等边界由扩充后的 P-SC-06 固定（独立 `TestCppTokenizer` 套件继续保留运行以守护独立 `CppTokenizer`，不作为 Unified SourceCursor 覆盖计数） |
| `test_space_before_flags` | 已运行：`TokenItem::leadingWhitespace`/`atBol`（`TestPreprocessorSnapshot::test_whitespace_and_bol`）+ P-SC-10 原样断言 `a  b\tc` 的 ch=0/3/5 与 Tab leadingWhitespace |
| `test_numbers` | 已运行：`expectPreprocessLines` 数值 token 分类 + P-SC-06 覆盖数字与标识符相邻 + P-SC-11 原样断言 `0x10UL 3.14e-10 1.5f 010` 的 kind/ch |
| `test_strings`、`test_char_literals` | 已运行：`test_token_comment_markers_in_literals`、`test_token_raw_strings_single_token` + P-SC-07 原样断言 `'\'' 'ab' '\n'` 三个 CharacterLiteral 的 spelling/ch |
| `test_unterminated_string` | P-SC-07（`"abc` 行内未闭合 StringLiteral spelling 为 `"\"abc"`，下一行 `int` 正常起始） |
| `test_sharp_tokens` | 已运行：宏字符串化/粘贴用例；非指令语境 `#`/`##` Punct 见 P-SC-08 |
| `test_raw_string_single_line`、`test_raw_string_delimiter`、`test_raw_string_multiline` | 已运行：`test_token_raw_strings_single_token`（新契约是**单个** StringLiteral Token 而非 PpTokenizer 的逐行 fragment；多行 spelling 用 `\n` 连接已断言） |
| `test_raw_string_ill_formed`、`test_raw_string_prefixes_and_delimiter_validation` | P-SC-09（16 字符 delimiter 合法、17 字符与含空格 delimiter 回退为 `R` + 普通字符串；各前缀拼写） |
| `test_end_of_line_markers`、`test_empty_and_whitespace_only_lines` | 新模型不发出 EOL Token：由 `logicalLine` 递增、`atBol` 与空行 `LayoutSnapshot` 表达；空白行 `" \t "` 的精确空白见 `LayoutSnapshot`（已运行）+ P-SC-10（EOF 无多余 Token） |
| `test_exact_whitespace` | 已运行：`TestPreprocessorSnapshot::test_whitespace_and_bol`（`" \t "`、`"  "` 精确 `leadingWhitespace`）+ P-SC-10（行尾空白归属 Layout 侧表） |
| `test_number_exponents_and_separators` | 已运行：`TestPreprocessorSnapshot::test_literals_and_operators`（`1e+2`、`0x1p-2`、`42_km`）+ P-SC-11（`1+2` 不被数字吞并） |
| `test_identifiers_and_punctuation`、`test_multi_character_operators` | 已运行：`TestPreprocessorSnapshot` 标点/运算符用例；SourceCursor 的多字符运算符与切分优先级由扩充后的 P-SC-12 固定（独立 `TestCppTokenizer` 套件继续保留运行，但不充当 SourceCursor 覆盖） |
| `test_unterminated_escape` | P-SC-13（`"abc\` 与 `'x\` 分别以**单物理行 EOF** 输入保留原场景；另用 `{"\"abc\\x","'x\\y"}` 验证非拼接转义后不跨行） |
| `test_raw_string_empty_and_unterminated` | P-SC-14（`R"()"` 单 Token、跨空行 raw string 单 Token、EOF 未闭合 raw string spelling） |
| `test_start_position_and_line_text` | P-SC-15（从第 2 行开始扫描时 `line/ch` 物理坐标和 `atBol`；替代 `lineText` 对私有缓冲的访问） |
| `test_prefix_before` | 已运行：`TokenItem::leadingWhitespace`（`TestPreprocessorSnapshot`）+ 前置 Token 序列由 TokenSnapshot 前缀给出 |
| `test_location_materialization` | P-SC-16（非 BMP Deseret 列按 UTF-16 code unit 计数、raw string 与字面量 suffix 的整体 spelling 一致性） |
| `test_end_of_input_is_stable_and_predicates` | 新 Buffer 的 `atEnd()`/末尾只读性由 P-BUF-01 覆盖；词法 `isCppIdStartChar`/`isCppIdPartChar` 接口由 P-SC-06/P-SC-16 统一覆盖（该旧私有槽位已在步骤 2 退役） |
| `test_split_macro_params` | 已运行：参数列表宏展开行为（`F( a , b )`、`...`、`fmt, ...` 等在 `test_macro_engine_*`）；纯切分边界（空列表、`,` 双空参、`void(*b)(int)` 不拆逗号）固定在 P-MACRO-01 的 define 编译器参数列表契约 |
| `test_compile_replacement_list` | 已运行：由对应宏展开结果断言逐项覆盖（见下），替代对私有 `ReplToken` 数组的直接比较 |

`test_compile_replacement_list` 子项到已运行宏展开断言的对应：

- `x+1` → `test_macro_engine_contract_basics` 的 `F(x) x+1`；
- `a ## b`、`a##b ## c` → `test_macro_engine_contract_stringize_paste` 的 `P`/`C`；
- `int fun_##name() { return a; }` → 同名展开断言（断言 `fun_abcd` 单标识符）；
- `#x`、`WORD #__VA_ARGS__` → `S` 字符串化用例与 `OUTER`（断言 `WORD` 与字符串字面量两个 Token）；
- `100% done` → `MOD(7,3)` 保留 `%` 运算符（P-SC 数值后 `%` 边界已覆盖）；
- 11 个参数 `p10` → `M11` 选第 11 参数展开为 `ten`；
- 前导 `##a` → `P(a) ##a` 退化断言；
- `__VA_OPT__(, )`、嵌套 `__VA_OPT__(call(a, b))` → `test_macro_engine_contract_varargs_and_args` 的 `M` 与 `V`。

### 4.4 `TestPpExpander`（27 槽位）逐槽位映射

`test_ppexpander.cpp` 在阶段 0 保留并全部通过；**步骤 3 的 27 槽位仍全部原样运行**，下表映射只用于确认新覆盖完整，步骤 5 删除生产 ppexpander 时才同批移除旧槽位：

| PpExpander 槽位 | 已运行的等价契约槽位（在 `TestCppPreprocessor` 内通过公开管线断言） | 补充固定预期 |
| --- | --- | --- |
| `test_object_macro`（含 tab 与精确空格布局、`R"(N)"` 内不展开） | `test_macro_engine_contract_basics`（精确布局行 `"  int\t x  =  12 + 1;  "`）；`R"(N)"` 内 `N` 不展开已含于 `macroInString` 同类断言，另在 P-MACRO-02 固定 | — |
| `test_empty_body_macro`、`test_function_macro`、`test_chain_rescan`、`test_mutual_recursion`、`test_object_cycle` | `test_macro_engine_contract_basics` / `test_macro_engine_contract_rescan_and_recursion` | — |
| `test_multiline_invocation` | `test_macro_engine_contract_basics`（精确行布局 `int a = 2+1;`, `""`, `int b;` 断言消费 2 行） | — |
| `test_stringize`、`test_stringize_escaping`、`test_paste`、`test_paste_does_not_preexpand_arguments`、`test_paste_chain` | `test_macro_engine_contract_stringize_paste` / `test_macro_engine_contract_rescan_and_recursion` | — |
| `test_varargs`、`test_gnu_comma_paste_idiom`、`test_va_opt`、`test_count_mismatch`、`test_zero_param_macro`、`test_unterminated_invocation`、`test_not_invoked`、`test_arg_pre_expansion`、`test_word_boundaries`、`test_empty_args` | `test_macro_engine_contract_varargs_and_args` / `rescan_and_recursion` | — |
| `test_argument_preexpansion_reuse`、`test_argument_preexpansion_raw_modes` | 输出 Token 序列部分已分别在上述槽位断言（`2*2+2*2`、`E()→+`、`M(G(1),2)`、`S(G(2))`、`P(A,y)`、`CAT(A,y)`） | 旧预展开计数断言在步骤 3 继续运行；新计数器与数值固定于 P-MACRO-03，步骤 5 同 PpExpander 移除旧断言 |
| `test_condition_mode`、`test_condition_macro_rescan` | `test_macro_engine_condition_contract`（`evaluateIf` 布尔结果）+ `test_macro_engine_contract_rescan_and_recursion` 的 `EXAMPLE` 重扫 Token 序列 | 条件模式展开后的**整数运算 Token 流**精确预期固定于 P-COND-01..03 |
| `test_lazy_token_materialization` | 无宏行与含宏行输出 Token 语义已覆盖；`lookups.count("N") == 1` 的查宏次数语义保留 | 新查宏/物化计数器预期固定于 P-MACRO-04 |

### 4.5 `TestCppParser` 新增位置断言（本轮审核补强）

- `test_macro_generated_declaration_location` 已补变量 `range.end`（`{2,18}`、`{3,15}`）与 `boundaryAncestor` 为空断言。
- 新增槽位 `test_macro_location_in_system_header_ancestor`：系统头 `sys/sys_macro_defs.h` 内部调用宏 `MAKE_SYS()`，断言生成变量 `definition.fileName` 为系统头、`range.start`/`range.end` 精确为 `{2,0}`/`{2,22}`、`boundaryAncestor == sysHeader` 且 `InSystemHeader` 属性为真；`MAKE_SYS` 的 Preprocessor Statement `definition.boundaryAncestor == sysHeader`；主文件普通变量 `boundaryAncestor` 为空。
- Preprocessor Statement 的 `range.end` 也做精确断言（`end.line` 为指令行、`end.ch` 为指令末字符列）：`test_macro_generated_declaration_location` 断言 `end.line == 1`、`end.ch == 38`，`test_macro_location_in_system_header_ancestor` 断言 `end.line == 1`、`end.ch == 41`，与生产 `SourcePosition{line, ch}` 参数顺序一致。

## 5. 仅新内部结构可执行用例的固定预期（实施时直接编码）

以下预期在本阶段固定，步骤 1–3 写测试时不得根据新实现实际输出反向修改。位置均为 UTF-16 0-based `(line, ch)`；Token 简写 `kind:text` 中 `id` 为 Identifier、`num` 为 IntegerLiteral（标 `fnum` 为 Floating）、`str` 为 StringLiteral、`chr` 为 CharacterLiteral、`pun` 为 Operator。

### 5.1 SourceCursor（P-SC）

步骤 2 使用 `TestUnifiedSourceCursor`，每个编号对应一个同名职责槽位；完整内联输入、逐 Token `(kind,spelling,line,ch,logicalLine,leadingWhitespace,atBol)` 表和布局断言见 `unified-token-stream-step1-2-interfaces.md` 第 7 节。SourceCursor 对 BOL `#` 只发普通 Operator，并继续发同一指令行的词法 Token；步骤 3 DirectiveEngine 以 `logicalLine + peekToken()` 消费，不做第二次文本扫描。SourceCursor 不发文件边界、不展开宏、不产生根边界 Layout 行。

- **P-SC-01** 内联输入与 `preprocessor-backslashes-1.cpp` 21 行完全相同，完整预期为 23 个 Token。`#include <stdio.h>` 的 `<、stdio、.、h、>` 位于 `(0,9)/(0,10)/(0,15)/(0,16)/(0,17)`。`#define` 的名字 PUTS 未跨行；跨行合成的是 replacement `puts(2,13)` 和调用点 `PUTS(13,38)`，调用点前导空白为三个空格。调用 `(` 在 `(15,0)`，字符串在 `(15,1)`，logicalLine 都为 13；字符串 spelling 为 `"\"Output ends here\\0Not printed\""`，`\0` 是两个字符。trailing 全表见详细接口文档：第 1、6、10 行均为 `" "`，第 16 行为 `"  "`（ch=13 真实空格 + ch=14 开始的跨行注释空格），第 13、17、18 行均为 `""`，其它行均为空。`int main` 从物理行 11 开始。另测 `{"int abc\\  ","def;"}`：`abcdef(0,4)`、`;(1,3)`，logicalLine 均为 0；三行样例 `{"int a\\","b\\","c;"}` 的 `abc(0,4)`、`;(2,1)`，logicalLine 也均为 0。
- **P-SC-02** 内联输入与 `preprocessor-comments-1.cpp` 14 行完全相同。`#define TEST` 在 logicalLine 0 结束，指令 replacement 为 `{1,+}`；`num:2(1,6)`、`num:4(3,2)` 是普通代码 Token，原文 `{1,+,2,4}` 已按 `preprocessor-comments-1-result.cpp:1-4` 和 `cpppreprocessor.cpp:863-877` 纠正。`2`、`4`、`+(8,13)` 的 leadingWhitespace 均为空、atBol 均为 true。trailing 第 0、1、7 行各为一个跨行注释分隔空格；第 2、3、4、5、6、12 行为空；第 8、9、10、11、13 行各为 `;` 后、`//` 前的一个真实空格。第 1 行 trailing 来自 `2` 后立即开始并跨到第 3 行的第二个块注释。第 13 行同行注释空格只进入第二个 `++` leading，不重复进 trailing。`0xE` 为 IntegerLiteral，完整普通代码序列及全部 trailing 表见详细接口文档；本用例不做宏展开断言。
- **P-SC-03** 输入 `{"int abc\\"}`：`id:int(0,0)`、`id:abc(0,4)`、`pun:"\\"(0,7)`，重复 EOF 不多发 Token，EOF position 为 `(0,8)`。
- **P-SC-04** 输入 `{"/* com\\","ment */ int x;"}`：`int`、`x`、`;` 的物理位置依次为 `(1,8)`、`(1,12)`、`(1,13)`，logicalLine 全为 0；int 的 leadingWhitespace 为两个空格、atBol=true。反斜杠拼接使注释与 int 同逻辑行，所以注释空格只进 int leading，两行 trailing 均为 `""`。原文字 `logicalLine==1`、`line==0` 混淆了逻辑行与物理位置，已纠正。含根边界的完整 Layout 断言归步骤 3，新契约以结构化边界占位代替 `#include` 文本。
- **P-SC-05** 输入 `const char* b = COLORR"(y)";`：`COLORR@(0,16)` 是 Identifier，`"(y)"@(0,22)` 是独立 StringLiteral，`";"@27`。
- **P-SC-06** `$name na$me 变量` 的 ch 为 0/6/12；Deseret U+10400 加 `value x` 时两个 Identifier 的 ch 为 0/8。完整八标识符输入 `$name na$me name$1 变量 ℘value a+U+0301 a+U+00B7 U+10400+value` 的 ch 依次为 0、6、12、19、22、29、32、35，全部 Identifier；独立 U+0301 和 U+00A9 回退为单字符 Operator。`"text"$suffix` 与 `42变量` 保持单 Token。`"text"+Deseret+" 42"+Deseret` 的 StringLiteral UTF-16 长度是 **8**，第二个数字 Token 起点是 **ch=9**；原文 `5+2=7/ch=8` 少算了结束引号，已按 `cpptokenizer.cpp:460-467` 和 UTF-16 位置规则纠正。
- **P-SC-07** 普通字符串输入 `"a\"b" "x"` 的 ch 为 0/7；原样字符输入 `'\'' 'ab' '\n'` 的三个 CharacterLiteral 位于 ch 0/5/10，ws 为 `""、" "`、`" "`。再测 `{"\"abc","int x;"}`：未闭合 str 为 `"abc`，后续 Token 为 `int(1,0)`、`x(1,4)`、`;(1,5)`。
- **P-SC-08** 输入 `a # b ## c`：`a@0`、`#@2`、`b@4`、`##@6`、`c@9`；另测 BOL `#` 行仍为 Operator + 普通词法 Token，不是 Preprocessor kind。
- **P-SC-09** 16 字符 raw delimiter 为单 StringLiteral；17 字符、含空格或无 `(` 的 `R"abc"` 回退为 `id:R@0` + 普通字符串 `@1`。`R"(//x/*y*/)"` 中注释标记不生效；`LR/uR/UR/u8R` 前缀及 `R"(x)"sv` UDL 均保留完整 spelling。
- **P-SC-10** 输入 `{" \t "," \t a  b \t",""}`：仅 `a(1,3)`、`b(1,6)`，leadingWhitespace 分别为 `" \t "`、`"  "`；lineLayouts 精确为 `{0," \t "}`、`{1," \t"}`、`{2,""}`。另断言空 QStringList、`{""}`、`{"a","","b"}` 的 EOF/空行/logicalLine 契约；原样加入 `a  b\tc`，a/b/c 位于 `(0,0)/(0,3)/(0,5)`，ws 为 `""、"  "`、`"\t"`，BOL 为 true/false/false。EOF 稳定 nullopt，无 Whitespace/FileEnd 输出。
- **P-SC-11** 输入 `1e+2 0x1p-2 1+2 1'e+3`：kind/text/ch 精确为 `fnum:1e+2@0`、`fnum:0x1p-2@5`、`num:1@12`、`pun:+@13`、`num:2@14`、`fnum:1'e+3@16`。SourceCursor 与 `CppTokenizer::readNumber` 一样无条件纳入 `'`（`cpptokenizer.cpp:404-429`）。原样加入 `0x10UL 3.14e-10 1.5f 010`：kind/ch 为 `num@0`、`fnum@7`、`fnum@16`、`num@21`，ws 依次为 `""、" "`、`" "`、`" "`。
- **P-SC-12** 单字符表各为 Operator；多字符表经代码点计数为 **26** 项，不是 27：`<<=、>>=、<=>、...、->*、::、++、--、+=、-=、*=、/=、%=、==、!=、<=、>=、&&、||、&=、|=、^=、<<、>>、->、.*`。`<== >>==` 为 `<=、=、>>=、=`；`value>>=1;` 为 `value、>>=、1、;`。
- **P-SC-13** `{"\"abc\\x","'x\\y"}` 分别产生不跨行的 str/chr；为承接旧 `test_unterminated_escape`，再以单物理行 `"abc\` 和 `'x\` 分别扫描到 EOF，spelling 包含末尾反斜杠。两个末尾反斜杠输入不得放成相邻两行，否则按统一阶段 2 规则必须先拼接。
- **P-SC-14** `R"()"`、`{"R\"(a","","b)\""}`、`{"R\"(abc","def"}` 各产生一个 StringLiteral，spelling 分别为 `R"()"`、`R"(a\n\nb)"`、`R"(abc\ndef"`；后两者 EOF position 分别为 `(2,3)`、`(1,3)`。
- **P-SC-15** 从 `(1,2)` 扫描 `{"skip","  int x"}`：`int(1,2)` 的 leadingWhitespace 为空、atBol=true，`x(1,6)` 的 leadingWhitespace 为一个空格、atBol=false；不回读第 0 行，EOF position 为 `(1,7)`。atBol 从指定扫描偏移所开始的逻辑扫描行计算。
- **P-SC-16** Deseret 后空格再写 `x` 时 x 的 ch=3；Deseret+`value` 后 x 的 ch=8。`{"R\"tag(first","second)tag\"; int after;"}` 中 raw spelling 以 `\n` 连接，`;`、`int`、`after` 和语句末尾的 `;` 分别位于 `(1,11)`、`(1,13)`、`(1,17)`、`(1,22)`（str 的 logicalLine 为 0，后四个代码 Token 的 logicalLine 均为 1）。

> 本节编号与详细接口文档第 7 节一一对应。步骤 2 不再保留“实现时再核对”的悬空预期；退役槽位与映射见详细接口文档第 8 节。

### 5.2 UnifiedTokenBuffer / Cursor / 物化（P-BUF）

- **P-BUF-01 冻结无副作用**：步骤 3 完整生成器落地后，记录 SourceManager 文件数/测试文件读取回调、macroExpansion、现有 Replay EventCounts 和 Buffer 大小；任意 peek、checkpoint/restore、consumeGreater、SameFile/CrossFile/FileEnd/Unmatched 的 matchStatus/skipToMatch 后全部不变，末尾 FileEnd 哨兵 currentText 为空。步骤 4 再在 CppParser 只读消费和 Replay/Statement 清理集成中运行同一断言。
- **P-BUF-02 `>>` 半消费与持久物化**：
  - 固定输入冻结 Token 序列 `vector < vector < int >> x ;`，Cursor 消费至 `>>` 后执行一次 consumeGreater；范围从半消费的 `>` 起点到后续 `>` 之后。
  - 步骤 1 只验证 `>>` 两次 consumeGreater、checkpoint/restore 和 `UnifiedTokenRange{start,end}` 保存起止 greaterConsumed；`materializeTokenList` 及下列物化断言固定在步骤 4 实现。
  - 物化结果中每个 `>` 都是独立 `Token`（`text == ">"`，`kind == Operator`），不存在残留的 `greaterConsumed` 临时状态；起点半消费的 `>>` 只产生一个 `>`，完整范围则产生两个 `>`；所有 `>` 的 `position`/`fileName` 继承原 `>>` Token 的 effective location。
  - 物化列表内部若出现配对括号（例如 `[ ( int >> ) ]` 截取内部子段），内部配对重映射为新下标；指向子段外部的配对按既有 FileEnd/Unmatched 规则处理（`matchIndex` 不保留旧 Buffer 下标）。
- **P-BUF-03 CppCompatibilityFilter 与配对顺序**：源码经宏展开后出现 `[[maybe_unused]] int a; __attribute__((x)) int b; alignas(4) int c; __extension__ typedef int T; _Pragma("p") int d;`。过滤后进入最终 Buffer 的代码 Token 恰为 `{int, a, ;, int, b, ;, int, c, ;, typedef, int, T, ;, int, d, ;}`，且 `(`、`[` 配对中不包含被过滤 attribute 的括号；被过滤 Token 的必要前导空白传给下一个可见 Token（布局侧表保留必要行对齐）。
- **P-BUF-04 CrossFile 与 FileEnd 配对**：
  - 步骤 1 先用手工 root/A 边界和 Token 建立同场景：头文件 A 内未闭合 `{` 且返回主文件后无 `}` 时，`{` 连接返回 Whitespace 边界，skipToMatch 返回 FileEnd 并停在边界；`skipBalancedToken` 等价路径不多前进。步骤 3 再由真实 include 生成器重建同一断言。
  - 步骤 1 先用手工边界验证：头文件 A 内 `{` 在主文件后续闭合时两端 matchIndex 互指，matchStatus 为 CrossFile，skipToMatch 经 advanceToFileEnd 落在其后第一个 Whitespace 边界。步骤 3 再由真实 include 生成器重建同一断言。
- **P-BUF-05 Replay 命中与跨子树未配对括号**：构造 replay 子树中含未配对 `{` 的场景（子树被 replay 跳过后 Buffer 中无该子树的 `{` 与 Return Whitespace 边界）：如果前一个已发出打开符在逻辑上跨过被 replay 区域，按 5.4 规则连接到其后第一个已生成 Whitespace 边界；若后面没有边界则连到 EOF（FileEnd），不得连接到一个不存在的 replayed Token。用两个相邻头文件构造断言并用 `TestCppParserInvalidation` 回归确认与旧行为一致。
- **P-BUF-06 文件边界 `Whitespace` 唯一性与多行续行 include**：
  - 最终 Buffer 中所有普通代码空白仅体现在 `leadingWhitespace`/`atBol`；扫描全文断言不存在 `kind == Whitespace` 且不在边界序列中的 Token，`TokenKind` 只新增 `Whitespace` 一个枚举值（原 `Identifier..FileEnd` 枚举整数值不变）。
  - 步骤 1 手工边界即验证：Enter 的 `UnifiedFileBoundary.targetLine == 0`、kind 为 Enter；Return 的 targetLine 为父文件逻辑指令起始物理行 + 1、kind 为 Return。目标文件为 targetFileId，occurrence/boundaryAncestor 同在该侧表；Token 只存 boundaryIndex。边界 spelling 为 `" "` 并占独立下标、承担 matchIndex 锚点。测试 `TokenItem.fileName/boundaryTargetLine` 由侧表适配得到。
  - 续行 include A：源物理行（0-based）0 为 `#include \`，行 1 为 `"inc.h"`，行 2 为 `int after_inc;`：Enter targetLine == 0；Return targetLine == 1（起始行 0 + 1），`boundaryTargetLine == 1`；`int`、`after_inc`、`;` 的物理 line 均为 2 且逻辑行 Token 序列整行等于 `{int, after_inc, ;}`；续行 `"inc.h"` 不出现在普通 StringLiteral 代码 Token 中。续行 include B（宏操作数）：行 0 为 `#define H "inc.h"`，行 1 为 `#include \`，行 2 为 `H`，行 3 为 `int after_inc;`：Return targetLine == 2（起始行 1 + 1），`int` 所在物理 line 为 3，宏名 `H` 及其展开得到的 `"inc.h"` 均作为 include 操作数消费、不作为普通代码 Token 出现在 Buffer 中，SourceCursor 游标恢复在物理行 3 行首。另含 `toContractView` 自测：`N == -1` 映射 `Enter`/`boundaryTargetLine == 0`、`N == 0` 映射 `Return`/`boundaryTargetLine == 1`、以及跨行 Token 序列不得通过 `countWholeLineTokens` 匹配；游标谓词 `isFileBoundaryToken()` 与 §1.3 的 `skipBalancedToken` 边界停驻、`matchStatus()` FileEnd、`advanceToFileEnd` 边界落点断言一并纳入步骤 3–4 边界验收。

### 5.3 MacroEngine 计数器、参数切分与 NoExpand（P-MACRO）

- **P-MACRO-01** define 参数列表切分（替代 `splitMacroParams` 的纯字符串参数单元切分）：
  - `""` → 空列表 `[]`；
  - `"a"`、`"a,b"`、`" a , b "` → `["a"]`、`["a","b"]`、`["a","b"]`（去首尾空白）；
  - `"..."` → 单元列表 `["..."]`（define 编译器据此置 variadic 标志，映射到 `__VA_ARGS__` 下标）；
  - `"fmt, ..."` → 单元列表 `["fmt", "..."]`（1 个命名参数 + variadic）；
  - `","` → `["", ""]`（两个空单元，忠实承接原 `splitMacroParams(",")` 契约）；
  - `"a, void(*b)(int)"` → 按括号深度为 0 的逗号切分得到 **2** 个单元（`a` 与 `void(*b)(int)`，括号内逗号不拆）。至此覆盖 `test_pptoken.cpp:360-370` 原 `test_split_macro_params` 的全部 8 个 `QCOMPARE`；合法宏参数名只接受标识符或 `...`，非法参数单元不参与正文参数替换匹配。
- **P-MACRO-02 raw string 内宏不展开**：`#define N 12` 与源码 `auto s = R"(N)"; N`：代码 Token 中 StringLiteral spelling 精确为 `R"(N)"`（不含 `12`），紧随其后的独立 Token 为 `num:12`（前导空白为 `"; "` 后的一个空格——精确 `leadingWhitespace` 为 `" "`）。
- **P-MACRO-03 参数预展开计数器**：新 MacroEngine 测试计数器 `argumentPreExpansionCount`（定义：函数宏调用中，任一实参因非 `#`/`##` 用途首次触发预展开时 +1；嵌套宏调用各自独立计数；同一实参在同一次调用内多处普通替换只计首次）：
  - `F(G(2))`（`F(x)=x+x`、`G(x)=x*2`）→ 输出代码 Token 为 `2 * 2 + 2 * 2`，计数为 `2`（F 的实参 `G(2)` 普通预展开 1 次，嵌套 G 的实参 `2` 再预展开 1 次）；
  - 条件上下文 `F(G(2))` 同样 → 计数 `2`；
  - `E()`（`E(x)=x+x`）→ 输出仅 `+`，计数 `1`（空参数普通替换也执行一次预展开）；
  - `M(G(1),2)`（`M(...)=f(__VA_ARGS__, __VA_ARGS__)`）→ 计数 `2`（variadic 合并实参预展开 1 次 + 内层 `G(1)` 实参 `1` 预展开 1 次）；
  - `S(G(2))`（`S(x)=#x + x`）→ 计数 `2`；
  - `P(A,y)`（`P(a,b)=a##b`）→ 计数 `0`；
  - `CAT(A,y)`（经 CAT_IMPL 二层）→ 计数 `2`；两次都发生在外层 CAT 对 a、b 的普通位置预展开，CAT_IMPL 的两个参数均邻接 `##`、贡献 0。旧 `test_ppexpander.cpp:280-282` 的数值也是 2。
  这些数值与现有 `test_argument_preexpansion_reuse` / `test_argument_preexpansion_raw_modes` 完全对齐。若新实现的计数器粒度定义只统计“顶层参数预展开调用”而不含内层子调用，则需在测试计数器说明中固定为同一口径后再写数值，禁止两种口径混用。
- **P-MACRO-04** 查宏与 QString 物化计数：新测试计数器定义固定如下：
  - `macroLookupCount`：宏判断阶段对 MacroEnv 哈希表执行查找的次数（每个进入宏判断的标识符 Token 计 1 次）。输入 `int before = 1; N int after;`（仅 `N` 为宏）源码标识符为 `int`、`before`、`N`、`int`、`after` 共 5 个，宏表查找次数固定为 `5`；名字 `"N"` 的宏命中展开只发生一次。
  - `macroLookupKeyStringAllocations`：为构造宏表查找键而在堆上分配新字符缓冲的次数。使用非 owning 视图查找时，整行宏判断的该计数为 `0`（旧 `materializationCountForTest` 的“普通行零物化”性能意图由此继承；旧 PpTokenizer 私有物化计数器随 PpTokenizer 退役）。
- **P-MACRO-05 NoExpand 与互递归**：F↔G、N↔TEST、蓝漆 token 进入 push-back 再重扫后不二次展开（既有互递归断言已运行；补充 PpExpander 未直接覆盖的用例：函数宏名后非 `(` 的 push-back 顺序 `F + 1` 输出保持 `F + 1` 且后续 `F(1)` 在**另一行/另一次调用**中能正常展开，即 NoExpand 不跨独立输入错误污染同名后续 Token——注意同一表达式 `F + F(1)` 中第一个 `F` 未跟 `(` 不展开，第二个 `F(1)` 正常展开为 `1+1`）。

### 5.4 条件表达式 Token 流（P-COND）

替代 `PpExpander` 条件模式字符串比较，测试 `ConditionTokenCursor`（或条件表达式 Token 适配器）输出的 Token 序列：

- **P-COND-01** 条件 Token 流（`#define X 1`、`#define MIN(a,b) ((a)<(b)?(a):(b))`）：
  - `defined(X)` → Token 序列 `{1}`；`defined(Y)` → `{0}`；`defined X` → `{1}`；`defined Y` → `{0}`；
  - `UNDEFINED` → `{0}`；`UNDEFINED == 0` → `{0, ==, 0}`；`true` → `{1}`；
  - `X && MIN(1,2)` → 宏展开 Token 序列为 `1 && ( ( 1 ) < ( 2 ) ? ( 1 ) : ( 2 ) )`：MIN 自身 17 个 Token，加前缀 `1`、`&&` 后完整表达式共 **19** 个 Token，求值结果 `evaluateIf` 为 true。
- **P-COND-02**：iso646 alternative tokens：`1 and 1` → Token 序列 `{1, &&, 1}`；`1 not_eq 0` → `{1, !=, 0}`；`compl 0` → `{~, 0}`（与 `ppexpander.cpp:211-216` 映射表一致）。
- **P-COND-03**：短路中的 Token 消费：`0 && (1/0)`、`1 || (1/0)`、`1 ? 1 : (1/0)` 求值结果分别为 `false`、`true`、`1`，且求值过程中 rhs Token 全部被消费（Cursor 到达条件表达式末尾），除零不报错、不改变结果。

## 6. 数据驱动分支与性能计数清单

- `TestCppPreprocessorInclude::test_repeated_unprotected_boundary_replay`：`direct` 与 `indirect` 两个数据分支原样保留（阶段 0 输出 `(...direct)`、`(...indirect)` 均 PASS）。
- `test_cpp_version_value`（7 个版本值循环）、`test_c_version_value`（5 个版本值循环）、`test_compare_cpp_version`（7 组 `__cplusplus` 宏状态块）循环不变。
- `test_evaluate_constant_expression_1`（约 60 条 `QCOMPARE`）、`test_replace_macros_in_constant_expression_1`（约 25 条 `QVERIFY`）全部未动。
- `test_elifdef` 三组、`test_conditional1_resource` 两组 golden 全部未动。
- 性能计数类断言处理汇总：
  - `PpExpander::argumentPreExpansionCountForTest`（5 组数值）→ P-MACRO-03；步骤 3 接入新计数器但保留旧断言，步骤 5 同旧生产代码移除。
  - `PpTokenizer::materializationCountForTest` → P-MACRO-04；步骤 3 新增非 owning 查找计数且旧 lazy 槽位继续运行，步骤 5 随 PpTokenizer/PpExpander 测试同批移除旧计数断言。
  - Preprocessor 的 `eventCounts(header)` scan/replay/skip 与 Parser 失效/Replay 计数断言为稳定架构行为契约，全部保留不动。

## 7. 阶段 0 完成门禁核对（设计 8.5）

1. 旧用例、数据分支、golden 映射：本文件第 4 节逐项给出；未解释减少数为 0。步骤 2 已执行的退役保持历史记录；步骤 3 零旧槽位退役，其余旧断言均在步骤 5 对应生产代码清理时按表勾销。
2. 所有旧实现可执行的迁移测试和新增生产行为测试在旧实现通过：已在 Qt 5.15.19 Release 静态与 Qt 5.15.19 Debug 动态上分别完成全量构建与全量 CTest 验证（见第 5 项）。
3. 仅新内部结构可执行的用例：第 5 节固定输入、输出 Token、位置、生命周期和错误恢复预期。
4. 测试辅助器自身测试：`TestPreprocessorSnapshot` 10 槽位测试（含故障注入负例）全部通过，`fromLegacyResult`（CppTokenizer）与 `referenceTokenize`（独立参考词法器）相互独立验证，不共享扫描代码。
5. Release、Debug 全量 CTest：本轮审核修正后的最终测试代码均已完成 `all-test-targets` 构建与全量 `ctest --output-on-failure` 并通过——Qt 5.15.19 Release 静态 7/7 通过（总耗时 117.38s，`test-cppparser` 103.75s），Qt 5.15.19 Debug 动态 7/7 通过（总耗时 138.64s，`test-cppparser` 109.18s）。
6. 阶段 0 未修改生产 `.cpp`/`.h`（仅测试文件、测试构建源列表与本设计文档）。
