#include "trace.h"
#include <algorithm>
#include <utility>

void Trace::log(const QString &message) { lines.append(message); }
void Trace::check(const QString &name, bool condition)
{
    checks.insert(name, condition);
    log(QStringLiteral("[%1] %2").arg(condition ? QStringLiteral("通过") : QStringLiteral("失败"), name));
}
bool Trace::passed() const
{
    if (checks.isEmpty() || live != 0 || created != destroyed) return false;
    for (bool ok : checks) if (!ok) return false;
    return true;
}
Resource::Resource(Trace &trace, QString name)
    : trace_(trace), name_(std::move(name)), id_(++trace.created)
{
    ++trace_.live;
    trace_.peak = std::max(trace_.peak, trace_.live);
    trace_.log(QStringLiteral("构造 #%1 %2；存活=%3").arg(id_).arg(name_).arg(trace_.live));
}
Resource::~Resource()
{
    ++trace_.destroyed;
    --trace_.live;
    trace_.log(QStringLiteral("析构 #%1 %2；存活=%3").arg(id_).arg(name_).arg(trace_.live));
}
void Resource::use(const QString &action) const
{
    trace_.log(QStringLiteral("使用 #%1 %2：%3").arg(id_).arg(name_, action));
}
