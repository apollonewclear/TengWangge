#include "tools/filter_unique_high/high_filter_tool.h"

namespace tw {

HighFilterTool::~HighFilterTool()
{
    shutdown();
}

ToolInfo HighFilterTool::info() const
{
    ToolInfo info;
    info.id = QStringLiteral("filter-unique-high");
    info.title = QStringLiteral("筛选去重");
    info.summary = QStringLiteral("按名单对目录做不区分大小写的子串筛选，确认后才删除");
    info.iconKey = QStringLiteral("filter-unique");
    info.category = QStringLiteral("文件与对比");
    info.keywords = QStringList{QStringLiteral("sxqz"), QStringLiteral("filter"), QStringLiteral("unique"),
                                QStringLiteral("dedup"), QStringLiteral("clean"), QStringLiteral("过滤"),
                                QStringLiteral("去重")};
    info.order = 35;
    return info;
}

bool HighFilterTool::initialize(const ToolContext &context, QString *error)
{
    m_context = context;
    QString dirError;
    m_dataDir = context.services.dataDir(&dirError);
    if (m_dataDir.isEmpty()) {
        if (error)
            *error = dirError.isEmpty() ? QStringLiteral("数据目录不可用") : dirError;
        return false;
    }
    return true;
}

QVector<ToolPage> HighFilterTool::createPages()
{
    auto *page = new HighFilterPage(m_context.services, m_dataDir, m_context.dialogParent);
    m_page = page;

    QVector<ToolPage> pages;
    pages.append({PageInfo{QStringLiteral("board"), QStringLiteral("筛选"),
                           QStringLiteral("按名单筛选目录中的文件"), QStringLiteral("status")},
                  page});
    return pages;
}

QString HighFilterTool::aiContextSummary() const
{
    return m_page ? m_page->aiContextSummary() : QString();
}

void HighFilterTool::shutdown()
{
    if (m_page)
        m_page->abort();
}

} // namespace tw
