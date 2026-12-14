#include "lessonwidget.h"
#include <QComboBox>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QVBoxLayout>
#include <exception>
#include <utility>

LessonWidget::LessonWidget(const QString &title, const QString &note, Scenarios scenarios,
                           QWidget *parent, QString counterLabel)
    : QWidget(parent), scenarios_(std::move(scenarios)), counterLabel_(std::move(counterLabel))
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 16, 20, 16);
    layout->setSpacing(12);

    auto *heading = new QLabel(title, this);
    heading->setStyleSheet("font-size:22px; font-weight:600; color:#17365d;");
    layout->addWidget(heading);

    auto *intro = new QLabel(note, this);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto *controls = new QHBoxLayout;
    choice_ = new QComboBox(this);
    choice_->setObjectName("scenarioChoice");
    for (const auto &scenario : scenarios_)
        choice_->addItem(scenario.title);
    controls->addWidget(choice_, 1);
    auto *run = new QPushButton(QStringLiteral("运行当前场景"), this);
    run->setObjectName("runScenario");
    controls->addWidget(run);
    auto *all = new QPushButton(QStringLiteral("运行本页全部"), this);
    controls->addWidget(all);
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
    log_->setObjectName("lifecycleLog");
    log_->setReadOnly(true);
    log_->setMaximumBlockCount(600);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 2);
    layout->addWidget(splitter, 1);

    status_ = new QLabel(QStringLiteral("就绪：选择场景，先预测结果，再运行观察。"), this);
    status_->setObjectName("resultStatus");
    status_->setWordWrap(true);
    layout->addWidget(status_);

    auto *footer = new QLabel(QStringLiteral("日志来自实际构造、析构与检查，序号表示执行顺序。示意代码省略参数，完整实现见 src/demos。\n"
        "每个对象只由一套所有权机制管理；不混用 QObject parent，不执行重复 delete 或悬空访问。"), this);
    footer->setWordWrap(true);
    layout->addWidget(footer);

    auto *clear = new QPushButton(QStringLiteral("清空日志"), this);
    layout->addWidget(clear, 0, Qt::AlignRight);
    connect(choice_, &QComboBox::currentIndexChanged, this, [this] { updateScenario(); });
    connect(run, &QPushButton::clicked, this, [this] { runSelected(); });
    connect(all, &QPushButton::clicked, this, [this] { runAll(); });
    connect(clear, &QPushButton::clicked, this, [this] {
        log_->clear();
        status_->setText(QStringLiteral("日志已清空；再次运行可重现生命周期。"));
    });
    updateScenario();
}
void LessonWidget::selectScenario(int index)
{
    if (index >= 0 && index < int(scenarios_.size())) choice_->setCurrentIndex(index);
}
void LessonWidget::updateScenario()
{
    const auto &scenario = scenarios_.at(size_t(choice_->currentIndex()));
    description_->setText(scenario.description);
    expected_->setText(QStringLiteral("预期观察：") + scenario.expected);
    code_->setPlainText(scenario.code);
    log_->clear();
    status_->setText(QStringLiteral("就绪：") + scenario.title);
}
void LessonWidget::runSelected()
{
    last_ = Trace{};
    const auto &scenario = scenarios_.at(size_t(choice_->currentIndex()));
    last_.log(scenario.title);
    try { scenario.run(last_); }
    catch (const std::exception &error) {
        last_.check(QStringLiteral("非预期异常：") + QString::fromUtf8(error.what()), false);
    }
    showResult();
}
void LessonWidget::showResult()
{
    log_->clear();
    int line = 0;
    for (const auto &text : last_.lines)
        log_->appendPlainText(QStringLiteral("[%1] %2").arg(++line, 2, 10, QLatin1Char('0')).arg(text));
    status_->setText(QStringLiteral("%1 | %2 构造 %3 / 析构 %4 / 存活 %5 / 峰值 %6 | 检查 %7 项")
        .arg(last_.passed() ? QStringLiteral("通过") : QStringLiteral("失败"))
        .arg(counterLabel_)
        .arg(last_.created).arg(last_.destroyed).arg(last_.live).arg(last_.peak).arg(last_.checks.size()));
}
bool LessonWidget::runAll()
{
    Trace combined;
    for (size_t i = 0; i < scenarios_.size(); ++i) {
        selectScenario(int(i));
        runSelected();
        combined.lines.append(last_.lines);
        combined.created += last_.created;
        combined.destroyed += last_.destroyed;
        combined.live += last_.live;
        combined.peak = qMax(combined.peak, last_.peak);
        combined.check(QStringLiteral("场景 %1 全部通过").arg(i + 1), last_.passed());
    }
    last_ = std::move(combined);
    showResult();
    return last_.passed();
}
