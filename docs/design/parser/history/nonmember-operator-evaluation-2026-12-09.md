# 非成员二元运算符求值方案

> 实施日期：2026-12-09。当前规则见 `../cpptype-evaluation-design.md`，性能对照见
> `../../../profile/parser/nonmember-operator-evaluation.md`。

## 问题

`CppExpressionEvaluator::applyBinary()` 当前只调用左操作数的 `invokeMember()`，随后进入内置算术/指针/布尔规则。`std::string + const char*` 使用 `std::operator+` 非成员函数，当前路径无法找到，导致 `auto s2 = sss + "lala"` 无法推导。

## 目标与边界

- 支持当前词法作用域中的非成员运算符和左右操作数关联作用域中的 ADL 候选。
- 关联作用域包括实际类型声明所在的 class/namespace 祖先；class 内 friend 运算符继续沿同一 Statement 模型参与。
- 所有普通/ADL 候选合并去重后一次执行现有函数候选匹配、模板绑定、约束和返回类型解析，不按命名空间分批挑选。
- 已有左操作数成员运算符路径保持不变。没有可用重载时才进入现有内置运算规则。
- 不针对 `std::string`、`operator+` 或 STL 特判，不实现完整 ADL 的其它无关扩展；基类等更复杂关联规则以后按实际场景单独处理。

## 实现

CppTypeResolver 增加非成员函数调用入口：

1. 当前 context 中查找普通候选；
2. 从左右 TypeInfo 的实际 declaration 沿 parentScope 收集 class/namespace 关联作用域，并收集同名函数；
3. 复用 `functionCandidates()` 展开重载/别名，按 Statement 身份去重；
4. 将 `invokeFunction()` 的现有候选匹配主体提取为共享实现，使单入口和合并候选入口使用完全相同的规则。

`applyBinary()` 在现有成员匹配失败后调用该入口，成功时返回选定 Statement、返回类型和 instance。

## 基线与验收

使用 GCC 15.3 + libstdc++、C++17、Release，输入包含 `<bits/stdc++.h>`：

```cpp
int main() {
    std::string sss;
    auto s2 = sss + "lala";
}
```

- 记录修改前求值失败、eval 耗时、Parse 耗时和 Statement 数量。
- 修改后验证左右两种顺序、auto 类型及后续 size 成员可用。
- 自定义 class/namespace 测试普通非成员、左侧 ADL、右侧 ADL、friend 和成员运算符回归。
- 比较同一可执行场景的 eval 耗时，并执行 `bits/stdc++.h` Parse profile、Release/Debug 全量回归。
- 若新增查找产生明显退化，先检查候选范围和重复查找，不通过跳过必要重载或约束消除成本。
