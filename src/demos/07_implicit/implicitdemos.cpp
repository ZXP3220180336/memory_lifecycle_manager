#include "implicitdemos.h"
#include "sharedrecord.h"

#include <QByteArray>
#include <QColor>
#include <QImage>
#include <QList>
#include <QSharedPointer>
#include <utility>

namespace implicitdemo {
namespace {

QString address(const void *pointer)
{
    return QStringLiteral("0x%1").arg(reinterpret_cast<quintptr>(pointer), 0, 16);
}

void logStorage(Trace &trace, const QString &step, const void *first, const void *second)
{
    trace.log(QStringLiteral("%1：原值地址=%2，副本地址=%3，%4")
                  .arg(step, address(first), address(second),
                       first == second ? QStringLiteral("共享存储")
                                       : QStringLiteral("存储独立")));
}

QString changeByValue(QString value, const QString &caller, Trace &trace)
{
    logStorage(trace, QStringLiteral("按值参数刚进入函数"),
               caller.constData(), value.constData());
    trace.check(QStringLiteral("按值传参先复制 QString 值对象并浅共享字符数据"),
                &value != &caller && value.constData() == caller.constData());

    value.append(QStringLiteral("-parsed"));
    logStorage(trace, QStringLiteral("函数内修改参数后"),
               caller.constData(), value.constData());
    trace.check(QStringLiteral("按值参数写入后与调用者分离且调用者值不变"),
                value.constData() != caller.constData()
                    && caller == QStringLiteral("alarm")
                    && value == QStringLiteral("alarm-parsed"));
    return value;
}

qsizetype inspectByReference(const QString &value, const QString &caller, Trace &trace)
{
    trace.check(QStringLiteral("const 引用参数借用调用者的同一个 QString 对象"),
                &value == &caller && value.constData() == caller.constData());
    trace.log(QStringLiteral("const QString & 只读：值=%1，字符数=%2")
                  .arg(value).arg(value.size()));
    return value.size();
}

}

Scenarios scenarios()
{
    return {
        {QStringLiteral("1 · QString：值复制与写时分离"),
         QStringLiteral("场景：复制文本给另一个模块。两个 QString 是独立值对象，起初共享字符数据，修改副本后各自保留自己的值。"),
         QStringLiteral("复制后 constData 相同；修改副本后地址不同，原值仍为 motion，副本变为 Motion。地址观察不代表公开的引用计数。"),
         QStringLiteral("QString original = QString::fromUtf8(\"motion\");\n"
                        "QString copy = original; // 字符数据浅共享\n"
                        "// 只读观察：original.constData() == copy.constData()\n"
                        "copy[0] = QChar('M'); // 写入触发分离\n"
                        "// original == \"motion\"，copy == \"Motion\""),
         [](Trace &t) {
             const QString original = QString::fromUtf8("motion");
             QString copy = original;
             logStorage(t, QStringLiteral("复制后"), original.constData(), copy.constData());
             t.check(QStringLiteral("两个 QString 值对象起初共享字符数据"),
                     &original != &copy && original.constData() == copy.constData());

             copy[0] = QChar('M');
             logStorage(t, QStringLiteral("副本修改后"), original.constData(), copy.constData());
             t.log(QStringLiteral("原值=%1，副本=%2").arg(original, copy));
             t.check(QStringLiteral("修改副本使字符数据分离"),
                     original.constData() != copy.constData());
             t.check(QStringLiteral("写时分离保持原值不变"),
                     original == QStringLiteral("motion") && copy == QStringLiteral("Motion"));
         }},
        {QStringLiteral("2 · QByteArray：取得可写地址就可能分离"),
         QStringLiteral("场景：向 C 接口提供可写字节缓冲区。constData 只读观察；共享状态下调用 data 取得可写地址，就会先分离，即使尚未写入。"),
         QStringLiteral("constData 不分离；data 返回前已形成独立缓冲区，内容暂时相同；写入副本后原值仍为 alarm。"),
         QStringLiteral("QByteArray original(\"alarm\");\n"
                        "QByteArray copy = original;\n"
                        "const char *readOnly = copy.constData(); // 不分离\n"
                        "char *writable = copy.data(); // 此时已分离，尚未写\n"
                        "writable[0] = 'A'; // original 不变\n"
                        "// 不要为观察地址而调用非 const data()"),
         [](Trace &t) {
             const QByteArray original("alarm");
             QByteArray copy = original;
             const char *readOnly = copy.constData();
             logStorage(t, QStringLiteral("constData 只读后"), original.constData(), readOnly);
             t.check(QStringLiteral("constData 不触发字节缓冲区分离"),
                     original.constData() == readOnly);

             char *writable = copy.data();
             logStorage(t, QStringLiteral("data 返回后、实际写入前"),
                        original.constData(), copy.constData());
             t.check(QStringLiteral("取得可写地址已经分离但内容暂时不变"),
                     writable == copy.constData() && original.constData() != copy.constData()
                         && copy == original && copy == QByteArray("alarm"));

             writable[0] = 'A';
             t.log(QStringLiteral("写入后：原值=%1，副本=%2")
                       .arg(QString::fromUtf8(original), QString::fromUtf8(copy)));
             t.check(QStringLiteral("通过可写地址修改副本不会修改原字节数组"),
                     original == QByteArray("alarm") && copy == QByteArray("Alarm"));
         }},
        {QStringLiteral("3 · QList<QString>：外层与内层分别共享"),
         QStringLiteral("场景：复制文本列表并修改一项。用 std::as_const 遍历避免仅为读取而分离；列表存储和每个 QString 的字符数据分别共享。"),
         QStringLiteral("const 遍历后仍共享列表；修改第 0 项后列表及该字符串分离，第 1 项的字符数据仍共享。"),
         QStringLiteral("QList<QString> copy = original;\n"
                        "for (const auto &text : std::as_const(copy)) {\n"
                        "    // 只读遍历，不触发列表分离\n"
                        "}\n"
                        "copy[0][0] = QChar('M'); // 外层列表与第 0 项分离\n"
                        "// original.at(1).constData() == copy.at(1).constData()"),
         [](Trace &t) {
             const QList<QString> original{
                 QString::fromUtf8("motion"), QString::fromUtf8("temperature")};
             QList<QString> copy = original;
             logStorage(t, QStringLiteral("列表复制后"),
                        original.constData(), copy.constData());
             t.check(QStringLiteral("复制 QList 起初共享外层元素存储"),
                     original.constData() == copy.constData());

             qsizetype totalCharacters = 0;
             for (const QString &text : std::as_const(copy)) {
                 totalCharacters += text.size();
                 t.log(QStringLiteral("const 遍历读到：%1").arg(text));
             }
             t.check(QStringLiteral("std::as_const 遍历没有使列表分离"),
                     original.constData() == copy.constData() && totalCharacters == 17);

             copy[0][0] = QChar('M');
             logStorage(t, QStringLiteral("修改第 0 项后的外层列表"),
                        original.constData(), copy.constData());
             logStorage(t, QStringLiteral("第 0 项字符数据"),
                        original.at(0).constData(), copy.at(0).constData());
             logStorage(t, QStringLiteral("第 1 项字符数据"),
                        original.at(1).constData(), copy.at(1).constData());
             t.check(QStringLiteral("修改元素后外层列表存储分离"),
                     original.constData() != copy.constData());
             t.check(QStringLiteral("被修改字符串的数据分离且原字符串不变"),
                     original.at(0).constData() != copy.at(0).constData()
                         && original.at(0) == QStringLiteral("motion")
                         && copy.at(0) == QStringLiteral("Motion"));
             t.check(QStringLiteral("未修改字符串仍共享字符数据"),
                     original.at(1).constData() == copy.at(1).constData()
                         && original.at(1) == QStringLiteral("temperature")
                         && copy.at(1) == QStringLiteral("temperature"));
         }},
        {QStringLiteral("4 · 函数边界：按值修改与 const 引用只读"),
         QStringLiteral("场景：函数接收文本并返回处理结果。按值参数起初共享字符数据，写入时才分离；const 引用则直接借用调用者的对象。"),
         QStringLiteral("参数入口浅共享；函数修改不会改变调用者；返回值为 alarm-parsed。const 引用只读访问同一个 QString 对象。"),
         QStringLiteral("QString transform(QString value) {\n"
                        "    value.append(\"-parsed\"); // 必要时分离\n"
                        "    return value; // 返回处理后的值\n"
                        "}\n"
                        "qsizetype inspect(const QString &value) { return value.size(); }\n"
                        "QString result = transform(original); // original 不变"),
         [](Trace &t) {
             const QString original = QString::fromUtf8("alarm");
             const qsizetype size = inspectByReference(original, original, t);
             t.check(QStringLiteral("const 引用读取正确且调用者内容不变"),
                     size == 5 && original == QStringLiteral("alarm"));

             const QString result = changeByValue(original, original, t);
             logStorage(t, QStringLiteral("函数返回后的结果"),
                        original.constData(), result.constData());
             t.log(QStringLiteral("调用者=%1，返回值=%2").arg(original, result));
             t.check(QStringLiteral("返回处理后的独立值而调用者保持原值"),
                     original == QStringLiteral("alarm")
                         && result == QStringLiteral("alarm-parsed")
                         && original.constData() != result.constData());
         }},
        {QStringLiteral("5 · QImage：共享像素与显式深复制"),
         QStringLiteral("场景：保留原图并编辑副本。QImage 值复制先共享像素；通过 Qt API 写像素时分离；copy 可主动创建独立图像。"),
         QStringLiteral("复制后 constBits 相同；setPixelColor 后地址不同且原图像素不变；copy 得到内容相同、像素存储独立的图像。"),
         QStringLiteral("QImage copy = original; // 像素浅共享\n"
                        "// original.constBits() == copy.constBits()\n"
                        "copy.setPixelColor(0, 0, QColor(Qt::blue)); // 写时分离\n"
                        "QImage independent = original.copy(); // 显式深复制\n"
                        "// 用 constBits 观察；bits() 会取得可写缓冲区"),
         [](Trace &t) {
             QImage original(2, 2, QImage::Format_ARGB32);
             t.check(QStringLiteral("成功创建本场景使用的图像"), !original.isNull());
             if (original.isNull())
                 return;
             original.fill(QColor(Qt::red));
             QImage copy = original;
             logStorage(t, QStringLiteral("图像复制后"), original.constBits(), copy.constBits());
             t.check(QStringLiteral("QImage 值复制起初共享像素存储"),
                     original.constBits() == copy.constBits());

             copy.setPixelColor(0, 0, QColor(Qt::blue));
             logStorage(t, QStringLiteral("副本写入蓝色像素后"),
                        original.constBits(), copy.constBits());
             t.check(QStringLiteral("Qt 写像素 API 使图像副本分离"),
                     original.constBits() != copy.constBits());
             t.check(QStringLiteral("原图保持红色而副本目标像素变为蓝色"),
                     original.pixelColor(0, 0) == QColor(Qt::red)
                         && copy.pixelColor(0, 0) == QColor(Qt::blue)
                         && copy.pixelColor(1, 1) == QColor(Qt::red));

             const QImage independent = original.copy();
             logStorage(t, QStringLiteral("显式 copy 后"),
                        original.constBits(), independent.constBits());
             t.check(QStringLiteral("copy 显式创建内容相同的独立像素存储"),
                     !independent.isNull() && independent == original
                         && independent.constBits() != original.constBits());
         }},
        {QStringLiteral("6 · QSharedDataPointer：自定义隐式共享值类型"),
         QStringLiteral("场景：SharedRecord 用真实 Data 数据块实现写时复制。const getter 不分离；setter 先只读比较，相同值不分离，实际写入才按需复制。"),
         QStringLiteral("只构造 2 个 Data：初始块和一次分离块。值复制及只读不增块；各块在最后一个值对象释放它时析构，最终存活为 0。"),
         QStringLiteral("SharedRecord a(trace, QString::fromUtf8(\"alarm\"), 1);\n"
                        "SharedRecord b = a; // 共用 Data\n"
                        "b.setName(b.name()); // 先 const 比较，相同值不分离\n"
                        "b.setName(QString::fromUtf8(\"updated\")); // 首次写入复制 Data\n"
                        "b.setRevision(2); // 此时独占 Data，无须再复制\n"
                        "// QSharedDataPointer 自动管理引用计数与 detach"),
         [](Trace &t) {
             {
                 SharedRecord original(t, QString::fromUtf8("alarm"), 1);
                 const int originalId = original.storageId();
                 {
                     SharedRecord copy = original;
                     logStorage(t, QStringLiteral("SharedRecord 值复制后"),
                                original.storageIdentity(), copy.storageIdentity());
                     t.check(QStringLiteral("复制值对象不构造新的 Data"),
                             t.created == 1 && t.live == 1
                                 && original.storageId() == copy.storageId()
                                 && original.storageIdentity() == copy.storageIdentity());

                     const SharedRecord &readOnly = copy;
                     const QString observedName = readOnly.name();
                     const int observedRevision = readOnly.revision();
                     t.check(QStringLiteral("const getter 读取正确且没有分离 Data"),
                             observedName == QStringLiteral("alarm") && observedRevision == 1
                                 && copy.storageId() == originalId && t.created == 1);

                     copy.setName(copy.name());
                     copy.setRevision(copy.revision());
                     t.check(QStringLiteral("相同值 setter 通过 const 比较避免无意义分离"),
                             copy.storageIdentity() == original.storageIdentity()
                                 && t.created == 1 && t.live == 1);

                     copy.setName(QString::fromUtf8("updated"));
                     const int detachedId = copy.storageId();
                     logStorage(t, QStringLiteral("首次实际写入后"),
                                original.storageIdentity(), copy.storageIdentity());
                     t.check(QStringLiteral("首次写入恰好复制一个 Data 并保持原值"),
                             t.created == 2 && t.live == 2 && t.destroyed == 0
                                 && detachedId != originalId
                                 && copy.storageIdentity() != original.storageIdentity()
                                 && original.name() == QStringLiteral("alarm")
                                 && copy.name() == QStringLiteral("updated"));

                     copy.setRevision(2);
                     t.check(QStringLiteral("独占 Data 后继续写入不再复制"),
                             t.created == 2 && copy.storageId() == detachedId
                                 && copy.revision() == 2 && original.revision() == 1);

                     {
                         SharedRecord lastHolder = copy;
                         copy = original; // copy 释放分离块，但 lastHolder 仍持有它。
                         t.log(QStringLiteral("copy 重新共享原块 #%1；lastHolder 仍持有分离块 #%2")
                                   .arg(copy.storageId()).arg(lastHolder.storageId()));
                         t.check(QStringLiteral("释放一个持有者不会销毁另一个值仍持有的 Data"),
                                 t.live == 2 && t.destroyed == 0
                                     && copy.storageId() == originalId
                                     && lastHolder.storageId() == detachedId
                                     && lastHolder.name() == QStringLiteral("updated")
                                     && lastHolder.revision() == 2);
                     }
                     t.check(QStringLiteral("分离块在其最后一个持有者退出作用域时析构"),
                             t.destroyed == 1 && t.live == 1
                                 && original.storageId() == originalId
                                 && copy.storageId() == originalId);
                 }
                 t.check(QStringLiteral("原块仍被 original 持有时继续存活"),
                         t.live == 1 && t.destroyed == 1
                             && original.name() == QStringLiteral("alarm"));
             }
             t.check(QStringLiteral("两个真实 Data 最终各析构一次且无存活数据块"),
                     t.created == 2 && t.destroyed == 2 && t.live == 0);
         }},
        {QStringLiteral("7 · QSharedPointer<QString>：对象共享与数据共享"),
         QStringLiteral("场景：多个模块共同持有同一个 QString 对象。共享指针副本看到同一对象的修改；另行复制出的 QString 值快照才拥有独立的值语义。"),
         QStringLiteral("两个共享指针的对象地址始终相同，修改双方可见；QString 值快照先共享字符数据，随后持有对象写入时与快照分离。"),
         QStringLiteral("auto owner = QSharedPointer<QString>::create(QString::fromUtf8(\"alarm\"));\n"
                        "auto peer = owner; // 同一个 QString 对象\n"
                        "owner->append(\"-shared\"); // peer 也看到修改\n"
                        "QString snapshot = *owner; // 复制出独立的 QString 值对象\n"
                        "owner->append(\"-changed\"); // 内部字符数据与快照分离\n"
                        "// peer 跟随 owner 改变，snapshot 保持自己的值"),
         [](Trace &t) {
             auto owner = QSharedPointer<QString>::create(QString::fromUtf8("alarm"));
             auto peer = owner;
             t.log(QStringLiteral("外层共享对象：owner=%1，peer=%2")
                       .arg(address(owner.data()), address(peer.data())));
             t.check(QStringLiteral("QSharedPointer 副本持有同一个 QString 对象"),
                     owner.data() == peer.data());

             owner->append(QStringLiteral("-shared"));
             t.check(QStringLiteral("修改同一个 QString 对象对两个共享指针均可见"),
                     *owner == QStringLiteral("alarm-shared")
                         && *peer == QStringLiteral("alarm-shared"));

             const QString snapshot = *owner;
             logStorage(t, QStringLiteral("另行复制 QString 值快照后"),
                        owner->constData(), snapshot.constData());
             t.check(QStringLiteral("QString 值快照是另一个对象但起初共享字符数据"),
                     &snapshot != owner.data() && snapshot.constData() == owner->constData());

             owner->append(QStringLiteral("-changed"));
             logStorage(t, QStringLiteral("共享对象再次修改后"),
                        owner->constData(), snapshot.constData());
             t.log(QStringLiteral("owner=%1；peer=%2；值快照=%3").arg(*owner, *peer, snapshot));
             t.check(QStringLiteral("共享指针仍指向同一对象且均看到再次修改"),
                     owner.data() == peer.data()
                         && *owner == QStringLiteral("alarm-shared-changed") && *peer == *owner);
             t.check(QStringLiteral("独立 QString 值快照通过写时分离保持内容不变"),
                     snapshot == QStringLiteral("alarm-shared")
                         && snapshot.constData() != owner->constData());
         }},
        {QStringLiteral("8 · fromRawData：借用外部缓冲区的边界"),
         QStringLiteral("场景：用 QByteArray 包装外部字节而不接管它。包装及未分离副本存在时，外部数据必须保持有效且不被修改；通过 Qt 写副本会分离。"),
         QStringLiteral("包装共享外部地址；Qt 写副本后创建独立存储且外部字节不变。原包装销毁后再外部写，不影响已分离的副本。"),
         QStringLiteral("char buffer[] = {'a', 'l', 'a', 'r', 'm'};\n"
                        "QByteArray owned;\n"
                        "{\n"
                        "    auto borrowed = QByteArray::fromRawData(buffer, sizeof buffer);\n"
                        "    owned = borrowed;\n"
                        "    owned[0] = 'A'; // 分离；buffer 和 borrowed 不变\n"
                        "} // 原包装消失，此后才允许外部修改 buffer\n"
                        "buffer[0] = 'X'; // owned 仍是 \"Alarm\""),
         [](Trace &t) {
             // 声明顺序保证 buffer 比所有包装和副本活得更久。
             // 不带 '\\0'：所有观察都使用已知长度，不按 C 字符串读取。
             char buffer[] = {'a', 'l', 'a', 'r', 'm'};
             QByteArray owned;
             {
                 const QByteArray borrowed = QByteArray::fromRawData(buffer, sizeof buffer);
                 owned = borrowed;
                 t.log(QStringLiteral("外部 buffer=%1；borrowed=%2；副本=%3")
                           .arg(address(buffer), address(borrowed.constData()),
                                address(owned.constData())));
                 t.check(QStringLiteral("fromRawData 及其浅副本共同借用外部缓冲区"),
                         borrowed.constData() == buffer && owned.constData() == buffer
                             && borrowed == QByteArray("alarm"));

                 // 只能经 Qt 写副本；包装还在时直接 buffer[0] = ... 违反接口前提。
                 owned[0] = 'A';
                 logStorage(t, QStringLiteral("通过 Qt API 写副本后"),
                            borrowed.constData(), owned.constData());
                 t.check(QStringLiteral("Qt 写副本分离且没有改变外部缓冲区和原包装"),
                         owned.constData() != buffer && borrowed.constData() == buffer
                             && owned == QByteArray("Alarm") && borrowed == QByteArray("alarm")
                             && QByteArray(buffer, sizeof buffer) == QByteArray("alarm"));
             }

             t.log(QStringLiteral("原包装已销毁，已分离副本自行拥有字节；现在才外部写 buffer"));
             buffer[0] = 'X';
             t.check(QStringLiteral("原包装销毁后可修改外部存储且独立副本保持不变"),
                     QByteArray(buffer, sizeof buffer) == QByteArray("Xlarm")
                         && owned == QByteArray("Alarm") && owned.constData() != buffer);
         }}
    };
}

}
