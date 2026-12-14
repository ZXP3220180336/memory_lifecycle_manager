#pragma once

#include "common/trace.h"
#include <QWidget>

class QComboBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QCloseEvent;
namespace deferreddemo { class Runner; }

// 延迟删除页等待真实完成通知；不把事件循环嵌套成同步调用。
class DeferredWidget final : public QWidget
{
    Q_OBJECT
public:
    explicit DeferredWidget(QWidget *parent = nullptr);
    ~DeferredWidget() override;
    void selectScenario(int index);
    void runSelected();
    void runAll();
    void cancel();
    bool isRunning() const { return running_; }
    const Trace &lastTrace() const { return last_; }

signals:
    void finished(bool success);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void updateScenario();
    void startCurrent();
    void scenarioFinished(bool success);
    void finishRun(bool success);
    void updateControls();
    void showResult();
    deferreddemo::Runner *runner_;
    Trace last_;
    Trace combined_;
    bool running_ = false;
    bool runningAll_ = false;
    int current_ = 0;
    unsigned generation_ = 0;
    QComboBox *choice_;
    QLabel *description_;
    QLabel *expected_;
    QLabel *status_;
    QPlainTextEdit *code_;
    QPlainTextEdit *log_;
    QPushButton *run_;
    QPushButton *all_;
    QPushButton *cancel_;
    QPushButton *clear_;
};
