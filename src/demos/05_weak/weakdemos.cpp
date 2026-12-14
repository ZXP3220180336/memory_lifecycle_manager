#include "weakdemos.h"

#include <utility>

namespace weakdemo {
Scenarios scenarios()
{
    auto standard = stdScenarios();
    auto qt = qtScenarios();
    Scenarios paired;
    paired.reserve(standard.size() + qt.size());
    // 相同主题相邻排列：1A 标准库、1B Qt，随后进入下一组。
    for (size_t i = 0; i < standard.size(); ++i) {
        paired.push_back(std::move(standard.at(i)));
        paired.push_back(std::move(qt.at(i)));
    }
    return paired;
}
}
