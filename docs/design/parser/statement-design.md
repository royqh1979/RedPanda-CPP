# Statement、namespace 与可见性设计

本文统一管理 Statement 类系、StatementModel 所有权、StatementOccurrence、声明/定义来源、失效和可见性。namespace、InlineAlias 与透明性是其中的专题；occurrence 和失效模型适用于所有 Statement，不属于 namespace 专属设计。

## 1. 核心模型

全局具有相同实际 fullName 的命名 namespace 是同一个逻辑实体：

```cpp
namespace N { int a; }
namespace N { int b; }
```

无论在同一文件、不同文件或不同 TU 中重开，都复用同一个 NamespaceStatement，新增 occurrence，并把成员加入同一 children。唯一身份由实际 fullName 确定，而不是由“文件 + 名称”或每次源码出现的位置确定。嵌套 namespace 因实际父实体唯一化而逐层唯一。

匿名 namespace 不参与跨父实体或跨 TU 的全局唯一化。不同匿名 namespace 不得仅因 command 为空而合并。

Statement 的 fullName 和 parentScope 始终保留实际词法路径。`std::__cxx11::basic_string` 不因可见别名而改写为 `std::basic_string`。

## 2. Statement 类系与所有权

AST 采用单继承叶子类系（只实例化叶子类，中间基类默认构造为 protected，统一经 `std::make_shared` 创建）：

```text
AbstractStatement
├── InlineAliasStatement
└── Statement
    ├── DeclaratorStatement
    └── ScopeStatement
        ├── NamespaceStatement
        ├── ClassStatement
        ├── EnumScopeStatement
        ├── FunctionStatement
        └── BodyScopeStatement
```

- `AbstractStatement` 保存公共身份、分类、occurrence（definition、declarations）、`properties`、`declSpecifierProperties`、`familyMask`（祖先 C++ 类系位掩码，uint32_t）以及补全临时字段（计划后续批次移出）。`declSpecifierProperties` 只在此层声明一次，definition 不重复存入 declarations，失效清空后不得用 declaration 回填。`AbstractStatement` 不保存任何补全临时匹配/用量字段：补全过滤匹配区间与排序分数存放在 `CodeCompletionPopup` 局部的值类型区间缓冲与 `SortCandidate` 候选结构中（绘制只按行切片查区间），符号使用次数统一由常驻 `SymbolUsageManager` 按 `fullName` 持有（跨 parse 保留，跨重启经 `symbolusage.json` 持久化）。
- `Statement` 保存 `typeInfo`（inline 值成员）、`value`、`args`、`normalizedArgs`、`templateParameters`、`inheritedDefaultArgumentTexts`（按模板参数下标索引的继承默认实参，类/函数模板共用）、`templateRequiresClause`、`templateKind`、`functionTemplateParameterCount` 与可空指针 `templatePattern`（`PTypeInfo`，仅偏特化/显式特化非空，非特化为 `nullptr`）。
- `DeclaratorStatement`（无新增字段叶子）承载 `Variable`、`LocalVariable`、`Parameter`、`Typedef`、`Alias`、`NamespaceAlias`、`Enum`、`Preprocessor`、`Label`、`Keyword`、`UserCodeSnippet` 及非 AST 遗留 kind（`Unknown`/`GlobalVariable`/`Operator`/`KeywordType`），不使用函数形参 `parameters` 向量和 `children`。纯函数类型 `Typedef`（不带 `*`）在 `typeInfo.derivations` 保留 Function derivation 并设置 `StatementProperty::FunctionType` 属性（不设 `FunctionPointer`）。
- `ScopeStatement` 唯一声明 `children` 与 `usingList`。`ClassStatement` 另存 `baseClasses`/`classKey`；`FunctionStatement`（`Function`/`Constructor`/`Destructor`/`OverloadedOperator`/`LiteralOperator` 共享叶子）另存 `parameters` 向量、`requiresClause`、`noexceptKind`/`noexceptExpression`、`trailingReturnType`、`definitionKind`；`EnumScopeStatement` 承载 `EnumType`/`EnumClassType`；`BodyScopeStatement` 承载 `Block`/`Lambda`；`NamespaceStatement` 承载 `Namespace`。`properties` 中 `Virtual`/`Override`/`PureVirtual` 为虚函数语义标志（规则见 `cppparser-design.md`），`Final` 同时可出现在 `ClassStatement`（类 `final`）与函数 statement（函数 `final`）上；`definitionKind`（`Defaulted`/`Deleted`/`None`）只在 `FunctionStatement` 上，是 deleted/defaulted 的唯一标志来源，不设重复 `StatementProperty` 位。
- `InlineAliasStatement` 保存目标 `target` weak_ptr，不拥有目标，也不继承 `Statement` 的类型、参数、children、模板和基类字段。它使用独立的 `StatementKind::InlineAlias`。
- 已删除零读写的 `friends` 和从不写入的 `lambdaCaptures` 字段。

类型判断与向下转换约定：

- **不提供 downcast helper 函数**（不用 `toStatement` 等包装）。任何 `static_cast<子类*>(p.get())` 之前，控制流上必须已有类型判断支配（`kind`/`switch(kind)`、`familyMask` 位测试、或工厂刚创建的已知类型），判断与 cast 不要求相邻。转换所得裸指针只作当前作用域字段访问视图，身份比较/哈希/树链接一律用 `PStatement`/`AbstractStatement*`。
- **`kind` 判断与 `familyMask` 位判断分工**：语法节点身份、特定 kind 行为语义（`Preprocessor`、`Constructor`/`Destructor`、`Lambda`/`Block`、`Alias`/`Typedef` 等）以及 `isTypeScopeKind`（4 kind）、`isFunction`（3 kind）、`isConstructorOrDestructorKind` 等语义 kind 子集用 `kind` 判断；1 kind 对应 1 叶子类的 `Class`/`Namespace`/`InlineAlias` 直接用 `kind ==` 判断。跨多 kind 共享一个字段层的场景（取任意结构作用域的 `children`/`usingList`、统一处理 5 种可调用参数）使用内联 `bool` 位谓词 `isScopeStatement`/`isFunctionStatement`（只返回 bool，不做 cast）。注意 `isScopeStatement` 集合（11 kind，含函数/块）与 `isTypeScopeKind` 集合（4 kind）不同，不能互相替代。cast 目标类型粒度不得超过前置判断粒度（如 `isScopeStatement` 后只能转 `ScopeStatement*`）。
- `StatementKind` 枚举值与声明顺序冻结（Class Browser 按 `kind` 整数排序），快照测试锁定。现有 `kind` 谓词为 `isTypeScopeKind`、`isCompletionTypeKind`、`isConstructorOrDestructorKind`、`isEnumDeclarationKind`、`isAliasOrTypedefKind`。
- `StatementModel::childrenStatements(s)` 对 `nullptr` 返回全局 map、对 `ScopeStatement` 子类返回其 `children`、对其它非 Scope 节点返回静态空 map 常量引用。

StatementFactory 负责实际 C++ 叶子类型、`familyMask` 与 StatementKind 一致，以及 parentScope、command、fullName 等公共初始化：

- `create(kind, ...)` 对 `Namespace` 调 `createNamespace`、对 `InlineAlias` 调 `createInlineAlias`（target 为空），其余按 `createNormal` 内的 `switch(kind)` 分派到上述对应叶子类（公开 `createX` 返回签名保持 `shared_ptr<Statement>` 兼容，`createNamespace`/`createInlineAlias` 返回各自具体叶子指针）；
- `createInlineAlias()` 创建 InlineAliasStatement 并保存目标 weak_ptr，`familyMask` 由 `createTyped<T>` 统一写 `T::FamilyMask`。

工厂不使用默认参数，不承担失效和可见性逻辑。StatementModel 是唯一所有权中心，但不保存全局扁平 Statement 容器。根 StatementMap 和各 ScopeStatement 的 children 保存强引用，形成唯一 owning scope tree；parentScope 继续保存弱引用以避免循环（真实 parentScope 均为 ScopeStatement）。ParsedFileInfo 使用独立 WeakStatementMap，只承担实际文件索引。StatementModel::count 是计数器，不提供全量 StatementList；确需全模型语义匹配的调用方使用 forEachStatement 递归 visitor，不物化全量列表。

## 3. StatementOccurrence 与失效归属

所有 Statement 使用 StatementOccurrence 保存：

- 实际文件名；
- SourceRange；
- 失效归属 boundaryAncestor；
- DeclSpecifierProperties。

namespace 的每次出现都登记 declaration occurrence；inline 属性保存在 occurrence 中。失效归属为：

```text
boundaryAncestor 非空：boundaryAncestor
否则：fileName
```

declarations 按失效归属建立 QMultiHash，value 保留实际文件、范围和声明属性。

文件失效分两个阶段：

1. 由 FileInfo/include 闭包及本轮旧 FileInfo 快照取得候选，只移除匹配文件的 declarations/definition 和对应弱索引；仍有来源的 Statement 必须保留。
2. 将受影响节点按作用域深度从子到父处理。普通 Statement 只有在 declarations 为空且无 definition 时才删除；namespace 只有在剩余 declarations 为空时才删除壳，并重算导航位置和 inline 属性。

不得先删除父节点再处理后代，否则 owning scope tree 会提前释放仍有其它 occurrence 的 children。显式强制删除整个子树时，count 同时扣除整棵子树。任何路径都不得使用 shared_ptr::use_count() 判断来源，也不得回退为全局 Statement 列表或全模型扫描。

同一头文件被多个边界根包含时，各 occurrence 按归属分别保存；失效一个根不得删除其它根的合法贡献。

ParsedFileInfo 的 scope 索引可以指向共享的唯一 NamespaceStatement。namespace 跳转若只能返回一个位置，应优先选择与当前文件相关的 occurrence。

## 4. InlineAlias 投影

inline/匿名 namespace 的成员在实际 parent 中创建 InlineAliasStatement，表达直接父 namespace 中的可见性：

```text
std
├── __cxx11
│   └── basic_string
└── basic_string（InlineAlias → std::__cxx11::basic_string）
```

创建规则：

- 新增实际 Statement 时创建对应投影；
- 仅合并声明/定义时不重复创建；
- 新增函数重载时新增对应投影；
- replay 未新增 Statement 时不重复创建；
- 已有 namespace 首次获得 inline 标志时，为已有 children 补建投影。

多层 inline 逐层向直接 parent 投影，中间 InlineAlias 直接保存最终实际目标，不形成需要逐次解析的 alias 链。实际父子链无环，不生成 fullName 路径组合。

parent children 使用多值映射，保留函数重载和不同透明分支中的同名实体；查询与补全按目标身份和签名去重。

## 5. 直接 children 与 InlineAlias 可见性

StatementModel 不维护 namespace 专用的 fullName 索引，也不对重开 namespace 做透明分支 DFS。命名 namespace 已经按实际 fullName 合并，inline/匿名可见性由 InlineAlias 表达，因此不需要另一套平行索引。

NamespaceStatement 保留实际父子关系和实际 fullName。inline 属性根据剩余 declaration occurrences 重算；InlineAlias 只负责把实际成员投影到直接父 namespace。

例如 `regular` 内的 inline `abi` 通过 `regular::value` 形式的投影只对 `regular` 可见，不会使普通 `regular` 对 `outer` 透明。`std::chrono::_V2` 与顶层 `std::_V2` 也保持不同的实际父子关系。

文件失效时删除对应 occurrences 和 InlineAlias；没有额外的透明索引或父键关联需要维护。

## 6. 查找、补全与视图

名称查找沿实际 children 和 InlineAlias 目标进行：

- 普通子节点直接匹配名称段；
- InlineAlias 通过 weak_ptr 解析实际目标；
- 同一级存在多个合法候选时保留并遍历，按目标身份去重；
- class/enum 成员和基类图遍历沿用各自规则；
- 查询目标为 namespace 时必须得到实际 NamespaceStatement，不能把普通成员或 Alias 冒充 namespace。

`findNamespace()` 通过同一 Resolver 查找实际 NamespaceStatement。现有列表 API 是调用方兼容形式，不代表同一 fullName 应有多个逻辑实体。`includeInline` 在当前实现中没有作用，不再作为透明索引开关使用；是否删除该参数作为独立接口清理处理。

成员枚举区分语义查询和 UI 直接子节点：

- CppTypeResolver 的语义查询解析 InlineAlias 并处理继承；
- CppParser::membersOfStatement() 面向 UI，只返回直接 children；InlineAlias 自身没有 children；
- class 补全通过 resolveMembersOfClass() 处理继承成员和访问域；
- namespace 补全读取直接 children，并解析 InlineAlias。

树形视图可以同时显示实际声明和投影。using/typedef 引用在查询、Hint、goto 和 Rename 中保留当前 Alias Statement，不因这些用途主动替换为目标；只有该 Alias 需要作为后续成员访问或调用的前缀时才解析实际目标。function tips 和类型求值可以消费目标及绑定信息，但不得覆盖引用身份。C++ 同名直接 typedef/using 作为实际 Class/Enum 的重新声明，不适用独立 Alias 身份；C 的 tag 与普通 typedef 始终分开。Class Browser 直接显示唯一实体及实际类型的直接 children，不为 Alias 伪造 children，也不需要为重开 namespace 创建 dummy Statement；Block/Lambda 的 DummyStatement 与此无关。

## 7. 声明与定义合并

唯一 namespace parent 使 StatementBuilder 能在 children 中查找 merge 候选：

- class 前置声明与定义合并；
- 函数声明与定义按规范化参数签名合并；
- extern 变量声明与定义合并；
- 函数重载保留全部候选；
- 模板主声明、偏特化和显式特化按各自规则区分；
- 不同匿名 namespace 不合并；
- 多份声明保留各自的失效来源。

InlineAlias 指向稳定的实际 Statement，后续定义合并不改变目标身份。

## 8. 验收矩阵

### 唯一实体与来源

- 同文件、不同文件和不同边界根重开命名 namespace；
- 多层 `namespace A::B::C`；
- occurrence 的实际文件、归属和范围；
- 删除一个来源后其它成员和位置保留；
- 最后一个来源删除后空壳消失；
- 同一头文件被多个根包含及 replay。

### inline 与透明性

- 单层和多层 inline 的类型、变量、函数及嵌套 namespace；
- 外层 inline + 中间普通 + 内层 inline；
- late inline、相反解析顺序和部分失效；
- 匿名及嵌套匿名 namespace；
- 重复构建和 replay 不产生重复投影；
- 同名函数重载不丢失；
- `std::chrono::_V2` 不提升普通 chrono，顶层 `std::_V2` 保持合法可见。

### 合并与 IDE 查询

- class 前置声明/定义、函数多声明/定义/重载和 extern 变量；
- 模板主声明、偏特化和显式特化；
- declaration 或 definition 单独失效后的目标完整性；
- 普通和 inline 路径的 findStatement/findStatementOf/findNamespace；
- 补全、导航、Parser Hint、function tips 和 Class Browser；
- 标准库完整解析、稳定重扫、根切换和失效不重复。

调试中形成的有效场景必须保留为正式断言，同时检查中间作用域、目标身份和位置，而不只检查最终结果。
