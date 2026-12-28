#include "SessionTreeModel.hpp"

#include "AppSettings.hpp"

#include <QFont>
#include <QMimeData>
#include <QSet>
#include <QtGlobal>

#include <algorithm>

namespace zterminal {

namespace {

bool ciLess(const QString &a, const QString &b)
{
    const int c = QString::compare(a, b, Qt::CaseInsensitive);
    return c != 0 ? c < 0 : a < b;
}

} // namespace

SessionTreeModel::SessionTreeModel(QObject *parent)
    : QAbstractItemModel(parent)
    , m_root(std::make_unique<Node>())
{
}

SessionTreeModel::~SessionTreeModel() = default;

void SessionTreeModel::rebuild(const SessionIndex &index, const FolderColorStore &colors,
                               const QStringList &recents, const QStringList &extraFolders)
{
    beginResetModel();
    m_root = std::make_unique<Node>();
    m_sessions.clear();
    m_primarySessionNodes.clear();
    m_folderNodes.clear();

    const QList<SessionConfig> allSessions = index.all();
    m_sessions.reserve(allSessions.size());
    for (const SessionConfig &s : allSessions) {
        m_sessions.insert(s.name, s);
    }

    auto addChild = [](Node *parent, std::unique_ptr<Node> child) -> Node * {
        child->parent = parent;
        child->row = static_cast<int>(parent->children.size());
        Node *raw = child.get();
        parent->children.push_back(std::move(child));
        return raw;
    };

    // 1. Virtual Favorites section (only if non-empty).
    QStringList favNames;
    for (const SessionConfig &s : allSessions) {
        if (s.favorite) {
            favNames << s.name;
        }
    }
    if (!favNames.isEmpty()) {
        auto favNode = std::make_unique<Node>();
        favNode->kind = NodeKind::VirtualFavorites;
        favNode->label = QStringLiteral("Favorites");
        favNode->descendantSessions = static_cast<int>(favNames.size());
        Node *favPtr = addChild(m_root.get(), std::move(favNode));
        for (const QString &name : favNames) {
            auto sn = std::make_unique<Node>();
            sn->kind = NodeKind::Session;
            sn->label = name;
            sn->sessionName = name;
            sn->isVirtualChild = true;
            addChild(favPtr, std::move(sn));
        }
    }

    // 2. Virtual Recents section (only if non-empty and present in index).
    QStringList validRecents;
    for (const QString &name : recents) {
        if (m_sessions.contains(name) && !validRecents.contains(name)) {
            validRecents << name;
        }
    }
    if (!validRecents.isEmpty()) {
        auto recNode = std::make_unique<Node>();
        recNode->kind = NodeKind::VirtualRecents;
        recNode->label = QStringLiteral("Recents");
        recNode->descendantSessions = static_cast<int>(validRecents.size());
        Node *recPtr = addChild(m_root.get(), std::move(recNode));
        for (const QString &name : validRecents) {
            auto sn = std::make_unique<Node>();
            sn->kind = NodeKind::Session;
            sn->label = name;
            sn->sessionName = name;
            sn->isVirtualChild = true;
            addChild(recPtr, std::move(sn));
        }
    }

    // 3. Build nested folder hierarchy from all sessions' folder paths.
    const QMap<QString, QString> colorMap = colors.allColors();
    auto effectiveColor = [&colorMap](QString path) -> QString {
        while (!path.isEmpty()) {
            const auto it = colorMap.constFind(path);
            if (it != colorMap.constEnd() && !it.value().isEmpty()) {
                return it.value();
            }
            const qsizetype slash = path.lastIndexOf(QLatin1Char('/'));
            if (slash < 0) {
                break;
            }
            path = path.left(slash);
        }
        return {};
    };

    // Ensure every folder path exists in sorted order so sibling folders stay sorted.
    QStringList folderPaths = index.allFolders();
    for (const QString &extra : extraFolders) {
        QString f = normalizeFolderPath(extra);
        while (!f.isEmpty()) {
            if (!folderPaths.contains(f)) {
                folderPaths << f;
            }
            const qsizetype slash = f.lastIndexOf(QLatin1Char('/'));
            if (slash < 0) {
                break;
            }
            f = f.left(slash);
        }
    }
    for (const QString &folderPath : folderPaths) {
        const QStringList parts = folderPath.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        Node *cur = m_root.get();
        QString built;
        for (const QString &part : parts) {
            built = built.isEmpty() ? part : (built + QLatin1Char('/') + part);
            auto it = m_folderNodes.constFind(built);
            if (it != m_folderNodes.constEnd()) {
                cur = it.value();
                continue;
            }
            auto fn = std::make_unique<Node>();
            fn->kind = NodeKind::Folder;
            fn->label = part;
            fn->folderPath = built;
            fn->colorId = effectiveColor(built);
            cur = addChild(cur, std::move(fn));
            m_folderNodes.insert(built, cur);
        }
    }

    // 4. Attach sessions to their folder (or root when folder is empty).
    for (const SessionConfig &s : allSessions) {
        const QString fp = normalizeFolderPath(s.folder);
        Node *parent = fp.isEmpty() ? m_root.get() : m_folderNodes.value(fp, m_root.get());
        auto sn = std::make_unique<Node>();
        sn->kind = NodeKind::Session;
        sn->label = s.name;
        sn->sessionName = s.name;
        sn->folderPath = fp;
        Node *raw = addChild(parent, std::move(sn));
        m_primarySessionNodes.insert(s.name, raw);

        // Increment descendant session counts up the folder chain.
        for (Node *p = parent; p && p->kind == NodeKind::Folder; p = p->parent) {
            ++p->descendantSessions;
        }
    }

    // Sort children within each folder: folders first (A-Z), then sessions (A-Z).
    // Root keeps VirtualFavorites and VirtualRecents at the top, then folders, then root sessions.
    auto sortChildren = [](Node *node, auto &&self) -> void {
        auto rank = [](NodeKind k) {
            switch (k) {
            case NodeKind::VirtualFavorites:
                return 0;
            case NodeKind::VirtualRecents:
                return 1;
            case NodeKind::Folder:
                return 2;
            case NodeKind::Session:
                return 3;
            case NodeKind::Root:
                break;
            }
            return 4;
        };
        if (node->kind != NodeKind::VirtualRecents) { // keep Recents in MRU order!
            std::stable_sort(node->children.begin(), node->children.end(),
                             [&](const std::unique_ptr<Node> &a, const std::unique_ptr<Node> &b) {
                                 const int ra = rank(a->kind);
                                 const int rb = rank(b->kind);
                                 if (ra != rb) {
                                     return ra < rb;
                                 }
                                 return ciLess(a->label, b->label);
                             });
        }
        for (std::size_t i = 0; i < node->children.size(); ++i) {
            node->children[i]->row = static_cast<int>(i);
            self(node->children[i].get(), self);
        }
    };
    sortChildren(m_root.get(), sortChildren);

    endResetModel();
}

SessionTreeModel::Node *SessionTreeModel::nodeFromIndex(const QModelIndex &idx) const
{
    if (!idx.isValid()) {
        return m_root.get();
    }
    return static_cast<Node *>(idx.internalPointer());
}

QModelIndex SessionTreeModel::indexFromNode(const Node *node) const
{
    if (!node || node == m_root.get()) {
        return {};
    }
    return createIndex(node->row, 0, const_cast<Node *>(node));
}

QModelIndex SessionTreeModel::index(int row, int column, const QModelIndex &parent) const
{
    if (column != 0 || row < 0) {
        return {};
    }
    Node *p = nodeFromIndex(parent);
    if (!p || static_cast<std::size_t>(row) >= p->children.size()) {
        return {};
    }
    return createIndex(row, 0, p->children[static_cast<std::size_t>(row)].get());
}

QModelIndex SessionTreeModel::parent(const QModelIndex &child) const
{
    if (!child.isValid()) {
        return {};
    }
    const Node *n = nodeFromIndex(child);
    if (!n || !n->parent || n->parent == m_root.get()) {
        return {};
    }
    return createIndex(n->parent->row, 0, n->parent);
}

int SessionTreeModel::rowCount(const QModelIndex &parent) const
{
    if (parent.column() > 0) {
        return 0;
    }
    const Node *p = nodeFromIndex(parent);
    return p ? static_cast<int>(p->children.size()) : 0;
}

int SessionTreeModel::columnCount(const QModelIndex &) const
{
    return 1;
}

QVariant SessionTreeModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.column() != 0) {
        return {};
    }
    const Node *n = nodeFromIndex(index);
    if (!n) {
        return {};
    }
    switch (role) {
    case Qt::DisplayRole:
        if (n->kind == NodeKind::Folder || n->kind == NodeKind::VirtualFavorites
            || n->kind == NodeKind::VirtualRecents) {
            return QStringLiteral("%1 (%2)").arg(n->label).arg(n->descendantSessions);
        }
        return n->label;
    case Qt::DecorationRole:
        if (n->kind == NodeKind::Folder && !n->colorId.isEmpty()) {
            return AppSettings::folderColorDotIcon(n->colorId, 10);
        }
        return {};
    case Qt::FontRole:
        if (n->kind == NodeKind::Folder || n->kind == NodeKind::VirtualFavorites
            || n->kind == NodeKind::VirtualRecents) {
            QFont f;
            f.setBold(true);
            return f;
        }
        return {};
    case Qt::ToolTipRole:
        if (n->kind == NodeKind::Session) {
            const auto it = m_sessions.constFind(n->sessionName);
            if (it != m_sessions.constEnd()) {
                QStringList parts;
                if (!it->host.isEmpty()) {
                    parts << effectiveSshTarget(*it).toString();
                } else {
                    parts << SessionConfig::typeToString(it->type);
                }
                if (!it->folder.isEmpty()) {
                    parts << QStringLiteral("Folder: ") + it->folder;
                }
                if (!it->tags.isEmpty()) {
                    parts << QStringLiteral("Tags: ") + it->tags.join(QStringLiteral(", "));
                }
                return parts.join(QLatin1Char('\n'));
            }
        } else if (n->kind == NodeKind::Folder) {
            return QStringLiteral("%1 (%2 session(s))").arg(n->folderPath).arg(n->descendantSessions);
        }
        return {};
    case NodeKindRole:
        return static_cast<int>(n->kind);
    case SessionNameRole:
        return n->sessionName;
    case FolderPathRole:
        return n->folderPath;
    case ColorIdRole:
        return n->colorId;
    case IsVirtualChildRole:
        return n->isVirtualChild;
    default:
        break;
    }
    return {};
}

Qt::ItemFlags SessionTreeModel::flags(const QModelIndex &index) const
{
    if (!index.isValid()) {
        return Qt::ItemIsDropEnabled; // dropping on empty viewport moves to root
    }
    const Node *n = nodeFromIndex(index);
    Qt::ItemFlags f = Qt::ItemIsEnabled | Qt::ItemIsSelectable;
    if (n->kind == NodeKind::Session) {
        f |= Qt::ItemIsDragEnabled;
    } else if (n->kind == NodeKind::Folder) {
        f |= Qt::ItemIsDropEnabled;
    }
    return f;
}

Qt::DropActions SessionTreeModel::supportedDropActions() const
{
    return Qt::MoveAction;
}

QStringList SessionTreeModel::mimeTypes() const
{
    return {QString::fromLatin1(kMimeType)};
}

QMimeData *SessionTreeModel::mimeData(const QModelIndexList &indexes) const
{
    QStringList names;
    QSet<QString> seen;
    for (const QModelIndex &idx : indexes) {
        if (idx.column() != 0) {
            continue;
        }
        const Node *n = nodeFromIndex(idx);
        if (n && n->kind == NodeKind::Session && !n->sessionName.isEmpty() && !seen.contains(n->sessionName)) {
            seen.insert(n->sessionName);
            names << n->sessionName;
        }
    }
    if (names.isEmpty()) {
        return nullptr;
    }
    auto *mime = new QMimeData;
    mime->setData(QString::fromLatin1(kMimeType), names.join(QLatin1Char('\n')).toUtf8());
    return mime;
}

bool SessionTreeModel::dropMimeData(const QMimeData *data, Qt::DropAction action, int, int,
                                    const QModelIndex &parent)
{
    if (action == Qt::IgnoreAction || !data || !data->hasFormat(QString::fromLatin1(kMimeType))) {
        return false;
    }
    QString targetFolder;
    if (parent.isValid()) {
        const Node *n = nodeFromIndex(parent);
        if (!n) {
            return false;
        }
        if (n->kind == NodeKind::Folder || (n->kind == NodeKind::Session && !n->isVirtualChild)) {
            // Dropping onto a session targets the folder that holds it.
            targetFolder = n->folderPath;
        } else {
            return false;
        }
    }
    const QString raw = QString::fromUtf8(data->data(QString::fromLatin1(kMimeType)));
    const QStringList names = raw.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (names.isEmpty()) {
        return false;
    }
    emit sessionsDroppedToFolder(names, targetFolder);
    return true;
}

QModelIndex SessionTreeModel::indexForSession(const QString &name) const
{
    const auto it = m_primarySessionNodes.constFind(name);
    return it != m_primarySessionNodes.constEnd() ? indexFromNode(it.value()) : QModelIndex{};
}

QModelIndex SessionTreeModel::indexForFolder(const QString &folderPath) const
{
    const auto it = m_folderNodes.constFind(normalizeFolderPath(folderPath));
    return it != m_folderNodes.constEnd() ? indexFromNode(it.value()) : QModelIndex{};
}

const SessionConfig *SessionTreeModel::sessionConfigFor(const QModelIndex &index) const
{
    if (!index.isValid()) {
        return nullptr;
    }
    const Node *n = nodeFromIndex(index);
    if (!n || n->kind != NodeKind::Session) {
        return nullptr;
    }
    const auto it = m_sessions.constFind(n->sessionName);
    return it != m_sessions.constEnd() ? &it.value() : nullptr;
}

// --- SessionFilterProxyModel ---

SessionFilterProxyModel::SessionFilterProxyModel(QObject *parent)
    : QSortFilterProxyModel(parent)
{
    setRecursiveFilteringEnabled(true);
}

void SessionFilterProxyModel::setFilterQuery(const QString &query)
{
    const QString trimmed = query.trimmed();
    if (m_query == trimmed) {
        return;
    }
    m_query = trimmed;
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    // beginFilterChange()/endFilterChange() exist since Qt 6.10; invalidateFilter() is deprecated in 6.13.
    beginFilterChange();
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    invalidateFilter();
#endif
}

bool SessionFilterProxyModel::filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const
{
    if (m_query.isEmpty()) {
        return true;
    }
    const auto *src = qobject_cast<const SessionTreeModel *>(sourceModel());
    if (!src) {
        return true;
    }
    const QModelIndex idx = src->index(sourceRow, 0, sourceParent);
    const auto kind = static_cast<SessionTreeModel::NodeKind>(idx.data(SessionTreeModel::NodeKindRole).toInt());
    // Hide virtual sections while searching so matches aren't duplicated.
    if (kind == SessionTreeModel::NodeKind::VirtualFavorites
        || kind == SessionTreeModel::NodeKind::VirtualRecents) {
        return false;
    }
    if (kind == SessionTreeModel::NodeKind::Folder) {
        // Recursive filtering automatically keeps folders that have matching descendants.
        return false;
    }
    // Sessions listed under a virtual section are hidden with it while searching.
    if (idx.data(SessionTreeModel::IsVirtualChildRole).toBool()) {
        return false;
    }
    const SessionConfig *cfg = src->sessionConfigFor(idx);
    if (!cfg) {
        return false;
    }
    return fuzzyMatchSession(*cfg, m_query) >= 0;
}

} // namespace zterminal
