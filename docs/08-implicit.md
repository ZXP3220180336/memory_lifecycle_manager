# 08 · Qt 隐式共享：值语义、写时复制与数据生命周期

[学习路线](README.md) · [八个场景](../src/demos/07_implicit/implicitdemos.cpp) · [自定义共享值类型](../src/demos/07_implicit/sharedrecord.h) · [数据块实现](../src/demos/07_implicit/sharedrecord.cpp)

打开 **7 · 隐式共享** 页，或运行 `memory_demo --demo 7`。本页使用真实的 QString、QByteArray、QList、QImage 和 QSharedDataPointer，观察复制、只读访问、写入和释放时发生的变化。

前面的共享指针页主要研究“谁共同拥有同一个对象”。本页研究“两个独立的值对象，怎样在保持值独立性的同时暂时共用内部数据”。只读地址用于说明共享状态；最终还要检查修改后的内容，不能只看地址。

## 八个场景与统计范围

| 场景 | 需要观察的行为 | 自定义数据块构造 / 析构 |
| --- | --- | --- |
| 1：QString 值复制 | 副本先共享字符数据；修改副本后与原值分离 | 0 / 0 |
| 2：QByteArray 访问方式 | constData 不分离；data 获取可写指针时已可能分离 | 0 / 0 |
| 3：QList<QString> 分层共享 | const 遍历保留共享；容器层与字符串字符层分别分离 | 0 / 0 |
| 4：函数参数与返回值 | 按值传入便于独立修改，按值返回结果，const 引用只读借用 | 0 / 0 |
| 5：QImage 像素 | constBits 观察共享；写像素触发分离；copy 显式深拷贝 | 0 / 0 |
| 6：自定义 SharedRecord | 外层值复制不复制 Data；首次修改共享数据时真正拷贝 Data | 2 / 2 |
| 7：共享指针对照 | 两份 QSharedPointer 指向同一 QString 对象，独立 QString 保存值快照 | 0 / 0 |
| 8：外部缓冲区 | fromRawData 包装不拥有字节，Qt 写副本时分离，外部字节遵守有效期约定 | 0 / 0 |

界面上的“自定义数据块”只统计第 6 个场景中放置了 Resource 跟踪成员的 Data 实例。八个场景预期计数为 `0、0、0、0、0、2、0、0`；运行本页全部时构造 / 析构各 2 次、最终存活为 0。

**0 不代表没有堆分配。** 内置 QString、QByteArray、QList 和 QImage 的内部数据、日志字符串及辅助对象没有接入这个计数器。页面不读取 Qt 私有引用计数，不统计分配次数，也不根据一次地址变化猜测拷贝了多少字节。表中数字说明预期行为，实际构建和测试结果见[项目验证记录](../README.md#本机验证记录)。

## 工作原理：复制值，暂时共享数据

对普通、由 Qt 管理的可共享数据，可以用下面的示意理解：

```text
复制后：
QString a ─┐
           ├── 字符数据块 "alarm"
QString b ─┘

对 b 进行会修改内容的访问后：
QString a ──── 字符数据块 "alarm"
QString b ──── 新字符数据块 "Alarm"
```

外层 a、b 是两个独立的 C++ 对象。复制通常先复用内部数据；引用计数记录数据块的共享关系。需要写入时，如果该数据仍被其他值使用，Qt 先为当前值分离数据，再进行修改。拥有型共享数据不再被任何值引用时，数据块被释放。[Qt 隐式共享说明](https://doc.qt.io/qt-6.11/implicit-sharing.html)

这一机制称为写时复制（copy-on-write，COW）。它使“复制一个值，然后只改副本”在行为上保持直观，同时让只读副本避免立即复制全部内容。真正写入一个大图像或长数组时，仍可能付出分离、分配和复制的成本；隐式共享不会消除这些成本。

静态字面量数据和外部缓冲区有额外规则，不能把所有 Qt 值都想成一个普通的堆数据块；后面会分别说明。

## 1：QString 的值复制

```cpp
QString original = QString::fromUtf8("alarm");
QString edited = original;

// 只读观察，不主动要求可写字符。
const bool sharedBefore = original.constData() == edited.constData();

edited[0] = QLatin1Char('A');

// original == "alarm"，edited == "Alarm"。
const bool separateAfter = original.constData() != edited.constData();
```

本场景检查两个不同层次：`original` 和 `edited` 是不同的值对象；复制后内部字符地址相同。修改 edited 后检查字符地址分开，而且 original 内容保持不变。

适用场景包括配置快照、界面编辑草稿和数据处理结果。保存一个 QString 值副本，表达的是“保存当时的字符串值”，不要求调用者也跟随之后的修改。

QStringLiteral 在编译期准备字符串数据，避免把字面量当成普通运行时字符串去构造。它仍可参与 QString 的值语义，但其静态存储不能用“普通堆块引用计数变为 0 就释放”完整解释。示例用运行时构造的字符串观察常见共享路径，不建议依据空串或字面量的地址判断内存分配行为。[QStringLiteral 说明](https://doc.qt.io/qt-6.11/qstring.html#QStringLiteral)

## 2：可写访问可能早于实际写入就分离

```cpp
QByteArray original("alarm");
QByteArray edited = original;

const char *readOnly = edited.constData();
// readOnly 与 original.constData() 仍指向相同字节。

char *writable = edited.data();
// 这里已经取得可写访问；本场景中 edited 已与 original 分离。
// 尚未执行 writable[0] = ...，内容仍然相同。

writable[0] = 'A';
// 原数组保持 "alarm"，副本成为 "Alarm"。
```

`data()` 返回的指针可以被任意后续 C++ 代码写入，Qt 无法等到某个裸指针赋值发生时才拦截。因此它在交出可写数据之前保证相应的独立性。实际示例分别检查“调用 data 后内容仍相同”和“地址已经不同”，再写入字节。[QByteArray 数据访问](https://doc.qt.io/qt-6.11/qbytearray.html#data)

需要只读内容时使用 `constData()`、`at()` 或 const 对象上的读取接口。左边写成 `const char *p = array.data();` 并不能改变右边选择了非 const `data()` 这个事实。

取得可写指针之后，应在清楚的短作用域中完成访问。不要先保存可写指针，再复制数组，随后仍通过旧指针写入；复制后的共享关系不会使那个裸指针自动获得 COW 检查能力。对象的修改或释放也可能使已有地址失效。

## 3：容器层和元素层分别共享

`QList<QString>` 至少涉及两个值得区分的层次：QList 保存 QString 元素的存储，以及每个 QString 的字符数据。示意如下：

```cpp
QList<QString> original{
    QString::fromUtf8("motion"),
    QString::fromUtf8("temperature")
};
QList<QString> edited = original;

for (const QString &text : std::as_const(edited)) {
    // 只读处理 text。
}

edited.detach();               // 分离 QList 元素存储。
edited[0][0] = QLatin1Char('M'); // 再修改第一个 QString。
```

外层分离时会复制 QString 元素的值；这些 QString 的字符数据仍可以继续共享。随后修改第一个字符串，才需要让该字符串与原值分离；没有修改的第二个字符串仍可共享字符数据。本场景分别比较容器存储和两个元素的字符地址，再核对原列表内容不变。

`for (const auto &item : list)` 只把循环中的 item 声明为只读引用，范围表达式 list 仍可能选择非 const 的 `begin()` / `end()`。当 list 被共享时，这可能导致不必要的容器分离。`std::as_const(list)` 明确要求 const 遍历路径，C++17 中包含 `<utility>` 即可使用。[Qt 容器与隐式共享迭代器问题](https://doc.qt.io/qt-6.11/containers.html#implicit-sharing-iterator-problem)

隐式共享不会递归克隆任意业务对象。例如 `QList<QSharedPointer<T>>` 的外层分离只复制共享指针，元素仍共同拥有原来的 T；是否复制 T 必须由业务代码决定。

## 4：函数按值传参、按值返回和 const 引用

只读函数可以借用 const 引用：

```cpp
qsizetype textLength(const QString &text)
{
    return text.size();
}
```

要形成独立修改后的结果，可以按值接收：

```cpp
QString withSuffix(QString text)
{
    text.append(QStringLiteral("-checked"));
    return text;
}

QString source = QString::fromUtf8("alarm");
QString result = withSuffix(source);
// source 仍是 "alarm"，result 是 "alarm-checked"。
```

这里传入一个左值 source，参数 text 最初可以与它共享数据。追加内容时 text 独立修改；返回值拥有自己的有效数据，不依赖函数局部变量继续存在。本场景还在修改前观察参数数据地址，以区分“参数值已经构造”和“字符数据已经深拷贝”。

按值并不等于绝对零开销：可能涉及引用计数操作，写入时还可能复制内容。只读且不保存参数时，const 引用通常表达得更明确；需要保存或独立修改时，值参数和返回值很自然。返回局部 QString 值即可，编译器可采用适用的消除复制或移动机制，不需要为了隐式共享而返回局部对象的引用。

## 5：QImage 的像素共享和 copy

```cpp
QImage original(2, 2, QImage::Format_ARGB32);
original.fill(Qt::red);
QImage edited = original;

// constBits 不要求可写像素，用于观察共享。
const bool shared = original.constBits() == edited.constBits();
edited.setPixelColor(0, 0, Qt::blue);
// edited 的一个像素变蓝，original 对应像素仍为红色。

QImage independent = original.copy();
// 内容相同，但已显式复制像素数据。
```

普通值复制适合保留原图并按需修改副本；如果需要马上获得独立的图像数据，可用 `copy()`。本场景对非空图像检查共享前后像素地址、原图与副本的颜色，以及 copy 结果的独立性。[QImage 数据访问与复制](https://doc.qt.io/qt-6.11/qimage.html)

与 QByteArray 类似，非 const `bits()` 需要提供可写像素，会根据共享情况分离；`constBits()` 用于只读访问。不要把裸像素指针保存到可能发生复制、分离、重分配或销毁之后再使用。

此场景的 QImage 自己管理像素内存。`QImage(externalPixels, ...)` 包装外部像素是另一套有效期约定，不能因为复制了 QImage 值就假设外部内存由 Qt 接管。仅有值语义也不能让外部生产者对原始像素的写入自动经过 Qt 的分离逻辑。

## 6：自己实现共享值类型

项目中的 SharedRecord 把业务字段放在继承 `QSharedData` 的 SharedRecordData 内，外层类保存 `QSharedDataPointer<SharedRecordData>`。下文将这个数据类简称为 Data。它的复制构造函数复制业务值，同时为新的数据块建立独立的跟踪记录；不会复制旧 Resource 的对象编号。

使用方式与普通值对象相同：

```cpp
implicitdemo::SharedRecord original(trace, QString::fromUtf8("alarm"), 1);
implicitdemo::SharedRecord edited = original;

edited.setName(edited.name()); // 相同值，仍共享 Data。
edited.setName(QString::fromUtf8("updated")); // 首次实际写入，复制 Data。
edited.setRevision(2);         // 已独占 Data，不需要再复制。
```

setter 的[实际实现](../src/demos/07_implicit/sharedrecord.cpp)是：

```cpp
void SharedRecord::setName(QString name)
{
    if (data_.constData()->name == name)
        return;
    data_->name = std::move(name);
}
```

const getter 通过 `data_.constData()` 读取；在 const 方法中使用相应的 const 解引用重载也不会分离。setter 先通过 `constData()` 比较旧值，避免仅为了判断“新旧值相同”就触发分离；真正执行非 const `data_->name` 时，QSharedDataPointer 按需要复制 Data，再完成赋值。[QSharedDataPointer 说明](https://doc.qt.io/qt-6.11/qshareddatapointer.html)

本场景检查下面的实际生命周期：

1. 构造第一个值时创建 Data #1。
2. 复制外层值后仍只有一块 Data；只读 getter 和设置相同值不新增数据块。
3. 修改副本，调用 Data 的复制构造，产生 Data #2；原值保持不变。
4. 修改已经独立的副本不再次复制 Data。
5. 值对象退出作用域，每块 Data 都在自己的最后一个拥有者释放时析构一次。

这使共享和分离成为可观察的真实构造 / 析构，而非推测内置 Qt 类型的私有引用计数。示例中的 Trace 必须活过所有 SharedRecord 值；这只是日志记录器的有效期要求。

Data 被复制时，各成员按自己的复制语义处理。QString 成员仍可继续共享字符数据；如果 Data 保存裸指针或 QSharedPointer，默认复制也不会自动深拷贝其指向的业务对象。自定义值类型应明确每个字段的所有权，避免意外把可变外部对象当作独立值的一部分。

如果 Data 只在 `.cpp` 中定义，外层类的析构及需要完整 Data 类型的特殊成员函数也应在 `.cpp` 中定义。这样公开头文件可以保留前置声明，不向调用者暴露内部数据布局。

## 7：QSharedPointer 与隐式共享是两层不同的关系

```cpp
auto owner = QSharedPointer<QString>::create(
    QString::fromUtf8("alarm"));
auto alias = owner;
QString snapshot = *owner;

owner->append(QStringLiteral("-changed"));
```

此时：

| 表达式 | 观察到的内容 | 原因 |
| --- | --- | --- |
| `*owner` | alarm-changed | 修改的就是被共同拥有的 QString 对象 |
| `*alias` | alarm-changed | alias 指向同一个 QString 对象 |
| `snapshot` | alarm | snapshot 是独立的 QString 值，写时复制保持其内容 |

owner 与 alias 的复制增加的是对同一个 QString 对象的共同拥有关系；QSharedPointer 本身不会在 `operator->()` 时克隆 QString。snapshot 的复制发生在 QString 值这一层，它与该对象内部的字符数据可以先共享，然后在修改时分离。换成 std::shared_ptr<QString>，这一区别仍然成立。[QSharedPointer 所有权说明](https://doc.qt.io/qt-6.11/qsharedpointer.html)

snapshot 不依赖那个 QString 对象继续存在；它按 QString 自己的规则保持所需字符数据。即使先清空两个共享指针，只要 snapshot 自己仍存活，它仍能继续使用。本场景先修改共享对象，再复制快照，然后再次修改对象，检查两个共享指针看到新值而快照保留旧值。

要共享同一个持续变化的业务对象，可使用共享指针；要交付一个在后续修改中保持独立的字符串、图像或配置值，应先考虑直接传递对应值类型。

## 8：fromRawData 不能替代外部内存管理

`QByteArray::fromRawData()` 直接包装已有字节，不复制、不接管外部缓冲区。包装及其尚未分离的副本存活期间，调用者必须保证原始字节有效，且不从外部修改它们。通过 QByteArray 的修改接口写入时，它会先复制再修改。[fromRawData 的有效期约定](https://doc.qt.io/qt-6.11/qbytearray.html#fromRawData)

安全的时序如下：

```cpp
char external[] = {'a', 'b', 'c'};
QByteArray edited;

{
    QByteArray wrapped = QByteArray::fromRawData(external, 3);
    edited = wrapped;
    // 这里可以只读观察共同引用的外部地址。

    edited[0] = 'A';
    // edited 变成自己拥有的副本；external 仍为 a b c。
} // 最后一个仍引用 external 的包装已结束。

external[1] = 'X';
// 此时外部写合法，且 edited 仍为 "Abc"。
```

本场景遵守这套顺序，不在原始包装仍存活时直接改 external。通过外部裸指针写入不会调用 Qt 成员函数，Qt 也无法拦截它并执行 COW；这正是接口要求调用者保持原缓冲区不变的原因。

该接口也不保证外部数据末尾存在 `'\0'`。把三字节包装当成 C 字符串交给要求零结尾的 API 会有问题；读取时必须遵循明确的长度。

如果需要一个不依赖外部生产者继续持有缓冲区的拥有型快照，可构造 `QByteArray(external, size)` 来复制。仅复制 fromRawData 返回的包装，不会自动把借来的字节变成拥有型存储。

## 使用边界

### const、裸指针、迭代器和视图

只读操作优先选 const 接口。隐式共享容器的复制与迭代器失效规则需要一起考虑；不要持有可写迭代器跨越容器复制和后续分离，再假设它仍绑定原来的容器。完成结构修改后应根据相应类型的规则重新取得迭代器或数据指针。[Qt 的迭代器提醒](https://doc.qt.io/qt-6.11/containers.html#implicit-sharing-iterator-problem)

QStringView 和 QByteArrayView 是非拥有视图，不承担延长源数据寿命的责任。把一个 QString 换成 QStringView 参数可以减少某些转换，但不能把视图当作值快照长期保存；源数据销毁或发生使地址失效的修改后，视图可能悬空。[QStringView](https://doc.qt.io/qt-6.11/qstringview.html)、[QByteArrayView](https://doc.qt.io/qt-6.11/qbytearrayview.html)

### 引用计数原子性与线程安全

Qt 用原子操作维护隐式共享数据的引用计数，但这不等于同一个 QString 或 QImage 对象可被多个线程无锁并发修改。一个线程修改对象，另一个线程同时从同一对象复制或读取，也需要适当同步。[Qt 的线程与隐式共享说明](https://doc.qt.io/qt-6.11/threads-modules.html#threads-and-implicitly-shared-classes)

常见做法是：在安全的同步边界创建或发布值副本，例如使用排队信号参数或受锁保护的队列；之后各线程只操作自己的值对象。底层数据可以起初共享，正常 Qt 修改接口负责按需分离。安全发布、外部缓冲区的稳定性，以及任何绕过 Qt 的裸指针访问仍由应用负责。

本页全部实验在单线程中执行，说明的是值语义和生命周期，没有进行并发压力测试，也不把“测试通过”当成某个业务类已具备线程安全性。

### QObject 与值对象

QObject 本身禁止复制，不具备这里演示的隐式共享值语义。QObject 的 parent、线程归属与 deleteLater 仍遵循[上一专题](07-deferred.md)的规则。业务类含有 QString 成员，也不意味着整个业务类自动拥有 COW；除非外层明确采用 QSharedDataPointer 等机制，否则只会按各成员的语义复制。

## 运行与练习

依次运行本页八个场景，然后运行“本页全部”。可重点对比场景 1 与 7，确认“两个 QString 值”和“两份指向同一 QString 的共享指针”的区别；再对比场景 2 与 3，找出可能意外触发分离的非 const 读取。

1. 只执行 `char *p = copy.data();`，尚未通过 p 写入，为什么地址就可能变化？
2. 为什么 `QList<QString>` 外层已经分离，第二个字符串仍能共享字符数据？
3. 为什么自定义 setter 的相等判断使用 `data_.constData()`，而不是非 const `data_->`？
4. 两个 QSharedPointer 都已清空，为什么独立的 QString 快照还能使用？
5. fromRawData 的外部数据由谁保活？什么时候才允许原生产者重新写入该缓冲区？

截图入口会输出本页汇总 `demo-7.png`，以及 `implicit-string.png`、`implicit-image.png`、`implicit-data.png`、`implicit-shared-pointer.png`、`implicit-external-buffer.png`。这些截图展示运行时的地址、内容和检查结果；地址数值每次运行可以不同，不应硬编码进业务逻辑或测试期望。
