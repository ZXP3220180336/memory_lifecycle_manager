#include "scopeddemos.h"
#include <stdexcept>

namespace scopeddemo {
class DocumentSession::Impl
{
public:
    explicit Impl(Trace &trace) : document(trace, QStringLiteral("scoped 私有文档")) {}
    Resource document;
};
DocumentSession::DocumentSession(Trace &trace) : impl_(new Impl(trace)) {}
DocumentSession::~DocumentSession() = default;
void DocumentSession::save() { impl_->document.use(QStringLiteral("保存成员数据")); }

namespace {
void load(Trace &t, bool fail)
{
    QScopedPointer<Resource> p(new Resource(t, QStringLiteral("局部解析器")));
    if (fail) throw std::runtime_error("simulated parse failure");
    t.log(QStringLiteral("校验不满足，提前 return"));
    return;
}
// 模拟 SDK 句柄及配对 API；closeHandle 内实际释放内存。
struct Handle { Trace *trace; int *closes; };
Handle *openHandle(Trace &trace, int &closes)
{
    auto *handle = new Handle{&trace, &closes};
    trace.log(QStringLiteral("openHandle：获取模拟 SDK 句柄"));
    return handle;
}
void closeHandle(Handle *handle)
{
    if (!handle) return;
    ++*handle->closes;
    handle->trace->log(QStringLiteral("closeHandle：释放模拟 SDK 句柄"));
    delete handle;
}
struct HandleCleanup
{
    static void cleanup(Handle *handle) { closeHandle(handle); }
};
}

Scenarios scenarios()
{
    return {
        {QStringLiteral("1 · 局部解析器：作用域自动清理"),
         QStringLiteral("场景：不需要转移所有权的局部辅助对象。QScopedPointer 不能复制，也不能移动。"),
         QStringLiteral("两个对象逆序析构；构造 2，析构 2，最终存活 0。"),
         QStringLiteral("{\n    QScopedPointer<Resource> first(new Resource(...));\n    QScopedPointer<Resource> second(new Resource(...));\n} // second 先析构\n// auto copy = first;         // 不可编译\n// auto moved = std::move(first); // 不可编译"),
         [](Trace &t) {
             {
                 QScopedPointer<Resource> first(new Resource(t, QStringLiteral("解析器")));
                 QScopedPointer<Resource> second(new Resource(t, QStringLiteral("临时数据")));
                 first->use(QStringLiteral("执行解析"));
                 t.check(QStringLiteral("块内两个资源都存活"), t.live == 2);
             }
             t.check(QStringLiteral("作用域结束后全部释放"), t.live == 0);
         }},
        {QStringLiteral("2 · 失败路径：提前返回与异常"),
         QStringLiteral("场景：解析流程中存在多个退出点。无需在每个 return 或 catch 中手写 delete。"),
         QStringLiteral("return 和 throw 都清理局部对象；catch 观察到存活数为 0。"),
         QStringLiteral("void load(bool fail) {\n    QScopedPointer<Resource> p(new Resource(...));\n    if (fail) throw std::runtime_error(\"failure\");\n    return;\n}"),
         [](Trace &t) {
             load(t, false);
             t.check(QStringLiteral("提前返回已清理"), t.live == 0 && t.destroyed == 1);
             try { load(t, true); }
             catch (const std::runtime_error &) {
                 t.log(QStringLiteral("调用者捕获模拟异常"));
                 t.check(QStringLiteral("进入 catch 前已清理"), t.live == 0 && t.destroyed == 2);
             }
         }},
        {QStringLiteral("3 · 替换配置：data / reset"),
         QStringLiteral("场景：借用配置对象后重新加载。data 只借用，reset 接管新对象并销毁旧对象。"),
         QStringLiteral("借用后原对象仍存活；替换后只剩新对象；reset() 最终清空。"),
         QStringLiteral("QScopedPointer<Resource> p(new Resource(...));\nResource *borrowed = p.data();\nborrowed->use(...);\np.reset(new Resource(...));\n// borrowed 已失效，不能再访问\np.reset();"),
         [](Trace &t) {
             QScopedPointer<Resource> p(new Resource(t, QStringLiteral("旧配置")));
             Resource *borrowed = p.data();
             borrowed->use(QStringLiteral("同步读取配置"));
             t.check(QStringLiteral("data 不转移所有权"), p.data() == borrowed && t.destroyed == 0);
             p.reset(new Resource(t, QStringLiteral("新配置")));
             t.check(QStringLiteral("reset 删除旧配置"), t.destroyed == 1 && t.live == 1);
             p.reset();
             t.check(QStringLiteral("reset 后为空且全部释放"), p.isNull() && t.live == 0);
         }},
        {QStringLiteral("4 · 文档会话：成员与 PImpl"),
         QStringLiteral("场景：Qt 控制器持有固定私有实现。构造、析构均在实现文件定义，保证 Impl 完整。"),
         QStringLiteral("方法退出不销毁成员；会话退出时释放私有实现和其中的文档。"),
         QStringLiteral("class DocumentSession {\n    class Impl;\n    QScopedPointer<Impl> impl_;\npublic:\n    DocumentSession();\n    ~DocumentSession(); // 在 .cpp 中定义\n};"),
         [](Trace &t) {
             {
                 DocumentSession session(t);
                 session.save();
                 t.check(QStringLiteral("方法返回后成员仍存活"), t.live == 1);
             }
             t.check(QStringLiteral("宿主析构时成员被释放"), t.live == 0 && t.destroyed == 1);
         }},
        {QStringLiteral("5 · SDK 资源：静态 cleanup 策略"),
         QStringLiteral("场景：第三方 API 要求 open/close 配对。使用模拟 SDK 演示静态 cleanup(T*) 策略。"),
         QStringLiteral("抛出异常后自动调用 closeHandle，恰好一次。此场景不构造 Resource。"),
         QStringLiteral("struct HandleCleanup {\n    static void cleanup(Handle *p) { closeHandle(p); }\n};\nQScopedPointer<Handle, HandleCleanup> handle(openHandle(...));\n// 析构时调用 SDK 关闭 API"),
         [](Trace &t) {
             int closes = 0;
             try {
                 QScopedPointer<Handle, HandleCleanup> handle(openHandle(t, closes));
                 t.check(QStringLiteral("业务处理中句柄未关闭"), closes == 0 && !handle.isNull());
                 throw std::runtime_error("simulated SDK failure");
             } catch (const std::runtime_error &) {
                 t.log(QStringLiteral("捕获模拟 SDK 业务异常"));
             }
             t.check(QStringLiteral("异常路径关闭句柄一次"), closes == 1);
         }}
    };
}
}
