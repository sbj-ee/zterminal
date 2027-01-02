#include "UpdateManager.hpp"

#include <QtGlobal>

#include "MainWindow.hpp"
#include "UpdateDialog.hpp"
#include "version.hpp"

#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QThread>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>

#include <exception>

namespace zterminal {

namespace {
const QString kInstalledBinary = QStringLiteral("/usr/bin/zterminal");
// Absolute paths: never whatever "pkexec"/"apt" $PATH finds first.
const QString kPkexec = QStringLiteral("/usr/bin/pkexec");
const QString kApt = QStringLiteral("/usr/bin/apt");
const QString kPacman = QStringLiteral("/usr/bin/pacman");

bool isArch(LinuxPackageKind kind)
{
    return kind == LinuxPackageKind::Arch;
}
} // namespace

UpdateManager &UpdateManager::instance()
{
    static UpdateManager *m = new UpdateManager(qApp);
    return *m;
}

UpdateManager::UpdateManager(QObject *parent)
    : QObject(parent)
    , m_checker(new UpdateChecker(this))
    , m_downloader(new UpdateDownloader(this))
    , m_currentVersion(QString::fromLatin1(kVersionString))
{
    connect(m_checker, &UpdateChecker::finished, this, &UpdateManager::onCheckFinished);
    connect(m_downloader, &UpdateDownloader::finished, this, &UpdateManager::onDownloadFinished);
    connect(qApp, &QCoreApplication::aboutToQuit, this, &UpdateManager::stopMacThread);
    connect(m_downloader, &UpdateDownloader::progress, this, [this](const QString &name, qint64 got, qint64 total) {
        if (!m_progress) {
            return;
        }
        m_progress->setLabelText(QStringLiteral("Downloading %1\u2026").arg(name));
        if (total > 0) {
            m_progress->setMaximum(1000);
            m_progress->setValue(int(got * 1000 / total));
        } else {
            m_progress->setMaximum(0); // busy
        }
    });
}

UpdateManager::~UpdateManager()
{
    stopMacThread();
}

void UpdateManager::stopMacThread()
{
    if (!m_macThread) {
        return;
    }
    QThread *thread = m_macThread;
    m_macThread = nullptr;
    if (m_macControl) {
        std::lock_guard<std::mutex> guard(m_macControl->mutex);
        m_macControl->canceled = true;
    }
    disconnect(thread, nullptr, this, nullptr);
    thread->wait();
    delete thread;
}

void UpdateManager::setMacInstallerForTests(bool on, const QString &bundle, macupdate::Runner runner)
{
    m_macForTests = on;
    m_macBundleForTests = bundle;
    m_macRunnerForTests = std::move(runner);
}

void UpdateManager::setStage(Stage s)
{
    if (m_stage != s) {
        m_stage = s;
        emit stageChanged(s);
    }
}

void UpdateManager::setInstallerForTests(const QString &program, const QStringList &args)
{
    m_testProgram = program;
    m_testArgs = args;
}

void UpdateManager::resetForTests()
{
    stopMacThread();
    m_macForTests = false;
    m_macBundleForTests.clear();
    m_macRunnerForTests = {};
    m_macUpdatedBundle.clear();
    m_checker->abort();
    m_downloader->cancel();
    m_tmp.reset();
    m_installDir.reset();
    m_release = {};
    m_debPath.clear();
    m_lastMessage.clear();
    m_startupScheduled = false;
    m_stage = Stage::Idle;
}

QStringList UpdateManager::installCommand(const QString &debPath)
{
    // An absolute path makes apt treat the argument as a file, not a package name.
    return {kPkexec, kApt, QStringLiteral("install"), QStringLiteral("-y"), QFileInfo(debPath).absoluteFilePath()};
}

QStringList UpdateManager::installCommand(const QString &packagePath, LinuxPackageKind kind)
{
    if (isArch(kind)) {
        // -U installs a local package file; --noconfirm answers pacman's prompts.
        return {kPkexec, kPacman, QStringLiteral("-U"), QStringLiteral("--noconfirm"),
                QFileInfo(packagePath).absoluteFilePath()};
    }
    return installCommand(packagePath);
}

QString UpdateManager::linuxInstallBlocker(LinuxPackageKind kind, const QString &runningBinary, bool pkexecAvailable,
                                           bool packageManagerAvailable)
{
    if (runningBinary != kInstalledBinary) {
        if (isArch(kind)) {
            return QStringLiteral("This zterminal (%1) wasn't installed from the Arch package, so the package can't be "
                                  "installed in its place automatically.")
                .arg(runningBinary);
        }
        return QStringLiteral("This zterminal (%1) wasn't installed from the .deb, so the package can't be "
                              "installed in its place automatically.")
            .arg(runningBinary);
    }
    if (!pkexecAvailable || !packageManagerAvailable) {
        return isArch(kind)
            ? QStringLiteral("pkexec or pacman isn't available, so the package can't be installed from here.")
            : QStringLiteral("pkexec or apt isn't available, so the package can't be installed from here.");
    }
    return {};
}

QString UpdateManager::installerFailureReason(LinuxPackageKind kind, int exitCode, bool crashed, const QString &output)
{
    Q_UNUSED(crashed);
    if (exitCode == 126) {
        return QStringLiteral("The password prompt was dismissed, so nothing was installed.");
    }
    if (exitCode == 127) {
        return QStringLiteral("Not authorised to install packages (pkexec exit 127).");
    }
    QString why = QStringLiteral("%1 couldn't install the package (exit %2).")
                      .arg(isArch(kind) ? QStringLiteral("pacman") : QStringLiteral("apt"))
                      .arg(exitCode);
    if (!output.isEmpty()) {
        why += QLatin1Char('\n') + output.right(600);
    }
    return why;
}

QString UpdateManager::stageVerifiedPackage(const QString &path, const QString &sha256, QTemporaryDir &into,
                                            QString *error)
{
    auto fail = [error](const QString &why) {
        if (error) {
            *error = why;
        }
        return QString();
    };
    if (!into.isValid()) {
        return fail(QStringLiteral("Couldn't create a private folder for the package."));
    }
    // QTemporaryDir creates it 0700; make sure.
    QFile::setPermissions(into.path(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    const QString dest = QDir(into.path()).filePath(QFileInfo(path).fileName());
    if (!QFile::copy(path, dest)) {
        return fail(QStringLiteral("Couldn't copy the package to %1.").arg(into.path()));
    }
    QFile::setPermissions(dest, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup
                                    | QFileDevice::ReadOther);
    if (sha256.isEmpty() || sha256OfFile(dest) != sha256.toLower()) {
        QFile::remove(dest);
        return fail(QStringLiteral("The package changed after it was verified, so it was not installed."));
    }
    return QFileInfo(dest).absoluteFilePath();
}

int UpdateManager::liveSessionCount(int *windows)
{
    int live = 0;
    int wins = 0;
    for (QWidget *w : QApplication::topLevelWidgets()) {
        if (auto *mw = qobject_cast<MainWindow *>(w)) {
            const int n = mw->liveTabCount();
            live += n;
            wins += n > 0 ? 1 : 0;
        }
    }
    if (windows) {
        *windows = wins;
    }
    return live;
}

void UpdateManager::checkNow(QWidget *parent)
{
    startCheck(parent, true);
}

void UpdateManager::scheduleStartupCheck(QWidget *parent, int delayMs)
{
    if (m_startupScheduled) {
        return; // once per process, however many windows open
    }
    m_startupScheduled = true;
    QPointer<QWidget> p(parent);
    QTimer::singleShot(delayMs, this, [this, p]() {
        if (p) {
            startupCheckIfDue(p);
        }
    });
}

bool UpdateManager::startupCheckIfDue(QWidget *parent)
{
    const AppSettings settings = AppSettings::load();
    const UpdateState state = UpdateState::load();
    if (!UpdatePolicy::shouldCheckAtStartup(settings.checkForUpdatesOnStartup, state,
                                            QDateTime::currentDateTimeUtc())) {
        return false;
    }
    startCheck(parent, false);
    return true;
}

void UpdateManager::startCheck(QWidget *parent, bool manual)
{
    if (m_stage != Stage::Idle && m_stage != Stage::Done) {
        if (manual && m_stage == Stage::Checking) {
            m_manual = true; // a quiet startup check becomes a reported one
            m_parent = parent;
        }
        return;
    }
    m_parent = parent;
    m_manual = manual;
    if (!m_macUpdatedBundle.isEmpty()) {
        if (manual) {
            message(QStringLiteral("Check for Updates"),
                    QStringLiteral("An update was installed. Restart zterminal to use the new version."), false);
        }
        return;
    }
    setStage(Stage::Checking);
    m_checker->check();
}

void UpdateManager::onCheckFinished(const UpdateChecker::Result &r)
{
    if (!m_manual) {
        // Count the attempt even if it failed, so a flaky network or a rate
        // limit doesn't turn into a request at every startup.
        UpdateState st = UpdateState::load();
        st.lastCheck = QDateTime::currentDateTimeUtc();
        st.save();
    }
    setStage(Stage::Idle);
    if (r.outcome != UpdateChecker::Outcome::Release) {
        m_lastMessage = r.error;
        if (m_manual) {
            message(QStringLiteral("Check for Updates"), r.error, r.outcome == UpdateChecker::Outcome::Error);
        }
        emit checkFinished(false);
        return;
    }
    m_release = r.release;
    if (!UpdatePolicy::shouldOffer(m_release, m_currentVersion, UpdateState::load(), m_manual)) {
        m_lastMessage = QStringLiteral("You're running the latest version of zterminal (%1).").arg(m_currentVersion);
        if (m_manual) {
            if (isNewerVersion(m_currentVersion, m_release.tag)) {
                m_lastMessage = QStringLiteral("You're running zterminal %1, newer than the latest release (%2).")
                                    .arg(m_currentVersion, m_release.tag);
            }
            message(QStringLiteral("Check for Updates"), m_lastMessage, false);
        }
        emit checkFinished(false);
        return;
    }
    offer();
    emit checkFinished(true);
}

void UpdateManager::offer()
{
    setStage(Stage::Offering);
    auto *dlg = new UpdateDialog(m_release, m_currentVersion, m_parent);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    connect(dlg, &QDialog::finished, this, [this](int result) {
        if (result == UpdateDialog::Skip) {
            UpdateState st = UpdateState::load();
            st.skippedVersion = m_release.tag;
            st.save();
            setStage(Stage::Idle);
        } else if (result == UpdateDialog::Install) {
            startDownload();
        } else {
            setStage(Stage::Idle);
        }
    });
    dlg->open();
}

void UpdateManager::startDownload()
{
    m_tmp = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/zterminal-update-XXXXXX"));
    if (!m_tmp->isValid()) {
        message(QStringLiteral("Update"), QStringLiteral("Couldn't create a temporary folder for the download."), true);
        setStage(Stage::Idle);
        return;
    }
    setStage(Stage::Downloading);
    m_progress = new QProgressDialog(QStringLiteral("Downloading\u2026"), QStringLiteral("Cancel"), 0, 0, m_parent);
    m_progress->setObjectName(QStringLiteral("updateProgress"));
    m_progress->setWindowTitle(QStringLiteral("Updating zterminal"));
    m_progress->setAttribute(Qt::WA_DeleteOnClose);
    m_progress->setAutoClose(false);
    m_progress->setAutoReset(false);
    m_progress->setMinimumDuration(0);
    connect(m_progress, &QProgressDialog::canceled, m_downloader, &UpdateDownloader::cancel);
    m_progress->open();
    m_downloader->start(m_release, m_tmp->path());
}

void UpdateManager::onDownloadFinished(bool ok, const QString &debPath, const QString &error)
{
    if (m_progress) {
        m_progress->disconnect(m_downloader);
        m_progress->close();
    }
    if (!ok) {
        m_tmp.reset();
        setStage(Stage::Idle);
        m_lastMessage = error;
        if (error != QLatin1String("Download cancelled.")) {
            message(QStringLiteral("Update Not Installed"), error, true);
        }
        emit installFinished(false, error);
        return;
    }
    m_debPath = debPath;
    runInstaller();
}

void UpdateManager::runInstaller()
{
    const QString pkgName = QFileInfo(m_debPath).fileName();
    m_installKind = linuxPackageKind();
    // Hand the installer a private copy, re-verified against the signed hash
    // at the last moment.
    m_installDir = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/zterminal-install-XXXXXX"));
    QString stageError;
    const QString staged = stageVerifiedPackage(m_debPath, m_downloader->verifiedSha256(), *m_installDir, &stageError);
    if (staged.isEmpty()) {
        m_installDir.reset();
        m_tmp.reset();
        setStage(Stage::Idle);
        m_lastMessage = stageError;
        message(QStringLiteral("Update Not Installed"), stageError, true);
        emit installFinished(false, stageError);
        return;
    }
    QString program;
    QStringList args;
    m_installKind = linuxPackageKind();
    if (!m_testProgram.isEmpty()) {
        program = m_testProgram;
        args = m_testArgs;
        args << staged;
    } else {
#if defined(Q_OS_MACOS)
        runMacInstaller(staged);
        return;
#else
        if (m_macForTests) {
            runMacInstaller(staged);
            return;
        }
        // Debian/Ubuntu: pkexec apt install; Arch (Omarchy): pkexec pacman -U.
        m_installKind = linuxPackageKind();
        const QStringList cmd = installCommand(staged, m_installKind);
        // Only replace a packaged install; a build-tree, ~/.local or /usr/local
        // binary wouldn't be the one apt / pacman updates.
        const QString running =
            m_runningBinary.isEmpty() ? QCoreApplication::applicationFilePath() : m_runningBinary;
        const QString blocker = linuxInstallBlocker(m_installKind, running, QFileInfo(cmd.at(0)).isExecutable(),
                                                    QFileInfo(cmd.at(1)).isExecutable());
        if (!blocker.isEmpty()) {
            fallback(blocker);
            return;
        }
        program = cmd.at(0);
        args = cmd.mid(1);
#endif
    }
    setStage(Stage::Installing);
    m_progress = new QProgressDialog(
        QStringLiteral("Installing %1\u2026\nEnter your password in the system prompt.").arg(pkgName), QString(), 0, 0,
        m_parent);
    m_progress->setObjectName(QStringLiteral("updateProgress"));
    m_progress->setWindowTitle(QStringLiteral("Updating zterminal"));
    m_progress->setAttribute(Qt::WA_DeleteOnClose);
    m_progress->setMinimumDuration(0);
    m_progress->setCancelButton(nullptr);
    m_progress->open();

    m_installer = new QProcess(this);
    m_installer->setWorkingDirectory(m_installDir->path());
    m_installer->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_installer, &QProcess::finished, this, [this](int code, QProcess::ExitStatus st) {
        onInstallerFinished(code, st == QProcess::CrashExit);
    });
    connect(m_installer, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            onInstallerFinished(127, false);
        }
    });
    m_installer->start(program, args); // argv list, no shell
}

void UpdateManager::openMacDiskImage(const QString &why)
{
    // Keep the verified download for a manual install, even after quitting.
    const QString dmg = m_debPath;
    if (m_tmp) {
        m_tmp->setAutoRemove(false);
    }
    m_installDir.reset();
    if (dmg.isEmpty() || !QDesktopServices::openUrl(QUrl::fromLocalFile(dmg))) {
        const QString problem = QStringLiteral("Couldn't open %1. Open it from Finder and drag zterminal.app to "
                                               "Applications.")
                                    .arg(dmg);
        fallback(why.isEmpty() ? problem : why + QLatin1Char('\n') + problem);
        return;
    }
    setStage(Stage::Done);
    m_lastMessage = QStringLiteral("zterminal couldn't replace itself: %1\n\n").arg(why)
                    + QStringLiteral("zterminal %1 was downloaded and verified. The disk image is open — drag "
                                     "zterminal.app to Applications, then quit and reopen zterminal.")
                          .arg(m_release.tag);
    message(QStringLiteral("Update Ready"), m_lastMessage, false);
    emit installFinished(true, m_lastMessage);
}

void UpdateManager::runMacInstaller(const QString &staged)
{
    setStage(Stage::Installing);
    const QString bundle =
        m_macForTests ? m_macBundleForTests : macupdate::bundleOf(QCoreApplication::applicationFilePath());
    if (const QString why = macupdate::whyNot(bundle); !why.isEmpty()) {
        openMacDiskImage(why);
        return;
    }

    macupdate::Request request;
    request.dmg = staged;
    request.sha256 = m_downloader->verifiedSha256();
    request.bundle = bundle;
    request.releaseVersion = m_release.versionString();
    request.currentVersion = m_currentVersion;
    request.tempRoot = QDir::tempPath();
    request.systemVersion = QSysInfo::productVersion();

    m_progress = new QProgressDialog(
        QStringLiteral("Installing %1\u2026").arg(QFileInfo(m_debPath).fileName()), QString(), 0, 0, m_parent);
    m_progress->setObjectName(QStringLiteral("updateProgress"));
    m_progress->setWindowTitle(QStringLiteral("Updating zterminal"));
    m_progress->setAttribute(Qt::WA_DeleteOnClose);
    m_progress->setMinimumDuration(0);
    m_progress->setCancelButton(nullptr);
    m_progress->open();

    struct Job {
        macupdate::Result result;
    };
    auto job = std::make_shared<Job>();
    m_macControl = std::make_shared<macupdate::Control>();
    const auto control = m_macControl;
    const macupdate::Runner runner = m_macForTests ? m_macRunnerForTests : macupdate::Runner();
    QThread *thread = QThread::create([job, request, runner, control] {
        try {
            job->result = macupdate::install(request, runner, {}, control);
        } catch (const std::exception &e) {
            job->result.error = QString::fromLocal8Bit(e.what());
        } catch (...) {
            job->result.error = QStringLiteral("The update stopped unexpectedly.");
        }
    });
    m_macThread = thread;
    connect(thread, &QThread::finished, this, [this, thread, job, bundle] {
        thread->wait();
        if (m_macThread == thread) {
            m_macThread = nullptr;
        }
        thread->deleteLater();
        m_macControl.reset();
        if (job->result.installed) {
            m_macUpdatedBundle = bundle;
        }
        finishMacInstall(job->result);
    });
    thread->start();
}

void UpdateManager::finishMacInstall(const macupdate::Result &result)
{
    if (m_progress) {
        m_progress->close();
        m_progress = nullptr;
    }
    if (result.packageChanged) {
        m_installDir.reset();
        m_tmp.reset();
        setStage(Stage::Idle);
        m_lastMessage = result.error + QStringLiteral(" Nothing was installed.");
        message(QStringLiteral("Update Not Installed"), m_lastMessage, true);
        emit installFinished(false, m_lastMessage);
        return;
    }
    if (!result.installed) {
        openMacDiskImage(result.error);
        return;
    }
    setStage(Stage::Done);
    m_lastMessage = QStringLiteral("zterminal %1 was installed.").arg(m_release.tag);
    m_installDir.reset();
    // Keep the downloaded package until restart, in case the new version can't
    // start and the user needs to install it manually.
    emit installFinished(true, m_lastMessage);
    offerRestart();
}

void UpdateManager::restartMac()
{
    const QString bundle = m_macUpdatedBundle;
    const QList<RestoreWindow> plan = restorePlan();
    const QString file = plan.isEmpty() ? QString() : writeRestoreFile(plan);
    const macupdate::Command command = macupdate::restartCommand(bundle, file);
    const macupdate::Output launched = macupdate::runCommand(command);
    if (launched.ok) {
        m_tmp.reset();
        QCoreApplication::exit(0);
        return;
    }
    if (!file.isEmpty()) {
        QFile::remove(file);
    }
    QString error;
    const bool restored = macupdate::rollback(bundle, &error);
    const QString why = QStringLiteral("zterminal was updated, but %1 couldn't be started.").arg(bundle);
    if (restored) {
        m_macUpdatedBundle.clear();
        openMacDiskImage(why + QStringLiteral(" The previous version was restored."));
    } else {
        m_lastMessage = why + QLatin1Char(' ') + error + QStringLiteral(" Start zterminal again manually.");
        message(QStringLiteral("Restart zterminal"), m_lastMessage, true);
    }
}

void UpdateManager::onInstallerFinished(int exitCode, bool crashed)
{
    if (!m_installer) {
        return;
    }
    const QString output = QString::fromLocal8Bit(m_installer->readAll()).trimmed();
    m_installer->deleteLater();
    m_installer = nullptr;
    if (m_progress) {
        m_progress->close();
    }
    if (crashed || exitCode != 0) {
        fallback(installerFailureReason(m_installKind, exitCode, crashed, output));
        return;
    }
    setStage(Stage::Done);
    m_lastMessage = QStringLiteral("zterminal %1 was installed.").arg(m_release.tag);
    m_tmp.reset(); // remove the downloaded package
    m_installDir.reset();
    emit installFinished(true, m_lastMessage);
    offerRestart();
}

void UpdateManager::offerRestart()
{
    int windows = 0;
    const int live = liveSessionCount(&windows);
    QString text = QStringLiteral("zterminal %1 was installed. Restart zterminal now to use it?").arg(m_release.tag);
    if (live > 0) {
        text += QStringLiteral("\n\nWarning: %1 open in %2 will be closed. Every window and tab is reopened, but "
                               "connections start over.")
                    .arg(live == 1 ? QStringLiteral("1 live session is") : QStringLiteral("%1 live sessions are").arg(live),
                         windows == 1 ? QStringLiteral("1 window") : QStringLiteral("%1 windows").arg(windows));
    }
    auto *box = new QMessageBox(live > 0 ? QMessageBox::Warning : QMessageBox::Question,
                                QStringLiteral("Restart zterminal"), text, QMessageBox::NoButton, m_parent);
    box->setObjectName(QStringLiteral("updateRestart"));
    box->setAttribute(Qt::WA_DeleteOnClose);
    QPushButton *restartBtn = box->addButton(QStringLiteral("&Restart Now"), QMessageBox::AcceptRole);
    restartBtn->setObjectName(QStringLiteral("restartNow"));
    QPushButton *laterBtn = box->addButton(QStringLiteral("&Later"), QMessageBox::RejectRole);
    laterBtn->setObjectName(QStringLiteral("restartLater"));
    box->setDefaultButton(live > 0 ? laterBtn : restartBtn);
    connect(box, &QMessageBox::buttonClicked, this, [this, restartBtn](QAbstractButton *b) {
        if (b == restartBtn) {
            if (!m_macUpdatedBundle.isEmpty()) {
                // macOS may refuse to quit while a dialog is still closing.
                QTimer::singleShot(0, this, &UpdateManager::restart);
            } else {
                restart();
            }
        }
    });
    box->open();
}

QList<RestoreWindow> UpdateManager::restorePlan()
{
    QList<RestoreWindow> plan;
    for (QWidget *w : QApplication::topLevelWidgets()) {
        auto *mw = qobject_cast<MainWindow *>(w);
        if (!mw || mw->tabCount() == 0) {
            continue;
        }
        RestoreWindow rw;
        for (int i = 0; i < mw->tabCount(); ++i) {
            const QStringList args = mw->sessionAt(i) ? mw->sessionAt(i)->originalArgs() : QStringList{};
            if (!isRestorableTab(args)) {
                continue;
            }
            if (i == mw->tabs()->currentIndex()) {
                rw.current = int(rw.tabs.size());
            }
            rw.tabs << args;
        }
        if (!rw.tabs.isEmpty()) {
            plan << rw;
        }
    }
    return plan;
}

MainWindow *UpdateManager::openRestored(const QList<RestoreWindow> &windows)
{
    MainWindow *first = nullptr;
    for (const RestoreWindow &rw : windows) {
        if (rw.tabs.isEmpty()) {
            continue;
        }
        auto *w = new MainWindow(parseCommandLine(rw.tabs.front()), rw.tabs.front());
        w->setAttribute(Qt::WA_DeleteOnClose);
        w->show();
        w->startSession();
        for (int i = 1; i < rw.tabs.size(); ++i) {
            w->addTab(parseCommandLine(rw.tabs.at(i)), rw.tabs.at(i), /*start=*/true, /*activate=*/false);
        }
        w->tabs()->setCurrentIndex(qBound(0, rw.current, w->tabCount() - 1));
        if (!first) {
            first = w;
        }
    }
    return first;
}

void UpdateManager::restart()
{
    if (m_restartHandler) {
        m_restartHandler();
        return;
    }
    if (!m_macUpdatedBundle.isEmpty()) {
        restartMac();
        return;
    }
    // One new process reopening every window with all of its tabs.
    const QList<RestoreWindow> plan = restorePlan();
    const QString file = plan.isEmpty() ? QString() : writeRestoreFile(plan);
    if (file.isEmpty() || !QProcess::startDetached(kInstalledBinary, {QStringLiteral("--restore"), file})) {
        if (!file.isEmpty()) {
            QFile::remove(file);
        }
        QProcess::startDetached(kInstalledBinary, {});
    }
    QCoreApplication::exit(0);
}

void UpdateManager::fallback(const QString &why)
{
    setStage(Stage::Idle);
    if (m_tmp) {
        m_tmp->setAutoRemove(false); // keep the verified package for a manual install
    }
#if defined(Q_OS_MACOS)
    const QString text =
        QStringLiteral("%1\n\nThe verified package is at:\n%2\n\nOpen the .dmg and drag zterminal.app to "
                       "Applications.\n\nOpening the release page.")
            .arg(why, m_debPath);
#else
    const QString manual = m_installKind == LinuxPackageKind::Arch ? QStringLiteral("sudo pacman -U %2")
                                                                   : QStringLiteral("sudo apt install %2");
    const QString text =
        (QStringLiteral("%1\n\nThe verified package is at:\n%2\n\nInstall it with:\n") + manual
         + QStringLiteral("\n\nOpening the release page."))
            .arg(why, m_debPath);
#endif
    m_lastMessage = text;
    if (isTrustedReleasePageUrl(m_release.htmlUrl) && m_testProgram.isEmpty()) {
        QDesktopServices::openUrl(QUrl(m_release.htmlUrl));
    }
    message(QStringLiteral("Update Not Installed"), text, true);
    emit installFinished(false, text);
}

void UpdateManager::message(const QString &title, const QString &text, bool warning)
{
    m_lastMessage = text;
    auto *box = new QMessageBox(warning ? QMessageBox::Warning : QMessageBox::Information, title, text,
                                QMessageBox::Ok, m_parent);
    box->setObjectName(QStringLiteral("updateMessage"));
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setTextInteractionFlags(Qt::TextSelectableByMouse);
    box->open();
}

} // namespace zterminal
