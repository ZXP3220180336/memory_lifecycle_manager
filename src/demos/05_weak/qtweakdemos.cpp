#include "weakdemos.h"
#include <QMap>
#include <QSharedPointer>
#include <QWeakPointer>
#include <functional>

namespace weakdemo {

Scenarios qtScenarios()
{
    return {
        {QStringLiteral("1B · QWeakPointer：弱观察不保活"),
         QStringLiteral("场景：弱指针及其副本观察资源。唯一共享指针自然退出内层作用域；弱指针仍存在，但不会阻止对象析构。"),
         QStringLiteral("owner 退出作用域即析构资源；弱引用提升失败；清空弱引用不重复析构。构造 1 / 析构 1。"),
         QStringLiteral("QWeakPointer<Resource> weak, copy;\n"
                        "{\n"
                        "    auto owner = QSharedPointer<Resource>::create(...);\n"
                        "    weak = owner.toWeakRef();\n"
                        "    copy = weak; // 只复制观察关系\n"
                        "} // 最后一个共享指针析构，资源销毁\n"
                        "auto current = copy.toStrongRef(); // 空\n"
                        "weak.clear(); copy.clear(); // 不再析构资源"),
         [](Trace &t) {
             QWeakPointer<Resource> weak;
             QWeakPointer<Resource> copy;
             {
                 auto owner = QSharedPointer<Resource>::create(t, QStringLiteral("Qt 弱观察资源"));
                 weak = owner.toWeakRef();
                 copy = weak;
                 t.log(QStringLiteral("建立两个弱观察者；不模拟 Qt 未公开的强引用计数"));
                 t.check(QStringLiteral("弱引用复制后仍只构造一个资源"),
                         !weak.isNull() && !copy.isNull() && t.created == 1 &&
                         t.live == 1 && t.destroyed == 0);
                 owner->use(QStringLiteral("唯一共享拥有者即将自然退出作用域"));
             }
             auto current = copy.toStrongRef();
             t.check(QStringLiteral("共享指针退出作用域后资源销毁，弱副本无法提升"),
                     current.isNull() && weak.isNull() && copy.isNull() &&
                     t.live == 0 && t.destroyed == 1);
             weak.clear();
             copy.clear();
             t.check(QStringLiteral("清空剩余弱引用不会再次析构资源"),
                     t.created == 1 && t.destroyed == 1 && t.live == 0);
         }},
        {QStringLiteral("2B · QWeakPointer：提升后临时保活"),
         QStringLiteral("场景：toStrongRef 成功后得到临时共享指针。原 owner 清空后，这份强引用仍保护对象；临时指针退出作用域才释放。"),
         QStringLiteral("owner.clear 后资源存活；temporary 退出块后资源析构；弱指针随后提升失败。构造 1 / 析构 1。"),
         QStringLiteral("auto owner = QSharedPointer<Resource>::create(...);\n"
                        "auto weak = owner.toWeakRef();\n"
                        "{\n"
                        "    auto temporary = weak.toStrongRef();\n"
                        "    owner.clear();\n"
                        "    if (temporary) temporary->use(...); // 临时保活\n"
                        "} // 最后一个强引用退出作用域，资源析构\n"
                        "auto later = weak.toStrongRef(); // 空"),
         [](Trace &t) {
             auto owner = QSharedPointer<Resource>::create(t, QStringLiteral("Qt 临时保活资源"));
             auto weak = owner.toWeakRef();
             const int originalId = owner->id();
             {
                 auto temporary = weak.toStrongRef();
                 t.check(QStringLiteral("提升成功且取得原资源实例"),
                         temporary && temporary->id() == originalId && t.created == 1);
                 owner.clear();
                 t.check(QStringLiteral("清空原 owner 后临时强引用仍保活"),
                         owner.isNull() && temporary && t.live == 1 && t.destroyed == 0);
                 if (temporary)
                     temporary->use(QStringLiteral("在临时共享指针作用域内访问资源"));
                 t.log(QStringLiteral("即将退出临时共享指针作用域"));
             }
             auto later = weak.toStrongRef();
             t.check(QStringLiteral("临时强引用退出作用域后析构，弱指针不能再提升"),
                     later.isNull() && t.live == 0 && t.destroyed == 1);
         }},
        {QStringLiteral("3B · QWeakPointer：失效检查与安全访问"),
         QStringLiteral("场景：空弱指针不能提升；isNull 仅反映检查时的状态。检查后释放 owner，再次提升会失败，访问应以保留的提升结果为准。"),
         QStringLiteral("初始空指针提升失败；存活时快照为非空；销毁后提升失败并安全跳过。构造 1 / 析构 1。"),
         QStringLiteral("QWeakPointer<Resource> empty;\n"
                        "auto missing = empty.toStrongRef(); // 空\n"
                        "auto owner = QSharedPointer<Resource>::create(...);\n"
                        "auto weak = owner.toWeakRef();\n"
                        "bool wasAlive = !weak.isNull(); // 只是快照\n"
                        "owner.clear();\n"
                        "if (auto current = weak.toStrongRef())\n"
                        "    current->use(...);\n"
                        "else\n"
                        "    skip(); // 不能依据 wasAlive 继续访问"),
         [](Trace &t) {
             QWeakPointer<Resource> empty;
             auto missing = empty.toStrongRef();
             t.check(QStringLiteral("默认空弱指针提升失败且没有创建资源"),
                     empty.isNull() && missing.isNull() && t.created == 0);

             auto owner = QSharedPointer<Resource>::create(t, QStringLiteral("Qt 状态快照资源"));
             auto weak = owner.toWeakRef();
             const bool wasAlive = !weak.isNull();
             t.check(QStringLiteral("owner 持有资源时 isNull 快照为 false"), wasAlive);
             owner.clear();

             bool accessed = false;
             bool skipped = false;
             if (auto current = weak.toStrongRef()) {
                 current->use(QStringLiteral("仅在本次提升成功时访问"));
                 accessed = true;
             } else {
                 t.log(QStringLiteral("此前快照为存活，本次提升已失败：安全跳过访问"));
                 skipped = true;
             }
             t.check(QStringLiteral("旧快照不保活：本次提升失败且未访问对象"),
                     wasAlive && weak.isNull() && skipped && !accessed &&
                     t.created == 1 && t.destroyed == 1 && t.live == 0);
         }},
        {QStringLiteral("4B · QWeakPointer：回调观察目标"),
         QStringLiteral("场景：保存的回调按值捕获弱指针。同一线程先在对象存活时执行，再在对象销毁后执行；每次调用都提升并判空。"),
         QStringLiteral("第一次执行成功，第二次安全跳过；回调仍保存时资源已析构；清空回调不重复析构。构造 1 / 析构 1。"),
         QStringLiteral("auto owner = QSharedPointer<Resource>::create(...);\n"
                        "auto weak = owner.toWeakRef();\n"
                        "std::function<void()> job = [weak] {\n"
                        "    if (auto current = weak.toStrongRef())\n"
                        "        current->use(...);\n"
                        "    else\n"
                        "        skip();\n"
                        "};\n"
                        "job(); // 同线程同步执行，目标存活\n"
                        "owner.clear(); // 回调的弱引用不保活\n"
                        "job(); // 同线程同步执行，跳过失效目标\n"
                        "job = {};"),
         [](Trace &t) {
             auto owner = QSharedPointer<Resource>::create(t, QStringLiteral("Qt 弱回调目标"));
             auto weak = owner.toWeakRef();
             int executed = 0;
             int skipped = 0;
             std::function<void()> job = [weak, &t, &executed, &skipped] {
                 if (auto current = weak.toStrongRef()) {
                     current->use(QStringLiteral("回调本次提升成功，临时保活并执行"));
                     ++executed;
                 } else {
                     t.log(QStringLiteral("回调仍存在，但目标已销毁：本次跳过"));
                     ++skipped;
                 }
             };

             job();
             t.check(QStringLiteral("目标存活时回调成功执行一次"),
                     executed == 1 && skipped == 0 && t.live == 1 && t.destroyed == 0);
             owner.clear();
             t.check(QStringLiteral("回调仍被保存，但弱捕获不阻止目标析构"),
                     bool(job) && weak.isNull() && t.live == 0 && t.destroyed == 1);
             job();
             t.check(QStringLiteral("目标失效后回调安全跳过，执行次数不增加"),
                     executed == 1 && skipped == 1 && t.created == 1 && t.destroyed == 1);
             job = {};
             t.check(QStringLiteral("清空回调不重复析构目标"),
                     !job && t.created == 1 && t.destroyed == 1 && t.live == 0);
         }},
        {QStringLiteral("5B · QWeakPointer：缓存复用与重建"),
         QStringLiteral("场景：QMap 缓存弱引用。客户仍持有时复用同一实例；客户全部释放后条目失效；下次请求重建，清空缓存不影响客户。"),
         QStringLiteral("同键命中同一 id；无客户后旧对象析构、条目仍在；重取创建新 id；客户最后释放新对象。构造 2 / 析构 2。"),
         QStringLiteral("QMap<QString, QWeakPointer<Resource>> cache;\n"
                        "auto get = [&](const QString &key) {\n"
                        "    if (auto live = cache.value(key).toStrongRef())\n"
                        "        return live;\n"
                        "    auto fresh = QSharedPointer<Resource>::create(...);\n"
                        "    cache.insert(key, fresh.toWeakRef());\n"
                        "    return fresh;\n"
                        "};\n"
                        "auto a = get(\"alarm\"), b = get(\"alarm\");\n"
                        "a.clear(); b.clear(); // 旧对象析构，弱条目仍在\n"
                        "auto c = get(\"alarm\"); // 创建新实例\n"
                        "cache.clear(); // c 继续保活新实例\n"
                        "c.clear(); // 新对象析构"),
         [](Trace &t) {
             QMap<QString, QWeakPointer<Resource>> cache;
             int hits = 0;
             int creations = 0;
             auto getOrCreate = [&cache, &t, &hits, &creations](const QString &key) {
                 if (auto current = cache.value(key).toStrongRef()) {
                     ++hits;
                     t.log(QStringLiteral("弱缓存命中 key=%1，复用资源 #%2").arg(key).arg(current->id()));
                     return current;
                 }
                 t.log(cache.contains(key)
                           ? QStringLiteral("弱缓存条目已失效，重新创建 key=%1").arg(key)
                           : QStringLiteral("弱缓存没有条目，首次创建 key=%1").arg(key));
                 auto fresh = QSharedPointer<Resource>::create(t, QStringLiteral("Qt 弱缓存资源 %1").arg(key));
                 cache.insert(key, fresh.toWeakRef());
                 ++creations;
                 return fresh;
             };

             const auto key = QStringLiteral("alarm");
             auto first = getOrCreate(key);
             const int oldId = first->id();
             auto second = getOrCreate(key);
             t.check(QStringLiteral("同键请求复用同一 id，缓存没有额外创建对象"),
                     first->id() == second->id() && hits == 1 && creations == 1 &&
                     t.created == 1 && t.live == 1);
             first.clear();
             t.check(QStringLiteral("第一位客户释放后第二位客户继续保活"),
                     second && second->id() == oldId && t.live == 1 && t.destroyed == 0);
             second.clear();
             auto expired = cache.value(key).toStrongRef();
             t.check(QStringLiteral("客户全部释放后对象析构，失效的弱缓存条目仍在"),
                     cache.contains(key) && cache.size() == 1 && expired.isNull() &&
                     t.destroyed == 1 && t.live == 0);

             auto replacement = getOrCreate(key);
             t.check(QStringLiteral("重取同键新建不同 id，失效条目被更新"),
                     replacement && replacement->id() != oldId && creations == 2 &&
                     hits == 1 && cache.size() == 1 && t.created == 2 &&
                     t.destroyed == 1 && t.live == 1);
             cache.clear();
             t.check(QStringLiteral("清空弱缓存不影响仍持有新对象的客户"),
                     cache.isEmpty() && replacement && t.destroyed == 1 && t.live == 1);
             if (replacement)
                 replacement->use(QStringLiteral("缓存已清空，客户仍能使用新实例"));
             replacement.clear();
             t.check(QStringLiteral("最后一位客户释放后新旧资源均只析构一次"),
                     t.created == 2 && t.destroyed == 2 && t.live == 0);
         }}
    };
}

}
