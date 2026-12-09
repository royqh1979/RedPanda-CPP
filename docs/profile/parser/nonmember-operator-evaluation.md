# 非成员二元运算符求值基线与结果

## 环境与场景

- 日期：2026-12-09。
- 编译器：GCC 15.3，根目录 `D:/mingw`；标准库为 libstdc++。
- 构建：Qt 5.15.18 静态 Release，独立开关 `REDPANDA_PARSER_STDLIB_TEST=ON`。
- 直接运行测试时设置 `LC_ALL=C`，确保编译器输出英文 include 路径标记。
- 输入包含 `<bits/stdc++.h>`，分别求值 `sss + "lala"` 和 `"lala" + sss`，其中 `sss` 为 `std::string`。
- 修改前后各执行 3 次，取中位数。数值来自热文件缓存；首次冷缓存 Parse 为 5209 ms，不与后续热缓存数据混合比较。
- 原始日志保存在本次本机内存盘 `R:/nonmember-operator-{baseline,after}-{1,2,3}.log`；下表已保存复核所需数据，日志不作为仓库资源。

## 同场景修改前后对照

| 指标 | 修改前中位数 | 修改后中位数 | 变化 |
|---|---:|---:|---:|
| 完整 Parse | 980 ms | 987 ms | +7 ms（约 +0.7%） |
| Statement 数 | 61365 | 61365 | 0 |
| `string + literal` Eval | 0.1201 ms | 2.8005 ms | +2.6804 ms |
| `literal + string` Eval | 0.0805 ms | 2.6344 ms | +2.5539 ms |

修改前两个表达式都错误落入内置指针兜底并得到 `char *`；修改后均选择正确的
`std::operator+` 非成员模板重载，返回 `basic_string<char>`。新增的候选收集和统一重载评分
解释了 Eval 的绝对增量，Parse 和 Statement 数量没有明显回退。

## 独立 Parse 验收

`test_standard_library_parse_baseline` 修改后 3 次完整 Parse 分别为 996、1006、976 ms，
中位数 996 ms，Statement 数均为 61363。该用例输入与上表不同，不与上表数值混为同一组对照。

## 正确性修正

真实 libstdc++ 同时提供按值字符参数和 `const CharT*` 参数的非成员 `operator+`。初版非成员
查找暴露了已有的模板推导缺口：同一 `CharT` 先绑定为 `char *`、后又绑定为 `char` 时候选未
被排除。实现已按通用规则拒绝不一致推导，因此两个方向都选择 `const CharT*` 重载；没有按
`std::string` 或 `operator+` 特判。

## 候选匹配热点

开启 `REDPANDA_PARSER_PROFILE=1`，并在每次直接 Eval 前重置 Resolver 统计；将后续 `size()` 验证
移到直接 Eval 之前，最终统计只包含一次 `literal + string`。原始日志为
`R:/nonmember-operator-profile-isolated{,-trace}.log`。

- `std` 中实际有 26 个 `operator+` 声明：25 个二元、1 个一元；每个表达式都检查这些候选。
- 一次反向拼接有 344 次 `resolveType`、165 次 `resolveSegments`、132 次特化选择、150 次绑定和
  292 次声明查找。开启计时后的 Eval 为 2.6804 ms，其中 `resolveType` 总计时 3.0797 ms，
  `resolveSegments` 为 2.1379 ms（约占 `resolveType` 的 69%）；分段自身只占 0.2005 ms，
  主要成本在分段后的递归声明、绑定和特化处理，而不是字符串扫描。
- trace 中有 152 次函数候选匹配，包含运算符匹配期间递归进入的构造函数。73 次 `resolveType`
  来自 `compatibleArgument -> matchFunctionCandidate -> compatibleArgument`，说明不匹配候选又
  触发了大量用户定义转换试探。

修改前 `bindParameterType()` 遇到不同的 class/template 声明时保留候选，随后
`classifyArgumentConversion()` 继续尝试构造转换。对于依赖模板形参的形参，例如
`const valarray<T>&` 对 `std::string`，模板推导应在结构不一致时直接失败，不能再用转换弥补；
非依赖形参仍保留现有转换规则。

## 依赖形参提前淘汰结果

实现已按上述通用规则提前淘汰不匹配候选，并增加“存在构造函数也不能恢复失败的依赖推导”和
“模板函数中的非依赖形参仍可转换”两类回归。原始日志为
`R:/nonmember-operator-dependent-{1,2,3}.log` 和 `nonmember-operator-dependent-profile.log`。

| 指标 | 提前淘汰前 | 提前淘汰后中位数 | 变化 |
|---|---:|---:|---:|
| `string + literal` Eval | 2.8005 ms | 0.3708 ms | -86.8% |
| `literal + string` Eval | 2.6344 ms | 0.3049 ms | -88.4% |
| 完整 Parse | 987 ms | 978 ms | -9 ms（约 -0.9%） |
| Statement 数 | 61365 | 61365 | 0 |

隔离后的最后一次反向拼接仍有 26 个直接运算符候选，但函数候选匹配总数从 152 降为 26，
不再递归尝试无关构造函数；`resolveType` 从 344 降为 37，`resolveSegments` 从 165 降为 13，
特化选择从 132 降为 16，绑定从 150 降为 17，声明查找从 292 降为 31。收益来自正确的提前
淘汰，而不是缓存或减少必要候选。

## 参数匹配顺序 A/B

A 分支 `operator-order-left-first` 保持从左到右，B 分支 `operator-order-right-first` 只反转参数绑定
和转换检查顺序，评分仍按原参数位置。共用测试覆盖字符串两个方向、vector 迭代器两个方向、整数、
浮点和混合算术；另跑完整 container 与 algorithm profile。每个场景最终使用两个独立 Release
构建交替执行 7 轮，容器和算法交替执行 3 轮。

| 场景 | 左到右中位数 | 右到左中位数 | 变化 |
|---|---:|---:|---:|
| `string + literal` | 0.3861 ms | 0.3553 ms | -8.0% |
| `literal + string` | 0.2975 ms | 0.3043 ms | +2.3% |
| `iterator + integer` | 0.3762 ms | 0.3798 ms | +1.0% |
| `integer + iterator` | 0.4006 ms | 0.3927 ms | -2.0% |
| 整数加法（未走重载路径） | 0.0171 ms | 0.0176 ms | +2.9% |
| 浮点乘法（未走重载路径） | 0.0135 ms | 0.0138 ms | +2.2% |
| 混合加法（未走重载路径） | 0.0126 ms | 0.0129 ms | +2.4% |
| 上述场景的中位数总和 | 1.5036 ms | 1.4764 ms | -1.8% |
| container 场景中位数总和 | 18.0777 ms | 17.6501 ms | -2.4% |
| algorithm 场景中位数总和 | 63.7982 ms | 63.2160 ms | -0.9% |

右到左不是数量级优化，个别方向仍有小幅负收益，普通算术的漂移也说明不能只看单个样本；但三组
总量均为小幅正收益，且语义测试一致，因此采用该顺序。没有按运算符、类型或参数位置增加特判。

原始日志为 `R:/operator-order-{left,right}-interleaved-*.log` 及对应 container/algorithm 日志；
汇总 JSON 为 `R:/operator-order*-comparison.json`。复用脚本为
`RedPandaIDE/test/resources/stdlib/compare_eval_profiles.py`，用法见测试资源 README。

## 复现

```sh
cmake --build /r/build-redpanda-qt5-release --target test-cppparser --parallel
cd /r/build-redpanda-qt5-release/RedPandaIDE
QT_QPA_PLATFORM=offscreen QT_QPA_FONTDIR=C:/Windows/Fonts \
QT_FORCE_STDERR_LOGGING=1 LC_ALL=C \
REDPANDA_PARSER_STDLIB_TEST=ON \
./test-cppparser.exe --suite=TestCppParserStandardLibrary \
  test_standard_library_string_operator_plus_eval_profile

QT_QPA_PLATFORM=offscreen QT_QPA_FONTDIR=C:/Windows/Fonts \
QT_FORCE_STDERR_LOGGING=1 LC_ALL=C \
REDPANDA_PARSER_STDLIB_TEST=ON \
./test-cppparser.exe --suite=TestCppParserStandardLibrary \
  test_standard_library_parse_baseline
```
