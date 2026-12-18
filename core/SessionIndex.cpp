#include "SessionIndex.hpp"

#include <QDir>
#include <QSet>

#include <algorithm>

namespace zterminal {

namespace {

// Returns a positive score if token matches haystack (case-insensitive),
// or -1 if it does not match. Prefers prefix > substring > subsequence.
int matchToken(const QString &haystackLower, const QString &tokenLower)
{
    if (tokenLower.isEmpty()) {
        return 0;
    }
    const qsizetype pos = haystackLower.indexOf(tokenLower);
    if (pos >= 0) {
        int score = 100;
        if (pos == 0) {
            score += 60;
        } else if (haystackLower.at(pos - 1) == QLatin1Char('/') || haystackLower.at(pos - 1) == QLatin1Char(' ')
                   || haystackLower.at(pos - 1) == QLatin1Char('-') || haystackLower.at(pos - 1) == QLatin1Char('.')) {
            score += 30;
        }
        // Shorter target slightly preferred for tighter matches.
        score -= static_cast<int>(std::min<qsizetype>(pos, 40));
        return score;
    }
    // Ordered subsequence fuzzy match.
    qsizetype hi = 0;
    int consecutive = 0;
    int bonus = 0;
    for (qsizetype ti = 0; ti < tokenLower.size(); ++ti) {
        const QChar c = tokenLower.at(ti);
        const qsizetype found = haystackLower.indexOf(c, hi);
        if (found < 0) {
            return -1;
        }
        if (found == hi && ti > 0) {
            ++consecutive;
            bonus += 6 * consecutive;
        } else {
            consecutive = 0;
        }
        if (found == 0 || haystackLower.at(found - 1) == QLatin1Char('/')
            || haystackLower.at(found - 1) == QLatin1Char(' ') || haystackLower.at(found - 1) == QLatin1Char('-')) {
            bonus += 10;
        }
        hi = found + 1;
    }
    return 25 + bonus;
}

bool caseInsensitiveLess(const QString &a, const QString &b)
{
    const int c = QString::compare(a, b, Qt::CaseInsensitive);
    return c != 0 ? c < 0 : a < b;
}

} // namespace

int fuzzyMatchSession(const SessionConfig &s, const QString &query)
{
    const QString q = query.trimmed().toLower();
    if (q.isEmpty()) {
        return 0;
    }
    const QStringList tokens = q.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (tokens.isEmpty()) {
        return 0;
    }

    const QString nameLower = s.name.toLower();
    const QString hostLower = s.host.toLower();
    const QString folderLower = s.folder.toLower();
    const QString tagsLower = s.tags.join(QLatin1Char(' ')).toLower();
    const QString combined = folderLower + QLatin1Char(' ') + nameLower + QLatin1Char(' ') + hostLower
        + QLatin1Char(' ') + tagsLower;

    int total = 0;
    for (const QString &tok : tokens) {
        int best = -1;
        const int nScore = matchToken(nameLower, tok);
        if (nScore >= 0) {
            best = std::max(best, nScore + 80); // strong preference for name matches
        }
        if (!hostLower.isEmpty()) {
            const int hScore = matchToken(hostLower, tok);
            if (hScore >= 0) {
                best = std::max(best, hScore + 40);
            }
        }
        if (!folderLower.isEmpty()) {
            const int fScore = matchToken(folderLower, tok);
            if (fScore >= 0) {
                best = std::max(best, fScore + 25);
            }
        }
        if (!tagsLower.isEmpty()) {
            const int tScore = matchToken(tagsLower, tok);
            if (tScore >= 0) {
                best = std::max(best, tScore + 20);
            }
        }
        if (best < 0) {
            // Allow cross-field subsequence (e.g. "dc1r1" across folder + name).
            best = matchToken(combined, tok);
        }
        if (best < 0) {
            return -1;
        }
        total += best;
    }
    return total;
}

SessionIndex::SessionIndex(SessionStore store)
    : m_store(std::move(store))
{
}

void SessionIndex::setStore(const SessionStore &store)
{
    m_store = store;
    m_loaded = false;
    m_byName.clear();
    m_sortedNames.clear();
    m_sortedFolders.clear();
}

void SessionIndex::ensureLoaded() const
{
    if (!m_loaded) {
        reload();
    }
}

void SessionIndex::reload() const
{
    m_byName.clear();
    const QList<SessionConfig> allSessions = m_store.loadAll();
    m_byName.reserve(allSessions.size());
    for (const SessionConfig &s : allSessions) {
        m_byName.insert(s.name, s);
    }
    m_loaded = true;
    rebuildDerived();
}

void SessionIndex::rebuildDerived() const
{
    m_sortedNames = m_byName.keys();
    std::sort(m_sortedNames.begin(), m_sortedNames.end(), caseInsensitiveLess);

    QSet<QString> folders;
    for (auto it = m_byName.constBegin(); it != m_byName.constEnd(); ++it) {
        QString f = normalizeFolderPath(it.value().folder);
        while (!f.isEmpty()) {
            folders.insert(f);
            const qsizetype slash = f.lastIndexOf(QLatin1Char('/'));
            if (slash < 0) {
                break;
            }
            f = f.left(slash);
        }
    }
    m_sortedFolders = QStringList(folders.constBegin(), folders.constEnd());
    std::sort(m_sortedFolders.begin(), m_sortedFolders.end(), caseInsensitiveLess);
}

qsizetype SessionIndex::count() const
{
    ensureLoaded();
    return m_byName.size();
}

QStringList SessionIndex::names() const
{
    ensureLoaded();
    return m_sortedNames;
}

bool SessionIndex::contains(const QString &name) const
{
    ensureLoaded();
    return m_byName.contains(name);
}

std::optional<SessionConfig> SessionIndex::get(const QString &name) const
{
    ensureLoaded();
    const auto it = m_byName.constFind(name);
    if (it == m_byName.constEnd()) {
        return std::nullopt;
    }
    return it.value();
}

QList<SessionConfig> SessionIndex::all() const
{
    ensureLoaded();
    QList<SessionConfig> out;
    out.reserve(m_sortedNames.size());
    for (const QString &n : m_sortedNames) {
        out.append(m_byName.value(n));
    }
    return out;
}

QStringList SessionIndex::allFolders() const
{
    ensureLoaded();
    return m_sortedFolders;
}

QStringList SessionIndex::sessionsInFolder(const QString &folder, bool recursive) const
{
    ensureLoaded();
    const QString norm = normalizeFolderPath(folder);
    const QString prefix = norm.isEmpty() ? QString() : (norm + QLatin1Char('/'));
    QStringList out;
    for (const QString &n : m_sortedNames) {
        const QString sf = normalizeFolderPath(m_byName.value(n).folder);
        if (norm.isEmpty()) {
            if (recursive || sf.isEmpty()) {
                out << n;
            }
        } else if (sf == norm || (recursive && sf.startsWith(prefix))) {
            out << n;
        }
    }
    return out;
}

QList<SessionMatch> SessionIndex::search(const QString &query, const QStringList &recents, qsizetype limit) const
{
    ensureLoaded();
    QHash<QString, int> recentRank;
    for (qsizetype i = 0; i < recents.size(); ++i) {
        if (!recentRank.contains(recents.at(i))) {
            recentRank.insert(recents.at(i), static_cast<int>(recents.size() - i));
        }
    }

    const bool emptyQuery = query.trimmed().isEmpty();
    QList<SessionMatch> matches;
    matches.reserve(m_sortedNames.size());
    for (const QString &n : m_sortedNames) {
        const auto it = m_byName.constFind(n);
        if (it == m_byName.cend()) {
            continue;
        }
        const SessionConfig &s = it.value();
        int score = emptyQuery ? 0 : fuzzyMatchSession(s, query);
        if (score < 0) {
            continue;
        }
        const int rRank = recentRank.value(n, 0);
        if (emptyQuery) {
            if (rRank > 0) {
                score = 10000 + rRank * 10;
            } else if (s.favorite) {
                score = 5000;
            }
        } else {
            if (rRank > 0) {
                score += 40 + rRank; // tie-breaker / boost for recents
            }
            if (s.favorite) {
                score += 15;
            }
        }
        matches.append({n, score});
    }

    std::stable_sort(matches.begin(), matches.end(), [](const SessionMatch &a, const SessionMatch &b) {
        if (a.score != b.score) {
            return a.score > b.score;
        }
        return caseInsensitiveLess(a.name, b.name);
    });

    if (limit > 0 && matches.size() > limit) {
        matches.resize(limit);
    }
    return matches;
}

void SessionIndex::noteSaved(const SessionConfig &s)
{
    ensureLoaded();
    m_byName.insert(s.name, s);
    rebuildDerived();
}

void SessionIndex::noteRemoved(const QString &name)
{
    if (!m_loaded) {
        return;
    }
    if (m_byName.remove(name) > 0) {
        rebuildDerived();
    }
}

void SessionIndex::noteRenamed(const QString &oldName, const QString &newName)
{
    if (!m_loaded) {
        return;
    }
    const auto it = m_byName.find(oldName);
    if (it != m_byName.end()) {
        SessionConfig s = std::move(it.value());
        m_byName.erase(it);
        s.name = newName;
        m_byName.insert(newName, std::move(s));
        rebuildDerived();
    }
}

} // namespace zterminal
