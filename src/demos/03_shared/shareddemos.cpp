#include "shareddemos.h"

#include <functional>
#include <map>
#include <memory>
#include <utility>

namespace shareddemo {
namespace {
// Resource 只记录每个真实业务对象的生命周期；智能指针副本不增加构造数。
struct SharedData
{
    SharedData(Trace &trace, const QString &name, int initialValue)
        : resource(trace, name), value(initialValue) {}
    Resource resource;
    int value;
};

void logOwners(Trace &trace, const QString &step,
               const std::shared_ptr<Resource> &pointer)
{
    // 按 const 引用观察，日志函数自身不会增加强引用计数。
    trace.log(QStringLiteral("%1：use_count=%2")
                  .arg(step).arg(static_cast<qlonglong>(pointer.use_count())));
}

void useByValue(std::shared_ptr<Resource> task, Trace &trace)
{
    logOwners(trace, QStringLiteral("按值参数持有期间"), task);
    trace.check(QStringLiteral("按值传参临时增加一个强引用"), task.use_count() == 2);
    task->use(QStringLiteral("函数参数共同持有，返回时只释放这个引用"));
}

void useByReference(const Resource &task)
{
    task.use(QStringLiteral("引用参数只借用，不参与引用计数"));
}

struct SharedTask : std::enable_shared_from_this<SharedTask>
{
    explicit SharedTask(Trace &trace)
        : resource(trace, QStringLiteral("可取得自身共享引用的任务")) {}
    std::shared_ptr<SharedTask> share() { return shared_from_this(); }
    Resource resource;
};

struct StrongNode
{
    StrongNode(Trace &trace, const QString &name) : resource(trace, name) {}
    Resource resource;
    std::shared_ptr<StrongNode> next;
};

// 在形成循环前建立清理守卫。即使后续日志/检查抛出异常，也会断开循环。
struct CycleCleanup
{
    std::weak_ptr<StrongNode> first;
    ~CycleCleanup()
    {
        if (auto node = first.lock())
            node->next.reset();
    }
};

struct WeakBackNode
{
    WeakBackNode(Trace &trace, const QString &name) : resource(trace, name) {}
    Resource resource;
    std::shared_ptr<WeakBackNode> child;
    std::weak_ptr<WeakBackNode> parent;
};
}

Scenarios scenarios()
{
    return {
        {QStringLiteral("1 · 基本共享：复制、move 与最后一个所有者"),
         QStringLiteral("场景：两个模块共同使用同一资源。复制增加强引用，move 转移已有引用，reset 只释放当前所有权。use_count 仅作本次单线程实验观察，不能用于并发同步。"),
         QStringLiteral("强引用按 1 → 2 → 2 → 1 → 0 变化；对象始终只有一个，最后一个所有者 reset 时析构。"),
         QStringLiteral("auto a = std::make_shared<Resource>(...);\nauto b = a; // 共享同一个对象\nauto c = std::move(b); // b 变空，不增加强引用\na.reset(); // c 仍拥有资源\nc.reset(); // 最后一个强引用释放"),
         [](Trace &t) {
             auto a = std::make_shared<Resource>(t, QStringLiteral("共享解析结果"));
             logOwners(t, QStringLiteral("make_shared 后"), a);
             t.check(QStringLiteral("make_shared 创建一个对象和一个强引用"),
                     t.created == 1 && a.use_count() == 1);

             auto b = a;
             logOwners(t, QStringLiteral("复制后"), a);
             t.check(QStringLiteral("复制共享指针不复制业务对象"),
                     a.get() == b.get() && a.use_count() == 2 && t.created == 1);

             auto c = std::move(b);
             logOwners(t, QStringLiteral("move 后"), c);
             t.check(QStringLiteral("move 转移强引用且源指针为空"),
                     !b && c.get() == a.get() && c.use_count() == 2);

             a.reset();
             logOwners(t, QStringLiteral("第一个所有者 reset 后"), c);
             t.check(QStringLiteral("仍有一个强引用时对象继续存活"),
                     c.use_count() == 1 && t.live == 1 && t.destroyed == 0);
             c->use(QStringLiteral("最后一个所有者仍可访问"));

             c.reset();
             t.check(QStringLiteral("最后一个 reset 使对象恰好析构一次"),
                     !c && t.destroyed == 1 && t.live == 0);
         }},
        {QStringLiteral("2 · 容器与客户：共享数据及替换"),
         QStringLiteral("场景：容器保存共享数据，客户取得独立的 shared_ptr 副本。双方看到同一对象的修改；替换容器条目不会销毁客户仍持有的旧对象。"),
         QStringLiteral("创建旧/新对象各一个；清空容器只释放新对象，客户 reset 后才释放旧对象。共享指针不提供写时复制或业务对象线程安全。"),
         QStringLiteral("cache[\"alarm\"] = std::make_shared<SharedData>(...);\nauto client = cache.at(\"alarm\");\nclient->value = 42; // cache 也看到 42\ncache[\"alarm\"] = std::make_shared<SharedData>(...);\ncache.clear(); // client 仍持有旧对象\nclient.reset();"),
         [](Trace &t) {
             std::map<QString, std::shared_ptr<SharedData>> cache;
             const QString key = QStringLiteral("alarm");
             cache[key] = std::make_shared<SharedData>(t, QStringLiteral("旧缓存数据"), 10);
             auto client = cache.at(key);
             t.check(QStringLiteral("容器与客户副本共同拥有同一对象"),
                     client == cache.at(key) && client.use_count() == 2);

             client->value = 42;
             t.log(QStringLiteral("客户修改 value=42；容器读取 value=%1").arg(cache.at(key)->value));
             t.check(QStringLiteral("共享对象的修改对其他持有者可见"), cache.at(key)->value == 42);

             const int oldId = client->resource.id();
             // 移动赋值新数据，释放对旧数据的所有权
             cache[key] = std::make_shared<SharedData>(t, QStringLiteral("新缓存数据"), 100);
             t.log(QStringLiteral("容器替换为 #%1；客户继续持有 #%2")
                       .arg(cache.at(key)->resource.id()).arg(oldId));
             t.check(QStringLiteral("替换容器条目不销毁客户持有的旧对象"),
                     t.created == 2 && t.live == 2 && t.destroyed == 0
                         && client != cache.at(key) && client->value == 42
                         && cache.at(key)->value == 100 && client.use_count() == 1);

             cache.clear();
             client->resource.use(QStringLiteral("容器清空后客户仍可访问旧对象"));
             t.check(QStringLiteral("清空容器仅释放新对象"), t.live == 1 && t.destroyed == 1);

             client.reset();
             t.check(QStringLiteral("客户释放后新旧对象都已销毁"), t.live == 0 && t.destroyed == 2);
         }},
        {QStringLiteral("3 · 函数与回调：共享引用延长生命周期"),
         QStringLiteral("场景：比较按值传参和只借用引用，再保存一个捕获 shared_ptr 的回调。本实验在同一线程稍后调用回调，不启动异步任务。"),
         QStringLiteral("按值调用临时增加强引用，借用不增加；原指针 reset 后回调继续持有，清空回调才析构。"),
         QStringLiteral("useByValue(owner); // 临时增加强引用\nuseByReference(*owner); // 只借用\nstd::function<void()> callback = [owner] {\n    owner->use(...);\n};\nowner.reset();\ncallback(); // 同步模拟稍后执行\ncallback = {}; // 最后一个所有者释放"),
         [](Trace &t) {
             auto owner = std::make_shared<Resource>(t, QStringLiteral("回调任务数据"));

             useByValue(owner, t);
             t.check(QStringLiteral("按值函数返回后强引用恢复为一"), owner.use_count() == 1);

             useByReference(*owner);
             t.check(QStringLiteral("借用对象不增加强引用"), owner.use_count() == 1 && t.live == 1);

             bool called = false;
             std::function<void()> callback = [owner, &called] {
                 owner->use(QStringLiteral("同一线程稍后执行已保存的回调"));
                 called = true;
             };// lambad表达式捕获的对象是在lambda创建时就传入了，
             // 所以对于按引用捕获的对象需要保证其生命周期，防止对象在被调用期间失效
             t.check(QStringLiteral("回调按值捕获增加一个强引用"), owner.use_count() == 2);

             std::weak_ptr<Resource> observer = owner;
             owner.reset();
             t.check(QStringLiteral("原所有者 reset 后回调仍保活"),
                     !observer.expired() && t.live == 1 && t.destroyed == 0);

             callback();
             t.check(QStringLiteral("稍后调用回调成功且没有新建对象"), called && t.created == 1);
             t.check(QStringLiteral("调用回调成功后回调仍保活"),
                     !observer.expired() && t.live == 1 && t.destroyed == 0);

             callback = {};
             t.check(QStringLiteral("清空回调释放最后一个强引用"),
                     observer.expired() && t.live == 0 && t.destroyed == 1);
         }},
        {QStringLiteral("4 · 自定义删除器：最后一次释放时清理"),
         QStringLiteral("场景：资源需要专用清理策略。删除器与共享所有权一起保存，只在最后一个强引用释放时调用，不因复制指针而重复执行。"),
         QStringLiteral("两个指针共享一个真实 Resource；第一个 reset 不调用删除器，最后一个 reset 调用一次并实际 delete。"),
         QStringLiteral("int calls = 0;\nstd::shared_ptr<Resource> a(new Resource(...),\n    [&calls](Resource *p) { ++calls; delete p; });\nauto b = a;\na.reset(); // 删除器还未执行\nb.reset(); // 删除器执行一次"),
         [](Trace &t) {
             int calls = 0;
             std::shared_ptr<Resource> a(
                 new Resource(t, QStringLiteral("带专用清理策略的资源")),
                 [&calls](Resource *p) noexcept {
                     ++calls;
                     delete p;
                 });

             auto b = a;
             a.reset();
             t.check(QStringLiteral("非最后一个强引用释放不调用删除器"),
                     calls == 0 && t.live == 1 && t.destroyed == 0);

             b->use(QStringLiteral("自定义删除器不影响普通访问"));

             b.reset();
             t.log(QStringLiteral("自定义删除器累计调用 %1 次").arg(calls));
             t.check(QStringLiteral("最后一个强引用调用自定义删除器一次"),
                     calls == 1 && t.destroyed == 1 && t.live == 0);
         }},
        {QStringLiteral("5 · shared_from_this：复用已有控制块"),
         QStringLiteral("场景：被共享管理的对象需要向调用者交出自身的强引用。先用 make_shared 建立所有权，再调用 shared_from_this；不能用 shared_ptr(this) 建立第二套控制块，也不能在构造函数中调用。"),
         QStringLiteral("返回的指针与原指针共用控制块；原指针 reset 后仍可使用；最后一个引用释放时析构一次。"),
         QStringLiteral("struct Task : std::enable_shared_from_this<Task> {\n    auto share() { return shared_from_this(); }\n};\nauto original = std::make_shared<Task>();\nauto retained = original->share();\noriginal.reset(); // retained 保持任务存活\nretained.reset();"),
         [](Trace &t) {
             auto original = std::make_shared<SharedTask>(t);
             auto retained = original->share();
             const bool sameOwner = !original.owner_before(retained)
                 && !retained.owner_before(original);
             t.check(QStringLiteral("shared_from_this 共用已有控制块"),
                     sameOwner && original.get() == retained.get()
                         && original.use_count() == 2 && t.created == 1);

             original.reset();
             retained->resource.use(QStringLiteral("原指针释放后，自身共享引用仍有效"));
             t.check(QStringLiteral("自身共享引用在原指针 reset 后仍保活"),
                     retained.use_count() == 1 && t.live == 1 && t.destroyed == 0);

             retained.reset();
             t.check(QStringLiteral("自身共享引用释放后对象只析构一次"),
                     t.live == 0 && t.destroyed == 1);
         }},
        {QStringLiteral("6 · 强引用环：观察保活并主动拆环"),
         QStringLiteral("场景：两个节点用 shared_ptr 互相引用，外部指针 reset 后仍互相保活。通过 weak_ptr 临时救回节点并断开一条边；实验带清理守卫，不留下泄漏。"),
         QStringLiteral("外部指针清空后存活 2；救回 A 并断开 A→B 后 B 析构；救回指针 reset 后 A 析构。"),
         QStringLiteral("// 清理守卫已建立，异常退出也会拆环\na->next = b; b->next = a;\nstd::weak_ptr<Node> observer = a;\na.reset(); b.reset(); // 环仍保活\nauto rescued = observer.lock();\nrescued->next.reset(); // 断开环，B 析构\nrescued.reset(); // A 析构"),
         [](Trace &t) {
             auto a = std::make_shared<StrongNode>(t, QStringLiteral("强环节点 A"));
             auto b = std::make_shared<StrongNode>(t, QStringLiteral("强环节点 B"));
             CycleCleanup cleanup{a};
             std::weak_ptr<StrongNode> observeA = a;
             std::weak_ptr<StrongNode> observeB = b;
             a->next = b;
             b->next = a;
             t.check(QStringLiteral("互相强引用使每个节点有两个所有者"),
                     a.use_count() == 2 && b.use_count() == 2);
             a.reset();
             b.reset();
             t.log(QStringLiteral("外部指针均为空，环内仍有 %1 个对象存活").arg(t.live));
             t.check(QStringLiteral("强引用环在外部 reset 后仍保活两个节点"),
                     t.live == 2 && t.destroyed == 0
                         && !observeA.expired() && !observeB.expired());

             auto rescued = observeA.lock();
             t.check(QStringLiteral("weak lock 可临时救回仍存活的环节点"),
                     bool(rescued) && rescued.use_count() == 2);
             if (!rescued) return; // cleanup 仍负责兜底清理。

             rescued->next.reset();
             t.check(QStringLiteral("断开强引用边后另一节点立即析构"),
                     observeB.expired() && t.destroyed == 1 && t.live == 1
                         && rescued.use_count() == 1);

             rescued.reset();
             t.check(QStringLiteral("释放救回指针后强引用环全部清理"),
                     observeA.expired() && t.destroyed == 2 && t.live == 0);
         }},
        {QStringLiteral("7 · 弱引用回边：避免循环并安全借用"),
         QStringLiteral("场景：父节点强持有子节点，子节点用 weak_ptr 观察父节点。lock 成功会取得临时强引用，使用期间保活；弱引用自身不延长生命周期。"),
         QStringLiteral("弱回边不增加父节点强引用；临时 lock 在父指针 reset 后保活；临时引用释放后父节点析构，子节点看到过期。"),
         QStringLiteral("parent->child = child;\nchild->parent = parent; // weak_ptr\nauto locked = child->parent.lock();\nparent.reset(); // locked 暂时保活父节点\nlocked.reset(); // 父节点析构\nauto expired = child->parent.lock(); // 空\nchild.reset();"),
         [](Trace &t) {
             auto parent = std::make_shared<WeakBackNode>(t, QStringLiteral("弱回边父节点"));
             auto child = std::make_shared<WeakBackNode>(t, QStringLiteral("弱回边子节点"));
             parent->child = child;
             child->parent = parent;
             t.check(QStringLiteral("弱回边不增加父节点强引用"),
                     parent.use_count() == 1 && child.use_count() == 2);

             auto locked = child->parent.lock();
             t.check(QStringLiteral("lock 成功取得临时强引用"),
                     locked == parent && parent.use_count() == 2);

             parent.reset();
             if (locked) locked->resource.use(QStringLiteral("临时强引用保护本次访问"));
             t.check(QStringLiteral("临时强引用在原父指针 reset 后保活"),
                     bool(locked) && locked.use_count() == 1 && t.live == 2);

             locked.reset();
             t.check(QStringLiteral("临时引用释放后父节点析构且子节点仍存活"),
                     child->parent.expired() && t.destroyed == 1 && t.live == 1
                         && child.use_count() == 1);

             const auto expired = child->parent.lock();
             t.check(QStringLiteral("父节点析构后 weak lock 返回空"), !expired);
             child.reset();
             t.check(QStringLiteral("弱回边结构最终全部清理"), t.destroyed == 2 && t.live == 0);
         }}
    };
}
}
