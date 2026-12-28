#include "SessionTreeWidget.hpp"

#include "SessionDialogFields.hpp"
#include "SessionTreeModel.hpp"

#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeView>
#include <QVBoxLayout>

namespace zterminal {

using sessiondialog::lineEdit;

SessionTreeWidget::SessionTreeWidget(const QString &storeDirectory, QWidget *parent)
    : QGroupBox(QStringLiteral("Saved Sessions"), parent)
{
    
    auto *savedLayout = new QVBoxLayout(this);
    m_name = lineEdit("name", QStringLiteral("Session name"));
    savedLayout->addWidget(m_name);
    auto *filterRow = new QHBoxLayout;
    m_filter = lineEdit("sessionFilter", QStringLiteral("Filter by name, host, folder, or tag\u2026"));
    m_filter->setClearButtonEnabled(true);
    m_expandAll = new QPushButton(QStringLiteral("+"));
    m_expandAll->setObjectName(QStringLiteral("expandAll"));
    m_expandAll->setToolTip(QStringLiteral("Expand all folders"));
    m_expandAll->setAutoDefault(false);
    m_expandAll->setFixedWidth(28);
    m_collapseAll = new QPushButton(QStringLiteral("\u2212"));
    m_collapseAll->setObjectName(QStringLiteral("collapseAll"));
    m_collapseAll->setToolTip(QStringLiteral("Collapse all folders"));
    m_collapseAll->setAutoDefault(false);
    m_collapseAll->setFixedWidth(28);
    filterRow->addWidget(m_filter, 1);
    filterRow->addWidget(m_expandAll);
    filterRow->addWidget(m_collapseAll);
    savedLayout->addLayout(filterRow);

    m_model = new SessionTreeModel(this);
    m_proxy = new SessionFilterProxyModel(this);
    m_proxy->setSourceModel(m_model);
    m_tree = new QTreeView;
    m_tree->setObjectName(QStringLiteral("sessionList"));
    m_tree->setModel(m_proxy);
    m_tree->setHeaderHidden(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setMinimumWidth(230);
    m_tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_tree->setDragEnabled(true);
    m_tree->setAcceptDrops(true);
    m_tree->setDropIndicatorShown(true);
    m_tree->setDragDropMode(QAbstractItemView::InternalMove);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    savedLayout->addWidget(m_tree, 1);
    auto *savedButtons = new QHBoxLayout;
    m_load = new QPushButton(QStringLiteral("&Load"));
    m_save = new QPushButton(QStringLiteral("&Save"));
    m_delete = new QPushButton(QStringLiteral("&Delete"));
    m_load->setObjectName(QStringLiteral("load"));
    m_save->setObjectName(QStringLiteral("save"));
    m_delete->setObjectName(QStringLiteral("delete"));
    for (QPushButton *b : {m_load, m_save, m_delete}) {
        b->setAutoDefault(false);
        savedButtons->addWidget(b);
    }
    savedLayout->addLayout(savedButtons);
    auto *ioButtons = new QHBoxLayout;
    m_export = new QPushButton(QStringLiteral("&Export\u2026"));
    m_import = new QPushButton(QStringLiteral("&Import\u2026"));
    m_export->setObjectName(QStringLiteral("exportSessions"));
    m_import->setObjectName(QStringLiteral("importSessions"));
    m_export->setToolTip(QStringLiteral("Save all sessions to a JSON file (passwords are never exported)"));
    m_import->setToolTip(QStringLiteral("Merge sessions from an exported JSON file, after reviewing them "
                                        "(no passwords; \"Use stored password\" is switched off on imported sessions)"));
    for (QPushButton *b : {m_export, m_import}) {
        b->setAutoDefault(false);
        ioButtons->addWidget(b);
    }
    m_newFolder = new QPushButton(QStringLiteral("New &Folder\u2026"));
    m_newFolder->setObjectName(QStringLiteral("newFolder"));
    m_newFolder->setToolTip(QStringLiteral("Create a folder (it stays visible while empty). "
                                           "Right-click the tree to rename or delete folders."));
    m_newFolder->setAutoDefault(false);
    ioButtons->addStretch(1);
    ioButtons->addWidget(m_newFolder);
    savedLayout->addLayout(ioButtons);
    auto *where = new QLabel(QStringLiteral("<small>Stored in %1 (no passwords; stored passwords live only in the encrypted vault)</small>")
                                 .arg(QDir::toNativeSeparators(storeDirectory).replace(QDir::homePath(), QStringLiteral("~"))));
    where->setWordWrap(true);
    savedLayout->addWidget(where);
}

} // namespace zterminal
