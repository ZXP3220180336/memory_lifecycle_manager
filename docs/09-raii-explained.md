# RAII 详解：C++ 生命周期、Qt 资源管理与智能指针源码

本文整理本项目相关讨论，从 C++ 的对象生命周期出发，分析 Qt 对象树、`QMutexLocker`、`QScopedPointer`、`QSharedPointer` 和标准库智能指针，并解释析构异常与显式提交的设计。

源码分析基于本项目使用的 C++17、Qt 6.11.2，以及 MinGW GCC 13.1.0 附带的 libstdc++。控制块布局、内部类型名和原子操作属于这些版本的实现细节。示例省略命名空间或头文件时，主要用于解释控制流。标为“简化”的代码合并了宏或兼容分支，实际源码位置在文末列出。

## 目录

1. [RAII 的含义与适用资源](#1-raii-的含义与适用资源)
2. [支撑 RAII 的 C++ 生命周期规则](#2-支撑-raii-的-c-生命周期规则)
3. [QObject 对象树与所有权](#3-qobject-对象树与所有权)
4. [QMutexLocker 的源码实现](#4-qmutexlocker-的源码实现)
5. [QScopedPointer 的源码实现](#5-qscopedpointer-的源码实现)
6. [std::unique_ptr 的源码实现](#6-stdunique_ptr-的源码实现)
7. [QSharedPointer 的源码实现](#7-qsharedpointer-的源码实现)
8. [std::shared_ptr 的源码实现](#8-stdshared_ptr-的源码实现)
9. [弱引用、共享所有权与并发](#9-弱引用共享所有权与并发)
10. [Qt 的延迟销毁、连接和隐式共享](#10-qt-的延迟销毁连接和隐式共享)
11. [析构异常、noexcept 与显式提交](#11-析构异常noexcept-与显式提交)
12. [选型与代码审查](#12-选型与代码审查)
13. [项目示例与源码索引](#13-项目示例与源码索引)

## 1. RAII 的含义与适用资源

RAII 是 **Resource Acquisition Is Initialization**，通常译为“资源获取即初始化”。它将资源的清理责任封装进对象，让清理随对象生命周期结束而执行。

一个完整的资源管理过程包含获取、使用和释放。文件对应打开和关闭，互斥锁对应加锁和解锁，堆对象对应分配和删除，临时状态对应设置和恢复。管理对象在初始化时建立所有权或恢复责任，析构函数执行相应的收尾操作。

```cpp
void update(QMutex& mutex, bool cancel)
{
    QMutexLocker<QMutex> locker(&mutex);

    if (cancel)
        return;

    updateSharedData();
} // locker 析构，释放它仍然持有的锁
```

无论函数正常结束、提前返回，还是异常展开离开这个作用域，已经构造成功的 `locker` 都会被析构。

RAII 既适用于独占资源，也适用于一份共享引用。`unique_ptr` 析构时归还它独占的资源，`shared_ptr` 析构时归还它持有的一份强引用，最后一份强引用再触发资源清理。

资源可以位于堆上，管理对象可以是局部变量，也可以是另一个对象的成员。例如 `DocumentSession` 的智能指针成员管理堆上的私有实现，成员的生命周期跟随会话对象。

```text
局部会话对象
    └── 智能指针成员
            └── 堆上的私有实现
                    └── 文件、内存等资源
```

这条链的最外层也需要可靠的销毁路径。如果程序 `new` 出整个管理器后丢失地址，内部使用 RAII 仍然无法让外层管理器自行消失。

`QFile` 采用分阶段接口，先构造文件对象，再通过 `open()` 获取句柄。打开成功后，文件对象承担关闭责任。它体现了通过析构自动管理已获取资源的方式，同时允许合法的“尚未打开”状态。

## 2. 支撑 RAII 的 C++ 生命周期规则

### 2.1 局部对象与逆序析构

同一作用域中已经构造完成的自动对象，在离开作用域时按构造完成的逆序销毁。

```cpp
void run()
{
    Resource first;
    Resource second;
} // second 先析构，first 后析构
```

异常从抛出位置传播到匹配的处理器时，会销毁途中离开作用域的对象，这个过程称为 **栈展开**。RAII 让这些对象的析构承担资源清理。

异常在作用域内部被捕获、随后继续执行时，该作用域的管理对象可以继续存活。清理时机由对象生命周期决定。

### 2.2 成员、基类与构造失败

普通派生对象的销毁顺序为派生类析构函数体、成员对象、基类子对象。成员按声明顺序的逆序析构，初始化列表的书写顺序不会改变成员的构造顺序。

如果普通构造过程抛出异常，完整对象尚未构造成功，其自身析构函数不会执行。已经构造完成的成员和基类会被销毁。

```cpp
class Loader
{
    std::unique_ptr<Buffer> buffer_;

public:
    Loader() : buffer_(std::make_unique<Buffer>())
    {
        initialize(); // 抛异常时，已构造好的 buffer_ 会自动析构
    }
};
```

如果成员只是一个裸指针，而资源清理全部放在 `~Loader()` 中，构造失败时就可能遗失资源。应让资源在取得后尽快由成员管理。

### 2.3 所有权、借用与移动

拥有者负责释放，借用者只在有效期间访问。`get()`、`data()` 和引用通常用于借用，移动操作则可以交接所有权。

```cpp
auto owner = std::make_unique<Resource>();
Resource* borrowed = owner.get();

auto next = std::move(owner);
// next 承担清理责任，owner 为空
// 对象仍由 next 持有时，borrowed 仍指向该对象
```

`std::move` 是表达式类型转换。目标类型必须提供相应的移动操作，所有权交接才会发生。`QScopedPointer` 删除了移动操作，不能因为使用 `std::move` 就获得移动能力。

### 2.4 保证的范围

RAII 自动调用清理逻辑。文件系统、网络或外部设备是否成功完成清理，仍由相应接口和执行环境决定。业务事务的回滚、成功提交和进程崩溃恢复也需要单独设计。

`abort()`、强制结束进程等退出路径不会保证局部对象执行析构。`std::terminate()` 之后也不能依赖剩余局部资源继续按通常顺序清理。

## 3. QObject 对象树与所有权

### 3.1 父对象持有子对象

```cpp
void example()
{
    QObject owner;
    auto* child = new QObject(&owner);
    new QObject(child);
}
```

这里形成一棵对象树。`owner` 析构时删除 `child`，子对象的析构过程继续删除其后代。

`QObject` 的实现记录 `parent` 和 `children`。设置父对象会维护双方关系，删除对象会解除其父子关系，父对象析构会删除剩余的子对象。父子管理本身通过普通 C++ 代码实现，派生类无需为了获得这个能力而声明 `Q_OBJECT`。

```text
局部根对象的生命周期结束
    → 根对象析构
    → deleteChildren()
    → delete 子对象
    → 子对象自己的析构和资源清理
```

对象树提供层级所有权。根对象由局部变量、成员或智能指针可靠管理后，这棵树就具有完整的清理路径。单独分配一个无人管理的根对象，仍会使整棵树失去释放入口。

C++ 指针成员不会自动成为 Qt 子对象。

```cpp
class Controller : public QObject
{
    QObject* worker_ = new QObject; // 仍需安排所有权
};
```

### 3.2 栈对象与父子顺序

下面的构造顺序允许子对象先析构并脱离父对象。

```cpp
QObject parent;
QObject child(&parent);
```

反过来构造再设置父对象，会使 `parent` 先析构，并尝试删除仍然存在的自动对象 `child`，产生未定义行为。

```cpp
QObject child;
QObject parent;
child.setParent(&parent); // 错误的生命周期组合
```

同样要避免父对象和独占智能指针对同一个子对象承担相互独立的删除责任。父对象先删除目标后，智能指针仍可能保留失效地址。可以由智能指针持有树根，再由对象树管理后代。

```cpp
auto root = std::make_unique<QObject>();
auto* child = new QObject(root.get());
```

### 3.3 析构阶段与线程归属

直接继承 `QObject` 的自定义类，通常先执行派生析构和成员析构，再由 `QObject` 基类删除剩余 children。因此子对象析构时不能假定父对象的派生成员仍然有效。某些 Qt 类会更早删除 children，例如 `QWidget`，具体阶段应结合继承链源码判断。

父子对象必须具有相同的线程归属。有父对象的对象不能单独 `moveToThread()`，移动父对象会带动 children。仅是 C++ 成员的对象不会自动成为 children，也不会自动随父对象迁移。

## 4. QMutexLocker 的源码实现

### 4.1 两个成员记录解锁责任

Qt 6.11.2 的正常线程支持分支包含两个成员。

```cpp
Mutex* m_mutex;
bool m_isLocked = false;
```

`m_mutex` 指向关联的互斥量，`m_isLocked` 表示当前 locker 是否承担解锁责任。

| 状态 | 指针 | 标志 | 析构行为 |
| --- | --- | --- | --- |
| 持锁 | 有效 | true | 解锁 |
| 主动解锁后 | 有效 | false | 跳过解锁 |
| 空对象或被移走后 | nullptr | false | 跳过解锁 |

### 4.2 构造与析构

下面保留核心控制流，省略编译器兼容分支和部分属性。

```cpp
static constexpr bool LockIsNoexcept =
    noexcept(std::declval<Mutex>().lock());

explicit QMutexLocker(Mutex* mutex) noexcept(LockIsNoexcept)
{
    m_mutex = mutex;
    if (Q_LIKELY(mutex)) {
        mutex->lock();
        m_isLocked = true;
    }
}

~QMutexLocker()
{
    if (m_isLocked)
        unlock();
}
```

构造函数等待 `lock()` 成功返回后才设置标志。`QMutex::lock()` 会阻塞到成功获取锁。空指针构造保持标志为 false，可以安全析构。

条件 `noexcept` 在编译期探测底层 `lock()` 的异常规格，不会实际调用它。若允许抛异常的 `lock()` 在构造期间失败，完整 locker 不会析构，底层操作需要满足自身的异常契约。

### 4.3 unlock、relock 与状态同步

```cpp
void unlock() noexcept
{
    Q_ASSERT(m_isLocked);
    m_mutex->unlock();
    m_isLocked = false;
}

void relock() noexcept(LockIsNoexcept)
{
    Q_ASSERT(!m_isLocked);
    m_mutex->lock();
    m_isLocked = true;
}
```

`unlock()` 在底层解锁后清除责任，析构就不会重复解锁。`relock()` 重新获取后恢复责任。这两个操作有前置条件，重复 `unlock()` 或对持锁 locker 调用 `relock()` 都不符合约定。空对象和被移走对象也不能直接 `relock()`，因为其实现会解引用空指针。

`isLocked()` 直接返回这个标志。若绕过 locker 调用 `mutex.unlock()`，标志仍为 true，随后析构将再次解锁。普通 Release 配置中的断言不会替程序修复这种状态错误。

### 4.4 移动与赋值

复制会让一次加锁对应两个解锁者，因此类删除复制操作。移动构造则转交两个成员，并把源对象清空。

```cpp
QMutexLocker(QMutexLocker&& other) noexcept
    : m_mutex(std::exchange(other.m_mutex, nullptr)),
      m_isLocked(std::exchange(other.m_isLocked, false))
{}
```

移动过程中互斥量继续保持原来的锁定状态。移动赋值宏展开为 move-and-swap。

```cpp
QMutexLocker& operator=(QMutexLocker&& other) noexcept
{
    QMutexLocker moved(std::move(other));
    swap(moved);
    return *this;
}
```

临时对象先接管源状态，交换后持有目标旧状态，再通过析构释放目标原先持有的锁。自移动时原状态会被交换回自身。

移动只改变责任记录。`QMutex` 仍要求由加锁线程解锁，因此持锁 locker 的移动不能成为跨线程解锁的依据。真正的互斥、内存同步和等待唤醒由 `QMutex` 的原子操作与平台等待机制提供。

### 4.5 与条件变量配合

```cpp
QMutexLocker<QMutex> locker(&mutex);
while (!ready)
    condition.wait(locker.mutex());
consumeData();
```

对有效并满足调用条件的 `QMutex`，`wait()` 暂时释放互斥量，并在返回前重新获取。locker 在调用返回后仍承担最终解锁责任。

具名对象的作用域应覆盖共享数据访问。`QMutexLocker<QMutex>{&mutex};` 产生的临时对象会在分号处析构，无法保护下一条语句。

## 5. QScopedPointer 的源码实现

Qt 中正式名称为 `QScopedPointer`。它保存一个指针，使用模板参数提供的静态清理策略。

```cpp
template <typename T, typename Cleanup = QScopedPointerDeleter<T>>
class QScopedPointer
{
public:
    explicit QScopedPointer(T* p = nullptr) noexcept : d(p) {}

    ~QScopedPointer()
    {
        T* oldD = d;
        Cleanup::cleanup(oldD);
    }

protected:
    T* d;

private:
    Q_DISABLE_COPY_MOVE(QScopedPointer)
};
```

`new T` 完成资源创建，包装器随后接管清理责任。默认清理策略对完整类型执行 `delete`。局部包装器结束生命周期时删除目标，成员包装器则跟随宿主销毁。

### 5.1 reset 与借用

```cpp
void reset(T* other = nullptr)
    noexcept(noexcept(Cleanup::cleanup(std::declval<T*>())))
{
    if (d == other)
        return;
    T* oldD = std::exchange(d, other);
    Cleanup::cleanup(oldD);
}
```

`reset()` 先接管新指针，再清理旧指针。`reset()` 无参数时清空，`reset(data())` 被相等检查拦住。`data()` 和 `get()` 只借用，旧目标被替换后借用地址失效。

复制和移动都被删除。旧的 `take()` 会交出所有权，从 Qt 6.1 起弃用，`swap()` 从 Qt 6.2 起弃用。这里的弃用针对这些成员接口，不能据此声称整个类已经弃用。

### 5.2 静态清理策略

| 策略 | 清理动作 |
| --- | --- |
| QScopedPointerDeleter<T> | delete |
| QScopedPointerArrayDeleter<T> | delete[] |
| QScopedPointerPodDeleter | free |
| QScopedPointerDeleteLater | 对非空 QObject 调用 deleteLater |

自定义策略提供 `static void cleanup(T*)`，并正确处理空指针。包装器没有保存每个实例的删除器对象。

```cpp
struct FileCleanup
{
    static void cleanup(std::FILE* file) noexcept
    {
        if (file)
            std::fclose(file);
    }
};

QScopedPointer<std::FILE, FileCleanup> file(std::tmpfile());
```

这个例子只演示自动关闭。如果关闭前需要确认文件内容写入成功，应另外设计可检查结果的操作，见第 11 节。

默认删除器用 `sizeof(T)` 要求清理处可见完整类型。PImpl 场景把宿主构造、析构等需要实例化清理逻辑的定义放到完整类型可见的 `.cpp` 中。项目的 `DocumentSession` 就采用这个安排。

## 6. std::unique_ptr 的源码实现

### 6.1 指针与删除器共同存储

libstdc++ 的核心关系为 `unique_ptr` → `__uniq_ptr_data` → `__uniq_ptr_impl`，最后保存一个 `tuple<pointer, D>`。

默认 `pointer` 为 `T*`，符合要求的删除器还可以提供自己的指针类型。`D` 可以携带每个资源的上下文，`get_deleter()` 访问它。空删除器可以通过当前 tuple 的空类型布局优化压缩存储。

析构的简化逻辑如下。

```cpp
~unique_ptr() noexcept
{
    auto& ptr = _M_t._M_ptr();
    if (ptr != nullptr)
        get_deleter()(std::move(ptr));
    ptr = pointer();
}
```

`default_delete<T>` 执行 `delete`，`default_delete<T[]>` 执行 `delete[]`。清理函数应不向外抛异常。

### 6.2 移动、release 与 reset

内部移动构造先移动 tuple，再将源指针清空。移动赋值的核心顺序是先取得源指针并清理目标旧资源，再接收删除器状态。

```cpp
reset(source.release());
get_deleter() = std::forward<D>(source.get_deleter());
```

这个顺序使目标旧资源由目标旧删除器清理，新资源以后由移入的删除器清理。删除器的构造和赋值能力决定相应移动操作是否可用。

| 操作 | 指针状态 | 清理责任 |
| --- | --- | --- |
| get() | 原样 | 原拥有者继续持有 |
| release() | 源变空，返回旧地址 | 接收方承担 |
| reset(newPointer) | 保存新地址 | 清理旧资源后持有新资源 |
| reset() | 变空 | 清理旧资源 |
| move | 源变空 | 目标接手 |

当前实现的 `reset()` 没有 QScopedPointer 那样的同地址检查。`p.reset(p.get())` 在默认删除器下会删除目标并留下失效地址。`release()` 交出的地址也应立即纳入可靠的所有权安排。

### 6.3 make_unique 与数组

普通对象版本本质上为下面的函数。

```cpp
return unique_ptr<T>(new T(std::forward<Args>(args)...));
```

`new` 表达式在 `T` 构造失败时回收其分配，成功后返回的智能指针承担责任。C++14 引入 `make_unique`，项目的 C++17 可以使用。`make_unique<T[]>(n)` 对应数组特化，提供 `operator[]` 并以 `delete[]` 清理。

### 6.4 与 QScopedPointer 对照

| 方面 | std::unique_ptr | QScopedPointer |
| --- | --- | --- |
| 清理策略 | 删除器类型 D 的可调用对象 | Cleanup 类型的静态 cleanup |
| 每实例删除器状态 | 支持 | 无直接存储位置 |
| 复制 | 删除 | 删除 |
| 移动 | 取决于删除器能力 | 删除 |
| 工厂返回与所有权交接 | 可移动返回和传递 | 固定拥有者，可用 reset 替换目标 |
| 借用接口 | get | get / data |
| 交出指针 | release | take 已弃用 |
| 同地址 reset | 默认删除器下不安全 | 当前实现直接返回 |
| 空目标析构 | 跳过删除器调用 | cleanup 会接收空指针 |

此前用项目工具链进行编译期检查，`unique_ptr<int>` 和 `QScopedPointer<int>` 均为 8 字节，保存一个指针状态的特定删除器让 `unique_ptr<int, D>` 变成 16 字节。这些是当前 x86-64 ABI 下的结果。

## 7. QSharedPointer 的源码实现

### 7.1 访问地址与控制块

实例包含访问地址 `value` 和控制块地址 `d`。当前 `value` 使用内部指针包装类型。复制不同基类视图时，多重继承可能要求调整访问地址，但各实例仍共享同一个控制块。

控制块基础类型 `ExternalRefCountData` 包含以下字段。

```cpp
QBasicAtomicInt weakref;
QBasicAtomicInt strongref;
DestroyerFn destroyer;
```

普通共享控制块首次创建时计数为 `(strongref=1, weakref=1)`。`strongref` 管理目标资源，`weakref` 管理控制块。操作完成后的稳定状态下，后者等于强句柄数加弱句柄数，其中可能包含 `QEnableSharedFromThis` 的内部弱句柄。

### 7.2 复制、移动与释放

复制会同时增加两种计数。

```cpp
void ref() const noexcept
{
    d->weakref.ref();
    d->strongref.ref();
}
```

移动转交 `value` 和 `d` 并清空源对象，不改变计数。析构调用 `deref()`。

```cpp
static void deref(Data* dd) noexcept
{
    if (!dd)
        return;

    if (!dd->strongref.deref())
        dd->destroy();

    if (!dd->weakref.deref())
        delete dd;
}
```

原子 `deref()` 在减到零时返回 false。让强计数从 1 变成 0 的那次调用执行删除器，随后再归还自身对控制块的持有。若对象析构同时销毁内部弱句柄，外层尚未归还的控制块引用保证这段清理期间控制块继续有效。

### 7.3 两种创建路径

`QSharedPointer<T>(new T)` 为既有对象创建独立控制块。默认删除策略保存原始传入类型 `X*`，最后执行 `delete ptr`。

`QSharedPointer<T>::create(args...)` 使用连续分配，将控制块和对象存储放在一块内存中，并通过 placement new 构造对象。最后一个强引用释放时调用 `T` 析构，最后一个弱引用释放时才归还整块分配。对象成员自行申请的资源随成员析构释放，继续保留的是这块合并分配。

`create()` 在控制块建好后先安装空操作删除器，再构造 `T`，成功后换成实际删除器。若此时 `T` 构造抛异常，局部 `result` 的析构释放控制块，并跳过对未完成对象的析构。

这条异常保护仅描述控制块已经成功建立后的 `T` 构造阶段。Qt 6.11.2 的裸指针控制块创建路径没有可见的分配失败回收裸指针分支。`create()` 的未初始化内部构造与分配前失败也不能套用上述解释。这些属于当前源码的异常边界分析，本文未进行内存分配失败注入，不把标准库的全部异常保证推定到 Qt 接口。

### 7.4 clear、reset 与自定义删除器

`clear()` 创建空临时对象并交换，临时对象析构归还旧引用。`reset(ptr)` 建立新所有权组再交换，旧引用由临时对象析构归还。

```cpp
void clear()
{
    QSharedPointer copy;
    swap(copy);
}
```

`p.reset(p.data())` 会新建另一控制块，应避免这样重新包装已有所有权地址。

自定义删除器位于控制块，最后一个强引用调用它。使用 `deleteLater` 删除器时，强引用归零表示删除器已被调用，实际 QObject 析构还需等待 Qt 的延迟删除机制。

## 8. std::shared_ptr 的源码实现

### 8.1 成员内部再次使用 RAII

libstdc++ 的 `shared_ptr` 使用 `__shared_ptr`，内部包含访问地址 `_M_ptr` 和 `__shared_count` 类型的 `_M_refcount`。

```text
shared_ptr 析构
    → 默认析构 __shared_ptr
    → 析构成员 __shared_count
    → 控制块 _M_release()
    → 必要时 _M_dispose()
    → 必要时 _M_destroy()
```

`__shared_count` 内部指向 `_Sp_counted_base`。它复制时增加强计数，析构时调用 `_M_release()`。因此外层析构可以默认生成，资源管理由成员组合完成。

控制块以虚函数区分两个阶段，`_M_dispose()` 释放目标资源，`_M_destroy()` 释放控制块。默认删除、自定义删除以及对象内嵌存储分别使用不同控制块派生类型。

### 8.2 libstdc++ 的计数含义

```cpp
_Atomic_word _M_use_count;  // 强句柄数
_Atomic_word _M_weak_count; // 弱句柄数 + 强引用组的内部持有
```

普通稳定状态下，若强计数大于零，整个强引用组为控制块保留一份内部引用。强指针复制通常只增加 `_M_use_count`。最后一次强释放先清理资源，再归还这一份内部持有。

假设目标没有额外内部弱句柄，稳定计数对比如下。

| 操作完成后 | libstdc++ (use, weak) | Qt (strongref, weakref) |
| --- | --- | --- |
| 第一个强指针 | (1, 1) | (1, 1) |
| 复制第二个强指针 | (2, 1) | (2, 2) |
| 创建一个弱指针 | (2, 2) | (2, 3) |
| 释放一个强指针 | (1, 2) | (1, 2) |
| 释放最后强指针 | (0, 1)，资源清理 | (0, 1)，资源清理 |
| 释放最后弱指针 | 控制块释放 | 控制块释放 |

当前 libstdc++ 还含有最后一个强引用且没有外部弱引用时的快速释放分支。比较原子计数更新次数时，应把平台、快路径、内存分配和实际负载一并考虑，不能从字段设计直接推出整体性能倍数。

### 8.3 构造失败与 make_shared

裸指针构造的控制块创建包在异常处理分支中。若控制块建立失败，调用 `delete p` 或自定义 `d(p)`，再传播异常。相应删除器必须满足接口的不抛异常等前置要求。

`make_shared` 使用 `_Sp_counted_ptr_inplace`，通过分配守卫先取得控制块与对象的连续存储，再构造对象。构造失败时守卫释放分配，成功后解除守卫并建立共享指针。

其连续分配行为与 Qt `create()` 具有相同的两阶段生命周期现象。强引用归零时析构对象，弱引用归零时回收合并存储。

### 8.4 别名构造与删除类型

标准库提供公开的别名构造，允许共享整个对象的所有权，同时访问其成员。

```cpp
struct Record { int status = 0; };

auto record = std::make_shared<Record>();
std::shared_ptr<int> status(record, &record->status);

record.reset();
*status = 42; // status 继续持有 Record 的所有权
```

Qt 同样分开保存地址与控制块，并在类型转换中复用控制块。当前公开接口没有对应的任意成员地址别名构造。

多态删除由最初建立所有权时保留的类型和删除器决定。

| 创建方式 | 默认清理所使用的类型 |
| --- | --- |
| shared_ptr<Base>(new Derived) | 构造模板保留 Derived* |
| QSharedPointer<Base>(new Derived) | 构造模板保留 Derived* |
| unique_ptr<Base> 从 unique_ptr<Derived> 转换 | 目标的 default_delete<Base> |
| QScopedPointer<Base>(new Derived) | QScopedPointerDeleter<Base> |

若先把 `new Derived` 存为 `Base*` 再建立共享所有权，模板只能看到 Base。通过普通 `delete Base*` 删除派生对象时应提供虚析构函数。

### 8.5 从独占转为共享

```cpp
auto unique = std::make_unique<Resource>();
std::shared_ptr<Resource> shared(std::move(unique));
```

标准库直接接收原指针和删除器。当前实现先分配控制块，再调用 `release()`，控制块分配失败时源 unique_ptr 继续持有资源。

## 9. 弱引用、共享所有权与并发

### 9.1 安全提升

`weak_ptr::lock()` 和 `QWeakPointer::toStrongRef()` 会尝试在强计数仍大于零时增加它。原子策略通过 CAS 把“检查仍然存活”和“取得一份强引用”合成一个竞争过程。

```text
提升先成功：强计数 1 → 2，另一方释放后还剩 1
释放先成功：强计数 1 → 0，提升失败，返回空指针
```

源弱指针持有控制块，因此提升期间可以安全访问计数。使用得到的强指针，目标就能活过本次访问。

```cpp
if (auto resource = weak.lock()) {
    resource->use();
}
```

已失效的 `std::weak_ptr` 直接构造 `std::shared_ptr` 会抛 `std::bad_weak_ptr`。调用 `lock()` 则返回空指针。Qt 从失效弱指针构造的路径返回空 `QSharedPointer`。

### 9.2 shared_from_this 与引用环

`std::enable_shared_from_this` 和 `QEnableSharedFromThis` 内部保存弱引用，首次建立共享管理时将其关联到已有控制块。随后获取自身共享引用时提升这个弱引用。

对象应先由对应共享指针管理，再调用这些接口。`std::shared_ptr<T>(this)` 或 `QSharedPointer<T>(this)` 会另建控制块，同一对象最终可能被删除多次。标准库在尚未建立关联时的 `shared_from_this()` 抛 `bad_weak_ptr`，Qt 对应路径得到空共享指针。

若 A 强持有 B，B 又强持有 A，外部引用消失后两者的强计数仍非零。将业务上只需观察的一条边设为弱引用，才能允许正常的最后一次强释放。回调捕获共享指针也会增加所有权，弱回调则可在执行时临时提升。

### 9.3 控制块、句柄变量与目标对象

不同智能指针实例可以在不同线程持有并释放同一控制块。多个线程并发修改同一个句柄变量，仍需同步。目标对象的成员并发访问也需要遵守其自身的同步约定。

项目使用 C++17，可以用标准库的 `atomic_load`、`atomic_store` 等共享指针函数处理同一个 std::shared_ptr 变量。`std::atomic<std::shared_ptr<T>>` 属于 C++20。Qt 的共享计数原子性也不会替同一个 `QSharedPointer` 变量的并发读写提供完整保护。

`use_count()` 是观察信息，不能作为排除其他线程访问的锁。Qt 没有公开同等的通用引用计数查询接口，业务代码不应依赖私有字段。

## 10. Qt 的延迟销毁、连接和隐式共享

### 10.1 deleteLater 与异步生命周期

`deleteLater()` 安排延迟删除。实际析构通常在适当的 DeferredDelete 事件处理阶段发生。主循环开始前安排的删除可在循环开始后处理，主循环已停止后不能依赖它继续处理。线程结束还有专门的延迟删除清理规则，嵌套事件循环也有层级约束。

共享指针采用 `deleteLater` 删除器时，强计数归零后弱引用提升已经失败，但 QObject 可能仍待删除。`QPointer` 可以继续观察到其实际销毁，这是共享所有权结束与对象实际生命周期结束的区别。

`QPointer` 不承担删除责任，也不延长寿命。判空不能充当跨线程生命周期锁。跟踪派生 QObject 时，非空也不能保证其所有派生部分仍完整，销毁过程本身有多个阶段。

对于已迁移到工作线程的 worker，可使用以下官方支持的安排，保留默认 AutoConnection。

```cpp
connect(thread, &QThread::finished,
        worker, &QObject::deleteLater);
```

正常结束时，finished 从工作线程发出，worker 也属于该线程，会直接调用 deleteLater 并进入结束阶段的延迟删除处理。强制改成 QueuedConnection 会先投递普通元调用事件，其执行时机需要重新论证。

普通 `QThread` 对象的析构不会自动完成任意任务的停止和等待。宿主应实现停止协议，必要时调用 `quit()` 与 `wait()`。`quit()` 请求事件循环退出，无法打断已经执行中的任意长函数。`QThread::create()` 返回对象从 Qt 6.3 起有特殊析构行为，应结合具体创建方式判断。

异步资源还需要足够长的拥有者寿命。局部 `QTimer` 在启动函数返回时就会析构，通常需要由窗口、控制器或任务对象持有到异步操作结束。

### 10.2 连接与作用域守卫

`QMetaObject::Connection` 是连接句柄，句柄析构不会自动断开连接。需要作用域连接时，可用作用域守卫调用 disconnect。

```cpp
auto connection = QObject::connect(sender, &Sender::changed,
                                   receiver, &Receiver::refresh);
auto cleanup = qScopeGuard([&] {
    QObject::disconnect(connection);
});
```

守卫比连接句柄后构造，因此先析构，其引用仍有效。lambda 连接提供 QObject 上下文可以关联连接与上下文的生命周期。捕获的其他裸指针和局部引用仍需要独立保证有效。

`QScopeGuard` 的清理函数应不抛异常。可以用 `dismiss()` 解除执行责任。

### 10.3 临时状态恢复

`QSignalBlocker` 在构造时记录原状态并屏蔽信号，析构恢复进入前的状态。若原来已经屏蔽，结束后仍保持屏蔽。目标 QObject 应在守卫使用期间保持有效，Qt 6.7 起还可用 `dismiss()` 解除关联。

`QScopedValueRollback<T>` 保存变量原值，并在析构时恢复，适合重入标志。

```cpp
void Controller::refresh()
{
    if (refreshing_)
        return;
    QScopedValueRollback<bool> rollback(refreshing_, true);
    updateView();
}
```

### 10.4 值类型与隐式共享

`QString`、`QByteArray` 和许多 Qt 容器通过引用计数管理内部数据。复制时可共用数据，修改时根据需要分离。外部表现为独立值，内部数据由各值对象共同管理。

```cpp
QString first = QStringLiteral("hello");
QString second = first;
second[0] = QLatin1Char('H');
// first 为 hello，second 为 Hello
```

`QSharedPointer<T>` 的各句柄访问同一个 T，修改目标不会自动执行值类型的写时复制。容器管理的也是元素自身，`QList<QObject*>` 的销毁不会因此删除各指针的目标。

## 11. 析构异常、noexcept 与显式提交

### 11.1 两条独立的终止规则

第一条规则是异常逃出 `noexcept` 函数会调用 `std::terminate()`，正常退出时也适用。析构函数没有显式异常规格时，通常隐式为 noexcept(true)，具体取决于成员和基类的析构规格。函数体调用可能抛异常的操作，不会自动改变这个默认规格。

第二条规则是栈展开期间，为清理局部对象或临时对象而调用的析构函数，如果以异常退出，会调用 `std::terminate()`。即使声明 `noexcept(false)` 也仍然适用。

```cpp
struct FileGuard
{
    ~FileGuard() noexcept(false)
    {
        throw std::runtime_error("close failed");
    }
};

void save()
{
    FileGuard guard;
    throw std::runtime_error("write failed");
}

void caller()
{
    try {
        save();
    } catch (const std::exception& error) {
        report(error.what()); // 本例不会到达这里
    }
}
```

传播 write failed 时先析构 guard，close failed 又逃出析构，运行时立即调用 terminate。若删掉 save 中的 throw，声明为 noexcept(false) 的析构异常可以在正常退出时传播给外层 catch。再把析构改成 noexcept，则会触发第一条规则。

| 析构场景 | 异常规格 | 异常逃出后的结果 |
| --- | --- | --- |
| 正常退出 | noexcept(true) | terminate |
| 正常退出 | noexcept(false) | 可继续传播，寻找处理器 |
| 异常展开清理 | noexcept(true) | terminate |
| 异常展开清理 | noexcept(false) | terminate |

这两条规则针对异常逃出相关边界。析构内部可以捕获并处理清理过程中产生的异常，然后正常返回，原来的异常就能继续传播。清理日志、回调和错误记录本身也应遵守不向外抛异常的约定。

显式写 noexcept 是异常契约，内部仍需正确实现清理。终止后不能依赖外层 catch 或后续析构继续执行。

### 11.2 自动清理与成功报告

文件写入成功后，刷新、关闭或提交仍可能失败。调用方得知失败后，可能需要保留未保存状态、换路径或重试。因此这些结果应通过对象仍然活着时的显式操作报告。

析构函数不能返回成功标志，而且常常执行在处理另一个错误的途中。可检查的 `commit()`、`close()`、`finish()` 等接口提供确定的调用点。它们可以返回 bool、错误码、结果对象，或按接口契约抛异常。最终析构承担剩余资源收尾。

默认临时文件模式下，Qt 的 QSaveFile 体现了这个设计。

```cpp
[[nodiscard]] bool saveConfig(const QString& path,
                              const QByteArray& bytes,
                              QString& error)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        error = file.errorString();
        return false;
    }
    if (file.write(bytes) != bytes.size()) {
        error = file.errorString();
        return false;
    }
    if (!file.commit()) {
        error = file.errorString();
        return false;
    }
    error.clear();
    return true;
}
```

提前返回时，析构负责关闭并尝试移除未提交临时文件。commit 检查前序错误并尝试完成最终保存，结果返回给调用方。启用 direct write fallback 会改变失败时保留原文件的保证，不能将临时文件模式的回滚语义扩大到该模式。

这里的成功含义仍以 API 契约为准。不能把 commit 成功任意扩大成所有硬件故障下的绝对持久性保证。例如本机 QSaveFile 的 syncToDisk 调用对不支持同步等错误采取忽略策略。

### 11.3 智能指针删除器与失败后的状态

unique_ptr、shared_ptr 和 Qt 指针的析构或引用释放路径都依赖不向外抛异常的清理。自定义删除器不能把析构当成可任意传播错误的普通调用。

显式关闭接口还需要说明失败后的句柄状态。有的 API 即使报告失败，也已经消费或释放了句柄，不能看到失败就重复关闭。自动兜底清理应结合具体 API，避免同一资源重复释放。

## 12. 选型与代码审查

| 使用情形 | 对应机制 | 需要明确的条件 |
| --- | --- | --- |
| 局部值和容器数据 | 直接值成员、标准或 Qt 容器 | 元素自身是否拥有其目标 |
| 工厂返回、解析器转交、容器独占持有 | unique_ptr | 删除器与移动能力 |
| 固定宿主的私有实现、局部辅助对象 | QScopedPointer | 完整类型与静态清理策略 |
| 多个客户确实共同拥有 | shared_ptr / QSharedPointer | 共用控制块、最后引用、引用环 |
| 观察共享对象 | weak_ptr / QWeakPointer | 使用前提升并保存强引用 |
| QObject 层级 | parent / children | 树根寿命、父子线程归属 |
| 观察 QObject | QPointer | 目标不因观察而延寿 |
| 临界区 | QMutexLocker、标准锁守卫 | 同线程解锁、互斥量寿命 |
| 临时信号或变量状态 | QSignalBlocker、QScopedValueRollback | 目标寿命和原状态恢复 |
| 退出执行指定清理 | QScopeGuard | 捕获对象有效、清理不抛异常 |
| 需要报告保存结果 | 显式 commit 加析构清理 | 失败状态与后续恢复 |

阅读一段资源管理代码时，可以依次确认以下事项。

1. 资源当前由谁拥有，裸地址是拥有还是借用。
2. 资源取得后是否立即进入可靠管理，构造失败由谁清理。
3. 所有权通过复制、移动、回调捕获和容器替换如何变化。
4. 清理与实际析构是否同时发生，在哪个线程执行。
5. 清理 API 与资源取得方式是否配对，删除类型是否正确。
6. 析构期间的失败如何收尾，需要调用方知道的结果在哪个显式接口报告。

## 13. 项目示例与源码索引

### 13.1 项目内学习材料

- [学习路线](README.md)
- [unique_ptr 实验](01-unique.md) 与 [场景实现](../src/demos/01_unique/uniquedemos.cpp)
- [解析器所有权设计](03-parser-ownership.md)
- [QScopedPointer 实验](02-scoped.md) 与 [成员、PImpl 和静态策略实现](../src/demos/02_scoped/scopeddemos.cpp)
- [shared_ptr 实验](04-shared.md) 与 [场景实现](../src/demos/03_shared/shareddemos.cpp)
- [QSharedPointer 实验](05-qshared.md) 与 [场景实现](../src/demos/04_qshared/qshareddemos.cpp)
- [弱引用实验](06-weak.md)
- [QObject 与延迟删除实验](07-deferred.md)
- [隐式共享实验](08-implicit.md)

### 13.2 本机源码位置

Qt 源码根目录为 `D:/Qt/6.11.2/Src/qtbase/src/corelib`，标准库头文件根目录为 `D:/Qt/Tools/mingw1310_64/lib/gcc/x86_64-w64-mingw32/13.1.0/include/c++`。以下行号对应本文核对的本机版本。

| 主题 | 根目录下的文件 | 起始行 |
| --- | --- | --- |
| QMutexLocker | Qt 的 thread/qmutex.h | 241 |
| 移动赋值宏 | Qt 的 global/qtclasshelpermacros.h | 74 |
| QScopedPointer | Qt 的 tools/qscopedpointer.h | 70 |
| Qt 控制块 | Qt 的 tools/qsharedpointer_impl.h | 109 |
| QSharedPointer 创建 | Qt 的 tools/qsharedpointer_impl.h | 433 |
| QSharedPointer 引用释放 | Qt 的 tools/qsharedpointer_impl.h | 508 |
| QSharedPointer 弱提升 | Qt 的 tools/qsharedpointer_impl.h | 557 |
| Qt 内部设计说明 | Qt 的 tools/qsharedpointer.cpp | 113 |
| QSaveFile 析构和提交 | Qt 的 io/qsavefile.cpp | 105、294 |
| unique_ptr 内部存储与移动 | 标准库的 bits/unique_ptr.h | 148 |
| unique_ptr 析构 | 标准库的 bits/unique_ptr.h | 398 |
| libstdc++ 控制块 | 标准库的 bits/shared_ptr_base.h | 124 |
| libstdc++ 弱提升 | 标准库的 bits/shared_ptr_base.h | 266 |
| libstdc++ 连续分配控制块 | 标准库的 bits/shared_ptr_base.h | 580 |
| libstdc++ 构造异常清理 | 标准库的 bits/shared_ptr_base.h | 911 |
| libstdc++ 引用管理成员 | 标准库的 bits/shared_ptr_base.h | 1068 |
| libstdc++ 别名构造和移动 | 标准库的 bits/shared_ptr_base.h | 1505 |

### 13.3 官方资料

- [C++ Core Guidelines R.1：RAII 资源管理](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines#Rr-raii)
- [C++ 标准草案：栈展开与构造失败](https://eel.is/c++draft/except.ctor)
- [C++ 标准草案：异常规格](https://eel.is/c++draft/except.spec)
- [C++ 标准草案：terminate 条件](https://eel.is/c++draft/except.terminate)
- [C++ 标准草案：unique_ptr](https://eel.is/c++draft/unique.ptr)
- [C++ 标准草案：shared_ptr 构造](https://eel.is/c++draft/util.smartptr.shared.const)
- [C++ 标准草案：共享指针原子操作](https://eel.is/c++draft/util.smartptr.atomic)
- [Qt 对象树与所有权](https://doc.qt.io/qt-6/objecttrees.html)
- [Qt QMutexLocker](https://doc.qt.io/qt-6/qmutexlocker.html)
- [Qt QScopedPointer](https://doc.qt.io/qt-6/qscopedpointer.html)
- [Qt QScopedPointer 已弃用成员](https://doc.qt.io/qt-6/qscopedpointer-obsolete.html)
- [Qt QSharedPointer](https://doc.qt.io/qt-6/qsharedpointer.html)
- [Qt QWeakPointer](https://doc.qt.io/qt-6/qweakpointer.html)
- [Qt QObject::deleteLater](https://doc.qt.io/qt-6/qobject.html#deleteLater)
- [Qt QThread::finished](https://doc.qt.io/qt-6/qthread.html#finished)
- [Qt QSaveFile](https://doc.qt.io/qt-6/qsavefile.html)
- [Qt QMetaObject::Connection](https://doc.qt.io/qt-6/qmetaobject-connection.html)
- [Qt QScopeGuard](https://doc.qt.io/qt-6/qscopeguard.html)
- [Qt QSignalBlocker](https://doc.qt.io/qt-6/qsignalblocker.html)
- [Qt 隐式共享](https://doc.qt.io/qt-6/implicit-sharing.html)

标准草案与 Qt 在线文档会随时间更新。复现本文的具体实现结论时，以对应版本的本机源码或版本标签为准。
