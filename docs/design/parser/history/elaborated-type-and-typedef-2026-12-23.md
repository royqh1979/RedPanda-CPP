# Elaborated type 与 typedef/using 规则实施记录

> 完成日期：2026-12-23。现状规则已合并到 `cppparser-design.md`、`cpptype-evaluation-design.md`、`statement-design.md` 和语法覆盖表；本文保留分阶段范围及验收矩阵。

## 状态与范围

第一阶段修复具名类型的 elaborated type 引用，例如 `struct Node value; value.`。第二阶段实现本文的 C/C++ typedef 身份、多 declarator、匿名类型、补全和 Rename 规则；每阶段均保留分层测试。

## C 与 C++ 的名称规则

C 的 struct/union/enum tag 与变量、函数、typedef 名等普通标识符属于不同名称空间：

```c
typedef struct Node {
    struct Node *next;
} Node;

Node a;         // typedef-name
struct Node b;  // tag
```

C++ 的 class-name 或 enum-name 本身就可以直接作为类型名，不需要 typedef：

```cpp
struct Node {};
Node a;
struct Node b;
```

typedef/using 不引入新类型。不同名别名不能用于 elaborated type：

```cpp
struct Node {};
typedef struct Node Other;
using Alias = Node;

Other a;
Alias b;
struct Node c;
// struct Other d;  // 错误
// struct Alias e;  // 错误
```

`class` 与 `struct` 在 C++ elaborated type 中可引用同一个非 union class；`union` 和 `enum` 必须保持各自类别。

## 声明建模的统一判断

一条类型定义后的每个 typedef declarator 都必须分别处理。判断输入包括：

1. 实际类型是否具有源码中的 tag/class 名；
2. declarator 的名字；
3. declarator 的指针、引用、数组等有序 derivations；
4. 别名目标是否就是同一作用域中的实际类型。

### C 的 tag 与 typedef 始终保留不同身份

C 中 `typedef struct Node { ... } Node, *PNode;` 同时声明 tag `struct Node`、普通 typedef 名 `Node` 和指针别名 `PNode`。即使同名且目标相同，tag 与 typedef 也不折叠，因为二者可分别查找和 Rename。`typedef struct Node *Node;` 在 C 中同样合法，普通 `Node` 表示指针别名，`struct Node` 仍表示实际结构体。

### C++ 具名类型的同名直接重新声明

以下形式在 C++ 中属于同名、同目标重新声明：

```cpp
typedef struct Node { int value; } Node;

struct OtherNode;
typedef struct OtherNode OtherNode;

typedef enum E { A } E;
typedef union U { int value; } U;
typedef class C { public: int value; } C;

struct UsingNode {};
using UsingNode = struct UsingNode;
```

目标模型只保留实际 Class/Enum Statement，不另建一个会通过名称查找指回自身的独立同名 Alias Statement。折叠的是语义实体，不是源码位置；tag/class 名和 typedef/using 名的出现位置仍必须可供导航、引用查找和 Rename 使用。

独立的 `typedef struct Node Node;` 与带类型定义的同名形式使用同一规则，不能只处理某一种源码外形。

### 不同名或带派生结构的 declarator

```cpp
typedef struct Node Other;
typedef struct Node *Ptr;
using Alias = Node;

typedef struct Node {
    int value;
} Node, *NodePtr, Other;
```

目标模型为：

```text
Class Node
Typedef NodePtr -> Node *
Typedef Other   -> Node
Alias Alias     -> Node
```

同名折叠必须同时满足：类型有真实源码名称、别名同名、目标完全相同、没有指针/引用/数组等派生结构。不能仅按标识符文本相同折叠，也不能丢弃同一条声明中的其它 declarator。

### 匿名类型始终需要内部 Statement 名称

匿名 struct/union/enum 没有源码 tag/class 名。即使唯一直接 typedef 与内部名称相似，也不能把别名折叠成具名类型，否则会错误地使 `struct AliasName` 可见。

```cpp
typedef struct { int value; } Value;
typedef enum { A } E;
```

目标模型：

```text
Class G1（内部生成名，UI 显示 anonymous）
Typedef Value -> G1
Enum G2（内部生成名，UI 显示 anonymous）
Typedef E -> G2
```

内部名称只用于 StatementModel 索引和 TypeInfo 目标关联，不是源码声明名，不参与用户输入查找，也不作为 Rename 的新名称。

### 每个 declarator 保留自己的完整目标类型

```cpp
typedef struct { int value; } *node;
typedef struct { int value; } Value, *Ptr, Array[2];
typedef union { int value; } *UnionPtr;
typedef enum { A } *EnumPtr;
```

目标模型：

```text
Class G
Typedef node  -> G *
Typedef Value -> G
Typedef Ptr   -> G *
Typedef Array -> G[2]
```

derivation 属于各自 typedef declarator，不能写入匿名 Class，也不能在建立 Alias 时丢失。匿名变量声明同样保留内部实际类型：

```cpp
struct { int value; } object;
struct { int value; } *objectPtr;
```

## 查找规则

普通类型名查找可以取得 Class/Enum、Typedef 或 Alias Statement。别名自身身份用于 goto、Hint 和 Rename；只有后续类型求值或成员访问才展开目标。

Elaborated type 查找必须定位实际 Class/Enum：

- `struct Node`、`class Node` 查找实际非 union Class；
- `union Node` 查找实际 union；
- `enum E` 查找实际 Enum；
- 不通过不同名 typedef/using alias 间接取得目标；
- 非类型声明隐藏 class-name 时，elaborated type 仍能查找实际 Class；
- 同名直接 typedef/using 已按重新声明处理，因此不会遮蔽实际 Class/Enum；
- 匿名类型的内部生成名不能作为用户 elaborated type 名称。

第一阶段对 `struct Node value` 的修复必须保留声明类型中的 elaborated 信息，同时让表达式求值定位实际 Class；不能通过删除所有 `struct` 前缀而把不同名 Alias 也错误接受为 elaborated type。

## Rename 规则

C++ 具名同名直接 typedef/using 折叠后，从任一名称位置发起 Rename，都修改同一个实际类型的全部相关出现：

```cpp
typedef struct Node {
    struct Node *next;
} Node;

Node a;
struct Node b;
```

改名为 `Entity` 后，上述五个 `Node` 均改为 `Entity`。

不同名别名保持独立。重命名 `Node` 时更新 `Other`/`Alias` 的目标表达式，但不修改别名自身；重命名 `Other` 时不修改 `Node`。匿名类型的直接、指针或数组别名也只修改别名声明和使用处，不暴露或修改内部生成名。

C 的 tag 与 typedef 分别 Rename。重命名 tag `Node` 时修改 `struct Node`、elaborated 引用和别名的目标表达式，但同名 typedef 的声明名及普通 `Node` 使用处不变；重命名 typedef `Node` 时只修改普通别名声明及引用，tag 与 `struct Node` 不变。`PNode` 等其它 declarator 始终保持独立。

项目 Rename 必须覆盖至少两个 TU 和共享头文件，并验证 Undo/Redo、非法目标保护和无关同名符号不受影响。

## C 中同拼写但不同类型的边界

```c
typedef struct Node *Node;
```

该声明在 C 中合法：tag `Node` 与 typedef 名 `Node` 是不同名字，后者表示 `struct Node *`。同一写法在 C++ 中非法。它不满足同名直接重新声明的折叠条件，必须保留普通/elaborated 双查找身份、完整指针 derivation 和独立 Rename。表达式提取及引用匹配必须保留 `struct` 语境，不能仅因声明范围相同或标识符相同而合并目标。

## 验收矩阵

1. `struct Node { int xxx; struct Node *next; };` 的 `Node value;` 和 `struct Node value;` 均可求值、补全和导航。
2. 带定义及独立前置声明两种 `typedef struct Node Node;` 均不产生自引用查找。
3. `class`、`union`、`enum` 的同名直接 typedef/using 遵守同一规则。
4. 不同名直接别名、指针别名和多 declarator 分别保留身份及完整类型。
5. 匿名直接、指针、数组、多 declarator 和匿名变量均保留内部实际类型，且不产生源码可见的 tag。
6. 普通与 elaborated 查找不接受错误别名形式，匿名内部名称不可由用户引用。
7. Class Browser 只把实际 Class/Enum 的直接 children 显示为类型成员；Alias 不伪造 children。
8. Rename 覆盖同名重新声明、不同名别名、匿名指针别名、多 TU 和 Undo/Redo。
