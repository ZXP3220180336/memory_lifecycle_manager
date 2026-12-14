# 栈展开（Stack Unwinding）详细说明

本文基于 C++ 异常处理讨论整理，围绕对象生命周期、控制流、资源管理和底层实现展开。示例采用 C++17，涉及实现细节时注明平台或 ABI。标准草案链接对应持续更新的在线版本，本文讨论的核心规则适用于 C++17。

## 1. 栈展开的含义

在 C++ 异常处理中，**栈展开是控制权从异常抛出点向匹配的处理器转移时，退出沿途作用域并销毁相关对象的过程**。

可以从三个相互关联的角度理解。

- 控制流沿当前调用链向外传播，寻找能够处理该异常的 `catch`。
- 被退出的作用域中，已经构造完成且仍然存活的自动存储期对象按规则析构。
- 对于被完全退出的函数调用，运行时完成相应的栈帧恢复和控制权转移。

其中，对象的析构顺序为**构造完成顺序的逆序**。如果内层作用域中也有匹配的处理器，展开到该处理器所在位置即可停止。[C++ 标准草案 · 栈展开](https://eel.is/c++draft/except.ctor)

另一个常见语境来自调试器和性能分析工具。工具也会使用 stack unwinding 一词，描述从当前机器状态逐层恢复调用者信息的过程。这时的目的是重建调用链，例如生成 backtrace。阅读资料时，应先根据上下文判断讨论的是异常传播还是调用栈回溯。[GDB 文档 · Backtrace](https://sourceware.org/gdb/current/onlinedocs/gdb.html/Backtrace.html)

## 2. 调用栈与栈帧

### 2.1 一次函数调用需要记录什么

假设有以下调用关系。

```text
main() 调用 middle()
middle() 调用 leaf()
leaf() 正在执行
```

为了在调用结束后继续执行，程序需要保存返回位置、必要的寄存器状态，以及用于当前调用的存储空间。这些信息通常通过栈帧组织。

概念上的调用栈如下，栈顶表示当前最内层的调用。

```text
┌─────────────────────────────┐
│ leaf()     当前执行，栈顶   │
├─────────────────────────────┤
│ middle()   等待 leaf()     │
├─────────────────────────────┤
│ main()     等待 middle()   │
└─────────────────────────────┘
```

这个图表示逻辑调用层次。实际机器代码中的布局受体系结构、调用约定和优化影响。函数内联、尾调用优化、寄存器分配等都可能改变物理栈帧的形态。分析 C++ 清理行为时，应以作用域和对象生命周期为准。

### 2.2 正常返回与异常传播

正常返回时，`leaf()` 完成自身清理，把控制权交回 `middle()` 的调用点之后。随后 `middle()` 可以继续执行剩余语句。

如果 `leaf()` 抛出异常，且匹配的处理器位于 `main()`，控制流将沿着这条调用链向外传播。`leaf()` 与 `middle()` 中尚未执行的普通语句会被跳过，退出作用域所需的析构操作仍按异常规则执行。进入处理器后，如果处理器正常结束，执行位置位于整个 `try`/`catch` 结构之后。[Microsoft Learn · Exceptions and Stack Unwinding in C++](https://learn.microsoft.com/en-us/cpp/cpp/exceptions-and-stack-unwinding-in-cpp?view=msvc-170)

## 3. 完整示例与逐步推演

### 3.1 示例程序

下面的 `Trace` 对象在析构时输出自己的名称，用于观察清理顺序。

```cpp
#include <cstdio>
#include <stdexcept>

struct Trace {
    const char* name;

    ~Trace() noexcept {
        std::puts(name);
    }
};

void leaf() {
    Trace c1{"~c1"};
    Trace c2{"~c2"};

    throw std::runtime_error("read failed");
}

void middle() {
    Trace b{"~b"};

    leaf();

    std::puts("leaf returned");
}

int main() {
    Trace keep{"~keep"};

    try {
        Trace guarded{"~guarded"};
        middle();
    } catch (const std::runtime_error& e) {
        std::puts(e.what());
    }

    std::puts("after catch");
}
```

### 3.2 预期输出

在正常的标准输出条件下，依据语言规则推导出的输出如下。

```text
~c2
~c1
~b
~guarded
read failed
after catch
~keep
```

### 3.3 异常抛出前的状态

此时已经创建了以下对象。

| 所属作用域 | 存活对象 | 当前状态 |
| --- | --- | --- |
| `main()` 外层 | `keep` | 等待内层调用完成 |
| `main()` 的 `try` 块 | `guarded` | 等待 `middle()` 完成 |
| `middle()` | `b` | 等待 `leaf()` 完成 |
| `leaf()` | `c1`、`c2` | 即将抛出异常 |

### 3.4 传播和清理顺序

1. `leaf()` 执行 `throw`，正常执行路径中断。
2. `main()` 中的 `catch (const std::runtime_error& e)` 能够处理该异常。
3. 退出 `leaf()`，先析构后构造的 `c2`，再析构 `c1`。
4. 退出 `middle()`，析构 `b`。`leaf returned` 这一行被跳过。
5. 退出 `main()` 的 `try` 块，析构 `guarded`。
6. 执行匹配的 `catch`，输出 `read failed`。
7. 继续执行 `try`/`catch` 之后的代码，输出 `after catch`。
8. `main()` 正常结束，析构 `keep`。

最后一步属于正常离开 `main()` 时的清理。`keep` 在进入 `catch` 时仍然存活，因为异常处理没有退出它所属的外层作用域。

这一例子同时说明，**栈展开的边界由实际退出的作用域决定**。`main()` 的调用被保留，其内部的 `try` 块已经被退出。具体清理顺序可由对象的构造顺序直接推导。[C++ 标准草案 · 栈展开](https://eel.is/c++draft/except.ctor)

## 4. 同一个函数内也可以发生栈展开

下面是独立片段，沿用上一节的 `Trace` 定义。

```cpp
void same_function() {
    Trace outer{"~outer"};

    try {
        Trace inner{"~inner"};
        throw std::runtime_error("failed");
    } catch (const std::runtime_error&) {
        std::puts("handled");
    }

    std::puts("still in same_function");
}
```

调用这个函数时，预期依次输出以下内容。

```text
~inner
handled
still in same_function
~outer
```

异常发生后，`try` 块退出，`inner` 被析构，控制权转移到同一函数里的 `catch`。整个函数调用仍然存在，`outer` 的生命周期继续保持到函数结束。

因此，可以通过“需要退出哪些作用域”来分析展开，随后再判断是否会退出整个函数调用。

## 5. 匹配的 catch 是怎么确定的

### 5.1 沿动态执行关系寻找处理器

异常传播会检查当前生效的、动态包围抛出点的异常处理结构。若当前层没有匹配处理器，继续向外寻找。

同一个 `try` 后面的多个 `catch`，按源码中的出现顺序匹配。常见规则包括相同类型匹配，以及通过无歧义的公有基类捕获派生类异常。

```cpp
try {
    throw std::runtime_error("disk error");
} catch (const std::runtime_error& e) {
    // 处理 runtime_error 及符合匹配规则的派生类型。
} catch (const std::exception& e) {
    // 处理其他匹配 std::exception 的异常。
} catch (...) {
    // 处理前面的处理器没有匹配到的异常。
}
```

具体类型通常放在基类类型之前。若先写 `catch (const std::exception&)`，它会先匹配 `std::runtime_error`，后面的专用处理器便无法处理这次异常。

异常匹配有专门的语言规则。分析时需要查明实际抛出类型，不能直接套用普通函数调用中的全部隐式转换规则。[C++ 标准草案 · 异常处理器匹配](https://eel.is/c++draft/except.handle)

### 5.2 用引用捕获与重新抛出

常见写法为 `catch (const std::exception& e)`。引用捕获可以保留实际异常对象的动态类型，并避免为按值捕获额外构造一个处理器参数对象。

如果当前层只能补充日志，仍需要让外层处理，可在活动的处理器中使用 `throw;`。

```cpp
try {
    perform_operation();
} catch (const std::exception& e) {
    std::fprintf(stderr, "operation failed: %s\n", e.what());
    throw;
}
```

这里的 `perform_operation()` 由调用方提供。`throw;` 重新抛出正在处理的异常，之后继续寻找外层处理器。如果改写为 `throw e;`，会根据表达式 `e` 的静态类型初始化新的异常对象，可能发生切片。异常对象的存储和生命周期由异常机制管理，处理器通过引用访问时应遵循它的生命周期约束。[C++ 标准草案 · 异常处理器](https://eel.is/c++draft/except.handle)

## 6. 栈展开与 RAII

### 6.1 对象拥有资源

RAII 是 Resource Acquisition Is Initialization 的缩写，通常译为“资源获取即初始化”。它把资源所有权绑定到对象上，通过构造或初始化建立所有权，通过析构释放资源。

| RAII 对象 | 管理的资源 | 生命周期结束时的行为 |
| --- | --- | --- |
| `std::unique_ptr<T>` | 独占拥有的对象 | 使用删除器释放对象 |
| `std::shared_ptr<T>` | 共享拥有的对象 | 释放一份所有权，最后一个所有者销毁对象 |
| `std::vector<T>` | 元素及动态存储 | 销毁元素并释放存储 |
| `std::lock_guard<Mutex>` | 已持有的互斥锁 | 解锁 |
| `std::fstream` | 文件关联资源 | 关闭文件关联并清理流对象资源 |

自动存储期的 RAII 对象在异常路径中析构，其管理的资源也随之得到清理。这样，中间层函数可以让异常继续传播，同时通过局部对象维护资源生命周期。[Microsoft Learn · Object lifetime and resource management](https://learn.microsoft.com/en-us/cpp/cpp/object-lifetime-and-resource-management-modern-cpp?view=msvc-170)

### 6.2 手动清理为什么容易遗漏

下面的函数可以编译，但异常路径会泄漏动态分配的数组。

```cpp
#include <stdexcept>

void manual_cleanup() {
    int* data = new int[1024];

    throw std::runtime_error("processing failed");

    delete[] data;
}
```

抛出异常之后，`delete[] data` 被跳过。局部指针 `data` 本身结束生命周期时，没有自动删除所指数组的所有权语义。

使用 `std::unique_ptr` 可以表达这份所有权。

```cpp
#include <memory>
#include <stdexcept>

void raii_cleanup() {
    auto data = std::make_unique<int[]>(1024);

    throw std::runtime_error("processing failed");
}
```

异常退出函数时，`data` 析构，数组由它的删除器释放。数组位于动态存储中，局部拥有者的析构负责触发清理。分析异常路径时，需要同时考虑对象本身的存储期和它所拥有的资源。[Microsoft Learn · Exceptions and Stack Unwinding in C++](https://learn.microsoft.com/en-us/cpp/cpp/exceptions-and-stack-unwinding-in-cpp?view=msvc-170)

## 7. 构造函数抛出异常时如何清理

### 7.1 只清理已经完成初始化的部分

普通的非委托构造过程中，如果对象初始化因异常失败，完整对象的析构函数不会执行。已经成功初始化的成员和基类子对象会进行清理，尚未完成构造的部分按构造失败规则处理。

下面是另一段完整程序。

```cpp
#include <cstdio>
#include <stdexcept>

struct Part {
    const char* name;

    explicit Part(const char* value) : name(value) {
        std::printf("construct %s\n", name);
    }

    ~Part() noexcept {
        std::printf("destroy %s\n", name);
    }
};

struct Device {
    Part first;
    Part second;

    Device() : first("first"), second("second") {
        throw std::runtime_error("device init failed");
    }

    ~Device() noexcept {
        std::puts("destroy Device");
    }
};

int main() {
    try {
        Device device;
    } catch (const std::exception& e) {
        std::puts(e.what());
    }
}
```

预期输出如下。

```text
construct first
construct second
destroy second
destroy first
device init failed
```

`Device` 的构造没有成功完成，所以输出中没有 `destroy Device`。两个成员已经构造成功，清理顺序为 `second`、`first`。

如果改成 `second` 的构造函数抛出，`second` 自身的完整对象析构函数不会执行，其内部已构造完成的子对象仍需清理，随后清理 `first`。

### 7.2 委托构造的特殊情况

委托构造需要单独分析。如果目标构造函数已经成功完成，随后委托构造函数的函数体抛出异常，就会调用该对象的析构函数。分析“构造失败是否调用析构”时，需要先确认失败发生在哪个构造阶段。[C++ 标准草案 · 构造失败与委托构造](https://eel.is/c++draft/except.ctor)

资源应尽早交给成员 RAII 对象管理。如果构造函数先把资源放进裸指针成员，随后又发生异常，完整对象的析构函数无法承担这次失败路径中的资源释放。

## 8. 析构函数再次抛出异常

### 8.1 异常逃出正在执行的清理

假设原始异常 `A` 正在传播，运行时调用局部对象的析构函数清理资源。该析构函数又以异常 `B` 退出，程序会调用 `std::terminate()`。

下面是行为演示片段，调用 `trigger()` 会触发终止。

```cpp
#include <stdexcept>

struct Dangerous {
    ~Dangerous() noexcept(false) {
        throw std::runtime_error("cleanup failed");
    }
};

void trigger() {
    Dangerous resource;
    throw std::runtime_error("operation failed");
}
```

这个例子显式写了 `noexcept(false)`，用于展示“展开过程中析构又以异常退出”的规则。即使析构函数允许向外传播异常，原始展开期间仍然会因为这次退出调用 `std::terminate()`。

### 8.2 在析构函数内部处理新异常

析构函数内部可以调用可能抛出异常的操作，只要在内部处理好异常，并满足自身异常说明，原来的展开就可以继续。例如，显式执行可能失败的提交、刷新或关闭操作时，可以提供单独的成员函数向调用者报告错误，而析构承担能够安全完成的最终清理。

现代 C++ 中，许多析构函数具有隐式的非抛出异常说明，具体取决于基类和成员析构函数等条件。分析问题时应同时检查析构函数的异常说明与当前是否正在展开。[C++ 标准草案 · std::terminate](https://eel.is/c++draft/except.terminate) [Microsoft Learn · Design for exception safety](https://learn.microsoft.com/en-us/cpp/cpp/how-to-design-for-exception-safety?view=msvc-170)

## 9. noexcept 和未捕获异常形成的边界

### 9.1 异常试图离开 noexcept 函数

`noexcept` 或 `noexcept(true)` 表示函数具有非抛出异常说明。如果异常试图向外越过这个函数的边界，程序会调用 `std::terminate()`。

```cpp
#include <stdexcept>

void service() noexcept {
    throw std::runtime_error("failed");
}

int main() {
    try {
        service();
    } catch (...) {
        // 这次异常越过 service() 边界时已经触发终止。
    }
}
```

`noexcept` 函数仍然可以在内部抛出并捕获异常，只要异常没有逃出该函数。编译器可能对示例中的直接抛出发出警告，但语言定义的执行结果仍是到达边界时终止。[Microsoft Learn · Exception specifications](https://learn.microsoft.com/en-us/cpp/cpp/exception-specifications-throw-cpp?view=msvc-170)

### 9.2 终止前是否会执行所有析构

| 情况 | 结果 | 终止前的展开规则 |
| --- | --- | --- |
| 找到正常可达的匹配处理器 | 清理后进入处理器 | 按作用域退出规则完成必要清理 |
| 找不到匹配处理器 | 调用 `std::terminate()` | 是否展开由实现定义 |
| 异常试图越过 `noexcept` 边界 | 调用 `std::terminate()` | 完全展开、部分展开或完全不展开由实现定义 |
| 展开期间析构函数以新异常退出 | 调用 `std::terminate()` | 终止触发后不再为终止额外执行栈展开 |

因此，依赖析构完成资源管理时，应区分正常异常传播路径和终止路径。已有的析构副作用可能已经发生，后续清理不能一概假定全部执行。[C++ 标准草案 · std::terminate](https://eel.is/c++draft/except.terminate)

## 10. 底层实现如何完成展开

### 10.1 编译器提供展开所需的信息

运行时需要知道当前指令位于哪个函数、调用者状态如何恢复，以及当前执行区域需要执行哪些清理操作。编译器和运行时通过 ABI 约定这些信息的组织方式。

与对象析构相关的清理路径也由编译器根据源码生成。例如，某条可能抛出异常的调用执行时，哪些局部对象已经构造完成，决定了该调用失败后需要运行哪些析构函数。

### 10.2 Itanium C++ ABI 的两阶段处理

采用 Itanium C++ 异常 ABI 的实现通常把过程分为两阶段。

1. **搜索阶段**。从抛出点向外检查各帧，询问语言相关处理逻辑是否存在匹配的处理器。该阶段寻找目标处理位置。
2. **清理阶段**。重新从抛出点向外推进，转入编译器生成的清理入口，执行必要析构，最后进入选定的处理器。

相关术语如下。

| 术语 | 作用 |
| --- | --- |
| unwinder | 按 ABI 遍历和恢复栈帧状态 |
| personality routine | 执行语言相关的匹配和清理决策 |
| landing pad | 接收异常控制转移、执行清理或处理逻辑的代码入口 |
| `_Unwind_RaiseException` | 启动异常传播的底层接口 |
| `_Unwind_Resume` | 完成某段清理后继续展开的底层接口 |

两阶段模型便于在实际清理之前确定处理位置。上述接口属于具体 ABI 层，语言标准规定的是对象生命周期和异常处理的可观察行为。[Itanium C++ ABI · Exception Handling](https://itanium-cxx-abi.github.io/cxx-abi/abi-eh.html)

### 10.3 Windows x64 的展开数据

Windows x64 使用表驱动的展开信息。函数表项及其引用的展开数据描述栈空间分配、非易失寄存器保存等机器状态恢复操作，并在需要时关联异常处理逻辑。相关数据通常位于 `.pdata`、`.xdata` 等节。

因此，在 Windows 工具链中查看汇编、异常表和调用栈时，需要结合 Windows x64 的约定理解。C++ 层面“哪些对象需要析构”的分析仍然从程序作用域和构造状态出发。[Microsoft Learn · x64 exception handling](https://learn.microsoft.com/en-us/cpp/build/exception-handling-x64?view=msvc-170)

## 11. 异常安全与业务状态

### 11.1 资源清理之后，已发生的修改仍可能存在

下面是独立片段。

```cpp
#include <stdexcept>
#include <vector>

void append_then_fail(std::vector<int>& values) {
    values.push_back(42);
    throw std::runtime_error("later step failed");
}
```

假设 `push_back` 已经成功，随后执行显式的 `throw`。调用者捕获异常后，`values` 仍包含刚加入的 `42`。`values` 引用指向调用者拥有的容器，退出这个函数没有销毁该容器，也没有提供撤销这次修改的逻辑。

文件写入、数据库更新、网络发送等同样需要根据操作本身设计失败语义。析构可以释放关联资源，撤销外部效果需要对应的事务、补偿或回滚机制。

### 11.2 常见异常安全保证

| 保证 | 含义 | 与展开的关系 |
| --- | --- | --- |
| 基本保证 | 失败后资源无泄漏，对象不变量仍成立 | RAII 有助于资源清理，还需要维护数据结构状态 |
| 强保证 | 操作失败后保持调用前可观察状态 | 通常需要临时对象、回滚或安全提交策略 |
| 不抛出保证 | 操作完成时不会向外传播异常 | 需要实现行为满足约定 |

`noexcept` 声明为编译器和调用者提供异常说明。如果实现实际上让异常逃出，结果会是终止。设计异常安全时，需要检查整个操作如何修改状态，以及每个可能抛出的位置是否仍满足约定。[Microsoft Learn · Design for exception safety](https://learn.microsoft.com/en-us/cpp/cpp/how-to-design-for-exception-safety?view=msvc-170)

## 12. 几个重要边界

### 12.1 线程之间的异常传递

异常沿着抛出它的线程的当前调用链传播。`std::thread` 工作线程的入口若以未处理异常退出，会调用 `std::terminate()`。调用 `join()` 的线程里包围 `join()` 的 `try`/`catch` 无法直接处理另一个线程中抛出的异常。[C++ 标准草案 · std::terminate](https://eel.is/c++draft/except.terminate)

需要跨线程报告异常时，可以由工作线程捕获，再通过 `std::exception_ptr` 或 promise/future 等机制传递，接收方在自己的线程中重新抛出和处理。传播路径应通过选定的线程通信机制明确建立。

### 12.2 longjmp 与有析构语义的 C++ 对象

在 C++ 中，`setjmp`/`longjmp` 受到额外限制。如果把相应跳转替换成异常抛出与捕获会调用自动存储期对象的非平凡析构函数，则这组 `setjmp`/`longjmp` 的行为未定义。设计拥有 RAII 对象的控制流时，需要遵守这条限制。[C++ 标准草案 · csetjmp](https://eel.is/c++draft/csetjmp.syn)

### 12.3 错误码返回与普通作用域退出

函数返回错误码时，执行的是正常返回路径。调用方决定是否继续、返回或抛出异常。局部对象仍会按照普通作用域退出规则清理。

代码审查中应区分这两种控制流，因为它们决定了哪些调用点之后的语句能够继续执行，以及错误会传播到哪里。

## 13. 调试和性能分析中的 stack unwinding

调试器通过当前程序计数器、栈指针、寄存器和展开信息推导调用者状态，得到调用栈。GDB 的 `bt` 可以显示回溯，`bt full` 还会尝试输出局部变量。

```text
(gdb) bt
#0  leaf()
#1  middle()
#2  main()
```

这些行表示调用关系。实际回溯一般还包含地址、参数、文件名、行号等信息。

分析异常时，断点位置也很重要。在 `catch` 中停下时，中间调用可能已经因展开退出。如果希望观察抛出瞬间的调用链，应使用异常抛出断点，例如 GDB 的异常 catchpoint，或 IDE 提供的“抛出时中断”功能。[GDB 文档 · Backtrace](https://sourceware.org/gdb/current/onlinedocs/gdb.html/Backtrace.html)

## 14. 性能成本如何理解

栈展开的实际成本取决于工具链、调用链深度、异常对象、清理工作以及展开信息的组织方式。异常传播过程中可能涉及异常对象管理、处理器搜索、机器状态恢复和析构调用。

表驱动实现把许多信息放在静态元数据里。正常路径和异常路径的成本分布因此不同。评估时还需要考虑代码体积、元数据大小和缓存行为，结合实际构建配置测量。[Itanium C++ ABI · Exception Handling](https://itanium-cxx-abi.github.io/cxx-abi/abi-eh.html) [Microsoft Learn · x64 exception handling](https://learn.microsoft.com/en-us/cpp/build/exception-handling-x64?view=msvc-170)

## 15. 分析一段代码的操作步骤

1. **确定抛出点**。除了显式 `throw`，还要考虑分配内存、构造对象和被调用函数等潜在抛出位置。
2. **画出当前调用关系**。列出抛出瞬间仍然活动的函数和嵌套作用域。
3. **记录对象的构造状态**。只把已经构造完成、仍然存活的对象加入待分析集合。
4. **寻找匹配处理器**。沿动态包围关系向外检查，并考虑 `noexcept` 或线程入口等边界。
5. **标记需要退出的作用域**。同时标记异常处理之后仍然存在的外层作用域。
6. **按逆序列出析构动作**。区分局部拥有者、动态分配资源以及已完成构造的成员和基类。
7. **检查析构中的失败**。确认清理操作是否可能让异常逃出。
8. **检查业务状态**。确定异常处理后数据是否满足基本保证或更强的约定。
9. **标记后续执行位置**。处理器正常完成后，从整个异常处理结构之后继续。

## 16. 示例使用与验证说明

第 3 节和第 7 节分别是独立的完整程序，保存时应各自放入一个 `.cpp` 文件。其他代码块按正文说明属于独立函数或行为片段，使用时需提供相应调用入口和依赖。

如果使用已配置好的 GCC 或 Clang 开发环境，可以把某个完整程序保存为 `stack_unwinding.cpp` 后执行以下命令。

```powershell
g++ -std=c++17 -Wall -Wextra -O0 -g stack_unwinding.cpp -o stack_unwinding.exe
.\stack_unwinding.exe
```

如果使用 Visual Studio 的 Developer PowerShell，可执行以下命令。

```powershell
cl /std:c++17 /EHsc /W4 /Zi stack_unwinding.cpp /Fe:stack_unwinding.exe
.\stack_unwinding.exe
```

本文预期输出依据代码和语言规则推导。生成文档时，当前环境的命令搜索路径中没有发现 `g++`、`clang++` 或 `cl`，示例尚未经过本地编译运行。
