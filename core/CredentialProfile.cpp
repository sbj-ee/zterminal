#include "CredentialProfile.hpp"

#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUuid>

#include <algorithm>
#include <map>

namespace zterminal::credprofiles {

namespace {
const QString kPrefix = QStringLiteral("profile/");
const QString kPasswordSuffix = QStringLiteral("/password");
const QString kMetaSuffix = QStringLiteral("/meta");
const QString kTargetsSuffix = QStringLiteral("/targets");

bool hasControlChar(const QString &s)
{
    for (const QChar c : s) {
        if (c.category() == QChar::Other_Control) {
            return true;
        }
    }
    return false;
}

QString normalizeFolder(QString path)
{
    path = path.trimmed();
    path.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (path.startsWith(QLatin1Char('/'))) {
        path.remove(0, 1);
    }
    while (path.endsWith(QLatin1Char('/'))) {
        path.chop(1);
    }
    while (path.contains(QLatin1String("//"))) {
        path.replace(QLatin1String("//"), QLatin1String("/"));
    }
    return path;
}

SecureBuffer encodeMeta(const CredentialProfile &p)
{
    QJsonObject o;
    o.insert(QStringLiteral("name"), p.name);
    if (!p.username.isEmpty()) {
        o.insert(QStringLiteral("username"), p.username);
    }
    if (!p.hostPattern.isEmpty()) {
        o.insert(QStringLiteral("hostPattern"), p.hostPattern);
    }
    if (!p.folderScope.isEmpty()) {
        o.insert(QStringLiteral("folderScope"), p.folderScope);
    }
    const QByteArray bytes = QJsonDocument(o).toJson(QJsonDocument::Compact);
    return SecureBuffer(reinterpret_cast<const unsigned char *>(bytes.constData()), std::size_t(bytes.size()));
}

std::optional<CredentialProfile> decodeMeta(const QString &id, const SecureBuffer *buf)
{
    if (!buf || buf->isEmpty()) {
        return std::nullopt;
    }
    const QByteArray raw(reinterpret_cast<const char *>(buf->data()), qsizetype(buf->size()));
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        return std::nullopt;
    }
    const QJsonObject o = doc.object();
    CredentialProfile p;
    p.id = id;
    p.name = o.value(QStringLiteral("name")).toString();
    p.username = o.value(QStringLiteral("username")).toString();
    p.hostPattern = o.value(QStringLiteral("hostPattern")).toString();
    p.folderScope = o.value(QStringLiteral("folderScope")).toString();
    if (!validateName(p.name).isEmpty()) {
        return std::nullopt;
    }
    return p;
}

// Targets never contain a newline: hosts, users and -o values with control
// characters are refused before ssh is started.
SecureBuffer encodeTargets(const QStringList &targets)
{
    const QByteArray u = targets.join(QLatin1Char('\n')).toUtf8();
    return SecureBuffer(reinterpret_cast<const unsigned char *>(u.constData()), std::size_t(u.size()));
}

bool setErr(QString *error, const QString &msg)
{
    if (error) {
        *error = msg;
    }
    return false;
}
} // namespace

QString passwordKey(const QString &id)
{
    return kPrefix + id + kPasswordSuffix;
}

QString metaKey(const QString &id)
{
    return kPrefix + id + kMetaSuffix;
}

QString targetsKey(const QString &id)
{
    return kPrefix + id + kTargetsSuffix;
}

bool isProfileKey(const QString &vaultKey)
{
    return vaultKey.startsWith(kPrefix);
}

QString newId()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString validateId(const QString &id)
{
    if (id.isEmpty() || id.size() > 64) {
        return QStringLiteral("Invalid credential profile ID.");
    }
    for (const QChar c : id) {
        const bool ok = (c >= QLatin1Char('a') && c <= QLatin1Char('z'))
            || (c >= QLatin1Char('A') && c <= QLatin1Char('Z'))
            || (c >= QLatin1Char('0') && c <= QLatin1Char('9'))
            || c == QLatin1Char('-') || c == QLatin1Char('_');
        if (!ok) {
            return QStringLiteral("Invalid credential profile ID.");
        }
    }
    return {};
}

QString validateName(const QString &name)
{
    if (name.trimmed().isEmpty()) {
        return QStringLiteral("Profile name is empty.");
    }
    if (name != name.trimmed()) {
        return QStringLiteral("Profile name must not start or end with spaces.");
    }
    if (name.size() > 128) {
        return QStringLiteral("Profile name is too long (maximum 128 characters).");
    }
    if (hasControlChar(name)) {
        return QStringLiteral("Profile name contains control characters.");
    }
    return {};
}

QString validateProfile(const CredentialProfile &p)
{
    if (const QString e = validateName(p.name); !e.isEmpty()) {
        return e;
    }
    if (!p.username.isEmpty()) {
        if (const QString e = validateSshUser(p.username); !e.isEmpty()) {
            return e;
        }
    }
    if (hasControlChar(p.hostPattern)) {
        return QStringLiteral("Host pattern contains control characters.");
    }
    if (hasControlChar(p.folderScope)) {
        return QStringLiteral("Folder scope contains control characters.");
    }
    return {};
}

bool matchesHostScope(const CredentialProfile &p, const QString &host)
{
    const QString pat = p.hostPattern.trimmed();
    if (pat.isEmpty()) {
        return true;
    }
    const QString h = host.trimmed();
    if (h.isEmpty()) {
        return false;
    }
    static const QRegularExpression sep(QStringLiteral("[,\\s]+"));
    const QStringList tokens = pat.split(sep, Qt::SkipEmptyParts);
    if (tokens.isEmpty()) {
        return true;
    }
    for (const QString &token : tokens) {
        const QString rxStr = QRegularExpression::wildcardToRegularExpression(token);
        const QRegularExpression rx(rxStr, QRegularExpression::CaseInsensitiveOption);
        if (rx.match(h).hasMatch()) {
            return true;
        }
    }
    return false;
}

bool matchesFolderScope(const CredentialProfile &p, const QString &sessionFolder)
{
    const QString scope = normalizeFolder(p.folderScope);
    if (scope.isEmpty()) {
        return true;
    }
    const QString folder = normalizeFolder(sessionFolder);
    if (folder.isEmpty()) {
        return false;
    }
    if (QString::compare(folder, scope, Qt::CaseInsensitive) == 0) {
        return true;
    }
    return folder.startsWith(scope + QLatin1Char('/'), Qt::CaseInsensitive);
}

QString checkScope(const CredentialProfile &p, const SessionConfig &s, const QString &sessionFolder)
{
    const SshTarget target = effectiveSshTarget(s);
    if (!matchesHostScope(p, target.host)) {
        return QStringLiteral("credential profile \"%1\" is restricted to hosts matching \"%2\", not \"%3\"")
            .arg(p.name, p.hostPattern.trimmed(), target.host);
    }
    if (!matchesFolderScope(p, sessionFolder)) {
        return QStringLiteral("credential profile \"%1\" is restricted to folder \"%2\"")
            .arg(p.name, normalizeFolder(p.folderScope));
    }
    return {};
}

QStringList approvedTargets(const Vault &vault, const QString &id)
{
    const SecureBuffer *b = vault.secret(targetsKey(id));
    if (!b || b->isEmpty()) {
        return {};
    }
    return QString::fromUtf8(reinterpret_cast<const char *>(b->data()), qsizetype(b->size()))
        .split(QLatin1Char('\n'), Qt::SkipEmptyParts);
}

bool targetApproved(const Vault &vault, const CredentialProfile &p, const SessionConfig &s)
{
    // The same test as matchesHostScope: a pattern of separators only is no pattern.
    static const QRegularExpression sep(QStringLiteral("[,\\s]+"));
    if (!p.hostPattern.split(sep, Qt::SkipEmptyParts).isEmpty()) {
        return matchesHostScope(p, effectiveSshTarget(s).host);
    }
    const QString target = vaultBindingFor(s);
    return !target.isEmpty() && approvedTargets(vault, p.id).contains(target);
}

bool approveTarget(Vault &vault, const QString &id, const SessionConfig &s)
{
    const QString target = vaultBindingFor(s);
    // refresh(): keep targets another window approved meanwhile.
    if (target.isEmpty() || target.contains(QLatin1Char('\n')) || !vault.refresh() || !get(vault, id)) {
        return false;
    }
    QStringList targets = approvedTargets(vault, id);
    if (targets.contains(target)) {
        return true;
    }
    targets << target;
    return vault.setSecret(targetsKey(id), encodeTargets(targets));
}

QStringList migrateTargets(Vault &vault, const SessionStore &store, bool *ok)
{
    *ok = true;
    QStringList migrated;
    std::map<QString, SecureBuffer> set;
    for (const CredentialProfile &p : list(vault)) {
        if (vault.secret(targetsKey(p.id))) {
            continue; // an empty list counts: nothing approved yet
        }
        QStringList targets;
        for (const QString &name : sessionsUsing(store, p.id)) {
            const auto s = store.load(name);
            if (!s || !s->approved || !checkScope(p, *s, s->folder).isEmpty()) {
                continue;
            }
            const QString target = vaultBindingFor(applyDefaults(*s, p));
            if (!target.contains(QLatin1Char('\n')) && !targets.contains(target)) {
                targets << target;
            }
        }
        set[targetsKey(p.id)] = encodeTargets(targets);
        migrated << p.id;
    }
    if (!set.empty() && !vault.update(std::move(set))) {
        *ok = false;
        return {};
    }
    return migrated;
}

SessionConfig applyDefaults(const SessionConfig &s, const CredentialProfile &p)
{
    SessionConfig out = s;
    if (out.type == SessionConfig::Type::Ssh && out.user.isEmpty() && !p.username.isEmpty()
        && validateSshUser(p.username).isEmpty()) {
        out.user = p.username;
    }
    return out;
}

QList<CredentialProfile> list(const Vault &vault)
{
    QList<CredentialProfile> out;
    if (!vault.isUnlocked()) {
        return out;
    }
    for (const QString &key : vault.keys()) {
        if (!key.startsWith(kPrefix) || !key.endsWith(kMetaSuffix)) {
            continue;
        }
        const QString id = key.mid(kPrefix.size(), key.size() - kPrefix.size() - kMetaSuffix.size());
        if (!validateId(id).isEmpty()) {
            continue;
        }
        if (auto p = decodeMeta(id, vault.secret(key))) {
            out.append(std::move(*p));
        }
    }
    std::sort(out.begin(), out.end(), [](const CredentialProfile &a, const CredentialProfile &b) {
        const int c = QString::compare(a.name, b.name, Qt::CaseInsensitive);
        return c != 0 ? c < 0 : a.name < b.name;
    });
    return out;
}

QMap<QString, QString> idToNameMap(const Vault &vault)
{
    QMap<QString, QString> out;
    for (const CredentialProfile &p : list(vault)) {
        out.insert(p.id, p.name);
    }
    return out;
}

std::optional<CredentialProfile> get(const Vault &vault, const QString &id)
{
    if (!vault.isUnlocked() || !validateId(id).isEmpty()) {
        return std::nullopt;
    }
    return decodeMeta(id, vault.secret(metaKey(id)));
}

std::optional<CredentialProfile> findByName(const Vault &vault, const QString &name)
{
    for (const CredentialProfile &p : list(vault)) {
        if (QString::compare(p.name, name, Qt::CaseInsensitive) == 0) {
            return p;
        }
    }
    return std::nullopt;
}

const SecureBuffer *password(const Vault &vault, const QString &id)
{
    if (!vault.isUnlocked() || !validateId(id).isEmpty()) {
        return nullptr;
    }
    return vault.secret(passwordKey(id));
}

bool hasPassword(const Vault &vault, const QString &id)
{
    const SecureBuffer *pw = password(vault, id);
    return pw && !pw->isEmpty();
}

bool create(Vault &vault, CredentialProfile &profile, SecureBuffer pw, QString *error)
{
    if (!vault.isUnlocked()) {
        return setErr(error, QStringLiteral("The password vault is locked."));
    }
    if (profile.id.isEmpty()) {
        profile.id = newId();
    }
    if (const QString e = validateId(profile.id); !e.isEmpty()) {
        return setErr(error, e);
    }
    if (const QString e = validateProfile(profile); !e.isEmpty()) {
        return setErr(error, e);
    }
    if (pw.isEmpty()) {
        return setErr(error, QStringLiteral("Enter a password for the profile."));
    }
    if (get(vault, profile.id).has_value()) {
        return setErr(error, QStringLiteral("A credential profile with that ID already exists."));
    }
    if (findByName(vault, profile.name).has_value()) {
        return setErr(error, QStringLiteral("A credential profile named \"%1\" already exists.").arg(profile.name));
    }
    std::map<QString, SecureBuffer> set;
    set[metaKey(profile.id)] = encodeMeta(profile);
    set[targetsKey(profile.id)] = SecureBuffer(); // none approved yet
    set[passwordKey(profile.id)] = std::move(pw);
    if (!vault.update(std::move(set))) {
        return setErr(error, vault.lastError().isEmpty()
                          ? QStringLiteral("Could not save credential profile to the vault.")
                          : vault.lastError());
    }
    return true;
}

bool update(Vault &vault, const CredentialProfile &profile,
            std::optional<SecureBuffer> newPassword, QString *error)
{
    if (!vault.isUnlocked()) {
        return setErr(error, QStringLiteral("The password vault is locked."));
    }
    if (const QString e = validateId(profile.id); !e.isEmpty()) {
        return setErr(error, e);
    }
    if (!get(vault, profile.id).has_value()) {
        return setErr(error, QStringLiteral("Credential profile no longer exists."));
    }
    if (const QString e = validateProfile(profile); !e.isEmpty()) {
        return setErr(error, e);
    }
    if (const auto existing = findByName(vault, profile.name); existing && existing->id != profile.id) {
        return setErr(error, QStringLiteral("A credential profile named \"%1\" already exists.").arg(profile.name));
    }
    if (newPassword && newPassword->isEmpty()) {
        return setErr(error, QStringLiteral("Password must not be empty."));
    }
    std::map<QString, SecureBuffer> set;
    set[metaKey(profile.id)] = encodeMeta(profile);
    if (newPassword) {
        set[passwordKey(profile.id)] = std::move(*newPassword);
    }
    if (!vault.update(std::move(set))) {
        return setErr(error, vault.lastError().isEmpty()
                          ? QStringLiteral("Could not update credential profile in the vault.")
                          : vault.lastError());
    }
    return true;
}

bool remove(Vault &vault, const QString &id, QString *error)
{
    if (!vault.isUnlocked()) {
        return setErr(error, QStringLiteral("The password vault is locked."));
    }
    if (const QString e = validateId(id); !e.isEmpty()) {
        return setErr(error, e);
    }
    if (!vault.update({}, {metaKey(id), passwordKey(id), targetsKey(id)})) {
        return setErr(error, vault.lastError().isEmpty()
                          ? QStringLiteral("Could not delete credential profile from the vault.")
                          : vault.lastError());
    }
    return true;
}

QStringList sessionsUsing(const SessionStore &store, const QString &profileId)
{
    QStringList out;
    if (profileId.isEmpty()) {
        return out;
    }
    for (const QString &name : store.names()) {
        const auto s = store.load(name);
        if (s && s->type == SessionConfig::Type::Ssh && s->credentialProfile == profileId) {
            out << name;
        }
    }
    return out;
}

QStringList clearSessionRefs(const SessionStore &store, const QString &profileId, QStringList *failed)
{
    QStringList changed;
    if (failed) {
        failed->clear();
    }
    if (profileId.isEmpty()) {
        return changed;
    }
    for (const QString &name : store.names()) {
        auto s = store.load(name);
        if (!s || s->type != SessionConfig::Type::Ssh || s->credentialProfile != profileId) {
            continue;
        }
        s->credentialProfile.clear();
        if (store.save(*s)) {
            changed << name;
        } else if (failed) {
            *failed << name;
        }
    }
    return changed;
}

} // namespace zterminal::credprofiles
