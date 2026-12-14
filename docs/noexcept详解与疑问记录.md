# C++ noexcept 详解与会话疑问记录

整理日期为 2026 年 12 月 10 日。

本文基于本次会话整理。正文解释相关语言规则、使用目的、代码行为和异常安全边界，末尾逐条保留 14 个技术提问及对应答复。用户提问保留原文，其中的 `noexcpt` 等拼写在说明中统一使用正确形式 `noexcept`。

示例以 C++17 为主要基线。`noexcept` 从 C++11 起提供，函数类型相关规则按 C++17 及以后说明，使用 `requires` 的示例单独标明 C++20。各代码块是独立教学片段，包含多个 `main` 的代码块应分别使用。标注为编译错误或程序终止的示例用于展示规则。代码经过语义核对，未在本机编译运行。

## 内容导航

- [1. 两种 noexcept 语法](#part1)
- [2. 异常传播边界、catch 与 terminate](#part2)
- [3. noexcept(expr) 如何检查完整表达式](#part3)
- [4. 泛型代码中的 noexcept(noexcept(...))](#part4)
- [5. vector 扩容、移动构造与异常保证](#part5)
- [6. 声明 noexcept 的目的与失败策略](#part6)
- [7. vector<unique_ptr<T>> 的具体行为](#part7)
- [8. 特殊成员函数与自动推导](#part8)
- [9. 析构函数与栈展开](#part9)
- [10. 函数类型、函数指针与虚函数重写](#part10)
- [11. 会话中需要精确表述的结论](#part11)
- [12. 全部技术提问与答复记录](#questions)
- [13. 标准条款与实现资料索引](#references)

<a id="part1"></a>
## 1. 两种 noexcept 语法

`noexcept` 可以用于声明函数的异常规格，也可以作为运算符查询表达式。这两种用途需要结合语法位置判断。

```cpp
void f() noexcept;
void g() noexcept(false);

constexpr bool result = noexcept(f());
```

| 写法 | 语法角色 | 含义 |
|---|---|---|
| `void f() noexcept` | 异常规格 | 函数承诺异常不向外传播 |
| `void f() noexcept(true)` | 条件异常规格 | 与上面的承诺相同 |
| `void f() noexcept(false)` | 条件异常规格 | 函数允许异常向外传播 |
| `noexcept(expr)` | 运算符 | 在编译期判断完整表达式是否可能抛异常 |

对普通函数，省略异常规格时允许异常传播。析构函数、隐式生成和某些默认化函数有独立规则，见第 8、9 节。`noexcept(false)` 只表示允许传播，实际执行也可能正常完成。外层条件异常规格需要可在编译期确定的布尔条件。 [C++ 标准草案：异常规格](https://eel.is/c++draft/except.spec)

```cpp
template<bool Enabled>
void operation() noexcept(Enabled);
```

上述模板的不同实例可以具有不同异常规格。这为后面的条件 `noexcept` 和泛型算法选择提供了基础。

<a id="part2"></a>
## 2. 异常传播边界、catch 与 terminate

### 2.1 内部抛异常与异常逃出函数

`noexcept` 函数可以调用可能抛异常的函数，也可以在内部抛出并处理异常。

```cpp
void fail() {
    throw 42;
}

int recover() noexcept {
    try {
        fail();
        return 1;
    } catch (int) {
        return 0;
    }
}
```

`recover` 内部找到了匹配处理器，处理结束后正常返回，因此履行了异常不向外传播的承诺。

如果异常处理器的搜索将要离开一个不抛异常的函数体，语言规定调用 `std::terminate()`。编译器允许函数体包含可能导致这种结果的代码。 [C++ 标准草案：异常处理](https://eel.is/c++draft/except.handle)

### 2.2 外层 catch 为什么无法捕获

```cpp
#include <cstdio>

void f() noexcept {
    throw 42;
}

int main() {
    try {
        f();
    } catch (...) {
        std::puts("caught"); // 无法执行到这里
    }
}
```

处理过程如下。

1. `f` 中抛出 `42`。
2. `f` 内部没有匹配的处理器。
3. 搜索到达 `f` 的 `noexcept` 边界，触发 `std::terminate()`。
4. 控制流无法通过这个异常进入 `main` 中的 `catch`。

`catch (...)` 能匹配所有类型的 C++ 异常，但必须位于异常处理机制能够到达的位置。

默认终止处理器调用 `std::abort()`。程序可以设置终止处理器，但处理器必须终止程序，不能正常返回给调用者。因违反 `noexcept` 而终止之前，是否展开栈、展开多少，由实现决定，不能依赖正常的完整清理过程。 [C++ 标准草案：终止处理器](https://eel.is/c++draft/exception.terminate)、[终止前的栈展开](https://eel.is/c++draft/except.terminate)

### 2.3 用户重点追问的 f、g 和 main 三层调用

```cpp
void f() {
    throw 42;
}

void g() noexcept {
    try {
        f();
    } catch (double) {
        // int 类型的 42 与 double 不匹配
    }
}

int main() {
    try {
        g();
    } catch (...) {
        // 搜索在 g 的边界终止，无法到达这里
    }
}
```

异常可以从普通函数 `f` 传播进入 `g`。`g` 的内部处理器匹配失败，随后触及 `g` 的异常边界并终止程序。如果将 `g` 内部的处理器改成 `catch (int)` 或 `catch (...)`，它就可以捕获 `f` 的异常并正常返回。

这里“调用者的 catch 捕获不到”指的是位于 `noexcept` 函数外面的处理器。在这个例子中，具体指 `main` 中的 `catch`。 [C++ 标准草案：处理器匹配与异常边界](https://eel.is/c++draft/except.handle)

<a id="part3"></a>
## 3. noexcept(expr) 如何检查完整表达式

### 3.1 编译期的判断过程

`noexcept(expr)` 产生编译期布尔值。编译器解析表达式，完成类型检查和重载决议，再按语言规则判断涉及的操作是否可能抛异常。表达式本身不会执行，但必须满足相应的语义要求。不存在匹配重载、访问被删除函数等情况，在普通使用位置会形成编译错误。 [C++ 标准草案：noexcept 运算符](https://eel.is/c++draft/expr.unary.noexcept)、[未求值操作数](https://eel.is/c++draft/expr.context)

通常需要考虑以下内容。

- 选中的函数及其异常规格。
- 实参表达式和实际使用的默认实参。
- 隐式转换、构造、重载运算符等隐式函数调用。
- 完整表达式涉及的临时对象析构。
- `throw`、需要运行时检查的引用类型 `dynamic_cast` 等具有异常规则的操作。

对普通函数调用，判断依据是调用位置可见的异常规格。比如下面的空函数也具有可抛异常规格。

```cpp
void empty() {}

static_assert(!noexcept(empty()));
```

### 3.2 默认实参可能改变结果

```cpp
int read_config();
void start(int port = read_config()) noexcept;

static_assert( noexcept(start(8080)));
static_assert(!noexcept(start()));
static_assert(!noexcept(start(read_config())));
```

`start(8080)` 的实参准备和函数调用都具有不抛异常的性质。`start()` 使用默认实参，因此还需要检查 `read_config()`。

实际运行时，如果默认实参求值抛异常，程序尚未进入 `start`，调用者可以捕获这个异常。函数本身的 `noexcept` 承诺和完整调用表达式的异常性质可以不同。 [C++ 标准草案：函数调用](https://eel.is/c++draft/expr.call)、[默认实参参与子表达式](https://eel.is/c++draft/intro.execution)

### 3.3 隐式类型转换也会调用函数

```cpp
struct Port {
    operator int() const {
        return 8080;
    }
};

void connect(int) noexcept {}

void check(const Port& port) {
    static_assert( noexcept(connect(8080)));
    static_assert(!noexcept(connect(port)));
}
```

`connect(port)` 需要先将 `Port` 转换成 `int`。针对这个例子，可以展开理解为下面两步。

```cpp
int value = port.operator int();
connect(value);
```

转换函数省略了 `noexcept`，所以完整表达式被判定为可能抛异常。将转换函数声明为 `operator int() const noexcept` 后，本例的完整调用会得到 `true`。实际转换若抛异常，也发生在进入 `connect` 之前。 [C++ 标准草案：转换函数](https://eel.is/c++draft/class.conv.fct)、[实参初始化](https://eel.is/c++draft/expr.call#7)

按值传递已有对象时，需要调用的拷贝或移动构造也适用同样的检查思路。

### 3.4 临时对象的析构属于检查范围

```cpp
struct Token {
    Token() noexcept {}
    ~Token() noexcept(false) {}
};

Token make_token() noexcept;

static_assert(!noexcept(Token{}));
static_assert(!noexcept(make_token()));
```

`Token{}` 涉及临时对象的构造和完整表达式结束时的析构。`make_token()` 的返回结果也涉及临时对象析构。虽然构造或函数调用承诺不抛异常，但析构允许传播异常，因此两个检查都得到 `false`。 [C++ 标准草案：完整表达式](https://eel.is/c++draft/intro.execution#5)、[临时对象生命周期](https://eel.is/c++draft/class.temporary)

下面的独立程序展示返回之后的析构异常，采用 C++17 及以后规则。

```cpp
#include <cstdio>

struct Token {
    Token() noexcept {}

    ~Token() noexcept(false) {
        throw 7;
    }
};

Token make_token() noexcept {
    return Token{};
}

int main() {
    try {
        make_token();
    } catch (int value) {
        std::printf("caught %d\n", value);
    }
}
```

`return Token{}` 直接构造结果对象。`make_token` 正常返回，调用者的完整表达式随后结束，结果临时对象析构并抛出 `7`，由 `main` 的处理器捕获。

这个例子依赖 C++17 的同类型纯右值直接初始化规则。改成返回具名局部变量会涉及 NRVO，不能直接套用本例关于内部临时对象的说明。 [C++ 标准草案：返回语句](https://eel.is/c++draft/stmt.return)、[对象初始化](https://eel.is/c++draft/dcl.init)

### 3.5 短路与嵌套的未求值操作数

```cpp
int read_config();

static_assert(!noexcept(false && read_config()));
static_assert( noexcept(sizeof(read_config())));
```

第一条检查中，`read_config()` 仍参与静态的异常性质判断。实际执行 `&&` 时可以发生短路，但这种短路不会把右操作数变成语言意义上的未求值操作数。

第二条检查中，`sizeof` 的操作数具有未求值操作数身份。编译器需要确定返回类型的大小，而这次调用的异常规格不会影响外层结果。 [C++ 标准草案：异常表达式规则](https://eel.is/c++draft/except.spec#6)、[逻辑与运算](https://eel.is/c++draft/expr.log.and)、[sizeof](https://eel.is/c++draft/expr.sizeof)

<a id="part4"></a>
## 4. 泛型代码中的 noexcept(noexcept(...))

### 4.1 内层查询，外层设定异常规格

```cpp
template<class T>
void execute(T& task) noexcept(noexcept(task.run())) {
    task.run();
}
```

内层 `noexcept(task.run())` 计算布尔常量，外层异常规格使用该值。具体模板参数确定后，编译器即可选择相应成员函数并计算条件，无需运行一个真实任务。

```cpp
struct SafeTask {
    void run() noexcept {}
};

struct RiskyTask {
    void run() {
        throw 42;
    }
};

void check() {
    SafeTask safe;
    RiskyTask risky;

    static_assert( noexcept(execute(safe)));
    static_assert(!noexcept(execute(risky)));
}
```

| 实例 | 内层结果 | 外层规格 |
|---|---|---|
| `execute<SafeTask>` | `true` | `noexcept(true)` |
| `execute<RiskyTask>` | `false` | `noexcept(false)` |

实际调用 `execute(risky)` 时，异常可以传播给调用者。静态检查中的 `task.run()` 不会执行，函数体才负责实际调用。

### 4.2 完美转发调用包装器

下面是 C++17 的调用包装器，使用时要求转发后的调用合法。

```cpp
#include <functional>
#include <utility>

template<class F, class... Args>
decltype(auto) call(F&& f, Args&&... args)
    noexcept(noexcept(
        std::invoke(std::forward<F>(f),
                    std::forward<Args>(args)...)
    ))
{
    return std::invoke(std::forward<F>(f),
                       std::forward<Args>(args)...);
}
```

`std::invoke` 支持普通函数、函数对象和成员指针等调用形式。`std::forward` 保留传入对象和参数的值类别。`decltype(auto)` 根据返回表达式推导类型并保留引用信息。条件检查中的调用式与函数体保持一致。 [C++ 标准草案：invoke](https://eel.is/c++draft/func.invoke)、[转发工具](https://eel.is/c++draft/forward)、[占位类型推导](https://eel.is/c++draft/dcl.spec.auto)

```cpp
struct Job {
    void operator()() & noexcept {}
    void operator()() && {}
};

void check_job() {
    Job job;
    static_assert( noexcept(call(job)));
    static_assert(!noexcept(call(Job{})));
}
```

左值 `job` 和右值 `Job{}` 选中不同重载。包装器里的具名变量 `f` 自身是左值，因此条件若检查 `f()`，函数体却调用 `std::forward<F>(f)()`，两处可能选中不同的函数。

### 4.3 条件与完整实现一起维护

如果包装器加入日志、临时对象或返回值转换，需要检查新增操作的异常性质。条件表达式只决定函数的异常规格，编译器允许函数体再调用可能抛异常的操作。若条件为 `true`，新增操作的异常实际逃出函数时仍会终止程序。

需要在编译期排除不合法调用时，可以使用 C++20 约束。例如将前面的包装器加上以下约束。

```cpp
#include <functional>
#include <type_traits>
#include <utility>

template<class F, class... Args>
    requires std::is_invocable_v<F, Args...>
decltype(auto) call_checked(F&& f, Args&&... args)
    noexcept(noexcept(std::invoke(std::forward<F>(f),
                                  std::forward<Args>(args)...)))
{
    return std::invoke(std::forward<F>(f),
                       std::forward<Args>(args)...);
}
```

若接口要求传入操作本身必须保证不抛异常，可使用 `std::is_nothrow_invocable_v`。复合要求也可以检查某条表达式。

```cpp
template<class T>
concept NothrowRunnable = requires(T& task) {
    { task.run() } noexcept;
};
```

约束负责决定哪些调用符合接口，条件异常规格负责表达符合接口的实例允许怎样传播异常。 [C++ 标准草案：复合要求](https://eel.is/c++draft/expr.prim.req.compound)、[类型特征](https://eel.is/c++draft/meta.unary.prop)

### 4.4 外层位置改变含义

```cpp
void f();

static_assert(!noexcept(f()));
static_assert( noexcept(noexcept(f())));
```

第二个断言中的两个 `noexcept` 都是运算符。外层检查的是“计算内层布尔常量”这件事，所以结果为 `true`。

函数声明后的 `noexcept(noexcept(f()))` 则使用内层的 `false` 作为异常规格条件。这与上面的纯表达式嵌套需要分别理解。 [C++ 标准草案：noexcept 运算符](https://eel.is/c++draft/expr.unary.noexcept)

<a id="part5"></a>
## 5. vector 扩容、移动构造与异常保证

### 5.1 扩容涉及在新存储中构造元素

以 `v.reserve(v.capacity() + 1)` 为例，在正常可满足的容量请求下会触发重新分配。典型实现先申请新存储，在其中构造原有元素的对应对象，搬迁完成后释放旧存储并更新容器。

新存储中尚无可赋值的元素对象，因此这里关心拷贝构造和移动构造。仅给移动赋值加 `noexcept`，不能替代移动构造所需的保证。 [libstdc++ 的 vector 实现](https://gcc.gnu.org/onlinedocs/gcc-14.2.0/libstdc%2B%2B/api/a00791_source.html)

### 5.2 拷贝为什么便于回退

假设旧区域包含持有 A、B、C 数据的三个对象，前两个已经复制到新区域。

| 区域 | 第一个元素 | 第二个元素 | 第三个元素 |
|---|---|---|---|
| 旧区域 | A | B | C |
| 新区域 | A 的副本 | B 的副本 | 尚未构造成功 |

如果第三次构造抛异常，容器可以销毁新区域中已经成功构造的对象并释放新存储。旧元素仍保有原值，从而保持扩容前的容器状态。

这种讨论以元素类型满足容器的构造、清理等语义要求为前提。拷贝操作本身即使允许抛异常，也可以通过保留源对象支持回退。 [C++ 标准草案：容器的构造要求](https://eel.is/c++draft/container.alloc.reqmts)

### 5.3 移动失败为什么难以回退

假设该类型在移动成功后会清空源对象。前两个元素移动成功后，状态可能如下。

| 区域 | 第一个元素 | 第二个元素 | 第三个元素 |
|---|---|---|---|
| 旧区域 | 已清空 | 已清空 | C |
| 新区域 | A | B | 尚未构造成功 |

第三次移动失败时，旧区域前两个元素已经发生变化。把新对象销毁会丢失已转移的数据。尝试移动回去也可能再次抛异常，而失败的那次移动本身还可能修改源对象。

泛型容器无法普遍提供逆向恢复操作。成功移动后的源对象可以具有有效但值未指定的状态，问题在于失败后能否恢复操作之前的值。 [WG21 提案 N3050](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2010/n3050.html)

### 5.4 noexcept 帮助选择搬迁方式

对通常使用默认分配器的 `vector<T>`，常见策略如下。

| 元素能力 | 常见策略 | 目的 |
|---|---|---|
| 移动构造保证不抛异常 | 移动 | 高效完成搬迁 |
| 移动可能抛异常，能够拷贝 | 拷贝 | 失败时保留旧元素 |
| 只能移动，移动可能抛异常 | 尝试移动 | 支持这种类型，并接受相应的较弱异常保证 |

标准规定的是操作效果和异常保证，内部算法可以有多种实现。上表说明常见实现的选择，标准没有统一要求必须调用某个具体辅助函数。 [libstdc++ 的 vector 实现](https://gcc.gnu.org/onlinedocs/gcc-14.2.0/libstdc%2B%2B/api/a00791_source.html)

`reserve` 对不可拷贝插入类型的移动构造异常，豁免通常的“发生异常后无效果”保证。尾部插入相关条款明确允许特定的不可拷贝元素移动异常产生未指定效果。不能因此额外承诺旧值可恢复，或一概承诺某种基本异常保证。严格条款中的 `Cpp17CopyInsertable` 还涉及分配器构造语义。 [C++ 标准草案：reserve](https://eel.is/c++draft/vector.capacity)、[vector 修改器](https://eel.is/c++draft/vector.modifiers)

### 5.5 move_if_noexcept 返回引用

```cpp
T destination(std::move_if_noexcept(source));
```

移动可能抛异常且可以拷贝时，`std::move_if_noexcept` 返回 `const T&`。其他情况下返回 `T&&`。它本身负责提供引用，后面的对象初始化才触发拷贝或移动。 [C++ 标准草案：move_if_noexcept](https://eel.is/c++draft/forward#11)

`std::move` 同样提供类型转换。`noexcept(std::move(x))` 只检查这次转换。判断从右值构造对象的异常性质，可以使用 `std::is_nothrow_move_constructible_v<T>`。该特征按“能否从 `T&&` 不抛异常地构造”判断，具体还要遵循重载决议和相关析构检查。 [C++ 标准草案：转发工具](https://eel.is/c++draft/forward)、[类型特征](https://eel.is/c++draft/meta.unary.prop)

### 5.6 可观察的构造次数示例

```cpp
#include <cstdio>
#include <vector>

template<bool NoThrowMove>
struct Item {
    inline static int copies = 0;
    inline static int moves = 0;

    Item() = default;
    Item(const Item&) { ++copies; }
    Item(Item&&) noexcept(NoThrowMove) { ++moves; }
};

template<bool NoThrowMove>
void test() {
    using T = Item<NoThrowMove>;
    std::vector<T> v;
    v.emplace_back();

    T::copies = 0;
    T::moves = 0;
    v.reserve(v.capacity() + 1);

    std::printf("noexcept=%d, copies=%d, moves=%d\n",
                NoThrowMove, T::copies, T::moves);
}

int main() {
    test<false>();
    test<true>();
}
```

采用上述策略的实现中，典型结果如下，具体内部操作次数仍由实现决定。

```text
noexcept=0, copies=1, moves=0
noexcept=1, copies=0, moves=1
```

两种移动构造的函数体相同，异常规格不同。这个例子说明标准库会利用类型提供的保证作出选择。

<a id="part6"></a>
## 6. 声明 noexcept 的目的与失败策略

### 6.1 正常目的

许多资源对象的移动只需要转交指针、长度等信息。比如拷贝一个管理 100 MB 数据的对象可能需要重新分配并复制数据，而移动可以通过转移所有权完成。

开发者在确认实现能够履行承诺后，用 `noexcept` 将不传播异常的性质公开给调用者。泛型代码据此使用高效操作，并安排满足异常保证的执行顺序。

通常的设计顺序是先实现可靠的不抛异常操作，再用接口声明表达它。编译器可以利用异常规格提供优化机会，实际性能变化取决于代码和实现。 [WG21 提案 N3050](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2010/n3050.html)

### 6.2 声明后仍然抛异常的后果

如果异常在内部被捕获，函数仍可正常完成。如果异常试图逃出 `noexcept` 函数，程序终止。容器得到的保证是这一步不会通过异常返回给它。对于违规实现，不能将这项保证解释为必定成功完成全部搬迁。

### 6.3 终止程序与允许异常传播如何选择

这由应用的错误处理策略决定。

| 实际情况 | 合适的接口考虑 |
|---|---|
| 移动实现本来能够保证异常不向外传播 | 用 `noexcept` 表达保证 |
| 失败属于调用者需要处理的情况 | 保留异常传播能力，并明确失败后的状态保证 |
| 应用明确选择该操作失败就终止进程 | 可以将终止策略纳入接口承诺 |

一次容器操作无法恢复原值，并不等同于整个进程都失去继续工作的价值。但控制流进入 `catch`，也不自动证明该容器已经恢复、能够按原有数据继续使用。

对于同一段可能失败的移动实现，添加 `noexcept` 会改变异常逃出时的后果。它不会给这段实现增加回滚操作。

### 6.4 是否由开发者决定

标准允许用户自定义的移动构造传播异常。开发者需要根据全部实际操作，包括成员和基类的操作，确定是否提供不传播异常的承诺。

具体标准库接口可能已经规定异常规格，虚函数重写也有必须遵守的规则。隐式生成和首次默认化的特殊成员函数还可能自动推导异常规格，因此“由开发者决定”需要结合具体接口理解。

<a id="part7"></a>
## 7. vector<unique_ptr<T>> 的具体行为

### 7.1 移动所有权与移动 T 的区别

`std::unique_ptr<T>` 的移动构造由标准规定为 `noexcept`。`vector<std::unique_ptr<T>>` 扩容时搬迁的是智能指针元素，堆上的 `T` 对象保持原位置。

| 对象或操作 | 扩容期间的行为 |
|---|---|
| vector 中的 unique_ptr 元素 | 在新存储中构造 |
| unique_ptr 管理的 T 对象 | 地址保持原样 |
| T 的移动构造 | 无需调用 |
| 旧 unique_ptr | 所有权转交后变为空 |

因此，即使 `T` 的移动可能抛异常，或者完全禁止移动，也不影响通过默认 `unique_ptr<T>` 转移所有权。 [C++ 标准草案：unique_ptr 移动构造](https://eel.is/c++draft/unique.ptr.single.ctor)

```cpp
#include <cassert>
#include <memory>
#include <type_traits>
#include <vector>

struct T {
    T() = default;
    T(const T&) = delete;
    T(T&&) = delete;
};

static_assert(
    std::is_nothrow_move_constructible_v<std::unique_ptr<T>>
);

int main() {
    std::vector<std::unique_ptr<T>> v;
    v.push_back(std::make_unique<T>());
    T* original = v.front().get();

    v.reserve(v.capacity() + 1);

    assert(v.front().get() == original);
}
```

销毁旧的空 `unique_ptr` 时，不会删除已经交给新指针管理的对象。指向 vector 元素的迭代器和引用会因重新分配失效，而这里保存的 `T*` 仍指向原来的堆对象。 [C++ 标准草案：unique_ptr 析构](https://eel.is/c++draft/unique.ptr.single.dtor)、[vector 容量操作](https://eel.is/c++draft/vector.capacity)

### 7.2 应当处理的失败

对于默认删除器、默认分配器的这个具体容器，扩容仍可能因新缓冲区分配失败抛出 `std::bad_alloc`，容量请求过大也可能抛出 `std::length_error`。这些失败适用 `reserve` 的容器无变化保证。

`std::make_unique<T>()` 自身的分配或构造失败，是对象创建阶段的失败，需要在覆盖相应表达式的位置处理。

### 7.3 自定义类型需要单独分析

如果实际类型是 `vector<Holder>`，而 `Holder` 只是包含一个 `unique_ptr` 成员，需要检查 `Holder` 自己的移动构造。它还可能有其他成员、日志或用户代码。

如果使用自定义删除器，必须满足 `unique_ptr` 对删除器构造的不抛异常要求。删除器违反这些要求时，不能套用普通可恢复异常的解释。 [C++ 标准草案：删除器构造前提](https://eel.is/c++draft/unique.ptr.single.ctor#16)

对于真正只能进行可抛移动的自定义元素，容器没有通用的原值恢复办法。需要通过类型设计提供可靠移动、可用拷贝，或将实际对象放到独立存储中并移动其所有权。

<a id="part8"></a>
## 8. 特殊成员函数与自动推导

特殊成员函数包括默认构造、拷贝构造、移动构造、拷贝赋值、移动赋值和析构函数。

| 形式 | 省略 noexcept 时的性质 |
|---|---|
| 手写构造函数或赋值函数体 | 通常允许异常传播 |
| 隐式生成的构造和赋值 | 根据相关操作推导 |
| 首次声明时 `= default` 的构造和赋值 | 根据相关操作推导 |
| 析构函数，包括手写函数体 | 按析构函数的独立规则推导 |

### 8.1 由成员提供的保证组成外层保证

```cpp
#include <memory>
#include <type_traits>

struct Owner {
    std::unique_ptr<int> ptr;
};

static_assert(std::is_nothrow_move_constructible_v<Owner>);
static_assert(std::is_nothrow_move_assignable_v<Owner>);

struct ExplicitOwner {
    std::unique_ptr<int> ptr;

    ExplicitOwner() = default;
    ExplicitOwner(ExplicitOwner&&) = default;
    ExplicitOwner& operator=(ExplicitOwner&&) = default;
};

static_assert(std::is_nothrow_move_constructible_v<ExplicitOwner>);
```

编译器根据默认操作实际选择的基类、成员操作推导异常规格。默认构造还需要考虑相关默认实参和默认成员初始化式。成员移动构造和成员移动赋值是不同操作，各自影响外层对应函数。 [C++ 标准草案：构造函数](https://eel.is/c++draft/class.copy.ctor)、[赋值运算符](https://eel.is/c++draft/class.copy.assign)

### 8.2 首次声明的位置有影响

```cpp
#include <type_traits>

struct OutOfLine {
    int value;
    OutOfLine(OutOfLine&&);
};

OutOfLine::OutOfLine(OutOfLine&&) = default;

static_assert(!std::is_nothrow_move_constructible_v<OutOfLine>);
```

首次声明允许异常传播，后续类外的默认化定义保留这一规格。若需要显式承诺，应在声明和定义处保持相应异常规格一致。

`X(X&&) noexcept = default;` 会明确提供不传播异常的承诺。默认化函数可以具有与隐式推导结果不同的异常规格，如果成员操作实际抛出异常并逃出外层函数，就会触发终止。 [C++ 标准草案：显式默认化函数](https://eel.is/c++draft/dcl.fct.def.default)

### 8.3 声明析构函数会抑制隐式移动

```cpp
#include <memory>
#include <type_traits>

struct WithDestructor {
    std::unique_ptr<int> ptr;
    ~WithDestructor() = default;
};

static_assert(!std::is_move_constructible_v<WithDestructor>);
```

用户声明析构函数后，隐式声明移动构造和移动赋值的条件不再满足。这里拷贝又因 `unique_ptr` 不可拷贝而被删除，因此无法从右值构造。

如果确实需要这个析构声明和移动能力，可以在类内显式补充以下声明。

```cpp
WithDestructor() = default;
WithDestructor(WithDestructor&&) = default;
WithDestructor& operator=(WithDestructor&&) = default;
```

这些声明由编译器生成实现并推导异常规格。 [C++ 标准草案：移动构造生成条件](https://eel.is/c++draft/class.copy.ctor#8)、[移动赋值生成条件](https://eel.is/c++draft/class.copy.assign#4)

### 8.4 能从右值构造，也可能选中了拷贝

```cpp
#include <type_traits>

struct CopyOnly {
    CopyOnly() = default;
    CopyOnly(const CopyOnly&) noexcept = default;
};

static_assert(std::is_move_constructible_v<CopyOnly>);
static_assert(std::is_nothrow_move_constructible_v<CopyOnly>);
```

用户声明拷贝构造会影响隐式移动的生成条件，但右值仍可以绑定到拷贝构造的 `const CopyOnly&` 参数。上述特征检查从 `CopyOnly&&` 构造是否成立及其异常性质，单凭结果无法证明类中存在移动构造函数。 [C++ 标准草案：类型特征](https://eel.is/c++draft/meta.unary.prop)

<a id="part9"></a>
## 9. 析构函数与栈展开

### 9.1 析构函数体不会自动决定异常规格

```cpp
#include <type_traits>

void cleanup();

struct Resource {
    ~Resource() {
        cleanup();
    }
};

static_assert(std::is_nothrow_destructible_v<Resource>);
```

`Resource` 没有成员和基类，它的析构函数隐式具有不抛异常的规格。虽然 `cleanup()` 允许抛异常，析构函数的规格仍按隐式析构规则确定。异常若逃出析构函数，会触发终止。

如果某个相关成员或基类的析构允许抛异常，外层析构的隐式规格也会受到影响。虚析构还要满足重写约束。 [C++ 标准草案：析构函数](https://eel.is/c++draft/class.dtor)

### 9.2 栈展开期间的额外规则

```cpp
struct Guard {
    ~Guard() noexcept(false) {
        throw 2;
    }
};

void example() {
    try {
        Guard guard;
        throw 1;
    } catch (...) {
        // 析构异常导致 terminate，无法到达这里
    }
}
```

异常 `1` 导致向处理器展开栈，展开过程中销毁 `guard`，其析构又让异常 `2` 逃出。语言规定这种情况调用 `std::terminate()`。

| 析构情形 | 异常逃出时的结果 |
|---|---|
| 析构具有 `noexcept(true)` 规格 | 终止程序 |
| `noexcept(false)`，局部对象在正常退出作用域时析构 | 可以传播到匹配处理器 |
| `noexcept(false)`，析构由另一异常的栈展开触发 | 终止程序 |

析构内部仍可捕获并处理自己的异常。需要报告关闭资源的失败时，可以通过显式的 `close()` 等操作向调用者报告，让析构承担能够履行的清理责任。 [C++ 标准草案：终止条件](https://eel.is/c++draft/except.terminate)

<a id="part10"></a>
## 10. 函数类型、函数指针与虚函数重写

### 10.1 C++17 的函数类型

```cpp
using MayThrow = void (*)();
using NoThrow = void (*)() noexcept;

void safe() noexcept;
void risky();

void check() {
    MayThrow p = &safe;
    NoThrow q = &safe;

    // NoThrow r = &risky; // 编译错误

    static_assert(!noexcept(p()));
    static_assert( noexcept(q()));
}
```

不抛异常的函数指针可以转换成允许抛异常的函数指针，反向隐式转换不成立。`p` 实际指向 `safe`，但它的静态类型允许传播异常，因此检查结果是 `false`。转换改变可从类型获知的信息，`safe` 自己的异常边界仍然适用。 [C++ 标准草案：函数类型](https://eel.is/c++draft/dcl.fct)、[函数指针转换](https://eel.is/c++draft/conv.fctptr)

### 10.2 自身的异常规格与参数类型重载

```cpp
void work();
void work() noexcept; // 编译错误，声明的异常规格冲突
```

同名同参数的普通函数无法仅凭自身异常规格成为两个重载。声明与定义需要保持兼容的异常规格。

当差异体现在参数的函数指针类型上时，可以形成不同重载。

```cpp
void register_callback(void (*)());
void register_callback(void (*)() noexcept);
```

此处两个函数的参数类型不同。 [C++ 标准草案：对应声明与重载](https://eel.is/c++draft/basic.scope.scope#4)

### 10.3 虚函数重写必须履行基类承诺

```cpp
struct Base {
    virtual void save() noexcept;
    virtual void load();
};

struct Derived : Base {
    void save() noexcept override;
    void load() noexcept override;
};
```

`Derived::save` 必须保持不抛异常的规格。普通重写如果省略 `noexcept` 或写成 `noexcept(false)`，会违反基类接口约束。`load` 可以提供更强的保证。

虚析构函数也受这项规则约束。如果基类虚析构保证不抛异常，派生类析构不能因为新增成员而提供更宽松的异常规格。 [C++ 标准草案：虚函数异常规格](https://eel.is/c++draft/except.spec#5)

<a id="part11"></a>
## 11. 会话中需要精确表述的结论

| 容易产生歧义的说法 | 应当采用的准确理解 |
|---|---|
| noexcept 函数里发生异常就终止 | 异常被内部处理后可以正常返回，异常试图逃出边界才触发相应终止规则 |
| 调用者的 catch 抓不到 | 指位于 noexcept 边界外的处理器，内部匹配处理器可以捕获 |
| noexcept 移动可以保证搬迁完成 | 容器依赖异常不传播的承诺，违规实现可能导致终止 |
| 不写 noexcept 就一定移动失败后丢失旧值 | 常见实现会在可拷贝时采用拷贝，需要结合类型能力和具体操作分析 |
| noexcept 会帮助恢复数据 | 它提供异常传播约定，回滚能力需要操作本身和调用方设计支持 |
| 对象已经被移动就是损坏 | 成功移动后的有效但值未指定状态是允许的，需要另看失败后的保证 |
| 可以 catch 就能继续照常使用容器 | 控制流可恢复与容器数据可恢复是两个问题 |
| unique_ptr 移动会调用 T 的移动构造 | 它转移所有权，T 保持原位置 |
| 开发者总能自由选择异常规格 | 自定义接口需要结合实现决定，标准库和虚函数重写存在既定要求 |
| = default 一定自动推导 noexcept | 构造和赋值的相关规则要求首次声明时默认化，析构另有规则 |
| is_move_constructible 为 true 说明存在移动构造 | 右值构造也可能选中拷贝构造 |

这些澄清是后续答复对早期简略表述的补充，阅读时以正文中带具体前提的结论为准。

<a id="questions"></a>
## 12. 全部技术提问与答复记录

以下按提问顺序记录。原文中的措辞和拼写予以保留，答复使用本文统一后的解释。

<a id="q01"></a>
### 疑问 01 · 总体用法

> 深度解析noexcept的用法

`noexcept` 同时涉及函数异常规格、编译期表达式查询、模板条件声明、容器算法选择、特殊成员函数推导和函数类型。本文第 1 至第 10 节覆盖这些主题，并用后续追问补足边界。

<a id="q02"></a>
### 疑问 02 · 外层 catch 无法捕获是什么意思

当时选中了以下原句。

> 调用者的 catch (...) 捕获不到这个异常，默认的终止处理器会调用 std::abort()。

随后用户提出了这个问题。

> 这句话怎么理解？

异常处理器搜索即将越过 `noexcept` 函数边界时会触发终止，位于外层的处理器无法通过该异常获得控制权。匹配所有异常类型的能力，也受这个传播边界限制。默认终止处理器随后调用 `std::abort()`。详见[第 2 节](#part2)。

<a id="q03"></a>
### 疑问 03 · 普通 f 被 noexcept 函数调用时，内部 catch 能否捕获

> 我提出的疑问是“调用者的catch(...)捕获不到这个异常”，我的理解是外部的f()方法非noexcept，而调用f的方法是noexcept且该方法内部的catch无法捕获到f抛出的异常，此时终止处理器会调用std::abort()。请问我的理解有没有问题？

如果调用 `f` 的 `g` 声明为 `noexcept`，但 `g` 内部确实没有匹配处理器，那么异常到达 `g` 边界时会终止。若 `g` 中包围调用的处理器是 `catch (...)`，它能够捕获 `f` 抛出的 C++ 异常。早期表述里的外层调用者对应 `main`，需要明确具体是哪一层。详见[三层调用示例](#part2)。

<a id="q04"></a>
### 疑问 04 · 怎样检查整条表达式

> 展开讲一下第2条的noexcept(expr)检查整条表达式，是怎么检查的？

编译器解析类型和重载，纳入实参、默认实参、隐式调用及临时对象析构，按语言规则得到编译期布尔值。表达式不执行，合法性仍需检查。短路表达式和嵌套未求值操作数的规则不同。详见[第 3 节](#part3)。

<a id="q05"></a>
### 疑问 05 · 没有显式写出的调用为何参与检查

> 展开解释第三条

当时按紧邻答复的第三条“没有写出来的调用，也会参与检查”展开。`connect(port)` 隐式调用转换函数，`Token{}` 涉及析构，`make_token()` 的返回临时对象在调用者中销毁。这些行为影响完整表达式的异常性质。随后用户另行明确提出泛型代码中的第三条，记录于下一项。详见[第 3 节](#part3)。

<a id="q06"></a>
### 疑问 06 · 泛型代码中的双层 noexcept

> 展开解释3.泛型代码里的 noexcept(noexcept(...))

函数声明后的外层是异常规格，内层是查询运算符。内层结果决定具体模板实例是否允许异常传播。转发包装器需让查询与实际调用使用一致的值类别，并随着新增操作维护条件。纯表达式里的双层运算符另有含义。详见[第 4 节](#part4)。

<a id="q07"></a>
### 疑问 07 · vector 为何关心移动构造的 noexcept

> 展开解释4. 为什么 std::vector 扩容关心移动构造是否 noexcept

扩容需要在新存储中构造多个元素。拷贝便于保留源值，移动可能改变源值，移动到一半失败就难以通用回退。不抛异常的移动为高效搬迁提供可依赖的保证。详见[第 5 节](#part5)。

<a id="q08"></a>
### 疑问 08 · noexcept 移动实际抛异常，是否直接退出程序

> 如果vector存储的对象的移动构造声明为不抛异常，那么当移动构造函数内部出现异常时，异常会在函数边界触发处理机制调用std::terminate吗？这不就直接导致程序退出了？

异常若在内部被处理，移动可以正常结束。异常若试图逃出 `noexcept` 移动构造，就会触发终止。`vector` 依赖的是不传播异常的约定，开发者仍需让实现履行承诺。详见[第 2 节](#part2)和[第 6 节](#part6)。

<a id="q09"></a>
### 疑问 09 · 是否为了避免保留不可预测的对象而终止

> 我可以理解为将移动构造声明为noexcpt是宁可终止程序也不要保留一个不可预测的内存对象吗？

异常逃出就终止，可以作为失败策略理解。但语言触发终止时不会先判断内存或对象是否损坏。即使尚未修改对象，违反异常边界仍会终止。容器场景具体关心的是失败后能否恢复旧值。详见[第 6 节](#part6)。

<a id="q10"></a>
### 疑问 10 · 终止与无法恢复旧值，程序更倾向哪一个

> 我换一种问法，我想弄清楚的是：如果vector扩容时，声明为noexcept的移动构造产生了异常触发程序终止，不声明noexcept的移动构造产生异常并抛出异常中断后续操作且无法恢复原内存中的值。上述两种情况，程序更愿意采取哪一种？采取的愿意是什么呢？

不存在适用于所有应用的统一偏好。是否需要给调用者处理失败的机会，由业务恢复设计和接口约定决定。容器通常还存在可拷贝时保留旧值的路径。只能使用可抛移动时，需要接受对应较弱保证。违反 `noexcept` 的终止规则维护了调用者已经依赖的异常传播约定。详见[第 5 节](#part5)和[第 6 节](#part6)。

<a id="q11"></a>
### 疑问 11 · 声明 noexcept 的目的究竟是什么

> 根据你上述问题的解释，那么移动构造声明为noexcept的目的是什么呢？

主要目的是把实现已经具备的不传播异常性质公开给编译器和标准库，使泛型代码能够使用高效移动，并安排满足异常保证的流程。只转移资源所有权的移动经常能够做到这一点。终止是违反承诺后的处理规则。详见[第 6 节](#part6)。

<a id="q12"></a>
### 疑问 12 · 是否由开发者根据实际情况决定声明

> 根据你上述回答的内容，我是否可以理解为：是否声明为noexcept不是标准强制要求的，而是开发人员根据实际情况决定的，如果开发人员决定相关操作不会抛异常了，那就声明noexcept向编译器说明可以放心使用？

对于用户自定义移动构造，这个理解成立，前提是承诺依据实际实现，并覆盖异常能否逃出函数。内部捕获也可以使函数履行承诺。标准库接口、虚函数重写和隐式异常规格推导还有各自规则。详见[第 6 节](#part6)、[第 8 节](#part8)和[第 10 节](#part10)。

<a id="q13"></a>
### 疑问 13 · vector<unique_ptr<T>> 移动失败怎样处理

> 假如我现在碰到了一个vector<std::unique_ptr<T>>的扩容，如果我无法保证独占指针在移动构造时不会触发异常，因此我对其移动构造函数不声明noexcept，这种情况下如果在迁移时使用移动构造触发了异常，就会被抛出并终止整个迁移过程，且原vector的元素也无法还原了。这总情况该怎么处理呢？

这个具体类型的 `unique_ptr` 移动构造已由标准声明为 `noexcept`，使用者不需要重新决定它的规格。移动转移所有权，`T` 保持原位。默认配置下主要需要处理扩容分配失败，它适用原容器无变化的保证。

如果实际对象是自定义独占指针类或包含其他操作的包装类，需要检查该类型自己的移动实现。真正只能进行可抛移动时，需要通过类型或存储设计提供恢复能力。详见[第 7 节](#part7)。

<a id="q14"></a>
### 疑问 14 · 特殊成员函数、析构函数和函数类型

> 展开解释5. 特殊成员函数、析构函数和函数类型

本问题包括默认化操作的条件推导、首次声明的位置、析构声明抑制隐式移动、析构与栈展开、C++17 函数指针类型、重载及虚函数重写。详见[第 8 节](#part8)、[第 9 节](#part9)和[第 10 节](#part10)。

### 文档整理要求

> 基于上述讨论内容，写一篇详细的noexcept说明文档，要求包含会话中讨论的所有内容，我的所有提问都是我的疑问点所在，都要记录在案。说明文档使用md格式。

本文件按 Markdown 格式交付，保留问题原文、相关解释、代码示例及规则来源。重复的整理请求已合并执行，以本次明确指定的 Markdown 格式为准。

<a id="references"></a>
## 13. 标准条款与实现资料索引

正文中的链接指向支持相关结论的具体条款。标准草案网站会持续更新，本文使用的代码基线和涉及 C++20 的位置已在正文标明。

| 主题 | 资料 |
|---|---|
| 异常规格 | [except.spec](https://eel.is/c++draft/except.spec) |
| noexcept 运算符 | [expr.unary.noexcept](https://eel.is/c++draft/expr.unary.noexcept) |
| 异常匹配与传播 | [except.handle](https://eel.is/c++draft/except.handle) |
| 终止条件 | [except.terminate](https://eel.is/c++draft/except.terminate) |
| 终止处理器 | [exception.terminate](https://eel.is/c++draft/exception.terminate) |
| 实参、隐式转换与完整表达式 | [expr.call](https://eel.is/c++draft/expr.call)、[intro.execution](https://eel.is/c++draft/intro.execution) |
| 临时对象 | [class.temporary](https://eel.is/c++draft/class.temporary) |
| 泛型调用与类型特征 | [func.invoke](https://eel.is/c++draft/func.invoke)、[meta.unary.prop](https://eel.is/c++draft/meta.unary.prop) |
| 移动与条件移动工具 | [forward](https://eel.is/c++draft/forward) |
| vector 异常保证 | [vector.capacity](https://eel.is/c++draft/vector.capacity)、[vector.modifiers](https://eel.is/c++draft/vector.modifiers) |
| 容器类型要求 | [container.alloc.reqmts](https://eel.is/c++draft/container.alloc.reqmts) |
| unique_ptr | [unique.ptr.single.ctor](https://eel.is/c++draft/unique.ptr.single.ctor)、[unique.ptr.single.dtor](https://eel.is/c++draft/unique.ptr.single.dtor) |
| 默认化函数与特殊成员 | [dcl.fct.def.default](https://eel.is/c++draft/dcl.fct.def.default)、[class.copy.ctor](https://eel.is/c++draft/class.copy.ctor)、[class.copy.assign](https://eel.is/c++draft/class.copy.assign) |
| 析构函数 | [class.dtor](https://eel.is/c++draft/class.dtor) |
| 函数类型与转换 | [dcl.fct](https://eel.is/c++draft/dcl.fct)、[conv.fctptr](https://eel.is/c++draft/conv.fctptr) |
| 设计背景 | [WG21 N3050](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2010/n3050.html) |
| 一种标准库实现 | [GCC 14.2 libstdc++ vector.tcc](https://gcc.gnu.org/onlinedocs/gcc-14.2.0/libstdc%2B%2B/api/a00791_source.html) |
