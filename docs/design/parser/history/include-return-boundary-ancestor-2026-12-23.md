# FileBoundary 返回标记的 boundaryAncestor 修正

## 问题

Preprocessor 的 FileBoundary 包含进入文件和子 include 结束后返回包含者两种标记。旧实现只在 openInclude 追加 boundaryAncestor，closeInclude 生成返回标记时不追加。Parser 按文件递增的 FileBoundary 序号读取归属，返回标记会使后续序号越界，QStringList::value 默认返回空字符串，从而伪造边界外 occurrence。

windows.h 的 guiddef.h 实际进入 7 次，但有 2 个返回标记；7 个真实 ancestor 与 9 个 FileBoundary 不一致，是该问题的实际证据。

## 不变量

1. 每一个进入或返回 FileBoundary 都必须有对应 boundaryAncestor。
2. 返回包含者时沿用该包含者原来的 boundaryAncestor，不重新计算边界，也不把返回当成新的跨边界进入。
3. 返回标记必须保留，用于恢复实际文件和后续声明位置；不能通过删除标记规避归属错位。
4. 空 ancestor 只允许真实的边界外归属，不得作为越界回退参与 Statement 合并。
5. FileInfo、Statement occurrence 和 ReplayRecord 的修正都不能替代标记与 ancestor 的一一对应。

## 实现

closeInclude 在追加返回包含者的 FileBoundary 时，同步执行：

```cpp
session.boundaryAncestors[parsedFile->fileName].append(parsedFile->boundaryAncestor);
```

## 验收

- 最小测试覆盖 A 内声明 → include B → 返回 A 后声明；进入前、B 内和返回后的 Statement 都以 A 为跨边界祖先。
- windows.h 直接失效并重扫，Statement 数量稳定；旧实现每次增加 23977 个 Statement。
- Release/Debug 全量 CTest 均 7/7 通过。
- bits/stdc++.h 公开接口完整；Statement 从 61356 修正为 61321。
- 性能原始数据与限制见 `../../../profile/parser/windows-invalidation-result.md`。

完成日期：2026-12-23。
