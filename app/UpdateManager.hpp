#pragma once

#include "MacUpdate.hpp"
#include "Update.hpp"
#include "RestoreFile.hpp"
#include "UpdateChecker.hpp"

#include <QObject>
#include <QPointer>
#include <QStringList>

#include <functional>
#include <memory>

class QProcess;
class QProgressDialog;
class QThread;
#include <QTemporaryDir>
class QWidget;

namespace zterminal {

class MainWindow;
class UpdateDialog;

// One per process: Help > Check for Updates, the automatic check shortly
// after startup (Preferences, at most once a day), the dialog and the install:
// download package + SHA256SUMS -> verify -> install (Linux: pkexec apt; macOS: replace the app bundle) -> restart.
// Every dialog is opened non-modally-blocking (open(), not exec()) so the flow
// is testable; objectNames: updateDialog, updateProgress, updateMessage,
// updateRestart.
class UpdateManager : public QObject
{
    Q_OBJECT
public:
    enum class Stage { Idle, Checking, Offering, Downloading, Installing, Done };
    Q_ENUM(Stage)

    static UpdateManager &instance();
    ~UpdateManager() override;

    // Help > Check for Updates: always reports (latest / error / dialog).
    void checkNow(QWidget *parent);
    // Called once from main(): after delayMs, checks quietly if enabled and due.
    void scheduleStartupCheck(QWidget *parent, int delayMs = 3000);
    // The startup decision, without the timer (tests).
    bool startupCheckIfDue(QWidget *parent);

    Stage stage() const { return m_stage; }
    UpdateChecker *checker() const { return m_checker; }
    const ReleaseInfo &lastRelease() const { return m_release; }
    QString lastMessage() const { return m_lastMessage; }

    // Tests: the version we pretend to run (default kVersionString).
    void setCurrentVersionForTests(const QString &v) { m_currentVersion = v; }
    // Tests: run this program instead of `pkexec apt install -y <deb>`; the
    // staged package's absolute path is appended to args. Also skips the
    // /usr/bin check.
    void setInstallerForTests(const QString &program, const QStringList &args);
    // Tests: called instead of relaunching + quitting.
    void setRestartHandlerForTests(std::function<void()> fn) { m_restartHandler = std::move(fn); }
    void resetForTests();
    // Tests: enable the macOS installer with a test bundle and command runner.
    void setMacInstallerForTests(bool on, const QString &bundle = QString(), macupdate::Runner runner = {});

    // The install command for a downloaded package (program, args); exposed for tests.
    // Absolute paths only: {"/usr/bin/pkexec", "/usr/bin/apt", "install", "-y", <absolute .deb path>}.
    static QStringList installCommand(const QString &debPath);
    // The install command for the package kind: the apt command above for Deb / None, and
    // {"/usr/bin/pkexec", "/usr/bin/pacman", "-U", "--noconfirm", <absolute .pkg.tar.zst path>} for Arch.
    static QStringList installCommand(const QString &packagePath, LinuxPackageKind kind);
    // Why a Linux update can't be installed in place, or empty when it can:
    // the running binary isn't /usr/bin/zterminal (a ~/.local or build-tree
    // copy isn't the one the package manager updates), or pkexec / the
    // package manager (apt or pacman) is missing.
    static QString linuxInstallBlocker(LinuxPackageKind kind, const QString &runningBinary, bool pkexecAvailable,
                                       bool packageManagerAvailable);
    // Why the installer failed, from its exit status (pkexec: 126 dismissed,
    // 127 not authorised).
    static QString installerFailureReason(LinuxPackageKind kind, int exitCode, bool crashed, const QString &output);
    // Tests: pretend this is the running binary's path (empty: the real one).
    void setRunningBinaryForTests(const QString &path) { m_runningBinary = path; }
    // Copies the verified package into a fresh private (0700) directory and
    // re-checks its SHA-256 against `sha256` right before it is handed to the
    // installer. Returns the copy's absolute path, or empty (with *error).
    static QString stageVerifiedPackage(const QString &path, const QString &sha256, QTemporaryDir &into,
                                        QString *error);
    // Total live sessions in every open zterminal window of this process.
    static int liveSessionCount(int *windows = nullptr);
    // Every MainWindow with every tab's launch arguments, for the restart.
    static QList<RestoreWindow> restorePlan();
    // Opens the planned windows (started, current tab selected); returns the
    // first one, or nullptr if there was nothing to open.
    static MainWindow *openRestored(const QList<RestoreWindow> &windows);

signals:
    void stageChanged(zterminal::UpdateManager::Stage stage);
    void checkFinished(bool offered);
    void installFinished(bool ok, const QString &message);

private:
    explicit UpdateManager(QObject *parent = nullptr);
    void startCheck(QWidget *parent, bool manual);
    void onCheckFinished(const UpdateChecker::Result &r);
    void offer();
    void startDownload();
    void onDownloadFinished(bool ok, const QString &debPath, const QString &error);
    void runInstaller();
    void runMacInstaller(const QString &staged);
    void finishMacInstall(const macupdate::Result &result);
    void openMacDiskImage(const QString &why);
    void restartMac();
    void stopMacThread();
    void onInstallerFinished(int exitCode, bool crashed);
    void offerRestart();
    void restart();
    void fallback(const QString &why);
    void message(const QString &title, const QString &text, bool warning);
    void setStage(Stage s);

    UpdateChecker *m_checker;
    UpdateDownloader *m_downloader;
    QPointer<QWidget> m_parent;
    QPointer<QProgressDialog> m_progress;
    QProcess *m_installer = nullptr;
    std::unique_ptr<QTemporaryDir> m_tmp;
    std::unique_ptr<QTemporaryDir> m_installDir; // private copy handed to the installer
    ReleaseInfo m_release;
    QString m_debPath;
    QString m_currentVersion;
    QString m_lastMessage;
    QString m_runningBinary;
    LinuxPackageKind m_installKind = LinuxPackageKind::Deb;
    QString m_testProgram;
    QStringList m_testArgs;
    std::function<void()> m_restartHandler;
    Stage m_stage = Stage::Idle;
    bool m_manual = false;
    bool m_startupScheduled = false;
    bool m_macForTests = false;
    QString m_macBundleForTests;
    macupdate::Runner m_macRunnerForTests;
    QThread *m_macThread = nullptr;
    std::shared_ptr<macupdate::Control> m_macControl;
    QString m_macUpdatedBundle;
};

} // namespace zterminal
