#pragma once
#include <QStringList>
#include <QMap>
#include <functional>
#include <vector>

// 单次实验的审计记录；调用方保证串行访问，且它比被记录的资源活得更久。
// 工作线程使用独立记录，在线程结束并 wait 后才合并到界面记录。
struct Trace
{
    QStringList lines;
    QMap<QString, bool> checks;
    int created = 0;
    int destroyed = 0;
    int live = 0;
    int peak = 0;
    void log(const QString &message);
    void check(const QString &name, bool condition);
    bool passed() const;
};

// 普通 C++ 对象，不继承 QObject；也可作为成员跟踪外层业务对象的生命周期。
class Resource final
{
public:
    Resource(Trace &trace, QString name);
    ~Resource();
    Resource(const Resource &) = delete;
    Resource &operator=(const Resource &) = delete;
    void use(const QString &action) const;
    int id() const { return id_; }
private:
    Trace &trace_;
    QString name_;
    int id_;
};

struct Scenario
{
    QString title;
    QString description;
    QString expected;
    QString code;
    std::function<void(Trace &)> run;
};
using Scenarios = std::vector<Scenario>;
