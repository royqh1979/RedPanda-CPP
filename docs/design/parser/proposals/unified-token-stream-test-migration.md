# 统一 Token 流测试迁移与消费者审计清单

状态：测试先行阶段（阶段 0）进行中。本文件记录生产消费者审计、语义字段迁移矩阵、旧测试到新断言的逐用例映射，以及只能由新内部结构执行的测试的固定预期。总体门禁见 `unified-token-stream-design.md` 第 7、8 节。

## 0. 阶段 0 边界与当前验证状态

- 未修改任何生产 `.cpp` 或生产 `.h`；未新增任何生产接口或 friend 声明。生产仓库改动仅限 `RedPandaIDE/CMakeLists.txt` 中 `test-cppparser` 测试目标的源文件/MOC 列表。
- 新增测试辅助层 `RedPandaIDE/test/preprocessor_snapshot.h/.cpp` 和自测 `test_preprocessor_snapshot.h/.cpp`（`TestPreprocessorSnapshot`，10 个测试槽位）。
- 已在旧实现上通过的套件（Qt 5.15.19 Debug 动态与 Qt 5.15.19 Release 静态均全量通过）：
  - `TestPreprocessorSnapshot`：10/10 槽位通过（含 init/cleanup 共 12 passed）；
  - `TestCppPreprocessor`：77 槽位全部通过（含 9 个新增契约槽位）；
  - `TestCppPreprocessorInclude`：78 槽位全部通过（含数据驱动 `direct`/`indirect` 分支和新增跨 Session Replay 槽位）；
  - `TestCppParser::test_macro_generated_declaration_location` 与 `test_macro_location_in_system_header_ancestor`（均新增/扩充）通过；
  - `test-cppparser` 整个 CTest 目标全量通过（未删减其它套件）。
- 当前断言规模未减少：所有原测试槽位均在运行。仍引用旧静态/私有接口或 PpTokenizer/PpExpander 私有结构的旧断言按第 4 节映射表保留到对应新组件测试就绪，再按表替换并移除旧断言；映射关系在本阶段先行固定，不在实现后反推。

## 1. 生产消费者审计（代码核实）

> 阶段 0 提交后的接口补充（已并入两份设计文档）：
> 1. 统一主路径最终 TokenBuffer 不再产生 `#include ...` 文本 Token，文件边界改为新增的 `Whitespace` Token：Token 为空白分隔语义（spelling 为空白如 `" "`），include 的目标文件和起始行保存在 Token 的 `fileName` 和 `line` 属性中（0-based 目标行号），Enter/Return 等由结构化边界 payload/侧表提供。
> 2. 字面量保留原值：最终 TokenBuffer 中的 `StringLiteral`（含 raw string）和 `CharacterLiteral` 的 Token 文本保留完整原始字面量 spelling，`kind` 不变；生成期内部、Parser 常量求值、显示拼接和持久 TokenList 都使用同一原始字面量文本，不设额外的字面值属性字段。
>
> 对阶段 0 测试适配器的影响（实施步骤 3–4 切换时执行，不在当前旧实现断言上预先改期望）：
> - `fromLegacyResult` 与 `referenceTokenize` 在阶段 0 继续表征旧实现的 `FileBoundary`（`#include ...` 文本）和字面量 Token；切换时通过统一的**契约比较视图**比较：旧 `FileBoundary` 映射为 `Whitespace` 边界 Token 并以其 `fileName`/`line` 属性比较（Layout 的边界行不再比较 `#include` 文本，改比逻辑占位 + 边界属性序列）；字面量 Token 在两侧同为原始 spelling，直接比较精确 `kind`/`text`/位置/配对/空白，不做字面量文本替换。契约比较视图辅助函数在阶段 3 切换前先写单元测试。
> - 字符串化精确空白断言（`"a  b"`、含注释分隔空白）直接断言最终 Buffer Token 的精确字符串 spelling（并可同时断言 MacroEngine 生成期内部 Token），不退化为只检查 `kind` 或存在性。
> - 第 5 节中 P-BUF / P-MACRO 涉及 FileBoundary 与字符串 spelling 的条目以本条接口补充为准：`FileBoundary` 均读作 `Whitespace` 边界 Token（从属性读 `fileName`/`line`）；字符串/字符字面量在最终 Buffer 的 `text` 断言直接写完整原始 spelling。

测试侧 `TokenItem` 边界字段与契约比较视图的具体规则（已在阶段 0 落实 DTO 与旧侧映射）：
- `TokenItem.kind` 类型保持 `CppTokenizer::TokenKind`；实现步骤给该枚举末尾追加 `Whitespace` 后，新侧统一 Buffer 的边界 Token 直接对应 `kind == Whitespace`（不另造测试专用 kind 枚举）。结构化指令 Token 的 `kind` 为 `Preprocessor`，测试比较时按结构化指令 payload 断言或检查其行列/位置属性。
- `TokenItem` 新增 `BoundaryKind boundaryKind`（`None`/`Enter`/`Return`）和 `int boundaryTargetLine`（普通 Token 为 `-1`），已纳入 `operator==`、`compareTokenSnapshots` 及失败摘要。旧侧 `fromLegacyResult`/`referenceTokenize` 经 `fillLegacyBoundaryFields` 从 `#include <file>:N` 填充：`N == -1`（Enter）→ `boundaryKind = Enter`、`boundaryTargetLine = 0`；`N >= 0`（Return）→ `boundaryKind = Return`、`boundaryTargetLine = N + 1`；`TokenItem.line` 保持旧边界 Token 的扫描起点位置行（`CppTokenizer` 先把当前 `mCurrentPosition` 存给 Token，再执行 `readFileBoundary` 回跳，见 `cpptokenizer.cpp:176,250-260`；例如根边界 `N=-1` 而其 `line` 为 `0`），它不是编码值 `N`，也不与新侧边界属性 `line` 同源，契约比较视图不直接比该字段，只比 `boundaryTargetLine`。`boundaryTargetLine` 与新侧 Return `line`（逻辑指令起始物理行 + 1）定义一致。
- `fromUnifiedBatch(batch)`（步骤 3–4 实现）对 `kind == Whitespace` 的边界 Token：填 `boundaryKind`（读 Enter/Return payload）、`boundaryTargetLine = token.line 属性`、`fileName = token.fileName 属性`；`isCodeToken` 在切换时补充排除 `kind == Whitespace`。
- 契约比较视图（`toContractView`，步骤 3 实现并在切换断言前先写自测）的精确转换规则：旧快照的 `FileBoundary` 与新快照的 `Whitespace` 统一映射为 `kind = CppTokenizer::TokenKind::Whitespace`；边界 `text` 统一为 `" "`；边界的 `line` 位置字段在两侧统一由 `boundaryTargetLine` 替代（即比较 `fileName`、`boundaryKind`、`boundaryTargetLine`、`matchIndex`（映射后下标）与锚点性质，不比旧编码的 `N` 位置行）；普通 Token 的 `kind`/`text`（含字面量原始 spelling）/`fileName`/`line`/`ch`/`logicalLine`/`leadingWhitespace`/`atBol` 及映射后的 `matchIndex` 全部精确比较。`LayoutSnapshot` 边界行在契约比较视图中同样由边界属性生成统一占位而不比较 `#include` 文本。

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

`TokenRange`（`cpptypes.h:243-248` 当前只有 `start/end`）迁移时需扩展为带起止 `greaterConsumed` 的 checkpoint 范围（或独立的 Session 范围结构），与算法设计 3.5、14.2 一致。

## 3. 快照辅助层契约与新实现接入点

### 3.1 TokenSnapshot 与 LayoutSnapshot 定义

`TokenItem`（`preprocessor_snapshot.h`）字段：

- `kind`：沿用稳定的 `CppTokenizer::TokenKind`（`Identifier`、`IntegerLiteral`、`FloatingLiteral`、`StringLiteral`、`CharacterLiteral`、`Operator`、`Preprocessor`、`FileBoundary`、`FileEnd`）；新 Token 的 Punct 映射为 `Operator`，宏生成的 Directive 映射为 `Preprocessor`。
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
- 新实现接入方式：实现 `fromUnifiedBatch(batch)` 输出同样的 `PreprocessSnapshot`，替换两个测试侧适配入口（`TestCppPreprocessor::runMacroPipeline`/`preprocessContent` 断言处及 `TestCppPreprocessorInclude` 的 `expectLines`/`countTokens` 等辅助函数）的取数来源；测试期望不改动。切换发生在步骤 3–4，届时 `fromLegacyResult` 随之退役（`LayoutSnapshot` 空行/行尾空白在新侧由布局侧表 + Token 前导空白生成）。

## 4. 旧测试到新断言的映射

### 4.1 `TestCppPreprocessor`（原 68 槽位 + 新增 9 槽位 = 77）

**A 组：已直接切换到 `expectResultSnapshot`（同时断言精确行布局与完整 TokenSnapshot）的原槽位（19 个）**

`test_macro_replace_1`、`test_macro_replace_6`、`test_macro_replace_7`、`test_macro_replace_8`（仍过滤 `#include` 边界行后与各自 `*-result.cpp` golden 比较）、`test_backslash_in_directive_name`、`test_backslash_in_string`、`test_backslash_result_line_alignment`（另保留行数断言）、`test_raw_string_pipeline_canary`、`test_raw_string_macro_not_expanded`、`test_nested_branches`（另保留 `isLineVisible` 断言）、`test_define_in_false_branch`、`test_multiline_macro_call_in_true_branch`、`test_multiline_macro_call_in_false_branch`、`test_unbalanced_directives`、`test_elifdef_elifndef_supported`、`test_elifdef_elifndef_unsupported`、`test_elifdef_cpp23_detection`、`test_undef_local`、`test_leading_space_directive`、`test_unicode_and_dollar_macros` 中的管线部分，以及 `test_conditional1_resource`（`cpp23`/`legacy` 两个 golden 文件均同时做行布局和 TokenSnapshot 比较）。

**B 组：永久保留的公开契约槽位（13 个）**

`test_replace_macros_in_constant_expression_1`、`test_evaluate_constant_expression_1`、`test_evaluate_constant_expression_2`、`test_compare_cpp_version`、`test_cpp_version_value`、`test_c_version_value`、`test_parsing_options`、`test_macro_not_expanded_in_string`（后半管线断言已覆盖字符串内宏不展开，前半 `expandMacros` 断言见 C 组映射）、`test_if_undefined_identifier`、`test_and_or_keywords`、`test_char_constant_in_if`、`test_elif_chain`（`getDefine` 检查）以及 `test_elifdef_cpp23_detection` 中的 `evaluateIf` 断言。`evaluateIf`、`addHardDefineByLine`、`parsingOptions` 均为 `CppPreprocessor` 公开接口，完整保留。

**C 组：暂保留旧静态/私有辅助接口断言，但已具备等价的新契约断言的槽位（映射在旧实现已全部通过）**

下表右侧的新契约槽位**当前已在运行并通过**。步骤 2/3 完成对应新组件单元测试后，左侧旧断言退役（左侧槽位若只包含旧接口断言则整个槽位移除，右侧槽位永久保留）：

| 左侧保留中的旧接口断言槽位 | 已运行的稳定契约等价覆盖（右侧） | 新组件专属补充（第 5 节编号） |
| --- | --- | --- |
| `test_combine_lines_ending_with_backslash`（资源 `preprocessor-backslashes-1`） | `test_token_line_splicing`（尾空格拼接、多行拼接） | P-SC-01（含原资源中的拼接字符串与 `PUTS` 场景 token/layout 预期） |
| `test_replace_comments_with_space_char`（资源 `preprocessor-comments-1`） | `test_token_comment_markers_in_literals`、`test_macro_engine_contract_basics` | P-SC-02（跨行块注释中宏体与 `0xE`/`+foo` 分隔） |
| `test_combine_backslash_trailing_space`、`test_combine_backslash_multiple` | `test_token_line_splicing`（通过完整管线断言精确行布局） | 已覆盖，步骤 2 随静态断言一起退役 |
| `test_combine_backslash_last_line` | —（纯行拼接末行边界） | P-SC-03 |
| `test_combine_backslash_in_block_comment` | `test_token_line_splicing` + `test_token_comment_markers_in_literals` | P-SC-04（跨反斜杠换行块注释后 BOL 与空行对齐） |
| `test_comment_markers_inside_string`、`test_escaped_quote_in_string`、`test_char_literals`、`test_quote_inside_comment` | `test_token_comment_markers_in_literals`（精确字面量 token spelling 断言） | 已覆盖，步骤 2 退役静态断言 |
| `test_raw_string_basic`、`test_raw_string_delimiter`、`test_raw_string_with_comment_markers`、`test_raw_string_multiline`、`test_raw_string_after_identifier` | `test_token_raw_strings_single_token`（单 Token 精确 spelling，含多行 raw string） | P-SC-05（`COLORR"(y)"` 标识符后 raw 起始规则） |
| `test_macro_not_expanded_in_string` | `test_macro_engine_contract_basics` 中的 `macroInString` 断言 | 已覆盖，步骤 3 退役 `expandMacros` 断言 |
| `test_macro_replace_2`–`5` | `test_macro_engine_contract_rescan_and_recursion`（EXAMPLE 重扫链、F/G 互递归、N/TEST 环、NNN→123 链） | 已覆盖，步骤 3 退役 |
| `test_stringize_with_spaces`、`test_stringize_escaping` | `test_macro_engine_contract_stringize_paste`（双空格、`\b` 转义、引号转义、`S(a"b)` 不展开） | 已覆盖，步骤 3 退役 |
| `test_token_paste_edges`、`test_token_paste_chain` | `test_macro_engine_contract_stringize_paste`（`P`/`Q` 首尾 `##` 退化、`C(x,y,z)` 粘贴链） | 已覆盖，步骤 3 退役 |
| `test_named_args_with_varargs`、`test_args_comma_in_parens`、`test_args_comma_in_braces_and_brackets`、`test_args_comma_in_template_angle`、`test_zero_param_macro`、`test_empty_args`、`test_empty_varargs` | `test_macro_engine_contract_varargs_and_args`（同名输入逐一对应，包括 `SECOND({1,2})`→`2}` 与 `SECOND([1,2])`→`2]` 的既有分参行为） | 已覆盖，步骤 3 退役 |
| `test_chain_rescan_object_to_function`、`test_mutual_recursion_function_macros`、`test_redefine_overwrites`、`test_empty_body_macro`、`test_macro_word_boundaries` | `test_macro_engine_contract_basics` / `test_macro_engine_contract_rescan_and_recursion` | 已覆盖，步骤 3 退役 |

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

| PpTokenizer 槽位 | 映射到稳定契约（已运行或第 5 节固定） |
| --- | --- |
| `test_words_and_punct` | 已运行：`expectResultSnapshot` 各用例（`kind`/`text`/`leadingWhitespace`） |
| `test_unicode_and_dollar_identifiers` | 已运行：`test_unicode_and_dollar_macros`（含 `$`、中文、Deseret）+ `TestPreprocessorSnapshot` 标识符用例；SourceCursor 的 U+2118/U+0301/U+00B7/非法起点/非 BMP 后缀等边界由扩充后的 P-SC-06 固定（独立 `TestCppTokenizer` 套件继续保留运行以守护独立 `CppTokenizer`，不作为 Unified SourceCursor 覆盖计数） |
| `test_space_before_flags` | 已运行：`TokenItem::leadingWhitespace`/`atBol`（`TestPreprocessorSnapshot::test_whitespace_and_bol`） |
| `test_numbers` | 已运行：`expectPreprocessLines` 数值 token 分类 + P-SC-06 覆盖数字与标识符相邻 |
| `test_strings`、`test_char_literals` | 已运行：`test_token_comment_markers_in_literals`、`test_token_raw_strings_single_token` |
| `test_unterminated_string` | P-SC-07（`"abc` 行内未闭合 StringLiteral spelling 为 `"\"abc"`，下一行 `int` 正常起始） |
| `test_sharp_tokens` | 已运行：宏字符串化/粘贴用例；非指令语境 `#`/`##` Punct 见 P-SC-08 |
| `test_raw_string_single_line`、`test_raw_string_delimiter`、`test_raw_string_multiline` | 已运行：`test_token_raw_strings_single_token`（新契约是**单个** StringLiteral Token 而非 PpTokenizer 的逐行 fragment；多行 spelling 用 `\n` 连接已断言） |
| `test_raw_string_ill_formed`、`test_raw_string_prefixes_and_delimiter_validation` | P-SC-09（16 字符 delimiter 合法、17 字符与含空格 delimiter 回退为 `R` + 普通字符串；各前缀拼写） |
| `test_end_of_line_markers`、`test_empty_and_whitespace_only_lines` | 新模型不发出 EOL Token：由 `logicalLine` 递增、`atBol` 与空行 `LayoutSnapshot` 表达；空白行 `" \t "` 的精确空白见 `LayoutSnapshot`（已运行）+ P-SC-10（EOF 无多余 Token） |
| `test_exact_whitespace` | 已运行：`TestPreprocessorSnapshot::test_whitespace_and_bol`（`" \t "`、`"  "` 精确 `leadingWhitespace`）+ P-SC-10（行尾空白归属 Layout 侧表） |
| `test_number_exponents_and_separators` | 已运行：`TestPreprocessorSnapshot::test_literals_and_operators`（`1e+2`、`0x1p-2`、`42_km`）+ P-SC-11（`1+2` 不被数字吞并） |
| `test_identifiers_and_punctuation`、`test_multi_character_operators` | 已运行：`TestPreprocessorSnapshot` 标点/运算符用例；SourceCursor 的多字符运算符与切分优先级由扩充后的 P-SC-12 固定（独立 `TestCppTokenizer` 套件继续保留运行，但不充当 SourceCursor 覆盖） |
| `test_unterminated_escape` | P-SC-13（`"abc\` 与 `'x\` 各自在行尾结束且不吃掉下一行） |
| `test_raw_string_empty_and_unterminated` | P-SC-14（`R"()"` 单 Token、跨空行 raw string 单 Token、EOF 未闭合 raw string spelling） |
| `test_start_position_and_line_text` | P-SC-15（从第 2 行开始扫描时 `line/ch` 物理坐标和 `atBol`；替代 `lineText` 对私有缓冲的访问） |
| `test_prefix_before` | 已运行：`TokenItem::leadingWhitespace`（`TestPreprocessorSnapshot`）+ 前置 Token 序列由 TokenSnapshot 前缀给出 |
| `test_location_materialization` | P-SC-16（非 BMP Deseret 列按 UTF-16 code unit 计数、raw string 与字面量 suffix 的整体 spelling 一致性） |
| `test_end_of_input_is_stable_and_predicates` | 新 Buffer 的 `atEnd()`/末尾只读性由 P-BUF-01 覆盖；词法 `isCppIdStartChar`/`isCppIdPartChar` 由 `TestPpTokenizer::test_unicode_and_dollar_identifiers` 和 P-SC-06 覆盖 |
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

`test_ppexpander.cpp` 在阶段 0 保留并全部通过。映射如下：

| PpExpander 槽位 | 已运行的等价契约槽位（在 `TestCppPreprocessor` 内通过公开管线断言） | 补充固定预期 |
| --- | --- | --- |
| `test_object_macro`（含 tab 与精确空格布局、`R"(N)"` 内不展开） | `test_macro_engine_contract_basics`（精确布局行 `"  int\t x  =  12 + 1;  "`）；`R"(N)"` 内 `N` 不展开已含于 `macroInString` 同类断言，另在 P-MACRO-02 固定 | — |
| `test_empty_body_macro`、`test_function_macro`、`test_chain_rescan`、`test_mutual_recursion`、`test_object_cycle` | `test_macro_engine_contract_basics` / `test_macro_engine_contract_rescan_and_recursion` | — |
| `test_multiline_invocation` | `test_macro_engine_contract_basics`（精确行布局 `int a = 2+1;`, `""`, `int b;` 断言消费 2 行） | — |
| `test_stringize`、`test_stringize_escaping`、`test_paste`、`test_paste_does_not_preexpand_arguments`、`test_paste_chain` | `test_macro_engine_contract_stringize_paste` / `test_macro_engine_contract_rescan_and_recursion` | — |
| `test_varargs`、`test_gnu_comma_paste_idiom`、`test_va_opt`、`test_count_mismatch`、`test_zero_param_macro`、`test_unterminated_invocation`、`test_not_invoked`、`test_arg_pre_expansion`、`test_word_boundaries`、`test_empty_args` | `test_macro_engine_contract_varargs_and_args` / `rescan_and_recursion` | — |
| `test_argument_preexpansion_reuse`、`test_argument_preexpansion_raw_modes` | 输出 Token 序列部分已分别在上述槽位断言（`2*2+2*2`、`E()→+`、`M(G(1),2)`、`S(G(2))`、`P(A,y)`、`CAT(A,y)`） | 旧预展开计数断言保留运行至步骤 3；新计数器与数值固定于 P-MACRO-03 |
| `test_condition_mode`、`test_condition_macro_rescan` | `test_macro_engine_condition_contract`（`evaluateIf` 布尔结果）+ `test_macro_engine_contract_rescan_and_recursion` 的 `EXAMPLE` 重扫 Token 序列 | 条件模式展开后的**整数运算 Token 流**精确预期固定于 P-COND-01..03 |
| `test_lazy_token_materialization` | 无宏行与含宏行输出 Token 语义已覆盖；`lookups.count("N") == 1` 的查宏次数语义保留 | 新查宏/物化计数器预期固定于 P-MACRO-04 |

### 4.5 `TestCppParser` 新增位置断言（本轮审核补强）

- `test_macro_generated_declaration_location` 已补变量 `range.end`（`{2,18}`、`{3,15}`）与 `boundaryAncestor` 为空断言。
- 新增槽位 `test_macro_location_in_system_header_ancestor`：系统头 `sys/sys_macro_defs.h` 内部调用宏 `MAKE_SYS()`，断言生成变量 `definition.fileName` 为系统头、`range.start`/`range.end` 精确为 `{2,0}`/`{2,22}`、`boundaryAncestor == sysHeader` 且 `InSystemHeader` 属性为真；`MAKE_SYS` 的 Preprocessor Statement `definition.boundaryAncestor == sysHeader`；主文件普通变量 `boundaryAncestor` 为空。
- Preprocessor Statement 的 `range.end` 也做精确断言（`end.line` 为指令行、`end.ch` 为指令末字符列）：`test_macro_generated_declaration_location` 断言 `end.line == 1`、`end.ch == 38`，`test_macro_location_in_system_header_ancestor` 断言 `end.line == 1`、`end.ch == 41`，与生产 `SourcePosition{line, ch}` 参数顺序一致。

## 5. 仅新内部结构可执行用例的固定预期（实施时直接编码）

以下预期在本阶段固定，步骤 1–3 写测试时不得根据新实现实际输出反向修改。位置均为 UTF-16 0-based `(line, ch)`；Token 简写 `kind:text` 中 `id` 为 Identifier、`num` 为 IntegerLiteral（标 `fnum` 为 Floating）、`str` 为 StringLiteral、`chr` 为 CharacterLiteral、`pun` 为 Operator。

### 5.1 SourceCursor（P-SC）

- **P-SC-01** 输入 `preprocessor-backslashes-1.cpp` 的等价内联源（含 `#define PUTS p\`/`u\`/`t\`/`s`、`PUT\`/`S\`/`("Output ends here\\`/`0Not printed"...`）：宏名 Token spelling 为 `"PUTS"` 单标识符（不引用跨行原始行段，Session 合成文本）；字符串 Token spelling 精确为 `"\"Output ends here\\0Not printed\""`（含 `\0` 两字符转义）；被拼接掉的物理行在 Layout 中各对应一个空行，`int main` 起始 `line` 保持物理行号。同时覆盖 `abc\  ` 尾空格拼接后 `def` → 单标识符 `abcdef` 且位置在拼接行。
- **P-SC-02** 输入 `preprocessor-comments-1.cpp`：源码 define `TEST` 的 replacement Token 序列为 `{1, +, 2, 4}`（不混入注释字符）；代码行 `int bar = 0xE/*...*/+foo;` 的代码 Token 序列为 `{int, bar, =, 0xE, +, foo, ;}`，`0xE` 与 `+` 之间逻辑分隔空白来自块注释合成空白（`kind` 上 `0xE` 为 IntegerLiteral，不能粘成 `0xE+foo`）。
- **P-SC-03** 输入 `{"int abc\\"}`（最后一行以裸反斜杠结尾）：不产生拼接，代码 Token 为 `id:"int"(0,0)`、`id:"abc"(0,4)`、`pun:"\\"(0,7)`，EOF 前不再多生成 Token。
- **P-SC-04** 输入 `{"/* com\\", "ment */ int x;"}`：拼接后块注释结束在同一逻辑行，Layout 行序列（含根边界行）精确为 `["#include /virtual/main.cpp:-1", "  int x;", ""]`（已在 `test_token_line_splicing` 于旧实现验证）。代码 Token 为 `int`、`x`、`;`；`int` 的 `logicalLine == 1`、`atBol == true`、`line == 0`（0-based 首行代码行），`x`、`;` 紧随 `int` 且 `line == 0`。
- **P-SC-05** 输入 `const char* b = COLORR"(y)";`：`COLORR` 是 Identifier（不触发 raw string），其后 `"(y)"` 是独立 StringLiteral Token。
- **P-SC-06** 输入 `{"$name na$me 变量"}` → 三个 Identifier Token `$name`、`na$me`、`变量`：`$name` 长度 5，位于 `(0,0)`；`na$me` 长度 5，位于 `(0,6)`（前导空格 1 列）；`变量` 位于 `(0,12)`（`6 + 5 + 1 = 12`）。`atBol` 依次为 `true/false/false`，`leadingWhitespace` 依次为 `""`、`" "`、`" "`。输入 `"\U00010400value x"`（Deseret 代理对 2 列 + `value` 5 列 = 7 列）→ 第一个 Identifier 完整 spelling 为 `\U00010400value`（`ch = 0`），`x` 为独立 Identifier（`ch = 8`）。另完整承接 Unified SourceCursor 的词法边界输入（固定预期供步骤 2 SourceCursor 测试直接实现）：
  - 组合标识符与非法起点：`$name`、`na$me`、`name$1`、`变量`、`℘value`（U+2118 属 XID_Start）、`a`+`U+0301`（`a` 后接 U+0301 组合附加符，XID_Continue 合法）、`a·`（`a` 后接 U+00B7）、`𐐀value`（Deseret U+10400 开头）空格分隔时各为一个 `kind == Identifier` Token，spelling 精确等于完整字符串。U+0301 单独作首字符时（非 XID_Start）回退为 `kind == Operator`、spelling 为单个 U+0301 字符（`QChar(0x0301)`）的 Token（`line=0, ch=0`），后接独立 Identifier `abc`（`ch=1`）。非标识符符号 U+00A9 同理回退为单字符 Operator：输入 `a©b` 精确得到三个 Token：`id:a` `(0,0)`、`op:©` `(0,1)`、`id:b` `(0,2)`。
  - 后缀与非 BMP 后缀：输入 `auto value = "text"$suffix; auto number=42变量;` → StringLiteral Token spelling 精确为 `"text"$suffix`（含 `$suffix` 后缀），数字 Token spelling 为 `42变量`。另输入 `"text"`+Deseret+` 42`+Deseret（首 Token 为 `"text"` 紧接 Deseret U+10400，测试代码用 QString 拼接构造）→ 恰好两个 Token：StringLiteral Token（`kind == StringLiteral`）的 spelling 精确为 `"text"𐐀`（起始 `line=0, ch=0`，UTF-16 长度 `5+2=7`），第二个 Token 为数字字面量 `kind`（IntegerLiteral），spelling 为 `42𐐀`（起始 `line=0, ch=8`），非 BMP 代理对整体并入后缀而不拆断代理对。
- **P-SC-07** 输入 `{"\"abc", "int x;"}`：StringLiteral Token spelling `"\"abc"`（无右引号），下一个 Token 是第 2 物理行 `(1,0)` 的 `id:"int"`。
- **P-SC-08** 非行首 `#` 与 `##`：输入 `a # b ## c`（行首是 `a` 不是指令）→ Token `id:a`、`pun:#`、`id:b`、`pun:##`、`id:c`。
- **P-SC-09** raw delimiter 校验：
  - `R"abcdefghijklmnop(x)abcdefghijklmnop"`（16 字符 delimiter）→ 单个 `str` Token，spelling 为完整原文。
  - `R"abcdefghijklmnopq(x)abcdefghijklmnopq"`（17 字符）→ `id:R` `(0,0)` + `str:"\"abcdefghijklmnopq(x)abcdefghijklmnopq\""`（起始 `ch=1`）。
  - `R"a b(x)a b"`（含空格）→ `id:R` `(0,0)` + `str:"\"a b(x)a b\""`（`ch=1`）。
  - `LR"(x)"`、`uR"(y)"`、`UR"(z)"`、`u8R"(w)"` 各为单个 `str` Token，spelling 含完整前缀与后缀；带 UDL 的 `R"(x)"sv` spelling 为 `R"(x)"sv`。
- **P-SC-10** 输入 `{" \t ", " \t a  b \t", ""}`：第一行无代码 Token，`LayoutSnapshot` 对应行保留 `" \t "`；第二行 `a` 的 `leadingWhitespace == " \t "` 且 `atBol == true`，`b` 的 `leadingWhitespace == "  "`，`b` 后行尾空白 `" \t"` 保留在该行 `LayoutSnapshot` 文本末尾；空行保留。EOF 后没有伪造的 `FileEnd` Token 出现在 `codeTokenTexts` 中（`FileEnd` 只作为 Cursor 只读边界哨兵语义存在）。
- **P-SC-11** 输入 `1e+2 0x1p-2 1+2 1'e+3`：Token 文本依次为 `1e+2`、`0x1p-2`、`1`、`+`、`2`、`1'e+3`。
- **P-SC-12** 单字符标点集合 `+ - * / % ^ & | ~ ! = < > [ ] ( ) { } , ; : . ?` 各成独立 Operator Token；`_x x1 中文` 为三个 Identifier。多字符运算符全表（27 个）`<<= >>= <=> ... ->* :: ++ -- += -= *= /= %= == != <= >= && || &= |= ^= << >> -> .*` 空格分隔时各为单个 Operator Token（`kind == Operator`，spelling 精确相等）；`<== >>==` → `<=`、`=`, `>>=`, `=` 四个 Operator；`value>>=1;` → `value`、`>>=`、`1`、`;`。
- **P-SC-13** 不含反斜杠换行拼接的未闭合转义字面量：输入 `{"\"abc\x", "'x\y"}`（行内分别为 `"abc\x` 与 `'x\y`，反斜杠后字符不是换行）→ 第一行产生未闭合 StringLiteral Token（spelling 精确为 `"abc\x`，即从 `"` 到行尾不含换行），第二行 `(1,0)` 起始产生 CharacterLiteral Token（spelling 精确为 `'x\y`，到行尾结束），两个字面量都不跨行吞掉下一行。
- **P-SC-14** 输入 `R"()"`、`R"(a\n\nb)"`、`R"(abc\ndef`（EOF 未闭合）：分别产生单 Token `R"()" `（精确文本 `R"()"`，spelling 不含多余空格）、含两个 `\n` 的单 StringLiteral `R"(a\n\nb)"`、未闭合 StringLiteral `R"(abc\ndef"`（spelling 保留到 EOF 的精确文本）。
- **P-SC-15** 从第 2 行开始的游标输入（对应旧 `PpTokenizer(lines, 1, 2)`）：`{"skip", "  int x"}` 从行 1 偏移 2 扫描，首 Token `id:"int"` 物理位置 `(1,2)`，其后 `id:"x"` 位置 `(1,6)`，随后 EOF，不回读第 0 行文本。
- **P-SC-16** 非 BMP 标识符后接标点的列号：输入 `\U00010400value`（UTF-16 长度 7：代理对 2 + `value` 5）后空格再写 `x`，`x` 的 `ch` 为 `8`（`7 + 1`）；raw string 与多行字面量之后 Token 的 `line/ch` 按实际消费字符精确累加。

> 注：P-SC-04、P-SC-06、P-SC-13 中涉及既有宽松拼接或物理/逻辑行映射的文字已给出算法规则，步骤 2 编写测试时先用 SourceCursor 单元测试固定 token kind/spellings/positions；如文字存在笔误（例如多算一列），按代码规则与 QSynEdit 0-based 约定纠正文字描述并在提交说明中记录，不得放宽为“运行结果是什么就写什么”。

### 5.2 UnifiedTokenBuffer / Cursor / 物化（P-BUF）

- **P-BUF-01 冻结无副作用**：生成结束后冻结 Batch；记录 SourceManager 读文件计数、宏展开计数、Replay 计数。Parser 用例执行任意序列 `peek(n)`（含超尾）、`checkpoint`/`restore`、`consumeGreater`、`skipToMatch()`（SameFile/CrossFile/FileEnd/Unmatched）后，上述计数全部不变，Buffer 大小不变，`atEnd()` 仅由下标决定，末尾返回 `FileEnd` 哨兵且 `currentText()` 为空。
- **P-BUF-02 `>>` 半消费与持久物化**：
  - 输入冻结 Token 序列 `vector < vector < int >> x ;`，Cursor 消费至 `>>` 后执行一次 `consumeGreater()`（`greaterConsumed == 1`），建立子范围 `[">" 消费起点, 后续 ">" 之后)` 做 `materializeTokenList`：
  - 物化结果中每个 `>` 都是独立 `Token`（`text == ">"`，`kind == Operator`），不存在残留的 `greaterConsumed` 临时状态；起点半消费的 `>>` 只产生一个 `>`，完整范围则产生两个 `>`；所有 `>` 的 `position`/`fileName` 继承原 `>>` Token 的 effective location。
  - 物化列表内部若出现配对括号（例如 `[ ( int >> ) ]` 截取内部子段），内部配对重映射为新下标；指向子段外部的配对按既有 FileEnd/Unmatched 规则处理（`matchIndex` 不保留旧 Buffer 下标）。
- **P-BUF-03 CppCompatibilityFilter 与配对顺序**：源码经宏展开后出现 `[[maybe_unused]] int a; __attribute__((x)) int b; alignas(4) int c; __extension__ typedef int T; _Pragma("p") int d;`。过滤后进入最终 Buffer 的代码 Token 恰为 `{int, a, ;, int, b, ;, int, c, ;, typedef, int, T, ;, int, d, ;}`，且 `(`、`[` 配对中不包含被过滤 attribute 的括号；被过滤 Token 的必要前导空白传给下一个可见 Token（布局侧表保留必要行对齐）。
- **P-BUF-04 CrossFile 与 FileEnd 配对**：
  - 头文件 A 内有未闭合 `{` 且正常闭合返回主文件后无 `}`（场景模板取自 `TestCppTokenizer::test_include_end_match_skip`，步骤 3 须在统一 Buffer 上另建对应断言用例）：`{` 的配对连接到返回 FileBoundary Token，`skipToMatch()` 返回 `FileEnd` 并停在边界位置。
  - 头文件 A 内 `{` 在主文件后续闭合（场景模板取自 `TestCppTokenizer::test_cross_file_match_skip`，步骤 3 须在统一 Buffer 上另建对应断言用例）：两端 `matchIndex` 互相指向对方 Token，`skipToMatch()` 状态为 `CrossFile`。
- **P-BUF-05 Replay 命中与跨子树未配对括号**：构造 replay 子树中含未配对 `{` 的场景（子树被 replay 跳过后 Buffer 中无该子树的 `{` 与 Return FileBoundary）：如果前一个已发出打开符在逻辑上跨过被 replay 区域，按 5.4 规则连接到其后第一个已生成 FileBoundary；若后面没有边界则连到 EOF（FileEnd），不得连接到一个不存在的 replayed Token。用两个相邻头文件构造断言并用 `TestCppParserInvalidation` 回归确认与旧行为一致。
- **P-BUF-06 文件边界 `Whitespace` 唯一性与多行续行 include**：
  - 最终 Buffer 中所有普通代码空白仅体现在 `leadingWhitespace`/`atBol`；扫描全文断言不存在 `kind == Whitespace` 且不在边界序列中的 Token，`TokenKind` 只新增 `Whitespace` 一个枚举值（原 `Identifier..FileEnd` 枚举整数值不变）。
  - 普通 include：Enter `line` 属性为 `0`，`boundaryKind == Enter`；Return `line` 属性为父文件逻辑指令起始物理行 + 1，`boundaryKind == Return`；边界 `spelling` 为 `" "` 并占独立下标、承担 `matchIndex` 锚点。
  - 续行 include A：源物理行（0-based）0 为 `#include \`，行 1 为 `"inc.h"`，行 2 为 `int after_inc;`：Enter `line == 0`；Return `line` 属性为 `1`（起始行 0 + 1），`boundaryTargetLine == 1`；`int`、`after_inc`、`;` 的 `line` 均为 `2` 且逻辑行 Token 序列整行等于 `{int, after_inc, ;}`；续行 `"inc.h"` 不出现在普通 StringLiteral 代码 Token 中。续行 include B（宏操作数）：行 0 为 `#define H "inc.h"`，行 1 为 `#include \`，行 2 为 `H`，行 3 为 `int after_inc;`：Return `line` 属性为 `2`（起始行 1 + 1），`int` 所在 `line` 为 `3`，宏名 `H` 及其展开得到的 `"inc.h"` 均作为 include 操作数消费、不作为普通代码 Token 出现在 Buffer 中，SourceCursor 游标恢复在物理行 3 行首。另含 `toContractView` 自测：`N == -1` 映射 `Enter`/`boundaryTargetLine == 0`、`N == 0` 映射 `Return`/`boundaryTargetLine == 1`、以及跨行 Token 序列不得通过 `countWholeLineTokens` 匹配；游标谓词 `isFileBoundaryToken()` 与 §1.3 的 `skipBalancedToken` 边界停驻、`matchStatus()` FileEnd、`advanceToFileEnd` 边界落点断言一并纳入步骤 3–4 边界验收。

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
  - `F(G(2))`（`F(x)=x+x`、`G(x)=x*2`）→ 输出代码 Token 为 `2 * 2 + 2 * 2`，计数为 `2`（外层 `G(2)` 预展开 1 次，内层 G 实参 `2` 预展开 1 次）；
  - 条件上下文 `F(G(2))` 同样 → 计数 `2`；
  - `E()`（`E(x)=x+x`）→ 输出仅 `+`，计数 `1`（空参数普通替换也执行一次预展开）；
  - `M(G(1),2)`（`M(...)=f(__VA_ARGS__, __VA_ARGS__)`）→ 计数 `2`（variadic 合并实参预展开 1 次 + 内层 `G(1)` 实参 `1` 预展开 1 次）；
  - `S(G(2))`（`S(x)=#x + x`）→ 计数 `2`；
  - `P(A,y)`（`P(a,b)=a##b`）→ 计数 `0`；
  - `CAT(A,y)`（经 `CAT_IMPL` 二层）→ 计数 `2`（`CAT` 与 `CAT_IMPL` 各对参数做一次普通位置预展开）。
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
  - `X && MIN(1,2)` → 宏展开 Token 序列为 `1 && ( ( 1 ) < ( 2 ) ? ( 1 ) : ( 2 ) )`（`MIN` 展开括号内为 17 个 Token），求值结果 `evaluateIf` 为 `true`。
- **P-COND-02**：iso646 alternative tokens：`1 and 1` → Token 序列 `{1, &&, 1}`；`1 not_eq 0` → `{1, !=, 0}`；`compl 0` → `{~, 0}`（与 `ppexpander.cpp:211-216` 映射表一致）。
- **P-COND-03**：短路中的 Token 消费：`0 && (1/0)`、`1 || (1/0)`、`1 ? 1 : (1/0)` 求值结果分别为 `false`、`true`、`1`，且求值过程中 rhs Token 全部被消费（Cursor 到达条件表达式末尾），除零不报错、不改变结果。

## 6. 数据驱动分支与性能计数清单

- `TestCppPreprocessorInclude::test_repeated_unprotected_boundary_replay`：`direct` 与 `indirect` 两个数据分支原样保留（阶段 0 输出 `(...direct)`、`(...indirect)` 均 PASS）。
- `test_cpp_version_value`（7 个版本值循环）、`test_c_version_value`（5 个版本值循环）、`test_compare_cpp_version`（7 组 `__cplusplus` 宏状态块）循环不变。
- `test_evaluate_constant_expression_1`（约 60 条 `QCOMPARE`）、`test_replace_macros_in_constant_expression_1`（约 25 条 `QVERIFY`）全部未动。
- `test_elifdef` 三组、`test_conditional1_resource` 两组 golden 全部未动。
- 性能计数类断言处理汇总：
  - `PpExpander::argumentPreExpansionCountForTest`（5 组数值）→ P-MACRO-03（步骤 3 接入新计数器并移除旧断言）。
  - `PpTokenizer::materializationCountForTest` → P-MACRO-04（按新架构转化为“非宏查找零临时 QString 分配 + N 单次展开”断言，步骤 2–3 接入后移除旧断言）。
  - Preprocessor 的 `eventCounts(header)` scan/replay/skip 与 Parser 失效/Replay 计数断言为稳定架构行为契约，全部保留不动。

## 7. 阶段 0 完成门禁核对（设计 8.5）

1. 旧用例、数据分支、golden 映射：本文件第 4 节逐项给出；未解释减少数为 0。当前保留中的旧私有接口断言均指定了**已运行通过**的等价右侧槽位或第 5 节固定预期，退役时间点固定为步骤 2/3 对应新组件测试就绪且全量通过后。
2. 所有旧实现可执行的迁移测试和新增生产行为测试在旧实现通过：已在 Qt 5.15.19 Release 静态与 Qt 5.15.19 Debug 动态上分别完成全量构建与全量 CTest 验证（见第 5 项）。
3. 仅新内部结构可执行的用例：第 5 节固定输入、输出 Token、位置、生命周期和错误恢复预期。
4. 测试辅助器自身测试：`TestPreprocessorSnapshot` 10 槽位测试（含故障注入负例）全部通过，`fromLegacyResult`（CppTokenizer）与 `referenceTokenize`（独立参考词法器）相互独立验证，不共享扫描代码。
5. Release、Debug 全量 CTest：本轮审核修正后的最终测试代码均已完成 `all-test-targets` 构建与全量 `ctest --output-on-failure` 并通过——Qt 5.15.19 Release 静态 7/7 通过（总耗时 117.38s，`test-cppparser` 103.75s），Qt 5.15.19 Debug 动态 7/7 通过（总耗时 138.64s，`test-cppparser` 109.18s）。
6. 阶段 0 未修改生产 `.cpp`/`.h`（仅测试文件、测试构建源列表与本设计文档）。
