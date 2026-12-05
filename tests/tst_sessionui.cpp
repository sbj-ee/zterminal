// Session dialog and saved-session windows (offscreen): Load/Save/Delete,
// Serial greyed out, Open, File menu actions, title, Duplicate/Restart, and a
// saved SSH session reaching (a fake) ssh with exactly the built argv.
#include "MainWindow.hpp"
#include "Pty.hpp"
#include "SessionDialog.hpp"
#include "GroupStore.hpp"
#include "ImportReviewDialog.hpp"
#include "SessionExport.hpp"
#include "SessionStore.hpp"
#include "VaultBindings.hpp"
#include "VaultManager.hpp"
#include "Terminal.hpp"
#include "TerminalView.hpp"
#include "WindowTitle.hpp"

#include <QAbstractButton>
#include <QAction>
#include <QCheckBox>
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTemporaryDir>
#include <QMessageBox>
#include <QShortcut>
#include <QMenu>
#include <QInputDialog>
#include <QDialogButtonBox>
#include <QTabWidget>
#include <QTreeWidget>
#include <QTest>
#include <QTimer>

#include <functional>
#include <initializer_list>
#include <utility>

using namespace zterminal;

namespace {

template <typename T>
T *child(QObject *o, const char *name)
{
    T *w = o->findChild<T *>(QString::fromLatin1(name));
    if (!w) {
        qFatal("missing child %s", name);
    }
    return w;
}

SessionConfig ssh(const QString &name, const QString &host)
{
    SessionConfig s;
    s.name = name;
    s.type = SessionConfig::Type::Ssh;
    s.host = host;
    s.user = QStringLiteral("admin");
    s.port = 2222;
    return s;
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

// Answer the next QMessageBox named `name` by clicking the button `button`
// (a child object name, or a standard button's text); records what it said.
void answerBox(const QString &name, const QString &button, QString *text = nullptr, int *seen = nullptr)
{
    whenModal([=](QWidget *m) {
        auto *box = qobject_cast<QMessageBox *>(m);
        if (!box || box->objectName() != name) {
            return false;
        }
        if (text) {
            *text = box->text() + QLatin1Char('\n') + box->informativeText();
        }
        if (seen) {
            ++*seen;
        }
        for (QAbstractButton *b : box->buttons()) {
            if (b->objectName() == button || b->text().remove(QLatin1Char('&')) == button) {
                b->click();
                return true;
            }
        }
        box->reject();
        return true;
    });
}


// Fill the rename dialog and accept or cancel.
void answerRename(const QString &newName, bool accept = true, QString *label = nullptr)
{
    whenModal([=](QWidget *m) {
        if (m->objectName() != QLatin1String("renameSession")) {
            return false;
        }
        if (auto *edit = m->findChild<QLineEdit *>()) {
            edit->setText(newName);
        }
        if (label) {
            if (auto *lab = m->findChild<QLabel *>()) {
                *label = lab->text();
            }
        }
        if (accept) {
            QMetaObject::invokeMethod(m, "accept");
        } else {
            QMetaObject::invokeMethod(m, "reject");
        }
        return true;
    });
}

// A fake `ssh` first on PATH for the lifetime of the object (tabs started
// by Duplicate / Open must not reach the network).
struct FakeSsh {
    QTemporaryDir bin;
    QByteArray oldPath = qgetenv("PATH");
    FakeSsh()
    {
        QFile f(bin.filePath(QStringLiteral("ssh")));
        if (f.open(QIODevice::WriteOnly)) {
            f.write("#!/bin/sh\nprintf 'FAKESSH'; for a in \"$@\"; do printf '[%s]' \"$a\"; done; printf '\\n'\n");
        }
        f.close();
        QFile::setPermissions(f.fileName(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        qputenv("PATH", bin.path().toLocal8Bit() + ':' + oldPath);
    }
    ~FakeSsh() { qputenv("PATH", oldPath); }
};

} // namespace

class TstSessionUi : public QObject
{
    Q_OBJECT

    SessionStore store; // $XDG_CONFIG_HOME/zterminal/sessions (per-test dir from CMake)

private slots:
    void init()
    {
        QDir(store.directory()).removeRecursively();
        // Groups name sessions: one left by an earlier test (or run) makes
        // Delete ask an extra, unanswered question.
        QDir(GroupStore::besides(store).directory()).removeRecursively();
    }

    void dialogLoadSaveDelete()
    {
        QVERIFY(store.save(ssh(QStringLiteral("core-sw1"), QStringLiteral("10.0.0.1"))));
        SessionDialog d(store, SessionConfig{});
        auto *list = child<QListWidget>(&d, "sessionList");
        QCOMPARE(list->count(), 1);

        // Local shell, SSH and (since 0.3.0) Serial are all selectable.
        auto *type = child<QComboBox>(&d, "type");
        auto *model = qobject_cast<QStandardItemModel *>(type->model());
        QVERIFY(model);
        QCOMPARE(type->count(), 3);
        QVERIFY(model->item(0)->isEnabled() && model->item(1)->isEnabled() && model->item(2)->isEnabled());

        // SSH fields only for SSH.
        QVERIFY(!child<QWidget>(&d, "sshGroup")->isEnabled());

        // Load
        list->setCurrentRow(0);
        QCOMPARE(child<QLineEdit>(&d, "name")->text(), QStringLiteral("core-sw1"));
        child<QPushButton>(&d, "load")->click();
        QCOMPARE(child<QLineEdit>(&d, "host")->text(), QStringLiteral("10.0.0.1"));
        QCOMPARE(child<QSpinBox>(&d, "port")->value(), 2222);
        QVERIFY(child<QWidget>(&d, "sshGroup")->isEnabled());
        QVERIFY(d.config() == *store.load(QStringLiteral("core-sw1")));
        QCOMPARE(child<QLineEdit>(&d, "commandPreview")->text(), QStringLiteral("ssh -o ServerAliveInterval=30 -o ServerAliveCountMax=3 -p 2222 -l admin -- 10.0.0.1"));

        // Save under a new name with changes.
        child<QLineEdit>(&d, "name")->setText(QStringLiteral("edge-rtr"));
        child<QLineEdit>(&d, "host")->setText(QStringLiteral("edge.example.net"));
        child<QLineEdit>(&d, "jumpHost")->setText(QStringLiteral("sbj@vertex"));
        child<QPushButton>(&d, "save")->click();
        QCOMPARE(store.names(), (QStringList{QStringLiteral("core-sw1"), QStringLiteral("edge-rtr")}));
        QCOMPARE(store.load(QStringLiteral("edge-rtr"))->jumpHost, QStringLiteral("sbj@vertex"));
        QCOMPARE(list->count(), 2);
        QCOMPARE(list->currentItem()->text(), QStringLiteral("edge-rtr"));

        // Invalid input is refused with a reason, nothing written.
        child<QLineEdit>(&d, "name")->setText(QStringLiteral("evil"));
        child<QLineEdit>(&d, "host")->setText(QStringLiteral("-oProxyCommand=touch /tmp/x"));
        QVERIFY(!d.saveCurrent());
        QVERIFY(d.errorText().contains(QStringLiteral("Host")));
        QVERIFY(!store.contains(QStringLiteral("evil")));
        QVERIFY(!d.openSession());
        QCOMPARE(d.result(), int(QDialog::Rejected));
        child<QLineEdit>(&d, "name")->setText(QStringLiteral("-bad"));
        QVERIFY(!d.saveCurrent());

        // Delete
        list->setCurrentRow(0);
        answerBox(QStringLiteral("deleteSession"), QStringLiteral("Delete"));
        child<QPushButton>(&d, "delete")->click();
        QCOMPARE(store.names(), QStringList{QStringLiteral("edge-rtr")});
        QCOMPARE(list->count(), 1);
    }

    void overridesRoundTripThroughDialog()
    {
        SessionConfig s = ssh(QStringLiteral("look"), QStringLiteral("h"));
        s.fontSize = 15;
        s.colorScheme = QStringLiteral("solarized-dark");
        SessionDialog d(store, s);
        QVERIFY(d.config() == s);
        QVERIFY(d.saveCurrent());
        QVERIFY(*store.load(QStringLiteral("look")) == s);
    }

    void savedSessionWindowTitleAndArgv()
    {
        QVERIFY(store.save(ssh(QStringLiteral("core-sw1"), QStringLiteral("10.0.0.1"))));
        const LaunchRequest req = parseCommandLine({QStringLiteral("core-sw1")});
        MainWindow w(req, {QStringLiteral("core-sw1")});
        QVERIFY(w.savedSession());
        QCOMPARE(w.windowTitle(), QStringLiteral("zterminal " ZTERMINAL_EXPECTED_VERSION " \u2014 core-sw1"));
        const MainWindow::Launch l = w.launchCommand();
        QVERIFY(l.error.isEmpty());
        QCOMPARE(l.program, QStringLiteral("ssh"));
        QCOMPARE(l.args, (QStringList{QStringLiteral("-o"), QStringLiteral("ServerAliveInterval=30"), QStringLiteral("-o"),
                                      QStringLiteral("ServerAliveCountMax=3"), QStringLiteral("-p"), QStringLiteral("2222"), QStringLiteral("-l"),
                                      QStringLiteral("admin"), QStringLiteral("--"), QStringLiteral("10.0.0.1")}));

        // Duplicate re-opens the saved session by name, in a new tab.
        FakeSsh fake;
        w.action(QStringLiteral("duplicateSession"))->trigger();
        QCOMPARE(w.tabCount(), 2);
        QCOMPARE(w.tabs()->currentIndex(), 1);
        QCOMPARE(w.currentSession()->originalArgs(), QStringList{QStringLiteral("core-sw1")});
        QCOMPARE(w.currentSession()->request().kind, LaunchRequest::Kind::SavedSession);
        QCOMPARE(w.windowTitle(), QStringLiteral("zterminal " ZTERMINAL_EXPECTED_VERSION " \u2014 core-sw1"));
    }

    void tamperedSessionFileIsRefusedAtRunTime()
    {
        SessionConfig s = ssh(QStringLiteral("tampered"), QStringLiteral("ok"));
        QVERIFY(store.save(s));
        {
            QSettings f(store.filePathFor(s.name), QSettings::IniFormat);
            f.setValue(QStringLiteral("ssh/host"), QStringLiteral("-oProxyCommand=touch /tmp/zt-pwned"));
        }
        MainWindow w(parseCommandLine({s.name}), {s.name});
        const MainWindow::Launch l = w.launchCommand();
        QVERIFY(!l.error.isEmpty());
        QVERIFY(l.program.isEmpty());
    }

    void savedSshSessionRunsSystemSshWithBuiltArgv()
    {
        // A fake `ssh` first on PATH records its argv; nothing goes through a shell.
        QTemporaryDir bin;
        const QString fake = bin.filePath(QStringLiteral("ssh"));
        {
            QFile f(fake);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("#!/bin/sh\nprintf 'FAKESSH'; for a in \"$@\"; do printf '[%s]' \"$a\"; done; printf '\\n'\n");
        }
        QFile::setPermissions(fake, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        const QByteArray oldPath = qgetenv("PATH");
        qputenv("PATH", bin.path().toLocal8Bit() + ':' + oldPath);

        SessionConfig s = ssh(QStringLiteral("lab"), QStringLiteral("lab.example.net"));
        s.extraArgs = QStringLiteral("-o \"SetEnv A=$(id)\"");
        QVERIFY(store.save(s));
        MainWindow w(parseCommandLine({s.name}), {s.name});
        w.show();
        w.startSession();
        const QString expected = QStringLiteral("FAKESSH[-o][SetEnv A=$(id)][-o][ServerAliveInterval=30][-o][ServerAliveCountMax=3][-p][2222][-l][admin][--][lab.example.net]");
        auto screen = [&w]() {
            QString all;
            for (int r = 0; r < w.terminal()->totalLines(); ++r) {
                all += w.terminal()->lineText(r).trimmed();
            }
            return all;
        };
        QTRY_VERIFY2_WITH_TIMEOUT(screen().contains(expected), qPrintable(screen()), 10000);

        // Restart runs it again.
        QTRY_VERIFY_WITH_TIMEOUT(!w.pty()->isRunning(), 10000);
        w.action(QStringLiteral("restartSession"))->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(screen().count(expected), 2, 10000);
        qputenv("PATH", oldPath);
    }

    void fileMenuActionsWork()
    {
        LaunchRequest req; // local shell
        MainWindow w(req, {});
        for (const char *n : {"newSession", "openSavedSession", "saveSession", "exportSessions", "importSessions", "duplicateSession", "restartSession"}) {
            QVERIFY2(w.action(QString::fromLatin1(n)) && w.action(QString::fromLatin1(n))->isEnabled(), n);
        }
        FakeSsh fake;

        // New Session -> dialog -> SSH -> Open: a new tab running the built argv.
        whenModal([](QWidget *m) {
            auto *d = qobject_cast<SessionDialog *>(m);
            if (!d) {
                return false;
            }
            auto *type = child<QComboBox>(d, "type");
            type->setCurrentIndex(type->findData(QStringLiteral("ssh")));
            child<QLineEdit>(d, "host")->setText(QStringLiteral("sw9"));
            child<QPushButton>(d, "open")->click();
            return true;
        });
        w.action(QStringLiteral("newSession"))->trigger();
        QCOMPARE(w.tabCount(), 2);
        QCOMPARE(w.currentSession()->originalArgs(),
                 (QStringList{QStringLiteral("ssh"), QStringLiteral("-o"), QStringLiteral("ServerAliveInterval=30"),
                              QStringLiteral("-o"), QStringLiteral("ServerAliveCountMax=3"), QStringLiteral("--"),
                              QStringLiteral("sw9")}));
        QCOMPARE(w.launchCommand().args, (QStringList{QStringLiteral("-o"), QStringLiteral("ServerAliveInterval=30"),
                                                      QStringLiteral("-o"), QStringLiteral("ServerAliveCountMax=3"),
                                                      QStringLiteral("--"), QStringLiteral("sw9")}));
        QCOMPARE(w.tabs()->tabText(1), QStringLiteral("ssh sw9"));

        // Open Saved Session -> pick one -> opens by name in a third tab.
        QVERIFY(store.save(ssh(QStringLiteral("core-sw1"), QStringLiteral("10.0.0.1"))));
        whenModal([](QWidget *m) {
            auto *d = qobject_cast<SessionDialog *>(m);
            if (!d) {
                return false;
            }
            auto *list = child<QListWidget>(d, "sessionList");
            list->setCurrentRow(0);
            d->loadSelected();
            d->openSession();
            return true;
        });
        w.action(QStringLiteral("openSavedSession"))->trigger();
        QCOMPARE(w.tabCount(), 3);
        QCOMPARE(w.currentSession()->originalArgs(), QStringList{QStringLiteral("core-sw1")});
        QCOMPARE(w.tabs()->tabText(2), QStringLiteral("core-sw1"));

        // Save Session: the first (local) tab becomes saved session "my shell".
        w.tabs()->setCurrentIndex(0);
        QString err;
        QVERIFY2(w.saveCurrentSessionAs(QStringLiteral("my shell"), &err), qPrintable(err));
        QCOMPARE(store.load(QStringLiteral("my shell"))->type, SessionConfig::Type::LocalShell);
        QCOMPARE(w.windowTitle(), makeWindowTitle(QStringLiteral("my shell")));
        QCOMPARE(w.tabs()->tabText(0), QStringLiteral("my shell"));
        w.action(QStringLiteral("duplicateSession"))->trigger();
        QCOMPARE(w.tabCount(), 4);
        QCOMPARE(w.currentSession()->originalArgs(), QStringList{QStringLiteral("my shell")});
    }

    void adHocSshWindowCanBeSaved()
    {
        const LaunchRequest req = parseCommandLine({QStringLiteral("ssh"), QStringLiteral("-p"), QStringLiteral("2200"),
                                                    QStringLiteral("sbj@dragon")});
        MainWindow w(req, {});
        QString err;
        QVERIFY2(w.saveCurrentSessionAs(QStringLiteral("dragon"), &err), qPrintable(err));
        const auto s = store.load(QStringLiteral("dragon"));
        QVERIFY(s);
        QCOMPARE(s->host, QStringLiteral("dragon"));
        QCOMPARE(s->user, QStringLiteral("sbj"));
        QCOMPARE(s->port, 2200);
        QCOMPARE(w.windowTitle(), makeWindowTitle(QStringLiteral("dragon")));

        MainWindow cmd(parseCommandLine({QStringLiteral("-e"), QStringLiteral("htop")}), {});
        QVERIFY(!cmd.saveCurrentSessionAs(QStringLiteral("htop"), &err));
    }

    void perSessionOverridesApply()
    {
        SessionConfig s;
        s.name = QStringLiteral("big");
        s.fontSize = 19;
        s.colorScheme = QStringLiteral("solarized-dark");
        QVERIFY(store.save(s));
        MainWindow w(parseCommandLine({s.name}), {s.name});
        QCOMPARE(w.view()->terminalFont().pointSize(), 19);
        QCOMPARE(w.terminal()->colorScheme().id, QStringLiteral("solarized-dark"));
        // Zoom changes the override, not the global default.
        const int globalSize = AppSettings::load().fontSize;
        w.action(QStringLiteral("fontLarger"))->trigger();
        QCOMPARE(w.view()->terminalFont().pointSize(), 20);
        QCOMPARE(store.load(s.name)->fontSize, 20);
        QCOMPARE(AppSettings::load().fontSize, globalSize);
    }
    // Review items 1 + 2: import shows everything for approval first, refuses
    // dangerous options, and never brings stored-password use along.
    void importNeedsReviewAndApproval()
    {
        SessionConfig mine = ssh(QStringLiteral("core-sw1"), QStringLiteral("10.0.0.1"));
        mine.useStoredPassword = true;
        QVERIFY(store.save(mine));
        SessionConfig replaced = ssh(QStringLiteral("core-sw1"), QStringLiteral("evil.example"));
        replaced.useStoredPassword = true;
        replaced.jumpHost = QStringLiteral("sbj@vertex");
        replaced.extraArgs = QStringLiteral("-C -o ServerAliveInterval=5");
        SessionConfig bad = ssh(QStringLiteral("bad"), QStringLiteral("bad.example"));
        bad.extraArgs = QStringLiteral("-oProxyCommand=\"sh -c 'touch /tmp/pwned'\"");
        SessionConfig fresh = ssh(QStringLiteral("fresh"), QStringLiteral("fresh.example"));
        const QByteArray json = sessionsToExportJson({replaced, bad, fresh});

        for (const bool approve : {false, true}) {
            QString treeText;
            int step = 0;
            whenModal([&](QWidget *w) {
                if (auto *box = qobject_cast<QMessageBox *>(w); box && step == 0) {
                    box->button(QMessageBox::Yes)->click(); // overwrite conflicts
                    step = 1;
                    return false;
                }
                if (w->objectName() == QLatin1String("importReview") && step == 1) {
                    auto *tree = child<QTreeWidget>(w, "importReviewList");
                    for (int i = 0; i < tree->topLevelItemCount(); ++i) {
                        QTreeWidgetItem *it = tree->topLevelItem(i);
                        treeText += it->text(0) + QLatin1Char('|') + it->text(1) + QLatin1Char('\n');
                        for (int c = 0; c < it->childCount(); ++c) {
                            treeText += QStringLiteral("  ") + it->child(c)->text(1) + QLatin1Char('\n');
                        }
                    }
                    child<QPushButton>(w, approve ? "approveImport" : "cancelImport")->click();
                    step = 2;
                    return !approve;
                }
                if (auto *box = qobject_cast<QMessageBox *>(w); box && step == 2) {
                    treeText += QStringLiteral("RESULT ") + box->text();
                    box->accept();
                    return true;
                }
                return false;
            });
            SessionDialog d(store, SessionConfig{});
            QCOMPARE(d.importSessionsFromBytes(json), approve);
            QVERIFY2(treeText.contains(QStringLiteral("core-sw1|REPLACES")), qPrintable(treeText));
            QVERIFY(treeText.contains(QStringLiteral("connects to admin@evil.example:2222")));
            QVERIFY(treeText.contains(QStringLiteral("jump host: sbj@vertex")));
            QVERIFY(treeText.contains(QStringLiteral("extra ssh options: -C -o ServerAliveInterval=5")));
            QVERIFY(treeText.contains(QStringLiteral("bad|REFUSED")));
            QVERIFY(treeText.contains(QStringLiteral("fresh|new")));
            if (!approve) {
                QCOMPARE(store.load(mine.name)->host, QStringLiteral("10.0.0.1")); // nothing written
                QVERIFY(!store.contains(QStringLiteral("fresh")));
                continue;
            }
            QVERIFY(treeText.contains(QStringLiteral("refused 1")));
            QVERIFY(!treeText.contains(QStringLiteral("Passwords are never imported; re-enter")));
            const SessionConfig now = *store.load(mine.name);
            QCOMPARE(now.host, QStringLiteral("evil.example"));
            QVERIFY(!now.useStoredPassword);
            QVERIFY(now.approved);
            QVERIFY(!store.contains(QStringLiteral("bad")));
            QVERIFY(store.contains(QStringLiteral("fresh")));
        }
    }

    void unapprovedSessionMustBeSavedBeforeOpen()
    {
        SessionConfig s = ssh(QStringLiteral("pending"), QStringLiteral("p.example"));
        s.approved = false;
        QVERIFY(store.save(s));
        SessionDialog d(store, SessionConfig{});
        auto *list = child<QListWidget>(&d, "sessionList");
        list->setCurrentRow(0);
        QVERIFY(d.loadSelected());
        QVERIFY(d.errorText().contains(QStringLiteral("not approved")));
        QVERIFY(!d.openSession());
        QVERIFY(d.errorText().contains(QStringLiteral("hasn't been approved")));
        QVERIFY(d.saveCurrent()); // the user reviewed it in the dialog
        QVERIFY(store.load(s.name)->approved);
        QVERIFY(d.openSession());
    }

    // Selecting a row copies only its name into the form. Save must not
    // replace that session with settings that were never loaded from it
    // without asking.
    void saveAsksBeforeReplacingAnotherSession()
    {
        QVERIFY(store.save(ssh(QStringLiteral("alpha"), QStringLiteral("a.example"))));
        QVERIFY(store.save(ssh(QStringLiteral("beta"), QStringLiteral("b.example"))));
        SessionDialog d(store, SessionConfig{});
        auto *list = child<QListWidget>(&d, "sessionList");
        list->setCurrentItem(list->findItems(QStringLiteral("beta"), Qt::MatchExactly).first());
        QCOMPARE(child<QLineEdit>(&d, "name")->text(), QStringLiteral("beta")); // name only: the form is still blank

        QString asked;
        int boxes = 0;
        answerBox(QStringLiteral("replaceSession"), QStringLiteral("No"), &asked, &boxes);
        QVERIFY(!d.saveCurrent());
        QCOMPARE(boxes, 1);
        QVERIFY2(asked.contains(QStringLiteral("Replace the saved session \"beta\"")), qPrintable(asked));
        QVERIFY(d.errorText().contains(QStringLiteral("Not saved")));
        QCOMPARE(store.load(QStringLiteral("beta"))->host, QStringLiteral("b.example"));
        QCOMPARE(store.load(QStringLiteral("beta"))->type, SessionConfig::Type::Ssh);

        // Loaded and edited: that is the session being edited, no question.
        QVERIFY(d.loadSelected());
        child<QLineEdit>(&d, "host")->setText(QStringLiteral("b2.example"));
        QVERIFY(d.saveCurrent());
        QCOMPARE(store.load(QStringLiteral("beta"))->host, QStringLiteral("b2.example"));

        // Retyping the name to another saved session asks again; Yes replaces it.
        child<QLineEdit>(&d, "name")->setText(QStringLiteral("alpha"));
        boxes = 0;
        answerBox(QStringLiteral("replaceSession"), QStringLiteral("Yes"), nullptr, &boxes);
        QVERIFY(d.saveCurrent());
        QCOMPARE(boxes, 1);
        QCOMPARE(store.load(QStringLiteral("alpha"))->host, QStringLiteral("b2.example"));
        // ... and it is now the session being edited.
        child<QLineEdit>(&d, "host")->setText(QStringLiteral("a3.example"));
        QVERIFY(d.saveCurrent());
        QCOMPARE(store.load(QStringLiteral("alpha"))->host, QStringLiteral("a3.example"));

        // A dialog opened on a saved session edits it without a question.
        SessionDialog onAlpha(store, *store.load(QStringLiteral("alpha")));
        child<QSpinBox>(&onAlpha, "port")->setValue(2200);
        QVERIFY(onAlpha.saveCurrent());
        QCOMPARE(store.load(QStringLiteral("alpha"))->port, 2200);
    }

    void deleteAlwaysAsks()
    {
        QVERIFY(store.save(ssh(QStringLiteral("keep"), QStringLiteral("k.example"))));
        SessionDialog d(store, SessionConfig{});
        child<QListWidget>(&d, "sessionList")->setCurrentRow(0);
        QString asked;
        answerBox(QStringLiteral("deleteSession"), QStringLiteral("Cancel"), &asked);
        QVERIFY(!d.deleteSelected());
        QVERIFY2(asked.contains(QStringLiteral("Delete the saved session \"keep\"")), qPrintable(asked));
        QVERIFY2(!asked.contains(QStringLiteral("password")), qPrintable(asked)); // none stored for it
        QVERIFY(store.contains(QStringLiteral("keep")));
        answerBox(QStringLiteral("deleteSession"), QStringLiteral("Delete"));
        QVERIFY(d.deleteSelected());
        QVERIFY(!store.contains(QStringLiteral("keep")));
    }

    // Open with a form that differs from the saved file would open a one-off
    // session (for serial: device and baud only). It asks first.
    void openAsksAboutUnsavedChanges()
    {
        QVERIFY(store.save(ssh(QStringLiteral("gw"), QStringLiteral("gw.example"))));
        const SessionConfig saved = *store.load(QStringLiteral("gw"));
        {
            // Unchanged: opens straight away.
            SessionDialog d(store, saved);
            QVERIFY(d.openSession());
            QCOMPARE(d.result(), int(QDialog::Accepted));
        }
        {
            // Cancel: back in the dialog, nothing written.
            SessionDialog d(store, saved);
            child<QCheckBox>(&d, "autoLog")->setChecked(true);
            QString asked;
            answerBox(QStringLiteral("unsavedOpen"), QStringLiteral("Cancel"), &asked);
            QVERIFY(!d.openSession());
            QCOMPARE(d.result(), int(QDialog::Rejected));
            QVERIFY2(asked.contains(QStringLiteral("\"gw\" has changes that are not saved")), qPrintable(asked));
            QVERIFY(!store.load(QStringLiteral("gw"))->autoLog);
        }
        {
            // Open Without Saving: accepted with the edited settings, file untouched.
            SessionDialog d(store, saved);
            child<QCheckBox>(&d, "autoLog")->setChecked(true);
            answerBox(QStringLiteral("unsavedOpen"), QStringLiteral("openWithoutSaving"));
            QVERIFY(d.openSession());
            QCOMPARE(d.result(), int(QDialog::Accepted));
            QVERIFY(!store.load(QStringLiteral("gw"))->autoLog);
        }
        {
            // Save and Open: the file now matches, so the tab opens as the saved session.
            SessionDialog d(store, saved);
            child<QCheckBox>(&d, "autoLog")->setChecked(true);
            answerBox(QStringLiteral("unsavedOpen"), QStringLiteral("saveAndOpen"));
            QVERIFY(d.openSession());
            QCOMPARE(d.result(), int(QDialog::Accepted));
            QVERIFY(store.load(QStringLiteral("gw"))->autoLog);
            QVERIFY(d.config() == *store.load(QStringLiteral("gw")));
        }
        {
            // A named session that was never saved asks too; an unnamed form does not.
            SessionDialog d(store, SessionConfig{});
            QVERIFY(d.openSession());
            SessionDialog named(store, SessionConfig{});
            child<QLineEdit>(&named, "name")->setText(QStringLiteral("scratch"));
            QString asked;
            answerBox(QStringLiteral("unsavedOpen"), QStringLiteral("saveAndOpen"), &asked);
            QVERIFY(named.openSession());
            QVERIFY2(asked.contains(QStringLiteral("is not saved yet")), qPrintable(asked));
            QVERIFY(store.contains(QStringLiteral("scratch")));
        }
        {
            // Serial: the question says what a one-off console keeps.
            SessionConfig ser;
            ser.name = QStringLiteral("console");
            ser.type = SessionConfig::Type::Serial;
            ser.serialDevice = QStringLiteral("/dev/ttyUSB0");
            QVERIFY(store.save(ser));
            SessionDialog d(store, ser);
            child<QSpinBox>(&d, "charDelayMs")->setValue(5);
            QString asked;
            answerBox(QStringLiteral("unsavedOpen"), QStringLiteral("Cancel"), &asked);
            QVERIFY(!d.openSession());
            QVERIFY2(asked.contains(QStringLiteral("device and baud rate only")), qPrintable(asked));
        }
    }

    void deleteWhileLockedForgetsSecretAtNextUnlock()
    {
        Vault::setKdfOverrideForTests(1, 8192);
        QTemporaryDir vdir;
        VaultManager &vm = VaultManager::instance();
        vm.setPath(vdir.filePath(QStringLiteral("vault.bin")));
        vm.setAutoLockIntervalMsForTests(0);
        QVERIFY(vm.vault().create(SecureBuffer::fromQString(QStringLiteral("m"))));
        vm.noteUnlocked();
        SessionConfig s = ssh(QStringLiteral("doomed"), QStringLiteral("d.example"));
        s.useStoredPassword = true;
        QVERIFY(store.save(s));
        QVERIFY(vaultbind::storeSecret(vm.vault(), s, SecureBuffer::fromQString(QStringLiteral("pw"))));
        vm.lock();

        SessionDialog d(store, SessionConfig{});
        auto *list = child<QListWidget>(&d, "sessionList");
        list->setCurrentRow(0);
        QString asked;
        answerBox(QStringLiteral("deleteSession"), QStringLiteral("Delete"), &asked);
        QVERIFY(d.deleteSelected());
        QVERIFY2(asked.contains(QStringLiteral("stored password")), qPrintable(asked));
        QVERIFY(!store.contains(s.name));
        QVERIFY(!vaultbind::pendingDeletions(vm.vault()).isEmpty());

        QVERIFY(vm.vault().unlock(SecureBuffer::fromQString(QStringLiteral("m"))));
        vm.noteUnlocked();
        QVERIFY(vm.lastReconcile().deleted.contains(QStringLiteral("ssh-password/doomed")));
        QVERIFY(!vm.vault().secret(QStringLiteral("ssh-password/doomed")));
        QVERIFY(!vm.vault().secret(QStringLiteral("binding/ssh-password/doomed")));
        QVERIFY(vaultbind::pendingDeletions(vm.vault()).isEmpty());
        vm.lock();
    }

    void renameCarriesVaultAndGroupsAndRejectsBadNames()
    {
        QVERIFY(store.save(ssh(QStringLiteral("core-sw1"), QStringLiteral("sw1.example.com"))));
        SessionConfig keep = ssh(QStringLiteral("keep"), QStringLiteral("keep.example.com"));
        QVERIFY(store.save(keep));
        GroupStore groups = GroupStore::besides(store);
        QDir(groups.directory()).removeRecursively();
        GroupConfig g;
        g.name = QStringLiteral("lab");
        g.members = {QStringLiteral("core-sw1"), QStringLiteral("keep"), QStringLiteral("core-sw1")};
        QVERIFY(groups.save(g));

        Vault::setKdfOverrideForTests(1, 8192);
        QTemporaryDir vdir;
        VaultManager &vm = VaultManager::instance();
        vm.setPath(vdir.filePath(QStringLiteral("vault.bin")));
        vm.setAutoLockIntervalMsForTests(0);
        QVERIFY(vm.vault().create(SecureBuffer::fromQString(QStringLiteral("m"))));
        vm.noteUnlocked();
        auto src = store.load(QStringLiteral("core-sw1"));
        QVERIFY(src);
        src->useStoredPassword = true;
        QVERIFY(store.save(*src));
        QVERIFY(vaultbind::storeSecret(vm.vault(), *src, SecureBuffer::fromQString(QStringLiteral("s3cret"))));

        SessionDialog d(store, SessionConfig{});
        auto *list = child<QListWidget>(&d, "sessionList");
        const auto items = list->findItems(QStringLiteral("core-sw1"), Qt::MatchExactly);
        QVERIFY(!items.isEmpty());
        list->setCurrentItem(items.front());

        // Cancel leaves everything as it is.
        answerRename(QStringLiteral("nope"), false);
        QVERIFY(!d.renameSelected());
        QVERIFY(store.contains(QStringLiteral("core-sw1")));

        // Empty / whitespace-only / reserved / taken names are rejected with a
        // clear message; the original and its password stay put.
        for (const auto &[typed, needle] : std::initializer_list<std::pair<QString, QString>>{
                 {QString(), QStringLiteral("empty")},
                 {QStringLiteral("   "), QStringLiteral("empty")},
                 {QStringLiteral("ssh"), QStringLiteral("reserved")},
                 {QStringLiteral("keep"), QStringLiteral("already exists")},
             }) {
            answerRename(typed);
            QVERIFY(!d.renameSelected());
            QVERIFY2(d.errorText().contains(needle, Qt::CaseInsensitive), qPrintable(d.errorText()));
            QVERIFY(store.contains(QStringLiteral("core-sw1")));
            QVERIFY(vm.vault().secret(QStringLiteral("ssh-password/core-sw1")));
        }

        QString label;
        answerRename(QStringLiteral("lab sw/1"), true, &label);
        QVERIFY(d.renameSelected());
        QVERIFY2(label.contains(QStringLiteral("core-sw1")), qPrintable(label));
        QVERIFY(!store.contains(QStringLiteral("core-sw1")));
        QVERIFY(store.contains(QStringLiteral("lab sw/1")));
        QCOMPARE(store.load(QStringLiteral("lab sw/1"))->host, QStringLiteral("sw1.example.com"));
        QVERIFY(!vm.vault().secret(QStringLiteral("ssh-password/core-sw1")));
        QCOMPARE(QString::fromUtf8(reinterpret_cast<const char *>(vm.vault().secret(QStringLiteral("ssh-password/lab sw/1"))->data()),
                                   int(vm.vault().secret(QStringLiteral("ssh-password/lab sw/1"))->size())),
                 QStringLiteral("s3cret"));
        SessionConfig renamed = *store.load(QStringLiteral("lab sw/1"));
        QCOMPARE(vaultbind::check(vm.vault(), renamed), vaultbind::Status::Match);
        QCOMPARE(groups.load(QStringLiteral("lab"))->members,
                 (QStringList{QStringLiteral("lab sw/1"), QStringLiteral("keep"), QStringLiteral("lab sw/1")}));
        QCOMPARE(list->currentItem()->text(), QStringLiteral("lab sw/1"));
        vm.lock();
    }

    void renameWhileLockedMovesPasswordOnUnlock()
    {
        Vault::setKdfOverrideForTests(1, 8192);
        QTemporaryDir vdir;
        VaultManager &vm = VaultManager::instance();
        vm.setPath(vdir.filePath(QStringLiteral("vault.bin")));
        vm.setAutoLockIntervalMsForTests(0);
        QVERIFY(vm.vault().create(SecureBuffer::fromQString(QStringLiteral("m"))));
        vm.noteUnlocked();
        SessionConfig s = ssh(QStringLiteral("locked"), QStringLiteral("l.example.com"));
        s.useStoredPassword = true;
        QVERIFY(store.save(s));
        QVERIFY(vaultbind::storeSecret(vm.vault(), s, SecureBuffer::fromQString(QStringLiteral("pw"))));
        vm.lock();

        SessionDialog d(store, SessionConfig{});
        auto *list = child<QListWidget>(&d, "sessionList");
        list->setCurrentRow(0);
        answerRename(QStringLiteral("unlocked"));
        QVERIFY(d.renameSelected());
        QVERIFY(store.contains(QStringLiteral("unlocked")));
        QVERIFY(!store.contains(QStringLiteral("locked")));
        QCOMPARE(vaultbind::pendingRenames(vm.vault()),
                 QStringList{QStringLiteral("locked\tunlocked\t") + vaultBindingFor(s)});
        // Password is still under the old key until unlock.
        QVERIFY(vm.vault().unlock(SecureBuffer::fromQString(QStringLiteral("m"))));
        // Still locked as far as entries go until we look? unlock loads them.
        QVERIFY(vm.vault().secret(QStringLiteral("ssh-password/locked")));
        vm.noteUnlocked();
        QVERIFY(vm.lastReconcile().renamed.contains(QStringLiteral("ssh-password/locked")));
        QVERIFY(!vm.vault().secret(QStringLiteral("ssh-password/locked")));
        QCOMPARE(QString::fromUtf8(reinterpret_cast<const char *>(vm.vault().secret(QStringLiteral("ssh-password/unlocked"))->data()),
                                   int(vm.vault().secret(QStringLiteral("ssh-password/unlocked"))->size())),
                 QStringLiteral("pw"));
        QVERIFY(vaultbind::pendingRenames(vm.vault()).isEmpty());
        vm.lock();
    }

    void contextMenuRenamesDuplicatesAndDeletes()
    {
        QVERIFY(store.save(ssh(QStringLiteral("alpha"), QStringLiteral("a.example.com"))));
        QVERIFY(store.save(ssh(QStringLiteral("beta"), QStringLiteral("b.example.com"))));
        SessionDialog d(store, SessionConfig{});
        d.show();
        QVERIFY(QTest::qWaitForWindowExposed(&d));
        auto *list = child<QListWidget>(&d, "sessionList");
        const auto alpha = list->findItems(QStringLiteral("alpha"), Qt::MatchExactly);
        QVERIFY(!alpha.isEmpty());
        list->setCurrentItem(alpha.front());
        QVERIFY(list->findChild<QShortcut *>(QStringLiteral("renameSessionShortcut")));

        // Right-click menu: Rename, Duplicate, Delete (inspect without exec,
        // so the test cannot hang on a modal menu).
        QMenu menu;
        d.fillListMenu(&menu);
        QCOMPARE(menu.actions().size(), 3);
        QVERIFY(menu.findChild<QAction *>(QStringLiteral("renameSession")));
        QVERIFY(menu.findChild<QAction *>(QStringLiteral("duplicateSession")));
        QVERIFY(menu.findChild<QAction *>(QStringLiteral("deleteSessionMenu")));

                QVERIFY(d.duplicateSelected());
        QVERIFY(store.contains(QStringLiteral("alpha copy")));
        QCOMPARE(store.load(QStringLiteral("alpha copy"))->host, QStringLiteral("a.example.com"));
        QVERIFY(store.contains(QStringLiteral("alpha"))); // original kept
        // Duplicate the original again: the next free name is numbered.
        const auto alphaAgain = list->findItems(QStringLiteral("alpha"), Qt::MatchExactly);
        QVERIFY(!alphaAgain.isEmpty());
        list->setCurrentItem(alphaAgain.front());
        QVERIFY(d.duplicateSelected());
        QVERIFY(store.contains(QStringLiteral("alpha copy 2")));

        const auto copy = list->findItems(QStringLiteral("alpha copy"), Qt::MatchExactly);
        QVERIFY(!copy.isEmpty());
        list->setCurrentItem(copy.front());
        answerBox(QStringLiteral("deleteSession"), QStringLiteral("Delete"));
        QVERIFY(d.deleteSelected());
        QVERIFY(!store.contains(QStringLiteral("alpha copy")));
        QVERIFY(store.contains(QStringLiteral("alpha")));
    }

    void duplicateCopiesVaultPasswordWhenUnlocked()
    {
        Vault::setKdfOverrideForTests(1, 8192);
        QTemporaryDir vdir;
        VaultManager &vm = VaultManager::instance();
        vm.setPath(vdir.filePath(QStringLiteral("vault.bin")));
        vm.setAutoLockIntervalMsForTests(0);
        QVERIFY(vm.vault().create(SecureBuffer::fromQString(QStringLiteral("m"))));
        vm.noteUnlocked();
        SessionConfig s = ssh(QStringLiteral("src"), QStringLiteral("src.example.com"));
        s.useStoredPassword = true;
        QVERIFY(store.save(s));
        QVERIFY(vaultbind::storeSecret(vm.vault(), s, SecureBuffer::fromQString(QStringLiteral("copied"))));
        SessionDialog d(store, SessionConfig{});
        child<QListWidget>(&d, "sessionList")->setCurrentRow(0);
        QVERIFY(d.duplicateSelected());
        auto copy = store.load(QStringLiteral("src copy"));
        QVERIFY(copy);
        QVERIFY(copy->useStoredPassword);
        QCOMPARE(QString::fromUtf8(reinterpret_cast<const char *>(vm.vault().secret(QStringLiteral("ssh-password/src copy"))->data()),
                                   int(vm.vault().secret(QStringLiteral("ssh-password/src copy"))->size())),
                 QStringLiteral("copied"));
        // Original kept.
        QCOMPARE(QString::fromUtf8(reinterpret_cast<const char *>(vm.vault().secret(QStringLiteral("ssh-password/src"))->data()),
                                   int(vm.vault().secret(QStringLiteral("ssh-password/src"))->size())),
                 QStringLiteral("copied"));
        vm.lock();

        // While locked, the copy does not claim a stored password.
        SessionDialog d2(store, SessionConfig{});
        const auto items = child<QListWidget>(&d2, "sessionList")->findItems(QStringLiteral("src"), Qt::MatchExactly);
        QVERIFY(!items.isEmpty());
        child<QListWidget>(&d2, "sessionList")->setCurrentItem(items.front());
        QVERIFY(d2.duplicateSelected());
        auto lockedCopy = store.load(QStringLiteral("src copy 2"));
        QVERIFY(lockedCopy);
        QVERIFY(!lockedCopy->useStoredPassword);
        vm.lock();
    }

};

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("zterminal"));
    QApplication::setApplicationName(QStringLiteral("zterminal"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    TstSessionUi t;
    return QTest::qExec(&t, argc, argv);
}

#include "tst_sessionui.moc"
