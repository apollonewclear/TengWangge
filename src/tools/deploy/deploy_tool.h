#pragma once

#include "shell/i_tool.h"

#include <QPointer>

namespace tw {

class DeployConfigPage;
class DeployExecutePage;
class DeployVerifyPage;

// 可配置化软件平台部署工具：
// 提供 流程配置 / 可视化执行 / 结果校验 三个协作页面。
class DeployTool final : public ITool
{
public:
    ToolInfo info() const override;
    bool initialize(const ToolContext &context, QString *error) override;
    QVector<ToolPage> createPages() override;
    void activated() override;
    void pageActivated(const QString &pageId) override;
    void themeChanged() override;
    QString aiContextSummary() const override;
    void shutdown() override;

    DeployConfigPage *configPage() const;
    DeployExecutePage *executePage() const;
    DeployVerifyPage *verifyPage() const;

private:
    ToolContext m_context;
    QPointer<DeployConfigPage> m_configPage;
    QPointer<DeployExecutePage> m_executePage;
    QPointer<DeployVerifyPage> m_verifyPage;
};

} // namespace tw
