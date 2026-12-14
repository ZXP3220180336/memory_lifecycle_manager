#include "sharedrecord.h"

#include <QSharedData>
#include <utility>

namespace implicitdemo {

class SharedRecordData : public QSharedData
{
public:
    SharedRecordData(Trace &trace, QString name, int revision)
        : trace(trace),
          resource(trace, QStringLiteral("SharedRecord 的真实 Data 数据块")),
          name(std::move(name)),
          revision(revision)
    {
        trace.log(QStringLiteral("Data 普通构造：数据块 #%1").arg(resource.id()));
    }

    SharedRecordData(const SharedRecordData &other)
        : QSharedData(other),
          trace(other.trace),
          resource(trace, QStringLiteral("SharedRecord 分离产生的 Data 数据块")),
          name(other.name),
          revision(other.revision)
    {
        // QSharedData 的复制构造将新块的引用计数初始化为 0，
        // 随后由 QSharedDataPointer 管理；Resource 本身不被复制。
        trace.log(QStringLiteral("Data 复制构造：从 #%1 分离出 #%2")
                      .arg(other.resource.id()).arg(resource.id()));
    }

    ~SharedRecordData()
    {
        trace.log(QStringLiteral("Data 析构：数据块 #%1 的最后一个持有者已释放")
                      .arg(resource.id()));
        // resource 成员紧接着析构，更新真实数据块的生命周期审计。
    }

    Trace &trace;
    Resource resource;
    QString name;
    int revision;
};

SharedRecord::SharedRecord(Trace &trace, QString name, int revision)
    : data_(new SharedRecordData(trace, std::move(name), revision))
{
}

// 放在 Data 定义之后：调用方只需看到不完整的 SharedRecordData 声明。
SharedRecord::~SharedRecord() = default;
SharedRecord::SharedRecord(const SharedRecord &) = default;
SharedRecord &SharedRecord::operator=(const SharedRecord &) = default;

QString SharedRecord::name() const
{
    return data_.constData()->name;
}

int SharedRecord::revision() const
{
    return data_.constData()->revision;
}

void SharedRecord::setName(QString name)
{
    // 先只读比较。若直接用非 const 的 data_->name 比较，比较本身就可能分离。
    if (data_.constData()->name == name)
        return;
    data_->name = std::move(name); // 非 const operator-> 在必要时调用 detach()。
}

void SharedRecord::setRevision(int revision)
{
    if (data_.constData()->revision == revision)
        return;
    data_->revision = revision;
}

const void *SharedRecord::storageIdentity() const
{
    return data_.constData();
}

int SharedRecord::storageId() const
{
    return data_.constData()->resource.id();
}

}
