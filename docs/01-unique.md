# 01 · std::unique_ptr：可转移的独占所有权

[学习路线](README.md) · [基础场景实现](../src/demos/01_unique/uniquedemos.cpp) · [解析器场景实现](../src/demos/01_unique/parserdemos.cpp)

## 原理

unique_ptr 保存资源指针及删除器，没有引用计数。默认删除器用 delete；包装器析构或 reset 时清理当前资源。移动转移所有权，不构造新的业务对象。其他地方可以同步借用地址，但不能自行释放或在所有者销毁后继续使用。

## 按场景操作

1. **局部资源**：预测两个对象的析构顺序。日志应为构造 #1、构造 #2、析构 #2、析构 #1。
2. **失败路径**：同一次点击依次走提前 return 和 throw。注意“析构 #2”在“调用者捕获模拟异常”之前，说明资源由栈展开清理，而不是 catch 手动 delete。
3. **工厂任务**：`createTask()` 返回 unique_ptr；`target = std::move(source)` 后 source 为空，目标指针保存原地址；`acceptTask(std::move(target))` 接管并在返回时销毁。
4. **API 边界**：get 不改所有权。release 使原指针为空但不删除对象；本例立即交给另一个 unique_ptr。替换时新对象先构造，旧对象随后销毁，因此峰值可为 2。reset() 最后清空。
5. **PImpl 成员**：save() 返回时文档仍存活，宿主析构才释放。头文件仅前置声明 Impl，构造和析构在 .cpp 定义。
6. **C 文件资源**：实际使用 tmpfile / fputs / fread；自定义删除器调用 fclose，不使用 delete。关闭次数必须为 1，文件打开或读写失败会显示失败。
7. **容器独占持有解析器**：调用者通过 move 注册解析器，参数再通过 move 存入 map；连续解析复用相同编号。替换 motion 时旧实例立即析构，注册表退出时清理剩余实例。
8. **工厂返回新解析器**：构造工厂只注册创建函数，不创建解析器。两次 create("motion") 生成不同编号，调用者接管返回值。先销毁工厂，外层解析器仍可使用；随后通过 move、reset 和作用域退出观察调用者释放资源。

两个新场景使用同一组 JSON 和真实虚函数调用，最终均应构造 / 析构 3 个解析器，但销毁时机不同。详细代码和逐步预测见 [两种解析器所有权设计](03-parser-ownership.md)。

## 接口表达所有权

```cpp
void use(const Task &task);                 // 借用
std::unique_ptr<Task> create();             // 交出独占所有权
void accept(std::unique_ptr<Task> task);    // 接收独占所有权
```

使用 unique_ptr 成员不会自动让宿主可移动；若显式声明析构函数并希望宿主移动，需要按类的资源约束声明 / 定义移动操作。本例会话没有移动需求，因此没有添加移动接口。

## 注意事项

- `release()` 不是释放内存；没有新所有者接管就会泄漏。
- `delete p.get()` 或两个独占指针接管同一个裸指针会导致重复删除。
- 不得接管局部栈对象或已经由 QObject 父对象管理的对象。
- `unique_ptr<Base>` 默认经 Base* 删除时，基类通常必须有虚析构函数。
- 拥有型智能指针放入 map 后，对象跟随对应元素；替换元素或销毁容器都会释放对象。借用的地址不能跨越这些操作继续使用。
- 工厂返回独占指针后不再拥有产品；产品依赖的数据仍必须有效。本例创建函数引用 Trace，Trace 的寿命必须覆盖工厂及全部返回的解析器。
- 数组使用 `unique_ptr<T[]>`，或者优先考虑带长度的 vector / QByteArray。当前页未单独实现数组实验。
- 自定义删除器必须匹配资源获取 API；真实项目中删除器应不抛异常。
- 指针独占所有权不等于被借用的对象自动线程安全。

练习：将 acceptTask 的参数改成 `const Resource&`，预测它返回后对象是否还存在；去掉 std::move，观察编译器为何拒绝复制。

参考：[C++ unique_ptr 规范](https://eel.is/c++draft/unique.ptr)。
