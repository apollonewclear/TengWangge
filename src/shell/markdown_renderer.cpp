#include "shell/markdown_renderer.h"

#include <md4c-html.h>

#include <QByteArray>

namespace tw {
namespace {

void mdHtmlChunkCallback(const MD_CHAR *text, MD_SIZE size, void *userdata)
{
    auto *out = static_cast<QByteArray *>(userdata);
    if (out && text && size > 0)
        out->append(text, static_cast<int>(size));
}

} // namespace

QString MarkdownRenderer::toBodyHtml(const QString &markdown)
{
    const QByteArray utf8 = markdown.toUtf8();
    if (utf8.isEmpty())
        return {};

    QByteArray htmlOut;
    htmlOut.reserve(utf8.size() * 2);
    const unsigned parserFlags = MD_DIALECT_GITHUB | MD_FLAG_STRIKETHROUGH | MD_FLAG_TABLES
                               | MD_FLAG_TASKLISTS | MD_FLAG_NOHTML;
    const int rc = md_html(utf8.constData(), static_cast<MD_SIZE>(utf8.size()),
                           &mdHtmlChunkCallback, &htmlOut, parserFlags, 0);
    if (rc != 0)
        return markdown.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br/>"));
    return QString::fromUtf8(htmlOut);
}

QString MarkdownRenderer::wrapDocumentHtml(const QString &bodyInnerHtml, bool darkMode)
{
    const QString textCol = darkMode ? QStringLiteral("#E2E8F0") : QStringLiteral("#0F172A");
    const QString mutedCol = darkMode ? QStringLiteral("#94A3B8") : QStringLiteral("#475569");
    const QString codeBg = darkMode ? QStringLiteral("#090D16") : QStringLiteral("#F1F5F9");
    const QString codeBorder = darkMode ? QStringLiteral("#1E293B") : QStringLiteral("#CBD5E1");
    const QString accentCol = darkMode ? QStringLiteral("#38BDF8") : QStringLiteral("#2563EB");
    const QString thBg = darkMode ? QStringLiteral("#162033") : QStringLiteral("#E2E8F0");

    return QStringLiteral(
               "<html><head><style>"
               "body { color: %1; font-family: 'Noto Sans CJK SC','PingFang SC',sans-serif; font-size: 12px; line-height: 1.38; margin: 0; padding: 0; }"
               "h1, h2, h3, h4 { color: %5; margin-top: 4px; margin-bottom: 4px; font-size: 13px; font-weight: 700; }"
               "p { margin-top: 3px; margin-bottom: 4px; }"
               "ul, ol { margin-top: 3px; margin-bottom: 4px; padding-left: 16px; }"
               "li { margin-bottom: 2px; }"
               "code { background-color: %3; color: %5; padding: 1px 3px; font-family: monospace; font-size: 11.5px; }"
               "pre { background-color: %3; border: 1px solid %4; padding: 6px 8px; margin: 4px 0; font-family: monospace; font-size: 11px; line-height: 1.18; color: %1; white-space: pre-wrap; }"
               "pre code { background-color: transparent; color: %1; padding: 0; }"
               "blockquote { border-left: 3px solid %5; padding-left: 8px; color: %2; margin: 4px 0; }"
               "table { border-collapse: collapse; margin: 4px 0; width: 100%; font-size: 11.5px; }"
               "th { background-color: %6; color: %1; border: 1px solid %4; padding: 3px 6px; font-weight: 600; }"
               "td { border: 1px solid %4; padding: 3px 6px; }"
               "</style></head><body>%7</body></html>")
        .arg(textCol, mutedCol, codeBg, codeBorder, accentCol, thBg, bodyInnerHtml);
}

} // namespace tw
