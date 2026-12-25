# 统一 Token 流步骤 1–2：基础模型与 SourceCursor 接口、测试落点

状态：可编码详细设计，尚未实施。总体约束见 `unified-token-stream-design.md`，算法不变量见 `unified-token-stream-core-algorithms.md`，固定测试编号见 `unified-token-stream-test-migration.md`。本文只覆盖步骤 1 和步骤 2，不接入旧预处理或 Parser 主路径。

## 1. 目标、非目标与命名

### 1.1 目标

1. 固定步骤 1 的头文件级类型、所有权、冻结、配对和只读 Cursor 契约。
2. 固定步骤 2 的单文件拉取式词法扫描契约，覆盖 P-SC-01..16。
3. 测试先写、预期先固定；步骤 1 测试不依赖 SourceCursor，步骤 2 不依赖 DirectiveEngine/MacroEngine。
4. 保留独立 `CppTokenizer`、`CppTokenCursor`、旧 `CppPreprocessor` 和 `CppParser` 的行为与主路径。

### 1.2 非目标

- 不实现 include、条件分支、宏展开、Directive payload、CppCompatibilityFilter、Replay 或失效。
- 不实现 `materializeTokenList()`、`spellTokensForDisplay()` 或 `TokenSequence`；它们属于步骤 4。
- 不修改旧 `TokenRange`，不引入 IdentifierPool、全量 QChar arena、UTF-8 转换、错误码框架或新的运行时开关。
- 不让 SourceCursor 生成文件边界 `Whitespace` Token，不让它输出完整 expanded 文本。

### 1.3 唯一命名

后续文档和代码统一使用以下名字，不再混用 `MacroTokenBuffer`、`TokenBuffer`、`SourceToken` 等别名：

| 名字 | 职责 |
| --- | --- |
| `SourceFileId` / `SourceFile` / `SourceManager` | 文件身份、不可变行文本、Session 合成文本所有权 |
| `UnifiedSourceLocation` | `SourceFileId + SourcePosition` |
| `UnifiedToken` | 生成期及冻结 Buffer 共用的 Token 值 |
| `UnifiedFileBoundary` / `UnifiedBoundaryKind` | Buffer 内、Batch 随附的边界侧表项 |
| `UnifiedTokenBuffer` | append-only Token 与边界侧表，冻结后只读 |
| `UnifiedTokenBatch` | 拥有 SourceManager 和 UnifiedTokenBuffer 的 Session 对象 |
| `UnifiedTokenCheckpoint` / `UnifiedTokenRange` | 只读下标状态与 Session 范围 |
| `UnifiedTokenCursor` | 冻结 Buffer 的只读 Cursor |
| `UnifiedSourceCursor` | 单文件源码词法拉取 Cursor |
| `UnifiedSourceLineLayout` | SourceCursor 的逐物理行尾部空白侧表 |
| `UnifiedDefine` | 步骤 1 仅验证自持 replacement 文本的新模型，不接入旧 `Define` |

`UnifiedSourceCursor` 和 `UnifiedTokenCursor` 是两种不同组件，任何测试、文档或接口不得简写成同一个 `Cursor`。

## 2. 已核实现状与证据

- `CppTokenizer::TokenKind` 当前为 `Identifier..FileEnd` 九个值，`Token` 持有 `QString text`、位置、`matchIndex`、kind 和 `QString fileName`，`TokenList` 是 `QVector<Token>`：`RedPandaIDE/src/parser/cpptokenizer.h:31-51`。
- 独立 `CppTokenizer` 的数字扫描把标识符后续字符、`.` 和无条件出现的 `'` 纳入 pp-number；只有前一字符是 `e/E`，或十六进制中为 `p/P`，才纳入正负号：`RedPandaIDE/src/parser/cpptokenizer.cpp:396-434`。`numberTokenKind()` 使用 `.`、非十六进制 `e/E/f/F`、十六进制 `p/P` 判浮点：`:142-153`。
- 普通/字符字面量在扫描结束后继续读取 `cppIdPartCodePointLen()`，所以 UDL 后缀进入同一 spelling；raw string 在独立 CppTokenizer 中允许跨行：`:436-468`。PpTokenizer 的 16 字符 delimiter 校验和非法 raw 回退见 `RedPandaIDE/src/parser/pptoken.cpp:166-194`。
- 最长匹配标点表与单 UTF-16 code unit 回退见 `RedPandaIDE/src/parser/cpptokenizer.cpp:490-547`。P-SC-12 列出的多字符运算符经逐项计数是 **26** 个，不是 27 个。
- 括号配对有三条独立栈；关闭符仅在同类型栈非空时弹栈，打开符指向关闭符，关闭符的 `matchIndex` 指向打开符。其它关闭符不会弹出异类栈：`RedPandaIDE/src/parser/cpptokenizer.cpp:225-256`。冻结时未配对打开符连接到其后第一个边界下标，否则为 `size()`：`:265-282`。
- Legacy checkpoint 为 `{index,greaterConsumed}`，半消费 `>>`、超尾 FileEnd 哨兵、`matchStatus()`、`skipToMatch()` 和 `advanceToFileEnd()` 的行为见 `RedPandaIDE/src/parser/cpptokencursor.h:25-56`、`RedPandaIDE/src/parser/cpptokencursor.cpp:24-56,79-144`。
- 旧 `TokenRange` 只有 `start/end`，当前生产引用仅见声明、initializer 和 range-for：`RedPandaIDE/src/parser/cpptypes.h:243-259,361-378`，以及 `cppdeclarationparser.cpp:446`、`cppstatementbuilder.cpp:996`、`cppexpressionevaluator.cpp:156`。因此步骤 1 新增 `UnifiedTokenRange`，不改变旧结构。
- `SourcePosition` 已是 0-based `line/ch`：`RedPandaIDE/src/parser/cpptypes.h:96-110`。编辑器版本是 `int`：`RedPandaIDE/src/parser/parserutils.h:567-586`。
- QSynEdit 已提供指针和 QString 下标两种 `cppIdStartCodePointLen()` / `cppIdPartCodePointLen()`，返回 UTF-16 code unit 数并处理代理对：`libs/qsynedit/qsynedit/cppidentifier.h:35-68`。
- 旧拼接只认空格/Tab 作为反斜杠后的尾部空白；存在下一行时删除反斜杠及这些尾部空白并拼接，末行裸反斜杠保留：`RedPandaIDE/src/parser/cpppreprocessor.cpp:1414-1430`。块注释在 `/*` 处产生一个空格，`//` 丢弃行尾，普通字符串/字符不跨未拼接行：`:1432-1560`。
- `preprocessor-comments-1.cpp` 的旧结果明确是第 0 行 `#define TEST 1+ `、第 1 行 `2 `、第 3 行 `4`：`RedPandaIDE/test/resources/preprocessor-comments-1-result.cpp:1-4`。`handleDefine()` 只处理当前指令行：`RedPandaIDE/src/parser/cpppreprocessor.cpp:863-877`。因此 P-SC-02 不能声称 replacement 为 `{1,+,2,4}`。
- 阶段 0 的 `kindName()` 是对 `CppTokenizer::TokenKind` 的完整 switch，`isCodeToken()` 当前排除 Preprocessor/FileBoundary/FileEnd：`RedPandaIDE/test/preprocessor_snapshot.cpp:57-78`。新增枚举时必须同步这两处。
- `target_qt_plain_cpp` 和 `target_moc_classes` 都会登记同名 `.cpp/.h`：`CMakeLists.txt:147-163`。parser 生产源在 `RedPandaIDE/CMakeLists.txt:21-37`，`test-cppparser` 源/MOC 列表在 `:689-730`；Xmake 显式列出 parser `.cpp`：`RedPandaIDE/xmake.lua:91-106`。`RedPandaIDE` 下没有 `.pro/.pri`，无需 qmake 登记。

## 3. 文件与构建登记

### 3.1 生产文件

步骤 1 新增：

```text
RedPandaIDE/src/parser/unifiedtoken.h
RedPandaIDE/src/parser/unifiedtoken.cpp
RedPandaIDE/src/parser/unifiedsourcemanager.h
RedPandaIDE/src/parser/unifiedsourcemanager.cpp
RedPandaIDE/src/parser/unifiedtokenbuffer.h
RedPandaIDE/src/parser/unifiedtokenbuffer.cpp
```

步骤 2 新增：

```text
RedPandaIDE/src/parser/unifiedsourcecursor.h
RedPandaIDE/src/parser/unifiedsourcecursor.cpp
```

这些类都不是 QObject，不加入生产 `target_moc_classes`。步骤 1 把前三个 basename 加到 `RedPandaIDE` 和 `test-cppparser` 的 `target_qt_plain_cpp`，紧跟 `src/parser/cpptypes`；步骤 2 同样加入 `src/parser/unifiedsourcecursor`。Xmake 在主 `RedPandaIDE` target 的 parser 列表同步加入对应 `.cpp`。其它测试 target 尚未包含或调用新组件，不提前登记。

### 3.2 测试文件

```text
RedPandaIDE/test/test_unifiedtokenmodel.h
RedPandaIDE/test/test_unifiedtokenmodel.cpp
RedPandaIDE/test/test_unifiedsourcecursor.h
RedPandaIDE/test/test_unifiedsourcecursor.cpp
```

分别只加入 `test-cppparser` 的 `target_moc_classes`，不要再重复加入 `target_qt_plain_cpp`。`test-cppparser-main.cpp` 增加两个 include；`runTestSuite<TestUnifiedTokenModel>` 紧随 `TestCppTokenizer`，`runTestSuite<TestUnifiedSourceCursor>` 紧随其后。步骤 1 先只登记 Model，步骤 2 再登记 SourceCursor。

## 4. 步骤 1：头文件级模型

以下声明省略 include guard 和私有扫描辅助函数，但公开类型、字段和签名固定。

### 4.1 `unifiedtoken.h`

```cpp
#include "cpptokenizer.h"
#include <QStringView>

using SourceFileId = int;
inline constexpr SourceFileId InvalidSourceFileId = -1;

struct UnifiedSourceLocation {
    SourceFileId fileId = InvalidSourceFileId;
    SourcePosition position;
    bool operator==(const UnifiedSourceLocation &other) const;
};

enum class UnifiedBoundaryKind {
    None,
    Enter,
    Return
};

struct UnifiedFileBoundary {
    int tokenIndex = -1;
    UnifiedBoundaryKind kind = UnifiedBoundaryKind::None;
    SourceFileId targetFileId = InvalidSourceFileId;
    int targetLine = -1;
    int occurrence = -1;
    QString boundaryAncestor;
};

struct UnifiedToken {
    CppTokenizer::TokenKind kind = CppTokenizer::TokenKind::Operator;
    QStringView spelling;
    UnifiedSourceLocation spellingLocation;
    UnifiedSourceLocation effectiveLocation;
    int logicalLine = -1;
    int matchIndex = -1;
    QStringView leadingWhitespace;
    bool atBol = false;
    bool noExpand = false;
    int boundaryIndex = -1;
};

struct UnifiedTokenCheckpoint {
    int index = -1;
    int greaterConsumed = 0;
};

struct UnifiedTokenRange {
    UnifiedTokenCheckpoint start;
    UnifiedTokenCheckpoint end;
    bool isValid() const;
};

class UnifiedDefine {
public:
    UnifiedDefine(QString name, QString replacementText);
    const QString &name() const;
    const QString &replacementText() const;
    QStringView replacementView() const;
private:
    QString mName;
    QString mReplacementText;
};
```

固定语义：

- 选用 Qt 5.15 已有的 `QStringView`，不另造 `{const QChar*,int}`。项目已使用 `mid()`、比较和 `toString()`，例如 `RedPandaIDE/src/problems/problemcasevalidator.cpp:30-39`、`RedPandaIDE/src/parser/cpptokenizer.cpp:559`。所有写入持久 Statement/TokenList 的文本必须 `toString()` 自持。
- `spellingLocation` 是原始字符起点；`effectiveLocation` 普通源码 Token 等于 spelling location，步骤 3 宏 Token 改为最外层调用点。
- `logicalLine` 是旧 golden 对齐口径，不替代物理位置。普通 Token 的文件路径通过 `SourceManager::file(location.fileId).canonicalPath()` 取得，不为每个 Token 复制 QString。
- `noExpand` 用 bool，不引入 QFlags。步骤 1–2 始终为 false，步骤 3 才设置。
- `boundaryIndex` 只对 `kind == Whitespace` 的边界 Token 指向 Buffer 侧表；普通 Token 为 -1。普通空白绝不发 `Whitespace` Token。
- `targetLine` 是独立字段，不复用 Token 的物理 `position.line`。`occurrence` 和 `boundaryAncestor` 也在侧表；`boundaryAncestor` 与现有 QString 语义一致，见 `cpppreprocessor.h:33,182`。
- `UnifiedTokenRange` 使用 `[start,end)` 的 checkpoint 对，保留起止 `greaterConsumed`。isValid 要求两个 index 非负、end.index >= start.index、两个 greaterConsumed 都只能为 0/1；index 相等时 start.greaterConsumed 不得大于 end.greaterConsumed。旧 `TokenRange` 不变。
- `UnifiedDefine` 步骤 1 只持有名字和 replacement 原文；参数、replacement Token 编译和 Replay 指针生命周期在步骤 3 增加。它不修改、不替换 `parserutils.h:49-61` 的旧 `Define`。

`CppTokenizer::TokenKind` 只在 `FileEnd` 后追加 `Whitespace`。独立 CppTokenizer 的扫描和 `fileEndToken()` 不变，也绝不发出 Whitespace。`preprocessor_snapshot.cpp` 同步：

```cpp
// kindName(): return "Whitespace".
// isCodeToken(): additionally reject TokenKind::Whitespace.
```

### 4.2 `unifiedsourcemanager.h`

```cpp
class SourceFile {
public:
    SourceFileId id() const;
    const QString &canonicalPath() const;
    int contentVersion() const;
    const QStringList &lines() const;
private:
    friend class SourceManager;
    SourceFile(SourceFileId id, QString canonicalPath,
               QStringList lines, int contentVersion);
    SourceFileId mId;
    QString mCanonicalPath;
    QStringList mLines;
    int mContentVersion;
};

class SourceManager {
public:
    SourceManager() = default;
    SourceManager(const SourceManager &) = delete;
    SourceManager &operator=(const SourceManager &) = delete;

    SourceFileId addFile(QString canonicalPath, QStringList lines,
                         int contentVersion = 0);
    int fileCount() const;
    const SourceFile &file(SourceFileId id) const;
    QStringView storeSyntheticText(QString text);
private:
    std::deque<SourceFile> mFiles;
    std::deque<QString> mSyntheticTexts;
};
```

- `addFile()` 移动/隐式共享 QStringList，返回从 0 递增的 FileId；载入后只暴露 const lines。
- 起始 `line/ch` 不属于 SourceFile，属于 `UnifiedSourceCursor` 构造参数。
- `std::deque` 在两端插入不会使既有元素引用失效，适合保存被 QStringView 引用的合成 QString。存入后不再修改字符串；空字符串可直接返回空 view。这里不为所有源码复制 arena。
- 普通源码 view 指向 SourceFile 行；跨行拼接、跨行 raw string、非连续空白等才调用 `storeSyntheticText()`。Define replacement 用 `UnifiedDefine::replacementView()`，不进入 SourceManager。
- SourceManager、SourceFile 和合成文本的寿命必须覆盖 Buffer、Cursor 和整个 Parse Session；禁止把它们存入 Statement、FileInfo、Registry 或 ReplayRecord。

### 4.3 `unifiedtokenbuffer.h`

```cpp
class UnifiedTokenBuffer {
public:
    UnifiedTokenBuffer() = default;
    UnifiedTokenBuffer(const UnifiedTokenBuffer &) = delete;
    UnifiedTokenBuffer &operator=(const UnifiedTokenBuffer &) = delete;

    int append(const UnifiedToken &token);
    int appendBoundary(const UnifiedToken &token,
                       UnifiedFileBoundary boundary);
    void freeze();
    bool isFrozen() const;
    int size() const;
    const UnifiedToken &at(int index) const;
    const UnifiedToken &operator[](int index) const;
    const QVector<UnifiedToken> &tokens() const;
    const QVector<UnifiedFileBoundary> &boundaries() const;
    const UnifiedFileBoundary *boundaryForToken(int tokenIndex) const;
    static const UnifiedToken &fileEndToken();
private:
    QVector<UnifiedToken> mTokens;
    QVector<UnifiedFileBoundary> mBoundaries;
    QVector<int> mUnmatchedBraces;
    QVector<int> mUnmatchedBrackets;
    QVector<int> mUnmatchedParentheses;
    bool mFrozen = false;
};

class UnifiedTokenBatch {
public:
    UnifiedTokenBatch() = default;
    UnifiedTokenBatch(const UnifiedTokenBatch &) = delete;
    UnifiedTokenBatch &operator=(const UnifiedTokenBatch &) = delete;

    SourceManager &sources();
    const SourceManager &sources() const;
    UnifiedTokenBuffer &buffer();
    const UnifiedTokenBuffer &buffer() const;
    void freeze();
    bool isFrozen() const;
private:
    SourceManager mSources;
    UnifiedTokenBuffer mBuffer;
};

class UnifiedTokenCursor {
public:
    using Checkpoint = UnifiedTokenCheckpoint;
    enum class MatchStatus { SameFile, FileEnd, CrossFile, Unmatched };

    explicit UnifiedTokenCursor(const UnifiedTokenBuffer &buffer);
    bool atEnd() const;
    int index() const;
    int greaterConsumed() const;
    const UnifiedToken &current() const;
    const UnifiedToken &peek(int offset = 1) const;
    QStringView currentText() const;
    void advance();
    bool consume(const char *text);
    bool consume(QStringView text);
    bool consumeGreater();
    Checkpoint checkpoint() const;
    void restore(Checkpoint checkpoint);
    bool isFileBoundaryToken() const;
    bool isFileBoundaryToken(int index) const;
    MatchStatus matchStatus() const;
    MatchStatus skipToMatch();
    void advanceToFileEnd();
private:
    const UnifiedTokenBuffer *mBuffer;
    int mIndex = 0;
    int mGreaterConsumed = 0;
};
```

- `append()` 的前置条件是未冻结且 token 不是 Whitespace；`appendBoundary()` 要求未冻结、`kind == Whitespace`、boundary kind 为 Enter/Return、spelling 为实际空白。后者设置侧表 `tokenIndex` 和 Token `boundaryIndex`。
- `freeze()` 先解析未配对，再置只读；Batch::freeze 只调用 Buffer::freeze，Batch::isFrozen 直接委托 Buffer::isFrozen，不保存第二份可能分歧的状态。冻结后无非 const Token 访问、无 append，也没有生成器回调。
- `current()`/`peek()` 越界返回静态 FileEnd 哨兵，`currentText()` 返回空 QStringView。半消费时返回的 `>` view 必须指向函数级静态 QString，不得引用临时 QString。`atEnd()` 只看 `mIndex >= size()`。
- `peek(offset)` 是相对当前下标的纯整数访问，offset 0 为 current，默认 1 与 Legacy 一致；负下标同样返回 FileEnd。
- 两个 consume 重载共用同一模板私有实现 `consumeImpl<TextLike>`（接受 `QLatin1String` 或 `QStringView`；Qt 5.15 中二者均无双向隐式互转，用模板比较可避免分配或转换失败）：请求文本为 `">"` 时直接委托 consumeGreater；因此初始 `>>` 上连续两次 `consume(">")` 与两次 consumeGreater 完全等价。其它文本仅在 currentText 精确相等时 advance，失败不得移动 index 或改变 greaterConsumed。字面量 `">"` 走 const char* 重载，避免 Qt 5.15 下依赖不存在的 const char* → QStringView 隐式转换，语义对应 `cpptokencursor.cpp:58-76`。
- `consumeGreater()` 第一次把 `>>` 的 greaterConsumed 从 0 改为 1，下标不变，currentText 为 `>`；第二次才 advance。普通单个 `>` 直接 advance。checkpoint/restore 同时保存两个字段；restore 的前置条件是 checkpoint 来自同一冻结 Buffer。
- `matchStatus()`：无配对或目标大于 size 为 Unmatched；目标等于 size 或指向边界为 FileEnd；两端 effective fileId 相同为 SameFile，否则 CrossFile。
- `skipToMatch()`：SameFile/FileEnd 移到 matchIndex；CrossFile 调 `advanceToFileEnd()`；Unmatched 不动。`advanceToFileEnd()` 找当前下标之后第一个 Whitespace 边界，找不到则 size；两者都清零 greaterConsumed。
- `isFileBoundaryToken()` 是唯一直接边界判别入口，统一路径判断 `kind == Whitespace`，Legacy `CppTokenCursor` 仍判断 FileBoundary。

### 4.4 配对算法（必须逐字对齐 Legacy）

1. 只处理 `kind == Operator` 且 spelling 精确为 `{ } [ ] ( )` 的 Token。
2. 打开符把当前 Token 下标压入对应类型栈。
3. 关闭符只检查对应类型栈；栈空时关闭符 matchIndex 保持 -1，不影响其它栈。栈非空时弹出栈顶：打开符 matchIndex = 当前关闭符下标，关闭符 matchIndex = 打开符下标。
4. 遇到不匹配的异类关闭符不清栈、不跳边界。例如 `{ )` 中 `)` 为 -1，`{` 留待后续 `}` 或冻结处理。
5. 配对不在边界处截断，允许真正的 CrossFile 关闭符。
6. freeze 时遍历三条栈中仍存在的打开符，找严格大于其下标的第一个边界；有则指向该边界，无则指向 `size()`。边界自身 matchIndex 为 -1。
7. 配对状态不由 Buffer 另存枚举，由 Cursor 按 matchIndex、边界和 fileId 推导。

### 4.5 步骤 1 明确不做的接口

- 不在步骤 1 建临时宏参数 Buffer 类型；步骤 3 直接复用未冻结 `UnifiedTokenBuffer` 作为独立临时实例，与最终 Batch 的 Buffer 分开。
- 不在步骤 1 增加 Directive payload；SourceCursor 的 `#` 也只是 Operator，最终结构化 Preprocessor Token 到步骤 3 才产生。
- `materializeTokenList()`、`spellTokensForDisplay()`、`TokenSequence` 全部写死在步骤 4，避免步骤 1 为尚无生产消费者的接口造实现。

## 5. 步骤 2：UnifiedSourceCursor

### 5.1 公开接口

```cpp
struct UnifiedSourceLineLayout {
    int physicalLine = -1;
    QStringView trailingWhitespace;
};

class UnifiedSourceCursor {
public:
    using StopRequestedHandler = std::function<bool()>;

    UnifiedSourceCursor(SourceManager &sources, SourceFileId fileId,
                        SourcePosition start = SourcePosition{0, 0},
                        StopRequestedHandler stopRequested = {});
    UnifiedSourceCursor(const UnifiedSourceCursor &) = delete;
    UnifiedSourceCursor &operator=(const UnifiedSourceCursor &) = delete;

    std::optional<UnifiedToken> nextToken();
    std::optional<UnifiedToken> peekToken();
    SourcePosition position() const;
    bool stopped() const;
    const QVector<UnifiedSourceLineLayout> &lineLayouts() const;
};
```

- 构造函数绑定已有 SourceFile 及其 SourceManager；start 默认 0,0，允许 P-SC-15 的 1,2。start 必须落在文件有效范围内，ch 不超过该行 UTF-16 长度。
- `nextToken()` 返回一个普通词法 Token；EOF 或停止返回 `std::nullopt`，EOF 后重复调用稳定返回 nullopt，不伪造 FileEnd Token。停止与 EOF 通过 `stopped()` 区分。
- `peekToken()` 只缓存一个已扫描 Token；随后 `nextToken()` 返回完全相同的值。它用于 DirectiveEngine 判断指令行结束，不引入第二套文本扫描。
- `position()` 是内部扫描的下一物理 UTF-16 位置；未闭合 raw string 到 EOF 时停在最后物理行末尾。`peekToken()` 可以推进内部扫描位置，因此位置断言在未 peek 的耗尽场景执行。
- `lineLayouts()` 随扫描追加，每个访问过的物理行恰好一项；trailingWhitespace 可直接引用原始行，若包含注释产生的空格则由 SourceManager 自持。只有完整耗尽后测试才比较整个列表。

### 5.2 指令行职责：一次词法扫描，无特殊 Directive 事件

SourceCursor 对活跃源码中的所有 Token 一视同仁：

1. 逻辑行首且此前只有空白/注释的 `#` 返回 `kind == Operator`、`spelling == "#"`、`atBol == true`。
2. 后续的指令名、define replacement、include 的 `<...>` 或字符串等继续由同一个 SourceCursor 返回普通 Token。
3. SourceCursor 不把 `#` 行改为 Preprocessor Token，不跳过指令文本，不解析 header-name，不生成 Directive payload。
4. 步骤 3 DirectiveEngine 记录 `#` 的 logicalLine；用 `peekToken()` 读取后续 Token，只要 logicalLine 相同就消费，遇到不同 logicalLine 或 EOF 就结束该指令。跨反斜杠拼接的 Token 保持同一 logicalLine，因此无需二次扫描。
5. 非 BOL `#`/`##` 只是普通 Operator。注释和字面量中的 `#` 不改变 BOL 状态。
6. 非活动分支的最小扫描、条件栈和 include 栈在步骤 3 才实现；步骤 2 不虚构 inactive 模式参数。

### 5.3 位置、空白与布局

- 所有 line/ch 为 0-based UTF-16 code unit；标识符起点/后续直接调用 QSynEdit 两个 code point 接口，按返回长度前进。
- Token 的 spelling/effective location 初值相同，都是 Token 第一个原始字符的位置。拼接 Token 的 spelling 由 SourceManager 自持，位置仍指向第一个原始字符。
- 未拼接换行开始新的 logicalLine，其值等于该逻辑行首个物理行号。被拼接的后续物理行不增加 logicalLine，但其后续 Token 保留真实物理 line/ch。
- `atBol` 表示“当前逻辑扫描行内，此 Token 前没有其它 Token，只有空白/注释”。指定非零 start 构造时把该偏移视为扫描逻辑行首，所以 P-SC-15 的 int 为 true；不回读 start 之前的文本。
- `leadingWhitespace` 不含换行或反斜杠，保留同一物理行连续空格/Tab view；块注释贡献一个空格。若空白跨越注释或拼接而不连续，则合成完整空白字符串。
- 空白归属使用**延迟提交**：从上一个 Token 之后开始，按源顺序暂存真实空格/Tab 段和每个块注释的一个分隔空格。遇到下一 Token 且仍在同一 logicalLine 时，全部暂存段按顺序提交为该 Token 的 leadingWhitespace；遇到未拼接换行或 EOF 而不能交给同一逻辑行 Token 时，提交为对应物理行的 trailingWhitespace。
- 因此，块注释与后随 Token 在同一逻辑行（同物理行，或经反斜杠拼接）时，注释空格只进后随 Token 的 leadingWhitespace，注释起始行 trailingWhitespace 不重复记录；块注释跨未拼接换行后才遇到下一 Token 或 EOF 时，注释空格随暂存空白提交到该逻辑行在未拼接换行/EOF 处结束所在的物理行 trailingWhitespace（未跨拼接时该行即 `/*` 起始行；若注释内部先拼接再跨未拼接换行，则为实际提交离开的那一物理行），后随 Token 的 leadingWhitespace 只含闭合后本逻辑行新暂存的真实空格/Tab。
- 一个物理行有多个空白/注释段时，属于 trailing 的段按出现顺序拼接；已提交给后随 Token leading 的段不得再进 trailing。若 Token 后先有一个真实空格再开跨行注释，二者都进入起始行 trailing，例如 P-SC-01 第 16 行为两个空格；若 Token 后直接开跨行注释，trailing 只有注释空格。`//` 自身不增加分隔空格，但其前真实空格仍归 trailing。
- `trailingWhitespace` 保存上述行尾提交结果；空白-only 行的全部空白保存在这里，拼接吞掉且没有行尾空白段的后续物理行该项为空。行尾注释文本不保存。
- SourceCursor 没有根边界行。完整 LayoutSnapshot（根 Enter 占位、include Return、宏展开空行）属于步骤 3 的生成器测试。SourceCursor 测试用 Token leadingWhitespace + spelling + trailingWhitespace 重建本文件可见行。

### 5.4 词法规则

1. **拼接**：存在下一物理行时，反斜杠后只有空格/Tab 再遇换行也拼接，与旧实现一致；删除反斜杠及尾部空格/Tab。最后一行裸反斜杠作为普通 Operator。
2. **注释**：块注释只贡献一个逻辑空格；`//` 吞到当前逻辑行尾（拼接延续的物理行仍属同一行注释）。字符串、字符和 raw string 内不识别注释。
3. **数字**：完全沿用 `CppTokenizer::readNumber` 的现行规则，包括无条件 `'`、十六进制指数符号限制和 Unicode id-part；扫描时同步计算 Integer/Floating，不为调用 `numberTokenKind()` 临时复制 QString。因此 `1'e+3` 是一个 FloatingLiteral。
4. **字面量**：保留完整原始 spelling 和 UDL。普通字符串/字符遇未拼接换行结束；raw string 可跨行，其中拼接换行按拼接规则消除、未拼接换行在 spelling 中以 `\n` 连接，跨行文本由 SourceManager 持有。
5. **raw 校验**：采用 PpTokenizer 已测契约：delimiter 最多 16 个可打印字符，排除空格、`(`、`)`、反斜杠；非法 raw（含无 `(` 或 delimiter 非法）回退为完整字母前缀的 Identifier 加普通字符串（`R"abc"` → `id:R` + `str:"abc"`，`LR"abc"` → `id:LR` + `str:"abc"`，`u8R"abc"` → `id:u8R` + `str:"abc"`，与 `PpTokenizer` 回退一致）。合法 raw 后继续读取 UDL id-part。
6. **运算符**：采用 CppTokenizer 最长匹配表，不能匹配时消费一个 UTF-16 code unit，kind 为 Operator。
7. **取消**：在进入新 Token 及长字面量/注释循环检查 stop；停止后不再发 Token，状态稳定。
8. **统一拼接前置不变量（skipSplices）**：SourceCursor 的**所有**词法扫描循环（Token 间 trivia、`//` 行注释体、块注释体、普通字符串/字符体、raw 内容与终结查找、UDL 后缀、标识符、pp-number、运算符）在每次迭代做行尾/字符判定前都必须先调用同一个 `skipSplices()`：仅把游标物理位置跨过 `\`+空格/Tab+换行段（同时补齐所经物理行 `lineLayouts` 项、保持 `logicalLine` 不变），之后循环内只剩“逻辑字符”和“未拼接换行/EOF”两种状态。需要多字符前瞻时统一经 `readLogicalUnitsOnLine`（内部同样跳过拼接段、停在未拼接换行）读取 `LogicalUnit{ch,line,col}` 并按最后消费单元的物理位置前进。因此拼接对下游词法状态完全透明，不允许个别循环保留单物理行分支。拼接处的拼写段切分统一经 `cutSegmentAcrossSplices`：先保存旧段结束列（拼接反斜杠处）、执行 `skipSplices()` 到真实落点后再用落点的实际 `mLine/mCol` 设置新段行列（禁止写死 `mLine+1` 导致连续无字符拼接行时新段行号落后，切片长度有 `Q_ASSERT` 边界保护）：
  - `//` 行注释跨拼接时继续吞掉拼接后续物理行直到未拼接行尾/EOF（拼接行中的代码不会漏出为普通 Token）；块注释 `*/` 与注释 `//`/`/*` 起点可跨拼接闭合/开启。
  - raw string 内容遵循与旧管线相同的先拼接规则：拼接换行直接消除（不在拼接处产生 `\n` 分隔），raw 终止序列可跨拼接匹配；只有未拼接换行才在 raw spelling 中加入 `\n` 并把 `mLogicalLine` 推进到新物理行。
  - 字面量 UDL 后缀只在跨拼接后的下一逻辑字符为 `cppIdPartCodePointLen > 0` 时并入同一字面量 `SegmentAccumulator` 与 spelling（否则保留游标在拼接前交给 Token 间处理）；数字 `0x` 十六进制与 `.数字` 起始判定读取逻辑单元。
  - 跨拼接 spelling 由 SourceManager 合成自持，物理起点取首逻辑字符位置；上述反例（跨拼接 `L`/`u8`/`R` 前缀、UDL `s`+`v`、`*/` 闭合、`//` 吞拼接行、`0x` hex、`.5` 起始、raw 内容/终结拼接）均由 P-SC 对应槽位直接固定测试。

## 6. 步骤 1 测试槽位与精确落点

测试辅助器提供 `makeToken(kind,text,fileId,line,ch)`，文本 owner 由测试局部 QString/SourceManager 保持；断言 helper 比较 kind、spelling、两个 location、logicalLine、leadingWhitespace、atBol、matchIndex 和 boundaryIndex。

| 槽位 | 固定输入与断言 | 映射 |
| --- | --- | --- |
| `test_token_kind_and_snapshot_compatibility` | Identifier..FileEnd 的整数值仍依次为 0..8，Whitespace 为 9；构造 Whitespace `TokenItem`，`codeTokenTexts()` 不含它；与一个 kind 变异快照比较时失败摘要含 `Whitespace`。独立 `TestCppTokenizer` 全套仍通过。 | P-BUF-06 的枚举部分 |
| `test_source_and_define_text_ownership` | 添加 `/virtual/a.cpp`、两行文本、version 7，检查 id/path/version/lines；保存一个合成 view 后再追加 100 个合成字符串，首 view 仍逐字相同。`UnifiedDefine("X","1 + 2")` 的 replacementView 在局部 SourceManager 销毁后仍为 `1 + 2`。 | SourceManager/Define 生命周期 |
| `test_append_freeze_and_file_end` | 在 UnifiedTokenBatch 中手工 append `int value ;`，logicalLine 0，Batch::freeze 后 Buffer isFrozen 且 Batch isFrozen，size 3。Cursor 到尾后 current/peek 都 FileEnd、currentText 空；再次 advance 不变。peek 超尾、负下标、checkpoint/restore 后 size 和 SourceManager fileCount 不变。 | P-BUF-01 无宏/Replay 子集 |
| `test_cursor_consume_and_checkpoint` | `value+1`：consume value 后为 +；保存 checkpoint，advance 到 1，restore 后为 +；依次 consume +、1 后 atEnd。错误 consume 不移动。 | P-BUF-01 |
| `test_greater_split_checkpoint_and_range` | `vector < vector < int >> x ;`：到 `>>`，第一次 consumeGreater 后 index 不变、greaterConsumed 1、text `>`；第二次到 x。restore 初态恢复 `>>/0`，再连续调用两次字面量 `consume(">")`：第一次 index 不变且 text `>`，第二次前进到 x。构造 range `{start.index=>>下标,start.greaterConsumed=1}` 到 `{end.index=x下标,end.greaterConsumed=0}`，isValid；只验证范围状态，不做物化。 | P-BUF-01、P-BUF-02 的 Cursor 子集 |
| `test_balanced_and_mismatched_pairs` | `int main(){ auto x = (values[0]); }` 三类括号双向 matchIndex 精确相等。另输入 `{ ) ] }`：`{` 与 `}` 配对，`)`/`]` 为 -1；异类关闭符不清栈。 | Legacy 配对等价 |
| `test_unmatched_pairs_use_file_end` | `int main() {` 与 `if (x > 0` 的未闭合 `{`、`(` 在 freeze 后 matchIndex 都等于 size；Cursor 对其 skipToMatch 返回 FileEnd 并到 size。普通无配对 Token 返回 Unmatched 且不动。 | P-BUF-01/04 |
| `test_boundary_pairing_and_cursor_stop` | 手工构造 root Enter、A Enter、A 的 `{`、root Return、root `}`：真正关闭符存在时两端互指且 CrossFile，skipToMatch 落在 root Return 下标。去掉 `}` 后 `{` 指向 Return，skipToMatch 返回 FileEnd 并停在 Return；执行“skipToMatch 后若非边界才 advance”的 skipBalancedToken 等价路径，index 不多前进。 | P-BUF-04、P-BUF-06 的游标子集 |
| `test_boundary_metadata_and_whitespace_uniqueness` | Enter target A、targetLine 0、occurrence 2、ancestor `/virtual/root.cpp`；Return target root、targetLine 3。两者 spelling `" "`、独立下标、boundaryIndex 正确，boundaryForToken 返回上述字段；普通 Token 的 leadingWhitespace 为 `" \t"`，但全文除两个边界外无 Whitespace。 | P-BUF-06 元数据子集 |

步骤 1 不断言文件读取、宏展开、Replay 计数，不伪造这些引擎；它们加入 P-BUF-01 的时间分别是步骤 3–4。P-BUF-02 物化、P-BUF-03 过滤、P-BUF-05 Replay、多行 include 也全部后移。

## 7. 步骤 2 测试槽位与 P-SC 固定预期

测试 helper `expectTokens(lines,start,expected)` 完整耗尽游标，逐项比较 `(kind,spelling,line,ch,logicalLine,leadingWhitespace,atBol)`，并检查 spellingLocation == effectiveLocation。以下 `id/num/fnum/str/chr/pun` 分别对应 Identifier/IntegerLiteral/FloatingLiteral/StringLiteral/CharacterLiteral/Operator。

### 7.1 `test_backslashes_resource` — P-SC-01

内联 QStringList 必须与资源 21 行完全相同；空尾行不额外添加：

```cpp
{
    "#include <stdio.h>",
    " ",
    "#define PUTS p\\",
    "u\\",
    "t\\",
    "s",
    "/* Line splicing is in phase 2 while macros",
    " * are tokenized in phase 3 and expanded in phase 4,",
    " * so the above is equivalent to #define PUTS puts",
    " */",
    " ",
    "int main(void)",
    "{",
    " /* Use line splicing to call puts */ PUT\\",
    "S\\",
    "(\"Output ends here\\\\",
    "0Not printed\" /* After line splicing, the remaining backslash",
    "               * escapes the 0, ending the string early.",
    "               */",
    ");",
    "}"
}
```

完整预期 23 个 Token；表中省略的 ws 为空，BOL 只对每行标出的首 Token 为 true，其余均 false：

| # | kind:spelling | (line,ch) | logicalLine | leadingWhitespace / BOL |
| --- | --- | --- | --- | --- |
| 0 | `pun:#` | 0,0 | 0 | `""`, true |
| 1 | `id:include` | 0,1 | 0 | `""` |
| 2 | `pun:<` | 0,9 | 0 | `" "` |
| 3 | `id:stdio` | 0,10 | 0 | `""` |
| 4 | `pun:.` | 0,15 | 0 | `""` |
| 5 | `id:h` | 0,16 | 0 | `""` |
| 6 | `pun:>` | 0,17 | 0 | `""` |
| 7 | `pun:#` | 2,0 | 2 | `""`, true |
| 8 | `id:define` | 2,1 | 2 | `""` |
| 9 | `id:PUTS` | 2,8 | 2 | `" "` |
| 10 | `id:puts` | 2,13 | 2 | `" "`；跨 2..5 行合成 spelling |
| 11 | `id:int` | 11,0 | 11 | `""`, true |
| 12 | `id:main` | 11,4 | 11 | `" "` |
| 13 | `pun:(` | 11,8 | 11 | `""` |
| 14 | `id:void` | 11,9 | 11 | `""` |
| 15 | `pun:)` | 11,13 | 11 | `""` |
| 16 | `pun:{` | 12,0 | 12 | `""`, true |
| 17 | `id:PUTS` | 13,38 | 13 | `"   "`, true；由行首空格、注释空格、注释后空格组成 |
| 18 | `pun:(` | 15,0 | 13 | `""` |
| 19 | `str:"Output ends here\0Not printed"` | 15,1 | 13 | `""`；`\0` 是两个字符，反斜杠来自物理行 15（0-based）原有的两个反斜杠之一 |
| 20 | `pun:)` | 19,0 | 19 | `""`, true |
| 21 | `pun:;` | 19,1 | 19 | `""` |
| 22 | `pun:}` | 20,0 | 20 | `""`, true |

lineLayouts 共 21 项，physicalLine 等于 0..20，trailingWhitespace 精确为：

| 物理行 | trailing | 物理行 | trailing | 物理行 | trailing |
| --- | --- | --- | --- | --- | --- |
| 0 | `""` | 7 | `""` | 14 | `""` |
| 1 | `" "` | 8 | `""` | 15 | `""` |
| 2 | `""` | 9 | `""` | 16 | `"  "` |
| 3 | `""` | 10 | `" "` | 17 | `""` |
| 4 | `""` | 11 | `""` | 18 | `""` |
| 5 | `""` | 12 | `""` | 19 | `""` |
| 6 | `" "` | 13 | `""` | 20 | `""` |

第 6 行块注释跨未拼接换行，下一 Token 在第 11 行，所以注释空格只记第 6 行 trailing。第 13 行注释与 PUTS 同逻辑行，三个前导段全归 PUTS leading，因此第 13 行 trailing 为空。第 16 行字符串右引号在 ch=12，ch=13 是一个真实空格，ch=14 开始跨行块注释；后随 `)` 在第 19 行不同逻辑行，所以真实空格与注释空格累计为第 16 行 `"  "`，而 `)` 的 ws 为空。第 17、18 行只有注释内容，trailing 均为空。没有 Token 使用 logicalLine 3、4、5、14、15、16，但第 16 行仍有上述 trailing。宏定义名 PUTS 自身未跨行；跨行的是 replacement puts 和调用点 PUTS。

同一槽位再测 `{"int abc\\  ","def;"}`：`int(0,0,log0,ws="",BOL)`、`abcdef(0,4,log0,ws=" ")`、`;(1,3,log0,ws="")`，第二物理行 layout 为空。再测 `{"int a\\","b\\","c;"}`：`int(0,0)`、`abc(0,4)`、`;(2,1)`，三者 logicalLine 0。

### 7.2 `test_comments_resource` — P-SC-02

输入精确为资源 14 行：

```cpp
{
    "#define TEST 1+/*",
    "test*/2/* test",
    "sadfasdf",
    "*/4",
    "",
    "int foo = 1;",
    "// int bar = 0xE+foo; // error: invalid preprocessing number 0xE+foo",
    "int bar = 0xE/*Comment expands",
    " to a space*/+foo; // OK: 0xE + foo",
    "int baz = 0xE + foo; // OK: 0xE + foo",
    "int pub = bar+++baz; // OK: bar++ + baz",
    "int ham = bar++-++baz; // OK: bar++ - ++baz",
    "// int qux = bar+++++baz; // error: bar++ ++ +baz, not bar++ + ++baz",
    "int qux = bar+++/*Saving comment*/++baz; // OK: bar++ + ++baz"
}
```

指令行只有同一 logicalLine 0 的 `pun:#(0,0)`、`id:define(0,1)`、`id:TEST(0,8,ws=" ")`、`num:1(0,13,ws=" ")`、`pun:+(0,14)`。所以 `#define` replacement 词法序列是 `{1,+}`，不是 `{1,+,2,4}`。随后 `num:2(1,6,log1,ws="",BOL=true)` 和 `num:4(3,2,log3,ws="",BOL=true)` 是普通代码 Token。本槽位不做任何宏展开断言。

普通代码完整序列如下；每项为 `kind:spelling@ch`，行号与 logicalLine 都等于标题行，首个 Token BOL=true，其余 false。除显式括号外，标识符/数字前的空格按源码逐字保留：

```text
line 1: num:2@6(ws="")
line 3: num:4@2(ws="")
line 5: id:int@0(ws=""), id:foo@4(ws=" "), pun:=@8(ws=" "), num:1@10(ws=" "), pun:;@11(ws="")
line 7: id:int@0, id:bar@4(ws=" "), pun:=@8(ws=" "), num:0xE@10(ws=" ")
line 8: pun:+@13(ws="", BOL=true), id:foo@14(ws=""), pun:;@17(ws="")
line 9: id:int@0, id:baz@4(ws=" "), pun:=@8(ws=" "), num:0xE@10(ws=" "), pun:+@14(ws=" "), id:foo@16(ws=" "), pun:;@19(ws="")
line 10: id:int@0, id:pub@4(ws=" "), pun:=@8(ws=" "), id:bar@10(ws=" "), pun:++@13(ws=""), pun:+@15(ws=""), id:baz@16(ws=""), pun:;@19(ws="")
line 11: id:int@0, id:ham@4(ws=" "), pun:=@8(ws=" "), id:bar@10(ws=" "), pun:++@13(ws=""), pun:-@15(ws=""), pun:++@16(ws=""), id:baz@18(ws=""), pun:;@21(ws="")
line 13: id:int@0, id:qux@4(ws=" "), pun:=@8(ws=" "), id:bar@10(ws=" "), pun:++@13(ws=""), pun:+@15(ws=""), pun:++@34(ws=" "), id:baz@36(ws=""), pun:;@39(ws="")
```

P-SC-02 的 14 行 trailingWhitespace 精确为：

| 物理行 | trailing | 归属 |
| --- | --- | --- |
| 0 | `" "` | 第 0 行开始的块注释跨到第 1 行，下一 Token `2` 在不同逻辑行 |
| 1 | `" "` | `2` 后立即开始第二个块注释，跨到第 3 行，下一 Token `4` 在不同逻辑行 |
| 2 | `""` | 只有第二个块注释内容 |
| 3 | `""` | `4` 后无空白 |
| 4 | `""` | 空行 |
| 5 | `""` | 代码后无空白 |
| 6 | `""` | `//` 不增加空格 |
| 7 | `" "` | `0xE` 后立即开始跨行块注释，下一 Token `+` 在第 8 行 |
| 8 | `" "` | `;` 后、`//` 前的一个真实空格 |
| 9 | `" "` | `;` 后、`//` 前的一个真实空格 |
| 10 | `" "` | `;` 后、`//` 前的一个真实空格 |
| 11 | `" "` | `;` 后、`//` 前的一个真实空格 |
| 12 | `""` | `//` 不增加空格 |
| 13 | `" "` | 行内块注释空格已经归第二个 `++` leading；trailing 只有 `;` 后、`//` 前的一个真实空格 |

因此 `2(1,6)`、`4(3,2)`、`+(8,13)` 的 leadingWhitespace 全为 `""`，atBol 全为 true；第 0、1、7 行的注释空格各只出现一次。`0xE` 是 IntegerLiteral，它与下一行 `+` 的分隔由第 7 行 trailing 断言，不合成 `0xE+foo`。第 13 行第二个 `++` 的 ws 精确为同行注释产生的一个空格，该空格不得再计入第 13 行 trailing。完整宏 replacement 编译和展开结果归步骤 3 的 MacroEngine 测试。

### 7.3 `test_last_line_backslash` — P-SC-03

`{"int abc\\"}` 精确输出：`id:int(0,0,log0,ws="",BOL)`、`id:abc(0,4,log0,ws=" ")`、`pun:\(0,7,log0,ws="")`。重复 nextToken 都 nullopt，EOF position 为 0,8。

### 7.4 `test_block_comment_splice_layout` — P-SC-04

`{"/* com\\","ment */ int x;"}` 精确输出：

```text
id:int  (1,8)  logicalLine=0 ws="  " BOL=true
id:x    (1,12) logicalLine=0 ws=" "  BOL=false
pun:;   (1,13) logicalLine=0 ws=""   BOL=false
```

int 的两个前导空格分别来自块注释和 `*/` 后原空格。由于反斜杠拼接使注释与 int 同在 logicalLine 0，两段均归 int leading；lineLayouts 两项 trailing 精确为 `{0,""}`、`{1,""}`，不得在第 0 行重复记录注释空格。以首 Token 空白加 Token spelling 可重建可见行 `"  int x;"`，第二行为空。**不存在根边界行**；旧完整管线 `["#include /virtual/main.cpp:-1","  int x;",""]` 的等价新 LayoutSnapshot 断言属于步骤 3，并在新契约中使用边界占位而非 `#include` 文本。

### 7.5 `test_raw_prefix_after_identifier` — P-SC-05

`const char* b = COLORR"(y)";` 完整输出 `(kind:spelling@ch,ws)` 为：`id:const@0,""`、`id:char@6," "`、`pun:*@10,""`、`id:b@12," "`、`pun:=@14," "`、`id:COLORR@16," "`、`str:"(y)"@22,""`、`pun:;@27,""`。首 Token BOL=true，其余 false；COLORR 不触发 raw。

### 7.6 `test_unicode_and_udl` — P-SC-06

所有下列子输入都在同一槽位逐项检查：

1. `$name na$me 变量`：三个 id 的 `(spelling,ch)` 为 `($name,0)`、`(na$me,6)`、`(变量,12)`，UTF-16 长度 5/5/2，ws 为 `""/" "/" "`，BOL true/false/false。
2. `Deseret + "value x"`：Deseret 为 U+10400。`id:𐐀value(0,0,len7)`、`id:x(0,8,ws=" ")`，BOL true/false。
3. 单行 `$name na$me name$1 变量 ℘value a◌́ a· 𐐀value`（测试代码用 `QChar(0x0301)`、`QChar(0x00B7)`、`QString::fromUcs4()` 构造，不使用组合字符示意图作为字面量）：八个 id 的 start ch 依次为 **0,6,12,19,22,29,32,35**；spelling 精确为 `$name`、`na$me`、`name$1`、`变量`、`℘value`、`a+U+0301`、`a+U+00B7`、`U+10400+value`。首 ws 空，其余均一个空格。
4. `U+0301 + "abc"`：`pun:U+0301(0,0,ws="",BOL)`、`id:abc(0,1,ws="")`。`a+U+00A9+b`：`id:a@0`、`pun:U+00A9@1`、`id:b@2`，ws 全空。
5. `auto value = "text"$suffix; auto number=42变量;`：完整 spelling/kind/位置为 `id:auto@0`、`id:value@5`、`pun:=@11`、`str:"text"$suffix@13`、`pun:;@26`、`id:auto@28`、`id:number@33`、`pun:=@39`、`num:42变量@40`、`pun:;@44`。字符串包含 `$suffix`，数字是 IntegerLiteral。
6. `"text" + Deseret + " 42" + Deseret`：恰好 `str:"text"𐐀(0,0,len8)` 和 `num:42𐐀(0,9,len4,ws=" ")`。原迁移文字的 `5+2=7`、第二 Token ch=8 是笔误；`"text"` 本身是 6 个 UTF-16 code unit。

### 7.7 `test_strings_and_unterminated_string` — P-SC-07

先测普通/转义字符串 `"a\"b" "x"`：`str:"a\"b"(0,0,log0,ws="",BOL=true)`、`str:"x"(0,7,log0,ws=" ",BOL=false)`。再原样承接旧字符字面量输入 `'\'' 'ab' '\n'`：三个 Token 全部是 CharacterLiteral，spelling/ch 分别为 `'\''@0`、`'ab'@5`、`'\n'@10`，ws 为 `""、" "`、`" "`，BOL 为 true/false/false，logicalLine 全为 0；其中 `'ab'` 不多拆也不改分类。UDL 规则由 P-SC-06 覆盖。最后测 `{"\"abc","int x;"}`：`str:"abc(0,0,log0)`、`id:int(1,0,log1,BOL)`、`id:x(1,4,ws=" ")`、`pun:;(1,5)`；未闭合字符串不含换行。

### 7.8 `test_sharp_tokens` — P-SC-08

`a # b ## c` 精确为 `id:a@0`、`pun:#@2`、`id:b@4`、`pun:##@6`、`id:c@9`，ws 依次为 `""`、`" "`、`" "`、`" "`、`" "`。另测 `"  # ##a#b"`：首个 `#` 是 BOL Operator，后续 `##`、id:a、`#`、id:b 仍由同一游标输出；SourceCursor 不产生 Preprocessor kind。

### 7.9 `test_raw_delimiter_validation` — P-SC-09

逐项精确断言：

- `R"abcdefghijklmnop(x)abcdefghijklmnop"`：一个 str，spelling 全原文，0,0。
- `R"abcdefghijklmnopq(x)abcdefghijklmnopq"`：`id:R@0` + `str:"abcdefghijklmnopq(x)abcdefghijklmnopq"@1`。
- `R"a b(x)a b"`：`id:R@0` + `str:"a b(x)a b"@1`。
- `R"abc"`：`id:R@0` + `str:"abc"@1`，完整承接旧无 `(` 的 ill-formed raw 场景。
- `R"(//x/*y*/)"`：一个 str，注释标记全留在 spelling 中。
- `LR"(x)"`、`uR"(y)"`、`UR"(z)"`、`u8R"(w)"`：各一个 str，完整前缀。
- `R"(x)"sv`：一个 str，spelling 包含 `sv`。

### 7.10 `test_exact_whitespace_and_empty_lines` — P-SC-10

`{" \t "," \t a  b \t",""}` 只输出 `id:a(1,3,log1,ws=" \t ",BOL)`、`id:b(1,6,log1,ws="  ")`。lineLayouts 精确为 `{0," \t "}`、`{1," \t"}`、`{2,""}`。重复 nextToken 均 nullopt，不输出 Whitespace/FileEnd Token。

同槽位补齐旧 EOL 场景：空 QStringList 无 Token、lineLayouts 为空；`{""}` 无 Token、lineLayouts 仅 `{0,""}`；`{"a","","b"}` 的 a/b 分别在 `(0,0,log0)`、`(2,0,log2)`，两者 BOL=true，中间 layout 为 `{1,""}`。另原样测 `a  b\tc`：`a(0,0,ws="")`、`b(0,3,ws="  ")`、`c(0,5,ws="\t")`，logicalLine 全为 0，BOL 依次为 true/false/false。

### 7.11 `test_pp_numbers` — P-SC-11

`1e+2 0x1p-2 1+2 1'e+3` 精确为：

```text
fnum:1e+2  @0  ws=""   BOL=true
fnum:0x1p-2@5  ws=" "
num:1        @12 ws=" "
pun:+        @13 ws=""
num:2        @14 ws=""
fnum:1'e+3   @16 ws=" "
```

SourceCursor 与 `CppTokenizer::readNumber` 一致，无条件纳入 `'`，所以最后一项不是拆分 Token。同槽位原样加入 `0x10UL 3.14e-10 1.5f 010`：`num:0x10UL@0`、`fnum:3.14e-10@7`、`fnum:1.5f@16`、`num:010@21`，ws 依次为 `""、" "`、`" "`、`" "`，logicalLine 全为 0，BOL 依次为 true/false/false。

### 7.12 `test_operators` — P-SC-12

- `+ - * / % ^ & | ~ ! = < > [ ] ( ) { } , ; : . ?` 各为一个 Operator。
- `_x x1 中文` 为三个 Identifier。
- 多字符表是 **26** 项：`<<=、>>=、<=>、...、->*、::、++、--、+=、-=、*=、/=、%=、==、!=、<=、>=、&&、||、&=、|=、^=、<<、>>、->、.*`，空格分隔时各为一个 Operator。
- `<== >>==` 精确为 `<=、=、>>=、=`；`value>>=1;` 为 `value、>>=、1、;`。

### 7.13 `test_unterminated_escapes` — P-SC-13

1. `{"\"abc\\x","'x\\y"}`：第一行 str spelling `"abc\x`、0,0；第二行 chr spelling `'x\y`、1,0；均不跨行。
2. 为完整承接旧 `PpTokenizer::test_unterminated_escape`，分别单独扫描单物理行 `"abc\` 和 `'x\`：各产生一个到 EOF 的未闭合 str/chr，spelling 包含末尾反斜杠，EOF position 分别为 0,5 和 0,3。不能把这两个输入放成相邻两行，因为统一 SourceCursor 必须先执行反斜杠换行拼接。

### 7.14 `test_raw_empty_multiline_unterminated` — P-SC-14

- `R"()"`：一个 str，精确文本 `R"()"`。
- `{"R\"(a","","b)\""}`：一个 str，spelling `R"(a\n\nb)"`，起点 0,0，耗尽 position 2,3。
- `{"R\"(abc","def"}`：一个 str，spelling `R"(abc\ndef"`，起点 0,0，耗尽 position 1,3；重复 nextToken 为 nullopt。

### 7.15 `test_start_position` — P-SC-15

从 `(1,2)` 扫描 `{"skip","  int x"}`：

```text
id:int (1,2) logicalLine=1 ws=""   BOL=true
id:x   (1,6) logicalLine=1 ws=" "  BOL=false
```

不回读第 0 行，start 前的两个物理空格不进入 int 的 ws；EOF position 1,7。x 的 ch=6 来自索引 0/1 空格、2..4 int、5 空格、6 x。

### 7.16 `test_utf16_positions_after_literals` — P-SC-16

1. `Deseret + " x;"`：`id:Deseret(0,0,len2)`、`id:x(0,3)`、`pun:;(0,4)`。
2. `Deseret + "value x;"`：`id:Deseret+value(0,0,len7)`、`id:x(0,8)`、`pun:;(0,9)`。
3. `{"R\"tag(first","second)tag\"; int after;"}`：str spelling 为 `R"tag(first` 换行后接 `second)tag"` 的单个字符串（含中间一个换行符），起点 `(0,0)`、logicalLine 0；其后的 4 个代码 Token 均在 logicalLine 1：`;` 在 `(1,11)`（atBol=true、ws 空），`int` 在 `(1,13)`（atBol=false、ws 一个空格），`after` 在 `(1,17)`（atBol=false、ws 一个空格），语句末尾 `;` 在 `(1,22)`（atBol=false、ws 空），共 5 个 Token；EOF position 为 `(1,23)`。

### 7.17 `test_stop_requested`

stop handler 首次即 true 时 nextToken/peekToken 均为 nullopt、stopped=true、position 保持 start；停止后重复调用稳定。该槽位是 SourceCursor 取消契约，不提前测试 include/宏循环。

## 8. 旧测试迁移与退役时点

### 8.1 永久保留

- `TestCppTokenizer` 所有槽位继续守护独立 CppTokenizer/CppTokenCursor，不用 Unified 测试替代。
- 阶段 0 的 `test_token_line_splicing`、`test_token_comment_markers_in_literals`、`test_token_raw_strings_single_token` 和所有 `test_macro_engine_contract_*` 继续运行；步骤 3–4 只切换快照取数来源。
- `TestPpTokenizer::test_split_macro_params` 与 `test_compile_replacement_list` 保留到步骤 3 的 P-MACRO-01 和 replacement 编译断言通过后再退役。

### 8.2 步骤 2 退役的旧 CppPreprocessor 静态辅助断言

下列槽位的场景已由阶段 0 永久契约加本文件 P-SC 全覆盖，步骤 2 新测试通过后可从 `TestCppPreprocessor` 移除：

```text
test_combine_lines_ending_with_backslash          -> P-SC-01
test_replace_comments_with_space_char             -> P-SC-02
test_combine_backslash_trailing_space             -> P-SC-01
test_combine_backslash_multiple                   -> P-SC-01
test_combine_backslash_last_line                  -> P-SC-03
test_combine_backslash_in_block_comment           -> P-SC-04
test_comment_markers_inside_string                -> P-SC-07/13 + 永久字面量契约
test_escaped_quote_in_string                      -> P-SC-07 + 永久字面量契约
test_char_literals                                -> P-SC-07/13 + 永久字面量契约
test_quote_inside_comment                         -> P-SC-02/04 + 永久字面量契约
test_raw_string_basic                             -> P-SC-09/14 + 永久 raw 契约
test_raw_string_delimiter                         -> P-SC-09 + 永久 raw 契约
test_raw_string_with_comment_markers              -> P-SC-02/09 + 永久 raw 契约
test_raw_string_multiline                         -> P-SC-14/16 + 永久 raw 契约
test_raw_string_after_identifier                  -> P-SC-05
```

只删除对旧静态文本实现的直接表征，不删除永久公开管线场景。

### 8.3 步骤 2 退役的 PpTokenizer 词法槽位

以下旧私有词法槽位由右侧新测试等价替代：

```text
test_words_and_punct                              -> P-SC-08/12
test_unicode_and_dollar_identifiers               -> P-SC-06/16
test_space_before_flags                           -> P-SC-10
test_numbers                                      -> P-SC-11
test_strings / test_char_literals                 -> P-SC-07
test_unterminated_string                          -> P-SC-07
test_sharp_tokens                                 -> P-SC-08
test_raw_string_single_line                       -> P-SC-09/14
test_raw_string_delimiter                         -> P-SC-09
test_raw_string_multiline                         -> P-SC-14/16
test_raw_string_ill_formed                        -> P-SC-05/09
test_raw_string_prefixes_and_delimiter_validation -> P-SC-09
test_raw_string_empty_and_unterminated            -> P-SC-14
test_end_of_line_markers                          -> P-SC-10 logicalLine/lineLayouts
test_empty_and_whitespace_only_lines              -> P-SC-10
test_exact_whitespace                             -> P-SC-10
test_number_exponents_and_separators              -> P-SC-11
test_identifiers_and_punctuation                  -> P-SC-12
test_multi_character_operators                    -> P-SC-12
test_unterminated_escape                          -> P-SC-13（新增 EOF 单行等价场景）
test_start_position_and_line_text                 -> P-SC-15（私有 lineText 接口不保留）
test_prefix_before                                -> leadingWhitespace + Token 序列断言
test_location_materialization                     -> P-SC-06/14/16 + 步骤 1 view 生命周期
test_end_of_input_is_stable_and_predicates        -> P-SC-06/10 + P-BUF-01
```

步骤 2 后 `TestPpTokenizer` 只剩宏参数切分/replacement 编译所需槽位及辅助函数；步骤 3 再按迁移表完成最终退役。场景数量不减少，旧 EOL Token 断言等价迁移为 logicalLine、atBol 和 lineLayouts。

## 9. 提交切分与门禁

推荐 **两次本地提交**，不要把模型与词法混成一次难以审核的大 diff。

### 9.1 步骤 1 提交

1. 先写 `TestUnifiedTokenModel`、快照 Whitespace 断言和新公开类型声明，再实现模型。
2. 本步骤不创建/引用 `UnifiedSourceCursor`。
3. 专项 `test-cppparser --suite=TestUnifiedTokenModel`、`TestPreprocessorSnapshot`、`TestCppTokenizer` 通过。
4. Release `all-test-targets` + `ctest --output-on-failure`，随后 Debug 同样完整执行。
5. 主 Agent 通读完整 diff、自审通过后并行双审；无 Blocker/Major 才提交。

### 9.2 步骤 2 提交

1. 先写 `TestUnifiedSourceCursor` 的 17 个槽位及全部固定预期，再实现 SourceCursor。
2. 新测试与永久契约通过后，按第 8 节退役旧私有词法断言，不删除其它宏场景。
3. 专项运行两个 Unified 套件、`TestCppPreprocessor`、`TestPpTokenizer`、`TestCppTokenizer`。
4. Release/Debug 全量构建和全量 CTest；主 Agent 自审、平行双审后才提交。

两次提交都不接入 CppParser/CppPreprocessor 主路径。若测试暴露设计预期错误，必须回到代码证据和设计讨论，不得以实际输出反推修改 golden。

## 10. 性能与回归验证

步骤 1–2 是未接入的新模型，没有依据宣称 Parser 加速，也不新增 benchmark 框架。验收重点是正确性、view 生命周期和 O(源 UTF-16 code unit) 扫描；不在 Debug 或 gdb 下做性能结论。

每次收尾仍按项目 Parser 规则运行既有 GCC 15.3/C++17 Release 标准库 Parse/profile 验收，记录完整 Parse、各阶段、Statement 数和公开 API 结果，与同场景基线比较；这些提交的预期是主路径结果不变。真正性能 A/B 留到步骤 3–4 新主路径可运行后，使用 Release 直接执行、同编译器/标准库、self-time 不重复累加 inclusive。

## 11. 备选方案与否决理由

- **SourceCursor 跳过指令文本，由 DirectiveEngine 再扫 QString**：否决。会重复扫描同一行，且 define 拼接位置、注释空白需要第二套状态。
- **SourceCursor 发特殊 Directive 事件/EOL Token**：当前否决。`atBol + logicalLine + peekToken` 已足够界定指令，避免额外事件类型；最终结构化 Directive 仍在步骤 3 产生。
- **每个 Token 存 QString fileName**：否决。FileId + SourceManager 更直接，避免重复路径文本；步骤 4 适配旧接口时再取 canonicalPath。
- **扩展旧 TokenRange**：否决。新 `UnifiedTokenRange` 避免在步骤 1 改动 Legacy Evaluator/DeclarationParser 的结构语义。
- **步骤 1 实现物化/显示/TokenSequence**：否决。生产消费者要到步骤 4 才接入，提前实现违反 KISS。
- **全量 layout QStringList**：否决。SourceCursor 只保存 Token 精确空白和逐行 trailingWhitespace，不另造完整清理后源文件。

## 12. 未决问题与已核实修正说明

步骤 1–2 没有需要实现时再决定的接口悬空项。步骤 3 需另行固定非活动分支扫描接口、Directive payload、include checkpoint、Define 参数/replacement 编译及 Replay 元数据；这些不属于本设计提交的前置条件。

P-SC-02 原文的 `{1,+,2,4}` 与旧结果资源及 handleDefine 的单逻辑行行为不符，本文修正为指令 replacement `{1,+}`、后续 `2/4` 为普通代码。两位独立审核者均已核实该修正有 `preprocessor-comments-1-result.cpp:1-4` 和 `cpppreprocessor.cpp:863-877` 依据，属于纠正原文笔误而非改变旧语义；主 Agent 在汇报中说明即可，不再作为阻塞设计复审的用户拍板项。其余 P-SC-01/04/05/06/12/13 修改属于物理位置、UTF-16 计数、表项数量或拼接前置条件纠错，也不改变既定语义方向。
