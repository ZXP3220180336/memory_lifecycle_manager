# 03 · 两种解析器所有权设计

[学习路线](README.md) · [unique_ptr 基础](01-unique.md) · [类型与业务实现](../src/demos/01_unique/parserownership.h) · [方法实现](../src/demos/01_unique/parserownership.cpp) · [场景与检查](../src/demos/01_unique/parserdemos.cpp)

打开 **1 unique_ptr** 页，依次运行 **7 · 容器独占持有解析器** 和 **8 · 工厂返回新解析器**。两者使用相同的接口和输入，差别在于谁持有解析器，以及解析器何时销毁。

## 先预测所有者

| 比较项 | 容器独占持有：ParserRegistry | 返回新解析器：ParserFactory |
| --- | --- | --- |
| 容器保存什么 | `unique_ptr<IAlarmParser>` | 返回独占指针的 `Creator` 函数 |
| 什么时候创建对象 | 调用者创建后注册 | 每次执行 `create(type)` 时 |
| 谁拥有解析器 | 注册表的 map 元素 | 调用者接收返回值的 unique_ptr |
| 同类型调用两次 | 复用同一实例 | 两次 create 得到不同实例 |
| 相同类型再次注册 | 替换指针，销毁旧解析器 | 替换创建函数，影响后续 create；不影响已返回产品 |
| 注册表 / 工厂退出 | map 析构，释放持有的解析器 | 释放创建函数，已返回产品仍存在 |
| 最终清理方式 | 元素替换或容器析构 | 调用者 reset、重新赋值或析构 |

独占指针绑定了对象地址和释放责任。移动只交接这份责任，不会移动或复制解析器对象；`parseSpecific()` 只是调用对象，不改变所有权。

## 共用业务输入与多态接口

两个场景都使用以下固定输入，并把真实返回的 `QVariantMap` 输出到日志中：

```json
{"region":"入口","confidence":0.95}
```

```json
{"temperature":38.5,"threshold":37.5}
```

接口与业务方法如下，完整实现额外提供实例编号和生命周期日志：

```cpp
class IAlarmParser
{
public:
    virtual ~IAlarmParser() = default;
    virtual QVariantMap parseSpecific(const QJsonObject &json) const = 0;
    virtual int instanceId() const = 0; // 教学观察用，不是告警业务字段
};
```

`MotionParser` 读取 region / confidence；`TemperatureParser` 读取 temperature / threshold。调用方通过 `IAlarmParser` 统一调用，由虚函数选择具体实现。`unique_ptr` 负责生命周期，虚函数负责多态。

每个具体解析器包含一个 `Resource` 成员，记录实例编号、构造和析构。日志中的一个 Resource 就对应一个实际解析器，不是另建一个无关对象来模拟结果。两场景都应该构造 3 次、析构 3 次、最终存活 0；观察重点是中间的销毁时机。

本例直接使用 `QJsonObject`，没有加入 RawPacket、图片解码或线程，便于集中观察所有权。

## 场景 7：容器独占持有解析器

核心成员和注册方法是：

```cpp
std::map<QString, std::unique_ptr<IAlarmParser>> parsers_;

void ParserRegistry::registerParser(
    QString type, std::unique_ptr<IAlarmParser> parser)
{
    if (!parser)
        throw std::invalid_argument("null parser");

    parsers_[std::move(type)] = std::move(parser);
}
```

这是省略日志的示意代码。按值参数接管调用者交出的对象，移动赋值再把参数的所有权交给 map；参数随后为空，函数返回不会删除刚注册的解析器。

```cpp
ParserRegistry registry(trace);
auto motion = std::make_unique<MotionParser>(trace);

registry.registerParser("motion", std::move(motion));
// motion 为空；同一个 MotionParser 现在归 map 所有。

registry.parse("motion", json);
registry.parse("motion", json);
// 两次都借用 map 内的同一个对象，不创建新解析器。

registry.registerParser("motion", std::make_unique<MotionParser>(trace));
// 新对象先创建；移动赋值释放旧对象，map 接管新对象。
```

按日志顺序观察：

1. 构造 motion #1，调用者拥有它。
2. 注册后调用者指针为空，map 中的编号仍为 #1；没有复制业务对象。
3. 注册 temperature #2。两次 motion 解析都使用 #1，构造 2、析构 0。
4. 构造新的 motion #3，再注册同一个键，#1 当场析构；此时存活 #2、#3。
5. 注册表退出，剩余 map 元素中的独占指针自动删除 #2、#3。无需遍历 delete，也不应依赖两个元素之间的析构顺序。

本例将原对话中“内部保存解析器”的类型命名为 `ParserRegistry`，突出它负责注册、持有和分发。适合无状态、可反复使用，或者希望避免重复创建的解析器。

## 场景 8：工厂返回新解析器

容器改为保存创建函数：

```cpp
using Creator = std::function<std::unique_ptr<IAlarmParser>()>;
std::map<QString, Creator> creators_;

registerCreator("motion", [&trace]() -> std::unique_ptr<IAlarmParser> {
    return std::make_unique<MotionParser>(trace);
});
```

保存 Lambda 时没有执行函数体，因此注册创建函数时构造数仍然为 0。`create()` 找到函数后调用它：

```cpp
std::unique_ptr<IAlarmParser> ParserFactory::create(const QString &type) const
{
    const auto it = creators_.find(type);
    if (it == creators_.end())
        throw std::runtime_error("unregistered alarm type");

    auto parser = it->second(); // 这里才执行 make_unique
    if (!parser)
        throw std::runtime_error("creator returned null");

    return parser; // 返回值优化或隐式移动，不复制解析器
}
```

调用者把独占指针保留在工厂外层：

```cpp
std::unique_ptr<IAlarmParser> first, second;
{
    ParserFactory factory(trace);
    first = factory.create("motion");
    second = factory.create("motion");
} // factory 已析构，两个解析器仍归调用者所有

auto result = first->parseSpecific(json);
auto owner = std::move(first); // first 为空，owner 接管同一实例
owner.reset();                // 删除第一个解析器
// second 在自身作用域结束时自动删除
```

`first = factory.create(...)` 是独占指针的移动赋值，右侧的临时返回值可以直接交出所有权；不是解析器对象的复制赋值。`return parser;` 不需要额外写 `std::move(parser)`。

实际实验还创建了一个 temperature，按以下顺序检查：

1. 注册两个创建函数，构造数为 0。
2. 两次 create("motion") 得到 #1、#2，地址与编号不同；对同一 JSON 的解析结果相同。
3. create("temperature") 得到 #3，返回与容器示例一致的业务结果。
4. 工厂退出，三个产品仍存活，析构数为 0。此后仍能调用 #1 的虚函数。
5. 把 first 移动给 owner，#1 的身份不变；owner.reset() 只销毁 #1，#2、#3 仍存在。
6. 调用者作用域结束，#2、#3 自动销毁，最终构造 3、析构 3、存活 0。

适合每次任务需要独立状态，或调用者需要长期保存、转交解析器的情形。工厂只负责创建，产品何时释放由接收者决定。

## 使用边界

- **基类必须支持正确删除。** 本例通过 `unique_ptr<IAlarmParser>` 的默认删除器删除派生类对象，因此 `IAlarmParser` 有虚析构函数。
- **Trace 必须活得更久。** 创建 Lambda 捕获外层 Trace 的引用，解析器中的 Resource 也引用同一记录器。工厂可以先销毁，但 Trace 必须覆盖工厂以及全部返回产品的生命周期。本例 Trace 由场景运行器持有，满足这一条件。
- **产品不引用工厂。** 当前返回的解析器只依赖长寿命 Trace。如果以后把工厂内部数据的指针或引用传给产品，就不能再仅凭 unique_ptr 推断产品可在工厂销毁后安全使用。
- **替换会让旧借用失效。** 如果保存了注册表中解析器的裸指针或引用，同键替换后不能继续访问旧对象。演示使用实例编号检查身份，不执行悬空访问。
- **独占不等于线程安全。** 其他代码可以借用资源；容器并发修改、对象并发调用是否安全，需要单独设计。
- **失败也有清理路径。** 注册空指针、查找未注册类型、空创建函数和创建函数返回空指针会抛异常；局部独占指针仍按作用域自动清理。本例不执行重复删除等未定义行为。

练习：在运行前预测两种设计中的工厂 / 注册表退出时析构数各是多少；再把调用者的 `reset()` 提前，观察它只影响自己持有的产品，而不会删除其他产品。
