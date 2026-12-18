#include "AppSettings.hpp"

#include "FolderColor.hpp"
#include "SessionLog.hpp"

#include <QColor>
#include <QPainter>
#include <QPixmap>

#include <QDir>

#include <algorithm>

#include <QFontDatabase>
#include <QSettings>

namespace zterminal {

QString AppSettings::defaultFontFamily()
{
    const QStringList families = QFontDatabase::families();
    for (const char *f : {"DejaVu Sans Mono", "Ubuntu Mono", "Liberation Mono", "Noto Mono"}) {
        if (families.contains(QString::fromLatin1(f))) {
            return QString::fromLatin1(f);
        }
    }
    return QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
}

QFont AppSettings::font() const
{
    QFont f(fontFamily.isEmpty() ? defaultFontFamily() : fontFamily);
    f.setPointSize(fontSize > 0 ? fontSize : kDefaultFontSize);
    f.setStyleHint(QFont::TypeWriter);
    f.setFixedPitch(true);
    f.setKerning(false);
    return f;
}

AppSettings AppSettings::load()
{
    const QSettings s;
    return load(s);
}

void AppSettings::save() const
{
    QSettings s;
    save(s);
    s.sync();
}

QString AppSettings::effectiveLogDirectory() const
{
    QString d = logDirectory.trimmed();
    if (d.isEmpty()) {
        return SessionLog::defaultDirectory();
    }
    if (d == QLatin1String("~") || d.startsWith(QLatin1String("~/"))) {
        d = QDir::homePath() + d.mid(1);
    }
    return d;
}

QString AppSettings::filePath()
{
    return QSettings().fileName();
}

bool AppSettings::operator==(const AppSettings &o) const
{
    return fontFamily == o.fontFamily && fontSize == o.fontSize && colorScheme == o.colorScheme
        && scrollbackLines == o.scrollbackLines && checkForUpdatesOnStartup == o.checkForUpdatesOnStartup
        && vaultAutoLockMinutes == o.vaultAutoLockMinutes
        && logDirectory == o.logDirectory && logTimestamps == o.logTimestamps
        && trimCopiedWhitespace == o.trimCopiedWhitespace && confirmMultilinePaste == o.confirmMultilinePaste
        && showFolderTabDots == o.showFolderTabDots
        && mouse.middleClick == o.mouse.middleClick
        && mouse.copyOnSelectToClipboard == o.mouse.copyOnSelectToClipboard
        && mouse.wordDelimiters == o.mouse.wordDelimiters;
}

AppSettings AppSettings::load(const QSettings &s)
{
    AppSettings a;
    a.fontFamily = s.value(QStringLiteral("appearance/fontFamily"), defaultFontFamily()).toString();
    a.fontSize = s.value(QStringLiteral("appearance/fontSize"), kDefaultFontSize).toInt();
    a.colorScheme = s.value(QStringLiteral("appearance/colorScheme"), a.colorScheme).toString();
    a.scrollbackLines = s.value(QStringLiteral("terminal/scrollbackLines"), a.scrollbackLines).toInt();
    a.vaultAutoLockMinutes = std::clamp(
        s.value(QStringLiteral("vault/autoLockMinutes"), a.vaultAutoLockMinutes).toInt(), 0, 24 * 60);
    // One-time migration (1.5.0): up to 1.4.0 the default was 15 minutes and
    // every save wrote it out, so a 15 in a file without the marker below is
    // taken to be that old default, not a choice, and becomes "never". save()
    // writes the marker, after which a 15 is whatever the user asked for.
    if (a.vaultAutoLockMinutes == kLegacyVaultAutoLockMinutes
        && !s.contains(QStringLiteral("vault/autoLockDefaultIsNever"))) {
        a.vaultAutoLockMinutes = kDefaultVaultAutoLockMinutes;
    }
    a.logDirectory = s.value(QStringLiteral("logging/directory")).toString();
    a.logTimestamps = s.value(QStringLiteral("logging/timestamps"), a.logTimestamps).toBool();
    a.trimCopiedWhitespace = s.value(QStringLiteral("clipboard/trimTrailingWhitespace"), a.trimCopiedWhitespace).toBool();
    a.confirmMultilinePaste = s.value(QStringLiteral("clipboard/confirmMultilinePaste"), a.confirmMultilinePaste).toBool();
    a.showFolderTabDots = s.value(QStringLiteral("appearance/showFolderTabDots"), a.showFolderTabDots).toBool();
    a.checkForUpdatesOnStartup =
        s.value(QStringLiteral("updates/checkOnStartup"), a.checkForUpdatesOnStartup).toBool();
    a.mouse.load(s);
    return a;
}

void AppSettings::save(QSettings &s) const
{
    s.setValue(QStringLiteral("appearance/fontFamily"), fontFamily);
    s.setValue(QStringLiteral("appearance/fontSize"), fontSize);
    s.setValue(QStringLiteral("appearance/colorScheme"), colorScheme);
    s.setValue(QStringLiteral("terminal/scrollbackLines"), scrollbackLines);
    s.setValue(QStringLiteral("vault/autoLockMinutes"), vaultAutoLockMinutes);
    s.setValue(QStringLiteral("vault/autoLockDefaultIsNever"), true); // see load()
    s.setValue(QStringLiteral("logging/directory"), logDirectory);
    s.setValue(QStringLiteral("logging/timestamps"), logTimestamps);
    s.setValue(QStringLiteral("clipboard/trimTrailingWhitespace"), trimCopiedWhitespace);
    s.setValue(QStringLiteral("clipboard/confirmMultilinePaste"), confirmMultilinePaste);
    s.setValue(QStringLiteral("appearance/showFolderTabDots"), showFolderTabDots);
    s.setValue(QStringLiteral("updates/checkOnStartup"), checkForUpdatesOnStartup);
    // Menu-bar visibility is deliberately NOT persisted (see MainWindow::setMenuBarShown);
    // drop the key 0.1.0 wrote so an old "hidden" value can never come back.
    s.remove(QStringLiteral("view/menuBarVisible"));
    mouse.save(s);
}

QStringList AppSettings::recentSessions()
{
    const QSettings s;
    const QStringList raw = s.value(QStringLiteral("sessions/recents")).toStringList();
    QStringList out;
    for (const QString &n : raw) {
        if (!n.isEmpty() && !out.contains(n)) {
            out << n;
            if (out.size() >= kMaxRecentSessions) {
                break;
            }
        }
    }
    return out;
}

void AppSettings::recordRecentSession(const QString &name)
{
    if (name.isEmpty()) {
        return;
    }
    QStringList list = recentSessions();
    list.removeAll(name);
    list.prepend(name);
    while (list.size() > kMaxRecentSessions) {
        list.removeLast();
    }
    QSettings s;
    s.setValue(QStringLiteral("sessions/recents"), list);
    s.sync();
}

void AppSettings::removeRecentSession(const QString &name)
{
    QStringList list = recentSessions();
    if (list.removeAll(name) > 0) {
        QSettings s;
        s.setValue(QStringLiteral("sessions/recents"), list);
        s.sync();
    }
}

void AppSettings::renameRecentSession(const QString &oldName, const QString &newName)
{
    QStringList list = recentSessions();
    bool changed = false;
    for (QString &n : list) {
        if (n == oldName) {
            n = newName;
            changed = true;
        }
    }
    if (changed) {
        QStringList dedup;
        for (const QString &n : list) {
            if (!n.isEmpty() && !dedup.contains(n)) {
                dedup << n;
            }
        }
        QSettings s;
        s.setValue(QStringLiteral("sessions/recents"), dedup);
        s.sync();
    }
}

QStringList AppSettings::expandedFolders()
{
    const QSettings s;
    return s.value(QStringLiteral("sessions/expandedFolders")).toStringList();
}

void AppSettings::saveExpandedFolders(const QStringList &folders)
{
    QSettings s;
    s.setValue(QStringLiteral("sessions/expandedFolders"), folders);
    s.sync();
}

QIcon AppSettings::folderColorDotIcon(const QString &colorId, int px)
{
    const FolderColorOption opt = folderColorById(colorId);
    if (!opt.color.isValid()) {
        return {};
    }
    const int size = std::max(8, px);
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(opt.color);
    const int pad = 1;
    p.drawEllipse(pad, pad, size - 2 * pad, size - 2 * pad);
    return QIcon(pm);
}

} // namespace zterminal
