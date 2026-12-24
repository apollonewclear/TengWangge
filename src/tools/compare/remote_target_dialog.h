#pragma once

#include "tools/compare/remote_compare.h"

#include <QDialog>

class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTreeWidget;
class QTreeWidgetItem;

namespace tw {

class RemoteTargetDialog : public QDialog
{
    Q_OBJECT

public:
    enum class Mode { File, Directory };

    explicit RemoteTargetDialog(Mode mode, const cmp::RemoteTarget &initial = {},
                                QWidget *parent = nullptr);

    cmp::RemoteTarget target() const;

private:
    void testConnection();
    void browsePath(const QString &overridePath = QString());
    void onItemDoubleClicked(QTreeWidgetItem *item, int column);
    void acceptIfValid();
    cmp::RemoteTarget currentInput() const;

    Mode m_mode = Mode::Directory;
    QLineEdit *m_hostEdit = nullptr;
    QSpinBox *m_portSpin = nullptr;
    QLineEdit *m_userEdit = nullptr;
    QLineEdit *m_passEdit = nullptr;
    QLineEdit *m_keyEdit = nullptr;
    QLineEdit *m_pathEdit = nullptr;
    QLabel *m_statusLabel = nullptr;
    QTreeWidget *m_tree = nullptr;
    QPushButton *m_upBtn = nullptr;
    QString m_parentPath;
};

} // namespace tw
