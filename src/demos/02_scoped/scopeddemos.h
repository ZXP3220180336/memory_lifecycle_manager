#pragma once
#include "common/trace.h"
#include <QScopedPointer>

namespace scopeddemo {
Scenarios scenarios();
class DocumentSession
{
public:
    explicit DocumentSession(Trace &trace);
    ~DocumentSession();
    void save();
    DocumentSession(const DocumentSession &) = delete;
    DocumentSession &operator=(const DocumentSession &) = delete;
private:
    class Impl;
    QScopedPointer<Impl> impl_;
};
}
