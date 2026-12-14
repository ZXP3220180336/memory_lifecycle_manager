#include "parserownership.h"
#include <stdexcept>
#include <utility>

namespace uniquedemo {

MotionParser::MotionParser(Trace &trace)
    : resource_(trace, QStringLiteral("MotionParser")) {}

QVariantMap MotionParser::parseSpecific(const QJsonObject &json) const
{
    resource_.use(QStringLiteral("多态调用：读取 region / confidence"));
    return {{QStringLiteral("region"), json.value("region").toString()},
            {QStringLiteral("confidence"), json.value("confidence").toDouble()}};
}

TemperatureParser::TemperatureParser(Trace &trace)
    : resource_(trace, QStringLiteral("TemperatureParser")) {}

QVariantMap TemperatureParser::parseSpecific(const QJsonObject &json) const
{
    resource_.use(QStringLiteral("多态调用：读取 temperature / threshold"));
    return {{QStringLiteral("temperature"), json.value("temperature").toDouble()},
            {QStringLiteral("threshold"), json.value("threshold").toDouble()}};
}

ParserRegistry::ParserRegistry(Trace &trace) : trace_(trace)
{
    trace_.log(QStringLiteral("创建注册表：map 将独占持有解析器"));
}

ParserRegistry::~ParserRegistry()
{
    trace_.log(QStringLiteral("注册表退出：随后 map 析构，释放剩余解析器"));
    // 不手动 delete；成员 map 中的 unique_ptr 自动清理。
}

void ParserRegistry::registerParser(QString type, std::unique_ptr<IAlarmParser> parser)
{
    if (!parser) throw std::invalid_argument("null parser");
    trace_.log(QStringLiteral("注册 %1：参数 parser 接管 #%2").arg(type).arg(parser->instanceId()));
    const auto old = parsers_.find(type);
    if (old != parsers_.end())
        trace_.log(QStringLiteral("替换 %1：即将释放旧解析器 #%2").arg(type).arg(old->second->instanceId()));
    const int id = parser->instanceId();
    parsers_[std::move(type)] = std::move(parser);
    trace_.log(QStringLiteral("参数 parser 为空=%1；map 现在拥有 #%2")
        .arg(parser == nullptr ? QStringLiteral("是") : QStringLiteral("否")).arg(id));
}

const IAlarmParser &ParserRegistry::find(const QString &type) const
{
    const auto it = parsers_.find(type);
    if (it == parsers_.end()) throw std::runtime_error("unregistered alarm type");
    return *it->second;
}

QVariantMap ParserRegistry::parse(const QString &type, const QJsonObject &json) const
{
    const auto &parser = find(type);
    trace_.log(QStringLiteral("注册表 parse：借用 #%1，所有权仍在 map").arg(parser.instanceId()));
    return parser.parseSpecific(json);
}

int ParserRegistry::parserId(const QString &type) const { return find(type).instanceId(); }

ParserFactory::ParserFactory(Trace &trace) : trace_(trace)
{
    trace_.log(QStringLiteral("创建工厂：注册创建函数，此时不创建解析器"));
    // 捕获的是外层记录器，不能捕获工厂 this 让产品依赖工厂存活。
    registerCreator(QStringLiteral("motion"), [&trace]() -> std::unique_ptr<IAlarmParser> {
        return std::make_unique<MotionParser>(trace);
    });
    registerCreator(QStringLiteral("temperature"), [&trace]() -> std::unique_ptr<IAlarmParser> {
        return std::make_unique<TemperatureParser>(trace);
    });
}

ParserFactory::~ParserFactory()
{
    trace_.log(QStringLiteral("工厂退出：仅清理创建函数，不删除已交给调用者的解析器"));
}

void ParserFactory::registerCreator(QString type, Creator creator)
{
    if (!creator) throw std::invalid_argument("empty creator");
    creators_.insert_or_assign(std::move(type), std::move(creator));
}

std::unique_ptr<IAlarmParser> ParserFactory::create(const QString &type) const
{
    const auto it = creators_.find(type);
    if (it == creators_.end()) throw std::runtime_error("unregistered alarm type");
    auto parser = it->second(); // 执行创建函数，不从容器中取出已有解析器。
    if (!parser) throw std::runtime_error("creator returned null");
    trace_.log(QStringLiteral("create(%1)：把新解析器 #%2 的所有权交给调用者")
        .arg(type).arg(parser->instanceId()));
    return parser; // 返回值优化 / 隐式移动，不复制解析器，也不需要 std::move。
}

}
