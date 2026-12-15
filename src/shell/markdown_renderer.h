#pragma once

#include <QString>

namespace tw {

// 基于外部开源引擎 MD4C (CommonMark + GFM) 的高速 Markdown → 主题化 HTML 渲染器。
class MarkdownRenderer
{
public:
    static QString toBodyHtml(const QString &markdown);
    static QString wrapDocumentHtml(const QString &bodyInnerHtml, bool darkMode);
};

} // namespace tw
