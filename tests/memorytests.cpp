#include "common/lessonwidget.h"
#include "demos/01_unique/parserownership.h"
#include "demos/01_unique/uniquedemos.h"
#include "demos/02_scoped/scopeddemos.h"
#include "demos/03_shared/shareddemos.h"
#include "demos/04_qshared/qshareddemos.h"
#include "demos/05_weak/weakdemos.h"
#include <QSharedPointer>
#include <QComboBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QtTest>
#include <iterator>
#include <stdexcept>
#include <type_traits>

static_assert(!std::is_copy_constructible_v<std::unique_ptr<Resource>>);
static_assert(std::is_move_constructible_v<std::unique_ptr<Resource>>);
static_assert(!std::is_copy_constructible_v<QScopedPointer<Resource>>);
static_assert(!std::is_move_constructible_v<QScopedPointer<Resource>>);
static_assert(std::has_virtual_destructor_v<uniquedemo::IAlarmParser>);
static_assert(std::is_copy_constructible_v<std::shared_ptr<Resource>>);
static_assert(std::is_move_constructible_v<std::shared_ptr<Resource>>);
static_assert(std::is_copy_constructible_v<QSharedPointer<Resource>>);
static_assert(std::is_move_constructible_v<QSharedPointer<Resource>>);

class MemoryTests : public QObject
{
    Q_OBJECT
private slots:
    void scenarios_data()
    {
        QTest::addColumn<int>("family");
        QTest::addColumn<int>("index");
        QTest::addColumn<int>("expectedCount");
        const int uniqueCounts[]{2, 2, 1, 2, 1, 0, 3, 3};
        const int scopedCounts[]{2, 2, 2, 1, 0};
        const int sharedCounts[]{1, 2, 1, 1, 1, 2, 2};
        const int weakCounts[]{1, 1, 1, 1, 1, 1, 1, 1, 2, 2};
        QCOMPARE(uniquedemo::scenarios().size(), std::size(uniqueCounts));
        QCOMPARE(scopeddemo::scenarios().size(), std::size(scopedCounts));
        QCOMPARE(shareddemo::scenarios().size(), std::size(sharedCounts));
        QCOMPARE(qshareddemo::scenarios().size(), std::size(sharedCounts));
        QCOMPARE(weakdemo::stdScenarios().size(), size_t{5});
        QCOMPARE(weakdemo::qtScenarios().size(), size_t{5});
        QCOMPARE(weakdemo::scenarios().size(), std::size(weakCounts));
        for (int i = 0; i < int(std::size(uniqueCounts)); ++i)
            QTest::newRow(qPrintable(QStringLiteral("unique-%1").arg(i + 1))) << 0 << i << uniqueCounts[i];
        for (int i = 0; i < int(std::size(scopedCounts)); ++i)
            QTest::newRow(qPrintable(QStringLiteral("scoped-%1").arg(i + 1))) << 1 << i << scopedCounts[i];
        for (int i = 0; i < int(std::size(sharedCounts)); ++i) {
            QTest::newRow(qPrintable(QStringLiteral("shared-%1").arg(i + 1))) << 2 << i << sharedCounts[i];
            QTest::newRow(qPrintable(QStringLiteral("qshared-%1").arg(i + 1))) << 3 << i << sharedCounts[i];
        }
        for (int i = 0; i < int(std::size(weakCounts)); ++i)
            QTest::newRow(qPrintable(QStringLiteral("weak-%1%2").arg(i / 2 + 1)
                                        .arg(i % 2 == 0 ? "A" : "B"))) << 4 << i << weakCounts[i];
    }
    void scenarios()
    {
        QFETCH(int, family);
        QFETCH(int, index);
        QFETCH(int, expectedCount);
        const std::vector<Scenarios> families{uniquedemo::scenarios(), scopeddemo::scenarios(),
                                             shareddemo::scenarios(), qshareddemo::scenarios(),
                                             weakdemo::scenarios()};
        const auto &list = families.at(size_t(family));
        for (int repeat = 0; repeat < 3; ++repeat) {
            Trace trace;
            list.at(size_t(index)).run(trace);
            QVERIFY2(trace.passed(), qPrintable(trace.lines.join('\n')));
            QCOMPARE(trace.created, expectedCount);
            QCOMPARE(trace.destroyed, expectedCount);
            QCOMPARE(trace.live, 0);
            // 每个实例必须有且仅有一条实际析构日志，不能用总数掩盖重复释放。
            for (int id = 1; id <= expectedCount; ++id) {
                const auto prefix = QStringLiteral("析构 #%1 ").arg(id);
                int matches = 0;
                for (const auto &line : trace.lines) if (line.startsWith(prefix)) ++matches;
                QCOMPARE(matches, 1);
            }
            if (family < 2 && index == 0) {
                const QString log = trace.lines.join('\n');
                QVERIFY(log.indexOf(QStringLiteral("析构 #2")) < log.indexOf(QStringLiteral("析构 #1")));
            }
            if (family < 2 && index == 1) {
                const QString log = trace.lines.join('\n');
                QVERIFY(log.indexOf(QStringLiteral("析构 #2")) < log.indexOf(QStringLiteral("调用者捕获")));
            }
            if (family == 4) {
                // 审计真实事件顺序：失效观察者/回调不能再使用已经析构的实例。
                const QRegularExpression event(QStringLiteral("^(构造|使用|析构) #(\\d+) "));
                QSet<int> alive;
                for (const auto &line : trace.lines) {
                    const auto match = event.match(line);
                    if (!match.hasMatch()) continue;
                    const int id = match.captured(2).toInt();
                    const auto action = match.captured(1);
                    if (action == QStringLiteral("构造")) {
                        QVERIFY2(!alive.contains(id), qPrintable(line));
                        alive.insert(id);
                    } else {
                        QVERIFY2(alive.contains(id), qPrintable(line));
                        if (action == QStringLiteral("析构")) alive.remove(id);
                    }
                }
                QVERIFY(alive.isEmpty());
                QCOMPARE(trace.peak, 1); // 缓存中的旧实例销毁后才创建新实例。
            }
        }
    }
    void ownerOutlivesMethod()
    {
        Trace uniqueTrace;
        {
            uniquedemo::DocumentSession owner(uniqueTrace);
            owner.save(); owner.save();
            QCOMPARE(uniqueTrace.live, 1);
            QCOMPARE(uniqueTrace.destroyed, 0);
        }
        QCOMPARE(uniqueTrace.destroyed, 1);
        Trace scopedTrace;
        {
            scopeddemo::DocumentSession owner(scopedTrace);
            owner.save(); owner.save();
            QCOMPARE(scopedTrace.live, 1);
            QCOMPARE(scopedTrace.destroyed, 0);
        }
        QCOMPARE(scopedTrace.destroyed, 1);
    }
    void registryOwnsReusesAndReplacesParsers()
    {
        const QJsonObject motionJson{{"region", "入口"}, {"confidence", 0.95}, {"ignored", true}};
        const QVariantMap motionResult{{"region", QStringLiteral("入口")}, {"confidence", 0.95}};
        const QJsonObject temperatureJson{{"temperature", 38.5}, {"threshold", 37.5}};
        Trace trace;
        {
            uniquedemo::ParserRegistry registry(trace);
            QCOMPARE(trace.created, 0);
            auto motion = std::make_unique<uniquedemo::MotionParser>(trace);
            const int originalId = motion->instanceId();
            registry.registerParser(QStringLiteral("motion"), std::move(motion));
            QVERIFY(!motion);
            QCOMPARE(registry.parserId(QStringLiteral("motion")), originalId);
            registry.registerParser(QStringLiteral("temperature"),
                                    std::make_unique<uniquedemo::TemperatureParser>(trace));

            QCOMPARE(registry.parse(QStringLiteral("motion"), motionJson), motionResult);
            QCOMPARE(registry.parse(QStringLiteral("motion"), motionJson), motionResult);
            QCOMPARE(registry.parserId(QStringLiteral("motion")), originalId);
            QCOMPARE(registry.parse(QStringLiteral("temperature"), temperatureJson),
                     temperatureJson.toVariantMap());
            QCOMPARE(trace.created, 2);
            QCOMPARE(trace.destroyed, 0);
            QCOMPARE(trace.live, 2);

            auto replacement = std::make_unique<uniquedemo::MotionParser>(trace);
            const int replacementId = replacement->instanceId();
            QVERIFY(replacementId != originalId);
            registry.registerParser(QStringLiteral("motion"), std::move(replacement));
            QVERIFY(!replacement);
            QCOMPARE(registry.parserId(QStringLiteral("motion")), replacementId);
            QCOMPARE(trace.created, 3);
            QCOMPARE(trace.destroyed, 1);
            QCOMPARE(trace.live, 2);
            QCOMPARE(registry.parse(QStringLiteral("motion"), motionJson), motionResult);
        }
        QCOMPARE(trace.destroyed, 3);
        QCOMPARE(trace.live, 0);
    }
    void registryRejectsInvalidRegistrationWithoutLosingParser()
    {
        Trace trace;
        {
            uniquedemo::ParserRegistry registry(trace);
            registry.registerParser(QStringLiteral("motion"),
                                    std::make_unique<uniquedemo::MotionParser>(trace));
            const int originalId = registry.parserId(QStringLiteral("motion"));
            QVERIFY_EXCEPTION_THROWN(registry.registerParser(QStringLiteral("motion"), nullptr),
                                     std::invalid_argument);
            QCOMPARE(registry.parserId(QStringLiteral("motion")), originalId);
            const QJsonObject json{{"region", "原实例仍有效"}, {"confidence", 0.8}};
            QCOMPARE(registry.parse(QStringLiteral("motion"), json), json.toVariantMap());
            QVERIFY_EXCEPTION_THROWN(registry.parse(QStringLiteral("unknown"), json),
                                     std::runtime_error);
            QVERIFY_EXCEPTION_THROWN(registry.parserId(QStringLiteral("unknown")), std::runtime_error);
            QCOMPARE(trace.created, 1);
            QCOMPARE(trace.destroyed, 0);
            QCOMPARE(trace.live, 1);
        }
        QCOMPARE(trace.destroyed, 1);
        QCOMPARE(trace.live, 0);
    }
    void factoryProductsOutliveFactoryAndMoveToCaller()
    {
        const QJsonObject motionJson{{"region", "入口"}, {"confidence", 0.95}, {"ignored", true}};
        const QVariantMap motionResult{{"region", QStringLiteral("入口")}, {"confidence", 0.95}};
        const QJsonObject temperatureJson{{"temperature", 38.5}, {"threshold", 37.5}};
        Trace trace; // 必须比工厂及外部持有的产品都活得更久。
        {
            std::unique_ptr<uniquedemo::IAlarmParser> first, second, temperature;
            {
                uniquedemo::ParserFactory factory(trace);
                QCOMPARE(trace.created, 0);
                QCOMPARE(trace.live, 0);
                first = factory.create(QStringLiteral("motion"));
                second = factory.create(QStringLiteral("motion"));
                temperature = factory.create(QStringLiteral("temperature"));
                QVERIFY(first.get() != second.get());
                QVERIFY(first->instanceId() != second->instanceId());
                QCOMPARE(first->parseSpecific(motionJson), motionResult);
                QCOMPARE(second->parseSpecific(motionJson), motionResult);
                QCOMPARE(temperature->parseSpecific(temperatureJson), temperatureJson.toVariantMap());
            }
            QCOMPARE(trace.created, 3);
            QCOMPARE(trace.destroyed, 0);
            QCOMPARE(trace.live, 3);
            QCOMPARE(first->parseSpecific(motionJson), motionResult);

            const auto *address = first.get();
            const int id = first->instanceId();
            auto owner = std::move(first);
            QVERIFY(!first);
            QCOMPARE(owner.get(), address);
            QCOMPARE(owner->instanceId(), id);
            QCOMPARE(trace.created, 3);
            owner.reset();
            QVERIFY(!owner);
            QCOMPARE(trace.destroyed, 1);
            QCOMPARE(trace.live, 2);
            QCOMPARE(second->parseSpecific(motionJson), motionResult);
            QCOMPARE(temperature->parseSpecific(temperatureJson), temperatureJson.toVariantMap());
        }
        QCOMPARE(trace.destroyed, 3);
        QCOMPARE(trace.live, 0);
    }
    void factoryRejectsInvalidCreatorsAndPropagatesExceptions()
    {
        Trace trace;
        {
            uniquedemo::ParserFactory factory(trace);
            QVERIFY_EXCEPTION_THROWN(factory.create(QStringLiteral("unknown")), std::runtime_error);
            QVERIFY_EXCEPTION_THROWN(factory.registerCreator(QStringLiteral("motion"), {}),
                                     std::invalid_argument);
            QCOMPARE(trace.created, 0);
            auto original = factory.create(QStringLiteral("motion"));
            const QJsonObject json{{"region", "默认创建函数仍有效"}, {"confidence", 0.8}};
            QCOMPARE(original->parseSpecific(json), json.toVariantMap());

            factory.registerCreator(QStringLiteral("null"), []() -> std::unique_ptr<uniquedemo::IAlarmParser> {
                return nullptr;
            });
            QVERIFY_EXCEPTION_THROWN(factory.create(QStringLiteral("null")), std::runtime_error);
            QCOMPARE(trace.created, 1);
            QCOMPARE(trace.destroyed, 0);

            factory.registerCreator(QStringLiteral("throws"), [&trace]() -> std::unique_ptr<uniquedemo::IAlarmParser> {
                auto parser = std::make_unique<uniquedemo::MotionParser>(trace);
                throw std::logic_error("creator failed after construction");
            });
            QVERIFY_EXCEPTION_THROWN(factory.create(QStringLiteral("throws")), std::logic_error);
            QCOMPARE(trace.created, 2);
            QCOMPARE(trace.destroyed, 1); // 创建函数异常退出也会清理局部 unique_ptr。
            QCOMPARE(trace.live, 1);
            QCOMPARE(original->parseSpecific(json), json.toVariantMap());
        }
        QCOMPARE(trace.destroyed, 2);
        QCOMPARE(trace.live, 0);
    }
    void replacingCreatorDoesNotDeleteExistingProduct()
    {
        Trace trace;
        {
            uniquedemo::ParserFactory factory(trace);
            auto original = factory.create(QStringLiteral("motion"));
            const int originalId = original->instanceId();
            factory.registerCreator(QStringLiteral("motion"), [&trace]() -> std::unique_ptr<uniquedemo::IAlarmParser> {
                return std::make_unique<uniquedemo::TemperatureParser>(trace);
            });
            QCOMPARE(trace.created, 1);
            QCOMPARE(trace.destroyed, 0);
            const QJsonObject motionJson{{"region", "入口"}, {"confidence", 0.95}};
            QCOMPARE(original->instanceId(), originalId);
            QCOMPARE(original->parseSpecific(motionJson), motionJson.toVariantMap());

            auto fromReplacement = factory.create(QStringLiteral("motion"));
            const QJsonObject temperatureJson{{"temperature", 38.5}, {"threshold", 37.5}};
            QCOMPARE(fromReplacement->parseSpecific(temperatureJson), temperatureJson.toVariantMap());
            QCOMPARE(trace.created, 2);
            QCOMPARE(trace.destroyed, 0);
            QCOMPARE(trace.live, 2);
        }
        QCOMPARE(trace.destroyed, 2);
        QCOMPARE(trace.live, 0);
    }
    void guiInteraction()
    {
        for (const auto &list : {uniquedemo::scenarios(), scopeddemo::scenarios(),
                                 shareddemo::scenarios(), qshareddemo::scenarios(),
                                 weakdemo::scenarios()}) {
            LessonWidget widget(QStringLiteral("测试"), QStringLiteral("测试说明"), list);
            widget.resize(1120, 800);
            widget.show();
            auto *choice = widget.findChild<QComboBox *>("scenarioChoice");
            auto *run = widget.findChild<QPushButton *>("runScenario");
            auto *log = widget.findChild<QPlainTextEdit *>("lifecycleLog");
            QVERIFY(choice && run && log);
            for (int i = 0; i < choice->count(); ++i) {
                choice->setCurrentIndex(i);
                QTest::mouseClick(run, Qt::LeftButton);
                QVERIFY(widget.lastTrace().passed());
                QVERIFY(!log->toPlainText().isEmpty());
            }
            QVERIFY(widget.runAll());
            QVERIFY(widget.runAll()); // 重复运行不遗留上一次的资源或统计
        }
    }
};
QTEST_MAIN(MemoryTests)
#include "memorytests.moc"
