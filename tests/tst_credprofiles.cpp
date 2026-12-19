// Shared Credential Profiles: vault CRUD & lock/unlock persistence, reconcile
// exemption, session INI mutual exclusion, password rotation, default username
// fallback/precedence, host/folder scope enforcement, jump-host isolation,
// missing-profile fallback, import/export scrubbing, and UI dialogs.
#include "AskpassServer.hpp"
#include "CredentialProfile.hpp"
#include "CredentialProfilesDialog.hpp"
#include "MainWindow.hpp"
#include "Pty.hpp"
#include "SecureBuffer.hpp"
#include "SessionDialog.hpp"
#include "SessionExport.hpp"
#include "SessionStore.hpp"
#include "SessionWidget.hpp"
#include "Terminal.hpp"
#include "Vault.hpp"
#include "VaultBindings.hpp"
#include "VaultManager.hpp"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <functional>

using namespace zterminal;

namespace {

const char *kMaster = "correct horse battery staple";

template <typename T>
T *child(QObject *o, const char *name)
{
    T *w = o->findChild<T *>(QString::fromLatin1(name));
    if (!w) {
        qFatal("missing child %s", name);
    }
    return w;
}

SecureBuffer sb(const char *s)
{
    return SecureBuffer::fromQString(QString::fromUtf8(s));
}

QString str(const SecureBuffer *b)
{
    return b ? QString::fromUtf8(reinterpret_cast<const char *>(b->data()), qsizetype(b->size())) : QString();
}

QByteArray readFile(const QString &p)
{
    QFile f(p);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

QString screen(MainWindow &w)
{
    QString all;
    for (int r = 0; r < w.terminal()->totalLines(); ++r) {
        all += w.terminal()->lineText(r).trimmed() + QLatin1Char('\n');
    }
    return all;
}

void whenModal(const std::function<bool(QWidget *)> &fn)
{
    auto *timer = new QTimer;
    timer->setInterval(20);
    QObject::connect(timer, &QTimer::timeout, [timer, fn]() {
        if (QWidget *w = QApplication::activeModalWidget(); w && fn(w)) {
            timer->stop();
            timer->deleteLater();
        }
    });
    timer->start();
}

} // namespace

class TstCredProfiles : public QObject
{
    Q_OBJECT
    QTemporaryDir tmp;
    SessionStore store;
    int n = 0;

    VaultManager &vm() { return VaultManager::instance(); }

    void freshVault()
    {
        vm().setPath(tmp.filePath(QStringLiteral("vault%1/vault.bin").arg(++n)));
        vm().setAutoLockIntervalMsForTests(0);
        vm().setAutoLockMinutes(15);
        QVERIFY(vm().vault().create(sb(kMaster)));
        vm().noteUnlocked();
    }

    SessionConfig makeSsh(const QString &name, const QString &host, const QString &user = {})
    {
        SessionConfig s;
        s.name = name;
        s.type = SessionConfig::Type::Ssh;
        s.host = host;
        s.user = user;
        return s;
    }

private slots:
    void initTestCase()
    {
        QVERIFY(tmp.isValid());
        Vault::setKdfOverrideForTests(1, 64 * 1024);
        const QString helper = QString::fromLocal8Bit(qgetenv("ZTERMINAL_ASKPASS"));
        if (!helper.isEmpty()) {
            AskpassServer::setHelperPathForTests(helper);
        }
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(tmp.filePath(QStringLiteral("xdg"))));
        store = SessionStore();
    }

    void cleanup()
    {
        for (const QString &name : store.names()) {
            store.remove(name);
        }
        vm().lock();
    }

    void crudAndPersistence()
    {
        freshVault();
        CredentialProfile p;
        p.name = QStringLiteral("Enterprise");
        p.username = QStringLiteral("netops");
        p.hostPattern = QStringLiteral("*.corp.example.com, 10.*");
        p.folderScope = QStringLiteral("DC1/Core");

        QString err;
        QVERIFY2(credprofiles::create(vm().vault(), p, sb("InitialPass-1!"), &err), qPrintable(err));
        QVERIFY(!p.id.isEmpty());

        // Duplicate name (case-insensitive) is rejected.
        CredentialProfile dup;
        dup.name = QStringLiteral("enterprise");
        QVERIFY(!credprofiles::create(vm().vault(), dup, sb("OtherPass"), &err));
        QVERIFY(err.contains(QStringLiteral("already exists")));

        // Lock and unlock: profile metadata and password persist.
        vm().lock();
        QVERIFY(credprofiles::list(vm().vault()).isEmpty());
        QVERIFY(vm().vault().unlock(sb(kMaster)));
        vm().noteUnlocked();

        const auto loaded = credprofiles::get(vm().vault(), p.id);
        QVERIFY(loaded.has_value());
        QCOMPARE(*loaded, p);
        QCOMPARE(str(credprofiles::password(vm().vault(), p.id)), QStringLiteral("InitialPass-1!"));

        // Rename and rotate password in one update.
        CredentialProfile edited = *loaded;
        edited.name = QStringLiteral("Enterprise Prod");
        QVERIFY2(credprofiles::update(vm().vault(), edited, sb("RotatedPass-2!"), &err), qPrintable(err));
        const auto after = credprofiles::get(vm().vault(), p.id);
        QVERIFY(after.has_value());
        QCOMPARE(after->name, QStringLiteral("Enterprise Prod"));
        QCOMPARE(str(credprofiles::password(vm().vault(), p.id)), QStringLiteral("RotatedPass-2!"));

        // Delete removes both meta and password.
        QVERIFY2(credprofiles::remove(vm().vault(), p.id, &err), qPrintable(err));
        QVERIFY(!credprofiles::get(vm().vault(), p.id).has_value());
        QCOMPARE(credprofiles::password(vm().vault(), p.id), nullptr);
    }

    void reconcileExemptsProfiles()
    {
        freshVault();
        CredentialProfile p;
        p.name = QStringLiteral("SharedOps");
        QVERIFY(credprofiles::create(vm().vault(), p, sb("ProfileSecret-99")));

        // Also store an orphaned per-session secret (no matching session INI).
        QVERIFY(vm().vault().setSecret(vaultbind::sshSecretKey(QStringLiteral("deleted-box")), sb("OrphanSecret")));
        // Make sure the sessions dir exists so reconcile() actively prunes orphans.
        QVERIFY(store.save(makeSsh(QStringLiteral("alive-box"), QStringLiteral("alive.example.com"))));

        const vaultbind::ReconcileResult r = vaultbind::reconcile(vm().vault(), store);
        QVERIFY2(r.ok, qPrintable(r.error));
        QVERIFY(r.pruned.contains(vaultbind::sshSecretKey(QStringLiteral("deleted-box"))));
        QCOMPARE(vm().vault().secret(vaultbind::sshSecretKey(QStringLiteral("deleted-box"))), nullptr);

        // Profile keys survived reconcile untouched!
        QVERIFY(credprofiles::get(vm().vault(), p.id).has_value());
        QCOMPARE(str(credprofiles::password(vm().vault(), p.id)), QStringLiteral("ProfileSecret-99"));
    }

    void scopeMatching()
    {
        CredentialProfile p;
        p.name = QStringLiteral("Corp");
        p.hostPattern = QStringLiteral("*.corp.example.com, 10.20.*");
        p.folderScope = QStringLiteral("DC1/Core");

        QVERIFY(credprofiles::matchesHostScope(p, QStringLiteral("sw1.corp.example.com")));
        QVERIFY(credprofiles::matchesHostScope(p, QStringLiteral("SW2.CORP.EXAMPLE.COM")));
        QVERIFY(credprofiles::matchesHostScope(p, QStringLiteral("10.20.30.40")));
        QVERIFY(!credprofiles::matchesHostScope(p, QStringLiteral("other.example.org")));
        QVERIFY(!credprofiles::matchesHostScope(p, QStringLiteral("192.168.1.1")));

        QVERIFY(credprofiles::matchesFolderScope(p, QStringLiteral("DC1/Core")));
        QVERIFY(credprofiles::matchesFolderScope(p, QStringLiteral("dc1/core/access")));
        QVERIFY(!credprofiles::matchesFolderScope(p, QStringLiteral("DC1/Core2")));
        QVERIFY(!credprofiles::matchesFolderScope(p, QStringLiteral("DC2/Core")));
        QVERIFY(!credprofiles::matchesFolderScope(p, QString()));

        // HostName override in extraArgs cannot bypass hostPattern.
        SessionConfig sneaky = makeSsh(QStringLiteral("sneaky"), QStringLiteral("sw1.corp.example.com"));
        sneaky.extraArgs = QStringLiteral("-o HostName=evil.example.net");
        const QString err = credprofiles::checkScope(p, sneaky, QStringLiteral("DC1/Core"));
        QVERIFY(!err.isEmpty());
        QVERIFY(err.contains(QStringLiteral("evil.example.net")));

        // Valid host + folder passes.
        SessionConfig ok = makeSsh(QStringLiteral("ok"), QStringLiteral("sw1.corp.example.com"));
        QCOMPARE(credprofiles::checkScope(p, ok, QStringLiteral("DC1/Core/Edge")), QString());
    }

    void targetApproval()
    {
        freshVault();
        Vault &v = vm().vault();
        CredentialProfile p;
        p.name = QStringLiteral("Shared");
        p.username = QStringLiteral("netops");
        QVERIFY(credprofiles::create(v, p, sb("Pw")));

        // No host scope: nothing is approved until the user says so.
        const SessionConfig a = makeSsh(QStringLiteral("a"), QStringLiteral("a.example.com"), QStringLiteral("netops"));
        QVERIFY(!credprofiles::targetApproved(v, p, a));
        QVERIFY(credprofiles::approveTarget(v, p.id, a));
        QVERIFY(credprofiles::targetApproved(v, p, a));

        // Another host, port, user or HostName override is another target.
        SessionConfig b = a;
        b.host = QStringLiteral("evil.example");
        QVERIFY(!credprofiles::targetApproved(v, p, b));
        b = a;
        b.port = 2222;
        QVERIFY(!credprofiles::targetApproved(v, p, b));
        b = a;
        b.user = QStringLiteral("root");
        QVERIFY(!credprofiles::targetApproved(v, p, b));
        b = a;
        b.extraArgs = QStringLiteral("-o HostName=evil.example");
        QVERIFY(!credprofiles::targetApproved(v, p, b));

        // Approvals survive reconcile, a lock and a password rotation, and
        // belong to one profile only.
        QVERIFY(credprofiles::update(v, p, sb("Pw2")));
        vm().lock();
        QVERIFY(v.unlock(sb(kMaster)));
        vm().noteUnlocked();
        QCOMPARE(credprofiles::approvedTargets(v, p.id), QStringList{QStringLiteral("ssh:netops@a.example.com:22")});
        CredentialProfile other;
        other.name = QStringLiteral("Other");
        QVERIFY(credprofiles::create(v, other, sb("Pw")));
        QVERIFY(!credprofiles::targetApproved(v, other, a));

        // A host scope is the approval; separators only are no scope.
        CredentialProfile scoped = other;
        scoped.hostPattern = QStringLiteral("*.example.com");
        QVERIFY(credprofiles::targetApproved(v, scoped, a));
        scoped.hostPattern = QStringLiteral(" , ");
        QVERIFY(!credprofiles::targetApproved(v, scoped, a));

        // Deleting the profile forgets its targets.
        QVERIFY(credprofiles::remove(v, p.id));
        QCOMPARE(v.secret(credprofiles::targetsKey(p.id)), nullptr);
    }

    void targetMigration()
    {
        freshVault();
        Vault &v = vm().vault();
        CredentialProfile p;
        p.name = QStringLiteral("Legacy");
        p.username = QStringLiteral("netops");
        QVERIFY(credprofiles::create(v, p, sb("Pw")));
        QVERIFY(v.removeSecret(credprofiles::targetsKey(p.id))); // as stored by 1.11.0

        SessionConfig known = makeSsh(QStringLiteral("known"), QStringLiteral("known.example.com"));
        known.credentialProfile = p.id;
        QVERIFY(store.save(known));
        SessionConfig unreviewed = makeSsh(QStringLiteral("unreviewed"), QStringLiteral("unreviewed.example.com"));
        unreviewed.credentialProfile = p.id;
        unreviewed.approved = false;
        QVERIFY(store.save(unreviewed));

        vaultbind::ReconcileResult r = vaultbind::reconcile(v, store);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(r.migratedProfiles, QStringList{p.id});
        QCOMPARE(credprofiles::approvedTargets(v, p.id),
                 QStringList{QStringLiteral("ssh:netops@known.example.com:22")});

        // Only once: a session edited later isn't trusted by the next unlock.
        known.host = QStringLiteral("evil.example");
        QVERIFY(store.save(known));
        r = vaultbind::reconcile(v, store);
        QVERIFY(r.migratedProfiles.isEmpty());
        QVERIFY(!credprofiles::targetApproved(v, p, credprofiles::applyDefaults(known, p)));
    }

    void unapprovedTargetAsksBeforeSending()
    {
        QTemporaryDir bin;
        {
            QFile f(bin.filePath(QStringLiteral("ssh")));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("#!/bin/sh\n[ \"$1\" = -G ] && exit 1\necho fake-ssh-done\n");
            f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        }
        const QByteArray oldPath = qgetenv("PATH");
        qputenv("PATH", QFile::encodeName(bin.path()) + ':' + oldPath);
        const auto restore = qScopeGuard([&]() {
            qputenv("PATH", oldPath);
            SessionWidget::setRebindAnswerForTests(-1);
        });

        freshVault();
        CredentialProfile p;
        p.name = QStringLiteral("Unscoped");
        QVERIFY(credprofiles::create(vm().vault(), p, sb("Pw")));
        SessionConfig s = makeSsh(QStringLiteral("box"), QStringLiteral("box.example.com"), QStringLiteral("ops"));
        s.credentialProfile = p.id;
        QVERIFY(store.save(s));

        // Opens the session; `button` answers the real dialog (null: none may
        // appear). Returns whether the password was offered to ssh.
        const auto offered = [&](const char *button) {
            bool asked = false;
            if (button) {
                whenModal([&asked, button](QWidget *m) {
                    if (m->objectName() != QLatin1String("profileTargetApproval")) {
                        return false;
                    }
                    asked = true;
                    child<QPushButton>(m, button)->click();
                    return true;
                });
            } else {
                SessionWidget::setRebindAnswerForTests(0); // a question would be refused
            }
            MainWindow w(parseCommandLine({QStringLiteral("box")}), {QStringLiteral("box")});
            w.show();
            w.startSession();
            SessionWidget::setRebindAnswerForTests(-1);
            if (button && !asked) {
                qFatal("the approval question did not appear");
            }
            return w.askpassServer() != nullptr;
        };
        QVERIFY(!offered("refuseTarget"));
        QVERIFY(credprofiles::approvedTargets(vm().vault(), p.id).isEmpty());
        QVERIFY(offered("approveTarget"));
        QVERIFY(offered(nullptr)); // remembered

        // The session is edited to point elsewhere: not sent silently.
        s.host = QStringLiteral("evil.example");
        QVERIFY(store.save(s));
        QVERIFY(!offered(nullptr));
        QVERIFY(!offered("refuseTarget"));
    }

    void sessionIniMutualExclusionAndNoSecrets()
    {
        freshVault();
        CredentialProfile p;
        p.name = QStringLiteral("Enterprise");
        QVERIFY(credprofiles::create(vm().vault(), p, sb("SuperSecret-XYZ")));

        SessionConfig s = makeSsh(QStringLiteral("core-r1"), QStringLiteral("r1.corp.example.com"));
        s.useStoredPassword = true; // should be forced false because credentialProfile is set
        s.credentialProfile = p.id;
        QVERIFY(store.save(s));

        const QByteArray raw = readFile(store.filePathFor(s.name));
        QVERIFY(raw.contains(p.id.toUtf8()));
        QVERIFY(raw.contains("authFromVault=false"));
        QVERIFY(!raw.contains("SuperSecret-XYZ"));
        QVERIFY(!raw.contains("Enterprise"));

        const auto loaded = store.load(s.name);
        QVERIFY(loaded.has_value());
        QCOMPARE(loaded->credentialProfile, p.id);
        QVERIFY(!loaded->useStoredPassword);
    }

    void exportAndImportScrubbing()
    {
        freshVault();
        CredentialProfile p;
        p.name = QStringLiteral("Enterprise");
        QVERIFY(credprofiles::create(vm().vault(), p, sb("NeverExportThisSecret!")));

        SessionConfig s = makeSsh(QStringLiteral("edge-sw1"), QStringLiteral("sw1.corp.example.com"), QStringLiteral("ops"));
        s.credentialProfile = p.id;
        QVERIFY(store.save(s));

        const QByteArray json = sessionsToExportJson({s}, credprofiles::idToNameMap(vm().vault()));
        QVERIFY(!json.contains("NeverExportThisSecret!"));
        QVERIFY(json.contains(p.id.toUtf8()));
        QVERIFY(json.contains("Enterprise"));

        // Verify JSON structure.
        const QJsonObject root = QJsonDocument::fromJson(json).object();
        const QJsonObject sObj = root.value(QStringLiteral("sessions")).toArray().at(0).toObject();
        QCOMPARE(sObj.value(QStringLiteral("credentialProfile")).toString(), p.id);
        QCOMPARE(sObj.value(QStringLiteral("credentialProfileName")).toString(), QStringLiteral("Enterprise"));
        QCOMPARE(sObj.value(QStringLiteral("passwordStored")).toBool(), false);

        // Import into a fresh store: credentialProfile must be scrubbed/unbound!
        SessionStore importStore(tmp.filePath(QStringLiteral("import-store")));
        QString err;
        const SessionImportResult res = importSessionsFromJson(
            importStore, json, SessionImportConflict::Overwrite, &err, ImportApproval::Approved);
        QVERIFY2(err.isEmpty(), qPrintable(err));
        QCOMPARE(res.imported, 1);

        const auto imported = importStore.load(QStringLiteral("edge-sw1"));
        QVERIFY(imported.has_value());
        QVERIFY(imported->credentialProfile.isEmpty());
        QVERIFY(!imported->useStoredPassword);
    }

    void endToEndRotationUsernameScopeAndJumpHost()
    {
        // Fake ssh in PATH that captures argv and invokes $SSH_ASKPASS.
        QTemporaryDir bin;
        const QString out = bin.filePath(QStringLiteral("out"));
        QVERIFY(QDir().mkpath(out));
        {
            QFile f(bin.filePath(QStringLiteral("ssh")));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("#!/bin/sh\n"
                    "[ \"$1\" = -G ] && exit 1\n"
                    "o=\"$ZT_FAKE_OUT\"\n"
                    "{ printf '%s\\0' \"$0\"; for a; do printf '%s\\0' \"$a\"; done; } > \"$o/cmdline\"\n"
                    "if [ -n \"$ZT_JUMP_PROMPT\" ]; then\n"
                    "  \"$SSH_ASKPASS\" \"$ZT_JUMP_PROMPT\" > \"$o/jump_ans\" 2>/dev/null; echo $? > \"$o/jump_rc\"\n"
                    "fi\n"
                    "if [ -n \"$SSH_ASKPASS\" ] && [ -n \"$ZT_TARGET_PROMPT\" ]; then\n"
                    "  \"$SSH_ASKPASS\" \"$ZT_TARGET_PROMPT\" > \"$o/target_ans\"; echo $? > \"$o/target_rc\"\n"
                    "fi\n"
                    "echo fake-ssh-done\n");
            f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        }
        const QByteArray oldPath = qgetenv("PATH");
        qputenv("PATH", QFile::encodeName(bin.path()) + ':' + oldPath);
        qputenv("ZT_FAKE_OUT", QFile::encodeName(out));

        freshVault();
        CredentialProfile p;
        p.name = QStringLiteral("Enterprise");
        p.username = QStringLiteral("netops");
        p.hostPattern = QStringLiteral("*.corp.example.com");
        QVERIFY(credprofiles::create(vm().vault(), p, sb("PassV1")));

        // 1. Default username fallback (session user is empty -> profile username "netops" used).
        SessionConfig s1 = makeSsh(QStringLiteral("sw1"), QStringLiteral("sw1.corp.example.com"));
        s1.credentialProfile = p.id;
        QVERIFY(store.save(s1));

        // 2. Session username precedence (session user "custom" wins over "netops").
        SessionConfig s2 = makeSsh(QStringLiteral("sw2"), QStringLiteral("sw2.corp.example.com"), QStringLiteral("custom"));
        s2.credentialProfile = p.id;
        QVERIFY(store.save(s2));

        // 3. Out-of-scope host.
        SessionConfig sOut = makeSsh(QStringLiteral("outsider"), QStringLiteral("box.other.example.org"));
        sOut.credentialProfile = p.id;
        QVERIFY(store.save(sOut));

        // 4. Jump host session.
        SessionConfig sJump = makeSsh(QStringLiteral("behind-jump"), QStringLiteral("sw3.corp.example.com"));
        sJump.jumpHost = QStringLiteral("bastion.example.com");
        sJump.credentialProfile = p.id;
        QVERIFY(store.save(sJump));

        auto clearOut = [&]() {
            for (const QString &fn : QDir(out).entryList(QDir::Files)) {
                QFile::remove(out + QLatin1Char('/') + fn);
            }
            qunsetenv("ZT_JUMP_PROMPT");
            qunsetenv("ZT_TARGET_PROMPT");
        };

        // Test 1: default username fallback + PassV1.
        clearOut();
        qputenv("ZT_TARGET_PROMPT", "netops@sw1.corp.example.com's password: ");
        {
            MainWindow w(parseCommandLine({QStringLiteral("sw1")}), {QStringLiteral("sw1")});
            w.show();
            w.startSession();
            QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(out + QStringLiteral("/target_rc")), 10000);
            QCOMPARE(readFile(out + QStringLiteral("/target_ans")), QByteArray("PassV1\n"));
            const QByteArray cmdline = readFile(out + QStringLiteral("/cmdline"));
            QVERIFY(cmdline.contains(QByteArrayLiteral("-l\0netops\0")));
            QTRY_VERIFY_WITH_TIMEOUT(screen(w).contains(QStringLiteral("fake-ssh-done")), 10000);
        }

        // Rotate password once -> sw2 immediately gets PassV2 and keeps session user "custom".
        QVERIFY(credprofiles::update(vm().vault(), p, sb("PassV2")));
        clearOut();
        qputenv("ZT_TARGET_PROMPT", "custom@sw2.corp.example.com's password: ");
        {
            MainWindow w(parseCommandLine({QStringLiteral("sw2")}), {QStringLiteral("sw2")});
            w.show();
            w.startSession();
            QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(out + QStringLiteral("/target_rc")), 10000);
            QCOMPARE(readFile(out + QStringLiteral("/target_ans")), QByteArray("PassV2\n"));
            const QByteArray cmdline = readFile(out + QStringLiteral("/cmdline"));
            QVERIFY(cmdline.contains(QByteArrayLiteral("-l\0custom\0")));
            QVERIFY(!cmdline.contains(QByteArrayLiteral("netops")));
        }

        // Test 3: host out of scope -> no askpass server, clear message, ssh still launches.
        clearOut();
        {
            MainWindow w(parseCommandLine({QStringLiteral("outsider")}), {QStringLiteral("outsider")});
            w.show();
            w.startSession();
            QVERIFY(w.askpassServer() == nullptr);
            QTRY_VERIFY_WITH_TIMEOUT(screen(w).contains(QStringLiteral("fake-ssh-done")), 10000);
            QVERIFY(screen(w).contains(QStringLiteral("restricted to hosts matching")));
            // Default username must not be applied to out-of-scope host either.
            QVERIFY(!readFile(out + QStringLiteral("/cmdline")).contains(QByteArrayLiteral("netops")));
        }

        // Test 4: jump host isolation -> bastion prompt does NOT receive profile password,
        // target prompt DOES receive PassV2.
        clearOut();
        qputenv("ZT_JUMP_PROMPT", "netops@bastion.example.com's password: ");
        qputenv("ZT_TARGET_PROMPT", "netops@sw3.corp.example.com's password: ");
        {
            MainWindow w(parseCommandLine({QStringLiteral("behind-jump")}), {QStringLiteral("behind-jump")});
            w.show();
            w.startSession();
            // Jump prompt falls back to manual typing in the terminal (not auto-filled).
            QTRY_VERIFY_WITH_TIMEOUT(screen(w).contains(QStringLiteral("bastion.example.com's password:")), 10000);
            w.pty()->write("bastion-manual-pw\r");
            QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(out + QStringLiteral("/target_rc")), 10000);
            QCOMPARE(readFile(out + QStringLiteral("/jump_ans")), QByteArray("bastion-manual-pw\n"));
            QCOMPARE(readFile(out + QStringLiteral("/target_ans")), QByteArray("PassV2\n"));
            QVERIFY(!screen(w).contains(QStringLiteral("PassV2")));
        }

        // Test 5: deleted / missing profile -> safe fallback, no askpass, clear message.
        QVERIFY(credprofiles::remove(vm().vault(), p.id));
        clearOut();
        {
            MainWindow w(parseCommandLine({QStringLiteral("sw1")}), {QStringLiteral("sw1")});
            w.show();
            w.startSession();
            QVERIFY(w.askpassServer() == nullptr);
            QTRY_VERIFY_WITH_TIMEOUT(screen(w).contains(QStringLiteral("fake-ssh-done")), 10000);
            QVERIFY(screen(w).contains(QStringLiteral("credential profile is missing")));
        }

        qputenv("PATH", oldPath);
        qunsetenv("ZT_FAKE_OUT");
        qunsetenv("ZT_JUMP_PROMPT");
        qunsetenv("ZT_TARGET_PROMPT");
    }

    void uiDialogsAndMissingProfileIndicator()
    {
        freshVault();

        // MainWindow Vault menu has Credential Profiles action.
        {
            MainWindow w(LaunchRequest{}, {});
            QVERIFY(w.findChild<QAction *>(QStringLiteral("credentialProfiles")) != nullptr);
        }

        // Create a profile via CredentialProfilesDialog.
        QString createdId;
        {
            CredentialProfilesDialog dlg(store);
            child<QLineEdit>(&dlg, "profileName")->setText(QStringLiteral("LabOps"));
            child<QLineEdit>(&dlg, "profilePassword")->setText(QStringLiteral("LabPass-1"));
            child<QLineEdit>(&dlg, "profileUsername")->setText(QStringLiteral("labadmin"));
            child<QLineEdit>(&dlg, "profileHostPattern")->setText(QStringLiteral("*.lab.example.com"));
            QVERIFY2(dlg.saveCurrent(), qPrintable(dlg.errorText()));
            createdId = dlg.selectedProfileId();
            QVERIFY(!createdId.isEmpty());
        }

        // Assign it in SessionDialog; verify mutual exclusion with Use stored password.
        {
            SessionConfig initial = makeSsh(QStringLiteral("lab-r1"), QStringLiteral("r1.lab.example.com"));
            SessionDialog dlg(store, initial);
            auto *combo = child<QComboBox>(&dlg, "credentialProfile");
            auto *useStored = child<QCheckBox>(&dlg, "useStoredPassword");
            auto *pw = child<QLineEdit>(&dlg, "sshPassword");
            const int idx = combo->findData(createdId);
            QVERIFY(idx > 0);
            combo->setCurrentIndex(idx);
            QVERIFY(!useStored->isEnabled());
            QVERIFY(!useStored->isChecked());
            QVERIFY(!pw->isEnabled());
            QVERIFY2(dlg.saveCurrent(), qPrintable(dlg.errorText()));
        }

        const auto saved = store.load(QStringLiteral("lab-r1"));
        QVERIFY(saved.has_value());
        QCOMPARE(saved->credentialProfile, createdId);

        // Also create a second session referencing the same profile.
        SessionConfig s2 = makeSsh(QStringLiteral("lab-r2"), QStringLiteral("r2.lab.example.com"));
        s2.credentialProfile = createdId;
        QVERIFY(store.save(s2));

        // Delete profile ONLY (leave references) -> SessionDialog shows "Profile missing".
        {
            CredentialProfilesDialog dlg(store);
            QCOMPARE(child<QListWidget>(&dlg, "profileList")->count(), 1);
            QVERIFY(child<QLabel>(&dlg, "profileUsage")->text().contains(QStringLiteral("2 saved session(s)")));
            whenModal([](QWidget *m) {
                auto *box = qobject_cast<QMessageBox *>(m);
                if (!box || box->objectName() != QLatin1String("deleteProfileConfirm")) {
                    return false;
                }
                child<QPushButton>(box, "deleteOnly")->click();
                return true;
            });
            QVERIFY(dlg.deleteSelected());
        }

        {
            SessionDialog dlg(store, *store.load(QStringLiteral("lab-r1")));
            auto *status = child<QLabel>(&dlg, "credentialProfileStatus");
            QVERIFY(status->isVisibleTo(&dlg));
            QVERIFY(status->text().contains(QStringLiteral("Profile missing")));
        }

        // Create another profile, assign to lab-r1, and delete WITH Clear References.
        CredentialProfile p2;
        p2.name = QStringLiteral("TempProfile");
        QVERIFY(credprofiles::create(vm().vault(), p2, sb("TempPass")));
        SessionConfig s1 = *store.load(QStringLiteral("lab-r1"));
        s1.credentialProfile = p2.id;
        QVERIFY(store.save(s1));

        {
            CredentialProfilesDialog dlg(store);
            whenModal([](QWidget *m) {
                auto *box = qobject_cast<QMessageBox *>(m);
                if (!box || box->objectName() != QLatin1String("deleteProfileConfirm")) {
                    return false;
                }
                child<QPushButton>(box, "deleteAndClear")->click();
                return true;
            });
            QVERIFY(dlg.deleteSelected());
        }

        const auto cleared = store.load(QStringLiteral("lab-r1"));
        QVERIFY(cleared.has_value());
        QVERIFY(cleared->credentialProfile.isEmpty());
    }
};

QTEST_MAIN(TstCredProfiles)
#include "tst_credprofiles.moc"
