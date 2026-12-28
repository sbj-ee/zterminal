#include "UpdateChecker.hpp"

#include <QtGlobal>

#include "Minisign.hpp"
#include "version.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QVariant>

namespace zterminal {

namespace {

QNetworkRequest makeRequest(const QUrl &url, int timeoutMs, const QByteArray &accept)
{
    QNetworkRequest req(url);
    // GitHub's API rejects requests without a User-Agent.
    req.setHeader(QNetworkRequest::UserAgentHeader, QByteArray("zterminal/") + QByteArray(kVersionString));
    req.setRawHeader("Accept", accept);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(timeoutMs); // no bytes for this long -> OperationCanceledError
    return req;
}

} // namespace

QString UpdateChecker::defaultApiUrl()
{
    return QStringLiteral("https://api.github.com/repos/sbj-ee/zterminal/releases/latest");
}

UpdateChecker::UpdateChecker(QObject *parent)
    : QObject(parent)
    , m_nam(new QNetworkAccessManager(this))
{
    m_url = QUrl(defaultApiUrl());
#if defined(ZTERMINAL_DEV_OVERRIDES)
    const QByteArray env = qgetenv("ZTERMINAL_UPDATE_URL");
    if (!env.isEmpty()) {
        m_url = QUrl(QString::fromUtf8(env));
    }
#endif
}

UpdateChecker::~UpdateChecker()
{
    if (QNetworkReply *r = m_reply.data()) {
        r->disconnect(this);
        r->abort();
    }
}

void UpdateChecker::check()
{
    if (m_reply) {
        return; // one at a time; the running check will report
    }
    m_apiTooLarge = false;
    m_reply = m_nam->get(makeRequest(m_url, m_timeoutMs, "application/vnd.github+json"));
    connect(m_reply, &QNetworkReply::finished, this, &UpdateChecker::onFinished);
    // A release listing is a few KiB; refuse anything far bigger than that
    // instead of buffering it all (Content-Length first, then as bytes arrive).
    auto checkSize = [this]() {
        QNetworkReply *r = m_reply;
        if (!r || m_apiTooLarge) {
            return;
        }
        const QVariant len = r->header(QNetworkRequest::ContentLengthHeader);
        if ((len.isValid() && len.toLongLong() > kMaxApiBytes) || r->bytesAvailable() > kMaxApiBytes) {
            m_apiTooLarge = true;
            r->abort();
        }
    };
    connect(m_reply, &QNetworkReply::metaDataChanged, this, checkSize);
    connect(m_reply, &QNetworkReply::readyRead, this, checkSize);
}

void UpdateChecker::abort()
{
    if (QNetworkReply *r = m_reply.data()) {
        r->abort(); // finished() still fires, with an error
    }
}

QString UpdateChecker::failureReason(QNetworkReply *reply, bool *rateLimited)
{
    if (rateLimited) {
        *rateLimited = false;
    }
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 403 || status == 429) {
        const bool exhausted = reply->rawHeader("x-ratelimit-remaining") == "0" || status == 429;
        if (exhausted) {
            if (rateLimited) {
                *rateLimited = true;
            }
            const qint64 reset = reply->rawHeader("x-ratelimit-reset").toLongLong();
            if (reset > 0) {
                return QStringLiteral("GitHub's rate limit for update checks was reached. Try again after %1.")
                    .arg(QDateTime::fromSecsSinceEpoch(reset).toLocalTime().toString(QStringLiteral("HH:mm")));
            }
            return QStringLiteral("GitHub's rate limit for update checks was reached. Try again later.");
        }
        return QStringLiteral("GitHub refused the update check (HTTP %1).").arg(status);
    }
    if (status == 404) {
        return QStringLiteral("No published zterminal release was found on GitHub.");
    }
    if (status >= 400) {
        return QStringLiteral("GitHub answered the update check with HTTP %1.").arg(status);
    }
    switch (reply->error()) {
    case QNetworkReply::OperationCanceledError:
    case QNetworkReply::TimeoutError:
        return QStringLiteral("The update check timed out. Check the network connection and try again.");
    case QNetworkReply::HostNotFoundError:
    case QNetworkReply::ConnectionRefusedError:
    case QNetworkReply::RemoteHostClosedError:
    case QNetworkReply::NetworkSessionFailedError:
    case QNetworkReply::TemporaryNetworkFailureError:
    case QNetworkReply::UnknownNetworkError:
    case QNetworkReply::ProxyConnectionRefusedError:
    case QNetworkReply::ProxyNotFoundError:
        return QStringLiteral("Couldn't reach GitHub to check for updates (no network?).");
    case QNetworkReply::SslHandshakeFailedError:
        return QStringLiteral("The secure connection to GitHub failed: %1").arg(reply->errorString());
    default:
        break;
    }
    return QStringLiteral("The update check failed: %1").arg(reply->errorString());
}

void UpdateChecker::onFinished()
{
    QNetworkReply *reply = m_reply;
    m_reply = nullptr;
    if (!reply) {
        return;
    }
    reply->deleteLater();
    Result r;
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (m_apiTooLarge) {
        r.error = QStringLiteral("GitHub's answer to the update check is larger than %1 MiB, so it was ignored.")
                      .arg(kMaxApiBytes / (1024 * 1024));
        emit finished(r);
        return;
    }
    if (reply->error() != QNetworkReply::NoError || status >= 400) {
        r.error = failureReason(reply, &r.rateLimited);
        r.outcome = status == 404 ? Outcome::NoRelease : Outcome::Error;
        emit finished(r);
        return;
    }
    QString err;
    const QByteArray body = reply->readAll();
    if (body.size() > kMaxApiBytes) {
        r.error = QStringLiteral("GitHub's answer to the update check is larger than %1 MiB, so it was ignored.")
                      .arg(kMaxApiBytes / (1024 * 1024));
        emit finished(r);
        return;
    }
    const auto info = ReleaseInfo::fromJson(body, &err);
    if (!info) {
        r.error = err;
        emit finished(r);
        return;
    }
    r.outcome = Outcome::Release;
    r.release = *info;
    emit finished(r);
}

UpdateDownloader::UpdateDownloader(QObject *parent)
    : QObject(parent)
    , m_nam(new QNetworkAccessManager(this))
{
}

UpdateDownloader::~UpdateDownloader()
{
    if (QNetworkReply *r = m_reply.data()) {
        r->disconnect(this);
        r->abort();
    }
    delete m_file;
}

void UpdateDownloader::start(const ReleaseInfo &release, const QString &dir)
{
    if (m_reply) {
        return;
    }
    m_cancelled = false;
    m_dir = dir;
    m_sumsBytes.clear();
    m_verifiedSha.clear();
    const auto pkg = release.packageAsset();
    const auto sums = release.checksumAsset();
    const auto sig = release.signatureAsset();
    if (updateSigningPublicKey().isEmpty()) {
        const QString msg = QStringLiteral("This build of zterminal has no update-signing key, so it can't verify "
                                           "downloads and won't install them. Download %1 from the release page.")
                                .arg(release.tag);
        QMetaObject::invokeMethod(this, [this, msg] { emit finished(false, QString(), msg); }, Qt::QueuedConnection);
        return;
    }
    if (!pkg || !sums || !sig) {
        QStringList missing;
        if (!pkg) {
            missing << release.expectedPackageName();
        }
        if (!sums) {
            missing << QStringLiteral("SHA256SUMS");
        }
        if (!sig) {
            missing << QStringLiteral("SHA256SUMS.minisig (its signature)");
        }
        // Report asynchronously, like every other outcome.
        const QString msg = QStringLiteral("Release %1 is missing %2, so it can't be installed automatically.")
                                .arg(release.tag, missing.join(QStringLiteral(" and ")));
        QMetaObject::invokeMethod(this, [this, msg] { emit finished(false, QString(), msg); }, Qt::QueuedConnection);
        return;
    }
    // Download only from this release on github.com, never from a host the
    // API response names.
    for (const ReleaseAsset *a : {&*pkg, &*sums, &*sig}) {
        if (!isTrustedAssetUrl(a->url, release.tag, a->name)) {
            const QString msg = QStringLiteral("Release %1 lists %2 at %3, which is not on "
                                               "github.com/sbj-ee/zterminal/releases/download/%1/, so nothing "
                                               "was downloaded or installed.")
                                    .arg(release.tag, a->name, a->url);
            QMetaObject::invokeMethod(this, [this, msg] { emit finished(false, QString(), msg); }, Qt::QueuedConnection);
            return;
        }
    }
    m_tag = release.tag;
    m_deb = *pkg;
    m_sums = *sums;
    m_sig = *sig;
    m_stage = 1;
    fetch(m_sums, QDir(m_dir).filePath(m_sums.name));
}

void UpdateDownloader::fetch(const ReleaseAsset &asset, const QString &path)
{
    delete m_file;
    m_file = new QFile(path);
    if (!m_file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        fail(QStringLiteral("Couldn't write %1: %2").arg(path, m_file->errorString()));
        return;
    }
    m_current = asset.name;
    m_blockedRedirect.clear();
    m_tooLarge = false;
    QNetworkRequest req = makeRequest(QUrl(asset.url), m_stallMs, "application/octet-stream");
    // Follow a redirect only to GitHub's release-asset hosts.
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::UserVerifiedRedirectPolicy);
    m_reply = m_nam->get(req);
    connect(m_reply, &QNetworkReply::redirected, this, [this](const QUrl &to) {
        QNetworkReply *r = m_reply;
        if (!r) {
            return;
        }
        if (isTrustedAssetRedirect(to)) {
            emit r->redirectAllowed();
        } else {
            m_blockedRedirect = to.toString();
            r->abort();
        }
    });
    connect(m_reply, &QNetworkReply::readyRead, this, &UpdateDownloader::onReadyRead);
    connect(m_reply, &QNetworkReply::metaDataChanged, this, [this]() {
        QNetworkReply *r = m_reply;
        if (!r || m_tooLarge) {
            return;
        }
        const QVariant len = r->header(QNetworkRequest::ContentLengthHeader);
        if (len.isValid() && len.toLongLong() > sizeCap()) {
            m_tooLarge = true;
            r->abort();
        }
    });
    connect(m_reply, &QNetworkReply::downloadProgress, this, [this, asset](qint64 got, qint64 total) {
        emit progress(asset.name, got, total > 0 ? total : (asset.size > 0 ? asset.size : -1));
    });
    connect(m_reply, &QNetworkReply::finished, this, &UpdateDownloader::onFinished);
}

qint64 UpdateDownloader::sizeCap() const
{
    return m_stage == 3 ? kMaxPackageBytes : kMaxSumsBytes;
}

bool UpdateDownloader::exceedsCap(qint64 incoming) const
{
    return m_file && m_file->size() + incoming > sizeCap();
}

void UpdateDownloader::onReadyRead()
{
    QNetworkReply *reply = m_reply;
    if (reply && m_file) {
        if (exceedsCap(reply->bytesAvailable())) {
            m_tooLarge = true;
            reply->abort(); // onFinished() reports it and removes the partial file
            return;
        }
        m_file->write(reply->readAll());
    }
}

void UpdateDownloader::cancel()
{
    m_cancelled = true;
    if (QNetworkReply *r = m_reply.data()) {
        r->abort();
    }
}

void UpdateDownloader::fail(const QString &error)
{
    m_stage = 0;
    if (m_file) {
        m_file->close();
        m_file->remove();
        delete m_file;
        m_file = nullptr;
    }
    emit finished(false, QString(), error);
}

void UpdateDownloader::onFinished()
{
    QNetworkReply *reply = m_reply;
    m_reply = nullptr;
    if (!reply) {
        return;
    }
    reply->deleteLater();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (m_tooLarge) {
        fail(QStringLiteral("%1 is larger than %2, so the download was stopped and nothing was installed.")
                 .arg(m_current, sizeCap() >= 1024 * 1024 ? QStringLiteral("%1 MiB").arg(sizeCap() / (1024 * 1024))
                                                          : QStringLiteral("%1 KiB").arg(sizeCap() / 1024)));
        return;
    }
    if (!m_blockedRedirect.isEmpty()) {
        fail(QStringLiteral("The download of %1 was redirected to %2, which is not a GitHub release-asset "
                            "host, so nothing was installed.")
                 .arg(m_current, m_blockedRedirect));
        return;
    }
    if (m_cancelled) {
        fail(QStringLiteral("Download cancelled."));
        return;
    }
    if (reply->error() != QNetworkReply::NoError || status >= 400) {
        QString why;
        if (status == 404) {
            why = QStringLiteral("%1 is no longer on the release page.").arg(m_current);
        } else if (reply->error() == QNetworkReply::OperationCanceledError) {
            why = QStringLiteral("The download of %1 stalled. Check the network connection and try again.").arg(m_current);
        } else {
            why = QStringLiteral("Downloading %1 failed: %2").arg(m_current, reply->errorString());
        }
        fail(why);
        return;
    }
    if (exceedsCap(reply->bytesAvailable())) {
        fail(QStringLiteral("%1 is larger than expected, so the download was stopped and nothing was installed.")
                 .arg(m_current));
        return;
    }
    m_file->write(reply->readAll());
    m_file->close();
    auto readBack = [](const QString &path) {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    };
    if (m_stage == 1) {
        m_sumsBytes = readBack(m_file->fileName());
        m_stage = 2;
        fetch(m_sig, QDir(m_dir).filePath(m_sig.name));
        return;
    }
    if (m_stage == 2) {
        // Check the signature before fetching the package at all.
        QString keyError;
        const auto key = MinisignPublicKey::parse(updateSigningPublicKey(), &keyError);
        if (!key) {
            fail(QStringLiteral("The built-in update-signing key is invalid (%1), so nothing was installed.").arg(keyError));
            return;
        }
        const MinisignResult sig = verifyMinisign(m_sumsBytes, readBack(m_file->fileName()), *key);
        if (!sig.ok) {
            m_sumsBytes.clear();
            fail(QStringLiteral("The release's SHA256SUMS signature is not valid (%1), so nothing was downloaded "
                                "or installed.")
                     .arg(sig.error));
            return;
        }
        // The signature must be for this release: the workflow signs the
        // comment "zterminal <tag> SHA256SUMS", so an older release's signed
        // SHA256SUMS can't be replayed under a newer tag.
        if (sig.trustedComment != expectedSignedComment(m_tag)) {
            m_sumsBytes.clear();
            fail(QStringLiteral("The release's SHA256SUMS is signed for \"%1\", not \"%2\", so nothing was "
                                "downloaded or installed.")
                     .arg(sig.trustedComment, expectedSignedComment(m_tag)));
            return;
        }
        m_stage = 3;
        fetch(m_deb, QDir(m_dir).filePath(m_deb.name));
        return;
    }
    // Package present: verify it against the signed SHA256SUMS (in memory).
    const QString debPath = m_file->fileName();
    const ChecksumResult check = verifyChecksum(debPath, m_sumsBytes, m_deb.name);
    if (!check.ok()) {
        fail(check.message()); // also deletes the unverified package
        return;
    }
    m_verifiedSha = check.expected;
    delete m_file;
    m_file = nullptr;
    m_stage = 0;
    emit finished(true, debPath, QString());
}

} // namespace zterminal
