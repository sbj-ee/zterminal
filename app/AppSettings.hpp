#pragma once

#include "MouseSettings.hpp"

#include <QFont>
#include <QIcon>
#include <QString>
#include <QStringList>

class QSettings;

namespace zterminal {

// Global preferences, stored with QSettings in ~/.config/zterminal/zterminal.ini
// (main() selects IniFormat + organization/application "zterminal").
struct AppSettings {
    QString fontFamily;
    int fontSize = 11;
    QString colorScheme = QStringLiteral("xterm");
    // History lines per tab (0 = none, -1 = unlimited; see docs/PLAN.md §4.16).
    int scrollbackLines = 100000;
    static constexpr int kDefaultScrollbackLines = 100000;
    static constexpr int kUnlimitedScrollback = -1;
    MouseSettings mouse;
    // Automatic update check at startup (at most once a day; UpdateManager).
    bool checkForUpdatesOnStartup = true;
    // Lock the password vault after this many idle minutes. 0 = never: one
    // unlock lasts until Lock Vault or until zterminal quits (the default
    // since 1.5.0; it was 15 before).
    int vaultAutoLockMinutes = 0;
    static constexpr int kDefaultVaultAutoLockMinutes = 0;
    static constexpr int kLegacyVaultAutoLockMinutes = 15; // migrated once by load()
    // Session logs: folder (empty = ~/zterminal-logs) and per-line timestamps.
    QString logDirectory;
    bool logTimestamps = false;
    QString effectiveLogDirectory() const;
    // Safe copy and paste (0.6.0): trim trailing whitespace from copied lines,
    // and confirm pastes that contain a line break.
    bool trimCopiedWhitespace = true;
    bool confirmMultilinePaste = true;
    // Subtle colored dot on terminal tabs inherited from the session's folder color.
    bool showFolderTabDots = true;
    static constexpr int kMaxRecentSessions = 20;

    static constexpr int kDefaultFontSize = 11;
    static QString defaultFontFamily();
    QFont font() const;

    // The no-argument forms use the application's default QSettings
    // (~/.config/zterminal/zterminal.ini); the others read/write any store.
    static AppSettings load();
    static AppSettings load(const QSettings &s);
    void save() const;
    void save(QSettings &s) const;
    // Path of the default settings file (watched so open windows pick up changes).
    static QString filePath();

    // Recently opened saved sessions (MRU order, deduplicated, capped at kMaxRecentSessions).
    static QStringList recentSessions();
    static void recordRecentSession(const QString &name);
    static void removeRecentSession(const QString &name);
    static void renameRecentSession(const QString &oldName, const QString &newName);

    // Saved expand/collapse state for the SessionDialog folder tree.
    static QStringList expandedFolders();
    static void saveExpandedFolders(const QStringList &folders);

    // Small anti-aliased colored circle icon for folder tree items and tabs.
    static QIcon folderColorDotIcon(const QString &colorId, int px = 10);

    bool operator==(const AppSettings &o) const;
    bool operator!=(const AppSettings &o) const { return !(*this == o); }
};

} // namespace zterminal
