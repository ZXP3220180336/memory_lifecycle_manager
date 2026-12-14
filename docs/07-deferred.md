# 07 · QObject 与延迟删除：deleteLater、事件循环与线程归属

[学习路线](README.md) · [异步场景](../src/demos/06_deferred/deferreddemos.cpp) · [界面与运行控制](../src/demos/06_deferred/deferredwidget.cpp)

打开 **6 · deleteLater** 页，或运行 `memory_demo --demo 6`。页面标题为“06 · QObject 与延迟删除”。前五页主要回答谁拥有资源；本页进一步观察谁安排删除、什么时候实际析构、在哪个线程执行析构。

`deleteLater()` 是 QObject 的成员函数，也是一个槽，不是新的 C++ 语法。调用它安排延迟删除；调用返回时不能据此断言对象已经销毁。正常场景交还控制权给相应事件循环，再由 Qt 处理延迟删除。本页使用真正的 QObject、事件循环和工作线程，不用模拟日志替代析构。

## 六个场景

| 场景 | 观察重点 | 构造 / 析构 |
| --- | --- | --- |
| 1：delete 与 deleteLater 对照 | delete 返回前析构已经执行；deleteLater 返回后仍先执行当前调用中的后续语句 | 2 / 2 |
| 2：QPointer 观察销毁 | 请求删除后仍可能非空；QObject 实际销毁时自动清空 | 1 / 1 |
| 3：槽函数内请求删除 | 槽内安排删除，槽尾日志先于析构 | 1 / 1 |
| 4：父子对象清理 | 父对象实际销毁时清理两个子对象，不分别为子对象再建立共享所有权 | 3 / 3 |
| 5：工作线程对象清理 | finished 连接 worker 的 deleteLater；析构位于 worker 归属线程，汇总前等待线程结束 | 1 / 1 |
| 6：共享指针延迟删除器 | std 与 Qt 两个对象分别演示强引用归零、弱提升失败、随后 QObject 析构 | 2 / 2 |

六个场景的预期构造 / 析构数为 `2、1、1、3、1、2`，本页全部运行合计各 10 次，最终存活为 0。每次场景重新编号。计数由 QObject 实例内的跟踪成员提供，不统计所有辅助 QObject、QThread 对象、控制块或堆内存分配次数。

## 1：立即删除和安排删除

以下是同线程示意，假设对象由 new 创建且没有其他负责删除它的拥有者：

```cpp
auto *immediate = new QObject;
delete immediate;
// 此处 immediate 指向的对象已经销毁，不能继续解引用。

auto *deferred = new QObject;
QPointer<QObject> guard = deferred;
deferred->deleteLater();
// 当前调用没有进入嵌套事件循环，guard 此时仍可非空。
// 返回相应事件循环后，Qt 处理延迟删除，guard 自动清空。
```

场景记录对象构造、删除调用返回后的状态和真实析构。可以先预测两种方式下日志的先后，再运行验证。`deleteLater()` 不会替你把普通裸指针变量设为 nullptr；对象实际销毁后，原来的裸指针会悬空。

调用 deleteLater 以后，业务代码应把对象视为正在关闭，不再向它安排新工作。示例中保留请求后与销毁前的观察窗口，是为了展示机制，不是鼓励依赖这个窗口继续开展业务。

Qt 延迟删除有事件循环层级和线程结束规则，不能把它理解成“等待固定毫秒数”或“任意处理一次事件就一定析构”。本页不使用 `processEvents()` 或嵌套 `QEventLoop::exec()` 等待删除。

## 2：QPointer 和弱共享指针观察的不是同一件事

`QPointer<T>` 要求 T 继承 QObject。它观察 QObject 的生存状态，QObject 销毁时自动清空；它自己不拥有对象，也没有 lock / toStrongRef 这种取得临时共享所有权的操作。[Qt QPointer 文档](https://doc.qt.io/qt-6.11/qpointer.html)

| 观察方式 | 依赖什么 | 能否保活 | 失效主要表示什么 |
| --- | --- | --- | --- |
| 普通裸指针 | 地址 | 不能 | 不会自动报告失效，删除后可能悬空 |
| QPointer | QObject 的销毁通知机制 | 不能 | QObject 已进入相应销毁阶段 |
| std::weak_ptr / QWeakPointer | 对应的共享所有权控制块 | 自身不能；成功提升后的共享指针能 | 对应共享所有权已经不能再取得 |

本场景在请求删除后检查 QPointer，并在实际销毁通知之后再次检查。观察指针非空不代表可以在任意线程直接使用对象，也不代表后续任何时刻都仍然有效。QPointer 的判空不能替代线程同步；跨线程访问仍需要遵循 QObject 的线程归属和消息传递规则。

实际场景在对象仍存活的同一次调用中请求两次 deleteLater，核对最终只析构一次。这不表示可以对已经销毁的对象再次调用 deleteLater；调用任何成员函数之前，都必须确保对象仍然存在。

QObject 的销毁通知也不是“所有相关清理都已结束”的通用信号。特别是父对象发出 destroyed 时，其子对象还会在后续销毁过程中被清理。本页父子场景等待整组清理，而不只收到父对象的通知就立即宣布完成。

## 3：槽内请求删除，当前调用继续执行

示意槽函数：

```cpp
void SelfClosingObject::finishWork()
{
    // 记录：进入槽。
    deleteLater();
    // 记录：已经请求删除，仍在当前槽内。
    // 记录：即将退出槽。
}
```

当前调用返回后，事件循环才有机会处理相应删除请求。本场景通过真正的槽调用记录顺序，核对槽尾先于析构；不需要在槽内 `delete this`。

这个顺序建立在本例没有重入事件处理的前提下。若插入模态对话框、嵌套事件循环或其他可重入调用，就不能简单套用当前例子的逐行时序。不要为“尽快删除”在槽里加事件泵。

## 4：父对象负责清理子对象

```cpp
auto *parent = new QObject;
auto *first = new QObject(parent);
auto *second = new QObject(parent);

QPointer<QObject> parentGuard = parent;
QPointer<QObject> firstGuard = first;
QPointer<QObject> secondGuard = second;

parent->deleteLater();
```

这里 parent 的父子关系负责清理 first 和 second。对父对象安排延迟删除后，三者并不会在调用点立即析构；当父对象真正销毁时，Qt 会清理它拥有的子对象。场景结束时检查三个观察指针和三次真实析构。

这里的 QObject 子对象在堆上创建。不要把需要自动离开作用域的栈对象交给异步 deleteLater 清理，也不要为这些已由 parent 负责的子对象再创建会独立删除它们的 shared_ptr / QSharedPointer。

## 5：worker 在工作线程中销毁

本场景真正创建 QThread，并让 worker 归属该线程。核心连接是：

```cpp
QObject::connect(thread, &QThread::finished,
                 worker, &QObject::deleteLater);
```

在正常的线程退出过程中，finished 发出时线程事件循环已经停止，但 Qt 仍处理延迟删除事件，因此该连接能清理线程中的 worker。它不是“在 GUI 线程直接 delete worker”。QThread 管理对象通常仍归属创建它的 GUI 线程，与它管理的工作线程需要分开看。[Qt QThread::finished 文档](https://doc.qt.io/qt-6.11/qthread.html#finished)

实验检查两项独立事实：

1. worker 的实际析构发生在其归属线程，并且该线程不是 GUI 线程。
2. 工作线程完成退出；运行器确认 wait 成功后才汇总，随后才能安全释放对应 QThread 管理对象。

不要把收到 finished 简化成“线程的一切收尾已经完成”。线程还可能执行线程局部对象的析构等清理；需要与这些效果同步时，必须等待 wait 成功。本页执行的是短小、可结束的教学任务，没有强制 terminate，也没有依赖 GUI 处理阻塞式回调来完成线程退出。[Qt 线程结束同步说明](https://doc.qt.io/qt-6.11/qthread.html#isFinished)

界面显示实际线程相关记录，以核对销毁位置；这不代表 QPointer、共享指针或业务对象的数据从此可以无锁跨线程访问。

## 6：共享所有权结束，QObject 可能尚未析构

前面的共享页使用默认删除方式，所以最后一个强引用释放时，通常立即执行对象析构。换成 deleteLater 删除器后，要观察两个时刻：

```text
最后一个强引用释放
    ↓
执行自定义删除器，调用 deleteLater
    ↓
弱共享指针不能再提升；QObject 可能仍存在
    ↓
返回相应事件循环，实际销毁 QObject
    ↓
QPointer 变空
```

标准库示意：

```cpp
auto owner = std::shared_ptr<QObject>(
    new QObject,
    [](QObject *object) { object->deleteLater(); });

std::weak_ptr<QObject> weak = owner;
QPointer<QObject> guard = owner.get();

owner.reset();
// 这组共享所有权的最后一个强引用已经释放：
// weak.lock() 返回空。
// 当前调用尚未返回事件循环，guard 仍可能非空。
```

Qt 示意：

```cpp
QSharedPointer<QObject> owner(
    new QObject, &QObject::deleteLater);

QWeakPointer<QObject> weak = owner;
QPointer<QObject> guard = owner.data();

owner.clear();
// weak.toStrongRef() 返回空。
// QObject 的实际删除由随后处理的延迟删除完成。
```

两段代码分别管理各自创建的对象，不让两种共享指针接管同一个裸指针。本场景中两个对象都没有 parent。

强引用归零后不能因为 QPointer 暂时非空，就再用其裸指针构造一个新的共享拥有者“续命”。旧的删除请求已经安排，新控制块不会取消它，反而会造成生命周期冲突。QPointer 在这里只用于观察这两个时刻的差异。

Qt 也支持在 QSharedPointer 中直接指定成员函数删除器；默认 QSharedPointer 删除方式并不会自动替你调用 deleteLater。[Qt 自定义删除器示例](https://doc.qt.io/qt-6.11/qsharedpointer.html#QSharedPointer-5)

## 事件循环的边界

| 调用环境 | 需要理解的行为 |
| --- | --- |
| 对应事件循环正在运行 | 返回适当事件循环后处理延迟删除；不保证固定延迟 |
| 在主事件循环启动之前调用 | 可在事件循环启动后完成删除 |
| 主事件循环已经停止后调用 | 不能指望已经停止的主事件循环继续删除对象 |
| 对象归属的线程没有运行中的事件循环 | Qt 还存在在线程结束时销毁对象的处理，不能笼统说“一定不释放” |

嵌套事件循环存在专门的层级规则，进入、退出一个新循环并不普遍等价于处理原循环的延迟删除。详细规则见 [QObject::deleteLater 官方说明](https://doc.qt.io/qt-6.11/qobject.html#deleteLater)。本页让普通应用事件循环自然运行，线程场景使用官方的 finished 连接模式。

deleteLater 负责安排销毁，不等同于取消所有业务任务。发出删除请求后，需要由业务逻辑决定拒绝新请求、断开相应回调或让外部状态进入“关闭中”；不要仅凭“还没有析构日志”认为对象仍应接受工作。

## 为什么本页采用异步运行器

前五页同步场景返回时，可以核对对象是否全部清理；本页如果沿用该规则，会把“已经安排删除、尚未执行删除”误判为泄漏，甚至让日志记录器先于对象销毁。

本页将场景状态和日志保留到清理完成；通过销毁通知推进后续检查，工作线程场景额外等待线程结束。“运行本页全部”串行启动六个异步场景，每个完成后才进入下一个。运行中禁用场景切换和重复启动，取消和关闭页面也要完成必要清理，不能遗留仍在运行的 QThread。

正常场景依靠延迟删除完成；取消、超时和运行器析构属于收尾路径，会使旧回调失效，并清理仍存活的示例对象。对 GUI 线程中未在执行自身回调的根对象可直接删除，父对象负责其子对象；对工作线程则请求退出并等待，保持 finished 到 deleteLater 的清理连接。取消不会被当成一次正常通过的实验。

统计使用对象内部跟踪成员的构造 / 析构记录，同时结合 QObject 的 destroyed、QPointer 状态和线程结束状态。跟踪成员的析构表示该成员已经结束，不单独证明整个 QObject 及其子对象已经完成销毁；运行器在所需清理完成后才报告结果。

截图入口输出本页汇总 `demo-6.png`，以及 `delete-later-order.png`、`delete-later-worker.png`、`delete-later-shared.png` 三张重点场景图；等待异步结果完成后截图。实际构建、测试和截图检查结果见[项目验证记录](../README.md#本机验证记录)，本页表格说明的是预期行为。

## 练习

1. 对比场景 1 中调用返回后的日志：哪个对象已经析构，哪个仅安排了删除？
2. 在场景 3 中指出槽尾与析构的先后，解释为什么不需要在槽里强行处理事件。
3. 在父子场景中区分父对象的 destroyed 与整组对象清理完成。
4. 在工作线程场景中区分 QThread 管理对象和实际工作线程，并指出 worker 析构所在的线程。
5. 在共享删除器场景中解释为什么 weak 提升失败时，QPointer 还可能非空；预测返回事件循环后的变化。

## 补充问答：事件循环停止后，deleteLater 如何完成删除？

本节整理工作线程退出与延迟删除的讨论。源码细节以本项目验证的 **Qt 6.11.2 / Windows / 正常线程退出** 为例；内部函数属于 Qt 私有实现，不是应用应直接调用的接口，不把这一版本的全部清理顺序推广到所有平台或强制终止路径。

`quit()`、`wait()`、结束线程的不同方式及完整收尾顺序，另见并发项目的 [QThread 与工作对象：文末补充](../../concurrency_demo/docs/01-worker.md)。

### 1. 调用 deleteLater 与实际删除是两个动作

本页工作线程场景中的关系是：

```cpp
// worker 已经 moveToThread(thread)，且没有 parent。
connect(thread, &QThread::finished,
        worker, &QObject::deleteLater);
```

`deleteLater()` 被调用时安排删除请求；对象真正析构发生在 Qt 处理删除事件时。这两个动作可以分开执行：

| 动作 | 做什么 | 是否已经析构 worker |
| --- | --- | --- |
| 调用 `worker->deleteLater()` | 提交一个以 worker 为接收者的延迟删除事件 | 否 |
| 分发 `QEvent::DeferredDelete` | 进入对象的事件处理，执行删除 | 是，前提是正常交给 QObject 的默认处理 |

因此，“没有正在运行的普通事件循环”需要进一步看 Qt 是否还有其他代码主动投递这个删除事件。在正常线程退出阶段，确实存在这样的处理。[QObject::deleteLater 官方说明](https://doc.qt.io/qt-6.11/qobject.html#deleteLater)

### 2. finished 为什么还能调用 worker 的 deleteLater？

先校正退出时序：在工作槽里调用 `QThread::currentThread()->quit()`，只是请求事件循环退出，当前槽仍会执行完。在默认 `run() → exec()` 结构中，槽返回后事件循环退出，`exec()` 和 `run()` 返回，Qt 再进入线程收尾。

上面的连接没有指定连接类型，因此使用 `Qt::AutoConnection`。在本例的正常退出过程中：

1. `finished()` 在工作线程中发出。
2. 接收者 worker 也归属这个工作线程。
3. 自动连接因此采用直接调用，在发出信号的调用栈中执行 `worker->deleteLater()`。

这个槽的调用不需要再排入工作线程的普通事件队列。判断自动连接的依据，是**发出信号时的当前线程与接收者的线程归属**。虽然 `QThread` 管理对象在 GUI 线程创建，仍不影响这里采用直接调用。[Qt 连接类型](https://doc.qt.io/qt-6.11/qt.html#ConnectionType-enum)、[finished 的发射时机](https://doc.qt.io/qt-6.11/qthread.html#finished)

`finished()` 发出时，普通事件循环已经停止，但工作线程还在执行 Qt 的退出清理代码；此时还没有完全退出。

### 3. 从删除请求到 delete this 的源码调用链

#### 3.1 deleteLater 把事件放入线程队列

`QObject::deleteLater()` 会处理重复请求并记录事件循环、事件处理作用域的层级，随后提交事件：

```cpp
QCoreApplication::postEvent(this,
    new QDeferredDeleteEvent(loopLevel, scopeLevel));
```

接收者 `this` 就是 worker。这里仍然没有执行 worker 的析构。[QObject::deleteLater 源码](https://github.com/qt/qtbase/blob/v6.11.2/src/corelib/kernel/qobject.cpp#L2311-L2360)

事件队列是保存待处理事件的数据结构，事件循环是持续等待和分发事件的执行流程。普通事件循环退出后，线程的事件队列不会因此立即消失，仍可以由收尾代码主动访问。

#### 3.2 run 返回后，Qt 继续执行内部收尾函数

Qt 的 Windows 线程入口中，存在以下先后关系：

```cpp
thr->run();
thr->d_func()->finish();
```

`run()` 返回意味着线程主体结束；Qt 还要继续执行内部 `QThreadPrivate::finish()`。[线程入口源码](https://github.com/qt/qtbase/blob/v6.11.2/src/corelib/thread/qthread_win.cpp#L182-L187)

在 `finish()` 中，下面两条语句紧挨着：

```cpp
emit thr->finished(QThread::QPrivateSignal());
QCoreApplicationPrivate::sendPostedEvents(
    nullptr, QEvent::DeferredDelete, d->data);
```

第一条发出结束信号，按本例连接直接调用 `deleteLater()`，提交删除事件；第二条显式处理工作线程队列中的延迟删除事件。[线程收尾源码](https://github.com/qt/qtbase/blob/v6.11.2/src/corelib/thread/qthread_win.cpp#L228-L258)

| 参数 | 含义 |
| --- | --- |
| `nullptr` | 不限定某一个事件接收者 |
| `QEvent::DeferredDelete` | 只筛选延迟删除事件 |
| `d->data` | 指定这个工作线程的数据，其中包含待处理事件队列 |

#### 3.3 收尾函数主动分发事件，无须重新启动 exec

`sendPostedEvents()` 遍历线程的 `postEventList`，筛选接收者和事件类型，再检查延迟删除的层级条件。对符合条件的事件，它调用：

```cpp
QCoreApplication::sendEvent(r, e);
```

`r` 是接收对象，`e` 是事件。`sendEvent()` 同步进入事件分发调用链，因此实际删除发生在当前工作线程的函数调用中，无须等待 `exec()` 再循环一次。[事件筛选与分发源码](https://github.com/qt/qtbase/blob/v6.11.2/src/corelib/kernel/qcoreapplication.cpp#L1706-L1771)

本例中，`run()/exec()` 已返回，`finished` 直接调用 `deleteLater()` 时记录的 `loopLevel` 与 `scopeLevel` 均为 0；随后投递时，线程当前的两个层级也均为 0。源码允许“明确指定 `DeferredDelete`，且事件层级和等于当前层级和”的情况，因此这次事件可以被投递。不能简化为“只要 loopLevel 为 0，任何处理事件的调用都会删除对象”。嵌套循环与其他作用域需要按源码的其他条件判断。[层级判断源码](https://github.com/qt/qtbase/blob/v6.11.2/src/corelib/kernel/qcoreapplication.cpp#L1720-L1733)

#### 3.4 QObject 收到事件后执行真正的删除

demo 中的 worker 没有重写 `event()`，最终由 `QObject::event()` 处理：

```cpp
case QEvent::DeferredDelete:
    delete this;
    break;
```

此时才真正进入 worker 的析构流程。正常退出时，这条调用链仍在工作线程中，所以 worker 在所属线程析构。[QObject::event 源码](https://github.com/qt/qtbase/blob/v6.11.2/src/corelib/kernel/qobject.cpp#L1333-L1347)

完整顺序如下：

```text
工作槽调用 quit()，然后执行完毕
    ↓
默认 run 中的 exec() 返回，随后 run() 返回
    ↓
Qt 调用 QThreadPrivate::finish()
    ↓
发出 finished，直接调用 worker->deleteLater()
    ↓
向工作线程队列提交 DeferredDelete
    ↓
finish 主动调用 sendPostedEvents，筛选并同步投递删除事件
    ↓
QObject::event 执行 delete this，worker 析构
    ↓
Qt 继续进行线程局部数据、事件分派器等收尾
    ↓
工作线程最终退出；其他线程可通过 wait 确认
```

### 4. 为什么不应把这条连接强制改为 QueuedConnection？

需要区分两种事件：

| 事件 | 表示什么 | 本例退出阶段是否处理 |
| --- | --- | --- |
| `QEvent::MetaCall` | 以后执行一个排队槽调用 | 不由这次仅筛选 DeferredDelete 的收尾投递处理 |
| `QEvent::DeferredDelete` | 删除某个 QObject | 会在满足层级条件时处理 |

若把 `finished → worker.deleteLater` 强制设置为 `Qt::QueuedConnection`，先排队的是“调用 deleteLater”的 `MetaCall`。普通循环已经停止，这个槽调用不会在本次正常收尾中执行，也就不能靠它产生 `DeferredDelete`。因此，保留本例的默认连接即可。

这里不能推导成“排队调用 deleteLater 永远无效”。当接收线程的事件循环仍正常运行时，排队调用可以执行；问题是本例把调用排到了已经停止普通事件处理的退出阶段。

### 5. 为什么线程收尾不自动删除所有业务对象？

**线程归属与对象所有权是两套关系。**

| 关系 | 决定什么 |
| --- | --- |
| `worker->moveToThread(thread)` | worker 的排队槽、事件由哪个线程处理 |
| QObject 的 `parent` | 父对象析构时负责清理哪些子对象 |
| C++ 作用域、值成员、智能指针等 | 按各自规则决定资源的销毁时机 |

`moveToThread()` 不设置 parent，也不表示把 worker 的所有权交给 QThread。Qt 无法仅凭线程归属判定每个对象都应在退出时删除：[线程归属规则](https://doc.qt.io/qt-6.11/qobject.html#thread-affinity)

- 对象可能是栈变量或值成员，不能统一使用 `delete`。
- 对象可能已有智能指针等拥有者，另行删除会破坏所有权规则。
- 业务对象可能需要活过一次计算任务。例如计算线程生成普通 C++ `Result`，以共享指针交给 GUI 保存；线程结束后，GUI 仍需要读取结果。这里的 Result 不是 QObject。

`finished → deleteLater` 是应用明确选择的生命周期约定：“这个 worker 随本次线程运行结束而销毁”。提前建立连接后，正常退出时会自动触发，无须每次另行手动调用。

并不是所有业务对象都需要 deleteLater。例如以下为示意代码：

```cpp
void ComputeThread::run()
{
    Worker worker;       // 在工作线程中创建的局部对象
    worker.doWork();
}                       // 作用域结束时自动析构，无须 deleteLater
```

对堆上的 worker，如果其辅助对象正确以它为 parent，worker 析构时会清理这些子对象，无须逐个提交删除请求。父子关系要求同线程；不能给准备移动到工作线程的 worker 设置 GUI 线程中的 QThread 管理对象为 parent。[对象树与所有权](https://doc.qt.io/qt-6.11/objecttrees.html)、[父子关系与线程归属约束](https://doc.qt.io/qt-6.11/qobject.html#thread-affinity)

### 6. 这套退出清理机制的适用边界

- 删除请求必须能被退出阶段的处理看到。线程已经完全结束后才提交的新请求，不能依赖已经执行完的这一轮收尾来处理。
- 主事件循环停止后的调用，不能直接套用工作线程即将执行 finish 的场景；也不要把“主循环停止”理解成进程马上就会正常销毁所有对象。
- `wait()` 负责等待和确认，不负责自动删除业务对象。demo 的 worker 得以释放，是因为先建立了 finished 到 deleteLater 的连接。
- 工作线程退出与 QThread 管理对象析构是两件事。等待成功后，管理对象仍应按其已有所有权安排清理。
- 收到 `finished()` 不能证明其后的延迟删除和全部线程收尾已经完成；需要同步这些结果时，应检查 `wait()` 是否成功。
- 本节描述正常退出。强制 `terminate()` 后不能假设 finished 的发射线程、业务栈析构或锁释放仍符合这里的顺序。

对应公共接口约定见 [QObject::deleteLater](https://doc.qt.io/qt-6.11/qobject.html#deleteLater)、[QThread::finished](https://doc.qt.io/qt-6.11/qthread.html#finished) 和 [QThread::wait](https://doc.qt.io/qt-6.11/qthread.html#wait)。阅读私有源码是为了理解机制，应用通常只需建立明确的所有权关系、正确连接 finished 与 deleteLater，并采用可完成的退出协议。
