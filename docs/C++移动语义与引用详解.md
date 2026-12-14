# C++ 值类别、引用与拷贝移动语义详解

整理日期：2026 年 12 月 11 日。

本文围绕一个问题展开：**一个表达式如何选择拷贝或移动操作，而这些操作又如何管理对象及其资源？** 重点覆盖 `std::move`、`std::move_if_noexcept`、左值与右值、左值引用与右值引用、构造与赋值、异常安全和常见陷阱。

示例以 **C++17** 为主要基线。右值引用、移动语义、`std::move` 和 `std::move_if_noexcept` 从 C++11 起提供；`std::exchange`、`std::make_unique` 从 C++14 起提供；`if constexpr`、类型特征的 `_v` 简写和本文所述的纯右值直接构造规则使用 C++17。涉及 C++23 的返回规则单独标注。

代码块按上下文阅读；带 `main` 的“完整示例”可以单独编译。标注“错误”“悬空”或“未定义行为”的片段用于说明规则，不应作为正常代码运行。

## 内容导航

1. [概念全景：对象、表达式、引用与资源](#concepts)
2. [左值、纯右值、将亡值](#categories)
3. [左值引用、右值引用与生命周期](#references)
4. [std::move 的本质和使用方法](#move)
5. [拷贝与移动：构造和赋值](#operations)
6. [资源管理与完整 Buffer 示例](#resources)
7. [noexcept 与异常安全](#exceptions)
8. [std::move_if_noexcept 的选择规则](#move-if-noexcept)
9. [std::forward 与转发引用](#forwarding)
10. [特殊成员函数、五法则与零法则](#special-members)
11. [返回值、复制消除与隐式移动](#returns)
12. [容器、智能指针和实际接口设计](#practice)
13. [常见陷阱逐项排查](#pitfalls)
14. [使用决策与面试速查](#checklist)
15. [验证记录与参考资料](#verification)

<a id="concepts"></a>
## 1. 概念全景：对象、表达式、引用与资源

先看这段代码：

```cpp
#include <string>
#include <utility>

std::string source = "hello";
std::string target = std::move(source);
```

这里至少涉及四个不同层次：

| 层次 | 本例中的含义 |
|---|---|
| 对象 | `source`、`target` 是两个不同的字符串对象 |
| 表达式的值类别 | `source` 是左值表达式，`std::move(source)` 是将亡值表达式 |
| 引用与参数绑定 | 将亡值可以绑定到适当的右值引用参数 |
| 构造函数的实现 | 最终选中的构造函数决定如何得到内容、是否接管资源 |

**对象的类型、表达式的值类别、参数的引用类型、资源的所有权，是四个相关但不同的概念。**

移动语义不是将整个对象搬到另一个地址，也不是自动结束源对象的生命周期。它提供了一种机会：当允许改变源对象的状态时，目标可以复用源对象的资源，减少不必要的复制。

例如，一个字符串对象可以管理一块动态内存；对象本身与它管理的内存不是同一个东西。转移动态内存的管理权，不要求改变源对象本身的地址。

“所有权”通常包含释放资源的责任。标准库智能指针明确表达所有权，裸指针的类型本身却不告诉编译器它是拥有资源还是仅观察资源。

<a id="categories"></a>
## 2. 左值、纯右值、将亡值

### 2.1 值类别是表达式的属性

现代 C++ 将表达式的主要值类别分为：

- **左值（lvalue）**：表示对象或函数的身份，且不属于将亡值。
- **将亡值（xvalue）**：同样表示对象身份，常用于允许复用其资源。
- **纯右值（prvalue）**：用于计算值或初始化对象等。

它们又组成两个集合：

```text
glvalue（泛左值）= lvalue + xvalue
rvalue （右值）  = prvalue + xvalue
```

因此，不能把“右值”完全等同于“临时对象”。右值包括纯右值和将亡值；将亡值可以直接指向一个仍然存活的具名对象。

| 表达式 | 值类别 | 说明 |
|---|---|---|
| `x`，其中 `x` 是普通变量 | 左值 | 表示已有对象 |
| `*p` | 左值 | 表示指针所指对象 |
| `42` | 纯右值 | 整数字面量 |
| `x + 1`，其中 `x` 是整数 | 纯右值 | 计算结果 |
| `std::string("abc")` | 纯右值 | 初始化字符串结果对象 |
| `std::move(s)`，其中 `s` 是字符串 | 将亡值 | 仍表示原来的 `s` |
| `"abc"` | 左值 | 字符串字面量是数组，不是普通的指针纯右值 |
| `ref`，即使命名变量 `ref` 的声明类型为 `T&&` | 左值 | 一般表达式中的规则；返回语句的特殊情况见第 11 节 |

“能放在等号左边就是左值”不是定义。例如，`const` 对象的表达式是左值，但不能对其赋值。某些类类型的临时对象也可以调用赋值运算符。

“能取地址就是左值”也只是一种不可靠的口诀；例如位域表达式可以是左值，但不能直接取其地址。

### 2.2 将亡值不意味着马上析构

```cpp
std::string s = "hello";

std::move(s);  // 仅产生将亡值表达式，不移动资源，也不销毁 s

// s 仍然存在，内容仍是 "hello"
```

“将亡”是值类别的术语，不是运行期的倒计时。一个对象什么时候销毁，仍取决于其存储期、作用域和所有者的行为。

### 2.3 C++17 的纯右值不应理解成“总要先生成一个临时对象”

```cpp
std::string s = std::string("hello");
```

在 C++17 中，这类同类型纯右值初始化直接构造目标对象，不要求先创建一个独立字符串再移动进 `s`。

当需要把类纯右值绑定到引用等场景时，会发生临时量实质化，形成相应的临时对象。因此，应区分“表达式是纯右值”和“必须存在一个单独的中间临时对象”。

### 2.4 用 decltype 观察类型与值类别

```cpp
#include <string>
#include <type_traits>
#include <utility>

int main()
{
    std::string s = "hello";
    std::string&& rr = std::move(s);

    static_assert(std::is_same_v<decltype(s), std::string>);
    static_assert(std::is_same_v<decltype((s)), std::string&>);

    static_assert(std::is_same_v<decltype(rr), std::string&&>);
    static_assert(std::is_same_v<decltype((rr)), std::string&>);

    static_assert(
        std::is_same_v<decltype(std::move(s)), std::string&&>
    );
}
```

`decltype(s)` 对未加括号的名字采用特殊规则，得到声明类型。`decltype((s))` 则根据表达式的值类别判断：左值得到 `T&`，将亡值得到 `T&&`，纯右值得到 `T`。

这也是为什么 `decltype(rr)` 和 `decltype((rr))` 可以不同。

<a id="references"></a>
## 3. 左值引用、右值引用与生命周期

### 3.1 引用是别名，不是独立拥有资源的对象

```cpp
int x = 10;
int& r = x;

r = 20;  // 修改 x，x 变为 20
```

引用初始化后不能改为绑定另一个对象：

```cpp
int x = 10;
int y = 30;
int& r = x;

r = y;  // 把 y 的值赋给 x，不是让 r 改为引用 y
```

右值引用也一样：

```cpp
std::string a = "A";
std::string b = "B";

std::string&& ref = std::move(a);
ref = std::move(b);  // 给 a 移动赋值；ref 仍引用 a
```

### 3.2 常见绑定规则

下表假定是同类型对象，不考虑继承、用户定义转换和模板转发等扩展情况：

| 引用类型 | 非 const 左值 | const 左值 | 非 const 右值 |
|---|---|---|---|
| `T&` | 可以 | 不可以 | 不可以 |
| `const T&` | 可以 | 可以 | 可以 |
| `T&&` | 不可以 | 不可以 | 可以 |
| `const T&&` | 不可以 | 不可以 | 可以 |

`const T&&` 还可以绑定适当的 `const` 右值，但通常不适合作为消耗资源的接口：`const` 限制了修改源对象的能力。

```cpp
int x = 1;

int& a = x;
// int& b = 2;       // 错误：非 const 左值引用不能这样绑定右值

const int& c = 2;    // 可以
int&& d = 2;         // 可以
// int&& e = x;      // 错误：x 是左值

int&& f = std::move(x);  // 可以，但没有转移资源，也没有清空 x
```

### 3.3 命名的右值引用参数仍是左值表达式

```cpp
void consume(std::string&& text)
{
    std::string a = text;             // 复制构造
    std::string b = std::move(text);  // 移动构造
}
```

`text` 的声明类型是 `std::string&&`，但表达式 `text` 是左值。若要继续允许移动，需要显式转换。

这也使函数能自行决定何时消耗参数，而不是每次使用参数名字都自动消耗它。

### 3.4 引用绑定本身不会执行移动构造

```cpp
std::string s = "hello";
std::string&& ref = std::move(s);

// 没有创建第二个字符串对象。
// ref 与 s 表示同一个对象，s 的内容仍然是 "hello"。
```

同理，仅将对象绑定到函数的 `T&&` 参数，也不代表函数已经接管其资源。必须查看函数体是否执行移动或其他修改。

### 3.5 生命周期延长有边界

直接将临时对象绑定到合适的局部引用，可能延长该临时对象的生命周期：

```cpp
const std::string& a = std::string("hello");
std::string&& b = std::string("world");
// 这两个临时对象的生命周期分别延长到 a、b 的生命周期结束。
```

但引用并不会普遍延长它所引用对象的生命周期，也不能通过函数返回引用来“接力延长”。

```cpp
std::string&& bad()
{
    std::string local = "hello";
    return std::move(local);  // 返回悬空引用；local 在函数结束时销毁
}
```

下面也是危险写法：

```cpp
auto&& dangling = std::move(std::string("hello"));
// 临时字符串在本行分号处销毁，dangling 随后悬空。
```

`std::move` 返回的是函数调用产生的引用，这种绑定不会把该临时字符串延长到 `dangling` 的整个生命周期。`std::move` 不具有延长生命周期的特殊能力。

<a id="move"></a>
## 4. std::move 的本质和使用方法

### 4.1 它是表达式转换工具

`std::move` 定义在 `<utility>` 中。下面是便于理解的实现形式，使用了 C++14 的 `remove_reference_t`：

```cpp
#include <type_traits>

template<class T>
constexpr std::remove_reference_t<T>&& my_move(T&& value) noexcept
{
    using U = std::remove_reference_t<T>;
    return static_cast<U&&>(value);
}
```

`std::move` 自身：

- 不分配内存。
- 不复制或转移资源。
- 不清空源对象。
- 不调用移动构造或移动赋值。
- 不改变源对象的生命周期。

对于普通对象，它返回指向原对象的右值引用，使调用表达式成为将亡值，从而影响后续重载选择。[标准草案：移动辅助函数](https://eel.is/c++draft/forward)

### 4.2 常见调用方式

```cpp
std::string source = "hello";
std::string a = std::move(source);  // 构造新对象

source = "world";
a = std::move(source);             // 给已有对象赋值
```

在这两种情况下，实际行为由 `std::string` 相应的构造函数或赋值函数实现。

使用 `std::move` 的合理前提是：**调用者愿意接受源对象当前的状态被消耗或改变。** 这不等于断言源对象一定会改变，也不等于保证其一定失去所有权。

### 4.3 std::move 保留 const

```cpp
const std::string source = "hello";
std::string target = std::move(source);  // 通常调用复制构造
```

`std::move(source)` 的类型为 `const std::string&&`。常见的移动构造参数 `std::string&&` 无法绑定到这个 `const` 对象，而复制构造的 `const std::string&` 可以。

不要为了强行移动而对一个实际为 `const` 的对象使用 `const_cast` 后修改它；修改真正的 `const` 对象会产生未定义行为。

### 4.4 允许移动不代表一定转移所有权

```cpp
struct Number
{
    int value;
};

Number a{42};
Number b = std::move(a);

// a.value 和 b.value 都是 42。
```

这里调用隐式移动构造，但整数成员的处理与复制相同。源对象不会自动清零。

对于短字符串，一些实现把字符存放在字符串对象内部，移动时可能复制这些内部字符。对于拥有堆内存的对象，则可能只转交指针和长度。

是否转移资源、源对象最终是什么状态，都要查看类型约定，而不能只看调用处是否写了 `std::move`。

<a id="operations"></a>
## 5. 拷贝与移动：构造和赋值

本文中的“拷贝”和“复制”表示同一个概念。

### 5.1 四种特殊成员操作

```cpp
class T
{
public:
    T(const T&);                 // 拷贝构造
    T(T&&) noexcept;             // 移动构造

    T& operator=(const T&);      // 拷贝赋值
    T& operator=(T&&) noexcept;  // 移动赋值
};
```

这是最常见的声明形式，并非语言允许的全部形式。`noexcept` 必须根据实际操作是否可能抛异常决定。

| 代码 | 操作 | 目标是否已存在 |
|---|---|---|
| `T b = a;` | 拷贝构造 | 否 |
| `T b(a);` | 拷贝构造 | 否 |
| `T b = std::move(a);` | 通常移动构造 | 否 |
| `b = a;` | 拷贝赋值 | 是 |
| `b = std::move(a);` | 通常移动赋值 | 是 |

**有等号不代表是赋值。** 声明中的 `T b = a;` 属于初始化。

### 5.2 拷贝和移动的语义

正常的拷贝操作使目标得到源对象的相应值，通常保留源对象原值。它不一定意味着深拷贝：

- `std::string`、`std::vector` 提供可独立修改的值。
- `std::shared_ptr` 拷贝的是共享所有权，不复制被管理对象。
- 裸指针拷贝的是地址，不自动复制所指对象。

正常的移动操作允许改变源对象，可能复用资源，从而减少复制。但它不保证“偷指针”、不保证清空源、不保证一定比复制快。

### 5.3 赋值必须处理目标旧状态

```text
初始状态：
source → 资源 A
target → 资源 B

典型的独占资源移动赋值后：
source → 空状态
target → 资源 A
资源 B 被妥善释放
```

实际实现也可能复用目标空间，或采用交换等策略。不能要求所有移动赋值都严格按照“释放，再置空源”的顺序实现。

构造阶段是在初始化目标对象；赋值阶段的目标已经拥有状态，必须避免旧资源泄漏、重复释放和不一致状态。

### 5.4 完整示例：观察重载选择

```cpp
#include <cstdio>
#include <utility>

struct Trace
{
    Trace() = default;

    Trace(const Trace&) { std::puts("copy construct"); }
    Trace(Trace&&) noexcept { std::puts("move construct"); }

    Trace& operator=(const Trace&)
    {
        std::puts("copy assign");
        return *this;
    }

    Trace& operator=(Trace&&) noexcept
    {
        std::puts("move assign");
        return *this;
    }
};

int main()
{
    Trace a;
    Trace b = a;
    Trace c = std::move(a);

    b = c;
    b = std::move(c);
}
```

预期输出：

```text
copy construct
move construct
copy assign
move assign
```

赋值通常返回 `*this` 的左值引用，以支持链式赋值：

```cpp
a = b = std::move(c);
```

若使用上述典型签名，先对 `b` 移动赋值；内层表达式返回 `b` 的左值引用，随后对 `a` 拷贝赋值。一个 `std::move` 不会让整条赋值链都移动。


<a id="resources"></a>
## 6. 资源管理与完整 Buffer 示例

### 6.1 对象有效不等于仍然保留原值

标准库类型除非另有规定，移动后的源对象通常处于**有效但未指定的状态**：

- 对象仍然可以正常析构。
- 可以重新赋值。
- 可以执行满足前置条件的操作。
- 不能依赖它保存原值，也不能统一假设它为空。

```cpp
std::string a = "hello";
std::string b = std::move(a);

bool empty = a.empty();  // 可以查询
a = "new value";        // 可以重新赋值
a.clear();              // 可以清空
```

如果要调用 `front()`，就需要满足非空的前置条件：

```cpp
if (!a.empty()) {
    char first = a.front();
}
```

“有效但未指定”不是“使用一次就是未定义行为”。是否有效，要结合具体操作的前置条件判断。

对两个不同的 `unique_ptr` 进行正常移动后，源指针为空，这是该类型更明确的保证。自定义类型则必须通过自身实现和接口文档建立移动后状态约定。[标准草案：标准库对象移动后的状态](https://eel.is/c++draft/lib.types.movedfrom)

### 6.2 完整示例：拥有独占数组的 Buffer

下面使用 `int` 数组展示所有权处理。之所以选 `int`，是因为复制整数不会抛异常，可以把注意力放在内存分配和所有权上。

类的不变式是：

- 空对象：`size_ == 0` 且 `data_ == nullptr`。
- 非空对象：`data_` 指向本对象独占的、包含 `size_` 个整数的数组。
- 正常移动到另一个对象后，源对象变为空。
- 自拷贝和自移动赋值保持原值。

```cpp
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <initializer_list>
#include <utility>

class Buffer
{
public:
    Buffer() noexcept = default;

    explicit Buffer(std::size_t size)
        : size_(size),
          data_(size ? new int[size]{} : nullptr)
    {
    }

    Buffer(std::initializer_list<int> values)
        : Buffer(values.size())
    {
        if (size_ != 0) {
            std::copy(values.begin(), values.end(), data_);
        }
    }

    ~Buffer()
    {
        delete[] data_;
    }

    Buffer(const Buffer& other)
        : Buffer(other.size_)
    {
        if (size_ != 0) {
            std::copy_n(other.data_, size_, data_);
        }
    }

    Buffer(Buffer&& other) noexcept
        : size_(std::exchange(other.size_, 0)),
          data_(std::exchange(other.data_, nullptr))
    {
    }

    Buffer& operator=(const Buffer& other)
    {
        if (this == &other) {
            return *this;
        }

        // 先准备新资源；分配失败不会改变当前对象。
        int* newData =
            other.size_ ? new int[other.size_] : nullptr;

        // int 的复制不会抛异常。
        if (other.size_ != 0) {
            std::copy_n(other.data_, other.size_, newData);
        }

        // 准备完成后提交新状态。
        delete[] data_;
        data_ = newData;
        size_ = other.size_;

        return *this;
    }

    Buffer& operator=(Buffer&& other) noexcept
    {
        if (this == &other) {
            return *this;
        }

        delete[] data_;
        data_ = std::exchange(other.data_, nullptr);
        size_ = std::exchange(other.size_, 0);

        return *this;
    }

    std::size_t size() const noexcept { return size_; }
    bool empty() const noexcept { return size_ == 0; }

    const int* data() const noexcept { return data_; }

    int& operator[](std::size_t index) noexcept
    {
        assert(index < size_);
        return data_[index];
    }

    const int& operator[](std::size_t index) const noexcept
    {
        assert(index < size_);
        return data_[index];
    }

private:
    std::size_t size_ = 0;
    int* data_ = nullptr;
};

int main()
{
    Buffer a{1, 2, 3};
    Buffer b{9};

    b = a;
    b[0] = 100;
    assert(a[0] == 1);            // 拷贝后的资源彼此独立

    const int* original = a.data();
    Buffer c = std::move(a);
    assert(a.empty());
    assert(c.data() == original); // 此实现确实转交了指针

    b = std::move(c);
    assert(c.empty());
    assert(b.data() == original);

    b = b;
    assert(b[0] == 1);

    b = std::move(b);
    assert(b[0] == 1);            // 本类明确支持自移动并保留值

    Buffer copiedEmpty(a);       // 复制移动后的空对象
    assert(copiedEmpty.empty());

    a = b;                       // 移动后的对象可以重新赋值
    assert(a.size() == 3);
    assert(a.data() != b.data());
}
```

`std::exchange(other.data_, nullptr)` 的作用是：返回原指针，同时把源指针设置为 `nullptr`。资源转移是这些操作实现的，不是由 `std::move` 自动完成。

`delete[] nullptr` 是安全操作。对于空缓冲区，示例也避免了无意义的复制和对空指针构造范围端点。

`operator[]` 的合法下标是调用前置条件。关闭断言不会自动增加越界检查，因此不能对空对象执行 `buffer[0]`。

### 6.3 为什么不能默认移动拥有资源的裸指针

```cpp
struct BadOwner
{
    int* p = nullptr;

    ~BadOwner() { delete p; }

    BadOwner(BadOwner&&) = default;  // 对“独占拥有 p”的设计来说有问题
};
```

默认移动对裸指针成员进行的只是地址值赋值，不会清空源指针。两个对象最终可能保存同一个地址，并在析构时重复释放。

同理，默认复制也不会自动执行深拷贝。编译器不知道一个裸指针成员是否代表所有权。

### 6.4 更通用的异常安全：RAII 与 copy-and-swap

前面的复制赋值依赖“整数复制不抛异常”。如果改成泛型元素 `T`，元素复制可能在中途抛异常，就需要让临时资源受 RAII 管理，不能把未完成的缓冲区留给裸指针。

另一种常见写法是先通过复制构造创建临时副本，再交换状态：

```cpp
// 放在具备正确复制构造的类中：
T& operator=(const T& other)
{
    T temporary(other);  // 若失败，*this 保持原状态
    swap(temporary);     // 必须具备适当的不抛异常保证
    return *this;
}
// temporary 析构时释放目标原来的资源。
```

这种方法称为 copy-and-swap，容易建立强异常保证，但可能不能复用目标原有容量，性能需结合场景评估。

也可以采用按值参数的 `operator=(T other)`，但不要未经设计再同时添加一个同样适用的 `operator=(T&&)`：按值和右值引用重载可能产生歧义。

### 6.5 生产代码优先使用零法则

如果业务只是需要一段整数序列，通常直接使用：

```cpp
#include <vector>

struct Buffer
{
    std::vector<int> data;
};
```

成员自己管理内存，外层类通常无需手写析构、拷贝和移动函数。

但零法则也要考虑类的不变式。例如独立保存的 `size_` 必须始终与智能指针匹配时，默认移动只移动指针、复制整数，可能让源对象中的两者不再一致。资源成员能自动释放，并不意味着整个类的所有逻辑约束都会自动正确。

<a id="exceptions"></a>
## 7. noexcept 与异常安全

### 7.1 noexcept 是异常传播承诺

```cpp
T(T&&) noexcept;
T& operator=(T&&) noexcept;
```

`noexcept` 表示异常不能逃出该函数。若异常试图越过这个边界，将调用 `std::terminate`。

它不会：

- 自动捕获并忽略异常。
- 在移动失败后改用复制。
- 自动让函数体中的分配和成员操作变得安全。

只有确认所有相关操作不会向外抛异常，才能提供这个承诺。

`noexcept(false)` 表示允许异常传播，不表示每次都会抛异常。对普通的用户实现函数，不写 `noexcept` 通常也是允许传播；隐式和默认化特殊成员函数、析构函数有各自的推导规则。

### 7.2 三种异常保证

| 保证 | 含义 |
|---|---|
| 不抛异常保证 | 不向调用者传播异常 |
| 强异常保证 | 成功完成，或者失败时保持原状态 |
| 基本异常保证 | 失败时不泄漏资源，并保留有效状态，但原值可能改变 |

这些保证针对整个操作，不只是某一个函数签名。一个函数使用了 `std::move_if_noexcept`，不代表它的其余代码自动具有强异常保证。

### 7.3 为什么先分配再释放

危险顺序：

```cpp
delete[] data_;
data_ = new int[newSize];  // 若抛异常，旧资源已丢失，旧指针还可能悬空
```

更合理的方式是先成功准备新资源，再提交状态，或使用临时对象管理资源。这样分配失败时，目标仍能保留原内容。

### 7.4 移动构造与移动赋值的异常特征要分别判断

一个类型可以：

- 移动构造不抛异常，但移动赋值可能抛异常；
- 移动构造可能抛异常，但移动赋值不抛异常。

例如赋值需要处理已有资源，或受分配器规则影响，路径可能与构造不同。

`vector` 扩容时将元素放进新分配的存储区，重点是**移动构造**。不要把“移动赋值加了 noexcept”直接理解为“vector 扩容就会移动”。

<a id="move-if-noexcept"></a>
## 8. std::move_if_noexcept 的选择规则

### 8.1 用法与精确条件

```cpp
#include <utility>

T destination(std::move_if_noexcept(source));
```

对于通常的非 `const` 对象，`std::move_if_noexcept` 根据两个类型特征选择返回引用的类型：

```cpp
std::is_nothrow_move_constructible_v<T>
std::is_copy_constructible_v<T>
```

| 条件 | 返回类型 | 常见构造结果 |
|---|---|---|
| 从 `T&&` 构造 `T` 不抛异常 | `T&&` | 移动 |
| 上项不成立，但可从 `const T&` 构造 | `const T&` | 复制 |
| 无法从 `const T&` 构造 | `T&&` | 仍允许移动，即使可能抛异常 |

唯一选择 `const T&` 的条件是：

```cpp
!std::is_nothrow_move_constructible_v<T>
    && std::is_copy_constructible_v<T>
```

其他情况返回 `T&&`。这发生在编译期，并不是运行期尝试与回退。[标准草案：move_if_noexcept](https://eel.is/c++draft/forward)

### 8.2 教学实现

下面使用 C++17：

```cpp
#include <type_traits>
#include <utility>

template<class T>
constexpr decltype(auto) my_move_if_noexcept(T& value) noexcept
{
    if constexpr (
        std::is_nothrow_move_constructible_v<T> ||
        !std::is_copy_constructible_v<T>
    ) {
        return static_cast<T&&>(value);
    } else {
        return static_cast<const T&>(value);
    }
}
```

`decltype(auto)` 保留返回表达式的引用类型。若直接写普通 `auto` 返回类型，会丢失引用，改变这个辅助函数的含义。

函数接收 `T&`，用于已有对象。不要再写 `std::move_if_noexcept(std::move(x))`；通常推导下，前者的左值引用参数无法绑定这个非 const 将亡值。

### 8.3 完整示例：三种选择

```cpp
#include <cstdio>
#include <type_traits>
#include <utility>

struct A
{
    A() = default;
    A(const A&) { std::puts("A copy"); }
    A(A&&) noexcept { std::puts("A move"); }
};

struct B
{
    B() = default;
    B(const B&) { std::puts("B copy"); }
    B(B&&) noexcept(false) { std::puts("B move"); }
};

struct C
{
    C() = default;
    C(const C&) = delete;
    C(C&&) noexcept(false) { std::puts("C move"); }
};

int main()
{
    A a;
    B b;
    C c;

    static_assert(
        std::is_same_v<decltype(std::move_if_noexcept(a)), A&&>
    );
    static_assert(
        std::is_same_v<decltype(std::move_if_noexcept(b)), const B&>
    );
    static_assert(
        std::is_same_v<decltype(std::move_if_noexcept(c)), C&&>
    );

    A a2(std::move_if_noexcept(a));
    B b2(std::move_if_noexcept(b));
    C c2(std::move_if_noexcept(c));
}
```

预期输出：

```text
A move
B copy
C move
```

`B` 的移动函数体实际上没有抛异常，但其异常规格允许抛出，所以选择复制。`C` 不能复制，因此仍允许移动。

### 8.4 为什么复制能帮助回滚

迁移一组元素时，移动成功的前几个源元素可能已经改变。如果后面某次移动失败，旧序列可能无法恢复。

符合正常复制语义的操作保留源值，因此复制中途失败时，算法可以销毁已创建的新元素，释放新空间，并继续保留旧序列。

关键不是“复制绝对不会失败”，而是“复制可以保留恢复原状态所需的数据”。

对于不能复制而移动可能抛异常的类型，`move_if_noexcept` 没有办法创造一个安全的复制路径。容器相应操作的强异常保证可能不适用。`vector::reserve` 的标准条款明确包含这种例外。[标准草案：vector 容量操作](https://eel.is/c++draft/vector.capacity)

### 8.5 自身 noexcept，不保证后续构造 noexcept

```cpp
C c;

static_assert(noexcept(std::move_if_noexcept(c)));
static_assert(!noexcept(C(std::move_if_noexcept(c))));
```

第一行只检查返回引用的辅助函数调用。第二行检查完整的构造表达式，包含 `C` 的移动构造，因此可能抛异常。

### 8.6 不能当作通用的“安全赋值选择器”

```cpp
target = std::move_if_noexcept(source);
```

这仍然按照**构造**特征选择引用，不检查 `is_nothrow_move_assignable` 或 `is_copy_assignable`。

例如：

```cpp
struct Item
{
    Item() = default;
    Item(const Item&) = default;
    Item(Item&&) noexcept = default;

    Item& operator=(const Item&) = default;

    Item& operator=(Item&&) noexcept(false)
    {
        // 在实际类型中，这里可能执行会抛异常的工作。
        return *this;
    }
};
```

用 `move_if_noexcept` 给 `Item` 赋值会得到 `Item&&`，仍然可以选中可能抛异常的移动赋值。

如果编写赋值算法，应根据赋值操作自己的能力和整体异常保证设计策略，而不是机械套用构造策略。

### 8.7 类型特征并不证明存在独立的移动构造函数

```cpp
struct CopyOnly
{
    CopyOnly() = default;
    CopyOnly(const CopyOnly&) noexcept {}
};

static_assert(std::is_nothrow_move_constructible_v<CopyOnly>);

CopyOnly a;
CopyOnly b(std::move_if_noexcept(a));  // 实际调用复制构造
```

这里用户声明了复制构造，隐式移动构造不会生成。但 `const CopyOnly&` 可以绑定右值，因此“从 `CopyOnly&&` 构造”仍然成立且不抛异常。

类型特征检查的是表达式是否可用、是否不抛异常，不是搜索一个具有特定名称的函数。[标准草案：类型特征](https://eel.is/c++draft/meta.unary.prop)

此外，这类特征主要检查声明和直接上下文，不一定实例化某个模板构造函数的整个函数体。某些类型可能在 trait 查询时看起来可复制，而真正复制时因模板内部约束失败。因此泛型代码仍需考虑实际操作的要求。


<a id="forwarding"></a>
## 9. std::forward 与转发引用

### 9.1 T&& 不总是同一种含义

普通右值引用：

```cpp
void consume(std::string&& value);
```

转发引用的典型形式：

```cpp
template<class T>
void wrapper(T&& value);
```

在第二段中，`T` 是本次函数调用中推导的、无 cv 限定的模板参数。传入左值或右值时，推导结果不同：

| 调用 | 推导出的 T | 参数最终类型 |
|---|---|---|
| 传入 `std::string` 左值 | `std::string&` | `std::string&` |
| 传入 `std::string` 右值 | `std::string` | `std::string&&` |
| 传入 `const std::string` 左值 | `const std::string&` | `const std::string&` |

`const T&&` 不属于这里的转发引用。

类模板已经确定的 `T` 也不同：

```cpp
template<class T>
struct Box
{
    void set(T&& value);  // T 由 Box<T> 确定，这里不是转发引用
};
```

`auto&&` 在许多推导场景中也具有转发引用的性质，但从花括号初始化列表等推导的场景存在例外，不能机械理解为所有 `&&` 都可完美转发。

### 9.2 引用折叠

模板推导和类型别名可能组合出引用，最终按以下规则折叠：

| 组合 | 结果 |
|---|---|
| `T& &` | `T&` |
| `T& &&` | `T&` |
| `T&& &` | `T&` |
| `T&& &&` | `T&&` |

可记为：只要组合中有左值引用，结果就是左值引用；只有两者都是右值引用时，结果才是右值引用。

这些是类型推导中的组合，不是让你直接写 `int& &x` 这样的声明。

### 9.3 std::forward 按推导结果恢复调用者的性质

```cpp
#include <cstdio>
#include <string>
#include <utility>

void process(const std::string&)
{
    std::puts("lvalue / const reference");
}

void process(std::string&&)
{
    std::puts("rvalue reference");
}

template<class T>
void wrapper(T&& value)
{
    process(std::forward<T>(value));
}

int main()
{
    std::string s = "hello";
    wrapper(s);
    wrapper(std::move(s));
}
```

预期依次选择 `const std::string&` 和 `std::string&&` 重载。

虽然 `value` 在函数体中是左值，`std::forward<T>` 根据 `T` 恢复合适的引用形式。若改成 `std::move(value)`，传入的非 const 左值也会被转换为右值，可能意外消耗调用者仍然需要的对象。

| 工具 | 决策依据 | 主要用途 |
|---|---|---|
| `std::move` | 调用处明确允许消耗对象 | 移动构造、移动赋值、传递所有权 |
| `std::forward<T>` | 模板参数 T | 转发调用者传入的左值/右值性质 |
| `std::move_if_noexcept` | 构造相关类型特征 | 为元素迁移等算法选择异常安全策略 |

不要在多次使用同一个转发参数时都盲目转发为右值。第一次调用可能已经消耗对象，第二次调用再使用的只是它的移动后状态。

<a id="special-members"></a>
## 10. 特殊成员函数、五法则与零法则

### 10.1 默认复制和默认移动是按成员处理

对于普通非联合体类，默认操作会处理基类和成员：

- 类类型成员：为该成员选择合适的构造或赋值函数。
- 标量成员：执行相应的值复制或赋值。
- 数组成员：按元素处理。

默认移动不保证每个成员都使用移动函数。例如某成员仅支持复制，外层默认移动仍可能通过复制这个成员完成。

### 10.2 哪些声明影响隐式移动

对通常的类，编译器只有在没有用户声明下列函数时，才会隐式声明相应移动操作：

- 复制构造函数；
- 移动构造函数；
- 复制赋值运算符；
- 移动赋值运算符；
- 析构函数。

这里“用户声明”包括 `= default` 和 `= delete`。

```cpp
struct Record
{
    std::string text;
    ~Record() = default;  // 仍属于用户声明的析构函数
};
```

这会抑制隐式移动操作的生成。此时 `Record b = std::move(a);` 仍可能通过复制构造编译成功，因此“代码能编译”不是“已经移动”的证据。

如需显式声明，应整体考虑：

```cpp
struct Record
{
    std::string text;

    Record() = default;
    ~Record() = default;

    Record(const Record&) = default;
    Record& operator=(const Record&) = default;

    Record(Record&&) = default;
    Record& operator=(Record&&) = default;
};
```

默认化移动操作会根据相关成员操作获得相应异常规格，不必一概手写无条件 `noexcept`。

用户声明移动构造或移动赋值后，隐式复制操作也可能被定义为删除。若类需要复制能力，应明确检查相应函数是否可用。

### 10.3 default 不是可用性的保证

例如：

```cpp
struct Fixed
{
    const int value = 1;
};
```

默认构造和复制构造可以初始化 `value`，但默认赋值无法重新给该 `const int` 成员赋值，所以相关赋值操作被删除。

含引用成员的类，默认赋值也会受限制，因为赋值不能重新绑定引用。

### 10.4 显式删除移动与默认化后被删除不同

显式删除：

```cpp
struct X
{
    X() = default;
    X(const X&) = default;
    X(X&&) = delete;
};

X a;
// X b = std::move(a);  // 错误：被删除的移动构造可能成为最佳匹配
```

不能认为“移动不能用，编译器必然回退复制”。

另一种情况是：移动操作写成 `= default`，但因为某个成员的操作不可用而被定义为删除。**这样的默认化移动构造/移动赋值会被重载决议忽略**，从而可能选中复制操作。

这两种情形需要分开理解。[标准草案：复制/移动构造](https://eel.is/c++draft/class.copy.ctor)、[复制/移动赋值](https://eel.is/c++draft/class.copy.assign)

### 10.5 五法则与零法则

“五法则”不是要求每个类都手写五个函数，而是说：如果类需要自定义析构、复制或移动等行为，应整体审视这五个操作的语义，决定它们应当实现、默认化还是删除。

“零法则”是优先让资源成员负责管理资源，使业务类无需自定义这些操作。通常更简洁，也更不容易遗漏异常与自赋值处理。

<a id="returns"></a>
## 11. 返回值、复制消除与隐式移动

### 11.1 返回局部对象，通常直接 return

```cpp
std::string makeName()
{
    std::string result = "Alice";
    return result;
}
```

这里允许 NRVO（具名返回值优化）：编译器可以直接在调用者接收结果的位置构造 `result`，省去拷贝和移动。

若不进行 NRVO，符合条件的局部对象返回可以利用隐式移动规则。没有合适的移动操作时，可能复制；但若显式删除的移动操作成为最佳匹配，则可能编译失败。

通常不要改成：

```cpp
return std::move(result);
```

这种表达式不再满足该处 NRVO 的要求，可能增加一次本可省去的移动。

### 11.2 NRVO 与 C++17 的保证性直接构造不同

```cpp
struct Immobile
{
    Immobile() = default;
    Immobile(const Immobile&) = delete;
    Immobile(Immobile&&) = delete;
};

Immobile make()
{
    return Immobile{};
}

int main()
{
    Immobile x = make();  // C++17 中合法
    (void)x;
}
```

同类型纯右值直接初始化结果对象，不需要可用的复制或移动构造函数。这不是“先复制，再优化掉”，而是 C++17 的对象初始化语义。析构函数等其他要求仍需满足。

换成：

```cpp
Immobile make()
{
    Immobile local;
    return local;  // 不能仅依赖可选 NRVO 来让不可复制、不可移动的代码合法
}
```

这里 NRVO 仍是可选的，因此要满足未实施该优化时相关构造的语义要求。

### 11.3 C++23 的返回规则变化

在普通表达式中，命名的引用变量通常表现为左值。但在 C++23 中，符合“可隐式移动”条件的返回操作数会被视为将亡值。C++17 的相关规则采用特定的重载决议机制。

因此，“有名字的右值引用表达式永远是左值”应理解为普通使用场景的规则，不能用来否定返回语句中的特殊规则。

对日常接口，优先使用清晰的按值返回 `T` 和 `return local;`，无需为了利用隐式移动而返回 `T&&`。

### 11.4 返回成员与返回局部变量不同

```cpp
class Person
{
public:
    std::string takeName()
    {
        return std::move(name_);
    }

private:
    std::string name_;
};
```

成员 `name_` 不属于这里可用于 NRVO 的局部变量，也不能把普通 `return name_;` 一概理解为隐式移动。上面的接口明确允许消耗成员内容，因此显式 `std::move` 可以合理。

同理，不要机械地写 `return std::move_if_noexcept(local);`。它返回引用表达式，会阻止这里的 NRVO，而直接返回合适的局部对象已经有对应的语言规则。[标准草案：复制消除](https://eel.is/c++draft/class.copy.elision)

<a id="practice"></a>
## 12. 容器、智能指针和实际接口设计

### 12.1 push_back 与 emplace_back

```cpp
std::vector<std::string> names;
std::string name = "Alice";

names.push_back(name);             // 从左值复制构造新元素
names.push_back(std::move(name));  // 从右值移动构造新元素

name = "Bob";
names.emplace_back(name);             // 仍然复制
names.emplace_back(std::move(name));  // 移动
names.emplace_back(5, 'A');            // 直接用构造参数创建 "AAAAA"
```

`emplace_back` 负责转发参数，不会自动把传入的左值变成允许消耗的右值。

另外，这里可能同时发生两类操作：

1. 构造新插入的元素；
2. 若重新分配内存，迁移容器原有元素。

`push_back(std::move(x))` 允许从 `x` 移动构造新元素，不等于保证迁移旧元素时也全部移动。旧元素的迁移还涉及异常安全等条件。

### 12.2 观察 vector 的迁移

继续使用第 8 节的 `A` 和 `B`，可以分别测试：

```cpp
std::vector<A> va;
va.emplace_back();
va.reserve(va.capacity() + 1);  // 在该小示例中触发重新分配

std::vector<B> vb;
vb.emplace_back();
vb.reserve(vb.capacity() + 1);
```

常见实现对 `A` 移动，对 `B` 复制。这与 `move_if_noexcept` 的选择思想一致。

标准约束的是行为和保证，不要求实现必须直接调用这个辅助函数；实现可以采用等价逻辑或其他允许的优化。

### 12.3 unique_ptr：明确的独占所有权

```cpp
#include <memory>
#include <utility>

auto source = std::make_unique<int>(42);
auto target = std::make_unique<int>(7);

// target = source;  // 错误：禁止复制独占所有权
target = std::move(source);

// target 原来的 7 被释放；
// target 拥有原来保存 42 的对象；
// source 为空。
```

如果函数需要取得所有权，可以按值接收：

```cpp
void consume(std::unique_ptr<int> value)
{
    // value 在本函数中拥有对象；
    // 未继续转移所有权时，离开函数便释放资源。
}
```

`consume(std::move(source))` 通过初始化参数转移所有权。若函数仅接收 `unique_ptr<int>&&`，只是先绑定一个引用，仍需要函数体实际执行转移操作才能说明已经接管所有权。

### 12.4 shared_ptr：复制与移动都不复制被管理对象

```cpp
auto a = std::make_shared<int>(42);
auto b = a;             // 增加一个共享所有者
auto c = std::move(a);  // 把 a 持有的这份所有权转给 c
```

在没有其他共享所有者的这个例子中，复制后由 `a`、`b` 共同管理对象；移动后由 `b`、`c` 管理，`a` 为空。被管理的 `int` 对象没有被复制或搬走。

### 12.5 按值接收后移动到成员

```cpp
class Person
{
public:
    explicit Person(std::string name)
        : name_(std::move(name))
    {
    }

private:
    std::string name_;
};
```

这种设计适合函数需要拥有一份数据：

- 传左值：先复制到参数，再移动到成员。
- 传合适的右值：参数可能通过移动或直接构造获得内容，再移动到成员。
- 参数 `name` 在函数体中是左值，因此初始化成员时需要明确允许移动。

它是一种常见折中，并非所有场景都最优。只读访问通常用 `const T&`；修改调用者对象通常用 `T&`；明确消耗对象可以用按值参数或 `T&&`，具体看所有权语义。

### 12.6 移动性能取决于类型

- `int`、裸指针等标量的移动通常与复制一样。
- `std::array<T, N>` 的移动按元素进行，不会凭空转交整个内嵌数组。
- 某些字符串使用短字符串优化，移动可能复制对象内部的字符。
- 容器移动赋值可能受分配器传播规则和分配器是否相等影响，必要时逐元素处理。
- 即使接管源缓冲区只需常数步，销毁目标旧元素也可能需要线性时间。

因此，不能把“移动”统一等同于 `O(1)`，也不能仅凭出现 `std::move` 就判断性能更好。


<a id="pitfalls"></a>
## 13. 常见陷阱逐项排查

### 13.1 “std::move 一定剥夺源对象的所有权”

不成立。`std::move` 仅转换表达式。即使选中移动函数，整数、内嵌数组、某些成员也可能采用复制式处理。

对于明确转移独占资源的类型，例如正常移动到另一个 `unique_ptr`，源对象会失去相应所有权。对其他类型必须查看接口约定。

### 13.2 “移动后一定为空”或“移动后不能再使用”

两者都过度概括。移动后状态根据类型约定判断。一般可以析构和重新赋值，其他操作应满足前置条件。

使用 `std::string` 时，不要把某次运行观察到源字符串为空当成所有实现、所有移动操作的保证。

### 13.3 移动后继续依赖原值

```cpp
names.push_back(std::move(name));
sendMessage(name);  // 若这里需要原来的名字，逻辑就不可靠
```

可以先完成依赖原值的操作，再移动；或者复制。要按实际数据流安排顺序，不能只追求出现更多 `std::move`。

### 13.4 把右值引用绑定当成资源转移

```cpp
std::unique_ptr<int>&& ref = std::move(owner);
```

这里没有新智能指针接管所有权。`ref` 只是 `owner` 的别名。后续构造另一个 `unique_ptr` 或给另一个对象赋值时，才可能发生转移。

### 13.5 移动后源对象析构会不会释放目标资源

正确实现的独占资源移动会调整源状态，使源析构不再释放已转交资源。若只是复制裸指针又让两个对象都释放它，就是类的资源管理实现有误。

这也是为什么“默认移动裸指针”不等于“正确转移裸指针所代表的所有权”。

### 13.6 自赋值与自移动

```cpp
a = a;
a = std::move(a);
```

自复制通常应保持原值。自移动需要符合类型约定；标准库类型一般允许自移动，但通常只保证有效而未指定的结果，不能统一要求原值不变。

自定义资源类可以用 `this == &other` 检查保留原值，也可以采用其他正确实现。某个实现不写地址检查并不必然有错，关键是它的资源操作能否正确处理别名情况。

### 13.7 默认移动破坏跨成员不变式

```cpp
struct State
{
    std::unique_ptr<int[]> data;
    std::size_t size = 0;
};
```

默认移动后，源 `data` 可以为空，而源 `size` 仍保留原值。如果接口把 `size > 0` 当作 `data` 可访问的充分条件，就会出问题。

解决方式是重新设计状态表示，或自定义移动以恢复类的不变式，不能只检查“有没有内存泄漏”。

### 13.8 noexcept 声明与函数体实际行为不一致

```cpp
T(T&& other) noexcept
{
    // 如果这里调用的操作抛出异常，且异常逃出本函数，
    // 将调用 std::terminate，而不是让调用者正常 catch。
}
```

`noexcept` 是承诺，不是自动防护。对成员组成的类型，可以用适当的默认化函数或条件 `noexcept(...)` 表达真实保证。

### 13.9 move_if_noexcept 名字中的 noexcept 容易误导

它没有运行期重试机制，不保证最终构造不抛异常，也不按移动赋值的异常特征做选择。

没有可用复制时，返回 `T&&` 仍可能导致调用会抛异常的移动构造。若连移动也不可用，构造就无法完成。

### 13.10 用普通 auto 意外创建新对象

```cpp
auto copyOrMove = std::move_if_noexcept(source);
```

这里 `auto` 会推导出非引用对象类型，因此初始化 `copyOrMove` 时已经执行了相应构造。

如果只是想保留返回引用：

```cpp
auto&& ref = std::move_if_noexcept(source);
```

此时没有构造新对象，但 `ref` 仍然依赖 `source` 的生命周期。而且后续表达式 `ref` 又是左值；如果确实需要保留其引用性质，可以使用 `std::forward<decltype(ref)>(ref)`。通常直接把 `move_if_noexcept(source)` 用在目标构造处更清楚。

### 13.11 对返回局部对象强行 move

```cpp
T make()
{
    T value;
    return std::move(value);  // 通常不如直接 return value;
}
```

这会阻止该处 NRVO。对临时对象再套 `std::move`，也可能把原本可直接构造的纯右值变成将亡值，增加移动需求。

### 13.12 混淆 std::move 的两个不同用途

`<utility>` 中单参数的 `std::move(x)` 是引用转换工具。

`<algorithm>` 中还有三参数的 `std::move(first, last, destination)`，它是一个范围算法，逐元素把输入范围的值移动赋给已经存在的输出元素。

```cpp
#include <algorithm>
#include <string>
#include <vector>

std::vector<std::string> source{"A", "B"};
std::vector<std::string> target(source.size());

std::move(source.begin(), source.end(), target.begin());
```

这里输出位置已经存在。只写 `target.reserve(source.size())` 不会创建元素，不能把 `target.begin()` 当作足够的可写对象范围。

使用 `std::back_inserter(target)` 时，可以通过插入迭代器追加元素，但需要包含 `<iterator>`，并遵守相应算法对范围等的要求。

### 13.13 对象身份、资源地址和别名不是一回事

```cpp
std::string a = "hello";
std::string b = "world";
std::string* p = &a;

b = std::move(a);
```

`p` 仍指向对象 `a`，不会因为移动而自动改为指向 `b`。而指向对象内部资源的指针、引用、迭代器是否仍然有效，要看具体类型和具体操作的失效规则。

不能从“某个实现转交了缓冲区”推导出所有类型的内部指针都永久有效。

### 13.14 把所有标准库迁移都理解成同一种策略

`vector` 重新分配内存时，在新存储区构造元素；`erase` 为填补空隙而移动后续元素时，可能调用赋值操作。构造和赋值的成本、异常条件可以不同。

`std::move_if_noexcept` 的构造策略不能解释所有容器操作，也不能自动解决任意算法的异常安全。

### 13.15 “有移动函数就一定不会复制”

下列情况仍可能复制：

- 源对象是 `const`，常见 `T&&` 参数无法绑定。
- 把命名的右值引用参数直接当左值使用。
- `move_if_noexcept` 根据构造条件选择 `const T&`。
- 默认移动在处理某个成员时选中了该成员的复制操作。
- 编译器根本没有隐式生成预期的移动操作，而复制接受了右值。

检查调用链时，要查看表达式类别、候选函数、访问权限、删除状态和异常规格，不能只看类里是否出现了 `&&`。

<a id="checklist"></a>
## 14. 使用决策与面试速查

### 14.1 写代码时的判断顺序

1. **目标是否已经存在？** 不存在时考虑构造，已存在时考虑赋值及其旧资源。
2. **是否还需要源对象原值？** 需要就复制或借用；愿意消耗时才考虑移动。
3. **类型是否表达所有权？** 裸指针不自动说明所有权，优先使用 RAII 类型。
4. **表达式到底是什么类别？** 命名右值引用在一般使用中仍是左值。
5. **实际选中哪个重载？** 检查 const、删除函数、隐式生成规则等。
6. **失败时需要什么保证？** 区分构造与赋值，必要时使用临时资源、回滚机制和条件移动。
7. **移动后源对象还能做什么？** 按具体类型约定和操作前置条件判断。
8. **是否已经有更简单的默认行为？** 返回局部变量直接 return；能用零法则就少写资源管理代码。

### 14.2 常见表达式速查

假设 `T` 同时具有常规复制/移动操作，`a`、`b` 为非 const 对象：

| 写法 | 重点 |
|---|---|
| `T b = a;` | 复制构造 |
| `T b = std::move(a);` | 通常移动构造 |
| `b = a;` | 复制赋值 |
| `b = std::move(a);` | 通常移动赋值 |
| `T&& r = std::move(a);` | 仅绑定引用 |
| `T b = r;` | r 是左值，通常复制 |
| `T b = std::move(r);` | 允许从 r 引用的对象移动 |
| `T b(std::move_if_noexcept(a));` | 根据构造 traits 选择引用形式 |
| `return local;` | 允许 NRVO；符合条件时可隐式移动 |
| `return std::move(local);` | 阻止该处 NRVO |
| `process(std::forward<T>(arg));` | 按模板推导结果转发 |

### 14.3 面试时可直接使用的回答

**问：std::move 是怎么实现移动的？**

它本身不执行移动，而是将对象表达式转换成适当的右值引用形式，让后续重载决议有机会选择移动操作。资源转移由类型的构造或赋值函数实现。

**问：右值引用变量为什么还需要 std::move？**

引用类型和值类别是不同维度。命名的右值引用变量在一般表达式中是左值；如果要继续允许消耗其引用的对象，需要再次转换或根据模板参数转发。

**问：复制和移动最大的区别是什么？**

正常复制保留源值，使目标得到相应值；移动允许改变源状态、复用资源。是否深拷贝、是否转移所有权，取决于类型的语义。

**问：移动赋值为什么比移动构造更需要关注旧资源？**

赋值的目标已经存在，可能拥有资源，需要妥善释放或复用；构造则是在初始化一个新对象。

**问：移动后源对象是否一定为空？**

不一定。标准库类型通常有效但状态未指定；某些类型有更明确保证，例如向另一个对象移动 unique_ptr 后源指针为空。自定义类型要看约定。

**问：为什么移动操作常常声明 noexcept？**

如果真实实现不会抛异常，noexcept 能准确表达保证，并帮助容器在迁移元素时采用移动路径。不能为了性能虚假承诺，否则异常逃出会终止程序。

**问：move_if_noexcept 的完整选择条件是什么？**

当从右值构造不抛异常，或者不能复制构造时，返回 T&&；否则返回 const T&。它按构造特征在编译期选择引用，不是移动失败后回退复制。

**问：为什么移动可能失败时，复制更有利于强异常保证？**

正常复制保留源值，因此新副本构造到一半失败时，算法可以清理新资源并保留原状态；移动可能已改变前面的源对象，恢复原状态不一定可行。

**问：is_nothrow_move_constructible 为 true 能证明有移动构造吗？**

不能。它检查能否从 T&& 无异常地构造 T，一个 noexcept 的复制构造也可能满足。

**问：为什么不要随意给 return local 加 std::move？**

return local 允许 NRVO，并在符合条件时支持隐式移动；额外的 std::move 会阻止该处 NRVO。

**问：默认移动裸指针能不能正确转移独占所有权？**

不能自动保证。默认移动复制指针值，不会清空源指针，可能让两个对象重复释放资源，需要正确的自定义移动或 RAII 成员。

<a id="verification"></a>
## 15. 验证记录与参考资料

### 15.1 示例验证范围

验证环境：Windows，Qt 附带的 MinGW GCC 13.1.0，以 C++17 编译。

正文中六个带 `main` 的完整示例已分别编译、运行，退出码均为 0；包括 `Buffer` 的拷贝独立性、指针转移、自赋值、自移动、空对象复制和移动后重新赋值断言。`Buffer` 为验证自移动而刻意编写的 `b = std::move(b);` 会触发 `-Wself-move` 警告，该行为已由本类实现明确支持，不建议在普通业务代码中无目的地自移动。

同时检查了 Markdown 代码围栏、15 个目录锚点及同目录参考文档链接。

已用独立验证程序检查：

- decltype 与值类别、命名右值引用的表达式性质；
- move_if_noexcept 三个分支的返回类型与实际构造调用；
- 辅助函数本身 noexcept 与后续构造表达式 noexcept 的区别；
- 只有 noexcept 复制构造时，move construction trait 仍可能为真；
- 默认化后被删除的移动构造/赋值被忽略，并回退复制；
- 显式删除移动构造的反例按预期编译失败；
- C++17 同类型纯右值直接构造不可复制、不可移动的对象。

验证参数包括：

```text
-std=c++17 -Wall -Wextra -Wpedantic -fno-elide-constructors
```

`-fno-elide-constructors` 不会取消 C++17 同类型纯右值直接构造的语言语义；它可用于观察一些可选优化被禁用后的行为。

本文带有危险标注的示例没有作为正常程序运行。容器迁移路径、短字符串优化和分配器行为中注明“常见实现”“可能”的部分，不应当视为跨平台的具体内部布局保证。

### 15.2 推荐阅读顺序

先理解第 2—5 节的表达式与重载选择，再阅读第 6 节的资源管理。随后学习第 7—8 节的异常安全和 move_if_noexcept，最后用第 9—14 节处理泛型、返回值与实际工程问题。

同目录的 [noexcept详解与疑问记录](./noexcept详解与疑问记录.md) 和 [栈展开详细说明](./栈展开（stack%20unwinding）详细说明.md) 可用于继续理解异常传播与清理过程。

### 15.3 标准条款索引

以下链接指向会持续更新的 C++ 工作草案；阅读时应结合本文标明的语言版本。本文没有把新草案中的全部细节都视为 C++17 规则。

| 主题 | 资料 |
|---|---|
| 值类别 | [basic.lval](https://eel.is/c++draft/basic.lval) |
| 临时量实质化 | [conv.rval](https://eel.is/c++draft/conv.rval) |
| 引用初始化 | [dcl.init.ref](https://eel.is/c++draft/dcl.init.ref) |
| 临时对象与生命周期 | [class.temporary](https://eel.is/c++draft/class.temporary) |
| 复制与移动构造 | [class.copy.ctor](https://eel.is/c++draft/class.copy.ctor) |
| 复制与移动赋值 | [class.copy.assign](https://eel.is/c++draft/class.copy.assign) |
| 复制消除与隐式移动 | [class.copy.elision](https://eel.is/c++draft/class.copy.elision) |
| move、forward、move_if_noexcept | [forward](https://eel.is/c++draft/forward) |
| 构造和赋值相关类型特征 | [meta.unary.prop](https://eel.is/c++draft/meta.unary.prop) |
| 异常规格 | [except.spec](https://eel.is/c++draft/except.spec) |
| noexcept 运算符 | [expr.unary.noexcept](https://eel.is/c++draft/expr.unary.noexcept) |
| 标准库对象移动后状态 | [lib.types.movedfrom](https://eel.is/c++draft/lib.types.movedfrom) |
| vector 容量和重新分配 | [vector.capacity](https://eel.is/c++draft/vector.capacity) |
| vector 插入、删除等修改操作 | [vector.modifiers](https://eel.is/c++draft/vector.modifiers) |
| unique_ptr 移动赋值 | [unique.ptr.single.asgn](https://eel.is/c++draft/unique.ptr.single.asgn) |
| 范围移动算法 | [alg.move](https://eel.is/c++draft/alg.move) |


