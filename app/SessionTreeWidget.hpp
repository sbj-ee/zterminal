#pragma once

#include <QGroupBox>

class QLineEdit;
class QPushButton;
class QTreeView;

namespace zterminal {

class SessionTreeModel;
class SessionFilterProxyModel;

// Left side of the Sessions dialog ("Saved Sessions"): the session name field,
// the live filter with Expand/Collapse All, the folder tree of saved sessions
// (drag-and-drop moves), Load/Save/Delete, Export/Import and the storage note.
// SessionDialog wires the signals and owns the behaviour.
class SessionTreeWidget : public QGroupBox
{
    Q_OBJECT
public:
    explicit SessionTreeWidget(const QString &storeDirectory, QWidget *parent = nullptr);

    QLineEdit *m_name = nullptr;
    QLineEdit *m_filter = nullptr;
    QPushButton *m_expandAll = nullptr;
    QPushButton *m_collapseAll = nullptr;
    SessionTreeModel *m_model = nullptr;
    SessionFilterProxyModel *m_proxy = nullptr;
    QTreeView *m_tree = nullptr;
    QPushButton *m_load = nullptr;
    QPushButton *m_save = nullptr;
    QPushButton *m_delete = nullptr;
    QPushButton *m_export = nullptr;
    QPushButton *m_import = nullptr;
    QPushButton *m_newFolder = nullptr;
};

} // namespace zterminal
