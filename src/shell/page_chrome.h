#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <Qt>

#include <functional>

class QFrame;
class QLabel;
class QObject;
class QPushButton;
class QSplitter;
class QStyledItemDelegate;
class QTableWidget;
class QWidget;

namespace tw {
namespace ui {

enum class ToastTone {
    Info,
    Success,
    Warning,
    Error
};

// 工具页面共用 UI 脚手架（对齐电力自动化工具高密度浅色工作台规范）：
// 提供带五圆点抓手的纵横分割条、彩色小图标操作按钮、标准数据表格初始化、
// 非阻塞 Toast 通知条、内联 InfoBar 提示条与统一空状态引导卡。
QLabel *makeLabel(const QString &text, const char *role, QWidget *parent = nullptr);
void setRole(QWidget *widget, const char *role);
QFrame *makeCard(QWidget *parent = nullptr);
QFrame *makeToolbar(QWidget *parent = nullptr);
QPushButton *makeActionButton(const QString &text, const QString &iconKey, QWidget *parent = nullptr);
QSplitter *makeSplitter(Qt::Orientation orientation, QWidget *parent = nullptr);
void configureDataTable(QTableWidget *table, const QStringList &headers);
QFrame *makeTableRow(const QStringList &columns, const QList<int> &widths,
                     bool header, bool alternate = false);

// 非阻塞浮动通知条（锚定在所属窗口右上角，自动消失，不打断用户操作）。
QFrame *showToast(QWidget *anchor, ToastTone tone, const QString &message, int durationMs = 2800);

// 页面内联语义提示条（Info / Success / Warning / Error）。
QFrame *makeInfoBar(ToastTone tone, const QString &text, QWidget *parent = nullptr);

// 统一居中空状态与拖拽引导卡（图标 + 标题 + 说明 + 可选主操作按钮）。
QFrame *makeEmptyState(const QString &iconKey, const QString &title, const QString &description,
                       const QString &actionText = QString(),
                       std::function<void()> onAction = {},
                       QWidget *parent = nullptr);

// Linear / GitHub 风格表格「语义状态胶囊」Delegate：
// 自动将“成功/匹配/失败/差异/跳过/尚未执行”等状态文字绘制为圆角语义胶囊（带状态圆点，自动适配深浅主题）。
QStyledItemDelegate *makeStatusPillDelegate(QObject *parent = nullptr);

} // namespace ui
} // namespace tw
