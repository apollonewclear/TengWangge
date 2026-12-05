#pragma once

#include "core/tool_info.h"

#include <QDialog>
#include <QStringList>
#include <QVector>

class QLineEdit;
class QListWidget;

namespace tw {

// Ctrl+K 全局命令面板：同时检索全部工具模块（支持拼音首字母）与全局工作台动作（切换深色主题、紧凑密度、折叠侧栏等）。
class QuickLauncherDialog : public QDialog
{
    Q_OBJECT

public:
    struct CommandItem
    {
        QString id;
        QString title;
        QString summary;
        QString iconKey;
        QStringList keywords;
    };

    explicit QuickLauncherDialog(QWidget *parent = nullptr);

    void setTools(const QVector<ToolInfo> &tools, const QVector<bool> &available);
    void setCommands(const QVector<CommandItem> &commands);
    void setQuery(const QString &query);

    int matchedCount() const;
    int selectedToolIndex() const { return m_selectedIndex; }
    QString selectedCommandId() const { return m_selectedCommandId; }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void rebuildList();
    void acceptCurrent();

    QVector<ToolInfo> m_tools;
    QVector<bool> m_available;
    QVector<CommandItem> m_commands;
    int m_selectedIndex = -1;
    QString m_selectedCommandId;

    QLineEdit *m_query = nullptr;
    QListWidget *m_list = nullptr;
};

} // namespace tw
