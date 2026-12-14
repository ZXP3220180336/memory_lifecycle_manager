#include "deferreddemos.h"

#include <QPointer>
#include <QSharedPointer>
#include <QThread>
#include <QTimer>
#include <QWeakPointer>
#include <algorithm>
#include <exception>
#include <functional>
#include <utility>

namespace deferreddemo {
namespace {

struct SlotAudit
{
    bool entered = false;
    bool tailReached = false;
    bool destroyedAfterTail = false;
};

// Resource 成员的析构发生在 QObject::destroyed 信号之前。
class DemoObject final : public QObject
{
    Q_OBJECT
public:
    DemoObject(Trace &trace, QString name, QObject *parent = nullptr)
        : QObject(parent), trace_(trace), resource_(trace, std::move(name))
    {
    }

    ~DemoObject() override
    {
        if (slotAudit)
            slotAudit->destroyedAfterTail = slotAudit->tailReached;
    }

    std::shared_ptr<SlotAudit> slotAudit;

public slots:
    void requestRemoval()
    {
        slotAudit->entered = true;
        trace_.log(QStringLiteral("进入 requestRemoval() 槽"));
        deleteLater();
        trace_.log(QStringLiteral("调用 deleteLater() 后继续执行槽尾"));
        slotAudit->tailReached = true;
    }

private:
    Trace &trace_;
    Resource resource_;
};

struct WorkerAudit
{
    Trace trace;
    bool ranInAffinityThread = false;
    bool destructorInAffinityThread = false;
    bool destructorOutsideGuiThread = false;
};

// 此审计在 start 前初始化；线程启动后只由 worker 写，GUI 在 wait 后读取。
class WorkerObject final : public QObject
{
    Q_OBJECT
public:
    WorkerObject(std::shared_ptr<WorkerAudit> audit, QThread *guiThread)
        : audit_(std::move(audit)),
          resource_(audit_->trace, QStringLiteral("工作线程对象")),
          guiThread_(guiThread)
    {
    }

    ~WorkerObject() override
    {
        audit_->destructorInAffinityThread = QThread::currentThread() == thread();
        audit_->destructorOutsideGuiThread = QThread::currentThread() != guiThread_;
        audit_->trace.log(QStringLiteral("worker 析构体：currentThread == affinity 为 %1")
                             .arg(audit_->destructorInAffinityThread));
    }

public slots:
    void work()
    {
        audit_->ranInAffinityThread = QThread::currentThread() == thread();
        audit_->trace.log(QStringLiteral("worker 槽执行完毕，请求所属线程 quit()"));
        QThread::currentThread()->quit();
    }

private:
    std::shared_ptr<WorkerAudit> audit_;
    Resource resource_;
    QThread *guiThread_;
};

constexpr int objectCounts[] = {2, 1, 1, 3, 1, 2};

} // namespace

const std::vector<ScenarioInfo> &scenarios()
{
    static const std::vector<ScenarioInfo> entries{
        {
            QStringLiteral("1 · delete 与 deleteLater 的时序"),
            QStringLiteral("delete 当场销毁；deleteLater 安排删除，当前调用返回事件循环后再析构。"),
            QStringLiteral("立即对象先析构；延迟对象在“请求已返回”之后析构，最终存活 0。"),
            QStringLiteral(R"(auto immediate = new DemoObject(trace, "立即对象");
delete immediate;                 // 析构已经完成

auto deferred = new DemoObject(trace, "延迟对象");
QPointer<DemoObject> guard = deferred;
deferred->deleteLater();           // 安排 DeferredDelete
// 此时 guard 仍有效，对象尚未析构。
// 返回主事件循环；收到 destroyed 后再检查 guard 为空。
)"),
        },
        {
            QStringLiteral("2 · QPointer 观察实际销毁"),
            QStringLiteral("QPointer 不拥有 QObject；它在实际销毁时变空，不会在请求 deleteLater 时立即变空。"),
            QStringLiteral("两次请求后观察指针仍有效；对象只析构一次，随后观察指针为空。"),
            QStringLiteral(R"(auto object = new DemoObject(trace, "观察对象");
QPointer<DemoObject> guard = object;
object->deleteLater();
object->deleteLater();             // 对象此刻仍然存活
// 请求返回后 guard 非空；不再保存/使用裸指针。
// 返回事件循环，实际销毁后 guard 自动变空。
// 已销毁对象上的任何调用都不合法。
)"),
        },
        {
            QStringLiteral("3 · 槽函数内请求延迟删除"),
            QStringLiteral("通过 QueuedConnection 调用真实 QObject 槽；槽内请求删除后，槽尾代码仍然执行。"),
            QStringLiteral("日志顺序：进入槽 → 请求后继续执行槽尾 → 对象析构。"),
            QStringLiteral(R"(public slots:
    void requestRemoval() {
        trace.log("进入槽");
        deleteLater();
        trace.log("继续执行槽尾");
    }

QMetaObject::invokeMethod(object,
    &DemoObject::requestRemoval, Qt::QueuedConnection);
// 槽返回事件循环后，才处理这次延迟删除。
)"),
        },
        {
            QStringLiteral("4 · 父对象延迟删除与子对象清理"),
            QStringLiteral("只对父对象调用 deleteLater；父对象真正销毁时，由 QObject 父子关系清理两个子对象。"),
            QStringLiteral("请求后父子三个对象均存活；清理后父子 QPointer 全为空，三个对象各析构一次。"),
            QStringLiteral(R"(auto parent = new DemoObject(trace, "父对象");
new DemoObject(trace, "子对象 A", parent);
new DemoObject(trace, "子对象 B", parent);
parent->deleteLater();
// 请求返回时三个对象都在。
// 父对象实际析构时清理子对象，不给子对象另设智能指针所有者。
// 等整个删除调用完成后再核对全部 QPointer。
)"),
        },
        {
            QStringLiteral("5 · 工作线程结束时删除 worker"),
            QStringLiteral("worker 移入 QThread，finished 连接 deleteLater；线程退出阶段处理删除，wait 后合并独立审计。"),
            QStringLiteral("worker 的槽和析构均位于其所属线程；线程已 join，worker 已销毁，GUI 审计无并发访问。"),
            QStringLiteral(R"(worker->moveToThread(thread);
connect(thread, &QThread::started,
        worker, &WorkerObject::work, Qt::QueuedConnection);
connect(thread, &QThread::finished,
        worker, &QObject::deleteLater);
thread->start();

// worker 的 work() 调用所属线程 quit()。
// GUI 收到 finished 后 wait()，确认线程完全退出。
// 此后才读取/合并 worker 的独立 Trace，检查析构线程。
)"),
        },
        {
            QStringLiteral("6 · 共享所有权结束与 QObject 延迟析构"),
            QStringLiteral("std 与 Qt 共享指针均使用 deleteLater 删除器；强引用归零后弱提升失败，QObject 仍可等待实际删除。"),
            QStringLiteral("清空强引用后：弱提升失败而 QPointer 有效；事件处理后两对象析构，QPointer 均为空。"),
            QStringLiteral(R"(std::shared_ptr<DemoObject> a(new DemoObject(trace, "std"),
    [](DemoObject *p) { p->deleteLater(); });
QSharedPointer<DemoObject> b(new DemoObject(trace, "Qt"),
    &QObject::deleteLater);
std::weak_ptr<DemoObject> wa = a;
QWeakPointer<DemoObject> wb = b;
QPointer<DemoObject> ga = a.get(), gb = b.data();
a.reset();
b.clear();
// wa.lock()、wb.toStrongRef() 为空，ga、gb 此刻仍有效。
// 返回事件循环，实际析构后 ga、gb 才变空。
)"),
        },
    };
    return entries;
}

struct Runner::Impl
{
    explicit Impl(Runner *owner) : q(owner) {}

    Runner *q;
    Trace trace;
    bool running = false;
    bool completionQueued = false;
    quint64 generation = 0;
    int expectedObjects = 0;
    std::vector<QPointer<DemoObject>> roots;
    std::function<void()> postChecks;
    QThread *workerThread = nullptr;
    QPointer<WorkerObject> worker;
    std::shared_ptr<WorkerAudit> workerAudit;

    bool current(quint64 run) const { return running && generation == run; }

    DemoObject *makeObject(const QString &name, DemoObject *parent = nullptr)
    {
        auto object = new DemoObject(trace, name, parent);
        if (!parent)
            roots.emplace_back(object);
        const auto run = generation;
        QObject::connect(object, &QObject::destroyed, q, [this, run] {
            if (current(run) && trace.destroyed == expectedObjects)
                queueCompletion(run);
        });
        return object;
    }

    void queueCompletion(quint64 run)
    {
        if (completionQueued)
            return;
        completionQueued = true;
        // destroyed 信号发出后，当前 QObject 析构（包括子对象清理）仍需返回。
        QTimer::singleShot(0, q, [this, run] {
            if (!current(run))
                return;
            completionQueued = false;
            if (postChecks)
                postChecks();
            trace.check(QStringLiteral("真实构造与析构数量符合场景"),
                        trace.created == expectedObjects
                            && trace.destroyed == expectedObjects && trace.live == 0);
            postChecks = {};
            roots.clear();
            finish(trace.passed());
        });
    }

    void finish(bool success)
    {
        const auto run = generation;
        QPointer<Runner> guard(q);
        emit q->updated();
        if (!guard || !current(run))
            return;
        running = false;
        emit q->finished(success);
    }

    void collectWorker()
    {
        // wait 完成后再访问 worker/workerAudit，避免 GUI 与工作线程并发读写。
        const bool joined = workerThread->wait();
        trace.lines.append(workerAudit->trace.lines);
        trace.created += workerAudit->trace.created;
        trace.destroyed += workerAudit->trace.destroyed;
        trace.live += workerAudit->trace.live;
        trace.peak = std::max(trace.peak, workerAudit->trace.peak);
        trace.check(QStringLiteral("worker 槽在所属线程执行"), workerAudit->ranInAffinityThread);
        trace.check(QStringLiteral("worker 在所属线程析构"),
                    workerAudit->destructorInAffinityThread);
        trace.check(QStringLiteral("worker 析构线程不同于 GUI 线程"),
                    workerAudit->destructorOutsideGuiThread);
        trace.check(QStringLiteral("wait 完成且 worker 观察指针为空"),
                    joined && workerThread->isFinished() && worker.isNull());
        delete workerThread;
        workerThread = nullptr;
        workerAudit.reset();
    }

    void cleanup()
    {
        // 所有调用者先让 generation 失效；清理不再触发本轮正常完成回调。
        if (workerThread) {
            workerThread->requestInterruption();
            workerThread->quit();
            collectWorker();
        }
        for (const auto &root : roots) {
            if (root)
                delete root.data();
        }
        roots.clear();
        postChecks = {};
        completionQueued = false;
    }

    void stop(const QString &reason, bool notify)
    {
        if (!running)
            return;
        ++generation;
        running = false;
        cleanup();
        trace.check(reason, false);
        if (notify) {
            const auto run = generation;
            QPointer<Runner> guard(q);
            emit q->updated();
            if (guard && generation == run)
                emit q->finished(false);
        }
    }

    void immediateAndDeferred()
    {
        auto immediate = makeObject(QStringLiteral("立即对象"));
        delete immediate;
        trace.check(QStringLiteral("delete 返回时立即对象已析构"), trace.destroyed == 1);

        auto deferred = makeObject(QStringLiteral("延迟对象"));
        QPointer<DemoObject> guard(deferred);
        deferred->deleteLater();
        trace.log(QStringLiteral("deleteLater 请求已返回，当前函数还未返回事件循环"));
        trace.check(QStringLiteral("请求返回时延迟对象仍存活"), guard && trace.live == 1);
        postChecks = [this, guard] {
            trace.check(QStringLiteral("事件处理后延迟对象已销毁"), guard.isNull());
        };
    }

    void observeDeletion()
    {
        auto object = makeObject(QStringLiteral("QPointer 观察对象"));
        QPointer<DemoObject> guard(object);
        object->deleteLater();
        object->deleteLater();
        trace.check(QStringLiteral("重复请求时对象仍存活，观察指针非空"),
                    guard && trace.live == 1 && trace.destroyed == 0);
        postChecks = [this, guard] {
            trace.check(QStringLiteral("实际销毁后 QPointer 自动变空"), guard.isNull());
            trace.check(QStringLiteral("重复请求只析构一次"), trace.destroyed == 1);
        };
    }

    void removeFromSlot()
    {
        auto object = makeObject(QStringLiteral("槽内请求删除的对象"));
        const auto audit = std::make_shared<SlotAudit>();
        object->slotAudit = audit;
        QPointer<DemoObject> guard(object);
        const bool invoked = QMetaObject::invokeMethod(
            object, &DemoObject::requestRemoval, Qt::QueuedConnection);
        trace.check(QStringLiteral("真实槽调用已经排队，尚未执行"),
                    invoked && !audit->entered);
        postChecks = [this, guard, audit] {
            trace.check(QStringLiteral("槽入口和请求后的槽尾均已执行"),
                        audit->entered && audit->tailReached);
            trace.check(QStringLiteral("析构晚于槽尾"), audit->destroyedAfterTail);
            trace.check(QStringLiteral("槽返回后对象已销毁"), guard.isNull());
        };
    }

    void deleteParent()
    {
        auto parent = makeObject(QStringLiteral("父对象"));
        auto first = makeObject(QStringLiteral("子对象 A"), parent);
        auto second = makeObject(QStringLiteral("子对象 B"), parent);
        QPointer<DemoObject> parentGuard(parent), firstGuard(first), secondGuard(second);
        parent->deleteLater();
        trace.check(QStringLiteral("请求后父子三个对象都仍存活"),
                    parentGuard && firstGuard && secondGuard && trace.live == 3);
        postChecks = [this, parentGuard, firstGuard, secondGuard] {
            trace.check(QStringLiteral("父对象真正删除后，两个子对象也被清理"),
                        parentGuard.isNull() && firstGuard.isNull() && secondGuard.isNull());
        };
    }

    void deleteWorker()
    {
        workerAudit = std::make_shared<WorkerAudit>();
        workerThread = new QThread(q);
        workerThread->setObjectName(QStringLiteral("deferred-demo-worker"));
        worker = new WorkerObject(workerAudit, q->thread());
        worker->moveToThread(workerThread);
        QObject::connect(workerThread, &QThread::started,
                         worker.data(), &WorkerObject::work, Qt::QueuedConnection);
        QObject::connect(workerThread, &QThread::finished,
                         worker.data(), &QObject::deleteLater);
        const auto run = generation;
        QObject::connect(workerThread, &QThread::finished, q, [this, run] {
            if (!current(run))
                return;
            collectWorker();
            trace.log(QStringLiteral("线程已 wait 完成，独立审计合并到 GUI"));
            queueCompletion(run);
        }, Qt::QueuedConnection);
        trace.log(QStringLiteral("启动工作线程；运行期间 GUI 不读取 worker 的 Trace"));
        workerThread->start();
    }

    void sharedDeleters()
    {
        auto standard = std::shared_ptr<DemoObject>(
            makeObject(QStringLiteral("std 共享的 QObject")),
            [](DemoObject *object) { object->deleteLater(); });
        auto qt = QSharedPointer<DemoObject>(
            makeObject(QStringLiteral("Qt 共享的 QObject")), &QObject::deleteLater);
        std::weak_ptr<DemoObject> standardWeak = standard;
        QWeakPointer<DemoObject> qtWeak = qt;
        QPointer<DemoObject> standardGuard(standard.get()), qtGuard(qt.data());
        standard.reset();
        qt.clear();
        trace.log(QStringLiteral("最后两个强拥有者已释放，删除器已请求 deleteLater"));
        trace.check(QStringLiteral("强引用归零后 std/Qt 弱提升均失败"),
                    !standardWeak.lock() && !qtWeak.toStrongRef());
        trace.check(QStringLiteral("此时两个 QObject 仍在，QPointer 仍有效"),
                    standardGuard && qtGuard && trace.live == 2);
        postChecks = [this, standardGuard, qtGuard, standardWeak, qtWeak] {
            trace.check(QStringLiteral("实际删除后两个 QPointer 均为空"),
                        standardGuard.isNull() && qtGuard.isNull());
            trace.check(QStringLiteral("弱引用仍不能重新取得已结束的共享所有权"),
                        !standardWeak.lock() && !qtWeak.toStrongRef());
        };
    }
};

Runner::Runner(QObject *parent) : QObject(parent), impl_(std::make_unique<Impl>(this)) {}

Runner::~Runner()
{
    impl_->stop(QStringLiteral("Runner 销毁，清理未完成实验"), false);
}

void Runner::start(int index)
{
    auto &state = *impl_;
    if (state.running)
        return;
    state.trace = {};
    state.completionQueued = false;
    state.running = true;
    const auto run = ++state.generation;
    if (index < 0 || index >= static_cast<int>(scenarios().size())) {
        state.trace.check(QStringLiteral("场景编号有效"), false);
        state.finish(false);
        return;
    }
    state.expectedObjects = objectCounts[index];
    state.trace.log(scenarios()[index].title);
    QTimer::singleShot(3000, this, [this, run] {
        if (impl_->current(run))
            impl_->stop(QStringLiteral("超过 3 秒，清理并终止本轮实验"), true);
    });
    try {
        switch (index) {
        case 0: state.immediateAndDeferred(); break;
        case 1: state.observeDeletion(); break;
        case 2: state.removeFromSlot(); break;
        case 3: state.deleteParent(); break;
        case 4: state.deleteWorker(); break;
        case 5: state.sharedDeleters(); break;
        }
    } catch (const std::exception &error) {
        state.trace.log(QStringLiteral("异常：%1").arg(QString::fromUtf8(error.what())));
        state.stop(QStringLiteral("实验因异常终止"), true);
        return;
    }
    emit updated();
}

void Runner::cancel()
{
    impl_->stop(QStringLiteral("本轮实验已取消并同步清理"), true);
}

bool Runner::isRunning() const { return impl_->running; }

const Trace &Runner::trace() const { return impl_->trace; }

} // namespace deferreddemo

#include "deferreddemos.moc"
