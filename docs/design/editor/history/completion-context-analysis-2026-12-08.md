# Editor 补全语境分析与统一分派方案

> 完成日期：2026-12-08。已按该方案实现共享词法/语境分析和统一分派；当前实现边界见 `docs/design/editor/editor-completion-design.md`。

## 1. 背景

当前自动补全的语境判断分散在：

- `Editor::keyPressEvent()` 的标识符输入分支；
- `Editor::inputMethodEvent()` 的 IME 提交分支；
- `Editor::handleCodeCompletion()` 的 `.`, `->`, `::` 等触发分支；
- `getPreviousWordAtPositionForSuggestion()`；
- `getPreviousWordAtPositionForCompleteFunctionDefinition()`；
- `isUsingNamespaceDirectiveAtCaret()`；
- `showCompletion()` 和 `showHeaderCompletion()` 的二次词法检查。

这些入口有重叠，但并不都需要同一种“光标前缀”。当前根本问题是：标识符输入通过上一个 token 猜测类型，猜测失败后无条件进入 Normal 补全。因此普通别名、`std::string`、`std::list<std::string>` 以及语义上不完整的 `std::list value` 都会在变量名位置弹出全量补全。

本方案不预设所有语境共用一套 token 分析。先区分各项所需工作，再共享真正相同的部分。

## 2. 现有语境及需求分解

| 语境 | 判断所需信息 | 候选来源/后续工作 | 可共享范围 |
| --- | --- | --- | --- |
| `#include <...>` / `"..."` | 是否 include 行、引号或尖括号、路径分隔符、本地/系统搜索方式 | 文件系统与 include paths，HeaderCompletionPopup | 只共享入口分派；路径分析独立 |
| 预处理指令，如行首 `#inc` | 预处理词法状态、当前 `#` 前缀 | CppDirectives | 与宏名共享预处理行识别，不共享候选语义 |
| `#ifdef/#ifndef/#undef` 后宏名 | 前一有效预处理关键字 | Parser 宏 Statement | 局部 token lookbehind |
| 文档注释 `@param` 等 | 注释词法状态、当前 `@` 前缀 | javadocTags | 注释检测可共享，标签语义独立 |
| 字符串、字符字面量或普通注释内部 | 光标是否位于 token 内部、注释是否支持文档标签 | 不弹补全；文档标签除外 | 与字面量后缀共用 token 边界分析，结果语境不同 |
| `typedef`、`const` 等后的类型名 | 前一有效关键字及当前声明位置 | Types | 与关键字续写共享局部 lookbehind |
| `using`、`long` 等关键字续写 | 前一有效关键字原文 | ComplexKeyword，依赖 preWord | 局部 lookbehind，必须保留 prefix |
| `using namespace` / `namespace` 后 | 当前语句关键字结构；`::` 后还需限定名 | Namespaces | 可共享语句 token 前缀，不用声明 Statement 类型猜测 |
| `goto` 后标签 | 前一有效关键字和当前函数作用域 | Labels | 局部 lookbehind，候选生成保持独立 |
| 已闭合字符串/字符/数字后的字面量运算符后缀 | 前一 token 类别、token 已闭合、后缀与字面量之间无空白 | LiteralOperators | 与字面量内部判断共用边界信息，不做声明或表达式解析 |
| 变量、参数、for 声明等 declarator 名称 | 当前语句的 decl-specifier-seq、declarator 位置、当前标识符位置 | 不自动弹补全 | 使用声明语法分析，不要求类型 Statement 存在 |
| 全局/类作用域可能的函数定义名 | 声明语法、当前 Parser 作用域 | FunctionWithoutDefinition | 与 declarator 共用声明前缀，按作用域分派 |
| 普通表达式 | 排除上述专用语境 | Normal，随后提取 owner/member expression | 作为受控 fallback，不再是类型识别失败的兜底 |
| `.`, `->`, `::` 后成员名 | 成员运算符；`::` 还需排除 using-namespace 语境 | Normal 或 Namespaces | 可共享运算符及语句关键字判断；表达式求值仍在候选阶段 |
| Lua、汇编等语言 | 各语言自己的关键字和前缀规则 | KeywordsOnly 等 | 不进入 C++ 声明分析器 |
| 已显示弹窗后的继续输入 | 已确定的候选类型和过滤短语 | 仅过滤现有候选 | 不重新分类语境 |

## 3. 设计边界

### 3.1 输入语境与候选类型分离

新增输入语境 enum，不直接复用 `CodeCompletionType`：

```cpp
enum class CompletionContextKind {
    None,
    HeaderName,
    PreprocessorDirective,
    InStringLiteral,
    InCharacterLiteral,
    InComment,
    DocumentationTag,
    TypeName,
    KeywordContinuation,
    NamespaceName,
    LabelName,
    MacroName,
    LiteralOperatorName,
    DeclaratorName,
    FunctionDefinitionName,
    Expression,
    MemberName
};

struct CompletionContext {
    CompletionContextKind kind;
    QString prefix;
};
```

`CompletionContextKind` 描述用户正在写什么；`CodeCompletionType` 继续描述弹窗准备什么候选。`prefix` 用于 ComplexKeyword、Types 等依赖关键字的现有候选生成。

### 3.2 纯分析与副作用分离

纯分析入口：

```cpp
CompletionContext Editor::completionContextAt(
        const QSynedit::CharPos &pos) const;
```

它不修改文档、不移动光标、不隐藏或显示弹窗、不访问文件系统，也不创建 Statement。

统一分派入口：

```cpp
void Editor::updateCompletionAt(
        const QSynedit::CharPos &pos, bool explicitRequest);
```

分派器负责调用现有 showCompletion/showHeaderCompletion。`DeclaratorName`、`None`、`InStringLiteral`、`InCharacterLiteral` 和普通 `InComment` 在自动输入时不弹普通补全；文档注释中的 `DocumentationTag` 是明确例外。手动代码补全（actionCode_Completion） 仍不被自动声明名抑制规则改变，但字符串/注释内部继续保持现有禁止补全行为。

### 3.3 共享词法区域与局部分析

先提供无候选语义的廉价词法查询：

```cpp
enum class LexicalRegion {
    Code,
    StringLiteral,
    CharacterLiteral,
    Comment,
    Preprocessor
};

struct LexicalPosition {
    LexicalRegion region;
    int tokenStart;
    int tokenEnd;
    bool tokenClosed;
};

LexicalPosition Editor::lexicalPositionAt(
        const QSynedit::CharPos &pos) const;
```

它统一封装当前 Syntaxer 状态、token 类型、token 起止位置和光标相对边界，供以下调用方复用：

- 高级 `completionContextAt()`；
- `showCompletion()` 的显示安全检查；
- `showHeaderCompletion()` 的注释排除。

`showCompletion()` 不调用完整 `completionContextAt()`，避免为一次显示安全检查执行声明分析。include 中的引号路径优先返回 `HeaderName`，不能被普通 `InStringLiteral` 规则拦截；`showHeaderCompletion()` 因而只复用词法 Comment 结论，保留自己的路径判断。

高级分析器再按需要构造两类数据：

1. **局部词法 lookbehind**：基于同一 LexicalPosition 读取前一有效 token、当前 token 和位置。用于关键字、宏、标签、字面量、成员运算符及注释/字符串状态。
2. **逻辑语句前缀**：仅在判断 declarator、函数定义名或 using-namespace 时，从当前语句起点收集到光标位置。用于声明语法和语句关键字结构，不做全文件重解析。

字面量内部与后缀必须分开：光标位于未闭合 token 内部时返回 `InStringLiteral` 或 `InCharacterLiteral`；只有前一字符串/字符/数字 token 已闭合，且当前标识符与字面量紧邻、中间没有空白时，才返回 `LiteralOperatorName`。普通注释返回 `InComment`，只有文档注释中合法的 `@` 标签返回 `DocumentationTag`。

include 路径继续使用 `isIncludeLine()`、`WordPurpose::wpHeaderCompletionStart` 和 HeaderCompletionPopup 的路径规则，不转换为 C++ 表达式 token。`CppExpressionExtractor` 是语义高亮和求值共用的独立工具，其内部字符串/注释拒绝不在本轮迁移范围。

## 4. Declarator 与函数定义名判断

这是本次 bug 的核心，不再通过 `findStatementOf(previousWord)` 判断。

### 4.1 语法判断

- 从逻辑语句候选起点到当前标识符构造有位置信息的 CppTokenizer 输入。
- 复用 `CppDeclarationParser::parseDeclSpecifierSeq()` 和 `parseDeclarator()`。
- 当前标识符必须与某个 declarator 的 namePosition 对应，不能仅因为一行中存在声明就抑制补全。
- 语句起点考虑 `{`, `}`, `;`、函数/控制语句参数边界和顶层逗号；模板区域中的逗号不能误作声明起点。
- 多 declarator 声明应检查全部 declarator，而不是只检查第一个。
- 需要时给未完成前缀补虚拟终止符，终止符只存在于临时 token 输入，不写入文档。

该判断是语法级的：未知类型名和缺少模板实参的 `std::list value` 仍可被识别为声明名语境。它不要求代码已经通过编译，也不把未知名字随便登记为类型。

### 4.2 作用域分派

- 函数体、Block、参数及 for 初始化等声明名位置：`DeclaratorName`。
- 全局、Namespace 或 Class 中可能是函数定义名的位置：保留现有 `FunctionWithoutDefinition` 行为。
- 不能确认声明结构时进入 `Expression`，保持普通表达式补全能力；但已知声明语法不再因 Statement 查找失败而误入 Expression。

### 4.3 反向场景

以下不得被声明名规则误伤：

- `return value`；
- `foo(value)` 的调用实参；
- `object.member`、`pointer->member`、`Type::member`；
- 赋值、初始化和表达式中的标识符；
- 字符串、普通注释内部的输入。

## 5. 各入口迁移方式

### 键盘标识符输入

保留现有字符插入行为。自动补全时调用共享分析与分派，不再自行通过 lastWord 猜测类型后落入 Normal。

### IME 提交

文本提交后调用同一分析与分派。删除 IME 中复制的一套 Class/Enum/Typedef 判断，保证与键盘一致。

### 成员运算符

`.`, `->`, `::` 的字符插入和符号处理保持原样；补全决定交给共享分派。普通成员为 `MemberName`，using-namespace 的限定名为 `NamespaceName`。现有 `isUsingNamespaceDirectiveAtCaret()` 不再作为另一套独立语境判断存在。

### include 与路径分隔符

入口可调用共享分派，但 `HeaderName` 内部继续使用现有路径和文件系统实现。`/`, `\\` 的目录续写不经过声明分析。

### 弹窗已打开

`onCompletionKeyPressed()` 和 `onHeaderCompletionKeyPressed()` 继续只更新过滤短语，不重新分类，避免输入过程中语境跳动。

## 6. 旧函数处理

- `getPreviousWordAtPositionForSuggestion()` 仍被函数参数提示等非补全路径使用，不做全局删除；补全路径不再依赖它。
- `getPreviousWordAtPositionForCompleteFunctionDefinition()` 若迁移后无调用，可删除。
- `isUsingNamespaceDirectiveAtCaret()` 若迁移后无调用，可删除。
- `showCompletion()` 中候选前的词法安全检查暂时保留，职责是防御性显示门槛，不承担声明语境判断。
- HeaderCompletionPopup、CodeCompletionPopup、候选排序和快捷键注册不在本轮修改范围内。

## 7. 测试设计

### 7.1 直接语境矩阵

对 `completionContextAt()` 逐项断言 kind 和必要 prefix：

- include、预处理指令、宏名、文档标签；
- 字符串/字符字面量内部、普通注释内部均无补全；
- 已闭合字符串/字符/数字的紧邻后缀为 LiteralOperatorName，含空白间隔时不误判；
- include 引号内仍为 HeaderName，不被普通字符串内部规则覆盖；
- typedef/const 类型名、using/long 关键字续写；
- goto 标签；
- using namespace 初始输入及 `std::` 后继续输入；
- 普通成员 `.`, `->`, `::`；
- 普通表达式、return、调用实参、初始化表达式；
- 全局/类作用域函数定义名。

### 7.2 Declarator 矩阵

- 内置类型、普通 class、typedef、using Alias；
- `std::string`；
- `std::list<int>`、`std::list<std::string>`；
- 未完成语法的 `std::list value`；
- const/pointer/reference declarator；
- 函数参数、for 初始化、多个 declarator；
- 未知类型名的声明语法。

### 7.3 入口集成

- 键盘输入变量名首字母不弹普通补全；
- IME 提交变量名不弹普通补全；
- 普通表达式和成员访问仍弹正确候选；
- include 仍显示头文件候选；
- `using namespace std::` 仍只显示子命名空间；
- 全局函数定义候选保持原行为；
- 手动代码补全（actionCode_Completion） 行为不变。

## 8. 实施步骤与验收

1. 先完成上述直接语境测试和现有弹窗行为保护。
2. 实现纯分析器及共享分派，迁移键盘和 IME，修复声明名误弹。
3. 迁移成员运算符和 include 入口，仅做适配，不改候选实现。
4. 删除已完全无调用的旧补全辅助函数，保留其它功能仍在使用的公共 helper。
5. 执行 Editor 专项、Release/Debug 全量回归和实际标准库场景。
6. 本项只改变补全触发，不改 Parser Statement 或表达式求值；单独报告标准库 Parse profile，避免把触发重构与 Parser 性能变化混淆。

## 9. 非目标

- 不重写 CodeCompletionPopup 或 HeaderCompletionPopup。
- 不实现完整 C++ 语义分析，也不为补全重新解析整个文件。
- 不改变函数提示、Parser Hint、Class Browser 或快捷键管理。
- 不在同一提交实现“Parser Hint 显示最终绑定签名”；该改进在补全 bug 修复提交后单独实施。
