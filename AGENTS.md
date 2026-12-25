# Red Panda C++ — Agent 规则与文档索引

## 1. 项目约定

- Red Panda C++ 是跨平台 C/C++/GNU 汇编 IDE，使用 C++17 和 Qt（Qt 6.8+ 或 Qt 5.15），许可证为 GPL v3+。
- 版本号以 `version.json` 为准，构建号由 `git rev-list HEAD --count` 生成。
- 主构建系统为 CMake，Xmake 也在 CI 中使用；qmake 工程仅作遗留兼容。权威构建说明见 `BUILD.md`、`BUILD_cn.md`、`BUILD_ru.md`，不要凭空创造构建步骤。
- 新增受特性开关控制的源文件时，必须同步登记到 `RedPandaIDE/CMakeLists.txt` 对应 `if(...)` 块及 `RedPandaIDE/xmake.lua` / 根目录 `xmake.lua`。
- `libs/lua/lua/` 必须与上游 Lua v5.4.6 保持一致，不得本地打补丁。

## 2. 文档目录规则

- `AGENTS.md` 只保存长期规则和顶层索引，不堆叠具体设计、profile 数据或本机命令。
- 根目录保留 `README*`、`BUILD*`、`AGENTS.md`、`NEWS.md`、`Contributors.md` 和 `PRIVACYPOLICY.md`，便于用户直接查找；内部设计、性能和环境文档放入 `docs/` 子目录。
- `docs/design/`：现状、约定、算法和实施方案，按模块组织。
- `docs/profile/`：性能基线、报告、结果与配套工具，按模块组织。
- `docs/env/template/`：不含机器专有路径的环境模板；`docs/env/local/`：本机实际配置，默认不提交。
- 设计文档描述现状和约定，具体修改记录写入 git 提交信息，不放进设计文档。
- 更新文档前必须整体重读该模块的现有设计，并更新职责匹配的现有文档；不得只按当前话题把内容堆到入口或方案文档。
- 已完成或已实施的优化/实现方案不得继续作为当前设计或待办方案保存；文档添加 `YYYY-MM-DD` 完成时间戳并移入对应模块的 `history/`，当前设计只保留核实现状。
- `AGENTS.md` 使用中文；代码注释和 git 提交信息使用英文；其它文档语言随已有文档。
- 完成用户可见功能或修复时，更新 `NEWS.md` 当前版本节，不记录开发过程中临时引入又修复的问题。
- 修改目录职责、构建选项、测试命令或上述规则时，同步更新本索引及相关文档。

## 3. 代码与资源约定

### Bug 修复流程

- 修复 Bug 前必须先完整阅读相关实现、定位根因并收集证据（最小复现、失败断言、调用链、日志或修改前后对照等），不得凭熟悉程度猜测原因。
- 先向用户汇报根因及证据；用户确认根因后再设计方案，用户确认方案后才可修改代码。
- 修改或测试过程中发现既有、范围外或需要扩大设计的新问题时，必须及时汇报并暂停相关修改，等待用户确认其与当前任务的关系及处理方向；不得自行扩大范围或打补丁继续。本次新实现或新测试自身写错（包括夹具遗漏、错误断言和实现未符合已确认方案）可直接纠正，无需等待确认。
- 避免补丁式修改：修正应落在根因和对应职责边界上，不得为了通过测试而删除合法场景、迎合错误预期或叠加局部特判。

### 设计与审核 Sub-agent

- `.kimi-code/agents/` 定义了项目级 sub-agent：`designer`（制定/修订设计文档与测试先行计划，只写 `docs/`）、`reviewer`（K3.1 Pro 审核者，只读审核设计与实现）和 `reviewer-k3`（K3 审核者，职责与 `reviewer` 对称）。Kimi Code 的 agent frontmatter 不支持 `model` 字段，模型通过用户 `config.toml` 的 `[secondary_model]` 候选池在派发时用 `model` 参数指定（`reviewer` 用 `kimi-code/k3.1-pro`，`reviewer-k3` 用 `kimi-code/k3`）。
- **平行双审与上下文压缩**：每次正式审核前，主 Agent 先把审核范围（commit 区间或工作区 diff）、已确认决策/硬约束（不含主 Agent 自己的疑点预设或倾向性分析）和验证证据位置压缩成一份简短「审核简报」（附绝对仓库路径；内容较长时写入工作区外的临时文件），再将**同一份简报**在同一轮消息里并行派发给 `reviewer`（`model="kimi-code/k3.1-pro"`）和 `reviewer-k3`（`model="kimi-code/k3"`）。两者独立审查、互不看对方结论；主 Agent 汇总两份报告，对分歧点回到代码证据核实后向用户汇报，不得简单折中掩盖 Blocker。
- 主 Agent 派发 `designer` 等其它任务时也必须提供完整背景（用户已确认决策、硬约束、相关文档与文件路径）；sub-agent 不共享主 Agent 对话历史。多候选模型池下派发子任务须显式传 `model`（普通子任务传 `inherit` 跟随主模型）。
- **每次工作前先压缩上下文（用户硬规则）**：三个专用 sub-agent（`designer`、`reviewer`、`reviewer-k3`）**每次**接受新任务（含修订、复审、重审）都必须以原生 `Agent(subagent_type=..., model=...)` **全新实例**派发，**严禁 `resume`**（每次全新实例即压缩上下文）。派发前先在工作区外的临时目录写一份简短中立、无倾向性的压缩简报文件（任务目标、范围/文件清单、已确认硬约束、需核实/验证的条目清单），prompt 只附简报绝对路径和极短指令。平行双审在同一轮消息里并行发起两个前台 `Agent` 调用（`reviewer` 用 `model="kimi-code/k3.1-pro"`，`reviewer-k3` 用 `model="kimi-code/k3"`）。仅当运行环境原生 `Agent` 不支持 `model` 参数时，才用外部备用脚本 `python tools/agent-dispatch/run_agent.py`（`run --role <角色> --brief <简报路径>` 或 `dual-review --label <名> --brief <简报路径>`）启动全新 `kimi -p` 进程。
- 设计任务先由 `designer` 起草/修订；任何提交前（含设计文档提交）都必须按第 8 节“先主 Agent 自审、通过后平行双审”的顺序门禁审查实际改动。
- **每步“先设计审核、后编码”门禁**：每个实现步骤（或拆出的子步骤）在写任何测试/生产实现代码前，必须先由 `designer` 产出或修订该步骤的详细接口、算法与测试落点设计 → 交 `reviewer` 和 `reviewer-k3` 平行双审设计 → 两人均无未解决 Blocker/Major 后才允许进入测试先行编码。设计审核不通过时由 `designer` 修订并复审通过后再编码，不得带着未通过的设计直接编码或打补丁绕过。
- Sub-agent 的通过结论不替代用户确认：根因、设计方案及扩大范围的问题仍须主 Agent 向用户汇报并获确认后才动手或提交。审核发现的新问题及时汇报，主 Agent 不得自作主张打补丁掩盖。

### 代码与文档

- 使用 Qt 惯用法（signals/slots、用户可见字符串 `tr()`、QObject 父子所有权）。
- 新代码与所在文件现有命名、结构和行尾风格保持一致；仓库没有统一的 `.clang-format` / `.editorconfig`。
- `RedPandaIDE/src` 新类通过 `target_qt_plain_cpp`、`target_moc_classes`、`target_ui_classes` 注册。
- 资源通过 `target_embed_resources` / `target_embed_translations` 管理，不手写 `.qrc`。
- 特性代码及其 `#include` 使用 `ENABLE_LUA_ADDON`、`ENABLE_SDCC`、`ENABLE_VCS` 条件编译。
- Lua 插件 API 使用 Teal 标注，修改前核对 `addon/defs/*.d.tl` 和调用方。
- 不提交密钥、凭据或本机专有配置；执行外部工具和不可信代码时优先复用 `src/utils/escape.*`。

### Lambda / 槽寿命

- `connect()`、`QTimer::singleShot()` 等以 lambda 作槽时必须传入合适的 QObject context，且连接寿命不得超过其捕获对象寿命。
- 不得用 `&` 引用捕获局部变量供长命连接使用；需要写回局部变量时，使用与局部变量同生命周期的局部 QObject context，或在返回前显式 `disconnect`。
- 按值捕获的裸指针必须明显比 context 长寿，优先捕获值类型或 `shared_ptr`。

## 4. 构建与测试规则

- 测试使用 Qt Test，CTest 已接入根目录构建。
- 完整回归必须先 Release 后 Debug，分别执行 `all-test-targets` 和 `ctest --output-on-failure`；两种构建均通过才算完成。
- 测试按被测组件职责放入对应 Suite 和文件，不得因链接方便混放：
  - Parser：`RedPandaIDE/test/` 的 `test-cppparser`；
  - Editor：`test-editor`；
  - Widgets：`test-widgets`；
  - 文件搜索与替换：`test-file-search`；
  - 语义引用与重命名：`test-refactor`；
  - 试题集与输出验证：`test-problemset`；
  - QSynEdit/Syntaxer：`libs/qsynedit/test/` 的 `test-qsynedit`。
- Parser 组件和集成测试统一由 `test-cppparser` 执行，可用 `--suite=类名` 筛选。
- 调试形成的有效验证场景必须保留为正式断言，不得修完后删除。
- 不得因测试不符合当前实现或预设而丢弃场景；先判断是否存在新合法场景或实现 bug。夹具错误只能修正错误部分，并保留原场景或增加等价回归测试。
- 测试/profile 配套 Python 脚本、汇总和对比工具必须随对应测试 resource 存入仓库，并在专门文档中记录用途、依赖、输入输出和运行命令，不得只放临时目录或用完即弃。
- 性能测量直接运行 Release 可执行文件，不在 gdb 下计时；优先使用已扣除子阶段的 self-time，不能把 inclusive 时间相加。
- 所有 Parser 相关修改在收尾时都必须提供标准库 Parse profile 和验证结果；至少报告编译器/标准库、完整 Parse 总耗时、各阶段耗时、Statement 数量和测试结果。已有同场景基线时同时报告对比变化。
- 性能优化逐项实施：独立分支 → 设计文档 → KISS/范围审核 → 测试保护 → 严格范围编码 → 专项和全量回归 → 同场景 profile → 审核迭代 → 结果总结与提交。存在多个值得验证的方案时分别建分支比较。完成审核后可合并回 `document-edit-profile`；合并到 `master` 和推送仍需明确授权。

## 5. 环境与工具索引

- 构建指南：`BUILD.md`、`BUILD_cn.md`、`BUILD_ru.md`。
- 通用本机环境模板：`docs/env/template/local-development.md`。
- 本机实际环境：`docs/env/local/AGENTS.local.md`（gitignore，不存在时先复制模板）。
- `AGENTS.local.md` 及其它本机文件不得提交；R: 内存盘内容重启后失效，构建目录需重新配置。

## 6. 总体设计与 Profile 索引

- `docs/design/architecture.md` — 总体设计及全部模块设计文档索引。
- `docs/profile/README.md` — 性能基线、报告、优化结果与工具索引。

## 7. 参考资料索引

- `NEWS.md` — 更新日志。
- `Contributors.md` — 贡献者。
- `PRIVACYPOLICY.md` — 隐私政策。

## 8. Git 与安全规则

- 大的计划性改动必须在独立分支进行，不直接在 `master` 上工作。
- 修复 bug 后先报告根因和方案，得到确认再提交；提交信息使用英文。
- **提交前审核门禁（固定顺序：先自审，再独立审核）**：任何 `git commit` 执行前必须依次完成：① **主 Agent 自我审核**——通读待提交完整 diff 与相关上下文，核对范围、接口兼容、测试覆盖、构建注册和项目约定；自审发现的问题先修正并完成必要验证，自审不通过不得派发 sub-agent。② **独立审核**——自审通过后再由独立审核 sub-agent 审查实际 diff 与相关上下文（默认按平行双审由 `reviewer` 和 `reviewer-k3` 审查），主 Agent 自审不能替代独立审核。存在未解决的 Blocker 或 Major 问题不得提交；确有分歧或需豁免时须先向用户说明并取得明确同意。审核结论不替代用户对根因/方案的确认，也不构成合并或推送的授权。
- 合并到 `master` 或推送前必须获得明确授权，不得擅自执行。
- 不得提交密钥、`.env`、SSH 私钥或本机专有配置；构建产物不进入仓库。
