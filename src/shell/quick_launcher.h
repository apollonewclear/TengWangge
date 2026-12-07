#pragma once

#include "core/tool_info.h"

#include <QDialog>
#include <QStringList>
#include <QVector>

class QLabel;
class QLineEdit;
class QListWidget;

namespace tw {

// Ctrl+K Raycast 风格悬浮命令面板：
// 无边框圆角悬浮窗 + 40px 大搜索框 + 双行富样式卡片 Delegate（图标徽章 + 分类胶囊 + 右侧快捷键帽），
// 同时支持拼音首字母检索全部工具模块与一键执行全局工作台动作。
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
        QString shortcutHint;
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
    void showEvent(QShowEvent *event) override;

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
    QLabel *m_countLbl = nullptr;
};

} // namespace tw
