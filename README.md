# Qt 内存管理实验室

**最终归档版：v1.0.0 · 2026-12-11。** 本项目包含可运行的生命周期实验和配套知识文档。先阅读 [文档总览与学习路线](docs/README.md)，归档范围、恢复构建及校验方式见 [归档说明](ARCHIVE.md)。新增的 RAII、移动语义与引用、栈展开、noexcept 专题已纳入导航，保留其原始文件名及内容。

参考 `E:/FILE/Qt/async_coding/concurrency_demo` 的编号页签、中文说明、独立示例目录、专题文档和 Qt Test 组织方式。当前实现 **7 个实验页、51 个使用场景**：std::unique_ptr 8 个、QScopedPointer 5 个、std::shared_ptr 7 个、QSharedPointer 7 个、弱引用对照 10 个、deleteLater 6 个、隐式共享 8 个。既可对照两种解析器独占所有权，也可逐项对照标准库与 Qt 的共享所有权、回调保活、强引用环和弱引用，再通过真实事件循环和工作线程观察 QObject 的延迟销毁，最后比较 Qt 值对象的写时复制与智能指针的对象共享。

## 开始运行

1. 用 Qt Creator 打开本目录 `CMakeLists.txt`。
2. 选择 Qt 6 Desktop Kit，例如本机 Qt 6.11.2 MinGW 64-bit。
3. 构建并运行 `memory_demo`。
4. 选择页签和场景，阅读“预期观察”，点击“运行当前场景”，对照代码和构造 / 析构日志。
5. “运行本页全部”会依次执行该页场景并展示汇总；可以反复运行。
6. 第 6 页异步等待对象实际销毁，工作线程场景还会等待线程清理完成。运行期间禁用场景切换和重复启动，可取消当前运行。
7. 第 7 页观察共享前后的数据地址和内容，以及自定义共享数据块的真实生命周期；该页“自定义数据块”计数不代表 QString、QImage 等内置类型的分配次数。

要求：C++17、CMake 3.21+、Qt 6.2+ Widgets；开启测试时需要 Qt Test。当前使用 Qt 6.11.2 验证，未实测其他版本。CMake 中最低版本表示接口目标，并非已验证范围。

## 场景

| 页签 | 使用场景 | 重点 |
| --- | --- | --- |
| 1 unique_ptr | 局部解析器与临时数据 | 块结束时逆序析构 |
| 1 unique_ptr | 提前返回与异常 | 异常栈展开在进入 catch 前释放资源 |
| 1 unique_ptr | 工厂与执行函数 | make_unique、按值返回、move 转移、原指针变空 |
| 1 unique_ptr | API 边界与资源替换 | get 只借用；release 不删除；立即接管；reset 清空 |
| 1 unique_ptr | 文档会话成员 | PImpl、前置声明、在 .cpp 定义析构 |
| 1 unique_ptr | C 文件资源 | 实际临时文件读写，状态型删除器 fclose |
| 1 unique_ptr | 容器独占持有解析器 | 按值接收 + move 入 map、复用同一实例、替换时释放旧实例 |
| 1 unique_ptr | 工厂返回新解析器 | 容器保存创建函数、每次 create 创建新实例、调用者决定生命周期 |
| 2 QScopedPointer | 局部解析器与临时数据 | 独占，不可复制 / 移动 |
| 2 QScopedPointer | 提前返回与异常 | 多退出路径统一清理 |
| 2 QScopedPointer | 配置替换 | data 借用，reset 销毁旧资源并接管新资源 |
| 2 QScopedPointer | 文档会话成员 | 固定所有权的 PImpl |
| 2 QScopedPointer | SDK 句柄 | 模拟 open/close API，静态 cleanup，异常路径释放 |
| 3 shared_ptr / 4 QSharedPointer | 基本共享 | copy 共同拥有；move 交接一份引用；最后一个强引用释放才析构 |
| 3 shared_ptr / 4 QSharedPointer | 容器与客户 | 修改同一个对象；替换容器条目后客户仍持有旧对象 |
| 3 shared_ptr / 4 QSharedPointer | 函数与回调 | 按值参数和捕获可保活，引用参数只借用；清空回调才释放捕获 |
| 3 shared_ptr / 4 QSharedPointer | 自定义删除器 | 最后一个强引用释放时只执行一次清理 |
| 3 shared_ptr / 4 QSharedPointer | 自身共享引用 | enable_shared_from_this / QEnableSharedFromThis 复用已有所有权 |
| 3 shared_ptr / 4 QSharedPointer | 强引用环 | 外部指针清空后仍保活；主动拆环并最终清理 |
| 3 shared_ptr / 4 QSharedPointer | 弱反向引用 | weak_ptr / QWeakPointer 不保活，提升成功取得临时强引用 |
| 5 弱引用对照 | 1A / 1B：弱观察不保活 | owner 退出作用域后对象销毁，弱引用仍可保存 |
| 5 弱引用对照 | 2A / 2B：临时取得所有权 | lock / toStrongRef 成功后保活，临时强指针退出作用域才释放 |
| 5 弱引用对照 | 3A / 3B：空与失效 | 默认空、对象销毁后均提升失败；检查提升结果再访问 |
| 5 弱引用对照 | 4A / 4B：弱回调 | 按值捕获弱指针；对象存活时执行，销毁后安全跳过 |
| 5 弱引用对照 | 5A / 5B：弱缓存 | 存活命中复用对象，失效重建；缓存不承担保活责任 |
| 6 deleteLater | delete 与 deleteLater 对照 | 立即析构与请求删除后返回事件循环的时序 |
| 6 deleteLater | QPointer 观察 | 请求删除后仍可非空；QObject 销毁时自动清空 |
| 6 deleteLater | 槽函数内请求删除 | 槽尾先于析构，当前调用先执行完 |
| 6 deleteLater | 父子对象清理 | 对父对象请求延迟删除，实际析构时清理两个子对象 |
| 6 deleteLater | 工作线程对象清理 | finished → worker.deleteLater，核对析构线程并等待线程结束 |
| 6 deleteLater | 共享指针延迟删除器 | 最后强引用释放 / 弱提升失败与 QObject 实际析构是两个时刻 |
| 7 隐式共享 | QString 值复制与写时复制 | 两个值先共享字符数据，修改副本后原值保持不变 |
| 7 隐式共享 | QByteArray 只读和可写访问 | constData 不分离；data 获取可写指针时即可分离 |
| 7 隐式共享 | QList<QString> 分层共享 | const 遍历不分离；外层容器和内层字符串分别处理写入 |
| 7 隐式共享 | 函数按值传参和返回 | 按值副本修改独立；const 引用只读借用 |
| 7 隐式共享 | QImage 像素与显式深拷贝 | constBits 观察共享，像素写入分离，copy 直接复制像素 |
| 7 隐式共享 | 自定义 SharedRecord | QSharedDataPointer 自动分离，真实记录 Data 构造 / 拷贝 / 析构 |
| 7 隐式共享 | 共享指针与值快照对照 | QSharedPointer 修改同一 QString 对象，独立 QString 值保持快照 |
| 7 隐式共享 | 外部缓冲区包装 | fromRawData 不拥有外部字节；Qt 写副本时分离，原包装结束后才外部写 |

日志来自实际对象构造、析构与断言结果，不是预先写好的动画。第 1 至 5 页和第 7 页同步执行，场景函数返回时完成清理；第 6 页异步运行，等待实际销毁通知，工作线程场景还需确认线程结束后才汇总。每次运行都重新创建资源，不把请求 `deleteLater()` 当成清理已经完成。

共享指针两页各有 7 个对应场景，分别构造 / 析构 `1、2、1、1、1、2、2` 个被跟踪对象，最终存活均为 0。标准库页显示真实 `use_count()`，只用于单线程观察；Qt 没有公开的引用计数查询接口，Qt 页通过地址、弱引用提升和真实析构记录验证生命周期，不显示模拟的计数。强引用环先展示保活，再明确拆环，且设有异常路径清理守卫。

弱引用页按主题交错排列：每组 A 使用 std::weak_ptr，B 使用 QWeakPointer，便于相邻比较。10 个场景构造 / 析构数依次为 `1、1、1、1、1、1、1、1、2、2`；运行本页全部时合计各 12 次，最终存活为 0。弱引用保留控制块与业务对象存活是两件事；Resource 计数不统计控制块，也不代表内存分配次数。

延迟删除页的 6 个场景构造 / 析构数依次为 `2、1、1、3、1、2`；运行本页全部时合计各 10 次，最终存活为 0。正常教学路径交还控制权给应用事件循环，不靠 `processEvents()` 或嵌套 `QEventLoop::exec()` 强行等待删除。工作线程场景真实执行 `QThread`，其余延迟删除场景在 GUI 线程观察。

隐式共享页的 8 个场景使用真实 Qt 类型，检查数据地址、内容独立性和分离时机。仅第 6 个场景跟踪自定义 `SharedRecordData`，各场景自定义数据块构造 / 析构数依次为 `0、0、0、0、0、2、0、0`；运行本页全部合计各 2 次，最终存活为 0。其他场景显示 0 不代表没有分配内存。页面不读取 Qt 私有引用计数，也不把地址变化换算成内存分配次数；所有隐式共享场景均在单线程执行。

`Resource` 统计计入被跟踪的普通 C++ 对象；解析器和第六页的 QObject 在实例内放置跟踪成员，因此编号分别对应实际解析器或 QObject 实例。QObject 的跟踪成员析构日志与整个 QObject 析构完成不是同一条通知，延迟删除页还观察 `destroyed` 和 `QPointer`，完成必要清理后才汇总。C FILE* 和模拟 SDK 句柄使用独立的关闭次数检查，因此这些场景的 Resource 构造 / 析构计数为 0 是正常的。统计不包括所有辅助 QObject、线程对象或共享控制块，也不表示堆内存分配次数。运行全部时对象编号在每个场景重新从 1 开始。

## 目录和阅读顺序

```text
src/app/main.cpp                    七页装配、命令行、截图入口
src/common/lessonwidget.*           场景选择、示意代码、日志与结果展示
src/common/trace.*                  实际资源构造 / 析构审计
src/demos/01_unique/uniquedemos.*    基础 6 场景 + unique_ptr PImpl + 页签装配
src/demos/01_unique/parserownership.*  解析器接口、派生类、注册表与工厂
src/demos/01_unique/parserdemos.*    2 个解析器所有权对照场景
src/demos/02_scoped/scopeddemos.*    5 个独立场景 + QScopedPointer PImpl
src/demos/03_shared/shareddemos.*    7 个 std::shared_ptr / weak_ptr 对照场景
src/demos/04_qshared/qshareddemos.*  7 个 QSharedPointer / QWeakPointer 对照场景
src/demos/05_weak/weakdemos.*       5 组弱引用主题的交错装配
src/demos/05_weak/stdweakdemos.cpp  5 个 std::weak_ptr 场景
src/demos/05_weak/qtweakdemos.cpp   5 个 QWeakPointer 场景
src/demos/06_deferred/deferreddemos.*  6 个异步场景、销毁跟踪与线程清理
src/demos/06_deferred/deferredwidget.*  异步运行、取消与结果展示
src/demos/07_implicit/implicitdemos.*  8 个隐式共享和写时复制场景
src/demos/07_implicit/sharedrecord.*  自定义共享值类型与数据块审计
tests/memorytests.cpp               生命周期和 GUI 操作测试
tests/deferredtests.cpp             异步生命周期、线程清理、取消与重启测试
tests/implicittests.cpp              写时复制、嵌套共享、自定义数据块和 GUI 测试
docs/                              专题说明
scripts/Export-Archive.ps1          导出源码、文档及可选验证证据，生成 SHA-256 清单
ARCHIVE.md                         归档范围、复现步骤、验证边界
```

第 1 至 5 页和第 7 页每个 `Scenario::run` 对应一个可直接阅读的使用场景，第 6 页使用独立异步运行器保存场景状态和日志，直到清理完成。界面中的代码是精简示意，含 `...` 的片段不是完整可编译程序；真实可编译实现位于七个 demos 子目录。

## 构建与验证

在 Qt Kit 提供的终端环境中：

```sh
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH=<Qt安装目录>/<版本>/<kit>
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
```

Windows 运行时 PATH 需要包含 Qt 和对应 MinGW 的 bin 目录。仅运行 GUI 时可设置 `-DBUILD_TESTING=OFF`。

```sh
./build/memory_demo --demo 2
./build/memory_demo --demo 3
./build/memory_demo --demo 4
./build/memory_demo --demo 5
./build/memory_demo --demo 6
./build/memory_demo --demo 7
./build/memory_demo -platform offscreen --capture build/screenshots
./build/memory_tests -platform offscreen
./build/memory_deferred_tests -platform offscreen
./build/memory_implicit_tests -platform offscreen
```

`--capture` 运行七页全部场景并截图后退出；异步页等待完成通知后才截图，场景检查失败或文件保存失败时返回非零。输出为 `demo-1.png` 至 `demo-7.png`，以及以下重点场景，共 23 张。`--demo` 接受 1 至 7。

- 解析器对照：`parser-registry.png`、`parser-factory.png`。
- 共享强引用环：`shared-cycle.png`、`qshared-cycle.png`。
- 弱回调与弱缓存：`weak-callback.png`、`qweak-callback.png`、`weak-cache.png`、`qweak-cache.png`。
- 延迟删除时序、工作线程与共享删除器：`delete-later-order.png`、`delete-later-worker.png`、`delete-later-shared.png`。
- 隐式共享字符串、图像、自定义数据块、共享指针对照与外部缓冲区：`implicit-string.png`、`implicit-image.png`、`implicit-data.png`、`implicit-shared-pointer.png`、`implicit-external-buffer.png`。

每个场景自带生命周期和行为检查，测试进一步覆盖场景重复运行、预期构造 / 析构数、逆序析构、异常清理、成员生命周期及 GUI 选择与运行。解析器场景检查业务结果、实例身份、所有权交接和销毁时机；共享场景检查最后一次释放、容器替换后的保活、回调捕获、自身共享引用以及强环与弱回边的清理；弱引用场景检查作用域退出、提升保活与失败、回调跳过以及缓存复用和重建。测试验证所覆盖场景的所有权行为，不等同于完整堆内存检测器。下面保留各阶段已完成的验证记录。

隐式共享测试检查内置值类型的读写分离、值独立性、外部缓冲区契约和自定义数据块的生命周期，以及第 7 页的场景选择和全部运行；不测量 Qt 内部引用计数、分配次数或并发性能。新增阶段的实际验证结果由下方记录说明。

### 本机验证记录

2026-12-11（v1.0.0 最终归档，51 个场景）：使用独立构建目录重新配置、构建成功；Qt 6.11.2 / MinGW GCC 13.1 / Debug，CTest 3/3 通过，Qt Test 86 项通过、0 失败（含初始化与清理）。重新生成 23 张截图，抽查隐式共享汇总与工作线程删除页面正常。新增四篇基础知识文档纳入导航，知识文档的独立片段未全部重新编译。归档收录完整源码、文档、测试与本次报告、截图，排除构建缓存，附 SHA-256 文件清单；复现方法见 [归档说明](ARCHIVE.md)。

2026-10-20（51 个场景）：Qt 6.11.2 / MinGW GCC 13.1 / Debug 构建成功；CTest 3/3 通过，Qt Test 合计 86 项通过（生命周期 46 项、延迟删除 20 项、隐式共享 20 项，均含初始化和清理），0 失败。新增八个隐式共享场景均重复运行 3 次；独立测试验证内置类型的写时分离、嵌套共享、按值传参、共享指针对照、外部缓冲区借用，以及自定义数据块的同值设置、赋值替换和最后拥有者释放。GUI 测试逐场景运行并连续两次运行本页全部，汇总自定义数据块构造 / 析构各 2 次、存活 0。截图入口成功生成 23 张截图，已检查新增六张隐式共享截图的中文、代码、日志和计数。验证使用离屏测试和截图；隐式共享场景均为单线程，不测量内部引用计数、内存分配次数或并发性能。测试中仍有离屏字体目录与 propagateSizeHints 提示；截图加载微软雅黑后中文正常。报告位于 `build/test-results.txt`、`build/deferred-test-results.txt` 和 `build/implicit-test-results.txt`。

2026-10-20（43 个场景）：Qt 6.11.2 / MinGW GCC 13.1 / Debug 构建成功；CTest 2/2 通过，Qt Test 合计 66 项通过（原有 46 项、新增 20 项，均含初始化和清理），0 失败。新增六个异步场景均重复运行 3 次，检查真实析构时序、逐实例只析构一次、最终存活 0，以及 worker 在所属线程析构并完成退出。还验证防重复启动、取消后重启、场景间隙取消、关闭页面及活动父窗口销毁时的清理。GUI 测试逐个运行六个场景并连续两次运行本页全部，汇总构造 / 析构各 10 次、存活 0。截图入口成功生成 17 张截图，已检查新增四张延迟删除截图的中文、代码、日志和计数。验证使用离屏测试和截图；线程场景使用真实 QThread，未进行真实桌面手动点击或通用并发压力测试。测试中出现离屏字体目录与 propagateSizeHints 提示；截图入口加载微软雅黑后中文显示正常。报告位于 `build/test-results.txt` 与 `build/deferred-test-results.txt`。

2026-10-19（37 个场景）：Qt 6.11.2 / MinGW GCC 13.1 / Debug 构建成功；CTest 1/1 通过，Qt Test 46 项通过（含初始化和清理），0 失败。全部场景重复运行 3 次，新增弱引用场景检查逐实例析构一次、使用发生在构造与析构之间、峰值存活 1 和最终存活 0；GUI 测试覆盖第 5 页逐场景运行与重复运行全部。弱引用页汇总构造 / 析构各 12 次、存活 0。截图入口成功生成 13 张截图，已检查新增 `demo-5.png`、`weak-callback.png`、`qweak-callback.png`、`weak-cache.png`、`qweak-cache.png` 的中文、代码和生命周期日志。验证使用离屏测试和截图；回调、状态变化及弱缓存均在同一线程执行，不代表并发压力测试或控制块内存测量。

2026-10-19（27 个场景）：Qt 6.11.2 / MinGW GCC 13.1 / Debug 构建成功；CTest 1/1 通过，Qt Test 36 项通过（含初始化和清理），0 失败。场景均重复运行 3 次，并检查每个 Resource 的析构日志恰好出现一次。截图入口生成 8 张截图，已检查新增 `demo-3.png`、`demo-4.png`、`shared-cycle.png`、`qshared-cycle.png` 的中文、代码和生命周期日志。验证为离屏测试和截图检查，未进行真实桌面手动点击检查；回调场景为同线程执行，未进行并发压力测试。

2026-10-14（13 个场景）：Qt 6.11.2 / MinGW GCC 13.1 / Debug 构建成功；CTest 1/1 通过，Qt Test 22 项通过（含初始化和清理），0 失败。新增专项验证容器接管 / 复用 / 替换、空指针拒绝、工厂产品独立且可活过工厂、调用者 move / reset、空创建函数 / 空产品 / 创建异常，以及替换创建函数不删除已有产品。截图入口成功生成四张截图，已检查新增 `parser-registry.png` 和 `parser-factory.png` 的中文、代码、生命周期日志及最终计数。验证使用离屏平台，未进行真实桌面手动点击检查。

2026-10-13（原 11 个场景）：Qt 6.11.2 / MinGW GCC 13.1 / Debug 构建成功；CTest 1/1 通过，Qt Test 15 项通过（含初始化和清理），0 失败。测试报告为 `build/test-results.txt`。两页运行后截图保存在 `build/screenshots`，已逐页检查中文、代码和日志布局。离屏测试有字体目录与 propagateSizeHints 平台提示，不影响断言；截图入口显式加载 Windows 微软雅黑后渲染正常。验证为离屏交互及截图检查，未进行真实桌面手动点击检查。

## 使用边界

- 本阶段不执行重复删除、悬空访问等未定义行为；错误写法只在文档中解释。
- 前五页被跟踪的业务对象不继承 QObject；第六页使用 QObject 派生对象。不要同时用 parent 和拥有型智能指针负责删除同一对象，也不要对栈对象调用 deleteLater。
- `Trace` 的生命周期必须长于被跟踪资源；异步页保存记录状态直到销毁及线程清理完成，关闭页面时也需要清理正在执行的场景。
- SDK 为进程内模拟，不连接真实设备；C 文件示例使用 `tmpfile()`，关闭后由系统移除临时文件，创建失败会显示失败。
- 跟踪器和教学删除器会生成 QString 日志，未尝试模拟内存耗尽。真实项目的析构 / 删除器应避免可能抛异常的日志分配。
- 共享指针副本管理的是同一个对象，不会写时复制；引用计数的线程安全不能代替业务数据、容器或共享指针变量自身的同步。
- 回调实验只在同一线程保存后再调用；执行回调不会自动清除其捕获。共享页按值捕获强指针，会持续保活；弱引用页按值捕获弱指针，仅在提升成功的调用期间临时保活。
- 弱缓存不会自动删除失效条目；实际业务应按容量、过期时间或访问策略清理。弱指针和临时强指针只解决生命周期，不能代替并发访问缓存或对象数据所需的同步。
- 不要用同一个裸指针分别创建两个共享控制块，也不要让 std::shared_ptr 和 QSharedPointer 各自接管同一对象；禁止手动 delete 其 get() / data() 返回值。
- `QPointer` 不保活对象，也不能提升为共享所有权；判空不等于跨线程访问锁。工作线程对象不能因为指针非空就从 GUI 线程直接调用其普通方法或直接 delete。
- 延迟删除依赖相应事件循环和线程结束处理；主事件循环已经停止后调用 deleteLater，不能指望它继续清理。详细的启动前、停止后及线程结束区别见第六页文档。
- 隐式共享保持值语义，但不能保护绕过 Qt 接口的裸指针写入。外部缓冲区、视图、迭代器各有独立的有效期要求；`fromRawData` 的外部字节在包装及未分离副本仍存活时必须保持有效且不被外部修改。
- 隐式共享的原子引用计数只保护计数本身。同一个 QString、QImage 等对象的并发读写仍需同步；第 7 页没有进行并发压力测试。

继续阅读：[学习路线](docs/README.md)、[unique_ptr](docs/01-unique.md)、[QScopedPointer](docs/02-scoped.md)、[两种解析器所有权设计](docs/03-parser-ownership.md)、[shared_ptr](docs/04-shared.md)、[QSharedPointer](docs/05-qshared.md)、[弱引用对照](docs/06-weak.md)、[QObject 与延迟删除](docs/07-deferred.md)、[Qt 隐式共享](docs/08-implicit.md)。

基础与深入阅读：[RAII 与资源管理](docs/09-raii-explained.md)、[移动语义与引用](docs/C++移动语义与引用详解.md)、[栈展开](<docs/栈展开（stack unwinding）详细说明.md>)、[noexcept 与疑问记录](docs/noexcept详解与疑问记录.md)。文档中的错误、终止与悬空示例用于解释规则，不属于 GUI 正常运行路径；各专题的验证范围以其自身记录为准。
