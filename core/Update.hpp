#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace zterminal {

// Auto-update (docs/PLAN.md §4.10): version comparison, the GitHub release
// JSON, SHA256SUMS verification and the "when to check / whom to tell" rules.
// No networking and no widgets here, so all of it is unit-tested with fixtures.

// Semantic version (https://semver.org): MAJOR.MINOR.PATCH[-PRERELEASE][+BUILD],
// a leading 'v' allowed (git tags). Missing parts count as 0 ("1.2" = 1.2.0).
struct SemVer {
    int major = 0;
    int minor = 0;
    int patch = 0;
    QStringList prerelease; // "rc.1" -> {"rc", "1"}; empty = a release
    bool valid = false;

    static SemVer parse(const QString &text);
    QString toString() const;
    // <0, 0, >0. Build metadata is ignored; 1.0.0-rc.1 < 1.0.0; numeric
    // prerelease parts compare numerically and sort before alphanumeric ones.
    static int compare(const SemVer &a, const SemVer &b);
    bool operator<(const SemVer &o) const { return compare(*this, o) < 0; }
    bool operator==(const SemVer &o) const { return compare(*this, o) == 0; }
};

// True when `candidate` is a newer valid version than `current`.
bool isNewerVersion(const QString &candidate, const QString &current);

struct ReleaseAsset {
    QString name;
    QString url; // browser_download_url
    qint64 size = 0;
    bool isValid() const { return !name.isEmpty() && !url.isEmpty(); }
};

// GET /repos/sbj-ee/zterminal/releases/latest, the parts we use.
struct ReleaseInfo {
    QString tag;     // "v0.10.0"
    SemVer version;  // parsed tag
    QString name;    // release title
    QString notes;   // body (Markdown)
    QString htmlUrl; // release page
    QDateTime publishedAt;
    bool draft = false;
    bool prerelease = false;
    QList<ReleaseAsset> assets;

    // nullopt (with *error) for JSON that isn't a usable release.
    static std::optional<ReleaseInfo> fromJson(const QByteArray &json, QString *error = nullptr);
    // zterminal_<version>_amd64.deb for this release's version (also accepts the
    // Debian spelling of a prerelease, 1.0.0~rc1); nullopt when missing.
    std::optional<ReleaseAsset> debAsset() const;
    // zterminal-<version>-Darwin.dmg (Apple Silicon DragNDrop package).
    std::optional<ReleaseAsset> dmgAsset() const;
    // zterminal-<pkgver>-1-<arch>.pkg.tar.zst (Arch Linux / Omarchy; pkgrel 1).
    // arch defaults to archPackageArch(). A prerelease's '-' becomes '.'
    // because Arch pkgver can't contain '-' (1.0.0-rc.1 -> 1.0.0.rc.1).
    // nullopt when missing; a package for another architecture doesn't count.
    std::optional<ReleaseAsset> archAsset(const QString &arch = QString()) const;
    // The file name this platform expects, for messages when it's missing.
    QString expectedPackageName() const;
    // Platform package: .deb on Debian/Ubuntu, .pkg.tar.zst on Arch, .dmg on macOS.
    std::optional<ReleaseAsset> packageAsset() const;
    std::optional<ReleaseAsset> checksumAsset() const;  // "SHA256SUMS"
    std::optional<ReleaseAsset> signatureAsset() const; // "SHA256SUMS.minisig"
    QString versionString() const { return version.toString(); }
};

// Which Linux package the updater uses. Decided at run time from the package
// managers installed, so one Linux build serves Debian/Ubuntu and Arch.
enum class LinuxPackageKind {
    Deb,  // /usr/bin/apt present (Debian, Ubuntu, ...)
    Arch, // /usr/bin/pacman present and no /usr/bin/apt (Arch, Omarchy, ...)
    None, // neither: keeps the .deb behaviour; installing falls back to the release page
};

// apt wins when both exist; Arch only when pacman is present and apt is not.
// The paths are parameters so tests can point at temporary files.
LinuxPackageKind detectLinuxPackageKind(const QString &aptPath = QStringLiteral("/usr/bin/apt"),
                                        const QString &pacmanPath = QStringLiteral("/usr/bin/pacman"));
// detectLinuxPackageKind() with the real paths, unless a test overrode it.
LinuxPackageKind linuxPackageKind();
void setLinuxPackageKindForTests(std::optional<LinuxPackageKind> kind); // nullopt: detect again

// Arch package architecture name for this CPU ("x86_64", "aarch64", ...), as
// in makepkg's file name zterminal-<pkgver>-<pkgrel>-<arch>.pkg.tar.zst.
QString archPackageArch();

// SHA256SUMS ("<64 hex>  <name>" or "<64 hex> *<name>" per line, as written by sha256sum).
struct ChecksumResult {
    enum class Status { Ok, Mismatch, NotListed, BadFile, Unreadable };
    Status status = Status::Unreadable;
    QString expected; // lower-case hex from SHA256SUMS
    QString actual;   // lower-case hex of the file
    QString message() const;
    bool ok() const { return status == Status::Ok; }
};
// Expected hash for fileName, or empty.
QString checksumFor(const QByteArray &sha256sums, const QString &fileName);
QString sha256OfFile(const QString &path); // lower-case hex, empty if unreadable
ChecksumResult verifyChecksum(const QString &filePath, const QByteArray &sha256sums, const QString &fileName);

// The release page we may open in a browser: https://github.com/sbj-ee/zterminal/releases/...
// (the URL comes from the API response, so don't open anything else).
bool isTrustedReleasePageUrl(const QString &url);

// A release asset we may download: exactly
//   https://github.com/sbj-ee/zterminal/releases/download/<tag>/<name>
// (browser_download_url comes from the API response, so nothing else).
bool isTrustedAssetUrl(const QString &url, const QString &tag, const QString &name);
// Where GitHub may redirect such a download: https on its release-asset hosts
// (release-assets.githubusercontent.com today, objects.githubusercontent.com
// before), default port, no user info.
bool isTrustedAssetRedirect(const QUrl &url);
// Tests serve assets from a local mock: base "http://127.0.0.1:<port>" makes
// <base>/download/<tag>/<name> (and redirects to that host) the trusted
// locations instead. Empty: back to github.com.
void setReleaseAssetBaseForTests(const QString &base);

// The trusted comment the release workflow signs SHA256SUMS with, binding the
// signature to the tag: "zterminal v1.6.2 SHA256SUMS".
QString expectedSignedComment(const QString &tag);

// Updates are only installed when SHA256SUMS carries a valid minisign
// signature (SHA256SUMS.minisig) by the release key: base64 public key line,
// compiled in (core/UpdateSigningKey.cpp). Empty: this build can't verify
// updates, and Install refuses.
QString updateSigningPublicKey();
void setUpdateSigningPublicKeyForTests(const QString &base64); // empty: back to the built-in key

// Persistent state: <configHome>/zterminal/update-state.ini (Linux ~/.config,
// macOS ~/Library/Preferences; see ConfigPaths.hpp) (not zterminal.ini, so
// writing the last-check time doesn't make every window reload its settings).
struct UpdateState {
    QDateTime lastCheck;    // last automatic check (UTC)
    QString skippedVersion; // "Skip this version": the tag, e.g. "v0.10.0"

    static QString filePath();
    static UpdateState load();
    void save() const;
};

struct UpdatePolicy {
    static constexpr qint64 kMinSecondsBetweenChecks = 24 * 60 * 60; // at most once a day
    // Automatic check at startup: enabled in Preferences and the last one is a day old.
    static bool shouldCheckAtStartup(bool enabled, const UpdateState &state, const QDateTime &now);
    // Whether to show the dialog for `release`: it must be newer than the
    // running version; a skipped tag only stays quiet for automatic checks
    // (anything newer than the skipped one is offered again).
    static bool shouldOffer(const ReleaseInfo &release, const QString &currentVersion, const UpdateState &state,
                            bool manual);
};

} // namespace zterminal
