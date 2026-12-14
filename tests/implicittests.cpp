#include "common/lessonwidget.h"
#include "demos/07_implicit/implicitdemos.h"
#include "demos/07_implicit/sharedrecord.h"
#include <QByteArray>
#include <QComboBox>
#include <QImage>
#include <QLabel>
#include <QList>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSharedPointer>
#include <QtTest>
#include <iterator>
#include <utility>

namespace {
constexpr int objectCounts[]{0, 0, 0, 0, 0, 2, 0, 0};

QString lifecycleError(const Trace &trace)
{
    const QRegularExpression event(QStringLiteral("^(构造|使用|析构) #(\\d+) "));
    QSet<int> constructed;
    QSet<int> alive;
    int destroyed = 0;
    for (const auto &line : trace.lines) {
        const auto match = event.match(line);
        if (!match.hasMatch())
            continue;
        const int id = match.captured(2).toInt();
        if (match.captured(1) == QStringLiteral("构造")) {
            if (constructed.contains(id))
                return QStringLiteral("实例重复构造：") + line;
            constructed.insert(id);
            alive.insert(id);
        } else {
            if (!alive.contains(id))
                return QStringLiteral("使用或析构已失效实例：") + line;
            if (match.captured(1) == QStringLiteral("析构")) {
                alive.remove(id);
                ++destroyed;
            }
        }
    }
    if (!alive.isEmpty())
        return QStringLiteral("日志中还有未析构的自定义数据块");
    if (constructed.size() != trace.created || destroyed != trace.destroyed)
        return QStringLiteral("逐实例生命周期日志与汇总统计不一致");
    return {};
}
} // namespace

class ImplicitTests : public QObject
{
    Q_OBJECT
private slots:
    void scenarios_data()
    {
        QTest::addColumn<int>("index");
        QCOMPARE(implicitdemo::scenarios().size(), std::size(objectCounts));
        for (int i = 0; i < int(std::size(objectCounts)); ++i)
            QTest::newRow(qPrintable(QStringLiteral("implicit-%1").arg(i + 1))) << i;
    }

    void scenarios()
    {
        QFETCH(int, index);
        const auto list = implicitdemo::scenarios();
        for (int repeat = 0; repeat < 3; ++repeat) {
            Trace trace;
            list.at(size_t(index)).run(trace);
            QVERIFY2(trace.passed(), qPrintable(trace.lines.join('\n')));
            QCOMPARE(trace.created, objectCounts[index]);
            QCOMPARE(trace.destroyed, objectCounts[index]);
            QCOMPARE(trace.live, 0);
            QCOMPARE(trace.peak, objectCounts[index]);
            const auto error = lifecycleError(trace);
            QVERIFY2(error.isEmpty(), qPrintable(error));
        }
    }

    void stringValuesDetachOnWrite()
    {
        QString original = QString::fromUtf8("original");
        QString copy = original;
        const auto *originalStorage = original.constData();
        QVERIFY(copy.constData() == originalStorage);
        QCOMPARE(std::as_const(copy).at(0), QLatin1Char('o'));
        QVERIFY(copy.constData() == originalStorage);

        copy.append(QStringLiteral("-edited"));
        QCOMPARE(original, QStringLiteral("original"));
        QCOMPARE(copy, QStringLiteral("original-edited"));
        QCOMPARE(original.constData(), originalStorage);
        QVERIFY(copy.constData() != original.constData());
    }

    void writableByteArrayAccessDetachesBeforeMutation()
    {
        QByteArray original("abc");
        QByteArray copy = original;
        const auto *originalStorage = original.constData();
        QVERIFY(copy.constData() == originalStorage);
        QCOMPARE(std::as_const(copy).at(1), 'b');
        QVERIFY(copy.constData() == originalStorage);

        char *writable = copy.data();
        QVERIFY(writable != original.constData());
        QCOMPARE(copy, original); // 获取可写地址即可分离，还没有修改任何字节。
        writable[0] = 'X';
        QCOMPARE(copy, QByteArray("Xbc"));
        QCOMPARE(original, QByteArray("abc"));
        QVERIFY(original.constData() == originalStorage);
    }

    void listOuterStorageAndElementStorageDetachSeparately()
    {
        QList<QString> original{QString::fromUtf8("first"), QString::fromUtf8("second")};
        QList<QString> copy = original;
        const auto *originalStorage = original.constData();
        QCOMPARE(copy.constData(), originalStorage);
        qsizetype totalCharacters = 0;
        for (const auto &item : std::as_const(copy))
            totalCharacters += item.size();
        QCOMPARE(totalCharacters, qsizetype{11});
        QCOMPARE(copy.constData(), originalStorage);

        QString *writableItems = copy.data(); // 先分离外层数组，QString 元素仍共享字符数据。
        QVERIFY(writableItems != original.constData());
        QCOMPARE(copy.at(0).constData(), original.at(0).constData());
        QCOMPARE(copy.at(1).constData(), original.at(1).constData());

        writableItems[0].append(QStringLiteral("-changed"));
        QCOMPARE(original.at(0), QStringLiteral("first"));
        QCOMPARE(copy.at(0), QStringLiteral("first-changed"));
        QVERIFY(copy.at(0).constData() != original.at(0).constData());
        QCOMPARE(copy.at(1).constData(), original.at(1).constData());
        QCOMPARE(original.constData(), originalStorage);
    }

    void byValueModificationPreservesCaller()
    {
        const QString original = QString::fromUtf8("caller");
        const auto *originalStorage = original.constData();
        bool sharedOnEntry = false;
        const auto appendSuffix = [&](QString value) {
            sharedOnEntry = value.constData() == originalStorage;
            value.append(QStringLiteral("-result"));
            return value;
        };
        const QString result = appendSuffix(original);
        QVERIFY(sharedOnEntry);
        QCOMPARE(original, QStringLiteral("caller"));
        QCOMPARE(result, QStringLiteral("caller-result"));
        QCOMPARE(original.constData(), originalStorage);
        QVERIFY(result.constData() != original.constData());
    }

    void imageWriteDetachesAndCopyCreatesIndependentPixels()
    {
        QImage original(2, 2, QImage::Format_ARGB32);
        original.fill(qRgb(255, 0, 0));
        QImage shared = original;
        const QImage deep = original.copy();
        QCOMPARE(shared.constBits(), original.constBits());
        QVERIFY(deep.constBits() != original.constBits());
        QCOMPARE(deep, original);

        shared.setPixel(0, 0, qRgb(0, 0, 255));
        QVERIFY(shared.constBits() != original.constBits());
        QCOMPARE(shared.pixel(0, 0), qRgb(0, 0, 255));
        QCOMPARE(original.pixel(0, 0), qRgb(255, 0, 0));
        QCOMPARE(deep.pixel(0, 0), qRgb(255, 0, 0));

        original.fill(qRgb(0, 255, 0));
        QCOMPARE(deep.pixel(0, 0), qRgb(255, 0, 0));
        QCOMPARE(shared.pixel(0, 0), qRgb(0, 0, 255));
    }

    void sharedRecordConstReadsAndUnchangedSettersKeepStorage()
    {
        Trace trace; // 所有 SharedRecord 及其共享数据块都必须先于审计记录析构。
        {
            implicitdemo::SharedRecord original(trace, QStringLiteral("original"), 1);
            const auto *originalStorage = original.storageIdentity();
            const int originalId = original.storageId();
            {
                implicitdemo::SharedRecord copy(original);
                QCOMPARE(copy.storageIdentity(), originalStorage);
                QCOMPARE(copy.storageId(), originalId);
                const auto &readOnly = std::as_const(copy);
                QCOMPARE(readOnly.name(), QStringLiteral("original"));
                QCOMPARE(readOnly.revision(), 1);
                QCOMPARE(copy.storageIdentity(), originalStorage);

                copy.setName(original.name());
                copy.setRevision(original.revision());
                QCOMPARE(copy.storageIdentity(), originalStorage);
                QCOMPARE(trace.created, 1);
                QCOMPARE(trace.destroyed, 0);

                copy.setName(QStringLiteral("edited"));
                QVERIFY(copy.storageIdentity() != originalStorage);
                QVERIFY(copy.storageId() != originalId);
                QCOMPARE(original.name(), QStringLiteral("original"));
                QCOMPARE(copy.name(), QStringLiteral("edited"));
                QCOMPARE(trace.created, 2);
                QCOMPARE(trace.destroyed, 0);
                QCOMPARE(trace.live, 2);

                const auto *copyStorage = copy.storageIdentity();
                copy.setRevision(2); // 已经独占的数据块不必再次复制。
                QCOMPARE(copy.storageIdentity(), copyStorage);
                QCOMPARE(original.revision(), 1);
                QCOMPARE(copy.revision(), 2);
                QCOMPARE(trace.created, 2);
            }
            QCOMPARE(trace.destroyed, 1);
            QCOMPARE(trace.live, 1);
            QCOMPARE(original.storageIdentity(), originalStorage);
            QCOMPARE(original.name(), QStringLiteral("original"));
        }
        QCOMPARE(trace.created, 2);
        QCOMPARE(trace.destroyed, 2);
        QCOMPARE(trace.live, 0);
        const auto error = lifecycleError(trace);
        QVERIFY2(error.isEmpty(), qPrintable(error));
    }

    void sharedRecordAssignmentReleasesOnlyTheReplacedReference()
    {
        Trace trace;
        {
            implicitdemo::SharedRecord source(trace, QStringLiteral("source"), 1);
            const int sourceId = source.storageId();
            {
                implicitdemo::SharedRecord target(trace, QStringLiteral("old-target"), 2);
                {
                    implicitdemo::SharedRecord keepOld(target);
                    const int oldId = keepOld.storageId();
                    target = source;
                    QCOMPARE(target.storageId(), sourceId);
                    QCOMPARE(target.storageIdentity(), source.storageIdentity());
                    QCOMPARE(keepOld.storageId(), oldId);
                    QCOMPARE(keepOld.name(), QStringLiteral("old-target"));
                    QCOMPARE(trace.created, 2);
                    QCOMPARE(trace.destroyed, 0); // 旧数据块仍有 keepOld 持有。
                    QCOMPARE(trace.live, 2);

                    target = target;
                    QCOMPARE(target.storageId(), sourceId);
                    QCOMPARE(trace.created, 2);
                    QCOMPARE(trace.destroyed, 0);
                }
                QCOMPARE(trace.destroyed, 1); // 旧数据块最后一个拥有者离开作用域。
                QCOMPARE(trace.live, 1);
                QCOMPARE(target.name(), QStringLiteral("source"));
            }
            QCOMPARE(trace.destroyed, 1); // source 仍持有新数据块。
            QCOMPARE(trace.live, 1);
            QCOMPARE(source.storageId(), sourceId);
        }
        QCOMPARE(trace.created, 2);
        QCOMPARE(trace.destroyed, 2);
        QCOMPARE(trace.live, 0);
        const auto error = lifecycleError(trace);
        QVERIFY2(error.isEmpty(), qPrintable(error));
    }

    void sharedPointerAliasesOneObjectWhileValueCopyIsIndependent()
    {
        auto owner = QSharedPointer<QString>::create(QString::fromUtf8("original"));
        auto alias = owner;
        const QString snapshot = *owner;
        QCOMPARE(owner.data(), alias.data());
        QCOMPARE(owner->constData(), snapshot.constData());

        owner->append(QStringLiteral("-edited"));
        QCOMPARE(*alias, QStringLiteral("original-edited"));
        QCOMPARE(snapshot, QStringLiteral("original"));
        QCOMPARE(owner.data(), alias.data());
        QVERIFY(owner->constData() != snapshot.constData());
        owner.clear();
        QCOMPARE(*alias, QStringLiteral("original-edited"));
    }

    void rawDataViewBorrowsUntilDetachedCopyOwnsItsStorage()
    {
        char backing[]{'a', 'b', 'c'};
        QByteArray independent;
        {
            const QByteArray view = QByteArray::fromRawData(backing, qsizetype{3});
            independent = view;
            QVERIFY(view.constData() == backing);
            QVERIFY(independent.constData() == view.constData());

            // 遵守 fromRawData 契约：借用期间不从外部改写或释放 backing。
            independent[0] = 'X';
            QVERIFY(independent.constData() != view.constData());
            QCOMPARE(independent, QByteArray("Xbc"));
            QCOMPARE(view, QByteArray("abc"));
            QCOMPARE(backing[0], 'a');
        }
        // 外部包装已销毁；现在改写原始数组，已分离副本仍拥有独立存储。
        backing[1] = 'Y';
        QCOMPARE(independent, QByteArray("Xbc"));
        QCOMPARE(QByteArray(backing, qsizetype{3}), QByteArray("aYc"));
    }

    void guiScenariosAndRepeatedRunAll()
    {
        const auto list = implicitdemo::scenarios();
        LessonWidget widget(QStringLiteral("隐式共享测试"), QStringLiteral("验证值语义与数据块生命周期"),
                            list, nullptr, QStringLiteral("自定义数据块"));
        widget.resize(1120, 800);
        widget.show();
        auto *choice = widget.findChild<QComboBox *>("scenarioChoice");
        auto *run = widget.findChild<QPushButton *>("runScenario");
        auto *log = widget.findChild<QPlainTextEdit *>("lifecycleLog");
        auto *status = widget.findChild<QLabel *>("resultStatus");
        QVERIFY(choice && run && log && status);
        QCOMPARE(choice->count(), int(std::size(objectCounts)));
        for (int i = 0; i < choice->count(); ++i) {
            choice->setCurrentIndex(i);
            QTest::mouseClick(run, Qt::LeftButton);
            QVERIFY2(widget.lastTrace().passed(), qPrintable(log->toPlainText()));
            QCOMPARE(widget.lastTrace().created, objectCounts[i]);
            QCOMPARE(widget.lastTrace().destroyed, objectCounts[i]);
            QCOMPARE(widget.lastTrace().live, 0);
            QVERIFY(log->toPlainText().contains(list.at(size_t(i)).title));
            QVERIFY(status->text().startsWith(QStringLiteral("通过")));
            QVERIFY(status->text().contains(
                QStringLiteral("自定义数据块 构造 %1").arg(objectCounts[i])));
        }
        for (int repeat = 0; repeat < 2; ++repeat) {
            QVERIFY2(widget.runAll(), qPrintable(widget.lastTrace().lines.join('\n')));
            QCOMPARE(widget.lastTrace().created, 2);
            QCOMPARE(widget.lastTrace().destroyed, 2);
            QCOMPARE(widget.lastTrace().live, 0);
            QCOMPARE(widget.lastTrace().checks.size(), qsizetype{8});
            QVERIFY(status->text().contains(QStringLiteral("自定义数据块 构造 2")));
            const auto error = lifecycleError(widget.lastTrace());
            QVERIFY2(error.isEmpty(), qPrintable(error));
        }
    }
};

QTEST_MAIN(ImplicitTests)
#include "implicittests.moc"
