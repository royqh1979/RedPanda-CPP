# 查找、替换与引用查找优化 Profile 结果

## 1. 环境与测量方法

- 工具链：MinGW GCC 8.1.0（`D:/qt/mingw64`），Qt 5.15.19 静态库 Release，基准程序以 `-O2 -std=gnu++17` 编译。
- 运行环境：Windows 11 x86_64；模态进度条基准使用 Qt `offscreen` QPA 插件直接运行可执行文件（不在 gdb 下计时）。
- A/B 方法：通过配套脚本 `run_profile.py` 用 `git show <baseline>:<path>` 提取基线源码（默认基线提交 `c82643f1`）与当前工作区生产源码分别编译成两个独立可执行文件，**不 stash、不切分支、不改工作区**。两个可执行文件背靠背交错运行（默认 5 轮），每个进程内部再独立重复多次并去前 2 次取中位数，脚本对多轮结果取中位数。
- 正确性约束：所有场景的匹配数、`sink` 累加和或结果指纹在 A/B 两侧必须完全一致，否则数据无效。

## 2. Find References 词法扫描与合并优化（已合并）

场景：60 个 TU 共享一个头文件，两个已编译 exe 同目录背靠背交错各跑 4 轮，去前 2 轮取中位数；匹配结果指纹逐次一致。

| 场景 | 指标 | 基线 | 优化后 | 变化 |
| --- | --- | ---: | ---: | ---: |
| 高密度引用（头内 800 处 `benchGlobal`，共 921 处引用） | 中位数 ms | 961.3 | 706.7 | **−26.5%** |
| 稀疏引用长头（头内 1500 行其它声明、仅 2 处目标引用） | 中位数 ms | 540.85 | 311.55 | **−42.4%** |

结果指纹分别为 `6607511e47c9bb89`（count=921）与 `173bb8e4583584a3`（count=62），优化前后完全一致。优化点：不创建临时 `Editor` 控件、词法扫描每文件一次缓存候选、各 TU 仅做语义解析、合并用哈希去重替代 O(M²) 双重循环。

## 3. Find in Files 进度节流与去重 `processEvents`（已合并）

场景：8,000 个模拟搜索单元，固定工作量基线（`workOnlyMs` 纯 CPU 工作量中位数约 0.69ms，不含任何进度对话框），模态 `QProgressDialog`（`WindowModal`）。旧路径每项执行 `setValue` + `setLabelText` + 显式 `processEvents`；新路径用 `SearchProgressThrottle(60)` 按 60ms 节流并去掉显式 `processEvents`（模态 `setValue` 内部已调用 `processEvents`）。

| 指标 | 基线（before 侧中位数） | 优化后（after 侧中位数） | 变化 |
| --- | ---: | ---: | ---: |
| 纯工作量基线 `workOnlyMs` | 0.70 | 0.69 | 基线一致 |
| 带进度对话框循环 `oldLoopMs`（对照） | 230.4 | 224.2（after 进程内仍跑旧写法对照） | 一致 |
| 带进度对话框循环 `newLoopMs` | —（before 进程内 `newLoopMs` 跑旧写法为 229.6ms） | **0.19** | **约 −99.9%** |
| 进度刷新次数 `newUpdates` | —（before 进程内为 8,000） | **1**（快循环 60ms 内仅 1 次） | −99.99% |

含义：旧写法给 8,000 个快速单元额外叠加了约 222ms 纯进度 UI 开销；新写法在极快循环里只叠加约 0.12ms。在较慢的真实文件搜索下，进度刷新次数也不随文件数线性增长，而上限约为每 60ms 一次；`wasCanceled` 仍逐文件/目录检查，取消响应延迟有界。注意本测试未含后台线程化（明确不做）。

## 4. `BasicSearcher` pattern 引用返回与 `baseCommand` 视图

场景与结果由 `run_profile.py` 复现（基线 `c82643f1` vs 当前工作区，5 轮交错中位数）：

| 场景 | 指标 | 改前 | 改后 | 变化 | 正确性核对 |
| --- | --- | ---: | ---: | ---: | --- |
| `FileSearchEngine::searchText` 忽略大小写（4,000 行文本） | `ciMs` | 1.336 ms | 1.087 ms | **−18.6%** | 两侧命中均 6,000 |
| `FileSearchEngine::searchText` 大小写敏感 | `csMs` | 0.560 ms | 0.415 ms | **−25.9%** | 两侧命中均 4,000 |
| `BasicSearcher::findAll` 单行密集匹配（500 组 `ab` × 3,000 次） | `denseMs` | 36.093 ms | 34.126 ms | **−5.5%**（同批另一次测量 39.28→33.13，−15.6%） | 两侧 `sink` 均 13,500,000 |

`baseCommand` 在进程内对比旧字符串版本与新 `QStringView` 版本（各 50 万次，5 轮中位数）：两侧 `sumOld` 与 `sumNew` 均 18,900,000（结果一致）：

- 同进程旧版 `baseCommandOld` 中位数约 **13.2–13.7 ms**，新版 `baseCommandNew` 约 **2.6–2.7 ms**，加速 **约 −80%**（脚本实测两轮输出 −80.23% / −80.55%）。

## 5. 已撤回的负优化记录：`displayLineText` 无 Tab 预扫

曾尝试在 Find in Files 结果行显示文本前加 `contains('\t')` 预扫，以避免“`replace` 触发 detach”。实测（每进程 400,000 次无 Tab 行，连续 12 轮 A/B 稳定复现）：

| 写法 | 无 Tab 中位数 |
| --- | ---: |
| 原写法 `QString s = line; s.replace('\t',' ');` | **4.71 ms** |
| `displayLineText`（先 `contains('\t')` 再 `replace`） | **5.7 ms（约 +21%）** |

原因：Qt5 的 `QString::replace(QChar, QChar)` 内部先扫描目标字符，未命中时直接返回、**本身不会 detach**；额外加 `contains` 预扫导致无 Tab 行白扫两遍。因此该 helper 与对应测试已完整撤回，恢复原两行赋值与 `replace`，不保留无收益改动。

## 6. 配套 Profile 工具说明

工具位置（仓库内测试资源，会由 `test-resources` 目标复制到测试运行目录）：

- `RedPandaIDE/test/resources/search-profile/bench.cpp` — 独立基准主程序，提供 `search` / `progress` / `base` 三个场景模式。`AFTER_BUILD` 宏区分基线侧与新侧的进度更新写法（基线侧跑旧进度写法，新侧跑 `SearchProgressThrottle`）；`search` 模式两侧都调各自编译的 `FileSearchEngine` 和 `BasicSearcher`；`base` 模式在进程内对比 `baseCommandOld` 与 `baseCommandNew`。
- `RedPandaIDE/test/resources/search-profile/run_profile.py` — 构建、提取基线源码并交错运行 A/B 的 Python 脚本。

### 用途与依赖

- **用途**：在不改动仓库工作区状态的前提下，对指定 git 提交（默认 `c82643f1`）与当前工作区做搜索器、Find in Files 进度、`baseCommand` 的可重复 A/B 计时。
- **依赖**：Python 3（仅用标准库 `argparse/json/os/pathlib/re/shutil/statistics/subprocess/sys`）；已配置并构建过 `test-file-search` 目标的 Qt5 Release CMake 构建目录（脚本从该目标 `flags.make` 与 `includes_CXX.rsp`、`linkLibs.rsp` 读取编译器、宏定义、include 路径和静态链接参数，不硬编码个人路径）；`git` 可用。若构建目录存在 Qt5 offscreen 平台插件 `_Import.cpp.obj` 会自动加入链接。
- **限制**：当前脚本链接参数取自 Qt5 静态 Release `test-file-search` 的 `linkLibs.rsp`（主要面向 Windows MinGW Qt5 静态构建环境）；切换构建类型或不同 Qt 库布局需指向匹配构建目录。测进度条场景依赖 `offscreen` QPA 插件（无显示环境也可跑）。

### 输入与参数

命令行参数：

- `--build-dir`（必填）：已构建 `test-file-search` 的 Release CMake 构建目录；
- `--baseline`（可选，默认 `c82643f1`）：作为改前基线的 git 提交哈希；
- `--work-dir`（必填）：存放临时源码、`bench.exe`、日志和 `summary.json` 的临时目录（可放 `R:\Temp\...`）；
- `--repo-root`（可选，默认按脚本所在位置自动推导仓库根）；
- `--rounds`（可选，默认 5）：交错 A/B 轮数（每轮 before、after 各跑一遍全部场景）。

### 输出

- 终端逐指标打印 `before` 中位数、`after` 中位数和 `delta%`，并额外打印同进程 `BASE in-process` 旧/新 `baseCommand` 对比；
- `<work-dir>/raw.txt`：每次运行的原始输出；
- `<work-dir>/summary.json`：聚合中位数与百分比汇总（JSON）。

### 运行命令

Windows Git Bash 示例（先把 MinGW 与 Qt 静态工具链 bin 放到 `PATH` 前面，保证子进程 DLL/运行库解析）：

```bash
export PATH="/d/qt/mingw64/bin:/d/qt/qt5-static-64/bin:$PATH"
python RedPandaIDE/test/resources/search-profile/run_profile.py \
  --build-dir R:/build-redpanda-qt5-release \
  --work-dir R:/Temp/search-profile-run \
  --baseline c82643f1 \
  --rounds 5
```

运行完成后可删除 `--work-dir` 目录清理临时可执行文件与日志。
