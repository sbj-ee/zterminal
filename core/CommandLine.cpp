#include "CommandLine.hpp"

#include "GroupStore.hpp"
#include "SessionStore.hpp"

#include <QDir>
#include <QFileInfo>

namespace zterminal {

QString LaunchRequest::displayName() const
{
    switch (kind) {
    case Kind::LocalShell:
        return QStringLiteral("local shell");
    case Kind::SavedSession:
        return sessionName;
    case Kind::Ssh: {
        // The destination is the first non-option argument; skip the values of
        // ssh options that take one (ssh(1): -B -b -c -D -E -e -F -I -i -J -L -l
        // -m -O -o -p -Q -R -S -W -w).
        static const QString withValue = QStringLiteral("BbcDEeFIiJLlmOopQRSWw");
        QString dest;
        for (qsizetype i = 0; i < args.size(); ++i) {
            const QString &a = args.at(i);
            if (a == QLatin1String("--")) {
                if (i + 1 < args.size()) {
                    dest = args.at(i + 1);
                }
                break;
            }
            if (a.startsWith(QLatin1Char('-')) && a.size() >= 2) {
                if (a.size() == 2 && withValue.contains(a.at(1))) {
                    ++i; // value is the next argument
                }
                continue;
            }
            dest = a;
            break;
        }
        return dest.isEmpty() ? QStringLiteral("ssh") : QStringLiteral("ssh ") + dest;
    }
    case Kind::Serial:
        return QStringLiteral("serial ") + program;
    case Kind::Command:
        return QFileInfo(program).fileName();
    case Kind::Version:
    case Kind::Help:
    case Kind::ListSessions:
    case Kind::CheckSession:
    case Kind::Group:
    case Kind::ListGroups:
    case Kind::CheckGroup:
    case Kind::Restore:
    case Kind::Error:
        break;
    }
    return {};
}

LaunchRequest parseCommandLine(const QStringList &args)
{
    LaunchRequest r;
    if (args.isEmpty()) {
        return r;
    }
    const QString first = args.front();
    if (first == QLatin1String("-v") || first == QLatin1String("--version")) {
        r.kind = LaunchRequest::Kind::Version;
        return r;
    }
    if (first == QLatin1String("-h") || first == QLatin1String("--help")) {
        r.kind = LaunchRequest::Kind::Help;
        return r;
    }
    if (first == QLatin1String("--list-sessions")) {
        r.kind = args.size() == 1 ? LaunchRequest::Kind::ListSessions : LaunchRequest::Kind::Error;
        r.error = QStringLiteral("--list-sessions takes no arguments");
        return r;
    }
    if (first == QLatin1String("--check-session")) {
        if (args.size() != 2) {
            r.kind = LaunchRequest::Kind::Error;
            r.error = QStringLiteral("--check-session needs exactly one session name");
            return r;
        }
        r.kind = LaunchRequest::Kind::CheckSession;
        r.sessionName = args.at(1);
        return r;
    }
    if (first == QLatin1String("--list-groups")) {
        r.kind = args.size() == 1 ? LaunchRequest::Kind::ListGroups : LaunchRequest::Kind::Error;
        r.error = QStringLiteral("--list-groups takes no arguments");
        return r;
    }
    if (first == QLatin1String("--group") || first == QLatin1String("-g") || first == QLatin1String("--check-group")) {
        if (args.size() != 2) {
            r.kind = LaunchRequest::Kind::Error;
            r.error = QStringLiteral("%1 needs exactly one group name (quote it if it has spaces)").arg(first);
            return r;
        }
        r.kind = first == QLatin1String("--check-group") ? LaunchRequest::Kind::CheckGroup : LaunchRequest::Kind::Group;
        r.groupName = args.at(1);
        return r;
    }
    if (first == QLatin1String("--restore")) {
        if (args.size() != 2) {
            r.kind = LaunchRequest::Kind::Error;
            r.error = QStringLiteral("--restore needs exactly one file");
            return r;
        }
        r.kind = LaunchRequest::Kind::Restore;
        r.program = args.at(1);
        return r;
    }
    if (first == QLatin1String("-e") || first == QLatin1String("--command")) {
        if (args.size() < 2) {
            r.kind = LaunchRequest::Kind::Error;
            r.error = QStringLiteral("%1 needs a program to run").arg(first);
            return r;
        }
        r.kind = LaunchRequest::Kind::Command;
        r.program = args.at(1);
        r.args = args.mid(2);
        return r;
    }
    if (first == QLatin1String("ssh")) {
        if (args.size() < 2) {
            r.kind = LaunchRequest::Kind::Error;
            r.error = QStringLiteral("ssh needs a destination, e.g. zt ssh user@host");
            return r;
        }
        r.kind = LaunchRequest::Kind::Ssh;
        r.program = QStringLiteral("ssh");
        r.args = args.mid(1);
        return r;
    }
    if (first == QLatin1String("serial")) {
        if (args.size() < 2 || args.size() > 3) {
            r.kind = LaunchRequest::Kind::Error;
            r.error = QStringLiteral("usage: zt serial <device> [baud], e.g. zt serial /dev/ttyUSB0 9600");
            return r;
        }
        r.program = args.at(1);
        if (!r.program.startsWith(QLatin1Char('/'))) {
            r.kind = LaunchRequest::Kind::Error;
            r.error = QStringLiteral("serial device must be an absolute path, e.g. /dev/ttyUSB0");
            return r;
        }
        if (args.size() == 3) {
            bool ok = false;
            r.baudRate = args.at(2).toInt(&ok);
            if (!ok || r.baudRate < 50 || r.baudRate > 4000000) {
                r.kind = LaunchRequest::Kind::Error;
                r.error = QStringLiteral("invalid baud rate: %1").arg(args.at(2));
                return r;
            }
        }
        r.kind = LaunchRequest::Kind::Serial;
        return r;
    }
    if (first.startsWith(QLatin1Char('-'))) {
        r.kind = LaunchRequest::Kind::Error;
        r.error = QStringLiteral("unknown option: %1").arg(first);
        return r;
    }
    if (args.size() > 1) {
        r.kind = LaunchRequest::Kind::Error;
        r.error = QStringLiteral("too many arguments (a saved session name is one argument; quote it if it has spaces)");
        return r;
    }
    r.kind = LaunchRequest::Kind::SavedSession;
    r.sessionName = first;
    return r;
}

namespace {

// "~/…" for a path under the home directory, else the path as is.
QString tildePath(const QString &path)
{
    const QString home = QDir::homePath();
    if (!home.isEmpty() && home != QLatin1String("/")
        && (path == home || path.startsWith(home + QLatin1Char('/')))) {
        return QLatin1Char('~') + path.mid(home.size());
    }
    return path;
}

} // namespace

QString usageText()
{
    // The real directories: ~/.config/zterminal/… on Linux,
    // ~/Library/Preferences/zterminal/… on macOS, or under $XDG_CONFIG_HOME.
    return QStringLiteral(
        "Usage: zterminal [SESSION | ssh [user@]host [ssh-args...] | serial DEVICE [BAUD] | -e command [args...]]\n"
        "       zterminal --group GROUP\n"
        "       zterminal --version | --help\n"
        "\n"
        "  (no arguments)           open a local shell\n"
        "  SESSION                  open a saved session by name\n"
        "  ssh [user@]host [args]   open an ad-hoc SSH session using the system ssh\n"
        "  serial DEVICE [BAUD]     open a serial console (default 9600 8N1), e.g. /dev/ttyUSB0\n"
        "  -e, --command prog args  run prog in the terminal\n"
        "  --list-sessions          print the saved session names and exit\n"
        "  --check-session SESSION  exit 0 if SESSION is saved, else list the saved ones\n"
        "  -g, --group GROUP        open a saved group: its sessions as tabs in a new window\n"
        "  --list-groups            print the saved group names and exit\n"
        "  --check-group GROUP      exit 0 if GROUP is saved, else list the saved ones\n"
        "  -v, --version            print the version and exit\n"
        "  -h, --help               print this help and exit\n"
        "\n"
        "Saved sessions live in %1/ (one .ini per session),\n"
        "saved groups in %2/.\n"
        "Use `zt` to start zterminal detached from the calling shell.\n")
        .arg(tildePath(SessionStore::defaultDirectory()), tildePath(GroupStore::defaultDirectory()));
}

} // namespace zterminal
