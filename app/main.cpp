#include "CommandLine.hpp"
#include "GroupOpener.hpp"
#include "GroupStore.hpp"
#include "MainWindow.hpp"
#include "ProcessHardening.hpp"
#include "SessionStore.hpp"
#include "UpdateManager.hpp"
#include "version.hpp"

#include <QApplication>
#include <QMessageBox>
#if defined(Q_OS_MACOS)
#include "MacUpdate.hpp"
#include <QTimer>
#endif
#include <QSettings>

#include <cstdio>
#include <cstring>

int main(int argc, char *argv[])
{
#if defined(NDEBUG)
    // Release builds: no core dumps, not ptrace-able/dumpable (README: Security).
    // Debug builds skip it so debuggers and crash dumps keep working.
    zterminal::applyProcessHardening();
#endif
    // --version / --help must work without a display (used by `zt` and tests).
    if (argc > 1) {
        QStringList early;
        for (int i = 1; i < argc; ++i) {
            early << QString::fromLocal8Bit(argv[i]);
        }
        // `zterminal --check ARGS...`: validate ARGS as zt would launch them
        // (used by zt before detaching, so mistakes are reported in the terminal).
        const bool checkOnly = early.front() == QLatin1String("--check");
        if (checkOnly) {
            early.removeFirst();
        }
        const zterminal::LaunchRequest r = zterminal::parseCommandLine(early);
        if (checkOnly && r.kind == zterminal::LaunchRequest::Kind::Error) {
            std::fprintf(stderr, "zterminal: %s\n", r.error.toLocal8Bit().constData());
            return 2;
        }
        if (r.kind == zterminal::LaunchRequest::Kind::Version) {
            std::printf("zterminal %s\n", zterminal::kVersionString);
            return 0;
        }
        if (r.kind == zterminal::LaunchRequest::Kind::Help) {
            std::fputs(zterminal::usageText().toLocal8Bit().constData(), stdout);
            return 0;
        }
        // Session lookups also run without a display (zt checks before detaching).
        const zterminal::SessionStore store;
        if (r.kind == zterminal::LaunchRequest::Kind::ListSessions) {
            for (const QString &n : store.names()) {
                std::printf("%s\n", n.toLocal8Bit().constData());
            }
            return 0;
        }
        if (r.kind == zterminal::LaunchRequest::Kind::CheckSession
            || r.kind == zterminal::LaunchRequest::Kind::SavedSession) {
            if (!store.contains(r.sessionName)) {
                std::fprintf(stderr, "zterminal: %s\n", store.unknownSessionMessage(r.sessionName).toLocal8Bit().constData());
                return 2;
            }
            if (r.kind == zterminal::LaunchRequest::Kind::CheckSession) {
                return 0;
            }
        }
        // Likewise saved groups (a group opens its sessions as tabs; each
        // member is validated when it opens, a missing one is skipped).
        const zterminal::GroupStore groups;
        if (r.kind == zterminal::LaunchRequest::Kind::ListGroups) {
            for (const QString &n : groups.names()) {
                std::printf("%s\n", n.toLocal8Bit().constData());
            }
            return 0;
        }
        if (r.kind == zterminal::LaunchRequest::Kind::CheckGroup || r.kind == zterminal::LaunchRequest::Kind::Group) {
            if (!groups.contains(r.groupName)) {
                std::fprintf(stderr, "zterminal: %s\n", groups.unknownGroupMessage(r.groupName).toLocal8Bit().constData());
                return 2;
            }
        }
        if (checkOnly || r.kind == zterminal::LaunchRequest::Kind::CheckGroup) {
            return 0;
        }
    }

    // On macOS Qt maps Qt::ControlModifier to ⌘ and Qt::MetaModifier to ⌃ by
    // default. A terminal must treat physical Ctrl like Linux/xterm (Ctrl+C =
    // SIGINT / 0x03). Disable the swap before QApplication is constructed.
    QApplication::setAttribute(Qt::AA_MacDontSwapCtrlAndMeta);
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("zterminal"));
    QApplication::setApplicationName(QStringLiteral("zterminal"));
    QApplication::setApplicationVersion(QString::fromLatin1(zterminal::kVersionString));
    QApplication::setDesktopFileName(QStringLiteral("zterminal"));
    QSettings::setDefaultFormat(QSettings::IniFormat); // ~/.config/zterminal/zterminal.ini (macOS too)

    const QStringList args = QApplication::arguments().mid(1);
    const zterminal::LaunchRequest request = zterminal::parseCommandLine(args);
    if (request.kind == zterminal::LaunchRequest::Kind::Error) {
        std::fprintf(stderr, "zterminal: %s\n\n%s", request.error.toLocal8Bit().constData(),
                     zterminal::usageText().toLocal8Bit().constData());
        return 2;
    }

#if defined(Q_OS_MACOS)
    // Remove the previous copy kept by an in-place update once the event loop runs.
    QTimer::singleShot(0, &app, [] {
        zterminal::macupdate::recover(zterminal::macupdate::bundleOf(QCoreApplication::applicationFilePath()),
                                      QString::fromLatin1(zterminal::kVersionString));
    });
#endif

    if (request.kind == zterminal::LaunchRequest::Kind::Group) {
        // The group's first window lives until closed (WA_DeleteOnClose), like File > New Window.
        QString err;
        zterminal::MainWindow *gw = zterminal::GroupOpener::openByName(request.groupName, nullptr, &err);
        if (!gw) {
            std::fprintf(stderr, "zterminal: %s\n", err.toLocal8Bit().constData());
            QMessageBox::warning(nullptr, QStringLiteral("Open Group"), err);
            return 1;
        }
        zterminal::UpdateManager::instance().scheduleStartupCheck(gw);
        return QApplication::exec();
    }

    if (request.kind == zterminal::LaunchRequest::Kind::Restore) {
        // After an update: every window and tab the old process had.
        QString err;
        const auto plan = zterminal::takeRestoreFile(request.program, &err);
        zterminal::MainWindow *rw = plan ? zterminal::UpdateManager::openRestored(*plan) : nullptr;
        if (!plan) {
            std::fprintf(stderr, "zterminal: %s\n", err.toLocal8Bit().constData());
        }
        if (rw) {
            zterminal::UpdateManager::instance().scheduleStartupCheck(rw);
            return QApplication::exec();
        }
        zterminal::MainWindow w({}, {}); // nothing to restore: a plain local shell
        w.show();
        w.startSession();
        return QApplication::exec();
    }

    zterminal::MainWindow w(request, args);
    w.show();
    w.startSession();
    // Quietly, a few seconds in, if enabled in Preferences and a day has passed.
    zterminal::UpdateManager::instance().scheduleStartupCheck(&w);
    return QApplication::exec();
}
