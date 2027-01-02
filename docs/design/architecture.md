# Red Panda C++ 总体设计与模块文档

## 1. 文档职责

本文是项目设计总入口，说明主要模块及各自设计文档。`AGENTS.md` 只链接本文，不再逐项罗列模块文档。

各模块文档应描述当前设计、职责边界、关键约定和必要的实施留痕；具体修改历史以 git 提交为准。

## 2. 模块划分

- `RedPandaIDE/`：IDE 应用、项目、编译运行、调试、设置和界面。
- `RedPandaIDE/src/parser/`：C/C++ 预处理、声明解析、语句模型、类型推导和表达式求值。
- `libs/qsynedit/`：文档模型、编辑、布局、绘制、语法高亮、折叠和搜索。
- `RedPandaIDE/src/search/`：文件搜索与已选结果替换。
- `RedPandaIDE/src/refactor/`：语义引用查找与重命名。
- `libs/redpanda_qt_utils/`：共享 Qt 工具。
- `libs/lua/`：上游 Lua 运行时，保持与上游一致。
- `addon/`、`tools/`、`packages/`、`platform/`：插件、辅助工具、打包与平台支持。

## 3. 模块设计文档

### QSynEdit

- `qsynedit/qsynedit-design.md` — 组件职责、Document、View、Syntaxer 与编辑约定。
- `qsynedit/qsynedit-wordwrap-plan.md` — 自动换行与全局映射。
- `qsynedit/qsynedit-multiview-analysis.md` — 多视图分析。
- `qsynedit/qsynedit-incremental-layout-design.md` — 增量布局与 max width。
- `qsynedit/qsynedit-pending-layout-incremental-design.md` — pending 行集合增量维护。
- `qsynedit/qsynedit-bulk-setline-layout-design.md` — 大批量 SetLine 布局。
- `qsynedit/qsynedit-fold-editing-design.md` — 折叠显示、光标与编辑规则。
- `qsynedit/qsynedit-comment-fold-design.md` — 多行块注释折叠及有序注释事件。
- `qsynedit/qsynedit-bulk-fold-delete-design.md` — 折叠块批量删除。
- `qsynedit/qsynedit-delete-reparse-design.md` — 删除后的重解析范围。
- `qsynedit/qsynedit-bulk-insert-deferred-design.md` — 批量插入 deferred 重解析。
- `qsynedit/qsynedit-reparse-loop-design.md` — 重解析内循环与内外接口分层。
- `qsynedit/qsynedit-semantic-highlight-plan.md` — 语义高亮计划。
- `qsynedit/qsynedit-design.md` 4.5 节 — Document 行级 token 缓存现状与约定；第一阶段执行方案归档见 `qsynedit/history/qsynedit-token-cache-design-2026-12-31.md`。
- `qsynedit/qsynedit-token-cache-research.md` — Qt RichText 与 Scintilla 在词法结果存储、绘制消费、缓存与线程预算上的调研记录。
- `qsynedit/qsynedit-text-storage-model-research.md` — 文本存储模型（行模型、gap 流、Piece Tree/Rope、阈值行内 gap）与主流编辑器选型调研。
- `qsynedit/qsynedit-exporter-design.md` — HTML/RTF 导出、带格式复制的测试与兼容性约定。
- `qsynedit/qsynedit-indent-tab-design.md` — 现行缩进与 Tab 设计（按文档缩进类型与宽度，含自动检测与手动切换）；`qsynedit-indent-tab-size-plan.md`、`qsynedit-indent-always-use-spaces-plan.md` 为未实施留痕备选方案；本次按文档缩进风格方案的归档见 `qsynedit/history/qsynedit-indent-style-design-2026-12-29.md`。

### Editor 生命周期、自动保存、提示与补全、代码重排

- `editor/editor-auto-save-design.md` — 自动备份职责、EditorManager 自动保存及测试环境隔离。
- `editor/editor-completion-design.md` — 补全词法区域、输入语境、声明名分析与统一分派。
- `editor/editor-parser-hint-design.md` — Parser Hint 的完整调用求值、最终绑定签名及回退。
- `editor/code-reformat-design.md` — 现行内置 C/C++ 代码重排设计：主程序侧 `CodeFormat` 行 token FSM、三层空白编辑与不变式、`SemanticHints` 快照与 parser 缺失/语法错误回退、手动重排/选区重排回写、交互触发策略（回车/粘贴/拖放/行首 `{}`/`#`/`:`/`*` 共 6 个场景各自独立的开关与自动缩进/自动排版/不变动作）、空行压缩与分类定义后空行规则、三态空格选项及 Code Formatter 单页（顶部样式预设 + 4 个分项 Tab + 共享高亮预览）设置页。
- `editor/history/code-reformat-plan-2027-01-02.md` — 内置代码重排实施方案与选型留痕（2027-01-02 已完成并归档）。
- `editor/history/completion-context-analysis-2026-12-08.md` — 补全语境重构的逐项分析与实施边界。
- `editor/history/resolved-parser-hint-2026-12-08.md` — Parser Hint 最终绑定签名实施方案。

### Parser / C++ 语义

总入口与阅读顺序见 `parser/README.md`。

- `parser/cppparser-design.md` — 声明解析、Statement、作用域、导航与逐 TU 查询。
- `parser/cpppreprocessor-design.md` — 预处理、边界、ReplayRecord、失效与缓存。
- `parser/cpptype-evaluation-design.md` — 类型推导、模板绑定与表达式求值。
- `parser/statement-design.md` — Statement 类系、所有权、occurrence、失效、namespace 与可见性。
- `parser/parser-lifecycle-design.md` — 状态分类、并发、所有权、Editor 关闭和应用退出。
- `parser/implementation-review.md` — 当前未解决的文档/实现不一致及历史审查索引。
- `parser/testing/syntax-coverage.md` — 语法支持状态、限制与测试证据。
- `parser/testing/replay-scenarios.md` — Replay 与失效场景清单。
- `parser/testing/public-api-baseline.md` — C/C++ 公开接口独立基准与 eval profile。
- `parser/proposals/` — 尚未成为现状实现的方案与后续计划。
- `parser/history/` — 已完成实验和历史交接材料。

### 搜索与重构

- `search/search-replace-design.md` — 搜索替换、文件搜索与已选结果替换。

### 试题集

- `problems/problemset-testing-design.md` — 试题集测试脚手架、输出比对规则与大文件优化约束。

## 4. 相关文档

- 性能基线、报告、结果与工具：`../profile/README.md`。
- 环境模板：`../env/template/local-development.md`。
- 本机配置：`../env/local/AGENTS.local.md`（默认不提交）。
- 更新日志：`../reference/NEWS.md`。
