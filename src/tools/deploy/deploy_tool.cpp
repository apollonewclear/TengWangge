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

QString DeployTool::aiContextSummary() const
{
    if (!m_configPage)
        return {};
    const auto &plans = m_configPage->plans();
    const int idx = m_configPage->currentPlanIndex();
    if (idx < 0 || idx >= plans.size())
        return {};

    const dep::DeployPlan &plan = plans.at(idx);
    const auto flatSteps = dep::flattenPlanSteps(plan);
    QStringList lines;
    lines << QStringLiteral("当前部署方案：%1").arg(plan.name.isEmpty() ? QStringLiteral("(未命名方案)") : plan.name);
    lines << QStringLiteral("方案概要：可执行步骤 %1 项 | 方案变量 %2 个 | 数据库配置 %3 个 | 遇错终止=%4 | 覆盖自动备份=%5")
                 .arg(flatSteps.size())
                 .arg(plan.variables.size())
                 .arg(plan.dbProfiles.size())
                 .arg(plan.stopOnError ? QStringLiteral("是") : QStringLiteral("否"),
                      plan.autoBackup ? QStringLiteral("是") : QStringLiteral("否"));

    if (m_executePage) {
        const auto &records = m_executePage->records();
        if (!records.isEmpty()) {
            int okCnt = 0;
            int failCnt = 0;
            int pendCnt = 0;
            int rbCnt = 0;
            QStringList failureLines;
            QStringList recentDoneLines;
            for (const dep::StepExecutionRecord &r : records) {
                switch (r.state) {
                case dep::StepRunState::Success:
                    ++okCnt;
                    if (recentDoneLines.size() < 3) {
                        recentDoneLines << QStringLiteral("  - [成功 %1] %2 (%3)：%4")
                                               .arg(r.hierarchyNo, r.stepName, dep::stepTypeName(r.type),
                                                    r.summary.left(120));
                    }
                    break;
                case dep::StepRunState::Failed:
                case dep::StepRunState::Canceled:
                    ++failCnt;
                    if (failureLines.size() < 4) {
                        const QString err = !r.errorMessage.isEmpty() ? r.errorMessage : r.summary;
                        failureLines << QStringLiteral("  - [%1 %2] %3 (%4)：%5")
                                            .arg(dep::stepRunStateName(r.state), r.hierarchyNo, r.stepName,
                                                 dep::stepTypeName(r.type), err.left(180));
                    }
                    break;
                case dep::StepRunState::RolledBack:
                    ++rbCnt;
                    break;
                case dep::StepRunState::Pending:
                case dep::StepRunState::Running:
                    ++pendCnt;
                    break;
                case dep::StepRunState::Skipped:
                    break;
                }
            }
            lines << QStringLiteral("执行状态：成功 %1 / 失败 %2 / 待执行 %3 / 已回退 %4（运行中=%5）")
                         .arg(okCnt)
                         .arg(failCnt)
                         .arg(pendCnt)
                         .arg(rbCnt)
                         .arg(m_executePage->isRunning() ? QStringLiteral("是") : QStringLiteral("否"));
            if (!failureLines.isEmpty()) {
                lines << QStringLiteral("失败/异常步骤：");
                lines.append(failureLines);
            } else if (!recentDoneLines.isEmpty()) {
                lines << QStringLiteral("近期已完成步骤：");
                lines.append(recentDoneLines);
            }
        }
    }

    if (m_verifyPage) {
        const dep::VerifyResult &vr = m_verifyPage->result();
        if (!vr.items.isEmpty()) {
            lines << QStringLiteral("最近 MD5 校验：通过 %1 / 不一致 %2 / 缺失 %3 / 错误 %4 / 已覆盖 %5")
                         .arg(vr.passCount)
                         .arg(vr.mismatchCount)
                         .arg(vr.missingCount)
                         .arg(vr.errorCount)
                         .arg(vr.overriddenCount);
            int abnormalShown = 0;
            for (const dep::VerifyItem &it : vr.items) {
                if (it.status == dep::VerifyItemStatus::Pass || it.status == dep::VerifyItemStatus::Overridden)
                    continue;
                if (abnormalShown >= 4)
                    break;
                lines << QStringLiteral("  - 校验异常：%1（%2）").arg(it.targetPath, it.detail.left(120));
                ++abnormalShown;
            }
        }
    }

    QString out = lines.join(QLatin1Char('\n'));
    if (out.size() > 1450)
        out = out.left(1447) + QStringLiteral("...");
    return out;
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
