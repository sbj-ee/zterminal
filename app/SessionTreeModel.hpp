#pragma once

#include "FolderColor.hpp"
#include "SessionIndex.hpp"

#include <QAbstractItemModel>
#include <QHash>
#include <QSortFilterProxyModel>
#include <QString>
#include <QStringList>

#include <memory>
#include <vector>

namespace zterminal {

// Scalable tree model over SessionIndex:
//   - Optional virtual top-level "Favorites" and "Recents" sections, shown ONLY
//     when non-empty (so fresh/small setups stay completely uncluttered).
//   - Arbitrary-depth nested folder nodes (RegionA -> Site01 -> Core) with
//     curated muted color dots and descendant session counts.
//   - Root-level sessions sit directly at the top when they have no folder.
//   - Supports multi-session drag-and-drop onto folders or root.
class SessionTreeModel : public QAbstractItemModel
{
    Q_OBJECT
public:
    enum class NodeKind {
        Root,
        VirtualFavorites,
        VirtualRecents,
        Folder,
        Session,
    };

    enum Role {
        NodeKindRole = Qt::UserRole + 1,
        SessionNameRole,
        FolderPathRole,
        ColorIdRole,
        IsVirtualChildRole,
    };

    static constexpr const char *kMimeType = "application/x-zterminal-sessions";

    explicit SessionTreeModel(QObject *parent = nullptr);
    ~SessionTreeModel() override;

    // Rebuilds the tree from the cached SessionIndex, FolderColorStore, and
    // recent-session names (purely in memory; no per-session disk reads).
    // extraFolders: explicitly created folders (kept visible even when empty).
    void rebuild(const SessionIndex &index, const FolderColorStore &colors, const QStringList &recents,
                 const QStringList &extraFolders = {});

    QModelIndex index(int row, int column, const QModelIndex &parent = {}) const override;
    QModelIndex parent(const QModelIndex &child) const override;
    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;
    Qt::DropActions supportedDropActions() const override;
    QStringList mimeTypes() const override;
    QMimeData *mimeData(const QModelIndexList &indexes) const override;
    bool dropMimeData(const QMimeData *data, Qt::DropAction action, int row, int column,
                      const QModelIndex &parent) override;

    // O(1) lookup for the real (non-virtual) session node or folder node.
    QModelIndex indexForSession(const QString &name) const;
    QModelIndex indexForFolder(const QString &folderPath) const;
    const SessionConfig *sessionConfigFor(const QModelIndex &index) const;

signals:
    void sessionsDroppedToFolder(const QStringList &sessionNames, const QString &targetFolder);

private:
    struct Node {
        NodeKind kind = NodeKind::Root;
        QString label;
        QString sessionName; // for Session nodes
        QString folderPath;  // for Folder nodes (normalized full path)
        QString colorId;     // effective color id for Folder nodes
        int descendantSessions = 0;
        bool isVirtualChild = false;
        Node *parent = nullptr;
        int row = 0;
        std::vector<std::unique_ptr<Node>> children;
    };

    Node *nodeFromIndex(const QModelIndex &idx) const;
    QModelIndex indexFromNode(const Node *node) const;

    std::unique_ptr<Node> m_root;
    QHash<QString, SessionConfig> m_sessions;
    QHash<QString, Node *> m_primarySessionNodes;
    QHash<QString, Node *> m_folderNodes;
};

// Recursive filter proxy over SessionTreeModel.
// Matches folder path, session name, host, and tags using fuzzyMatchSession().
// Hides virtual Favorites/Recents sections while a filter query is active so
// matching sessions appear once in their real folder location.
class SessionFilterProxyModel : public QSortFilterProxyModel
{
    Q_OBJECT
public:
    explicit SessionFilterProxyModel(QObject *parent = nullptr);

    QString filterQuery() const { return m_query; }
    void setFilterQuery(const QString &query);

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;

private:
    QString m_query;
};

} // namespace zterminal
