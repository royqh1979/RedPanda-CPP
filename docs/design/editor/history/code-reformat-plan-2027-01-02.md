# 代码重排（Code Reformat）设计方案

状态：已于 2027-01-02 完成实施并归档。实施时经讨论调整为：排版引擎落在主程序 `RedPandaIDE/src/formatter/codeformatter.*`（`namespace CodeFormat`）而非 QSynEdit；QSynEdit 原自动缩进类 `Formatter`/`CppFormatter`/`PFormatter` 更名为 `Indenter`/`CppIndenter`/`PIndenter`；回写用一次 `replaceContent` 而非逐区间 applyEdit；`SemanticHints` 快照提升为默认开启的主路径。现行设计见 `../code-reformat-design.md`。

## 1. 目标与非目标

### 目标

- 把 QSynEdit 现有的 `Formatter` 接口增量扩展为**统一的语言格式化器接口**（同时承载 auto-indent 与批量重排）：以现有 `CppFormatter` 为门面实现批量重排。**编辑器格式化只走内部自行排版这一条路径**：`Editor`/`QSynEdit` 向引擎提供**行内容与现成的行级 token 列表（Document 常驻 `mTokens`）**，引擎直接在这些 token 上驱动有限状态机（FSM）产出空白替换编辑；不调用外部 astyle/clang-format 进程，不设置外部/内置双后端分支。auto-indent 与批量重排共享 `Formatter` 实例上的 `FormatOptions` 与缩进规则，保证敲代码缩进与格式化结果一致。
- 借鉴 clang-format 的核心思想——**只改 token 之间的空白区间，不改动任何非空白 token 的原文**；逻辑行（unwrapped line）上下文与最小空白替换输出——但**不移植** clang-format 的全量语法标注规模与惩罚值全局最优 DP 折行。
- 支持**选区/行范围格式化**、全文格式化、保存时格式化和设置页本地预览；格式化后光标、选区、断点、书签准确跟随，撤销只记录实际变化片段。
- 缩进规则与编辑器现有 `IndentStyleType`（Tab/Spaces）、缩进宽度、Tab Width 默认一致（提供“与编辑器缩进一致”默认开启项）。
- 可选接入 `CppParser` 的 identifier 语义信息辅助 `*`/`&` 指针声明与运算二义判断；**parser 不可用或无结果时回退纯词法启发式，不影响可用性**。

### 非目标（明确不做，防止范围膨胀）

- 不做宏展开：宏调用按原文 token 排版，绝不使用预处理器展开后的 token 替换源码。
- 不屏蔽非活动预处理分支：`#if`/`#ifdef`/`#else`/`#elif`/`#endif` 所有分支内的代码一视同仁排版。
- 不修改字符串、字符字面量、raw string、块注释正文与预处理指令续行内部的字符。
- 不追求 clang-format 完整 C++ 语法覆盖与全局 DP 最优折行；v1 对拿不准的语法角色采取“保持原空白”的保守策略。
- 不插入或删除花括号、分号、括号，不做 astyle `--add-braces`/`--remove-braces`/`--close-templates`/`--remove-comment-prefix` 这类改动非空白 token 的语法改写（它们违背“非空白 token 序列不变”不变式，内置引擎不做）。外部 astyle 进程排版功能随旁路移除，旧 `.astylerc`/astyle 选项若用户仍需可在系统外单独跑 astyle。纯空白区间内的 Tab/空格互转属于空白替换，由缩进生成规则自然支持。
- 不改动 parser 的 `CppTokenizer`、`SourceTokenCursor`、`CppPreprocessor` 默认行为。
- 不保留 `BaseReformatter`/`AStyleReformatter` 外部进程重排旁路。发行版打包脚本/包依赖中的 astyle 依赖（`packages/*/PKGBUILD.in`、`APKBUILD.in`、`debian/control`、`*.spec.in`、`packages/linux/01-in-docker.sh`、`packages/mingw/build-*.sh` 等）属跨平台 CI 与打包范畴，另起独立打包清理提交处理，不在本功能代码提交里混做。

## 2. 现有 astyle 重排工作流的根因与问题清单

现有链路：`MainWindow::on_actionReformat_Code_triggered`（`RedPandaIDE/src/mainwindow.cpp:7248`）→ `Editor::reformat`（`editor.cpp:5341`）→ `EditorManager::createReformatterForEditor`（`editormanager.cpp:858`，固定只构造 `AStyleReformatter`）→ `AStyleReformatter::refomat`（`astyleformatter.cpp:31`）→ `runAndGetOutput`（`RedPandaIDE/src/utils.cpp:23`）→ `QSynEdit::replaceContent`（`qsynedit.cpp:858`）。

已核实的现状问题（实施前按仓库 Bug 流程向用户汇报确认后再逐项动代码，不在本方案中默认顺带混入无关修改）：

1. **只支持整文格式化，无选区格式化**：`BaseReformatter` 只有 `refomat(const QString&, ...)` 全文进出接口（`basereformatter.h:25`）；`Editor::reformat` 固定传整个 `text()`（`editor.cpp:5352`），忽略当前选区。`Editor::reformat` 也不校验文件语言类型，非 C/C++ 文件同样会调外部 astyle。
2. **断点与书签在重排后被错误清除**：`Editor::reformat` 备份 `mBreakpointLines`/`mBookmarkLines` 后，在 `replaceContent` 之后调 `toggleBreakpoint(line)`/`toggleBookmark(line)` 循环“恢复”（`editor.cpp:5363-5377`）。这两个集合是 `Editor` 自己的 `QSet<int>`，`QSynEdit::replaceContent` 与 `Document::replaceContent`（`document.cpp:776`）均不清空它们，`toggle` 判断原行已存在就执行删除并发出 `breakpointRemoved` 信号，导致原有断点/书签被删。即使保留集合，旧行号在上下插入行后也会指错位置。
3. **光标按旧行列号硬回填**：`QSynEdit::replaceContent` 只保存旧 `CharPos` 并在替换后用 `ensureCharPosValid(oldCaret)` 恢复（`qsynedit.cpp:864-879`），上方行数或列宽改变后光标落到不相关位置，选区不保留。
4. **结果成败判定不可靠**：`astyleformatter.cpp:48-64` 以 stderr 非空判失败、完全不检查 `exitCode`；非零退出而 stderr 为空时 `isOk=true` 返回可能残缺的内容，`Editor::reformat` 仅判 `newContent.isEmpty()` 就直接替换全文。
5. **GUI 线程同步无超时等待、子进程环境为空**：`runAndGetOutput`（`utils.cpp:62-67`）在调用线程（GUI）`write` 全文后立即 `closeWriteChannel()` 与 `waitForFinished()`（无超时），stdout/stderr 靠 `readyRead` 槽收集，大输入/多输出下有管道堵塞风险，子进程卡死则 IDE 永久卡死；默认 `inheritEnvironment=false` 传入空 `QProcessEnvironment`。参数未加 astyle `--options=none`，外部 `.astylerc` 可能干扰结果（`-I` 已核实为 `--ascii`：设 `LC_ALL=C` 与英文提示）。
6. **全文替换的撤销与保存副作用**：`replaceContent` 把全文件旧 `QString` 文本作为一条 `ReplaceContent` 存入 undo（`qsynedit.cpp:865,876-877`）。开启 `autoFormatWhenSaved`（`editor.cpp:387-388,489-490`）时每次 Ctrl+S 起一次外部进程、全文替换、全文快照入 undo、全量重解析；`reformat` 失败只弹窗而 `save()` 继续保存未格式化内容。列模式下格式化还有历史教训（`qsynedit-design.md` 8.4 节：2023-03 列模式 astyle 格式化弄乱文档，根因修复当年放错了 API 层）。
7. **两套缩进参数与庞杂 UI**：`CodeFormatterSettings` 另有独立的 `indent_style`（默认 `fitTab`）与 `tab_width`（默认 4），与编辑器 `IndentStyleType`/`indentWidth` 不同步；`formattergeneralwidget.ui` 1081 行、60 多个 astyle 专有参数。预览 `FormatterGeneralWidget::updateDemo()`（`formattergeneralwidget.cpp:329-357`）每次控件改动都在 GUI 线程同步拉起外部 astyle，找不到二进制时预览框直接显示报错文本。

### 对 astyle 引擎本身的上限判断

astyle 3.6.13 核心是 `ASFormatter.cpp`（8,738 行）+ `ASBeautifier.cpp`（4,442 行）两个流式状态机，缺少独立的 token 语义角色标注层，对 lambda `{}` 与初始化列表 `{}` 的区分、复杂参数列表和模板 `>>` 的折行靠启发式硬编码。LLM/LLVM 19 的 clang-format 核心五文件（`Format.cpp` 4,170、`TokenAnnotator.cpp` 6,376、`UnwrappedLineParser.cpp` 5,065、`ContinuationIndenter.cpp` 2,846、`WhitespaceManager.cpp` 1,801 行）合计已超 2 万行——本方案借鉴其分层思想，但不试图复刻其全部规模。

## 3. 词法输入选型：为什么用 `CppSyntaxer` 而不是 `CppTokenizer`

| 对比项 | `CppTokenizer`（parser 裸词法器） | `CppPreprocessor` / `SourceTokenCursor` | `CppSyntaxer`（QSynEdit 高亮词法器） |
|---|---|---|---|
| 空白 token | 跳过（列号补回） | 折叠为空白分隔 | **独立 `TokenId::Space` token，整行从 0 到行尾无缝铺满** |
| 注释 | **未合并成 Comment token**：`readOperator` 的 `/` 只判 `/=`（`cpptokenizer.cpp:532`），`//`、`/*` 拆成普通 `/`、`*` 等 operator/identifier token 并参与 `matchingBracketIndex` 配对 | `replaceCommentsBySpaceChar`（`cpppreprocessor.cpp:818-947`）把块注释缩成 1 个空格写回缩短后的新行串、吞掉跨行后续行（位置前移）；`SourceTokenCursor::scanBlockComment` 同样折叠成 pending 空格（`sourcetokencursor.cpp:237`），不产注释 token | **`TokenType::Comment` 独立 token，`lexState`/`RangeState` 跟踪跨行块注释，原文逐字保留** |
| 其他跳过/变换 | 跳过 `[[...]]`、`__extension__`、`__attribute__(...)`、`alignas`、`_Pragma`（`cpptokenizer.cpp:177-210`）；`#include` 标为 `FileBoundary`；位置存 `line/column` 无绝对偏移 | 宏展开、非活动 `#if` 分支跳过（`skipToBranchDirective`） | **不展开宏、不屏蔽任何 `#if` 分支、不跳属性，直接给精确 char `pos` 和 `len`** |

结论：parser 链的设计目标是“语义 token 序列”（符合 C/C++ Phase 3 注释折叠、宏展开、活动分支筛选），与 formatter“未展开原文无损、只改空白”的要求相反。`CppSyntaxer` 本身就是无损逐行词法器，formatter 自建局部 `CppSyntaxer` 实例逐行 `setLine`/`next()` 扫描输入文本即可。

使用 `CppSyntaxer` token 流的三个实测注意点（写代码时必须遵守）：

1. **跳过 `len == 0` 的 token**：`CppSyntaxer` 会发出长度为 0 的内部标记 token（`Document::scanLineCollectTokensNoLock` 对此显式 `if (len == 0) { next(); continue; }`，见 `document.cpp:129`）。收集器只接纳 `len > 0` 且 `pos >= prevEnd` 的 token。
2. **每行以 `LineTokensInput` 提供行文本与行内 `LineToken` 列表**：`LineToken.pos` 是行内字符下标（相对该行 `text` 起算），坐标统一用 `(line, ch)` 原生行内位置，不需要也不使用全文绝对字节偏移（彻底避免 CRLF/LF 宽度换算问题）。对于 `TokenCacheMark::Valid` 的行，`mTokens` 已经通过 `pos == expectedPos` 且最终 `expectedPos == text.size()` 的无缝铺满校验，直接可用；若输入含行尾 `\` 续接，`CppSyntaxer` 在 `setLine` 中会把行尾 `\` 从内部扫描行 `mLineString` 截去（`mHandleLastBackSlash`），使 token 结束位置到不了原始 `text.size()`，这类行在 Document 中本来就被标为 `Uncacheable`——**不要对它重跑一次同样的语法器去硬凑铺满**，而是在快照里把它标为 `tokensComplete = false`（不可重排的不透明行），FSM 对该行本身文本、其内部换行以及相邻跨行拼接一律原样保留不动。
3. **`lexState` 是 token 扫描结束时的 `mRange.state`**（`cpp.cpp:1817` 与 `syntaxer.cpp:293,307` 均 `m.lexState = currentSyntaxStateValue()`）：块注释首行结尾的 token 可能 `lexState` 已回到 `rsUnknown`，不能单靠 `lexState` 判断 gap 是否处于注释内。**稳妥禁换行规则**：只要相邻 token `i` 或 `i+1` 的 `tokenType` 为 `Comment`/`String`/`Character`/`Preprocessor`，或 `token[i+1].lexState` 属于非代码延续状态（如 `rsAnsiCComment`、`rsString`、`rsRawStringNotEscaping` 等），该 `gap` 禁止删除换行；跨行块注释内部各行 `gap` 的换行与原缩进默认原样保留（只允许开启 `alignMultilineComment` 时调整行首空白到对齐列，绝不改换行符数量）。这条保守超集规则保证绝不会把两行字符串/宏/注释拼坏。

## 4. 总体架构：token 流驱动的有限状态机（FSM）

### 4.1 接口分层、输入契约（行内容 + token 列表）与数据流

#### 统一在 `Formatter` 接口与 `CppFormatter` 门面下

- `Formatter`（`libs/qsynedit/qsynedit/formatter/formatter.h`）是项目自有接口；全仓目前只有 `CppFormatter` 一个实现（`SyntaxerManager::getFormatter` 创建交 `QSynEdit::mFormatter` 持有，`QSynEdit` 已有 `formatter()`/`setFormatter()`）。
- 原三个虚方法（`supportLanguage`、`calcIndentSpaces`、`shouldRecalcIndent`）签名不变，交互式 auto-indent 热路径不改；`calcIndentSpaces` 仍返回 int 空格列数。
- 批量重排新增 `virtual QVector<TextReplacement> formatText(const FormatRequest &req) const` 在基类中声明，**非纯虚、默认返回空**（兼容直接继承 `Formatter` 的既有测试桩类，如 `auto_indent_paste_bench.cpp:32`）。`CppFormatter` 覆写它，声明在 `cppformatter.h`，函数体与内部 FSM 辅助类全部放在独立新文件 `formatter/cppbatchformatter.cpp`（C++ 允许同类成员函数分翻译单元定义），私有 FSM 类型不暴露在 `cppformatter.h`。
- `FormatOptions mOptions` 存放在 `Formatter` 基类（`formatOptions()`/`setFormatOptions()`）：同一个 `mFormatter` 同时服务敲代码 auto-indent 与批量重排，同一份配置保证结果一致。
- **共享 `LineToken` 类型避免头文件循环**：把 `LineToken` 与 `lineTokenEnd` 从 `document.h`（现 42–69 行）原样移到新头文件 `libs/qsynedit/qsynedit/linetoken.h`（只依赖 `syntaxer/syntaxer.h` 的类型），`document.h` 与 `formattypes.h` 都 include 它。这样 `FormatRequest` 直接传 `QVector<LineToken>`（8B POD），不需要平行再造一套 token 结构，也不引入 `document.h` ↔ `formatter.h` 循环包含。

#### 输入契约：调用方给行内容与 token 列表，FSM 不再重跑词法

FSM 的输入单元是**按行组织的 `(行文本, 行 LineToken 列表)`**，与 `DocumentLine` 的存储形态一一对应：

- `LineToken.pos` 本来就是行内字符下标（0 基），`tokenType()`、`kind()`、`lexState()` 都已由 `CppSyntaxer` 算好；相邻非空白 token 之间的空白就是 `Space` token（非 lazy 常驻缓存 `TokenCacheMark::Valid` 的 `mTokens` 已通过连续铺满校验，`pos` 无缝衔接）。
- 坐标统一用 QSynEdit 原生 `CharPos{ line, ch }`（行号 + 行内字符下标），不用全局 UTF-16 绝对偏移——**完全不涉及 CRLF 与 LF 换行宽度差异**，跨行空白区间自然表示为 `{lineA, endChA}` 到 `{lineB, startChB}`。
- `FormatRequest` 只持值语义/只读快照数据，不持 `QSynEdit*` 控件指针，因此 `formatText` 是纯函数，默认在调用线程同步运行，需要时也可放后台线程跑。

#### 共享数据类型（`formatter/formattypes.h`，由 `formatter.h` 包含）

```cpp
#include "../types.h"   // CharPos
#include "../linetoken.h"

enum class BraceWrap { Attach, Break };
enum class ReflowMode { KeepUserBreaks, ReflowToColumnLimit };
enum class PointerAlign { LeftStar, MiddleStar, RightStar }; // int* p / int * p / int *p

struct BraceWrapRules {
    BraceWrap function = BraceWrap::Attach;
    BraceWrap control = BraceWrap::Attach;
    BraceWrap namespace_ = BraceWrap::Attach;
    BraceWrap extern_ = BraceWrap::Attach;
    BraceWrap class_ = BraceWrap::Attach;
    BraceWrap enum_ = BraceWrap::Attach;
    BraceWrap else_ = BraceWrap::Attach;
    BraceWrap catch_ = BraceWrap::Attach;
};

struct FormatOptions {
    // 字段明细与默认值同 9.1 节；静态工厂见下
    QString presetName = QStringLiteral("Red Panda");
    bool preserveBraces = true;
    BraceWrapRules braceWrap;
    bool indentFromEditor = true;
    bool useTabs = false;
    int indentWidth = 4;
    int tabWidth = 4;
    int continuationIndent = 4;
    bool alignAfterOpenBracket = true;
    bool indentAccessModifiers = false;
    bool indentNamespaces = false;
    bool indentClasses = true;
    bool indentSwitchCase = true;
    bool indentPreprocessor = false;
    int columnLimit = 100;
    ReflowMode reflowMode = ReflowMode::KeepUserBreaks;
    int maxConsecutiveBlankLines = 1;
    PointerAlign pointerAlignment = PointerAlign::LeftStar;
    PointerAlign referenceAlignment = PointerAlign::LeftStar;
    bool spaceBeforeParenControl = true;
    bool spaceInsideParens = false;
    bool spaceBeforeInitListBrace = false;
    bool keepOneLineBlocks = false;
    bool keepOneLineStatements = true;
    bool useParserSemantics = false;

    static FormatOptions defaults();
    static FormatOptions presetLLVM();
    static FormatOptions presetGoogle();
    static FormatOptions presetAllman();
    static FormatOptions presetAttach();
    static FormatOptions presetLinux();
    static FormatOptions presetStroustrup();
    static FormatOptions presetMozilla();
    static FormatOptions presetWebKit();
    static FormatOptions presetMicrosoft();
};

struct LineRange {
    int startLine = 0;
    int endLine = -1; // 0 基闭区间；endLine < startLine 表示全文
};

// 行输入快照：text 为该物理行文本（不含换行符），tokens 覆盖 [0, text.size()) 无缝铺满
struct LineTokensInput {
    QString text;                    // 该物理行文本（不含换行符）
    QVector<LineToken> tokens;       // COW 拷贝 QVector，快照本身 O(行数) 指针引用递增
    bool tokensComplete = true;      // true: tokens 无缝铺满 [0, text.size())；
                                     // false（Uncacheable，如 \ 续接行）：该行与相邻跨行拼接原样保留不改
};

struct TextReplacement {
    CharPos from;       // 含
    CharPos to;         // 不含；与 from 同行时 chTo > chFrom，跨行时自然表达跨行空白替换
    QString newText;    // 新空白串（内置引擎输出纯空白，含换行时行尾用统一的 LF/CRLF 由回写层按文档换行风格拼接或直接用 from/to 跨行替换内部行）
};

struct FormatRequest {
    QVector<LineTokensInput> lines; // 全文档各物理行的内容与 token 列表快照（保证全文上下文准确）
    LineRange lineRange;            // 只发射落在该范围内的编辑；无效范围表示全文
    FormatOptions options;          // 完整配置快照（调用方默认传 formatter->formatOptions()）
    const IdentifierSemanticSnapshot *semantics = nullptr; // 可选预取 identifier 语义快照
};
```

关于跨行 `newText` 换行符：跨行 `TextReplacement` 的 `newText` 内部换行统一写 `'\n'`，由 QSynEdit 回写接口在把多行文本映射回 `Document` 行列表时按行处理（QSynEdit 内部按行存储文本、换行符属于行间隔而非行内容），因此引擎层完全不需要知道文档是 CRLF 还是 LF。

#### `Formatter` 基类增量声明（`formatter.h`）

```cpp
class Formatter {
public:
    // 既有三个纯虚保持不变 ...
    const FormatOptions &formatOptions() const { return mOptions; }
    void setFormatOptions(const FormatOptions &opt) { mOptions = opt; }
    // 非纯虚默认空实现：直接继承 Formatter 的现有测试桩无需改动即可编译
    virtual QVector<TextReplacement> formatText(const FormatRequest &req) const;
protected:
    FormatOptions mOptions;
};
```

#### 数据流（唯一内部路径）

```
Editor::reformat（Editor 提供内容与 token 列表）
  │ ① 一次 Document 锁内取输入快照与版本号：lines[i] = { lineText(i), 行 mTokens（COW）, tokensComplete }
  │    - TokenCacheMark::Valid 行：直接用常驻 mTokens，tokensComplete=true（零重复词法扫描！）
  │    - Uncacheable / 尚未解析行（极少，典型为 \ 续接行）：tokensComplete=false，
  │      FSM 不对其文本与相邻跨行拼接产出编辑，只保留作上下文
  │ ② 组装 FormatRequest{ lines, lineRange(选区行或全文), options = formatter()->formatOptions(), semantics? }
  ▼
formatter()->formatText(req) const   （CppFormatter 实现，定义在 cppbatchformatter.cpp）
  │  LineSegmenter 按非 Space 的 LineToken.kind/tokenType 切逻辑片段
  │  LayoutFSM（BlockStack + StmtState）在 token 流上迁移，Space token / 行间 gap 出 SpaceDecision
  │  WhitespaceEmitter 只输出落在 lineRange 内、只覆盖空白区间的 TextReplacement{from,to,newText}
  ▼
QVector<TextReplacement> edits
  ▼
QSynEdit::applyTextReplacements(edits, expectedContentVersion)
  │  同一编辑块/同一 undo、contentVersion 未变才应用、恢复光标与选区、返回 oldLineToNewLine 行映射
  ▼
Editor 按返回行映射差集更新断点与书签（绝不调 toggle），并按 doReparse 参数触发既有重解析逻辑
```

**token 列表与行文本一致性约定**：当 `tokensComplete=true` 时，FSM 信任 `LineTokensInput.tokens` 覆盖该行 `[0, text.size())`（非空白 token 之后紧接 `Space` token 或下一 token 起点，`lineTokenEnd` 的既有相邻 `pos` 推导可直接复用；`tokenType()==Space` 的项就是空白 token，FSM 只对这些空白 token 的跨度与行间换行空白产出 `TextReplacement`，绝不把非空白 token 的字符范围包进任何 `TextReplacement.from/to`）。当 `tokensComplete=false` 时，该行全部字符以及指向下一行的行末换行均视为禁改区，FSM 仅利用相邻完整行的状态完成上下文衔接。测试里给引擎喂的 token 列表统一用测试辅助函数调用 `CppSyntaxer` 扫描生成（与生产 `scanLineCollectTokensNoLock` 相同的收集规则）。

### 4.2 为什么采用“单向 token 流 + 小段缓冲状态机”，而不是 astyle 式全文双机回改

- `CppSyntaxer` 已经消除了词法歧义（字符串、raw string、注释、字符、数字、预处理 token 都已是原子 token），FSM 不再需要 astyle 那种“遇到 `/` 或 `"` 再判一次是不是字符串”的词法猜测。
- FSM 以**单个逻辑片段**（一条语句、一个块开/闭边界、一个控制头+体片段、一条预处理行，通常几十到几百个 token）作为有界缓冲窗口，读完一个片段内的 token 后即可在缓冲窗口上局部回看/前瞻（如看 `{` 后是否跟 `;` 或 `,`），一旦离开片段就提交该片段空白决策、释放缓冲。复杂度严格 **O(N)**，不回头重排前文。
- FSM 输出的是**幂等的规则函数**：输入 token 角色与相邻空白信息确定，输出就确定。测试直接断言“格式化两次与格式化一次结果逐字节相同”。

## 5. FSM 数据结构、状态与迁移规则

### 5.1 跨片段块上下文栈 `BlockStack`

每个入栈帧 `Frame` 记录排版需要的上下文（纯 POD，几十字节）：

- `kind`：`CodeBlock`（普通 `{` 块）、`ClassLike`（`class`/`struct`/`union` 体，涉及访问标签缩进）、`Namespace`（可选是否缩进）、`EnumBody`、**`InitList`（初始化列表/花括号参数 `{`，内部逗号当参数分隔，不触发语句级块缩进）**、`Paren`（`(`）、`Bracket`（`[`）。
- `parenRole`（仅 `Paren`）：`Control`（`if`/`for`/`while`/`switch`/`catch` 条件括号）/ `Call`（函数调用参数列表）/ `Decl`（函数声明参数列表）/ `Plain`（普通表达式括号）。`for` 条件括号额外置 `inForParen = true`，使其内部的 `;` 不切语句。
- `openColumn`：开括号在目标排版中的起始列（计算续行对齐列用）。
- `alignColumn`：若括号后首 token 与开括号在同一物理行，则为首 token 的列号（续行“对齐首参数”模式用）；否则为 `0`（未设置，用阶梯续行缩进）。
- `stmtDepthAtOpen` / 其他标志：标记进入本括号前的语句状态。

栈顶 `topNonParenFrame()` 用于判断当前语句是否处于块级深度；`stack` 中未闭合 `(`/`[` 数量决定逗号/分号/运算符换行优先级。

### 5.2 FSM 语句/片段状态枚举 `StmtState`

- `StmtStart`：期望一条新语句/声明/块起始（决定当前行缩进基准）。
- `InHeader`：读到 `if`/`for`/`while`/`switch`/`catch` 关键字（`LineTokenKind` 已有 `If`/`For`/`While`/`Do`/`Try`/`Catch`；`switch` 用 keyword 文本辅助）进入控制头；条件 `)` 闭合后进入 `ExpectHeaderBody`。
- `ExpectHeaderBody`：条件 `)` 已闭合，下一个 token 若是代码块 `{` → 弹入 `CodeBlock` 并进入 `InBlock`；若是 `;` → 单行空体语句，按 `spaceAfterHeaderBeforeBrace/semicolon` 规则处理；否则为无花括号控制体 → 子语句缩进 +1 层临时缩进直到该子语句结束。
- `InStatement`：普通语句/表达式中，维护 `expectOperand`（见 5.4 一元/二元运算符判定）、`lastSignificantRole` 等轻量状态。
- `AfterBlockClose`：刚关闭一个 `CodeBlock`/`ClassLike`/`Namespace`/`EnumBody` 的 `}`：根据下一 token 决定合并到同一行还是换行——接 `;`、`,`、`)`、`]` 时**不空格或按固定规则同行**，接 `else`/`catch`/`while`（do-while 尾）时按 `breakAfterCloseBrace`/`elseIfStyle` 决定是否换行，其余接普通语句时换行。
- `PreprocessorSegment`：当前片段为预处理原子行，只处理缩进（默认列 0 或按 `indentPreprocessor` 选项）与前后空行保留，内部 token 间距一律不改。
- `StandaloneComment`：独立行注释/块注释片段，只调整行首缩进与前后空行（保留行内正文原样）。

### 5.3 逻辑片段切分规则（LineSegmenter）

从 token 流顺序读入当前缓冲片段，命中以下边界即结束当前片段并移交 FSM：

1. 代码块 `{` 开（`kind == LBrace` 且被标为 `Block` 而非 `InitList`）：片段在 `{` 处结束（`{` 归入本片段末尾），随后 `BlockStack` 压入块帧，`StmtState` 置 `StmtStart`。`}` 关闭块时单独以 `}` 开启收尾片段（或把 `} else {` 合并为一个组合片段）。
2. `;` 且栈内所有 `Paren` 帧都非 `inForParen`、且不在未闭合 `Paren`/`Bracket` 内：语句结束。同时处理 `class Foo {...};` 中类块 `}` 后紧跟的 `;`（并入 `AfterBlockClose` 片段同一行）。
3. 访问控制标签（`Identifier`/keyword `public`/`private`/`protected` 且下一个非空 token `kind == Colon` 且位于类块内、当前片段只有这一个词）：冒号处结束片段，`StmtState` 记录访问标签特殊缩进（`indentAccessModifiers`）。
4. 预处理原子行、行注释且其 `gap` 含换行、或 token 间 `gap` 含换行且当前缓冲为空：独立成片段，避免空行和孤立注释被吞并。
5. `else`/`catch`（`kind` 为 `Else`，文本 `catch`）紧跟在 `AfterBlockClose` 之后：与前一 `}` 组成片段尾部的“连接段”，由 `BraceWrapping`/`BreakElseIf` 选项统一决定 `} else` 同行还是分行，保证风格幂等。

### 5.4 token 角色与关键二义判定（FSM 局部上下文解决，不建 AST）

FSM 在每个 token 进入片段缓冲时计算轻量角色 `Role`：

- **代码块 `{` vs 初始化列表 `{`（`BraceInit` vs `BraceBlock`）**：
  - 前驱非空 token 为赋值/二元运算符（`=`、`=` 复合赋值、`(`、`[`、`,`、`{`（且外层非代码块直接起始例外）、三元 `:`/`?`、`return`、`->`（返回 trailing 少见，保守）或 `std::initializer_list` 赋值上下文）→ `InitList`。
  - 前驱为 `)`（函数声明尾/ lambda 参数表尾 / `if(...)` 控制头尾）或 `Identifier`/`>` 且处于类/函数定义头上下文 → 代码块 `CodeBlock`（lambda 体 `{` 按 `CodeBlock` 处理正是正确效果）。
  - 前驱为 `->` 后跟类型再 `{`（trailing return）、`= default`/`= delete`（后跟 `;` 无块）按普通声明处理。
  - **拿不准默认保守**：当 `{` 所在片段已跨多行或配对 `}` 内不含顶层 `;`（更像数据初始化列表）且 `}` 后跟 `;` 或 `,` 时优先 `InitList`；其余默认 `CodeBlock`。`InitList` 帧内的 `,` 与 `{`/`}` 按表达式括号规则排版（短的不拆行，超长的按逗号断行，不额外加块缩进空行）。
- **一元 / 二元运算符**（`+`、`-`、`*`、`&`、`&&` 等符号 token）：FSM 维护 `expectOperand` 布尔状态——在 `StmtStart`、任一运算符后、`(`/`[`/`,`/`{`/`:`/`?`/`return` 后 `expectOperand = true`；在 `Identifier`/`Number`/字符串/`Character` 或闭括号 `)`/`]` 后 `expectOperand = false`。
  - `expectOperand == true` 时的 `+`/`-` → 一元正负号（与右侧操作数间 `NoSpace`，与左侧运算符间按规则空格）；`*`/`&` → 解引用/取地址（左侧按前驱决定空格，右侧 `NoSpace`）。
  - `expectOperand == false` 时的 `+`/`-`/`*`/`&` → 二元运算符，两侧空格（除 `alignPointer` 作用于指针声明 `*`/`&`）。
  - `++`/`--`（符号文本）固定前后无空格（前置在左、后置在右由 `expectOperand` 判断，空格规则只给外侧）。
- **指针/引用 `*`/`&` 声明 vs 运算**：先看 `expectOperand` 与左侧 token 类型——左侧为类型关键字（`int`/`char`/`auto`/`void`/`const` 等）、`>`（模板类型尾）、`::` 或 parser 快照判定为类型名的 `Identifier`，且处于声明起点（`StmtStart`/类型说明符序列中，而非 `a * b` 乘法式）→ `PointerOrRef`，按 `pointerAlign`（`Type`：`int* p`、`Middle`：`int * p`、`Name`：`int *p`）生成空格。左侧判定不确定且 parser 快照无信息时默认按声明上下文保守规则，只影响空格风格不影响语义。

### 5.5 空格决策与“绝不改变词法”的白名单保护

每个相邻 token 间隙输出三类之一：`Newline(indentCols)`、`SingleSpace`、`NoSpace`。为彻底保证“token 序列不变”，**`NoSpace` 和 `Space1` 的执行必须经过词法拼接安全检查**：

1. **禁删换行检查**：命中第 3 节第 3 条的原子/跨行 gap 规则时，绝不输出 `NoSpace`，也绝不把含换行的 gap 改成单行空格。
2. **拼接重词法化检查（collapse safety）**：把 `NoSpace`（或把 `SingleSpace` 删除）落到 `[a, b)` 之前，检查左 token 末字符与右 token 首字符（必要时看末两/首两字符）直接相邻是否会被重读成另一个 token 或注释：
   - 字母/数字/标识符字符相邻（`int` + `a`、数字后缀 `u` + 标识符等）→ 必须空格；
   - `+`+`+`、`-`+`-`、`&`+`&`、`|`-`|`、`<`+`<`、`>`+`>`、`-`+`>`、`:`+`:`、`#`+`#` → 必须保留空格（**两个独立 `>` token 之间 v1 一律不主动合并为 `>>`**：即使原文是 `> >`，保持至少 1 个空格在合法 C++03/C++11 下语义都安全，且幂等；`CppSyntaxer` 已合成的单个 `>>` token 本身就不动）；
   - `/` + `/` 或 `/` + `*`、`*` + `/`（会拼出注释定界符或注释结束符）→ 必须空格（注释内已被禁改规则挡住，代码里同样防呆）；
   - `.` 与数字、`R` 与 `"`（会拼 raw string 前缀）等 → 必须空格。
   - 函数名与 `(`（`foo` + `(`）本身不会重词法化，所以 `NoSpace` 安全，由风格规则决定加不加空格。
3. **单向一致性（幂等核心）**：所有空格规则只由 `(Role(prev), Role(cur), 当前 FSM 状态/栈顶帧 kind)` 决定，**不依赖“当前 gap 原本有没有空格”来决定出 1 个空格还是 0 个空格**（唯一例外是“拿不准保持原空白”的角色——保持原空白本身幂等：第一次不变，第二次也不变）。

### 5.6 缩进生成

- 基准缩进单位：直接复用编辑器/文档的 `IndentStyleType`（Tab 或 Spaces）与缩进宽度 `step`、Tab 显示宽 `tabWidth`；输出空白串采用与 `qsynedit-design.md` 中 `genSpaces` 相同的换算规则（`Spaces` 全空格；`Tab` 模式按 `indentWidth` 折算 `\t` 加余数空格——此处与编辑器 Tab/Space 生成约定一致，避免缩进字符与 auto-indent 两套风格）。
- 块缩进层级：由 `BlockStack` 中非 `InitList` 的 `CodeBlock`/`ClassLike`/`Namespace`（按 `indentNamespaces`）帧数累加；`case`/`default` 冒号按 `indentSwitchCase`；访问标签按 `indentAccessModifiers` 比所在类体少一档或平档；续行未闭合 `Paren`/`Bracket` 优先对齐 `alignColumn`（首参数列对齐），无 `alignColumn` 时按 `continuationIndent` 追加 `continuationWidth`（默认 = `step`）阶梯列。
- `columnLimit` 折行只改后续行的起始列，绝不影响非续行语句的基准列。

### 5.7 断行与行宽策略（v1 简化贪心，v2 可选小 DP）

- **结构换行**（始终按配置执行）：代码块 `{` 位置按第 9.1 节正交的 7 个 `BraceWrap`（`Attach`/`Break`）字段（函数、控制语句、namespace、类、枚举、`else`、`catch`）加总开关 `preserveBraces` 决定（`preserveBraces=true` 时保持原 `{` 换行/同行位置不动）；`}` 后接 `;`/`,`/`)` 等固定不空格同行，接普通语句换行。`KeepOneLineBlocks`/`KeepOneLineStatements` 按第 9.1 节字段处理。不采用 astyle 17 个单值枚举直搬，原因是 astyle 源码（`ASFormatter::fixOptionVariableConflicts`，`ASFormatter.cpp:368-465`）本身就是“4 种基础 `braceMode` + 若干修饰开关”的叠加（`Allman`→`BREAK_MODE`；`Java`→`ATTACH_MODE`；`KR` 与 `Linux`→同为 `LINUX_MODE` 仅 `Linux` 额外设 `minConditionalIndent=1.5` 档，见 `ASFormatter.cpp:378-380,414-418`；`Stroustrup`→`LINUX_MODE` + `breakClosingHeaderBraces`；`Mozilla`/`WebKit`→`LINUX_MODE` 各自不同类/命名空间断行覆盖），直搬成互斥枚举既丢失重叠规律又让 `kr`/`linux` 几乎看不出差别。
- **原文换行保留倾向**：对普通表达式内的原有换行，`ReflowMode` 默认 `KeepUserBreaks`（保留原文已有的合理断行位置，仅规范化其缩进和空格），避免格式化把用户精心换行的表达式揉成一团后重折成别的样子。提供 `ReflowToColumnLimit` 模式才主动重排超限逻辑行。
- **超限行贪心折行**（在 `ReflowToColumnLimit` 下或 `KeepUserBreaks` 下仅对超过 `columnLimit` 的单个逻辑片段触发）：片段累计目标列宽超限时，在已标注候选断点中选优先级最高且位置不超过当前列最远的断点切行——逗号后（最高） > `||`/`&&` 前 > 赋值运算符前 > 比较/位运算前 > 二元算术运算符前 > `.`/`->` 成员访问前。切点后继续累加直到再次超限；找不到合规断点（如单个超长字符串字面量）保持原样不强折。
- **v2 可选小窗口 DP（不在首版范围）**：若后续实测贪心折行在嵌套函数调用上不够美观，可在单片段缓冲（规模小）上跑 `(col, lastBreakPenalty)` 的小状态 DP，接口与输出 `TextReplacement` 完全不变。

## 6. 选区格式化、列模式与 parser 语义快照

### 6.1 选区/行范围格式化

- 外部传入的是行号闭区间 `[startLine, endLine]`；纯引擎内部始终对**整个 `fullText`** 建 `CppSyntaxer` token 流并跑 FSM（这样选区首行的括号/缩进上下文完全正确，不会从 `rsUnknown` 硬算），**但 `WhitespaceEmitter` 只发射位于 `[startLine, endLine]` 覆盖范围内、且两端都完全落在该范围内的 `gap` 的 edit**（严格不越界到选区外，行首缩进 gap 若左端在选区首行起点处允许包含）。
- 菜单行为：有普通选区 → 取选区覆盖的首末行号（若选区从行尾空白起算未选中下一行内容则不含下一行）；无选区 → 格式化全文（可选后续扩展“格式化当前函数块”，v1 默认全文）。
- 列选区/列模式：先取列选区覆盖的**行号包络**按普通行范围格式化，应用编辑时显式进入 Normal 语义并正确保存/恢复光标与选区模式（遵循 `qsynedit-design.md` 8.4 的 `internalSetCaretPos`/`setActiveSelectionMode` 约定，绝不靠全文 `replaceContent` 顺带重置模式）。

### 6.2 可选 `CppParser` identifier 语义查询（快照式预取，绝不在 FSM 中实时查）

为了让 `int* p` / `Foo<Bar>* p` 与 `a * b` 的 `*` 判定更准，引入一个**可选纯数据快照接口**，不把 parser 耦合进引擎：

- 接口定义在纯引擎侧（纯虚或 `std::function` 值类型）：
  - 输入：一组待消歧 `Identifier` token 的位置与文本（`(line, col, name)` 列表）；
  - 输出：`QHash<Key, IdentifierClass>`，`IdentifierClass ∈ { TypeName, ValueName, Unknown }`。
- **两阶段预取保证幂等与线程安全**：
  1. FSM 正式排版前，先在收集好的 token 流中筛出少量“`*`/`&` 左邻 identifier 需要判定是不是类型名”的候选位置（去重、上限封顶，如每次格式化最多查 512 个不同标识符位置，超出部分直接走词法启发）；
  2. IDE 适配层若启用语义辅助，**在 FSM 开跑前一次性同步/限时拉取**这些位置的结果填充快照表；FSM 运行时**只读这张快照表**，不回调 parser——parser 后台解析进度不会在 FSM 中途改变结果，保证同一份输入快照下输出严格幂等。
- IDE 侧查询实现：复用 `CppParser::findStatementOf(fileName, phrase, line, ch)`（`RedPandaIDE/src/parser/cppparser.h:75`）查该位置名称绑定的声明，按 `PStatement` 的 `StatementKind`（`parserutils.h:69`：`Class`/`EnumType`/`EnumClassType`/`Typedef` 归为 `TypeName`，`Variable`/`LocalVariable`/`GlobalVariable`/`Parameter`/`Function` 等归为 `ValueName`）映射；也可用 `listTypeStatements` 做辅助。查询失败（非项目文件、文件未打开/未解析完成、行号超出 parser 范围、非活动 `#if` 分支无 Statement、锁竞争超时）一律写 `Unknown`。
- 默认首版**纯词法启发式即可独立工作并通过全部测试**，`semantics` 参数留 `nullptr`；parser 语义快照作为独立增量项在后续开启并用开关保护（默认开/关视实测误标率决定），绝不影响无 parser 环境。

## 7. 编辑器回写、光标/选区映射与最小撤销

### 7.1 QSynEdit 批量区间替换接口（不经过 `replaceContent`）

在 QSynEdit 增加公开方法（`qsynedit.h/.cpp`）：

```cpp
// edits 的 from/to 为文档行内 CharPos，按文档位置严格递增且互不重叠。
// 返回 oldLineCount+1 个映射值：oldLineToNewLine[oldLine] 为旧行首内容映射到的新行号。
QVector<int> QSynEdit::applyTextReplacements(const QVector<TextReplacement> &edits,
                                             int expectedContentVersion = -1);
```

内部规则：

- **版本失效保护**：`expectedContentVersion >= 0` 且 `mDocument->contentVersion() != expectedContentVersion` 时直接返回空 `QVector<int>()`，不应用任何编辑（`Editor` 默认同步调用时版本自然一致，参数保留给将来异步调用复用）。
- **一次编辑块、一条 undo**：一次 `beginEditing()`（`finally` 保证 `endEditing()`），锁内把 `TextReplacement`（`CharPos` 起止）转换成文档区间替换/受影响行更新并走现有 `recordChange` 原语，使全部变更共享同一个 `changeNumber`：一次 undo 完整回退格式化，redo 一次恢复。不调用 `replaceContent`，不往 undo 塞全文件旧文本。跨行替换只改空白字符，行拆分/合并后新行文本正确写入 `DocumentLine`。
- **光标与选区恢复**：`QSynEdit` 内部按 `TextReplacement` 序列构造 `(line, ch)` 单调位置映射（未改动的 token 区间精确平移；落在被替换空白内的列偏移钳制到新空白内），用内部 setter 恢复 caret、selection 起止与选择模式（遵循 `qsynedit-design.md` 8.4 的内部 setter 约定），并尽量保持原滚动位置（按 topLine 行映射恢复）。
- **重解析/token 缓存**：编辑完成后走 QSynEdit 现有信号与 `Document` 重解析/token 缓存失效流程；`Editor::reformat` 保留 `doReparse` 参数语义（现有 `reparseCountBefore = mReparseRequestCount` 与 `doReparse && mReparseRequestCount == reparseCountBefore` 判断逻辑保留，避免影响既有测试对重解析次数的断言）。

### 7.2 断点、书签映射（IDE 层，绝不用 `toggle`）

`Editor` 侧收到非空 `oldLineToNewLine` 后：

- 对 `mBreakpointLines`/`mBookmarkLines` 的旧行号逐行映射（`oldLineToNewLine.value(oldLine)`，钳制到合法行号并对多旧行映射到同一新行的情况去重），用新旧集合求差集，**只对差集执行真正的增删与信号通知 / `BreakpointModel` 同步**，绝不备份后对原集合循环 `toggle`。
- `BreakpointModel` 若通过 `breakpointRemoved` 等信号更新模型数据，断点行号迁移走显式的模型断点行号更新/按文件重设断点接口，不依赖 `toggle` 副作用。

## 8. 模块落点、构建注册与测试规划

### 8.1 目录、文件职责、构建注册与旧外部 astyle 旁路清理

统一接口与内核都在 QSynEdit 的 `formatter/` 家族内（与 auto-indent 同一 `Formatter` 基类、同一 `mFormatter` 实例）：

- `libs/qsynedit/qsynedit/linetoken.h`：从 `document.h` 移入 `LineToken` 与 `lineTokenEnd`（原逻辑逐字不变，`document.h` 改为 include 它）。
- `libs/qsynedit/qsynedit/formatter/formattypes.h`：`FormatOptions`、`BraceWrapRules`、`LineRange`、`LineTokensInput`、`TextReplacement`、`FormatRequest`、`IdentifierClass`/`IdentifierSemanticSnapshot`（无 QObject 纯数据头）。
- `libs/qsynedit/qsynedit/formatter/formatter.h` / `formatter.cpp`：基类加 `mOptions`、`formatOptions`/`setFormatOptions` 与 `formatText` 默认空实现（`formatter.cpp` 若已存在则把默认 `formatText` 定义放其中——先核对 CMake 中 `formatter` 是否登记了 `.cpp`：`QSYNEDIT_QT_PLAIN_CPP` 第 22 行已有 `qsynedit/formatter/formatter`，故基类方法放 `formatter.cpp` 即可）。
- `libs/qsynedit/qsynedit/formatter/cppformatter.h`：只加一行 `QVector<TextReplacement> formatText(const FormatRequest &req) const override;`。
- `libs/qsynedit/qsynedit/formatter/cppbatchformatter.cpp`：`CppFormatter::formatText` 定义 + 预设工厂定义 + 全部内部 FSM 辅助类与 `applyTextReplacements` 测试辅助工具。注册进 `libs/qsynedit/CMakeLists.txt` 的 `QSYNEDIT_QT_PLAIN_CPP`（加 `qsynedit/formatter/cppbatchformatter`），同步加进 `libs/qsynedit/xmake.lua` 的显式 `.cpp` 列表并核对根 `xmake.lua` 是否另列源文件。

**旧外部 astyle 重排旁路整体移除（不留双路径、不留死代码）**：

1. 删除 `RedPandaIDE/src/reformatter/` 下 `basereformatter.h/.cpp` 与 `astyleformatter.h/.cpp`（共 4 个文件，删除后 `reformatter/` 空目录一并去掉），同步移除：
   - `RedPandaIDE/CMakeLists.txt` 中的 `src/reformatter/basereformatter` 与 `src/reformatter/astyleformatter` 共 **6 处**条目：`target_qt_plain_cpp(RedPandaIDE ...)`（117、118 行）、`test-editor`（294、303 行）、`test-widgets`（425 行 `basereformatter`）、`test-refactor`（646 行 `basereformatter`）；
   - `RedPandaIDE/xmake.lua`（179–180 行）对应两条；检查遗留 qmake `.pro`（若有列 `reformatter` 源文件）一并移除。
2. 清理 `Editor` 与 `EditorManager` 的外部格式化注入回调：
   - `Editor`：移除 `mGetReformatterFunc`、`setGetReformatterFunc`、`getGetReformatterFunc`（`editor.cpp:239,4723-4728`、`editor.h:343,578` 及 `GetReformatterFunc` 类型声明与 `#include "../reformatter/basereformatter.h"`）；
   - `EditorManager`：移除 `createReformatterForEditor` 与 `editormanager.cpp:94-95` 的 `setGetReformatterFunc` 绑定（测试桩 `RedPandaIDE/test/test_editor_manager_stubs.cpp:6` 若包含 `astyleformatter.h` 也同步清理其中对应桩实现）；
   - 注意 `libs/qsynedit/test/resources/editormanager.cpp` 是测试用 `QFINDTESTDATA` 当文本读取的源码 fixture 文件、不编译进目标，**不动它**。
3. `Editor::reformat(bool doReparse)` 改为直接走内部路径：
   - 语言守卫（`supportLanguage` 匹配当前 `fileType` 或 `mFormatter` 非空且 `formatText` 支持；对没有 `mFormatter` 的语言直接返回）；
   - 根据选区状态算 `LineRange`（普通选区取首末行；无选区全文；列模式取行包络，详见 6.1）；
   - 从 Document 一次锁内取 `QVector<LineTokensInput>`（含 `contentVersion`）与 `options = formatter()->formatOptions()`（若开启 parser 语义辅助，此时按 6.2 预取快照）；
   - `QVector<TextReplacement> edits = formatter()->formatText(req)`；`edits` 为空直接返回（不重写文档、不发信号、不新增 undo）；
   - `oldLineToNewLine = applyTextReplacements(edits, contentVersion)`（若因版本变化未应用则重新取一次快照同步再算一次或直接放弃本次并记日志），按 7.2 更新断点/书签；
   - 保留原 `mReparseRequestCount`/`doReparse` 后的 `reparse()`/`checkSyntaxInBack()`/`reparseTodo()` 触发判断与 `QMessageBox` 取消（内部引擎不出进程错误，仅在极端失败时记日志不弹模态框，保证保存流程不被弹窗打断）。
4. 设置路径清理：`FormatterPathWidget`（astyle 路径选择页）从设置对话框创建处移除并删除 `formatterpathwidget.{h,cpp,ui}` 文件及构建注册；`EnvironmentSettings::AStylePath`/`setAStylePath`/`mAStylePath`/`astyle_path` 键已无其他消费方（已 grep 确认仅 `editormanager`、`formatterpathwidget`、`formattergeneralwidget` 引用，本次一并改掉后即为死代码），从 `EnvironmentSettings` 移除。`FormatterGeneralWidget` 改写为编辑内置 `FormatOptions`（见 9.2）。

### 8.2 测试归属与不变量

- **纯排版内核测试进 `test-qsynedit`**（不依赖 IDE、不需要 `QSynEdit` 控件实例——直接构造 `CppFormatter fmt; fmt.setFormatOptions(...); fmt.formatText(req)` 测纯函数输出；`QSynEdit::applyTextReplacements` 的批量编辑/undo/光标恢复测试放 `test-qsynedit` 现有编辑器测试套件的 QWidget 用例中）：
  - 新测试类 `TestCppBatchFormatter`：`libs/qsynedit/test/test_cppbatchformatter.h` / `.cpp`，含 `Q_OBJECT` → 加入 `libs/qsynedit/CMakeLists.txt` 的 `target_moc_classes(test-qsynedit ...)` 列表；在 `libs/qsynedit/test/main.cpp` 注册套件（支持 `--suite=TestCppBatchFormatter`）。
  - golden fixtures 放 `libs/qsynedit/test/resources/formatter/`（`.in.cpp` / `.expected.cpp` 成对），并核对 `libs/qsynedit/CMakeLists.txt` 中 `copy_test_qsynedit_resources` 资源拷贝列表同步加入新 fixture（若按文件枚举拷贝；若为目录整体拷贝则核对目录已包含）。

- 每个 golden 用例除比对外，统一断言 4 条机器不变量（**不写死结构体尺寸/字节数**）：
  1. **非空白 token 序列完全一致**：用独立的局部 `CppSyntaxer` 重新扫描格式化后的结果，剔除 `Space` token 后每个 token 的 `text`（`pos,len` 精确切片）与原输入 token 序列逐个相同（跨行字符串/注释由 `CppSyntaxer` 重扫验证未被拼接/切断；预处理续行作为整体比较区间文本序列）。
  2. **幂等**：`format(format(x))` 与 `format(x)` 逐字节相等（在有 `lineRange` 的选区用例中也断言再次同范围格式化幂等）。
  3. **禁改区零变化**：字符串、raw string、块注释内部换行结构（非行首缩进字符外）、`#define` 续行内部字符完全未变；选区范围外偏移区间原文逐字相等。
  4. **区间合法性**：所有 `TextReplacement` 互不重叠、严格递增、不覆盖任何非空白 token 字符。
- 覆盖场景清单（正式断言，调试中发现的 case 也保留为正式断言）：
  - 基本运算符/一元负号/`++`/`--`/三元/`a - -b`（必须保留空格！）、`*`/`&` 声明与乘法/取地址、`a / *p`（防止拼成 `/*`）；
  - `if`/`else if`/`for`（条件里含 `;` 和 `,`）/`while`/`do-while`/`switch`/`case`/`default`/访问标签；
  - lambda（含捕获、参数列表、`mutable`、trailing return、单行 lambda 与多块 lambda 并存于函数参数内）；
  - 初始化列表（`= {1, 2}`、`vector<int>{{1,2},{3,4}}`、`Point{x, y}`、`new Foo{...}`）与代码块相邻（`if (x) { Foo f{1,2}; }`）；
  - 模板嵌套 `vector<vector<int>>`（v1 不主动合并 `> >` 或安全合并规则测试）、比较表达式 `a < b && c > d`、模板函数调用歧义保守保留；
  - 多行 `/* ... */`（含中间行带 `*` 与不带 `*`）、跨行普通字符串 `\` 续接、跨行 raw string `R"(...)"`、多行 `#define FOO(x) \ ...`、宏体内的 `{`/`;`/关键字不得改变外层缩进栈；
  - 所有预处理条件分支（`#if 0`/`#ifdef`/`#else`/`#endif` 内部代码）均被正常格式化，词法状态与语法高亮一致地按源码顺序逐行流转，不因分支是否激活而跳过；`Preprocessor` token 相邻 gap 只许调整行首缩进或保留换行，预处理行绝不被拼行也不参与代码块缩进栈。
  - 选区格式化只改选中行、选区首行处于 lambda/函数块深处时缩进正确；
  - 编辑器侧集成测试放 `test-editor`（光标在改动点上方/下方保持指向同一 token、撤销一次完整恢复、redo 恢复、断点/书签保留且行号随增删移动、列模式格式化不破坏选择模式）。`RedPandaIDE/CMakeLists.txt` 中 `test-editor` 与 `RedPandaIDE` 主目标的 `target_qt_plain_cpp` 列表均需同步新源文件，qmake 遗留工程若含显式列表按仓库惯例核对。

- **既有编辑器测试场景完整迁移（不丢场景）**：原通过 `setGetReformatterFunc` 注入 `StaticReformatter`/`AppendingReformatter`/`SingleLineReformatter` 的测试，改为在测试文件内定义小型 `TestBatchFormatter : public QSynedit::Formatter`（或继承 `CppFormatter`）覆写 `formatText`，返回等价固定文本替换算出的 `TextReplacement`（`Static` 返回把全文替换为给定 `newContent` 的合法区间集合、`Appending`/`SingleLine` 返回对应追加/单行替换区间），通过现成的 `editor.setFormatter(...)` 注入。涉及位置与断言原样保留：
  - `RedPandaIDE/test/test_editor_display.cpp:154` 附近（格式化后 caret、`topLine()==50`、`topSegment()==0` 保持——改走 `applyTextReplacements` 后内容未覆盖行光标映射仍应满足原断言，若断言语义因真正区间替换更优而成立则保留原断言实测验证，不预先放宽）；
  - `RedPandaIDE/test/test_editor_manager_reparse.cpp:287,327,340` 附近（`reformat(false)` 不重解析而 `mModified` 等内部路径按原逻辑处理、`reformat(true)` 触发一次解析、`autoReparseEnabled()==false` 不触发、`reformat(true)` 后恢复、`autoFormatWhenSaved` 下 `save()` 触发与 `save(true, true)` 触发次数等全部场景保留；原 `AppendingReformatter` 若产生重叠追加文本，改为等价能产生非重叠空白/行编辑的小 `TextReplacement` 集合，保持“文本被修改但修改行不变/增加”的测试意图）。
- `test-editor` 源文件登记：`test-editor` 原来已链 `editor`/`editormanager` 等，移除 294、303 行 `src/reformatter/*` 后确保所需源文件仍在（新纯内核在 QSynEdit 内，`test-qsynedit` 与 `RedPandaIDE` 链接 `qsynedit` 即自动带上 `cppbatchformatter`；`test-editor` 若直接编译 qsynedit 源码而非链接 `qsynedit` 库，也同步把 `cppbatchformatter` 加进相应源列表——实施时以实际链接方式核对一次）。

### 8.3 性能目标与测量

- 纯引擎内存中运行，无进程启动开销，且正常路径直接消费 Document 已缓存的非 lazy `mTokens`（不重复跑词法扫描）；目标 Release 下对 miniaudio.h（约 4 MB、9.58 万行）全文格式化耗时达到几十毫秒以内量级（实测后记录自测基线，不预先写死为硬门禁阈值）。
- 若有 profile 脚本，按 AGENTS 规则随 `test/resources/` 入库并在 `docs/profile/` 专门文档写明命令与输入输出；计时直接跑 Release 二进制，不在 gdb 下计时。

## 9. 设置模型、配置迁移与设置页简化

### 9.1 `FormatOptions`、预设工厂与旧配置迁移

#### 设计原则：引擎只读扁平正交字段，预设工厂仿 clang-format `get*Style` 结构

参考 LLVM 19 `clang/lib/Format/Format.cpp` 的做法：`getGoogleStyle`、`getMozillaStyle`、`getWebKitStyle`、`getGNUStyle`、`getMicrosoftStyle` 都**不是**给引擎传一个“预设枚举”让它到处 switch，而是先 `= getLLVMStyle()` 拿一份完整默认值、再覆盖十几个字段，产出扁平的 `FormatStyle` 值（`BraceWrapping` 各成员也是展开的独立布尔）。照搬这一结构到本引擎：

- **预设只是静态工厂函数**：`static FormatOptions presetLLVM()`、`presetGoogle()`、`presetAllman()` 等返回填好的完整 `FormatOptions` 值。FSM 运行时**完全不读“当前选了哪个预设名”**，只读各字段的值。
- `presetName`（`QString`）仅作设置页下拉显示与持久化标记；用户在设置页手动改任意非默认字段时把 `presetName` 置为 `"Custom"`。切换预设下拉时由工厂函数一次性重填各控件（而不是逐个字段改触发 60 次重绘，用 `QSignalBlocker` 包住刷新后统一调一次预览）。
- 编辑器/文档缩进作为默认基底：`defaults()` 中 `indentFromEditor = true`，使预设默认不强行改变用户缩进字符与宽度；`presetLLVM()` 等具体预设里给出的 `useTabs`/`indentWidth`/`columnLimit` 仅在 `indentFromEditor=false` 时生效（预设的列宽/空格/缩进开关仍生效）。

#### 字段清单（约 24 个，替代 60+ astyle 参数直映射）

- `presetName`（`QString`，默认 `"Red Panda"` 或 `"LLVM"`，配合 `preserveBraces` 说明见下）；
- `preserveBraces`（`bool`，**内置默认 `true`**）：保持原 `{` 的断行/同行位置，只修缩进与空格（忠实对应旧 `fbsDefault` 不传 `--style` 时的 `NONE_MODE` 语义，也符合用户“只想调缩进空格、不想全文件花括号位置翻篇”的常见预期）；
- `braceWrap`（POD 子结构，7 个枚举字段，每字段类型为 `enum class BraceWrap { Attach, Break }`，当 `preserveBraces=false` 时生效）：
  - `function`（函数/类外与类内函数定义体 `{`；lambda 体归此类或 `control` 由规则明确：lambda 体按 `function`）；
  - `control`（`if`/`else if`/`for`/`while`/`switch`/`do` 体及 `try` 体 `{`）；
  - `namespace_`（命名空间 `{`）、`extern_`（`extern "C" {` 默认与 `namespace_` 同组规则或单独字段，取单独字段 `extern_` 使 `attach-extern-c` 有落点）；
  - `class_`（`class`/`struct`/`union` 体 `{`）、`enum_`（`enum`/`enum class` 体 `{`）；
  - `else_`（`else`/`else if` 关键字相对前 `}` 的断行或 attach，`Attach` 即 `} else {`、`Break` 即 `}
else {`）、`catch_`（`catch` 关键字相对前 `}` 同理）。
  - 注：块首 `{` 自身的 `Attach`/`Break` 与 `else_`/`catch_` 搭配生成 `} else {`、`}\nelse {`、`}\nelse\n{` 等组合时，规则必须全函数统一（由一个小的 `emitBlockBoundary` 辅助函数集中计算，杜绝散在各分支写出的字符串组合不幂等）。
- `indentFromEditor`（默认 `true`）、`useTabs`（默认 `false`）、`indentWidth`（默认 4）、`tabWidth`（默认 4）：前者的总开关，后者在 `indentFromEditor=false` 时用；
- `continuationIndent`（续行阶梯列数，默认 = `indentWidth`）与 `alignAfterOpenBracket`（默认 `true`：有对齐目标时首参数对齐优先）；
- `accessModifierOffset`（访问标签列偏移：用 `-indentWidth`/`0` 两档不够直观，直接给整数列偏移默认 `-indentWidth/2` 在预设里算好整数列值；简单起见首版用 `indentAccessModifiers`（`bool` 默认 `false`）：`false` = `public:` 标签比类内成员少缩进一档（即对齐类 `{` 后一层中的成员退一格），`true` = 标签不额外退格。内部计算列偏移整数统一夹在 `>=0`）；
- `indentNamespaces`（默认 `false`）、`indentClasses`（类体是否额外缩进，默认 `true`）、`indentSwitchCase`（`case` 标签相对 `switch` 是否缩进一档，默认 `true`；`case` 内语句恒比 `case` 标签多一档）、`indentPreprocessor`（预处理指令行是否跟随代码缩进，默认 `false` 顶格）；
- `columnLimit`（`int`，默认 `100`）与 `reflowMode`（`KeepUserBreaks` 默认 / `ReflowToColumnLimit`）；`maxConsecutiveBlankLines`（默认 `1`，0 表示不压缩连续空行）；
- `pointerAlignment`（`PointerAlign { LeftStar, MiddleStar, RightStar }`，默认 `LeftStar`）、`referenceAlignment`（同枚举，默认 `LeftStar`）；
- `spaceBeforeParenControl`（默认 `true`，`if (`）、`spaceInsideParens`（默认 `false`）、`spaceBeforeInitListBrace`（`int a{1}` vs `int a {1}`，默认 `false`）；
- `keepOneLineBlocks`（默认 `false`）、`keepOneLineStatements`（默认 `true` 保持原单行 `if (a) b();` 不被强制拆行——`Preserve` 语义下用户原本写在一行的短语句不主动拆开）；
- `useParserSemantics`（默认 `false` 起步保守，parser 语义快照接口就绪并实测误标率后再决定默认开关）；
- **无后端枚举、无外部进程路径**：引擎选择唯一为内置 `Formatter::formatText`；旧 `CodeFormatterSettings::getArguments()` 在迁移完成后仅作只读历史配置输入（用于把旧 `brace_style` 等键一次性映射到 `FormatOptions`），不再拼 astyle 命令行。

#### 命名预设工厂关键参数表

下表列出各工厂相对 `defaults()`（`preserveBraces=true`、其余空格/缩进走编辑器与默认）主要覆盖的字段；`wrap` 各列顺序为 `function / control / namespace_ / extern_ / class_ / enum_`（均 `Attach`=A、`Break`=B；`else_`/`catch_` 单独两列给出 A 或 B）。预设的命名风格规则取自 LLVM `llvmorg-19.1.7` 的 `Format.cpp`/`Format.h` 与 AStyle `3.6.13` 的 `fixOptionVariableConflicts` 及 `shouldBreakBrace`（`ASFormatter.cpp:6080-6191`）对照；所有预设 `else_`/`catch_` 若对应参考风格相同则一致：

| 预设工厂 | `preserveBraces` | function | control | namespace_ | extern_ | class_ | enum_ | else_ | catch_ | 其他关键差异（相对 `defaults()`） |
|---|---|---|---|---|---|---|---|---|---|---|
| `defaults()`（Red Panda 默认） | `true` | — | — | — | — | — | — | A | A | 保持括号原位置；缩进跟随编辑器；只规范缩进、空格、超长行可选 |
| `presetLLVM()` | `false` | A | A | A | A | A | A | A | A | `spaceBeforeParenControl=true`、`pointerAlignment=RightStar`（LLVM `PAS_Right` 即 `int *p`）；`indentSwitchCase=false`（LLVM `IndentCaseLabels=false`）；`indentNamespaces=false`；`indentAccessModifiers=false`；`columnLimit=80` |
| `presetGoogle()` | `false` | A | A | A | A | A | A | A | A | 基于 `presetLLVM()`，按 `Format.cpp:1642-1662` 改：`indentSwitchCase=true`、`pointerAlignment=LeftStar`（Google `PAS_Left` 即 `int* p`）、`indentAccessModifiers=false`（Google `AccessModifierOffset=-1` 即比成员少 1 格）、`keepOneLineStatements=true`（Google 允许无 else 短 if/循环单行，首版用 `keepOneLineStatements` 保守保持原单行即可） |
| `presetAllman()` | `false` | B | B | B | B | B | B | B | B | 全部断行；`indentClasses=true` |
| `presetAttach()`（Java/Attach） | `false` | A | A | A | A | A | A | A | A | 对应 astyle `STYLE_JAVA`（`ATTACH_MODE`） |
| `presetLinux()` | `false` | B | A | B | A | B | A | A | A | 对应 clang-format `BS_Linux` 与 astyle `LINUX_MODE` 主体规则：`Format.h:1778` 注释即“Like Attach, but break before braces on function, namespace and class definitions”；astyle `shouldBreakBrace` 在 `LINUX_MODE` 下控制语句不断行、`namespace`/`class`/顶层函数断行（`ASFormatter.cpp:6136-6186`） |
| `presetStroustrup()` | `false` | B | A | A | A | A | A | B | B | 对应 clang-format `BS_Stroustrup`（“Like Attach, but break before function definitions, catch, and else”，`Format.h:1878`）与 astyle `STYLE_STROUSTRUP`（`LINUX_MODE` 但 namespace/class 不断行、`breakClosingHeaderBraces=true`） |
| `presetMozilla()` | `false` | B | A | A | A | B | B | A | A | 对应 astyle `STYLE_MOZILLA`（`LINUX_MODE` 下 namespace 不断行、class 与 struct 断行，Mozilla enum 特判断行，`ASFormatter.cpp:1474,6161`）与 clang-format `BS_Mozilla`（enum/function/record 断行、namespace 不断行）的并集主体 |
| `presetWebKit()` | `false` | B | A | A | A | A | A | A | A | 对应 clang-format `BS_WebKit`（“Like Attach, but break before functions”，`Format.h:2111`）及 astyle `STYLE_WEBKIT`（namespace/class 不断行、顶层函数断行，仅函数比 WebKit clang 更窄处按 astyle 对齐） |
| `presetMicrosoft()` | `false` | B | B | B | B | B | B | B | B | 括号规则同 `presetAllman()`；空格/列宽参考 `getMicrosoftStyle`：`columnLimit=120`、`spaceBeforeParenControl=true` |

注意术语与列映射的两处细节，实施时按此表对齐不要混：

1. **`PointerAlign` 术语映射**：clang-format `PAS_Left` = `int* p`（对应 `LeftStar`），`PAS_Right` = `int *p`（对应 `RightStar`）；astyle `--align-pointer=type` = `int* p`（`LeftStar`）、`name` = `int *p`（`RightStar`）。预设工厂直接按原风格语义填对应值（`presetLLVM` 按 LLVM 原值 `PAS_Right` 填 `RightStar`，`presetGoogle` 按 `PAS_Left` 填 `LeftStar`）；设置页下拉文案直接显示具体例子 `"int* p"`、`"int * p"`、`"int *p"`，不写容易混淆的 Left/Right 文字标签。
2. **`indentSwitchCase` 与 `keepOneLine` 默认值**：`defaults()` 的 `keepOneLineStatements=true` 只表示“原本在同一行且无强制换行规则的单行短语句保持一行”，当 `preserveBraces=false` 且 `control` 设为 `Break`（如 Allman 预设）时，控制体 `{` 被移到新行自然使多行体无法保持一行，二者不冲突（顺序：先定块换行规则，再判断是否单行 `keepOneLine` 保留；`keepOneLine` 只在目标 `{}` 位置本来就允许同行的前提下生效，并受 `columnLimit` 约束）。

#### 旧 `CodeFormatterSettings` 迁移表

持久化键 `brace_style` 为 `enum FormatterBraceStyle`（`RedPandaIDE/src/utils/types.h:41-59`），取值 `0..16` 共 17 个值。迁移到内置引擎时（首次把 `backend` 切到 `BuiltIn` 或 `presetName` 升级）按 `brace_style` 映射到上表预设工厂；用户另改过的 `indent_namespaces`、`indent_classes`、`indent_modifiers`、`indent_cases`、`align_pointer_style`/`align_reference_style`、`max_code_length`/`break_max_code_length` 等非默认字段在对应预设值之上覆盖（**不再把旧 `indent_style`（默认 `fitTab`）与 `tab_width` 强灌给编辑器**：仅当检测到用户显式修改过、或用户关闭 `indentFromEditor` 时才应用，避免旧默认 Tab 把 Spaces 项目全转 Tab）：

| `brace_style` 整数值与枚举名 | 原 astyle 参数（`codeformattersettings.cpp`） | 内置迁移目标预设 | 差异/降级说明（一次性在设置页迁移提示中说明） |
|---|---|---|---|
| 0 `fbsDefault` | （不发 `--style`） | `defaults()`（`preserveBraces=true`） | 不主动改花括号位置，只规范缩进与空格；与 astyle `NONE_MODE` 默认最接近 |
| 1 `fbsAllman` | `--style=allman` | `presetAllman()` | 直接对应 |
| 2 `fbsJava` | `--style=java` | `presetAttach()` | `fbsDefault` 默认值是 `fbsJava`，但原 astyle 语义为 Attach 全贴；新默认配置只对全新用户用 `defaults()`，老配置 `brace_style=2` 迁到 Attach 保持原有行为不变 |
| 3 `fbsKR` | `--style=kr` | `presetLinux()` | astyle `kr` 就是 `LINUX_MODE`（不带 `1.5` 次条件缩进怪癖），映射到本 `Linux` 正合适 |
| 4 `fbsStroustrup` | `--style=stroustrup` | `presetStroustrup()` | 直接对应 |
| 5 `fbsWitesmith` | `--style=whitesmith` | `presetAllman()` | 原 Whitesmith 的“花括号比语句多缩进一档”（`braceIndent`）首版不做，迁移到最近似断行风格的 Allman |
| 6 `fbsVtk` | `--style=vtk` | `presetAllman()` | 同上，VTK 部分花括号缩进不单独支持，退到 Allman |
| 7 `fbsRatliff` | `--style=ratliff` | `presetAttach()` | 括号位置同为 Attach；Ratliff 的 `{` 自身缩进修饰不做 |
| 8 `fbsGNU` | `--style=gnu` | `presetAllman()`（或可选 GNU 修饰） | 断行位置同为 `BREAK_MODE`；GNU 特殊括号半档/双格缩进首版不单独支持（若加 `indentBraces` 开关则 Allman 开启它） |
| 9 `fbsLinux` | `--style=linux` | `presetLinux()` | 对应 astyle `LINUX_MODE`；不带 `minConditionalIndent=1.5` 次条件缩进微调 |
| 10 `fbsHorstmann` | `--style=horstmann` | `presetLinux()` | Run-in 花括号（`if (x) {` 后体语句紧贴 `{` 不换行）不在首版范围，退到 Linux 断行模式 |
| 11 `fbs1TBS` | `--style=1tbs` | `presetLinux()` | 1TBS 附带 `--add-braces` 会自动插 `{`，属于改动非空白 token，按第 1 节非目标不迁移该行为，仅保留其 `LINUX_MODE` 括号规则 |
| 12 `fbsGoogle` | `--style=google` | `presetGoogle()` | 括号位置同为 Attach；Google 访问标签偏移等细节按第 9.1 预设表近似 |
| 13 `fbsMozilla` | `--style=mozilla` | `presetMozilla()` | 对应 Mozilla 主体括号规则 |
| 14 `fbsWebkit` | `--style=webkit` | `presetWebKit()` | 对应 WebKit 函数断行规则 |
| 15 `fbsPico` | `--style=pico` | `presetLinux()` | Run-in + attach-closing-brace 小众组合，不单独实现，退到 Linux 断行 |
| 16 `fbsLisp` | `--style=lisp` | `presetAttach()` | Lisp 风格为 Scheme 式排版，不适合 C/C++，映射 Attach（或建议切到默认 `defaults()`，取 Attach 保留最小结构变动） |

其余会被直接忽略/安全转换的旧开关：`addBraces`、`addOneLineBraces`、`removeBraces`、`closeTemplates`、`removeCommentPrefix`、`breakOneLineHeaders`（属于拆行行为，内置 FSM 按语句结构自然处理）、`minConditionalIndent`、`maxContinuationIndent`（续行由对齐列或阶梯 `continuationIndent` 统一负责）、`fillEmptyLines`、`deleteEmptyLines`、`squeezeLines`/`squeezeWhitespace`（由 `maxConsecutiveBlankLines` 单值取代）、`breakReturnType*`/`attachReturnType*`（首版不搬动函数返回类型位置）。保留映射的：`indentLabels`（标签列偏移，可并入 `labelIndent` 小字段或忽略用类/块标准）、`convertTabs`（行首空白字符转换，由 `indentFromEditor`/`useTabs` 自然覆盖）。

### 9.2 设置页与预览

- `CodeFormatterSettings` 增加对 `FormatOptions` 各字段的读写持久化（新增 `format_*` 系列键存 `FormatOptions` 各字段；旧 `brace_style` 等键在首次加载新格式版本键不存在时按第 9.1 迁移表换算成 `FormatOptions` 后保存，完成一次性迁移）。`Editor`/`EditorManager` 在应用设置（如 `applySettings` / 设置对话框保存后同步）时把 `FormatOptions` 通过 `formatter()->setFormatOptions(opt)` 推入每个编辑器的 `mFormatter`，并把 `indentFromEditor=true` 所需的当前编辑器/文档缩进类型与宽度同步进 `opt`（编辑器改变 Tab/Spaces 或缩进宽度时同样更新 `mOptions`），保证 `calcIndentSpaces` 与 `formatText` 看到同一配置。
- `FormatterGeneralWidget` 重写为简洁设置页：预设下拉（第 9.1 节 10 个预设 + `Custom`）+ 括号换行与“保持花括号位置”开关 + 缩进（默认“与编辑器缩进一致”勾选）+ 指针/引用对齐（显示 `"int* p"` 等具体例子）+ 常用空格开关 + 列宽/续行/连续空行上限 + 是否使用 parser 标识符语义辅助；去掉 1081 行 `.ui` 中的 astyle 专有组合，控件切换预设时 `QSignalBlocker` 批量回填，手动改字段把 `presetName` 置为 `"Custom"`。
- 预览框直接本地计算：准备一段覆盖函数、lambda、初始化列表、switch、模板的固定演示文本，用其对应的 token 列表（预览内用局部 `CppSyntaxer` 对这段演示文本扫一次 token 列表即可，不依赖文档缓存）调用 `CppFormatter::formatText` 拼出新文本展示——**无任何外部进程依赖，没装 astyle 也秒出预览**。
- 预览刷新用单个 `QTimer::setSingleShot(true)` 200–300 ms 去抖，槽以 `this` 为 context（遵守 AGENTS 槽寿命规则）；预览文本仅几百行，`formatText` 同步耗时极短，直接在 GUI 线程执行即可，不需要后台任务队列。

## 10. 实施顺序与验收标准（每一步都落最终形态，无过渡替代实现）

不设“先临时修补 astyle 旧路径”、“先用简单映射占位下阶段再换”或“内置与外部双后端并行过渡”的中间阶段。全部工作在一个独立特性分支上按依赖顺序推进（大计划改动遵守 AGENTS 分支规则，不直接在 `master` 上做），每步写的接口与逻辑即最终形态；阶段内按自然边界分 3 次左右提交即可：

### 第一步：共享类型、`Formatter` 统一接口与 QSynEdit 快照/回写底座（最终接口）

- 新建 `linetoken.h`（迁入 `LineToken`/`lineTokenEnd`）与 `formatter/formattypes.h`；`Formatter` 基类加 `mOptions`/`formatOptions`/`setFormatOptions` 与非纯虚 `formatText` 默认实现；`CppFormatter` 声明 `formatText` 并在空壳 `cppbatchformatter.cpp` 中暂以“默认配置直接返回空 edits”注册进构建——注意这只是编译骨架的最小初始实现，当次工作即在该分支内紧接着由第二步补全，不作为独立过渡版本合入 `master`。
- 实现 Document/QSynEdit 输入快照获取（行 `lineText` + 常驻 `mTokens` COW + `tokensComplete` 标志 + `contentVersion`，`Valid` 行直接用常驻 `mTokens`，`Uncacheable` 行标 `tokensComplete=false` 不改原文）与 `QSynEdit::applyTextReplacements` **最终完整实现**（`CharPos` 区间批量替换、一次 undo 块、`contentVersion` 校验、光标/选区/选择模式精确映射恢复、`oldLineToNewLine` 行映射返回）。
- 本步即对 `applyTextReplacements` 写足 `test-qsynedit` 正式断言（跨行空白替换、undo/redo 单次完整回退与重做、光标/选区落在未动 token 上精确保留、版本不符拒绝应用、列/Normal 模式保持）。

### 第二步：`cppbatchformatter.cpp` FSM 排版内核与内核测试保护

- 完整实现 token 流收集预处理（Space 区间识别、跨行禁删换行保护）、`LineSegmenter`、`BlockStack`/`LayoutFSM`、空格防拼接保护、缩进器、超宽贪心折行、`WhitespaceEmitter` 与全部 10 个 `FormatOptions` 预设工厂。
- 完成第 8.2 节全部 golden fixtures 与 4 条机器不变量测试（token 序列完全一致、幂等、禁改区与选区外零变化、区间不重叠不碰非空白 token），覆盖 `Preserve` 与各括号预设；用 `Formatter` 子类静态断言/测试锁定接口非纯虚兼容。
- 按 8.3 节直接运行 Release 测试二进制记录全文排版耗时基线（不用 gdb 计时）。

### 第三步：`Editor::reformat` 直切内部引擎、清理旧 astyle 旁路与设置页一次到位

- `Editor::reformat` 按第 8.1 节改为直接提供行内容与 token 列表、调 `formatter()->formatText` 并经 `applyTextReplacements` 回写；菜单补“格式化选区”（有选区格式化选区行，无选区格式化全文，菜单文案随选区状态启用/提示）；保存时自动格式化走同一内部入口，失败仅日志不阻断保存不弹窗；语言守卫一次加上。
- 断点/书签按 `oldLineToNewLine` 差集更新一次到位（绝不用 `toggle`）；同时一次性删除 `src/reformatter/` 4 个旧文件、`mGetReformatterFunc`/`createReformatterForEditor`、`FormatterPathWidget` 与已无引用消费方的 `AStylePath` 设置代码，并同步清理 `RedPandaIDE/CMakeLists.txt`（6 处）与 `RedPandaIDE/xmake.lua` 中的登记。
- 将 `test_editor_display.cpp`、`test_editor_manager_reparse.cpp` 中 `setGetReformatterFunc` 注入用例按 8.2 迁移到 `editor.setFormatter(...)` 注入假 `Formatter` 子类，**原重解析次数、保存触发、光标/视口位置等全部场景断言保留并通过**；`test-editor` 补光标/undo/断点/书签/列模式/选区格式化端到端测试。
- 重写 `FormatterGeneralWidget` 为 `FormatOptions` 设置页与本地去抖预览；`CodeFormatterSettings` 完成旧 `FormatOptions` 迁移与向各编辑器 `mFormatter` 同步 `setFormatOptions`。

### 第四步：可选 parser 语义快照接入（独立小步，接口已就位）

- 若需要开启 6.2 节 `IdentifierSemanticSnapshot`：在 IDE 侧 `Editor`/`EditorManager` 处用 `CppParser::findStatementOf` 预取 `TypeName`/`ValueName` 填表传进 `FormatRequest.semantics`，默认先关闭，实测误标率后决定默认值；开启与关闭两种模式都跑幂等与 token 不变式测试。

### 收尾门禁与文档/NEWS/打包清理边界

- 完整回归严格先 Release 后 Debug，分别执行 `all-test-targets` 与 `ctest --output-on-failure`，两者全绿才算完成；临时构建目录放 `R:`。
- 用户可见变化更新 `NEWS.md` 当前版本节；把已落地现状并入对应模块现状文档（核对 `qsynedit-design.md` auto-indent/`Formatter` 描述与 `editor/` 新现状文档），本方案文档加完成日期移入 `docs/design/editor/history/` 并更新 `docs/design/architecture.md` 索引。
- 打包与 Linux 发行版依赖中的 astyle 移除（包依赖声明、`prepare-astyle.sh` 调用与二进制打包拷贝）作为独立后续打包提交单独处理并核对 CI，不塞进本功能代码提交。

## 11. 关键风险与对策汇总

| 风险 | 对策 |
|---|---|
| 删空格导致相邻 token 拼成新 token/注释（`a- -b`→`a--b`、`/`+`*`→`/*`） | 5.5 节字符拼接白名单保护 + 测试“token 序列完全一致”机器不变量 |
| 跨行注释/字符串/宏续行被错误合并行 | 3 节第 3 条禁删换行超集规则 + 原子 gap 检查 + 不变量断言 |
| `{` 代码块 vs 初始化列表误判导致初始化列表被拆乱 | 5.4 保守角色规则 + 拿不准保持原空白/括号表达式规则；专门收集 `vector`/`pair`/`std::array`/聚合初始化 fixtures |
| parser 异步进度影响格式化幂等 | 6.2 快照预取一次填表，FSM 只读快照；查询失败回退词法启发；用例测开启/关闭幂等 |
| 选区格式化把选区外或行首上下文算错 | 全文扫描上下文 + 只发射完全落在目标行范围内的 gap edits；选区外字节比对断言 |
| 列模式/undo/断点同步再次踩历史坑 | 7.1–7.2 区间替换与直接集合差集更新（不用 `toggle`、不用全文 `replaceContent`），`test-editor` 专项断言 |

## 12. 参考源码版本与文件定位（不含本机路径）

以下上游源码已在开发环境准备用于离线查阅；本文设计引用处均可按“tag + 仓库相对路径 + 函数名”复核（仓库文档不写本机绝对路径）：

1. **LLVM clang-format**：tag `llvmorg-19.1.7`，commit `cd708029e0b2869e80abe31ddb175f7c35361f90`（稀疏导出三个目录：`clang/lib/Format/`、`clang/include/clang/Format/`、`clang/tools/clang-format/`）。
   - `clang/include/clang/Format/Format.h`：`FormatStyle` 全部字段与预设说明（`BraceBreakingStyle` 在约 1732–2157 行，`BraceWrapping` 各子项含义与示例图都在注释里，`SpaceBeforeParensStyle`、`ShortFunctionStyle` 等枚举值定义齐全）。
   - `clang/lib/Format/Format.cpp`：`getLLVMStyle`（约 1412 行起）、`getGoogleStyle`（约 1632 行起）、`getMozillaStyle`（1834）、`getWebKitStyle`（1860）、`getGNUStyle`（1884）、`getMicrosoftStyle`（1899）——预设工厂如何基于基线样式改少数字段的标准模板。
   - 分层参考：`UnwrappedLineParser.cpp`（逻辑行边界划分）、`TokenAnnotator.cpp`（`annotate()` 主流程与角色启发）、`ContinuationIndenter.cpp`（续行缩进列计算）、`WhitespaceManager.cpp`（把空白决策变成最小 `Replacement` 列表、注释与换行保护方式）、`AffectedRangeManager.cpp`（`--lines` 选区范围如何挑选受影响逻辑行）、`FormatTokenLexer.cpp`（token 二次切分/合并处理——本设计不拆合非空白 token，仅借鉴其 token 角色后处理思路）。
2. **AStyle**：tag `3.6.13`，commit `1d12ef81c2a6de4787dd3fe129cd909e4a7f0549`（`packages/_common/prepare-astyle.sh` 固定版本，导出 `src/`、`doc/`、`man/`；`src` 下为 `ASFormatter.cpp`、`ASBeautifier.cpp`、`ASEnhancer.cpp`、`astyle_main.cpp`、`astyle.h` 等）。
   - 参数定义与解析：`src/astyle_main.cpp` `ASOptions::parseOption`（约 2802 行起，`--style=*` 分支在 2804–2867 行；`--options=none`、`-I`/`--ascii` 在约 2119–2128 行）。
   - 预设与括号规则：`src/ASFormatter.cpp` `fixOptionVariableConflicts()`（368–465 行，16 个 `STYLE_*` 到 `BraceMode` 与修饰开关的映射）、`shouldBreakBrace` 主体（约 6080–6191 行，各 `BraceMode` 与 `STYLE_*` 对 namespace/class/struct/函数断行的判断）、`fixOptionVariableConflicts` 与 `isBraceType` 的 `BraceMode`/`BraceType` 定义在 `src/astyle.h`（65–90 行）。
   - 官方参数说明：`doc/astyle.html` 与 `man/astyle.1`（比设置页现有中文翻译/注释更全的参数含义与组合冲突说明，可用于核对迁移提示文案）。
