#pragma once

#include "SecureBuffer.hpp"
#include "Session.hpp"
#include "SessionStore.hpp"
#include "Vault.hpp"

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

#include <optional>

namespace zterminal {

// A named, reusable credential profile stored exclusively inside the encrypted
// vault (vault.bin). Sessions reference a profile by its stable UUID (id), so
// rotating a profile's password or renaming it updates every referencing session
// immediately without touching any session INI file.
//
// Vault keys (encrypted & authenticated inside vault.bin):
//   profile/<id>/password  -- the password secret
//   profile/<id>/meta      -- UTF-8 JSON: {"name","username","hostPattern","folderScope"}
//   profile/<id>/targets   -- approved targets, one vaultBindingFor() string per line
//
// Neither secrets nor profile names are written to session INI files.
struct CredentialProfile {
    QString id;          // stable UUID without braces
    QString name;        // display name, e.g. "Enterprise" (unique case-insensitively)
    QString username;    // optional default SSH username (used when session user is empty)
    QString hostPattern; // optional comma/whitespace-separated glob patterns (e.g. "*.corp.example.com, 10.*")
    QString folderScope; // optional folder path prefix (e.g. "DC1/Core"); enforced when session has a folder

    bool operator==(const CredentialProfile &o) const
    {
        return id == o.id && name == o.name && username == o.username
            && hostPattern == o.hostPattern && folderScope == o.folderScope;
    }
    bool operator!=(const CredentialProfile &o) const { return !(*this == o); }
};

namespace credprofiles {

QString passwordKey(const QString &id); // "profile/<id>/password"
QString metaKey(const QString &id);     // "profile/<id>/meta"
QString targetsKey(const QString &id);  // "profile/<id>/targets"
bool isProfileKey(const QString &vaultKey);
QString newId();

// Validation helpers. Return empty string when valid, else a user-facing reason.
QString validateId(const QString &id);
QString validateName(const QString &name);
QString validateProfile(const CredentialProfile &p);

// Scope matching. Empty pattern/scope means unrestricted (matches everything).
// Host patterns are comma/whitespace-separated wildcards matched case-insensitively.
bool matchesHostScope(const CredentialProfile &p, const QString &host);
// Folder scope matches the exact folder or any descendant subfolder (case-insensitive).
bool matchesFolderScope(const CredentialProfile &p, const QString &sessionFolder);
// Returns empty string if s is allowed to use p, else a user-facing reason.
// Uses effectiveSshTarget(s).host so -o HostName=... in extraArgs cannot bypass hostPattern.
QString checkScope(const CredentialProfile &p, const SessionConfig &s, const QString &sessionFolder = {});

// A profile's password is only sent to a target the user agreed to: one that
// matches the profile's host pattern, or, without a pattern, one approved for
// this profile earlier. `s` must have the profile's defaults applied
// (applyDefaults), so the target is the one ssh will really use.
bool targetApproved(const Vault &vault, const CredentialProfile &p, const SessionConfig &s);
QStringList approvedTargets(const Vault &vault, const QString &id);
bool approveTarget(Vault &vault, const QString &id, const SessionConfig &s);
// Profiles stored by 1.10.0/1.11.0 have no list of targets: approve the
// current targets of the (approved) sessions that use them, once. Returns the
// migrated profile IDs; *ok is false if the vault couldn't be written.
QStringList migrateTargets(Vault &vault, const SessionStore &store, bool *ok);

// Returns a copy of s with the profile's default username applied when s.user is empty.
SessionConfig applyDefaults(const SessionConfig &s, const CredentialProfile &p);

// CRUD over an unlocked Vault. All mutating calls perform a single atomic vault.update().
QList<CredentialProfile> list(const Vault &vault);
QMap<QString, QString> idToNameMap(const Vault &vault);
std::optional<CredentialProfile> get(const Vault &vault, const QString &id);
std::optional<CredentialProfile> findByName(const Vault &vault, const QString &name);
const SecureBuffer *password(const Vault &vault, const QString &id);
bool hasPassword(const Vault &vault, const QString &id);

// Generates profile.id if empty. Requires non-empty password and unique name.
bool create(Vault &vault, CredentialProfile &profile, SecureBuffer password, QString *error = nullptr);
// Updates metadata and, if newPassword is engaged, rotates the password in one write.
bool update(Vault &vault, const CredentialProfile &profile,
            std::optional<SecureBuffer> newPassword = std::nullopt, QString *error = nullptr);
// Removes the password, metadata and approved targets for id.
bool remove(Vault &vault, const QString &id, QString *error = nullptr);

// Saved sessions whose credentialProfile == profileId, sorted case-insensitively.
QStringList sessionsUsing(const SessionStore &store, const QString &profileId);
// Clears credentialProfile on every referencing saved session. Returns the
// names of sessions that changed; failed receives any that could not be saved.
QStringList clearSessionRefs(const SessionStore &store, const QString &profileId,
                             QStringList *failed = nullptr);

} // namespace credprofiles
} // namespace zterminal
