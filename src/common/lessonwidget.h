#pragma once
#include "trace.h"
#include <QWidget>

class QComboBox;
class QLabel;
class QPlainTextEdit;

// 仅复用展示逻辑；实际内存管理用法位于各 demos 目录。
class LessonWidget : public QWidget
{
public:
    LessonWidget(const QString &title, const QString &note, Scenarios scenarios,
                 QWidget *parent = nullptr, QString counterLabel = QStringLiteral("Resource"));
    void selectScenario(int index);
    void runSelected();
    bool runAll();
    const Trace &lastTrace() const { return last_; }
private:
    void updateScenario();
    void showResult();
    Scenarios scenarios_;
    Trace last_;
    QString counterLabel_;
    QComboBox *choice_;
    QLabel *description_;
    QLabel *expected_;
    QLabel *status_;
    QPlainTextEdit *code_;
    QPlainTextEdit *log_;
};
