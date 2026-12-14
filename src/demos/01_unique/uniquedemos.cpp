#include "uniquedemos.h"
#include "parserdemos.h"
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace uniquedemo {
class DocumentSession::Impl
{
public:
    explicit Impl(Trace &trace) : document(trace, QStringLiteral("unique 私有文档")) {}
    Resource document;
};
DocumentSession::DocumentSession(Trace &trace) : impl_(std::make_unique<Impl>(trace)) {}
DocumentSession::~DocumentSession() = default;
void DocumentSession::save() { impl_->document.use(QStringLiteral("保存成员数据")); }

namespace {
std::unique_ptr<Resource> createTask(Trace &t)
{
    return std::make_unique<Resource>(t, QStringLiteral("工厂任务"));
}
void acceptTask(std::unique_ptr<Resource> task)
{
    task->use(QStringLiteral("接收方独占执行，函数返回时销毁"));
}
void borrowTask(const Resource &task) { task.use(QStringLiteral("同步借用，不保留地址")); }
void load(Trace &t, bool fail)
{
    auto p = std::make_unique<Resource>(t, QStringLiteral("加载缓冲区"));
    if (fail) throw std::runtime_error("simulated load failure");
    t.log(QStringLiteral("校验不满足，提前 return"));
    return;
}
struct FileCloser
{
    Trace *trace;
    int *closeCount;
    void operator()(std::FILE *file) const noexcept
    {
        if (file) {
            const int result = std::fclose(file);
            ++*closeCount;
            trace->check(QStringLiteral("fclose 成功"), result == 0);
        }
    }
};
}

Scenarios scenarios()
{
    return {
        {QStringLiteral("1 · 局部资源：作用域自动清理"),
         QStringLiteral("场景：函数中的临时解析器。离开代码块时自动析构，避免遗漏 delete。"),
         QStringLiteral("两个对象逆序析构；构造 2，析构 2，最终存活 0。"),
         QStringLiteral("{\n    auto first = std::make_unique<Resource>(...);\n    auto second = std::make_unique<Resource>(...);\n} // second 先析构，first 后析构"),
         [](Trace &t) {
             {
                 auto first = std::make_unique<Resource>(t, QStringLiteral("解析器"));
                 auto second = std::make_unique<Resource>(t, QStringLiteral("临时数据"));
                 first->use(QStringLiteral("处理数据"));
                 t.check(QStringLiteral("块内两个资源都存活"), t.live == 2);
             }
             t.check(QStringLiteral("作用域结束后全部释放"), t.live == 0);
         }},
        {QStringLiteral("2 · 失败路径：提前返回与异常"),
         QStringLiteral("场景：加载失败或校验提前结束。同一函数分别走 return 和 throw，观察 RAII 清理。"),
         QStringLiteral("先析构再返回调用者；异常时先析构再进入 catch。"),
         QStringLiteral("void load(bool fail) {\n    auto p = std::make_unique<Resource>(...);\n    if (fail) throw std::runtime_error(\"failure\");\n    return;\n} // 两条退出路径都清理"),
         [](Trace &t) {
             load(t, false);
             t.check(QStringLiteral("提前返回已清理"), t.live == 0 && t.destroyed == 1);
             try { load(t, true); }
             catch (const std::runtime_error &) {
                 t.log(QStringLiteral("调用者捕获模拟异常"));
                 t.check(QStringLiteral("进入 catch 前已清理"), t.live == 0 && t.destroyed == 2);
             }
         }},
        {QStringLiteral("3 · 工厂任务：move 转移所有权"),
         QStringLiteral("场景：工厂创建任务，再交给执行函数。所有权转移不会复制或移动业务对象本身。"),
         QStringLiteral("原指针变空；地址与编号不变；接收函数返回后析构 1 次。"),
         QStringLiteral("auto source = createTask();\nauto target = std::move(source);\nacceptTask(std::move(target));\n// source / target 均为空"),
         [](Trace &t) {
             auto source = createTask(t);
             const auto *address = source.get();
             auto target = std::move(source);
             t.check(QStringLiteral("move 后原指针为空"), !source);
             t.check(QStringLiteral("对象地址保持不变"), target.get() == address && t.created == 1);
             acceptTask(std::move(target));
             t.check(QStringLiteral("接收方完成后恰好释放一次"), !target && t.destroyed == 1);
         }},
        {QStringLiteral("4 · API 边界：get / release / reset"),
         QStringLiteral("场景：同步借用对象、把所有权交给另一个管理器、替换旧资源。release 本身不释放内存。"),
         QStringLiteral("get 后仍归原指针；release 后仍存活；接管后 reset 删除旧对象。"),
         QStringLiteral("borrowTask(*p); // p.get() 也只借用\nResource *raw = p.release(); // 不 delete\nstd::unique_ptr<Resource> next(raw);\nnext = std::make_unique<Resource>(...);\nnext.reset();"),
         [](Trace &t) {
             auto p = createTask(t);
             auto *borrowed = p.get();
             borrowTask(*borrowed);
             t.check(QStringLiteral("get 不转移所有权"), p.get() == borrowed && t.destroyed == 0);
             Resource *raw = p.release();
             const bool releasedAlive = !p && t.live == 1 && t.destroyed == 0;
             // 立即交给新的 RAII 所有者，避免裸指针期间的异常泄漏。
             std::unique_ptr<Resource> next(raw);
             t.check(QStringLiteral("release 不销毁对象"), releasedAlive);
             next = std::make_unique<Resource>(t, QStringLiteral("替换资源"));
             t.check(QStringLiteral("替换时旧对象销毁"), t.created == 2 && t.destroyed == 1 && t.live == 1);
             next.reset();
             t.check(QStringLiteral("reset 后为空且全部释放"), !next && t.live == 0);
         }},
        {QStringLiteral("5 · 文档会话：成员与 PImpl"),
         QStringLiteral("场景：控制器独占私有实现。构造与析构放在 .cpp，头文件仅前置声明 Impl。"),
         QStringLiteral("save 返回后成员仍存活；会话析构时成员释放。"),
         QStringLiteral("class DocumentSession {\n    class Impl;\n    std::unique_ptr<Impl> impl_;\npublic:\n    ~DocumentSession(); // 在 .cpp 中 = default\n};"),
         [](Trace &t) {
             {
                 DocumentSession session(t);
                 session.save();
                 t.check(QStringLiteral("方法返回后成员仍存活"), t.live == 1);
             }
             t.check(QStringLiteral("宿主析构时成员被释放"), t.live == 0 && t.destroyed == 1);
         }},
        {QStringLiteral("6 · C 资源：自定义 fclose 删除器"),
         QStringLiteral("场景：管理 C FILE*。实际创建临时文件并读写，再由自定义删除器 fclose；不写入用户文件。"),
         QStringLiteral("文件读写内容一致；离开作用域时 fclose 恰好执行一次。此场景不构造 Resource。"),
         QStringLiteral("using File = std::unique_ptr<std::FILE, FileCloser>;\nFile file(std::tmpfile(), FileCloser{...});\nif (!file) { /* 处理创建失败 */ }\nstd::fputs(\"RAII\", file.get());\n// 析构调用 fclose，而不是 delete"),
         [](Trace &t) {
             int closes = 0;
             {
                 std::unique_ptr<std::FILE, FileCloser> file(std::tmpfile(), FileCloser{&t, &closes});
                 t.check(QStringLiteral("临时文件创建成功"), bool(file));
                 if (!file) return;
                 const bool written = std::fputs("RAII", file.get()) >= 0 && std::fflush(file.get()) == 0;
                 std::rewind(file.get());
                 char text[5]{};
                 const auto bytes = std::fread(text, 1, 4, file.get());
                 t.check(QStringLiteral("C 文件读写成功"), written && bytes == 4 && QByteArray(text) == "RAII");
             }
             t.check(QStringLiteral("自定义删除器恰好调用一次"), closes == 1);
         }},
        parserRegistryScenario(),
        parserFactoryScenario()
    };
}
}
