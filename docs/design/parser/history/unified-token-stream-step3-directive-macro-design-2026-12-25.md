> 实施完成并归档：2026-12-25。当前统一 Token 流现状设计以 `../proposals/unified-token-stream-design.md` 为准。

# 统一 Token 流步骤 3：Directive/MacroEngine 与完整 TokenBatch 生成

状态：已实现（步骤 3）。步骤 1/2 已实现；本文固定步骤 3 的公开接口、算法、兼容口径和测试落点。总体约束见 `unified-token-stream-design.md`，算法不变量见 `unified-token-stream-core-algorithms.md`，固定 P-BUF/P-MACRO/P-COND 预期见 `unified-token-stream-test-migration.md`。

## 1. 目标、非目标与命名

### 1.1 目标

1. 在现有 `CppPreprocessor` 中增加统一 Token 生成入口，交付 DirectiveEngine、MacroEngine、条件求值、include/Replay、兼容过滤和冻结 Batch。
2. 新旧生成路径暂时并存，但共享同一个 Session、Define/PDefine、Registry、include/Replay 元数据和 scan/replay/skip/invalidate 计数；CppParser 到步骤 4 才切换。
3. 最终 Buffer 只含普通代码 Token、结构化 Define/Undef Directive 和 Whitespace 文件边界；完整布局由轻量侧表表达。
4. 先落地全部新组件测试和旧场景等价映射，再实现；步骤 3 不半成品切换旧 `preprocess` 测试或 CppParser。

### 1.2 非目标

- 不改 `CppParser::internalParse()` 的旧调用链，不删除 `Session.result`，不让独立 CppTokenizer 退出主路径。
- 不实现 `materializeTokenList`、`spellTokensForDisplay` 或 `TokenSequence`；只固定步骤 4 所需的只读数据入口。
- 不删除 PpTokenizer/PpExpander 生产文件；步骤 5 复核生产消费者后删除。
- 不修正已知 `__FILE__`、`__LINE__`、标准空白折叠、完整 C/C++ 整数类型规则等独立语义问题。
- 不引入 IdentifierPool、第二套 Registry/Replay、全量 expanded QStringList、错误码框架或新的运行时开关。

### 1.3 唯一命名

| 名字 | 职责 |
| --- | --- |
| `CppPreprocessor::generateUnifiedBatch()` | 步骤 3 新增、步骤 4 直接复用的生成入口 |
| `CppPreprocessor::runGeneration()` | Legacy/Unified 共用的 Replay 整体重启驱动 |
| `UnifiedDirectiveEngine` | 指令、条件栈、include 帧、边界、布局和 Batch 生成 |
| `UnifiedMacroEngine` | Define 编译、宏事件泵、参数、替换、字符串化、粘贴和条件 Token 预处理 |
| `UnifiedConditionEvaluator` | 与旧 PpConditionEvaluator 等价的整数/字符条件求值 |
| `UnifiedReplacementEntry` | Define 自持的 Text/Argument/VarOpt replacement 项 |
| `UnifiedDirective` | 最终 Buffer 可观察的 Define/Undef 结构化 payload |
| `UnifiedLayoutLine` | Code/Blank/Boundary/Directive 行布局侧表 |
| `CppCompatibilityFilter` | UnifiedDirectiveEngine 内部的最终代码 Token 过滤器，不另建生产文件 |
| `UnifiedHeaderName` / `readHeaderNameOperand()` | 直接和宏展开 include/has_include 共用的唯一 header-name 读取器 |

`Define/PDefine` 是唯一宏身份。步骤 1 的极简 `UnifiedDefine` 在步骤 3 删除，不与 Define 并存，也不建立转换表。

## 2. 已核实现状与证据

### 2.1 新模型实际接口

- `UnifiedToken` 当前没有 Directive 字段；边界使用 `boundaryIndex`：`RedPandaIDE/src/parser/unifiedtoken.h:42-62`。
- `UnifiedTokenBatch` 当前只拥有 SourceManager 和 Buffer，freeze 委托 Buffer：`RedPandaIDE/src/parser/unifiedtokenbuffer.h:55-72`、`unifiedtokenbuffer.cpp:191-199`。
- Buffer append 时配对，freeze 将未配对打开符连到后续边界或 EOF：`RedPandaIDE/src/parser/unifiedtokenbuffer.cpp:21-55,57-118`。因此兼容过滤必须发生在 append 之前。
- SourceCursor 已提供 `nextToken/peekToken/position/lineLayouts`，# 仍是普通 Operator：`RedPandaIDE/src/parser/unifiedsourcecursor.h:28-49`。它保留每个文件独立的逻辑行和物理行布局，不包含 include 栈。

### 2.2 旧宏与 Replay

- 旧 `Define` 同时持有规范 `name/args/value/filename/hardCoded` 和 PpToken 编译字段：`RedPandaIDE/src/parser/parserutils.h:49-64`。`addDefineByParts()` 是源码/硬 Define 的共同创建点：`RedPandaIDE/src/parser/cpppreprocessor.cpp:635-677`。
- `Session.defines`、硬 Define 和 ReplayOccurrence 都使用同一 PDefine：`RedPandaIDE/src/parser/cpppreprocessor.h:133-154,296-300`、`parserutils.h:592-627`。Replay 恢复直接插回这些 PDefine：`RedPandaIDE/src/parser/cpppreprocessor.cpp:1395-1411`。
- Replay 校验、occurrence、boundaryPrefix 和整体重启集中在 `preprocess()/openInclude()`：`RedPandaIDE/src/parser/cpppreprocessor.cpp:749-806,1198-1233`。
- Replay 命中在 `:1230-1232` 返回；Enter 文本直到 `:1322-1328` 才生成，栈帧在 `:1316` 才压入。因此命中没有 Enter，也不会执行 `closeInclude()` 产生 Return。这与统一流“不重放子树边界”一致，不是新语义。
- 旧 CppParser 仍调用 `preprocess`、扫描 `session.result`，再消费 previousFileInfos/boundaryAncestors：`RedPandaIDE/src/parser/cppparser.cpp:107-138`。

### 2.3 指令、include 与过滤

- Legacy include 只在操作数不是 `<` 或 `"` 开头时先宏展开，再调用 `getHeaderFilename()`：`RedPandaIDE/src/parser/cpppreprocessor.cpp:879-908`。include_next 从当前目录之后的路径继续搜索。
- `getHeaderFilename()` 找第一个 `<...>`，否则找第一个 `"..."`，并复用本地/系统搜索：`RedPandaIDE/src/parser/parserutils.cpp:512-539`。
- 源码 Define 的 value 经 `removeGCCAttributes()`：无条件移除 `__attribute__` 名字本身；其后跳过空白，若有 `(` 再移除完整平衡括号，否则仅名字被移除。它不等同于最终 CppTokenizer 过滤：`RedPandaIDE/src/parser/cpppreprocessor.cpp:680-726,1071-1120`，精确分支见 `:1096-1120`。
- 独立 CppTokenizer 对 `[[` 调 `skipAttribute()`；对 `__extension__` 无条件跳过；对 `__attribute__/__attribute/alignas/_Pragma` 只有后随 `(` 才跳过平衡括号：`RedPandaIDE/src/parser/cpptokenizer.cpp:176-220,298-336`。

### 2.4 条件求值

- 旧条件 Token 预处理顺序为 defined、has_include、has_include_next、has_builtin、Clang 零值内建、alternative tokens，然后才查普通宏：`RedPandaIDE/src/parser/ppexpander.cpp:179-232`。
- `supportsConditionBuiltin()`：GCC/Clang 支持 `__has_builtin`、`__has_include`、`__has_include_next`；仅 Clang 支持 `__has_feature`、`__building_module`：`RedPandaIDE/src/parser/ppexpander.cpp:549-560`。
- `__has_builtin` 的名字表在 `ppexpander.cpp:663-677`：Clang 15 项，GCC 3 项，本文第 8 节完整列出。
- 旧整数求值不是完整 C++ 类型系统：所有结果存 qlonglong；无后缀用 toInt，U/UL/ULL/L/LL 分别走旧转换；除零/模零得到 0：`RedPandaIDE/src/parser/cpppreprocessor.cpp:105-138,215-247`。
- 字符转义和多字符字符常量按 `parseCharacter()` 左移 8 位累积，`\n` 为 10：`:140-170`。
- 短路仍解析并消费 rhs，只以 `evaluate=false` 抑制运算：`:387-430`。

## 3. 唯一选定架构：CppPreprocessor 内并行入口、共享状态

### 3.1 生成入口

`cpppreprocessor.h` 增加前置声明和以下私有接口；CppParser 已是 friend，新测试类按需增加 friend，不把 Session 变成新的公开 API：

```cpp
enum class GenerationKind {
    LegacyText,
    UnifiedTokens
};

std::unique_ptr<UnifiedTokenBatch> generateUnifiedBatch(
        Session &session, const QString &fileName);
void runGeneration(Session &session, const QString &fileName,
                   GenerationKind kind,
                   std::unique_ptr<UnifiedTokenBatch> *unifiedOutput);
void generateUnifiedBuffer(Session &session);
```

现有接口保持：

```cpp
void preprocess(Session &session, const QString &fileName); // body delegates to runGeneration
```

`unifieddirectiveengine.h` 的公开驱动面如下，CppPreprocessor 声明它为 friend：

```cpp
class UnifiedDirectiveEngine {
public:
    UnifiedDirectiveEngine(CppPreprocessor &owner,
                           CppPreprocessor::Session &session,
                           UnifiedTokenBatch &batch);
    void run();
};
```

`generateUnifiedBuffer()` 构造该对象并 run。Root openInclude 已由 driver 完成，run 从 includeStack 初始化根帧；子 include 由 engine 调 openInclude 后以栈深度判断是否真正扫描，不让 openInclude 反向依赖 engine。

`generateUnifiedBatch()` 的约定：

1. 使用调用者传入的同一个 Session；返回该轮最终冻结 Batch，停止时返回 nullptr。
2. Replay 重启时先 `unifiedOutput.reset()`，再创建新 Batch；被丢弃轮次绝不返回，也不触碰 Statement。
3. `session.defines/previousFileInfos/boundaryAncestors/processed/occurrenceCounts` 与 Legacy 含义一致。
4. Session 增加：

```cpp
GenerationKind generationKind = GenerationKind::LegacyText;
UnifiedTokenBatch *unifiedBatch = nullptr; // non-owning, valid during one pass
QSet<QString> replayedFiles;
```

5. `replayedFiles` 在 applyReplayOccurrence 时记录 replay root 及 occurrence includes；普通 processed 含义不变。步骤 4 用它防止误清理未重放 Statement。
6. `mHardDefines/mParsingOptions/mIncludePathList/mOnGetFileStream/mOnGetFileVersion/mRegistry` 全部直接使用现有成员。C/C++、C++23 和 compilerType 不从测试另传一套配置；测试仍用 `setLanguage()`、`addHardDefineByLine()` 和现有硬 Define 更新规则。

### 3.2 一个 generation driver，严格隔离 Legacy 文本副作用

把当前 `preprocess():749-806` 的外层流程原样提取到 `runGeneration()`：保存 previousRecords/previousRootRecords、每轮保留 previousFileInfos、恢复硬 Define、失效检查、openInclude、处理 Buffer、occurrence 数量复核、整体重启。Legacy 与 Unified 不允许各写一份 Replay driver。每轮 `session = Session{}` 后必须重设 generationKind；Unified 每轮另建空 Batch，`session.result` 保持默认空列表。

`openInclude()/closeInclude()` 仍是唯一 include 元数据实现，但**元数据与 Legacy 文本输出分区**：

共用且两条路径都执行：

- guard/once、FileInfo、directIncludes/includes、includeStack、processed、ContentVersion、文件版本/时间戳；
- occurrence、boundaryAncestor、boundaryPrefix、previousReplayRecords、Replay 校验/恢复和 restartRequested；
- scan/replay/skip/invalidate 计数；
- `session.fileName/currentFileInfo`、includeStack 分支元数据以及 close 时 `boundaryAncestors` 追加；
- `fileJustOpenned`：openInclude 在两条路径都置 true。Legacy 仍由 handlePreprocessor 在处理首条非 include/pragma/undef 指令后清除；Unified 由 UnifiedDirectiveEngine 在帧内处理完同类首条指令后清除，清除时机同义。两条路径都以它驱动 guardBranchDepth/includeGuardToken 识别及 insideActiveGuard 判断；
- 原始 QStringList 读取。Legacy 随后 combine/comment；Unified 直接把原始行加入 Batch SourceManager。

`ParsedFile` 增加 `SourceFileId sourceFileId = InvalidSourceFileId` 和 `int occurrenceIndex = 0`。其 buffer 可作为本轮 fileCache 的原始/清理后行存储，但 Unified 不设置或使用 `session.buffer`。openInclude 私有签名改为 `openInclude(Session &, QString fileName, int unifiedIncludeStartLine = -1)`；Legacy 不传新参数，Unified 非 root include 传指令起始物理行。

`openInclude()` 中仅 LegacyText 执行：

1. `session.index = parsedFile->index`、`session.buffer = parsedFile->buffer`；Unified 帧只读 SourceFile lines，不读这两个字段。
2. 父文件 include 行记录使用 `innerMostFile->index = session.index`。Unified 改为由 DirectiveEngine 把指令起始物理行作为 openInclude 参数传入，并写入同一个 `ParsedFile::index`；它是 Return targetLine 元数据，不是 Unified 扫描游标。
3. `includeLine` 构造、root `session.result.append(includeLine)`、子文件 `session.result[session.preProcIndex] = includeLine`。
4. 子文件 `session.index = -1`。Unified 不使用该 Legacy “返回后再 +1” 的语义，禁止执行。

`closeInclude()` 中仅 LegacyText 执行：

1. `session.index = parsedFile->index + 1` 和 `session.buffer = parsedFile->buffer`；Unified 父帧直接恢复自己的 SourceCursor/peeked Token。
2. `session.result.append("#include parent:N")` Return 文本。

close 的 includeStack pop、branchResults 恢复、currentFileInfo、ReplayOccurrence includes/condition、guard/fileCache/branchVisibility 和 `boundaryAncestors` 追加仍为共用元数据。Unified Return Whitespace 仅由 DirectiveEngine 写入 Batch。

`preProcIndex` 只属于 Legacy：它仅由 `getNextPreprocessor():855` 推进，并被 Legacy handleDefine/Undefine 的 result 写入使用。Unified 不调用 getNextPreprocessor 或这些文本 handler，改为结构化 Directive emit，故不得读取/写入 preProcIndex。全仓引用还确认 `session.index/buffer` 的其它用途均在 `preprocessBuffer/skipToPreprocessor/getNextPreprocessor` Legacy 循环；Unified 不调用该循环。

因此 Unified root、嵌套 include、Replay 命中和任意整体重启期间，`session.result` 必须始终为空；Legacy 上述分支保持原语句和顺序，现有 62/78 槽位用于逐字节回归。

## 4. Define 与 replacement 编译

### 4.1 扩展旧 Define，删除 UnifiedDefine

`unifiedtoken.h` 删除极简 UnifiedDefine，新增：

```cpp
struct UnifiedReplacementEntry {
    enum class Kind { Text, Argument, VarOptBegin, VarOptEnd };
    Kind kind = Kind::Text;
    UnifiedToken token;                 // Text only
    int argumentIndex = -1;             // Argument only
    bool stringize = false;
    bool pasteBefore = false;
    bool pasteAfter = false;
    QStringView whitespaceBefore;        // Argument exact whitespace
};
using UnifiedReplacementList = QVector<UnifiedReplacementEntry>;
```

`parserutils.h` 的 Define 增加：

```cpp
UnifiedReplacementList unifiedReplacement;
SourcePosition sourcePosition;
```

其余旧字段在步骤 3 保留。`addDefineByParts()` 增加带默认值的 SourcePosition 参数以兼容现有调用；Legacy/Unified 的源码 handleDefine 都传指令实际起点，硬 Define 保持无效位置。`valueTokens/replacementList` 只供旧 PpExpander，步骤 5 删除；`name/args/value/filename/hardCoded/paramNames/unifiedReplacement` 是共享宏定义。没有第二份 DefineMap。

所有权不变量：

- `Define::value` 是不可变 replacement 原文，Define 自持。
- unified Text token 的 spelling/leadingWhitespace 和 Argument whitespaceBefore 都是指向该 value 的 QStringView；编译完成后禁止修改 value。
- Define 被 ReplayRecord 持有时可跨 Session 存活，不引用旧 SourceManager。
- 展开 Token 可引用 Define value；字符串化、粘贴等合成文本由当前 Batch SourceManager 持有。
- Define 中不得持久保存旧 Session SourceFileId。`filename/sourcePosition` 是持久来源；当前 Batch 若载入该路径可重建 spellingLocation，否则 spelling fileId 为 Invalid，effective location 始终取当前最外层调用点。

步骤 1 `test_source_and_define_text_ownership` 改为 `test_source_text_ownership`，只保留 SourceManager 断言；原 Define 跨 Session 场景迁移到 `TestUnifiedMacroEngine::test_lookup_counts_and_define_lifetime`，并由 Pipeline 的 `test_replay_into_fresh_session` 再验证，不断言减少。

### 4.2 编译接口

```cpp
class UnifiedMacroEngine {
public:
    using DefineLookup = std::function<PDefine(QStringView)>;
    using HasIncludeOperand = std::function<bool(const QVector<UnifiedToken> &, bool)>;

    UnifiedMacroEngine(SourceManager &syntheticTexts, DefineLookup lookup);

    static QStringList splitParameterCells(const QVector<UnifiedToken> &tokens);
    static void compileDefine(const PDefine &define);

    QVector<UnifiedToken> expandTokens(const QVector<UnifiedToken> &tokens);
    QVector<UnifiedToken> expandConditionTokens(const QVector<UnifiedToken> &tokens);

    void setCompilerType(CppCompilerType type);
    void setHasIncludeHandler(const HasIncludeOperand &handler);
};

class UnifiedConditionTokenCursor {
public:
    UnifiedConditionTokenCursor(UnifiedMacroEngine &engine,
                                QVector<UnifiedToken> input);
    std::optional<UnifiedToken> next();
    bool atEnd() const;
};
```

`UnifiedConditionTokenCursor` 持有指令操作数 input，按需从 MacroEngine 取展开 Token，不生成完整 expanded 输出容器。

`unifiedconditionevaluator.h`：

```cpp
class UnifiedConditionEvaluator {
public:
    explicit UnifiedConditionEvaluator(UnifiedConditionTokenCursor &input);
    bool evaluate(qlonglong &result);
    bool atEnd() const;

    static bool supportsConditionBuiltin(CppCompilerType type,
                                         QStringView name);
    static bool supportsBuiltinName(CppCompilerType type,
                                    QStringView name);
};
```

旧 PpExpander 的同名 supports 包装可委托这两个静态函数，行为不变；步骤 5 删除旧包装。

生产事件泵另提供内部 `next()/peek()/pushContext()`，SourceCursor 输入和临时 replacement context 共用；上述 QVector 入口是旧公开 expandTokens 的等价能力，也供单元测试和隔离参数展开使用。

`addDefineByParts()` 在旧编译后调用 `compileDefine(define)`。硬 Define、源码 Define、重定义和 Replay 恢复因而天然具有同一 unifiedReplacement。

### 4.3 参数与 replacement 算法

1. `splitParameterCells()` 只对深度 0 逗号切分；`({[` 增加深度，`)}]` 减少，尖括号不计深度。单元按原 Token spelling/ws 重建后 trim，完整保留 P-MACRO-01 八项结果。
2. Define 编译器从指令 Token 直接识别名字和函数宏括号；无空白 `NAME(` 才是 fun-like，`args` 继续保存旧括号文本以维持 signatureOfDefine。
3. replacement 扫描复用 SourceCursor 词法规则，但最终 view 重映射到 Define::value，不保留临时 SourceManager。
4. 参数名映射 argumentIndex；`__VA_ARGS__` 映射 `...` 单元。
5. `#` 暂存 stringize 及其前空白；`##` 设置相邻 paste 标志；前导/末尾 `##` 按旧退化行为处理。
6. `__VA_OPT__` 用与旧 compileReplacementList 相同的深度状态输出 Begin/End，嵌套括号不进入 replacement 外壳。
7. 普通 Token 一项一个 Text，保证标识符可重扫；精确空白保留。
8. 不再对 unifiedReplacement 调 CppCompatibilityFilter。`value` 已继承旧清理：无条件移除 `__attribute__` 名字，后随 `(` 时再移除平衡括号；`[[...]]/alignas/_Pragma` 等不得被额外清理。

## 5. MacroEngine 事件泵与兼容算法

### 5.1 Context 与 NoExpand

内部 Context 固定为：

```text
kind: DefineReplacement / RawArgument / ExpandedArgument / Substitution / PushBack
Define identity (nullable)
tokens or token range + current index
pop floor for nested expansion
```

- Session 活动状态为 `QHash<const Define *, int>`，不是扫描 paintedName。
- 进入 Define context 增计数，退出减计数；活动 Define 的标识符原样输出且 noExpand=true。
- noExpand 在 push-back、参数预展开和 substitution 重扫中保留；不得污染另一独立调用的同名 Token。
- 子泵记录 popFloor，外层活动 Define 状态继续生效。

### 5.2 函数宏调用与参数

1. 读取宏名后不展开中间 Token，允许空白/物理换行寻找 `(`。
2. 非 `(` 时输出宏名并按原顺序 push back；遇 BOL Directive、文件边界或 EOF 同样恢复。
3. 参数仅按圆括号深度 1 的逗号切分；花括号、方括号和尖括号不改变逗号规则，完整保留 `SECOND({1,2}) -> 2}` 等旧行为。
4. variadic 合并剩余单元并在单元间补逗号；空参数与缺参数分开。
5. 参数个数不匹配或不完整调用不生成半个 substitution，按旧可观察结果保留宏名和已收集序列。
6. 多行有效调用的普通 Token 间换行沿用旧 `collectArgs():364-375`：物理 EOL 只设置一次 pending joinWs；下一 Token 若 leadingWhitespace 为空则补一个空格，已有空白则原样保留，连续 EOL 不累计多个 joinWs。调用起始 logicalLine 给全部展开 Token，后续物理行在布局中预留占位。
7. 旧 PpTokenizer 把多行 raw 分成 fragment，上述 EOL 规则同样作用于 raw 内部。因此步骤 3 在**宏实参收集时**把单 Token raw spelling 中每个连续 `\n` 段规范化为一个空格，形成 Define/Session 自持的新 StringLiteral spelling；不是保留 Token 内换行，也不是每个换行各补一个空格。原始换行数仍用于物理行消费和布局占位，字符串化/普通替换/粘贴统一消费规范化后的 raw argument Token。
8. 宏调用之外的 SourceCursor raw Token 完全不做上述规范化，仍保留原始 `\n` 和精确拼写。这样宏内行为与旧 fragment + collectArgs 一致，宏外行为继续满足字面量原值契约。

### 5.3 替换、字符串化和粘贴

- 每参数状态为 Raw/Expanding/Expanded；stringize 或 paste 邻接使用 raw，普通位置首次使用时预展开，空参数普通位置也执行一次。
- 首 Token 空白由 replacement 位置覆盖，不修改缓存 Expanded。
- 空 replacement/空参数把 pending whitespace 传给下一可见 Token。
- 字符串化直接拼接已按上述调用规则收集的 raw argument Token 的 whitespaceBefore + spelling，保持双空格和注释分隔空格；宏实参内多行 raw 使用规范化后的单空格片段分隔。反斜杠与双引号前加反斜杠，结果是一个完整 StringLiteral。
- `##` 左到右拼接 spelling，再用 SourceCursor 同一词法规则重扫。必须恰好一个 Token 才采用其 kind/spelling。
- **无效粘贴的现有恢复已核实**：旧 `mergeTokens():509-529` 将合并文本作为 opaque Punct。统一步骤 3 固定为 `kind=Operator、spelling=合并文本`，不伪造成合法 Identifier，也不新增诊断框架。
- GNU `, ## __VA_ARGS__` 空 variadic 删除逗号，非空保留逗号并以空格分隔；`__VA_OPT__` 空 variadic 跳过完整嵌套范围。

## 6. 指令界定与 header-name

### 6.1 指令收集，无 SourceCursor 扩展

不为步骤 3 修改 SourceCursor。UnifiedDirectiveEngine 对每个文件帧持有独立 SourceCursor：

1. 普通代码由 MacroEngine 展开；若下一源码 Token 是 `Operator("#") && atBol`，交回 DirectiveEngine。
2. 记录 # 的 logicalLine，读取指令名；`peekToken()` 的 logicalLine 相同则继续消费，否则指令结束，peeked Token 留给后续代码。
3. 反斜杠拼接的 define/include 全部操作数保持同一 logicalLine；跨未拼接块注释后的 Token 是下一逻辑行，不错误并入指令。
4. 父 SourceCursor 在 include 时保留于父帧，包括可能的 peeked Token；返回子文件后继续使用，无需 checkpoint 或重扫，也不需要从 Return targetLine 推导位置。
5. 非活动分支仍用同一 SourceCursor 逐 Token 跳过，仅处理 BOL 指令和条件栈；不做宏展开，不让函数宏调用跨指令吞 Token。

### 6.2 唯一 header-name 读取器

```cpp
struct UnifiedHeaderName {
    QString fileName; // without delimiters
    bool angle = false;
};

std::optional<UnifiedHeaderName> readHeaderNameOperand(
        const QVector<UnifiedToken> &operand);
```

生产内部对 Token range 使用同一模板实现，QVector 入口供测试。算法：

- 忽略操作数两端空白；先找第一个 `<`，按 Token 顺序拼接 spelling 和 Token 间 leadingWhitespace，直到第一个 `>`；保留 `<my dir/x.h>` 内部空格、斜杠和点。
- 没有 `<` 时找第一个普通双引号 StringLiteral，取其第一个开引号与紧随闭引号之间的完整文本；UDL 或后续 Token 不改变该闭引号位置。
- 这不是 `spellTokensForDisplay()`：不插入规范化空白、不用于 Parser 语义，只按 include 语法读取操作数。
- 直接 `<`/普通 `"..."` 操作数不先宏展开；其它形式先经 MacroEngine 展开，再调用同一个 readHeaderNameOperand。
- 解析得到 `fileName/angle` 后沿用现有本地/系统搜索和 include_next 路径切片。`__has_include*` 使用完全相同的展开、读取和搜索函数。

因此没有“这里拼 Token、那里截 SourceFile 原文”的双机制，也无需为 header-name 增加 SourceCursor 测试；步骤 3 在 Pipeline 测试直接覆盖空格 header、宏操作数和续行恢复。

## 7. 结构化 Directive、过滤、边界与布局

### 7.1 Directive payload 与 Batch 扩展

`UnifiedToken` 增加 `int directiveIndex = -1`。新增：

```cpp
struct UnifiedDirective {
    enum class Kind { Define, Undef };
    Kind kind = Kind::Define;
    QString name;
    QString args;
    QString value;
    QString displayText; // exact observable legacy directive line
    UnifiedSourceLocation sourceLocation;
    int sourceEndCh = -1;
};

enum class UnifiedLayoutKind { Code, Blank, Boundary, Directive };
struct UnifiedLayoutLine {
    UnifiedLayoutKind kind = UnifiedLayoutKind::Blank;
    int payloadIndex = -1; // boundaryIndex or directiveIndex
    QStringView trailingWhitespace;
};

class UnifiedTokenBatch {
public:
    const QVector<UnifiedDirective> &directives() const;
    const QVector<UnifiedLayoutLine> &layoutLines() const;
private:
    friend class UnifiedDirectiveEngine;
    int appendDirective(UnifiedToken token, UnifiedDirective directive);
    int appendLayoutLine(const UnifiedLayoutLine &line);
    void patchLayoutLine(int index, const UnifiedLayoutLine &line);
    QVector<UnifiedDirective> mDirectives;
    QVector<UnifiedLayoutLine> mLayoutLines;
};
```

`appendDirective()` 先设置 token.directiveIndex，再调用 Buffer append；Batch::freeze 后这些容器与 Buffer 同样只读。上述新增成员与既有 sources/buffer 成员并存，这里只列步骤 3 增量。

`UnifiedTokenBatch` 增加只读 `directives()`、`layoutLines()`，以及仅 UnifiedDirectiveEngine 可调的 append/patch 私有方法。Define/Undef Token：

- `kind=Preprocessor`，spelling 指向 displayText，directiveIndex 指向 Batch payload。
- Define payload 的 name/args/value 与 Define 同步，但 displayText 保留旧 `#define ` + 指令操作数原文；Define 中 GCC attribute 清理只影响 value，不改 displayText。
- Undef displayText 为 `#undef ` + trim 后名字。
- if/elif/else/endif/include/pragma 不作为额外 Preprocessor Token 混入 golden；其行布局为 Blank，实际 include 由 Boundary 替代。

### 7.2 CppCompatibilityFilter

过滤器位于 MacroEngine 输出与 `UnifiedTokenBuffer::append()` 之间：

1. 普通代码 Token 进入 pending filter 队列，Directive/Boundary 不经过滤器。
2. `[[` 深度计数跳过到配平 `]]`，字符串/字符 Token 原子跳过；未闭合到 EOF。
3. 独立 `__extension__` 无条件跳过。
4. `__attribute__/__attribute/alignas/_Pragma` 仅当下一个有效 Token 为 `(` 时跳过名字及完整平衡括号；否则保留名字。
5. 被过滤 Token 从不 append，因此不参与 matchIndex。
6. 过滤段首个 leadingWhitespace/atBol 暂存，传给下一个可见 Token；跨行布局仍由 LayoutLine 保留。若过滤段在 EOF，pending 只进入最后 trailing，不伪造 Token。

### 7.3 边界与 occurrence

- Root Enter：Batch/layout 第一个条目，targetLine=0，occurrence=0，ancestor 按旧 root boundary 规则。
- 实际子文件 Enter：替换 include 指令行的 Blank 占位，不额外增加行；targetLine=0，带子文件 occurrenceIndex 和 boundaryAncestor。
- Return：追加新 Boundary layout 行，targetFileId=父文件，targetLine=父 include 逻辑指令**起始物理行+1**，occurrence=父帧 occurrenceIndex。
- 父 SourceCursor 已消费完整逻辑指令，续行之后的代码保留实际物理行；Return targetLine 不用于推进 Cursor。
- Replay 命中：include 行保持 Blank，applyReplayOccurrence 恢复宏和 processed/replayedFiles，不发 Enter/Return、不压帧。
- Header guard/once/depth skip 与旧相同，include 行 Blank，skip 计数增加。

### 7.4 布局生成、逐字重建与契约占位

每文件帧保存 local logicalLine → 全局 layout index 映射：

1. 全局 LayoutLine 下标就是输出 logicalLine。首次接触某物理逻辑行时按序补建条目，并将普通 Token 的 logicalLine 重设为该 Token **起始片段所在的全局布局行**。
2. Code/Blank 是冻结前可修正的布局类别：非活动行、普通指令占位和被多行宏调用吞掉的后续行先保留 Blank 占位，但**Blank 只表示尚未被输出 Token 片段占据**。若多行 Token 片段落在吞行位置，该行最终类别为 Code。最终渲染优先级固定为：有输出片段行 > Directive 行 > Boundary 行 > Blank 占位。
3. Define/Undef 为 Directive，文本来自 displayText；Boundary 为 Boundary，契约文本固定为 `""`。Root Enter 为布局 0，子 Enter 替换 include 占位，Return 追加，故 Boundary 布局顺序与 Buffer 边界 Token/侧表顺序一致。
4. 多行 Token 的每个 `\n` 消耗下一个连续布局行；这些行在生成时必须已经按物理行/宏吞行规则保留，不得在 raw 片段内部插入额外 Boundary 或 Directive。片段占据后允许把原 Blank 占位改归类为 Code。
5. SourceCursor trailingWhitespace patch 到对应布局行。布局额外存储为 O(行数)，不保存完整 expanded QStringList。

`fromUnifiedBatch(batch)` 使用以下确定性重建，而不是只拼首 Token 空白：

```text
lines = QStringList(layoutLines.size(), "")
occupied = bool array(layoutLines.size(), false)
row = -1

for token in Buffer order:
    if token is Whitespace or Preprocessor:
        continue

    logicalStart = layoutRowForLogicalLine(token.logicalLine)
    row = (row < 0) ? logicalStart : max(row, logicalStart)
    // row never decreases and never returns to overwrite an earlier fragment row.

    lines[row] += token.leadingWhitespace
    fragments = token.spelling split by '\n', preserving empty fragments
    for fragmentIndex in 0 .. fragments.count()-1:
        if fragmentIndex > 0:
            row = max(row + 1, logicalStart + fragmentIndex)
        assert 0 <= row < layoutLines.size()
        occupied[row] = true
        lines[row] += fragments[fragmentIndex]

// Freeze-time classification; no kind == Code assumption is made while writing.
for each layout row i:
    if occupied[i]:
        layout[i].kind = Code
    else if row i has a Directive payload:
        layout[i].kind = Directive
        lines[i] = directives[payloadIndex].displayText
    else if row i has a Boundary payload:
        layout[i].kind = Boundary
        lines[i] = ""
    else:
        layout[i].kind = Blank
        lines[i] = ""

    if layout[i].kind == Code or layout[i].kind == Blank:
        lines[i] += layout[i].trailingWhitespace
```

`layoutRowForLogicalLine()` 返回该 logicalLine 预留的首个布局行；所有 Token 片段按 Buffer 顺序以 `row = max(row, logicalStart)`、换片段时 `row = max(row+1, logicalStart+fragmentIndex)` 前进，**行号单调不减，绝不回退覆盖已写片段行**。

因此**每个** Token 都贡献 leadingWhitespace + spelling。多行 raw `R"(multi\nline)"` 的首片段连同 Token leading 放入起始行，末片段放入下一布局行并最终归类为 Code；后续 Token 若属于新的 physical logicalLine，就从 `layoutRowForLogicalLine(token.logicalLine)` 与当前行的较大者继续，若宏展开 Token 与前一多行 Token 共享同一 logicalLine，则从当前末片段行继续。中间行和末行的 trailingWhitespace 都只在全部 Token 处理完后各追加一次。

`LayoutSnapshot.lines` 直接采用上述 lines。`toContractView` 的 Layout 规则固定且幂等：

- Legacy 每个 `#include <path>:N` 边界行统一替换为空串 `""`；新 fromUnifiedBatch 的 Boundary 行本来就是 `""`。
- 非边界行不做 trim、空白规范化或 raw 重排，Code/Directive/Blank 文本逐字比较。
- 已知 SourceCursor 尾部空白位置契约（步骤 3 复审明确记录）：`UnifiedLayoutLine.trailingWhitespace` 取自 SourceCursor `lineLayouts()` 在实际离开该物理行时延迟提交（flush）的尾部空白。对于被拼接吞掉的物理行（例如含双反斜杠行尾拼接的字符串续行上再跟多行块注释），SourceCursor 按自身物理行规则把延迟空白 flush 到离开的物理行；Legacy `result` 则先 `combineLinesEndingWithBackslash` 再 `replaceCommentsBySpaceChar`，把注释分隔空格放到合并后的逻辑行尾。因此两条路径在这些纯注释/拼接吞行的**行尾空白所在行**可能相差空格位置，而普通代码行、指令行与无空格空白行逐字一致；`toContractView` 自身不为此做任何 trim（上述非边界行逐字规则保持不变）。相应地，`test_existing_golden_matrix` 对 `preprocessor-backslashes-1` 在测试侧额外比较去行尾空白的非空内容行序列、完整非边界 Token 流、边界行/Token 数量以及关键代码行与 `PUTS` 的 `displayText`；其余矩阵用例继续全布局行逐字比较。步骤 4 切换消费方按 Token/边界语义消费，不依赖这些纯空白注释行的空格落点。
- 同时校验 Boundary 布局行的 payloadIndex 按 0..N-1 顺序对应 Buffer boundaries，且 tokenIndex 递增；Enter/Return、targetFileId/targetLine 与 Token 边界侧表一一对应。
- 旧 FileBoundary Token 与新 Whitespace Token 仍统一为 text `" "`、fileName、boundaryKind、boundaryTargetLine 和重映射 matchIndex。

步骤 3 实现该适配器及自测，但旧测试 helper 暂不切换；步骤 4 才统一切换 expectLines/runMacroPipeline/preprocessContent。

## 8. 条件求值固定口径

### 8.1 Token 预处理

`UnifiedConditionTokenCursor` 包装 MacroEngine，按以下顺序处理：

1. `defined X` / `defined(X)`；名字查询包含现有内建支持判断。
2. `__has_include` / `__has_include_next`：读取平衡括号操作数，必要时宏展开，再走唯一 header-name 读取器。
3. `__has_builtin`。
4. Clang 的 `__has_feature`、`__building_module` 消费平衡括号并产生 0。
5. alternative tokens 全表：`and,and_eq,bitand,bitor,compl,not,not_eq,or,or_eq,xor,xor_eq`。
6. 普通宏展开；宏替换结束后仍未展开的标识符（未定义、自引用/互递归蓝漆或携带 `noExpand` 的标识符）变 0，`true` 变 1，`false` 变 0（参数预展开 `mConditionArgumentExpansion` 期间不提前变 0，与旧行为一致）。现有实现不按语言区分 true/false 或 alternative tokens，本步不暗改。
7. `elifdef/elifndef` 继续只在现有 `supportsCppStandard(Cpp23)` 时启用。

`__has_builtin` 支持表固定：

- GCC：`__is_aggregate`、`__has_unique_object_representations`、`__builtin_launder`。
- Clang：上述 3 项，加 `__is_array`、`__is_trivially_destructible`、`__is_trivially_constructible`、`__is_trivially_assignable`、`__is_trivially_copyable`、`__add_lvalue_reference`、`__add_rvalue_reference`、`__add_pointer`、`__remove_extent`、`__remove_reference_t`、`__remove_cv`、`__remove_cv_t`。

### 8.2 算术求值

`UnifiedConditionEvaluator` 以递归下降复刻旧优先级：primary、unary、mul、add、shift、relation、equality、bitand、bitxor、bitor、&&、||、?:。固定兼容细节：

- 所有运算值为 qlonglong；不新增 unsigned 类型传播。
- 数字后缀和转换严格按旧 parseNumber；浮点 Token 不是合法条件整数。
- 一元 `+` 后只接 primary，保持旧语法，不借机修正。
- 除零/模零结果为 0。
- 字符支持 `\n,\t,\r,\0,\a,\b,\f,\v` 和默认转义字符；多字符按 `(value<<8)|ch`；`'\n' == 10` 必须为 true。
- &&、||、?: 消费全部 Token，未选分支 evaluate=false，不执行算术副作用。

## 9. 测试计数器

只在 `#ifdef REDPANDA_PARSER_TEST` 下提供真实统计，不设测试专用假输出：

```cpp
// UnifiedMacroEngine
static void resetCountersForTest();
static int argumentPreExpansionCountForTest();
static int macroExpansionCountForTest();
static int macroLookupCountForTest();
static int macroLookupKeyStringAllocationsForTest();
```

- argumentPreExpansion：在普通 replacement 位置首次对某参数调用预展开时递增，嵌套调用自然累计。
- macroExpansion：每次实际压入对象/函数 Define replacement context 时递增，供 P-BUF-01 冻结无副作用检查。
- macroLookup：每次 MacroEnv 查找递增。
- lookupKeyStringAllocations：仅 owning `toString()` fallback 分支递增；生产查找使用 `QString::fromRawData()`，应为 0。
- 文件读取次数由测试 onGetFileStream 包装计数；scan/replay/skip/invalidate 继续用现有 EventCounts，不新建 Replay 计数体系。

`test_argument_preexpansion_counts` 的七项与旧代码逐项对照如下，计数定义不变：

| 输入 | 旧断言/推导 | 新固定计数 |
| --- | --- | --- |
| 普通 `F(G(2))` | `test_ppexpander.cpp:245-247` 旧断言为 2；F 的 x 首次预展开 1 次，嵌套 G 的 x 再计 1 | 2 |
| 条件 `F(G(2))` | `test_ppexpander.cpp:249-251` 旧断言为 2，条件模式使用同一 substitute 计数位置 | 2 |
| `E()` | `test_ppexpander.cpp:253-255` 旧断言为 1；空参数普通替换仍预展开 | 1 |
| `M(G(1),2)` | `test_ppexpander.cpp:257-259` 旧断言为 2；合并 variadic 首次预展开 1，嵌套 G 的实参 1 | 2 |
| `S(G(2))` | `test_ppexpander.cpp:272-274` 旧断言为 2；stringize 用 raw，普通 x 预展开 1，嵌套 G 再计 1 | 2 |
| `P(A,y)` | `test_ppexpander.cpp:276-278` 旧断言为 0；两个参数都邻接 paste | 0 |
| `CAT(A,y)` | `test_ppexpander.cpp:280-282` 旧断言为 2；**两次都是外层 CAT 对 a、b 的普通位置预展开**，CAT_IMPL 两参数邻接 paste、贡献 0 | 2 |

因此没有新计数器语义差异，也不需要修改任何数值。

## 10. 新测试类与精确槽位

### 10.1 `TestUnifiedMacroEngine`

文件：`test_unifiedmacroengine.h/.cpp`。helper 直接构造 Define、编译 unifiedReplacement，并以 Token kind/spelling/ws 比较，不拼显示文本充当语义。

| 槽位 | 覆盖与固定预期 |
| --- | --- |
| `test_define_parameter_cells` | P-MACRO-01 全部 8 项，含 `[]`、`a,b`、空双单元、`...`、`fmt,...`、`a,void(*b)(int)` |
| `test_compile_replacement_entries` | 原 test_compile_replacement_list 全部子项：x+1、a##b、a##b##c、fun_##name、#x、WORD #__VA_ARGS__、100% done、11 参数、前导 ##、__VA_OPT__ 及嵌套 |
| `test_object_function_empty_and_word_boundaries` | N/OP、N N、E、a E b、F(5)、Z()/Z(1)、NxN/N12、重定义 X=2、raw P-MACRO-02 |
| `test_rescan_and_no_expand` | A→B、F↔G、N↔TEST、EXAMPLE/SCAN 重扫；P-MACRO-05 的 `F + F(1)` 与独立后续 F(1) |
| `test_multiline_invocation` | `int a = F(` / `2);` / `int b;` 输出 `2+1`，消费 2 行，中间布局 Blank |
| `test_stringize_exact_whitespace` | S(abc)=`"abc"`，S(a  b)=`"a  b"`，S(a/*c*/b)=`"a b"`，S(a /*c*/ b)=`"a   b"` |
| `test_stringize_escaping` | S(a\b)=`"a\\b"`，S("q")=`"\"q\""`，S(a"b) 保持未展开 |
| `test_paste_and_rescan` | P(x,y)=xy、fun_abcd、P(A,y)=Ay、P(x,A)=xA、C(A,b,A)=AbA、CAT(A,y)=Xy、Ay 宏重扫为 joined |
| `test_paste_edges_chain_and_invalid` | P/Q 退化、C(x,y,z)=xyz、MOD=7%3、无效粘贴按 opaque Operator 断言 |
| `test_varargs_gnu_and_va_opt` | M/L、LOG 空/非空、M(fmt,...)、V() / V(1,2)、OUTER 空/非空及嵌套 __VA_OPT__ |
| `test_argument_collection_and_mismatch` | F((1,2),3)、SECOND braces/brackets、template angle 不分组、F(1)、F(1,2,3)、Z(1)、F(、F(,)、F 非调用；另固定 `S(a` / `b)` 字符串化为 `"a b"`，`F(R"(multi` / `line)")` 输出单个 raw `R"(multi line)"`，含连续空行时 `R"(a` / 空行 / `b)"` 规范化为 `R"(a b)"`；宏外多行 raw 仍保留原换行 |
| `test_argument_preexpansion_counts` | P-MACRO-03 七项数值原样：2、条件 2、1、2、2、0、2；同时比较完整输出 Token |
| `test_lookup_counts_and_define_lifetime` | P-MACRO-04：5 次 lookup、0 owning key allocation、N 展开一次；普通无宏行不物化；Define value/unifiedReplacement 在旧 SourceManager 销毁后仍有效 |
| `test_condition_token_stream` | P-COND-01/02：defined 两形式、Y/UNDEFINED、true、MIN 自身 17 Token、完整 `1 && MIN(1,2)` 19 Token、and/not_eq/compl 及 alternative 全表 |
| `test_condition_short_circuit_and_characters` | P-COND-03 三项及 Cursor 到尾；`'\n'==10`、`'ab'==24930`、除零旧行为 |
| `test_condition_builtins` | 第 8 节 GCC/Clang 名字表逐项；不新增任何内建；has_feature/building_module 仅 Clang |

### 10.2 `TestUnifiedDirectivePipeline`

文件：`test_unifieddirectivepipeline.h/.cpp`。通过 `generateUnifiedBatch(session,root)`，直接检查 Batch、Session、PDefine 和 EventCounts。

| 槽位 | 覆盖与固定预期 |
| --- | --- |
| `test_structured_define_undef_and_layout` | Define/Undef Preprocessor payload、displayText、位置；其它指令不进入 golden Token 流 |
| `test_header_name_angle_space_and_quote` | `<my dir/x.h>` 精确含空格；quote 本地后系统搜索；直接和宏形式共用 reader |
| `test_include_macro_operand_and_resume` | `#define H "inc.h"` + `#include H`；H/字面量不成普通代码，后续 Token 物理行正确 |
| `test_multiline_include_boundaries` | P-BUF-06 A/B 全断言：Return targetLine 1/2，after_inc 物理行 2/3，续行操作数不输出 |
| `test_conditional_branches_and_elifdef` | nested、false define、elif 链、C++23 elifdef/elifndef、旧标准不支持及 unbalanced 恢复 |
| `test_inactive_nested_directives_and_layout` | 非活动行 Blank、嵌套条件仍识别、多行宏在 true/false 分支的行数契约 |
| `test_include_guards_and_pragma_once` | guard、nested false guard、guard after define/include、once、无保护重复 include；固定 fileJustOpenned 同义清除使活动且已定义的 guard 重入走 no-op/skip，EventCounts.skip 增加，而不是按无保护循环重扫 |
| `test_include_next_and_has_include` | include_next 路径切片、has_include/has_include_next、宏操作数、不存在返回 0 |
| `test_compatibility_filter_and_pairing` | P-BUF-03 精确 16 Token；被过滤括号无 matchIndex，leading/atBol 保留 |
| `test_cross_file_and_file_end_pairs` | P-BUF-04 真实 include 两场景及 skipBalancedToken 等价停驻 |
| `test_freeze_has_no_generation_side_effects` | P-BUF-01：记录文件回调、macroExpansion、replay、Buffer/SourceManager 大小，任意 peek/restore/skip 后全不变 |
| `test_replay_hit_omits_subtree_and_restores_define` | 稳定第二 root scan=1/replay=1；无子树 Declaration/Directive/Enter/Return；恢复宏可展开 |
| `test_replay_into_fresh_session` | 第一 Session 销毁后第二 Session INTERNAL_OUT=1，输出 `{int,replayed,=,1,;}` 一次 |
| `test_repeated_unprotected_replay_data` + `test_repeated_unprotected_replay` | direct/indirect 两数据分支；首扫 scan=2、occurrence=2，第二轮 replay=2、输出不含重放声明、宏终态一致 |
| `test_replay_restart_discards_unfrozen_batch` | mismatch/removed occurrence 各重启一次；只返回最终全扫 Batch，EventCounts 与旧数值一致 |
| `test_replay_unmatched_pair_file_end` | P-BUF-05：replay 区无边界时打开符连 EOF；后续真实边界存在时连该边界，不指不存在 Token |
| `test_event_counts_skip_scan_invalidate` | 稳定 replay、宏/prefix 改变、once skip、metadata-only scan=0、失效计数与旧场景一致 |
| `test_layout_contract_view` | 固定重建 `R"(multi\nline)"` 两行 `R"(multi` / `line)"` 及闭引号后的后续 Token；`"  int\t x  =  1;  "` 逐字相等；多行宏吞行补 Blank、非活动分支 Blank、root/嵌套 Enter/Return 均为 `""` 且顺序与边界侧表一致；toContractView 对旧侧转换幂等。 |
| `test_cancel_and_resource_limits` | stop、深度 cap、INCLUDE_SCAN 上限；停止不返回半冻结 Batch |
| `test_legacy_text_isolation` | Unified root、嵌套 include、Replay hit 和 mismatch/removed-occurrence 重启后均 `QVERIFY(session.result.isEmpty())`；文件回调在每次读取时也检查为空。相同夹具再跑 Legacy preprocess，result 与既有 golden/HEAD 基线逐字节一致，现有 62/78 槽位不修改。 |
| `test_existing_golden_matrix` | 现有 macros 1–4、conditional1 两版本、backslashes、comments 和基本 include 共 9 个用例以新 Batch 全量比较，不修改旧测试取数路径。其中 8 个用例经 `toContractView` 全布局行逐字相等；backslashes 按 §7.4 记录的 SourceCursor 尾部空白物理行归属契约，比较测试侧去行尾空白的非空内容行序列、完整非边界 Token 流、边界数量、关键代码行及 `PUTS` `displayText` 精确相等 |

`TestPreprocessorSnapshot` 另增 `test_unified_contract_view` 与 `test_from_unified_batch_layout` 两个自测，覆盖 N=-1→Enter/0、N=0→Return/1、边界行统一空串、上述多行 raw/多空格 Tab 精确重建、跨行/跨边界整行查询负例及字段变异；辅助器仍与被测生成器独立。

## 11. 步骤 3 零旧槽位退役与后续固定批次

### 11.1 步骤 3 测试保护只增不减

步骤 3 **不删除、不修改任何旧测试槽位或断言**：

- TestPpTokenizer 保持 2 槽位；TestPpExpander 保持 27 槽位。
- TestCppPreprocessor 保持 62 槽位；`test_macro_not_expanded_in_string` 原有三个 expandMacros 断言也原样保留。
- TestCppPreprocessorInclude 保持 78 槽位及 direct/indirect 数据分支。
- 新 MacroEngine/Pipeline/Snapshot 测试纯增量加入，旧 main/MOC 条目不删除。
- 唯一允许的既有测试改动是 TestUnifiedTokenModel 将 `test_source_and_define_text_ownership` 改名为 `test_source_text_ownership`，仅移除对已删除占位 UnifiedDefine 的断言，保留全部 SourceManager 断言；Suite 仍为 9 槽位。Define 生命周期由新 MacroEngine/Replay 测试等价或加强覆盖。

### 11.2 PpTokenizer/PpExpander 专属测试统一在步骤 5 退役

步骤 5 删除 pptoken.cpp/ppexpander.cpp 对应生产代码、复核生产消费者并确认新测试全绿后，同批移除以下测试及 MOC/main 条目：

- TestPpTokenizer 2 槽位：`test_split_macro_params`、`test_compile_replacement_list`。
- TestPpExpander 27 槽位：`test_object_macro`、`test_empty_body_macro`、`test_function_macro`、`test_multiline_invocation`、`test_chain_rescan`、`test_mutual_recursion`、`test_object_cycle`、`test_stringize`、`test_stringize_escaping`、`test_paste`、`test_paste_does_not_preexpand_arguments`、`test_paste_chain`、`test_varargs`、`test_gnu_comma_paste_idiom`、`test_va_opt`、`test_count_mismatch`、`test_zero_param_macro`、`test_unterminated_invocation`、`test_not_invoked`、`test_arg_pre_expansion`、`test_argument_preexpansion_reuse`、`test_argument_preexpansion_raw_modes`、`test_word_boundaries`、`test_empty_args`、`test_condition_mode`、`test_condition_macro_rescan`、`test_lazy_token_materialization`。

它们到第 10 节新槽位的场景映射保持不变，但步骤 3 只增加覆盖、不执行移除。

### 11.3 expandMacros 包装表征 20 槽位统一在步骤 5 退役

全仓调用核实：`expandMacros(QString)` 只在 CppPreprocessor 内定义/委托和测试中使用；Session 重载的生产调用仅为 Legacy `handleInclude():899`，其它命中均在测试，没有其它生产类调用方。步骤 3/4 旧路径最后服役期间两套包装及全部测试继续保护；步骤 5 与 Legacy include、PpTokenizer/PpExpander 和旧文本包装清理同批退役以下 20 槽位：

```text
test_macro_replace_2
test_macro_replace_3
test_macro_replace_4
test_macro_replace_5
test_stringize_with_spaces
test_stringize_escaping
test_token_paste_edges
test_token_paste_chain
test_named_args_with_varargs
test_args_comma_in_parens
test_args_comma_in_braces_and_brackets
test_args_comma_in_template_angle
test_zero_param_macro
test_empty_args
test_empty_varargs
test_chain_rescan_object_to_function
test_mutual_recursion_function_macros
test_redefine_overwrites
test_empty_body_macro
test_macro_word_boundaries
```

`test_macro_not_expanded_in_string` 不属于上述 20 项；该槽位实际只有三个 expandMacros 断言，不含独立管线断言。步骤 5 将这三个断言按当时映射等价迁移，或与其余旧包装槽位同批处理。Include Suite 中少量 Session expandMacros 检查也在步骤 5 改为统一宏查询/展开断言，Replay/FileInfo 断言和 78 个场景不得删除。

### 11.4 步骤 4 的保留要求

步骤 4 统一切换公开管线 helper 和 CppParser，但不借切换删除旧场景。TestCppParserInvalidation、Parser 位置、公开 API、TestCppPreprocessorInclude 78 场景与 TestCppPreprocessor 其余公开契约全部运行。fromLegacyResult 只在旧路径切换完成后退役，referenceTokenize 继续作为独立预期来源；独立 TestCppTokenizer 永久保留。

## 12. 文件与构建注册

新增生产非 QObject 文件：

```text
src/parser/unifiedmacroengine.h/.cpp
src/parser/unifiedconditionevaluator.h/.cpp
src/parser/unifieddirectiveengine.h/.cpp
```

修改现有生产文件：`cpppreprocessor.h/.cpp`、`parserutils.h`、`unifiedtoken.h/.cpp`、`unifiedtokenbuffer.h/.cpp`。不修改 SourceCursor。

新增测试 QObject 文件：

```text
test/test_unifiedmacroengine.h/.cpp
test/test_unifieddirectivepipeline.h/.cpp
```

构建：

- 三个生产 basename 加入 `RedPandaIDE` 与 `test-cppparser` 的 `target_qt_plain_cpp`，放在现有 unifiedsourcecursor 后。
- 两个测试 basename 只加入 `test-cppparser` 的 `target_moc_classes`。
- Xmake 主 RedPandaIDE target 的 parser 列表加入三个 `.cpp`。
- `test-cppparser-main.cpp` 增加 include，并在 UnifiedSourceCursor 后依次运行 MacroEngine、DirectivePipeline。
- 步骤 3 不删除旧 MOC/include/runTestSuite；步骤 5 退役 TestPpTokenizer/TestPpExpander 时才同步移除其条目及生产 pptoken/ppexpander 构建项。

## 13. 步骤 4 交接面

步骤 3 冻结后提供：

- `UnifiedTokenBatch::buffer()/sources()/directives()/layoutLines()`。
- 普通 Token 的 spelling/effective location、logicalLine、ws/atBol/noExpand、matchIndex。
- Boundary 侧表和 Directive 自持 payload。
- 同一 Session 的 `previousFileInfos/boundaryAncestors/processed/replayedFiles/defines`。
- Registry 的当前 FileInfo、include 闭包和 ReplayRecord。

步骤 4 直接实现而无需改 Buffer 结构：

```cpp
CppTokenizer::TokenList materializeTokenList(
        const UnifiedTokenBatch &batch, const UnifiedTokenRange &range);
QString spellTokensForDisplay(const CppTokenizer::TokenList &tokens);
QString spellTokensForDisplay(const UnifiedTokenBatch &batch,
                              const UnifiedTokenRange &range);
// TokenSequence reads Legacy TokenList or UnifiedTokenBuffer + SourceManager.
```

CppParser 改为读取 generateUnifiedBatch 的返回值，先按 previousFileInfos/replayedFiles 清理，再只读消费；Directive Statement 直接读 payload，不再扫描 #define 文本。多 occurrence、失效和 Statement 保留与该切换同一验收单元。

步骤 3 主路径仍是旧 `cppparser.cpp:115-138`，因此全量 Release/Debug 结果应零退化。每次收尾仍运行标准库 Parse/profile 并报告编译器、完整 Parse、阶段时间、Statement 数；新引擎性能 A/B 到步骤 4 可驱动完整 Parser 后再测。

## 14. 风险与备选方案否决理由

- **独立 UnifiedPreprocessor + 新 Session/Registry/Replay**：否决。会复制 Define、occurrence 和 Replay 语义，步骤 4 必然二次返工。
- **让 UnifiedDefine 与 PDefine 并存并互转**：否决。Replay 跨 Session 身份和硬 Define 更新会变复杂；扩展旧 Define 更简单且只有一个宏表。
- **SourceCursor 增加 header-name 模式或回读原始行区间**：否决。直接和宏展开操作数无法共享同一来源；Token header reader 可同时处理二者且不二次扫描。
- **步骤 3 直接切换全部旧测试/Parser 或退役旧槽位**：否决。会把生成器、Parser 和失效问题混在一个门禁，并让旧路径最后服役期失去直接保护；步骤 3 测试只增不减。
- **为无效粘贴新增错误码或静默合法化**：否决。现有 opaque Punct 行为已核实并有测试可固定。
- **提前实现物化/显示/TokenSequence**：否决。步骤 3 的只读 Batch 已足够，步骤 4 按实际消费者实现。

## 15. 实施门禁

1. 先写两个新测试类、适配器自测和全部固定预期，再实现类型与引擎。
2. 新组件专项通过后仍保留全部旧槽位，核对 TestCppPreprocessor 62、Include 78、TestPpTokenizer 2、TestPpExpander 27、TestUnifiedTokenModel 9，确认只有新增 Unified 测试和允许的步骤 1 槽位改名。
3. 运行 TestUnifiedMacroEngine、TestUnifiedDirectivePipeline、TestPreprocessorSnapshot、TestCppPreprocessor、TestCppPreprocessorInclude、TestCppParser。
4. Release `all-test-targets` + 全量 CTest，之后 Debug 同样执行；标准库 Parse/profile 零退化。
5. 主 Agent 自审完整 diff，通过后平行双审；无 Blocker/Major 才允许步骤 3 本地提交。
