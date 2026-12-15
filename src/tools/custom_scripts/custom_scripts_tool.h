#pragma once

#include "shell/i_tool.h"

#include <QPointer>

namespace tw {

class CustomScriptsPage;

// 自定义脚本扩展工具：允许用户手动新增、管理、保存任意 Shell/Python 脚本功能，
// 并实时异步执行、流式展示执行过程与返回结果，支持历史回溯与一键分屏对比输出。
class CustomScriptsTool : public ITool
{
public:
    ToolInfo info() const override;
    bool initialize(const ToolContext &context, QString *error) override;
    QVector<ToolPage> createPages() override;
    void activated() override;
    void themeChanged() override;
    QString aiContextSummary() const override;
    bool handleIntent(const ToolIntent &intent) override;
    void shutdown() override;

    CustomScriptsPage *page() const;

private:
    ToolContext m_context;
    QString m_dataDir;
    QPointer<CustomScriptsPage> m_page;
};

} // namespace tw
