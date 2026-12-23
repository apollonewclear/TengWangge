#include "tools/custom_scripts/custom_scripts_tool.h"

#include "tools/custom_scripts/custom_scripts_page.h"

namespace tw {

ToolInfo CustomScriptsTool::info() const
{
    ToolInfo info;
    info.id = QStringLiteral("custom-scripts");
    info.title = QStringLiteral("自定义脚本");
    info.summary = QStringLiteral("手动新增与管理自定义脚本功能，实时执行并返回过程日志与结果");
    info.iconKey = QStringLiteral("script");
    info.category = QStringLiteral("运维与部署");
    info.keywords = QStringList{QStringLiteral("zdyjb"), QStringLiteral("script"), QStringLiteral("shell"),
                                QStringLiteral("python"), QStringLiteral("bash"), QStringLiteral("脚本"),
                                QStringLiteral("扩展"), QStringLiteral("命令"), QStringLiteral("执行")};
    info.order = 32;
    info.defaultPinned = true;
    return info;
}

bool CustomScriptsTool::initialize(const ToolContext &context, QString *error)
{
    m_context = context;
    m_dataDir = context.services.dataDir(error);
    return !m_dataDir.isEmpty();
}

QVector<ToolPage> CustomScriptsTool::createPages()
{
    auto *page = new CustomScriptsPage(m_context.services, m_dataDir, m_context.dialogParent);
    m_page = page;

    QVector<ToolPage> pages;
    pages.append({PageInfo{QStringLiteral("runner"), QStringLiteral("自定义脚本"),
                           QStringLiteral("新增、编辑与实时执行自定义脚本功能"), QStringLiteral("script")},
                  page});
    return pages;
}

void CustomScriptsTool::activated()
{
    if (m_page)
        m_page->refreshSyntaxTheme();
    m_context.services.showStatus(StatusState::Info,
                                  QStringLiteral("自定义脚本就绪：内置 QSourceHighliter 多语言语法高亮与异步流式输出"));
}

void CustomScriptsTool::themeChanged()
{
    if (m_page)
        m_page->refreshSyntaxTheme();
}

void CustomScriptsTool::shutdown()
{
    if (m_page) {
        m_page->persistPendingEdits();
        m_page->abort();
    }
}

CustomScriptsPage *CustomScriptsTool::page() const
{
    return m_page.data();
}

} // namespace tw
