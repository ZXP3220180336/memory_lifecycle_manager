# 02 · QScopedPointer：固定的作用域所有权

[学习路线](README.md) · [完整实现](../src/demos/02_scoped/scopeddemos.cpp)

## 原理与区别

QScopedPointer 在包装器析构时调用 Cleanup::cleanup，默认执行 delete。没有引用计数，不支持复制和移动。相比 unique_ptr，它更适合不需要所有权交接的局部辅助对象或固定私有实现。

| 需求 | unique_ptr | QScopedPointer |
| --- | --- | --- |
| 借用地址 | get() | data() |
| 清空 / 替换 | reset() | reset() |
| 移动所有权 | std::move | 不支持移动构造 / 赋值 |
| 自定义清理 | 可带状态的删除器对象 | 模板策略，静态 cleanup(T*) |
| 工厂返回 / 标准容器 | 适合 | 通常改用 unique_ptr |

## 按场景操作

1. **局部解析器**：两个对象在块结束时逆序析构，结果与 unique_ptr 的局部场景一致。
2. **失败路径**：分别执行提前返回和异常。观察进入 catch 前局部资源已经清理。
3. **配置替换**：data() 借用旧配置，reset(new Resource) 销毁旧配置并接管新的配置，最后 reset() 清空。旧 borrowed 指针已失效，代码不再访问。
4. **PImpl 成员**：方法返回不销毁成员；会话退出后，QScopedPointer 释放 Impl，Impl 的值成员继续自动析构。头文件只声明构造 / 析构，定义放在完整类型可见的 .cpp。
5. **SDK 句柄**：模拟 openHandle / closeHandle API。静态 cleanup 负责关闭，业务抛异常也能恰好关闭一次。模拟句柄实际在堆上分配和释放，未访问真实 SDK。

## 自定义策略

```cpp
struct HandleCleanup {
    static void cleanup(Handle *p) { closeHandle(p); }
};
QScopedPointer<Handle, HandleCleanup> handle(openHandle(...));
```

cleanup 应正确处理空指针，并匹配 API 规定的资源释放方法。Qt 还提供 QScopedPointerArrayDeleter、QScopedPointerPodDeleter、QScopedPointerDeleteLater 等策略；它们不是本页已实现的独立实验。特别是 DeleteLater 只安排删除，依赖事件循环和线程退出规则，不能当成立即析构。

## 注意事项

- `std::move(p)` 只是类型转换，不会凭空给 QScopedPointer 添加移动构造函数。
- data() 不是交出所有权，调用者不能 delete 返回地址。
- reset 后先前借用的地址失效，不应再次解引用。
- 不要接管栈对象，不要与 QObject parent 同时管理同一个对象。
- 本例不使用版本间存在差异或已弃用的所有权交接接口；需要转移时直接选 unique_ptr。
- 私有实现不完整时不要在头文件内联默认析构函数。

练习：把文档会话放进更外层作用域，观察文档析构何时发生；将 SDK 失败改成正常返回，检查关闭次数是否仍为 1。

参考：[QScopedPointer 官方文档](https://doc.qt.io/qt-6/qscopedpointer.html)。
