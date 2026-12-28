# 统一 Token 流设计与现状（步骤 4 后）

本文记录统一 Token 流的当前已实施契约。历史步骤方案与旧接口设想见 `../history/`（步骤 1/2、核心算法与步骤 3 方案已于 2026-12-25 实施并归档）。测试逐槽位映射与步骤 5 退役矩阵见 `unified-token-stream-test-migration.md`。

## 1. 目标与非目标

- 统一预处理主路径一次推进直接从源文件行生成 Token，不生成 `Session.result` 展开文本，也不做完整 TU 的 `CppTokenizer` 二次扫描。
- 生成的 `QStringView` Token 列表只在 Session 生命周期内存在；Parser 在 `internalParse` 内直接消费该列表。只有确需持久保存为 `QString` `TokenList` 的小段 Token 才做文本物化。
- 独立 `CppTokenizer` 永久保留，继续服务编辑器局部片段、补全、`parseTypeText`、Resolver 及 `TestCppTokenizer`。
- Legacy `preprocess()`、`Session.result` 文本路径及 `PpTokenizer`/`PpExpander` 在步骤 5 清理。

## 2. Token 模型与文件边界

`CppTokenizer::TokenKind` 保持 `Identifier..FileEnd`（0–8）原值，没有 `Whitespace` 枚举值。文件边界直接复用 `TokenKind::FileBoundary`：

- `text` 为 `" "`，`leadingSpace` 为空，`atBol == true`。
- `fileName` 为目标文件路径，`pos.line` 为 0-based 目标行：进入子文件（Enter）为 `0`，返回父文件（Return）为父文件 `#include` 起始物理行 + 1。
- 边界 Token 在 `session.tokens` 中占独立下标，作为 `matchIndex` 的跨文件/未配对锚点。

`UnifiedToken` 只有 8 个字段：

| 字段 | 类型 | 含义 |
| --- | --- | --- |
| `kind` | `CppTokenizer::TokenKind` | Token 种类；边界为 `FileBoundary`，宏定义为 `Preprocessor` |
| `text` | `QStringView` | Token 拼写；字面量保留完整原始拼写（含引号、raw string 分隔符） |
| `fileName` | `QString` | Token 所在物理文件（隐式共享拷贝，直接比较字符串，不用整数 fileId 或侧表） |
| `pos` | `SourcePosition` | 源码 0-based 位置（`line`/`ch`） |
| `matchIndex` | `int` | 括号配对下标；无配对为 `-1`；未闭合打开符指向其后第一个边界或末尾 `size()` |
| `leadingSpace` | `QStringView` | 紧邻前导空白（原始行内视图或池内合成空白） |
| `atBol` | `bool` | 是否逻辑行首个 Token（BOL 的 `#` 是 `Operator` 且 `atBol == true`） |
| `noExpand` | `bool` | 宏禁展开标记 |

不含 `logicalLine`、双位置、`boundaryIndex` 侧表索引或 `Directive` payload，也没有 `Layout`、`UnifiedFileBoundary`、`UnifiedDirective`、`fileId`/`IdRegistry` 侧表。

`#define` / `#undef` 直接产出 `kind == Preprocessor` 的 Token，`text` 为 `"#define <name+args> <value>"` / `"#undef <name>"` 形式文本，`pos`/`fileName` 取 `#` 的源码位置，`atBol == true`。Parser 的 `collectPreprocessorStatements` 读取该 Token 文本解析宏名/参数/值并建立 `Preprocessor` Statement。

## 3. Session 所有权与生成流程

`CppPreprocessor::Session` 持有统一 Token 列表及全部 backing 存储：

- `QVector<UnifiedToken> tokens`：唯一的统一 Token 列表。
- `SourceManager tokenPool`：`QChar` 字符 bump arena（`allocate(qsizetype)` 按块 64K `QChar` 递增分配，块地址终身不变，`unique_ptr<QChar[]>` RAII 整体回收；`storeSyntheticText(QStringView)` 直接拷贝到 arena 返回视图），为合成字符串提供零 `QString` 头的稳定字符 backing；没有文件注册表功能。
- `QVector<QStringList> fileContents`：只追加、不覆盖的源文件原始行缓冲池。`openInclude` 在 `UnifiedTokens` 分支把本次读到的 `rawLines` 同时赋给 `parsedFile->buffer` 并追加到 `fileContents`。同名头文件重复包含时旧缓冲不被覆盖或释放，已发出的 `QStringView` 在整个 Session 期间不悬垂。

生成入口为 `bool CppPreprocessor::preprocessUnified(Session &, const QString &fileName)`，返回是否完成且未重启/取消；内部复用 `runGeneration(..., GenerationKind::UnifiedTokens)` 的重启、回放与 Registry 逻辑，直接构造 `UnifiedDirectiveEngine` 推进并写入 `session.tokens`：

1. `UnifiedDirectiveEngine` 为每个打开文件维护帧（持有 `PParsedFile` 与 `UnifiedSourceCursor`）。`UnifiedSourceCursor` 直接在原始行上处理反斜杠拼接、注释跳过、字符串/raw string/UDL、数字、标识符和运算符，按需给出 `text`/`leadingSpace` 视图、`pos` 和 `atBol`。
2. 非指令代码段由 `processCodeRun` 用 `nextToken()` 顺序读取并交给 `UnifiedMacroEngine::expandTokens` 做宏展开（对象/函数宏、参数预展开、`#`/`##`、`__VA_OPT__`、蓝漆/`noExpand`、条件内建 `defined`/`__has_include*`/`__has_builtin` 与 iso646 alternative tokens）。`expandTokens` 的移动语义与替换项池化视图避免逐 token 字符串深拷贝。
3. 展开结果经 `CppCompatibilityFilter` 跳过 `__extension__`、`__attribute__`/`alignas`/`_Pragma(...)` 和属性 `[[...]]`（被跳过 token 的空白合并到下一个可见 Token），直接 append 进 `session.tokens`。
4. `UnifiedDirectiveEngine::appendToken` 在 append 时维护 `{`/`[`/`(` 三个开栈即时配对 `matchIndex`，并记录 `FileBoundary` 下标。`run()` 结束时 `finishTokenPairing()` 把剩余未闭合打开符指向其后第一个 `FileBoundary` 下标（无后续边界则为 `session.tokens.size()`）。没有 `UnifiedTokenBuffer`、`UnifiedTokenBatch` 或 `freeze()`/`mFrozen`。
5. 源文件游标开启 `directiveHeads` 模式后把行首 `#` 与指令名合并为单个 `kind == Preprocessor` 指令头 Token（紧挨时直接切源行 `QStringView`，带空格或反斜杠续行时用 arena `allocate` 直接写字符；宏体词法默认 `directiveHeads = false` 保持原样）；引擎取 `hashToken.text.mid(1)` 作指令名视图，`#ifdef`/`#ifndef`/`undef` 等宏名直接用 Token `text` 视图查 `Session::macroIndex`（`qt_utils/stringviewhashmap.h` 的模板 `FixedQStringViewHashMap<T>`：key 存自持 `QString`、支持 `QString`/`QStringView` 双查询重载的单线程定容开放寻址容器），不再拼接字符串；非活跃分支由 `UnifiedSourceCursor::skipToDirective()` 按行直丢不经 token 化；条件指令维护 `branchResults`/`branchVisibility` 与 include guard 标记；`#include`/`#include_next` 通过 `resolveHeaderPath` 和 `openInclude` 压栈并发出 Enter 边界，`closeCurrentFrame` 关闭文件发出 Return 边界。
6. 文件指令之间不依赖 `session.result`；Unified 模式下 `session.result` 始终为空。

## 4. Parser 接入与最小转换边界

`CppParser::internalParse` 调用 `mPreprocessor->preprocessUnified(session, fileName)`，随后 `cleanStatementsForBatch` 清理旧 Statement，并在 `session` 存活期间直接消费 `session.tokens`：

- 主循环使用 `UnifiedTokenCursor`（定义在 `unifiedtoken.h/.cpp`，直接持有 `const QVector<UnifiedToken>*`，提供 `current`/`peek`/`currentText`/`consume`/`consumeGreater`/`checkpoint`/`restore`/`matchStatus`/`skipToMatch`/`advanceToFileEnd`/`isFileBoundaryToken`），跳过 `FileBoundary`（更新当前文件、occurrence 和 `boundaryAncestors`）和 `Preprocessor` Token。
- `CppSyntaxParser`、`CppDeclarationParser` 直接接收 `UnifiedTokenCursor &`（`currentText()` 返回 `QStringView`，位置字段为 `pos`）。`readConsumedText`/`readBalancedToken`/`normalizeParameterText` 直接拼 Token 的 `text`（`appendToken` 按相邻标识符字符插空格），不读 `sourceLines()`，也没有 `readSourceText`/`isNormalizedSourceText`。
- `CppStatementBuilder` 主路径接收 `const QVector<UnifiedToken>&`；独立 `CppTokenizer` 构造保留给组件测试。`CppExpressionEvaluator` 内部与公开 `CppTokenizer`/`TokenList` 接口不变，仅为小段切片保留 `const CppTokenizer::TokenList&` 入口。
- **仅持久保存的小段 Token 列表转换为自持 `QString` 的 `CppTokenizer::Token`**：
  - `LambdaInfo::returnExpression`（lambda 的 return 表达式片段）：`readLambdaReturnExpression` 只把该片段转成 `TokenList`，供 lambda 返回类型推导求值。
  - `auto`/range-for 初始化式求值：`CppStatementBuilder` 只把 `initializerTokens`/`rangeExpressionTokens` 对应的 `TokenRange` 小段转成局部 `TokenList`（`matchIndex` 重定基到切片内下标），立即交 `CppExpressionEvaluator` 求值，不保存也不转换整个 TU。
- `TokenRange`（`initializerTokens`/`rangeExpressionTokens`）只是本次 `internalParse` 内的下标区间，用于当次 `CppStatementBuilder` 求值，不随 Statement 持久化。
- 独立 `CppTokenizer` 的局部桥接（`parseTypeInfo`、`CppExpressionEvaluator::parseTypeText`、`CppTypeResolver`、`editor.cpp` 片段解析）通过 `toUnifiedTokenViews` 把已有 `TokenList` 包装为零字符串拷贝的 `QStringView` 视图后走同一 `CppDeclarationParser`；`CppTokenCursor` 保持原 `CppTokenizer` 接口供 `TestCppTokenizer` 等独立游标测试使用。
- 测试观察口：`CppParser` 在 `REDPANDA_PARSER_TEST` 下用 `std::shared_ptr<Session>` 保活本次生成 Session，`unifiedTokensForTest()` 零拷贝返回 `const QVector<UnifiedToken>&`，不做测试期全量字符串物化，也不污染生产计时。

## 5. Replay 与失效清理

- 回放命中（`openInclude` 内 `applyReplayOccurrence`）只恢复宏表并标记 `session.processed`/`session.replayedFiles`（含子树 includes），不重新扫描、也不向 `session.tokens` 发出回放子树的代码或边界 Token——与 Legacy 文本回放不重放子树展开文本的口径一致。
- `CppParser::parseFile` 在预处理前的 `invalidateOutsideBoundaryFiles` 及 `internalParse` 期间开启 `mDeferStatementInvalidation`：期间 `invalidateSingleFile` 只记录失效文件、快照旧 `FileInfo` 并清理 Preprocessor 侧 FileInfo/ReplayRecord，不提前删 Statement；用 `finally` 保证复位。
- 生成冻结完成后（主路径无二次扫描，`cleanStatementsForBatch` 在解析前执行）合并 `session.previousFileInfos` 与延迟快照，清理候选为 `mDeferredInvalidationFiles` ∪ `outsideBoundaryFiles` ∪ 本次 `processed` 文件；跳过 `session.replayedFiles` 中的回放文件。`StatementModel::removeDeclarations`/`removeNamespaceDeclarations` 与 `removeStatementsInFile` 的 `preservedFiles` 参数跳过回放文件对应的声明与定义项，保证回放保留的 Statement 不被误删、本次重扫进 `session.tokens` 的文件旧 Statement 被清掉后重建。
- `runGeneration` 的多趟重启在每次重跑前用 `session = Session{}` 重置 `tokens`、`tokenPool`、`fileContents`，重跑最终只保留最后一趟完整生成的 Token 列表。

## 6. 测试与性能口径

- 测试迁移直接比较 Token 输出：快照辅助（`preprocessor_snapshot.h/.cpp`）保留 `fromLegacyResult`、`fromUnifiedBatch(const QVector<UnifiedToken>&)`、`toContractView`、`referenceTokenize`、`expectPreprocessLines`、`compareTokenSnapshots` 等原有名称。`TokenItem` 含 `kind/text/fileName/line/ch/matchIndex/atBol/leadingWhitespace/boundaryKind/boundaryTargetLine`；契约比较视图把边界统一为 `FileBoundary`、`text=" "`，严格比较 Token 的 `kind`/`text`/`matchIndex` 及边界的 `fileName`/`boundaryKind`/`boundaryTargetLine`，不比较虚拟行布局 `LayoutSnapshot`、宏展开虚拟行列或 fileId。
- 步骤 4 零旧槽位退役：`TestCppPreprocessor` 62、`TestCppPreprocessorInclude` 78、`TestPpTokenizer` 2、`TestPpExpander` 27 槽位全部保持并通过；`TestUnifiedTokenModel` 9 槽直接测 `UnifiedToken` 与 `UnifiedTokenCursor` 在生成结果上的配对、边界与游标行为；`TestUnifiedDirectivePipeline` 直接对 `session.tokens` 断言。
- 步骤 4 验证（GCC 15.3 / Qt 5.15 静态 Release，C++17）：`test-cppparser` 19 个套件 0 失败；Release `all-test-targets` + `RedPandaIDE` 构建通过且 CTest 7/7 通过。标准库 Parse profile 的 `STDLIB_TEST_STATEMENTS` 保持 `61321`。
- 同机安静环境正反交替 A/B（与 `fa6ac80b` Legacy 二进制同场景比较 7 对）：早期提交上 `completeParseMs` 中位约 `1047ms`；后续在指令头合并、字符 arena、`QStringViewHashMap` 宏查找与非活跃行直丢后，分段连测（Legacy 段与新版段各 2 次热身 + 7 次实测）新版 `completeParseMs` 中位为 `868ms`（区间 862–885ms，同批 Legacy 中位 `972ms`）。统一流在 `UnifiedSourceCursor` 返回内部缓冲 `const UnifiedToken*`、宏帧直接持稳定 `UnifiedToken` 数组裸指针（去掉 `Item` 包装、输入二次拷贝和合成 EOL 项）后，`preprocess` 新版分段连测中位约 `299ms`（Legacy `preprocess` 单段约 `293ms`，另有 `tokenize` 二次扫描），`tokenize` 为 0，总 `completeParseMs` 中位约 `963ms`（同批 Legacy `1047ms`）；`parseDeclarations` 中位 `426.5ms`（Legacy `441.2ms`），`buildStatements` 中位 `168.7ms`（Legacy `169.5ms`）。
