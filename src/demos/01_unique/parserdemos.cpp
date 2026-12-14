#include "parserdemos.h"
#include "parserownership.h"
#include <QJsonDocument>
#include <utility>

namespace uniquedemo {
namespace {
QJsonObject motionPacket()
{
    return {{QStringLiteral("region"), QStringLiteral("入口")},
            {QStringLiteral("confidence"), 0.95}};
}
QJsonObject temperaturePacket()
{
    return {{QStringLiteral("temperature"), 38.5}, {QStringLiteral("threshold"), 37.5}};
}
void showResult(Trace &trace, const QString &type, const QVariantMap &result)
{
    trace.log(QStringLiteral("%1 解析结果：%2").arg(type,
        QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(result)).toJson(QJsonDocument::Compact))));
}
}

Scenario parserRegistryScenario()
{
    return {
        QStringLiteral("7 · 容器独占持有解析器"),
        QStringLiteral("场景 A：注册表保存 map<QString, unique_ptr<IAlarmParser>>。注册时 move 接管，解析时复用，替换时释放旧实例。"),
        QStringLiteral("同类型两次调用编号相同；调用者移交后为空；替换释放旧实例；退出注册表后构造 3 / 析构 3 / 存活 0。"),
        QStringLiteral("ParserRegistry registry(trace);\n"
                       "auto motion = std::make_unique<MotionParser>(trace);\n"
                       "registry.registerParser(\"motion\", std::move(motion)); // motion 为空\n"
                       "registry.parse(\"motion\", json); // 复用，所有权留在 map\n"
                       "registry.parse(\"motion\", json); // 仍是同一对象\n"
                       "registry.registerParser(\"motion\", std::make_unique<MotionParser>(trace));\n"
                       "// 替换时删除旧实例；registry 析构时删除剩余实例"),
        [](Trace &t) {
            t.log(QStringLiteral("所有权路线：调用者 → registerParser 参数 → map → 注册表退出时释放"));
            {
                ParserRegistry registry(t);
                auto motion = std::make_unique<MotionParser>(t);
                const int originalId = motion->instanceId();
                t.log(QStringLiteral("调用者 motion 当前拥有 #%1").arg(originalId));
                registry.registerParser(QStringLiteral("motion"), std::move(motion));
                t.check(QStringLiteral("调用者 motion 为空，实例编号不变"),
                        !motion && registry.parserId(QStringLiteral("motion")) == originalId && t.created == 1);
                registry.registerParser(QStringLiteral("temperature"), std::make_unique<TemperatureParser>(t));

                const auto first = registry.parse(QStringLiteral("motion"), motionPacket());
                const auto second = registry.parse(QStringLiteral("motion"), motionPacket());
                showResult(t, QStringLiteral("motion"), second);
                t.check(QStringLiteral("两次 motion 解析复用同一实例，不触发析构"),
                        registry.parserId(QStringLiteral("motion")) == originalId &&
                        first == motionPacket().toVariantMap() && second == first &&
                        t.created == 2 && t.destroyed == 0 && t.live == 2);
                const auto temperature = registry.parse(QStringLiteral("temperature"), temperaturePacket());
                showResult(t, QStringLiteral("temperature"), temperature);
                t.check(QStringLiteral("统一接口分派到 TemperatureParser"), temperature == temperaturePacket().toVariantMap());

                registry.registerParser(QStringLiteral("motion"), std::make_unique<MotionParser>(t));
                t.check(QStringLiteral("同键替换：旧 motion 已析构，新实例归 map"),
                        registry.parserId(QStringLiteral("motion")) != originalId &&
                        t.created == 3 && t.destroyed == 1 && t.live == 2);
                showResult(t, QStringLiteral("替换后的 motion"), registry.parse(QStringLiteral("motion"), motionPacket()));
                t.log(QStringLiteral("离开注册表作用域：不需要遍历 delete"));
            }
            t.check(QStringLiteral("注册表退出后所有解析器恰好销毁一次"),
                    t.created == 3 && t.destroyed == 3 && t.live == 0);
        }
    };
}

Scenario parserFactoryScenario()
{
    return {
        QStringLiteral("8 · 工厂返回新解析器"),
        QStringLiteral("场景 B：工厂保存 Creator 创建函数，create() 每次返回新实例。调用者独占产品，产品可比工厂活得更久。"),
        QStringLiteral("注册创建函数时构造 0；两次 motion 编号不同；工厂退出后仍存活 3；调用者最终释放，构造 3 / 析构 3。"),
        QStringLiteral("std::unique_ptr<IAlarmParser> first, second;\n"
                       "{\n"
                       "    ParserFactory factory(trace); // 只注册创建函数\n"
                       "    first = factory.create(\"motion\");\n"
                       "    second = factory.create(\"motion\"); // 不同实例\n"
                       "} // 工厂销毁，first / second 仍有效\n"
                       "auto owner = std::move(first); // 交接所有权，对象不变\n"
                       "owner.reset(); // 由调用者决定何时释放"),
        [](Trace &t) {
            t.log(QStringLiteral("所有权路线：Creator 创建 → create 返回 → 调用者 unique_ptr → reset / 作用域退出"));
            {
                std::unique_ptr<IAlarmParser> first, second, temperature;
                {
                    ParserFactory factory(t);
                    t.check(QStringLiteral("注册创建函数不会构造解析器"), t.created == 0 && t.live == 0);
                    first = factory.create(QStringLiteral("motion"));
                    second = factory.create(QStringLiteral("motion"));
                    temperature = factory.create(QStringLiteral("temperature"));
                    t.check(QStringLiteral("同类型两次 create 得到不同地址和编号"),
                            first.get() != second.get() && first->instanceId() != second->instanceId());
                    const auto result1 = first->parseSpecific(motionPacket());
                    const auto result2 = second->parseSpecific(motionPacket());
                    showResult(t, QStringLiteral("motion"), result1);
                    t.check(QStringLiteral("不同实例解析同一 JSON，业务结果相同"),
                            result1 == motionPacket().toVariantMap() && result2 == result1);
                    const auto result3 = temperature->parseSpecific(temperaturePacket());
                    showResult(t, QStringLiteral("temperature"), result3);
                    t.check(QStringLiteral("与容器示例相同的温度解析结果"), result3 == temperaturePacket().toVariantMap());
                    t.log(QStringLiteral("现在销毁工厂，调用者保留三个 unique_ptr"));
                }
                t.check(QStringLiteral("工厂已销毁，三个产品仍由调用者持有"),
                        t.created == 3 && t.destroyed == 0 && t.live == 3);
                t.check(QStringLiteral("工厂销毁后，解析器仍可正常调用"),
                        first->parseSpecific(motionPacket()) == motionPacket().toVariantMap());

                const int id = first->instanceId();
                auto owner = std::move(first);
                t.check(QStringLiteral("再次 move：first 为空，owner 持有原实例"),
                        !first && owner->instanceId() == id && t.created == 3);
                t.log(QStringLiteral("调用者 owner.reset()：主动释放第一个 motion"));
                owner.reset();
                t.check(QStringLiteral("仅释放第一个产品，其他两个仍存活"), t.destroyed == 1 && t.live == 2);
                t.log(QStringLiteral("离开调用者作用域：剩余两个产品自动释放"));
            }
            t.check(QStringLiteral("调用者退出后所有解析器恰好销毁一次"),
                    t.created == 3 && t.destroyed == 3 && t.live == 0);
        }
    };
}
}
