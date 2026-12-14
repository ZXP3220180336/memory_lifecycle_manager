# 最终归档说明

归档标识：**v1.0.0，2026-12-11**。这是当前学习阶段的源码与知识资料快照，CMake 项目版本为 1.0。后续修改后应导出新标识的包，以便区分验证结果。

## 归档内容

- 7 个实验页、51 个场景，完整 src 与 tests。
- docs 中的 12 篇专题及学习导航；保留用户新增知识文档的原始文件名与正文。
- README、CMakeLists.txt、.gitignore、本说明与导出脚本。
- 本次验证的 3 份 Qt Test 报告和 23 张离屏截图，位于包内 validation。
- `MANIFEST.sha256`：包内文件逐项 SHA-256，清单自身不包含在清单中。ZIP 旁的 `.sha256` 文件记录 ZIP 整体摘要。

输出位于 `dist/memory_lifecycle_manager-v1.0.0-2026-12-11.zip`。ZIP 不含 build、.qtcreator、Git 元数据、Qt SDK、编译器或可执行文件；它是可重建的源码归档，不是免安装运行包。原项目的本地构建目录仍保留。

## 阅读入口

从 [文档总览](docs/README.md) 开始。基础知识为 RAII、移动语义、栈展开和 noexcept；实验专题覆盖独占、共享、弱引用、延迟删除和隐式共享。知识文档中版本相关 API、源码行号、历史验证结论保留其原有语境，不应当作所有版本都一致的保证。

本次整理只调整导航、归档说明及过时的交叉引用，不改写知识专题的技术正文，也不增加实验场景。归档验证不会自动证明每个教学片段均能独立编译或满足所有平台条件。

## 从归档恢复构建

将 ZIP 解压到可写目录，在解压所得项目根目录打开 Qt Creator 的 CMakeLists.txt，选择 Qt 6 Desktop Kit。也可以在配置好 Qt、编译器、CMake 和 Ninja PATH 的终端运行：

```powershell
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH="D:/Qt/6.11.2/mingw_64" -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
./build/memory_demo.exe --demo 1
./build/memory_demo.exe -platform offscreen --capture build/screenshots
```

Qt 路径替换为自己的安装位置。要求 C++17、CMake 3.21+，CMake 声明 Qt 6.2+；实际验证版本见下节。只构建 GUI 可设置 `-DBUILD_TESTING=OFF`。运行时需能找到 Qt 和对应编译器的运行库。非 Windows 平台按相应 Qt Kit 配置，程序名通常不带 `.exe`；本次未验证这些平台。

文档中的 `E:/FILE/...` 项目历史位置和 `D:/Qt/...` 源码位置不需要在另一台机器上复刻。项目构建使用相对源码路径，不依赖参考项目 concurrency_demo。

## 本次验证

本次使用 Qt 6.11.2、MinGW GCC 13.1、Ninja、Debug 配置，在独立的 `build/archive-2026-12-11` 目录重新配置并构建成功。

| 检查 | 结果 |
| --- | --- |
| CTest | 3/3 通过 |
| Qt Test | 86 项通过，0 失败；生命周期 46、延迟删除 20、隐式共享 20，含初始化与清理 |
| 截图入口 | 全部场景检查通过，退出码 0，生成 23 张 PNG |
| 界面抽查 | 隐式共享汇总与工作线程删除截图的中文、布局和结果正常 |
| 文档 | 本地文件链接及代码围栏检查通过 |

报告与截图随包保存于 validation。测试仍有离屏字体目录和 propagateSizeHints 平台提示，不影响测试断言；截图入口加载微软雅黑后显示正常。交付前另对 ZIP 解压文件逐项执行 SHA-256 校验，并检查源码、中文知识文档、报告与截图均纳入，构建缓存及本机 IDE 配置均排除。

验证限于程序及已注册测试。知识文档中的错误、程序终止、悬空访问示例不作为正常场景执行；没有重新编译文档中所有独立示例，也没有进行堆内存检测或跨平台、通用并发压力测试。

## 再次导出

在项目根目录执行，EvidenceDirectory 指向完成测试和截图生成的构建目录：

```powershell
powershell -NoProfile -File scripts/Export-Archive.ps1 -ArchiveName memory_lifecycle_manager-v1.0.0-2026-12-11 -EvidenceDirectory build/archive-2026-12-11
```

若 Windows 本地执行策略禁止运行这个已审阅的脚本，可为本次进程增加 `-ExecutionPolicy Bypass`（放在 `-File` 前）；不需要修改机器或用户的持久执行策略。组织策略仍应遵循所在环境的要求。

不提供 EvidenceDirectory 时只归档源码和文档，不生成 validation。脚本采用白名单收集文件，拒绝覆盖已有 ZIP 或暂存目录；重新导出时使用新的 ArchiveName。包中的报告只对应导出时提供的证据，未来源码更改后应重新构建、测试并生成截图。

检查 ZIP 整体摘要：

```powershell
Get-FileHash dist/memory_lifecycle_manager-v1.0.0-2026-12-11.zip -Algorithm SHA256
```

将结果与旁边 `.zip.sha256` 文件比较。解压后也可以逐行读取 MANIFEST.sha256，对每个相对路径执行 Get-FileHash 验证内容。归档脚本会保留 staging 目录供核查，但仅 ZIP 及其旁边的摘要文件需要作为交付物保存。
