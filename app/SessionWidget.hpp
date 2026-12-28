#pragma once

#include "AppSettings.hpp"
#include "CommandLine.hpp"
#include "Session.hpp"
#include "SessionStore.hpp"

#include <memory>
#include <optional>

#include <QDateTime>
#include <QElapsedTimer>
#include <QWidget>

class QLabel;
class QPushButton;
class QTimer;

namespace zterminal {

class AskpassServer;
struct CredentialProfile;
class ReconnectScheduler;
class FindBar;
class Pty;
class SerialBackend;
class SessionLog;
class Terminal;
class TerminalView;

// One tab = one independent session (docs/PLAN.md §4.15): its own emulator,
// view, PTY or serial port, log, askpass server, Send Stored Login state and
// paste-confirmation "don't ask again". Layout, top to bottom:
//   [session banner]  red bar with a message and Reconnect (serial errors now;
//                     the keepalive/reconnect work reuses it for "Disconnected")
//   [paste bar]       "Sending paste slowly... [Cancel]" while paced output is queued
//   terminal view
class SessionWidget : public QWidget
{
    Q_OBJECT
public:
    SessionWidget(const LaunchRequest &request, const QStringList &originalArgs, const AppSettings &settings,
                  QWidget *parent = nullptr);
    ~SessionWidget() override;

    // Unattended: a group opening many tabs at once (and Reconnect All). Never
    // pops up the vault unlock dialog or the "stored password belongs to
    // another target" question; ssh just asks in the tab, like an automatic
    // reconnect does.
    enum class StartMode { Interactive, Unattended };
    void startSession(StartMode mode = StartMode::Interactive);
    void restartSession();
    // Stop logging, close the port / end the process (closing the tab).
    void shutdown();
    // A process is running or a serial port is open: closing needs a confirmation.
    bool isLive() const;

    TerminalView *view() const { return m_view; }
    Terminal *terminal() const { return m_term; }
    Pty *pty() const { return m_pty; }
    SerialBackend *serial() const { return m_serial; }
    bool isSerialSession() const;
    QString sessionName() const { return m_saved ? m_saved->name : m_request.displayName(); }
    const std::optional<SessionConfig> &savedSession() const { return m_saved; }
    // The saved session changed on disk (font/scheme override): reload and apply.
    void setSavedSession(const SessionConfig &cfg);
    const LaunchRequest &request() const { return m_request; }
    QStringList originalArgs() const { return m_originalArgs; }

    // Banner (generic: message + Reconnect).
    QWidget *banner() const { return m_banner; }
    QString bannerText() const;
    void showBanner(const QString &text);
    void hideBanner();
    QWidget *pasteBar() const { return m_pasteBar; }

    // Keepalive / reconnect (docs/PLAN.md §4.18). A drop = ssh exiting 255 with
    // a network error, or the serial device going away. The tab keeps its
    // scrollback and log, shows "Disconnected at HH:mm:ss" with Reconnect, and
    // (per saved session) retries with backoff; a serial port reopens when its
    // device (by-id path preferred) comes back. A clean exit never reconnects.
    bool isSshSession() const;
    bool isDisconnected() const { return m_disconnected; }
    QDateTime droppedAt() const { return m_droppedAt; }
    QString dropReason() const { return m_dropReason; }
    bool autoReconnectEnabled() const;
    ReconnectScheduler *reconnectScheduler() const { return m_reconnect; }
    int reconnectCount() const { return m_reconnects; }
    // Serial: the path watched for the device to come back.
    QString serialWatchPath() const { return m_serialWatchPath; }
    bool isWaitingForDevice() const;
    void reconnectNow(StartMode mode = StartMode::Interactive);
    void cancelReconnect();
    // An ssh connection counts as back once it has stayed up this long.
    static void setReconnectStableMsForTests(int ms);
    // Tests: answer the "stored password belongs to another target" prompt
    // without showing it (1 = re-bind and use it, 0 = don't send it, -1 = ask).
    static void setRebindAnswerForTests(int answer);
    // The last line of the output is a password / passphrase / yes-no prompt
    // that is waiting for the user (the tab shows "? " in its title).
    bool needsInput() const { return m_needsInput; }
    // Edit > Find (Ctrl+Shift+F): this tab's find bar under the view.
    FindBar *findBar() const { return m_findBar; }
    void openFind();

    struct Launch {
        QString program;
        QStringList args;
        QString error;
        std::optional<SessionConfig> serial; // set: open this serial port instead of a PTY
    };
    Launch launchCommand() const;
    std::optional<SessionConfig> currentSessionConfig(QString *why = nullptr) const;
    bool saveAs(const QString &name, QString *error = nullptr);

    void applySettings(const AppSettings &s);
    const AppSettings &settings() const { return m_settings; }

    AskpassServer *askpassServer() const { return m_askpass; }
    bool sendStoredLogin();
    bool loginPending() const { return m_loginWait != nullptr; }

    bool startLogging(QString *error = nullptr);
    void stopLogging();
    SessionLog *sessionLog() const { return m_log.get(); }
    bool isLogging() const;

    bool confirmPaste(const QString &text);
    bool pasteConfirmSkipped() const { return m_skipPasteConfirm; }

    // OSC 52 clipboard write for this tab: starts as the saved session says
    // (else off); Session > Let Programs Set the Clipboard changes the tab only.
    // Writes count only while this is the visible tab of the active window.
    bool clipboardWriteAllowed() const;
    void setClipboardWriteAllowed(bool on);
    // A program looping OSC 52 causes at most one clipboard change per interval.
    static constexpr int kClipboardWriteIntervalMs = 100;

    // Beeps actually played for BEL (throttled to one per kBellIntervalMs).
    int beepCount() const { return m_beeps; }
    static constexpr int kBellIntervalMs = 250;

signals:
    void titleChanged();         // program title (OSC 0/2) or session name changed
    void loggingChanged(bool on);
    void pendingChanged(qint64 remaining);
    void contextMenuRequested(const QPoint &globalPos);
    void needsInputChanged(bool waiting);
    void clipboardWriteAllowedChanged(bool on);
    void statusNote(const QString &text); // brief, for the status bar

private:
    void onClipboardWrite(const QString &text, bool clipboard, bool primary);
    void applyClipboardWrite();
    bool mayWriteClipboardNow() const;
    QTimer *m_clipWriteTimer = nullptr;
    QString m_clipWriteText;    // newest OSC 52 text per target, not applied yet
    QString m_primaryWriteText;
    QElapsedTimer m_lastBell;
    int m_beeps = 0;
    void launchPty(const QString &program, const QStringList &args, const QSize &grid, const QStringList &env,
                   const QString &label);
    void onSessionFinished(int exitCode, bool crashed);
    void setNeedsInput(bool waiting);
    void markDisconnected(const QString &reason);
    void markReconnected();
    void updateDisconnectBanner(const QString &note = {});
    void onAttemptDue(int attempt);
    void checkDeviceBack();
    void resetModesForReconnect();
    QStringList prepareStoredPasswordFor(bool mayPrompt, SessionConfig *effectiveSsh = nullptr);
    // The vault entry for cfg (the caller's checked *m_saved) must be bound to
    // its current target. On a mismatch (or an unbound secret) asks before
    // re-binding, if allowed.
    bool storedPasswordBindingOk(const SessionConfig &cfg, bool mayPrompt, const QString &what);
    // May this credential profile's password go to cfg's target (profile
    // defaults applied)? Asks before the first use for a new target, if allowed.
    bool profileTargetOk(const CredentialProfile &profile, const SessionConfig &cfg, bool mayPrompt);
    void onSerialDisconnected(const QString &reason);
    void updatePasteBar(qint64 remaining);
    QStringList prepareStoredPassword();
    void onSerialData(const QByteArray &d);
    void finishLogin(bool sendPassword);
    void logOutput(const QByteArray &d, bool fromPty);

    LaunchRequest m_request;
    QStringList m_originalArgs;
    std::optional<SessionConfig> m_saved;
    SessionStore m_store;
    AppSettings m_settings;
    Terminal *m_term = nullptr;
    Pty *m_pty = nullptr;
    SerialBackend *m_serial = nullptr;
    QWidget *m_banner = nullptr;
    QLabel *m_bannerText = nullptr;
    QPushButton *m_reconnectButton = nullptr;
    QPushButton *m_cancelReconnectButton = nullptr;
    ReconnectScheduler *m_reconnect = nullptr;
    QTimer *m_stable = nullptr;      // ssh: up long enough = reconnected
    QTimer *m_deviceWatch = nullptr; // serial: poll for the device node
    QByteArray m_ptyTail;            // last output, to classify an ssh exit
    bool m_disconnected = false;
    bool m_userStop = false;         // Restart Session terminated the process
    bool m_needsInput = false;
    bool m_autoAttempt = false;      // the running attempt was started by the scheduler
    QDateTime m_droppedAt;
    QString m_dropReason;
    QString m_serialWatchPath;
    int m_reconnects = 0;
    QWidget *m_pasteBar = nullptr;
    QLabel *m_pasteText = nullptr;
    TerminalView *m_view = nullptr;
    FindBar *m_findBar = nullptr;
    AskpassServer *m_askpass = nullptr;
    QString m_askpassHelper;
    quint64 m_startGeneration = 0; // bumped by each deferred start and by shutdown()
    QByteArray m_serialTail; // last bytes received (prompt detection for Send Stored Login)
    QTimer *m_loginWait = nullptr;
    std::unique_ptr<SessionLog> m_log;
    bool m_skipPasteConfirm = false;
};

} // namespace zterminal
