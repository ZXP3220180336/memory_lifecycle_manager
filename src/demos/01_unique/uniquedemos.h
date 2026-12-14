#pragma once
#include "common/trace.h"
#include <memory>

namespace uniquedemo {
Scenarios scenarios();

// PImpl：头文件只声明实现类；销毁点放在能看到完整类型的 .cpp。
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
    std::unique_ptr<Impl> impl_;
};
}
