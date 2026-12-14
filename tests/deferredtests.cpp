#include "demos/06_deferred/deferreddemos.h"
#include "demos/06_deferred/deferredwidget.h"

#include <QComboBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSignalSpy>
#include <QTabWidget>
#include <QThread>
#include <QtTest>
#include <array>
#include <memory>

namespace {
constexpr std::array<int, 6> expectedCounts{2, 1, 1, 3, 1, 2};

// 审计真实构造/析构事件，而不只检查最终总数。
QString lifecycleError(const Trace &trace)
{
    const QRegularExpression event(QStringLiteral("^(构造|使用|析构) #(\\d+) "));
    QSet<int> constructed;
    QSet<int> alive;
    QSet<int> destroyed;
    for (const auto &line : trace.lines) {
        const auto match = event.match(line);
        if (!match.hasMatch()) continue;
        const int id = match.captured(2).toInt();
        const auto action = match.captured(1);
        if (action == QStringLiteral("构造")) {
            if (constructed.contains(id)) return QStringLiteral("重复构造编号：") + line;
            constructed.insert(id);
            alive.insert(id);
        } else {
            if (!alive.contains(id)) return QStringLiteral("对不存在的对象使用/析构：") + line;
            if (action == QStringLiteral("析构")) {
                alive.remove(id);
                destroyed.insert(id);
            }
        }
    }
    if (!alive.isEmpty()) return QStringLiteral("仍有未析构实例");
    if (constructed.size() != trace.created || destroyed.size() != trace.destroyed)
        return QStringLiteral("实际生命周期日志与计数不一致");
    return {};
}
}

class DeferredTests final : public QObject
{
    Q_OBJECT
private slots:
    void scenarios_data()
    {
        QTest::addColumn<int>("index");
        QTest::addColumn<int>("expectedCount");
        QCOMPARE(deferreddemo::scenarios().size(), expectedCounts.size());
        for (size_t i = 0; i < expectedCounts.size(); ++i)
            QTest::newRow(qPrintable(QStringLiteral("deferred-%1").arg(i + 1)))
                << int(i) << expectedCounts[i];
    }

    void scenarios()
    {
        QFETCH(int, index);
        QFETCH(int, expectedCount);
        deferreddemo::Runner runner;
        QSignalSpy finished(&runner, &deferreddemo::Runner::finished);
        QVERIFY(finished.isValid());
        for (int repeat = 0; repeat < 3; ++repeat) {
            finished.clear();
            runner.start(index);
            QVERIFY(runner.isRunning());
            QCOMPARE(finished.count(), 0); // 不能把 start 返回当成延迟清理已完成。
            QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
            QVERIFY(finished.at(0).at(0).toBool());
            QVERIFY(!runner.isRunning());
            const Trace &trace = runner.trace();
            QVERIFY2(trace.passed(), qPrintable(trace.lines.join('\n')));
            QCOMPARE(trace.created, expectedCount);
            QCOMPARE(trace.destroyed, expectedCount);
            QCOMPARE(trace.live, 0);
            const auto error = lifecycleError(trace);
            QVERIFY2(error.isEmpty(), qPrintable(error + '\n' + trace.lines.join('\n')));
            const QString log = trace.lines.join('\n');
            if (index == 0) {
                const auto requestReturned = log.indexOf(QStringLiteral("deleteLater 请求已返回"));
                QVERIFY(requestReturned >= 0);
                QVERIFY(log.indexOf(QStringLiteral("析构 #1 ")) < requestReturned);
                QVERIFY(log.indexOf(QStringLiteral("析构 #2 ")) > requestReturned);
            } else if (index == 2) {
                const auto entered = log.indexOf(QStringLiteral("进入 requestRemoval() 槽"));
                const auto tail = log.indexOf(QStringLiteral("调用 deleteLater() 后继续执行槽尾"));
                QVERIFY(entered >= 0);
                QVERIFY(tail > entered);
                QVERIFY(log.indexOf(QStringLiteral("析构 #1 ")) > tail);
            } else if (index == 4) {
                const auto affinity = log.indexOf(
                    QStringLiteral("worker 析构体：currentThread == affinity 为 1"));
                const auto destroyed = log.indexOf(QStringLiteral("析构 #1 "));
                const auto joined = log.indexOf(QStringLiteral("线程已 wait 完成"));
                QVERIFY(affinity >= 0);
                QVERIFY(destroyed > affinity);
                QVERIFY(joined > destroyed);
            } else if (index == 5) {
                const auto released = log.indexOf(QStringLiteral("最后两个强拥有者已释放"));
                QVERIFY(released >= 0);
                QVERIFY(log.indexOf(QStringLiteral("析构 #1 ")) > released);
                QVERIFY(log.indexOf(QStringLiteral("析构 #2 ")) > released);
            }
        }
    }

    void repeatedStartDoesNotReplaceActiveScenario()
    {
        deferreddemo::Runner runner;
        QSignalSpy finished(&runner, &deferreddemo::Runner::finished);
        runner.start(0);
        QVERIFY(runner.isRunning());
        const int createdBefore = runner.trace().created;
        runner.start(3);
        QCOMPARE(runner.trace().created, createdBefore);
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
        QVERIFY(finished.at(0).at(0).toBool());
        QVERIFY(runner.trace().passed());
        QCOMPARE(runner.trace().created, expectedCounts[0]);
        QCOMPARE(runner.trace().destroyed, expectedCounts[0]);
    }

    void cancelAndRestart_data()
    {
        QTest::addColumn<int>("index");
        QTest::newRow("pending-main-thread-delete") << 0;
        QTest::newRow("active-worker-thread") << 4;
    }

    void cancelAndRestart()
    {
        QFETCH(int, index);
        deferreddemo::Runner runner;
        QSignalSpy finished(&runner, &deferreddemo::Runner::finished);
        for (int repeat = 0; repeat < 3; ++repeat) {
            finished.clear();
            runner.start(index);
            QVERIFY(runner.isRunning());
            runner.cancel();
            QTRY_VERIFY_WITH_TIMEOUT(!runner.isRunning(), 5000);
            QCOMPARE(finished.count(), 1);
            QVERIFY(!finished.at(0).at(0).toBool());
            QCOMPARE(runner.trace().created, runner.trace().destroyed);
            QCOMPARE(runner.trace().live, 0);
            const auto error = lifecycleError(runner.trace());
            QVERIFY2(error.isEmpty(), qPrintable(error));
            runner.cancel(); // 空闲时取消不应再次发出完成通知。
            QCOMPARE(finished.count(), 1);

            // 立即启动不同场景，让旧排队回调与新一轮一起经过事件循环。
            finished.clear();
            runner.start(3);
            QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
            QVERIFY(finished.at(0).at(0).toBool());
            QVERIFY2(runner.trace().passed(), qPrintable(runner.trace().lines.join('\n')));
            QCOMPARE(runner.trace().created, expectedCounts[3]);
            QCOMPARE(runner.trace().destroyed, expectedCounts[3]);
        }
    }

    void destroyActiveRunner_data()
    {
        QTest::addColumn<int>("index");
        QTest::newRow("pending-main-thread-delete") << 0;
        QTest::newRow("active-worker-thread") << 4;
    }

    void destroyActiveRunner()
    {
        QFETCH(int, index);
        for (int repeat = 0; repeat < 3; ++repeat) {
            auto runner = std::make_unique<deferreddemo::Runner>();
            runner->start(index);
            QVERIFY(runner->isRunning());
            QList<QPointer<QThread>> threads;
            for (auto *thread : runner->findChildren<QThread *>())
                threads.append(thread);
            QSignalSpy destroyed(runner.get(), &QObject::destroyed);
            runner.reset();
            QCOMPARE(destroyed.count(), 1);
            for (const auto &thread : threads)
                QVERIFY(thread.isNull());

            // 继续运行事件循环，确保已销毁 Runner 的回调不会访问失效状态。
            deferreddemo::Runner next;
            QSignalSpy finished(&next, &deferreddemo::Runner::finished);
            next.start(1);
            QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
            QVERIFY(finished.at(0).at(0).toBool());
            QVERIFY(next.trace().passed());
        }
    }

    void guiScenariosAndRunAll()
    {
        DeferredWidget widget;
        widget.resize(1120, 800);
        widget.show();
        auto *choice = widget.findChild<QComboBox *>("scenarioChoice");
        auto *run = widget.findChild<QPushButton *>("runScenario");
        auto *all = widget.findChild<QPushButton *>("runAllScenarios");
        auto *cancel = widget.findChild<QPushButton *>("cancelScenario");
        auto *log = widget.findChild<QPlainTextEdit *>("lifecycleLog");
        auto *status = widget.findChild<QLabel *>("resultStatus");
        QVERIFY(choice && run && all && cancel && log && status);
        QCOMPARE(choice->count(), int(expectedCounts.size()));
        QSignalSpy finished(&widget, &DeferredWidget::finished);
        for (int i = 0; i < choice->count(); ++i) {
            finished.clear();
            choice->setCurrentIndex(i);
            QTest::mouseClick(run, Qt::LeftButton);
            QVERIFY(widget.isRunning());
            QVERIFY(!choice->isEnabled());
            QVERIFY(!run->isEnabled());
            QVERIFY(!all->isEnabled());
            QVERIFY(cancel->isEnabled());
            QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
            QVERIFY(finished.at(0).at(0).toBool());
            QVERIFY(widget.lastTrace().passed());
            QCOMPARE(widget.lastTrace().created, expectedCounts[size_t(i)]);
            QVERIFY(!log->toPlainText().isEmpty());
            QVERIFY(status->text().contains(QStringLiteral("通过")));
            QVERIFY(choice->isEnabled() && run->isEnabled() && all->isEnabled());
            QVERIFY(!cancel->isEnabled());
        }
        for (int repeat = 0; repeat < 2; ++repeat) {
            finished.clear();
            QTest::mouseClick(all, Qt::LeftButton);
            QVERIFY(widget.isRunning());
            QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 10000);
            QVERIFY(finished.at(0).at(0).toBool());
            QVERIFY(widget.lastTrace().passed());
            QCOMPARE(widget.lastTrace().created, 10);
            QCOMPARE(widget.lastTrace().destroyed, 10);
            QCOMPARE(widget.lastTrace().live, 0);
        }
    }

    void guiCancelAndClose_data()
    {
        QTest::addColumn<int>("index");
        QTest::addColumn<bool>("closeInstead");
        QTest::newRow("cancel-main") << 0 << false;
        QTest::newRow("cancel-worker") << 4 << false;
        QTest::newRow("close-main") << 0 << true;
        QTest::newRow("close-worker") << 4 << true;
    }

    void guiCancelAndClose()
    {
        QFETCH(int, index);
        QFETCH(bool, closeInstead);
        DeferredWidget widget;
        widget.show();
        widget.selectScenario(index);
        QSignalSpy finished(&widget, &DeferredWidget::finished);
        widget.runSelected();
        QVERIFY(widget.isRunning());
        if (closeInstead) {
            QVERIFY(widget.close());
        } else {
            auto *cancel = widget.findChild<QPushButton *>("cancelScenario");
            QVERIFY(cancel && cancel->isEnabled());
            QTest::mouseClick(cancel, Qt::LeftButton);
        }
        QTRY_VERIFY_WITH_TIMEOUT(!widget.isRunning(), 5000);
        QCOMPARE(finished.count(), 1);
        QVERIFY(!finished.at(0).at(0).toBool());
        QCOMPARE(widget.lastTrace().live, 0);
        QCOMPARE(widget.lastTrace().created, widget.lastTrace().destroyed);
        const auto error = lifecycleError(widget.lastTrace());
        QVERIFY2(error.isEmpty(), qPrintable(error));
    }

    void guiCancelBetweenScenarios()
    {
        DeferredWidget widget;
        auto *runner = widget.findChild<deferreddemo::Runner *>("deferredRunner");
        QVERIFY(runner);
        QSignalSpy finished(&widget, &DeferredWidget::finished);
        // Widget 先处理 Runner 的完成通知并排队下一场景；此时仍允许取消整页运行。
        const auto connection = connect(runner, &deferreddemo::Runner::finished,
                                        &widget, [&widget] {
            if (widget.isRunning()) widget.cancel();
        });
        widget.runAll();
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
        QVERIFY(!finished.at(0).at(0).toBool());
        QVERIFY(!widget.isRunning());
        QCOMPARE(widget.lastTrace().created, expectedCounts[0]);
        QCOMPARE(widget.lastTrace().destroyed, expectedCounts[0]);
        QCOMPARE(widget.lastTrace().live, 0);
        disconnect(connection);

        // 旧的“下一场景”回调已经排队，新一轮不能被它误启动或重置。
        finished.clear();
        widget.selectScenario(3);
        widget.runSelected();
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
        QVERIFY(finished.at(0).at(0).toBool());
        QVERIFY(widget.lastTrace().passed());
        QCOMPARE(widget.lastTrace().created, expectedCounts[3]);
        QCOMPARE(widget.lastTrace().destroyed, expectedCounts[3]);
    }

    void destroyTabsWithActivePage()
    {
        for (int index : {0, 4}) {
            auto tabs = std::make_unique<QTabWidget>();
            auto *page = new DeferredWidget;
            tabs->addTab(page, QStringLiteral("延迟删除"));
            page->selectScenario(index);
            page->runSelected();
            QVERIFY(page->isRunning());
            QPointer<DeferredWidget> pageGuard(page);
            QPointer<deferreddemo::Runner> runnerGuard(
                page->findChild<deferreddemo::Runner *>("deferredRunner"));
            QVERIFY(runnerGuard);
            QList<QPointer<QThread>> threads;
            for (auto *thread : runnerGuard->findChildren<QThread *>())
                threads.append(thread);
            tabs.reset(); // 父窗口析构不会先调用每个子页的 closeEvent。
            QVERIFY(pageGuard.isNull());
            QVERIFY(runnerGuard.isNull());
            for (const auto &thread : threads) QVERIFY(thread.isNull());

            DeferredWidget next;
            QSignalSpy finished(&next, &DeferredWidget::finished);
            next.selectScenario(1);
            next.runSelected();
            QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
            QVERIFY(finished.at(0).at(0).toBool());
            QVERIFY(next.lastTrace().passed());
        }
    }
};

QTEST_MAIN(DeferredTests)
#include "deferredtests.moc"
