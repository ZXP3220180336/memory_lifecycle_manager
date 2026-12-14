# 05 · QSharedPointer：Qt 的共享所有权

[学习路线](README.md) · [场景实现](../src/demos/04_qshared/qshareddemos.cpp) · [标准库对照页](04-shared.md)

打开 **4 QSharedPointer** 页，与第 3 页逐项对照。两页使用相同的 7 类场景和预期构造 / 析构数，但保留各自 API 的写法。

## 常用接口对照

| 目的 | 标准库 | Qt |
| --- | --- | --- |
| 创建共享对象 | `std::make_shared<T>(args...)` | `QSharedPointer<T>::create(args...)` |
| 复制共同所有权 | `auto other = owner` | `auto other = owner` |
| 移动一份所有权 | `auto other = std::move(owner)` | `auto other = std::move(owner)` |
| 借用地址 | `owner.get()` | `owner.data()` |
| 释放当前这份所有权 | `owner.reset()` | `owner.clear()` |
| 判断为空 | `!owner` | `owner.isNull()` 或 `!owner` |
| 建立弱观察者 | `std::weak_ptr<T> weak = owner` | `auto weak = owner.toWeakRef()` |
| 尝试取得临时强引用 | `weak.lock()` | `weak.toStrongRef()` |
| 获取自身的共享引用 | `std::enable_shared_from_this<T>` | `QEnableSharedFromThis<T>` |
| 查询强引用计数 | `use_count()` | 无公开的对应查询接口 |

QSharedPointer 使用外部引用计数共同管理一个对象。复制不会复制被指向的业务对象；最后一个强引用释放时执行清理。它不是 Qt 值类型的隐式共享机制，不会为修改 payload 自动 detach。参见 [QSharedPointer 文档](https://doc.qt.io/qt-6/qsharedpointer.html)。

Qt 页不模拟或猜测内部引用计数。它使用真实对象地址、Resource 构造 / 析构记录、弱引用提升成功或失败来观察所有权。有些检查会临时调用 `toStrongRef()`；得到的临时共享指针在该表达式结束时释放，不能把这次提升结果当作后续访问的保护。

## 7 个场景的观察顺序

1. **共同持有：copy / move / clear。** 创建 first、复制 second，再将 second 移动给 third。地址不变，second 为空，只构造一个 Resource。first.clear 后 third 继续使用；third.clear 后析构一次，弱引用提升失败。
2. **缓存与客户：替换不影响旧持有者。** QMap 持有共享指针，客户取得一个副本并将 value 改为 42，缓存也读到 42。替换缓存条目后新旧对象都存活；清空缓存只释放新对象，客户 clear 才释放旧对象。最终构造 / 析构各 2 次。
3. **参数与回调：保存强引用延长生命。** 引用参数借用、按值参数临时共同持有；回调按值捕获共享指针。原指针 clear 后回调仍能使用对象；执行回调不会删除捕获，清空回调才释放最后一份。该实验同线程同步执行，构造 / 析构各 1 次。
4. **自定义删除器：最后一份才清理。** 删除器增加调用计数，再实际 delete Resource。第一份 clear 时调用数为 0，最后一份 clear 后调用数为 1，实际析构也为 1。
5. **sharedFromThis：共享已有所有权。** 对象公开继承 QEnableSharedFromThis，先由 QSharedPointer 管理，再返回自身的共享指针。原指针 clear 后返回值仍保活，最后释放时析构一次。
6. **强引用环：观察后主动断环。** A、B 互相持有 QSharedPointer；清空外部指针后仍存活 2 个。弱观察者提升到 A，断开 A→B，再清空临时救援指针，两个节点依次销毁。建环前安装清理守卫，异常路径也会拆环。
7. **弱反向边：观察与临时保活。** 父节点强持有子节点，子节点以 QWeakPointer 指向父节点。提升后的临时强指针可以在 parent.clear 后保持父节点存活；清空临时强指针后父节点析构，弱提升失败；最后 child.clear 释放子节点。

每次运行都从新对象开始。各场景实际构造 / 析构数依次为 `1、2、1、1、1、2、2`，最终存活数全部为 0。成员 Resource 用于跟踪真实业务对象，指针副本不算一个新业务对象。

## 同键 insert 后，旧对象为什么还在？

场景 2 的关键操作如下，`t` 是外层 Trace：

```cpp
QMap<QString, QSharedPointer<SharedData>> cache;
const auto key = QStringLiteral("alarm");
cache.insert(key, QSharedPointer<SharedData>::create(
    t, QStringLiteral("旧数据"), 10));
auto client = cache.value(key); // 独立的智能指针副本，共同拥有旧对象

cache.insert(key, QSharedPointer<SharedData>::create(
    t, QStringLiteral("新数据"), 99));
// cache 中的指针改为持有新对象；client 仍持有旧对象。

cache.clear();  // 释放新对象
client.clear(); // 释放旧对象
```

同键 `insert` 替换的是容器保存的共享指针值：容器解除对旧对象的那份所有权，改为拥有新对象。
这里没有手动对旧指针调用 `clear()` 或 `reset()`，旧所有权的释放由替换操作完成。

`auto client = cache.value(key)` 得到的是另一个 QSharedPointer 对象，不是容器条目的引用。
因此替换条目不会让 client 跟着指向新对象，也不会修改旧对象的内容。在没有其他强所有者或容器副本的本例中，`cache.clear()` 释放新对象，随后 `client.clear()` 才释放旧对象。这与 [标准库共享指针的容器替换](04-shared.md) 具有相同的所有权效果；不需要依赖 QMap 内部具体采用哪种赋值或移动步骤来理解。

## 回调与弱引用的最小对照

以下为省略业务参数的示意代码：

```cpp
auto owner = QSharedPointer<Data>::create();
std::function<void()> job = [owner] {
    owner->process();
};
owner.clear(); // job 仍然拥有对象
job();        // 调用完成后仍保留捕获
job = {};     // 释放捕获，可能触发最后一次清理
```

若业务要求对象销毁后跳过任务，可保存弱引用：

```cpp
auto weak = owner.toWeakRef();
auto job = [weak] {
    if (auto data = weak.toStrongRef()) {
        data->process(); // data 在本次调用期间保活
    }
};
```

第二段表示另一种独立设计，应在 owner 仍持有对象时建立 weak。它没有在页面中启动异步线程；场景 7 通过父子关系演示同一提升原理。
临时强指针保护的是生命周期，不保证 process 的线程安全或 QObject 线程归属。参见 [QWeakPointer 文档](https://doc.qt.io/qt-6/qweakpointer.html)。

## 自身共享引用

```cpp
class Task : public QEnableSharedFromThis<Task>
{
public:
    QSharedPointer<Task> acquireSelf() { return sharedFromThis(); }
};

auto owner = QSharedPointer<Task>::create();
auto retained = owner->acquireSelf();
owner.clear();
retained.clear();
```

调用前必须先建立共享所有权；不要在构造函数里期待获得有效共享引用，也不要用 `QSharedPointer<Task>(this)` 再次接管自身。与 std 的错误表现不同，未被共享管理时，Qt 的 `sharedFromThis()` 返回空指针；demo 只执行已正确建立所有权的路径。参见 [QEnableSharedFromThis 文档](https://doc.qt.io/qt-6/qenablesharedfromthis.html)。

## 注意事项

- `QSharedPointer` 和 `std::shared_ptr` 是不同的所有权体系，不能各自从同一个裸指针建立独立控制块。`data()` 是借用地址，不是创建第二个所有者的授权。
- 这里的 QMap 自身具有值类型行为，但其中保存的 QSharedPointer 指向同一个业务对象。复制容器不等于深拷贝每个 payload；本页主要观察替换条目和客户保活。
- 不与 QObject parent、手动 delete 或另一个拥有型指针共同管理同一对象。当前所有资源都是普通 C++ 类型，不涉及延迟销毁与事件循环。
- 原子引用计数不让业务对象自动线程安全；访问同一共享指针变量或同时修改 payload，仍须按线程模型同步。
- 若默认清理发生在最后一个持有者所在的线程，资源的清理 API 必须允许这样调用。当前实验全部在同一线程运行。
- 自定义删除器捕获的计数状态和对象引用的 Trace 必须活得足够久；实验在场景结束前完成释放，满足这一条件。

练习：在场景 3 中预测“原指针清空”“回调执行完成”“回调被清空”三个时刻的存活数；然后对照场景 6、7，解释为何清空外部指针对强环和弱回边有不同效果。

## 补充问答：接口区别、作用域与存储位置

最近三轮讨论的完整内容已追加到 [共享指针补充问答](04-shared.md#shared-pointer-qa)，包括接口对照、示例代码和生命周期解释：

1. **std::shared_ptr 与 QSharedPointer 的区别**：两者都提供共享所有权，主要差别是接口与生态。Qt 6.11 的 QSharedPointer 也有 `get()` 和 `reset()`，QWeakPointer 也有 `lock()`；本页选用 `data()`、`clear()`、`toStrongRef()` 展示 Qt 常见写法。两套控制块不能通过同一裸指针分别接管对象。
2. **退出作用域时释放所有权**：普通局部 QSharedPointer 自动析构，释放自己那份所有权，不需要手动 `clear()`。其他副本继续有效，最后一个强持有者释放时才执行删除操作；自定义 `deleteLater()` 删除器会延迟实际析构。
3. **智能指针本身的存储位置**：普通局部 QSharedPointer 通常在栈上；作为成员时，它属于外层对象的一部分。指针本身、动态创建的业务对象和控制块是不同的对象，不能因为局部指针退出作用域，就断定业务对象一定已经销毁。

<a id="qt-self-sharing-details"></a>

## 补充专题：自身共享原理、用途与内部强引用

两轮讨论的详细记录集中追加在标准库共享指针文档中：

- [自身共享的实现原理与应用场景](04-shared.md#self-sharing-details)：内部弱引用的关联过程、构造期限制、异步任务、网络会话、管理器注册和局部保活。
- [对象内部保存强引用的后果](04-shared.md#internal-strong-reference-cycles)：普通拥有成员、自身环、互相持有、回调捕获环、资源滞留和弱引用解决方式。

这里补充 Qt 对应写法。QEnableSharedFromThis 内部保存弱引用，由 QSharedPointer 建立管理关系时关联。sharedFromThis 从这份关联中取得强引用，复用原来的控制块；不复制业务对象，不创建另一套所有权，也不提供写时复制。

内部使用弱引用是为了避免对象自动强持有自身。只有调用 sharedFromThis 并保存返回的 QSharedPointer 时，才新增一份强所有权。未建立管理关系时 Qt 返回空指针，标准库 shared_from_this 则抛 std::bad_weak_ptr。应先 create，再调用需要自身共享的启动方法；不能在构造函数中期待有效结果，也不能通过悬空 this 或在析构时复活对象。参见 [QEnableSharedFromThis 官方说明](https://doc.qt.io/qt-6/qenablesharedfromthis.html)。

### 外部执行器持有强引用

以下 Executor 是保存并稍后执行回调的概念接口，不是本项目新增的执行器：

```cpp
class Task : public QEnableSharedFromThis<Task> {
public:
    void start(Executor &executor)
    {
        auto self = sharedFromThis();
        if (!self)
            return; // 示例选择拒绝未受共享管理的对象
        executor.post([self] {
            self->process();
        });
    }
private:
    void process() { /* 业务处理 */ }
};

auto task = QSharedPointer<Task>::create();
task->start(executor);
task.clear(); // 执行器保存的回调仍持有同一个 Task
```

适用于任务必须在提交者释放引用后继续处理的情况，例如网络收发、解析和编码。回调释放前的强引用承担保活责任；仅执行回调不会自动清空捕获，仍需执行器在完成或取消时释放不再需要的回调及其副本。若 Task 又强持有保存该回调的状态，还需检查是否形成间接环。

### 对象内部保存回调时采用弱捕获

如果 Task 自身保存一个强捕获 self 的 std::function，会形成 `Task → 回调 → Task`。清空外部指针无法自动消除这个环，依赖析构函数清空回调也无效，因为析构可能根本不会开始。普通 QSharedPointer 成员持有其他对象并无问题，关键是强引用是否最终绕回自身。

```cpp
class Task : public QEnableSharedFromThis<Task> {
public:
    void prepare()
    {
        auto self = sharedFromThis();
        if (!self)
            return;
        const QWeakPointer<Task> weak = self.toWeakRef();
        callback_ = [weak] {
            if (auto active = weak.toStrongRef()) {
                active->process();
            }
        };
    } // 局部 self 释放，callback_ 只保存弱引用
private:
    void process() { /* 业务处理 */ }
    std::function<void()> callback_;
};
```

这个类是与上段独立的示意，使用前先由 QSharedPointer 创建对象。捕获的弱引用不保活；成功提升后的 active 只在访问期间保活。如果回调副本由外部保存，对象销毁后执行它会因提升失败而跳过。相应代码需要 QEnableSharedFromThis、QSharedPointer、QWeakPointer 和 functional 头文件。

父子业务节点也可以采用“父强持有子、子以 QWeakPointer 观察父”的关系。若选择主动 clear 强引用来拆环，必须有完成、异常和取消路径保证，并在清理调用期间保有有效对象；不能等到析构函数才补救。

局部 `auto keepAlive = sharedFromThis()` 可用于外部通知期间的临时保活，其作用域结束不依赖业务对象析构，与永久保存自身强引用成员不同。所有这些方式只解决生命周期：不会为业务字段加锁，不会更改 QObject 线程归属，也不能让 parent 与共享指针重复负责销毁同一对象。生命周期与 QObject 延迟删除的区别见 [延迟删除专题](07-deferred.md)。
