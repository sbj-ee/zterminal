#include "FolderColor.hpp"

#include "ConfigPaths.hpp"
#include "Session.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QUrl>

#include <algorithm>

namespace zterminal {

const QList<FolderColorOption> &folderColorPalette()
{
    static const QList<FolderColorOption> kPalette = {
        {QString(), QStringLiteral("None"), QColor()},
        {QStringLiteral("slate"), QStringLiteral("Slate"), QColor(QStringLiteral("#64748b"))},
        {QStringLiteral("blue"), QStringLiteral("Blue"), QColor(QStringLiteral("#3b82f6"))},
        {QStringLiteral("teal"), QStringLiteral("Teal"), QColor(QStringLiteral("#14b8a6"))},
        {QStringLiteral("green"), QStringLiteral("Green"), QColor(QStringLiteral("#22c55e"))},
        {QStringLiteral("amber"), QStringLiteral("Amber"), QColor(QStringLiteral("#d97706"))},
        {QStringLiteral("orange"), QStringLiteral("Orange"), QColor(QStringLiteral("#ea580c"))},
        {QStringLiteral("rose"), QStringLiteral("Rose"), QColor(QStringLiteral("#e11d48"))},
        {QStringLiteral("purple"), QStringLiteral("Purple"), QColor(QStringLiteral("#8b5cf6"))},
    };
    return kPalette;
}

FolderColorOption folderColorById(const QString &id)
{
    const QString key = id.trimmed().toLower();
    for (const FolderColorOption &opt : folderColorPalette()) {
        if (opt.id == key) {
            return opt;
        }
    }
    return folderColorPalette().first();
}

bool isValidFolderColorId(const QString &id)
{
    if (id.isEmpty()) {
        return true;
    }
    return folderColorById(id).color.isValid();
}

FolderColorStore::FolderColorStore()
    : m_path(defaultFilePath())
{
}

FolderColorStore::FolderColorStore(const QString &filePath)
    : m_path(filePath)
{
}

FolderColorStore FolderColorStore::besides(const SessionStore &sessions)
{
    const QDir parent = QFileInfo(sessions.directory()).dir();
    return FolderColorStore(parent.filePath(QStringLiteral("folders.ini")));
}

QString FolderColorStore::defaultFilePath()
{
    return configHome() + QStringLiteral("/zterminal/folders.ini");
}

QMap<QString, QString> FolderColorStore::allColors() const
{
    QMap<QString, QString> out;
    if (!QFileInfo::exists(m_path)) {
        return out;
    }
    QSettings f(m_path, QSettings::IniFormat);
    if (f.status() != QSettings::NoError) {
        return out;
    }
    f.beginGroup(QStringLiteral("colors"));
    for (const QString &raw : f.childKeys()) {
        const QString k = QUrl::fromPercentEncoding(raw.toLatin1());
        const QString folder = normalizeFolderPath(k);
        const QString cid = f.value(raw).toString().trimmed().toLower();
        if (!folder.isEmpty() && !cid.isEmpty() && isValidFolderColorId(cid)) {
            out.insert(folder, cid);
        }
    }
    f.endGroup();
    return out;
}

QString FolderColorStore::colorFor(const QString &folder) const
{
    const QString norm = normalizeFolderPath(folder);
    if (norm.isEmpty()) {
        return {};
    }
    return allColors().value(norm);
}

QString FolderColorStore::effectiveColorFor(const QString &folder) const
{
    QString cur = normalizeFolderPath(folder);
    if (cur.isEmpty()) {
        return {};
    }
    const QMap<QString, QString> map = allColors();
    while (!cur.isEmpty()) {
        const auto it = map.constFind(cur);
        if (it != map.constEnd() && !it.value().isEmpty()) {
            return it.value();
        }
        const qsizetype slash = cur.lastIndexOf(QLatin1Char('/'));
        if (slash < 0) {
            break;
        }
        cur = cur.left(slash);
    }
    return {};
}

QStringList FolderColorStore::explicitFolders() const
{
    QStringList out;
    if (!QFileInfo::exists(m_path)) {
        return out;
    }
    QSettings f(m_path, QSettings::IniFormat);
    if (f.status() != QSettings::NoError) {
        return out;
    }
    f.beginGroup(QStringLiteral("folders"));
    for (const QString &raw : f.childKeys()) {
        const QString folder = normalizeFolderPath(QUrl::fromPercentEncoding(raw.toLatin1()));
        if (!folder.isEmpty() && !out.contains(folder)) {
            out << folder;
        }
    }
    f.endGroup();
    std::sort(out.begin(), out.end(), [](const QString &a, const QString &b) {
        const int c = QString::compare(a, b, Qt::CaseInsensitive);
        return c != 0 ? c < 0 : a < b;
    });
    return out;
}

namespace {

// Rewrites path when it is oldPrefix or oldPrefix/* under the new prefix; an
// empty newPrefix drops it. Sets *changed when the path was affected.
QString renamedPath(const QString &path, const QString &oldPrefix, const QString &newPrefix, bool *changed)
{
    if (path == oldPrefix) {
        *changed = true;
        return newPrefix;
    }
    const QString oldSlash = oldPrefix + QLatin1Char('/');
    if (path.startsWith(oldSlash)) {
        *changed = true;
        const QString tail = path.mid(oldSlash.size());
        return newPrefix.isEmpty() ? tail : (newPrefix + QLatin1Char('/') + tail);
    }
    return path;
}

} // namespace

bool FolderColorStore::writeAll(const QMap<QString, QString> &map, QString *error) const
{
    return writeState(map, explicitFolders(), error);
}

bool FolderColorStore::writeState(const QMap<QString, QString> &map, const QStringList &folders, QString *error) const
{
    const QFileInfo fi(m_path);
    if (!fi.dir().exists() && !QDir().mkpath(fi.dir().absolutePath())) {
        if (error) {
            *error = QStringLiteral("Can't create %1").arg(fi.dir().absolutePath());
        }
        return false;
    }
    {
        QSettings f(m_path, QSettings::IniFormat);
        f.clear();
        f.beginGroup(QStringLiteral("colors"));
        for (auto it = map.constBegin(); it != map.constEnd(); ++it) {
            if (!it.key().isEmpty() && !it.value().isEmpty()) {
                f.setValue(QString::fromLatin1(QUrl::toPercentEncoding(it.key(), QByteArrayLiteral(" @+,=()"))), it.value());
            }
        }
        f.endGroup();
        f.beginGroup(QStringLiteral("folders"));
        for (const QString &folder : folders) {
            if (!folder.isEmpty()) {
                f.setValue(QString::fromLatin1(QUrl::toPercentEncoding(folder, QByteArrayLiteral(" @+,=()"))), true);
            }
        }
        f.endGroup();
        f.sync();
        if (f.status() != QSettings::NoError) {
            if (error) {
                *error = QStringLiteral("Can't write %1").arg(m_path);
            }
            return false;
        }
    }
    QFile::setPermissions(m_path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

bool FolderColorStore::setColor(const QString &folder, const QString &colorId, QString *error) const
{
    const QString norm = normalizeFolderPath(folder);
    if (norm.isEmpty()) {
        return true;
    }
    const QString cid = colorId.trimmed().toLower();
    if (!isValidFolderColorId(cid)) {
        if (error) {
            *error = QStringLiteral("Unknown folder color \"%1\".").arg(colorId);
        }
        return false;
    }
    QMap<QString, QString> map = allColors();
    if (cid.isEmpty()) {
        map.remove(norm);
    } else {
        map.insert(norm, cid);
    }
    return writeAll(map, error);
}

bool FolderColorStore::mergeColors(const QMap<QString, QString> &colors, QString *error) const
{
    if (colors.isEmpty()) {
        return true;
    }
    QMap<QString, QString> map = allColors();
    bool changed = false;
    for (auto it = colors.constBegin(); it != colors.constEnd(); ++it) {
        const QString norm = normalizeFolderPath(it.key());
        const QString cid = it.value().trimmed().toLower();
        if (!norm.isEmpty() && !cid.isEmpty() && isValidFolderColorId(cid)) {
            map.insert(norm, cid);
            changed = true;
        }
    }
    return changed ? writeAll(map, error) : true;
}

bool FolderColorStore::renamePrefix(const QString &oldPrefix, const QString &newPrefix, QString *error) const
{
    const QString oldNorm = normalizeFolderPath(oldPrefix);
    const QString newNorm = normalizeFolderPath(newPrefix);
    if (oldNorm.isEmpty() || oldNorm == newNorm) {
        return true;
    }
    const QMap<QString, QString> cur = allColors();
    QMap<QString, QString> next;
    bool changed = false;
    const QString oldSlash = oldNorm + QLatin1Char('/');
    for (auto it = cur.constBegin(); it != cur.constEnd(); ++it) {
        if (it.key() == oldNorm) {
            if (!newNorm.isEmpty()) {
                next.insert(newNorm, it.value());
            }
            changed = true;
        } else if (it.key().startsWith(oldSlash)) {
            const QString tail = it.key().mid(oldSlash.size());
            const QString moved = newNorm.isEmpty() ? tail : (newNorm + QLatin1Char('/') + tail);
            next.insert(moved, it.value());
            changed = true;
        } else {
            next.insert(it.key(), it.value());
        }
    }
    return changed ? writeAll(next, error) : true;
}

bool FolderColorStore::removePrefix(const QString &prefix, QString *error) const
{
    return renamePrefix(prefix, QString(), error);
}

bool FolderColorStore::addExplicitFolder(const QString &folder, QString *error) const
{
    const QString norm = normalizeFolderPath(folder);
    if (norm.isEmpty()) {
        return true;
    }
    QStringList list = explicitFolders();
    if (list.contains(norm)) {
        return true;
    }
    list << norm;
    return writeState(allColors(), list, error);
}

bool FolderColorStore::renameExplicitPrefix(const QString &oldPrefix, const QString &newPrefix, QString *error) const
{
    const QString oldNorm = normalizeFolderPath(oldPrefix);
    const QString newNorm = normalizeFolderPath(newPrefix);
    if (oldNorm.isEmpty() || oldNorm == newNorm) {
        return true;
    }
    const QStringList cur = explicitFolders();
    QStringList next;
    bool changed = false;
    for (const QString &path : cur) {
        const QString moved = renamedPath(path, oldNorm, newNorm, &changed);
        if (!moved.isEmpty() && !next.contains(moved)) {
            next << moved;
        }
    }
    return changed ? writeState(allColors(), next, error) : true;
}

bool FolderColorStore::removeExplicitPrefix(const QString &prefix, QString *error) const
{
    return renameExplicitPrefix(prefix, QString(), error);
}

} // namespace zterminal
