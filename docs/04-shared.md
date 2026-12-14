# 04 · std::shared_ptr：共同持有与最后一次释放

[学习路线](README.md) · [场景实现](../src/demos/03_shared/shareddemos.cpp) · [Qt 对照页](05-qshared.md)

打开 **3 shared_ptr** 页。7 个场景依次演示基本共享、缓存替换、函数和回调、自定义删除器、自身共享引用、强引用环、弱反向引用。每个场景同步执行，结束时所有被跟踪资源都已释放。

## 先分清复制指针与复制对象

```cpp
auto first = std::make_shared<Data>();
auto second = first;             // 多一个共同所有者，仍只有一个 Data
auto third = std::move(second);   // 交接这一份所有权，second 为空
first.reset();                   // third 继续保活
third.reset();                   // 最后一个强引用释放，Data 析构
```

共享指针的控制块记录共享所有权和清理策略。复制指针增加强引用，移动交接已有引用；默认策略在最后一个强引用释放时删除对象。弱引用不延长对象生命周期，但仍可能使控制块继续存在。`get()` 只返回借用地址，不复制对象，也不交接所有权。

本页使用 `use_count()` 查看真实强引用数，观察函数按 const 引用接收指针，避免日志函数自己增加引用。所有计数检查都发生在同一线程；它们是教学观察，不是并发锁或“可以独占修改”的判断依据。参见 [C++ shared_ptr 规范](https://eel.is/c++draft/util.smartptr.shared)。

## 场景 1：复制、move 与最后一个所有者

预测顺序为 `1 → 2 → 2 → 1 → 0`。`first`、`third` 先后 reset，但只构造和析构一个 Resource。对照 unique_ptr：shared_ptr 可以复制所有权，unique_ptr 只能移动所有权；两者的移动都不搬运被指向的业务对象。

## 场景 2：容器替换不影响旧客户

```cpp
std::map<QString, std::shared_ptr<Data>> cache;
cache["alarm"] = std::make_shared<Data>();
auto client = cache.at("alarm");
client->value = 42;
cache["alarm"] = std::make_shared<Data>();
cache.clear();
client.reset();
```

省略业务构造参数的示意中，客户复制容器的共享指针。修改 `client->value` 后，容器通过同一对象读取到 42；共享指针不提供写时复制。替换条目时，新旧对象同时存活，旧对象归客户持有，新对象归容器持有。清空容器只释放新对象，客户 reset 后才释放旧对象。

与“容器独占持有解析器”比较：独占注册表只有容器负责释放，替换旧条目会立即销毁旧解析器；共享缓存中，替换只是解除一个所有者，仍持有副本的客户决定旧对象何时最终释放。此场景实际构造 / 析构各 2 次。

### 容器中的旧 shared_ptr 被 reset 了吗？

替换语句实际执行的是容器元素的 **shared_ptr 移动赋值**，没有显式调用 `reset()`：

```cpp
std::map<QString, std::shared_ptr<SharedData>> cache;
const QString key = QStringLiteral("alarm");
cache[key] = std::make_shared<SharedData>(t, "旧数据", 10);
auto client = cache.at(key);

cache[key] = std::make_shared<SharedData>(t, "新数据", 100);
```

这里 key 已存在，所以 map 中保存的 shared_ptr 元素继续存在，只是改为持有新对象。它释放对旧对象的那一份所有权，同时接管右侧临时 shared_ptr 的新对象；不会对旧 SharedData 执行赋值，也不会把新数据写入旧对象。

`auto client = cache.at(key)` 创建的是一个独立的 shared_ptr 副本，增加旧对象的强引用计数。它与容器元素共同拥有旧对象，却不是容器元素的引用，所以替换容器元素不会修改 client。

以下计数假定只有代码中这些持有者，且没有并发操作。

1. **替换前**：容器与 client 共同持有旧对象，旧对象强引用数为 2。
2. **创建新对象**：右侧 make_shared 先创建新对象，由临时 shared_ptr 持有，强引用数为 1。此时新旧对象同时存在。
3. **完成移动赋值**：容器接管新对象，解除对旧对象的持有。旧对象强引用数从 2 降至 1；client 继续持有旧对象，新对象由容器持有。临时指针交出所有权后不再持有新对象。

```text
替换前：
cache[key] ──┐
             ├──→ 旧对象，强引用数 2
client ──────┘

替换后：
cache[key] ───→ 新对象，强引用数 1
client ───────→ 旧对象，强引用数 1
```

接下来的清理顺序是：

```cpp
cache.clear();  // 容器元素析构：新对象失去最后一个强引用并析构
client.reset(); // client 变空：旧对象失去最后一个强引用并析构
```

| 时刻 | 旧对象的所有者 / 强引用数 | 新对象的所有者 / 强引用数 |
| --- | --- | --- |
| 替换前 | 容器与 client / 2 | 尚未创建 |
| 替换完成 | client / 1 | 容器 / 1 |
| cache.clear() 后 | client / 1 | 已析构 |
| client.reset() 后 | 已析构 | 已析构 |

如果没有 client 或其他强持有者，替换时旧对象的强引用数会降至 0，默认删除器就会立即销毁旧对象。因此，“容器不再持有旧对象”不一定等于“旧对象已经销毁”；必须看是否还有其他强引用。

还要区分两种客户写法：`auto client = cache.at(key)` 保存独立的共享指针副本；`auto &client = cache.at(key)` 则引用容器中的同一个指针元素，不增加强引用。后一种写法中，替换元素后通过 client 访问的也是新对象，并且容器清空后该引用失效。

## 场景 3：按值参数、借用与回调捕获

```cpp
void useByValue(std::shared_ptr<Resource> task); // 临时共同拥有
void useByReference(const Resource &task);     // 只借用

std::function<void()> callback = [owner] {
    owner->use(...);
};
owner.reset();
callback();       // 回调仍持有捕获
callback = {};    // 这时才解除捕获的强引用
```

按值参数存活期间引用计数临时增加，返回后恢复；
引用参数不参与所有权。
回调捕获一份 shared_ptr，原指针 reset 后资源仍然存在。
执行回调并不等于销毁回调：调用结束后其捕获仍在，清空 `std::function` 才释放最后一个强引用。

实验只在同一线程保存回调后再执行，没有后台任务或队列。
真实异步任务还需要保证业务线程规则、对象内部引用以及其他捕获的生命周期。
只想“对象还在才执行”时，应捕获弱引用并在执行时 lock，而不是无条件延长对象生命。

## 场景 4：自定义删除器只调用一次

实验通过带删除器的 shared_ptr 构造函数接管一个真实 Resource，删除器增加调用次数后执行 delete。复制指针后，第一份 reset 不执行清理；最后一份 reset 时删除器和资源析构都恰好执行一次。

这用于观察清理策略与共享所有权的关系，没有连接外部 SDK。实际处理文件或 SDK 资源时，删除器必须调用与获取 API 匹配的释放函数，并且不应抛异常。删除器捕获的状态必须比所有强引用活得更久；实验中的计数变量在最后一份共享指针释放之后才销毁。

## 场景 5：shared_from_this 复用控制块

```cpp
struct Task : std::enable_shared_from_this<Task> {
    std::shared_ptr<Task> share() { return shared_from_this(); }
};

auto original = std::make_shared<Task>();
auto retained = original->share();
original.reset();
retained.reset();
```

对象已经由共享指针管理后，成员函数可以返回参与同一控制块的共享指针。实验用地址和 `owner_before` 验证身份及共享所有权，然后检查原指针 reset 后对象继续存活，返回的指针 reset 后只析构一次。

不要用 `std::shared_ptr<Task>(this)` 新建独立控制块。`enable_shared_from_this` 应公开继承，也不要在构造函数中调用 `shared_from_this()`：那时本例的共享所有权尚未建立。示意代码省略了实际实现中的 Resource 跟踪成员。

## 场景 6、7：强引用环与弱反向边

强引用环的结构是：

```text
外部 a → A ──强引用──→ B ← 外部 b
          ←──强引用───
```

清空外部 a、b 后，A、B 仍互相保活，存活数为 2。场景 6 保留非拥有的 weak_ptr 观察者，lock 临时取回 A，断开 A→B；B 析构时释放 B→A，最后临时指针 reset，A 才析构。实验在建环前建立清理守卫，异常退出也会拆环，不会故意留下两个泄漏对象。

更合适的结构通常是父节点强持有子节点，子节点只弱引用父节点：

```cpp
parent->child = child;            // shared_ptr
child->parent = parent;           // weak_ptr
auto temporary = child->parent.lock();
parent.reset();                   // temporary 暂时保活父节点
temporary.reset();                // 父节点析构，子节点仍由 child 持有
auto expired = child->parent.lock(); // 返回空指针
child.reset();
```

场景 7 用上面的顺序区分弱引用与临时强引用：弱反向边不保活，成功 lock 得到的 shared_ptr 会保活，直到它自己也释放。读取前应直接 lock 并检查结果，不要把一次 `expired()` 检查当作跨线程生命周期保护。这两场景最终都构造 / 析构各 2 次、存活 0。

## 使用边界与预期结果

| 场景 | Resource 构造 / 析构 | 最终存活 |
| --- | --- | --- |
| 1 基本共享 | 1 / 1 | 0 |
| 2 容器与客户 | 2 / 2 | 0 |
| 3 参数与回调 | 1 / 1 | 0 |
| 4 自定义删除器 | 1 / 1 | 0 |
| 5 自身共享引用 | 1 / 1 | 0 |
| 6 强引用环 | 2 / 2 | 0 |
| 7 弱反向边 | 2 / 2 | 0 |

- 不要从同一裸指针分别创建多个独立共享控制块，也不能让 std::shared_ptr 和 QSharedPointer 各自接管它。
- 不要 delete `get()` 返回的地址；复制 shared_ptr 才是加入已有共享所有权。
- 引用计数的并发支持不会自动保护业务对象；多个线程修改同一 payload 或同一共享指针变量时仍需要同步设计。
- 本例资源为普通 C++ 对象，不继承 QObject，没有 parent、事件循环、deleteLater 或线程归属问题的演示。
- Resource 引用 Trace，Trace 必须覆盖所有强引用和业务对象的寿命。本页全部同步执行，并在场景返回前释放所有资源。
- 本页只观察对象构造 / 析构，不统计控制块堆分配，也没有通过实验测量 make_shared 的分配性能。

<a id="shared-pointer-qa"></a>

## 补充问答：两种共享指针、作用域与存储位置

以下记录最近三轮讨论，依次回答两种共享指针有什么区别、退出作用域时会发生什么，以及智能指针变量本身存放在哪里。

### 1. std::shared_ptr 和 QSharedPointer 有什么不同？

两者的核心作用相同：多个智能指针共同管理一个对象，最后一个共享拥有者释放所有权时执行删除操作。复制共享指针会增加一份共享所有权，不会复制业务对象；移动则转移已有的那一份所有权。主要区别在于接口、配套工具和所属生态。

下表按本项目使用的 Qt 6.11 列出对应关系：

| 对比项 | std::shared_ptr<T> | QSharedPointer<T> |
| --- | --- | --- |
| 所属库与头文件 | C++ 标准库，`<memory>` | Qt，`<QSharedPointer>` |
| 创建对象 | `std::make_shared<T>(...)` | `QSharedPointer<T>::create(...)` |
| 复制指针 | 增加一个共享拥有者 | 增加一个共享拥有者 |
| 移动指针 | 转移当前指针持有的所有权 | 转移当前指针持有的所有权 |
| 释放当前所有权 | `reset()` | `clear()` 或 `reset()` |
| 获取借用的裸指针 | `get()` | `data()` 或 `get()` |
| 查看强引用计数 | `use_count()` | 没有公开的对应接口 |
| 配套弱指针 | `std::weak_ptr<T>` | `QWeakPointer<T>` |
| 弱指针提升为共享指针 | `lock()` | `toStrongRef()`，也支持 `lock()` |
| 从对象内部取得共享指针 | 公开继承 `std::enable_shared_from_this<T>`，调用 `shared_from_this()` | 公开继承 `QEnableSharedFromThis<T>`，调用 `sharedFromThis()` |

Qt 6.11 中也有 `get()`、`reset()` 和弱指针的 `lock()`，不能把 demo 采用的 `data()`、`clear()`、`toStrongRef()` 风格理解为唯一写法。参见 [QSharedPointer 接口](https://doc.qt.io/qt-6.11/qsharedpointer.html)和 [QWeakPointer 接口](https://doc.qt.io/qt-6.11/qweakpointer.html)。

以下两组代码表达相同的生命周期。`t` 是外层 Trace，必须比被跟踪的资源活得更久：

```cpp
auto standard = std::make_shared<Resource>(
    t, QStringLiteral("标准库共享资源"));
auto standardCopy = standard; // 共同拥有同一个 Resource
standard.reset();             // 副本仍持有对象
standardCopy.reset();         // 最后一个拥有者释放，对象析构

auto qt = QSharedPointer<Resource>::create(
    t, QStringLiteral("Qt共享资源"));
auto qtCopy = qt;             // 共同拥有同一个 Resource
qt.clear();                  // 副本仍持有对象
qtCopy.clear();              // 最后一个拥有者释放，对象析构
```

容器替换也遵循相同原则：`cache[key] = newPointer` 让该元素放弃旧对象，开始持有新对象。其他指向旧对象的共享指针保持有效，不会被一起清空；是否销毁旧对象取决于是否还有其他强持有者。

`use_count()` 适合本 demo 的单线程观察和调试。在并发代码中，不能单靠 `use_count() == 1` 判断可以安全地独占修改对象，因为其他线程可能随后取得新的共享所有权。Qt 页则通过真实的构造、析构日志和弱引用观察生命周期。

两者都可以管理普通 C++ 对象，也都可以管理 QObject。QSharedPointer 不要求被管理对象继承 QObject；本项目的 Resource 就是普通 C++ 类型。对于需要延迟删除的 QObject，两者都能设置自定义删除器：

```cpp
QSharedPointer<QObject> qtObject(
    new QObject,
    &QObject::deleteLater);

std::shared_ptr<QObject> standardObject(
    new QObject,
    [](QObject *p) { p->deleteLater(); });
```

这两个指针管理的是两个不同的 QObject。QSharedPointer 默认不会自动调用 `deleteLater()`，也不会自动解决线程归属问题；上述写法是在最后一份强引用释放时调用 `deleteLater()`，实际销毁还要遵循 QObject 的事件循环规则。不要同时让 parent 或其他独立的所有权机制负责删除同一个对象。这个片段仅作接口说明；可运行的共享指针延迟删除器对照已在第 6 页提供，详见 [延迟删除专题](07-deferred.md)。

两套共享指针的控制块互相独立，不能拿其中一个的裸指针直接构造另一个拥有型共享指针：

```cpp
auto owner = std::make_shared<Resource>(
    t, QStringLiteral("共享资源"));

// 错误示例，禁止执行：为同一对象建立另一套独立控制块。
// QSharedPointer<Resource> wrong(owner.get());
```

如果执行错误语句，两套控制块都认为自己负责删除同一个 Resource，会造成重复释放。即使全部使用 std::shared_ptr，从同一裸指针分别建立两个独立控制块，也有同样的问题。

两者还有相同的使用边界：

- 不同智能指针实例可以在不同线程共同持有对象，引用计数的线程安全不代表对象成员的线程安全。对同一个智能指针实例的并发读写，或对业务数据的并发修改，仍需同步。
- 强引用环不会自动回收，需要用对应的弱指针打破循环。
- 都不会为业务对象提供写时复制；通过一个拥有者修改对象，其他拥有者也会看到变化。这与 QString、QImage 等值类型的隐式共享不同。

通用 C++ 业务代码可以优先使用 std::shared_ptr；已有 Qt 接口和代码统一使用 QSharedPointer 时，保持一致即可。首先判断对象是否确实需要多个共同拥有者，再选择具体类型。

### 2. 共享指针退出作用域后会释放所有权吗？

会。普通局部共享指针在作用域结束时自动析构，释放自己持有的那一份所有权，不需要手动调用 `reset()` 或 `clear()`。这对 std::shared_ptr 和 QSharedPointer 都成立。

需要区分两个事件：

- **共享指针对象析构**：释放当前持有的一份所有权，强引用计数减一；默认构造且尚未接管对象的空共享指针没有所有权可释放。
- **被管理对象销毁**：最后一个共享拥有者释放所有权时触发删除操作；本例使用默认删除方式，因此对象立即析构。

```cpp
void scopeExample(Trace &t)
{
    auto p1 = std::make_shared<Resource>(
        t, QStringLiteral("共享资源"));
    // 强引用计数：1

    {
        auto p2 = p1;
        // 强引用计数：2，只有一个 Resource
    }
    // p2 析构，强引用计数：2 → 1
    // p1 仍然持有 Resource

    p1->use(QStringLiteral("内层作用域结束后仍可使用"));
}
// p1 析构，强引用计数：1 → 0，Resource 析构
```

如果作用域外保存了一份共享指针，对象就可以继续存在：

```cpp
void retainedExample(Trace &t)
{
    std::shared_ptr<Resource> outside;

    {
        auto inside = std::make_shared<Resource>(
            t, QStringLiteral("共享资源"));
        outside = inside;
        // 强引用计数：2
    }
    // inside 析构，强引用计数变成 1
    // outside 仍然持有对象

    outside->use(QStringLiteral("原创建作用域之外继续使用"));
    outside.reset(); // 最后一份所有权释放，Resource 析构
}
```

上述函数中的 Trace 由调用者提供，必须覆盖资源的生命周期。把代码换成 `QSharedPointer<Resource>::create(...)` 和 `clear()`，所有权变化相同。

容器元素、外部变量、按值捕获的 lambda 都可能保存共享指针副本，从而延长对象生命周期。一个副本退出作用域，不会把其他副本置空。如果自定义删除器调用 `deleteLater()`，最后一份强引用释放时只是安排延迟删除，不能把这个时刻等同于对象已经析构。

### 3. 共享指针变量本身是在栈上创建的吗？

如果是函数中的普通局部变量，通常可以理解为“共享指针对象本身在栈上，它管理的对象在堆上”。要把智能指针对象、被管理对象和控制块分开看。以下例子通过 make_shared 创建非空共享指针：

```cpp
void storageExample()
{
    auto p = std::make_shared<int>(42);
    auto q = p;
}
```

| 部分 | 作用 | 本例中的存储位置 |
| --- | --- | --- |
| 智能指针对象 p、q | 各自持有一份共享所有权 | 普通局部变量，通常在栈上 |
| 被管理的 int 对象 | 保存数据 42 | 动态分配的内存，通常称为堆 |
| 控制块 | 记录强引用、弱引用等管理信息 | 通常也在动态分配的内存中 |

make_shared 通常通过一次内存分配，同时存放被管理对象和控制块；表格是在区分职责，并不表示它们一定分开分配。函数正常结束时，q 先析构并释放一份所有权，随后 p 析构，最后一份强引用消失，被管理的 int 生命周期结束。

共享指针本身并不一定在栈上，它放在哪里取决于声明和创建方式。例如作为成员变量：

```cpp
struct Holder
{
    std::shared_ptr<int> data = std::make_shared<int>(42);
};

void memberExample()
{
    Holder a;
    // a 是普通局部对象，a.data 是它的一部分，通常也在栈上。

    auto b = std::make_unique<Holder>();
    // b 本身是局部 unique_ptr，通常在栈上。
    // b 指向的 Holder 动态分配在堆上。
    // 这个 Holder 内部的 data 共享指针，也是堆上对象的一部分。
}
```

两个 Holder 各自拥有一个独立的 int；无论 data 自身位于哪里，这两个 int 都由 make_shared 动态分配。全局或 static 共享指针则具有静态存储期，不能按普通局部变量“离开函数就析构”的规则理解。QSharedPointer 的存储位置也取决于其自身是局部变量、成员还是静态对象。

严格来说，C++ 对普通局部变量保证的是**自动存储期**，并不要求它一定占用物理栈空间；编译器可能进行优化。判断生命周期时，重点是局部智能指针何时析构，以及被管理对象还剩哪些共享拥有者。

对象的析构与控制块内存的回收也要区分：默认清理下，最后一个强引用释放时对象析构；如果仍有弱引用，控制块通常继续存在。采用 make_shared 合并分配时，整块内存还可能等到最后一个弱引用释放后才归还，但此时业务对象已经析构，弱引用不能再把它恢复为有效对象。

<a id="self-sharing-details"></a>

## 补充专题：自身共享的实现原理与应用场景

本节整理“展开解释自身共享的实现原理，并给出自身共享的应用场景以及可以应用的理由”的讨论。后面的强引用环专题整理“对象内部保存强引用所引发的后果”。两节是对现有场景 3、5、6、7 的说明扩展，没有新增可运行场景；异步代码中的 Executor 是概念接口，假定 post 会保存回调、随后执行，并按其完成或取消策略释放回调。

### 1. 自身共享取得的是什么？

自身共享是指：已经由共享指针管理的对象，在成员函数中取得一份指向自身、并且复用原有控制块的共享指针。它不会复制业务对象，也不是 QString、QImage 的隐式共享或写时复制。

| 标准库 | Qt |
| --- | --- |
| 公开继承 `std::enable_shared_from_this<T>` | 公开继承 `QEnableSharedFromThis<T>` |
| 调用 `shared_from_this()` | 调用 `sharedFromThis()` |
| 返回 `std::shared_ptr<T>` | 返回 `QSharedPointer<T>` |

成员函数本来就有 this，但 this 只是地址，不表达所有权，也不会增加强引用。把 this 捕获到一个稍后执行的回调中，并不能阻止对象在回调执行前被销毁。

```cpp
// 有风险的示意：调用方必须另行保证对象活到回调使用结束。
executor.post([this] {
    process();
});

// 对象已正确建立共享所有权时，回调可明确持有一份强引用。
executor.post([self = shared_from_this()] {
    self->process();
});
```

### 2. 为什么不能用 shared_ptr(this)？

对象已由 make_shared 等方式管理时，已有控制块负责引用计数和销毁策略。再用 `std::shared_ptr<Task>(this)`，会为同一对象重新建立独立的所有权；两个控制块都认为自己负责清理，可能导致过早销毁、重复删除或非法释放。继承 enable_shared_from_this 也不会让这种错误构造自动变成共享旧控制块。

```text
错误：
外部指针 ── 控制块 A ──┐
                       ├── 同一个 Task
新建指针 ── 控制块 B ──┘

正确：
外部指针 ──────────┐
                   ├── 同一个控制块 ── Task
shared_from_this ──┘
```

对象地址相同不等于共享所有权相同。现有标准库场景 5 除了比较 get()，还用双向 owner_before 检查控制块对应的所有权关系。Qt 的 `QSharedPointer<Task>(this)` 有同样的问题；见 [Qt 自身共享说明](https://doc.qt.io/qt-6/qenablesharedfromthis.html)。

### 3. 内部弱引用怎样关联到已有控制块？

可以把实现理解为以下模型。这是解释原理的伪代码，不是可替换标准库的实现：

```cpp
template<class T>
class EnableSharedFromThisModel {
    mutable std::weak_ptr<T> weakThis;
public:
    std::shared_ptr<T> shared_from_this()
    {
        return std::shared_ptr<T>(weakThis);
    }
    // 支持该机制的共享指针创建路径负责关联 weakThis。
};
```

建立过程分为三步：

1. 构造业务对象及其 enable_shared_from_this 基类。内部弱引用最初为空。
2. 支持该机制的共享指针创建路径，在对象构造后关联内部弱引用，使它指向已有的控制块。要求相关基类可访问且无歧义；常见写法是公开继承 `std::enable_shared_from_this<Task>`。
3. 成员函数调用 shared_from_this 时，从内部弱引用取得强引用，返回的新共享指针加入原来的所有权体系。

模板参数 Task 确定返回指针的类型，不表示在 Task 内再嵌入一个完整 Task。它也不是通过遍历外部变量、全局地址表或查找“哪个指针指向 this”来工作，而是利用创建时建立的关联。标准草案用内部弱引用描述返回行为，见 [enable_shared_from_this](https://eel.is/c++draft/util.smartptr.enab) 和 [共享指针建立关联的规则](https://eel.is/c++draft/util.smartptr.shared.const)。

Qt 的实现采用相同思路：QEnableSharedFromThis 内保存 QWeakPointer，QSharedPointer 建立管理关系时初始化它，sharedFromThis 再从弱引用取得共享指针。两套体系互相独立，不能让 std::shared_ptr 与 QSharedPointer 分别接管同一裸指针。

### 4. 内部为什么保存弱引用，而不是强引用？

若基类内部一直强持有自身，就会形成“对象拥有自身”的环，外部全部释放后强引用数仍不能降到 0。内部弱引用不增加强引用数，因此不会让对象自行保活；成功取得并保存返回的共享指针，才会新增一份强所有权。

```cpp
class Task : public std::enable_shared_from_this<Task> {
public:
    std::shared_ptr<Task> share() { return shared_from_this(); }
};

auto original = std::make_shared<Task>(); // 只有 original 持有
auto retained = original->share();        // original、retained 共同持有
original.reset();                         // retained 继续保活
retained.reset();                         // 默认删除器销毁 Task
```

假设单线程且没有其他持有者，以上语句完成后的强引用数为 `1 → 2 → 1 → 0`，业务对象始终只有一个。内部弱引用不会使最后一个强引用释放后对象继续存活。

### 5. 调用条件、构造期与析构期

| 情况 | 标准库 | Qt |
| --- | --- | --- |
| 已建立正确管理关系，且对象仍有效 | shared_from_this 返回共享指针 | sharedFromThis 返回共享指针 |
| 尚未建立对应管理关系 | shared_from_this 抛 std::bad_weak_ptr | sharedFromThis 返回空指针 |

仅仅继承基类还不够。普通栈对象、只由 unique_ptr 管理的对象，不会因此自动拥有可供取得的共享所有权。不要为了使调用成功而把栈对象的地址交给默认删除的共享指针。

构造函数执行期间，正常创建流程中的内部弱引用还没有关联完成，因此不能在那里期待取得有效的自身共享指针。应先创建共享对象，再启动需要自身共享的操作：

```cpp
auto task = std::make_shared<Task>();
task->start(executor); // Task 的具体设计中在这里安排异步操作
```

此片段的 Task 指具有 start 方法的业务类，不是上一段仅含 share 的最小类。析构期间也不能用自身共享“复活”对象。正常共享销毁已经进入最后释放阶段，不应再尝试建立自身强所有权。

还要保证调用开始时 this 有效：如果对象已经销毁，通过悬空地址调用 shared_from_this 本身就不合法；它不能补救失效对象，也不能代替从一个有效 weak_ptr 开始的 lock 操作。

### 6. 应用一：异步任务持有对象

```cpp
class Task : public std::enable_shared_from_this<Task> {
public:
    void start(Executor &executor)
    {
        executor.post([self = shared_from_this()] {
            self->process();
        });
    }
private:
    void process() { /* 业务处理 */ }
};

auto task = std::make_shared<Task>();
task->start(executor);
task.reset(); // 调用者释放自己的引用；回调仍拥有同一个 Task
```

可以应用的理由是：调用者结束使用的时间可能早于任务完成，而异步操作仍需访问对象成员。回调保存的强引用明确承担这段时间内的持有责任；对象内部取得自身指针后，可直接把这份责任交给执行器。

这里没有复制新的 Task；外部共享指针销毁也不代表 Task 销毁。Task 仍由回调持有。必须区分以下时刻：

| 时刻 | 对象能否继续存活 |
| --- | --- |
| 调用者清空原指针 | 回调仍持有强引用，继续存活 |
| 回调开始及执行期间 | 捕获仍存在，继续存活 |
| 回调函数执行返回 | 若执行器仍保存回调，捕获仍然保活 |
| 回调被销毁或清空，所有捕获副本均释放 | 若无其他强引用，执行删除策略 |

因此不能把“回调执行完成”直接理解为“捕获已经释放”。需要检查执行器在完成、取消、失败时是否销毁回调，以及是否有其他地方保存了回调副本。自定义删除器若安排延迟删除，最后一次强引用释放也不等于业务对象已经实际析构。

### 7. 其他应用场景及适用理由

| 场景 | 使用方式 | 可以应用的理由 |
| --- | --- | --- |
| 网络会话异步收发 | 完成回调捕获会话的强引用 | 本次操作未完成或回调未释放前，仍需要会话成员 |
| 后台解析、编码、计算 | 向执行器提交捕获自身的回调 | 提交者可先退出自己的作用域，任务仍有明确所有者 |
| 注册到管理器 | 成员函数把自身共享指针传给管理器 | 管理器需要在当前成员函数返回后继续持有该对象 |
| 外部通知导致所有者变化 | 成员函数保存局部自身共享指针 | 外部回调可能移除原所有者，而当前函数之后仍需要访问成员 |
| 受控的裸指针接口适配 | 对一个已确认有效且已受共享管理的对象取得共享指针 | 下游需要保存所有权，而上游接口只提供借用地址 |

最后一种方式要求调用方先保证裸指针在取得共享指针期间有效，不适用于对象可能已经被其他线程删除的无保护地址。

局部保活的示意如下：

```cpp
void Session::notify()
{
    auto keepAlive = shared_from_this();
    notifyExternalCode(); // 可能移除管理器中原来的强引用
    updateState();        // keepAlive 仍保证当前对象存活
}                         // 局部强引用自动释放
```

这里的 Session 假定已经正确采用自身共享机制。局部变量的释放由函数作用域决定，不依赖 Session 自身析构，所以与永久保存自身强引用成员不同。

### 8. 强捕获还是弱捕获？

如果需求是“任务提交后必须保持对象存活”，可以强捕获。如果需求是“对象仍在才执行，对象没了就跳过”，应采用弱捕获并在执行时提升：

```cpp
void Task::scheduleOptional(Executor &executor)
{
    executor.post([weak = weak_from_this()] {
        if (auto self = weak.lock()) {
            self->process();
        }
    });
}
```

weak_from_this 是 C++17 接口，取得弱引用本身不保活。上述方法应在对象已建立共享管理关系后调用；提前取得的空弱引用副本不会在以后自动变成有效副本。lock 成功后获得的局部强引用，才保护本次访问期间的生命周期。

生命周期保护不等于线程安全。强引用不会为业务字段加锁，也不会改变 QObject 的线程归属。QObject 的 parent 所有权和共享删除策略不能重复负责删除同一对象。

自身共享也不是异步保活的唯一办法：调用者可以直接捕获已有共享指针，或把共享指针按值传给调度函数，再由回调按值保存。仅给成员函数传入共享指针、回调仍只捕获 this，不能在函数返回后继续保活。选择 shared_from_this 的理由是让负责调度的成员函数自行取得当前对象的合法所有权，而不是每次再要求调用方重复传入自身。

<a id="internal-strong-reference-cycles"></a>

## 补充专题：对象内部保存强引用的后果

### 1. 强引用成员本身并没有问题

对象用 shared_ptr 成员持有另一个对象，是正常的生命周期设计。问题出现在沿着强引用继续查找，最终回到原对象，形成强引用环时。

```cpp
struct Config {};
struct Task {
    std::shared_ptr<Config> config;
};

auto config = std::make_shared<Config>();
auto task = std::make_shared<Task>();
task->config = config;

config.reset(); // Task 继续持有 Config
task.reset();   // Task 析构，成员释放；无其他持有者时 Config 也析构
```

```text
外部 task ──强引用──> Task ──强引用──> Config
```

这条单向关系中，外部 task 释放后，Task 的强引用数能够降到 0，因此析构能够启动。接着 config 成员析构，释放对 Config 的持有。判断风险应查看完整的所有权关系，而不是看到 shared_ptr 成员就判定为泄漏。

### 2. 直接保存自身强引用：最小的环

下面是问题模型，不是推荐的使用模式。代码给出 releaseSelf，使调用者可以在仍持有外部引用时清理，避免照抄后遗留对象：

```cpp
class SelfHoldingTask : public std::enable_shared_from_this<SelfHoldingTask> {
public:
    void keepSelf() { self_ = shared_from_this(); }
    void releaseSelf() { self_.reset(); }
private:
    std::shared_ptr<SelfHoldingTask> self_;
};

auto task = std::make_shared<SelfHoldingTask>(); // 强引用数 1
task->keepSelf();                              // 完成后强引用数 2

// 问题路径：如果此时只执行 task.reset()，会剩下成员 self_ 保活自身。
// 推荐不要建立这样的环；本片段显式拆环再退出：
task->releaseSelf(); // 外部 task 仍有效，强引用数回到 1
task.reset();       // 最后一份强引用释放
```

如果执行问题路径，引用数变化为：

| 操作完成后 | 强引用数 | 持有者 |
| --- | ---: | --- |
| make_shared | 1 | 外部 task |
| keepSelf | 2 | 外部 task、内部 self_ |
| 仅清空外部 task | 1 | 内部 self_ |

```text
Task ──成员 self_ 的强引用──> Task 自身
```

业务对象不会析构，因为强引用数尚未归零；而若指望成员自动析构来释放 self_，又必须先开始析构业务对象。这形成相互等待的条件。

### 3. 为什么析构函数里 reset 无法补救？

```cpp
// 无效的补救思路：
// ~Task() { self_.reset(); }
```

当 self_ 阻止强引用数归零时，析构函数根本不会被调用。这不是 reset 没作用，而是这行代码没有执行机会。

“成员变量会自动释放”有一个前提：包含该成员的对象能够开始析构。RAII 规定析构发生时的资源清理，但不会自动识别并拆除强引用环。也不能通过手动 delete get() 返回的地址来强行处理，那会绕过共享所有权，留下悬空指针或造成重复删除。

### 4. 多对象互相持有：间接的环

```cpp
struct B;
struct A { std::shared_ptr<B> b; };
struct B { std::shared_ptr<A> a; };

auto a = std::make_shared<A>();
auto b = std::make_shared<B>();
a->b = b;
b->a = a;

// 若直接清空外部 a、b，内部两条强引用仍互相保活。
// 本示意在外部仍有访问途径时先拆掉一条边：
b->a.reset();
a.reset();
b.reset();
```

```text
A ──强引用──> B
↑             │
└──强引用─────┘
```

如果不拆环，A 被 B 的成员持有，B 被 A 的成员持有，两者都无法开始析构。环也可以经过更多对象，例如 `Session → Request → Callback → Session`。

引用计数回答的是“还有多少强引用”，不会像追踪式垃圾回收那样判断一个对象环是否仍可从外部访问。因此，外部已经无法访问与强引用数已经为 0，是不同的条件。现有场景 6 保留弱观察者和异常清理守卫，用来展示后主动拆环；教学程序不会故意遗留循环对象。

### 5. 保存强捕获自身的回调：隐藏的环

```cpp
class Task : public std::enable_shared_from_this<Task> {
public:
    void prepare()
    {
        callback_ = [self = shared_from_this()] {
            self->process();
        };
    }
    void clearCallback() { callback_ = {}; }
private:
    void process() {}
    std::function<void()> callback_;
};
```

虽然没有直接声明 shared_ptr<Task> 成员，lambda 的捕获变量也是闭包对象的一部分。持有关系实际是：

```text
Task ──保存 callback_──> lambda 闭包
 ↑                           │
 └────捕获 shared_ptr<Task>───┘
```

清空外部指针不能自动销毁 Task；调用 callback_() 也不会自动清空 std::function。回调执行过后，捕获仍然存在，除非存储回调的位置被清空或销毁。

这个 clearCallback 只说明一种主动解除关系的接口：调用时应有独立外部强引用保活 Task，并且不能在没有同步的情况下与回调执行并发修改同一 std::function。不要把“执行中的回调清空自己的存储”当作可随意套用的修复；应由明确的回调调度和清理流程处理。

如果回调交给独立的外部执行器，且 Task 不通过其他强关系反过来拥有保存回调的状态，可能只是正常的临时保活。仍需沿完整对象关系检查，不能仅凭“回调不在当前类成员中”就断定无环。

### 6. 后果不只是一块对象内存

| 被滞留对象持有的内容 | 可能的后果 |
| --- | --- |
| 大图像、数组、缓存 | 相关内存持续占用 |
| 文件、连接、设备句柄的 RAII 包装 | 若释放依赖析构，关闭动作迟迟不执行 |
| 定时器、订阅、注册回调 | 若取消依赖析构，相关业务活动可能继续存在 |
| 子任务和其他共享对象 | 沿强引用链延长更多对象的生命周期 |

环中最核心的对象可能很小，但它间接持有的资源可能很多。循环本身不一定意味着永远无法回收：只要仍有有效访问途径，并在适当时机主动断开环，仍可释放。若所有外部访问途径都丢失，正常业务代码通常就无法再清理。

“强引用数还大于 0”只说明仍有拥有关系，不说明这些拥有关系在业务上仍有价值。

### 7. 把观察关系改成弱引用

父节点负责子节点生命周期，而子节点仅需回访父节点时，可以这样设计：

```cpp
struct Parent;
struct Child {
    std::weak_ptr<Parent> parent;
};
struct Parent {
    std::shared_ptr<Child> child;
};
```

```text
Parent ──强引用──> Child
Parent <──弱引用── Child
```

子节点访问父节点时，在一次访问范围内提升并持有结果：

```cpp
if (auto p = child->parent.lock()) {
    // 使用 p；本作用域内 p 保活父节点。
}
```

强引用表示“负责让对方继续存活”，弱引用表示“记录关系，需要时尝试访问”。不能把所有成员都换成弱引用；真正承担生命周期责任的方向仍应有拥有者。

对象内部保存的回调，可以把强捕获改成弱捕获：

```cpp
void Task::prepare()
{
    callback_ = [weak = weak_from_this()] {
        if (auto self = weak.lock()) {
            self->process();
        }
    };
}
```

这段替换前面的 prepare，要求对象已建立共享管理关系。它避免回调在保存期间自行保活 Task；如果外部另存了回调副本，对象销毁后再次执行该副本会因提升失败而跳过处理。Qt 的 QWeakPointer 与 toStrongRef 具有对应的使用方式，见 [Qt 补充专题](05-qshared.md#qt-self-sharing-details)。

### 8. 局部保活与成员保活的区别

| 保存位置 | 释放时机 | 是否依赖业务对象析构才能自动释放 |
| --- | --- | --- |
| 成员函数中的局部 self | 局部作用域结束 | 否 |
| 独立外部执行器中的捕获 | 对应回调及其副本被释放 | 通常否，仍需检查完整持有关系 |
| 对象自身的 shared_ptr<Self> 成员 | 主动清空，或对象析构时 | 若仅依赖成员自动释放，则是 |
| 对象自身保存且强捕获自身的回调 | 主动清空，或对象析构时 | 若仅依赖成员自动释放，则是 |

局部 keepAlive 可以防止外部回调释放原所有者后当前成员函数继续访问失效对象。它的作用域能独立结束，因此不形成永久的自身保活。成员 self_ 则可能阻止自身析构，不能把这两种保存方式混为一谈。

如果确实设计主动自身保活，必须明确由谁在完成、失败和取消路径解除它；解除时还需保证当前调用期间对象有效。通常优先让执行器、管理器或调用者承担持有责任，减少依赖主动拆环的路径。

阅读代码时，可以从一个对象出发，沿成员、容器元素及 lambda 捕获中的强引用逐条查找：若最终回到自身，就必须明确哪条边仅应观察、可以改为弱引用，或哪个独立流程保证及时拆环。智能指针自动管理引用的释放，不会自动替业务代码决定正确的所有权结构。
