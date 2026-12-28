# CppPreprocessor 跨边界 Replay 设计

> 本文描述当前实现的设计与正确性约束。正确性优先于性能；任何缓存都必须能证明结果等价，并能通过测试证明缓存确实命中。

## 1. 目标与范围

预处理管线由 `preprocess` 一步完成词法扫描与宏展开并直接产出 `session.tokens`（`PreprocessedToken` 列表），随后由声明解析与 Statement 构建消费。本文处理：

- 单次预处理的 Session 状态与跨轮 Registry 数据分离；
- include 扫描、replay、include 保护和失效的统一规则；
- Statement 的实际文件与跨边界祖先双重归属；
- Session 文件内容缓存，以及 include 路径解析和 replay 缓存的复用。

预处理只保留统一 Token 流主路径；Legacy 文本预处理（`preprocess`/`session.result`）与 `PpTokenizer`/`PpExpander` 已移除，独立 `CppTokenizer` 仅保留用于非预处理场景的独立词法分析。

硬性验收条件：边界外用户宏、跨边界包含前缀和文件内容均未变化时，`bits/stdc++.h` 不得因 reparse 被重新扫描。

## 2. 术语与生命周期

- **Session**：一次 `preprocess` 的临时状态，包括 include 栈、分支栈、宏表 `macroIndex`、最终 `tokens` 列表、`tokenPool` arena、本轮有序跨边界前缀和文件内容缓存。每轮从空状态开始。
- **Registry**：跨 preprocess 轮次保留的派生分析结果，包括文件记录、include 闭包、replay 记录和延迟失效集合。
- **Configuration**：调用方提供的项目上下文和输入配置，包括项目文件、include 路径、hard defines 和扫描选项；唯一 `CppParsingOptions` 保存解析语言、编译器类型、C 标准和 C++ 标准。它们不属于解析产生的 Registry。
- **边界外文件**：当前 TU 根文件和项目文件。被编辑器作为根打开的文件始终属于边界外。
- **边界内文件**：编译器 include 路径中的文件，以及通过 include 路径找到但不属于项目的文件。非项目文件位于项目 include 路径中时仍属于边界内。
- **跨边界头文件**：由边界外文件直接或经边界外文件链包含进入的边界内文件。直接作为根打开的系统文件也构成一次跨边界进入。
- **跨边界前缀**：本轮 preprocessing 中，跨边界记录生效的完整有序路径序列。重扫和 replay 都会使记录生效；保护导致的 no-op 不会。
- **用户宏状态**：进入边界时可见的非 hard-defined 宏，包括宏名、参数和替换内容；“未定义”也是状态。编译器或编译参数变化由 IDE reset parser，不在 include 时比较 hard define。
- **实际文件**：define/declare statement 文本所在文件，可以是边界内子树文件或无保护的 `.tpl`。
- **跨边界祖先**：使该 statement 在本轮生效的跨边界头文件。边界外 statement 的祖先为空。

边界内文件继续包含边界内文件属于系统子树内部包含，不追加跨边界前缀。边界外文件之间的包含也不追加。正常代码不存在边界内→边界外包含；若出现，必须记录诊断并补充测试，不能静默生成错误归属。

## 3. 数据归属

每份持久数据只有一个归属。按实际文件查询的信息不能并入 boundary 记录；仅供 replay 使用的信息也不能为了复用 FileInfo 而复制到每个实际文件中。

### 3.1 实际文件的 ParsedFileInfo

每个实际文件都有独立的 `ParsedFileInfo`，包括边界内子树文件。它保存：

- 文件名；
- 直接 include 列表和传递 include 闭包；
- 本文件 statement 的弱引用索引和代码作用域；
- 本文件的 using、条件分支可见性；
- 文件自身的 mtime/size 和 include-once 保护状态。

这些信息都有 replay 以外的实际调用方。例如，补全使用 include 闭包和 using，编译器使用直接 include 分析 autolink，class browser 按文件读取 statement，Editor 和重构按行查询作用域及分支可见性。文件元数据与 FileInfo 同样按实际文件确定身份和生命周期，因此直接归入 FileInfo，不另建一张重复索引。

include 闭包也用于级联失效，但它不是 replay 条件本身。保护状态是文件内容固有属性，文件变化时随 stamp 一起失效并重新检测；不能通过 Session 的 processed/filesCouldRepeatInclude 状态反推。

### 3.2 ReplayRecord

只为边界外文件和跨边界头文件建立 `ReplayRecord`。边界内子树文件不建立独立 ReplayRecord，而是使用其跨边界祖先的记录。

ReplayRecord 按实际生效顺序保存多个 ReplayOccurrence，每项只描述一次 occurrence：

- 进入时的用户宏状态及有序跨边界前缀；
- 该 occurrence 实际形成的传递 include 闭包；
- 该 occurrence 的聚合 define/undef，用于 replay 恢复宏环境及记录失效时撤销或恢复宏。

同一文件在同一 TU 中重复出现时，第 N 次实际包含对应第 N 条 occurrence；保护 no-op 不占序号。define/undef 保持聚合结果语义，不另存逐文件副本或宏操作序列。每条 occurrence 都记录自身的最终 undef 效果，包括取消先前 occurrence 在同名文件中恢复的宏。Record 不复制 directIncludes 或 Statement 索引；Statement 清理仍使用 StatementOccurrence 和 FileInfo 的现有来源索引。

### 3.3 Registry

Registry 只保存以下跨轮状态：

- `fileInfos`：实际文件名到 ParsedFileInfo 的映射；
- `replayRecords`：replay 根文件名到 ReplayRecord 的映射；
- `pendingInvalidations`：include 栈重入期间的延迟失效集合。

replayRecords 的 key 就是当前有效的 replay 根集合，不再维护同义的 scannedFiles。文件元数据也如上所述并入 FileInfo，不保留独立的 fileMetadata 映射。

Project files、include 路径、hard defines、`CppParsingOptions` 和扫描选项属于 Configuration，与 Registry 并列保存。清理 Registry 不得隐式清空这些输入配置；完整 reset 清 project files、include paths 和 hard defines，并重置编译器类型、C 标准和 C++ 版本，保留当前解析语言、扫描选项、include 最大嵌套深度和回调。

### 3.4 Statement 位置与归属

所有 Statement 使用 `StatementOccurrence` 记录一次源码出现的实际文件、SourceRange、跨边界祖先和声明属性。declaration 是可多值集合，definition 保存当前唯一位置及 `HasDefinition`，不重复存入 declarations。导航时通过辅助函数选择位置：declaration 导航优先当前文件中的 declaration，其次使用其它 declaration，最后才回退 definition；definition 导航只接受实际 definition。

StatementBuilder 始终把 statement 和 scope 写入实际文件的 FileInfo；StatementModel 通过 owning scope tree 持有 Statement，FileInfo 只保存弱引用索引。每个 declaration 文件和 definition 文件都登记索引。扫描需要新建 FileInfo 时，先把被替换的旧 FileInfo 保存到 Session::previousFileInfos；replay 重启保留最早旧快照。Builder 前按当前 include 闭包和这些旧快照清理对应 occurrence，不能因新 FileInfo 尚未建立 Statement 索引而扫描全局模型。

失效按 occurrence 和 definition 分别处理：

- declaration 失效：只删除受影响的 occurrences 及其 FileInfo 索引，definition 保持不变；
- definition 失效：清空 definition、清除 `HasDefinition` 和对应 FileInfo 索引，保留 declarations，不得用 declaration 回填 definition；
- declarations 和 definition 都不存在时才删除普通 Statement。只有 declaration 而 definition 不存在时，definition occurrence 保持为空。

namespace 的每次出现都登记为 declaration occurrence，剩余 occurrences 决定其展示位置和 inline 属性；删除 occurrence 后重算，数量为零时删除 Statement。

继承产生的成员 Statement 复制被继承成员的声明侧、定义侧归属，不能使用复制时的当前文件或空祖先。父类处理、别名解析和继承覆盖通过 Statement 的跨边界祖先定位 ReplayRecord；按实际文件查询时则使用该文件的 FileInfo。每个 occurrence 只有一个当前跨边界祖先，失效时不转移所有权。

## 4. 每轮处理流程

### 4.1 开始预处理

- 在任何失效或修改之前，捕获当前 root 的边界外 include 集合、上次涉及的系统 ReplayRecord 及其 occurrence 数量；本次校验期间旧快照保持只读。
- 创建新的 Session，恢复 hard define，并保存本次开始前的全部 Record 快照。是否使用上次 occurrence 只由该快照决定，不能根据本轮 Registry 中是否已创建同名 Record 判断。
- 根文件按边界外文件处理；其上一轮记录先按 Parser 的编辑/失效流程处理。已因真实内容变化删除的旧 Record 转为新建，不因缺少旧结果而请求 replay 重启。
- 磁盘文件以 mtime/size 检测外部变化。文件变化后，其自身及所有依赖它的记录均不可靠，必须级联失效。
- 编辑器提供的内容不以磁盘缓存代替；编辑器修改必须进入现有 invalidate 流程。

### 4.2 include 入口统一顺序

每次进入 include 都按以下顺序处理：

1. 检查 parser reset/stop 状态和最大嵌套深度。深度检查不依赖当前栈是否存在重复文件。
2. 规范化文件名，确定包含者、被包含者和是否跨边界。被包含文件的系统头属性只计算一次，同时用于边界判定和扫描选项；父文件是否位于边界内直接由其 `boundaryEntry`/`boundaryAncestor` 推导，不重复执行路径检查。
3. 更新必要的直接/传递 include 关系；保护导致的 no-op 不追加跨边界前缀。
4. 若 include guard 或 `#pragma once` 使本次包含成为 no-op，直接跳过；不占 occurrence 序号，也不校验宏或前缀。后续包含环境变化不会使保护 no-op 触发重启。
5. 对实际跨边界 occurrence，若上次快照没有该文件 Record，则实际扫描并追加新 occurrence；本轮该文件后续 occurrence 仍走新建/追加，不与本轮刚生成的条件比较。
6. 若上次已有 Record，则按 occurrence 序号检查对应旧项的文件闭包、用户宏和 boundaryPrefix：
   - 全部一致则 replay；
   - 旧项不存在或条件不一致则请求一次整体重启；
   - 已因真实文件变化而删除的旧 Record 不属于校验不一致，按新建处理。
7. 重扫或 replay 使 occurrence 生效后，将完整路径追加到本轮跨边界前缀。
8. preprocess 结束时，只对上次 root 快照中的系统 Record 比较 occurrence 数量。上次存在多余 occurrence 表示只 replay 了前一部分，也必须整体重启；新 Record 不参与旧数量比较。

前缀必须包含 replay 生效的记录；否则首轮记录的前缀在第二轮永远无法匹配。保护 no-op 不能追加，否则“上轮被跳过、本轮首次真正生效”的场景会误命中。不再使用 `allBoundaryEntriesReplayed` 阻止后续 replay；每个旧 occurrence 独立校验，任何不一致统一由整体重启处理。

FileBoundary 同时包含进入文件和子 include 结束后返回包含者两种标记。openInclude 记录进入标记的 boundaryAncestor；closeInclude 生成返回标记时，也必须为包含者追加同一 boundaryAncestor。Parser 按文件消费全部 FileBoundary 的序号读取归属，不能只记录 openInclude 后在越界时把空字符串当成合法边界外归属。

完整 include guard 的宏与重复包含跳过在 Session 级生效，但 guard 闭合必须按当前文件判断。`ParsedFile::guardBranchDepth` 记录 guard 打开前的 Session 分支深度，`-1` 表示非 guard 候选；只有 `#endif` 后恢复到该深度且 guard 宏已定义，才把当前文件标记为 guard 闭合。外层文件尚未结束的条件分支不得阻止内层文件完成 guard 识别。

### 4.3 Replay 与重扫

- Replay 恢复当前 occurrence 的聚合 define/undef，并用其 include 闭包直接标记本轮逻辑生效文件；不重新读取或扫描系统子树，也不递归读取 FileInfo。恢复时先插入聚合 `defines`，再按聚合 `undefines` 删除 Session 宏。这里的 define/undef 都是该 occurrence 子树的最终聚合影响，不是按时间排序的宏操作日志。
- 同一个宏在同一 occurrence 中只能保留一种最终状态：记录新 define 时删除同名 undef，记录新 undef 时删除同名 define。后续 occurrence 的 undef 必须能够取消先前 occurrence 在同名文件中恢复的宏。
- 后续边界入口必须使用完成 define 和 undef 恢复后的 Session 计算用户宏快照。若前一边界 replay 后的宏表与全量扫描一致，后续记录应继续按自身条件校验。
- 有效 occurrence 的 Statement 保留在 StatementMap 中，replay 直接复用，不重复创建。相同输入的稳定 reparse 不得叠加另一轮 Statement。
- 任一旧 occurrence 校验失败时，请求整体重启而非逐项失效重扫。重启失效当前 root、其新旧边界外 include 文件、所有系统 ReplayRecord 及其 include 闭包相关 Statement；无关的其它边界外 root 本地 Statement 保留。
- 只有上次已有 Record 的校验路径可以请求重启。重启后上次快照为空，所有文件自然实际扫描并追加新 occurrence，因此不需要全局模式或重启计数器，也不会循环重启。真实 stop、读取失败和深度/扫描上限不得转化为 replay 重启。
- 同一文件在同一 include 栈中重复出现时，两次包含的宏环境和传递闭包可能不同，不能仅按文件名复用当前栈记录；栈上重入仍不 replay。
- 无保护文件允许按编译器语义重进；保护文件在环上重进是 no-op。所有路径都受统一嵌套深度上限约束。

## 5. 失效规则

文件变化或 replay 校验失败时，失效范围包括：

- 该记录产生的 StatementMap 条目；
- ParsedFileInfo::statements；
- namespace 缓存中的对应条目；
- define/undef 及派生路径/内容缓存；
- include 关系和继承处理状态。

按“声明/定义实际文件 + 对应侧的跨边界祖先”识别 statement。处理 declaration/definition 合并条目时，两侧分别失效；一侧仍有效时保留该侧位置，并维护另一侧位置及 namespace 缓存。

生产环境中 Preprocessor 必须隶属于 Parser，不能脱离 Parser 独立使用。Preprocessor 因 stamp 或 replay 条件自动失效记录时，必须在删除 Registry 记录前通知所属 Parser，由 Parser 使用与显式编辑失效相同的清理入口。只有直接测试 Preprocessor 的单元测试可以不安装失效处理器，此时仅清理 Preprocessor 自身的宏和文件记录。不能在 Preprocessor 中另写一套 Statement 删除规则，也不能等 Registry 记录删除后再让 Parser 推测失效范围。

文件 A 变化时，立即失效集合统一按失效前的内容依赖和顺序依赖计算：

```text
D = {A}
    ∪ {Replay R | A ∈ R 当前 FileInfo 的 include 闭包}
    ∪ {ReplayOccurrence O | A ∈ O 自己的 include 闭包}
    ∪ {ReplayOccurrence O | A ∈ O 的 boundaryPrefix}
只立即失效 D。
```

include 闭包覆盖直接和间接内容包含者；boundaryPrefix 覆盖生效顺序依赖，即使对应记录并不包含 A，也不能继续复用。每条 ReplayOccurrence 保存自己的闭包和有序前缀，因此一次遍历现有 Record 的 occurrence 即可覆盖所有后缀，无需递归扫描 directIncludes、增加索引或执行迭代求闭包。位于 A 之前且不依赖 A 的记录必须保留。

Parser 的显式 `invalidateFileAndDependents()` 表示调用方要求重建整个头文件层级，除上述依赖集合外还加入 A 的旧 include 闭包，保证嵌套 ReplayRecord 与 Statement 同步重建。该额外范围不得下沉到 Preprocessor 的 stamp/replay 自动失效规则，否则会过度失效仍合法的独立 replay。

共享内部头的后续边界记录也按上述规则立即失效，不需要转移 Statement 所有权。真实文件变化导致的局部失效仍先清理对应旧 Statement 和 define/undef；旧 occurrence 条件不一致则使用第 4.3 节的整体重启，不再逐项失效重扫。

不做全局 orphan GC。因内容或前缀依赖而失效的记录不能作为其它 TU 的旧缓存继续 replay；与失效文件无关的旧缓存仍可保留，但不属于当前 TU 的生效集合。当前 TU 的新 include 闭包必须使不再包含的旧 Statement 在该 TU 的上下文查找中不可见。

扫描中的当前栈记录不得立即失效，但失效请求必须保留到扫描结束后执行，不能丢弃。失效操作不得只清 define 而留下 statement，也不得只清 statement 而留下 define。

## 6. 正确性与已知代价

- 用户宏状态捕获包含点可见的非 hard define 差异。
- 有序前缀捕获系统头生效顺序的差异；即使某个头未改变宏表，也不能省略顺序校验。
- 文件内容变化通过编辑失效或 mtime/size 级联失效处理。
- 两个共享 Parser 的根文件以相反顺序包含相同系统头时，切换根文件会重扫相关记录。这是保证正确性的预期代价。
- 多 root 复用以切换时保留并共享 Parser 为前提。Editor 隐藏只停止当前解析，不清空 Registry；显示后按需重解析。
- 跨 TU 的全局 Registry 可能保留由另一 TU 引入的宏和文件记录。它只用于复用可校验的扫描结果，不代表各 TU 的宏集合天然隔离。
- 对普通库用户，优先保证公开接口在 StatementMap 中完整可见；不能为了命中率接受符号丢失。

## 7. 缓存与性能

Replay 正确后再处理其它缓存：

- **Session 源行缓冲与内容缓存**：`sourceLineStorage` 保存源文件行字符串，负责让 token 的 `QStringView` `text`/`leadingSpace` 在 include 关闭后继续有效直到 Session 结束；非保护文件关文件时把行列表写入 `rawLinesCache`，同一 Session 再次读取同一非保护文件时一次 `constFind` 命中直接复用行列表（不读磁盘、不重切行）。fallback 文件读取使用 `readFileLinesWithBacking`（位于 `redpanda_qt_utils/qt_utils/utils.h` 的共享函数）：字节缓冲只 `readAll()` 一次（去掉前置 `exists()` stat），按原顺序在同一字节缓冲上尝试 UTF-8 与编码回退，解码后的原始内容 `QString` backing 存入 `sourceTextStorage`（与 Session 同寿），行列表元素用 `QString::fromRawData` 直接切片指向 backing（`` 只减长度不复制字符，行视图靠 backing 保活）。每轮 preprocess 开始时 Session 重置清空，不做 Registry 级缓存或全局 LRU。
- **include 路径解析**：每次按 `#include`/`#include_next` 的有序包含目录列表（`mIncludePathList`，`addIncludePath` 入口已规范化为规整绝对路径）顺序查候选目录（`QDir::exists` 存在性检查）；`#include_next` 通过 `getSystemHeaderFilename` 的 `fromIndex` 起始下标从当前目录下一项继续搜索，不拷贝或 `mid` 切片整个目录列表。当前不维护头文件路径解析缓存。
- **include 目录规范化**：`addIncludePath` 在入口用 `QDir::absolutePath()` 把包含目录转为规整绝对路径（忽略空串并按规范化后字符串去重），`mIncludePathList` 与 `mIncludePaths` 统一存该格式，保证 `#include_next` 目录索引与系统头前缀判断使用同一格式。绝对路径的 `isSystemHeaderFile` 判断为纯词法目录边界匹配（不查磁盘 `exists`），要求目录相等或带 `/` 分隔前缀匹配，避免同前缀兄弟目录误判。
- **文件解码**：文件按字节整块读取并一次解码，再拆分为行；保留空行、CRLF 和末尾换行语义，非法编码仍按原有候选编码顺序重试。
- **词法与扩展过滤**：`SourceTokenCursor` 按行扫描直接产出 `PreprocessedToken`（`text`/`leadingSpace` 为视图，源行内 token 直接切片源行缓冲，跨行拼接与合成文本写入 Session `tokenPool` 的 `QChar` bump arena，跨块扩展不移动地址）。跨行块注释按 Phase 3 规则替换为一个空格：`scanBlockComment` 跨物理行时保持 `mLogicalLine` 不变（逻辑行不因注释内部换行断开，`position` 仍记物理行/列）。BOL `#` 与指令名合并为 `DirectiveHead` 指令头 Token（游标内部使用；写入 `session.tokens` 的 `#define`/`#undef` 宏语句记录 Token 仍用 `Preprocessor`，与 `CppTokenizer` 的整行指令 token 一致）；游标字符级推进统一走内联 `peekChar()`/`advanceChar()`（`advanceChar` 前进一步并跳过 `\` 续行、返回是否跨过续行）与 `advanceLine()`（跨非续行物理行并跳过行首续行），token 内跨续行由 `advanceTokenChar` 按返回标志切分文本段写入 `SegmentAccumulator` 合并；纯空白段、单行 BMP 标识符段和 `scanDirectiveHead` 的指令名段不含 `\`，在同一段内连续扫描后一次性推进 `mCol` 并在段末统一 `skipSplices()`（跨 splice 时按段末位置切分文本段），代理对和非 ASCII 码元仍回退 `advanceTokenChar`/`advanceChar` 逐字符路径；`literalQuoteOffset` 在当前行紧邻位置无 `\` 时直接按行缓冲索引判断前缀引号，仅行尾或紧邻 `\` 时回退试推进回滚；探测回滚只走成对 `savePosition()`/`restorePosition()`，不在外部裸写 `mCol`。游标本身只做词法切分，不做扩展过滤，因此 `#define` 等指令操作数先原样收集到本逻辑行尾（含 `\` 续行）。`processDefineDirective` 在生成 `Define.value` 和预编译替换表前对 `operands` 做有界过滤：统一剔除 `__extension__` 与 `__attribute__`/`__attribute`/`alignas`/`_Pragma` 名字本身（后随完整配对 `(...)` 时连同括号内容一起剔除），以及完整配对的 `[[...]]`；`(` 或 `[[` 未闭合时只删上述关键字名字（若有），其余 token 原样保留在 `value` 中。非 define 的代码扩展过滤（`attrSpanStartIndex`/`attrCandidateIndex` 等 `attr` 状态）在宏展开后写入 `session.tokens` 的出口按 include 帧（`FileFrame`）进行：遇到 `[[` 或后随 `(` 的上述关键字记录起始下标并照常追加（区间内 token 不进括号配对栈），到配对的 `]]`/`)` 时 `resize` 回退到起点；`__extension__` 单词直接跳过；区间未闭合时在该指令边界、进出 include 或文件退出前回退到起点；被跳过的前导空白和行首标记合并到下一个可见代码 token。非活跃分支由 `skipToBranchDirective()` 跳到下一行首条件分支指令（`#if`/`#ifdef`/`#ifndef`/`#elif`/`#else`/`#endif` 等 `COND` 指令）：普通非活跃行与非条件指令行通过 `skipRestOfLogicalLine()` 直接跳逻辑行，不做 handler 执行；`skipRestOfLogicalLine()` 内部用原始单 token 步进推进到 `logicalLine` 逻辑行尾，若已 peek 的 token 属于下一逻辑行则保留 peek 不消费，且不跨逻辑行多消费。`processDirective` 在指令处理完成后统一调用 `skipRestOfLogicalLine` 收尾到本逻辑行尾。活跃代码段由 `MacroEngine::expandCursorToSink` 直接把游标作为基础输入帧（`Frame::cursor`）驱动：游标帧用 `peekToken()` 预看并在行首 `DirectiveHead` 或 EOF/停止处退出且不消费该 token，`nextFromFrames` 直接返回游标 token 指针；展开输出经 `TokenOutput` 的函数指针回调直接流式送进 `appendCodeTokenFiltered` 写入 `session.tokens`（出口 `appendToken` 的括号配对只对 `size()==1` 的 Operator 按字符码 `switch` 配对 `{}`/`[]`/`()`，不走 `QStringView == QLatin1String` 的 `compareStrings` 调用），代码 token 从游标到最终 token 列表只物化一次，不设输入/输出中间向量（宏替换帧仍走 arena 块链或预物化 `objectTokens` 数组，参数预展开等需数组的路径仍用局部向量；函数宏预读下一 token 时对游标当前槽做局部副本防覆盖）。公开 `expandTokens`/`expandConditionTokens` 返回数组接口保留给 `__has_include` 参数展开及测试等需要物化结果的调用方。
- **宏定义预编译与替换缓存**：`Define` 保存自持的 `name`/`args`/`value`/`paramNames` 与预编译的 `replacementEntries`（`compileReplacementList` 在定义时生成，函数宏参数名由不依赖词法器的视图切分函数切分）。首次使用时 `preparedReplacementFor` 把替换视图整体拷入 Session `tokenPool` arena 并重绑到该 arena 内，结果按 `Define*` 缓存于 `QHash` 形式的 `mPreparedReplacements`；对象宏同时把 `Kind::Text` 项预物化为连续 `QVector<PreprocessedToken> objectTokens`，每次展开只原地刷新首 token `leadingSpace` 和各 token `fileName`/`position` 后直接以引用帧入栈（`activeExpansionDepth` 保证同一 `Define` 展开期间不重入，共享数组不会被并发活跃帧交叉覆写），不再每次分配 arena 块拷贝替换项；宏重定义生成新 `Define` 对象，缓存自然隔离。原始 `value` 文本仍用于 replay 宏签名、define 保存和 hard-define Statement。
- **参数替换与 Token 粘贴**：函数宏实参在收集缓冲中只存一份 token，参数表记录其在缓冲中的 `[from, to)` 区间下标（收集失败不展开时直接按原缓冲连逗号回放重推），实参在单次调用中按参数独立完成预展开并缓存复用（`__VA_OPT__` 可变参数跳过按需处理）；用于 `#` 或紧邻 `##` 时保留原始 token 拼写或文本。`MacroReplacementEntry` 记录 `pasteBefore`/`pasteAfter`，`##` 粘贴通过 `mergeTokens` 重新词法分类并写入 Session arena，合成后的结果按宏规则重扫。源码 `#define` 指令若替换体首或尾 token 为 `##`，按 GCC 行为直接拒绝该次定义且保留同名旧宏（不更新宏表也不产出 `#define` 语句 token）。 `#`（stringize）按 C 标准把相邻 token 之间的非空 `leadingSpace` 折叠为一个空格写入字面量 `text`，并去掉参数首尾空白。
- **展开帧与块池**：函数宏替换结果及参数回推 token 在 arena 块池中单遍构造（对象宏预物化数组直接以连续 `Frame::items` 引用帧入栈），块大小为 4096 个 `PreprocessedToken`，按 `ArenaBuilder` 的块链组织（嵌套展开各自取块链不穿插）；`Frame` 对块链存块游标跨块推进、对连续数组直接按下标推进，`nextFromFrames` 均返回 `const PreprocessedToken*` 不拷 token。`TokenArena` 的 `reset()` 只把各块写入 `count` 和池取块游标清零，**不释放块内存、也不析构槽位对象**：每块 `[0, constructed)` 的槽位自首次 placement new 起始终存活（`count <= constructed` 恒成立），后续轮次复用只走 `operator=`（由赋值操作释放旧 `fileName` 引用），且不引用 `[count, constructed)` 槽位的帧在 `reset()` 前均已弹出；`~PreprocessedToken()` 只在 `~TokenArena()` 对每块 `[0, constructed)` 统一执行一次。后续改动不得在 `append`/`emplace`/paste 移除或 `reset()` 中显式析构或覆盖 placement-new 已构造槽位。替换 token 的 `fileName` 和 `position` 在构造结束后统一遍历块链一次填好。`noExpand` 与 `Define::activeExpansionDepth` 维持递归宏抑制语义。
- **宏查找与蓝漆**：Session 只维护一张宏表 `macroIndex`（`FixedQStringViewHashMap<PDefine>`，`qt_utils/stringviewhashmap.h` 中另有不保证槽位地址稳定、自动扩容的 `QStringViewHashMap<T>` 供语法高亮等场景使用；统一宏查找、`#ifdef`/`defined`、include guard、`#undef` 与 `userMacroSnapshot` 均走此表）：固定容量（Session 预分配 65536 槽，一次 `reserve` 后永不 rehash，`insert`/`resize` 在预留容量内进行，槽位地址在整个 map 生命周期内不变），tombstone 保留原 `key` 且只供同名 key 原位复活、绝不给其它名字复用；另存紧凑的已分配槽位下标列表 `mKeyIndices`（仅在无 key 新桶 state 0→1 时追加，`clear()` 同步清空），`forEach` 只遍历活跃槽而不扫描稀疏槽数组。`PreprocessedToken.identifierHash` 在游标切出标识符时一次算好（`##` 粘贴结果同步更新），宏查找用预计算 hash 经 `valuePtr` 直接取内部槽位的 `PDefine` 地址，绕过 `std::function` 回调且未命中零拷贝。蓝漆用 `Define::activeExpansionDepth` 运行期计数随 context 压入/弹出增减，不查哈希表。
- **条件表达式求值**：`#if`/`#elif` 的 token 由 `ConditionTokenCursor` 在条件模式下通过 `MacroEngine` 惰性泵送展开，`ConditionEvaluator` 直接读取展开的 `PreprocessedToken` 按优先级递归求值（`peekToken` 在头文件类内联定义，缓存非空判断直接内联到各优先级分支）。整数/字符字面量直接从 `QStringView` 解析后缀与进制，不分配临时 `QString`。内部 `evaluate` 参数区分计算与仅推进：`0 && rhs`、`1 || rhs` 以及 `?:` 的未选分支以 `false` 递归，定位外层运算符但不执行除零等运算。`defined`、alternative tokens（`and`/`or` 等）及 `__has_builtin`/`__has_include` 走统一宏引擎条件分支与内建支持表。`__has_builtin` 的 GCC 表只登记解析/求值后端已实现的内建名（基础 3 项、`__add_lvalue_reference`/`__add_rvalue_reference`/`__add_pointer`/`__remove_extent`/`__remove_reference`/`__remove_cv`/`__remove_cvref`/`__remove_pointer`/`__remove_all_extents`/`__decay` 这 10 个类型内建，以及 `__is_pointer`/`__is_reference`/`__is_const`/`__is_volatile`/`__is_function`/`__is_object`/`__is_convertible`/`__array_rank`/`__is_member_pointer`/`__is_member_object_pointer`/`__is_member_function_pointer` 这些值 trait，以及尖括号类型内建 `__type_pack_element`），未实现的内建不报 1，避免预处理切到后端无法消费的 libstdc++ 内建分支。
- 性能验收记录首扫、reparse 和缓存命中。正确性测试失败时不得以性能数据替代验收。preprocessor 和完整 parse 的性能测量以独立新进程连续运行两次并采用第二次结果，排除系统文件缓存 miss；同一进程内的 reparse 只用于测量 Parser 自身缓存行为，不能替代该基线。

正式基线、逐轮对照和优化结果统一由 `docs/profile/README.md` 索引，不在本文复制性能数字。性能比较必须保持相同工具链和输入，并同时验证缓存命中、Statement 数量及公开接口完整性。

## 8. 验证

- 场景和正确性证明见 `testing/replay-scenarios.md`。
- 每个场景同时检查预处理结果、defines、StatementMap 和 scan/replay/skip/invalidate 计数。
- 分别构造边界外文件、跨边界入口及其边界内子文件，逐文件验证 include 列表与闭包、statement、scope、using、分支和文件元数据；不得再把子文件信息并入 boundary FileInfo。
- 对每个 replay 根的每条 occurrence 验证用户宏快照、有序跨边界前缀、include 闭包、聚合 define/undef 和 replay 恢复结果；Registry 不重复维护 replay 根集合或文件元数据索引。
- 声明位置和定义位置按边界外、跨边界入口、边界内做 3×3 交叉组合。每种组合均验证首次 parse、稳定 reparse、声明侧失效、定义侧失效及恢复后的 statement 和逐文件索引；只失效一侧时，另一侧的 FileInfo 索引必须保留。
- 使用无 replay 的全量扫描作为 oracle；结果一致但发生全扫的用例仍算失败。
- 标准库公开接口验收测试由独立 CMake 开关控制，默认关闭。本机启用方式：配置时添加 `-DREDPANDA_PARSER_STDLIB_TEST=ON -DREDPANDA_PARSER_STDLIB_MINGW_ROOT=D:/mingw`，然后运行 `test-cppparser --suite=TestCppParserStandardLibrary test_bits_stdcpp_not_rescanned_on_stable_reparse test_standard_library_public_api_complete`。
- 完整 `test-cppparser`、`test-editor` 和真实 IDE 编辑/切换/重解析均通过后，才能进行性能验收。
