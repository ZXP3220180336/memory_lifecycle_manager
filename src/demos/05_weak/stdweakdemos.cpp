#include "weakdemos.h"

#include <functional>
#include <map>
#include <memory>

namespace weakdemo {

Scenarios stdScenarios()
{
    return {
        {QStringLiteral("1A · std::weak_ptr：弱观察不保活"),
         QStringLiteral("场景：保存两个弱引用，观察唯一共享拥有者自然退出作用域。弱引用不增加强引用计数，也不会让业务对象继续存活。"),
         QStringLiteral("共享拥有者离开作用域时 Resource 析构一次；两个弱引用仍存在但已失效，清空弱引用不会再次析构 Resource。"),
         QStringLiteral("std::weak_ptr<Resource> weak, copy;\n{\n    auto owner = std::make_shared<Resource>(...);\n    weak = owner; copy = weak;\n    // owner.use_count() 仍为 1\n} // owner 析构，Resource 随之析构\n// weak、copy 均已过期\nweak.reset(); copy.reset(); // 不再次析构 Resource"),
         [](Trace &t) {
             std::weak_ptr<Resource> weak;
             std::weak_ptr<Resource> copy;
             {
                 auto owner = std::make_shared<Resource>(t, QStringLiteral("被弱引用观察的资源"));
                 weak = owner;
                 copy = weak;
                 t.log(QStringLiteral("建立并复制弱引用后：owner.use_count=%1")
                           .arg(static_cast<qlonglong>(owner.use_count())));
                 t.check(QStringLiteral("建立及复制弱引用不增加强引用计数"),
                         owner.use_count() == 1 && weak.use_count() == 1
                             && copy.use_count() == 1 && t.created == 1);
                 t.check(QStringLiteral("拥有者存活时两个弱引用尚未过期"),
                         !weak.expired() && !copy.expired() && t.live == 1);
                 t.log(QStringLiteral("即将离开 owner 的作用域，不手动 reset"));
             }

             auto afterOwner = copy.lock();
             t.check(QStringLiteral("局部拥有者自然析构后对象已销毁，弱引用无法提升"),
                     !afterOwner && weak.expired() && copy.expired() && weak.use_count() == 0
                         && t.destroyed == 1 && t.live == 0);
             weak.reset();
             copy.reset();
             t.log(QStringLiteral("清空弱引用只释放观察关系，不会再次销毁业务对象"));
             t.check(QStringLiteral("清空两个弱引用不触发第二次 Resource 析构"),
                     weak.expired() && copy.expired() && t.destroyed == 1 && t.live == 0);
         }},
        {QStringLiteral("2A · std::weak_ptr：lock 暂时保活"),
         QStringLiteral("场景：通过 lock 取得临时共享所有权，随后释放原拥有者。保存并检查 lock 的返回值，在其作用域内安全访问对象。"),
         QStringLiteral("lock 使强引用从 1 变成 2；原拥有者 reset 后仍存活；临时共享指针离开作用域时 Resource 才析构。"),
         QStringLiteral("auto owner = std::make_shared<Resource>(...);\nstd::weak_ptr<Resource> weak = owner;\n{\n    auto current = weak.lock();\n    if (!current) return;\n    owner.reset();\n    current->use(...); // current 保活\n} // current 析构，Resource 随之析构"),
         [](Trace &t) {
             auto owner = std::make_shared<Resource>(t, QStringLiteral("本次访问期间保活的资源"));
             std::weak_ptr<Resource> weak = owner;
             const int originalId = owner->id();
             {
                 auto current = weak.lock();
                 t.check(QStringLiteral("lock 成功取得同一对象的临时强引用"),
                         current && current->id() == originalId && owner.use_count() == 2);
                 if (!current) return;

                 owner.reset();
                 t.check(QStringLiteral("原拥有者释放后临时强引用继续保活"),
                         current.use_count() == 1 && t.live == 1 && t.destroyed == 0);
                 current->use(QStringLiteral("保存的 lock 结果保护本次访问"));
                 t.log(QStringLiteral("即将离开 current 的作用域，释放最后一份共享所有权"));
             }

             auto later = weak.lock();
             t.check(QStringLiteral("临时强引用自然析构后资源销毁，弱引用无法再提升"),
                     !later && weak.expired() && t.destroyed == 1 && t.live == 0);
         }},
        {QStringLiteral("3A · std::weak_ptr：过期快照与安全访问"),
         QStringLiteral("场景：比较默认空弱指针和已过期弱指针。expired 只是检查时的快照；安全访问应保存 lock 的结果并判空。"),
         QStringLiteral("默认空指针 lock 失败；曾经观察到未过期，也不保证之后仍存活；对象销毁后 lock 返回空，本次访问安全跳过。"),
         QStringLiteral("std::weak_ptr<Resource> empty;\nauto unavailable = empty.lock(); // 空\nstd::weak_ptr<Resource> weak = owner;\nbool snapshot = weak.expired(); // 此刻 false\nowner.reset(); // 状态随后改变\nif (auto current = weak.lock()) {\n    current->use(...);\n} else { /* 对象已失效，跳过 */ }"),
         [](Trace &t) {
             std::weak_ptr<Resource> empty;
             auto unavailable = empty.lock();
             t.check(QStringLiteral("默认空弱指针已过期且 lock 返回空"),
                     empty.expired() && !unavailable && t.created == 0);

             auto owner = std::make_shared<Resource>(t, QStringLiteral("快照之后释放的资源"));
             std::weak_ptr<Resource> weak = owner;
             const bool snapshot = weak.expired();
             t.log(QStringLiteral("释放前 expired 快照=%1").arg(snapshot ? "true" : "false"));
             t.check(QStringLiteral("存活时 expired 快照为 false"), !snapshot && t.live == 1);

             // 用明确的顺序展示状态改变，不引入线程或数据竞争。
             owner.reset();
             bool skipped = false;
             if (auto current = weak.lock()) {
                 current->use(QStringLiteral("只在取得有效强引用时访问"));
             } else {
                 skipped = true;
                 t.log(QStringLiteral("lock 返回空：跳过访问，之前的 expired 快照不能保活"));
             }
             t.check(QStringLiteral("先前未过期的快照不能保证后续 lock 成功"),
                     !snapshot && weak.expired() && skipped);
             t.check(QStringLiteral("失效访问被跳过且资源恰好析构一次"),
                     t.created == 1 && t.destroyed == 1 && t.live == 0);
         }},
        {QStringLiteral("4A · std::weak_ptr：回调观察目标"),
         QStringLiteral("场景：回调按值捕获弱引用，分别在目标存活和销毁后调用。整个实验同线程同步执行，回调自身不会延长目标生命周期。"),
         QStringLiteral("第一次调用 lock 成功并访问；释放拥有者后对象立即析构，回调仍存在；第二次调用安全跳过，清空回调不重复析构对象。"),
         QStringLiteral("std::weak_ptr<Resource> weak = owner;\nstd::function<void()> callback = [weak] {\n    if (auto current = weak.lock())\n        current->use(...);\n    else { /* 目标失效，跳过 */ }\n};\ncallback(); // 访问成功\nowner.reset(); // 对象析构\ncallback(); // 安全跳过\ncallback = {};"),
         [](Trace &t) {
             auto owner = std::make_shared<Resource>(t, QStringLiteral("弱回调的目标资源"));
             std::weak_ptr<Resource> weak = owner;
             int executed = 0;
             int skipped = 0;
             // 这些引用捕获只用于同步实验；计数变量和 Trace 比回调活得更久。
             std::function<void()> callback = [weak, &t, &executed, &skipped] {
                 if (auto current = weak.lock()) {
                     ++executed;
                     current->use(QStringLiteral("弱回调取得临时共享所有权后执行"));
                 } else {
                     ++skipped;
                     t.log(QStringLiteral("弱回调发现目标已销毁，本次跳过"));
                 }
             };
             t.check(QStringLiteral("回调按值捕获弱引用不增加目标强引用"), owner.use_count() == 1);

             callback();
             t.check(QStringLiteral("存活时调用成功且返回后临时强引用已释放"),
                     executed == 1 && skipped == 0 && owner.use_count() == 1 && t.live == 1);

             owner.reset();
             t.check(QStringLiteral("回调仍保存但不阻止目标析构"),
                     bool(callback) && weak.expired() && t.destroyed == 1 && t.live == 0);
             callback();
             t.check(QStringLiteral("目标销毁后的第二次调用安全跳过"), executed == 1 && skipped == 1);

             callback = {};
             t.check(QStringLiteral("清空弱回调不额外析构目标"),
                     !callback && t.created == 1 && t.destroyed == 1 && t.live == 0);
         }},
        {QStringLiteral("5A · std::weak_ptr：可失效的弱缓存"),
         QStringLiteral("场景：缓存保存弱引用，客户持有共享指针。存活时复用同一对象；客户全部释放后条目过期，下次请求重新创建。"),
         QStringLiteral("同键首次创建、第二次命中；客户释放后对象析构但条目还在；重新请求生成新 ID，清空缓存也不影响客户持有的新对象。"),
         QStringLiteral("// cache: std::map<QString, std::weak_ptr<Resource>>\nauto get = [&](const QString &key) {\n    if (auto current = cache[key].lock()) return current;\n    auto fresh = std::make_shared<Resource>(...);\n    cache[key] = fresh; return fresh;\n};\nauto a = get(key), b = get(key); // 同一对象\na.reset(); b.reset(); // 对象析构，条目过期\nauto c = get(key); // 新建对象\ncache.clear(); // c 仍保活\nc.reset();"),
         [](Trace &t) {
             std::map<QString, std::weak_ptr<Resource>> cache;
             const QString key = QStringLiteral("alarm");
             int hits = 0;
             int creations = 0;
             auto get = [&](const QString &requestedKey) -> std::shared_ptr<Resource> {
                 const auto found = cache.find(requestedKey);
                 if (found != cache.end()) {
                     if (auto current = found->second.lock()) {
                         ++hits;
                         t.log(QStringLiteral("缓存命中 %1：复用对象 #%2")
                                   .arg(requestedKey).arg(current->id()));
                         return current;
                     }
                     t.log(QStringLiteral("缓存条目 %1 已过期，重新创建").arg(requestedKey));
                 }
                 auto fresh = std::make_shared<Resource>(t, QStringLiteral("弱缓存资源 %1").arg(requestedKey));
                 ++creations;
                 cache[requestedKey] = fresh;
                 return fresh;
             };

             auto first = get(key);
             const int firstId = first->id();
             auto second = get(key);
             t.check(QStringLiteral("同键存活命中同一实例且缓存不增加强引用"),
                     second->id() == firstId && first.use_count() == 2
                         && hits == 1 && creations == 1 && t.created == 1);
             first.reset();
             second.reset();
             t.check(QStringLiteral("所有客户释放后对象销毁但弱缓存条目仍在"),
                     cache.size() == 1 && cache.at(key).expired() && t.destroyed == 1 && t.live == 0);

             auto third = get(key);
             t.check(QStringLiteral("过期条目重新请求后创建新的实例 ID"),
                     third->id() != firstId && creations == 2 && hits == 1
                         && t.created == 2 && t.destroyed == 1 && third.use_count() == 1);
             cache.clear();
             third->use(QStringLiteral("弱缓存清空后，客户仍拥有新对象"));
             t.check(QStringLiteral("清空弱缓存不销毁客户持有的新对象"),
                     cache.empty() && third.use_count() == 1 && t.live == 1 && t.destroyed == 1);

             third.reset();
             t.check(QStringLiteral("最后一个客户释放后两个对象均恰好析构一次"),
                     t.created == 2 && t.destroyed == 2 && t.live == 0);
         }}
    };
}

}
