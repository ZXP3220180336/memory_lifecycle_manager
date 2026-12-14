#include "qshareddemos.h"
#include <QEnableSharedFromThis>
#include <QSharedPointer>
#include <QWeakPointer>
#include <functional>
#include <utility>

namespace qshareddemo {
namespace {
struct SharedData
{
    SharedData(Trace &trace, QString name, int initial)
        : resource(trace, std::move(name)), value(initial) {}
    Resource resource;
    int value;
};

void borrow(const Resource &resource)
{
    resource.use(QStringLiteral("同步借用引用，不保存所有权"));
}

void shareForCall(QSharedPointer<Resource> resource)
{
    resource->use(QStringLiteral("按值参数临时共同拥有；返回时释放这一份强引用"));
}

class SharedTask final : public QEnableSharedFromThis<SharedTask>
{
public:
    explicit SharedTask(Trace &trace)
        : resource(trace, QStringLiteral("QEnableSharedFromThis 任务")) {}
    QSharedPointer<SharedTask> acquireSelf() { return sharedFromThis(); }
    Resource resource;
};

struct StrongNode
{
    StrongNode(Trace &trace, QString name) : resource(trace, std::move(name)) {}
    Resource resource;
    QSharedPointer<StrongNode> next;
};

// 在建立强引用环之前安装。记录检查若抛异常，栈展开仍会断开环路。
// 自身仅持弱引用，不会成为额外的强所有者。
struct CycleBreaker
{
    QWeakPointer<StrongNode> first;
    QWeakPointer<StrongNode> second;
    ~CycleBreaker()
    {
        if (auto node = first.toStrongRef())
            node->next.clear();
        if (auto node = second.toStrongRef())
            node->next.clear();
    }
};

struct WeakNode
{
    WeakNode(Trace &trace, QString name) : resource(trace, std::move(name)) {}
    Resource resource;
    QSharedPointer<WeakNode> child;
    QWeakPointer<WeakNode> parent;
};
}

Scenarios scenarios()
{
    return {
        {QStringLiteral("1 · 共同持有：copy / move / clear"),
         QStringLiteral("场景：两个模块共同持有普通资源。复制共享所有权，move 交接一份所有权，clear 仅释放当前这份。Qt 无公开 use_count，使用真实存活与析构记录。"),
         QStringLiteral("复制不复制 Resource；move 后源指针为空；最后一个强引用 clear 才析构；构造 1 / 析构 1。"),
         QStringLiteral("auto first = QSharedPointer<Resource>::create(...);\n"
                        "auto second = first; // 共同拥有同一个对象\n"
                        "auto third = std::move(second);\n"
                        "auto weak = first.toWeakRef();\n"
                        "first.clear(); // third 仍拥有对象\n"
                        "third.clear(); // 最后一个强引用，析构\n"
                        "// weak.toStrongRef() 此时返回空指针"),
         [](Trace &t) {
             auto first = QSharedPointer<Resource>::create(t, QStringLiteral("Qt 共享资源"));
             auto second = first;

             t.check(QStringLiteral("复制后地址相同且只构造一个资源"),
                     first.data() == second.data() && t.created == 1 && t.live == 1);

             auto third = std::move(second);
             const auto *address = first.data();
             t.check(QStringLiteral("move 后源指针为空且目标地址不变"),
                     second.isNull() && third.data() == address);

             auto observer = first.toWeakRef();
             first.clear();
             t.check(QStringLiteral("clear 一份后对象仍可提升且没有析构"),
                     !observer.toStrongRef().isNull() && t.live == 1 && t.destroyed == 0);
             third->use(QStringLiteral("最后一个持有者仍可使用"));

             third.clear();
             t.check(QStringLiteral("最后一个强引用释放后弱引用无法提升"),
                     observer.toStrongRef().isNull() && t.live == 0 && t.destroyed == 1);
         }},
        {QStringLiteral("2 · 缓存与客户：替换不影响旧持有者"),
         QStringLiteral("场景：QMap 保存共享数据，客户复制一份指针。通过客户修改 payload，缓存看到同一变化；替换缓存条目后，客户继续拥有旧数据。"),
         QStringLiteral("共享指针不会对 payload 写时复制；缓存的新旧对象可同时存活；各自最后一个持有者释放时析构，共 2 个资源。"),
         QStringLiteral("QMap<QString, QSharedPointer<Data>> cache;\n"
                        "cache.insert(\"alarm\", QSharedPointer<Data>::create(...));\n"
                        "auto client = cache.value(\"alarm\");\n"
                        "client->value = 42; // cache 看到相同变化\n"
                        "cache.insert(\"alarm\", QSharedPointer<Data>::create(...));\n"
                        "cache.clear(); // 新对象释放，client 保留旧对象\n"
                        "client.clear(); // 旧对象释放"),
         [](Trace &t) {
             QMap<QString, QSharedPointer<SharedData>> cache;
             const auto key = QStringLiteral("alarm");
             cache.insert(key, QSharedPointer<SharedData>::create(t, QStringLiteral("Qt 缓存旧数据"), 10));
             auto client = cache.value(key);
             auto oldObserver = client.toWeakRef();
             client->value = 42;
             t.log(QStringLiteral("客户将 value 改为 42；缓存读到 value=%1").arg(cache.value(key)->value));
             t.check(QStringLiteral("客户与缓存共享同一对象，修改没有复制 payload"),
                     cache.value(key).data() == client.data() && cache.value(key)->value == 42 && t.created == 1);

             cache.insert(key, QSharedPointer<SharedData>::create(t, QStringLiteral("Qt 缓存新数据"), 99));
             auto newObserver = cache.value(key).toWeakRef();
             t.check(QStringLiteral("替换条目后新旧对象同时存活，客户仍读取旧值"),
                     cache.value(key).data() != client.data() && client->value == 42 &&
                     cache.value(key)->value == 99 && t.live == 2 && t.destroyed == 0);

             cache.clear();
             t.check(QStringLiteral("缓存清空仅释放新对象，旧对象由客户保活"),
                     newObserver.toStrongRef().isNull() && !oldObserver.toStrongRef().isNull() &&
                     t.destroyed == 1 && t.live == 1);
             client->resource.use(QStringLiteral("缓存已清空，客户继续读取旧数据"));
             client.clear();
             t.check(QStringLiteral("客户释放后旧对象也销毁"),
                     oldObserver.toStrongRef().isNull() && t.destroyed == 2 && t.live == 0);
         }},
        {QStringLiteral("3 · 参数与回调：保存强引用延长生命"),
         QStringLiteral("场景：引用参数只借用，按值参数临时共同拥有；保存的回调按值捕获共享指针。稍后在同一线程同步调用，演示捕获保活，不启动线程。"),
         QStringLiteral("原指针和按值参数结束后，回调仍保活；回调执行完仍持有捕获；清空回调才析构，构造 1 / 析构 1。"),
         QStringLiteral("auto owner = QSharedPointer<Resource>::create(...);\n"
                        "borrow(*owner); // 仅引用\n"
                        "shareForCall(owner); // 按值，共享所有权\n"
                        "std::function<void()> job = [owner] { owner->use(...); };\n"
                        "owner.clear(); // job 仍持有\n"
                        "job(); // 同一线程，稍后同步执行\n"
                        "job = {}; // 释放捕获，最后一个强引用结束"),
         [](Trace &t) {
             auto owner = QSharedPointer<Resource>::create(t, QStringLiteral("Qt 回调数据"));
             auto observer = owner.toWeakRef();
             borrow(*owner);
             shareForCall(owner);
             t.check(QStringLiteral("借用和按值调用返回后原持有者仍有效"),
                     !owner.isNull() && t.live == 1 && t.destroyed == 0);

             bool executed = false;
             std::function<void()> job = [owner, &executed] {
                 owner->use(QStringLiteral("保存的回调稍后同步使用数据"));
                 executed = true;
             };

             owner.clear();
             t.check(QStringLiteral("原指针清空后回调捕获继续保活"),
                     !observer.toStrongRef().isNull() && t.destroyed == 0);

             job();
             t.check(QStringLiteral("调用回调不会自动清除捕获"), executed && t.live == 1 && t.destroyed == 0);

             job = {};
             t.check(QStringLiteral("清空回调后最后一个强引用释放"),
                     observer.toStrongRef().isNull() && t.destroyed == 1 && t.live == 0);
         }},
        {QStringLiteral("4 · 自定义删除器：最后一份才清理"),
         QStringLiteral("场景：资源需要专门清理入口。删除器保存在共享所有权中，复制指针不重复注册清理；本例计数后实际 delete Resource。"),
         QStringLiteral("清空第一份不触发删除器；清空最后一份触发一次；弱引用不保活，构造 1 / 析构 1。"),
         QStringLiteral("int calls = 0;\n"
                        "QSharedPointer<Resource> first(new Resource(...),\n"
                        "    [&calls](Resource *p) { ++calls; delete p; });\n"
                        "auto second = first;\n"
                        "first.clear(); // calls == 0\n"
                        "second.clear(); // calls == 1"),
         [](Trace &t) {
             int calls = 0;
             QSharedPointer<Resource> first(new Resource(t, QStringLiteral("Qt 自定义清理资源")),
                                            [&calls](Resource *resource) {
                                                ++calls;
                                                delete resource;
                                            });
             auto second = first;
             auto observer = first.toWeakRef();
             first.clear();
             t.check(QStringLiteral("还有强持有者时删除器未执行"), calls == 0 && t.live == 1 && t.destroyed == 0);
             second.clear();
             t.log(QStringLiteral("删除器调用次数=%1").arg(calls));
             t.check(QStringLiteral("最后一份释放时删除器与资源析构各执行一次"),
                     calls == 1 && t.created == 1 && t.destroyed == 1 && t.live == 0 &&
                     observer.toStrongRef().isNull());
         }},
        {QStringLiteral("5 · sharedFromThis：共享已有所有权"),
         QStringLiteral("场景：任务向调用者提供自己的共享指针。公开继承 QEnableSharedFromThis，先由 QSharedPointer 管理，再调用 sharedFromThis；不从 this 新建所有权。"),
         QStringLiteral("返回指针与原指针指向同一对象；清空原指针不析构；清空返回值才析构，构造 1 / 析构 1。"),
         QStringLiteral("class Task : public QEnableSharedFromThis<Task> {\n"
                        "public: QSharedPointer<Task> self() { return sharedFromThis(); }\n"
                        "};\n"
                        "auto owner = QSharedPointer<Task>::create(...);\n"
                        "auto self = owner->self();\n"
                        "owner.clear(); // self 保活\n"
                        "self.clear(); // 最后一个强引用释放"),
         [](Trace &t) {
             auto owner = QSharedPointer<SharedTask>::create(t);
             auto observer = owner.toWeakRef();
             auto self = owner->acquireSelf();
             t.check(QStringLiteral("sharedFromThis 返回相同对象且没有新建 Resource"),
                     !self.isNull() && self.data() == owner.data() && t.created == 1);
             owner.clear();
             t.check(QStringLiteral("原指针清空后返回值继续保活"),
                     !observer.toStrongRef().isNull() && t.live == 1 && t.destroyed == 0);
             self->resource.use(QStringLiteral("通过 sharedFromThis 返回的持有者使用任务"));
             self.clear();
             t.check(QStringLiteral("最后一份释放后对象只析构一次"),
                     observer.toStrongRef().isNull() && t.destroyed == 1 && t.live == 0);
         }},
        {QStringLiteral("6 · 强引用环：观察后主动断环"),
         QStringLiteral("场景：A、B 用强引用互相指向。外部指针清空后仍互相保活；通过弱观察者临时取得强引用并断环。建链前安装清理 guard，演示不遗留泄漏。"),
         QStringLiteral("外部清空后存活 2；主动断开一条边后两个节点依次释放；最终构造 2 / 析构 2。"),
         QStringLiteral("auto a = QSharedPointer<Node>::create(...);\n"
                        "auto b = QSharedPointer<Node>::create(...);\n"
                        "auto weak = a.toWeakRef();\n"
                        "CycleBreaker guard{a.toWeakRef(), b.toWeakRef()};\n"
                        "a->next = b; b->next = a;\n"
                        "a.clear(); b.clear(); // 两个节点仍存活\n"
                        "auto rescue = weak.toStrongRef();\n"
                        "rescue->next.clear(); // 主动断环，B 释放\n"
                        "rescue.clear(); // A 释放"),
         [](Trace &t) {
             auto a = QSharedPointer<StrongNode>::create(t, QStringLiteral("Qt 强环节点 A"));
             auto b = QSharedPointer<StrongNode>::create(t, QStringLiteral("Qt 强环节点 B"));
             auto observeA = a.toWeakRef();
             auto observeB = b.toWeakRef();
             CycleBreaker guard{observeA, observeB};
             a->next = b;
             b->next = a;
             a.clear();
             b.clear();
             t.check(QStringLiteral("外部清空后强引用环仍保活两个节点"),
                     !observeA.toStrongRef().isNull() && !observeB.toStrongRef().isNull() &&
                     t.created == 2 && t.live == 2 && t.destroyed == 0);
             auto rescue = observeA.toStrongRef();
             t.check(QStringLiteral("弱观察者能临时取得环中节点"), !rescue.isNull());
             if (rescue)
                 rescue->next.clear();
             t.check(QStringLiteral("断开 A 到 B 的边后 B 释放，救援指针保留 A"),
                     observeB.toStrongRef().isNull() && !observeA.toStrongRef().isNull() &&
                     t.destroyed == 1 && t.live == 1);
             rescue.clear();
             t.check(QStringLiteral("释放救援指针后环路全部清理，无遗留泄漏"),
                     observeA.toStrongRef().isNull() && observeB.toStrongRef().isNull() &&
                     t.destroyed == 2 && t.live == 0);
         }},
        {QStringLiteral("7 · 弱反向边：观察与临时保活"),
         QStringLiteral("场景：父节点强持有子节点，子节点用 QWeakPointer 观察父节点。toStrongRef 成功后获得临时强引用；临时指针清空后，弱反向边不会阻止父节点销毁。"),
         QStringLiteral("临时强引用延长父节点生命；释放后父节点销毁、子节点反向提升失败；最后清理子节点，构造 2 / 析构 2。"),
         QStringLiteral("parent->child = child;\n"
                        "child->parent = parent.toWeakRef();\n"
                        "auto temporary = child->parent.toStrongRef();\n"
                        "parent.clear(); // temporary 暂时保活\n"
                        "temporary.clear(); // 父节点销毁\n"
                        "// child->parent.toStrongRef() 返回空\n"
                        "child.clear(); // 子节点销毁"),
         [](Trace &t) {
             auto parent = QSharedPointer<WeakNode>::create(t, QStringLiteral("Qt 父节点"));
             auto child = QSharedPointer<WeakNode>::create(t, QStringLiteral("Qt 子节点"));
             auto observeParent = parent.toWeakRef();
             auto observeChild = child.toWeakRef();
             parent->child = child;
             child->parent = parent.toWeakRef();
             auto temporary = child->parent.toStrongRef();
             t.check(QStringLiteral("弱反向边成功提升为父节点的临时强引用"),
                     !temporary.isNull() && temporary.data() == parent.data());
             parent.clear();
             t.check(QStringLiteral("清空原父指针后临时强引用让两个节点继续存活"),
                     t.live == 2 && t.destroyed == 0 && !observeParent.toStrongRef().isNull());
             if (temporary)
                 temporary->resource.use(QStringLiteral("临时强引用作用域内安全使用父节点"));
             temporary.clear();
             t.check(QStringLiteral("弱反向边不保活，父节点销毁后提升失败"),
                     observeParent.toStrongRef().isNull() && child->parent.toStrongRef().isNull() &&
                     t.destroyed == 1 && t.live == 1);
             child.clear();
             t.check(QStringLiteral("释放子节点后两个对象都已销毁"),
                     observeChild.toStrongRef().isNull() && t.destroyed == 2 && t.live == 0);
         }}
    };
}
}
