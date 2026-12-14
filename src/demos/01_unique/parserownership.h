#pragma once
#include "common/trace.h"
#include <QJsonObject>
#include <QVariantMap>
#include <functional>
#include <map>
#include <memory>

namespace uniquedemo {

class IAlarmParser
{
public:
    virtual ~IAlarmParser() = default;
    virtual QVariantMap parseSpecific(const QJsonObject &json) const = 0;
    // 仅用于观察实例身份，不属于告警业务字段。
    virtual int instanceId() const = 0;
};

class MotionParser final : public IAlarmParser
{
public:
    explicit MotionParser(Trace &trace);
    QVariantMap parseSpecific(const QJsonObject &json) const override;
    int instanceId() const override { return resource_.id(); }
private:
    Resource resource_;
};

class TemperatureParser final : public IAlarmParser
{
public:
    explicit TemperatureParser(Trace &trace);
    QVariantMap parseSpecific(const QJsonObject &json) const override;
    int instanceId() const override { return resource_.id(); }
private:
    Resource resource_;
};

// 设计 A：注册表长期拥有解析器，parse 仅借用已有实例。
class ParserRegistry
{
public:
    explicit ParserRegistry(Trace &trace);
    ~ParserRegistry();
    ParserRegistry(const ParserRegistry &) = delete;
    ParserRegistry &operator=(const ParserRegistry &) = delete;
    void registerParser(QString type, std::unique_ptr<IAlarmParser> parser);
    QVariantMap parse(const QString &type, const QJsonObject &json) const;
    int parserId(const QString &type) const;
private:
    const IAlarmParser &find(const QString &type) const;
    Trace &trace_;
    std::map<QString, std::unique_ptr<IAlarmParser>> parsers_;
};

// 设计 B：工厂只保存创建函数；返回值把新实例的所有权交给调用者。
// Trace 是教学记录器，必须比工厂及其创建的全部解析器存活更久。
class ParserFactory
{
public:
    using Creator = std::function<std::unique_ptr<IAlarmParser>()>;
    explicit ParserFactory(Trace &trace);
    ~ParserFactory();
    ParserFactory(const ParserFactory &) = delete;
    ParserFactory &operator=(const ParserFactory &) = delete;
    void registerCreator(QString type, Creator creator);
    std::unique_ptr<IAlarmParser> create(const QString &type) const;
private:
    Trace &trace_;
    std::map<QString, Creator> creators_;
};

}
