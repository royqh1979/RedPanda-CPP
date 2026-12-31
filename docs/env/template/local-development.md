# 本机开发环境模板

## 1. 使用方式

本模板只记录通用配置方法，不保存任何机器专有路径。复制到 `docs/env/local/AGENTS.local.md` 后填写本机实际值；该文件默认被 gitignore，不得提交。

必须另行阅读 `BUILD.md`；本模板只补充本机环境约定。

## 2. 需要填写的路径

- C/C++ 编译器目录：`<COMPILER_BIN>`（Windows 需确认位数/架构，避免使用系统 `PATH` 中其他 32 位或交叉编译器）
- Qt 前缀：`<QT_PREFIX>`
- 构建目录：`<BUILD_DIR>`（建议内存盘或 SSD 损耗较小的位置）
- 临时文件专用盘/根目录：`<TEMP_DISK_ROOT>`（如内存盘）
- 临时文件专用子目录：`<TEMP_SCRATCH_DIR>`（位于 `<TEMP_DISK_ROOT>` 下的专用子文件夹，独立于系统/测试默认临时目录根层）
- 构建工具路径：`<NINJA_EXE>` 或 `<MAKE_PROGRAM>`（可选 JOM/Ninja 路径）
- clangd：`<CLANGD_EXE>`（可选）
- xmake：`<XMAKE_EXE>`（可选）
- GCC 标准库测试工具链：`<GCC_STDLIB_ROOT>`（可选）
- Clang/libc++ 测试工具链：`<CLANG_STDLIB_ROOT>`（可选）

## 3. 通用构建约定

- Release 和 Debug 使用独立构建目录。
- 构建产物、测试日志、profile CSV 和 `compile_commands.json` 不进入源码仓库。
- 使用内存盘时，重启后必须重新 configure，并重新建立 `compile_commands.json` 链接。
- 完整回归必须先 Release 后 Debug，均构建 `all-test-targets` 并运行 `ctest --output-on-failure`。
- Profile 使用独立 Release 构建，不能复用调试器中的计时。

## 4. 示例（替换占位符）

Windows/MinGW 下先把目标 `<COMPILER_BIN>` 放到 `PATH` 最前，避免系统 `PATH` 中其他位数或其他版本的 `g++`/`gcc`/`windres` 抢先被调用；同时显式传入 C/C++ 编译器路径和构建程序路径。

MinGW Makefiles 示例：

```sh
export PATH="<COMPILER_BIN>:<QT_PREFIX>/bin:$PATH"

cmake -S . -B <BUILD_DIR> \
  -G "MinGW Makefiles" \
  -DCMAKE_MAKE_PROGRAM="<MAKE_PROGRAM>" \
  -DCMAKE_C_COMPILER="<COMPILER_BIN>/gcc.exe" \
  -DCMAKE_CXX_COMPILER="<COMPILER_BIN>/g++.exe" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH=<QT_PREFIX> \
  -DFORCE_QT5=ON

cmake --build <BUILD_DIR> --target all-test-targets --parallel
cd <BUILD_DIR> && ctest --output-on-failure
```

Ninja 示例（需显式指定独立的 `<NINJA_EXE>`）：

```sh
export PATH="<COMPILER_BIN>:<QT_PREFIX>/bin:$PATH"

cmake -S . -B <BUILD_DIR> \
  -G Ninja \
  -DCMAKE_MAKE_PROGRAM="<NINJA_EXE>" \
  -DCMAKE_C_COMPILER="<COMPILER_BIN>/gcc.exe" \
  -DCMAKE_CXX_COMPILER="<COMPILER_BIN>/g++.exe" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH=<QT_PREFIX> \
  -DFORCE_QT5=ON
```

Debug 配置将 `CMAKE_BUILD_TYPE` 改为 `Debug`，并使用对应的 Debug Qt 和构建目录。

## 5. QSynEdit / Parser 可选项

- `QSYNEDIT_BUILD_PROFILE_TESTS=ON`：编译 QSynEdit profiling 用例，默认 OFF。
- `REDPANDA_PARSER_STDLIB_TEST=ON`：启用标准库 Parser 验收，需设置 `REDPANDA_PARSER_STDLIB_MINGW_ROOT`。
- 直接运行标准库测试或 profile 时设置 `LC_ALL=C`，确保编译器输出英文 include 路径标记；CTest 由 CMake 自动设置。
- `REDPANDA_PARSER_DECLARATION_PROFILE=ON`：启用声明级细分计时，默认 OFF。
- 其它选项以根目录 `CMakeLists.txt` 和 `BUILD.md` 为准。

## 6. clangd

构建时启用 `CMAKE_EXPORT_COMPILE_COMMANDS=ON`，再将构建目录中的 `compile_commands.json` 链接到源码根目录。构建目录被清理后需重新生成并建链。

## 7. 临时文件目录约定

- **所有临时性内容统一放在指定临时盘 `<TEMP_DISK_ROOT>` 下**（本机通常指定内存盘）：包括实验构建目录、临时脚本、patch 草稿、临时二进制副本、单次测试/profile 日志与 CSV、临时对照输出、临时 worktree 等，不放到其他数据盘或仓库目录里。
- 构建目录建议放 `<TEMP_DISK_ROOT>` 下的任务专用目录（如 `<TEMP_DISK_ROOT>/<task>-rel`、`<TEMP_DISK_ROOT>/<task>-dbg`）；不覆盖或借用用户的主构建目录、既有 Release/MinSizeRel 构建目录做实验。
- 非构建类的临时文件统一放入专用子目录 `<TEMP_SCRATCH_DIR>`（位于 `<TEMP_DISK_ROOT>` 下），不散放在临时盘根目录、仓库根目录或默认系统临时目录根层（即使 `/tmp` 映射到临时盘，也只使用其下的专用子文件夹）。
- Python/脚本内创建临时目录时使用显式指定 `<TEMP_SCRATCH_DIR>` 的 `tempfile.TemporaryDirectory(dir=...)`，不依赖默认系统临时目录。
- 不得直接占用或清理测试/系统正在使用的默认临时目录；临时目录使用独立专用子文件夹。任务收尾或分支合并清理临时构建产物前，先确认所有后台构建/测试/profile 任务已结束，不误删主构建目录或基线产物。
- 后台任务运行期间不得移动或编辑它正在写入的日志或正在执行的脚本本身；外部 worktree 与 CMake 构建目录保留在各自位置。
- 用户明确要求保留到指定参考目录（如源码参考目录）的第三方参考源码不属于临时内容，保留在该指定位置；由本任务额外解出、仅用于临时查阅且未被要求保留的文件按临时内容处理并放临时盘。
