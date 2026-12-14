#pragma once

#include "common/trace.h"

#include <QSharedDataPointer>
#include <QString>

namespace implicitdemo {

class SharedRecordData;

// 值对象可以复制；内部数据由 QSharedDataPointer 共享，并在写入时分离。
// Trace 由调用方持有，必须比本对象及其所有副本的数据块活得更久。
class SharedRecord
{
public:
    explicit SharedRecord(Trace &trace, QString name, int revision = 0);
    ~SharedRecord();
    SharedRecord(const SharedRecord &);
    SharedRecord &operator=(const SharedRecord &);

    QString name() const;
    int revision() const;
    void setName(QString name);
    void setRevision(int revision);

    // 只供教学观察和测试；不暴露可写的内部数据或可延长生命周期的引用。
    const void *storageIdentity() const;
    int storageId() const;

private:
    QSharedDataPointer<SharedRecordData> data_;
};

}
