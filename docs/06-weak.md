# 06 · std::weak_ptr / QWeakPointer：观察、临时保活与失效

[学习路线](README.md) · [标准库场景](../src/demos/05_weak/stdweakdemos.cpp) · [Qt 场景](../src/demos/05_weak/qtweakdemos.cpp) · [页面装配](../src/demos/05_weak/weakdemos.cpp)

打开 **5 · 弱引用对照** 页，或运行 `memory_demo --demo 5`。页面按五个主题交错排列，每组 A 使用 std::weak_ptr，B 使用 QWeakPointer。先预测日志，再连续运行相邻的两个场景，对照接口与生命周期。

弱指针保存观察关系，不拥有被观察对象。使用对象前，尝试取得一个临时共享指针：成功则在这份强引用存活期间使用，失败则跳过或重新创建。共享页中的强引用环和弱反向引用解释了弱指针如何拆环；本页进一步演示回调和缓存中的实际用途。

## 三种生命周期要分开看

| 对象 | 作用 | 何时结束 |
| --- | --- | --- |
| 弱指针变量 | 观察某一组共享所有权，不保活业务对象 | 变量析构时结束；reset / clear 只解除观察，变量本身仍存在 |
| 被管理的业务对象 | 保存数据、执行业务操作 | 本页采用默认删除方式，最后一个强引用释放时析构 |
| 共享控制块 | 记录共享所有权和弱引用状态 | 没有强引用后仍可能被弱引用保留，最后一个弱引用释放后才可回收 |

因此，“对象已经析构”不表示弱指针变量已经析构，也不表示控制块已经回收。对象销毁后，弱指针不能把它复活；再次提升只会得到空共享指针。

`make_shared` 或 Qt 的 `create` 可以把对象与控制信息放在同一次分配中。对象的析构时机与分配内存的最终回收时机需要区分，不能用 Resource 的析构计数推算释放了多少堆内存。本页只跟踪实际 Resource 对象，不探测控制块、不统计内存分配次数。

## 常用接口

| 目的 | 标准库 | Qt |
| --- | --- | --- |
| 从共享对象建立观察关系 | `std::weak_ptr<T> weak = owner` | `QWeakPointer<T> weak = owner` 或 `owner.toWeakRef()` |
| 尝试临时拥有对象 | `weak.lock()` | `weak.toStrongRef()` |
| 取得的结果 | `std::shared_ptr<T>` | `QSharedPointer<T>` |
| 查询当前是否无有效对象 | `weak.expired()` | `weak.isNull()` |
| 解除当前弱引用 | `weak.reset()` | `weak.clear()` |

项目使用的 Qt 6.11 也支持 `QWeakPointer::lock()`，它对应 `toStrongRef()`；本页选用后者突出 Qt 常见写法。默认空弱指针与对象已销毁的弱指针都提升失败，但前者从未关联这一组所有权，后者还可能关联着留下的控制块。

`expired()` / `isNull()` 仅描述检查时的状态，不取得强所有权。即使检查时对象还活着，其他线程也可能马上释放最后一个强引用。实际访问应以本次 `lock()` / `toStrongRef()` 的结果为准，并让结果变量覆盖整个访问过程。Qt 没有公开的强引用计数查询接口，本页不会为 Qt 合成计数。

## 10 个场景的观察顺序

| 场景 | 主要操作与预期结果 | 构造 / 析构 |
| --- | --- | --- |
| 1A / 1B：弱观察不保活 | owner 在内层作用域创建；离开该作用域后对象立即析构，外层弱指针仍可保存，提升失败 | 各 1 / 1 |
| 2A / 2B：临时取得所有权 | 提升成功，清空 owner 后对象仍在；临时强指针退出作用域时对象析构，此后再次提升失败 | 各 1 / 1 |
| 3A / 3B：空与失效 | 默认空时提升失败；存活时取得 expired / isNull 状态快照，释放后提升失败并安全跳过 | 各 1 / 1 |
| 4A / 4B：弱回调 | 保存按值捕获弱指针的回调；第一次执行使用对象，释放 owner 后对象析构，第二次执行跳过 | 各 1 / 1 |
| 5A / 5B：弱缓存 | 存活命中复用同一编号；最后一个客户释放后条目仍在但失效，同键重取创建新编号；清空缓存不销毁客户仍持有的对象 | 各 2 / 2 |

10 个场景的构造 / 析构数依次为 `1、1、1、1、1、1、1、1、2、2`，运行本页全部时合计各 12 次，每个场景最终存活数都是 0。每次场景运行都创建新资源，编号从 1 开始；比较缓存身份时只比较同一次运行中的编号，不跨场景比较。

## 场景 1、2：不保活的弱引用与保活的提升结果

以下片段使用项目的 Resource，`t` 为外层 Trace；Trace 必须活过所有被跟踪对象。标准库写法：

```cpp
std::weak_ptr<Resource> weak;
{
    auto owner = std::make_shared<Resource>(
        t, QStringLiteral("临时保活"));
    weak = owner;

    {
        auto current = weak.lock();
        owner.reset();
        // current 是共享指针，这时仍拥有 Resource。
        if (current)
            current->use(QStringLiteral("临时强引用保护访问"));
    } // current 析构，最后一个强引用释放，Resource 析构。

    // weak 仍然存在，但 weak.lock() 已返回空共享指针。
}
weak.reset(); // 解除弱引用，不会再次析构 Resource。
```

Qt 对应写法：

```cpp
QWeakPointer<Resource> weak;
{
    auto owner = QSharedPointer<Resource>::create(
        t, QStringLiteral("临时保活"));
    weak = owner;

    {
        auto current = weak.toStrongRef();
        owner.clear();
        if (current)
            current->use(QStringLiteral("临时强引用保护访问"));
    } // 临时 QSharedPointer 析构，Resource 析构。
}
weak.clear();
```

场景 1 省去临时强引用，直接让 owner 离开作用域，所以 Resource 随 owner 的最后一份所有权一起释放。场景 2 加入临时强引用，对象的生命周期就延长到 `current` 析构。延长生命周期的是提升得到的共享指针，弱指针自身始终不保活。

弱指针可以长期保存，但提升得到的共享指针也可以长期保存。如果把 `current` 放入成员或容器，它就会一直承担强所有权；“临时”来自代码中的作用域安排，不是 `lock()` 强制规定的有效时间。

## 场景 3：提升成功后再使用

推荐把提升与访问写在同一个作用域：

```cpp
if (auto current = weak.lock()) {
    current->use(QStringLiteral("安全访问"));
} else {
    // 默认空或对象已销毁，跳过本次操作。
}
```

Qt 将 `lock()` 换成 `toStrongRef()` 即可。只要成功取得的 `current` 仍持有对象，其他拥有者释放自己的副本不会使本次访问期间的对象析构。

不要先用 `expired()` 或 `isNull()` 判断，再无条件解引用另一次提升的结果；两次操作之间状态可能变化。也不要只保存临时提升结果的裸指针，然后丢掉共享指针继续访问。本页通过空分支和跳过日志展示失败处理，不实际执行空指针解引用或悬空访问。

## 场景 4：回调保存弱引用

```cpp
auto owner = std::make_shared<Resource>(
    t, QStringLiteral("回调目标"));
std::weak_ptr<Resource> weak = owner;

std::function<void()> callback = [weak] {
    if (auto current = weak.lock()) {
        current->use(QStringLiteral("执行弱回调"));
    }
};

callback();    // 提升成功，执行一次；返回后释放本次临时强引用。
owner.reset(); // 回调只持有弱引用，Resource 此时析构。
callback();    // 回调仍然保存着，但提升失败，跳过业务操作。
callback = {}; // 释放回调捕获的弱引用。
```

Qt 版本使用 `QSharedPointer<Resource>::create`、`QWeakPointer<Resource>`、`toStrongRef()` 和 `owner.clear()`，行为相同。

真实场景还记录执行与跳过次数，确认第一次执行后业务操作发生一次，第二次不会重复使用已销毁的对象。对照共享页的强捕获：`[owner]` 会让回调持有目标对象，直到回调释放捕获；`[weak]` 允许目标对象先销毁，执行时再决定是否使用。

回调按值捕获 weak，自己的弱指针副本不会因外部 weak 变量退出作用域而悬空。若改成 `[&weak]`，回调依赖的就是外部弱指针变量本身的生命周期。也要避免另外捕获 owner，否则回调仍会间接持有强所有权。

本页只是把回调存入 `std::function` 后在同一线程调用两次，没有启动线程或事件循环。改成真正的异步任务时，临时强引用只能保护对象不被销毁，业务数据并发访问、QObject 线程归属，以及回调捕获的其他引用仍需分别处理。

## 场景 5：弱缓存只复用仍然存活的对象

标准库版使用 `std::map<QString, std::weak_ptr<Resource>>`。下面是保留核心操作的示意：

```cpp
std::map<QString, std::weak_ptr<Resource>> cache;
auto getOrCreate = [&](const QString &key) {
    const auto it = cache.find(key);
    if (it != cache.end()) {
        if (auto existing = it->second.lock())
            return existing;
    }

    auto created = std::make_shared<Resource>(t, key);
    cache[key] = created;
    return created;
};

const auto key = QStringLiteral("alarm");
auto first = getOrCreate(key);
auto second = getOrCreate(key); // 命中，与 first 指向同一个对象。
first.reset();                 // second 仍持有旧对象。
second.reset();                // 旧对象析构，cache 中仍有失效条目。

auto replacement = getOrCreate(key); // 旧弱引用提升失败，创建新对象。
cache.clear();                 // 只解除缓存的弱引用，replacement 仍保活。
replacement.reset();           // 新对象析构。
```

Qt 版使用 `QMap<QString, QWeakPointer<Resource>>`，通过 `cache.value(key).toStrongRef()` 查询并尝试命中、`insert()` 保存弱引用、`clear()` 释放客户所有权和清空缓存。键不存在时，`value()` 返回默认空弱指针，提升同样失败。两版都比较同一次运行中对象的实际 id：命中时复用原编号，重建时出现新编号。内存地址可能被分配器重复使用，不能单凭地址相同判断是否还是原来那次构造的对象。

弱缓存与共享页的强缓存有不同职责：强缓存自己拥有资源，清空条目会释放一份强所有权；弱缓存只发现当前仍被客户持有的资源，清空条目解除的是观察关系。最后一个客户放手后，弱缓存不能保证下次取到原对象。

失效不会自动从 map / QMap 删除条目，也不自动释放键、节点和仍被弱引用保留的控制块。业务需要按容量、过期时间、定期扫描或访问时淘汰来清理；本例只演示同键替换与显式 `clear()`。如果多个线程同时查询和重建，还需要同步缓存操作，避免数据竞争和重复创建；弱引用提升本身不使整个“查找—创建—插入”过程成为原子操作。

## 与已有共享页一起练习

1. 运行共享页场景 3 的强回调，再运行弱引用页 4A / 4B：预测清空 owner 后是否立即析构。
2. 在弱引用页 2A / 2B 中，指出是哪一个变量让对象继续存在，并预测它退出作用域后的提升结果。
3. 在弱缓存页 5A / 5B 中，区分“缓存仍有条目”和“对象仍存活”；预测清空缓存时客户手里的对象能否继续使用。
4. 回到共享页场景 6、7，解释把反向强引用改成弱引用后，为什么外部拥有者释放就能完成清理。

截图入口会生成本页全部场景汇总 `demo-5.png`、弱回调对照 `weak-callback.png` / `qweak-callback.png`、弱缓存对照 `weak-cache.png` / `qweak-cache.png`。实际构建、测试和截图检查结果记录在[项目说明](../README.md#本机验证记录)，本节的计数是场景的预期行为。

## 参考

- [C++ weak_ptr 规范](https://eel.is/c++draft/util.smartptr.weak)：弱所有权与成员操作。
- [C++ weak_ptr 观察操作](https://eel.is/c++draft/util.smartptr.weak.obs)：expired 与 lock 的语义。
- [Qt QWeakPointer 文档](https://doc.qt.io/qt-6/qweakpointer.html)：弱引用、toStrongRef、lock 与 isNull。
- [Qt QSharedPointer 文档](https://doc.qt.io/qt-6/qsharedpointer.html)：共享所有权、create 与线程安全边界。
