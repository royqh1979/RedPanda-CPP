# QSynEdit Token 缓存设计执行方案（第一阶段：缓存与消费切换）

> 完成时间：2026-12-31（已实施归档；当前实现现状以 `../qsynedit-design.md` 4.5 节为准）。
> 实施后的两点收敛（相对下文原草案）：
> 1. **preparer 路径不逐段切片回调**：既有测试 `test_batched_highlight_preparation` 固定“设了 preparer 时每行每帧只调用一次 preparer”的契约，且真实语义高亮 preparer 依赖完整 token 列表做表达式抽取。因此 `usePrepared` 时从缓存 token 构建整行 `scanHighlights`（省去 syntaxer 扫描与彩虹 `getState()` 分配），每行调 preparer 一次并跨段携带 `scanAccu`/`scanTokenLeft`/`scanHighlightIndex`；只有未设 preparer 的普通绘制走每段窗口切片（且无需 128 个上下文 token 余量，只保留跨左裁剪界的单个 token）。
> 2. **缓存校验与失效补强**：发布前二次核对 `prevState`（`doGetSyntaxState(line-1)`）相等；`Uncacheable` 标记只在非 `inUpdate()` 时写入；`doSetSyntaxState` 在行结束状态变化时清 `line+1` 缓存以覆盖 `parseToEnd=false` 部分重解析；彩虹 `sum<0` 保持 `0xFF`。
>
> 状态：已完成实施。
> 实施分支：`qsynedit-token-cache`（从 `master` 的 `623b60f6` 切出）。
> 前置决策（已与用户确认）：
> - 不为本需求把底层文本模型换成 Piece Tree / Rope（存储模型调研见 [qsynedit-text-storage-model-research.md](../qsynedit-text-storage-model-research.md)）；
> - 当前行内统一使用连续 `QString`，不做行内 gap；**“行字符数超阈值才引入行内 gap”推迟到后续独立阶段**，本方案不实施（解耦方式见 1.3）；
> - token 文本消费先用现有 `QString` 接口（按需 `mid`）；**消费端 `QStringView` 化留到第二阶段**另行设计评审，不在本阶段混入。

## 1. 目标、范围与解耦边界

### 1.1 目标场景

1. **核心场景：常规代码文件的编辑器绘制与点查询**（普通长度行，特别是 IDE `Editor` 使用 `mPaintHighlightTokensPreparer` 的路径）：
   - painter 不再每帧从行首跑 syntaxer 取 token，改为消费 Document 中已缓存的 token 切分与属性槽位（视图仍映射自己的颜色/字体样式）；
   - `getTokenAttr`（补全、悬停、括号高亮、`tokenAt`/词边界、编译线程 `WORDXY`）免去每次 `createInstance()` 克隆语法器加逐 token 扫描，命中缓存后降为行内二分定位；
   - 多视图共享同一 Document 时共享同一份词法切分结果。
   - 预期量级须诚实对待：普通短行的 painter 纯 token 扫描只占绘制帧耗时的小头（此前微基准一屏约省 0.2–0.3 ms），核心场景最显著的收益在点查询免克隆和重复查询，以及消除重复词法扫描与括号 `getState()` 分配。验收必须优先报告普通代码场景结果，不以极端长行倍数替代。
2. **附加收益：读多写少的超长单行 log / 数据文件**（单行数百 KB 至数百万码元）：顺带消除从行首重扫整行或扫到可视右缘的词法扫描以及行尾 `getTokenAttr` 的从头扫描。超长行只是顺带覆盖的场景，不是本阶段核心目标。

### 1.2 本阶段包含

- Document 侧行级 token 缓存（只存偏移与词法元数据，不存 `QString`、不存 `QStringView`、不存颜色或 `PTokenAttribute`）；
- 缓存失效、线程安全快照读取、惰性构建双检发布、不可缓存行回退与总量软上限；
- 消费端切缓存（文本仍 `QString`）：
  - `getTokenAttr`（全部 5 个重载签名不变）；
  - painter 二分定位可视窗口并直接由 `glyphStartXList` 取起始像素位置，preparer 输入收窄为可视窗口加少量上下文；
  - Step 5 为条件可选项（`getMatchingBracket` / `computeWrapLayoutForLine`），仅在前四步 profile 达标且各自有独立收益证据时单独评审接入。

### 1.3 明确不做与解耦保证

- 不在缓存或 token 向量里存 `QString` / `QStringView`；
- 不改 `PaintHighlightTokensPreparer` 签名（仍是 `void(int, PaintHighlightTokenList&)`），不改 `PaintHighlightToken` 结构，因此**不改 `RedPandaIDE/src` 任何源码**；
- 不在加载、`reparseAll` 或 `reparseLines` 中预建/物化 token 列表（重解析路径只做缓存指针清理）；
- 不改 `SyntaxState` 计算、收敛算法、fold 冻结线、折叠维护和编辑期 `SetLine` 布局策略；
- 不对 IME preedit 临时文本使用缓存；
- **不做行内阈值 gap**：token 缓存通过 Document 行文本快照（`QString`）接口读文本，将来若独立实施行内 gap 并以按需物化的 `QString` 快照保持 `getLine`/`doGetLine` 语义，token 缓存代码无需改动（分析见 `qsynedit-text-storage-model-research.md` 第 4 节）。

### 1.4 不新增编译源文件约束

- 生产改动只落在现有文件：`syntaxer.h/.cpp`、各 syntaxer 现有 `.h/.cpp`、`document.h/.cpp`、`qsynedit.cpp`、`painter.h/.cpp`。
- 测试只加到现有测试类文件：`test_document.h/.cpp`、`test_qsynedit_display.h/.cpp`（profile 测试加在 `test_document_profile.h/.cpp`）。
- 仅新增 Python 汇总脚本到 `libs/qsynedit/test/resources/`（非编译源文件；CMake 的 `copy_test_qsynedit_resources` 用 `cmake -E copy_directory` 整目录复制，已核实 `libs/qsynedit/CMakeLists.txt:151–162` 自动带入测试运行目录）。
- 因此 **CMake 与 xmake 的源文件列表均零改动**（`QSYNEDIT_MOC_CLASSES` 等也不用动）。

## 2. 已核实的代码事实与接口约束（实现前必读）

以下均已对照当前分支源码核实，方案中的接口设计直接由这些约束推出：

1. **每帧重复扫描现状**：
   - `Editor` 默认注册 preparer（`RedPandaIDE/src/editor/editor.cpp:223–226`）→ 走 `usePrepared` 分支；`prepareHighlightTokens`（`painter.cpp:890–926`）`while (!eol())` 扫整行无裁剪，逐 token `getToken()` 新建 `QString`、括号调 `getState()`（`CppSyntaxer::getState` 每次 `make_shared<CppSyntaxState>` 并拷贝 `mRange`，`cpp.cpp:2059–2065`），再把整行列表交给 `Editor::preparePaintHighlightTokens`（`editor.cpp:1145–1234`）。
   - `QSynEditPainter` 每帧栈上临时构造（`qsynedit.cpp:7816`），成员 `mTokenScanSyntaxer` 每帧重建一次 `createInstance()`（`painter.cpp:895–896`）。
   - 非 prepared 路径 `tokenLeft` 从行首累加（`painter.cpp:1458`），只在 `tokenLeft >= ctx.tokenClipRight` break（`painter.cpp:1402`）；行尾可见或横向滚得越深时扫描量越接近整行。
2. **`getTokenAttr` 的真实语义约束**：
   - 核心实现在 `qsynedit.cpp:786–818`，每次 `mDocument->createSyntaxerInstance()`（克隆 Document 裸 syntaxer）后从头扫到 `pos.ch`。注释明确**编译线程 `WORDXY` 会调它，不能触碰视图 `mSyntaxer`**（`setSyntaxer` 在 GUI 线程写）。
   - 带 `PSyntaxState&` 的 `getTokenAttr` 在 `Editor` 内 4 处传 state 调用，其中读取 state 的只有 3 处：
     - `editor.cpp:637, 2344`：`isCommentNotFinished(syntaxState)`（各 syntaxer 实现只读 `state->state`，ASM/Text/Makefile 恒 false）；
     - `editor.cpp:3042`：`isRawStringEnd(state)`（Cpp 读 `dynamic_pointer_cast<CppSyntaxState>(state)->tokenId == TokenId::RawStringEnd`，`cpp.h:133`；调用点已限定 C++ `cppSyntaxer`）。所以给 Cpp 重建 state **必须构造 `CppSyntaxState` 实例**，否则 `dynamic_pointer_cast` 为空会崩；其它 syntaxer 构造基类 `SyntaxState` 填 `state` 即可（已核实 GLSL/Lua 的谓词也只读 `state->state`，`glsl.cpp:1225–1235`、`lua.cpp:1031–1040`）。
   - `attr` 原实现来自 Document 裸 syntaxer 的克隆属性（每次新建对象，调用方不可能依赖指针身份；调用点只判非空、`tokenType` 或颜色值）。
3. **`extractLine` 对窗口列表的行为**（`RedPandaIDE/src/editor/cppexpressionextractor.cpp:478–523` 已读源码确认）：
   - 先滤掉 `Comment`/`Space` 但保留 `input` 下标（`Token.inputIndex` 就是传入列表下标），随后 `std::reverse` **从后往前**处理；`line` 只用于边界校验和传给 `extractTokens(..., line - 1)` 读前一物理行。
   - 结论：只要传给 preparer 的列表内部顺序不变、`token.ch` 保持行内绝对字符索引，`unit.inputTokenIndexes` 和 `mIdCache` 回写就都自然正确，**`Editor` 和提取器源码零改动**。
   - 唯一边界风险：若窗口直接切在接收者链（如 `obj.method` 的 `obj` 恰在裁剪左界外）中间，提取器拿不到左邻 token。因此给 preparer 的列表**在可视 token 范围左右各多带 `kPaintContextTokens` 个上下文 token**（初版常量 `128`），绘制时按像素裁剪跳过它们即可。
4. **彩虹括号颜色只依赖层级和对 4 取模**：
   - painter 内全部 `getState()` 仅 4 处（`painter.cpp:909, 913, 1420, 1425`），均用于把 `bracketLevel + braceLevel + parenthesisLevel`（闭括号 `+1`）传给 `getBraceColorAttr`；`getRainbowColorAttr` 只查 `tokenType == Symbol`、`ShowRainbowColor` 和 `level % 4`（`painter.cpp:1159–1186`）。
   - 维护三个层级字段的 syntaxer 只有 **Cpp、GLSL、Lua**（已 grep 全部 `syntaxer/*.cpp` 确认）；Text/Makefile/ASM 的 `getState()` 不设置这三个字段，保持基类构造默认 0（`syntaxer.cpp:199–201`）。
   - `mRainbowAttr0..3` 是 `QSynEdit` 的 `PTokenAttribute` 成员（`qsynedit.h:1026–1029`），视图内可直接取。
5. **样式细粒度**：Cpp 中 `Float/Hex/Oct` 同属 `TokenType::Number` 但属性不同，`StringEscapeSeq` 与普通 `String` 同属 `TokenType::String` 但属性不同，因此缓存必须存 `attrSlot`（属性槽位号），不能只存 `TokenType`。
6. **测试宏与套件运行**：
   - `test-qsynedit` 支持 `--suite=TestDocument` 和 `--suite=TestQSyneditDisplay`（`libs/qsynedit/test/main.cpp` 显式解析 `--suite`/`--suite=`）。
   - `QSYNEDIT_TEST` 只定义在 `test-qsynedit` 目标上（`PRIVATE`，`CMakeLists.txt:164–168`），`qsynedit` 静态库本身不带该宏（`CMakeLists.txt:56–59`）——**禁止在 `qsynedit` 库代码里加依赖 `QSYNEDIT_TEST` 的计数钩子或测试方法**。测试统计扫描次数用测试内自定义 `Syntaxer` 子类计数完成（见 7.1）。
   - profile 测试编译开关为 `QSYNEDIT_BUILD_PROFILE_TESTS`（ON 时定义 `QSYNEDIT_PROFILE_TESTS` 并把 `test/test_document_profile` 加入 moc，`CMakeLists.txt:170–174`）。

## 3. 缓存数据结构与存储位置

### 3.1 数据结构（放在 `document.h`）

```cpp
// document.h（namespace QSynedit）
struct LineToken {
    int32_t pos;               // 相对行文本起点的 UTF-16 码元下标
    int32_t len;               // token 长度（UTF-16 码元），始终 > 0
    uint8_t attrSlot;          // Syntaxer 属性槽位号
    uint8_t tokenType;         // TokenType 底层值
    uint8_t rainbowAttrIndex;  // 0..3 彩虹色下标；0xFF 非彩虹括号
    uint8_t lexState;          // 词法 range state（用于重建 PSyntaxState.state）
    uint8_t tokenDetail;       // Cpp TokenId，其它语言 0
    uint8_t flags;             // 保留，构建时置 0
};
static_assert(sizeof(LineToken) == 16, "LineToken must be 16 bytes");

struct LineTokenList {
    QVector<LineToken> tokens; // 已跳过 len==0 token；pos 严格递增、区间互不重叠
};

// Document::getLineTokenSnapshot 返回值（按值返回轻量持有者）
struct LineTokenSnapshot {
    QString text;                                  // 行文本 COW 浅拷贝（锁定/缓存版本一致的文本）
    std::shared_ptr<const LineTokenList> tokens;   // 非空表示命中可用缓存
    size_t lineSeq = 0;
    bool cacheable = false;                        // false：该行标记不可缓存，消费端回退原扫描
};

// getTokenAttr 专用：一次锁内完成的查询结果（不暴露内部 token 指针）
struct DocumentTokenInfo {
    bool found = false;
    int start = 0;
    QString text;
    PTokenAttribute attr;
    TokenType tokenType = TokenType::Default;
    PSyntaxState syntaxState;                      // 仅调用方要求时非空
};
```

字段设计依据（已核实源码与配色配置）：

- **为什么存 `attrSlot` 而不是用 `tokenType` 映射 `attr`**：`getTokenType()` 与 `getTokenAttribute()` **不是一对一**。多个 `tokenType` 对应多个不同颜色/属性角色：
  - Cpp/GLSL/Lua 的 `Number` 对应 `Number/Float/Hex/(Oct)` 多个属性，配色中 Float/Hex/Octal 是独立颜色项（`cpp.cpp:1751–1759`、`colorscheme.cpp:456,468,488`）；
  - `String` 对应普通字符串、`StringEscapeSeq`（Cpp 还有 `StringFormatSpecifier`），转义和格式符有独立颜色项（`colorscheme.cpp:512–516`）；
  - ASM 的 `Keyword` 对应指令/伪指令/标签/寄存器 4 个属性（`asm.cpp:1625–1631, 1661–1665`）；Makefile 的 `Identifier` 对应 Target/Command/CommandParam/Variable/Expression 等 6 个属性（`makefile.cpp:446–463`）。
  而 `attrSlot` 代表细粒度属性角色，`attrSlot -> PTokenAttribute` 才是严格一对一的纯 `const` 数组查表。
- **为什么还要同时存 `tokenType`**：反方向 `attrSlot -> tokenType` 在 Cpp 的 `#define` 续行特例下也不唯一（同一 `mPreprocessorAttribute` 在 `rsDefineRemaining` 下 `getTokenType()` 返回 `Default`，否则返回 `Preprocessor`，`cpp.cpp:1788–1791` 对比 `1742–1743`）。`tokenType` 仅 1 字节，保留后保证 preparer/提取器/查询拿到的分类与现扫完全一致。
- **`lexState` 与 `tokenDetail`**：只供 `getTokenAttr` 对最终命中的单个 token 重建轻量 `PSyntaxState`（Cpp 必须重建 `CppSyntaxState` 以支持 `isRawStringEnd` 的 `dynamic_pointer_cast`），不在扫描时逐 token `getState()`。

### 3.2 `DocumentLine` 成员与不变式

在 `DocumentLine` private 区新增：

- `std::shared_ptr<const LineTokenList> mTokens;`（不可变，发布后不修改）；
- `enum class TokenCacheMark { Unknown, Uncacheable } mTokenCacheMark = TokenCacheMark::Unknown;`（`Unknown` 表示未建过缓存或已失效，可惰性尝试构建；`Uncacheable` 表示上次构建确认坐标映射不成立，命中回退直到下次失效重置为 `Unknown`）；
- `void resetTokenCache()`（清 `mTokens` 并把 mark 置回 `Unknown`；只由 `Document` 在持有 `mMutex` 时通过统一计数辅助函数调用，通过现有 `friend class Document` 访问）。

核心不变式：

1. `mTokens != nullptr` 时，其 token `(pos,len)`、分类与彩虹值对应**当前 `mLineText` 文本和当前已验证的行首词法上下文**；
2. 缓存列表内所有 `LineToken` 满足 `0 <= pos`、`len > 0`、`pos + len <= mLineText.length()`、相邻 token 不重叠（允许相邻/相接，包含空白 token）；
3. 所有写 `mLineText` 的 `Document` 路径统一经 `Document::doSetLineText(line, s)` 先调 `resetLineTokenCache(line)` 再写文本，且 `DocumentLine::setLineText` 首行带 `Q_ASSERT(!mTokens)` 防漏（见 5.4）；
4. `Document::inUpdate() > 0` 时不发布新的常驻 token 缓存（批次中间态不进入长期缓存）。

## 4. Syntaxer 层最小零分配扩展（`syntaxer.h/.cpp`）

### 4.1 接口（基类统一实现，避免子类手抄槽位映射导致漂移）

在 `syntaxer.h` 定义 `TokenScanMeta`（仅构建期栈上临时结构，**不存储**）：

```cpp
struct TokenScanMeta {
    int attrSlot = -1;
    TokenType tokenType = TokenType::Default;
    int lexState = 0;
    uint8_t tokenDetail = 0;
    int bracketNestingSum = 0;
};
```

`Syntaxer` 类新增：

```cpp
public:
    // 纯 const 属性表查询：O(1) 下标，零分配、不拷贝 shared_ptr（无引用计数原子操作），与 getTokenAttribute() 同样返回 const 引用
    const PTokenAttribute &attributeForSlot(int slot) const;
    bool hasAttributeSlot(int slot) const { return slot >= 0 && slot < mAttributeSlots.size(); }
    TokenScanMeta currentTokenScanMeta() const;               // 非虚、非分配；组合现有虚接口 + 下方小钩子
    virtual PSyntaxState makeStateFromTokenMeta(int lexState, uint8_t tokenDetail) const;

protected:
    // 现有 protected 方法扩展：
    // void addAttribute(PTokenAttribute attribute) 改为：若名字未在 mAttributes 中存在，追加到 mAttributeSlots，再写入 mAttributes
    // void clearAttributes() 同时清空 mAttributes 和 mAttributeSlots（当前全库无调用方，改后保持一致即可）
    int slotForAttribute(const PTokenAttribute &attr) const;  // 在 mAttributeSlots 上做指针地址线性查找，不哈希字符串

    // 轻量虚钩子，默认 0；全部 const、零分配、直接读成员字段，绝不调 getState()
    virtual int currentSyntaxStateValue() const { return 0; }
    virtual uint8_t currentTokenDetailByte() const { return 0; }
    virtual int currentBracketNestingSum() const { return 0; }

private:
    QVector<PTokenAttribute> mAttributeSlots;
    PTokenAttribute mNullAttribute; // 默认空 shared_ptr，供 attributeForSlot 越界时返回安全 const 引用（mAttributeSlots 成员本身也在实例上，生命周期随实例）
```

`attributeForSlot` 实现：`if (!hasAttributeSlot(slot)) { Q_ASSERT(false); return mNullAttribute; } return mAttributeSlots.at(slot);`（越界 Debug 立即暴露，Release 返回安全空引用；构建期已用 `hasAttributeSlot(meta.attrSlot)` 过滤，消费端有效 `attrSlot` 永不越界）。painter 热路径以 `const PTokenAttribute &attr = viewSyntaxer->attributeForSlot(t.attrSlot);` 读取，避免每次查询拷贝 `shared_ptr` 的原子引用计数开销；只在往结果结构存属性时按需拷贝。

`currentTokenScanMeta()` 基类实现逻辑：

```cpp
TokenScanMeta m;
m.attrSlot = slotForAttribute(getTokenAttribute());  // 虚拟 getTokenAttribute -> 指针对齐槽位
m.tokenType = getTokenType();                        // 虚拟 getTokenType -> 自动尊重 GAS 等覆写
m.lexState = currentSyntaxStateValue();
m.tokenDetail = currentTokenDetailByte();
m.bracketNestingSum = currentBracketNestingSum();
return m;
```

- `attributeForSlot` 与 `slotForAttribute` 都以同一份 `mAttributeSlots` 为准，因此 `attributeForSlot(meta.attrSlot)` 与 `getTokenAttribute()` 的 `PTokenAttribute` **指针天然相等**（Cpp 的 `BinInteger` 与 `OctInteger` 共用 `mOctAttribute`，指针相同则槽位相同，绘制颜色也完全相同，正确）。每个 `createInstance()` 新建实例执行同样构造 `addAttribute` 序列，`mAttributeSlots` 顺序在各实例间一致（用测试断言槽位数和每个槽位名字一致）。
- `makeStateFromTokenMeta`：
  - `Syntaxer` 基类：构造 `std::make_shared<SyntaxState>()`，`state = lexState` 返回；
  - `CppSyntaxer` override：构造 `std::make_shared<CppSyntaxer::CppSyntaxState>()`（或其别名 `CppSyntaxState`），设 `state = lexState`、`tokenId = static_cast<TokenId>(tokenDetail)` 返回。

### 4.2 各 syntaxer 具体钩子覆写清单（已核实字段名）

继承关系（已核实各 `.h`）：`GASSyntaxer : public ASMSyntaxer`、`NASMSyntaxer : public ASMSyntaxer`；其余 6 个基类直接继承 `Syntaxer`。只需改以下现有文件：

| 类（所在文件） | `currentSyntaxStateValue()` | `currentTokenDetailByte()` | `currentBracketNestingSum()` |
|---|---|---|---|
| `CppSyntaxer`（`cpp.h/.cpp`） | `return mRange.state;` | `static_cast<uint8_t>(mTokenId);` | `return mRange.bracketLevel + mRange.braceLevel + mRange.parenthesisLevel;` |
| `GLSLSyntaxer`（`glsl.h/.cpp`） | `return mRange.state;`（`mRange` 为 `SyntaxState`） | 默认 0 | `return mRange.bracketLevel + mRange.braceLevel + mRange.parenthesisLevel;` |
| `LuaSyntaxer`（`lua.h/.cpp`） | `return mRange.state;`（`mRange` 为 `SyntaxState`） | 默认 0 | `return mRange.bracketLevel + mRange.braceLevel + mRange.parenthesisLevel;` |
| `TextSyntaxer`（`textfile.h/.cpp`） | `return static_cast<int>(mState);` | 默认 0 | 默认 0（与 `getState` 默认字段一致） |
| `MakefileSyntaxer`（`makefile.h/.cpp`） | `return static_cast<int>(mState);` | 默认 0 | 默认 0 |
| `ASMSyntaxer`（`asm.h/.cpp`） | 默认 0（`getState` 不写 `state`，保持构造默认 0） | 默认 0 | 默认 0；GAS/NASM 直接继承，无需另写 |

防御规则：若某行构建时发现 `lexState < 0 || lexState > 255`（枚举意外超出 `uint8_t`），视同不可缓存行回退，不截断错值。

### 4.3 `Document` 内部对槽位属性的线程安全解析

- `getTokenAttr` 用 `Document::getTokenInfoAt`（在锁内调 `mSyntaxer->attributeForSlot(t.attrSlot)` 与 `mSyntaxer->makeStateFromTokenMeta(...)` 返回 `shared_ptr`），因此返回的 `attr` 颜色值与**原实现克隆 Document 裸 syntaxer 得到的属性值一致**，也绝不触碰视图 `mSyntaxer`，编译线程安全。
- painter 与布局属于 GUI/调用方上下文，用**视图自己的 `mSyntaxer->attributeForSlot(t.attrSlot)`** 拿带视图配色的属性对象（多视图配色各自正确）。

## 5. 缓存失效、惰性构建与锁协议

### 5.1 失效矩阵（只清指针，绝不在失效点切 token）

所有下述操作均在持有 `mMutex` 的现有路径内执行：

| 触发点（`document.cpp`） | 缓存处理 |
|---|---|
| `Document` 内 3 处 `setLineText` 调用（`insertItem`、`addItem`、`putLine`） | 统一改走 `Document::doSetLineText(line, s)`：先 `resetLineTokenCache(line)` 再 `setLineText`；`DocumentLine::setLineText` 首行加 `Q_ASSERT(!mTokens)` 防漏 |
| `reparseLines` 的 `do { ... } while` 循环体 | 对当前即将处理的 `line` 先调 `mLines[line]->resetTokenCache()` 再扫描/比较（覆盖 `parseToEnd=true` 传播经过的所有下游文本未改行；收敛提前 break 的行若尚未进循环体则保留，进入循环体即保守清除） |
| `deleteLine` / `deleteLines` / `moveLine` | 除了被删/被移行直接消失外，**从受影响起始行 `minFrom` 到当前行数末尾的全部剩余行**清 `resetTokenCache()`。理由：这些原语允许 `parseToEnd=false` 不跑 `reparseLines`，而行号平移后“前一行”可能改变；只读场景极少触发，指针置空成本低 |
| `insertLine` / `insertLines` / `insertItem` / `addLine` / `addLines` / `insertLinesDeferred` | 新插入行本身 `mTokens` 为空；此外从插入位置 `index` 起至末尾的既有行也调 `resetTokenCache()`（插入行使旧行号对应的行首词法来源改变；尾部 append 时循环区间为空，开销为 0） |
| `setSyntaxer` | 在赋值 `mSyntaxer` 后、`reparseAll()` 前（或直接在全量清空函数里）清空全部行 token 缓存并清零缓存 token 计数 |
| `reparseAll` | 循环内（或循环前统一遍历）重置所有行 token 缓存，避免把逐行状态重算与缓存清理分开遗忘 |
| `setText` / `setContents` / `replaceContent` / `loadFromFile` / `clear` | 新写入行天然空缓存；批量复用既有行处由 `setLineText`/`insertItem`/`addItem` 的 `resetTokenCache()` 覆盖 |
| 配色方案、`ShowRainbowColor`、字体/字号变化 | **不失效缓存**（缓存不含颜色、字体和样式指针） |

实现注意：清理整段行缓存写一个私有内联 `clearTokenCacheFrom(int startLine)`（循环 `for (int i = max(0,startLine); i < mLines.size(); ++i) mLines[i]->resetTokenCache();` 并同步扣减缓存 token 计数，见 5.4），避免散落循环逻辑不一致。

### 5.2 惰性构建与双检发布（`Document::getLineTokenSnapshot`）

`Document` 公共方法签名（线程安全，内部短暂持有 `mMutex`，绝不把 `mSyntaxer` 指针暴露出去）：

```cpp
LineTokenSnapshot Document::getLineTokenSnapshot(int line) const;
```

构建用的临时 syntaxer 一律由 `Document` 在首次锁内通过 `mSyntaxer->createInstance()` 克隆出一个**本次调用专用的局部实例**（`PSyntaxer scan`），随后释放 `mMutex`，在锁外扫描。克隆只发生在每行缓存未命中需要构建时（构建一次后常驻命中期间不再克隆）。扫描器内部 `setState` 只是拷贝状态值（`mRange = *cppState`，`cpp.cpp:2023`），不会修改传入的 `prevState` 共享对象。

步骤精确如下：

1. **首次加锁读取构建输入**（`QMutexLocker locker(&mMutex)`）：
   - 若 `line < 0 || line >= mLines.size()`：返回 `LineTokenSnapshot{QString(), nullptr, 0, false}`。
   - 若 `mTokens` 非空：返回 `LineTokenSnapshot{doGetLine(line), mTokens, doGetLineSeq(line), true}`，直接返回。
   - 若 `mTokenCacheMark == Uncacheable`：返回 `LineTokenSnapshot{doGetLine(line), nullptr, doGetLineSeq(line), false}`，直接返回。
   - 拷出构建输入并释放锁：
     - `QString textCopy = doGetLine(line);`
     - `size_t seq = doGetLineSeq(line);`
     - `ProgrammingLanguage lang = mSyntaxer->language();`
     - `PSyntaxer scan = mSyntaxer->createInstance();`（局部强引用持有）
     - `PSyntaxState prevState = (line == 0) ? PSyntaxState() : doGetSyntaxState(line - 1);`（`doGetSyntaxState` 在已有 `prevState` 时返回非空；若该行从未解析导致返回空或内部空状态规则返回的对象不可作为前驱，检查见第 2 步）。
2. **锁外扫描并构建 `list`**：
   - 行首状态恢复：
     - `line == 0`：`scan->resetState();`
     - `line > 0`：检查 `prevState` 是否可用（`prevState` 非空；Document 内存储的非空 `SyntaxState` 由 `getState()` 产出）。若 `prevState` 为空：直接返回 `LineTokenSnapshot{textCopy, nullptr, seq, true}` 临时未缓存回退（`cacheable` 传 true 但 `tokens` 为空；统一判据见下），不写入 `Uncacheable` 标记、不从第 0 行强制补扫全文。
   - `scan->setLine(line, textCopy, seq);`
   - `auto list = std::make_shared<LineTokenList>(); list->tokens.reserve(std::min(textCopy.size() / 4, 65536));`
   - 循环 `while (!scan->eol())`：
     - 读 `const int pos = scan->getTokenPos(); const int len = scan->getTokenLen();`（`getTokenPos` 非 const，故在局部非 const `scan` 上调用）；
     - 若 `len <= 0`：直接 `scan->next(); continue;`（`len == 0` token 对 `getTokenAttr` 区间判断恒不命中、对 painter 被跳过，跳过完全等价；`len < 0` 视为异常，置 `cacheable = false; break;`）；
     - 取 `const TokenScanMeta meta = scan->currentTokenScanMeta();`
     - 校验：若 `pos < 0 || pos + len > textCopy.size()`，或列表非空且 `pos < list->tokens.constLast().pos + list->tokens.constLast().len`，或 `!scan->hasAttributeSlot(meta.attrSlot)`（此时 `scan->attributeForSlot(meta.attrSlot)` 非空调用亦会触发 Debug 断言，所以校验必须先判 `hasAttributeSlot` 短路），或 `meta.lexState < 0 || meta.lexState > 255`，则 `cacheable = false; break;`；
     - 计算 `rainbowAttrIndex`：当 `meta.tokenType == TokenType::Symbol && len == 1` 且 `textCopy.at(pos)` 是 `QChar` 的 `'(' / ')' / '[' / ']' / '{' / '}'` 之一时，`const bool closing = (c == ')' || c == ']' || c == '}'); const int sum = meta.bracketNestingSum + (closing ? 1 : 0);` 存 `static_cast<uint8_t>(sum % 4)`（`sum >= 0`，各 syntaxer 层级均钳到 ≥0）；其它情况存 `0xFF`；
     - `list->tokens.append(LineToken{pos, len, static_cast<uint8_t>(meta.attrSlot), static_cast<uint8_t>(meta.tokenType), rainbow, static_cast<uint8_t>(meta.lexState), meta.tokenDetail, 0});`
     - `scan->next();`
3. **二次加锁决定发布与返回**（重新 `QMutexLocker locker(&mMutex)`）：
   - 行有效性判定：`sameLine = (line >= 0 && line < mLines.size() && doGetLineSeq(line) == seq && mSyntaxer->language() == lang && doGetLine(line) == textCopy)`；
   - 若 `!sameLine`（构建期间被编辑）：不发布、不写标记，直接返回 `LineTokenSnapshot{doGetLine(line), nullptr, doGetLineSeq(line), true}`（`tokens` 为空使调用方对最新行文本走一次原现扫回退）；
   - 若 `!cacheable`（已确认特殊坐标映射违反不变式）：若行上 `mTokens` 仍为空则写 `mLines[line]->mTokenCacheMark = TokenCacheMark::Uncacheable;`（标记不可缓存）；返回 `LineTokenSnapshot{textCopy, nullptr, seq, false}`；
   - 若 `cacheable`：
     - 若 `!inUpdate() && mCachedTokenTotal + list->tokens.size() <= kMaxCachedTokensTotal`：
       - 若 `mLines[line]->mTokens` 非空（其它并发线程已先写入）：改用 `mLines[line]->mTokens` 作为返回的 `tokens`（它对应同一 `textCopy` 与行首状态，同样自洽）；
       - 否则通过私有 `storeLineTokenCache(line, list)` 写入 `mLines[line]->mTokens = list` 并累加 `mCachedTokenTotal += list->tokens.size()`；
     - 若 `inUpdate()` 或超出软上限：不写入常驻缓存；
     - 返回 `LineTokenSnapshot{textCopy, (mLines[line]->mTokens ? mLines[line]->mTokens : list), seq, true}`（其中批次内/超限场景返回的是局部 `list` 临时持有者，`tokens` 非空，本次消费仍享受缓存数据结构的速度）。

**消费端统一判据**：`snap.cacheable && snap.tokens != nullptr` 时才使用 `snap.tokens`（`snap.text` 与 `snap.tokens` 对应同一构建输入 `textCopy`，行被并发编辑也不影响这两个局部持有者的自洽性）；其余情况一律回退原扫描路径。

### 5.3 二元判据与回退封装

消费端只认 `snap.cacheable && snap.tokens`；其余情况（非法行、行未改但文本含特殊不可映射 token、`prevState` 暂缺、构建期间又发生编辑等）一律走原有扫描代码分支。把原有 `getTokenAttr` 扫描代码和 `painter` 原扫描代码保留为原样回退分支（内部抽成私有辅助函数 `getTokenAttrUncached` / 原循环块），便于对照测试与回滚，不删除既有逻辑。

### 5.4 内存总量软上限与计数集中维护

- `Document` 维护 `int mCachedTokenTotal = 0;`（表示当前常驻缓存中的 token 总数），只在持有 `mMutex` 时读写。
- 所有缓存清理只经过 `Document` 的三个私有辅助函数完成（内部扣减 `mCachedTokenTotal` 并调 `DocumentLine::resetTokenCache()`，已断言非负）：
  - `resetLineTokenCache(int line)`：扣减该行旧 `mTokens` 的 `tokens.size()`（若非空）后重置该行缓存与 mark；
  - `clearTokenCacheFrom(int startLine)`：对 `[max(0,startLine), mLines.size())` 逐行调用 `resetLineTokenCache(i)`；
  - `storeLineTokenCache(int line, const std::shared_ptr<const LineTokenList> &list)`：若该行已有旧 `mTokens` 先扣其计数，再写入 `list` 并累加 `mCachedTokenTotal += list->tokens.size()`。
- `setLineText` 调用点收口：已核实 `document.cpp` 内 `setLineText(` 只有 **4 处**（定义处除外：`insertItem` 第 318 行、`addItem` 第 330 行、`putLine` 第 772 行，以及 `DocumentLine::setLineText` 定义第 1384 行）。把这 3 处调用统一改为调用 `Document` 私有辅助 `doSetLineText(int line, const QString &s)`（先 `resetLineTokenCache(line)` 再调 `mLines[line]->setLineText(s)`）；并在 `DocumentLine::setLineText` 函数体首行加 `Q_ASSERT(!mTokens);`（标准 Qt Debug 断言，无宏条件），保证未来新增绕过缓存清理的调用在 Debug 下立即暴露。
- 软上限常量 `static constexpr int kMaxCachedTokensTotal = 2'000'000;`（约 32 MB 原始 token 数组）：超过时不写入常驻缓存，但 `getLineTokenSnapshot` 本次仍把已切好的 `list` 通过局部 `shared_ptr` 返回给调用方临时使用。

## 6. 消费端接入细节（全部使用现有 `QString` 接口）

### 6.1 `Document::getTokenInfoAt` 与 `QSynEdit::getTokenAttr`

新增 `Document` 公共方法：

```cpp
DocumentTokenInfo Document::getTokenInfoAt(int line, int ch, bool needState) const;
```

- 内部流程：
  1. 先调用内部 `ensureLineTokens(line)`（即 5.2 的快照获取/构建流程，完成后缓存可读则继续；不可缓存则返回 `found = false` 且用一个标记区分“行不存在”与“回退”——给 `DocumentTokenInfo` 增加 `bool cacheUsable = false;`，缓存可用但 `ch` 不在任何 token 内时 `cacheUsable=true, found=false`，缓存不可用/行非法时 `cacheUsable=false` 让 `QSynEdit` 走原回退扫描）。
  2. 缓存可用时加锁（或直接在 `ensureLineTokens` 后一次短锁内查 `mLines[line]->mTokens` 和 `lineText`——若刚构建完未缓存而返回的是临时 `list`，则由 `getLineTokenSnapshot` 返回 `tokens` 后在锁内完成二分与 `attr`/`state` 解析，保证一次短锁读齐 `text/tokens`）：二分在 `tokens` 中找满足 `t.pos <= ch && ch < t.pos + t.len` 的项（先 `upper_bound(pos <= ch)` 再回退检查该元素与必要的相邻元素——因区间不相交，只需二分 `pos <= ch` 的最后一个 token 再判断 `ch < pos + len` 即可，无需线性回退！注意 `len > 0` 且区间不重叠保证了至多一个 token 包含 `ch`）。
  3. 命中后填充：`text = textCopy.mid(t.pos, t.len)`、`start = t.pos`、`attr = mSyntaxer->attributeForSlot(t.attrSlot)`、`tokenType = static_cast<TokenType>(t.tokenType)`；`needState` 为 true 时再 `syntaxState = mSyntaxer->makeStateFromTokenMeta(t.lexState, t.tokenDetail)`。

`QSynEdit::getTokenAttr(const CharPos&, QString&, int&, PTokenAttribute&, PSyntaxState&, TokenType*)`（`qsynedit.cpp:786` 的 5 参数全参重载，其余 4 个重载都委托它）改为：

- 调 `mDocument->getTokenInfoAt(pos.line, pos.ch, /*needState=*/true)`（简化：统一取 state？不取 state 的 4 个重载若走同一个全参重载会白建一次 state——把 4 个非 state 重载各自委托到内部 `doGetTokenAttr(pos, ..., PSyntaxState* stateOut, TokenType* tokenType)` 私有实现，`stateOut == nullptr` 时不构造 state，省掉一次分配；公有 5 参数重载传 `&syntaxState`）。
- 若 `info.cacheUsable`：按 `info.found` 返回 true/false，填 `start/token/attr/tokenType/syntaxState`，未命中时保持原末尾 `token = ""; attr = nullptr; return false` 语义。
- 若 `!info.cacheUsable`：执行保留的原 `createInstance()` 扫描代码（一字不动抽出）。

### 6.2 Painter 窗口化缓存路径（`painter.cpp`）

抽取一个可独立单元测试的**纯转换辅助函数**（放在 `painter.h/.cpp` 的 `QSynEditPainter` private 方法或文件内内部链接函数，测试如需直接调用则声明为 `static` 公共测试友好方法但无宏守卫——普通方法即可）：

```cpp
// 输入：行文本 text、该行排序无重叠 token 数组、像素裁剪 [clipLeftPx, clipRightPx]、
//       glyphStartCharList 与 glyphStartXList（均来自 wrapLayout，非 preedit 精确布局）
// 输出：覆盖窗口（含两侧 context token 扩展）的 PaintHighlightToken 列表，
//       以及列表第 0 个 token 对应的精确起始像素 tokenLeft（用于初始化循环的 tokenLeft）
PaintHighlightTokenList buildWindowTokensFromCache(
    int line, const QString &text, const LineTokenList &tokens,
    int clipLeftPx, int clipRightPx, int contextMarginTokens) const;
```

精确步骤：

1. **像素 → 字符窗口**（利用 `wrap.glyphStartXList` 单调不减）：二分找到第一个 `x >= clipLeftPx` 的 glyph 下标 `gStart`（以及最后一个 `x <= clipRightPx` 的 `gEnd`），换算为字符位置 `clipCharStart = glyphStartChar(gStart)`、`clipCharEnd = max(clipCharStart, glyphStartChar(gEnd + 1))`（用 `mDocument->glyphStartChar` 或传入的 `glyphStartCharList` 取值，注意越界时用 `text.length()`）。空行或裁剪超出文本时返回空列表并令 `outStartTokenLeft = tokenLeftFallback`。
2. **token 二分**（`tokens` 内所有项 `len > 0` 且区间不相交）：
   - `first = first index with (pos + len > clipCharStart)`（用二分 `pos + len` 或二分 `pos` 后向前检查一个候选——因区间不重叠，`upper_bound(pos < clipCharStart)` 的最后一个 `pos <= clipCharStart` 的候选若包含 `clipCharStart` 即起点，否则从 `upper_bound(pos <= clipCharStart)` 开始即第一个 `pos > clipCharStart`）；
   - `last = first index with (pos >= clipCharEnd)`（`lower_bound(pos >= clipCharEnd)`），`[first, last)` 为严格可视 token；
   - 上下文扩展：`lo = max(0, first - contextMarginTokens)`，`hi = min(tokens.size(), last + contextMarginTokens)`。同时保证 `lo` 回退包含跨左裁剪边界的长 token（`first` 本身已选第一个 `end > clipCharStart` 的 token，左上下文自然从更早 token 开始，连续无空洞）。
3. **构建 `PaintHighlightToken` 列表**：对 `i` 从 `lo` 到 `hi-1`：
   - `const LineToken &t = tokens[i];`
   - `textTok = text.mid(t.pos, t.len)`；若 `textTok.isEmpty()` 跳过（理论上 `len>0` 不会空）；
   - `attr = mEdit->mSyntaxer->attributeForSlot(t.attrSlot)`；若 `t.rainbowAttrIndex != 0xFF` 且 `mEdit->mOptions.testFlag(EditorOption::ShowRainbowColor)`：按 `t.rainbowAttrIndex` 选 `mEdit->mRainbowAttr0..3[idx]`，若所选彩虹 attr 非空则替换 `attr`（与原 `getRainbowColorAttr` 的 `if (!attr) attr = oldAttr;` 一致）；
   - 用现有 `makeHighlightToken(ctx, t.pos, textTok, attr, static_cast<TokenType>(t.tokenType))` 生成元素。
4. **计算首 token 精确起始像素 `outFirstTokenLeft`**：
   - 用 `searchForSegmentIdx(glyphStartCharList, text.length(), firstTokenPosInLine)` 找到首 token 起始 glyph 下标 `sg`，`outFirstTokenLeft = glyphStartXList.value(sg, 0)`。因为 `glyphStartXList` 本身就是布局时按同一字体规则累加得到的左缘位置，所以对连续 token 序列从 `outFirstTokenLeft` 累加 `tokenWidth` 与旧路径从行首 0 累加的结果一致。

**接入 `paintLines` 的最小改法**（保持原有 `tokenAccu`、`addHighlightToken`、`paintHighlightToken` 内部逻辑完全不动）：

- 在 `paintLines` 局部状态增加 `int scanSegment = -1; bool scanFromTokenCache = false;`。
- 每行（`line != scanLine || lineTextWithPreedit != scanText`）**或在缓存路径下每换段**判断：
  - 缓存可用条件：`!lineTextChanged`（非 IME preedit），且该行通过 `mDocument->getLineTokenSnapshot(line)` 取得 `snap.cacheable && snap.tokens`（注意：`getLineTokenSnapshot` 会触发惰性构建；若当前正处于 `mDocument->inUpdate()`，快照返回临时未常驻列表同样可用）。
  - 缓存可用时：为当前 `segment` 调 `buildWindowTokensFromCache(...)` 填 `scanHighlights`，`scanTokenLeft = outFirstTokenLeft`（替代原 `scanTokenLeft = 0`），`scanHighlightIndex = 0`，`scanAccu.width = 0;`，置 `scanFromTokenCache = true`，并记录 `scanSegment = segment`。
  - 缓存不可用时（preedit 或回退行）：保持**现有原代码块**（含 `mEdit->startParseLine` 和原 `prepareHighlightTokens` 或原 syntaxer 循环）一字不改，置 `scanFromTokenCache = false`。
- 行循环主体在缓存可用分支执行精简循环（与 `usePrepared` 循环共用绘制代码，仅循环条件改为 `scanFromTokenCache || usePrepared` 遍历 `scanHighlights`，并注意当 `usePrepared == false` 时不要调用 preparer）：
  - 列表 `scanHighlights` 未经过 preparer 时（`usePrepared == false`）：颜色已在构建列表时填好（彩虹与 attr 颜色都已映射），直接按 `usePrepared` 分支读 `highlightToken` 消费即可；
  - 当 `usePrepared == true`（IDE `Editor`）：`buildWindowTokensFromCache` 建出的列表含两侧 `contextMarginTokens` 上下文 token；调用 `mEdit->mPaintHighlightTokensPreparer(line, list)` **放在 `paintLines` 中刚构建完列表后一次**（每个可视段只调一次；上下文 token 也被着色但在绘制循环里因 `tokenLeft >= ctx.tokenClipRight` break 或 `tokenRight < ctx.tokenClipLeft` 早退被跳过，不画到屏幕外）。后续行尾装饰 `single` token 调用 preparer 的原代码（`painter.cpp:1493–1494`）保持不变。
  - 行尾装饰处的 `tokenLeft` 判断：若窗口因裁剪右侧 break 早于窗口末尾 token，`tokenLeft` 可能仍小于 `tokenClipRight`（未扫到裁剪右缘）——原有逻辑在 `isLastSegment && tokenLeft < ctx.tokenClipRight` 时才画折叠尾缀/EOL（行尾装饰只有行末尾才该出现，若窗口尚未覆盖到行尾文本就不该画）✓ 与原语义自然一致：只要循环 break 在 `tokenLeft >= ctx.tokenClipRight` 时停下，能走到尾缀绘制说明 `tokenLeft` 真的已到达可视右缘附近，与原逻辑相同。非末段不需要尾缀。
  - 缓存窗口分支**不要复用跨段 `scanAccu` 累积**（因为每段独立从窗口起点 `tokenLeft` 开始）：把 `ctx.tokenAccu.width` 在每段开始置 0，每段末也不需要把 `scanAccu` 带到下一段（下一段会重建窗口与 `scanTokenLeft`）。这正好消掉了旧跨段游标维护的复杂性，且每个 token 的绝对 `tokenLeft` 不变式保证绘制位置完全一致。

### 6.3 可选 Step 5（不在默认执行范围，凭 profile 决定）

- `computeWrapLayoutForLine`（`qsynedit.cpp:610–687`）：若接入，用行 token 快照迭代替代 syntaxer `while` 循环；对每个 token 用 `attrSlot` 从**传入的视图 syntaxer** 的 `attributeForSlot` 取 `styles()` 设置 `tokenFont` 粗/斜/删除线/下划线；循环内 `tokenStart = t.pos, tokenEnd = t.pos + t.len`；glyph 测宽循环逐行保持原样（`text.mid`、`glyphCalculator.glyphWidth` 参数完全不变）以保证 `WrapLayout` 数值逐像素一致。注意 worker 线程（`WrapLayoutJob`）传入的 `mSyntaxer` 本来就是 job 私有克隆实例，直接调其 `attributeForSlot` 安全。
- `getMatchingBracket`（`qsynedit.cpp:904–999`）：按行取快照，`tokenType` 为 `String/Character/Comment` 跳过；括号判断改为在 `textCopy` 上看 `t.len == 1 && textCopy.at(t.pos)`（或 `mid` 比较，非分配字符比较更好），保留 `pos.ch` 边界判断与 `< >` 四种括号方向逻辑；不可缓存行回退原扫描。

## 7. 测试设计与断言归属（全部加入现有测试文件）

### 7.1 测试计数技巧（不用 `QSYNEDIT_TEST` 宏、不加生产钩子）

在 `test_qsynedit_display.cpp` 内部定义一个测试局部 `CountingSyntaxer`（包装/继承 `CppSyntaxer`，`createInstance()` 返回共享 `std::shared_ptr<std::atomic<int>>` 计数器的新实例，覆写 `next()` 在计数器上 +1），通过 `editor->setSyntaxer(countingSyntaxer)` 安装。正常缓存命中后，painter 不再对文档行走 `syntaxer->next()`（除 IME preedit 或不可缓存回退行外），因此可直接断言一次长行绘制过程中 syntaxer `next()` 调用次数**低于可视窗口所需 token 数的上限**（或接近于 0），而不是几十万次。同理可测 `getTokenAttr` 在缓存命中后不再触发克隆（统计 `createInstance()` 次数不增长或只在首次构建时增长）。

### 7.2 `TestDocument`（`libs/qsynedit/test/test_document.h/.cpp` 新增槽）

1. `test_token_scan_meta_contract_all_languages()`（放在 `TestDocument`：它测试的是 Syntaxer 基类通用契约与各语言实现，不属于纯 Cpp 或纯 Text 单一语法类测试，用 `Document::setSyntaxer` 或直接构造各 syntaxer 实例驱动）：
   - 对 Cpp、Text、ASM、GAS、NASM、GLSL、Lua、Makefile 全部 syntaxer 实例，在代表性样本（代码、注释、raw string、字符串转义、数字各进制、预处理行）上逐 token 对照：
     - `meta.tokenType == syntaxer->getTokenType()`；
     - `syntaxer->attributeForSlot(meta.attrSlot).get() == syntaxer->getTokenAttribute().get()`（指针精确相等）且非空；
     - `meta.lexState` 与 `getState()->state` 相等；
     - `makeStateFromTokenMeta(meta.lexState, meta.tokenDetail)` 的非空、`state` 字段、`isCommentNotFinished`、`isStringNotFinished`、Cpp `isRawStringEnd`（仅 Cpp 语言调用）与真实 `getState()` 一致；
     - 槽位表跨 `createInstance()` 一致（槽位数与各槽位 `name()` 一致）。
2. `test_document_token_cache_basic_equivalence()`：
   - 在 Cpp / Text 文档上构建缓存并读 `getLineTokenSnapshot`，断言与 syntaxer 手动扫描的 `(pos,len,tokenType, attr->name(), rainbow)` 完全一致（彩虹期望值按旧公式 `sum`/`sum+1` `%4` 算），且跳过 `len==0` token；空白 token 保留且 `pos` 递增不重叠。
3. `test_document_token_cache_line_start_context_invalidation()`：
   - 构造两行以上代码，先触发第 2 行缓存（确认缓存非空）；
   - 在第 1 行尾引入未闭合 `/*`、raw string `R"tag(`、行尾 `\` 续行，分别断言第 2 行（**文本未改**）缓存被清除，再次读取后 token 类型/边界变为与从头重扫一致；反向恢复闭合（删 `/*`、闭合 `)`、删 `\`）同样断言恢复代码 token；
   - 覆盖 `putLine(..., true)`、`putLine(..., false)` 后立即读取（`inUpdate` 内不发布常驻缓存但返回正确临时结果）的组合。
4. `test_document_token_cache_structural_edits_and_syntaxer_switch()`：
   - 覆盖 `insertLine/insertLines/insertLinesDeferred+putLine`、`deleteLine/deleteLines`、`moveLine`（`parseToEnd` true/false）、undo/redo（经 `QSynEdit` 或 Document 批次）、`replaceContent`、`setText`、`clear`、`setSyntaxer` 切语言后，所有读取过的行 token 与现扫一致、无旧语言 `attrSlot` 残留。
5. `test_document_token_cache_uncacheable_fallback_and_recheck()`：
   - 构造行尾 `\` + 尾随空格（`SpacesAfterLastSlash`）、跨行字符串、含 `\0` 字符行等，若触发 `cacheable=false` 标记，则断言后续多次 `getLineTokenSnapshot` 返回 `cacheable=false`；修改该行文本后标记被重置，行为与现扫仍一致。若样本未触发 `Uncacheable` 而是正常缓存，同样断言结果与现扫完全一致（两种分支都收束到正确性断言，不硬编码断言必走某一种内部标记，另用受控构造覆盖 `prevState` 缺失路径——例如直接 `setContents` 不经 `reparseAll` 的内部路径若存在则验证回退）。
6. `test_document_token_cache_concurrent_snapshot_reads()`：
   - 起一个或数个后台 `QThread`/`std::thread` 循环执行 `getLineTokenSnapshot`、`getTokenInfoAt(line, ch, true/false)`，校验每次返回的 `tokens` 若 `cacheable && tokens` 非空，则其内部区间满足不变式且每个 token 的 `text.mid(pos,len)` 非空/长度等于 `len`、区间自洽；
   - 主线程并发做 `putLine`、`insertLine`、`deleteLine`、`moveLine`、`replaceContent` 循环若干轮后 join；断言无崩溃、无死锁（用合理超时保护测试自身，不在锁内 join）、最终静默后各查询结果与重新手动扫描一致。

### 7.3 编辑器查询与绘制测试

1. `test_get_token_attr_matches_uncached()` —— 放 **`TestQSyneditBase`**（`libs/qsynedit/test/test_qsynedit_base.h/.cpp`，该类已有 `test_get_token`、`test_token_begin` 等 `tokenAt`/`getTokenAttr` 封装测试，职责匹配）。注意 `TestQSyneditCpp` 与 `TestQSyneditDisplay` 均继承 `TestQSyneditBase`，因此该测试函数体开头**显式对 `this` 调用 `setSyntaxer(...)` 安装自己要测的实例并设置文档文本**（不依赖套件默认 syntaxer），保证在基类与派生类套件执行时都自洽通过：
   - 在 Cpp（含块注释、字符串、字符、raw string 起止、数字后缀、括号）和 Text 文档上，对所有行多个 `ch`（含 `ch=0`、行尾 `ch=len-1`、`ch=len` 越界位置、`ch=-1`）对照 `getTokenAttr` 各重载返回值与用独立 syntaxer 实例（`CppSyntaxer`/`TextSyntaxer` 局部实例）从头扫描得到的手动期望值：`token`、`start`、`tokenType`、是否有 attr、state 的 `isCommentNotFinished`/`isRawStringEnd`；
   - 自定义关键字场景验证返回 `token` 文本正确（缓存基于 Document 裸实例，`tokenType` 用例里自定义关键字在裸实例中为 `Identifier`，与旧实现克隆 Document 裸实例的 `getTokenAttr` 行为一致；单测期望值同样用裸 syntaxer 实例扫描得出，防止测试误用视图带配色/自定义关键字的 syntaxer 当基准）；
   - 用 `CountingSyntaxer` 断言第二次起重复查询同一位置不再触发 syntaxer `createInstance()` 和逐 token `next()` 扫描。
2. `test_painter_window_tokens_match_legacy()` —— 放 **`TestQSyneditDisplay`**（`libs/qsynedit/test/test_qsynedit_display.h/.cpp`）：
   - 直接测窗口构建与旧路径输出等价：对同一组文本与滚动裁剪位置，构造全行 token 缓存后取窗口列表（含上下文列表），过滤出与裁剪像素相交的 token（或直接把窗口列表交给旧 `addHighlightToken` 逻辑绘制），与**未开缓存路径**渲染到 `QImage` 的像素结果做**逐像素比对**（`QImage::operator==`）：
     - 覆盖无 word-wrap 与开 word-wrap、长行 200 KB（横向滚动至 0、25%、50%、95%）、行尾折叠 `...}` 展开/收起、选区（Normal 与 Column）、当前行颜色、`ShowLeading/Inner/TrailingSpaces`、`ShowRainbowColor` 开关及 4 色循环验证（嵌套 5 层括号以上）、彩虹属性为空时的回退；
     - IME preedit（`setInputPreeditString` 或触发 preedit 状态的现有测试辅助方式，参考现有 emoji/preedit 测试写法）绘制与缓存路径互不干扰；
     - 两个视图共享同一 `Document` 但用不同配色与不同字体字号，分别渲染 `QImage` 比对各自独立期望，确认 `attrSlot` 与 `rainbowAttrIndex` 不串配色；
     - `Editor` preparer 语义高亮边界：调用 `mPaintHighlightTokensPreparer` 的测试 lambda（类似 `test_qsynedit_display.cpp:56–59` 现有测试 lambda）给每个 token 设唯一标记色/样式，验证上下文窗口送入 preparer 后映射回绘制列表的颜色与旧全行扫描完全一致（特别是左裁剪边缘附近的 token）。
3. `test_longline_paint_scans_bounded_tokens()` —— 放 **`TestQSyneditDisplay`**：
   - 用 `CountingSyntaxer` 在一个 1 MB 合成 CSV 长行文档上统计：首次绘制后 syntaxer `next()` 总次数统计清零 → 将光标置于行尾/横向滚动至 50%/95% 后连续多次 `render` → 断言统计到的 `next()` 调用数为 0 或远小于可见窗口 token 数阈值（如 `< 5000`），不依赖毫秒时间阈值。preedit 激活时允许计数上升（回退路径生效）单独断言行为正确。

## 8. 分步实施顺序、验收门禁与提交切分

> 总原则（AGENTS）：严格在 `qsynedit-token-cache` 分支，按“设计文档（已完成）→ 测试保护/基线 → 严格范围编码 → 专项回归 → 同场景 profile → 审核迭代”逐步推进；每个 Step 完成后必须通过该步专项测试并自审 diff 才可进入下一步。**以下“提交”均指用户授权后才执行 `git commit`**，本方案只规定建议切分点与英文 commit message；未获授权前保持工作区未提交状态，不合并 `master`、不推送。

### Step 0：Profile 场景与分析脚本入库（不改 `qsynedit` 生产代码）

- 改动文件：
  - `libs/qsynedit/test/test_document_profile.h/.cpp`（新增两个 Qt Test slot，仅在 `QSYNEDIT_BUILD_PROFILE_TESTS` 编译，检查 `QSYNEDIT_TOKEN_PROFILE == "1"`，未设置时 `QSKIP`；同时将 `initTestCase` 的 `QSYNEDIT_EDIT_PROFILE` 整类跳过改为只按开关加载 miniaudio，把原跳过判断移入 `test_edit_matrix` 自身，保证原有用法行为完全不变）；
  - 新增脚本 `libs/qsynedit/test/resources/analyze_token_cache_profile.py`（Python 3 标准库实现，无第三方依赖；自动被 `copy_test_qsynedit_resources` 复制）。
- 场景与日志格式（具体协议与命令全部写入 `docs/profile/qsynedit/qsynedit-token-cache-tools.md`）：
  - `test_longline_paint_profile`：CSV 碎 token 行 1048576 / 2097152 码元与连续 `'x'` 巨 token 行 2097152 码元三种场景，`Text` / `Cpp` 两种 syntaxer。采用 `warm` 模式（默认 15 次，每个数据行预热一次 `WrapLayout` 后连续渲染取中位数，可用 `QSYNEDIT_TOKEN_PROFILE_SAMPLES` 覆盖）：CSV 场景测 `prepared=0` 在 `scrollPct ∈ {0,50,100}` 三点与 `prepared=1` 在 `scrollPct=100` 一点；blob 场景只测 `scrollPct=100` 的 `prepared=0/1`，共 20 行记录。不计冷 `WrapLayout` 的原因与横向偏移参数（公开 `setLeftPos` 并记录实际 `leftPx`）见工具文档。输出前缀 `TOKEN_PAINT_PROFILE`，共 11 字段：`label,scenario,syntaxer,prepared,lineChars,scrollPct,leftPx,mode,samples,medianMs`（前缀后 10 个值）。
  - `test_token_query_profile`：行长 1048576 / 2097152 码元的 CSV 行，行长 95% 处调用 `getTokenAttr`（`plain` 与带 `state` 两种接口）各 8 个组合。使用**固定时间预算（默认 `BUDGET_MS=1500`）+ 自适应批次大小**计时，每场景 3 轮取每轮 `avgUs` 中位数（避免慢基线固定次数耗时几十分钟或快缓存样本过少）。输出前缀 `TOKEN_QUERY_PROFILE`，共 10 字段：`label,scenario,syntaxer,queryKind,lineChars,posPct,runs,avgUs,budgetMs`（前缀后 9 个值）。
  - **核心场景 profile（优先报告）**：`test_code_paint_profile` 在真实普通代码 `miniaudio.h` 的 4 个 80 行窗口（起始行 10000/30000/50000/80000）测 `warm_code` 帧耗时（`prepared=0/1`）；`test_code_query_profile` 在 `miniaudio.h` 非预处理普通代码行上随机取约 2000 个字符位置批量循环 `getTokenAttr`（`plain` 与 `state` 两种接口，预算 `QSYNEDIT_CODE_PROFILE_BUDGET_MS` 默认 400 ms、5 轮取中位数 `avgUs`）。两者复用 `TOKEN_PAINT_PROFILE` / `TOKEN_QUERY_PROFILE` 前缀与列结构（普通代码绘制 `lineChars=0`、`scrollPct=0`、`mode=warm_code`；查询 `scenario=miniaudio_code_rnd`、`lineChars=0`、`posPct=0`），汇总脚本无需改动。
  - 保护基线沿用现有 `TestDocumentProfile::test_edit_matrix`（`QSYNEDIT_EDIT_PROFILE=1`）与现有单屏 STL paint profile（`RedPandaIDE` `test-editor` 的 `TestEditorDisplay::test_stl_paint_profile`，需 `REDPANDA_PARSER_STDLIB_TEST` 构建开启时才可运行）。
- 脚本 `analyze_token_cache_profile.py`：支持单集合汇总（位置参数 `logs`）与 `--base ... --candidate ...` 对比模式；按场景 key 对多次运行的中位数再取中位数；stdout 输出 Markdown 表（speedup 倍数与 delta 百分比），`--output` 写 CSV；仅单侧存在的场景给 stderr 警告；字段数不符报错退出。
- 专用工具文档 `docs/profile/qsynedit/qsynedit-token-cache-tools.md` 已创建并加入 `docs/profile/README.md` 索引。
- 基线测量与提交：Step 0 不碰任何生产文件，`qsynedit` 静态库与父提交 `623b60f6` 完全一致，因此 Step 0 的 Release 构建就是真实基线。Release 构建下各基线跑 2 次取中位数汇总，原始日志放 `R:` 临时目录不入库，基线结果写入 `docs/profile/qsynedit/qsynedit-token-cache-baseline.md`（已记录）。
- 建议 commit（授权后）：`Add token cache and long-line profile scenarios`

### Step 1：Syntaxer 零分配元数据接口与槽位表（不接入 Document 缓存，不改绘制行为）

- 改动文件：`syntaxer.h/.cpp`、上表列出的 5 个 `.h`（Cpp/GLSL/Lua/Text/Makefile 钩子声明）与 5 个对应 `.cpp`（钩子定义；`currentTokenDetailByte` Cpp 内联或 .cpp 实现遵循文件现有风格）。（`ASMSyntaxer` 全用默认钩子，无需改动 asm 文件。）
- 测试：在 `TestDocument`（`test_document.h/.cpp`）新增 `test_token_scan_meta_contract_all_languages`（见 7.2 第 1 项），断言 `Syntaxer` 基类与各语言实现的元数据槽位契约。
- 验收：`test-qsynedit --suite=TestDocument test_token_scan_meta_contract_all_languages` 及既有 `TestDocument`、`TestCppSyntaxer`、`TestASMSyntaxer`、`TestTextSyntaxer` 全通过（确保 `addAttribute` 改动无槽位副作用）。
- 建议 commit：`Add allocation-free token scan metadata to syntaxers`

### Step 2：Document 行级 token 缓存本体与失效/线程协议（不接消费端）

- 改动文件：`document.h`、`document.cpp`（`LineToken`、`LineTokenList`、`LineTokenSnapshot`、`DocumentTokenInfo`、`TokenCacheMark`、`DocumentLine::mTokens` 与 mark、`Document` 的 `mCachedTokenTotal`、`doSetLineText`/`resetLineTokenCache`/`clearTokenCacheFrom` 私有辅助、5.1 全部失效点接入、`getLineTokenSnapshot`、`getTokenInfoAt`）。注意 `document.h` 若用 `PSyntaxer` 类型已可用（现有 `createSyntaxerInstance` 已用），头文件包含最小化。
- `getLineTokenSnapshot` 与 `getTokenInfoAt` 对外加锁语义写清注释（线程安全、可在 GUI 编辑时后台调用）。
- 测试：`TestDocument` 增加 7.2 的第 2～6 项（含并发快照压力测试，并发循环次数控制在 Debug 下 < 2 秒完成、Release 下 < 0.5 秒）。
- 验收：
  - `test-qsynedit --suite=TestDocument`（全套全过，不只跑新增槽）；
  - Release 全量 `test-qsynedit` 无回归。
- 建议 commit：`Add lazy per-line token cache to Document`

### Step 3：`getTokenAttr` 改走缓存（保留原扫描为回退）

- 改动文件：`qsynedit.h`（私有 `doGetTokenAttr` 辅助声明）、`qsynedit.cpp`（5 个 `getTokenAttr` 重载改委托私有 `doGetTokenAttr`，带/不带 `syntaxState` 分支传 `needState`；`!info.cacheUsable` 走原 `createInstance` 扫描回退代码）。线程规则：`getTokenAttr` 的 `attr` 与 state 全部由 `Document::getTokenInfoAt` 在 `mMutex` 内解析，**不读取视图 `mSyntaxer`**。
- 测试：在 `TestQSyneditBase`（`test_qsynedit_base.h/.cpp`）新增 `test_get_token_attr_matches_uncached`（见 7.3 第 1 项，自包含设置 syntaxer，兼容派生套件继承执行）：
  - 7.3 第 1 项全部断言与计数验证；额外把编译线程场景用 `std::thread` 循环调用 `getTokenAttr` 与 GUI 线程 `putLine` 并发压测 200 次，确认无数据竞争和 `mSyntaxer` 悬垂。
- 验收：新增测试 + 所在测试类全过 + `test-qsynedit` 全过。再跑一轮 Step 0 的 `test_token_query_profile` 与基线对比（确认 `getTokenAttr` 查询数量级提升，例如 ≥ 10 倍提升；若未达预期先查原因再决定是否进 Step 4，不盲目叠加）。
- 建议 commit：`Serve token attribute queries from document cache`

### Step 4：Painter 窗口化 token 缓存路径

- 改动文件：`painter.h`、`painter.cpp`（`buildWindowTokensFromCache` 辅助、`paintLines` 增加 `scanSegment`/`scanFromTokenCache` 局部状态与缓存窗口分支；原非 prepared/prepared 扫描分支保留给 preedit 与 `cacheable=false` 回退行；行尾装饰及其 preparer 调用原样保留；`mTokenScanSyntaxer` 在缓存路径不再创建/使用）。确认 painter 文档注释（`qsynedit-design.md` 4.0 关于“token/段内扫描”的描述）在收尾阶段同步更新，不在本步提前改成已实施口吻。
- 关键正确性检查点（编码时逐条自查）：
  - 窗口构建只在 `!lineTextChanged` 且 `snap.cacheable && snap.tokens` 时进入；
  - 进入绘制循环的每个 token 的 `tokenLeft` 满足不变式（首 token 取自 `glyphStartXList[startGlyph]`，后续累加 `tokenWidth`，与旧路径值完全一致）；
  - preparer 输入列表的 `token.ch` 为行内绝对下标，调用时机为每行每段窗口列表刚构建完成、进入绘制循环前（不在持 `mMutex` 状态下调用！确认 `getLineTokenSnapshot` 返回后锁已释放）；
  - 像素裁剪早退逻辑：左侧上下文 token 因 `tokenRight < ctx.tokenClipLeft` 在 `addHighlightToken` 内早退且不改 `tokenAccu`（已核实 `painter.cpp:955–957` 在 `tokenAccu` 逻辑之前 return）；
  - 右侧在 `tokenLeft >= ctx.tokenClipRight` break 后，`scanTokenLeft`/`scanHighlightIndex` 保存仅供旧跨段分支使用；缓存分支每段重建窗口所以不受陈旧值影响（确保缓存分支忽略旧 `scanTokenLeft`/`scanHighlightIndex` 持久值，每段覆盖初始化）。
- 测试：在 `TestQSyneditDisplay`（`test_qsynedit_display.h/.cpp`）新增 7.3 第 2、3 项（`test_painter_window_tokens_match_legacy`、`test_longline_paint_scans_bounded_tokens`）。
- 验收：
  - 专项：`test-qsynedit --suite=TestQSyneditDisplay`；
  - 快速全套：`test-qsynedit` 全部通过；
  - 同场景 profile：按 Step 0 脚本与基线对比长行冷/热 paint 与滚动各场景（目标：长行行尾/深滚动 paint 帧耗时相对基线数量级下降；普通 80 行 STL 冷/热 paint 不显著退化——若冷 paint 退化超过 5% 或超出噪声需查明原因，例如上下文 `mid` 过多可减小短行上下文开销或优化像素→char 二分）；
  - 然后按 AGENTS 全量门禁：**先 Release 后 Debug**，分别完整构建 `all-test-targets` 并运行 `ctest --output-on-failure`，两种构建全过才算 Step 4 完成。
- 建议 commit：`Render visible windows from cached line tokens`

### Step 5（可选，需单独向用户汇报结果并确认后再做）

- 若 Step 4 后 profile 显示布局冷构建里的 syntaxer 扫描或跨行括号匹配仍有显著占比，提出是否接入 `computeWrapLayoutForLine`（6.3）或 `getMatchingBracket`；每个接入点独立测试、独立 commit、独立 profile，不打包混入。未获用户确认前停在 Step 4 收尾汇报。

### 后续独立阶段（本方案之外，仅登记）

- 第二阶段：`QStringView` 化消费接口（独立设计文档评审：快照持有与跨行 `QStringView` 生命周期、Qt5 `QPainter::drawText` 的 `const QString&` 边界、关键字 `QStringView` 零分配查找表或 `FixedQStringViewHashMap`）。
- 后续可选：`qsynedit-text-storage-model-research.md` 第 4 节的**行内阈值 gap + 字符级增量原语**（推迟项，独立立项与基线评审）。

## 9. 构建、回归与工具命令（Windows 本机约定）

- 构建目录放仓库外（不污染仓库 `git status`），Release 与 Debug 两个独立目录。配置遵循根 `BUILD.md` 与 `docs/profile/qsynedit/qsynedit-edit-performance-report.md` 既有方式（Qt5 示例）：
  - Profile 构建：`-DCMAKE_BUILD_TYPE=Release -DQSYNEDIT_BUILD_PROFILE_TESTS=ON`；
  - 常规回归构建不额外开 profile 宏，保证默认路径就是正式交付路径。
- 测试运行注意（AGENTS / `qsynedit-design.md` 2.4）：
  - Windows 桌面环境跑测试**不设 `QT_QPA_PLATFORM=offscreen`**（无头 Linux CI 才用 offscreen）；运行前把 Qt bin（若动态 Qt）与 mingw64/bin 加入 `PATH`。
  - 单独筛 suite：`./test-qsynedit --suite=TestDocument`（或 `--suite TestDocument`），筛单个 Qt Test 函数：`./test-qsynedit --suite=TestDocument test_token_scan_meta_contract_all_languages`（`main.cpp` 会保留非 `--suite` 参数转给 `QTest::qExec`）。
- 全量回归硬门禁（AGENTS 第 4 节）：
  - Release：`cmake --build <rel-dir> --target all-test-targets --parallel`，然后 `ctest --test-dir <rel-dir> --output-on-failure`；
  - Debug：同样先构建 `all-test-targets` 再 `ctest --output-on-failure`；两种构建全过。
- Parser profile 义务说明：本阶段只改 `libs/qsynedit` 的词法高亮/绘制/查询缓存，**不修改 `RedPandaIDE/src/parser`（CppParser/预处理器）**，因此不触发 AGENTS 针对 Parser 组件修改的标准库 Parse profile 条款；但我们会完整提供 QSynEdit token/绘制/编辑 profile 与全量回归证据（若 Step 5 后续触及 IDE Parser 代码再按该条补做）。

## 10. 风险与回滚策略

| 风险 | 防护与回滚 |
|---|---|
| 下游文本未改但词法上下文变化导致 token 过期 | `reparseLines` 循环内清理 + 行结构变更清 `index` 至末尾 + `doSetLineText` 统一清本行，三重覆盖；`test_document_token_cache_line_start_context_invalidation` 专项锁定 |
| Cpp `isRawStringEnd` `dynamic_pointer_cast` 崩溃 | Cpp `makeStateFromTokenMeta` 显式构造 `CppSyntaxState`；测试覆盖 raw string 起止 token 的所有边界位置 |
| 编译线程 `getTokenAttr` 触碰视图 `mSyntaxer` 引发竞争 | `getTokenInfoAt` 全部经 `mMutex` 用 Document 自己的 `mSyntaxer` 解析 `attr`/`state`，从不读视图成员；多线程专项压测 |
| Painter 左裁剪上下文 token 导致左边缘接收者链颜色偏差 | 上下文扩展 `kPaintContextTokens`（默认 128）+ 窗口内 token 顺序与 `ch` 绝对坐标不变；`test_painter_window_tokens_match_legacy` 对左裁剪边界逐像素比对验证；若仍有差异可把左上下文扩到 char 预算（如向左至少 4 KB 文本范围对应的 token），无需改 `Editor` |
| `Uncacheable` 状态因文本未变卡死不复查 | 只有行文本/行结构/语言变更才重置标记，这与“同一文本同一上下文的切分可缓存性不变”一致；`prevState` 暂缺属于临时状态因素，**返回回退但不写 `Uncacheable` 永久标记**（只有区间不变式违反才写 `Uncacheable` 标记），代码注释明确区分 |
| `mCachedTokenTotal` 计数漂移 | 所有缓存清空/覆写只经过 `resetLineTokenCache(int)` / `clearTokenCacheFrom(int)` / 统一 store 函数三个私有入口（`doSetLineText` 调第一个），集中增减；DEBUG 断言 `mCachedTokenTotal >= 0` |
| 回滚 | 每步独立提交：Step 4 有问题可单独 revert Step 4 回到只有缓存本体和 `getTokenAttr` 提速的状态；`getTokenAttr` 与 painter 的 `cacheable=false` 原扫描分支始终保留，紧急情况下只需让快照接口临时返回 `cacheable=false` 即整体退回旧扫描行为 |

## 11. 收尾与文档同步（Step 4 全量通过后执行）

按 AGENTS 文档规则收尾：

1. 代码注释只写现状约定；把 `document.h`、`qsynedit.cpp` 中关于“`getTokenAttr` 必须克隆”或“painter 逐行扫描”的过时注释更新为新行为（并保留回退条件说明）。
2. 整体重读 `docs/design/qsynedit/qsynedit-design.md` 相关章节后更新现状：
   - 2.1 职责 2/5（`Document` 现在持有行级 token 缓存，线程同步职责覆盖该缓存；后台读取经锁内快照）；
   - 4.1 / 4.2（Syntaxer 增加零分配元数据/槽位查询职责，token 缓存惰性构建不使用 `mSyntaxer` 共享实例跨线程扫描）；
   - 4 章补入 token 缓存的存储格式、不变式、失效与回退条件、软上限（不写实施过程与历史叙述，历史写 git commit）。
3. 归档已完成方案文档：给本文件加完成日期 `YYYY-MM-DD` 并移入 `docs/design/qsynedit/history/qsynedit-token-cache-design-YYYY-MM-DD.md`；同步更新 `docs/design/architecture.md` 的索引（移除当前方案条目或改为指向现状文档章节，并保留调研文档索引；若归档条目需保留按现有 `history/` 索引习惯处理）。`qsynedit-text-storage-model-research.md` 与 `qsynedit-token-cache-research.md` 属调研资料可继续保留在当前目录并在索引中说明，或按模块惯例归档至 `history/`（届时按索引整洁度处理）。
4. Profile 基线与结果按 AGENTS 记录到 `docs/profile/qsynedit/`（如 `qsynedit-token-cache-baseline.md`、`qsynedit-token-cache-result.md`），并更新 `docs/profile/README.md` 索引；原始日志不入库。
5. `NEWS.md`（根目录）当前版本节添加一条英文用户可见改进说明（如长行/大行查看绘制与光标处 token 查询更快；不记录开发中临时引入又修掉的问题），措辞风格先核对 `NEWS.md` 现有条目。
6. 每次 `git commit` 前按 AGENTS 自审门禁通读完整 diff：核对范围、接口兼容、测试覆盖、构建注册（确认未意外新增未登记文件）、行尾与命名风格、lambda `context` 寿命、无密钥/本机配置/构建产物混入。合并到 `master` 或推送前必须获得用户明确授权。

## 12. 外部调研参考索引

- Qt 5.15 `QTextDocument` / `QPlainTextEdit` / `QSyntaxHighlighter` 与 Scintilla 5.7 / Lexilla 5.5.1 机制、源码位置与对比：[qsynedit-token-cache-research.md](../qsynedit-token-cache-research.md)（对应关系见该文第 6 节）。
- 文本存储模型（行模型、gap 流、Piece Tree、Rope/不可变行块树、阈值行内 gap 分析）与主流编辑器选型：[qsynedit-text-storage-model-research.md](../qsynedit-text-storage-model-research.md)。
