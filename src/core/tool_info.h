#pragma once

#include <QString>
#include <QStringList>

namespace tw {

// 工具与页面标识：小写字母开头，由小写字母、数字组成，可用 . 或 - 分段。
// 例如 "welcome"、"task-demo"、"deploy.history"。标识会进入目录名和
// 对象名，所以限制字符集，不允许路径分隔符和大小写差异。
bool isValidIdentifier(const QString &id);

struct PageInfo
{
    QString id;
    QString title;
    QString summary;
    QString iconKey;
};

struct ToolInfo
{
    QString id;
    QString title;
    QString summary;
    QString iconKey;
    QString category; // 业务分类（用于工具中心、侧边栏与 Ctrl+K 速搜分组；为空时归入“通用工具”）
    QStringList keywords; // 检索关键词（支持拼音首字母、英文别名、业务缩写）
    int order = 100;  // 越小越靠前；相同时保持注册顺序
    bool defaultPinned = true; // 是否默认固定在常用栏

    QString effectiveCategory() const
    {
        return category.trimmed().isEmpty() ? QStringLiteral("通用工具") : category.trimmed();
    }

    bool matchesQuery(const QString &query) const
    {
        const QString trimmed = query.trimmed();
        if (trimmed.isEmpty())
            return true;
        const QStringList terms = trimmed.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        const QString cat = effectiveCategory();
        for (const QString &term : terms) {
            bool hit = title.contains(term, Qt::CaseInsensitive)
                    || id.contains(term, Qt::CaseInsensitive)
                    || summary.contains(term, Qt::CaseInsensitive)
                    || cat.contains(term, Qt::CaseInsensitive);
            if (!hit) {
                for (const QString &kw : keywords) {
                    if (kw.contains(term, Qt::CaseInsensitive)) {
                        hit = true;
                        break;
                    }
                }
            }
            if (!hit)
                return false;
        }
        return true;
    }
};

} // namespace tw
