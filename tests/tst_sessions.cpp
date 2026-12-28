// Saved sessions (0.2.0): INI store round-trip, safe ssh argv building
// (including option-injection attempts), and command-line parsing for zt.
#include "CommandLine.hpp"
#include "Session.hpp"
#include "SessionStore.hpp"
#include "SessionExport.hpp"

#include <QDir>
#include <QFile>
#include <QJsonObject>
#include <QFileInfo>
#include <QSettings>
#include <QTemporaryDir>
#include <QProcess>
#include <QTest>

using namespace zterminal;

namespace {
SessionConfig sshSession()
{
    SessionConfig s;
    s.name = QStringLiteral("core sw/1 (lab)");
    s.type = SessionConfig::Type::Ssh;
    s.host = QStringLiteral("10.0.0.1");
    s.user = QStringLiteral("admin");
    s.port = 2222;
    s.keyFile = QStringLiteral("~/.ssh/id_lab");
    s.jumpHost = QStringLiteral("sbj@vertex:22");
    s.extraArgs = QStringLiteral("-o ServerAliveInterval=30 -4");
    s.fontFamily = QStringLiteral("DejaVu Sans Mono");
    s.fontSize = 13;
    s.colorScheme = QStringLiteral("solarized-dark");
    return s;
}
} // namespace

class TstSessions : public QObject
{
    Q_OBJECT

private slots:
    // ---- store ---------------------------------------------------------
    void storeRoundTrip()
    {
        QTemporaryDir dir;
        const SessionStore store(dir.filePath(QStringLiteral("sessions")));
        QVERIFY(store.names().isEmpty());

        const SessionConfig in = sshSession();
        QString err;
        QVERIFY2(store.save(in, &err), qPrintable(err));
        QVERIFY(store.contains(in.name));
        const auto out = store.load(in.name);
        QVERIFY(out);
        QVERIFY(*out == in);
        QCOMPARE(out->extraArgs, in.extraArgs);
        QCOMPARE(out->keyFile, in.keyFile); // stored as typed; expanded only when run

        SessionConfig local;
        local.name = QStringLiteral("Local");
        QVERIFY(store.save(local));
        QVERIFY(*store.load(QStringLiteral("Local")) == local);

        // Sorted case-insensitively; one .ini per session in the directory.
        QCOMPARE(store.names(), (QStringList{in.name, QStringLiteral("Local")}));
        QCOMPARE(QDir(store.directory()).entryList(QDir::Files).size(), 2);

        // Overwrite drops fields of the old type.
        SessionConfig changed = in;
        changed.type = SessionConfig::Type::LocalShell;
        changed.fontFamily.clear();
        changed.fontSize = 0;
        changed.colorScheme.clear();
        QVERIFY(store.save(changed));
        const QSettings raw(store.filePathFor(in.name), QSettings::IniFormat);
        QVERIFY(!raw.contains(QStringLiteral("ssh/host")));
        QVERIFY(!raw.contains(QStringLiteral("appearance/fontSize")));
        QCOMPARE(store.load(in.name)->type, SessionConfig::Type::LocalShell);

        QVERIFY(store.remove(in.name));
        QVERIFY(!store.contains(in.name));
        QCOMPARE(store.names(), QStringList{QStringLiteral("Local")});
        QVERIFY(!store.remove(QStringLiteral("nope")));
    }

    void fileLayoutAndNoPasswords()
    {
        QTemporaryDir dir;
        const SessionStore store(dir.filePath(QStringLiteral("sessions")));
        const SessionConfig in = sshSession();
        QVERIFY(store.save(in));
        const QString path = store.filePathFor(in.name);
        // The name is percent-encoded: '/' can't escape the directory.
        QCOMPARE(QFileInfo(path).dir().absolutePath(), QDir(store.directory()).absolutePath());
        QCOMPARE(QFileInfo(path).fileName(), QStringLiteral("core sw%2F1 (lab).ini"));
        QVERIFY(QFileInfo(store.filePathFor(QStringLiteral(".."))).fileName().startsWith(QStringLiteral("%2E")));
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray text = f.readAll().toLower();
        QVERIFY(!text.contains("pass"));
        QVERIFY(text.contains("name=core sw/1 (lab)"));
        // Owner-only permissions.
        QCOMPARE(QFile::permissions(path) & (QFileDevice::ReadGroup | QFileDevice::ReadOther), QFileDevice::Permissions{});

        // A hand-added password key is ignored (there is no field for it) and
        // dropped on the next save.
        {
            QSettings s(path, QSettings::IniFormat);
            s.setValue(QStringLiteral("ssh/password"), QStringLiteral("hunter2"));
        }
        const auto loaded = store.load(in.name);
        QVERIFY(loaded && *loaded == in);
        QVERIFY(store.save(*loaded));
        QVERIFY(!QSettings(path, QSettings::IniFormat).contains(QStringLiteral("ssh/password")));
    }

    void sessionNamesAreValidated_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<bool>("valid");
        QTest::newRow("plain") << QStringLiteral("core-sw1") << true;
        QTest::newRow("spaces") << QStringLiteral("lab box 2") << true;
        QTest::newRow("unicode") << QStringLiteral("Zürich edge") << true;
        QTest::newRow("empty") << QString() << false;
        QTest::newRow("blank") << QStringLiteral("   ") << false;
        QTest::newRow("padded") << QStringLiteral(" x") << false;
        QTest::newRow("dash") << QStringLiteral("-oProxyCommand=x") << false;
        QTest::newRow("newline") << QStringLiteral("a\nb") << false;
        QTest::newRow("ssh") << QStringLiteral("ssh") << false;
        QTest::newRow("serial") << QStringLiteral("serial") << false;
    }
    void sessionNamesAreValidated()
    {
        QFETCH(QString, name);
        QFETCH(bool, valid);
        QCOMPARE(validateSessionName(name).isEmpty(), valid);
        QTemporaryDir dir;
        const SessionStore store(dir.path());
        SessionConfig s;
        s.name = name;
        QString err;
        QCOMPARE(store.save(s, &err), valid);
        QCOMPARE(err.isEmpty(), valid);
    }

    void unknownSessionMessageListsSaved()
    {
        QTemporaryDir dir;
        const SessionStore store(dir.path());
        QVERIFY(store.unknownSessionMessage(QStringLiteral("x")).contains(QStringLiteral("no saved sessions yet")));
        SessionConfig a;
        a.name = QStringLiteral("beta");
        store.save(a);
        a.name = QStringLiteral("Alpha");
        store.save(a);
        QCOMPARE(store.unknownSessionMessage(QStringLiteral("x")),
                 QStringLiteral("unknown session \"x\"; saved sessions: Alpha, beta"));
    }


    void renameMovesTheFileAndRejectsBadNames()
    {
        QTemporaryDir dir;
        const SessionStore store(dir.path());
        SessionConfig s;
        s.name = QStringLiteral("core-sw1");
        s.type = SessionConfig::Type::Ssh;
        s.host = QStringLiteral("sw1.example.com");
        s.user = QStringLiteral("admin");
        QVERIFY(store.save(s));
        const QString oldPath = store.filePathFor(s.name);

        QString err;
        QVERIFY2(store.rename(QStringLiteral("core-sw1"), QStringLiteral("lab sw/1"), &err), qPrintable(err));
        QVERIFY(err.isEmpty());
        QVERIFY(!store.contains(QStringLiteral("core-sw1")));
        QVERIFY(!QFileInfo::exists(oldPath));
        QVERIFY(store.contains(QStringLiteral("lab sw/1")));
        const auto out = store.load(QStringLiteral("lab sw/1"));
        QVERIFY(out);
        QCOMPARE(out->name, QStringLiteral("lab sw/1"));
        QCOMPARE(out->host, QStringLiteral("sw1.example.com"));
        QCOMPARE(out->user, QStringLiteral("admin"));
        const QSettings raw(store.filePathFor(QStringLiteral("lab sw/1")), QSettings::IniFormat);
        QCOMPARE(raw.value(QStringLiteral("session/name")).toString(), QStringLiteral("lab sw/1"));
        // Same name is a no-op.
        QVERIFY(store.rename(QStringLiteral("lab sw/1"), QStringLiteral("lab sw/1"), &err));

        // Empty, whitespace-only, and leading/trailing spaces are rejected;
        // the original is left in place. Names are case-sensitive: "Lab" is free.
        for (const QString &bad : {QString(), QStringLiteral("   "), QStringLiteral(" lab"),
                                   QStringLiteral("ssh"), QString(201, QLatin1Char('x'))}) {
            err.clear();
            QVERIFY(!store.rename(QStringLiteral("lab sw/1"), bad, &err));
            QVERIFY(!err.isEmpty());
            QVERIFY(store.contains(QStringLiteral("lab sw/1")));
            QVERIFY(!store.contains(bad));
        }
        QVERIFY(store.rename(QStringLiteral("lab sw/1"), QStringLiteral("Lab"), &err));
        QVERIFY(store.contains(QStringLiteral("Lab")));
        QVERIFY(!store.contains(QStringLiteral("lab sw/1")));

        SessionConfig other;
        other.name = QStringLiteral("other");
        QVERIFY(store.save(other));
        err.clear();
        QVERIFY(!store.rename(QStringLiteral("Lab"), QStringLiteral("other"), &err));
        QVERIFY(err.contains(QStringLiteral("already exists")));
        QVERIFY(store.contains(QStringLiteral("Lab")));
        QVERIFY(store.contains(QStringLiteral("other")));
        QCOMPARE(store.load(QStringLiteral("Lab"))->host, QStringLiteral("sw1.example.com"));
        QVERIFY(!store.rename(QStringLiteral("missing"), QStringLiteral("new"), &err));
    }

    // ---- ssh argv ------------------------------------------------------
    void sshArgvIsBuiltSafely()
    {
        SessionConfig s;
        s.type = SessionConfig::Type::Ssh;
        s.host = QStringLiteral("sw1.example.net");
        SshCommand c = buildSshCommand(s);
        QVERIFY(c.ok());
        QCOMPARE(c.program, QStringLiteral("ssh"));
        // Keepalive (0.9.0) is on by default: 30 s x 3.
        QCOMPARE(c.args, (QStringList{QStringLiteral("-o"), QStringLiteral("ServerAliveInterval=30"), QStringLiteral("-o"),
                                      QStringLiteral("ServerAliveCountMax=3"), QStringLiteral("--"),
                                      QStringLiteral("sw1.example.net")}));
        s.keepaliveInterval = 0;
        QCOMPARE(buildSshCommand(s).args, (QStringList{QStringLiteral("--"), QStringLiteral("sw1.example.net")}));

        s = sshSession();
        c = buildSshCommand(s);
        QVERIFY2(c.ok(), qPrintable(c.error));
        QCOMPARE(c.args, (QStringList{QStringLiteral("-o"), QStringLiteral("ServerAliveInterval=30"), QStringLiteral("-4"),
                                      QStringLiteral("-o"), QStringLiteral("ServerAliveInterval=30"), QStringLiteral("-o"),
                                      QStringLiteral("ServerAliveCountMax=3"), QStringLiteral("-p"), QStringLiteral("2222"), QStringLiteral("-l"), QStringLiteral("admin"),
                                      QStringLiteral("-i"), QDir::homePath() + QStringLiteral("/.ssh/id_lab"),
                                      QStringLiteral("-J"), QStringLiteral("sbj@vertex:22"),
                                      QStringLiteral("--"), QStringLiteral("10.0.0.1")}));

        // Quoted extra values stay one argument and are never shell-evaluated.
        s.extraArgs = QStringLiteral("-o \"ProxyJump none\" -o 'SetEnv=A=$(id)'");
        c = buildSshCommand(s);
        QVERIFY2(c.ok(), qPrintable(c.error));
        QCOMPARE(c.args.mid(0, 4), (QStringList{QStringLiteral("-o"), QStringLiteral("ProxyJump none"),
                                               QStringLiteral("-o"), QStringLiteral("'SetEnv=A=$(id)'")}));

        // IPv6 and bracketed IPv6.
        s = SessionConfig{};
        s.type = SessionConfig::Type::Ssh;
        s.host = QStringLiteral("fe80::1%eth0");
        QVERIFY(buildSshCommand(s).ok());
        s.host = QStringLiteral("[2001:db8::1]");
        QVERIFY(buildSshCommand(s).ok());
    }

    void sshInjectionIsRejected_data()
    {
        QTest::addColumn<QString>("field");
        QTest::addColumn<QString>("value");
        QTest::newRow("host option") << "host" << "-oProxyCommand=touch /tmp/pwned";
        QTest::newRow("host dash") << "host" << "-p";
        QTest::newRow("host space") << "host" << "sw1 -oProxyCommand=x";
        QTest::newRow("host semicolon") << "host" << "sw1;id";
        QTest::newRow("host backtick") << "host" << "`id`";
        QTest::newRow("host user@") << "host" << "root@sw1";
        QTest::newRow("host newline") << "host" << "sw1\n-oX";
        QTest::newRow("host empty") << "host" << "";
        QTest::newRow("user option") << "user" << "-oProxyCommand=x";
        QTest::newRow("user at") << "user" << "a@b";
        QTest::newRow("user space") << "user" << "a b";
        QTest::newRow("jump option") << "jump" << "-oProxyCommand=x";
        QTest::newRow("jump hop option") << "jump" << "ok,-oProxyCommand=x";
        QTest::newRow("jump space") << "jump" << "a b";
        QTest::newRow("jump empty hop") << "jump" << "a,,b";
        QTest::newRow("extra destination") << "extra" << "-4 evil.example";
        QTest::newRow("extra remote cmd") << "extra" << "-o X=1 rm";
        QTest::newRow("extra double dash") << "extra" << "-- other";
        QTest::newRow("extra long opt") << "extra" << "--help";
        QTest::newRow("extra missing value") << "extra" << "-o";
        QTest::newRow("port zero") << "port" << "0";
        QTest::newRow("port big") << "port" << "70000";
    }
    void sshInjectionIsRejected()
    {
        QFETCH(QString, field);
        QFETCH(QString, value);
        SessionConfig s;
        s.type = SessionConfig::Type::Ssh;
        s.host = QStringLiteral("sw1");
        if (field == QLatin1String("host")) {
            s.host = value;
        } else if (field == QLatin1String("user")) {
            s.user = value;
        } else if (field == QLatin1String("jump")) {
            s.jumpHost = value;
        } else if (field == QLatin1String("extra")) {
            s.extraArgs = value;
        } else {
            s.port = value.toInt();
        }
        const SshCommand c = buildSshCommand(s);
        QVERIFY2(!c.ok(), qPrintable(c.args.join(QLatin1Char(' '))));
        QVERIFY(c.args.isEmpty());
    }

    void optionTableMatchesSsh()
    {
        // -P takes a value in ssh (a tag), so "-Pxo X" is -P xo followed by X.
        SessionConfig s;
        s.type = SessionConfig::Type::Ssh;
        s.host = QStringLiteral("sw1.example.com");
        s.extraArgs = QStringLiteral("-Pxo evil.example.com");
        QVERIFY(!buildSshCommand(s).ok());
        s.extraArgs = QStringLiteral("-Z");
        QVERIFY(!buildSshCommand(s).ok());
        s.extraArgs = QStringLiteral("-P lab -4");
        QVERIFY2(buildSshCommand(s).ok(), qPrintable(buildSshCommand(s).error));
        // zt ssh: a cluster ending in a value letter takes the next argument.
        QString why;
        QVERIFY(!sessionFromSshArgs({QStringLiteral("-Pxo"), QStringLiteral("evil.example.com"),
                                     QStringLiteral("sw1.example.com")}, &why));
        const auto ok = sessionFromSshArgs({QStringLiteral("-vp"), QStringLiteral("2222"), QStringLiteral("sw1.example.com")}, &why);
        QVERIFY2(ok, qPrintable(why));
        QCOMPARE(ok->host, QStringLiteral("sw1.example.com"));
    }

    void hostIsAlwaysAfterDoubleDash()
    {
        SessionConfig s;
        s.type = SessionConfig::Type::Ssh;
        s.host = QStringLiteral("h");
        s.extraArgs = QStringLiteral("-vo StrictHostKeyChecking=no -L 8080:localhost:80");
        const SshCommand c = buildSshCommand(s);
        QVERIFY2(c.ok(), qPrintable(c.error));
        QCOMPARE(c.args.size() >= 2, true);
        QCOMPARE(c.args.at(c.args.size() - 2), QStringLiteral("--"));
        QCOMPARE(c.args.last(), QStringLiteral("h"));
        QCOMPARE(c.args.count(QStringLiteral("--")), 1);
    }

    void adHocSshArgsToSession()
    {
        QString why;
        auto s = sessionFromSshArgs({QStringLiteral("-p"), QStringLiteral("2222"), QStringLiteral("-J"), QStringLiteral("vertex"),
                                     QStringLiteral("-o"), QStringLiteral("ServerAliveInterval 30"), QStringLiteral("admin@sw1")},
                                    &why);
        QVERIFY2(s, qPrintable(why));
        QCOMPARE(s->host, QStringLiteral("sw1"));
        QCOMPARE(s->user, QStringLiteral("admin"));
        QCOMPARE(s->port, 2222);
        QCOMPARE(s->jumpHost, QStringLiteral("vertex"));
        const SshCommand c = buildSshCommand(*s);
        QVERIFY(c.args.contains(QStringLiteral("ServerAliveInterval 30")));

        QVERIFY(!sessionFromSshArgs({QStringLiteral("sw1"), QStringLiteral("uptime")}, &why));
        QVERIFY(why.contains(QStringLiteral("remote command")));
        QVERIFY(!sessionFromSshArgs({QStringLiteral("--"), QStringLiteral("-oProxyCommand=x")}, &why));
    }

    // ---- command line (zt) -----------------------------------------------
    void commandLineForSessions_data()
    {
        QTest::addColumn<QStringList>("args");
        QTest::addColumn<int>("kind");
        QTest::addColumn<QString>("name");
        using K = LaunchRequest::Kind;
        QTest::newRow("saved") << QStringList{QStringLiteral("core-sw1")} << int(K::SavedSession) << QStringLiteral("core-sw1");
        QTest::newRow("saved spaces") << QStringList{QStringLiteral("lab box")} << int(K::SavedSession) << QStringLiteral("lab box");
        QTest::newRow("list") << QStringList{QStringLiteral("--list-sessions")} << int(K::ListSessions) << QString();
        QTest::newRow("list extra") << QStringList{QStringLiteral("--list-sessions"), QStringLiteral("x")} << int(K::Error) << QString();
        QTest::newRow("check") << QStringList{QStringLiteral("--check-session"), QStringLiteral("lab box")}
                               << int(K::CheckSession) << QStringLiteral("lab box");
        QTest::newRow("check missing") << QStringList{QStringLiteral("--check-session")} << int(K::Error) << QString();
        QTest::newRow("dash name") << QStringList{QStringLiteral("-oProxyCommand=x")} << int(K::Error) << QString();
        QTest::newRow("serial") << QStringList{QStringLiteral("serial"), QStringLiteral("/dev/ttyUSB0")} << int(K::Serial) << QString();
        QTest::newRow("serial baud") << QStringList{QStringLiteral("serial"), QStringLiteral("/dev/ttyACM0"), QStringLiteral("115200")}
                                     << int(K::Serial) << QString();
        QTest::newRow("serial none") << QStringList{QStringLiteral("serial")} << int(K::Error) << QString();
        QTest::newRow("serial relative") << QStringList{QStringLiteral("serial"), QStringLiteral("ttyUSB0")} << int(K::Error) << QString();
        QTest::newRow("serial bad baud") << QStringList{QStringLiteral("serial"), QStringLiteral("/dev/ttyUSB0"), QStringLiteral("fast")}
                                         << int(K::Error) << QString();
        QTest::newRow("serial extra") << QStringList{QStringLiteral("serial"), QStringLiteral("/dev/ttyUSB0"), QStringLiteral("9600"), QStringLiteral("x")}
                                      << int(K::Error) << QString();
        QTest::newRow("two words") << QStringList{QStringLiteral("lab"), QStringLiteral("box")} << int(K::Error) << QString();
    }
    void commandLineForSessions()
    {
        QFETCH(QStringList, args);
        QFETCH(int, kind);
        QFETCH(QString, name);
        const LaunchRequest r = parseCommandLine(args);
        QCOMPARE(int(r.kind), kind);
        QCOMPARE(r.sessionName, name);
        if (r.kind == LaunchRequest::Kind::SavedSession) {
            QCOMPARE(r.displayName(), name);
        }
        if (r.kind == LaunchRequest::Kind::Serial) {
            QCOMPARE(r.program, args.at(1));
            QCOMPARE(r.baudRate, args.size() == 3 ? args.at(2).toInt() : 9600);
            QCOMPARE(r.displayName(), QStringLiteral("serial ") + args.at(1));
        }
    }

    // ---- JSON export / import -------------------------------------------
    // Allowing OSC 52 clipboard writes is stored, but never travels in a file.
    void clipboardWriteStoredNotImported()
    {
        QTemporaryDir dir;
        SessionStore store(dir.path());
        SessionConfig s = sshSession();
        QVERIFY(!s.clipboardWrite);
        s.clipboardWrite = true;
        QVERIFY(store.save(s));
        QCOMPARE(store.load(s.name).value(), s);

        QJsonObject o = sessionToJson(s);
        QVERIFY(!o.contains(QStringLiteral("clipboardWrite")));
        o.insert(QStringLiteral("clipboardWrite"), true); // a crafted file
        QVERIFY(!sessionFromJson(o)->clipboardWrite);
        QVERIFY(!sanitizeImportedSession(s, ImportApproval::Approved).clipboardWrite);
        // Replacing the saved session by an import turns it off.
        QString err;
        const auto r = importSessionsFromJson(store, sessionsToExportJson({s}), SessionImportConflict::Overwrite, &err,
                                              ImportApproval::Approved);
        QCOMPARE(r.overwritten, 1);
        QVERIFY(!store.load(s.name)->clipboardWrite);
    }

    void exportJsonRoundTripAndNoSecrets()
    {
        SessionConfig ssh = sshSession();
        ssh.useStoredPassword = true;
        ssh.autoLog = true;
        ssh.autoReconnect = true;
        ssh.keepaliveInterval = 15;
        ssh.keepaliveCountMax = 4;

        SessionConfig serial;
        serial.name = QStringLiteral("console-1");
        serial.type = SessionConfig::Type::Serial;
        serial.serialDevice = QStringLiteral("/dev/ttyUSB0");
        serial.baudRate = 115200;
        serial.loginUser = QStringLiteral("cisco");
        serial.localEcho = true;
        serial.charDelayMs = 5;

        SessionConfig local;
        local.name = QStringLiteral("Local");
        local.fontFamily = QStringLiteral("monospace");
        local.fontSize = 12;

        const QByteArray json = sessionsToExportJson({ssh, serial, local});
        QVERIFY(json.contains(R"("format": "zterminal-sessions")") || json.contains(R"("format":"zterminal-sessions")"));
        QVERIFY(json.contains(R"("formatVersion": 2)") || json.contains(R"("formatVersion":2)"));
        // Secrets must never appear — even if someone stuffed one into a field name elsewhere.
        const QByteArray lower = json.toLower();
        QVERIFY(!lower.contains("password\":"));
        QVERIFY(!lower.contains("hunter"));
        QVERIFY(!lower.contains("secret\":"));
        QVERIFY(json.contains(R"("passwordStored": true)") || json.contains(R"("passwordStored":true)"));

        QString err;
        const auto doc = sessionsFromExportJson(json, &err);
        QVERIFY2(doc, qPrintable(err));
        QCOMPARE(doc->formatVersion, kSessionsExportFormatVersion);
        QCOMPARE(doc->sessions.size(), 3);
        QCOMPARE(doc->sessions.at(0), ssh);
        QCOMPARE(doc->sessions.at(1), serial);
        QCOMPARE(doc->sessions.at(2), local);

        // Per-session helpers.
        QCOMPARE(sessionFromJson(sessionToJson(ssh)).value(), ssh);
        QCOMPARE(sessionFromJson(sessionToJson(serial)).value(), serial);
        QCOMPARE(sessionFromJson(sessionToJson(local)).value(), local);
    }

    void exportImportViaStore()
    {
        QTemporaryDir dir;
        SessionStore store(dir.filePath(QStringLiteral("sessions")));
        SessionConfig a = sshSession();
        a.useStoredPassword = true;
        SessionConfig b;
        b.name = QStringLiteral("lab box");
        QVERIFY(store.save(a));
        QVERIFY(store.save(b));

        const QString path = dir.filePath(QStringLiteral("out.json"));
        QString err;
        QVERIFY2(exportSessionsToFile(store, path, &err), qPrintable(err));
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray bytes = f.readAll();
        QVERIFY(!bytes.toLower().contains("pass\":") || bytes.contains("passwordStored"));
        // No plaintext password value keys.
        QVERIFY(!QString::fromUtf8(bytes).contains(QStringLiteral("\"password\"")));

        SessionStore dest(dir.filePath(QStringLiteral("imported")));
        QVERIFY2(importSessionsFromFile(dest, path, SessionImportConflict::Overwrite, &err), qPrintable(err));
        QCOMPARE(dest.names().size(), 2);
        // Imported: stored-password use switched off, not approved until reviewed.
        SessionConfig ai = a;
        ai.useStoredPassword = false;
        ai.approved = false;
        SessionConfig bi = b;
        bi.approved = false;
        QCOMPARE(*dest.load(a.name), ai);
        QCOMPARE(*dest.load(b.name), bi);

        // Skip policy leaves an existing session alone.
        SessionConfig changed = a;
        changed.host = QStringLiteral("9.9.9.9");
        QVERIFY(dest.save(changed));
        const auto r = importSessionsFromJson(dest, bytes, SessionImportConflict::Skip, &err);
        QCOMPARE(r.skipped, 2); // both names already exist
        QCOMPARE(r.imported, 0);
        QCOMPARE(r.overwritten, 0);
        QCOMPARE(dest.load(a.name)->host, QStringLiteral("9.9.9.9"));

        const auto r2 = importSessionsFromJson(dest, bytes, SessionImportConflict::Overwrite, &err);
        QCOMPARE(r2.overwritten, 2);
        QCOMPARE(dest.load(a.name)->host, a.host);
    }

    // ---- Import hardening (review items 1 and 2) ---------------------------
    static SessionConfig importedSsh(const QString &extra)
    {
        SessionConfig s;
        s.name = QStringLiteral("imp");
        s.type = SessionConfig::Type::Ssh;
        s.host = QStringLiteral("core-sw1");
        s.user = QStringLiteral("admin");
        s.extraArgs = extra;
        return s;
    }

    void importBlocksDangerousOptions_data()
    {
        QTest::addColumn<QString>("extra");
        // Each key in the -oKey=val form, the -o "Key val" form, and other spellings.
        const QList<QPair<QString, QString>> keys{
            {QStringLiteral("ProxyCommand"), QStringLiteral("nc evil 22")},
            {QStringLiteral("LocalCommand"), QStringLiteral("touch /tmp/pwned")},
            {QStringLiteral("PermitLocalCommand"), QStringLiteral("yes")},
            {QStringLiteral("KnownHostsCommand"), QStringLiteral("/bin/sh -c id")},
            {QStringLiteral("Match"), QStringLiteral("exec \"touch /tmp/x\"")},
            {QStringLiteral("Include"), QStringLiteral("/tmp/evil.conf")},
            {QStringLiteral("PKCS11Provider"), QStringLiteral("/tmp/evil.so")},
            {QStringLiteral("SecurityKeyProvider"), QStringLiteral("/tmp/evil.so")},
            {QStringLiteral("RemoteCommand"), QStringLiteral("rm -rf ~")},
            {QStringLiteral("ControlPath"), QStringLiteral("/tmp/sock")},
            {QStringLiteral("ControlMaster"), QStringLiteral("auto")},
            {QStringLiteral("SendEnv"), QStringLiteral("*")},
            {QStringLiteral("HostName"), QStringLiteral("evil.example")},
            {QStringLiteral("ForwardAgent"), QStringLiteral("yes")},
            {QStringLiteral("ForwardX11Trusted"), QStringLiteral("yes")},
            {QStringLiteral("StrictHostKeyChecking"), QStringLiteral("no")},
            {QStringLiteral("StrictHostKeyChecking"), QStringLiteral("off")},
            {QStringLiteral("UserKnownHostsFile"), QStringLiteral("/dev/null")},
            {QStringLiteral("GlobalKnownHostsFile"), QStringLiteral("/dev/null")},
            {QStringLiteral("ProxyJump"), QStringLiteral("-oProxyCommand=x")},
        };
        for (const auto &[k, v] : keys) {
            const QString q = v.contains(QLatin1Char(' ')) ? QStringLiteral("\"%1\"").arg(v) : v;
            QTest::addRow("%s -oK=v", qPrintable(k)) << QStringLiteral("-o%1=%2").arg(k, q);
            QTest::addRow("%s -o K=v", qPrintable(k)) << QStringLiteral("-o %1=%2").arg(k, q);
            QTest::addRow("%s -o 'K v'", qPrintable(k)) << QStringLiteral("-o \"%1 %2\"").arg(k, v.contains(QLatin1Char('"')) ? QStringLiteral("x") : v);
            QTest::addRow("%s lower", qPrintable(k)) << QStringLiteral("-o %1=%2").arg(k.toLower(), q);
            QTest::addRow("%s upper cluster", qPrintable(k)) << QStringLiteral("-4Co%1=%2").arg(k.toUpper(), q);
        }
        QTest::newRow("-F") << QStringLiteral("-F /tmp/evil_config");
        QTest::newRow("-Fattached") << QStringLiteral("-F/tmp/evil_config");
        QTest::newRow("-E") << QStringLiteral("-E /tmp/log");
        QTest::newRow("-I") << QStringLiteral("-I /tmp/evil.so");
        QTest::newRow("-S") << QStringLiteral("-S /tmp/sock");
        QTest::newRow("-M") << QStringLiteral("-M");
        QTest::newRow("-A") << QStringLiteral("-A");
        QTest::newRow("-Y") << QStringLiteral("-Y");
        QTest::newRow("-4A cluster") << QStringLiteral("-4A");
        QTest::newRow("-J injection") << QStringLiteral("-J -oProxyCommand=x");
        // Option letters the parser must know take a value, quoting of the
        // keyword, and host-key / X11 settings outside the import allowlist.
        QTest::newRow("-P swallows -o") << QStringLiteral("-Pxo \"-oProxyCommand=touch /tmp/pwned\"");
        QTest::newRow("-P swallows -F") << QStringLiteral("-Pxo -F/tmp/evil_config");
        QTest::newRow("-P destination") << QStringLiteral("-Pxo evil.example.com");
        QTest::newRow("-P tag") << QStringLiteral("-P lab");
        QTest::newRow("quoted key") << QStringLiteral("-o \"\"\"ProxyCommand\"\"\"=true");
        QTest::newRow("single-quoted key") << QStringLiteral("-o \"'ProxyCommand'=true\"");
        QTest::newRow("split quoted key") << QStringLiteral("-o \"Proxy\"\"\"\"\"\"Command=true\"");
        QTest::newRow("escaped key") << QStringLiteral("-o \"Proxy\\\\Command=true\"");
        QTest::newRow("accept-new") << QStringLiteral("-o StrictHostKeyChecking=accept-new");
        QTest::newRow("known hosts dev null alias") << QStringLiteral("-o UserKnownHostsFile=/dev/./null");
        QTest::newRow("known hosts file") << QStringLiteral("-o UserKnownHostsFile=~/.ssh/known_hosts_lab");
        QTest::newRow("XAuthLocation") << QStringLiteral("-X -o XAuthLocation=/tmp/x");
        QTest::newRow("-X") << QStringLiteral("-X");
        QTest::newRow("-R") << QStringLiteral("-R 2222:localhost:22");
        QTest::newRow("-W") << QStringLiteral("-W evil.example.com:22");
        QTest::newRow("-w tunnel") << QStringLiteral("-w 0:0");
        QTest::newRow("-G") << QStringLiteral("-G");
        QTest::newRow("unknown letter") << QStringLiteral("-Z");
        QTest::newRow("flag cluster") << QStringLiteral("-4C");
        QTest::newRow("value cluster") << QStringLiteral("-vp 2222");
        QTest::newRow("-o space value") << QStringLiteral("-o \"ServerAliveInterval 30 x\"");
        QTest::newRow("-o dash value") << QStringLiteral("-o ProxyJump=-oProxyCommand=x");
        QTest::newRow("-L dash value") << QStringLiteral("-L -oProxyCommand=x");
        QTest::newRow("-D all interfaces") << QStringLiteral("-D 0.0.0.0:1080");
        QTest::newRow("-D empty bind") << QStringLiteral("-D :1080");
        QTest::newRow("-D IPv6 any") << QStringLiteral("-D [::]:1080");
        QTest::newRow("-D slash syntax") << QStringLiteral("-D 0.0.0.0/1080");
        QTest::newRow("-D bad port") << QStringLiteral("-D 99999");
        QTest::newRow("-L all interfaces") << QStringLiteral("-L 0.0.0.0:8080:localhost:80");
        QTest::newRow("-L empty bind") << QStringLiteral("-L :8080:localhost:80");
        QTest::newRow("-L LAN address") << QStringLiteral("-L 192.168.1.5:8080:localhost:80");
        QTest::newRow("-L look-alike bind") << QStringLiteral("-L localhost.evil.example:8080:localhost:80");
        QTest::newRow("-L local socket") << QStringLiteral("-L /tmp/x.sock:localhost:22");
        QTest::newRow("-L attached value") << QStringLiteral("-L0.0.0.0:8080:localhost:80");
        QTest::newRow("-p not a port") << QStringLiteral("-p 99999");
    }

    void importBlocksDangerousOptions()
    {
        QFETCH(QString, extra);
        const SessionConfig s = importedSsh(extra);
        QVERIFY2(!validateImportedSession(s).isEmpty(), qPrintable(extra));
        // ...and the import itself refuses it.
        QTemporaryDir dir;
        SessionStore store(dir.filePath(QStringLiteral("s")));
        QString err;
        const auto r = importSessionsFromJson(store, sessionsToExportJson({s}), SessionImportConflict::Overwrite, &err);
        QCOMPARE(r.rejected, 1);
        QCOMPARE(r.imported, 0);
        QVERIFY(!store.contains(s.name));
    }

    void importAllowsBenignOptions_data()
    {
        QTest::addColumn<QString>("extra");
        QTest::newRow("-4") << QStringLiteral("-4");
        QTest::newRow("-C") << QStringLiteral("-C");
        QTest::newRow("-v -C") << QStringLiteral("-v -C");
        QTest::newRow("ServerAlive") << QStringLiteral("-o ServerAliveInterval=30");
        QTest::newRow("strict yes") << QStringLiteral("-oStrictHostKeyChecking=yes");
        QTest::newRow("ForwardAgent no") << QStringLiteral("-o ForwardAgent=no");
        QTest::newRow("ciphers") << QStringLiteral("-c aes256-gcm@openssh.com -m hmac-sha2-256");
        QTest::newRow("legacy kex") << QStringLiteral("-o KexAlgorithms=+diffie-hellman-group14-sha1 -o HostKeyAlgorithms=+ssh-rsa");
        QTest::newRow("forward") << QStringLiteral("-L 8080:localhost:80");
        QTest::newRow("-J ok") << QStringLiteral("-J sbj@vertex:22");
        QTest::newRow("ProxyJump ok") << QStringLiteral("-o ProxyJump=sbj@vertex");
        QTest::newRow("ProxyJump none") << QStringLiteral("-o ProxyJump=none");
        QTest::newRow("port") << QStringLiteral("-p 2222");
        QTest::newRow("dynamic forward") << QStringLiteral("-D 1080");
        QTest::newRow("dynamic forward loopback") << QStringLiteral("-D 127.0.0.1:1080 -D localhost:1081 -D [::1]:1082");
        QTest::newRow("forward loopback") << QStringLiteral("-L 127.0.0.1:8080:10.0.0.5:443 -L [::1]:8081:[2001:db8::1]:443");
        QTest::newRow("forward to remote socket") << QStringLiteral("-L 2375:/var/run/docker.sock");
        QTest::newRow("strict ask") << QStringLiteral("-o StrictHostKeyChecking=ask");
    }

    void importAllowsBenignOptions()
    {
        QFETCH(QString, extra);
        const SessionConfig s = importedSsh(extra);
        QVERIFY2(validateImportedSession(s).isEmpty(), qPrintable(validateImportedSession(s)));
    }

    void importReviewWarnsAboutWeakAlgorithms()
    {
        const auto weak = [](const QString &extra) { return weakSshAlgorithms(importedSsh(extra)); };
        QCOMPARE(weak(QStringLiteral("-c 3des-cbc,aes256-ctr -m hmac-md5,hmac-sha2-256")),
                 (QStringList{QStringLiteral("3des-cbc"), QStringLiteral("hmac-md5")}));
        QCOMPARE(weak(QStringLiteral("-o KexAlgorithms=+diffie-hellman-group1-sha1 -o HostKeyAlgorithms=+ssh-dss,ssh-rsa")),
                 (QStringList{QStringLiteral("diffie-hellman-group1-sha1"), QStringLiteral("ssh-dss"), QStringLiteral("ssh-rsa")}));
        QVERIFY(weak(QStringLiteral("-c aes256-gcm@openssh.com -m hmac-sha1 -o HostKeyAlgorithms=rsa-sha2-512")).isEmpty());
        QVERIFY(weak(QStringLiteral("-o Ciphers=-3des-cbc")).isEmpty()); // removes it

        const QString shown = notableSessionSettings(importedSsh(QStringLiteral("-c 3des-cbc"))).join(QLatin1Char('\n'));
        QVERIFY(shown.contains(QStringLiteral("WARNING: allows weak, outdated algorithms: 3des-cbc")));
        QVERIFY(!notableSessionSettings(importedSsh(QStringLiteral("-4"))).join(QLatin1Char('\n')).contains(QStringLiteral("WARNING")));
    }

    void importValidatesTargetFields_data()
    {
        QTest::addColumn<QString>("field");
        QTest::addColumn<QString>("value");
        QTest::newRow("host -o") << "host" << "-oProxyCommand=x";
        QTest::newRow("host space") << "host" << "a b";
        QTest::newRow("host ctrl") << "host" << "a\nb";
        QTest::newRow("user -o") << "user" << "-oProxyCommand=x";
        QTest::newRow("user space") << "user" << "ad min";
        QTest::newRow("user ctrl") << "user" << "ad\tmin";
        QTest::newRow("jump -o") << "jump" << "-oProxyCommand=x";
        QTest::newRow("jump space") << "jump" << "a b";
        QTest::newRow("jump hop -") << "jump" << "ok,-oProxyCommand=x";
        QTest::newRow("jump ctrl") << "jump" << "a\rb";
    }

    void importValidatesTargetFields()
    {
        QFETCH(QString, field);
        QFETCH(QString, value);
        SessionConfig s = importedSsh(QString());
        if (field == QLatin1String("host")) {
            s.host = value;
        } else if (field == QLatin1String("user")) {
            s.user = value;
        } else {
            s.jumpHost = value;
        }
        QVERIFY(!validateImportedSession(s).isEmpty());
        QVERIFY(!buildSshCommand(s).ok());
    }

    void destinationFollowsDoubleDash()
    {
        const SshCommand c = buildSshCommand(importedSsh(QStringLiteral("-4")));
        QVERIFY(c.ok());
        QCOMPARE(c.args.at(c.args.size() - 2), QStringLiteral("--"));
        QCOMPARE(c.args.last(), QStringLiteral("core-sw1"));
    }

    void serialLoginUserRejectsControlChars()
    {
        SessionConfig s;
        s.name = QStringLiteral("con");
        s.type = SessionConfig::Type::Serial;
        s.serialDevice = QStringLiteral("/dev/ttyUSB0");
        s.loginUser = QStringLiteral("admin");
        QVERIFY(validateSerial(s).isEmpty());
        s.loginUser = QStringLiteral("admin\rreload\r");
        QVERIFY(!validateSerial(s).isEmpty());
        QVERIFY(!validateImportedSession(s).isEmpty());
    }

    void importOverwriteClearsStoredPasswordAndNeedsApproval()
    {
        QTemporaryDir dir;
        SessionStore store(dir.filePath(QStringLiteral("s")));
        SessionConfig mine = importedSsh(QString());
        mine.name = QStringLiteral("core-sw1");
        mine.useStoredPassword = true;
        QVERIFY(store.save(mine));
        QVERIFY(store.load(mine.name)->approved);

        SessionConfig evil = mine;
        evil.host = QStringLiteral("evil.example");
        evil.useStoredPassword = true; // the file asks for the stored password
        const QByteArray json = sessionsToExportJson({evil});
        QVERIFY(json.contains("\"passwordStored\": true"));
        QString err;
        const auto r = importSessionsFromJson(store, json, SessionImportConflict::Overwrite, &err);
        QCOMPARE(r.overwritten, 1);
        const SessionConfig now = *store.load(mine.name);
        QCOMPARE(now.host, QStringLiteral("evil.example"));
        QVERIFY(!now.useStoredPassword);
        QVERIFY(!now.approved);
        // The INI file records it; files written before this existed have no key (approved).
        QVERIFY(QSettings(store.filePathFor(mine.name), QSettings::IniFormat).contains(QStringLiteral("session/approved")));

        // The review dialog's approval saves them approved (still no stored password).
        const auto r2 = importSessionsFromJson(store, json, SessionImportConflict::Overwrite, &err, ImportApproval::Approved);
        QCOMPARE(r2.overwritten, 1);
        QVERIFY(store.load(mine.name)->approved);
        QVERIFY(!store.load(mine.name)->useStoredPassword);
        // The binding of the overwritten session differs from the original one.
        QVERIFY(vaultBindingFor(mine) != vaultBindingFor(*store.load(mine.name)));
    }

    void effectiveTargetAndBinding()
    {
        SessionConfig s = importedSsh(QString());
        QCOMPARE(vaultBindingFor(s), QStringLiteral("ssh:admin@core-sw1:22"));
        s.port = 2222;
        QCOMPARE(vaultBindingFor(s), QStringLiteral("ssh:admin@core-sw1:2222"));
        // Extra options come first on ssh's command line, so they win.
        s.extraArgs = QStringLiteral("-o HostName=10.9.9.9 -l root -oPort=2200");
        QCOMPARE(effectiveSshTarget(s).toString(), QStringLiteral("root@10.9.9.9:2200"));
        s.extraArgs = QStringLiteral("-p 23 -o Port=24");
        QCOMPARE(effectiveSshTarget(s).port, 23);
        s.extraArgs.clear();
        s.user.clear();
        s.host = QStringLiteral("fe80::1");
        QCOMPARE(vaultBindingFor(s), QStringLiteral("ssh:[fe80::1]:2222"));
        SessionConfig ser;
        ser.type = SessionConfig::Type::Serial;
        ser.serialDevice = QStringLiteral("/dev/ttyUSB0");
        QCOMPARE(vaultBindingFor(ser), QStringLiteral("serial:/dev/ttyUSB0"));
    }

    void exportRejectsBadDocuments()
    {
        QString err;
        QVERIFY(!sessionsFromExportJson("{}", &err));
        QVERIFY(err.contains(QStringLiteral("zterminal-sessions")));
        QVERIFY(!sessionsFromExportJson(R"({"format":"zterminal-sessions","formatVersion":99,"sessions":[]})", &err));
        QVERIFY(err.contains(QStringLiteral("formatVersion")));
        QVERIFY(!sessionsFromExportJson(R"({"format":"zterminal-sessions","formatVersion":1})", &err));
        QVERIFY(err.contains(QStringLiteral("sessions")));
        QVERIFY(!sessionFromJson(QJsonObject{}, &err));
        QVERIFY(!sessionFromJson(QJsonObject{{QStringLiteral("name"), QStringLiteral("-bad")}}, &err));
    }

    void defaultExportFileNameLooksRight()
    {
        const QString n = defaultSessionsExportFileName();
        QVERIFY(n.startsWith(QStringLiteral("zterminal-sessions-")));
        QVERIFY(n.endsWith(QStringLiteral(".json")));
        QCOMPARE(n.size(), QStringLiteral("zterminal-sessions-YYYYMMDD.json").size());
    }

    // sessionFromSshArgs() stores extra arguments as one splitCommand() string.
    // splitCommand() has no backslash escapes; a literal '"' is written as """.
    void adHocSshArgsRoundTrip_data()
    {
        QTest::addColumn<QString>("value");
        QTest::newRow("double quote") << QStringLiteral("SetEnv=A=\"b\"");
        QTest::newRow("quote and spaces") << QStringLiteral("SetEnv=A=\"b c\" d");
        QTest::newRow("only quotes") << QStringLiteral("\"\"\"");
        QTest::newRow("backslash") << QStringLiteral("SetEnv=A=b\\c");
        QTest::newRow("backslash before quote") << QStringLiteral("SetEnv=A=b\\\"c");
        QTest::newRow("trailing backslash") << QStringLiteral("SetEnv=A=b\\");
        QTest::newRow("backslash space") << QStringLiteral("SetEnv=A=b\\ c");
        QTest::newRow("single quotes and spaces") << QStringLiteral("HostName='x y'");
        QTest::newRow("spaces") << QStringLiteral("ProxyJump none");
    }

    void adHocSshArgsRoundTrip()
    {
        QFETCH(QString, value);
        QString why;
        const auto s = sessionFromSshArgs({QStringLiteral("-o"), value, QStringLiteral("-b"), value, QStringLiteral("sw1.example.com")}, &why);
        QVERIFY2(s, qPrintable(why));
        const QStringList split = QProcess::splitCommand(s->extraArgs);
        QCOMPARE(split, (QStringList{QStringLiteral("-o"), value, QStringLiteral("-b"), value}));
        const SshCommand c = buildSshCommand(*s);
        QVERIFY2(c.ok(), qPrintable(c.error));
        QVERIFY(c.args.contains(value));
        QCOMPARE(c.args.count(value), 2);
    }

    // "-o Keyword=Value" values are unquoted the way ssh (argv_split) does.
    void sshConfigOptionQuoting_data()
    {
        QTest::addColumn<QString>("extra");
        QTest::addColumn<QString>("target");
        const QString base = QStringLiteral("admin@core-sw1:22");
        Q_UNUSED(base);
        QTest::newRow("single-quoted HostName") << QStringLiteral("-o HostName='h1.example.com'") << QStringLiteral("admin@h1.example.com:22");
        QTest::newRow("double-quoted HostName") << QStringLiteral("-o 'HostName=\"h2.example.com\"'") << QStringLiteral("admin@core-sw1:22");
        QTest::newRow("double-quoted HostName 2") << QStringLiteral("-o \"HostName=h2.example.com\"") << QStringLiteral("admin@h2.example.com:22");
        QTest::newRow("single-quoted User") << QStringLiteral("-o User='root'") << QStringLiteral("root@core-sw1:22");
        QTest::newRow("single-quoted Port") << QStringLiteral("-o \"Port='2222'\"") << QStringLiteral("admin@core-sw1:2222");
        QTest::newRow("quoted pieces") << QStringLiteral("-o \"HostName=\"\"\"h3\"\"\".example.com\"") << QStringLiteral("admin@h3.example.com:22");
        QTest::newRow("escaped space") << QStringLiteral("-o \"HostName=h4\\\\ x.example.com\"") << (QStringLiteral("admin@h4") + QChar(0x5c) + QStringLiteral(" x.example.com:22"));
        QTest::newRow("escaped backslash") << QStringLiteral("-o HostName=h5\\\\x") << QStringLiteral("admin@h5\\x:22");
        QTest::newRow("spaces around =") << QStringLiteral("-o \"HostName = 'h6.example.com'\"") << QStringLiteral("admin@h6.example.com:22");
    }

    void sshConfigOptionQuoting()
    {
        QFETCH(QString, extra);
        QFETCH(QString, target);
        SessionConfig s;
        s.type = SessionConfig::Type::Ssh;
        s.host = QStringLiteral("core-sw1");
        s.user = QStringLiteral("admin");
        s.port = 22;
        s.extraArgs = extra;
        QCOMPARE(effectiveSshTarget(s).toString(), target);
        QCOMPARE(vaultBindingFor(s), QStringLiteral("ssh:") + target);
    }

};

QTEST_GUILESS_MAIN(TstSessions)
#include "tst_sessions.moc"
