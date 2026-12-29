# Editor Parser 归属与 Reparse 职责划分审计及实施方案（历史归档）

> 完成时间：2026-12-29。全部已确认方案已实施并合入，Release/Debug 完整门禁与标准库 Parse profile 均已通过（见 `docs/profile/parser/bits-stdcpp-parse-baseline.md` 第 18 节）。
> 本文仅作历史审计与决策过程归档保留：其中的讨论过程、待确认清单和部分被后续定案取代的中间方案（如 T10 早停、P10 方案 B、T6 中过渡性双 parser 处理等）不代表最终现状；现行约定以 `docs/design/parser/parser-lifecycle-design.md` 等现状设计文档及代码注释为准。

## 1. 背景与已复现根因

`test-widgets` 的 `TestWidgets::test_editor_color_scheme_demo_parser_is_self_contained`（`RedPandaIDE/test/test_widgets.cpp:2028`）在 Qt 6.12.1 高并发压测下偶发失败（8 路 offscreen 1600 轮失败约 9~10 次，0.5% 左右），表现为 `findStatement("iostream_value")`（5 次）或 `findStatement("conio_value")`（4~5 次）返回空，单槽连跑 8000 次 0 失败。

临时探针抓取的现场（探针已 `git checkout` 还原）证明：

1. `EditorColorSchemeWidget` 构造函数第 100 行 `ui->editDemo->replaceContent(...)` 把行数从 1 改成 20，触发 `Editor::onStatusChanged`（`editor.cpp:1755`）→ `Editor::reparse()` → `parseFileNonBlocking`，创建一个后台 `CppFileParserThread`（`ctx=""`，与测试一致）。
2. 主线程紧接着同步执行 `parseFileBlocking` #1、`resetForReuse()`、`addIncludePath`、`parseFileBlocking` #2。第 2 次阻塞解析已正确建好 `iostream` 和 `conio.h` 各 1 条语句（`atEnd=true, stop=false`），随后 `mParsing=false`、`mBlockingWaiters` 减到 0。
3. 高负载下该后台线程在两次阻塞解析全部结束后才被 OS 首次调度（日志中 `parseFileNonBlocking create` 到 `thread run start` 之间隔着主线程两轮完整解析）。
4. 后台线程进入 `parseFile` 时 `mBlockingWaiters` 已归零，置 `mParsing=true` 后进入 `doParseFile`，立即命中 `early-skip` 返回 false（不实际重扫），几微秒后又置回 `mParsing=false`。
5. 主线程恰在这几微秒窗口内执行 `findStatement`，因 `findStatement` 入口检查 `if (mParsing) return nullptr;` 拿到空而失败。

## 2. 已确认的职责原则（用户拍板）

- **P1**：`Editor` 默认不持有/不创建 parser，也不通过 `mGetCppParserFunc` 自己拉取 parser。`Editor` 只被动接收外部 `setCppParser(PCppParser)` 注入的 parser（允许为 `nullptr`）。
- **P2**：主窗口编辑器的 parser 由 `EditorManager` 负责分配与更换。
- **P3**：widget 和 test 里的 parser 由 widget / test 自行创建、注入、管理。`editDemo` 保留由 `EditorColorSchemeWidget` 自管的独立 parser，原因：配色预览中的语义色（`SYNS_AttrFunction`/`Class`/`Variable`/`LocalVariable`/`GlobalVariable` 等映射到 `StatementKind`，见 `colorscheme.cpp:710–755`）在 `Editor::prepareHighlightToken`（`editor.cpp:1277` 起）中依赖 `mParser` 的语句解析结果；无 parser 时只剩词法高亮，`editDemo` 会丢失这些配色项的展示。
- **P4**：`reparse` 职责由 `Editor` 自己负责（`Editor::reparse()` 是执行入口，自身编辑/setter 引起的自动 reparse 由 `Editor` 自己触发）；菜单/action 的显式强制 reparse 由外部直接调 `editor->reparse()`。`EditorManager` 不接管 parser 的执行逻辑。
- **P5**：现有外部 reparse 必须逐一核实其作用，不能盲目统一；所有职责调整都要补齐测试覆盖。
- **P6（已确认）增加 `Editor` 自动 reparse 开关，标准使用序列为「保存开关状态 → 关 → 恢复开关状态 → reparse」**：
  - 命名与项目现有 `setAutoBackupEnabled` 风格一致：`autoReparseEnabled()` / `setAutoReparseEnabled(bool)`，默认 `true`。
  - 语义：**开关只抑制 `Editor` 内部由状态变化自动发起的 reparse（`onStatusChanged` 路径等），不抑制外部显式调用的 `Editor::reparse()`**。`reparse()` 仍检查既有的 parser 门控（`mParser` 非空、`mParser->enabled()` 等），但不看 `autoReparseEnabled`。
  - 标准用法（用 `finally` 或局部 RAII/作用域保证第 3 步一定执行）：
    1. 保存 `const bool old = e->autoReparseEnabled();`
    2. `e->setAutoReparseEnabled(false);` 后执行替换/批量修改（期间所有自动 reparse 一律不发出，不靠调用点自己判断 `mLineCount` 等状态）；
    3. 恢复 `e->setAutoReparseEnabled(old);`（恢复原状态而非盲目置 true，嵌套或外层已关闭时安全）；
    4. `e->reparse();`（显式执行这一次，手动调用不受开关限制，因此第 3 步恢复为 false 时第 4 步也不会被静默吞掉）。
  - `Editor` 内自带显式 `parse`/`doReparse` 参数的接口（`setFileType(..., parse)`、`loadFile(..., parse)`、`save(..., doReparse)`、`reformat(doReparse)`）继续用各自参数控制是否调 `reparse()`，不混用该开关。
  - `onStatusChanged` 自动分支检查 `mAutoReparseEnabled`；同时消除该分支内「先 `mCurrentLineModified=false` 调 reparse，末尾又遇 `Modified` 标志把 `mCurrentLineModified` 置回 true，导致下一次 `CaretY` 再自动多解析一次」的问题。
  - `EditorManager` 的 `beginUpdate()`/`endUpdate()` 在最外层（`mUpdateCount` 0↔1）用同一开关做批量抑制，并在结束时**逐 editor 恢复进入批量前保存的原 `autoReparseEnabled` 状态**（不强行全置 true）。
  - 不复用 `mParser->setEnabled` 做临时开关（其 `setEnabled(false)` 会调 `resetForReuse` 清空 AST/include/宏并关闭补全/语义高亮/ClassBrowser，`setEnabled(true)` 不恢复配置；全仓仅 `Project::create` 填模板前用一次，配置恢复依赖 `reconfigureParser`；`mEnabled` 无锁跨线程读写不安全）。关开关前已 spawn 的后台迟到线程问题见待确认项 T10。
- **P7（已确认）普通文件 `openFile`/`openFiles` 做成 `EditorManager` 接口，删除 `mOpeningFiles`，`newEditor` 补空值保护以支持测试**：
  - `EditorManager` 新增公开接口 `openFile(...)` 和 `openFiles(...)`（普通文件打开逻辑：未打开/已打开分支、编码与 `newEditor` 调用、激活与 parser 分配配合、批量内合并抑制与收尾解析）。manager 用自己的批量计数 `mUpdateCount`（`beginUpdate`/`endUpdate`）+ P6 的 `autoReparseEnabled` 统一管批量抑制，不依赖 `mOpeningFiles`（`mOpeningProject` 也随后按 P8 一并删除）。
  - 批量接口形态（P8 确认）：`EditorManager` 定义轻量打开描述结构 `EditorOpenRequest`（含 filename、encoding、fileType、contextFile、newFile、目标面板 `page`（`QTabWidget*`，与 `newEditor` 参数一致），以及可选的布局恢复参数/同步应用回调，供光标/滚动/只读等恢复在批量内、解析前应用），并提供两个重载：`openFiles(const QList<EditorOpenRequest> &, ...)` 为唯一批量实现，`openFiles(const QStringList &)` 为把文件名转成默认 `EditorOpenRequest` 的便捷重载。让普通多文件打开、`openProject` 布局打开、`loadLastOpens` 恢复会话三者共用同一份批量与收尾解析逻辑。
  - `MainWindow` 保留同名薄包装兼容现有约 30 处调用方（签名不变）：
    - `MainWindow::openFiles`：先检查列表中是否有工程文件（`FileType::Project`），有则分流调 `openProject(file)` 并直接 return（不再由外层 `finally` 额外补一次跨界 reparse）；普通文件列表交给 `mEditorManager->openFiles(files)`。
    - `MainWindow::openFile`：委托 `mEditorManager->openFile(...)`，主窗口纯 UI 收尾（如 `updateEditorActions`）留在壳内或由 manager 现有 `pMainWindow` 回调触发。
  - **彻底删除 `mOpeningFiles` / `MainWindow::openingFiles()`**（已核实该标志全仓仅用于解析/解析附属动作抑制，无其它 UI 用途）。同步清理：`mainwindow.h`（成员与声明）、`mainwindow.cpp`（构造初值、2019/2050 判断、10899–10902 实现、`openFiles`/`loadLastOpens` 中赋值）、`editormanager.cpp`（185、405、420 行引用）、`test_editor_manager_stubs.cpp:102`（桩定义，不删会链接报错）。
  - `mOpeningProject` 本次暂不在 P7 内删除，其保留/调整见 T3。
  - `EditorManager::newEditor`（及测试路径会触到的 `doRemoveEditor` 等同类位置）对 `pMainWindow` 及其返回的附属对象（`fileSystemWatcher`、`codeSnippetManager`、`bookmarkModel`、`debugger` 等）加空值保护：**生产路径 `pMainWindow` 与这些附属对象均非空，行为完全不变**；测试桩返回 `nullptr` 时跳过附属设置，使 `test-editor` 能直接调用 `newEditor`/`openFile`/`openFiles` 写真实单测。
- **P8（已确认）删除 parser 的 `mEnabled` 死开关、`openProject` 与 `loadLastOpens` 共用统一批量打开、只解析当前活动 TU（全工程解析仅 refactor）**：
  - **「只有 refactor 才解析整个 project」**：核实确认当前代码即如此——全仓 `src` 唯一逐 TU `parseFileBlocking` 循环是 `cpprefactor.cpp:913`；`reparseActiveProject` 也只解析当前活动工程 editor（`parser-lifecycle-design.md:73`）；`TodoParser` 只扫注释。本方案继续保持此语义：打开工程/打开文件只解析当前激活 TU，不做全工程预解析。
  - **删除 `CppParser` 的 `mEnabled` / `enabled()` / `setEnabled()` 整套接口与成员**：
    - 唯一 `setEnabled(false)`（`project.cpp:103` 新建工程填模板前）删除；新建工程 `assignTemplate` 填模板内容期间改用 P6 `autoReparseEnabled` 开关抑制编辑器自动 reparse（`autoReparseEnabled` 由 widget/owner 自管，与 parser 无关）。`editormanager.cpp:613, 672`、`utils/parser.cpp:31`、`editorcolorschemewidget.cpp:98` 的 `setEnabled(true)` 冗余调用一并删除。
    - 所有读 `enabled()` 处简化为 parser 非空判断（或去掉该子条件）：`cppparser.cpp`（`invalidateFileAndDependents` 432、`invalidateFile` 454、`parseFile` 472、`parseFileBlocking` 1789/1800、`parseFileNonBlocking` 1831）；`editor.cpp`（1162、1277、1471、3078、3336、4176）；`codecompletionpopup.cpp`（660、855、938、999、1063、1083）；`classbrowser.cpp:265`；`newclassdialog.cpp:132`；`mainwindow.cpp`（145、896、5430）。已核实无任何测试调用 `parser->setEnabled`/`enabled`。
    - 设计文档 `parser-lifecycle-design.md` 中涉及 `mEnabled`/`enabled()` 的描述（§4 行 114、120 附近等）实施时同步改为现状描述。
  - **`openProject` 流程重整（`MainWindow::openProject`，参数 `bool openFiles` 参数名可改为 `autoOpenLayout` 避免与函数名混淆，类型与默认参数不变）**：
    1. `mProject = Project::load(...)`（只读工程结构）；
    2. `mProject->reconfigureParser()`（配好 include/宏/`projectFiles`，不 reparse）；不再在这里调 `reparseActiveProject()` 提前解析。`reparseActiveProject()`（`reconfigureParser` + 当前 `inProject` 活动 editor `reparse`）保留给菜单 Reparse Code、编译器集变更（6243）、工程选项变更（7625）、新建工程后刷新（7625 或并入模板批量收尾）、设置确认（2183）等显式/配置变更场景。
    3. 先完成工程相关工作：加载工程书签/调试器断点/TODO 模型（必须在创建 editor 前完成，因 `newEditor` 中 `resetBookmarks`/`resetBreakpoints` 从 model 读取）、更新工程树视图、工程选项与编译器 UI、`setupSlotsForProject()` 等。
    4. 提前完成已打开 tab 的归属关联（`associateEditorToUnit`/`refreshProjectMembership` 移给 manager 后由 `EditorOpenRequest` 打开时自动分配 parser 取代对新开 tab 的后补关联；已存在的非工程 tab 若属于本工程则在此关联并换 parser）。
    5. 从 `loadLayout()` 收集要打开的项（`isOpen` 且 `order>=0` 按 `order` 排序、布局、`focusedFilename`；仅当 `openProject` 第二参为 true 时才自动打开布局项），通过 `EditorOpenRequest` 交给 `EditorManager` 统一批量 `openFiles` 打开：此时 `mProject` 与工程 parser 已就绪，`createParserForEditor` 按文件路径直接给新 editor 分配 `project()->cppParser()`，不再需要开完后再逐个 `associateEditorToUnit` 换 parser 并重复 reparse。
    6. 布局恢复在批量内、解析前应用，批量结束恢复开关后只对最终激活的可见 editor（有 `focused` 则 `focused`，否则当前活动）解析一次（左右分屏恢复场景若两个当前 tab 都可见则各一次，与 `loadLastOpens` 共用同一收尾规则）。原 `doAutoOpen()` 不再在工程打开中途逐个 `openUnit` + 反复切焦点；`doAutoOpen` 若仅剩此处调用则收敛为「收集待打开项列表」或移除（实施时核实其它调用方：`loadLastOpens` 3839–3840 在 `pageCount()==0` 时也调了 `doAutoOpen`，一并改走收集后批量打开）。
- **P9（已确认，方案 A）`reparseNonProjectEditors` 职责收回 `EditorManager`，统一重配 + 按 parser 去重精简解析**：
  - **核实结论**：该函数作用 = ① 对非工程 parser 调 `reconfigureCppParser`/`resetSharedParsers`（内部 `resetForReuse` 清缓存 + 按当前默认编译器集重配 C/C++ include/宏）；② 对所有 `!inProject() && isVisible()` editor 逐个 `e->reparse()`。两个调用点：设置确认后（`mainwindow.cpp:2185` 无条件调）与切换底部默认编译器集（`6254`）。
    - 「reset 重配」**必要，不能删**：`early-skip`（`analysisResultValid`）只按文件版本/mtime/size 判断，不看 include/宏/语言标准是否变化（`parser-lifecycle-design.md:69`），换编译器/改 include/宏后必须 reset 才不会用旧缓存；`SettingsDialog` 的 `save()` 也不负责给非工程 parser 重配编译器配置。
    - 原实现的缺陷：名字与行为不符且在 `MainWindow` 越权改 parser 配置；共享 parser 下按 editor 循环逐个 reparse 会让共享 parser 被轮流切目标，最后停在下标最后一个可见 editor 而非当前活动 tab，且多发 `parseStarted`/`parseFinished`；`shareParser=true` 只 reset 池表漏掉其它非工程 parser，且切换 `shareParser` 开关后不重分配 parser；8144 行嵌套重复判 `!shareParser`；设置确认只改外观设置也无条件清空全部非工程缓存重扫（方案 A 接受这点少量重扫以换取简单，不引入配置签名对比）。
  - **确认方案（移入 `EditorManager`，例如 `refreshNonProjectParsers()`；删除 `MainWindow::reparseNonProjectEditors` 声明/实现及 2187–2194 注释块）**：
    1. **重配与重分配 parser**：对非工程托管 editor 先按当前设置重分配 parser（`e->setCppParser(createParserForEditor(e))`，使 `shareParser` 开关、`codeCompletion.enabled` 开关切换生效；`createParserForEditor` 对补全关闭返回 `nullptr`，`reparse()` 随之自然跳过）；再对**重配目标 parser 集合**用 `QSet<PCppParser>` 去重调用一次 `reconfigureCppParser(parser, {})`——目标集合 = 非工程共享 parser（含 manager 共享池仍存活项）+ 非工程非共享独立 parser，**排除工程 parser**（避免非工程 editor 的 `contextFile` 指向工程 editor 时误对工程 parser `reconfigureCppParser` 导致 `projectFiles` 丢失）。注意新建的独立 parser 在 `createParserForEditor` 内已 `reconfigureCppParser` 过一次，集合去重后对共享/既有 parser 跑这一次即可（新建空 parser 再跑一次也是幂等配置，或收集「重分配前已存在的既有 parser 去重集」避免重复 `resetForReuse`+`parseHardDefines`——实现时按「只 reset 重配已存在的 parser」写干净）。
    2. **重置后的解析触发（每个 parser 最多一次，目标对准当前可见活动 TU）**：
       - 共享 parser（`sharedByFiles()` 为 true）：优先对全局当前活动 editor（`getEditor()`），再对左、右面板的当前可见非工程 editor（`isVisible()` 且 `!inProject()`）检查；用 `QSet<PCppParser> reparsed` 去重，使每个共享 parser 最多被 `reparse()` 一次且优先对准当前活动非工程 editor；若没有可见非工程 editor 使用该共享 parser 则不主动解析（等切到非工程 tab 由 `onEditorShown` 解析）。
       - 非共享独立 parser：对**可见**（`isVisible()`）且非工程、parser 非空的 editor 各触发一次 `reparse()`（按 parser 去重），不可见 tab 等显示时由 `onEditorShown` 解析。`Editor::reparse()` 自身门控（`mCodeCompletionEnabled` 等）保持。
  - **调用点接线**：`mainwindow.cpp:2185`（`changeOptions` 设置确认后）改为 `mEditorManager->refreshNonProjectParsers();`（2182–2184 的 `if (mProject) reparseActiveProject();` 保留）；`mainwindow.cpp:6254`（切默认编译器集）改为 `mEditorManager->refreshNonProjectParsers();`。
- **P10（已整理记录；refactor 收尾采用默认推荐方案 B）程序功能级批量/全文档改文本统一用 P6 开关包住事务，收尾按 parser 去重解析一次**：
  - **统一原语**：凡功能一次性批量改文本，对本次涉及的所有打开 `Editor` 统一「各自保存 `autoReparseEnabled` 原值并设为 `false` → 执行全部文本修改（含失败回滚 `undo` 也在关开关期进行）→ 恢复各自原 `old`（用 `finally`/guard 保证任何 `return`/异常都恢复）→ 按 parser 去重触发一次收尾解析」。共用一个内部收尾解析小助手：共享 parser 只对当前发起目标/当前活动 editor `reparse()` 一次（`hasChangedFiles` 会自动带上本次改盘且被 include 的文件变化），非共享独立 parser 对每个可见 owner editor 各 `reparse()` 一次；单 editor 处即一次 `e->reparse()`。
  - **A. `CppRefactor`（已核对全部公开接口 `cpprefactor.h:96–126`）**：
    - `applyRename`（public）：开关包整个 `prepared` 多文件循环与 `rollback`（`cpprefactor.cpp:1337–1377`），自动覆盖私有 `renameReferencesInEditor`（全仓唯一调用方是 `applyRename:1355`）；恢复开关后调上述统一收尾解析一次。这修掉了原代码在第 1 个文件 `endEditing` 就触发自动后台 reparse、读到其它文件尚未改名的混合中间态的问题（原 `prepareRename` 内的 `restoreCurrentParse` `cpprefactor.cpp:907–910` 恢复的是改名前 AST）。
    - `renameSymbol`（public）：只调 `prepareRename` + `applyRename`（1392 行），**自身不另包开关、不另加 reparse**（避免嵌套双包）。
    - `renameUndefinedLocalVariable`（public，独立实现 `1440–1478`）：自己用 P6 开关包住 `beginEditing`/`replaceLine`/`endEditing` 整段，恢复开关后调**同一个**收尾解析一次（防漏项）。
    - 只读入口 `prepareRename`、`findOccurrences`、`overloadsOf`：不改文本，**不加开关也不加 reparse**（内部 `parseFileBlocking`/`freeze`/`restoreCurrentParse` 为既有扫描逻辑，不动）。
    - 收尾放在内部（方案 B）：`applyRename` 与 `renameUndefinedLocalVariable` 恢复开关后各自负责一次收尾解析，使测试或代码直接调 `refactor.renameSymbol` 后 AST 也是改名后的；删除 `MainWindow` `8717` 和 `8893` 里的重复 `reparse()`，但保留 `checkSyntaxInBack()`/`reparseTodo()` 在原外部 action 位置（8718–8719 及循环处一次）执行。
  - **B. `Editor` 内部接口（`reformat`/`save`/`saveAs`）**：
    - `reformat(bool doReparse = true)`（`editor.cpp:5367–5403`）：用 P6 开关包住 `QSynEdit::replaceContent` 与书签/断点恢复段，恢复后 `if (doReparse)` 显式一次 `reparse(); checkSyntaxInBack(); reparseTodo();`。解决原来 `replaceContent` 与显式 `reparse` 双发、`reformat(false)` 挡不住自动 reparse 的问题。菜单 `mainwindow.cpp:7205` 直接用默认值 `reformat()`，外部不补 `reparse`。
    - `save`（`editor.cpp:383–420`）/ `saveAs`（425–520）：格式化（`reformat(false)`）/去尾空格段包在 P6 开关内；`save` 恢复后按原 `if (doReparse && isVisible())` 显式 `reparse()` 一次（保证外部 `save(..., false)`（关窗前保存、编译前保存等）零漏解析）；`saveAs` 把中间 `setFileType` 传 `parse=false`（parser 重配交 T5/T6 manager 机制），末尾保留统一一次 `reparse()`（消除 `setFileType` 与末尾双发）。
    - **`trimTrailingSpaces()` 明确不修改**（用户拍板纠正）：只是去行尾空格，`properSetLine` 改行（`SetLine`）行数不变本就不触发 `onStatusChanged` 自动 reparse，菜单调用点 `mainwindow.cpp:10578` 原本也不调 reparse；不给它加 `doReparse` 参数、不改菜单调用、不加开关和 `reparse()`。在 `save`/`saveAs` 开关块内顺带运行无副作用。
  - **C. `MainWindow` 外部工具与查找替换**：
    - `executeTool` 全文替换（`mainwindow.cpp:1586`）：按 §5.1 第 1 条 P6 包 `replaceContent` + 恢复后一次 `reparse`/`checkSyntaxInBack`/`reparseTodo`。
    - find-in-files 普通替换 `on_btnReplace_clicked` 非重命名分支（`mainwindow.cpp:8899–8952`）：现状末尾没有显式 `reparse`（行数不变时 `SearchResultReplacer` 的 `endEditing` 不触发自动 reparse，AST 不刷新），且勾选 `chkOpenFileInEditors` 时 8912 行先 `openFile` 做替换前白解析。改为：先收集涉及文件与 editor（勾选打开未打开文件时用 manager 批量机制打开，避免替换前逐个激活解析），对所有涉及的打开 editor 在循环**外层**「保存 → 关 → 循环 `SearchResultReplacer::replaceSelected` → 恢复各自 `old`」，循环结束后恢复开关并调统一收尾解析（对涉及 parser 去重各一次），同时按可见受影响 editor 补一次 `checkSyntaxInBack`/`reparseTodo`。
    - **`SearchResultReplacer::replaceSelected` 内部不加开关**：参数类型为 `QSynedit::QSynEdit &`（非 `Editor*`），且被 `replaceInUnopenedFile`（`searchresultreplacer.cpp:77–80` 栈上纯 `QSynEdit` 临时对象，无 parser，写磁盘）复用。开关只加在外层处理 `Editor*` 的批量循环中。
  - **D. 明确不动**：用户打字、粘贴、undo/redo、代码补全插入、代码片段展开、编辑器内手动 Ctrl+H 替换等交互编辑继续走 `Editor::onStatusChanged`；`loadFile(..., parse)` 因 `FileLoaded` 不触发 `onStatusChanged` 自动 reparse，末尾 `if (parse)` 单次解析无叠加，保持原样（仅按 T6 去掉自拉 parser）。
  - **彻底删除 `mOpeningProject` / `MainWindow::openingProject()`**（已核实全部引用与 `mOpeningFiles` 同类，均为 reparse/`reparseTodo` 抑制用途）：`mainwindow.h`（成员 941、声明 1101）、`mainwindow.cpp`（构造初值 173、2019/2050 判断、`openProject` 2067–2069 赋值、`openingProject()` 实现 10894–10897）、`editormanager.cpp`（185–186、405、420–421 行引用）、`test_editor_manager_stubs.cpp:103` 桩定义。批量/开工程期间的解析抑制统一由 manager `mUpdateCount` + `autoReparseEnabled` 承担；`reparseEditor` 对退出/关闭全部（`isQuitting`/`isClosingAll`）的抑制保留。

## 3. 审计中确认的机制事实

1. **`early-skip` 也有副作用**：`CppParser::doParseFile`（`cppparser.cpp:499, 506, 520`）先 `emit parseStarted()`，`finally` 中置 `mParsing=false` 后 `emit parseFinished(...)`，此前在 520 行命中 `early-skip` 也只是 `return false`。
   - `ClassBrowserModel::setParser`（`classbrowser.cpp:222–229`）把 `parseStarted` 连到 `refreshStarted` 信号、`parseFinished` 连到 `fillStatements`（完整 `buildStatementTree`）。
   - `Editor` 自身把 `parseFinished` 连到 `onParseFinished`（`editor.cpp:2092`），清空 `mIdCache` 并使非临时行宽失效重绘。
   - 因此每多发一次冗余 `reparse()`，哪怕没重扫一个 token，也会刷一遍类浏览器、清高亮缓存。一次 `openFile` 目前叠加多次 reparse 不是无害的。
2. **`Editor` 文本自动 reparse 的时机与 `replaceContent` 的 `statusChanged` 链**：`QSynEdit::replaceContent`（`libs/qsynedit/qsynedit/qsynedit.cpp:851`）在非只读时会发出 `statusChanged`：`Document::beginUpdate` 发 `changing` → `beginInternalChanges` 合并标志（`mPaintLock`），`setText` 改内容、`addChangeToUndo` 触发 `updateModifiedStatusForUndoRedo`（`qsynedit.cpp:4429`）和 `onDocumentModifiedChanged`（`qsynedit.cpp:8293–8295`）写入 `Modified`/`ModifyChanged`（光标行被 clamp 改变时另有 `CaretY`），外层 `endEditing` → `Document::endUpdate` 发 `changed` → `onLinesChanged` → `endInternalChanges` 在 `mPaintLock` 归零时一次性 `emit statusChanged`（`qsynedit.cpp:4023–4024, 4277`）。`Editor::onStatusChanged`（`editor.cpp:1745–1762`）拿到后，只有满足「非 `FileLoaded`/非只读切换下行数变化」或「调用前 `mCurrentLineModified` 为真且含 `CaretY`」时才自动调 `reparse()`；行数不变的 `replaceContent` 发出 `statusChanged` 但一般不自动 reparse。另外 1754 行清 `mCurrentLineModified=false` 后，1761–1762 行又因本次 `Modified` 标志把它设回 `true`，导致下一次 `CaretY` 还会再触发一次 reparse。
3. **可用的行级/内容级信号与状态位**：`StatusChange` 枚举（`libs/qsynedit/qsynedit/types.h:98–117`）只有 `None, AllCleared, CaretX, CaretY, LeftPos, TopPos, InsertMode, ModifyChanged, Selection, ReadOnlyChanged, Modified, Custom0~5, FileLoaded`，**没有行数/行变化标志**（`Modified`/`ModifyChanged` 不区分改字符与增删行）。但 `QSynEdit` 有 `linesInserted(firstLine,count)`、`linesDeleted(firstLine,count)`、`lineMoved(from,to)`、`changed()` 信号（`qsynedit.h:654–657`）：`linesInserted`/`linesDeleted` 在 `onDocumentContentChanged` 中先于 `statusChanged` 发出（`qsynedit.cpp:8396, 8404` 早于 `8644` 的 `endInternalChanges`），`SetLine`（同行改文本）不发这两个信号。`Document::recordChange` 只合并同类相邻项（`document.cpp:575`），因此 `replaceContent` 固定产生 `Delete(0,oldCount)` + `Insert(0,newCount)`，即使新旧行数相同也会同时发出 `linesDeleted` 和 `linesInserted`。`QSynEdit::changed()` 在 `onUndoAdded` 及 undo/redo 中发出（早于 `statusChanged`），但 `loadContent` 不走 undo 不发它。底层 `Document::contentChanged` 有 `bool fullContentReplacement` 参数（`document.cpp:484`），QSynEdit 未将其转成公开信号或状态位。
4. **`parseFileNonBlocking` 无单实例去重**：每次调用都 `new CppFileParserThread` 并 `start()`（`cppparser.cpp:1858`）。线程首次进入 `parseFile` 时若 `mParsing || mBlockingWaiters > 0` 才写单槽 `mLastParseFileCommand` 退出，否则自行置 `mParsing=true` 执行 `doParseFile`。
5. **`parseFileBlocking` 收尾窗口**：`doParseFile` 的 `finally` 先置 `mParsing=false`，回到 `parseFileBlocking` 函数体结束 `finally` 才把 `mBlockingWaiters` 减 1（`cppparser.cpp:504–505, 1793–1796`）。`mBlockingWaiters` 归零后、函数返回到调用方之间的窗口内，先前已 start 但未运行的后台线程可合法置 `mParsing=true`。
6. **hide/stop 既有契约**：`Editor::hideEvent`（`editor.cpp:1541`）调 `mParser->stopParsing()`；`parser-lifecycle-design.md:137` 与 `test_editor_general.cpp:132` 的 `test_hide_stops_parsing_and_allows_reparse_after_show` 均明确约定此行为。另外 `Editor::hideOccured` 信号在 `editor.h:360` 声明、`editormanager.cpp:179` 连接，但**全仓没有任何 emit**（未发出过）。

## 4. 测试夹具约束（决定测试落点）

- 所有测试二进制里全局 `pMainWindow` 都是 `nullptr`（`test-widgets-main.cpp:24`、`test-refactor-main.cpp:24`、`test_editor_manager_stubs.cpp:9`），且没有测试实例化真实 `MainWindow`。
- 因此 `MainWindow` 的成员函数（如薄壳 `openFile/openFiles`、`openProject` 本体）**仍不能在现有测试二进制里直接单测**。
- 但 `EditorManager::newEditor` 原本也不能在 `test-editor` 跑的原因只是 64 行 `pMainWindow->fileSystemWatcher()->addPath`、129 行 `codeSnippetManager()->newCFileTemplate()` 等在空桩返回值上解引用。**按 P7 给 `newEditor` 及相关清理路径补空值保护后**，`EditorManager::newEditor`、下沉后的 `EditorManager::openFile` / `openFiles` 都可以在 `test-editor` 直接调用测试。
- 测试夹具注意：`test-editor` 里全局 `pSettings` 也为 `nullptr`，`newEditor` 会调 `pSettings->codeCompletion()`/`editor()` 等——测试 `init()` 中应把全局 `pSettings` 指向夹具自己的 `Settings` 实例（`mSettings.get()`），`cleanup()` 中还原为 `nullptr`，避免对空指针调成员函数的 UB。`reconfigureCppParser` 在 `test-editor` 有空桩，非工程共享 parser 创建路径可用。

## 5. 外部 reparse / 非阻塞解析逐处审计结果

### 5.1 `MainWindow` 直接调用点

1. **`mainwindow.cpp:1587`（`executeTool` 工具输出替换整个文档后）**
   - 场景：外部工具 action 用 `e->replaceContent(...)`（`QSynEdit::replaceContent`，非只读时一定发 `statusChanged`，含 `Modified`/`ModifyChanged`）替换文档全文，紧跟 `reparse(); checkSyntaxInBack(); reparseTodo();`。
   - 作用（已核实 `statusChanged` 链）：
     - 行数变了：`onStatusChanged` 条件①已自动发过一次 `reparse()`，1587 的显式 `reparse()` 是叠加的第二次（易变成 pending 或随后 `early-skip` 再刷一轮类浏览器）；
     - 行数没变：`onStatusChanged` 一般不发 reparse，1587 的显式 `reparse()` 是唯一触发语义 parser 重扫的地方。
   - 建议：按 P6 标准范式改为「保存开关状态 → `setAutoReparseEnabled(false)` → `replaceContent(...)` → 恢复开关状态 → `e->reparse()`」（配 `finally`/guard 保证恢复）。这样行数变化时不与 `onStatusChanged` 双发，行数不变时也必定有一次手动 `reparse()`，两种情况下都**恰好只解析一次**；`checkSyntaxInBack()`/`reparseTodo()` 保持在恢复后跟随这一次显式调用执行。

2. **`openFiles` 批量打开收尾（原 `mainwindow.cpp:1978`，按 P7 移入 `EditorManager::openFiles`）**
   - 场景：现在 `beginUpdate` + `mOpeningFiles=true` 期间打开多个文件，收尾先 `endUpdate()`、清 `mOpeningFiles` 再对当前活动 editor `reparse()`。
   - 作用：保证批量打开后最终活动 editor 只被解析一次（对应 `parser-lifecycle-design.md:143`）。
   - 按 P6/P7 调整：**保留「批量收尾只解析一次最终活动 editor」的效果**，但抑制交给 manager 的 `beginUpdate`/`endUpdate`（`mUpdateCount` + `autoReparseEnabled` 开关 + 子步骤 reparse 请求合并），不再设置 `mOpeningFiles`。`endUpdate` 只恢复开关不自行发解析，收尾在批量窗口关闭后由 `openFiles` 显式对最终活动 editor 调一次 `reparse()`（连带 `checkSyntaxInBack`/`reparseTodo`）。`.dev` 工程文件分流由 `MainWindow::openFiles` 在进 manager 之前处理。

3. **`openFile` 已存在文件分支（原 `mainwindow.cpp:2020`，按 P7 移入 `EditorManager::openFile`）**
   - 场景：文件已打开；`currentFileChanged` 按文件名比较（同文件导航、split view 间切同一文件时为 false）。
   - 术语厘清（用户指出）：TabBar 上的页签标签本身没有隐藏状态，有可见性变化的是 **页签对应的 `Editor` widget**（`QTabWidget` 内部 `QStackedWidget` 只显示当前页子 widget）：未选中页的 `Editor` 隐藏、切为当前页时收到 `showEvent` → `showOccured` → `onEditorShown`（`editormanager.cpp:410–413`），原当前页 `Editor` 收到 `hideEvent`（`test_editor_manager_reparse.cpp` 的 `a->hide()`/`b->show()` 也印证）。
   - 作用：`currentFileChanged` 判断刻意避免同文件导航触发 reparse 重建类浏览器（`parser-lifecycle-design.md:139`），必须保留。
     当 `currentFileChanged=true` 且目标 `Editor` 所在面板容器可见时，`activeEditor` → `setCurrentWidget` 触发该 `Editor` 的 `showEvent`，与外部路径重叠；只有当目标 `Editor` 所在的整个面板 `QTabWidget` 容器本身不可见（如单栏布局 `lstLeft` 时 `mRightPageWidget` 被 `setVisible(false)`）或窗口未显示时，因祖先不可见不触发 `showEvent`。
   - 按 P7/T1（已确认）：删除 `currentFileChanged` 与 `!openingFiles()` 判断及外部 `reparse()` 调用，激活只调 `activeEditor`，解析统一由目标 `Editor` 可见时的 `showEvent` → `onEditorShown` 承担；祖先面板容器不可见时不即时解析，等显示时解析。

4. **`openFile` 新建文件 `activate=true` 后 `reparse`（原 `mainwindow.cpp:2051`，按 P7 移入 `EditorManager::openFile`）**
   - 核实：新建一次文件目前最多叠加 3 次 reparse（`addTab`/`activeEditor` 触发 `showEvent` → `onEditorShown`、`newEditor` 末尾 `inProject` 分支 188 行、`openFile` 2051 行）。
   - 外部 2051 调用按 T1（已确认）删除；`newEditor` 188 行 `inProject` 特例与是否一次都不多发的去重见待确认 T2/T9。

5. **`mainwindow.cpp:3655`（`reparseActiveProject`：`mProject->reconfigureParser()` 后 `editor->reparse()`）**
   - 调用方：`openProject`（2128）、设置确认后（2183）、编译器集刷新（6243）、工程选项变更（7625）、菜单 Reparse Code（11042/11046）。
   - 核实：`reconfigureParser()` 先 `resetForReuse` 清空工程 parser 缓存并配 include/宏/`projectFiles`。`Project` 构造函数只创建 `mParser`（`project.cpp:60`）不配 include，`Project::open` 也不调 `reconfigureParser`，因此 2128 的 `reconfigureParser()` 是工程 parser 初始配置的唯一来源，不能删；reset 后缓存已清，随后的 reparse 必定真扫。
   - 建议：保留 `reconfigureParser()` + 一次解析；`openProject` 中的首次解析时机后移（见 T3）。

6. **`mainwindow.cpp:3854、3857`（`loadLastOpens` 恢复会话后对左右面板当前 tab 各一次 `reparse()`）**
   - 核实：循环 `newEditor` 过程中 `addTab`/`activeEditor` 会让左右共享 parser 解析中间经过的 tab；循环结束后必须对左右面板各自的最终当前 tab 再各解析一次，保证两个面板共享 parser 都指向最终活动 tab。保留这两次对齐解析。
   - 现状补充：`loadLastOpens` 实际也设置了 `mOpeningFiles=true`（`mainwindow.cpp:3740`，`finally` 3742 复位，此前口头审计漏看已更正）。
   - 建议：保留 3854/3857 对齐解析，外层改用 `mEditorManager->beginUpdate()/endUpdate()` 批量抑制（不再用 `mOpeningFiles`），避免恢复循环中每个 tab 都解析一次（见 T4）。

7. **`mainwindow.cpp:8154` / `reparseNonProjectEditors`（设置确认 2185 与切默认编译器集 6254）**
   - 已按 P9 详细审计并定案（方案 A）：reset 重配必要（因 `early-skip` 不看配置），但原实现名不副实、在共享 parser 下按 editor 循环导致 parser 被轮流切目标、漏掉非池内 parser 和 `shareParser` 切换、无条件重扫。改为移入 `EditorManager::refreshNonProjectParsers()`（重分配 + 去重重配既有非工程 parser + 每个 parser 最多解析一次且共享 parser 优先对准当前活动非工程 editor），删除 `MainWindow` 侧循环函数。详见 P9。

8. **`mainwindow.cpp:8717`（重命名 action 成功后 `editor->reparse()`）与 `mainwindow.cpp:8893`（替换按钮 action 对所有 `renamedFiles` 中打开的被改文件 `reparse()`）**
   - 核实：refactor `applyRename` 内部逐文件 `endEditing` 会在「其它文件尚未改完」时触发中途自动 reparse 读到混合态（比双发更严重）；且这两个外部 `reparse` 分别在内部恢复后调用。
   - 按 P10（选项 B）处理：静默改文本开关与统一一次收尾解析收进 `CppRefactor`（覆盖 `applyRename`/`renameSymbol`/`renameUndefinedLocalVariable` 全部写文本入口），**删除 8717 和 8893 的重复 `reparse()`**，外部仅保留 `checkSyntaxInBack()`/`reparseTodo()`。普通 find-in-files 替换（8899–8952 无显式 reparse 导致 AST 不刷新）同样按 P10 外层包开关 + 去重收尾一次。

9. **`mainwindow.cpp:11049`（`on_actionReparse_Code_triggered` 菜单对非工程文件 `reconfigureCppParser` 后 `e->reparse()`）**
   - 建议：**原样保留**（标准菜单显式强制 reparse）。

### 5.2 `EditorManager` 外部调用点

1. **`editormanager.cpp:188`（`newEditor` 末尾 `if (!openingFiles && !openingProject && e->inProject()) e->reparse()`）**
   - 与 `addTab`/`openFile` 路径的 `showEvent` 解析重叠；仅对 `inProject` 新 tab 特判，规则不一致。按 P7 删除其中 `openingFiles()` 引用；`inProject` 特例整体是否去掉并入首次显示解析，见待确认 T2/T9。

2. **`editormanager.cpp:407`（`reparseEditor` 及 `onEditorShown` 413 行调用）**
   - `reparseEditor` 目前是 manager 门控（`mUpdateCount==0`、`isClosingAll`/`isQuitting`/`openingFiles`/`openingProject`）后调用 `editor->reparse()` 的入口。`test_batch_update_reparses_only_final_editor` 与 `parser-lifecycle-design.md` §5 明确要求 `beginUpdate` 批量期间抑制 reparse。
   - 按 P7：去掉对 `pMainWindow->openingFiles()` 的查询（`mOpeningFiles` 已删除），manager 批量抑制依靠自己的 `mUpdateCount`（+ 作用于 `Editor` 自动路径的 `autoReparseEnabled`）；`isClosingAll`/`isQuitting`/`openingProject` 等生命周期查询暂保留（除非 T3 对 `mOpeningProject` 另有定案）。manager 在生命周期/批量门控处调用 `e->reparse()` 触发解析，解析细节完全由 `Editor`/`CppParser` 负责。

3. **`editormanager.cpp:783`（`closeEditor` 收尾 `reparseEditor(getEditor())`）及 `closeAll:1133`、`closeOthers:1153` 的 `finally`**
   - 核实：内层 `beginUpdate` 抑制了关 tab 过程触发的中间 `showEvent` 解析，收尾在 `endUpdate` 后只解析一次当前活动 tab；嵌套批量（`closeAll`/`closeOthers`）时只由最外层解析一次，Close All 后 `getEditor()` 为空不解析。逻辑正确必要。
   - 建议：**原样保留**。

4. **`editormanager.cpp:818`（`swapEditor` 跨面板交换非工程 tab 后 `editor->reparse()`）**
   - 核实：`!inProject && shareParser` 时换了面板共享 parser（`setCppParser` 还对旧 parser `invalidateFile`），新 parser 需要解析该文件。parser 由 manager 改显式 `createParserForEditor` 后仍调一次 `editor->reparse()`。
   - 建议：**保留**。

### 5.3 `Project` 里的直接 `parseFileNonBlocking`

- **`project.cpp:716`（`Project::renameUnit`）**：`if (mParser) CppParser::parseFileNonBlocking(mParser, newFileName, editor->contextFile());`
  - 作用：单元重命名并更新 `projectFiles` 后重扫新文件，更新工程 parser AST。
  - **确认的既有空指针 bug**：710 行 `Editor *editor = unitEditor(unit);`，712 行专门判了 `if (editor)`，说明未打开在编辑器里的单元重命名时 `editor == nullptr`；716 行却无条件访问 `editor->contextFile()`，会崩溃（见 T8）。

### 5.4 经 setter 间接 reparse 的菜单/action

- 文件类型菜单（`mainwindow.cpp:10945–11012`）调 `editor->setFileType(...)`（默认 `parse=true`）；`Editor::rename`（`editor.cpp:555`）内部也调 `setFileType(getFileType(mFilename))`；`cpprefactor.cpp:1296` 对临时无 parser editor 调 `setFileType`（无 parser，空操作）。
- 已打开文件 context 更新：`MainWindow::openFile:2011` 调 `editor->setContextFile(contextFile)`（默认 `parse=true`）。
- `setFileType` 中 parser 重配与 `Editor` reparse 的先后顺序必须保证「先由 manager 换好 parser，再由 `Editor` 触发自己的 reparse」（见 T5）。

## 6. 待逐条讨论的决策点（按编号逐条确认）

### T0：reparse「由 Editor 负责」与 manager 生命周期门控的边界（核心边界已随 P6/P7 明确，剩 show/切换去重并入 T1）

- 已定部分：
  - `Editor` 负责解析执行入口 `reparse()` 与自身编辑/setter 自动触发的 reparse；`autoReparseEnabled` 只管自动路径（P6）。
  - manager 负责批量窗口（`beginUpdate`/`endUpdate` 的 `mUpdateCount`）和批量内子步骤打开/激活 reparse 请求的抑制合并（P7），不再读 `mOpeningFiles`。
- 待 T1 定稿的部分：`onEditorShown` 与用户点 tab / 代码 `openFile` 激活两条路径之间如何保证「每次激活恰好一次解析」，以及 `openFile` 具体函数里的外部 reparse 写法和 manager `reparseEditor` 的分工。

### T1：`openFile` 激活解析与 `onEditorShown` 去重（已确认）

- **确认结论**：
  - 编辑器因切 tab / `activeEditor` 变为可见时的解析，统一走 `Editor::showEvent` → `showOccured` → `EditorManager::onEditorShown` → `reparseEditor(e)` 这一条路径，鼠标点 tab 与代码 `openFile` 激活共用同一入口。
  - 移入 `EditorManager::openFile` 后，`activate=true` 时**只调用 `activeEditor(editor, true)`，不再额外调 `editor->reparse()`**（原 `mainwindow.cpp:2020` 和 `2051` 两处外部 reparse 均删除，不保留外部兜底调用）。
  - 原 `openFile` 中的 `currentFileChanged` 计算和 `!openingFiles()`/`!openingProject()` 判断一并删除：同文件已显示时 `setCurrentWidget` 不会触发 `showEvent`，自然不 reparse（满足 `parser-lifecycle-design.md:139` 同文件导航不重建类浏览器的约定）；跨文件切换时目标 `Editor` 从隐藏变可见恰好触发一次。
  - 若目标 `Editor` 所在的整个面板容器祖先不可见（如单栏布局下另一侧 `QTabWidget` 隐藏），切 `currentWidget` 不发 `showEvent`，此时**不做即时解析兜底**，等面板恢复可见、目标 `Editor` 触发 `showEvent` 时由 `onEditorShown` 解析一次。
  - 批量窗口（`mUpdateCount > 0`，如 `openFiles` 循环内）中 `onEditorShown` 经 `reparseEditor` 检查 `mUpdateCount` 被抑制，由批量收尾统一解析最终活动 editor（与 §5.1 第 2 条 P7 结论衔接）。
- 对应测试预期：
  - `openFile`（新建或跨文件已存在，`activate=true`）在面板可见时精确产生 1 次解析（来自 `showEvent` → `onEditorShown`）；
  - `openFile` 目标文件已与当前显示文件相同（同文件已可见）时不产生解析；
  - 面板容器不可见时 `openFile(..., activate=true)` 不产生解析，之后把面板容器设为可见时触发恰好 1 次解析。

### T2：新建文件首次解析次数与 `newEditor:188` 的 `inProject` 特例

- 现状：新建文件最多 3 次 reparse（`addTab` 的 `showEvent` → `onEditorShown`、`newEditor` 末尾 `inProject` 分支、`openFile` 2051）。
- 建议：删除 `openFile` 2051 的重复调用与 `newEditor` 188 行的 `inProject` 特例，首次解析统一由显示激活（`onEditorShown`）或批量收尾负责。
- 需用户确认的行为变化：非活动新打开的 tab（例如 `openFile(..., activate=false)` 或批量 `openFiles` 中排在前面的文件）不再在打开瞬间抢先解析，等第一次显示时解析。非活动新 tab 打开后类浏览器/补全暂以其为目标的查询是否依赖打开即解析？类浏览器只显示当前活动文件，共享 parser 同时只服务当前活动 TU，因此非活动新 tab 延迟解析在语义上是合理的，但需确认没有依赖打开即解析的路径。

### T3：`openProject` 工程 parser 配置与首次解析时机（已确认，见 P8）

- 按 P8 确认方案执行：`mProject->reconfigureParser()` 前置只配 parser 不 reparse → 工程 model/视图/slots/已有 tab 归属处理完 → 用 `loadLayout` 收集 `EditorOpenRequest` 列表 → `EditorManager` 批量 `openFiles` 统一打开并恢复布局 → 批量结束后对最终激活可见 editor 解析一次。
- `mOpeningProject` 彻底删除（含 `test_editor_manager_stubs.cpp:103` 桩），批量/开工程抑制由 manager `mUpdateCount` 承担。关联 `Editor::refreshProjectMembership()` 按 T6 移给 manager。

### T4：`loadLastOpens` 恢复会话也走统一批量 `openFiles`（已确认，见 P8）

- 按用户确认共用 `EditorOpenRequest` 批量入口：`loadLastOpens` 把 JSON 里每个 tab 的字段映射为 `EditorOpenRequest`（`filename`、`onLeft` 映射为 `page`（左/右面板 `QTabWidget*`）、`encodingOption` 映射 encoding、`contextFile`、`fileType`、`newFile=false`、布局恢复参数（光标 `caretX/Y`、`wordWrap`、`topLine/topSegment`、`leftPos`、`readonly`）），不丢失任何布局信息。
- 流程：
  1. 去掉 `mOpeningFiles=true`（标志已删），JSON 解析失败/文件不存在早退路径照常；
  2. `openProject(projectFilename, false)` 先打开工程（第二参 false = 不自动打开工程布局 tab；工程 parser 已配置好）；
  3. 把 `files` 数组按原顺序映射成 `EditorOpenRequest` 列表（跳过磁盘不存在的文件），一次性调 `mEditorManager` 的批量 `openFiles(const QList<EditorOpenRequest>&)`；
  4. 焦点/激活项（`focused` 标记的 editor，若无则当前）与左右面板最终可见当前 tab 的对齐解析由统一批量收尾在批量结束后完成：左右分屏两个可见当前 tab 各解析一次（与原 3854/3857 语义等价但去掉中间循环解析），对 `focusedEditor` 的 `checkSyntaxInBack()`/`reparseTodo()` 保留在批量结束后执行一次。
- 若 `mProject && mEditorManager->pageCount()==0` 时原 3839–3840 的兜底 `mProject->doAutoOpen()`：改为在 `openFiles` 批量前判断收集布局项（与 `openProject` 收集逻辑复用同一来源），不在 `openFiles` 之后又补开并重新切焦点。

### T5：`Editor::setFileType` 先换 parser 再 reparse 的顺序保证

- 建议：
  - `Editor::setFileType` 删除内部 `setCppParser(nullptr)` 和无参 `setCppParser()`；
  - 把 `if (parse && oldLanguage != newLanguage) reparse();` 移到 `emit fileTypeChanged(this)` **之后**执行（同时保留原有 `if (parse && syntaxer()->language() != oldSyntaxer->language()) { reparseTodo(); checkSyntaxInBack(); }` 的原有相对语义）；
  - `EditorManager::onEditorFileTypeChanged`（已连接 `fileTypeChanged`）在原有 peer `syncFileTypeFromPeer` 之外，给 `e` 调用 `e->setCppParser(createParserForEditor(e))`（对 managed editor；peer 的 parser 处理保持与旧代码一致的范围，只改 `e`）。
- 这样 manager 在 `emit fileTypeChanged` 内同步换好 parser，`Editor` 随后用自己的 `parse` 参数决定是否 reparse，不需要改 `fileTypeChanged` 信号签名，`parse=false`（`newEditor` 初始化与测试初始化）也不会误触发 reparse。
- 待确认细节：`newEditor` 中 `setFileType(fileType, false)` 时 `mParser` 尚为 null，`onEditorFileTypeChanged` 若直接给 `e` 赋 parser，随后 `newEditor` 第 104 行还会再赋一次（`createParserForEditor` 在共享模式下返回同一共享 parser，幂等；非共享 `shareParser=false` 模式下会每次新建一个 `CppParser`！）。因此 `newEditor` 里要避免 `setFileType` 阶段提前赋非共享 parser——要么 `onEditorFileTypeChanged` 只对已在 tabs 中的 editor 赋 parser，要么 `newEditor` 在设置 fileType 前/后顺序做调整（`newEditor` 147 行才 `addTab`，在 `addTab` 之前 `findPageControlForEditor` 返回空，可用 `findPageControlForEditor(e)` 非空作为 manager 管理的判据，且与 `isProjectFile` 现有做法 `editormanager.cpp:315` 一致）。这是一个干净的判据，写入方案待定稿。

### T6：`setContextFile` 与项目归属变化由 manager 换 parser，清理 `Editor` 自拉 parser 接口

- 建议删除：`Editor::mGetCppParserFunc`、`setGetCppParserFunc`、`getCppParserFunc`、无参 `setCppParser()`，以及 `Editor::refreshProjectMembership()`（其职责移给 manager）。
- 保留：`Editor::setCppParser(PCppParser)`（带参），内部解绑旧 parser signal / `invalidateFile(mFilename)`、绑定新 parser signal 的逻辑不变。
- `EditorManager` 增加一个公开小方法（或复用命名）如 `void updateParserForEditor(Editor *e)`：内部 `PCppParser newParser = createParserForEditor(e); bool changed = newParser != e->parser(); e->setCppParser(newParser); if (changed) e->reparse();`（与原 `refreshProjectMembership` 只在 parser 切换时 reparse 的语义一致）。或者拆成纯换 parser 与换+reparse 两步供不同调用点使用，讨论时定。
- 调用点接线：
  - `newEditor` 104 行：`e->setCppParser(createParserForEditor(e))`（或调 `updateParserForEditor` 不 reparse 版本）。
  - `MainWindow::openFile` 2011 行 `editor->setContextFile(contextFile)`：需要 context 变化换 parser 后由 `Editor` reparse。为保持 `setContextFile` 的 `parse` 参数语义，可让 `setContextFile` 保留 `if (parse && 需要重解析) reparse()` 但同样放在 context 更新后，并由 manager 在外部调用前先把 parser 同步好（如 `mEditorManager` 先更新 parser 再调 `editor->setContextFile`？但 `setContextFile` 内 `oldLanguage != calcParserLanguage()` 比较的是 context 变化前后的语言，如果 parser 已先换不影响语言比较）。具体顺序在编码前按 `setContextFile` 源码细化，原则是 manager 先给 parser，`Editor` 自己执行 reparse，不双发。
  - `Project::associateEditorToUnit`（`project.cpp:829, 833`）两处 `editor->refreshProjectMembership()` 改为调 `mEditorManager->...`（manager 方法负责换 parser + parser 变化时 `e->reparse()`）。

### T7：`editDemo` 由 widget 自管 parser 的方式（结合 P6 开关，推荐 7a）

- widget 自管独立 parser 不变：`EditorColorSchemeWidget` 自己 `make_shared<CppParser>`、`setOnGetFileStream`、`setEnabled(true)`、`setCppParser(parser)`。
- 有了 P6 的 `autoReparseEnabled` 后，`editDemo` 不需要再靠「先填文本再赋 parser」的顺序巧合来避免自动 reparse，可直接让 widget 显式配置 `ui->editDemo->setAutoReparseEnabled(false)`——**永久关闭 `editDemo` 的自动 reparse**，因为它只是预览，由 widget 自己决定何时解析（颜色/语句着色切换或初始化）。测试里对 `demo->parser()` 调 `parseFileBlocking` 或 `demo->reparse()`（手动）完全不受该开关影响（P6 语义）。
- 7a / 7b 选项（决定配色预览是否立即有语义色）：
  - **7a（推荐）**：widget 永久 `setAutoReparseEnabled(false)`，构造填完演示文本并赋好 parser 后，由 widget **显式同步解析一次**（`CppParser::parseFileBlocking(parser, demo->filename(), "")`）。这样打开配色设置页立即有 `Function`/`Variable` 等语义高亮，无后台线程、无裸 `this` 异步回调窗口，`!parser->parsing()` 在构造返回时即为 true。
  - 7b：只永久关闭自动 reparse，构造后不做初始解析（初始只有词法颜色，直到后续显式解析才有语义色）。
- 两种都保留 `test_editor_color_scheme_demo_parser_is_self_contained` 原测试目的与断言（7a 下测试里第二次 `parseFileBlocking` 因 `resetForReuse` 已清 `mActiveFileName` 仍会重扫 include，`includePaths` 初始为空的断言需在测试开头或首次 parse 后检查——7a 下构造后 includePaths 仍为空，原断言顺序可直接保留；但若构造里已 `parseFileBlocking` 过一次，`mActiveFileName` 已是 `editdemo.cpp`，测试 2062 行第一次 `parseFileBlocking` 会命中 `early-skip` 提前返回 false——不影响后续 2065 `resetForReuse` + 2068 解析，只需测试关注断言而非返回值即可，原测试就没断言返回值）。

### T8：`Project::renameUnit`（`project.cpp:716`）`editor` 空指针解引用是否顺手修

- 证据：710 行 `Editor *editor = unitEditor(unit);`，712 行 `if (editor)`，716 行 `if (mParser) CppParser::parseFileNonBlocking(mParser, newFileName, editor->contextFile());`。
- 选项：
  - A（推荐顺手修）：改为 `editor ? editor->contextFile() : QString()`（最小修复，不扩大范围，重命名未打开单元时以空 context 重扫新文件），并补「单元未打开时 `renameUnit` 不崩溃」的测试。
  - B：本次只记录，另开任务修。

### T9：非活动新打开 tab 的解析时机（T2 的子确认项，待确认）

- 确认 T2 时一并确认非活动新打开的 tab（如 `openFiles` 中非最后一个文件、`openFile(..., activate=false)`）是「显示时才解析」（建议，符合共享 parser 只服务当前 TU 的语义）还是「打开即解析」。这决定测试预期。

### T10：非阻塞后台 worker 改为消费共享 pending 槽，堵死迟到旧请求漏过（待确认纳入本次）

- 漏过通道：P6 的 `autoReparseEnabled` 只挡开关关闭后 `Editor` 新发的请求，挡不住开关关闭前 `parseFileNonBlocking` 已经 `new` 出来但还没被 OS 调度的后台线程——它拿构造时保存的旧 `(mFileName, mContextFilename)` 直接调 `mParser->parseFile`（`cppparser.cpp:1878`），绕过 `Editor` 与当时的最新上下文（本次 `editDemo` 失败的直接执行者）。
- 建议最小机制修正（不碰解析算法）：`parseFileNonBlocking` 只写最新请求到 `mLastParseFileCommand` 并确保有后台 worker；worker 循环在 `mMutex` 锁内检查是否可执行并取走槽中最新请求（或槽空即退出）；`parseFileBlocking` 认领时已有的 `mLastParseFileCommand.reset()` 清槽会让所有迟到 worker 醒来后发现无任务可取直接退出。需处理 worker 遇忙时不能把取出的任务弄丢（在锁内「检查可执行 + 取任务」原子完成，忙则不取、由正在跑的解析收尾或当前 worker 稍后继续消费）。
- 影响范围：`src/parser/cppparser.cpp` 中非阻塞派发几行与 `CppFileParserThread` 构造/运行，不改 `doParseFile`/`internalParse`/扫描算法；若实施需按 AGENTS.md 在收尾提供标准库 Parse profile 对比（确认无性能退化）。

## 7. 测试覆盖计划（按 Suite 与职责落位）

### 7.1 `test-editor` → `TestEditorGeneral`（`RedPandaIDE/test/test_editor_general.cpp/.h`）

测裸 `Editor`（不经 `EditorManager`）的 parser 与 reparse 行为：

1. **默认无 parser**（新增）：
   - 新建 `Editor` 设好 settings/`applySettings` 后 `parser() == nullptr`；
   - 调用 `reparse()`、`replaceContent`（改变行数）、`loadFile(path, true)`、`setFileType(FileType::CppSource)`、`setContextFile(...)` 后 `parser()` 仍为 `nullptr`（验证 `Editor` 不再自创建/自拉 parser，也无后台解析）。
2. **外部注入 parser 不被 setter 擅自替换**（新增）：
   - 外部 `setCppParser(parserA)` 后调用 `setContextFile(..., true)`、`setFileType(..., true)` 等，`mParser` 不被 `Editor` 自行换成别的实例（非 `EditorManager` 管理的 editor 上 `setFileType` 不会意外清掉外部 parser——若 T5 中 `setCppParser(nullptr)` 删除，非 CPP 类型也不再由 `Editor` 擅自清空外部 parser，这点需与 T5 一起确认预期：外部注入 parser 的 owner 是外部）。
   - 在 `TestEditorGeneral` 中可测「无 manager 连接的裸 `Editor` 调 `setFileType` 不替换 `mParser`」，配合显式 `parse=true` 时对当前 `mParser` 的 `reparse()` 行为用 `readCount`/`parseStarted` spy 断言。
3. **文本自动 reparse 规则保持**（新增精确计数）：
   - 用带 `mParser` 的 editor 和 `QSignalSpy` 或流读取计数验证：同行插入字符（行数不变、光标仅 `CaretX` 移动）不立即发起 reparse；插入换行（行数变化）发起一次 reparse；同行修改后垂直移动光标（`CaretY`）发起一次 reparse。测试中用 `QTRY_COMPARE`/事件循环收敛等待后台结束后再断言，避免固定 `msleep` 竞态。
4. **`autoReparseEnabled` 开关行为**（新增，覆盖 P6）：
   - 默认 `true`；关闭后 `replaceContent`（改变行数）、同行编辑后 `CaretY` 移动等触发 `onStatusChanged` 的操作**均不产生后台解析**（流回调读取计数保持 0、`!parser->parsing()`）。
   - 关闭期间手动 `demo/e->reparse()` **仍能正常解析**（验证 P6「开关只挡自动、不挡手动」语义）。
   - 嵌套恢复：先外层设 `false`，内层按「保存（得 false）→ 关 → 恢复 → `reparse`」流程执行，内层结束后开关仍为 `false`（未被误恢复成 true），随后手动 `reparse` 仍有效；另测原状态为 `true` 时恢复回 `true`。
5. **既有契约回归**：`test_load_file_skips_duplicate_reparse`、`test_hide_stops_parsing_and_allows_reparse_after_show` 保持原逻辑通过（hide 停止契约本次不改）。

### 7.2 `test-editor` → `TestEditorManagerReparse`（`RedPandaIDE/test/test_editor_manager_reparse.cpp/.h`）

测试夹具调整（P7 后）：
- `init()` 中创建 `mSettings` 后设置全局 `pSettings = mSettings.get()`（原 `mCompletionSettings` 仍保留或指向 `&pSettings->codeCompletion()`），`cleanup()` 中先关闭/删除所有创建的 tab 与 manager（确保无后台解析残留引用悬空 settings）再恢复 `pSettings = nullptr`。
- 验证 `newEditor` 在 `pMainWindow == nullptr` 下依赖 P7 空值保护正常执行；若测试 `closeEditor`/`doRemoveEditor` 路径也触及 `pMainWindow->fileSystemWatcher()` 等空指针，在 `doRemoveEditor` 同步补保护并在测试中覆盖。

用例（除手工构造 editor 的既有用例外，**直接调用 `mManager->newEditor` / `mManager->openFile` / `mManager->openFiles` 写真实流程单测**）：

- **P7 `newEditor` parser 分配**（新增）：在 `test-editor` 直接调 `mManager->newEditor(filename, encoding, FileType::CppSource, contextFile, newFile, page)`，断言 `e->parser()` 按 `shareParser` true/false、contextFile 匹配、`syntaxer` 语言正确分配（非 `nullptr` 且共享关系符合预期），且 `setCppParser` 已绑定（不需要测试手动再设 parser）。
- **P7 `openFiles` 批量打开抑制与收尾一次解析**（新增，对应原 §5.1 第 2 条）：
  - 用临时目录真实写 3 个 `.cpp` 文件（各含不同符号，避免 `early-skip` 干扰计数），调 `mManager->openFiles({f1, f2, f3})`；
  - 用共享 parser 上的 `parseStarted`/`parseFinished` `QSignalSpy` 或解析完成后的 AST 断言：批量结束后**最终活动 editor 是 `f3`**，`parser` 中已解析出 `f3` 的符号，且 `parseStarted` 次数为 **1**（循环中前两个非活动文件与中间 tab 切换均未发出解析）；所有 editor 的 `autoReparseEnabled` 在结束后恢复为进入前的值。
- **P7 批量开关嵌套与外部已关闭状态保持**（新增，覆盖 P6）：进入 `openFiles` 前人为把某 editor `setAutoReparseEnabled(false)` 或外层先 `beginUpdate`，调用后确认该 editor 在批量结束后仍为 `false`、嵌套计数归零；嵌套 `beginUpdate` 内 open 文件不中途解析。
- **P7 `openFile` 新建/已存在/context/激活行为**（新增，参数化覆盖 T1/T2/T9 最终定案）：
  - 新建 `activate=true` 解析次数精确断言（只 1 次解析最终文件）；新建 `activate=false`（非活动）是否立即解析按 T2/T9 定案断言；
  - 重复 `openFile` 打开同一已打开文件且不改变 context/fileType 时，`currentFileChanged == false`（同文件）不触发 reparse（`parseStarted` 增量为 0，覆盖 `parser-lifecycle-design.md:139` 契约）；
  - 跨文件 `openFile` 切到另一已打开 tab 时解析目标文件且 `parseStarted` 增量精确为 1；模拟用户直接 `mLeftTabs.setCurrentWidget(otherEditor)` 切 tab 时也精确只解析一次；
  - 目标 `Editor` 所在面板容器 `setVisible(false)`（祖先不可见，切 `currentWidget` 不触发 `Editor::showEvent`）时：`openFile` 跨文件激活按 T1 推荐预期**不当即解析**（`parseStarted` 增量 0），随后把该面板容器 `setVisible(true)` 显示出来时触发 `showEvent`/`onEditorShown` 恰好解析 1 次（覆盖 T1 推荐方案）。

1. **现有 3 用例原样保留并通过**（`test_shared_parser_switches_editors`、`test_split_panels_use_their_own_parsers`、`test_batch_update_reparses_only_final_editor`），它们已覆盖精确 `parseFinished` 次数和批量抑制。
2. **manager parser 分配正确性**（新增）：
   - `createParserForEditor` / manager 更新 parser 方法在 `shareParser=true` 下对同面板同语言返回相同共享 parser、不同面板返回各自共享 parser；`shareParser=false` 下返回各自独立 parser；设了 `contextFile` 且对应 editor 存在时返回 context editor 的 parser（`contextFile` 分支需 `getOpenedEditor` 在 tab 容器中找得到，可用 manager tabs 内的 editor 测）。
3. **文件类型/上下文/归属更新 parser 且不重复 reparse**（新增，覆盖 T5/T6）：
   - 对已放入 manager tab 的 editor，验证触发 `setFileType`（语言变化，如 CppSource → Text → CppSource，或 CppSource ↔ CSource 按 `calcParserLanguage` 实际语言差）后 parser 由 manager 换好，且一次 `setFileType` 只产生一次对应新 parser 的解析（`parseStarted` 计数精确断言，不多发 `parseStarted`）。
   - parser 未发生变化的 manager `updateParserForEditor` 调用（若该接口语义是只在变化时 reparse）不产生额外 `parseStarted`。
4. **单次切 tab 只触发一次解析**（新增，覆盖 T1）：
   - 模拟用户切 tab：`tabs.setCurrentWidget(b)` / `b->show()`，在 `QSignalSpy` 上断言 `parseStarted` 精确增加 1 次（不是 2 次）；`parser` 的 `statementList` 中包含 `b` 的文件语句。
5. **`refreshNonProjectParsers`（P9）行为**（新增，在 `test-editor` 直接调 manager 方法测试）：
   - 测试前把 `pSettings->codeCompletion().shareParser()` 改为 true（测试后恢复原值），创建两个非工程 editor 放入同一面板（一个当前活动、一个可见当前或共享同一共享 parser），记录非工程共享 parser 指针后调用 `mManager->refreshNonProjectParsers()`：
     - 断言重配后共享 parser 配置（include/宏）已更新，且该共享 parser **只被解析一次**、`parseStarted` 次数精确为 1（不为 2），解析目标文件是当前活动非工程 editor 的文件（`mActiveFileName` 对齐——可通过 `findStatement` 或 `isFileParsedInContext` 断言当前活动文件的符号可查）；
     - `shareParser` 从 true 改为 false 后再调用：断言 editor 的 `parser()` 已从共享 parser 切换成各自独立的 parser（指针不再相等），且原共享 parser 不被误当非共享循环重复刷；
     - `shareParser=false` 下两个可见非工程 editor 各用独立 parser：调用后各自 parser 都解析出了自己的符号（屏幕高亮 AST 已恢复）；不可见 tab 的独立 parser 不被抢着解析（延迟到 `onEditorShown`）；
     - 工程 parser 不被误重配（在 `test-editor` 桩 `Project::inProject` 返回 false，可通过给非工程 editor 设 `contextFile` 指向另一个带特定 projectFiles 的独立 parser 或直接断言 `reconfigureNonProjectParsers` 只对非工程 parser 集合重配来验证不误伤）。
6. **关闭 tab / 嵌套批量关闭的解析次数与目标**（新增，覆盖保留项回归）：
   - 非批量关闭当前 tab 后，剩余活动 tab 的共享 parser 解析到剩余活动文件；关闭另一个非活动 tab 不额外多刷无关 `parseStarted`；
   - `beginUpdate` 外层包裹多次 `closeEditor` 与单个 `closeAll`/`closeOthers` 路径（在测试夹具可调用范围内）验证只解析最终剩余活动 editor；全部关闭后无新解析。

### 7.3 `test-widgets` → `TestWidgets`（`RedPandaIDE/test/test_widgets.cpp/.h`）

1. **保留 `test_editor_color_scheme_demo_parser_is_self_contained` 原自包含断言并扩充**（覆盖 T7，不向 widget 生产代码加测试专用计数器）：
   - 原有断言保留：`demo` 非空、`demo->parser()` 非空、初始 `includePaths` 为空、`resetForReuse` + `addIncludePath` + `parseFileBlocking` 后 `iostream_value` 与 `conio_value` 均可找到。
   - 新增「构造后零迟到后台解析」断言：构造完 widget 拿到 `demo->parser()` 后立即挂上 `QSignalSpy(parseStarted)` 并检查 `!parser->parsing()`，然后 `QCoreApplication::processEvents()` 加短暂事件循环泵（如 `QTest::qWait(50)`），断言 `parseStarted` 增量为 0 且 `!parser->parsing()`（任何构造期漏发、迟醒的后台解析都会发出 `parseStarted`，可确定性抓到）。连续循环构造/销毁 widget 多次（如 50 次）验证无后台流回调在析构后触发。
   - 若 T7 选 7a（widget 构造末尾显式同步解析一次）：额外断言构造返回后 `parser->findFileInfo("editdemo.cpp")` 非空、`findStatement("main")` 非空（初始演示代码自带 `main` 函数，无外部 include 也能解析出来）——既验证语义色数据来源已就绪，又验证同步解析已完成、无后台残留。
2. **配色切换时 `editDemo` 的解析行为**（新增，随 T7 定案）：
   - `editDemo` 设 `autoReparseEnabled == false`：切换配色方案/配色项等 widget 内操作（`onSettingChanged` 路径）不改变文档行数或触发自动后台 reparse（`parseStarted` spy 增量为 0）。
   - 若 T7 选 7a 且希望换方案时语义高亮颜色表更新立即生效（`setStatementColors` 已直接换颜色表并重绘，无需重解析 AST；已解析出的 StatementKind 关联不变）：验证换方案前后已存在的 `main`/`x` 等语句结果不丢失、无额外后台解析。

### 7.4 `Project::renameUnit` 空指针回归（若 T8 选 A）

- 评估 `test-widgets` 或 `test-refactor` 中可构造最小 `Project`（`Project` 构造函数需非空 `QFileSystemWatcher*`，可传真实实例 + `QTemporaryDir` 中的最小 `.dev` 文件）。
- 用例：创建含一个未在编辑器打开的单元的工程，调用 `renameUnit(unit, newName)`，断言不崩溃、工程文件列表更新为新文件名（原崩溃场景）。若构造 `Project` 在该 Suite 桩依赖过重，则在文档中说明并选一个可落地的现有 Suite（不硬塞不匹配的 Suite）。

### 7.5 `EditorOpenRequest` 批量共用层（P8）与 `mEnabled` 删除的测试覆盖

- **`EditorOpenRequest` 批量重载**（在 `test-editor` 的 `TestEditorManagerReparse` 直接测，对应 P8 共用层）：
  - 传入带不同 `page`（左/右面板）、不同 `order` 顺序和布局参数（`caretX/Y`、`wordWrap`、`readOnly`）及 `focused` 目标的 `QList<EditorOpenRequest>` 列表，批量结束后断言：所有 editor 按预期落在指定面板与 tab 顺序上；光标/只读/wordWrap 已应用；激活的是 `focused` 目标；两个面板的可见当前 tab 均被解析且每个只解析一次（`parseStarted` 计数精确断言），中间非当前 tab 未被解析；全部 editor 的 `autoReparseEnabled` 恢复原值。
  - `loadLastOpens` 的 JSON → `EditorOpenRequest` 字段映射若抽成独立静态函数/自由函数（不依赖 `MainWindow` 实例，输入 `QJsonObject`、左右 `QTabWidget*` 指针参数即可返回 `QList<EditorOpenRequest>`），则在 `test-editor` 直接单测 JSON 字段映射（含 `onLeft=false` 走右面板、`focused` 识别、只读/光标/encoding/contextFile 保留、文件不存在的跳过规则），让 `MainWindow::loadLastOpens` 只剩读文件与调 manager 的薄壳。同理 `openProject` 从 layout 收集请求列表也可抽成纯收集函数测试顺序与 `focused` 选择。
- **`mEnabled` 删除的回归覆盖**：
  - 既有测试里没有任何 `setEnabled` 依赖，全量 `ctest` 验证无编译/行为退化；补一条断言确保新建 `CppParser` 默认即可 `parseFileBlocking` 并 `findStatement`（现有大量 parser 测试已覆盖），并验证删除 `!enabled()` 后补全/类浏览器在非空 parser 上正常返回（现有 `TestEditorSymbolCompletion`、`ClassBrowser` 相关测试覆盖）。
- **`MainWindow` 薄壳层覆盖说明**：`openProject` 的对话框/工程切换/模型挂载部分和 `loadLastOpens` 的文件读取仍因 `pMainWindow == nullptr` 无真实 `MainWindow` 实例而不直接单测；但「要打开哪些项、什么顺序、落到哪个面板、布局参数和焦点是谁」的纯数据逻辑经上述抽取后在 `test-editor` 可测，批量打开与解析次数由 `EditorManager` 层直接测。
- 端到端与竞态验证：
    - Qt 6.12.1 本地构建直接运行 `test-widgets`（无 gdb）6~8 路并发压测至少数千轮完整 `TestWidgets`（原失败环境 1600 轮约 9~10 次失败，修复后目标 0 失败）；
    - Qt 5.15 Release 与 Debug 按仓库规则先 Release 后 Debug 构建 `all-test-targets` 并跑完整 `ctest --output-on-failure`，两套全绿；
    - 按测试/行为核实是否需要标准库 Parse profile：本次改动不改 parser 解析算法本身（只改触发/归属），若最终未改 `src/parser/` 代码则不属于 parser 算法修改；若后续改了 parser 代码则按规则提供标准库 profile 对比。

### 7.6 P10 程序化批量/全文档改文本的测试覆盖

- **`test-editor` → `TestEditorGeneral`**（裸 `Editor` + 外部注入 `mParser`）：
  1. `reformat(true)`：内容替换行数变化时 `parseStarted` 计数精确为 **1**（不双发），文本为格式化后内容；`reformat(false)`：文本已格式化且 `parseStarted` 计数为 **0**（验证开关挡住了 `replaceContent` 经 `onStatusChanged` 的自动解析）。
  2. 开启 `mEditorSettings->autoFormatWhenSaved`（或 `removeTrailingSpacesWhenSaved` 搭配行数变化场景）时调用 `save(false, false)`：磁盘文件已保存格式化结果，但 `parseStarted` 计数为 **0**；调用 `save(false, true)` 且 editor 可见时恰好解析 **1** 次。
  3. `trimTrailingSpaces()` 不加新接口：保持编译兼容，原有文本清理行为不变（不为其断言 `parseStarted`，明确它本就无自动解析契约）。
- **`test-refactor` → `TestCppRefactor`**（`test_cpprefactor.cpp`）：
  1. **多文件重命名后内部收尾生效**：准备跨多个打开 editor 的工程引用，不调用任何 `MainWindow` 逻辑、直接 `refactor.renameSymbol` 或 `refactor.applyRename` 后，断言共享/工程 parser 能查到新符号且查不到旧符号（验证内部收尾解析一次完成）。
  2. **「绝不出现半改名混合态」快照断言**：在流读取回调里，每次被解析读取 `editdemo`/打开 editor 内容时抓取**当时所有打开被改 editor 的内容快照**存入向量；`applyRename` 结束后遍历全部快照，断言每一张快照要么所有被改位置都是旧名、要么所有被改位置都是新名，**绝不出现部分文件已改、部分未改的中间组合**。此断言在原实现（行数变化触发第 1 文件中途 reparse）下可被确定性/压测触发验证，在 P10 外层开关保护下恒成立（构造刻意让替换改变行数的代码以覆盖条件①）。
  3. **`renameUndefinedLocalVariable` 覆盖**：对局部未声明变量重命名后，断言 `editor` 内容正确且 parser 对新名字查询命中、旧名字查不到（不依赖手动 `parseFileBlocking` 补刀）。
  4. **`prepareRename` / `findOccurrences` 不改文本语义保持**：原重命名拒绝/回滚测试（如 `test_rename_rejects_project_external_reference`、`test_rename_project_open_editor_undo_and_stale`）原样通过。
- **普通查找替换（`on_btnReplace_clicked` 外层批量逻辑）**：
  - 若把「对一组 editor 静默执行替换回调并收尾去重解析」抽成不依赖 `MainWindow` 实例的可复用辅助（或 `EditorManager` 小方法），在 `test-editor` 直接测：同行替换（行数不变）后 `findStatement` 立即可查新文本中的符号，不需要移动光标触发 `CaretY`；每个涉及的 parser 仅解析一次；外层已关 `autoReparseEnabled`（`old=false`）时结束后仍保持 false；回调中途失败返回时已涉及的 editor 开关全部恢复原值。
  - `replaceInUnopenedFile` 用栈上纯 `QSynEdit` 的行为保持原测试覆盖（`test-file-search` 已有替换测试 Suite，按 AGENTS.md 职责归属若改动涉及 `SearchResultReplacer` 本体需跑 `test-file-search`；本方案不改 `SearchResultReplacer` 本体，仅跑回归确认）。

## 8. 实施顺序与文档/日志收尾（讨论确认后再执行）

1. 按 T0–T9 逐一与用户确认定案，把确认结果回填本文档对应条目状态（去掉「讨论稿」标记或转为实施记录）。
2. 测试先行：先写第 7 节确定的测试，确认新增用例在当前代码上的失败/冗余暴露符合预期（注意测试先行的目标是验证新契约断言能抓旧行为，不为跑红而硬写错断言）。
3. 严格按确认范围修改生产代码（`Editor`、`EditorManager`、`MainWindow`、`EditorColorSchemeWidget`，以及 T8 确认后的 `Project`），不碰 `CppParser` 解析算法与本次未确认的 hide/stop 行为。
4. 自审完整 diff（用户规则：不使用 sub-agent 审核），完成 Qt6.12.1 压测、Qt5 Release/Debug 全量回归；提交前征得用户「提交」授权（合并/推送分别需明确指令）。
5. 文档同步（实施完成后）：
   - 更新 `docs/design/parser/parser-lifecycle-design.md`（§3 所有权、§5 停止与批量/重解析触发契约，使其描述现状而非改动过程）；
   - 核对 `docs/design/architecture.md` 及 `docs/design/editor/` 下现有文档是否需同步 parser 归属与 reparse 触发描述；
   - 按 AGENTS.md 规则，已完成实施方案加完成时间戳移入对应模块 `history/`（本提案文件届时移入 `docs/design/editor/history/YYYY-MM-DD-...` 或并入现行设计后移除，按目录既有命名处理）；
   - `NEWS.md` 若有用户可见行为修复（如消除配色页多余后台解析/卡界面、打开文件重复刷新类浏览器）则在当前版本节记录。

## 9. 顺带发现但未授权处理的事项（备忘）

- `Editor::hideOccured` 信号（`editor.h:360`）已声明并在 `editormanager.cpp:179` 连接到 `MainWindow::removeInfosForEditor`（签名还不匹配：`hideOccured(Editor*)` vs `removeInfosForEditor()`，Qt5 允许槽参数少于信号，编译可过），但 `hideEvent` 从未 emit 它。属于既有死信号，本次不碰，仅记录。
- `Project::renameUnit` 的 `editor` 空指针解引用（见 T8）。
