#pragma once

#include "SessionStore.hpp"

#include <QColor>
#include <QList>
#include <QMap>
#include <QString>

namespace zterminal {

// Curated muted folder colors designed to remain clean and legible in both
// Light and Dark themes. An empty id represents Neutral / None (no color).
struct FolderColorOption {
    QString id;    // stable key stored in folders.ini, e.g. "blue" ("" = none)
    QString label; // user-facing name, e.g. "Blue"
    QColor color;  // invalid QColor for none
};

// Returns the curated palette (None first, followed by 8 muted colors).
const QList<FolderColorOption> &folderColorPalette();
// Looks up a palette entry by id; returns the Neutral/None entry if unknown.
FolderColorOption folderColorById(const QString &id);
bool isValidFolderColorId(const QString &id);

// Persists optional folder colors in <config>/zterminal/folders.ini (owner-only
// 0600, respecting XDG_CONFIG_HOME). Never holds secrets.
class FolderColorStore
{
public:
    FolderColorStore();
    explicit FolderColorStore(const QString &filePath);
    // The folders.ini sitting next to a SessionStore's sessions/ directory.
    static FolderColorStore besides(const SessionStore &sessions);
    static QString defaultFilePath();

    QString filePath() const { return m_path; }

    // Exact color id assigned to folder (empty if none).
    QString colorFor(const QString &folder) const;
    // Walks up ancestor folders (A/B/C -> A/B -> A) to find the nearest color.
    QString effectiveColorFor(const QString &folder) const;
    // Sets (or clears when colorId is empty) the color for folder.
    bool setColor(const QString &folder, const QString &colorId, QString *error = nullptr) const;
    // All non-empty folder -> colorId mappings.
    QMap<QString, QString> allColors() const;
    // Merges a map of folder -> colorId entries (ignoring unknown color ids).
    bool mergeColors(const QMap<QString, QString> &colors, QString *error = nullptr) const;
    // Moves colors from oldPrefix (and oldPrefix/*) to newPrefix (and newPrefix/*).
    bool renamePrefix(const QString &oldPrefix, const QString &newPrefix, QString *error = nullptr) const;
    // Removes colors for prefix and prefix/*.
    bool removePrefix(const QString &prefix, QString *error = nullptr) const;

private:
    bool writeAll(const QMap<QString, QString> &map, QString *error) const;
    QString m_path;
};

} // namespace zterminal
