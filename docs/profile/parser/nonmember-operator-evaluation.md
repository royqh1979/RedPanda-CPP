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
