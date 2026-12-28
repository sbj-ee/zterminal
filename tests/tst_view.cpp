// GUI behaviour (offscreen): select = copy, right-click pastes CLIPBOARD,
// Ctrl+right-click menu, configurable middle-click, Shift bypasses mouse
// reporting, key encoding, shortcut policy, menu bar and versioned title.
#include "MainWindow.hpp"
#include "PasteGuard.hpp"
#include "Pty.hpp"
#include "Terminal.hpp"
#include "TerminalSearch.hpp"
#include "TerminalView.hpp"
#include "WindowTitle.hpp"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QFocusEvent>
#include <QImage>
#include <QInputMethodEvent>
#include <QMenuBar>
#include <QMouseEvent>
#include <QSettings>
#include <QStatusBar>
#include <QSignalSpy>
#include <QTest>
#include <QWheelEvent>

#include <functional>
#include <utility>
#include <vector>

// Settings go to $XDG_CONFIG_HOME (set per test by CMake), never the real ~/.config.

using namespace zterminal;

class TstView : public QObject
{
    Q_OBJECT

    struct Fixture {
        Terminal term{10, 40};
        TerminalView view{&term};
        QByteArray out;
        Fixture()
        {
            view.resize(view.sizeHint());
            view.show();
            QObject::connect(&term, &Terminal::output, [this](const QByteArray &b) { out += b; });
        }
        // Pixel position of a cell boundary (row, col) inside the viewport.
        QPoint at(int row, int col, bool centre = false) const
        {
            const QSize c = view.cellSize();
            return {2 + col * c.width() + (centre ? c.width() / 2 : 1), 2 + row * c.height() + c.height() / 2};
        }
        void mouse(QEvent::Type type, const QPoint &p, Qt::MouseButton b, Qt::KeyboardModifiers m = {})
        {
            const Qt::MouseButtons held = type == QEvent::MouseButtonRelease ? Qt::NoButton
                                         : type == QEvent::MouseMove        ? Qt::MouseButtons(Qt::LeftButton)
                                                                            : Qt::MouseButtons(b);
            QMouseEvent e(type, QPointF(p), QPointF(view.viewport()->mapToGlobal(p)),
                          type == QEvent::MouseMove ? Qt::NoButton : b, held, m);
            QApplication::sendEvent(view.viewport(), &e);
        }
        void drag(const QPoint &from, const QPoint &to, Qt::KeyboardModifiers m = {})
        {
            mouse(QEvent::MouseButtonPress, from, Qt::LeftButton, m);
            mouse(QEvent::MouseMove, to, Qt::LeftButton, m);
            mouse(QEvent::MouseButtonRelease, to, Qt::LeftButton, m);
        }
        void click(const QPoint &p, Qt::MouseButton b, Qt::KeyboardModifiers m = {})
        {
            mouse(QEvent::MouseButtonPress, p, b, m);
            mouse(QEvent::MouseButtonRelease, p, b, m);
        }
    };

private slots:
    void init()
    {
        QApplication::clipboard()->setText(QString(), QClipboard::Clipboard);
    }

    // OSC 52 writes reach the clipboard only when allowed, and only from the
    // visible tab.
    void programSetsClipboard()
    {
        auto clip = []() { return QApplication::clipboard()->text(QClipboard::Clipboard); };
        const QByteArray hello = "\x1b]52;c;aGVsbG8=\x07";
        const QByteArray other = "\x1b]52;c;b3RoZXI=\x07";
        const int wait = SessionWidget::kClipboardWriteIntervalMs * 3;
        MainWindow w(LaunchRequest{}, {});
        w.show();
        w.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&w));
        SessionWidget *first = w.currentSession();
        QAction *allow = w.action(QStringLiteral("allowClipboardWrite"));
        QVERIFY(allow);
        QVERIFY(!allow->isChecked());
        QApplication::clipboard()->setText(QStringLiteral("mine"));
        first->terminal()->feed(hello);
        QTest::qWait(wait);
        QCOMPARE(clip(), QStringLiteral("mine"));

        allow->trigger();
        QVERIFY(first->clipboardWriteAllowed());
        first->terminal()->feed(hello);
        QTRY_COMPARE(clip(), QStringLiteral("hello"));
        QVERIFY(w.statusBar()->currentMessage().contains(QStringLiteral("Clipboard set")));
        // A burst: the newest wins.
        first->terminal()->feed(hello + other + hello + other);
        QTRY_COMPARE(clip(), QStringLiteral("other"));

        // A second tab has its own setting; the first is now in the background.
        SessionWidget *second = w.addTab(LaunchRequest{}, {}, false);
        QCOMPARE(w.currentSession(), second);
        QVERIFY(!allow->isChecked());
        first->terminal()->feed(hello);
        QTest::qWait(wait);
        QCOMPARE(clip(), QStringLiteral("other"));

        // Turning it off drops a write that is still waiting.
        second->setClipboardWriteAllowed(true);
        QVERIFY(allow->isChecked());
        second->terminal()->feed(hello);
        allow->trigger();
        QTest::qWait(wait);
        QCOMPARE(clip(), QStringLiteral("other"));
    }

    void savedSessionAllowsClipboardWrite()
    {
        SessionConfig s;
        s.name = QStringLiteral("osc52");
        s.clipboardWrite = true;
        SessionStore store;
        QVERIFY(store.save(s));
        LaunchRequest r;
        r.kind = LaunchRequest::Kind::SavedSession;
        r.sessionName = s.name;
        SessionWidget tab(r, {s.name}, AppSettings{});
        QVERIFY(tab.clipboardWriteAllowed());
        // A choice for this tab survives an unrelated edit of the session...
        tab.setClipboardWriteAllowed(false);
        s.fontSize = 14;
        tab.setSavedSession(s);
        QVERIFY(!tab.clipboardWriteAllowed());
        // ...and a change of the setting itself applies at once.
        s.clipboardWrite = false;
        tab.setSavedSession(s);
        s.clipboardWrite = true;
        tab.setSavedSession(s);
        QVERIFY(tab.clipboardWriteAllowed());
        QVERIFY(store.remove(s.name));
    }

    void dragSelectCopiesToClipboard()
    {
        Fixture f;
        f.term.feed("hello brave world");
        f.drag(f.at(0, 6), f.at(0, 11));
        QCOMPARE(f.view.selectedText(), QStringLiteral("brave"));
        QCOMPARE(QApplication::clipboard()->text(QClipboard::Clipboard), QStringLiteral("brave"));
        if (QApplication::clipboard()->supportsSelection()) {
            QCOMPARE(QApplication::clipboard()->text(QClipboard::Selection), QStringLiteral("brave"));
        }
        QVERIFY(f.out.isEmpty()); // selecting never sends anything to the program
    }

    void copyOnSelectToClipboardCanBeTurnedOff()
    {
        Fixture f;
        MouseSettings m;
        m.copyOnSelectToClipboard = false;
        f.view.setMouseSettings(m);
        QApplication::clipboard()->setText(QStringLiteral("keep"), QClipboard::Clipboard);
        f.term.feed("hello brave world");
        f.drag(f.at(0, 0), f.at(0, 5));
        QCOMPARE(QApplication::clipboard()->text(QClipboard::Clipboard), QStringLiteral("keep"));
        f.view.copySelection(); // Edit > Copy still fills CLIPBOARD
        QCOMPARE(QApplication::clipboard()->text(QClipboard::Clipboard), QStringLiteral("hello"));
    }

    void doubleAndTripleClick()
    {
        Fixture f;
        f.term.feed("ssh admin@sw1 -p 22");
        f.click(f.at(0, 6, true), Qt::LeftButton);
        f.click(f.at(0, 6, true), Qt::LeftButton);
        QCOMPARE(f.view.selectedText(), QStringLiteral("admin@sw1"));
        f.click(f.at(0, 6, true), Qt::LeftButton);
        QCOMPARE(f.view.selectedText(), QStringLiteral("ssh admin@sw1 -p 22"));
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("ssh admin@sw1 -p 22"));
    }

    void plainClickClearsSelection()
    {
        Fixture f;
        f.term.feed("hello brave world");
        f.drag(f.at(0, 0), f.at(0, 5));
        QVERIFY(!f.view.selection().isEmpty());
        QTest::qWait(QApplication::doubleClickInterval() + 50);
        f.click(f.at(0, 8), Qt::LeftButton);
        QVERIFY(f.view.selection().isEmpty());
    }

    void rightClickPastesClipboard()
    {
        Fixture f;
        QApplication::clipboard()->setText(QStringLiteral("show vlan\n"), QClipboard::Clipboard);
        f.click(f.at(1, 1), Qt::RightButton);
        QCOMPARE(f.out, QByteArray("show vlan\r"));
    }

    void rightAndMiddleClickPasteOnReleaseNotPress()
    {
        // A multi-line paste can open the modal confirmation dialog. Opening it
        // from the press, while the button is still down, left macOS reporting
        // that button as held afterwards, and Qt then dropped left-drag moves
        // (drag selection stopped working; double-click still highlighted).
        // So the paste, and any dialog, waits for the button release.
        Fixture f;
        int guardCalls = 0;
        f.view.setPasteGuard([&](const QString &) {
            ++guardCalls;
            return true;
        });
        QApplication::clipboard()->setText(QStringLiteral("one\ntwo\n"), QClipboard::Clipboard);
        const QPoint p = f.at(1, 1);

        f.mouse(QEvent::MouseButtonPress, p, Qt::RightButton);
        QVERIFY(f.out.isEmpty());
        QCOMPARE(guardCalls, 0);
        f.mouse(QEvent::MouseButtonRelease, p, Qt::RightButton);
        QCOMPARE(guardCalls, 1);
        QCOMPARE(f.out, QByteArray("one\rtwo\r"));

        // Middle-click (paste PRIMARY by default) likewise.
        f.out.clear();
        MouseSettings m;
        m.middleClick = MiddleClickAction::PasteClipboard;
        f.view.setMouseSettings(m);
        f.mouse(QEvent::MouseButtonPress, p, Qt::MiddleButton);
        QVERIFY(f.out.isEmpty());
        QCOMPARE(guardCalls, 1);
        f.mouse(QEvent::MouseButtonRelease, p, Qt::MiddleButton);
        QCOMPARE(guardCalls, 2);
        QCOMPARE(f.out, QByteArray("one\rtwo\r"));

        // A release without its own press (press went to the Ctrl+right menu) pastes nothing.
        f.out.clear();
        f.mouse(QEvent::MouseButtonPress, p, Qt::RightButton, Qt::ControlModifier);
        f.mouse(QEvent::MouseButtonRelease, p, Qt::RightButton, Qt::ControlModifier);
        f.mouse(QEvent::MouseButtonRelease, p, Qt::RightButton);
        QVERIFY(f.out.isEmpty());
        QCOMPARE(guardCalls, 2);
    }

    void dragSelectWorksAfterMultilineRightClickPaste()
    {
        Fixture f;
        f.term.feed("alpha beta gamma\r\nsecond line here\r\nthird line");
        f.view.setPasteGuard([](const QString &) { return true; });
        // Step 1: double-click a word.
        f.click(f.at(0, 7, true), Qt::LeftButton);
        f.click(f.at(0, 7, true), Qt::LeftButton);
        QCOMPARE(QApplication::clipboard()->text(QClipboard::Clipboard), QStringLiteral("beta"));
        // Step 2: multi-line drag, then right-click paste (guard asked).
        f.drag(f.at(0, 0), f.at(1, 6));
        const QString multi = QApplication::clipboard()->text(QClipboard::Clipboard);
        QVERIFY(multi.contains(QLatin1Char('\n')));
        f.click(f.at(2, 0), Qt::RightButton);
        // Step 3: drag across a single word selects and copies it again.
        QTest::qWait(QApplication::doubleClickInterval() + 50);
        f.drag(f.at(0, 11), f.at(0, 16));
        QCOMPARE(f.view.selectedText(), QStringLiteral("gamma"));
        QCOMPARE(QApplication::clipboard()->text(QClipboard::Clipboard), QStringLiteral("gamma"));
    }

    void forwardedButtonsClearedWhenReportingTurnsOff()
    {
        Fixture f;
        f.term.feed("hello brave world\x1b[?1002h");
        f.mouse(QEvent::MouseButtonPress, f.at(0, 2, true), Qt::LeftButton);
        QVERIFY(f.out.startsWith("\x1b[M"));
        f.term.feed("\x1b[?1002l"); // program stops reporting before the release
        f.out.clear();
        f.mouse(QEvent::MouseMove, f.at(0, 8), Qt::LeftButton);
        f.mouse(QEvent::MouseButtonRelease, f.at(0, 11), Qt::LeftButton);
        QVERIFY(f.out.isEmpty());
        // Later drags still select.
        f.drag(f.at(0, 6), f.at(0, 11));
        QCOMPARE(f.view.selectedText(), QStringLiteral("brave"));
    }

    void ctrlRightClickOpensMenuInsteadOfPasting()
    {
        Fixture f;
        QApplication::clipboard()->setText(QStringLiteral("nope"), QClipboard::Clipboard);
        QSignalSpy spy(&f.view, &TerminalView::contextMenuRequested);
        f.click(f.at(1, 1), Qt::RightButton, Qt::ControlModifier);
        QCOMPARE(spy.count(), 1);
        QVERIFY(f.out.isEmpty());
        // Even when the program grabbed the mouse.
        f.term.feed("\x1b[?1000h");
        f.click(f.at(1, 1), Qt::RightButton, Qt::ControlModifier);
        QCOMPARE(spy.count(), 2);
        QVERIFY(f.out.isEmpty());
    }

    void middleClickIsConfigurable()
    {
        Fixture f;
        f.term.feed("alpha beta");
        f.drag(f.at(0, 0), f.at(0, 5)); // selection "alpha" -> PRIMARY (or internal fallback)
        QApplication::clipboard()->setText(QStringLiteral("CLIP"), QClipboard::Clipboard);

        f.out.clear();
        f.click(f.at(2, 0), Qt::MiddleButton); // default: paste PRIMARY
        QCOMPARE(f.out, QByteArray("alpha"));

        MouseSettings m;
        m.middleClick = MiddleClickAction::PasteClipboard;
        f.view.setMouseSettings(m);
        f.out.clear();
        f.click(f.at(2, 0), Qt::MiddleButton);
        QCOMPARE(f.out, QByteArray("CLIP"));

        m.middleClick = MiddleClickAction::Off;
        f.view.setMouseSettings(m);
        f.out.clear();
        f.click(f.at(2, 0), Qt::MiddleButton);
        QVERIFY(f.out.isEmpty());
    }

    void pasteGuardGatesEveryRoute()
    {
        Fixture f;
        QStringList asked;
        bool allow = false;
        f.view.setPasteGuard([&](const QString &t) {
            asked << t;
            return allow;
        });
        const QString text = QStringLiteral("a\tb\r\nc\n");
        f.term.feed("alpha");
        f.drag(f.at(0, 0), f.at(0, 5)); // PRIMARY (or the internal fallback) = "alpha"
        QApplication::clipboard()->setText(text, QClipboard::Clipboard); // after: select also copies

        MouseSettings m; // default: middle-click pastes PRIMARY
        f.view.setMouseSettings(m);
        const auto routes = std::vector<std::pair<QString, std::function<void()>>>{
            {QStringLiteral("pasteClipboard"), [&]() { f.view.pasteClipboard(); }},
            {QStringLiteral("pastePrimary"), [&]() { f.view.pastePrimary(); }},
            {QStringLiteral("right-click"), [&]() { f.click(f.at(2, 0), Qt::RightButton); }},
            {QStringLiteral("middle-click PRIMARY"), [&]() { f.click(f.at(2, 0), Qt::MiddleButton); }},
            {QStringLiteral("middle-click CLIPBOARD"),
             [&]() {
                 MouseSettings c;
                 c.middleClick = MiddleClickAction::PasteClipboard;
                 f.view.setMouseSettings(c);
                 f.click(f.at(2, 0), Qt::MiddleButton);
                 f.view.setMouseSettings(m);
             }},
        };
        // Refused: the guard hears the exact text and nothing is sent.
        for (const auto &[name, run] : routes) {
            asked.clear();
            f.out.clear();
            run();
            QCOMPARE(asked.size(), 1);
            QVERIFY2(!asked.first().isEmpty(), qPrintable(name));
            QVERIFY2(f.out.isEmpty(), qPrintable(name));
        }
        // Allowed: the original text goes through the normal paste path.
        allow = true;
        f.out.clear();
        f.view.pasteClipboard();
        QCOMPARE(asked.last(), text);
        QCOMPARE(f.out, Terminal::preparePasteBytes(text));
        // Over the limit: refused before the guard is even asked, one line too.
        QSignalSpy refused(&f.view, &TerminalView::pasteRefused);
        asked.clear();
        f.out.clear();
        QApplication::clipboard()->setText(QString(PasteInfo::kMaxPasteChars + 1, QLatin1Char('z')), QClipboard::Clipboard);
        f.view.pasteClipboard();
        f.click(f.at(2, 0), Qt::RightButton);
        QCOMPARE(refused.count(), 2);
        QCOMPARE(refused.at(0).at(0).value<qsizetype>(), PasteInfo::kMaxPasteChars + 1);
        QVERIFY(asked.isEmpty());
        QVERIFY(f.out.isEmpty());
        // Nothing here accepts a drop, so there is no drag-and-drop route to gate.
        QVERIFY(!f.view.acceptDrops());
        QVERIFY(!f.view.viewport()->acceptDrops());
    }

    void pasteUsesBracketedPasteWhenEnabled()
    {
        Fixture f;
        f.term.feed("\x1b[?2004h");
        QApplication::clipboard()->setText(QStringLiteral("a\nb"), QClipboard::Clipboard);
        f.click(f.at(0, 0), Qt::RightButton);
        QCOMPARE(f.out, QByteArray("\x1b[200~a\rb\x1b[201~"));
    }

    void mouseReportingAndShiftBypass()
    {
        Fixture f;
        f.term.feed("hello brave world\x1b[?1000h");
        f.click(f.at(0, 2, true), Qt::LeftButton);
        QVERIFY2(f.out.startsWith("\x1b[M"), f.out.toHex().constData()); // X10 encoding to the app
        QVERIFY(f.view.selection().isEmpty());

        f.out.clear();
        QApplication::clipboard()->setText(QStringLiteral("clip"), QClipboard::Clipboard);
        f.click(f.at(0, 2), Qt::RightButton);
        QVERIFY(f.out.startsWith("\x1b[M")); // right button also goes to the app
        QVERIFY(!f.out.contains("clip"));

        f.out.clear();
        f.drag(f.at(0, 6), f.at(0, 11), Qt::ShiftModifier); // Shift: local selection
        QVERIFY(f.out.isEmpty());
        QCOMPARE(f.view.selectedText(), QStringLiteral("brave"));
        f.click(f.at(0, 2), Qt::RightButton, Qt::ShiftModifier); // Shift+right: local paste
        QCOMPARE(f.out, QByteArray("brave"));
    }

    void keyboardEncoding()
    {
        // Ctrl+C must become 0x03 (VINTR). On macOS, main.cpp sets
        // AA_MacDontSwapCtrlAndMeta so Qt::ControlModifier is the physical
        // Control key (otherwise ⌃ arrives as MetaModifier and this path
        // never runs — ping ignores "Ctrl+C" and appears to hang).
        Fixture f;
        QTest::keyClick(&f.view, Qt::Key_A);
        QTest::keyClick(&f.view, Qt::Key_C, Qt::ControlModifier);
        QTest::keyClick(&f.view, Qt::Key_BracketLeft, Qt::ControlModifier);
        QTest::keyClick(&f.view, Qt::Key_Return);
        QTest::keyClick(&f.view, Qt::Key_Tab);
        QTest::keyClick(&f.view, Qt::Key_Up);
        QTest::keyClick(&f.view, Qt::Key_F1);
        QTest::keyClick(&f.view, Qt::Key_X, Qt::AltModifier);
        QCOMPARE(f.out, QByteArray("a\x03\x1b\r\t\x1b[A\x1bOP\x1bx"));
    }

    static void wheel(Fixture &f, QPoint pixel, QPoint angle)
    {
        const QPointF pos(f.at(2, 2));
        QWheelEvent ev(pos, f.view.viewport()->mapToGlobal(pos), pixel, angle, Qt::NoButton, Qt::NoModifier,
                       Qt::ScrollUpdate, false);
        QApplication::sendEvent(f.view.viewport(), &ev);
    }

    void smallWheelDeltasAccumulate()
    {
        Fixture f;
        for (int i = 0; i < 60; ++i) {
            f.term.feed(QStringLiteral("line %1\r\n").arg(i).toUtf8());
        }
        // Trackpad without pixel deltas: 15 units at a time (1/8 notch).
        for (int i = 0; i < 7; ++i) {
            wheel(f, {}, {0, 15});
        }
        QCOMPARE(f.view.scrollOffset(), 2); // 105 units = 2.6 lines
        wheel(f, {}, {0, 15});
        QCOMPARE(f.view.scrollOffset(), 3); // one full notch = 3 lines
        // Pixel deltas: one line per cell height, remainders kept.
        const int h = f.view.cellSize().height();
        wheel(f, {0, h / 2}, {0, 1});
        QCOMPARE(f.view.scrollOffset(), 3);
        wheel(f, {0, h - h / 2}, {0, 1});
        QCOMPARE(f.view.scrollOffset(), 4);
        // A full mouse notch still scrolls 3 lines; down goes back.
        wheel(f, {}, {0, -120});
        QCOMPARE(f.view.scrollOffset(), 1);
    }

    void shiftPageUpScrollsHistoryLocally()
    {
        Fixture f;
        for (int i = 0; i < 40; ++i) {
            f.term.feed(QStringLiteral("line %1\r\n").arg(i).toUtf8());
        }
        f.out.clear();
        QTest::keyClick(&f.view, Qt::Key_PageUp, Qt::ShiftModifier);
        QVERIFY(f.view.scrollOffset() > 0);
        QVERIFY(f.out.isEmpty());
        QTest::keyClick(&f.view, Qt::Key_A); // typing returns to the live screen
        QCOMPARE(f.view.scrollOffset(), 0);
    }

    void mainWindowMenusTitleAndShortcutPolicy()
    {
        LaunchRequest req;
        MainWindow w(req, {});
        w.show();
        QCOMPARE(w.windowTitle(), makeWindowTitle(QStringLiteral("local shell")));
        QVERIFY(w.windowTitle().startsWith(QStringLiteral("zterminal " ZTERMINAL_EXPECTED_VERSION " \u2014 ")));

        QStringList menus;
        for (QAction *a : w.menuBar()->actions()) {
            menus << a->text().remove(QLatin1Char('&'));
        }
        QCOMPARE(menus, (QStringList{QStringLiteral("File"), QStringLiteral("Edit"), QStringLiteral("View"),
                                     QStringLiteral("Session"), QStringLiteral("Settings"), QStringLiteral("Help")}));

        for (const char *name : {"newSession", "openSavedSession", "saveSession", "close", "quit", "copy", "paste", "selectAll", "fontLarger",
                                 "fontSmaller", "fontReset", "fullScreen", "showMenuBar", "duplicateSession",
                                 "restartSession", "clearScrollback", "resetTerminal", "changeSettings", "preferences",
                                 "about", "find", "checkForUpdates"}) {
            QVERIFY2(w.action(QString::fromLatin1(name)) && w.action(QString::fromLatin1(name))->isEnabled(), name);
        }
        for (const char *name : {"sendBreak"}) {
            QVERIFY2(w.action(QString::fromLatin1(name)) && !w.action(QString::fromLatin1(name))->isEnabled(), name);
        }
        QCOMPARE(w.action(QStringLiteral("copy"))->shortcut(), QKeySequence(QStringLiteral("Ctrl+Shift+C")));
        QCOMPARE(w.action(QStringLiteral("paste"))->shortcut(), QKeySequence(QStringLiteral("Ctrl+Shift+V")));

        // Plain Ctrl+C belongs to the session; Ctrl+Shift+C is an app shortcut.
        QKeyEvent ctrlC(QEvent::ShortcutOverride, Qt::Key_C, Qt::ControlModifier);
        QApplication::sendEvent(w.view(), &ctrlC);
        QVERIFY(ctrlC.isAccepted());
        QKeyEvent ctrlShiftC(QEvent::ShortcutOverride, Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
        ctrlShiftC.ignore();
        QApplication::sendEvent(w.view(), &ctrlShiftC);
        QVERIFY(!ctrlShiftC.isAccepted());

#if defined(Q_OS_MACOS)
        // macOS: Cmd+C / Cmd+V (Qt's Meta, see main.cpp) are app shortcuts too.
        QVERIFY(w.action(QStringLiteral("copy"))->shortcuts().contains(QKeySequence(QStringLiteral("Meta+C"))));
        QVERIFY(w.action(QStringLiteral("paste"))->shortcuts().contains(QKeySequence(QStringLiteral("Meta+V"))));
        for (const Qt::Key key : {Qt::Key_C, Qt::Key_V}) {
            QKeyEvent cmd(QEvent::ShortcutOverride, key, Qt::MetaModifier);
            cmd.ignore();
            QApplication::sendEvent(w.view(), &cmd);
            QVERIFY(!cmd.isAccepted());
        }
        // Cmd+C copies the selection and sends nothing to the session.
        QByteArray sent;
        connect(w.terminal(), &Terminal::output, &w, [&sent](const QByteArray &b) { sent += b; });
        w.terminal()->feed("\x1b[2J\x1b[Hcopy me");
        w.action(QStringLiteral("selectAll"))->trigger();
        QApplication::clipboard()->setText(QStringLiteral("stale"), QClipboard::Clipboard);
        w.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&w));
        w.view()->setFocus();
        QTest::keyClick(w.view(), Qt::Key_C, Qt::MetaModifier);
        QTRY_COMPARE(QApplication::clipboard()->text(QClipboard::Clipboard).trimmed(), QStringLiteral("copy me"));
        QVERIFY(sent.isEmpty());
#endif

        // Program title is appended after the session name.
        w.terminal()->feed("\x1b]2;vim foo.c\x07");
        QCOMPARE(w.windowTitle(), makeWindowTitle(QStringLiteral("local shell"), QStringLiteral("vim foo.c")));

        // Hiding the menu bar keeps shortcuts usable, and it can be restored.
        w.action(QStringLiteral("showMenuBar"))->setChecked(false);
        QVERIFY(!w.menuBar()->isVisible());
        QVERIFY(w.contextMenu()->actions().contains(w.action(QStringLiteral("showMenuBar"))));
        w.action(QStringLiteral("showMenuBar"))->setChecked(true);
        QVERIFY(w.menuBar()->isVisible());
    }

    void menuBarIsInWindowAndAlwaysVisibleOnStartup()
    {
        // A stale 0.1.0 setting that hid the menu bar must not hide it again.
        {
            QSettings s;
            s.setValue(QStringLiteral("view/menuBarVisible"), false);
        }
        LaunchRequest req;
        MainWindow w(req, {});
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QMenuBar *bar = w.menuBar();
        QVERIFY(!bar->isNativeMenuBar()); // never exported to a global-menu service
        QVERIFY(bar->isVisible());
        QVERIFY(bar->height() > 0);
        QVERIFY(w.action(QStringLiteral("showMenuBar"))->isChecked());

        QStringList menus;
        for (QAction *a : bar->actions()) {
            QVERIFY(a->menu());
            QVERIFY(a->isVisible());
            menus << a->text().remove(QLatin1Char('&'));
        }
        QCOMPARE(menus, (QStringList{QStringLiteral("File"), QStringLiteral("Edit"), QStringLiteral("View"),
                                     QStringLiteral("Session"), QStringLiteral("Settings"), QStringLiteral("Help")}));

        // Full screen does not hide it.
        w.action(QStringLiteral("fullScreen"))->setChecked(true);
        QVERIFY(bar->isVisible());
        w.action(QStringLiteral("fullScreen"))->setChecked(false);
        QVERIFY(bar->isVisible());

        // Hiding is per window and is not persisted: the next window shows it again.
        w.action(QStringLiteral("showMenuBar"))->setChecked(false);
        QVERIFY(!bar->isVisible());
        MainWindow w2(req, {});
        w2.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w2));
        QVERIFY(w2.menuBar()->isVisible());
        QVERIFY(!w2.menuBar()->isNativeMenuBar());
        // Saving settings drops the obsolete 0.1.0 key.
        AppSettings::load().save();
        QVERIFY(!QSettings().contains(QStringLiteral("view/menuBarVisible")));
    }

    static void focus(TerminalView &v, bool in)
    {
        QFocusEvent e(in ? QEvent::FocusIn : QEvent::FocusOut, Qt::OtherFocusReason);
        QApplication::sendEvent(&v, &e);
    }

    void focusIsReportedOnlyWhenTheProgramAsks()
    {
        Fixture f;
        focus(f.view, true);
        focus(f.view, false);
        QVERIFY(f.out.isEmpty()); // mode 1004 is off by default

        f.term.feed("\x1b[?1004h");
        focus(f.view, true);
        QCOMPARE(f.out, QByteArray("\x1b[I"));
        f.out.clear();
        focus(f.view, false);
        QCOMPARE(f.out, QByteArray("\x1b[O"));
        f.out.clear();

        f.term.feed("\x1b[?1004l");
        focus(f.view, true);
        focus(f.view, false);
        QVERIFY(f.out.isEmpty());
    }

    // Pixel of the rendered viewport inside cell (row, col), dx/dy from its top-left.
    static QRgb cellPixel(TerminalView &v, int row, int col, int dx, int dy)
    {
        const QImage img = v.viewport()->grab().toImage();
        const qreal dpr = img.devicePixelRatio();
        const QSize c = v.cellSize();
        return img.pixel(int((2 + col * c.width() + dx) * dpr), int((2 + row * c.height() + dy) * dpr)) | 0xff000000u;
    }

    void cursorIsABlinkingBarByDefault()
    {
        Fixture f;
        f.term.feed("ab");
        focus(f.view, true);
        QVERIFY(f.view.cursorBlinking());
        QVERIFY(f.view.cursorBlinkPhaseOn());
        const QRgb cursor = f.term.colorScheme().cursor | 0xff000000u;
        const QRgb bg = f.term.colorScheme().background | 0xff000000u;
        const int h = f.view.cellSize().height();
        const int w = f.view.cellSize().width();
        // A thin vertical bar at the left edge of the cursor cell, not a block.
        QCOMPARE(cellPixel(f.view, 0, 2, 0, h / 2), cursor);
        QCOMPARE(cellPixel(f.view, 0, 2, 1, h / 2), cursor);
        QCOMPARE(cellPixel(f.view, 0, 2, w - 2, h / 2), bg);

        // It blinks: the "off" phase hides it, the next phase shows it again.
        const int interval = f.view.cursorBlinkInterval();
        QVERIFY(interval > 0);
        QTRY_VERIFY_WITH_TIMEOUT(!f.view.cursorBlinkPhaseOn(), interval * 4);
        QCOMPARE(cellPixel(f.view, 0, 2, 0, h / 2), bg);
        QTRY_VERIFY_WITH_TIMEOUT(f.view.cursorBlinkPhaseOn(), interval * 4);
        QCOMPARE(cellPixel(f.view, 0, 2, 0, h / 2), cursor);
    }

    void cursorBlinkFollowsFocusTypingAndProgram()
    {
        Fixture f;
        QVERIFY(!f.view.cursorBlinking()); // never focused: no timer
        focus(f.view, true);
        QVERIFY(f.view.cursorBlinking());
        QTRY_VERIFY_WITH_TIMEOUT(!f.view.cursorBlinkPhaseOn(), f.view.cursorBlinkInterval() * 4);
        // Typing (and cursor movement) shows the cursor solid again at once.
        QTest::keyClick(&f.view, Qt::Key_X);
        QVERIFY(f.view.cursorBlinkPhaseOn());
        QTRY_VERIFY_WITH_TIMEOUT(!f.view.cursorBlinkPhaseOn(), f.view.cursorBlinkInterval() * 4);
        f.term.feed("z");
        QVERIFY(f.view.cursorBlinkPhaseOn());
        // A steady style from the program stops blinking; the default brings it back.
        f.term.feed("\x1b[2 q");
        QVERIFY(!f.view.cursorBlinking());
        QVERIFY(f.view.cursorBlinkPhaseOn());
        f.term.feed("\x1b[0 q");
        QVERIFY(f.view.cursorBlinking());
        // Unfocused: hollow block, solid, no timer.
        focus(f.view, false);
        QVERIFY(!f.view.cursorBlinking());
        QVERIFY(f.view.cursorBlinkPhaseOn());
    }

    void mainWindowRunsLocalShell()
    {
        qputenv("SHELL", "/bin/sh");
        LaunchRequest req;
        req.kind = LaunchRequest::Kind::Command;
        req.program = QStringLiteral("/bin/sh");
        req.args = {QStringLiteral("-c"), QStringLiteral("printf '\\033[38;2;255;100;0mTRUECOLOR\\033[0m'")};
        MainWindow w(req, {});
        w.show();
        w.startSession();
        QTRY_VERIFY_WITH_TIMEOUT(w.terminal()->lineText(0).contains(QStringLiteral("TRUECOLOR")), 10000);
        QCOMPARE(w.terminal()->cell(0, 0).fg, qRgb(255, 100, 0));
        QTRY_VERIFY_WITH_TIMEOUT(!w.pty()->isRunning(), 10000);
    }

    void inputMethodPreeditAndCommit()
    {
        Fixture f;
        QVERIFY(f.view.testAttribute(Qt::WA_InputMethodEnabled));
        QVERIFY(f.view.inputMethodQuery(Qt::ImEnabled).toBool());
        f.term.feed("ab");
        // Preedit: shown, nothing sent yet.
        QInputMethodEvent pre(QStringLiteral("ni"), {});
        QApplication::sendEvent(&f.view, &pre);
        QCOMPARE(f.view.preeditText(), QStringLiteral("ni"));
        QVERIFY(f.out.isEmpty());
        f.view.grab(); // paints the composition without crashing
        // The candidate window goes after the composition, on the cursor row.
        const QRect r = f.view.inputMethodQuery(Qt::ImCursorRectangle).toRect();
        const QSize c = f.view.cellSize();
        const QPoint cellTopLeft = f.view.viewport()->mapTo(&f.view, QPoint(2 + 2 * c.width(), 2));
        QCOMPARE(r.top(), cellTopLeft.y());
        QVERIFY2(r.left() > cellTopLeft.x(), qPrintable(QStringLiteral("%1 vs %2").arg(r.left()).arg(cellTopLeft.x())));
        QCOMPARE(r.height(), c.height());
        QCOMPARE(f.view.inputMethodQuery(Qt::ImFont).value<QFont>(), f.view.terminalFont());
        // Commit: sent as UTF-8, preedit cleared.
        QInputMethodEvent commit;
        commit.setCommitString(QStringLiteral("你"));
        QApplication::sendEvent(&f.view, &commit);
        QCOMPARE(f.out, QStringLiteral("你").toUtf8());
        QVERIFY(f.view.preeditText().isEmpty());
    }

    void inputMethodCursorFollowsTerminal()
    {
        Fixture f;
        const QRect r0 = f.view.inputMethodQuery(Qt::ImCursorRectangle).toRect();
        f.term.feed("\r\n\r\n   ");
        const QRect r1 = f.view.inputMethodQuery(Qt::ImCursorRectangle).toRect();
        const QSize c = f.view.cellSize();
        QCOMPARE(r1.top() - r0.top(), 2 * c.height());
        QCOMPARE(r1.left() - r0.left(), 3 * c.width());
    }

    // Painting: partial repaints (only the dirty columns are redrawn, plus the
    // neighbours a glyph may spill into) must leave the viewport exactly as a
    // full repaint does, also when the dirty rect starts on the right half of a
    // double-width character or beside box-drawing lines.
    static QImage viewportImage(TerminalView &v)
    {
        return v.viewport()->grab().toImage().convertToFormat(QImage::Format_ARGB32);
    }

    static qint64 imageDiff(const QImage &a, const QImage &b)
    {
        if (a.size() != b.size()) {
            return -1;
        }
        qint64 d = 0;
        for (int y = 0; y < a.height(); ++y) {
            for (int x = 0; x < a.width(); ++x) {
                d += a.pixel(x, y) != b.pixel(x, y) ? 1 : 0;
            }
        }
        return d;
    }

    static QByteArray paintSample()
    {
        QByteArray s = "\x1b[?25l";
        s += "ab\xe7\x95\x8c\xe7\x95\x8c cd\xe2\x94\x8c\xe2\x94\x80\xe2\x94\xac\xe2\x94\x80\xe2\x94\x90 "
             "\x1b[44m\xe7\x95\x8cxy\x1b[0m \x1b[1mBold\x1b[0m \x1b[3;4mital\x1b[0m\r\n";
        s += "\x1b[4m\xe7\x95\x8c\xe7\x95\x8c\x1b[0m \x1b[31m\xe2\x94\xbc\xe2\x94\x80\xe2\x94\x82\x1b[0m \xe6\x96\x87\xe5\xad\x97 "
             "\x1b[9mstrike\x1b[0m \x1b[7mrev\x1b[0m end\r\n";
        s += "\x1b[7m\xe7\x95\x8c" "A\xe7\x95\x8c\x1b[0m 0123456789 != => fi \xe2\x96\x88\xe2\x96\x88\xe2\x96\x91\r\n";
        s += "e\xcc\x81 combining \xd0\x96\xce\xa9\r\n";
        return s;
    }

    void partialRepaintsMatchFullRepaint()
    {
        const QByteArray sample = paintSample();
        const QByteArray change = QByteArray("\x1b[1;1H\xe7\x95\x8c\xe7\x95\x8c\x1b[44mZZ\x1b[0m\xe7\x95\x8cq\x1b[4m\xe2\x94\x80\x1b[0m")
            + "\x1b[2;2H\xe6\x96\x87\x1b[41m\xe7\x95\x8c\x1b[0m\x1b[3;4H\xe2\x94\x80\xe2\x94\x80";
        for (const char *fam : {"Monospace", "DejaVu Sans Mono", "Fira Code"}) {
            for (int ps : {8, 11, 14}) {
                Terminal t1(8, 30);
                Terminal t2(8, 30);
                TerminalView v1(&t1);
                TerminalView v2(&t2);
                for (TerminalView *v : {&v1, &v2}) {
                    QFont f(QString::fromLatin1(fam));
                    f.setStyleHint(QFont::TypeWriter);
                    f.setPointSize(ps);
                    v->setTerminalFont(f);
                    v->resize(v->sizeHint());
                    v->show();
                }
                t1.feed(sample);
                t2.feed(sample);
                QCOMPARE(imageDiff(viewportImage(v1), viewportImage(v2)), 0);
                t1.feed(change);
                t2.feed(change);
                const QImage full = viewportImage(v1); // v1 repaints everything
                const QSize c = v2.cellSize();
                // Repaint v2 piece by piece: every column, 1-3 cells wide, every row.
                for (int row = 0; row < 5; ++row) {
                    for (int col = 0; col < 20; ++col) {
                        for (int w = 1; w <= 3; ++w) {
                            v2.viewport()->repaint(QRect(2 + col * c.width(), 2 + row * c.height(), w * c.width(), c.height()));
                        }
                    }
                }
                // Rects that start and end in the middle of cells.
                for (int row = 0; row < 5; ++row) {
                    for (int px = 0; px < 20 * c.width(); px += std::max(1, c.width() / 2)) {
                        v2.viewport()->repaint(QRect(2 + px + 1, 2 + row * c.height() + 1, c.width() + 2, c.height() - 1));
                    }
                }
                const qint64 d = imageDiff(full, viewportImage(v2));
                QVERIFY2(d == 0, qPrintable(QStringLiteral("%1 %2 pt: %3 pixels differ after partial repaints")
                                               .arg(QString::fromLatin1(fam))
                                               .arg(ps)
                                               .arg(d)));
            }
        }
    }

    void partialRepaintRedrawsWideCharFromItsLeftHalf()
    {
        // "a" then a wide character in columns 1-2. Repaint only column 2 (its
        // right half): the half must be drawn again, not left as background.
        Terminal t1(4, 20);
        Terminal t2(4, 20);
        TerminalView v1(&t1);
        TerminalView v2(&t2);
        for (TerminalView *v : {&v1, &v2}) {
            v->resize(v->sizeHint());
            v->show();
        }
        const QByteArray s = QByteArray("\x1b[?25l\x1b[44ma\xe7\x95\x8c\x1b[0m");
        t1.feed(s);
        t2.feed(s);
        const QImage full = viewportImage(v1);
        const QSize c = v2.cellSize();
        // Simulate stale content in the right half, then repaint just that cell.
        v2.viewport()->repaint(QRect(2 + 2 * c.width(), 2, c.width(), c.height()));
        QCOMPARE(imageDiff(full, viewportImage(v2)), 0);
        // The right half of the wide character on blue is not plain blue.
        const QImage img = viewportImage(v2);
        bool ink = false;
        const QRgb bg = img.pixel(2 + 2 * c.width() + c.width() - 1, 2 + c.height() - 1);
        for (int y = 2; y < 2 + c.height(); ++y) {
            for (int x = 2 + 2 * c.width(); x < 2 + 3 * c.width(); ++x) {
                ink = ink || img.pixel(x, y) != bg;
            }
        }
        QVERIFY(ink);
    }

    // Styled runs: bold/italic/underline/strike, colours, selection and Find
    // highlights. Checked against pixels computed from the cell attributes, and
    // partial repaints of single cells must reproduce the full rendering.
    void styledRunsSelectionAndFindHighlights()
    {
        Terminal term(6, 40);
        TerminalView view(&term);
        view.resize(view.sizeHint());
        view.show();
        term.feed("\x1b[?25l");
        term.feed("plain \x1b[1mbold\x1b[0m \x1b[3mitalic\x1b[0m \x1b[4munder\x1b[0m \x1b[9mstrike\x1b[0m\r\n");
        term.feed("\x1b[31mred\x1b[0m \x1b[42mgreenbg\x1b[0m \x1b[7mreverse\x1b[0m find find\r\n");
        term.feed("\xe7\x95\x8c\xe7\x95\x8cwide \x1b[1;4;34mbu\x1b[0m text\r\n");
        const QSize c = view.cellSize();
        const auto bgOf = [&](const QImage &img, int row, int col) {
            // Bottom-right corner pixel of the cell: inside the background.
            return img.pixel(2 + (col + 1) * c.width() - 1, 2 + (row + 1) * c.height() - 1) | 0xff000000u;
        };
        QImage img = viewportImage(view);
        const QRgb def = term.colorScheme().background | 0xff000000u;
        QCOMPARE(bgOf(img, 0, 0), def);
        QCOMPARE(bgOf(img, 1, 4), qRgb(0, 205, 0) | 0xff000000u); // green bg of "greenbg" (palette 2)
        QCOMPARE(bgOf(img, 1, 5), qRgb(0, 205, 0) | 0xff000000u);
        QVERIFY(bgOf(img, 1, 3) != bgOf(img, 1, 4));
        // Reverse video: the cell background becomes the foreground colour.
        QVERIFY(bgOf(img, 1, 13) != def);

        // Selection over part of row 0.
        view.selectAll();
        img = viewportImage(view);
        const QRgb sel = term.colorScheme().selectionBackground | 0xff000000u;
        QCOMPARE(bgOf(img, 0, 2), sel);
        QCOMPARE(bgOf(img, 2, 6), sel);
        view.clearSelection();
        img = viewportImage(view);
        QCOMPARE(bgOf(img, 0, 2), def);

        // Find highlights.
        const std::vector<FindMatch> matches = TerminalSearch::findAll(term, QStringLiteral("find"), {});
        QCOMPARE(matches.size(), std::size_t(2));
        view.setFindMatches(matches, 1);
        img = viewportImage(view);
        const FindMatch &m0 = matches[0];
        const FindMatch &m1 = matches[1];
        QCOMPARE(bgOf(img, m0.line, m0.col), TerminalView::kFindMatchBackground);
        QCOMPARE(bgOf(img, m1.line, m1.col + 1), TerminalView::kFindCurrentBackground);

        // Repaint each cell alone and compare with the full rendering.
        const QImage full = viewportImage(view);
        for (int row = 0; row < 4; ++row) {
            for (int col = 0; col < term.cols(); ++col) {
                view.viewport()->repaint(QRect(2 + col * c.width(), 2 + row * c.height(), c.width(), c.height()));
            }
        }
        QCOMPARE(imageDiff(full, viewportImage(view)), 0);
        view.clearFindMatches();
        const QImage cleared = viewportImage(view);
        QCOMPARE(bgOf(cleared, m0.line, m0.col), def);
    }

};

QTEST_MAIN(TstView)
#include "tst_view.moc"
