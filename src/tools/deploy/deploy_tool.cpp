#include "tools/deploy/deploy_tool.h"

#include "tools/deploy/deploy_config_page.h"
#include "tools/deploy/deploy_execute_page.h"
#include "tools/deploy/deploy_verify_page.h"

#include <QObject>

namespace tw {

ToolInfo DeployTool::info() const
{
    ToolInfo info;
    info.id = QStringLiteral("deploy");
    info.title = QStringLiteral("平台部署");
    info.summary = QStringLiteral("可配置化软件平台部署：解压/目录拷贝/文件拷贝编排、可视化全量与单步执行及覆盖推演 MD5 校验");
    info.iconKey = QStringLiteral("deploy");
    info.category = QStringLiteral("部署运维");
    info.keywords = QStringList{QStringLiteral("ptbs"), QStringLiteral("release"), QStringLiteral("config"),
                                QStringLiteral("xml"), QStringLiteral("sql"), QStringLiteral("dm8"),
                                QStringLiteral("disql"), QStringLiteral("发布"), QStringLiteral("配置")};
    info.order = 25;
    return info;
}

bool DeployTool::initialize(const ToolContext &context, QString *)
{
    m_context = context;
    return true;
}

QVector<ToolPage> DeployTool::createPages()
{
    auto *config = new DeployConfigPage(m_context.services);
    auto *execute = new DeployExecutePage(m_context.services);
    auto *verify = new DeployVerifyPage(m_context.services);

    m_configPage = config;
    m_executePage = execute;
    m_verifyPage = verify;

    QObject::connect(config, &DeployConfigPage::plansChanged, execute,
                     [execute, verify](const QVector<dep::DeployPlan> &plans, int curIdx) {
                         if (execute && !execute->isRunning())
                             execute->setPlans(plans, curIdx);
                         if (verify && !verify->isRunning())
                             verify->setPlans(plans, curIdx);
                     });

    execute->setPlans(config->plans(), config->currentPlanIndex());
    verify->setPlans(config->plans(), config->currentPlanIndex());

    QVector<ToolPage> pages;
    pages.append({PageInfo{QStringLiteral("config"), QStringLiteral("流程配置"),
                           QStringLiteral("可视化配置解压、目录拷贝与文件拷贝流程"), QStringLiteral("add")},
                  config});
    pages.append({PageInfo{QStringLiteral("execute"), QStringLiteral("可视化执行"),
                           QStringLiteral("全量/单步执行、实时流程图状态与执行日志"), QStringLiteral("play")},
                  execute});
    pages.append({PageInfo{QStringLiteral("verify"), QStringLiteral("结果校验"),
                           QStringLiteral("全量覆盖推演与单步逐文件 MD5 校验报告"), QStringLiteral("compare")},
                  verify});
    return pages;
}

void DeployTool::activated()
{
    m_context.services.showStatus(StatusState::Info,
                                  QStringLiteral("平台部署就绪：支持流程编排、可视化执行与 MD5 覆盖推演校验"));
}

void DeployTool::pageActivated(const QString &pageId)
{
    if (pageId == QLatin1String("config")) {
        m_context.services.showStatus(StatusState::Info,
                                      QStringLiteral("流程配置：支持解压缩、目录拷贝、文件拷贝及 ${EXTRACT_DIR} 变量"));
    } else if (pageId == QLatin1String("execute")) {
        m_context.services.showStatus(StatusState::Info,
                                      QStringLiteral("可视化执行：支持执行前预检、全量执行、单步推进与覆盖前自动备份"));
    } else if (pageId == QLatin1String("verify")) {
        m_context.services.showStatus(StatusState::Info,
                                      QStringLiteral("结果校验：全量校验自动推演跨步骤同名覆盖，逐文件核对 32 位 MD5"));
    }
}

void DeployTool::themeChanged()
{
    if (m_executePage)
        m_executePage->refreshTheme();
}

void DeployTool::shutdown()
{
    if (m_configPage)
        m_configPage->abort();
    if (m_executePage)
        m_executePage->abort();
    if (m_verifyPage)
        m_verifyPage->abort();
}

DeployConfigPage *DeployTool::configPage() const { return m_configPage.data(); }
DeployExecutePage *DeployTool::executePage() const { return m_executePage.data(); }
DeployVerifyPage *DeployTool::verifyPage() const { return m_verifyPage.data(); }

} // namespace tw
