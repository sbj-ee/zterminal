// PTY backend: output, exit codes, window size (TIOCSWINSZ), TERM/COLORTERM,
// home cwd + HOME, login shell for the default shell.
#include "Pty.hpp"

#include <QDir>
#include <QElapsedTimer>
#include <QTimer>
#include <QSignalSpy>
#include <QTest>

#include <csignal>

using namespace zterminal;

class TstPty : public QObject
{
    Q_OBJECT

    static QByteArray runUntilExit(Pty &pty, int *exitCode, int timeoutMs = 10000)
    {
        QByteArray out;
        QObject::connect(&pty, &Pty::dataReceived, [&out](const QByteArray &b) { out += b; });
        QSignalSpy finished(&pty, &Pty::finished);
        if (!finished.wait(timeoutMs) && finished.isEmpty()) {
            return out;
        }
        *exitCode = finished.first().at(0).toInt();
        return out;
    }

private slots:
    void floodDoesNotStarveEventLoop()
    {
        Pty pty;
        QVERIFY(pty.start(QStringLiteral("yes"), {}, 24, 80));
        qsizetype biggest = 0;
        qint64 total = 0;
        connect(&pty, &Pty::dataReceived, this, [&](const QByteArray &b) {
            biggest = std::max(biggest, b.size());
            total += b.size();
        });
        // Timers keep firing while the child floods the pty.
        int ticks = 0;
        QTimer tick;
        connect(&tick, &QTimer::timeout, this, [&ticks]() { ++ticks; });
        tick.start(5);
        QTRY_VERIFY_WITH_TIMEOUT(ticks >= 20, 5000);
        QVERIFY(total > 0);
        QVERIFY2(biggest <= Pty::kMaxReadPerPass, qPrintable(QString::number(biggest)));
        pty.terminate();
    }

    void pendingWriteIsCapped()
    {
        Pty pty;
        // A child that never reads its input.
        QVERIFY(pty.start(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), QStringLiteral("exec sleep 30")}, 24, 80));
        QSignalSpy refused(&pty, &Pty::writeRefused);
        // One write larger than the cap is refused outright, on every platform.
        QVERIFY(!pty.write(QByteArray(Pty::kMaxPendingWrite + 1, 'x')));
        QCOMPARE(refused.size(), 1);
#if defined(Q_OS_LINUX)
        // Linux keeps the unread input queue small, so writes pile up in
        // m_pendingWrite until the cap. (macOS's tty silently discards
        // overflowing input instead, so nothing queues there.)
        const QByteArray mib(1024 * 1024, 'x');
        bool sawRefusal = false;
        for (int i = 0; i < 12 && !sawRefusal; ++i) {
            sawRefusal = !pty.write(mib);
        }
        QVERIFY(sawRefusal);
        QCOMPARE(refused.size(), 2);
#endif
        QVERIFY(pty.pendingWriteBytes() <= Pty::kMaxPendingWrite);
        pty.terminate();
        QVERIFY(!pty.isRunning());
    }

    void reapDoesNotBlockWhenChildOutlivesTty()
    {
        Pty pty;
        // Ignores the hangup, closes every tty descriptor, then keeps running.
        QVERIFY(pty.start(QStringLiteral("/bin/sh"),
                          {QStringLiteral("-c"), QStringLiteral("trap '' HUP; exec </dev/null >/dev/null 2>&1; sleep 1; exit 7")}, 24, 80));
        QSignalSpy finished(&pty, &Pty::finished);
        int ticks = 0;
        QTimer tick;
        connect(&tick, &QTimer::timeout, this, [&ticks]() { ++ticks; });
        tick.start(20);
        QVERIFY(finished.wait(5000));
        QCOMPARE(finished.first().at(0).toInt(), 7);
        QVERIFY2(ticks >= 10, qPrintable(QString::number(ticks))); // the loop kept running during the wait
        QVERIFY(!pty.isRunning());
    }

    void outputAndEnvironment()
    {
        Pty pty;
        QVERIFY(pty.start(QStringLiteral("/bin/sh"),
                          {QStringLiteral("-c"), QStringLiteral("printf 'hello %s %s' \"$TERM\" \"$COLORTERM\"")},
                          24, 80));
        int code = -99;
        const QByteArray out = runUntilExit(pty, &code);
        QCOMPARE(code, 0);
        QVERIFY2(out.contains("hello xterm-256color truecolor"), out.constData());
        QVERIFY(!pty.isRunning());
    }

    void exitCode()
    {
        Pty pty;
        QVERIFY(pty.start(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), QStringLiteral("exit 3")}, 24, 80));
        int code = -99;
        runUntilExit(pty, &code);
        QCOMPARE(code, 3);
    }

    void initialAndResizedWindowSize()
    {
        Pty pty;
        QVERIFY(pty.start(QStringLiteral("/bin/sh"),
                          {QStringLiteral("-c"), QStringLiteral("stty size; read x; stty size")}, 30, 100));
        QByteArray out;
        connect(&pty, &Pty::dataReceived, this, [&out](const QByteArray &b) { out += b; });
        QTRY_VERIFY_WITH_TIMEOUT(out.contains("30 100"), 10000);
        pty.resize(40, 120);
        pty.write("\n");
        QTRY_VERIFY_WITH_TIMEOUT(out.contains("40 120"), 10000);
    }

    void inputEcho()
    {
        Pty pty;
        QVERIFY(pty.start(QStringLiteral("/bin/cat"), {}, 24, 80));
        QByteArray out;
        connect(&pty, &Pty::dataReceived, this, [&out](const QByteArray &b) { out += b; });
        pty.write("ping\n");
        QTRY_VERIFY_WITH_TIMEOUT(out.contains("ping\r\nping"), 10000); // tty echo + cat
        pty.terminate();
        QVERIFY(!pty.isRunning());
    }

    void badProgramReports127()
    {
        Pty pty;
        QVERIFY(pty.start(QStringLiteral("/nonexistent/zterminal-test"), {}, 24, 80));
        int code = -99;
        const QByteArray out = runUntilExit(pty, &code);
        QCOMPARE(code, 127);
        QVERIFY(out.contains("failed to execute"));
    }

    // Writing VINTR (0x03) to the PTY master must deliver SIGINT to the
    // foreground process group — the kernel path Ctrl+C relies on once the
    // UI emits the byte (see AA_MacDontSwapCtrlAndMeta in main.cpp).
    void ctrlCByteDeliversSigint()
    {
        Pty pty;
        QVERIFY(pty.start(QStringLiteral("/bin/sleep"), {QStringLiteral("30")}, 24, 80));
        QVERIFY(pty.isRunning());
        QSignalSpy finished(&pty, &Pty::finished);
        QTest::qWait(100); // let sleep become the foreground group
        pty.write(QByteArray(1, '\x03'));
        QVERIFY2(finished.wait(5000), "sleep did not exit after VINTR (0x03)");
        QCOMPARE(finished.size(), 1);
        const int code = finished.first().at(0).toInt();
        const bool crashed = finished.first().at(1).toBool();
        // SIGINT → 128+SIGINT (130) with crashed=true, or a clean exit on some libc.
        QVERIFY2(crashed || code == 130 || code == 0,
                 qPrintable(QStringLiteral("unexpected exit code=%1 crashed=%2").arg(code).arg(crashed)));
        if (crashed) {
            QCOMPARE(code, 128 + SIGINT);
        }
        QVERIFY(!pty.isRunning());
    }

    // Finder/Dock launch leaves the app at cwd=/; the PTY child must still
    // start in $HOME with HOME set (the "/ $" prompt bug).
    void childStartsInHomeWithHomeSet()
    {
        const QString home = QDir::homePath();
        QVERIFY(!home.isEmpty());
        QVERIFY2(home != QLatin1String("/"), "test user home must not be /");
        const QString prev = QDir::currentPath();
        QVERIFY(QDir::setCurrent(QStringLiteral("/")));
        QCOMPARE(QDir::currentPath(), QStringLiteral("/"));

        Pty pty;
        QVERIFY(pty.start(QStringLiteral("/bin/sh"),
                          {QStringLiteral("-c"),
                           QStringLiteral("printf 'ZT_CWD=%s\nZT_HOME=%s\n' \"$PWD\" \"$HOME\"")},
                          24, 80));
        int code = -99;
        const QByteArray out = runUntilExit(pty, &code);
        QVERIFY(QDir::setCurrent(prev));
        QCOMPARE(code, 0);
        const QByteArray wantCwd = QByteArray("ZT_CWD=") + home.toLocal8Bit();
        const QByteArray wantHome = QByteArray("ZT_HOME=") + home.toLocal8Bit();
        QVERIFY2(out.contains(wantCwd), out.constData());
        QVERIFY2(out.contains(wantHome), out.constData());
    }

    // execve does not search PATH; Pty must resolve bare names (ssh, sh) itself.
    void pathSearchResolvesBareName()
    {
        Pty pty;
        QVERIFY(pty.start(QStringLiteral("sh"),
                          {QStringLiteral("-c"), QStringLiteral("printf 'path-ok'")},
                          24, 80));
        int code = -99;
        const QByteArray out = runUntilExit(pty, &code);
        QCOMPARE(code, 0);
        QVERIFY2(out.contains("path-ok"), out.constData());
    }

    // Empty program = login shell (argv0 "-zsh"/etc). Probe with a marker the
    // interactive shell prints, then exit. Tolerates motd/profile noise.
    void defaultShellIsLoginInHome()
    {
        const QString home = QDir::homePath();
        const QString prev = QDir::currentPath();
        QVERIFY(QDir::setCurrent(QStringLiteral("/")));

        Pty pty;
        QVERIFY(pty.start({}, {}, 24, 80));
        QByteArray out;
        connect(&pty, &Pty::dataReceived, this, [&out](const QByteArray &b) { out += b; });
        QSignalSpy finished(&pty, &Pty::finished);
        // bash: $- has l; zsh: [[ -o login ]]; either prints ZT_LOGIN=1.
        QByteArray cmd;
        cmd += "printf 'ZT_CWD=%s\nZT_HOME=%s\n' \"$PWD\" \"$HOME\"; ";
        cmd += "ZT_LOGIN=0; ";
        cmd += "case $- in *l*) ZT_LOGIN=1;; esac; ";
        cmd += "if eval '[[ -o login ]]' 2>/dev/null; then ZT_LOGIN=1; fi; ";
        cmd += "printf 'ZT_LOGIN=%s\n' \"$ZT_LOGIN\"; exit\n";
        pty.write(cmd);
        QVERIFY2(finished.wait(15000), "default shell did not exit");
        QVERIFY(QDir::setCurrent(prev));
        QVERIFY2(out.contains(QByteArray("ZT_CWD=") + home.toLocal8Bit()), out.constData());
        QVERIFY2(out.contains(QByteArray("ZT_HOME=") + home.toLocal8Bit()), out.constData());
        QVERIFY2(out.contains("ZT_LOGIN=1"), out.constData());
    }

    void terminateDoesNotBlockAndChildIsReaped()
    {
        Pty pty;
        // Ignores the hangup and keeps running.
        QVERIFY(pty.start(QStringLiteral("/bin/sh"),
                          {QStringLiteral("-c"), QStringLiteral("trap '' HUP; echo ready; sleep 30")}, 24, 80));
        const qint64 pid = pty.pid();
        QVERIFY(pid > 0);
        QByteArray out;
        connect(&pty, &Pty::dataReceived, this, [&out](const QByteArray &b) { out += b; });
        QTRY_VERIFY_WITH_TIMEOUT(out.contains("ready"), 10000);

        QElapsedTimer clock;
        clock.start();
        pty.terminate();
        const qint64 took = clock.elapsed();
        QVERIFY2(took < 200, qPrintable(QStringLiteral("terminate() took %1 ms").arg(took)));
        QVERIFY(!pty.isRunning());

        // A new child can start right away on the same Pty.
        QVERIFY(pty.start(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), QStringLiteral("exit 0")}, 24, 80));
        pty.terminate();

        // The first child ignored SIGHUP, so it is killed after the grace
        // period and reaped: it disappears from the process table (no zombie).
        QTRY_VERIFY_WITH_TIMEOUT(::kill(static_cast<pid_t>(pid), 0) != 0 && errno == ESRCH, 5000);
    }

};

QTEST_GUILESS_MAIN(TstPty)
#include "tst_pty.moc"
