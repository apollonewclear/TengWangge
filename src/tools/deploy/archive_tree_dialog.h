#pragma once

#include "tools/deploy/deploy_engine.h"

#include <QDialog>
#include <QVector>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;

namespace tw {

class FrozenColumnTreeWidget;

// 可搜索的压缩包目录树浏览 / 选择弹窗：
// 适配几千个文件的大型安装包，支持按目录折叠展开、目录内文件数统计与实时关键字检索。
class ArchiveTreeDialog : public QDialog
{
    Q_OBJECT

public:
    enum class Mode
    {
        PreviewOnly,   // 只读预检浏览（展示全部目录与文件）
        PickDirectory, // 仅选择目录（用于“目录拷贝”源路径）
        PickFile       // 仅选择文件（用于“文件拷贝”源路径）
    };

    struct Source
    {
        QString label;
        QString baseExpr; // 如 "${EXTRACT_DIR}" 或具体解压目录
        QString archivePath;
        dep::ArchiveInspectResult inspect;
    };

    ArchiveTreeDialog(Mode mode, const QVector<Source> &sources, QWidget *parent = nullptr);

    QString selectedPathExpression() const { return m_selectedExpr; }
    void setSearchText(const QString &text);
    int visibleLeafCountForTest() const;

private:
    void rebuildTreeForCurrentSource();
    void applyFilter();
    bool filterRecursive(QTreeWidgetItem *item, const QString &kw);
    void updateSelectionState();
    void acceptCurrent();

    Mode m_mode = Mode::PreviewOnly;
    QVector<Source> m_sources;
    QString m_selectedExpr;

    QComboBox *m_sourceCombo = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QLabel *m_summaryLabel = nullptr;
    FrozenColumnTreeWidget *m_tree = nullptr;
    QLabel *m_selectedLabel = nullptr;
    QPushButton *m_okBtn = nullptr;
    QTimer *m_filterTimer = nullptr;
};

} // namespace tw
