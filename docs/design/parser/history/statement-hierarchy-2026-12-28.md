# Statement 类系与 `familyMask` 内存布局重构方案

状态：第一批（10 类单继承叶子类系、`familyMask`、字段下沉、`templatePattern` 指针化、删除 downcast helper 与死字段）已于 **2026-12-28** 实施、验收并合入 master（合并提交 `fa4bdf00`）；第二批（补全临时字段移出 AST、`usageCount` 持久计数死分支修复、补全过滤排序局部值结构优化）已于 **2026-12-28** 实施并通过全部验收门禁（实测摘要见 §6 第二批实测结果摘要）。第三批中的 range-for 变量 `kind` 统一（改用 `kind=Variable` + `scope=Local`，与经典局部变量一致）已于 **2026-12-28** 单独实施；第三批其余 `getKindOfStatement` 命名与残留 `kind` 组合判断整理尚未实施，仅保留计划备查。

## 1. 目标与硬约束

目标：

- 降低 AST `Statement` 节点的常驻内存占用（当前 `<bits/stdc++.h>` 61,231 个模型节点，`Statement` `sizeof` 为 432B），消除无用字段在大量节点上的空背开销；
- 让 AST 节点的 C++ 动态类型、可访问字段集合与其用途一致，类型判断与指针转换直白、零 RTTI、零多余 `shared_ptr` 原子计数；
- 用对象上的祖先类系位掩码 `familyMask` 支撑廉价的类型判断：判断做成返回 `bool` 的内联谓词，cast 由调用点直接 `static_cast`，不套 downcast 包装函数。

硬约束（已与用户确认）：

1. **只用单继承**，不用多继承（避免跨分支转换的指针偏移与多次 `dynamic_cast` 开销、vptr 膨胀）。
2. **不用 `unique_ptr` 附属袋/扩展包**（避免多一次独立 `new` 堆块、CRT 堆头与碎片、二级指针跳转）。所有下沉字段都是所属类的 inline 成员，对象通过一次 `std::make_shared<叶子类>` 连续分配。
3. **只实例化叶子类，一律使用 `std::make_shared`**：
   - 中间基类（`AbstractStatement`、`Statement`、`ScopeStatement`）默认构造函数设为 `protected`，叶子类保持公开默认构造。
   - 已用本机 MinGW GCC 实测：`std::make_shared<Leaf>()` 在基类构造 `protected` 时正常编译通过（含无新增字段的叶子类），`std::make_shared<Base>()` 在编译期直接报错。
   - 工厂是唯一生产/测试 AST 创建入口；已全仓 grep 确认除 `StatementFactory::createTyped` 外无 `make_shared<Statement>` 或直接栈构造 `Statement`/`NamespaceStatement` 的代码。
4. **基类字段只声明一次，不跨分支重复定义同名字段**（解决当前 `children`/`usingList`/`declSpecifierProperties` 在 `Statement` 与 `NamespaceStatement` 中重复声明的问题）。
5. **`familyMask`（`uint32_t`）记录对象的 C++ 祖先类系，每个类独占一个 bit**：
   - 类系中**每一个类**（含 `AbstractStatement` 根、两个中间基类 `Statement`/`ScopeStatement` 和全部 7 个叶子类，共 10 个类）都在自身类体内声明自己独占的单 bit 常量 `FamilyBit` 和 `FamilyMask = Base::FamilyMask | FamilyBit`，**不允许继承父类 `FamilyBit` 而不重声明**；
   - 工厂 `createTyped<T>` 统一写 `statement->familyMask = T::FamilyMask`，由实例化的 C++ 类型决定 mask，绝不手工维护 `kind → mask` 表；
   - 成员声明顺序上，`familyMask` 紧跟在 `accessibility` 之后插入（落入偏移 44–48 的既有 4B 对齐空洞），`declSpecifierProperties` 紧跟在 `properties` 之后插入（落入偏移 100–104 的既有 4B 对齐空洞），**其余成员保持原有相对声明顺序不变**。已用编译器汇编常量实测验证此顺序下 `sizeof(AbstractStatement)` 保持 **136B**（若把两者相邻声明会变成 144B）。实施时加 `static_assert(sizeof(AbstractStatement) == 136)`（第一批补全字段尚未移出前）锁定。
6. **删除所有 downcast helper 函数，downcast 前必须先判类型（判断与 cast 不必相邻）**：
   - **删除 Step 1 的 `toStatement`/`toNamespaceStatement`/`toInlineAliasStatement`**，也**不引入 `statementAs<T>`** 或任何“内部判类型再返回 cast 后指针”的函数。理由是调用点本来就已经判了类型（`kind`/`familyMask`/上下文分支），helper 里再判一遍纯属重复检查，还常附带 RTTI 或 `shared_ptr` 原子计数。
   - **类型判断 helper 只返回 `bool`、绝不返回转换后的指针**：跨多 `kind` 的共享 C++ 字段层用内部做 `familyMask` bit 测试的内联谓词（仅 `isScopeStatement`/`isFunctionStatement` 两个，见 §4.2 与硬约束 8）；其余类型判断直接用 `kind`/`switch(kind)` 判断，不强套 bit。
   - **任何 `static_cast<Derived*>(s.get())` 之前，到达该 cast 的所有控制流路径必须已被类型判断支配**（`kind` 判断、`switch(kind)` case、`familyMask` bit 测试、§4.2 内联谓词、或工厂内 `createTyped<T>` 刚创建的已知类型）；**判断与 cast 不要求紧挨着**，例如函数入口 `if (kind == Namespace) return ...` 后第 20 行直接 `static_cast<Statement*>` 完全合规。
   - `src` 中不再保留 RTTI `dynamic_pointer_cast`（目前 `src` 内 RTTI `dynamic_pointer_cast` 只存在于即将删除的 3 个 Step 1 helper 内部）。测试里原有的 `dynamic_pointer_cast` 不强制全量重写（见 §4.3）。
   - 转换所得裸指针仅作当前作用域内的字段访问视图，寿命由原 `PStatement` 保证；不得把裸指针存进比原 `PStatement` 长寿的容器或成员变量。对象身份标识、哈希键、树链接统一用 `PStatement`/`AbstractStatement*`。
7. **`StatementKind` 枚举成员、声明顺序、整数值完全冻结**：Class Browser 排序直接比较 `statement->kind`（`classbrowser.cpp` 排序比较器 `kind < kind`）并拼接 `(int)kind` 到排序键。非 AST 的遗留枚举值（`GlobalVariable`/`Unknown`/`Operator`/`KeywordType`）原地保留并加注释。
8. **`kind` 判断与 `familyMask` bit 判断各管各的层，不强行用 bit 替换 `kind`**：
   - **用 `kind`（含 `isTypeScopeKind` 等 `StatementKind` 谓词）的场合**：判断的是**语法节点身份或行为语义**——如 `Preprocessor` 宏专属逻辑、`Constructor` 与 `Destructor` 的不同特殊成员规则、`Block` 与 `Lambda`、`Alias`/`Typedef`/`NamespaceAlias`/`Parameter`/`Variable` 的区分（这些 kind 共享同一个 C++ 叶子类，bit 根本区分不开）；Class Browser 排序、图标、颜色映射；以及 `isTypeScopeKind`（4 个 kind，窄于 `ScopeStatement` 的 11 个 kind）、`isFunction`（3 个 kind，窄于 `FunctionStatement` 的 5 个 kind）、`isConstructorOrDestructorKind`（2 个 kind）这类按语义划定的 `kind` 子集（用 `CM_Scope`/`CM_Function` bit 替代会把不相关的 kind 包进来，直接改错逻辑）。
   - **`kind` 判断已支配后续分支时，直接 `static_cast` 到该分支对应的 C++ 类字段，不补 bit 判断**：工厂已锁定 `kind` → 叶子类映射（见 §4.1），例如 `if (kind == StatementKind::Class)` 分支里直接 `static_cast<ClassStatement *>(s.get())`，或 `if (kind == StatementKind::Constructor)` 分支里直接 `static_cast<FunctionStatement *>(s.get())`，本来就是确定类型，无需再判一次 bit。
   - **用 `familyMask` bit（及 §4.2 两个家族谓词）的场合**：判断的是**“对象是否属于某个跨多 `kind` 共享的 C++ 字段层”**，而不关心具体是哪一种 `kind`——典型是取任意结构作用域（含 `Namespace`/`Class`/`Function`/`Block` 等 11 个 kind）的 `children`/`usingList`（用 `CM_Scope` 位或 `isScopeStatement`），或统一处理 5 种可调用 kind 的 `parameters`/`noexcept*`/`requiresClause` 等（用 `CM_Function` 位或 `isFunctionStatement`），避免写一长串 `kind` OR 链。
   - **1 个 `kind` 对应 1 个叶子类的（`Class`/`Namespace`/`InlineAlias`）直接用 `kind ==` 判断**，不设 `isClassStatement`/`isNamespaceStatement`/`isInlineAliasStatement` 包装（`kind == StatementKind::Class` 比包装更短更直白，且工厂保证该 kind 产物就是对应叶子类）。
9. 除用户已明确确认的两项修正外，所有公开查询、导航、补全排序、持久行为保持不变：
   - 确认修正 A：删除 `lambdaCaptures` 死字段及其补全恒空分支（解析从不写入，删除前后运行结果完全等价）。
   - 确认修正 B（后续补全批次）：修复 `usageCount == -1` 死分支，使 `usageCount` 真正使用 `SymbolUsageManager` 持久统计且选中递增不覆盖历史值。

## 2. 实测依据（方案取舍的数据基础）

环境：Qt 5.15 Release、GCC 15.3/libstdc++（`E:/workspaces/contributes/mingw/mingw64-15.3`，解析配置复用测试的 `configureStandardLibraryParser`，`-std=c++17`），解析 `#include <bits/stdc++.h>` 后释放 Session 测量持久 AST。`statementList().count()` 为 **61,231**；用显式栈/去重遍历全部 `children` 去重后恰好也是 **61,231**（树覆盖完整无遗漏）。尺寸与偏移同时用同一构建的编译参数汇编常量实测核对。

### 2.1 当前布局实测

- `sizeof(AbstractStatement)` = 136B，`sizeof(Statement)` = 432B，`sizeof(NamespaceStatement)` = 160B，`sizeof(InlineAliasStatement)` = 152B。
- `AbstractStatement` 精确偏移（实测）：`parentScope` 8、`command` 24、`kind` 32、`scope` 36、`accessibility` 40、`definition` 48（40B）、`fullName` 88、`properties` 96、`declarations` 104、`usageCount` 112、`matchPosTotal` 116、`matchPositions` 128。三处 4B 空洞分别在 **44–48**、**100–104**、**124–128**。
- `TypeInfo` = 72B，`PTypeInfo`（`std::shared_ptr<TypeInfo>`）= **16B**（对象指针 + 控制块指针），`ParameterInfo` = 56B，`TemplateParameterInfo` = 40B，`TemplateArgument` = 32B，`StatementOccurrence` = 40B。

### 2.2 全树实测各 `kind` 数量与关键字段非空数（61,231 节点精确遍历）

| `kind` | 数量 | `parameters` 非空 | `normalizedArgs` 非空 | `definitionKind != None` | `typeInfo.derivations` 含 Function |
| --- | --- | --- | --- | --- | --- |
| `Parameter` | 17,096 | 0 | 0 | 0 | 47 |
| `LocalVariable` | 9,212 | 0 | 0 | 0 | 0 |
| `Function` | 8,297 | 6,438 | 8,297 | 20 | 1 |
| `Variable` | 7,671 | **12** | **19** | **0** | 19 |
| `Preprocessor` | 3,999 | 0 | 0 | 0 | 0 |
| `Block` | 2,981 | 0 | 0 | 0 | 0 |
| `Typedef` | 2,303 | **12** | **15** | **0** | 14 |
| `Class` | 2,078 | 0 | 0 | 0 | 0 |
| `Alias` | 1,866 | 0 | 0 | 0 | 9 |
| `Constructor` | 1,828 | 1,484 | 1,828 | 429 | 0 |
| `OverloadedOperator` | 2,475 | 2,263 | 2,475 | 276 | 0 |
| `Enum`（枚举值） | 703 | 0 | 0 | 0 | 0 |
| `Destructor` | 262 | 0 | 262 | 65 | 0 |
| `InlineAlias` | 240 | 0 | 0 | 0 | 0 |
| `EnumType` / `EnumClassType` | 89 / 21 | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 |
| `Lambda` | 32 | 0 | 0 | 0 | 0 |
| `LiteralOperator` | 26 | 20 | 26 | 0 | 0 |
| `Namespace` | **42**（同名命名空间跨头文件合并，节点极少） | 0 | 0 | 0 | 0 |
| `NamespaceAlias` | 10 | 0 | 0 | 0 | 0 |

补充非空说明（结合既有字段审计）：`Preprocessor` 主要用 `value`（宏体）/`args`（宏形参）；`Variable`/`LocalVariable`/`Parameter` 用 `typeInfo`/`value`/`command`/`definition`；`Alias` 用 `typeInfo`/`value`/`templateKind`（别名模板）；`Class` 用 `baseClasses`/`templateKind`/`templateParameters`/`templatePattern`/`children`；`Block`/`Lambda` 用 `children`/`declarations`/`DummyStatement`。

**这张实测表对字段下沉的直接结论**：
- `definitionKind` 非空的 790 个节点 **100% 落在 5 种可调用 kind**（Ctor 429、OverloadedOperator 276、Dtor 65、Function 20）→ 放 `FunctionStatement` 无遗漏。
- `parameters` 向量非空在 5 种可调用 kind 上有 10,205 个；非可调用 kind 上只有 **24 个**（`Typedef` 12、`Variable` 12）。`normalizedArgs` 非空在非可调用 kind 上只有 **34 个**（`Typedef` 15、`Variable` 19）。
  - 产生原因：builder `createStatement`（`cppstatementbuilder.cpp:983–1029`）用 `isFunction(declarator)`（判断 `declarator.derivations.first().kind == Function`）分流——函数类型 typedef（如 `typedef void F(int)`）会进入该分支写 `parameters`/`normalizedArgs`；函数指针 `Variable`/`Typedef` 在非函数分支 `:1013–1025` 也写这两个字段。
  - 读取方核查：`src` 里读 `parameters` 的 `statementFunctionParameters`/`statementHasParameters` 唯一调用方分别是 `editor.cpp:4406`（函数提示，数据来自 `getListOfFunctions`）和 `editor.cpp:3723`（前面已判 `kind == Function || ctor/dtor`），均不作用于 `Typedef`/`Variable`；`functionAcceptsArgumentCount`（`cpptyperesolver.cpp:1649`）只在函数候选重载匹配路径调用（`:1692`、`:1769`）；`normalizedArgs` 在 `cpprefactor.cpp:515` 受 `hasCallableSignature`（`Function` 或 ctor/dtor）保护，`statementmodel.cpp:283` 只是 Debug `dump` 输出。
  - 因此把 `parameters`/`normalizedArgs` 归 `FunctionStatement` 并取消非可调用节点的字段写入是可接受的收敛；**第一批回归测试必须覆盖函数类型 typedef 与函数指针变量/typedef 的解析、类型解析和调用检查**（见 §4.3 与风险节）。
- `Namespace` 合并后只有 **42 个节点**，因此 `NamespaceStatement` 从 160B 涨到 288B 的总增量仅 `42 × 128B ≈ 5.4 KB`，完全可以忽略。

### 2.3 死字段、补全字段与 Step 1 helper 使用现状

- `friends`：全仓零读零写，纯死字段（8B）。
- `lambdaCaptures`：解析代码从不写入，所有 kind 恒为空；补全弹窗 `Lambda` 分支（`codecompletionpopup.cpp:720–735`）恒读空集（死分支）。删除后同步删除该分支，行为等价。
- `usageCount`/`match*` 6 字段占 `AbstractStatement` 偏移 112–136 区域（24B），100% 为补全弹窗临时数据（第二批移出）。
- `usageCount` 现状 bug 已核实：工厂初始化 `usageCount = 0`（`parserutils.h:445`），`codecompletionpopup.cpp:561` 的 `statement->usageCount == -1` 分支恒不执行；`editor.cpp:3677–3678` 对共享 AST 节点 `usageCount += 1`（0→1）再 emit `symbolChoosed`，`symbolusagemanager.cpp:111` `updateUsage` 把持久计数直接覆盖为 1。
- Step 1 的 3 个 downcast helper 当前在 `src` 的使用次数：`toStatement` 187 处、`toNamespaceStatement` 16 处、`toInlineAliasStatement` 18 处（合计约 **221 处**调用点）；测试里只有 12 处（全在 `test_cppstatementbuilder.cpp` 的 `test_statement_kind_cast_and_predicates` 槽中），测试另有 318 处直接 `dynamic_pointer_cast<Statement>`（不使用 helper）。
- `toStatement` 现状语义是“`kind != Namespace && kind != InlineAlias` 的非空节点返回 `shared_ptr<Statement>`”。删除它时不是机械地把 `toStatement(x)` 换成某个转换函数，而是按调用点上下文改成**类型判断（`kind` 或 §4.2 bit 谓词）+ 直接 `static_cast`**（迁移细则见 §3.3）。
- `StatementModel::childrenStatements` 现状对非 `Namespace` 一律 `toStatement(statement)->children`，对 `InlineAlias` 输入返回 `nullptr` 后解引用（探针实测段错误退出码 139）。第一批顺带使 `childrenStatements` 对非 `ScopeStatement` 安全返回空 map（消除该崩溃点）。

### 2.4 `kind` 顺序冻结验证

- `classbrowser.cpp`：`sortType` 排序比较器直接 `node1->statement->kind < node2->statement->kind`；显示排序键包含 `(int)statement->kind`。
- 因此 `StatementKind` 枚举值顺序与整数数值作为外部排序契约冻结，由快照测试锁定。

## 3. 目标类系与字段归属（单继承 + `protected` 中间基类）

### 3.1 继承树（共 10 个类：1 根 + `Statement`/`ScopeStatement` 2 个中间基类 + `DeclaratorStatement` 与 5 个作用域叶子 + `InlineAliasStatement` 共 7 个叶子）

```text
AbstractStatement (中间根基类; ctor protected; FamilyBit = CM_Abstract; sizeof 实测预算 136B)
│  保留原字段及顺序: parentScope, command, kind, scope, accessibility,
│    [familyMask(uint32_t) 插在 accessibility 后, 落偏移 44 空洞],
│    definition, fullName, properties,
│    [declSpecifierProperties(QFlags, 由 Statement/Namespace 重复字段上提合并) 插在 properties 后, 落偏移 100 空洞],
│    declarations
│  本批暂未移出（第二批处理）: usageCount 与 5 个 match* 字段
│  明确不含: children, typeInfo, value, args, parameters, baseClasses 等下层字段
│
├── InlineAliasStatement (叶子, FamilyBit = CM_InlineAlias)   // kind = InlineAlias；原类名保留
│     字段: target(weak_ptr<AbstractStatement>)              → sizeof 实测 152B（不变）
│
└── Statement (中间基类; ctor protected; FamilyBit = CM_Statement; sizeof 实测 280B)
      │  字段(在此层只声明一次):
      │    typeInfo(TypeInfo 72B inline 值成员),
      │    value(QString 8B), args(QString 8B), normalizedArgs(QString 8B, 与 args 同层保留),
      │    templateParameters(QVector<TemplateParameterInfo> 8B),
      │    inheritedDefaultArgumentTexts(QVector<QString> 8B, 按模板参数下标索引，类模板/函数模板共用),
      │    templatePattern(PTypeInfo = shared_ptr<TypeInfo> 16B，可空，替代原 72B 值成员),
      │    templateRequiresClause(QString 8B, 类/函数/别名等任意模板的 requires 子句),
      │    templateKind(4B), functionTemplateParameterCount(4B)
      │  [无 children、usingList、parameters 向量、requiresClause、
      │    noexcept*、trailingReturnType、baseClasses、classKey、definitionKind]
      │
      ├── DeclaratorStatement (叶子, 无新增字段; FamilyBit = CM_Declarator)  → sizeof 实测 280B（原 432B，省 152B）
      │     // 共享叶子: Variable, LocalVariable, Parameter, Typedef, Alias, NamespaceAlias, Enum,
      │     // 以及 Preprocessor, Label, Keyword, UserCodeSnippet 和 4 个非 AST 遗留 kind（映射见 §4.1）
      │     // 全部 C++ 继承自 Statement，含 value/args/typeInfo，宏与补全假项可直接读这些字段
      │
      └── ScopeStatement (中间基类; ctor protected; FamilyBit = CM_Scope; sizeof 实测 296B)
            │  字段(全类系只声明这一份): children(StatementMap 8B), usingList(QSet<QString> 8B)
            │
            ├── NamespaceStatement (叶子, 沿用原名, FamilyBit = CM_Namespace) → sizeof 实测 296B
            │     // kind = Namespace；共 42 个实例，尺寸微涨可忽略
            ├── ClassStatement (叶子, FamilyBit = CM_Class)                   → sizeof 实测 312B（原 432B）
            │     新增: baseClasses(QStringList 8B), classKey(ClassKey 4B)
            ├── EnumScopeStatement (叶子, FamilyBit = CM_EnumScope)           → sizeof 实测 296B（原 432B）
            │     // 共享叶子: EnumType, EnumClassType；无新增字段
            ├── FunctionStatement (叶子, FamilyBit = CM_Function)             → sizeof 实测 336B（原 432B，省 96B）
            │     新增可调用专属 inline 字段:
            │       parameters(QVector<ParameterInfo> 8B),
            │       noexceptExpression(QString 8B),
            │       requiresClause(QString 8B), trailingReturnType(QString 8B),
            │       noexceptKind(NoexceptKind 4B), definitionKind(DeclaratorDefinitionKind 4B)
            └── BodyScopeStatement (叶子, FamilyBit = CM_BodyScope)           → sizeof 实测 288B（原 432B，省 144B）
                  // 共享叶子: Block, Lambda；无新增字段
```

关键取舍说明：

- **为什么 `Macro`/`Label`/`Keyword`/`UserCodeSnippet` 也用 `DeclaratorStatement`**：它们都需要 `value`/`args`（`Statement` 层字段）。共用零新增字段的 `DeclaratorStatement` 后，宏与 snippet 节点仍是 `Statement` 子类，不需要额外类，调用点只需先判类型再 `static_cast<Statement*>` 或直接读已知字段。
- **`templateRequiresClause` 放在 `Statement` 而非 `FunctionStatement`**：`CppTypeResolver::constraintsSatisfied`（`cpptyperesolver.cpp:4692–4711`）对任意非 `Namespace`/`InlineAlias` 语句读取它（含 C++20 受约束**类模板**），builder `cppstatementbuilder.cpp:501, 599–600, 960` 也按通用模板声明处理。放 `FunctionStatement` 会漏掉类模板约束。
- **`inheritedDefaultArgumentTexts` 放在 `Statement`**：builder（`cppstatementbuilder.cpp:552–598`）与全部 4 处 resolver 读取点（`cpptyperesolver.cpp:1851, 3535, 3973, 7488`）均按 **`templateParameters` 下标**索引，且 `:3535`、`:3973` 读取的是**类模板**主模板声明。必须与 `templateParameters` 同层。
- **`definitionKind` 放在 `FunctionStatement`**：实测非空 100% 在可调用 kind；读取点也全在函数/构造/析构候选上下文。builder 原 `cppstatementbuilder.cpp:979` 的非条件写入改为对 `familyMask & CM_Function` 为真的节点写入。
- **净内存收益估算（按 §2.2 精确节点数与最终实测 `sizeof` 差值，最终以 A/B 进程实测为准）：
  - `DeclaratorStatement` 承载的全部 kind 合计 **42,860 个** × 省 152B ≈ **6.21 MB**；
  - `FunctionStatement` 5 种 kind 合计 **12,888 个** × 省 96B ≈ **1.24 MB**；
  - `ClassStatement` 2,078 个 × 省 120B ≈ **0.24 MB**；
  - `BodyScopeStatement` 与 `EnumScopeStatement` 合计 3,123 个 × 省 136B ≈ **0.40 MB**。
  - 对象负载毛省约 **8.09 MB**；扣除 `Namespace` 增量（约 5.4 KB）与约 905 个非空 `templatePattern` 的 `make_shared<TypeInfo>` 小块（约 0.1 MB），预期对象负载净省约 **7.9 MB** 量级。

### 3.2 全部现有字段归属核对表（`Statement` 23 个 + `NamespaceStatement` 3 个，无遗漏）

| 原字段 | 新归属层 | 备注与必要迁移 |
| --- | --- | --- |
| `typeInfo` | `Statement` | 保持 72B inline 值成员不变 |
| `args` | `Statement` | 宏形参、函数形参文本、typedef/变量后缀共用 |
| `value` | `Statement` | 宏体、变量初值文本、snippet 文本等共用 |
| `templateParameters` | `Statement` | 不变 |
| `inheritedDefaultArgumentTexts` | `Statement` | 类/函数模板共用，位置层级不变 |
| `templateKind` | `Statement` | 不变 |
| `functionTemplateParameterCount` | `Statement` | 不变 |
| `templateRequiresClause` | `Statement` | 类/函数/别名模板约束共用，resolver 读取无需改（只需保证 cast 目标类型是 `Statement*` 而非过窄叶子） |
| `templatePattern` | `Statement`（类型改为 `PTypeInfo`，16B） | builder `cppstatementbuilder.cpp:963` 仅在偏特化/显式特化分支执行，改为 `std::make_shared<TypeInfo>(declarator.templatePattern)`；resolver `cpptyperesolver.cpp:3000` 改为 `const TypeInfo &pattern = st->templatePattern ? *st->templatePattern : 空常量TypeInfo;`（空常量用函数内 `static const TypeInfo`），`:3635` 改为 `st->templatePattern ? *st->templatePattern : TypeInfo{}` |
| `declSpecifierProperties` | `AbstractStatement`（上提合并） | `Statement` 与 `NamespaceStatement` 删除各自重复声明；所有原 `normal->declSpecifierProperties` 或 `nameSpace->declSpecifierProperties` 可直接经 `s->declSpecifierProperties` 访问（简化三目） |
| `children` | `ScopeStatement` | 先判 `isScopeStatement(s)`（或已知 Scope 上下文）再 `static_cast<ScopeStatement*>(s.get())->children`；只读遍历 `children` 的循环可用 `childrenStatements(s)` 或直接判位遍历 |
| `usingList` | `ScopeStatement` | 同上；`codecompletionpopup.cpp:708`、`cppexpressionevaluator.cpp:1066, 1091` 等先判位再 `static_cast` |
| `baseClasses`、`classKey` | `ClassStatement` | builder `cppstatementbuilder.cpp:958`（`classKey`）与 `:980`（`baseClasses`）原为非 `Namespace` 无条件写入，改为 `kind == StatementKind::Class` 时经 `static_cast<ClassStatement*>` 写入（非 `Class` 原本也只有空 `baseClasses`/默认 `classKey`，无副作用差异）；读取点用 `kind == Class` 或类上下文判断后直接 `static_cast` |
| `parameters` | `FunctionStatement` | 读取点若已处 `Function`/Ctor 等单一或语义 `kind` 分支则直接 `static_cast`；跨 5 种可调用统一读形参处可用 `isFunctionStatement` 判断后 `static_cast`；builder 非函数分支 `:1017` 与函数类型 typedef 的写入取消（见风险节回归要求） |
| `normalizedArgs` | `Statement`（与 `args` 同层保留，8B） | **实施修正**：原拟放 `FunctionStatement`，但现有测试 `test_cppstatementbuilder.cpp` 明确断言函数指针变量 `pf`（`kind=Variable`）的 `normalizedArgs == "(char)"`，属既有合法契约；按“不丢弃合法测试场景”原则放回 `Statement`（在 `args` 后声明，实测 `sizeof(Statement)` 因此为 280B 而非 272B），builder 各分支写入逻辑原样保留，访问写法不变 |
| `noexceptKind`、`noexceptExpression`、`requiresClause`、`trailingReturnType` | `FunctionStatement` | builder 原本在 `isFunction(declarator)` 分支写入，改为 `familyMask & CM_Function` 分支写入（注意函数类型 `Typedef` 原本也进 `isFunction` 分支写这几个字段——实测函数类型 `Typedef` 的 `typeInfo.derivations` 含 Function 的有 14 个，需要保证它们的 `typeInfo` 处理行为不变！见下方专项说明）；`constraintsSatisfied`（`cpptyperesolver.cpp:4707`）对 `requiresClause` 先判 `isFunctionStatement` 再读（非 `Function` 原本恒空） |
| `definitionKind` | `FunctionStatement` | 读取点先判可调用类型再 `static_cast`；builder `:979` 改为 `familyMask & CM_Function` 时写入 |
| `friends` | **删除** | 零读零写 |
| `lambdaCaptures` | **删除** | 从不写值；同步删除 `codecompletionpopup.cpp:719–735` 恒空分支（删除前后输出等价） |

`NamespaceStatement` 原有 3 个字段去向：`declSpecifierProperties` 上提 `AbstractStatement`，`children` 与 `usingList` 继承 `ScopeStatement` 唯一声明。

**builder `createStatement` 非 `Function` 分支与 `isFunction(declarator)` 的边界（重点保护项）**：
原代码 `if (isFunction(declarator))` 对函数类型 `typedef void F(int)`（kind = `Typedef`）也可能为真，分支内除了写 `parameters`/`normalizedArgs`/`requiresClause` 等，还在 `:989` 执行了 `normalStatement->typeInfo.derivations.removeFirst()`（`typeInfo` 在 `Statement` 层，`Typedef` 必须保留这一 `typeInfo` 处理！）。
- 迁移时**不能**把整个 `if (isFunction(declarator))` 分支一刀切改成只进 `FunctionStatement` 对象：
  - `typeInfo` 的 `removeFirst()` 和 `qualifiedName`/`qualifiedNameText` 调整等 `Statement` 层字段处理保持原有触发条件（`isFunction(declarator)` 条件不变），对 `Typedef` 行为完全不变；
  - 只有写 `FunctionStatement` 专属字段（`parameters`/`normalizedArgs`/`requiresClause`/`noexcept*`/`trailingReturnType`）和 `definitionKind` 的部分包在 `if (statement->familyMask & CM_Function)` 内对 `static_cast<FunctionStatement*>(statement.get())` 赋值（或先判断一次 `FunctionStatement *fn = (statement->familyMask & CM_Function) ? static_cast<FunctionStatement*>(statement.get()) : nullptr;` 复用——局部普通指针三元转换不是 helper 函数）；
  - 非函数分支 `:1013–1029` 的 `args` 后缀拼接（`Statement` 字段）和 `FunctionPointer`/`Variadic` properties 标志**原样保留**，只去掉往 `normalStatement->parameters` 与 `normalStatement->normalizedArgs` 的累加写入。

### 3.3 去掉 `to...` 后的调用点迁移细则（最小 diff 且不改变原语义）

`src` 中约 221 处 `to...` 调用点按原代码实际语义分四类处理（不引入任何新的转换 helper）：

1. **上下文已经判过类型的情况——直接 `static_cast`，不补任何多余判断**：
   - 例如 builder `createStatement` 在 `:944` 已 `if (kind == StatementKind::Namespace) { ... return statement; }` 提前返回，后面 `:957` 直接写 `auto *normalStatement = static_cast<Statement *>(statement.get());`（此处 `kind != Namespace` 且非 `InlineAlias`，factory 保证对象继承 `Statement`，判断与 cast 隔了十几行但控制流支配关系明确）。
   - `switch (s->kind)` 的 `case StatementKind::Class:` 分支里直接 `static_cast<ClassStatement *>(s.get())`。
   - 循环前或外层已确认 `kind` 的函数参数，函数体内所有用到的地方直接 `static_cast`，**禁止**在每次访问前再写一遍 `if` 或调判断函数。
2. **原来写 `auto normal = toStatement(x); if (!normal) return/continue;` 的通用防护模式**：
   - 若后续只用 `Statement` 层字段（`typeInfo`/`value`/`args`/`template*` 等），为保持与原 `toStatement`（排除 `Namespace`/`InlineAlias`）严格一致，用 **`kind` 判断**做前置支配：
     ```cpp
     if (!x || x->kind == StatementKind::Namespace || x->kind == StatementKind::InlineAlias)
         return ...;
     auto *normal = static_cast<Statement *>(x.get());
     ```
     下方原有 `normal->typeInfo` 等访问行基本不动，且 `normal` 从 `shared_ptr` 变为裸指针，`x->...` 的 `shared_ptr` 拷贝也省了。
   - 若后续要读下沉字段：优先用**原有或语义需要的 `kind` 判断**（例如只处理函数的循环就用 `if (x->kind != StatementKind::Function) continue;` 然后 `static_cast<FunctionStatement *>(x.get())`——`kind == Function` 已由工厂映射保证对象是 `FunctionStatement`，不用再判 bit）；只有当代码本来就要对 **5 种可调用全部一视同仁**、原先没有单一 `kind` 判断时，才用 `isFunctionStatement(x)` 位谓词做这一次判断：
     ```cpp
     if (!isFunctionStatement(x))
         return ...;
     auto *fn = static_cast<FunctionStatement *>(x.get());
     ```
     下方原有 `fn->parameters` 等访问直接改局部变量名（或把局部指针命名为 `normal`，下方原 `normal->` 行一行都不用改）。
3. **原先用 `toStatement(x)->children` 只读遍历的循环**：
   - 对 `ScopeStatement` 的子类实例 `children` 在容器内，对非 Scope 实例原本读的是空 map（遍历零次）。因此可统一改走已修正的 `childrenStatements(x)`（内部返回空 map 常量引用），或写成：
     ```cpp
     if (isScopeStatement(x)) {
         const auto &children = static_cast<const ScopeStatement *>(x.get())->children;
         ...
     }
     ```
   - 对 `Namespace` 的 `children`：现在 `NamespaceStatement` 也继承 `ScopeStatement`，统一 `isScopeStatement(x)` 对 `Namespace` 与 `Class`/`Function`/`Block` 一样为真——原先 `kind == Namespace ? cast<NS> : cast<Statement>` 三目 split 全部收敛成一条 `isScopeStatement` 路径。
4. **`StatementModel` 内部与非 `Scope` 写入安全性**：
   - `childrenStatements(s)`（`statementmodel.h:34`）：`s` 为空 → `mGlobalStatements`；`isScopeStatement(s)` → `static_cast<const ScopeStatement *>(s.get())->children`；其它（含 `Variable`/`Label`/`InlineAlias`）→ 返回函数内 `static const StatementMap emptyMap;` 常量引用。返回类型保持 `const StatementMap &`，所有读调用方无感。
   - `StatementModel::add`/`deleteStatement`/`clearStatementTree`（`statementmodel.cpp:183–228`）：所有真实 `parentScope` 都是 `ScopeStatement` 子类；统一用 `isScopeStatement(parent)` 判断后 `static_cast<ScopeStatement *>(parent.get())->children`（`parent` 为空时走 `mGlobalStatements` 分支；万一非空 `parent` 不是 `ScopeStatement`，`add` 走 `mGlobalStatements` 兜底而不是解空指针）。`clearStatementTree` 只清 `ScopeStatement` 的 `children`（非 Scope 的 `children` 原本就恒为空 map，`clear()` 是 no-op，行为等价）。
   - 原代码中任何对 `toStatement(s)->children` 的**写入**若发生在非 Scope kind 上，必须先停下来核实调用上下文（审计未发现此类场景，编译迁移时逐处确认）。

## 4. 类型判断谓词、家族位与工厂契约

### 4.1 家族位常量与完整 `kind` → 叶子映射

位常量定义在 `parserutils.h` 中各 Statement 类之前（`inline constexpr uint32_t`）：

| 类 | `FamilyBit` 值 | 继承父类 | `FamilyMask` 表达式值（各 `CM_*` 按位 OR） |
| --- | --- | --- | --- |
| `AbstractStatement` | `CM_Abstract = 1u << 0` | — | `CM_Abstract` |
| `InlineAliasStatement` | `CM_InlineAlias = 1u << 1` | `AbstractStatement` | `CM_Abstract \| CM_InlineAlias` |
| `Statement` | `CM_Statement = 1u << 2` | `AbstractStatement` | `CM_Abstract \| CM_Statement` |
| `DeclaratorStatement` | `CM_Declarator = 1u << 3` | `Statement` | `CM_Abstract \| CM_Statement \| CM_Declarator` |
| `ScopeStatement` | `CM_Scope = 1u << 4` | `Statement` | `CM_Abstract \| CM_Statement \| CM_Scope` |
| `NamespaceStatement` | `CM_Namespace = 1u << 5` | `ScopeStatement` | `CM_Abstract \| CM_Statement \| CM_Scope \| CM_Namespace` |
| `ClassStatement` | `CM_Class = 1u << 6` | `ScopeStatement` | `CM_Abstract \| CM_Statement \| CM_Scope \| CM_Class` |
| `EnumScopeStatement` | `CM_EnumScope = 1u << 7` | `ScopeStatement` | `CM_Abstract \| CM_Statement \| CM_Scope \| CM_EnumScope` |
| `FunctionStatement` | `CM_Function = 1u << 8` | `ScopeStatement` | `CM_Abstract \| CM_Statement \| CM_Scope \| CM_Function` |
| `BodyScopeStatement` | `CM_BodyScope = 1u << 9` | `ScopeStatement` | `CM_Abstract \| CM_Statement \| CM_Scope \| CM_BodyScope` |

每个类体内均显式写出：
```cpp
static constexpr uint32_t FamilyBit = CM_...;
static constexpr uint32_t FamilyMask = BaseClassName::FamilyMask | FamilyBit;
```
每个类都重声明了自己的 `FamilyBit`，不存在继承到父类同名常量的问题；契约测试额外断言 10 个 `FamilyBit` 两两不同且都是 2 的幂。

**全部 27 个 `StatementKind` 到具体叶子类的工厂映射**（无遗漏，工厂内 `switch` 明确列出）：

| `StatementKind` | 工厂产出的具体叶子类 |
| --- | --- |
| `Namespace` | `NamespaceStatement`（`createNamespace`） |
| `InlineAlias` | `InlineAliasStatement`（`createInlineAlias`；`create(InlineAlias)` 也走该入口，`target` 为空 `PStatement`） |
| `Class` | `ClassStatement` |
| `EnumType`、`EnumClassType` | `EnumScopeStatement` |
| `Function`、`Constructor`、`Destructor`、`OverloadedOperator`、`LiteralOperator` | `FunctionStatement` |
| `Block`、`Lambda` | `BodyScopeStatement` |
| `Variable`、`LocalVariable`、`Parameter`、`Typedef`、`Alias`、`NamespaceAlias`、`Enum` | `DeclaratorStatement` |
| `Preprocessor`、`Label`、`Keyword`、`UserCodeSnippet` | `DeclaratorStatement` |
| 非 AST 遗留枚举：`Unknown`、`GlobalVariable`、`Operator`、`KeywordType` | `DeclaratorStatement`（确定性的叶子落点；这些 kind 的工厂创建接口测试只要求非空 `Statement` 与正确公共字段） |

工厂调整规则：

- 公开 `StatementFactory::create`（返回 `PStatement`）与各 `createX` **返回类型签名全部保持不变**（`createNamespace` 仍返回 `std::shared_ptr<NamespaceStatement>`，`createInlineAlias` 仍返回 `std::shared_ptr<InlineAliasStatement>`，其余 `createX` 仍返回 `std::shared_ptr<Statement>`——因为除 `NamespaceStatement`/`InlineAliasStatement` 外的目标叶子全部继承 `Statement`，隐式转换成立）。
- 私有 `createTyped<T>` 内部执行 `auto statement = std::make_shared<T>();` 并设置 `statement->familyMask = T::FamilyMask;` 及原有公共字段初始化。`AbstractStatement` 类内给 `uint32_t familyMask = CM_Abstract;` 默认值。
- 私有 `createNormal(kind, parent, command, fullName)` 改为按上表 `switch(kind)` 调用 `createTyped<对应叶子类>`（`create` 前置分流 `Namespace` 和 `InlineAlias`，不进入 `createNormal`）。`create(kind, ...)` 按 `Namespace` → `createNamespace`、`InlineAlias` → `createInlineAlias(..., PStatement())`、其余 → `createNormal` 分流。

### 4.2 类型判断内联谓词（仅 2 个跨 kind 共享类的 bit 测试谓词，只返回 `bool`）

只提供 **2 个**跨多 `kind` 共享类的 bit 测试内联谓词，定义在 `parserutils.h` 类定义之后（与现有 `statementHasDefinition` 等内联谓词放在一起；两个名字均已全仓 grep 确认无同名符号）：

```cpp
inline bool isScopeStatement(const PStatement &statement)
{
    return statement && (statement->familyMask & CM_Scope);
}

inline bool isFunctionStatement(const PStatement &statement)
{
    return statement && (statement->familyMask & CM_Function);
}
```

`kind` 判断与 bit 判断的明确边界（迁移每一处判断时按此选择，不搞一刀切）：

| 判断目的 | 该用什么 | 具体例子 |
| --- | --- | --- |
| 判断语法节点身份、执行特定 kind 的行为规则 | **`kind ==` / `switch(kind)` / `kind` 谓词**（不因为之后要 cast 就换成 bit） | `kind == Preprocessor` 处理宏 `args`/`value`；`Constructor`/`Destructor` 特殊成员函数规则；`Lambda` vs `Block`；`Alias`/`Typedef`/`Parameter`/`Variable` 各自语义（它们同属 `DeclaratorStatement`，bit 无法区分） |
| 判断语义上划定的 `kind` 子集（集合边界 ≠ C++ 类边界） | **现有 `StatementKind` 谓词，绝不用 bit 替代** | `isTypeScopeKind`（4 个 kind，`CM_Scope` 含 11 个 kind）；`isFunction`（3 个 kind，不含 Ctor/Dtor；`CM_Function` 含 5 个 kind）；`isConstructorOrDestructorKind`（2 个 kind）；`isCompletionTypeKind`、`isAliasOrTypedefKind` |
| 已知单一/少数几个 `kind`（支配后续分支），要访问该叶子/基类字段 | **`kind` 判断在前，`static_cast` 在后，中间不加 bit 判断** | `case StatementKind::Class:` 或 `if (kind == Class)` 后直接 `static_cast<ClassStatement *>(s.get())`；`kind == Constructor` 分支直接 `static_cast<FunctionStatement *>(s.get())`（工厂保证 `Constructor` → `FunctionStatement`） |
| 1 `kind` ↔ 1 叶子类的类转换（`Class`、`Namespace`、`InlineAlias`） | **`kind ==` 判断后直接 `static_cast`**（不设 bit 包装谓词） | `if (s && s->kind == StatementKind::Namespace) { auto *ns = static_cast<NamespaceStatement *>(s.get()); ... }`；`kind == InlineAlias` 同理 |
| 不关心具体 `kind`，只想统一访问跨多 `kind` 共享基类的字段 | **`CM_*` 位测试或 `isScopeStatement`/`isFunctionStatement`** | `ScopeStatement` 的 `children`/`usingList`（11 个 kind 共用，含 `Namespace`/`Class`/`Function`/`Block` 等）：用 `isScopeStatement(s)`；5 种可调用共用的 `parameters`/`noexcept*` 统一处理：用 `isFunctionStatement(s)` |

补充规则：

- `isScopeStatement` 和 `isFunctionStatement` **只返回 `bool`**（含 `nullptr` 检查），内部只做一次 bit 测试，绝不 cast。它们的存在理由是跨 11 个 / 5 个 `kind` 的字段层用 `kind` 枚举 OR 链写太长；其余类一律用 `kind` 判断，不为它们再加包装。
- **cast 目标粒度不得超过前置判断粒度**：例如 `isScopeStatement(s)` 只保证 `ScopeStatement` 子对象存在，cast 后只能读 `ScopeStatement` 层字段，不能 `static_cast<ClassStatement*>` 或 `static_cast<FunctionStatement*>`；反过来 `kind == Class` 或 `kind == Constructor` 比 `CM_Scope`/`CM_Function` 更具体，足以 `static_cast` 到对应具体叶子类。
- 注意 `CM_Statement` 位包含 `NamespaceStatement`（因为 `NamespaceStatement` C++ 继承 `Statement`），所以 `s->familyMask & CM_Statement` **不等价于**旧 `toStatement(s)` 非空。凡是原语义要排除 `Namespace` 访问 `typeInfo` 的地方用 `kind` 判断（§3.3 第 2 条），不要用 `CM_Statement` 位糊弄过去。
- `isFunctionStatement(s)`（`FunctionStatement` 家族，含 5 种可调用 kind）与现有 `cppexpressionevaluator.cpp` 的 `isFunction(s)`（只含 `Function`/`OverloadedOperator`/`LiteralOperator` 3 个 kind）**集合不同、名字相近但职责不同**，禁止互相替换。

**Step 1 的 3 个 downcast helper 删除后的连带清理**：
- 从 `parserutils.h` 删除 `toStatement`/`toNamespaceStatement`/`toInlineAliasStatement` 定义；`src` 内 221 处调用点按 §3.3 全部迁移，确保 `src` 内不再出现这三个符号或任何 RTTI `dynamic_pointer_cast`。
- `parserutils.h` 自身的 4 个内联工具函数原先调用了 `toStatement`，同步改为直接判断 + `static_cast`：
  - `statementType`：把开头的 `if (!statement || kind == Namespace) return QString(); auto normal = toStatement(statement); if (!normal) return QString();` 合并为 `if (!statement || statement->kind == StatementKind::Namespace || statement->kind == StatementKind::InlineAlias) return QString(); const auto *normal = static_cast<const Statement *>(statement.get());`（原代码 `toStatement` 对 `InlineAlias` 返回 null 同样返回空串，合并后完全等价），下方 `normal->declSpecifierProperties`（已在根）与 `normal->typeInfo` 原样不动。
  - `statementDisplayArgs`：改为 `if (!statement || statement->kind == StatementKind::Namespace || statement->kind == StatementKind::InlineAlias) return {}; return static_cast<const Statement *>(statement.get())->args + statementFunctionSuffix(statement);`（与原 `toStatement` 非空条件严格等价）。
  - `statementFunctionParameters`：改为 `if (!isFunctionStatement(statement)) return {};` 后对 `static_cast<const FunctionStatement *>(statement.get())->parameters` 遍历；`statement->properties` 标志部分不动。
  - `statementHasParameters`：开头 `if (!statement) return false;`；保留 `if (statement->kind == StatementKind::Preprocessor) return static_cast<const Statement *>(statement.get())->args != "()";`；其余改为 `if (!isFunctionStatement(statement)) return false;` 后读 `static_cast<const FunctionStatement *>(statement.get())->parameters`（去掉原函数内多余的 `if (statement->kind == Preprocessor)` 后续判断位置——保持原逻辑顺序，把 `Preprocessor` 分支放在读 `parameters` 之前即可）。非 `FunctionStatement` 的原 24 个节点不再在此返回 `parameters` 非空——前面已核实 `src` 唯一调用方 `editor.cpp:3723` 只对 `Function`/Ctor/Dtor 调用，无行为变化。

### 4.3 契约测试与既有测试调整（随第一批同步加入/更新）

1. **`StatementKind` 整数快照测试**：断言全部 27 个枚举值的整数值与当前完全一致（0–26 顺序不变）。
2. **家族位与 `FamilyMask` 自检**：断言 10 个类的 `FamilyBit` 均为单 bit（`(b & (b-1)) == 0` 且 `b != 0`）且两两不同；每个类的 `FamilyMask` 等于父类 `FamilyMask | 自身 FamilyBit`。
3. **工厂全枚举类型、mask 与位谓词一致性契约**：遍历全部 27 个 `StatementKind`（`InlineAlias` 走 `createInlineAlias`，其余走 `StatementFactory::create` 及对应 `createX`）：
   - `s != nullptr`，`s->familyMask == ExpectedLeaf::FamilyMask`，`typeid(*s)` 或 `dynamic_pointer_cast<ExpectedLeaf>` 确认 C++ 动态类型恰为 §4.1 映射表中的**叶子类**（且对非目标兄弟叶子类 RTTI 转换返回 `nullptr`）；
   - 对全部 10 个类 `T` 验证 `familyMask & T::FamilyBit` 为真当且仅当 `dynamic_pointer_cast<T>(s)` 非空，且 `(const void*)s.get()` 与 `dynamic_pointer_cast<T>(s).get()` 在非虚单继承下子对象偏移一致（或验证 `static_cast<T*>(s.get())` 后再 `static_cast<AbstractStatement*>` 回到原地址）；
   - 断言 2 个 bit 谓词（`isScopeStatement`、`isFunctionStatement`）与各对应 `(s->familyMask & CM_*)` 结果完全一致；并用 `kind` 判断断言 `kind == Namespace` ⟺ `isScopeStatement(s)` 且 `!isFunctionStatement(s)` 等组合边界（含 `Namespace` 属于 `ScopeStatement` 但 `kind` 语义不同的事实）；
   - 空 `PStatement` 对 2 个 bit 谓词全部返回 `false`。
4. **更新 Step 1 的 `test_statement_kind_cast_and_predicates` 槽**（测试目录唯一调用那 3 个已删 helper 的槽，共 12 处调用）：
   - **保留不动**：27 个 `StatementKind` 遍历、`isTypeScopeKind`/`isCompletionTypeKind`/`isConstructorOrDestructorKind`/`isEnumDeclarationKind`/`isAliasOrTypedefKind` 五个 `kind` 谓词的集合断言（含快照集合）；
   - **删除的部分**：对被删的 `toStatement`/`toNamespaceStatement`/`toInlineAliasStatement` 三个函数自身的调用断言（函数已不存在，断言对象消失）；
   - **替换为等价/更强的类型契约断言**（27 个 kind 场景一个不丢）：在上一步测试第 3 条的工厂逐 kind 循环内断言每个 kind 的 `familyMask` 精确值、`isScopeStatement`/`isFunctionStatement` 结果与期望共享类家族一一对应，并用 `kind` 谓词对照验证 `kind` 集合与位集合的边界差异（`Function`/`Block` 满足 `isScopeStatement` 但 `isTypeScopeKind` 为 false；`Constructor`/`Destructor` 满足 `isFunctionStatement` 但 `isFunction` 为 false 等关键反例显式断言）。在提交说明里明确写明这是随 downcast helper 删除而同步迁移的测试断言对象，覆盖的 27 个 kind 与谓词场景全部保留。
   - 测试目录原有的 318 处 `dynamic_pointer_cast<Statement>` **不强制全量重写**（它们不是 helper 函数，且测试代码做一次 RTTI 无妨）；但其中 `std::dynamic_pointer_cast<Statement>(x)->children` 或 `->parameters` 等访问已下沉字段导致**编译不过**的行，改为先判 `kind`/位谓词（测试里也可 `QVERIFY` 前置判类型）再 `static_cast`。
5. **下沉字段行为保持与回归测试**：
   - 可调用 `parameters`/`normalizedArgs`/`noexcept*`/`requires*`/`trailingReturnType`/`definitionKind`（Defaulted/Deleted 构造析构）解析与读取保持；
   - `Class` 的 `baseClasses`/`classKey`；偏特化与显式特化（含变量模板显式特化）`templatePattern` 非空内容与原值一致、非特化 `nullptr` 时 resolver 空安全视图行为等价；
   - **受约束类模板与受约束函数模板的 `templateRequiresClause`** 约束判断结果与改前一致；
   - **类模板重声明继承默认模板实参**（触发 `inheritedDefaultArgumentTexts`）与改前一致；
   - **函数类型 `typedef`（如 `typedef void F(int);`、`using F = void(int);`）与函数指针 `Variable`/`Typedef`** 的 `typeInfo.derivations`（验证 `:989` `removeFirst` 未受 `familyMask` 分支误伤）、`args` 后缀文本、类型解析（`findTypeOf`/`resolve`）与函数指针调用实参个数检查与改前一致；
   - 宏 `value`/`args` 读写与补全插入（走 `statementType`/`args`/`value` 路径）与 `UserCodeSnippet` 假项补全插入不变；
   - `statementHasParameters`/`statementFunctionParameters` 对 `Function`/Ctor/Dtor 及 `Preprocessor` 的既有断言（`test_cppparsertyntax.cpp:198`、`test_cppstatementbuilder.cpp:604–613`）原样通过；
   - `childrenStatements` 对 `nullptr` 返回全局 map、对 `ScopeStatement` 各子类返回对应 `children`、对 `Variable`/`Label`/`InlineAlias` 等非 Scope 节点返回空 map 且不崩溃。

## 5. 后续批次范围（不在第一批偷改）

### 5.1 第二批：补全临时字段移出 AST 与 `usageCount` 死分支修复（用户已确认修死分支）

- 从 `AbstractStatement` 删除 `usageCount` 与 5 个 `match*` 字段（释放偏移 112–136 的 24B 区域，`sizeof(AbstractStatement)` 由 136B 降到 112B，所有继承 `AbstractStatement` 的节点同步再减 24B；同步把第一批加入的 `static_assert(sizeof(AbstractStatement) == 136)` 更新为 112，以实测值为准）。
- 补全匹配区间改用值类型 `struct MatchRange { uint16_t start, end; };` 存于 popup 私有结构（扁平 `QVector<MatchRange>` 加候选区间偏移，或 `QVector<QVector<MatchRange>>` 按候选存值），不再给每个区间 `make_shared<StatementMatchPosition>`，也不再往 AST 写临时数据。
- 排序采用连续候选值结构 `SortCandidate`（持有 `PStatement` 或索引、内联分数与 `usageCount`），`std::sort` 比较器收 `const SortCandidate &`（消除现状按值传 `PStatement` 每次比较 4 次原子计数；移动 `SortCandidate` 时 `shared_ptr` noexcept move 不增计数）。排完 O(N) 写回原 `mCompletionStatementList` 给 `CodeCompletionListModel`，Model 接口不变。**禁止在排序比较器里查 `QHash`**（`usageCount` 在排序前一次性查表填入）。
- 高亮绘制只处理可见行，通过 popup 保存的区间映射按行索引查询，开销可忽略。
- `usageCount` 修复方案（`SymbolUsageManager` 已确认为 `QObject` 子类）：
  - 排序前 `mRecordUsage` 预扫描对每个候选直接 `mSymbolUsageManager->findUsage(statement->fullName)`（manager 空或无记录时计 0）填入 `SortCandidate.usageCount`，去掉恒假的 `usageCount == -1` 判断与 `statement->usageCount` 读写；
  - `Editor` 增加 `QPointer<SymbolUsageManager> mSymbolUsageManager` 与 `setSymbolUsageManager` setter（`Editor` 原本不持有该指针，已 grep 核实），在 `editormanager.cpp:182` 现有 `connect(e, &Editor::symbolChoosed, ..., &SymbolUsageManager::updateUsage)` 旁调用 `e->setSymbolUsageManager(pMainWindow->symbolUsageManager())`；
  - `Editor::completionInsert` 选中时（`mCodeCompletionSettings->recordUsage()` 且 `kind != UserCodeSnippet` 条件不变）：若 `mSymbolUsageManager` 非空，`newCount = (findUsage(fullName) ? usage->count : 0) + 1`，否则 `newCount = 1`；随后照旧 `emit symbolChoosed(statement->fullName, newCount)`。信号签名与 `editormanager.cpp:182` 连接不动，`updateUsage` 把正确递增值写回持久表。删除 `statement->usageCount += 1`。
- 测试与验收：覆盖“持久预置次数 → 排序按持久次数生效 → 选中 +1 且不丢旧值”的单元测试；补全匹配+排序微基准 A/B；`test-widgets` 与 Release/Debug 全量门禁；`<bits>` 驻留内存实测。

### 5.2 第三批：`StatementKind` 双轨语义收敛（严格不动枚举数值）

- range-for 变量不再硬编码 `kind = LocalVariable`，统一走普通变量规则（`kind = Variable` + `scope = Local`）；`Parameter` 保持 `kind = Parameter`（保留现有公开测试对 `kind` 与 `findStatementOf` 的契约断言）。
- `getKindOfStatement` 明确为展示派生 kind（注释说明，继续为 UI 颜色表/图标 switch 提供 `LocalVariable`/`GlobalVariable` 等派生值）。
- 源码中残留的纯字段/结构分类 `kind` 组合判断换为 §4.2 位谓词；语义分类（如 `isTypeScopeKind`）保留 `StatementKind` 谓词（见硬约束 8）。改前核对测试中 `LocalVariable`/`GlobalVariable` 引用点语义后更新。

## 6. 实施步骤、验收门禁与回退标准

### 第一批实施顺序（类系、字段下沉与去 downcast helper）

1. **先链好基线内存/耗时探针 exe 并另存**（在改动 `parserutils.h` 触发全量重编之前完成，避免基线对象文件被覆盖）：基线为 Step 1 提交 `eef9a725` 的 Release 对象。探针固定使用 `configureStandardLibraryParser` 配置（保证 61,231 模型节点与标准库 baseline 完全同场景），计算全树 `kind`/字段语义 checksum 用于等价校验。
2. 在 `perf/statement-hierarchy` 分支修改 `parserutils.h`：
   - 加 10 个 `CM_*` 位常量、各层 `FamilyBit`/`FamilyMask`；
   - `AbstractStatement` 设 `protected` 默认构造，按 §1 指定位置插入 `familyMask`（类内默认 `= CM_Abstract`）与 `declSpecifierProperties`（落偏移 44/100 空洞），加 `static_assert(sizeof(AbstractStatement) == 136)`；
   - 建立 §3.1 的 10 类继承树（`Statement`/`ScopeStatement` 构造 `protected`），按 §3.2 表迁移字段，`templatePattern` 改 `PTypeInfo`，删 `friends`/`lambdaCaptures`（同步删补全恒空分支）；
   - 添加 §4.2 的 2 个 bit 测试内联谓词 `isScopeStatement`/`isFunctionStatement`（只返回 `bool`）；**删除 `toStatement`/`toNamespaceStatement`/`toInlineAliasStatement` 三个 downcast helper**；改写 `statementType`/`statementDisplayArgs`/`statementFunctionParameters`/`statementHasParameters` 4 个头文件内联函数；
   - 重写 `StatementFactory` 内部 `createNormal`/`createTyped` 与 `create` 分派到叶子类（公开 `createX` 返回签名不变）。
3. 按编译器错误清单迁移 `src` 全部引用点（约 221 处原 `to...` 调用 + 下沉字段访问，按 §3.3 先判类型再 `static_cast`，遵守“判断与 cast 可不相邻但不重复判”的硬约束 6）；同步把 `parserutils.h` 里已不用的 RTTI `dynamic_pointer_cast` 清零。`lambdaCaptures` 删除处确认行为恒等价。
4. 迁移测试编译错误（含更新 `test_statement_kind_cast_and_predicates` 槽断言对象，按 §4.3 保留全部 27-kind 场景），补齐 §4.3 契约测试与下沉字段行为/回归测试（重点：函数类型 typedef 的 `typeInfo.derivations` 处理、类模板约束、类模板默认模板实参继承、偏特化 `templatePattern`、宏/snippet 读写、非 Scope `childrenStatements`）。
5. 全量门禁（Qt 5 Release 与 Debug）：
   - `all-test-targets` 加主程序目标 `RedPandaIDE` 编译通过；
   - 构建目录 `ctest --output-on-failure` 全部通过（7/7）；
   - 标准库 Parse baseline 通过且 Statement 数量与基线一致（61,231 不变）；探针全树语义 checksum 与基线对比（差异仅限已确认去除的非可调用节点 `parameters`/`normalizedArgs` 字段写入，其余字段零差异）。
6. 无插桩 A/B 实测（同一机器安静低负载、测前查 CPU 负载、背靠背交替至少 6 对独立全新进程取中位数，释放 Session 驻留后测量）：
   - `<bits>` 释放 Session 后的驻留内存（PrivateUsage / 工作集）与解析峰值、完整 Parse 耗时及各阶段耗时；
   - 打印实测各新类 `sizeof`，核对 §3.1 表中的实测尺寸（136/152/280/280/296/296/312/296/336/296）。

### 第一批实测结果摘要（未提交，Qt 5 Release，GCC 8.1/Qt 5.15 构建 + MinGW GCC 15.3 libstdc++ `<bits>`）

- 正确性门禁：`all-test-targets` 与 `RedPandaIDE` 编译通过；Qt 5 Release `ctest` 7/7 通过（95.5s），Qt 5 Debug `ctest` 7/7 通过（120.7s，含 `sizeof(AbstractStatement)==136` 静态断言）；标准库 `test_standard_library_parse_baseline` 通过，`statementList().count()` = **61,231** 不变。
- 全树语义等价（探针 ABBA 交替 8 组共 32 个独立新进程）：全树核心字段 FNV-1a `coreHash` 在 16 次基线与 16 次新版运行中全部为同一值 **15569767202300628708**（节点 `kind`/`scope`/名称/位置/`properties`/`parentScope`/`typeInfo`/`value`/`args`/`normalizedArgs`/模板字段/`templatePattern` 内容/`InlineAlias` target 完全一致）；与基线唯一字段差异是 24 个非可调用节点（`Typedef`/`Variable`）的 `parameters` 向量不再写入（可调用 `parameters` 非空节点数 10,205 两端不变，`nonFuncNorm` 34 两端不变）。
- 尺寸实测：`AbstractStatement` 136B（不变）、`InlineAliasStatement` 152B（不变）、`Statement`/`DeclaratorStatement` 280B、`ScopeStatement`/`NamespaceStatement`/`EnumScopeStatement`/`BodyScopeStatement` 296B、`ClassStatement` 312B、`FunctionStatement` 336B。
- 内存/耗时 A/B（16 基线 + 16 新版全新进程，ABBA 交替，测前 CPU 负载 0%）：
  - 解析峰值 PrivateUsage（`PeakPagefileUsage`）：中位数 **170.79 MiB → 162.71 MiB（−8.08 MiB）**，区间不重叠（基线 [170.57, 171.18]，新版 [162.48, 163.01]）；峰值工作集 **161.20 → 153.36 MiB（−7.84 MiB）**。
  - 释放 Session 后工作集：中位数 **96.86 MiB → 90.50 MiB（−6.38 MiB）**，区间不重叠（基线 [96.76, 97.06] MiB，新版 [90.27, 90.73] MiB）；释放 Session 后 `PrivateUsage` 中位数 89.68 → 90.09 MiB（区间重叠，差异在堆保留噪声内，CRT 未立即向 OS 去提交空闲段页）。
  - 完整 Parse 耗时：`parseMs` 中位数 **434 ms → 432 ms**（区间 [424, 448] vs [422, 448]，无回退）；`PARSE_TIMING` 各阶段中位数（基线 → 新版，单位 ms）：preprocess 200.0 → 201.0、tokenize 0 → 0、parseDeclarations 91.82 → 92.05、buildStatements 132.41 → 127.75，四段合计 424.24 → 420.81 ms。
- 实施中发现并修正的自引入问题（均已回归测试覆盖）：`resolveSegments`/`declarationBindings` 对 `Namespace` 段不可提前返回；`findMemberDeclaration` 的 `baseClasses` 只能对 `kind == Class` 强转访问；`memberCandidates` 的 `children` 统一走 `childrenStatements`。范围外既有行为未改：函数类型 `typedef` 在 builder 原逻辑中即移除 `typeInfo` 首项 Function derivation，`resolver.resolve` 对其指针变量得 `void *` 属既有行为，本次未扩大范围改动。

保留标准（与用户对齐）：

- 正确性门禁全绿、Statement 数量与内容等价校验通过；
- 驻留内存有稳定、非噪声级下降（预期 ~8 MB 量级净省），且完整 Parse 耗时无明显回退（如有波动或退化，先把数据原样报给用户，由用户决定是否保留或调整，不自行推进第二批）。

### 风险与对策

- **函数类型 `typedef` 在 builder `isFunction(declarator)` 分支中的 `typeInfo` 处理被误伤**：`:989` 的 `typeInfo.derivations.removeFirst()` 属于 `Statement` 层 `typeInfo`，不能随 `parameters` 一起被包进 `familyMask & CM_Function` 分支。按 §3.2 专项说明把 `typeInfo` 处理留在原 `isFunction(declarator)` 条件内，专属字段写入另用 `familyMask` 位控制，并配专门的函数 typedef/函数指针解析与调用回归测试（§4.3 第 5 条）。
- **取消非可调用 `parameters`/`normalizedArgs` 字段写入漏掉未知读取方**：实测 `<bits>` 中非可调用仅 `Typedef` 12/15 个、`Variable` 12/19 个非空；已核对 `src` 内 `statementHasParameters`/`statementFunctionParameters`/`functionAcceptsArgumentCount`/`cpprefactor.cpp` 主要读取路径均只面向函数候选。若全量测试暴露函数指针/typedef 调用路径依赖，停下汇报，优先在读取侧改从 `typeInfo.derivations` 的 `Function` derivation 取参数（不把 `parameters` 加回 `DeclaratorStatement`），由用户确认后处理。
- **裸指针 `static_cast` 的类型保证靠控制流支配而非 helper 兜底**：硬约束 6 强制任何 `static_cast` downcast 必须有前置类型判断支配（判断可不相邻），review 与编译迁移逐处核对；factory 契约测试锁定 `kind` → 叶子类与 `familyMask` 的严格映射，杜绝“工厂产错类型但 cast 没查出来”。
- **`NamespaceStatement` 变成 `Statement` C++ 子类的连带影响**：`src` 原 `toStatement` 对 `Namespace` 返回 null，迁移时凡保持“非 Namespace/InlineAlias 通用语句”语义的访问统一用 `kind` 前置判断（§3.3 第 2 条）或 `isScopeStatement` 等准确位谓词，不能随手把 `toStatement(s)` 换成 `CM_Statement` 位测试而漏掉对 `Namespace` 的排除。
- **`templatePattern` 空指针与旧空值差异**：读点统一走 `ptr ? *ptr : 空常量 TypeInfo` 视图，非特化 `templateArguments.isEmpty()` 等判断结果一致。
- **裸指针与 `AbstractStatement` 身份混淆**：`static_cast` 子类指针仅用于当前作用域成员访问，身份比较、哈希、树链接统一经 `PStatement`/`AbstractStatement*`。
- **范围外既有问题**：发现新的解析行为 bug 先记录汇报，不在本批夹带语义修复（已获用户确认的两项除外；`childrenStatements` 非 Scope 空安全返回属于该接口重构后的定义行为，已在契约测试中显式锁定并说明）。

### 第二批实测结果摘要（2026-12-28）

- 实现要点：`AbstractStatement` 移除 `usageCount` 与 5 个 `match*` 字段及 `StatementMatchPosition`/`PStatementMathPosition`；`sizeof(AbstractStatement)` 由 136B 降为 **112B**，`Statement` 256B、`DeclaratorStatement` 256B、`NamespaceStatement`/`ScopeStatement`/`EnumScopeStatement`/`BodyScopeStatement` 272B、`ClassStatement` 288B、`FunctionStatement` 312B、`InlineAliasStatement` 128B（每个节点均减 24B）。补全弹窗用扁平 `MatchRange` 值区间数组（成员缓冲跨过滤复用容量）和局部 `SortCandidate`（`const &` 比较器，`std::move` 写回 `mCompletionStatementList`），不再 `make_shared` 区间对象，不再写共享 AST；Delegate 绘制只按行区间切片查可见行范围。`SymbolUsageManager` 新增直接返回 `int` 的 `usageCount(fullName)` 查询（避免 `shared_ptr` 按值拷贝原子计数），`completionInsert` 从 manager 查真实持久计数 +1 后经原 `symbolChoosed` 信号写回，`editormanager` 为唯一 `new Editor` 路径统一接线。
- 自引入问题修正记录：补全弹窗原有裸指针 `mSymbolUsageManager` 此前未在构造函数初始化（旧代码 `-1` 死分支从不读它而未暴露），新 `usageCount` 查询路径首次解引用它导致未调用 `setSymbolUsageManager` 的弹窗实例在 `test-editor` 段错误；已在成员声明处默认初始化为 `nullptr` 并补“未挂 manager 且 `mRecordUsage=true` 安全排序”回归测试后通过双端全门禁。
- 正确性门禁（最终代码）：Qt 5 Release 与 Debug 的 `all-test-targets` + `RedPandaIDE` 编译均通过，`ctest --output-on-failure` 均 **7/7 通过**。新增补全匹配/排序分数与区间切片、空过滤串安全区间、持久次数驱动排序、`completionInsert` 从持久次数 10→11→12 跨新 AST/重解析连续递增及 `symbolusage.json` JSON 重载为 12 等测试；`<bits>` 模型节点数 **61,231** 不变，全树语义 `coreHash` 与基线逐位一致。
- 补全过滤+排序微基准 A/B（5000 候选合成语句，360 次过滤循环/场景，预热 60 次；ABBA 交替 8 组共 32 个独立全新进程，关闭窗口 offscreen 前台运行，测前 CPU 负载 2%）：
  - 纯过滤+排序（`mRecordUsage=false`、`ignoreCase=true`、`sortByScope=false`）：中位数 **0.943 ms → 0.291 ms（−69.1%）**（区间 0.912–0.979 vs 0.273–0.335 ms，完全不重叠；排序结果顺序哈希与基线**完全一致**）。
  - 开启用量排序（`mRecordUsage=true`，新代码额外执行持久次数查询）：中位数 **0.947 ms → 0.299 ms（−68.4%）**（顺序哈希因启用真实持久排序而不同，属已确认修正 B 的预期变化）。
  - 按作用域排序（`sortByScope=true`、`ignoreCase=false`）：中位数 **0.911 ms → 0.269 ms（−70.5%）**（顺序哈希与基线完全一致）。
- `<bits>` 内存与 Parse A/B（16 基线 + 16 新版全新进程 ABBA；`parseMs` 完整 Parse 计时另测 32 个新进程中位数 **439.5 → 437.0 ms**，区间重叠无回退）：解析峰值 PrivateUsage 中位数 **162.66 → 161.55 MiB（−1.10 MiB，区间不重叠）**，峰值工作集 **153.04 → 151.98 MiB（−1.06 MiB）**；释放 Session 后 PrivateUsage/工作集分别变化 −0.35/−0.91 MiB（区间重叠，属堆保留噪声/小幅下降）。第二批主要收益在补全运行时分配与排序开销的大幅下降以及 AST 常驻字段净减 24B。

## 7. 验收后的文档归档

每批实施并通过验收后：

- 第一批与第二批落地、第三批按确认结果落地后，更新 `../statement-design.md` 第 2 节类系、字段归属、downcast 规则（无 downcast helper、类型判断用 `familyMask` bit 谓词、`kind` 谓词或上下文支配判断后 `static_cast`）与工厂契约，以及 `../README.md` 索引中的当前状态描述；
- 将本方案文档补充完成日期与实测结果摘要，按 `YYYY-MM-DD` 归档到 `../history/statement-hierarchy-YYYY-MM-DD.md`，当前设计文档只保留核实现状。
