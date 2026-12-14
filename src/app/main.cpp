#include "common/lessonwidget.h"
#include "demos/01_unique/uniquedemos.h"
#include "demos/02_scoped/scopeddemos.h"
#include "demos/03_shared/shareddemos.h"
#include "demos/04_qshared/qshareddemos.h"
#include "demos/05_weak/weakdemos.h"
#include "demos/06_deferred/deferredwidget.h"
#include "demos/07_implicit/implicitdemos.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QDebug>
#include <QDir>
#include <QFontDatabase>
#include <QTabWidget>
#include <QTimer>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Qt 内存管理实验室"));
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("独占、共享、弱引用、延迟删除与隐式共享：七个实验页的 51 个场景"));
    parser.addHelpOption();
    parser.addOption({"demo", "Open lesson 1..7", "number", "1"});
    parser.addOption({"capture", "Run each lesson, save screenshots and exit", "directory"});
    parser.process(app);
    bool valid = false;
    const int selected = parser.value("demo").toInt(&valid);
    if (!valid || selected < 1 || selected > 7) {
        qCritical() << "--demo must be 1..7";
        return 2;
    }
#ifdef Q_OS_WIN
    if (parser.isSet("capture")) {
        const int id = QFontDatabase::addApplicationFont(qEnvironmentVariable("WINDIR") + "/Fonts/msyh.ttc");
        const auto families = QFontDatabase::applicationFontFamilies(id);
        if (!families.isEmpty()) app.setFont(QFont(families.first(), 10));
    }
#endif
    QTabWidget tabs;
    tabs.setWindowTitle(QStringLiteral("Qt 内存管理实验室"));
    tabs.resize(1120, 800);
    auto *unique = new LessonWidget(QStringLiteral("01 · std::unique_ptr：可转移的独占所有权"),
        QStringLiteral("适合工厂任务、独占成员和 C 资源。无引用计数；不能复制，可以移动；默认在所有者析构时 delete。"),
        uniquedemo::scenarios(), &tabs);
    auto *scoped = new LessonWidget(QStringLiteral("02 · QScopedPointer：固定的作用域所有权"),
        QStringLiteral("适合局部辅助对象和固定私有实现。无引用计数；不能复制或移动；可用静态 cleanup 定制释放方式。"),
        scopeddemo::scenarios(), &tabs);
    auto *shared = new LessonWidget(QStringLiteral("03 · std::shared_ptr：共同持有，最后释放"),
        QStringLiteral("复制共享指针不会复制对象；use_count 仅供本页单线程观察。关注最后一个强引用、回调持有与循环引用。"),
        shareddemo::scenarios(), &tabs);
    auto *qshared = new LessonWidget(QStringLiteral("04 · QSharedPointer：Qt 共享所有权"),
        QStringLiteral("create / clear / sharedFromThis 与标准库写法对照。Qt 未公开引用计数，本页通过实际析构和弱引用观察生命周期。"),
        qshareddemo::scenarios(), &tabs);
    auto *weak = new LessonWidget(QStringLiteral("05 · weak_ptr / QWeakPointer：观察与临时保活"),
        QStringLiteral("五个主题各含 A 标准库 / B Qt 对照。弱引用不保活；先 lock / toStrongRef，再检查并使用临时共享指针。"),
        weakdemo::scenarios(), &tabs);
    auto *deferred = new DeferredWidget(&tabs);
    auto *implicit = new LessonWidget(QStringLiteral("07 · Qt 隐式共享：值复制与写时分离"),
        QStringLiteral("内置类型通过内容与只读数据地址观察共享；下方计数只统计自定义共享数据块，0 不代表没有内存分配。"),
        implicitdemo::scenarios(), &tabs, QStringLiteral("自定义数据块"));
    tabs.addTab(unique, QStringLiteral("1 · unique_ptr"));
    tabs.addTab(scoped, QStringLiteral("2 · QScopedPointer"));
    tabs.addTab(shared, QStringLiteral("3 · shared_ptr"));
    tabs.addTab(qshared, QStringLiteral("4 · QSharedPointer"));
    tabs.addTab(weak, QStringLiteral("5 · 弱引用对照"));
    tabs.addTab(deferred, QStringLiteral("6 · deleteLater"));
    tabs.addTab(implicit, QStringLiteral("7 · 隐式共享"));
    tabs.setCurrentIndex(selected - 1);
    tabs.show();
    if (parser.isSet("capture")) {
        const QString directory = parser.value("capture");
        if (!QDir().mkpath(directory)) return 2;
        auto *timer = new QTimer(&tabs);
        struct Capture { int tab; int scenario; QString file; };
        // scenario=-1 保存该页全部实验的汇总；其他值指定独立场景。
        const std::vector<LessonWidget *> lessons{unique, scoped, shared, qshared, weak};
        const std::vector<Capture> captures{
            {0, -1, QStringLiteral("demo-1.png")}, {1, -1, QStringLiteral("demo-2.png")},
            {2, -1, QStringLiteral("demo-3.png")}, {3, -1, QStringLiteral("demo-4.png")},
            {0, 6, QStringLiteral("parser-registry.png")}, {0, 7, QStringLiteral("parser-factory.png")},
            {2, 5, QStringLiteral("shared-cycle.png")}, {3, 5, QStringLiteral("qshared-cycle.png")},
            {4, -1, QStringLiteral("demo-5.png")},
            {4, 6, QStringLiteral("weak-callback.png")}, {4, 7, QStringLiteral("qweak-callback.png")},
            {4, 8, QStringLiteral("weak-cache.png")}, {4, 9, QStringLiteral("qweak-cache.png")},
            {5, -1, QStringLiteral("demo-6.png")},
            {5, 0, QStringLiteral("delete-later-order.png")},
            {5, 4, QStringLiteral("delete-later-worker.png")},
            {5, 5, QStringLiteral("delete-later-shared.png")},
            {6, -1, QStringLiteral("demo-7.png")},
            {6, 0, QStringLiteral("implicit-string.png")},
            {6, 4, QStringLiteral("implicit-image.png")},
            {6, 5, QStringLiteral("implicit-data.png")},
            {6, 6, QStringLiteral("implicit-shared-pointer.png")},
            {6, 7, QStringLiteral("implicit-external-buffer.png")}
        };
        QObject::connect(timer, &QTimer::timeout, &tabs,
                         [&, timer, directory, lessons, captures, index = size_t{0}, prepared = false]() mutable {
            const auto &capture = captures.at(index);
            if (!prepared) {
                tabs.setCurrentIndex(capture.tab);
                if (capture.tab == 5) {
                    if (capture.scenario < 0) deferred->runAll();
                    else {
                        deferred->selectScenario(capture.scenario);
                        deferred->runSelected();
                    }
                    prepared = true;
                    return; // 后续 tick 等真实完成通知，不用局部事件循环强行等候。
                }
                auto *lesson = capture.tab == 6 ? implicit : lessons.at(size_t(capture.tab));
                if (capture.scenario < 0) {
                    if (!lesson->runAll()) { app.exit(1); return; }
                } else {
                    lesson->selectScenario(capture.scenario);
                    lesson->runSelected();
                    if (!lesson->lastTrace().passed()) { app.exit(1); return; }
                }
                prepared = true;
                return; // 下一次 timer 才截图，给布局刷新留出时间。
            }
            if (capture.tab == 5) {
                if (deferred->isRunning()) return;
                if (!deferred->lastTrace().passed()) { app.exit(1); return; }
            }
            if (!tabs.grab().save(QDir(directory).filePath(capture.file))) { app.exit(1); return; }
            if (++index == captures.size()) { timer->stop(); app.quit(); return; }
            prepared = false;
        });
        timer->start(150);
    }
    return app.exec();
}
