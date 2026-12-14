#include "deferredwidget.h"
#include "deferreddemos.h"

#include <QCloseEvent>
#include <QComboBox>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QTimer>
#include <QVBoxLayout>
#include <utility>

DeferredWidget::DeferredWidget(QWidget *parent)
    : QWidget(parent), runner_(new deferreddemo::Runner(this))
{
    runner_->setObjectName(QStringLiteral("deferredRunner"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 16, 20, 16);
    layout->setSpacing(12);
    auto *heading = new QLabel(QStringLiteral("06 · QObject 与延迟删除"), this);
    heading->setStyleSheet("font-size:22px; font-weight:600; color:#17365d;");
    layout->addWidget(heading);
    auto *intro = new QLabel(QStringLiteral(
        "deleteLater 安排删除；QPointer 观察实际销毁。等待事件处理和线程清理完成后，再汇总生命周期。"), this);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto *controls = new QHBoxLayout;
    choice_ = new QComboBox(this);
    choice_->setObjectName(QStringLiteral("scenarioChoice"));
    for (const auto &scenario : deferreddemo::scenarios())
        choice_->addItem(scenario.title);
    controls->addWidget(choice_, 1);
    run_ = new QPushButton(QStringLiteral("运行当前场景"), this);
    run_->setObjectName(QStringLiteral("runScenario"));
    all_ = new QPushButton(QStringLiteral("运行本页全部"), this);
    all_->setObjectName(QStringLiteral("runAllScenarios"));
    cancel_ = new QPushButton(QStringLiteral("取消并清理"), this);
    cancel_->setObjectName(QStringLiteral("cancelScenario"));
    controls->addWidget(run_);
    controls->addWidget(all_);
    controls->addWidget(cancel_);
    layout->addLayout(controls);
    description_ = new QLabel(this);
    description_->setWordWrap(true);
    expected_ = new QLabel(this);
    expected_->setWordWrap(true);
    layout->addWidget(description_);
    layout->addWidget(expected_);

    auto *splitter = new QSplitter(Qt::Vertical, this);
    code_ = new QPlainTextEdit(splitter);
    code_->setReadOnly(true);
    code_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    code_->setMinimumHeight(130);
    code_->setMaximumBlockCount(100);
    log_ = new QPlainTextEdit(splitter);
    log_->setObjectName(QStringLiteral("lifecycleLog"));
    log_->setReadOnly(true);
    log_->setMaximumBlockCount(1000);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 2);
    layout->addWidget(splitter, 1);
    status_ = new QLabel(this);
    status_->setObjectName(QStringLiteral("resultStatus"));
    status_->setWordWrap(true);
    layout->addWidget(status_);
    auto *footer = new QLabel(QStringLiteral(
        "日志来自实际构造、析构和检查；代码为精简示意，完整实现见 src/demos/06_deferred。\n"
        "运行中可取消；工作线程结束并完成清理后才汇总。QPointer 观察对象，不提供共享所有权。"), this);
    footer->setWordWrap(true);
    layout->addWidget(footer);
    clear_ = new QPushButton(QStringLiteral("清空日志"), this);
    layout->addWidget(clear_, 0, Qt::AlignRight);

    connect(choice_, &QComboBox::currentIndexChanged, this, [this] {
        if (!running_) updateScenario();
    });
    connect(run_, &QPushButton::clicked, this, &DeferredWidget::runSelected);
    connect(all_, &QPushButton::clicked, this, &DeferredWidget::runAll);
    connect(cancel_, &QPushButton::clicked, this, &DeferredWidget::cancel);
    connect(clear_, &QPushButton::clicked, this, [this] {
        if (running_) return;
        log_->clear();
        status_->setText(QStringLiteral("日志已清空；再次运行可重现生命周期。"));
    });
    connect(runner_, &deferreddemo::Runner::updated, this, [this] {
        last_ = runner_->trace();
        showResult();
    });
    connect(runner_, &deferreddemo::Runner::finished, this, &DeferredWidget::scenarioFinished);
    updateControls();
    updateScenario();
}

DeferredWidget::~DeferredWidget()
{
    // 子 QObject 稍后才被 QWidget 销毁；先取消，确保回调不访问已析构的成员。
    disconnect(runner_, nullptr, this, nullptr);
    runner_->cancel();
}

void DeferredWidget::closeEvent(QCloseEvent *event)
{
    cancel();
    QWidget::closeEvent(event);
}

void DeferredWidget::selectScenario(int index)
{
    if (!running_ && index >= 0 && index < choice_->count())
        choice_->setCurrentIndex(index);
}

void DeferredWidget::updateScenario()
{
    const auto &scenario = deferreddemo::scenarios().at(size_t(choice_->currentIndex()));
    description_->setText(scenario.description);
    expected_->setText(QStringLiteral("预期观察：") + scenario.expected);
    code_->setPlainText(scenario.code);
    if (!running_) {
        log_->clear();
        status_->setText(QStringLiteral("就绪：") + scenario.title);
    }
}

void DeferredWidget::updateControls()
{
    choice_->setEnabled(!running_);
    run_->setEnabled(!running_);
    all_->setEnabled(!running_);
    clear_->setEnabled(!running_);
    cancel_->setEnabled(running_);
}

void DeferredWidget::runSelected()
{
    if (running_) return;
    ++generation_;
    running_ = true;
    runningAll_ = false;
    combined_ = Trace{};
    current_ = choice_->currentIndex();
    startCurrent();
}

void DeferredWidget::runAll()
{
    if (running_) return;
    ++generation_;
    running_ = true;
    runningAll_ = true;
    combined_ = Trace{};
    current_ = 0;
    startCurrent();
}

void DeferredWidget::startCurrent()
{
    choice_->setCurrentIndex(current_);
    updateScenario();
    updateControls();
    last_ = Trace{};
    showResult();
    runner_->start(current_);
}

void DeferredWidget::scenarioFinished(bool success)
{
    if (!running_) return;
    last_ = runner_->trace();
    if (!success && last_.passed())
        last_.check(QStringLiteral("场景未正常完成"), false);
    if (!runningAll_) {
        finishRun(success);
        return;
    }
    combined_.lines.append(last_.lines);
    combined_.created += last_.created;
    combined_.destroyed += last_.destroyed;
    combined_.live += last_.live;
    combined_.peak = qMax(combined_.peak, last_.peak);
    combined_.check(QStringLiteral("场景 %1 完成并清理").arg(current_ + 1),
                    success && last_.passed());
    if (!success || ++current_ >= choice_->count()) {
        last_ = std::move(combined_);
        finishRun(success);
        return;
    }
    showResult();
    const unsigned generation = generation_;
    QTimer::singleShot(0, this, [this, generation] {
        if (running_ && runningAll_ && generation == generation_)
            startCurrent();
    });
}

void DeferredWidget::cancel()
{
    if (!running_) return;
    if (runner_->isRunning()) {
        runner_->cancel(); // 完成信号会汇总已释放的对象。
    } else {
        // 两个场景之间的排队间隔也允许取消。
        last_ = std::move(combined_);
        last_.check(QStringLiteral("运行已取消，未启动后续场景"), false);
        finishRun(false);
    }
}

void DeferredWidget::finishRun(bool success)
{
    running_ = false;
    runningAll_ = false;
    ++generation_; // 使尚未触发的“下一个场景”回调失效。
    updateControls();
    showResult();
    emit finished(success && last_.passed());
}

void DeferredWidget::showResult()
{
    log_->clear();
    int line = 0;
    for (const auto &text : last_.lines)
        log_->appendPlainText(QStringLiteral("[%1] %2").arg(++line, 2, 10, QLatin1Char('0')).arg(text));
    status_->setText(QStringLiteral("%1 | 对象构造 %2 / 析构 %3 / 存活 %4 / 峰值 %5 | 检查 %6 项")
        .arg(running_ ? QStringLiteral("运行中：等待事件处理与清理")
                      : last_.passed() ? QStringLiteral("通过") : QStringLiteral("未通过或已取消"))
        .arg(last_.created).arg(last_.destroyed).arg(last_.live).arg(last_.peak).arg(last_.checks.size()));
}
