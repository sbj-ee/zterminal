// Auto-update (docs/PLAN.md §4.10): semver comparison, release JSON fixtures,
// SHA256SUMS verification, the once-a-day / skip rules, and the whole flow
// (check -> dialog -> download -> verify -> install -> restart) against a mock
// GitHub served from a local QTcpServer. Nothing here touches the network or apt.
#include "AppSettings.hpp"
#include "MinisignTestSigner.hpp"
#include "MainWindow.hpp"
#include "PreferencesDialog.hpp"
#include "Update.hpp"
#include "UpdateChecker.hpp"
#include "UpdateDialog.hpp"
#include "UpdateManager.hpp"
#include "version.hpp"

#include <QAction>
#include <QApplication>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QMessageBox>
#include <QNetworkProxy>
#include <QProgressDialog>
#include <QTabWidget>
#include <QPushButton>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QtGlobal>
#include <QTextBrowser>

#include <map>
#include <memory>
#include <utility>
#include <optional>
#include <QSysInfo>
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonArray>

using namespace zterminal;

namespace {

// A tiny HTTP/1.1 server: one response per connection, then close.
class MockGitHub : public QObject
{
public:
    struct Route {
        int status = 200;
        QByteArray body;
        QList<QPair<QByteArray, QByteArray>> headers;
        bool hang = false; // accept and never answer (timeouts)
        bool chunked = false; // send the body chunked, without Content-Length
    };
    std::map<QString, Route> routes;
    QStringList requests;
    QByteArray lastUserAgent;
    QByteArray lastAccept;
    QTcpServer server;

    MockGitHub()
    {
        server.listen(QHostAddress::LocalHost);
        // Downloads are only trusted from this mock (instead of github.com).
        setReleaseAssetBaseForTests(base());
        connect(&server, &QTcpServer::newConnection, this, [this]() {
            while (QTcpSocket *s = server.nextPendingConnection()) {
                auto *buf = new QByteArray;
                connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
                connect(s, &QObject::destroyed, [buf]() { delete buf; });
                connect(s, &QTcpSocket::readyRead, this, [this, s, buf]() {
                    buf->append(s->readAll());
                    if (!buf->contains("\r\n\r\n")) {
                        return;
                    }
                    handle(s, *buf);
                });
            }
        });
    }
    ~MockGitHub() override { setReleaseAssetBaseForTests(QString()); }
    QString base() const { return QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()); }
    QString url(const QString &path) const { return base() + path; }

    void handle(QTcpSocket *s, const QByteArray &req)
    {
        const QList<QByteArray> lines = req.split('\n');
        const QList<QByteArray> first = lines.value(0).trimmed().split(' ');
        const QString path = QString::fromLatin1(first.value(1));
        requests << path;
        for (const QByteArray &l : lines) {
            const QByteArray low = l.toLower();
            if (low.startsWith("user-agent:")) {
                lastUserAgent = l.mid(11).trimmed();
            } else if (low.startsWith("accept:")) {
                lastAccept = l.mid(7).trimmed();
            }
        }
        Route r;
        if (auto it = routes.find(path); it != routes.end()) {
            r = it->second;
        } else {
            r.status = 404;
            r.body = R"({"message":"Not Found"})";
        }
        if (r.hang) {
            return;
        }
        QByteArray out = "HTTP/1.1 " + QByteArray::number(r.status) + (r.status == 200 ? " OK" : " Error") + "\r\n";
        if (r.chunked) {
            out += "Transfer-Encoding: chunked\r\n";
        } else {
            out += "Content-Length: " + QByteArray::number(r.body.size()) + "\r\n";
        }
        out += "Connection: close\r\n";
        for (const auto &h : r.headers) {
            out += h.first + ": " + h.second + "\r\n";
        }
        out += "\r\n";
        if (r.chunked) {
            for (qsizetype off = 0; off < r.body.size(); off += 65536) {
                const QByteArray part = r.body.mid(off, 65536);
                out += QByteArray::number(part.size(), 16) + "\r\n" + part + "\r\n";
            }
            out += "0\r\n\r\n";
        } else {
            out += r.body;
        }
        s->write(out);
        s->disconnectFromHost();
    }
};

QByteArray fixture(const QString &name, const QString &base = QStringLiteral("http://127.0.0.1:1"))
{
    QFile f(QStringLiteral(ZTERMINAL_TEST_DATA "/update/") + name);
    if (!f.open(QIODevice::ReadOnly)) {
        qFatal("missing fixture %s", qPrintable(name));
    }
    return f.readAll().replace("@BASE@", base.toUtf8());
}

QByteArray sha256Hex(const QByteArray &data)
{
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
}

template <typename T>
T *findTop(const char *name)
{
    for (QWidget *w : QApplication::topLevelWidgets()) {
        if (w->isVisible() && w->objectName() == QLatin1String(name)) {
            if (auto *t = qobject_cast<T *>(w)) {
                return t;
            }
        }
    }
    return nullptr;
}

void closeAllTop()
{
    for (const char *n : {"updateDialog", "updateMessage", "updateRestart", "updateProgress"}) {
        while (QWidget *w = findTop<QWidget>(n)) {
            w->close();
            QCoreApplication::processEvents();
        }
    }
}

class FileUrlHandler : public QObject
{
    Q_OBJECT
public:
    QList<QUrl> opened;
public slots:
    void open(const QUrl &url) { opened.append(url); }
};

} // namespace

class TstUpdate : public QObject
{
    Q_OBJECT
    const QByteArray debBytes = QByteArray("!<arch>\nfake zterminal package\n").repeated(128);
    MinisignTestKey signKey;  // the "release key" for these tests
    MinisignTestKey otherKey; // someone else's

    // Serve the 0.10.0 release with a correct (or wrong) SHA256SUMS, signed
    // by the release key (or by another key).
    void serveRelease(MockGitHub &gh, bool goodSum = true, bool goodSignature = true)
    {
        gh.routes[QStringLiteral("/latest")].body = fixture(QStringLiteral("release-0.10.0.json"), gh.base());
        gh.routes[QStringLiteral("/download/v0.10.0/zterminal_0.10.0_amd64.deb")].body = debBytes;
        gh.routes[QStringLiteral("/download/v0.10.0/zterminal-0.10.0-Darwin.dmg")].body = debBytes;
        const QByteArray sum = goodSum ? sha256Hex(debBytes) : sha256Hex("something else");
        gh.routes[QStringLiteral("/download/v0.10.0/SHA256SUMS")].body =
            sum + "  zterminal_0.10.0_amd64.deb\n" + sum + "  zterminal-0.10.0-Darwin.dmg\n"
            + QByteArray(64, 'a') + "  other.tar.gz\n";
        const QByteArray &sums = gh.routes[QStringLiteral("/download/v0.10.0/SHA256SUMS")].body;
        gh.routes[QStringLiteral("/download/v0.10.0/SHA256SUMS.minisig")].body =
            goodSignature ? signKey.sign(sums, kSignedComment) : otherKey.sign(sums, kSignedComment);
    }
    static constexpr const char *kSignedComment = "zterminal v0.10.0 SHA256SUMS";

    static QString platformPackageName()
    {
#if defined(Q_OS_MACOS)
        return QStringLiteral("zterminal-0.10.0-Darwin.dmg");
#else
        return QStringLiteral("zterminal_0.10.0_amd64.deb");
#endif
    }

    UpdateManager &freshManager(MockGitHub &gh)
    {
        closeAllTop();
        UpdateManager &m = UpdateManager::instance();
        m.resetForTests();
        m.setCurrentVersionForTests(QStringLiteral("0.9.0"));
        m.checker()->setApiUrl(QUrl(gh.url(QStringLiteral("/latest"))));
        m.setInstallerForTests({}, {});
        m.setRestartHandlerForTests({});
        QFile::remove(UpdateState::filePath());
        return m;
    }

private slots:
    void initTestCase()
    {
        QNetworkProxy::setApplicationProxy(QNetworkProxy::NoProxy);
        AppSettings{}.save();
        setUpdateSigningPublicKeyForTests(signKey.publicKeyBase64());
    }

    void semverCompare_data()
    {
        QTest::addColumn<QString>("a");
        QTest::addColumn<QString>("b");
        QTest::addColumn<int>("cmp");
        QTest::newRow("equal") << "1.2.3" << "1.2.3" << 0;
        QTest::newRow("leading v") << "v0.10.0" << "0.10.0" << 0;
        QTest::newRow("numeric minor, not string") << "0.10.0" << "0.9.0" << 1;
        QTest::newRow("patch") << "0.9.1" << "0.9.0" << 1;
        QTest::newRow("major") << "1.0.0" << "0.99.99" << 1;
        QTest::newRow("short form") << "1.2" << "1.2.0" << 0;
        QTest::newRow("prerelease below release") << "1.0.0-rc1" << "1.0.0" << -1;
        QTest::newRow("prerelease above previous") << "1.0.0-rc.1" << "0.10.0" << 1;
        QTest::newRow("rc.2 > rc.1") << "1.0.0-rc.2" << "1.0.0-rc.1" << 1;
        QTest::newRow("rc.10 > rc.9 numerically") << "1.0.0-rc.10" << "1.0.0-rc.9" << 1;
        QTest::newRow("alpha < beta") << "1.0.0-alpha" << "1.0.0-beta" << -1;
        QTest::newRow("numeric before alnum") << "1.0.0-1" << "1.0.0-alpha" << -1;
        QTest::newRow("longer prerelease wins") << "1.0.0-alpha.1" << "1.0.0-alpha" << 1;
        QTest::newRow("build metadata ignored") << "1.0.0+build.5" << "1.0.0" << 0;
        QTest::newRow("debian tilde") << "1.0.0~rc1" << "1.0.0-rc1" << 0;
    }
    void semverCompare()
    {
        QFETCH(QString, a);
        QFETCH(QString, b);
        QFETCH(int, cmp);
        const SemVer va = SemVer::parse(a);
        const SemVer vb = SemVer::parse(b);
        QVERIFY(va.valid);
        QVERIFY(vb.valid);
        QCOMPARE(SemVer::compare(va, vb), cmp);
        QCOMPARE(SemVer::compare(vb, va), -cmp);
        QCOMPARE(isNewerVersion(a, b), cmp > 0);
    }

    void semverInvalid()
    {
        for (const char *bad : {"", "v", "latest", "1.2.3.4", "1.x.0", "1.0.0-", "1..0", "-1.0.0", "1.0.0-rc..1"}) {
            QVERIFY2(!SemVer::parse(QString::fromLatin1(bad)).valid, bad);
        }
        QVERIFY(!isNewerVersion(QStringLiteral("nightly"), QStringLiteral("0.9.0")));
        QCOMPARE(SemVer::parse(QStringLiteral("v1.0.0-rc.1+abc")).toString(), QStringLiteral("1.0.0-rc.1"));
        // The running build parses (the update check compares against it).
        QVERIFY(SemVer::parse(QString::fromLatin1(kVersionString)).valid);
        QCOMPARE(QString::fromLatin1(kVersionString), QStringLiteral(ZTERMINAL_EXPECTED_VERSION));
    }

    void releaseJson()
    {
        const auto r = ReleaseInfo::fromJson(fixture(QStringLiteral("release-0.10.0.json")));
        QVERIFY(r);
        QCOMPARE(r->tag, QStringLiteral("v0.10.0"));
        QCOMPARE(r->versionString(), QStringLiteral("0.10.0"));
        QCOMPARE(r->name, QStringLiteral("zterminal 0.10.0"));
        QVERIFY(r->notes.contains(QStringLiteral("Auto-update")));
        QCOMPARE(r->htmlUrl, QStringLiteral("https://github.com/sbj-ee/zterminal/releases/tag/v0.10.0"));
        QVERIFY(r->publishedAt.isValid());
        QCOMPARE(r->assets.size(), 4);
        QVERIFY(r->signatureAsset());
        QCOMPARE(r->signatureAsset()->name, QStringLiteral("SHA256SUMS.minisig"));
        QVERIFY(r->debAsset());
        QCOMPARE(r->debAsset()->name, QStringLiteral("zterminal_0.10.0_amd64.deb"));
        QCOMPARE(r->debAsset()->size, qint64(4096));
        QVERIFY(r->checksumAsset());
        QVERIFY(r->dmgAsset());
        QCOMPARE(r->dmgAsset()->name, QStringLiteral("zterminal-0.10.0-Darwin.dmg"));
        QVERIFY(r->packageAsset());
        QCOMPARE(r->packageAsset()->name, platformPackageName());

        // Darwin .dmg naming used by CPack DragNDrop / macOS updater.
        {
            const auto withDmg = ReleaseInfo::fromJson(fixture(QStringLiteral("release-0.10.0-darwin.json")));
            QVERIFY(withDmg);
            QVERIFY(withDmg->dmgAsset());
            QCOMPARE(withDmg->dmgAsset()->name, QStringLiteral("zterminal-0.10.0-Darwin.dmg"));
            QCOMPARE(withDmg->dmgAsset()->size, qint64(99));
            QVERIFY(withDmg->checksumAsset());
        }

        // Missing .deb for amd64 (an arm64 one doesn't count).
        const auto noDeb = ReleaseInfo::fromJson(fixture(QStringLiteral("release-no-deb.json")));
        QVERIFY(noDeb);
        QVERIFY(!noDeb->debAsset());
        QVERIFY(noDeb->checksumAsset());

        // Prerelease with the Debian '~' spelling in the package name.
        const auto rc = ReleaseInfo::fromJson(fixture(QStringLiteral("release-rc.json")));
        QVERIFY(rc);
        QVERIFY(rc->prerelease);
        QVERIFY(rc->debAsset());
        QCOMPARE(rc->debAsset()->name, QStringLiteral("zterminal_1.0.0~rc.1_amd64.deb"));

        QString err;
        QVERIFY(!ReleaseInfo::fromJson("<html>rate limited</html>", &err));
        QVERIFY(err.contains(QStringLiteral("could not read")));
        QVERIFY(!ReleaseInfo::fromJson(R"({"message":"Not Found"})", &err));
        QVERIFY(err.contains(QStringLiteral("No published")));
        QVERIFY(!ReleaseInfo::fromJson(R"({"tag_name":"nightly"})", &err));
        QVERIFY(err.contains(QStringLiteral("nightly")));
    }

    // Found by fuzzing: an out-of-range asset size was cast from double (UB).
    void hostileAssetSizes()
    {
        const QByteArray json =
            "{\"tag_name\":\"v9.9.9\",\"assets\":["
            "{\"name\":\"a\",\"browser_download_url\":\"https://x/a\",\"size\":1e300},"
            "{\"name\":\"b\",\"browser_download_url\":\"https://x/b\",\"size\":-5},"
            "{\"name\":\"c\",\"browser_download_url\":\"https://x/c\",\"size\":4096}]}";
        const auto r = ReleaseInfo::fromJson(json);
        QVERIFY(r);
        QCOMPARE(r->assets.size(), 3);
        QCOMPARE(r->assets.at(0).size, qint64(0));
        QCOMPARE(r->assets.at(1).size, qint64(0));
        QCOMPARE(r->assets.at(2).size, qint64(4096));
    }

    void checksum()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("zterminal_0.10.0_amd64.deb"));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(debBytes);
        f.close();
        const QByteArray good = sha256Hex(debBytes);
        QCOMPARE(sha256OfFile(path).toLatin1(), good);

        // sha256sum's text and binary ("*") forms, upper-case hex, "./" prefix.
        for (const QByteArray &sums : {good + "  zterminal_0.10.0_amd64.deb\n", good + " *zterminal_0.10.0_amd64.deb\n",
                                        good.toUpper() + "  ./zterminal_0.10.0_amd64.deb\r\n",
                                        QByteArray(64, 'b') + "  other\n" + good + "  zterminal_0.10.0_amd64.deb"}) {
            const ChecksumResult r = verifyChecksum(path, sums, QStringLiteral("zterminal_0.10.0_amd64.deb"));
            QVERIFY2(r.ok(), sums.constData());
        }
        const ChecksumResult bad = verifyChecksum(path, sha256Hex("tampered") + "  zterminal_0.10.0_amd64.deb\n",
                                                  QStringLiteral("zterminal_0.10.0_amd64.deb"));
        QCOMPARE(bad.status, ChecksumResult::Status::Mismatch);
        QVERIFY(bad.message().contains(QStringLiteral("does not match")));
        QVERIFY(bad.message().contains(QString::fromLatin1(good)));

        const ChecksumResult notListed =
            verifyChecksum(path, good + "  zterminal_0.9.0_amd64.deb\n", QStringLiteral("zterminal_0.10.0_amd64.deb"));
        QCOMPARE(notListed.status, ChecksumResult::Status::NotListed);
        QCOMPARE(verifyChecksum(path, "", QStringLiteral("zterminal_0.10.0_amd64.deb")).status,
                 ChecksumResult::Status::BadFile);
        // A short/garbled hash isn't a match for anything.
        QCOMPARE(verifyChecksum(path, good.left(63) + "  zterminal_0.10.0_amd64.deb\n",
                                QStringLiteral("zterminal_0.10.0_amd64.deb"))
                     .status,
                 ChecksumResult::Status::NotListed);
        QCOMPARE(verifyChecksum(dir.filePath(QStringLiteral("gone.deb")), good + "  gone.deb\n", QStringLiteral("gone.deb"))
                     .status,
                 ChecksumResult::Status::Unreadable);
    }

    void dailyLimit()
    {
        const QDateTime now = QDateTime::fromString(QStringLiteral("2026-10-04T12:00:00Z"), Qt::ISODate);
        UpdateState st;
        QVERIFY(UpdatePolicy::shouldCheckAtStartup(true, st, now)); // never checked
        QVERIFY(!UpdatePolicy::shouldCheckAtStartup(false, st, now)); // turned off in Preferences
        st.lastCheck = now.addSecs(-3600);
        QVERIFY(!UpdatePolicy::shouldCheckAtStartup(true, st, now)); // an hour ago
        st.lastCheck = now.addSecs(-(24 * 3600 - 1));
        QVERIFY(!UpdatePolicy::shouldCheckAtStartup(true, st, now));
        st.lastCheck = now.addSecs(-24 * 3600);
        QVERIFY(UpdatePolicy::shouldCheckAtStartup(true, st, now)); // a day
        st.lastCheck = now.addDays(3);
        QVERIFY(UpdatePolicy::shouldCheckAtStartup(true, st, now)); // clock went backwards
    }

    void skipLogic()
    {
        auto rel = [](const char *tag) {
            ReleaseInfo r;
            r.tag = QString::fromLatin1(tag);
            r.version = SemVer::parse(r.tag);
            return r;
        };
        UpdateState none;
        const QString cur = QStringLiteral("0.9.0");
        QVERIFY(UpdatePolicy::shouldOffer(rel("v0.10.0"), cur, none, false));
        QVERIFY(!UpdatePolicy::shouldOffer(rel("v0.9.0"), cur, none, true));  // same
        QVERIFY(!UpdatePolicy::shouldOffer(rel("v0.8.0"), cur, none, true));  // older
        QVERIFY(!UpdatePolicy::shouldOffer(rel("v1.0.0-rc1"), QStringLiteral("1.0.0"), none, true));

        UpdateState skipped;
        skipped.skippedVersion = QStringLiteral("v0.10.0");
        QVERIFY(!UpdatePolicy::shouldOffer(rel("v0.10.0"), cur, skipped, false)); // quiet at startup
        QVERIFY(UpdatePolicy::shouldOffer(rel("v0.10.0"), cur, skipped, true));   // still shown when asked
        QVERIFY(UpdatePolicy::shouldOffer(rel("v0.10.1"), cur, skipped, false));  // newer than the skipped one

        ReleaseInfo draft = rel("v0.10.0");
        draft.draft = true;
        QVERIFY(!UpdatePolicy::shouldOffer(draft, cur, none, true));

        // Persisted next to (not in) zterminal.ini.
        QVERIFY(UpdateState::filePath().endsWith(QStringLiteral("/zterminal/update-state.ini")));
        UpdateState st;
        st.lastCheck = QDateTime::fromString(QStringLiteral("2026-10-04T12:00:00Z"), Qt::ISODate);
        st.skippedVersion = QStringLiteral("v0.10.0");
        st.save();
        const UpdateState back = UpdateState::load();
        QCOMPARE(back.lastCheck, st.lastCheck);
        QCOMPARE(back.skippedVersion, st.skippedVersion);
        QFile::remove(UpdateState::filePath());
    }

    void checkerAgainstMock()
    {
        MockGitHub gh;
        serveRelease(gh);
        UpdateChecker c;
        c.setApiUrl(QUrl(gh.url(QStringLiteral("/latest"))));
        QSignalSpy done(&c, &UpdateChecker::finished);
        c.check();
        QVERIFY(done.wait(5000));
        auto r = done.takeFirst().at(0).value<UpdateChecker::Result>();
        QCOMPARE(r.outcome, UpdateChecker::Outcome::Release);
        QCOMPARE(r.release.tag, QStringLiteral("v0.10.0"));
        QVERIFY(gh.lastUserAgent.startsWith("zterminal/"));
        QCOMPARE(gh.lastAccept, QByteArray("application/vnd.github+json"));
        QVERIFY(UpdateChecker::defaultApiUrl() == QStringLiteral("https://api.github.com/repos/sbj-ee/zterminal/releases/latest"));
    }

    void checkerFailures()
    {
        MockGitHub gh;
        UpdateChecker c;
        c.setTimeoutMs(400);
        QSignalSpy done(&c, &UpdateChecker::finished);
        auto run = [&](const QString &path) {
            c.setApiUrl(QUrl(gh.url(path)));
            c.check();
            if (!done.wait(5000)) {
                qFatal("no result for %s", qPrintable(path));
            }
            return done.takeFirst().at(0).value<UpdateChecker::Result>();
        };

        // 404: no release published yet.
        auto r = run(QStringLiteral("/none"));
        QCOMPARE(r.outcome, UpdateChecker::Outcome::NoRelease);
        QVERIFY(r.error.contains(QStringLiteral("No published")));

        // Rate limited (GitHub: 403 + x-ratelimit-remaining: 0); the reset time is shown.
        const qint64 reset = QDateTime::currentSecsSinceEpoch() + 1800;
        gh.routes[QStringLiteral("/limited")] = {403, R"({"message":"API rate limit exceeded"})",
                                                 {{"x-ratelimit-remaining", "0"},
                                                  {"x-ratelimit-reset", QByteArray::number(reset)}}};
        r = run(QStringLiteral("/limited"));
        QCOMPARE(r.outcome, UpdateChecker::Outcome::Error);
        QVERIFY(r.rateLimited);
        QVERIFY2(r.error.contains(QStringLiteral("rate limit")), qPrintable(r.error));
        QVERIFY(r.error.contains(QDateTime::fromSecsSinceEpoch(reset).toString(QStringLiteral("HH:mm"))));
        gh.routes[QStringLiteral("/429")] = {429, "", {}};
        r = run(QStringLiteral("/429"));
        QVERIFY(r.rateLimited);
        // A 403 that isn't the rate limit.
        gh.routes[QStringLiteral("/forbidden")] = {403, "", {{"x-ratelimit-remaining", "42"}}};
        r = run(QStringLiteral("/forbidden"));
        QVERIFY(!r.rateLimited);
        QVERIFY(r.error.contains(QStringLiteral("403")));
        gh.routes[QStringLiteral("/500")] = {500, "", {}};
        QVERIFY(run(QStringLiteral("/500")).error.contains(QStringLiteral("HTTP 500")));

        // Garbage instead of JSON.
        gh.routes[QStringLiteral("/garbage")] = {200, "<html>captive portal</html>", {}};
        r = run(QStringLiteral("/garbage"));
        QCOMPARE(r.outcome, UpdateChecker::Outcome::Error);
        QVERIFY(r.error.contains(QStringLiteral("could not read")));

        // Server never answers: times out.
        gh.routes[QStringLiteral("/hang")].hang = true;
        r = run(QStringLiteral("/hang"));
        QCOMPARE(r.outcome, UpdateChecker::Outcome::Error);
        QVERIFY2(r.error.contains(QStringLiteral("timed out")), qPrintable(r.error));

        // No network: nothing listening.
        QTcpServer probe;
        QVERIFY(probe.listen(QHostAddress::LocalHost));
        const quint16 deadPort = probe.serverPort();
        probe.close();
        c.setApiUrl(QUrl(QStringLiteral("http://127.0.0.1:%1/latest").arg(deadPort)));
        c.check();
        QVERIFY(done.wait(5000));
        r = done.takeFirst().at(0).value<UpdateChecker::Result>();
        QCOMPARE(r.outcome, UpdateChecker::Outcome::Error);
        QVERIFY2(r.error.contains(QStringLiteral("Couldn't reach GitHub")), qPrintable(r.error));
    }

    // 1.6.4: the signature is bound to the tag, and assets come only from this
    // release on GitHub (or GitHub's release-asset hosts after a redirect).
    void downloaderBindsRelease()
    {
        MockGitHub gh;
        serveRelease(gh);
        const auto rel = ReleaseInfo::fromJson(fixture(QStringLiteral("release-0.10.0.json"), gh.base()));
        QVERIFY(rel);
        UpdateDownloader d;
        QSignalSpy done(&d, &UpdateDownloader::finished);
        const QString sumsPath = QStringLiteral("/download/v0.10.0/SHA256SUMS");
        const QString sigPath = QStringLiteral("/download/v0.10.0/SHA256SUMS.minisig");
        auto expectRefused = [&](const ReleaseInfo &r, const QString &needle) {
            gh.requests.clear();
            QTemporaryDir dir;
            d.start(r, dir.path());
            QVERIFY(done.wait(5000));
            const auto args = done.takeFirst();
            QVERIFY(!args.at(0).toBool());
            QVERIFY2(args.at(2).toString().contains(needle), qPrintable(args.at(2).toString()));
            for (const QString &req : gh.requests) {
                QVERIFY2(!req.contains(platformPackageName()), qPrintable(req));
            }
            QVERIFY(!QFile::exists(dir.filePath(platformPackageName())));
        };

        // Mismatched trusted comment (valid signature, wrong text).
        gh.routes[sigPath].body = signKey.sign(gh.routes[sumsPath].body, "timestamp:0 file:SHA256SUMS hashed");
        expectRefused(*rel, QStringLiteral("not \"zterminal v0.10.0 SHA256SUMS\""));
        // An older release's signed SHA256SUMS replayed under this tag.
        gh.routes[sigPath].body = signKey.sign(gh.routes[sumsPath].body, "zterminal v0.9.0 SHA256SUMS");
        expectRefused(*rel, QStringLiteral("signed for \"zterminal v0.9.0 SHA256SUMS\""));
        serveRelease(gh);

        // Asset URLs under another tag's download path.
        {
            QByteArray json = fixture(QStringLiteral("release-0.10.0.json"), gh.base());
            json.replace("/download/v0.10.0/", "/download/v0.9.0/");
            const auto r = ReleaseInfo::fromJson(json);
            QVERIFY(r);
            expectRefused(*r, QStringLiteral("is not on github.com/sbj-ee/zterminal/releases/download/v0.10.0/"));
            QVERIFY(gh.requests.isEmpty());
        }
        // A foreign host, and plain http, in the real (non-test) rules.
        setReleaseAssetBaseForTests(QString());
        const QString ok = QStringLiteral("https://github.com/sbj-ee/zterminal/releases/download/v1.6.2/SHA256SUMS");
        QVERIFY(isTrustedAssetUrl(ok, QStringLiteral("v1.6.2"), QStringLiteral("SHA256SUMS")));
        QVERIFY(!isTrustedAssetUrl(ok, QStringLiteral("v1.6.1"), QStringLiteral("SHA256SUMS")));
        QVERIFY(!isTrustedAssetUrl(ok, QStringLiteral("v1.6.2"), QStringLiteral("SHA256SUMS.minisig")));
        QVERIFY(!isTrustedAssetUrl(QStringLiteral("http://github.com/sbj-ee/zterminal/releases/download/v1.6.2/SHA256SUMS"),
                                   QStringLiteral("v1.6.2"), QStringLiteral("SHA256SUMS")));
        QVERIFY(!isTrustedAssetUrl(QStringLiteral("https://evil.example/sbj-ee/zterminal/releases/download/v1.6.2/SHA256SUMS"),
                                   QStringLiteral("v1.6.2"), QStringLiteral("SHA256SUMS")));
        QVERIFY(!isTrustedAssetUrl(QStringLiteral("https://github.com.evil.example/sbj-ee/zterminal/releases/download/v1.6.2/SHA256SUMS"),
                                   QStringLiteral("v1.6.2"), QStringLiteral("SHA256SUMS")));
        QVERIFY(!isTrustedAssetUrl(QStringLiteral("https://user@github.com/sbj-ee/zterminal/releases/download/v1.6.2/SHA256SUMS"),
                                   QStringLiteral("v1.6.2"), QStringLiteral("SHA256SUMS")));
        QVERIFY(!isTrustedAssetUrl(QStringLiteral("https://github.com:8443/sbj-ee/zterminal/releases/download/v1.6.2/SHA256SUMS"),
                                   QStringLiteral("v1.6.2"), QStringLiteral("SHA256SUMS")));
        QVERIFY(!isTrustedAssetUrl(QStringLiteral("https://github.com/other/zterminal/releases/download/v1.6.2/SHA256SUMS"),
                                   QStringLiteral("v1.6.2"), QStringLiteral("SHA256SUMS")));
        QVERIFY(!isTrustedAssetUrl(QStringLiteral("https://github.com/sbj-ee/zterminal/releases/download/v1.6.2/../v1.0.0/SHA256SUMS"),
                                   QStringLiteral("v1.6.2"), QStringLiteral("SHA256SUMS")));
        QVERIFY(isTrustedAssetRedirect(QUrl(QStringLiteral("https://release-assets.githubusercontent.com/github-production-release-asset/1"))));
        QVERIFY(isTrustedAssetRedirect(QUrl(QStringLiteral("https://objects.githubusercontent.com/x"))));
        QVERIFY(!isTrustedAssetRedirect(QUrl(QStringLiteral("http://release-assets.githubusercontent.com/x"))));
        QVERIFY(!isTrustedAssetRedirect(QUrl(QStringLiteral("https://evil.example/x"))));
        QVERIFY(!isTrustedAssetRedirect(QUrl(QStringLiteral("https://release-assets.githubusercontent.com.evil.example/x"))));
        // ...and a foreign host in a release JSON is refused before any request.
        {
            QByteArray json = fixture(QStringLiteral("release-0.10.0.json"), QStringLiteral("https://evil.example"));
            const auto r = ReleaseInfo::fromJson(json);
            QVERIFY(r);
            expectRefused(*r, QStringLiteral("https://evil.example/download/v0.10.0/"));
        }
        setReleaseAssetBaseForTests(gh.base());
        // http from the mock is fine in test mode, but not some other http host.
        {
            QByteArray json = fixture(QStringLiteral("release-0.10.0.json"), QStringLiteral("http://localhost.evil:1"));
            const auto r = ReleaseInfo::fromJson(json);
            QVERIFY(r);
            expectRefused(*r, QStringLiteral("is not on github.com"));
        }
        // A redirect away from GitHub's asset hosts: refused, nothing installed.
        {
            serveRelease(gh);
            MockGitHub::Route redirect;
            redirect.status = 302;
            redirect.headers << qMakePair(QByteArray("Location"), QByteArray("https://evil.example/SHA256SUMS"));
            gh.routes[sumsPath] = redirect;
            expectRefused(*rel, QStringLiteral("redirected to https://evil.example/SHA256SUMS"));
        }
        // A redirect within the trusted (mock) host still works end to end.
        {
            gh.routes[sumsPath] = MockGitHub::Route{}; // drop the 302 above
            serveRelease(gh);
            gh.routes[QStringLiteral("/moved/SHA256SUMS")] = gh.routes[sumsPath];
            MockGitHub::Route redirect;
            redirect.status = 302;
            redirect.headers << qMakePair(QByteArray("Location"), gh.url(QStringLiteral("/moved/SHA256SUMS")).toUtf8());
            gh.routes[sumsPath] = redirect;
            QTemporaryDir dir;
            d.start(*rel, dir.path());
            QVERIFY(done.wait(5000));
            const auto args = done.takeFirst();
            QVERIFY2(args.at(0).toBool(), qPrintable(args.at(2).toString()));
        }
    }

    void downloaderVerifies()
    {
        MockGitHub gh;
        serveRelease(gh);
        const auto rel = ReleaseInfo::fromJson(fixture(QStringLiteral("release-0.10.0.json"), gh.base()));
        QVERIFY(rel);
        UpdateDownloader d;
        QSignalSpy done(&d, &UpdateDownloader::finished);
        QSignalSpy prog(&d, &UpdateDownloader::progress);

        QTemporaryDir dir;
        d.start(*rel, dir.path());
        QVERIFY(done.wait(5000));
        auto args = done.takeFirst();
        QVERIFY2(args.at(0).toBool(), qPrintable(args.at(2).toString()));
        const QString deb = args.at(1).toString();
        QCOMPARE(deb, dir.filePath(platformPackageName()));
        QCOMPARE(sha256OfFile(deb).toLatin1(), sha256Hex(debBytes));
        QVERIFY(QFile::exists(dir.filePath(QStringLiteral("SHA256SUMS"))));
        QVERIFY(QFile::exists(dir.filePath(QStringLiteral("SHA256SUMS.minisig"))));
        QCOMPARE(d.verifiedSha256().toLatin1(), sha256Hex(debBytes));
        QVERIFY(!prog.isEmpty());

        // Item 5: SHA256SUMS signed by another key: refused before the package
        // is even requested.
        {
            serveRelease(gh, /*goodSum=*/true, /*goodSignature=*/false);
            gh.requests.clear();
            QTemporaryDir d3;
            d.start(*rel, d3.path());
            QVERIFY(done.wait(5000));
            args = done.takeFirst();
            QVERIFY(!args.at(0).toBool());
            QVERIFY2(args.at(2).toString().contains(QStringLiteral("signature is not valid")), qPrintable(args.at(2).toString()));
            for (const QString &req : gh.requests) {
                QVERIFY2(!req.contains(platformPackageName()), qPrintable(req));
            }
            QVERIFY(!QFile::exists(d3.filePath(platformPackageName())));
        }
        // A SHA256SUMS swapped after signing (attacker rewrote the hashes).
        {
            serveRelease(gh);
            gh.routes[QStringLiteral("/download/v0.10.0/SHA256SUMS")].body.replace("other.tar.gz", "other.tar.gx");
            QTemporaryDir d4;
            d.start(*rel, d4.path());
            QVERIFY(done.wait(5000));
            args = done.takeFirst();
            QVERIFY(!args.at(0).toBool());
            QVERIFY(args.at(2).toString().contains(QStringLiteral("does not match the file")));
        }
        // Unsigned release (no SHA256SUMS.minisig asset): refused, nothing fetched.
        {
            QByteArray json = fixture(QStringLiteral("release-0.10.0.json"), gh.base());
            json.replace("\"SHA256SUMS.minisig\"", "\"SHA256SUMS.asc\"");
            const auto unsigned_ = ReleaseInfo::fromJson(json);
            QVERIFY(unsigned_ && !unsigned_->signatureAsset());
            const int before = gh.requests.size();
            QTemporaryDir d5;
            d.start(*unsigned_, d5.path());
            QVERIFY(done.wait(5000));
            args = done.takeFirst();
            QVERIFY(!args.at(0).toBool());
            QVERIFY(args.at(2).toString().contains(QStringLiteral("SHA256SUMS.minisig")));
            QCOMPARE(gh.requests.size(), before);
        }
        // A build without a signing key never installs.
        {
            setUpdateSigningPublicKeyForTests(QString());
            const bool builtInKey = !updateSigningPublicKey().isEmpty();
            serveRelease(gh);
            const int before = gh.requests.size();
            QTemporaryDir d6;
            d.start(*rel, d6.path());
            QVERIFY(done.wait(5000));
            args = done.takeFirst();
            setUpdateSigningPublicKeyForTests(signKey.publicKeyBase64());
            if (!builtInKey) {
                QVERIFY(!args.at(0).toBool());
                QVERIFY(args.at(2).toString().contains(QStringLiteral("no update-signing key")));
                QCOMPARE(gh.requests.size(), before);
            } else {
                QVERIFY(!args.at(0).toBool()); // the real key didn't sign this test release
            }
        }
        serveRelease(gh);

        // Mismatch: refused, and the unverified package is deleted.
        serveRelease(gh, /*goodSum=*/false);
        QTemporaryDir dir2;
        d.start(*rel, dir2.path());
        QVERIFY(done.wait(5000));
        args = done.takeFirst();
        QVERIFY(!args.at(0).toBool());
        QVERIFY(args.at(2).toString().contains(QStringLiteral("does not match")));
        QVERIFY(!QFile::exists(dir2.filePath(platformPackageName())));

        // SHA256SUMS vanished from the server (404).
        gh.routes.erase(QStringLiteral("/download/v0.10.0/SHA256SUMS"));
        d.start(*rel, dir2.path());
        QVERIFY(done.wait(5000));
        args = done.takeFirst();
        QVERIFY(!args.at(0).toBool());
        QVERIFY2(args.at(2).toString().contains(QStringLiteral("SHA256SUMS is no longer")), qPrintable(args.at(2).toString()));

        // Asset missing from the release JSON: refused before any download.
        const auto noDeb = ReleaseInfo::fromJson(fixture(QStringLiteral("release-no-deb.json"), gh.base()));
        const int before = gh.requests.size();
        d.start(*noDeb, dir2.path());
        QVERIFY(done.wait(5000));
        args = done.takeFirst();
        QVERIFY(!args.at(0).toBool());
#if defined(Q_OS_MACOS)
        QVERIFY(args.at(2).toString().contains(QStringLiteral("missing zterminal-0.11.0-Darwin.dmg")));
#else
        QVERIFY(args.at(2).toString().contains(QStringLiteral("missing zterminal_0.11.0_amd64.deb")));
#endif
        QCOMPARE(gh.requests.size(), before);
    }

    void dialogButtons()
    {
        const auto rel = ReleaseInfo::fromJson(fixture(QStringLiteral("release-0.10.0.json")));
        UpdateDialog dlg(*rel, QStringLiteral("0.9.0"));
        QVERIFY(dlg.findChild<QLabel *>(QStringLiteral("updateHeading"))->text().contains(QStringLiteral("v0.10.0")));
        QVERIFY(dlg.findChild<QLabel *>(QStringLiteral("updateSubheading"))->text().contains(QStringLiteral("You have 0.9.0")));
        QVERIFY(dlg.notes()->toPlainText().contains(QStringLiteral("Auto-update")));
        QVERIFY(dlg.installButton()->isEnabled());
        QVERIFY(dlg.installButton()->isDefault());
        dlg.open();
        dlg.skipButton()->click();
        QCOMPARE(dlg.choice(), UpdateDialog::Skip);
        QCOMPARE(dlg.result(), int(UpdateDialog::Skip));
        dlg.open();
        dlg.laterButton()->click();
        QCOMPARE(dlg.result(), int(UpdateDialog::Later));
        dlg.open();
        dlg.installButton()->click();
        QCOMPARE(dlg.result(), int(UpdateDialog::Install));

        // No amd64 .deb: Install is disabled and says why.
        const auto noDeb = ReleaseInfo::fromJson(fixture(QStringLiteral("release-no-deb.json")));
        UpdateDialog d2(*noDeb, QStringLiteral("0.9.0"));
        QVERIFY(!d2.installButton()->isEnabled());
        QVERIFY(d2.findChild<QLabel *>(QStringLiteral("updateInstallNote"))->text().contains(QStringLiteral("can't be")));
    }

    void installCommandLine()
    {
        QCOMPARE(UpdateManager::installCommand(QStringLiteral("/tmp/zterminal-install-x/zterminal_0.10.0_amd64.deb")),
                 (QStringList{"/usr/bin/pkexec", "/usr/bin/apt", "install", "-y",
                              "/tmp/zterminal-install-x/zterminal_0.10.0_amd64.deb"}));
        // Relative names become absolute (apt must see a file, not a package name).
        QVERIFY(QFileInfo(UpdateManager::installCommand(QStringLiteral("z.deb")).last()).isAbsolute());
    }

    // The installer gets a private copy, re-hashed right before it runs.
    void stagingRechecksHash()
    {
        QTemporaryDir dl;
        const QString pkg = dl.filePath(QStringLiteral("zterminal_0.10.0_amd64.deb"));
        {
            QFile f(pkg);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(debBytes);
        }
        const QString sha = QString::fromLatin1(sha256Hex(debBytes));
        QTemporaryDir into(QDir::tempPath() + QStringLiteral("/zterminal-install-XXXXXX"));
        QString err;
        const QString staged = UpdateManager::stageVerifiedPackage(pkg, sha, into, &err);
        QVERIFY2(!staged.isEmpty(), qPrintable(err));
        QVERIFY(QFileInfo(staged).isAbsolute());
        QVERIFY(staged.startsWith(into.path()));
        QCOMPARE(QFileInfo(into.path()).permissions() & (QFileDevice::ReadGroup | QFileDevice::ReadOther
                                                         | QFileDevice::WriteGroup | QFileDevice::WriteOther
                                                         | QFileDevice::ExeGroup | QFileDevice::ExeOther),
                 QFileDevice::Permissions());
        // Swapped after verification: refused, no copy left.
        {
            QFile f(pkg);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write("evil");
        }
        QTemporaryDir into2;
        QVERIFY(UpdateManager::stageVerifiedPackage(pkg, sha, into2, &err).isEmpty());
        QVERIFY(err.contains(QStringLiteral("changed after it was verified")));
        QVERIFY(QDir(into2.path()).isEmpty());
        QVERIFY(UpdateManager::stageVerifiedPackage(pkg, QString(), into2, &err).isEmpty());
    }

    void releasePageUrlIsChecked()
    {
        QVERIFY(isTrustedReleasePageUrl(QStringLiteral("https://github.com/sbj-ee/zterminal/releases/tag/v1.0.0")));
        QVERIFY(!isTrustedReleasePageUrl(QStringLiteral("http://github.com/sbj-ee/zterminal/releases/tag/v1.0.0")));
        QVERIFY(!isTrustedReleasePageUrl(QStringLiteral("https://github.com.evil/sbj-ee/zterminal/releases/x")));
        QVERIFY(!isTrustedReleasePageUrl(QStringLiteral("https://evil@github.com/sbj-ee/zterminal/releases/x")));
        QVERIFY(!isTrustedReleasePageUrl(QStringLiteral("https://github.com/other/zterminal/releases/x")));
        QVERIFY(!isTrustedReleasePageUrl(QStringLiteral("file:///etc/passwd")));
        QVERIFY(!isTrustedReleasePageUrl(QString()));
        // An untrusted html_url gets no link in the dialog.
        QByteArray json = fixture(QStringLiteral("release-0.10.0.json"));
        json.replace("https://github.com/sbj-ee/zterminal/releases/tag/v0.10.0", "file:///etc/passwd");
        const auto rel = ReleaseInfo::fromJson(json);
        QVERIFY(rel);
        UpdateDialog dlg(*rel, QStringLiteral("0.9.0"));
        QVERIFY(!dlg.findChild<QLabel *>(QStringLiteral("updateSubheading"))->text().contains(QStringLiteral("href")));
    }

    void updateUrlOverrideOnlyInDevBuilds()
    {
        qputenv("ZTERMINAL_UPDATE_URL", "http://127.0.0.1:1/evil");
        UpdateChecker c;
#if defined(ZTERMINAL_DEV_OVERRIDES)
        QCOMPARE(c.apiUrl(), QUrl(QStringLiteral("http://127.0.0.1:1/evil")));
#else
        QCOMPARE(c.apiUrl(), QUrl(UpdateChecker::defaultApiUrl()));
#endif
        qunsetenv("ZTERMINAL_UPDATE_URL");
        QCOMPARE(UpdateChecker::defaultApiUrl(),
                 QStringLiteral("https://api.github.com/repos/sbj-ee/zterminal/releases/latest"));
    }

    // Help > Check for Updates when up to date / failing reports it; Skip is remembered.
    void manualCheckAndSkip()
    {
        MockGitHub gh;
        serveRelease(gh);
        UpdateManager &m = freshManager(gh);
        QSignalSpy checked(&m, &UpdateManager::checkFinished);

        m.setCurrentVersionForTests(QStringLiteral("0.10.0"));
        m.checkNow(nullptr);
        QVERIFY(checked.wait(5000));
        QCOMPARE(checked.takeFirst().at(0).toBool(), false);
        QTRY_VERIFY(findTop<QMessageBox>("updateMessage"));
        QVERIFY(findTop<QMessageBox>("updateMessage")->text().contains(QStringLiteral("latest version")));
        closeAllTop();
        QVERIFY(!QFile::exists(UpdateState::filePath())); // manual checks don't move the daily clock

        m.setCurrentVersionForTests(QStringLiteral("0.9.0"));
        m.checkNow(nullptr);
        QVERIFY(checked.wait(5000));
        QCOMPARE(checked.takeFirst().at(0).toBool(), true);
        QTRY_VERIFY(findTop<UpdateDialog>("updateDialog"));
        findTop<UpdateDialog>("updateDialog")->skipButton()->click();
        QTRY_COMPARE(m.stage(), UpdateManager::Stage::Idle);
        QCOMPARE(UpdateState::load().skippedVersion, QStringLiteral("v0.10.0"));

        // Startup check: quiet for the skipped version, and records the check time.
        QVERIFY(m.startupCheckIfDue(nullptr));
        QVERIFY(checked.wait(5000));
        QCOMPARE(checked.takeFirst().at(0).toBool(), false);
        QTest::qWait(50);
        QVERIFY(!findTop<UpdateDialog>("updateDialog"));
        QVERIFY(!findTop<QMessageBox>("updateMessage"));
        QVERIFY(UpdateState::load().lastCheck.isValid());
        // ...and not again the same day.
        QVERIFY(!m.startupCheckIfDue(nullptr));

        // Preferences can forget the skipped version.
        {
            PreferencesDialog prefs(AppSettings::load());
            auto *forget = prefs.findChild<QPushButton *>(QStringLiteral("clearSkippedVersion"));
            QVERIFY(forget);
            QVERIFY(forget->text().contains(QStringLiteral("v0.10.0")));
            forget->click();
            QVERIFY(UpdateState::load().skippedVersion.isEmpty());
            QVERIFY(UpdateState::load().lastCheck.isValid()); // the daily clock is kept
            UpdateState st = UpdateState::load();
            st.skippedVersion = QStringLiteral("v0.10.0");
            st.save();
        }

        // A manual check still offers the skipped version.
        m.checkNow(nullptr);
        QVERIFY(checked.wait(5000));
        QTRY_VERIFY(findTop<UpdateDialog>("updateDialog"));
        findTop<UpdateDialog>("updateDialog")->laterButton()->click();
        QTRY_COMPARE(m.stage(), UpdateManager::Stage::Idle);
        QCOMPARE(UpdateState::load().skippedVersion, QStringLiteral("v0.10.0")); // Later doesn't skip

        // Errors are reported for manual checks only.
        gh.routes[QStringLiteral("/latest")] = {403, "", {{"x-ratelimit-remaining", "0"}}};
        m.checkNow(nullptr);
        QVERIFY(checked.wait(5000));
        QTRY_VERIFY(findTop<QMessageBox>("updateMessage"));
        QVERIFY(findTop<QMessageBox>("updateMessage")->text().contains(QStringLiteral("rate limit")));
        closeAllTop();
        QFile::remove(UpdateState::filePath());
        QVERIFY(m.startupCheckIfDue(nullptr));
        QVERIFY(checked.wait(5000));
        QTest::qWait(50);
        QVERIFY(!findTop<QMessageBox>("updateMessage"));
        QVERIFY(UpdateState::load().lastCheck.isValid()); // a failed attempt still counts for the day

        // Turned off in Preferences: no startup check at all.
        QFile::remove(UpdateState::filePath());
        AppSettings off;
        off.checkForUpdatesOnStartup = false;
        off.save();
        const int before = gh.requests.size();
        QVERIFY(!m.startupCheckIfDue(nullptr));
        QTest::qWait(50);
        QCOMPARE(gh.requests.size(), before);
        AppSettings{}.save();
    }

    void macInstallFlow_data()
    {
        QTest::addColumn<QString>("scenario");
        for (const char *name : {"later", "restart", "translocated", "mount-error", "wrong-app"}) {
            QTest::newRow(name) << QString::fromLatin1(name);
        }
    }

    void macInstallFlow()
    {
        QFETCH(QString, scenario);
        MockGitHub gh;
        serveRelease(gh);
        UpdateManager &m = freshManager(gh);
        FileUrlHandler handler;
        QDesktopServices::setUrlHandler(QStringLiteral("file"), &handler, "open");
        QTemporaryDir temp;
        const QString base = QFileInfo(temp.path()).canonicalFilePath();
        const QString installed = base + (scenario == "translocated" ? QStringLiteral("/AppTranslocation/id/d/zterminal.app")
                                                                     : QStringLiteral("/Applications/zterminal.app"));
        const auto write = [](const QString &path, const QByteArray &data) {
            QDir().mkpath(QFileInfo(path).absolutePath());
            QFile f(path);
            if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) || f.write(data) != data.size()) {
                qFatal("couldn't write test file");
            }
        };
        const auto read = [](const QString &path) {
            QFile f(path);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        const auto makeApp = [write](const QString &app, const QString &version, const QString &id) {
            const QJsonObject o{{"CFBundleIdentifier", id},
                                {"CFBundleShortVersionString", version},
                                {"CFBundleExecutable", "zterminal"}};
            write(app + "/Contents/Info.plist", QJsonDocument(o).toJson());
            write(app + "/Contents/MacOS/zterminal", "#!/bin/sh\nexit 0\n");
            QFile::setPermissions(app + "/Contents/MacOS/zterminal",
                                  QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        };
        const QString id = QLatin1String(macupdate::kBundleId);
        makeApp(installed, "0.9.0", id);
                m.setMacInstallerForTests(true, installed, [scenario, id, makeApp, read](const macupdate::Command &c) {
            macupdate::Output o;
            o.ok = true;
            if (c.program == "/usr/bin/plutil") {
                o.out = read(c.arguments.last());
            } else if (c.program == "/usr/bin/hdiutil" && c.arguments.value(0) == "attach") {
                if (scenario == "mount-error") {
                    o.ok = false;
                    o.error = QStringLiteral("synthetic mount failure");
                    return o;
                }
                const QString mnt = c.arguments.value(c.arguments.indexOf("-mountpoint") + 1);
                makeApp(mnt + "/zterminal.app", "0.10.0",
                        scenario == "wrong-app" ? QStringLiteral("com.example.other") : id);
            } else if (c.program == "/usr/bin/ditto") {
                makeApp(c.arguments.value(1), "0.10.0", id);
            }
            return o;
        });

        int restarts = 0;
        m.setRestartHandlerForTests([&restarts]() { ++restarts; });
        QSignalSpy installedSpy(&m, &UpdateManager::installFinished);
        QWidget parent;
        m.checkNow(&parent);
        QTRY_VERIFY_WITH_TIMEOUT(findTop<UpdateDialog>("updateDialog"), 5000);
        findTop<UpdateDialog>("updateDialog")->installButton()->click();
        QTRY_COMPARE_WITH_TIMEOUT(installedSpy.count(), 1, 10000);
        const auto args = installedSpy.first();

        QString kept;
        for (const QUrl &u : handler.opened) {
            kept = u.toLocalFile();
        }
        if (scenario == "later" || scenario == "restart") {
            QVERIFY2(args.at(0).toBool(), qPrintable(args.at(1).toString()));
            QVERIFY(handler.opened.isEmpty());
            QVERIFY(read(installed + "/Contents/Info.plist").contains("0.10.0"));
            QTRY_VERIFY(findTop<QMessageBox>("updateRestart"));
            findTop<QMessageBox>("updateRestart")
                ->findChild<QPushButton *>(scenario == "restart" ? QStringLiteral("restartNow")
                                                                 : QStringLiteral("restartLater"))
                ->click();
            if (scenario == "restart") {
                QTRY_COMPARE(restarts, 1);
            } else {
                QCoreApplication::processEvents();
                QCOMPARE(restarts, 0);
            }
            QVERIFY(macupdate::recover(installed, "0.10.0").removed);
        } else {
            QVERIFY2(args.at(0).toBool(), qPrintable(args.at(1).toString()));
            QCOMPARE(handler.opened.size(), 1);
            QVERIFY(QFileInfo::exists(kept));
            QVERIFY(m.lastMessage().contains(QStringLiteral("drag zterminal.app to Applications")));
            QVERIFY(read(installed + "/Contents/Info.plist").contains("0.9.0"));
        }
        if (!kept.isEmpty()) {
            QDir(QFileInfo(kept).absolutePath()).removeRecursively();
        }
        QDesktopServices::unsetUrlHandler(QStringLiteral("file"));
        closeAllTop();
        m.setRestartHandlerForTests({});
        m.resetForTests();
    }

    // Install: download -> verify -> (mock) pkexec apt install -> restart offer,
    // warning about live sessions.
    void installFlow()
    {
        MockGitHub gh;
        serveRelease(gh);
        UpdateManager &m = freshManager(gh);
        QTemporaryDir out;
        const QString marker = out.filePath(QStringLiteral("installed"));
        // "$0" is the staged package's absolute path (appended); cwd is its private dir.
        m.setInstallerForTests(QStringLiteral("/bin/sh"),
                               {QStringLiteral("-c"),
                                QStringLiteral("test -f \"$0\" && pwd > '%1' && echo \"$0\" >> '%1' && "
                                               "ls -ld . | cut -c1-10 >> '%1'")
                                    .arg(marker)});
        int restarts = 0;
        m.setRestartHandlerForTests([&restarts]() { ++restarts; });
        QSignalSpy installed(&m, &UpdateManager::installFinished);

        // A window with a live local session, for the restart warning.
        MainWindow w(parseCommandLine({QStringLiteral("-e"), QStringLiteral("sh"), QStringLiteral("-c"),
                                       QStringLiteral("exec cat")}),
                     {});
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.startSession();
        QTRY_COMPARE(w.liveTabCount(), 1);
        QVERIFY(w.findChild<QAction *>(QStringLiteral("checkForUpdates"))->isEnabled());

        w.findChild<QAction *>(QStringLiteral("checkForUpdates"))->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(findTop<UpdateDialog>("updateDialog"), 5000);
        findTop<UpdateDialog>("updateDialog")->installButton()->click();
        QVERIFY(installed.wait(10000));
        auto args = installed.takeFirst();
        QVERIFY2(args.at(0).toBool(), qPrintable(args.at(1).toString()));
        QFile mk(marker);
        QVERIFY(mk.open(QIODevice::ReadOnly));
        const QStringList lines = QString::fromUtf8(mk.readAll()).trimmed().split(QLatin1Char('\n'));
        QVERIFY2(lines.value(1).startsWith(QLatin1Char('/')), qPrintable(lines.value(1)));
        QVERIFY(lines.value(1).endsWith(QLatin1Char('/') + platformPackageName()));
        QVERIFY(lines.value(0).contains(QStringLiteral("zterminal-install-")));
        QCOMPARE(lines.value(2), QStringLiteral("drwx------"));
        QTRY_VERIFY(findTop<QMessageBox>("updateRestart"));
        QMessageBox *box = findTop<QMessageBox>("updateRestart");
        QVERIFY2(box->text().contains(QStringLiteral("1 live session is open in 1 window")), qPrintable(box->text()));
        QCOMPARE(box->defaultButton()->objectName(), QStringLiteral("restartLater"));
        box->findChild<QPushButton *>(QStringLiteral("restartNow"))->click();
        QCOMPARE(restarts, 1);
        QTRY_VERIFY(!QDir(lines.value(0)).exists()); // download dir removed after a successful install

        // Checksum mismatch: refused with a message; the installer never runs.
        QFile::remove(marker);
        serveRelease(gh, /*goodSum=*/false);
        m.checkNow(&w);
        QTRY_VERIFY_WITH_TIMEOUT(findTop<UpdateDialog>("updateDialog"), 5000);
        findTop<UpdateDialog>("updateDialog")->installButton()->click();
        QVERIFY(installed.wait(10000));
        args = installed.takeFirst();
        QVERIFY(!args.at(0).toBool());
        QVERIFY(args.at(1).toString().contains(QStringLiteral("does not match")));
        QTRY_VERIFY(findTop<QMessageBox>("updateMessage"));
        QVERIFY(!QFile::exists(marker));
        closeAllTop();

        // apt fails (or the polkit prompt is dismissed): falls back, keeps the verified .deb.
        serveRelease(gh);
        m.setInstallerForTests(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), QStringLiteral("exit 126")});
        m.checkNow(&w);
        QTRY_VERIFY_WITH_TIMEOUT(findTop<UpdateDialog>("updateDialog"), 5000);
        findTop<UpdateDialog>("updateDialog")->installButton()->click();
        QVERIFY(installed.wait(10000));
        args = installed.takeFirst();
        QVERIFY(!args.at(0).toBool());
        const QString msg = args.at(1).toString();
        QVERIFY2(msg.contains(QStringLiteral("password prompt was dismissed")), qPrintable(msg));
        const QString kept = msg.section(QStringLiteral("The verified package is at:\n"), 1).section(QLatin1Char('\n'), 0, 0);
        QVERIFY2(kept.endsWith(platformPackageName()), qPrintable(kept));
        QVERIFY(QFile::exists(kept));
        QDir(QFileInfo(kept).absolutePath()).removeRecursively();
        closeAllTop();

        // Cancelling the download from the progress dialog.
        gh.routes[QStringLiteral("/download/v0.10.0/zterminal_0.10.0_amd64.deb")].hang = true;
        m.checkNow(&w);
        QTRY_VERIFY_WITH_TIMEOUT(findTop<UpdateDialog>("updateDialog"), 5000);
        findTop<UpdateDialog>("updateDialog")->installButton()->click();
        QTRY_VERIFY(findTop<QProgressDialog>("updateProgress"));
        QTRY_COMPARE(m.stage(), UpdateManager::Stage::Downloading);
        findTop<QProgressDialog>("updateProgress")->findChild<QPushButton *>()->click(); // "Cancel"
        QTRY_COMPARE(installed.count(), 1); // abort() reports synchronously
        QVERIFY(installed.takeFirst().at(1).toString().contains(QStringLiteral("cancelled")));
        QCOMPARE(m.stage(), UpdateManager::Stage::Idle);
        QVERIFY(!findTop<QMessageBox>("updateMessage"));
        w.closeTab(0, true);
    }

#if !defined(Q_OS_MACOS)
    // Linux package-manager detection: apt -> .deb, pacman without apt -> Arch.
    void linuxPackageDetection()
    {
        QTemporaryDir dir;
        const QString apt = dir.filePath(QStringLiteral("apt"));
        const QString pacman = dir.filePath(QStringLiteral("pacman"));
        const QString missingApt = dir.filePath(QStringLiteral("no-apt"));
        const QString missingPacman = dir.filePath(QStringLiteral("no-pacman"));
        for (const QString &p : {apt, pacman}) {
            QFile f(p);
            QVERIFY(f.open(QIODevice::WriteOnly));
        }
        QCOMPARE(detectLinuxPackageKind(apt, missingPacman), LinuxPackageKind::Deb);
        QCOMPARE(detectLinuxPackageKind(apt, pacman), LinuxPackageKind::Deb); // apt wins when both exist
        QCOMPARE(detectLinuxPackageKind(missingApt, pacman), LinuxPackageKind::Arch);
        QCOMPARE(detectLinuxPackageKind(missingApt, missingPacman), LinuxPackageKind::None);
        // A directory isn't a package manager.
        QCOMPARE(detectLinuxPackageKind(dir.path(), dir.path()), LinuxPackageKind::None);
        // The real paths agree with what's installed on this machine.
        QCOMPARE(linuxPackageKind(), detectLinuxPackageKind());
    }

    static ReleaseInfo releaseWithAssets(const QString &tag, const QStringList &names)
    {
        QJsonArray assets;
        for (const QString &n : names) {
            assets.append(QJsonObject{{QStringLiteral("name"), n},
                                      {QStringLiteral("browser_download_url"),
                                       QStringLiteral("https://github.com/sbj-ee/zterminal/releases/download/%1/%2").arg(tag, n)},
                                      {QStringLiteral("size"), 4096}});
        }
        const QJsonObject o{{QStringLiteral("tag_name"), tag},
                            {QStringLiteral("html_url"), QStringLiteral("https://github.com/sbj-ee/zterminal/releases/tag/") + tag},
                            {QStringLiteral("assets"), assets}};
        const auto r = ReleaseInfo::fromJson(QJsonDocument(o).toJson());
        return r ? *r : ReleaseInfo{};
    }

    // Arch asset selection: exact name for this version and architecture.
    void archAssetSelection()
    {
        const QString arch = archPackageArch();
        QCOMPARE(arch, QSysInfo::currentCpuArchitecture() == QLatin1String("arm64") ? QStringLiteral("aarch64")
                                                                                     : QSysInfo::currentCpuArchitecture());
        const ReleaseInfo r = releaseWithAssets(
            QStringLiteral("v0.10.0"),
            {QStringLiteral("zterminal_0.10.0_amd64.deb"), QStringLiteral("zterminal-0.10.0-Darwin.dmg"),
             QStringLiteral("zterminal-0.10.0-1-") + arch + QStringLiteral(".pkg.tar.zst"), QStringLiteral("SHA256SUMS"),
             QStringLiteral("SHA256SUMS.minisig")});
        QVERIFY(r.archAsset());
        QCOMPARE(r.archAsset()->name, QStringLiteral("zterminal-0.10.0-1-") + arch + QStringLiteral(".pkg.tar.zst"));
        QVERIFY(r.archAsset(QStringLiteral("riscv64")) == std::nullopt);

        setLinuxPackageKindForTests(LinuxPackageKind::Arch);
        QVERIFY(r.packageAsset());
        QCOMPARE(r.packageAsset()->name, r.archAsset()->name);
        QCOMPARE(r.expectedPackageName(), r.archAsset()->name);
        setLinuxPackageKindForTests(LinuxPackageKind::Deb);
        QCOMPARE(r.packageAsset()->name, QStringLiteral("zterminal_0.10.0_amd64.deb"));
        QCOMPARE(r.expectedPackageName(), QStringLiteral("zterminal_0.10.0_amd64.deb"));
        setLinuxPackageKindForTests(LinuxPackageKind::None);
        QCOMPARE(r.packageAsset()->name, QStringLiteral("zterminal_0.10.0_amd64.deb")); // fallback keeps the .deb
        setLinuxPackageKindForTests(std::nullopt);

        // Missing Arch package, and one built for another architecture only.
        const QString other = arch == QLatin1String("aarch64") ? QStringLiteral("x86_64") : QStringLiteral("aarch64");
        const ReleaseInfo noArch = releaseWithAssets(
            QStringLiteral("v0.10.0"),
            {QStringLiteral("zterminal_0.10.0_amd64.deb"), QStringLiteral("zterminal-0.10.0-1-") + other
                                                               + QStringLiteral(".pkg.tar.zst"),
             QStringLiteral("zterminal-0.10.0-2-") + arch + QStringLiteral(".pkg.tar.zst")});
        QVERIFY(!noArch.archAsset()); // pkgrel 2 isn't the released name either
        setLinuxPackageKindForTests(LinuxPackageKind::Arch);
        QVERIFY(!noArch.packageAsset());
        QCOMPARE(noArch.expectedPackageName(), QStringLiteral("zterminal-0.10.0-1-") + arch + QStringLiteral(".pkg.tar.zst"));
        UpdateDialog dlg(noArch, QStringLiteral("0.9.0"));
        QVERIFY(!dlg.installButton()->isEnabled());
        const QString note = dlg.findChild<QLabel *>(QStringLiteral("updateInstallNote"))->text();
        QVERIFY2(note.contains(noArch.expectedPackageName()), qPrintable(note));
        QVERIFY(!note.contains(QStringLiteral(".deb")));

        // Dialog copy on Arch names pacman, not apt.
        UpdateDialog ok(r, QStringLiteral("0.9.0"));
        QVERIFY(ok.installButton()->isEnabled());
        const QString how = ok.findChild<QLabel *>(QStringLiteral("updateInstallNote"))->text();
        QVERIFY2(how.contains(QStringLiteral("pkexec pacman -U")), qPrintable(how));
        QVERIFY(!how.contains(QStringLiteral("apt")));
        setLinuxPackageKindForTests(LinuxPackageKind::Deb);
        UpdateDialog deb(r, QStringLiteral("0.9.0"));
        QVERIFY(deb.findChild<QLabel *>(QStringLiteral("updateInstallNote"))->text().contains(QStringLiteral("pkexec apt install")));
        setLinuxPackageKindForTests(std::nullopt);

        // Prerelease: Arch pkgver can't contain '-', so '-' becomes '.'.
        const ReleaseInfo rc = releaseWithAssets(QStringLiteral("v1.0.0-rc.1"),
                                                 {QStringLiteral("zterminal-1.0.0.rc.1-1-x86_64.pkg.tar.zst")});
        QVERIFY(rc.archAsset(QStringLiteral("x86_64")));
    }

    void archInstallCommandAndFallbacks()
    {
        const QString pkg = QStringLiteral("/tmp/zterminal-install-x/zterminal-0.10.0-1-x86_64.pkg.tar.zst");
        const QStringList want{"/usr/bin/pkexec", "/usr/bin/pacman", "-U", "--noconfirm", pkg};
        QCOMPARE(UpdateManager::installCommand(pkg, LinuxPackageKind::Arch), want);
        QCOMPARE(UpdateManager::installCommand(QStringLiteral("z.pkg.tar.zst"), LinuxPackageKind::Arch).last(),
                 QDir::current().absoluteFilePath(QStringLiteral("z.pkg.tar.zst")));
        // Deb and None keep the apt command, same as the one-argument form.
        const QString deb = QStringLiteral("/tmp/zterminal-install-x/zterminal_0.10.0_amd64.deb");
        QCOMPARE(UpdateManager::installCommand(deb, LinuxPackageKind::Deb), UpdateManager::installCommand(deb));
        QCOMPARE(UpdateManager::installCommand(deb, LinuxPackageKind::None), UpdateManager::installCommand(deb));

        // Only a copy running from /usr/bin/zterminal is replaced in place.
        QVERIFY(UpdateManager::linuxInstallBlocker(LinuxPackageKind::Arch, QStringLiteral("/usr/bin/zterminal"), true, true)
                    .isEmpty());
        const QString local = UpdateManager::linuxInstallBlocker(
            LinuxPackageKind::Arch, QStringLiteral("/home/user/.local/bin/zterminal"), true, true);
        QVERIFY2(local.contains(QStringLiteral("/home/user/.local/bin/zterminal")), qPrintable(local));
        QVERIFY2(local.contains(QStringLiteral("Arch package")), qPrintable(local));
        QVERIFY(!local.contains(QStringLiteral(".deb")));
        QVERIFY(UpdateManager::linuxInstallBlocker(LinuxPackageKind::Deb, QStringLiteral("/usr/local/bin/zterminal"), true, true)
                    .contains(QStringLiteral(".deb")));
        // pkexec or pacman missing.
        for (const auto &flags : {std::pair{false, true}, std::pair{true, false}, std::pair{false, false}}) {
            const QString why = UpdateManager::linuxInstallBlocker(LinuxPackageKind::Arch, QStringLiteral("/usr/bin/zterminal"),
                                                                   flags.first, flags.second);
            QCOMPARE(why, QStringLiteral("pkexec or pacman isn't available, so the package can't be installed from here."));
        }
        QVERIFY(UpdateManager::linuxInstallBlocker(LinuxPackageKind::Deb, QStringLiteral("/usr/bin/zterminal"), false, true)
                    .contains(QStringLiteral("pkexec or apt")));

        // pkexec dismissed (126) / not authorised (127) / pacman failure.
        QCOMPARE(UpdateManager::installerFailureReason(LinuxPackageKind::Arch, 126, false, QString()),
                 QStringLiteral("The password prompt was dismissed, so nothing was installed."));
        QVERIFY(UpdateManager::installerFailureReason(LinuxPackageKind::Arch, 127, false, QString())
                    .contains(QStringLiteral("Not authorised")));
        const QString failed = UpdateManager::installerFailureReason(LinuxPackageKind::Arch, 1, false,
                                                                     QStringLiteral("error: failed to commit transaction"));
        QVERIFY2(failed.startsWith(QStringLiteral("pacman couldn't install the package (exit 1).")), qPrintable(failed));
        QVERIFY(failed.contains(QStringLiteral("failed to commit transaction")));
        QVERIFY(!failed.contains(QStringLiteral("apt")));
        QVERIFY(UpdateManager::installerFailureReason(LinuxPackageKind::Deb, 1, false, QString())
                    .startsWith(QStringLiteral("apt couldn't install the package (exit 1).")));
        QVERIFY(UpdateManager::installerFailureReason(LinuxPackageKind::Deb, 100, false, QString()).contains(QStringLiteral("apt")));
    }

    // Arch download: same minisign + SHA-256 checks, selecting the .pkg.tar.zst
    // line of a SHA256SUMS that lists the .deb, .dmg and Arch package.
    void archDownloadVerifies()
    {
        MockGitHub gh;
        const QString pkgName = QStringLiteral("zterminal-0.10.0-1-") + archPackageArch() + QStringLiteral(".pkg.tar.zst");
        const QByteArray pkgBytes = QByteArray("\x28\xb5\x2f\xfd fake arch package\n").repeated(64);
        auto serve = [&](bool goodSum, bool goodSignature) {
            QJsonObject rel = QJsonDocument::fromJson(fixture(QStringLiteral("release-0.10.0.json"), gh.base())).object();
            QJsonArray assets = rel.value(QStringLiteral("assets")).toArray();
            assets.append(QJsonObject{{QStringLiteral("name"), pkgName},
                                      {QStringLiteral("browser_download_url"), gh.base() + QStringLiteral("/download/v0.10.0/") + pkgName},
                                      {QStringLiteral("size"), pkgBytes.size()}});
            rel.insert(QStringLiteral("assets"), assets);
            gh.routes[QStringLiteral("/latest")].body = QJsonDocument(rel).toJson();
            gh.routes[QStringLiteral("/download/v0.10.0/") + pkgName].body = pkgBytes;
            gh.routes[QStringLiteral("/download/v0.10.0/zterminal_0.10.0_amd64.deb")].body = debBytes;
            const QByteArray sums = sha256Hex(debBytes) + "  zterminal_0.10.0_amd64.deb\n" + sha256Hex(debBytes)
                + "  zterminal-0.10.0-Darwin.dmg\n"
                + (goodSum ? sha256Hex(pkgBytes) : sha256Hex("something else")) + "  " + pkgName.toLatin1() + "\n";
            gh.routes[QStringLiteral("/download/v0.10.0/SHA256SUMS")].body = sums;
            gh.routes[QStringLiteral("/download/v0.10.0/SHA256SUMS.minisig")].body =
                goodSignature ? signKey.sign(sums, kSignedComment) : otherKey.sign(sums, kSignedComment);
        };
        setLinuxPackageKindForTests(LinuxPackageKind::Arch);
        const auto rel = [&]() {
            return *ReleaseInfo::fromJson(gh.routes[QStringLiteral("/latest")].body);
        };

        serve(true, true);
        QTemporaryDir dir;
        UpdateDownloader d;
        QSignalSpy done(&d, &UpdateDownloader::finished);
        d.start(rel(), dir.path());
        QVERIFY(done.wait(5000));
        auto args = done.takeFirst();
        QVERIFY2(args.at(0).toBool(), qPrintable(args.at(2).toString()));
        QCOMPARE(args.at(1).toString(), dir.filePath(pkgName));
        QCOMPARE(d.verifiedSha256().toLatin1(), sha256Hex(pkgBytes));
        QVERIFY(gh.requests.contains(QStringLiteral("/download/v0.10.0/") + pkgName));
        QVERIFY(!gh.requests.contains(QStringLiteral("/download/v0.10.0/zterminal_0.10.0_amd64.deb")));

        // Tampered package: checksum mismatch, deleted.
        serve(false, true);
        QTemporaryDir dir2;
        d.start(rel(), dir2.path());
        QVERIFY(done.wait(5000));
        args = done.takeFirst();
        QVERIFY(!args.at(0).toBool());
        QVERIFY(args.at(2).toString().contains(QStringLiteral("does not match")));
        QVERIFY(!QFile::exists(dir2.filePath(pkgName)));

        // Signed by another key: refused before the package is fetched.
        serve(true, false);
        QTemporaryDir dir3;
        gh.requests.clear();
        d.start(rel(), dir3.path());
        QVERIFY(done.wait(5000));
        args = done.takeFirst();
        QVERIFY(!args.at(0).toBool());
        QVERIFY2(args.at(2).toString().contains(QStringLiteral("signature is not valid")), qPrintable(args.at(2).toString()));
        QVERIFY(!gh.requests.contains(QStringLiteral("/download/v0.10.0/") + pkgName));

        // Release without the Arch package: refused, naming the .pkg.tar.zst.
        gh.routes[QStringLiteral("/latest")].body = fixture(QStringLiteral("release-0.10.0.json"), gh.base());
        QTemporaryDir dir4;
        d.start(rel(), dir4.path());
        QVERIFY(done.wait(5000));
        args = done.takeFirst();
        QVERIFY(!args.at(0).toBool());
        QVERIFY2(args.at(2).toString().contains(QStringLiteral("missing ") + pkgName), qPrintable(args.at(2).toString()));

        // Whole flow on Arch with a stand-in installer that fails like a
        // dismissed prompt: the fallback names pacman, not apt.
        serve(true, true);
        UpdateManager &m = freshManager(gh);
        m.setInstallerForTests(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), QStringLiteral("exit 126")});
        QSignalSpy installed(&m, &UpdateManager::installFinished);
        MainWindow w(parseCommandLine({QStringLiteral("-e"), QStringLiteral("sh"), QStringLiteral("-c"),
                                       QStringLiteral("exec cat")}),
                     {});
        w.show();
        m.checkNow(&w);
        QTRY_VERIFY_WITH_TIMEOUT(findTop<UpdateDialog>("updateDialog"), 5000);
        findTop<UpdateDialog>("updateDialog")->installButton()->click();
        QVERIFY(installed.wait(10000));
        args = installed.takeFirst();
        QVERIFY(!args.at(0).toBool());
        const QString msg = args.at(1).toString();
        QVERIFY2(msg.contains(QStringLiteral("password prompt was dismissed")), qPrintable(msg));
        QVERIFY2(msg.contains(QStringLiteral("sudo pacman -U ")), qPrintable(msg));
        QVERIFY(!msg.contains(QStringLiteral("apt")));
        const QString kept = msg.section(QStringLiteral("The verified package is at:\n"), 1).section(QLatin1Char('\n'), 0, 0);
        QVERIFY2(kept.endsWith(pkgName), qPrintable(kept));
        QVERIFY(QFile::exists(kept));
        QDir(QFileInfo(kept).absolutePath()).removeRecursively();
        closeAllTop();

        // Successful stand-in install of the Arch package.
        m.setInstallerForTests(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), QStringLiteral("test -f \"$0\"")});
        m.setRestartHandlerForTests([]() {});
        m.checkNow(&w);
        QTRY_VERIFY_WITH_TIMEOUT(findTop<UpdateDialog>("updateDialog"), 5000);
        findTop<UpdateDialog>("updateDialog")->installButton()->click();
        QVERIFY(installed.wait(10000));
        args = installed.takeFirst();
        QVERIFY2(args.at(0).toBool(), qPrintable(args.at(1).toString()));
        w.closeTab(0, true);
        closeAllTop();
        m.resetForTests();
        setLinuxPackageKindForTests(std::nullopt);
    }
#endif

    void restartRestoresAllTabs()
    {
        const QStringList a{QStringLiteral("-e"), QStringLiteral("sh"), QStringLiteral("-c"), QStringLiteral("exec cat")};
        const QStringList b{QStringLiteral("-e"), QStringLiteral("sh"), QStringLiteral("-c"),
                            QStringLiteral("exec cat; :")};
        const QStringList c{QStringLiteral("-e"), QStringLiteral("sh"), QStringLiteral("-c"),
                            QStringLiteral("exec cat; : 2")};
        const QList<RestoreWindow> in{{{a, b, c}, 2}, {{b}, 0}};
        MainWindow *first = UpdateManager::openRestored(in);
        QVERIFY(first);
        QCOMPARE(first->tabCount(), 3);
        QCOMPARE(first->tabs()->currentIndex(), 2);
        const QList<RestoreWindow> plan = UpdateManager::restorePlan();
        QCOMPARE(plan.size(), 2);
        int matched = 0;
        for (const RestoreWindow &w : plan) {
            for (const RestoreWindow &e : in) {
                if (w.tabs == e.tabs && w.current == e.current) {
                    ++matched;
                }
            }
        }
        QCOMPARE(matched, 2); // every window, every tab, the current tab
        for (QWidget *w : QApplication::topLevelWidgets()) {
            if (qobject_cast<MainWindow *>(w)) {
                w->deleteLater(); // no close prompt for the live tabs
            }
        }
        QTRY_VERIFY(UpdateManager::restorePlan().isEmpty());
    }

    void oversizedApiResponseIsRejected_data()
    {
        QTest::addColumn<bool>("chunked");
        QTest::newRow("Content-Length") << false;
        QTest::newRow("chunked") << true;
    }

    void oversizedApiResponseIsRejected()
    {
        QFETCH(bool, chunked);
        MockGitHub gh;
        serveRelease(gh);
        MockGitHub::Route &r = gh.routes[QStringLiteral("/latest")];
        // Valid JSON padded past the 2 MiB cap.
        QByteArray body = r.body;
        body.chop(1);
        body += ",\"pad\":\"" + QByteArray(UpdateChecker::kMaxApiBytes + 1024, 'a') + "\"}";
        r.body = body;
        r.chunked = chunked;
        UpdateChecker c;
        c.setApiUrl(QUrl(gh.url(QStringLiteral("/latest"))));
        QSignalSpy done(&c, &UpdateChecker::finished);
        c.check();
        QVERIFY(done.wait(10000));
        const auto res = done.at(0).at(0).value<UpdateChecker::Result>();
        QCOMPARE(res.outcome, UpdateChecker::Outcome::Error);
        QVERIFY2(res.error.contains(QStringLiteral("larger than 2 MiB")), qPrintable(res.error));
    }

    void oversizedDownloadsAreRejected_data()
    {
        QTest::addColumn<bool>("chunked");
        QTest::addColumn<bool>("package");
        QTest::newRow("SHA256SUMS, Content-Length") << false << false;
        QTest::newRow("SHA256SUMS, chunked") << true << false;
    }

    void oversizedDownloadsAreRejected()
    {
        QFETCH(bool, chunked);
        MockGitHub gh;
        serveRelease(gh);
        MockGitHub::Route &sums = gh.routes[QStringLiteral("/download/v0.10.0/SHA256SUMS")];
        sums.body += QByteArray(UpdateDownloader::kMaxSumsBytes, '#');
        sums.chunked = chunked;
        const auto rel = ReleaseInfo::fromJson(fixture(QStringLiteral("release-0.10.0.json"), gh.base()));
        QVERIFY(rel);
        UpdateDownloader d;
        QSignalSpy done(&d, &UpdateDownloader::finished);
        QTemporaryDir dir;
        d.start(*rel, dir.path());
        QVERIFY(done.wait(10000));
        const auto args = done.takeFirst();
        QVERIFY(!args.at(0).toBool());
        QVERIFY2(args.at(1).toString().isEmpty(), qPrintable(args.at(1).toString()));
        QVERIFY2(args.at(2).toString().contains(QStringLiteral("larger than 256 KiB")), qPrintable(args.at(2).toString()));
        QVERIFY2(!QFile::exists(dir.filePath(QStringLiteral("SHA256SUMS"))), "partial SHA256SUMS left behind");
        QVERIFY(!gh.requests.contains(QStringLiteral("/download/v0.10.0/") + platformPackageName()));
    }

};

QTEST_MAIN(TstUpdate)
#include "tst_update.moc"
