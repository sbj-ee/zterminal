#pragma once

#include "Session.hpp"
#include "SessionStore.hpp"

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace zterminal {

// Result of scoring a session against a fuzzy Quick Connect or filter query.
struct SessionMatch {
    QString name;
    int score = 0; // higher is better; < 0 means no match
};

// Multi-token fuzzy matcher across folder path, session name, host, and tags.
// Empty query matches everything with score 0. Returns -1 when no match.
int fuzzyMatchSession(const SessionConfig &s, const QString &query);

// Cached in-memory index of saved sessions for a SessionStore.
// Loaded once on first access and updated incrementally on save/rename/remove
// so dialogs, tree views, and Quick Connect stay fast at 1,500-5,000+ sessions
// without re-parsing every INI file on disk.
class SessionIndex
{
public:
    explicit SessionIndex(SessionStore store = SessionStore());

    const SessionStore &store() const { return m_store; }
    void setStore(const SessionStore &store);

    bool isLoaded() const { return m_loaded; }
    void ensureLoaded() const;
    void reload() const;

    qsizetype count() const;
    QStringList names() const;
    bool contains(const QString &name) const;
    std::optional<SessionConfig> get(const QString &name) const;
    QList<SessionConfig> all() const;

    // All unique folder paths (including ancestors), sorted case-insensitively.
    QStringList allFolders() const;
    // Sessions in folder (and optionally descendant subfolders), sorted by name.
    QStringList sessionsInFolder(const QString &folder, bool recursive = true) const;

    // Fuzzy search across all indexed sessions, ranked by match quality and
    // recent-session priority. When query is empty, recents appear first in MRU
    // order, followed by favorites, then remaining sessions alphabetically.
    QList<SessionMatch> search(const QString &query, const QStringList &recents = {},
                               qsizetype limit = 0) const;

    // Incremental cache updates (call after successful SessionStore operations).
    void noteSaved(const SessionConfig &s);
    void noteRemoved(const QString &name);
    void noteRenamed(const QString &oldName, const QString &newName);

private:
    void rebuildDerived() const;

    SessionStore m_store;
    mutable bool m_loaded = false;
    mutable QHash<QString, SessionConfig> m_byName;
    mutable QStringList m_sortedNames;
    mutable QStringList m_sortedFolders;
};

} // namespace zterminal
