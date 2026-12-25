> 实施完成并归档：2026-12-25。当前统一 Token 流现状设计以 `../proposals/unified-token-stream-design.md` 为准。

# 统一 Token 流核心算法详细设计

状态：步骤 1/2 已实现，其余设计待实施。总体目标、接口决策和测试迁移要求见 `unified-token-stream-design.md`；步骤 1–2 接口见 `unified-token-stream-step1-2-interfaces.md`；步骤 3 可编码接口见 `unified-token-stream-step3-directive-macro-design.md`。

## 1. 算法边界与已核实约束

本文件描述新算法，不把现有私有实现当作必须保留的结构。以下约束已通过代码核实：

- CppParser 当前对 `Session.result` 再 Tokenize，并消费 previousFileInfos/boundaryAncestors：`RedPandaIDE/src/parser/cppparser.cpp:115-137`。
- Cursor checkpoint 当前包含 `index` 和 `greaterConsumed`：`RedPandaIDE/src/parser/cpptokencursor.h:25-28`。
- DeclarationParser 当前依赖 sourceLines 截取原文，已确认改为保留语义 Token 序列、只有显示时拼接：`RedPandaIDE/src/parser/cppdeclarationparser.cpp:1281-1304`。
- 现有宏测试覆盖重扫、互递归、原始实参粘贴、参数预展开复用和空实参：`RedPandaIDE/test/test_ppexpander.cpp:94-161`、`:229-295`。
- ReplayRecord 没有内容字段，applyReplay 只恢复 processed 和 define/undef：`RedPandaIDE/src/parser/parserutils.h:592-645`、`RedPandaIDE/src/parser/cpppreprocessor.cpp:1395-1411`。
- GCC 15.3 在参数替换前按用途选择 stringize/raw/expanded，并在宏重扫时禁用当前宏：`libcpp/macro.cc:1521-1627`、`:1981-2034`。这是参考算法，不要求复制其数据结构。
- 当前 CppTokenizer 已使用 QString/QChar：`RedPandaIDE/src/parser/cpptokenizer.h:100-104`，因此新主路径直接采用 UTF-16，不增加 UTF-8 转换层。
- QSynEdit 已有 code point 长度和 XID 接口：`libs/qsynedit/qsynedit/cppidentifier.h:35-68`；新 SourceCursor 直接调用，不重复实现 Unicode/代理对逻辑。
- 当前实现不处理 digraph（`<:`、`:>`、`<%`、`%>` 等）；alternative tokens（`and`、`or`、`not_eq` 等）仅在条件表达式中由 `ppexpander.cpp:211-216` 转换。统一词法保持这一现状，不在本次重写中新增 digraph 支持。

现有 `test_stringize` 要求 `S(a  b)` 得到 `"a  b"`。本重写默认保持该既有兼容行为；GCC `stringify_arg()` 的空白处理不同，不能在性能重写中无说明地改变。

## 2. 总体不变量

1. **源码只扫描一次**：SourceCursor 不产生待二次扫描的完整展开文本。
2. **生成与解析分阶段**：生成阶段向 append-only TokenBuffer 产生 Token，完成 Replay 重启、边界元数据和括号配对后冻结 Batch；Parser 只读消费冻结 Batch，回溯只移动逻辑 Cursor，不能触发或回滚宏、include、Replay 和文件状态。
3. **索引即身份**：UnifiedTokenRange、matchIndex 和 checkpoint 使用整数索引；vector 扩容不得使外部保存的索引失效。
4. **不持久化 Session 引用**：SourceFile、持久 Define 或 Session 合成文本所有者持有文本，Buffer 持有 Token；扩容不改变 UnifiedTokenRange 索引。跨 Session 只保存自持 QString TokenList/语义键和 Define 自有 replacement，不保存 SourceFile、合成文本所有者、TokenBuffer、UnifiedTokenRange、spelling view 或 Session 指针。
5. **宏实参按用途处理**：`#`/`##` 使用 raw，普通替换使用 expanded；同一调用同一参数最多预展开一次。
6. **重扫不可重入当前宏**：活动宏计数提供 O(1) 判断，受阻 Token 标记 NoExpand，避免稍后被再次展开。
7. **Replay 不重放内容**：命中只恢复宏与生效文件集合，Statement 保留，TokenBuffer 不补写该子树声明。
8. **独立 CppTokenizer 保留**：完整 TU 主路径不调用它，但 Editor/Refactor/Resolver 等独立分词行为不变。
9. **边界与字面量最终形态**：最终 TokenBuffer 中不出现 `#include ...` 文本 Token；文件边界是 `kind == Whitespace` 的 Token（spelling 为空白如 `" "`），`boundaryIndex` 指向 `UnifiedFileBoundary` 侧表，`targetFileId` 和独立 `targetLine` 给出目标文件和 0-based 起始行（Enter 为 0，Return 为父文件 include 逻辑指令起始物理行 + 1），Enter/Return、occurrence、boundaryAncestor 也在该侧表。最终 TokenBuffer 中 StringLiteral/CharacterLiteral 保留完整原始字面量 spelling（kind 不变），与生成期内部及 Legacy TokenList 的字面量文本一致。

## 3. SourceManager 与文本存储

### 3.1 文件和行映射

每个 SourceFile 保存以下公开数据（步骤 1 类型名为 `SourceFileId` / `SourceFile` / `SourceManager`）：

```text
SourceFileId
canonicalPath / contentVersion
载入后不可变的 QStringList UTF-16 lines
逻辑行与物理行映射元数据
include metadata
```

算法：

1. 从编辑器回调或磁盘取得 QStringList，使用既有隐式共享或移动语义，不增加完整文件 join/复制。
2. 磁盘输入按既有编码规则一次解码；编辑器内容直接共享，不做 UTF-8 转换。
3. 文件载入后禁止修改行文本；SourceFile 的生命周期覆盖整个生成和 Parse 阶段。
4. 普通 Token 直接以 0-based `line/ch` 定位，单位为 UTF-16 code unit，与 QSynEdit 一致；逻辑输出行单独记录，不与物理导航位置混用。
5. 标识符 code point 判断复用 QSynEdit 接口。`const QChar*` 指向原 QString 行数据，保留其终止/可读边界，不在 Parser 中重新实现 Unicode 或代理对逻辑。

### 3.2 Spelling View 与合成文本

- 普通源码 Token 保存 `QStringView`，通过 `UnifiedSourceLocation{SourceFileId,SourcePosition}` 定位，不构造独立 QString。
- SourceManager 以 `std::deque<SourceFile>` 持有不可变文件，以 `std::deque<QString>` 持有合成文本；两端插入不使既有元素引用失效，`storeSyntheticText()` 返回稳定 QStringView。这里不是全量字符 arena。
- 宏 replacement Token 引用唯一旧 `Define/PDefine` 自己拥有的不可变 value 文本；步骤 3 给 Define 增加 UnifiedReplacementList，删除极简 UnifiedDefine。硬 Define、Session 与 ReplayRecord 继续共享 PDefine，不建立第二份宏表。
- 跨行拼接的标识符/宏名、字符串化和粘贴等无法直接引用单行的生成期 spelling，由 Session 持有 QString。raw string 在扫描时定位起止 delimiter 并推进物理位置，其 Token spelling 保留完整原始字面量文本：单行 raw string 可直接引用源行视图，跨行 raw string 以 `\n` 连接各行后由 Session 持有 QString。
- 前导空白同样优先引用原始行；只有合成空白才需要 Session 所有文本。空白 view 必须保留精确长度和内容。`UnifiedSourceCursor` 另为每个访问过的物理行记录 `UnifiedSourceLineLayout{physicalLine,trailingWhitespace}`；空白-only 行的全部空白和没有行尾空白段的拼接后续行由此表达，不生成完整清理后 QStringList。
- 空白段采用延迟提交：从上个 Token 后按源顺序暂存真实空格/Tab 和每个块注释的一个分隔空格；同一 logicalLine 遇到下一 Token 时全部按序成为其 leadingWhitespace，遇未拼接换行或 EOF 时成为对应物理行 trailingWhitespace。注释与下一 Token 同逻辑行时不重复记 trailing；跨未拼接换行或到 EOF 时，注释空格随暂存空白提交到该逻辑行在未拼接换行/EOF 处结束所在的物理行 trailing（未跨拼接时该行即 `/*` 起始行；若注释内部先拼接再跨未拼接换行，则为实际提交离开的那一物理行），后随 Token leading 只含闭合后本逻辑行新暂存的真实空格/Tab。
- 同一物理行的多个 trailing 段按出现顺序拼接，已归入后随 Token leading 的段不再进入 trailing，保证每段只记录一次。Token 后真实空格再开跨行注释时二者累计；`//` 不增加空格，但其前真实空格保留。
- 凡因注释或行拼接导致前导空白在原始行中不连续的，该空白视为合成文本由 Session 持有，不得引用跨越注释文本或换行的原始行范围。例如 `S(a /* c */ b)` 中 `b` 的前导空白来自注释产生的逻辑分隔空白，是合成文本。
- Statement 创建时从 Token spelling 按值取得自己的 QString，不保存 SourceFile/Define/Session 视图。
- SourceFile、Session 合成文本所有者、TokenBuffer 和 UnifiedTokenRange 只在 Parse Session 内存在，不放入 Registry/ReplayRecord。
- 持久 Statement/FileInfo 需要语义 Token 时，选择性物化自持 QString TokenList；Session 结束后不得引用任何 spelling view 或 UnifiedTokenRange。
- 初版不使用全量 QChar arena。只有 profile 证明合成文本分配是显著热点时，才可单独提出合成文本 arena，不得借此重新引入完整源文件复制。

## 4. SourceCursor 算法

### 4.1 状态

```text
Normal
BlockComment
StringLiteral
CharacterLiteral
RawStringPrefix
RawString
```

另保存当前物理位置、逻辑 BOL、raw delimiter 和 stop 状态。include 文件栈属于步骤 3 DirectiveEngine，不放进单文件 `UnifiedSourceCursor`。

字符串/字符字面量的转义只在对应状态解释；注释标记在字符串、字符和 raw string 中不产生注释。

### 4.2 读取逻辑字符

`readLogicalChar()` 执行：

1. 检查 stop 和文件结束。
2. 识别反斜杠换行并跳过，同时保留下一个字符的物理位置和旧输出对齐所需逻辑行。
3. 为兼容当前 `combineLinesEndingWithBackslash()`，保留其对反斜杠后空格/Tab 的既有处理；不得无意改成另一套错误恢复规则。
4. 在 BlockComment 中搜索 `*/`，注释内容不进入 Token 文本；块注释产生一个逻辑分隔空白。
5. `//` 跳到物理行尾，不输出后续字符。
6. 在 Normal 中处理引号、raw prefix 和转义状态。
7. 返回逻辑字符及其物理 SourceLocation、逻辑输出行。

多行块注释后的 BOL 按物理换行恢复；不能因注释跨行而丢失后续 `#` 的 BOL 身份。若 Token spelling 因行拼接而在原始文件中不连续，只把该 Token 的 spelling 合成到 Session 持有 QString，不能直接用包含反斜杠/换行的原始范围查宏或显示。实现时 SourceCursor 的所有扫描循环（含 `//` 延续、块注释闭合、raw 内容、UDL、数字起点）统一在迭代判定前先执行 `skipSplices()`，多字符前瞻统一经跳过拼接的逻辑单元接口，禁止各状态各自只按单物理行处理（测试映射见接口文档 §5.4.8）。

### 4.3 指令识别与单遍消费

只有满足以下条件才把 `#` 识别为逻辑指令起点：

- 当前为 Normal；
- 位于逻辑行首，之前只有空白/注释分隔；
- 不在宏实参收集或字符串/raw string 中。

`UnifiedSourceCursor` 不另发 Directive 事件：该 `#` 是 `kind == Operator`、`atBol == true` 的普通词法 Token，指令名和全部操作数继续由同一游标输出。步骤 3 DirectiveEngine 记录 `#` 的 logicalLine，通过 `peekToken()` 消费所有相同 logicalLine 的后续 Token；遇到不同 logicalLine 或 EOF 即结束指令。这样 define replacement 的拼接、注释空白和物理位置无需第二次扫描。非 BOL `#`/`##` 仍是普通 Operator。

非活动分支在步骤 3 复用同一状态机，但只读取指令和必要行边界，不产生普通代码 Token；inactive 模式、条件栈和 include 栈不是步骤 2 接口。注释中的伪指令与非活动分支的嵌套条件仍必须正确处理。

### 4.4 普通 Token 扫描

- 标识符：首字符直接调用 QSynEdit `cppIdStartCodePointLen(current)`，后续字符调用 `cppIdPartCodePointLen(current)`；返回 0 结束扫描，否则按返回的 UTF-16 code unit 数前进并保存 spelling view。非 BMP 和 XID 不在 Parser 中重新实现，`$` 等扩展继续由同一接口决定；宏查找在需要时按文本进行，不额外驻留。
- pp-number：完全沿用 `CppTokenizer::readNumber` 当前规则一次扫描，包括无条件 digit separator `'`、指数后的符号和 Unicode id-part；扫描时同步给出 Integer/Floating kind，不为分类构造临时 QString。
- 字符串/字符/raw string：扫描阶段保留精确原始 spelling（含前缀、分隔符和用户定义后缀），在生成期内部、条件表达式、宏运算以及最终 Buffer 中均使用该同一 spelling；跨行 raw string 扫描必须准确记录结束后的物理 `line/ch` 供后续 Token 定位。
- 标点：最长匹配，`kind == Operator`，spelling 为精确 QStringView，不另建 PunctKind；`>>` 保持一个 Token，由 UnifiedTokenCursor 拆分。无法匹配标点表、又不是标识符/数字起始的字符回退为单个 UTF-16 code unit 的 Operator Token（`kind == Operator`，spelling 为该 code unit，与 `CppTokenizer::readOperator` 的默认 `length = 1` 回退一致，`cpptokenizer.cpp:219,495`）。
- 前导空白保存精确 view，不能用布尔标志代替；宏字符串化必须能够重建既有空白内容，BOL 等状态另存 flags。

### 4.5 位置契约

每个 Token 区分以下位置：

- **spelling location**：Token 文本在源码或宏定义中的物理起点，用于源码指令和必要诊断；
- **effective location**：普通源码 Token 等于 spelling location；宏展开 Token 取最外层宏调用点，用于 Declaration/Statement occurrence；
- **logical output line**：保持旧 expanded QStringList 的行对齐和 golden 表征，不作为跨文件导航的替代。

宏参数和粘贴 Token 也必须沿 expansion chain 找到最外层调用点。Statement 的 fileName、range 和 boundary ancestor 必须一致地来自该调用点所在的冻结 occurrence；不得把 replacement 的 Define 文件误当作声明归属。行拼接前后位置及多行宏调用的具体兼容预期必须先由测试固定，再实现映射算法。

## 5. UnifiedTokenBuffer 与 Cursor

### 5.1 生成阶段与冻结

统一 Preprocess/Tokenize 在生成阶段反复执行 `emitNextTokenEvent()`，直到源码输入、include 栈和宏 context 栈全部耗尽。一个事件可以是普通 Token、Whitespace 边界 Token（带 boundaryIndex 和 UnifiedFileBoundary 侧表项）、结构化 Directive、宏 replacement context 或 EOF。进入最终 Buffer 的普通代码 Token 在登记前完成 CppCompatibilityFilter。

Replay 整体重启发生在这一阶段：重启时丢弃本次尚未完成的 TokenBuffer 和对应轮次元数据，再按既有规则重新生成。Parser 不会观察到被丢弃的轮次，也不会提前清理或构建 Statement。

只有最终 TokenBatch 完成以下条件后才能交给 Parser：

- 宏、include、条件分支和 Replay 已处理完成；
- 普通代码 Token 已在进入最终 Buffer 前通过 CppCompatibilityFilter，字面量 Token 文本为原始字面量 spelling；
- Whitespace 边界 Token 的 boundaryIndex 与 UnifiedFileBoundary 侧表（含 targetFileId/targetLine/kind/occurrence/boundaryAncestor）、Directive 和失效元数据已确定；
- 括号配对及 FileEnd/Unmatched 状态已完成；
- TokenBuffer 冻结为只读，不再持有可由 Parser 触发的生成行为。

Parser 阶段的 `atEnd()` 仅表示只读下标到达冻结 Buffer 末尾，不再判断源码或宏 context 是否耗尽。

Batch 布局的 Boundary 行契约固定为空串 `""`：Legacy toContractView 把每个旧 `#include <path>:N` 布局行替换为 `""`，新 fromUnifiedBatch 直接生成 `""`；两侧 Enter/Return 布局顺序必须与 Whitespace Token 及 UnifiedFileBoundary 侧表顺序一致。非边界行不做 trim 或空白规范化，多行 Token 按 `\n` 片段写入单调不减的连续布局行，再统一归类：有输出片段行 > Directive > Boundary > Blank，片段占据的原 Blank 吞行最终为 Code；详见步骤 3 文档 §7.4。

### 5.2 回溯

Checkpoint 的公开类型为 `UnifiedTokenCheckpoint`，`UnifiedTokenCursor::Checkpoint` 是其别名：

```text
index
greaterConsumed
```

`peek(n)` 只读取冻结 Buffer 中的 `index+n`，不调用生成器。`restore(checkpoint)` 只恢复上述两个字段。Parser 任意 lookahead、回溯和 skipToMatch 都不会产生宏、include、Replay 或文件读取副作用。

Declaration 所需的文件、行号、occurrence 和祖先信息来自冻结 Whitespace 边界 Token 的 `boundaryIndex` 及 `UnifiedFileBoundary{targetFileId,targetLine,kind,occurrence,boundaryAncestor}` 侧表，不依赖已经退出的生成引擎状态，也不解析 `#include` 字符串。Token `kind` 的类型为 `CppTokenizer::TokenKind`（实现时在该枚举末尾追加 `Whitespace`，既有枚举值数值不变；独立 `CppTokenizer` 不发出它）。**不变量**：最终 Buffer 的普通空白只记录在普通 Token 的 `leadingWhitespace`/`atBol` 中，绝不单独产生 `Whitespace` Token，故 `kind == Whitespace` 在最终 Buffer 中唯一标识文件边界 Token。`Whitespace` 边界 Token 在冻结 Buffer 中占独立下标（与旧 FileBoundary 位置作用相同）：Parser 原有的 FileBoundary 分支改为经 `isFileBoundaryToken()` 识别并读取 boundaryIndex 侧表；current()/peek() 仍按独立下标返回边界 Token，但通用表达式视图跳过它，skipToMatch 下标语义和 matchIndex 锚点不变。结构化指令 Token（文中 Directive Token）的 `kind` 为现有 `CppTokenizer::TokenKind::Preprocessor`，Parser 原 `Preprocessor` 分支改为读其 Directive payload，不再解析指令 `text`；通用 TokenSequence 查找/子序列统计/表达式求值跳过 `kind == Whitespace` 与 `kind == Preprocessor` 的 Token（与此前跳过 FileBoundary/Preprocessor 一致）。

边界判别不分散在 Parser 各处裸写 `kind == FileBoundary`：游标接口统一提供边界谓词 `isFileBoundaryToken()`（Legacy `CppTokenCursor` 判 `kind == FileBoundary`，统一流游标判 `kind == Whitespace`），`CppSyntaxParser`、`CppDeclarationParser`、`CppTokenCursor` 的 `matchStatus()`/`advanceToFileEnd()`/`skipToMatch()` 以及 `CppParser` 的主循环和 `collectPreprocessorStatements` 循环全部经该谓词判断边界；切换过渡期的 Legacy 游标仍走原 `FileBoundary` 分支，统一游标走 `Whitespace` 分支，语义一一对应。完整 15 处消费者清单与对应测试要求见迁移文档 §1.3。

### 5.3 `>>` 拆分

当前 Token 为 `>>` 且 `greaterConsumed=0` 时：

- `consumeGreater()` 把状态改为 1，不增加 index；
- 当前文本表现为 `>`；
- 再次消费才前进到下一个 Token 并清零。

Checkpoint/restore 必须同时恢复状态。UnifiedTokenRange 拼接按起止 checkpoint 计算实际输出的 `>` 数量，不能简单按 Token 个数复制。

### 5.4 括号配对

生成阶段为整个 TokenBuffer 维护 `{ }`、`[ ]`、`( )` 三类打开 Token 栈，与当前 CppTokenizer 的全局栈行为一致，不按文件隔离：

1. 发出打开符时记录 index。
2. 发出匹配关闭符且对应类型栈非空时，同时填写打开符和关闭符的 matchIndex；栈空的关闭符保持 -1，不清空或弹出其它类型栈。配对两端文件不同则表现为 CrossFile。
3. 冻结时仍未配对的打开符连接到其后第一个 `Whitespace` 边界 Token；没有后续边界则连接到 EOF，并保留 Unmatched/FileEnd 状态。`Whitespace` 边界 Token 替代旧 FileBoundary 承担跨文件配对锚点角色，Parser 的 `skipToMatch()` 遇到边界锚点按其边界属性返回 FileEnd/CrossFile 语义。
4. SameFile、CrossFile、FileEnd 根据配对两端的文件身份和边界类型判断，不根据同名文本猜测。

Replay 命中不生成子树 `Whitespace` 边界 Token，因此其前后的未配对打开符在该场景下按 FileEnd 处理。这与旧实现一致（旧 expanded 文本同样不含 replayed 内容），属于容易走样的边界行为，必须由测试固定。

Parser 的 `skipToMatch()` 只查询冻结的 matchIndex 并移动 Cursor，不再调用 `ensureMatched()` 或继续生成 Token。

### 5.5 CppCompatibilityFilter

普通代码 Token 在追加到最终 TokenBuffer、登记括号配对之前经过兼容过滤，保持原第二次 CppTokenizer 的可观察结果：

- 跳过完整 `[[...]]` attribute；
- 跳过独立的 `__extension__`；
- 对 `__attribute__`、`__attribute`、`alignas`、`_Pragma`，仅在其后满足既有括号条件时跳过名字及完整平衡括号内容；
- 被过滤 Token 不进入最终 Buffer，不参与 matchIndex 配对；必要前导空白传给下一个可见 Token；
- Directive、边界 `Whitespace` Token 和 Define 自有 replacement 的既有清理分别处理，不经过同一套无条件过滤。

该过滤器只消费 Token，不重新扫描拼接文本。独立 CppTokenizer 的现有实现不在本次重写。

### 5.6 TokenRef

TokenRef 是一次调用内使用的轻量视图（字面量 spelling 为完整原始字面量文本）：

```text
kind: CppTokenizer::TokenKind
spelling QChar view
spelling/effective SourceLocation
logical output line
exact leading whitespace view
flags
matchIndex
```

不得把 TokenRef 持久存入 DeclarationInfo/Statement。Session 内的后续解析使用 UnifiedTokenRange，即 `[start,end)` 整数下标及必要的 greaterConsumed；跨 Session 的 Statement/FileInfo 使用自持 QString TokenList，不保存 Batch、TokenBuffer、UnifiedTokenRange 或 spelling view。

## 6. 标识符文本与 Define 身份（IdentifierPool 暂缓）

### 6.1 当前文本查找算法

1. SourceCursor 使用 QSynEdit code point 接口确定标识符长度，只记录 QChar spelling view，不为驻留额外插入 Pool。
2. MacroEnv 直接以标识符文本为 key 查 Define；查表时可用 `QString::fromRawData()` 包装 view，避免先复制一份文本。
3. Define 自身持有名字、不可变 value、参数、精确空白和来源；UnifiedReplacementEntry 的 Text/Argument view 指向 Define::value，replacement 文本不得只是 SourceFile/Session view。MacroEnv 保存文本到同一 PDefine 的当前映射。
4. Statement 创建时从 spelling 取得自持 QString，StatementMap 继续以 QString 为 key。

ASCII 与 Unicode 路径必须得到同一 UTF-16 文本；code point 长度由 QSynEdit 接口给出，不另做代理对解析。

### 6.2 Define 与活动状态

```text
MacroEnv: UTF-16 name → 当前 Define
Session activeCounts: const Define * → count
```

重定义或 undef 改变当前文本映射，不销毁仍被 context/ReplayRecord 引用的 Define。ReplayRecord 恢复的是完整、自持的 Define，旧 Session 销毁后其 replacement 仍可直接使用。活动宏计数和 NoExpand 按 Define 指针身份处理；指针只用于 Session 内状态，不写入持久 Statement。

### 6.3 IdentifierPool 讨论结论（暂缓）

保留此前分析，不在当前实现中引入 Pool：

- 现有 Resolver、补全和导航大量围绕持久 StatementMap 查询；StatementMap 使用 QString 时，Session IdentifierId 的收益主要止于 Statement 创建，Pool 插入可能是负收益。
- Session ID 不能直接作为跨 Session Statement/StatementMap key，Statement 也不得持有 Pool/Session。
- “先查 Pool 得 ID，再按 ID 查宏表”是两次查找，可能差于当前一次文本宏查找。
- 若未来统一引入 Pool，Define/currentMacro 必须直接内嵌在 Pool Entry，一次驻留查找同时返回宏绑定，不另设 Define 数组或第二次哈希查找。
- 只有 StatementModel 也形成持久 NameId 体系且 profile 证明收益后，才统一重评；本次不做半套 ID 化。

## 7. 宏定义编译

### 7.1 ReplacementEntry

```text
Text(Define-owned token)
Argument(index, exact whitespace)
Stringize(argument)
PasteBefore / PasteAfter 标志
VarOptBegin / VarOptEnd
```

编译 define replacement 时：

- 参数名按 UTF-16 文本映射到参数下标；
- `__VA_ARGS__` 映射到 variadic 下标；
- `#` 在参数前形成 Stringize；
- `##` 标记相邻 entry 的 pasteBefore/pasteAfter；
- `__VA_OPT__` 内容记录嵌套范围；
- 普通文本 Token 及其精确空白只在 Define 内保存一份，展开 context 引用它；
- 保持既有 define 中 GCC attribute 清理行为，不把普通声明的 attribute 过滤错误套用到所有宏 replacement。

对象宏与函数宏共用 Text/Argument 表示；无参数函数宏仍保留 fun-like 标志。

## 8. 宏展开事件泵

### 8.1 Context

```text
BufferId + UnifiedTokenRange，或 Define-owned 稳定 Token 序列
当前位置
拥有者（宏 replacement / 参数展开 / push-back / substitution）
可选 disabled Define 指针
```

事件泵优先读取栈顶 context，再读 SourceCursor。耗尽的 context 出栈并恢复活动宏计数。BufferId 防止把临时参数 Range 误解释为最终输出 Buffer 的下标。

对象宏直接引用 Define replacement，不复制 TokenList。raw argument、参数预展开和 substitution 使用各自独立的临时 UnifiedTokenBuffer；最终输出也是 UnifiedTokenBuffer，但属于 Batch、append-only，二者不得混用，也不能从最终 Buffer 释放中间参数 Range。

### 8.2 活动宏与 NoExpand

1. 进入宏 replacement context 前增加该 Define 指针的 Session 活动计数。
2. 遇到标识符时先按文本查当前 MacroEnv，再判断取得的 Define 是否活动。
3. 活动宏不展开，输出 Token 带 NoExpand。
4. NoExpand 在后续 push-back/参数重扫中保留，防止 context 出栈后再次展开。
5. context 出栈时减少计数；嵌套同宏必须计数而非 bool。

该算法对应 GCC 的 NODE_DISABLED/NO_EXPAND 约束，并覆盖现有 F↔G、N↔TEST 互递归测试。

### 8.3 函数宏调用识别

遇到 fun-like 宏名：

1. 在不展开中间 Token 的情况下读取下一个有效 Token；允许空白和物理换行。
2. 若不是 `(`，原样输出宏名，并按原顺序 push back 已读 Token。
3. 遇到 Directive、边界 `Whitespace` Token 或输入结束且无法确认调用时，同样恢复原始序列。
4. 只有确认 `(` 后才收集实参。

不能用“宏名后立即展开下一标识符”的方式寻找括号，否则改变重扫顺序。

## 9. 实参收集与预展开

### 9.1 单 Buffer + Range

一次调用使用一个 raw TokenBuffer：

```text
rawTokens: Token[]
arguments: UnifiedTokenRange[]
```

收集规则：

- 初始 parenDepth=1；
- `(` 增加，`)` 减少；降到 0 结束调用；
- 仅 parenDepth=1 的逗号分隔普通参数；
- variadic 最后一个参数吸收后续逗号；
- 花括号、方括号和模板尖括号不改变逗号规则；
- 空参数与缺参数分开记录；
- 多行调用的换行转换保持现有空白语义。

调用不完整或参数个数不匹配时，输出原宏名并 push back 已收集内容，不能留下半个 substitution。

### 9.2 参数状态

```text
Raw
Expanding
Expanded(range)
```

扫描 replacement entry 时：

- Stringize：使用 raw；
- pasteBefore 或 pasteAfter：使用 raw；
- 普通 Argument：需要时预展开；
- 空参数普通替换也执行一次预展开，结果为空；
- variadic 合并后的参数同样最多预展开一次。

`Expanding` 用于检测内部异常重入，不能无限递归。预展开使用嵌套事件泵和 pop floor：外层 context 的活动宏状态继续生效，但子泵不能弹出外层 context。

## 10. 替换、字符串化与粘贴

### 10.1 替换顺序

1. 先遍历 replacement，确定各参数的用途并按需预展开。
2. 再顺序产生 substitution Token。
3. 普通参数首 Token 的空白由 replacement 位置覆盖，不能修改缓存的规范展开结果。
4. 空 replacement/空参数只传递 pending whitespace。
5. substitution 完成后推入重扫 context，此时当前 Define 已进入 Session 活动计数。

### 10.2 字符串化

字符串化直接遍历 raw argument：

- 保留现有测试要求的 token 间精确空白，包括 `S(a  b)` 的双空格；
- 对字符串/字符字面量中的反斜杠和引号按既有规则转义（宏 Engine 内部 Token 与最终 Buffer Token 的 spelling 均为精确字符串原值，字符串化测试直接断言完整字符串 spelling 以验证内部空白，不退化为只检查 kind 或存在性）；
- 结果形成 StringLiteral Token，其 spelling 为精确生成的字符串文本（由 Session 持有合成文本），进入最终输出 Buffer 后保持同一文本；
- 不预展开参数。

若以后修正为 GCC/ISO 的空白折叠，必须作为独立语义修改更新测试，不在本算法切换中暗中进行。

### 10.3 Token 粘贴

`##` 链按左到右处理：

1. 取左右 raw spelling；
2. 拼接 QChar 序列到临时 QString；
3. 用 UnifiedLexer 的 `lexPastedToken()` 重新扫描，必须恰好得到一个预处理 Token；
4. 最终 spelling 由 Session 持有，结果继承左侧精确前导空白和最外层调用的 effective location；
5. 将结果放回 substitution，再继续处理下一个 `##`。

参数在粘贴前不预展开，因此 `P(A,y)→Ay`；外层普通参数预展开后，两层 `CAT(A,y)` 可得到 `Xy`。粘贴结果进入重扫，若 `Ay` 是宏则继续展开。

无效粘贴不得把拼接 QChar 序列伪装成合法 Token。旧 `PpExpander::mergeTokens()` 在重扫不恰好一个 Token 时保留合并文本为 opaque Punct（`ppexpander.cpp:509-529`）；步骤 3 固定映射为 `kind == Operator`、spelling 为合并文本，并由新测试直接断言，不新增错误码或诊断框架。

## 11. 可变参数

- `__VA_ARGS__` 使用合并后的 variadic raw/expanded range。
- variadic 是否为空按 raw Token 判断，与普通参数预展开结果分开。
- `__VA_OPT__` 使用编译期范围；为空时跳过完整嵌套范围，非空时按普通 replacement 重扫。
- GNU `, ## __VA_ARGS__` 在空 variadic 时删除逗号，非空时保留逗号和参数。
- 多次使用同一 variadic 参数复用同次调用的预展开结果，但各替换位置独立设置首 Token 空白。

## 12. 条件表达式算法

### 12.1 两阶段但无中间文本

逻辑上仍分为宏展开和整数表达式求值，物理上共享 Cursor：

```text
DirectiveEngine
→ ConditionTokenCursor（处理 defined/has_include/has_builtin 和宏）
→ Pratt/递归下降整数求值器
```

求值器按需读取 Token，不生成完整展开字符串，也不构造多份 QVector。

### 12.2 标识符规则

- `defined X` / `defined(X)` 在普通宏展开前处理；
- `__has_include*`、`__has_builtin` 由指令环境回答；
- 其余标识符先按宏规则展开；
- 展开后仍未定义的标识符按条件规则变为 0；
- C/C++ 的 true/false 和 alternative tokens 按当前语言配置处理；
- Replay 校验继续使用进入边界时的完整用户宏快照，不新增逐标识符依赖表，也不改变现有失效粒度。

### 12.3 短路

短路只抑制运算副作用和错误，不跳过 Token 消费：

```text
evaluateExpression(emitValue=true/false)
```

例如 `0 && rhs`、`1 || rhs` 仍读取并按宏规则展开 rhs，但不执行 rhs 的除零等求值错误。条件表达式 `?:` 同理，两个分支的语法和 Token 都必须消费。

整数运算使用旧 PpConditionEvaluator 的 qlonglong、数字后缀转换、字符转义/多字符累积和除零为 0 口径（`cpppreprocessor.cpp:105-170,215-247`）；不能因流式化改变溢出、无效表达式或字符常量结果。完整内建表与兼容细节见步骤 3 文档第 8 节。

## 13. include 与 Replay 协作

### 13.1 实际扫描

include 操作数先按指令语境处理：

1. 直接 `<...>`/`"..."` 形式与宏展开后的操作数都调用唯一 `readHeaderNameOperand()`：按 Token spelling 和 Token 间精确 leadingWhitespace 取得完整 header-name，保留角括号内空格，不调用面向显示的 joinTokens，也不另设原始行截取路径。
2. 其它形式先进行宏展开，再把结果交给同一个 readHeaderNameOperand；不能使用面向显示的 `joinTokens()` 代替该算法。
3. `#include`、`#include_next` 和 `__has_include*` 使用既有路径搜索规则，其中 include_next 从当前搜索目录之后继续。

进入实际 include：

1. 记录父文件依赖和 occurrence。
2. 发出 Whitespace Enter 边界 Token（spelling 为空白），并追加 UnifiedFileBoundary{kind=Enter,targetFileId=子文件,targetLine=0,occurrence,boundaryAncestor} 侧表项，不再拼接或输出 `#include path:-1` 字符串。
3. 扫描子文件，聚合该 occurrence 最终 define/undef。
4. 返回时发出 Return Whitespace 边界 Token（spelling 为空白），侧表 targetFileId 为父文件，targetLine 为父文件 include 逻辑指令**起始物理行 + 1** 的 0-based 行号——与旧实现 `parsedFile->index + 1` 传给位置追踪器的口径一致，见 `cpppreprocessor.cpp:1364,1377-1379`；同时把父文件 SourceCursor 恢复到保存的 checkpoint。checkpoint 必须定位在**整个 include 逻辑指令最后一个物理行的末尾之后**（直接源形式跳过全部反斜杠续行；宏展开形式（如 `#include MACRO` 或 `#include` 指令行带反斜杠续行再接宏名）的父文件源游标同样恢复到父文件原逻辑指令最后一个物理行末尾之后），绝不能从 Return targetLine 反推游标位置。后续代码 Token 的物理 line 由 SourceCursor 当前位置直接给出，不依赖 Return targetLine 累加。
5. 把 occurrence 的路径追加到本轮 boundaryPrefix。

header guard/once-only no-op 不追加 Replay 前缀。

### 13.2 Replay 命中

按 occurrence 顺序校验：

- 文件及 include 闭包版本；
- 用户宏快照；
- 有序 boundaryPrefix；
- occurrence 数量与栈上重入限制。

命中后（旧代码证据：`openInclude()` 在 `cpppreprocessor.cpp:1230-1232` 返回，早于 `:1316-1328` 的压栈/Enter，故不会执行 closeInclude 发 Return）：

1. 先插入聚合 defines，再按聚合 undefines 删除 Session 宏；恢复的 Define replacement 完全自持，不引用旧 Session。
2. 把 occurrence 及其 include 闭包标记为本轮逻辑生效文件。
3. 把路径追加到本轮 boundaryPrefix。
4. 在 TokenBatch 元数据记录 Replay 生效集合。
5. 不读取子树，不生成该子树的 Declaration、Directive 或 Enter/Return `Whitespace` 边界 Token，不重建 Statement。

因此后续 Token 的宏环境等价于全扫，而 StatementModel 继续使用上次构建结果。CppParser 清理/构建只依据冻结 Batch 元数据，不因为 Buffer 缺少这些声明而删除旧 Statement。

校验失败沿用现有整体重启，不逐项混用 replay/rescan。重启只发生在 Batch 冻结前，被丢弃轮次不得清理或构建 Statement。

## 14. 语义 Token 保存与显示拼接

### 14.1 语义输入的分类处理

DeclarationParser 消费冻结 TokenBuffer 时，不再调用 `readConsumedText()` 把待求值输入拼成中间 QString。各字段按总体设计 2.3 的分类处理：

- 模板类型实参、`TypeInfo`、`templatePattern`、trailing return 和 base clause 直接建立结构；
- `fullName/qualifiedName/normalizedArgs` 继续生成规范语义 QString，`normalizedArgs` 由结构化参数生成，本次不改成另一套结构化签名体系；
- 函数/模板默认实参、requires/noexcept、未求值 constexpr 初始化器、非类型模板实参和参与推导的数组边界保留 UnifiedTokenRange，并在 Statement 建立时物化为持久 TokenList；
- auto、range-for、lambda return、普通初始化器和 enum 构建期表达式只保留 Session UnifiedTokenRange，构建完成后不持久保存。

`qualifiedNameText` 等仍作为规范语义输入使用的 QString 可以保留，但不得因此再次经过“拼显示文本→重新 Tokenize”。规范语义字符串、待求值 TokenList 和显示文本分别建模。

### 14.2 跨 Session 的选择性物化

只有上述持久待求值字段执行 `materializeTokenList(range)`：

1. Range 的起止都是 `UnifiedTokenCheckpoint{index,greaterConsumed}`；为子范围分配 TokenList，并建立旧 index → 新 index 映射。
2. 每个 Token 按值取得自己的 QString spelling（字面量为完整原始字面量 spelling）、effective fileName 和 SourcePosition；不保存 SourceFile、Define、合成文本所有者或 Session 指针。
3. matchIndex 指向子范围内部时重设为新下标；指向外部时按既有 FileEnd/Unmatched 规则处理，不能保留旧 Buffer 下标。
4. 起止 checkpoint 半消费的 `>>` 按实际消费情况生成一个或两个 `>` Token，再重设配对；这些 `>` Token 的 spelling/effective location 继承自原 `>>` Token，Legacy Token 不保存 greaterConsumed 临时状态。
5. 子范围通常不得包含 `Whitespace` 边界 Token/Directive；确有兼容场景时，其边界属性与 payload 也必须完整自持，不能引用 Batch 侧表。
6. Session 结束后，TokenList 独立用于 Resolver、导航和显示。

完整 TU 不执行 Legacy TokenList 物化。复制的是必要的持久语义 Token，而不是先拼 Declaration 字符串再解析。

### 14.3 仅在显示时拼接

`spellTokensForDisplay(tokens)` 只服务 pretty print、parser hint、function tip、class browser 等显示路径：

1. 遍历 TokenList，或 Session 内直接遍历 UnifiedTokenRange；字符串/字符字面量直接拼接原始字面量 spelling，跳过边界 `Whitespace` Token 的边界属性。
2. 正确处理 `>>` 拆分。
3. 前一文本尾字符与下一文本首字符均为 word-like 时插入一个空格。
4. 其它情况使用规范化显示空白，不读取 sourceLines。
5. 返回本次显示所需 QString，不作为语义解析输入缓存。

### 14.4 与宏空白算法分离

显示拼接、宏字符串化和 Token 粘贴是三种不同算法：

- 显示拼接：生成规范可读文本；
- 字符串化：保持当前 raw 参数空白与转义行为；
- 粘贴：无分隔拼接并重新词法扫描。

不得为复用一个 `joinTokens()` 而混淆三者的空白规则。

## 15. 停止、错误与资源上界

- SourceCursor、include 循环、参数收集和 context 泵都检查 stop。
- include 深度、扫描文件数和宏展开 Token 数使用明确上限；达到上限属于真实停止，不转成 Replay 重启。
- 不完整调用、无效粘贴、未闭合字符串/注释和未配对括号保留现有可观察错误恢复。
- 每次宏调用 raw/expanded 参数在调用结束或 substitution context 不再引用后释放；持久 Define replacement 不随调用释放。
- 最终 TokenBuffer 的内存复杂度为 O(实际输出 Token)，普通 spelling view 不复制源字符；合成文本额外占用 O(合成 UTF-16 code unit 数)，临时参数 Buffer 不计入最终 Buffer 生命周期。
- Batch 冻结后 Parser lookahead 只移动下标，不增加 Token 或文本存储。

## 16. 复杂度

设源 Token 数为 N，宏展开后输出 Token 数为 M：

- SourceCursor：O(源 UTF-16 code unit 数)。
- 宏文本查找：平均 O(标识符 UTF-16 code unit 数)，取得 Define 后活动状态按指针平均 O(1)；不引入 Pool 插入成本。
- TokenBuffer 生成追加均摊 O(1)；冻结后的 peek/restore 为 O(1)；配对填充均摊 O(1)。
- 宏展开：O(M + replacement entry 数 + 粘贴 Token 的 QChar 数)。
- 每次调用参数预展开：每个参数最多一次，不因同一参数出现 K 次而重复 K 次。
- 条件求值：O(条件 Token 数)。
- Replay 命中：O(include 闭包大小 + 聚合 define/undef)，与子树 Token 数无关。

## 17. 核心算法测试矩阵

### SourceCursor

- 反斜杠换行及既有尾空白；
- 拼接内标识符、宏名和字面量的合成 spelling；
- 物理 spelling/effective 位置与逻辑输出行；
- 跨行块注释后的 BOL 指令；
- 字符串/raw string 中伪注释、伪指令和用户定义后缀；
- 非活动分支中的嵌套条件；
- 非 ASCII 标识符与 UTF-16 列；
- 普通 view、Define 自有文本和 Session 合成文本的生命周期。

### Buffer/Cursor

- 冻结后的任意 lookahead 和 restore；
- `>>` 两次 consumeGreater 和 checkpoint；
- 边界 Whitespace Token 的 boundaryIndex、UnifiedFileBoundary targetFileId/targetLine/kind/occurrence/boundaryAncestor（无 `#include` 文本 Token）；普通空白只进 leadingWhitespace，不出现非边界 Whitespace Token；TokenKind 仅新增 Whitespace 枚举值；
- 多行续行 include（0-based 物理行号）：行 0 为 `#include \`，行 1 为 `"inc.h"`，行 2 为 `int after_inc;`。Enter 侧表 targetLine 为 0；Return 侧表 targetLine 为 1（逻辑指令起始行 0 + 1），SourceCursor 恢复到物理行 2 行首，`int after_inc;` 各 Token 的 line == 2 且整行 Token 序列精确为 `{int, after_inc, ;}`，续行中的 `"inc.h"` 不进入普通代码 Token。
- 字符串/raw string/字符字面量在最终 Buffer 保留完整原始 spelling、`kind` 不变，跨行 raw string 后位置正确，`sizeof` 与字符常量求值结果与旧实现一致；
- 半消费 `>>` 的持久 TokenList 物化及 matchIndex 重映射；
- CppCompatibilityFilter 在配对前过滤 attribute；
- 冻结后的 SameFile/CrossFile/FileEnd 配对与 skipToMatch；
- include 返回处未配对括号；
- Replay 命中场景中跨 replayed 子树的未配对括号按 FileEnd 处理；
- Parser lookahead、restore 和 skipToMatch 不触发宏、include、Replay 或文件读取副作用；
- Replay 重启只丢弃未冻结 TokenBatch，不产生或清理 Statement。

### 宏算法

完整迁移现有测试，并重点覆盖：

- A→B 函数宏链式重扫；
- F↔G、N↔TEST；
- raw `#`/`##` 与普通 expanded 同参数混用；
- 精确前导空白及字符串化双空格；
- 字符串化参数含注释时的逻辑分隔空白（如 `S(a /* c */ b)`）；
- 参数出现多次只预展开一次；
- 空参数、零参数、缺参数和不完整调用；
- 多层 CAT、粘贴链和粘贴结果重扫；
- variadic、GNU comma paste、嵌套 __VA_OPT__；
- 多行调用及函数宏名后非 `(` push-back；
- 活动宏计数与 NoExpand 在嵌套参数泵中的保留；
- 宏生成声明使用最外层调用点的 file/range/ancestor；
- 直接 header-name、宏 include 操作数和 `__has_include*` 路径解析。

### 条件与 Replay

- defined 两种形式、未定义标识符和 alternative tokens；
- `0 &&`、`1 ||`、`?:` 仍消费并按宏规则展开 Token，但不执行被短路运算；
- Replay 后下一/include 边界使用恢复后的完整用户宏环境；
- 第一 Session 销毁后 Replay Define replacement 仍可使用；
- Replay 不生成子树 Declaration、Directive 或 Enter/Return `Whitespace` 边界 Token，Statement 不重复；
- occurrence/prefix/include 顺序变化触发整体重启，重启轮次不影响 StatementModel。

## 18. 测试门禁与原型验证

必须先完成总体设计 8.5 的全部测试先行标准，才能开始生产实现或原型。原型不得先删旧实现，也不得通过修改既有测试预期证明可行性。

以下性能判断均未预先假定收益，必须测量：

- append-only TokenBuffer 的生成扩容、冻结配对和 Parser 随机访问成本；
- 非 owning spelling view 相比 QString Token 的分配收益及 SourceFile 生命周期成本；
- Session 合成 QString 的数量和分配成本；只有成为显著热点才另案评估合成文本 arena；
- 持久语义字段选择性物化 TokenList 的复制成本；
- TokenSequence 输入适配相对原 TokenList 的访问成本；
- 活动宏计数 + NoExpand 与全部既有宏语义测试的一致性；
- 流式条件求值相对现有完整 TokenVector 的收益；
- Replay 无 Declaration Token 时冻结 Batch 元数据是否覆盖全部清理路径。

IdentifierPool 不在当前原型范围内，其未来重评条件见 6.3。只有算法不变量、测试迁移和全量语义验证完成后，才进入主路径切换。
