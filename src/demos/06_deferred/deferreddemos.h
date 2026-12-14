#pragma once

#include "common/trace.h"
#include <QObject>
#include <memory>
#include <vector>

namespace deferreddemo {

struct ScenarioInfo
{
    QString title;
    QString description;
    QString expected;
    QString code;
};

const std::vector<ScenarioInfo> &scenarios();

// 返回主事件循环后继续实验；Trace 始终只由 Runner 所在线程读写。
class Runner final : public QObject
{
    Q_OBJECT
public:
    explicit Runner(QObject *parent = nullptr);
    ~Runner() override;
    void start(int index);
    void cancel();
    bool isRunning() const;
    const Trace &trace() const;

signals:
    void updated();
    void finished(bool success);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace deferreddemo
