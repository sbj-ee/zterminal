// Safe copy and paste in the UI (offscreen): Preferences toggles (on by
// default), plain-text trimmed copy, and the multi-line paste confirmation
// (line count, the whole text with controls visible, Cancel as the default
// button, Escape/Enter cancel, Alt+P pastes, every paste path gated, the
// original bytes sent on Paste with bracketed paste on and off, "don't ask
// again", bracketed-paste note).
// Serial pacing with the confirmation is covered in tst_serialui.
#include "AppSettings.hpp"
#include "MouseSettings.hpp"
#include "CommandLine.hpp"
#include "MainWindow.hpp"
#include "PasteConfirmDialog.hpp"
#include "PasteGuard.hpp"
#include "PreferencesDialog.hpp"
#include "Terminal.hpp"
#include "TerminalView.hpp"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QClipboard>
#include <QLabel>
#include <QMessageBox>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextLayout>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <functional>
#include <utility>
#include <vector>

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

struct Seen {
    bool shown = false;
    QString summary, notes, preview;
};

// Answer the next paste confirmation: accept or cancel, optionally ticking
// "Don't ask again". Records what it showed.
void answerPaste(Seen *seen, bool accept, bool dontAsk = false)
{
    auto *timer = new QTimer;
    timer->setInterval(20);
    QObject::connect(timer, &QTimer::timeout, [=]() {
        QWidget *m = QApplication::activeModalWidget();
        if (!m || m->objectName() != QLatin1String("pasteConfirmDialog")) {
            return;
        }
        seen->shown = true;
        seen->summary = child<QLabel>(m, "pasteSummary")->text();
        if (auto *n = m->findChild<QLabel *>(QStringLiteral("pasteNotes"))) {
            seen->notes = n->text();
        }
        seen->preview = child<QPlainTextEdit>(m, "pastePreview")->toPlainText();
        child<QCheckBox>(m, "dontAskAgain")->setChecked(dontAsk);
        if (accept) {
            child<QPushButton>(m, "pasteButton")->click();
        } else {
            QMetaObject::invokeMethod(m, "reject");
        }
        timer->stop();
        timer->deleteLater();
    });
    timer->start();
}

// Run `act` on the next paste confirmation (a real, modal, offscreen dialog),
// then close it if `act` didn't. Fails the test if none appears.
void withPasteDialog(Seen *seen, std::function<void(QDialog *)> act)
{
    auto *timer = new QTimer;
    timer->setInterval(20);
    QObject::connect(timer, &QTimer::timeout, [=]() {
        auto *m = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!m || m->objectName() != QLatin1String("pasteConfirmDialog")) {
            return;
        }
        timer->stop();
        timer->deleteLater();
        seen->shown = true;
        seen->summary = child<QLabel>(m, "pasteSummary")->text();
        if (auto *n = m->findChild<QLabel *>(QStringLiteral("pasteNotes"))) {
            seen->notes = n->text();
        }
        seen->preview = child<QPlainTextEdit>(m, "pastePreview")->toPlainText();
        act(m);
        if (m->isVisible()) {
            m->reject();
        }
    });
    timer->start();
}

LaunchRequest idle()
{
    return parseCommandLine({QStringLiteral("-e"), QStringLiteral("sleep"), QStringLiteral("60")});
}

QByteArray sentBy(QSignalSpy &spy)
{
    QByteArray all;
    for (const auto &a : spy) {
        all += a.at(0).toByteArray();
    }
    spy.clear();
    return all;
}

} // namespace

class TstSafePaste : public QObject
{
    Q_OBJECT

private slots:
    void init()
    {
        AppSettings{}.save(); // defaults for every test
    }

    void defaultsAndPreferences()
    {
        AppSettings d;
        QVERIFY(d.trimCopiedWhitespace);
        QVERIFY(d.confirmMultilinePaste);
        PreferencesDialog dlg(d);
        auto *trim = child<QCheckBox>(&dlg, "trimCopiedWhitespace");
        auto *confirm = child<QCheckBox>(&dlg, "confirmMultilinePaste");
        QVERIFY(trim->isChecked());
        QVERIFY(confirm->isChecked());
        QCOMPARE(confirm->text(), QStringLiteral("Confirm before pasting multiple lines"));
        trim->setChecked(false);
        confirm->setChecked(false);
        const AppSettings r = dlg.result();
        QVERIFY(!r.trimCopiedWhitespace);
        QVERIFY(!r.confirmMultilinePaste);
        QVERIFY(r != d);
        QTemporaryDir tmp;
        QSettings ini(tmp.filePath(QStringLiteral("z.ini")), QSettings::IniFormat);
        r.save(ini);
        QCOMPARE(ini.value(QStringLiteral("clipboard/trimTrailingWhitespace")).toBool(), false);
        QCOMPARE(ini.value(QStringLiteral("clipboard/confirmMultilinePaste")).toBool(), false);
        QVERIFY(AppSettings::load(ini) == r);
    }

    void copyIsPlainAndTrimmed()
    {
        MainWindow w(idle(), {});
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.terminal()->feed("\x1b[1;31mred   \x1b[0m\r\n  ok\t\r\n");
        w.action(QStringLiteral("selectAll"))->trigger();
        w.action(QStringLiteral("copy"))->trigger();
        const QMimeData *md = QApplication::clipboard()->mimeData(QClipboard::Clipboard);
        QVERIFY(md);
        QVERIFY(!md->hasHtml());
        QVERIFY(QApplication::clipboard()->text().startsWith(QStringLiteral("red\n  ok\n")));

        AppSettings s;
        s.trimCopiedWhitespace = false;
        w.setSettings(s);
        w.action(QStringLiteral("copy"))->trigger();
        QVERIFY2(QApplication::clipboard()->text().startsWith(QStringLiteral("red   \n  ok")),
                 qPrintable(QApplication::clipboard()->text()));
    }

    void singleLineNeedsNoConfirmation()
    {
        MainWindow w(idle(), {});
        w.show();
        QSignalSpy out(w.terminal(), &Terminal::output);
        QApplication::clipboard()->setText(QStringLiteral("show vlan brief"));
        w.action(QStringLiteral("paste"))->trigger();
        QCOMPARE(sentBy(out), QByteArray("show vlan brief"));
    }

    void multiLineAsksAndCancelSendsNothing()
    {
        MainWindow w(idle(), {});
        w.show();
        QSignalSpy out(w.terminal(), &Terminal::output);
        QApplication::clipboard()->setText(QStringLiteral("conf t\ninterface Gi1/0/1\n shutdown\nend\n"));
        Seen seen;
        answerPaste(&seen, false);
        w.action(QStringLiteral("paste"))->trigger();
        QVERIFY(seen.shown);
        QVERIFY2(seen.summary.contains(QStringLiteral("Paste 4 lines")), qPrintable(seen.summary));
        QCOMPARE(seen.preview, QStringLiteral("conf t\ninterface Gi1/0/1\n shutdown\nend\n")); // exactly the text, trailing newline too
        QVERIFY(seen.notes.contains(QStringLiteral("like pressing Enter")));
        QVERIFY(sentBy(out).isEmpty());

        // Accept: sent, with CR line ends.
        Seen again;
        answerPaste(&again, true);
        w.action(QStringLiteral("paste"))->trigger();
        QVERIFY(again.shown);
        QCOMPARE(sentBy(out), QByteArray("conf t\rinterface Gi1/0/1\r shutdown\rend\r"));
        QVERIFY(!w.pasteConfirmSkipped());
    }

    void trailingNewlineCountsAsMultiLine()
    {
        MainWindow w(idle(), {});
        w.show();
        QApplication::clipboard()->setText(QStringLiteral("reload\n"));
        Seen seen;
        answerPaste(&seen, false);
        w.action(QStringLiteral("paste"))->trigger();
        QVERIFY(seen.shown);
        QVERIFY(seen.summary.contains(QStringLiteral("Paste 1 line ")));
    }

    void dontAskAgainLastsForThisWindow()
    {
        MainWindow w(idle(), {});
        w.show();
        QSignalSpy out(w.terminal(), &Terminal::output);
        QApplication::clipboard()->setText(QStringLiteral("a\nb"));
        Seen seen;
        answerPaste(&seen, true, true);
        w.action(QStringLiteral("paste"))->trigger();
        QVERIFY(seen.shown);
        QVERIFY(w.pasteConfirmSkipped());
        QCOMPARE(sentBy(out), QByteArray("a\rb"));
        // No dialog now (one would block: the test would time out).
        w.action(QStringLiteral("paste"))->trigger();
        QCOMPARE(sentBy(out), QByteArray("a\rb"));

        // A new window (session) asks again.
        MainWindow other(idle(), {});
        other.show();
        Seen next;
        answerPaste(&next, false);
        other.action(QStringLiteral("paste"))->trigger();
        QVERIFY(next.shown);
    }

    void cancelWithDontAskDoesNotDisable()
    {
        MainWindow w(idle(), {});
        w.show();
        QApplication::clipboard()->setText(QStringLiteral("a\nb"));
        Seen seen;
        answerPaste(&seen, false, true);
        w.action(QStringLiteral("paste"))->trigger();
        QVERIFY(seen.shown);
        QVERIFY(!w.pasteConfirmSkipped());
    }

    void settingOffPastesDirectly()
    {
        MainWindow w(idle(), {});
        w.show();
        AppSettings s;
        s.confirmMultilinePaste = false;
        w.setSettings(s);
        QSignalSpy out(w.terminal(), &Terminal::output);
        QApplication::clipboard()->setText(QStringLiteral("x\ny\n"));
        w.action(QStringLiteral("paste"))->trigger();
        QCOMPARE(sentBy(out), QByteArray("x\ry\r"));
    }

    void bracketedPasteIsNotedAndUsed()
    {
        MainWindow w(idle(), {});
        w.show();
        w.terminal()->feed("\x1b[?2004h"); // as bash/zsh/vim do
        QSignalSpy out(w.terminal(), &Terminal::output);
        QApplication::clipboard()->setText(QStringLiteral("echo 1\necho 2\n"));
        Seen seen;
        answerPaste(&seen, true);
        w.action(QStringLiteral("paste"))->trigger();
        QVERIFY(seen.shown);
        QVERIFY2(seen.notes.contains(QStringLiteral("bracketed paste")), qPrintable(seen.notes));
        QCOMPARE(sentBy(out), QByteArray("\x1b[200~echo 1\recho 2\r\x1b[201~"));
    }

    void controlCharactersAreVisibleInPreview()
    {
        MainWindow w(idle(), {});
        w.show();
        QApplication::clipboard()->setText(QStringLiteral("ls\x1b[8m secret\nrm -rf /tmp/x\n"));
        Seen seen;
        answerPaste(&seen, false);
        w.action(QStringLiteral("paste"))->trigger();
        QVERIFY(seen.shown);
        QVERIFY(seen.preview.startsWith(QStringLiteral("ls\u241b[8m secret")));
        QVERIFY(seen.notes.contains(QStringLiteral("1 control character")));
    }

    void dialogShowsTheWholeTextAndCounts()
    {
        MainWindow w(idle(), {});
        w.show();
        QString text;
        for (int i = 0; i < 40; ++i) {
            text += QStringLiteral("echo %1 \t# tabbed\r\n").arg(i);
        }
        text += QStringLiteral("last\x1b[0m");
        QApplication::clipboard()->setText(text);
        Seen seen;
        withPasteDialog(&seen, [&](QDialog *d) {
            QVERIFY(child<QPlainTextEdit>(d, "pastePreview")->isReadOnly());
            QCOMPARE(child<QPlainTextEdit>(d, "pastePreview")->font(), QFontDatabase::systemFont(QFontDatabase::FixedFont));
        });
        w.action(QStringLiteral("paste"))->trigger();
        QVERIFY(seen.shown);
        QVERIFY2(seen.summary.contains(QStringLiteral("Paste 41 lines")), qPrintable(seen.summary));
        QVERIFY2(seen.summary.contains(QStringLiteral("%1 characters").arg(text.size())), qPrintable(seen.summary));
        // All 41 lines, none cut; TAB, CR and ESC visible; line breaks real.
        QCOMPARE(seen.preview.count(QLatin1Char('\n')), 40);
        QVERIFY(seen.preview.startsWith(QStringLiteral("echo 0 \u2409# tabbed\u240d\necho 1 ")));
        QVERIFY(seen.preview.contains(QStringLiteral("echo 39 ")));
        QVERIFY(seen.preview.endsWith(QStringLiteral("last\u241b[0m")));
        QVERIFY(!seen.preview.contains(QLatin1Char('\x1b')));
        QVERIFY(!seen.preview.contains(QLatin1Char('\t')));
    }

    void standInsAreHighlightedAndNotesExplainThem()
    {
        // A real ESC and a real zero-width space next to the same things
        // typed out: only the real ones are highlighted.
        const QString text = QStringLiteral("a") + QChar(0x1b) + QStringLiteral(" \\x1b ") + QChar(0x200b)
            + QStringLiteral(" \\u200b\tz\n");
        PasteConfirmDialog::Context ctx;
        PasteConfirmDialog d(text, ctx);
        auto *view = child<QPlainTextEdit>(&d, "pastePreview");
        QCoreApplication::processEvents(); // the highlighter runs once the event loop does
        // Highlighter formats live on each block's layout, not in the document.
        const auto boldAt = [&](int pos) {
            const QTextBlock block = view->document()->findBlock(pos);
            const int at = pos - block.position();
            for (const QTextLayout::FormatRange &r : block.layout()->formats()) {
                if (at >= r.start && at < r.start + r.length && r.format.fontWeight() == QFont::Bold) {
                    return true;
                }
            }
            return false;
        };
        const QString shown = view->toPlainText();
        QCOMPARE(shown.at(1), QChar(0x241b));
        QVERIFY(boldAt(1)); // real ESC
        QVERIFY(!boldAt(0));
        const int typedEsc = static_cast<int>(shown.indexOf(QStringLiteral("\\x1b")));
        QVERIFY(!boldAt(typedEsc)); // typed out: plain
        const int realZw = static_cast<int>(shown.indexOf(QStringLiteral("\\u200b")));
        const int typedZw = static_cast<int>(shown.indexOf(QStringLiteral("\\u200b"), realZw + 1));
        QVERIFY(boldAt(realZw) && boldAt(realZw + 5));
        QVERIFY(!boldAt(typedZw) && !boldAt(typedZw + 5));
        QVERIFY(boldAt(static_cast<int>(shown.indexOf(QChar(0x2409))))); // tab
        // The notes say what's highlighted and what happens to each kind.
        const QString notes = child<QLabel>(&d, "pasteNotes")->text();
        QVERIFY2(notes.contains(QStringLiteral("1 control character(s), highlighted below")), qPrintable(notes));
        QVERIFY(notes.contains(QStringLiteral("are removed before sending")));
        QVERIFY(!notes.contains(QStringLiteral("except tab")));
        QVERIFY(notes.contains(QStringLiteral("Tabs are highlighted below as ") + QChar(0x2409)
                               + QStringLiteral(" and sent as tabs: a shell may take")));
        QVERIFY(notes.contains(QStringLiteral("1 invisible formatting character(s)")));
        QVERIFY(notes.contains(QStringLiteral("\\uNNNN (or \\UNNNNNNNN above U+FFFF)")));
        QVERIFY(notes.contains(QStringLiteral("They are sent as they are.")));
        // With bracketed paste the shell gets the tabs as text: no completion warning.
        ctx.bracketedPaste = true;
        PasteConfirmDialog b(text, ctx);
        const QString bn = child<QLabel>(&b, "pasteNotes")->text();
        QVERIFY(bn.contains(QStringLiteral("sent as tabs.")));
        QVERIFY(!bn.contains(QStringLiteral("complete")));
        // No tabs, no tab note.
        PasteConfirmDialog n(QStringLiteral("a\nb"), ctx);
        QVERIFY(!child<QLabel>(&n, "pasteNotes")->text().contains(QStringLiteral("Tabs")));
    }

    void manyStandInsStayQuick()
    {
        // Worst case for layout and highlighting: one line of stand-ins
        // alternating with letters, so no spans merge and every character
        // switches font. Folding keeps each row short.
        QString text;
        for (int i = 0; i < 32767; ++i) { // 65,535 characters with the newline: just under the limit
            text += QLatin1Char('a');
            text += QChar(0x01);
        }
        text += QLatin1Char('\n');
        QElapsedTimer t;
        t.start();
        PasteConfirmDialog d(text, {});
        d.show();
        QCoreApplication::processEvents();
        qInfo("dialog with 64K alternating stand-ins on one line: %lld ms", t.elapsed());
        QVERIFY(t.elapsed() < 5000);
        QCOMPARE(child<QPlainTextEdit>(&d, "pastePreview")->toPlainText(),
                 PasteInfo::visualizeForView(text, -1, PasteConfirmDialog::kMaxLine).text);
    }

    void pasteAtTheLimitIsShownInFull()
    {
        // Exactly kMaxPasteChars, many lines: confirmed, shown whole, sent.
        QString text;
        while (text.size() < PasteInfo::kMaxPasteChars - 80) {
            text += QString(79, QLatin1Char('x')) + QLatin1Char('\n');
        }
        text += QString(PasteInfo::kMaxPasteChars - text.size() - 1, QLatin1Char('y')) + QLatin1Char('\n');
        QCOMPARE(text.size(), PasteInfo::kMaxPasteChars);
        QVERIFY(!PasteInfo::exceedsLimit(text));
        MainWindow w(idle(), {});
        w.show();
        QSignalSpy out(w.terminal(), &Terminal::output);
        QApplication::clipboard()->setText(text);
        Seen seen;
        withPasteDialog(&seen, [](QDialog *d) { child<QPushButton>(d, "pasteButton")->click(); });
        w.action(QStringLiteral("paste"))->trigger();
        QVERIFY(seen.shown);
        QCOMPARE(seen.preview, text);
        QVERIFY(!seen.notes.contains(QStringLiteral("continue on the next row")));
        QCOMPARE(sentBy(out), Terminal::preparePasteBytes(text));

        // A long single row at the limit is folded, not cut.
        const QString row = QString(PasteInfo::kMaxPasteChars - 1, QChar(0x200b)) + QLatin1Char('\n');
        PasteConfirmDialog d(row, {});
        const QString shown = child<QPlainTextEdit>(&d, "pastePreview")->toPlainText();
        QCOMPARE(shown, PasteInfo::visualizeForView(row, -1, PasteConfirmDialog::kMaxLine).text);
        QCOMPARE(shown.count(QStringLiteral("\\u200b")), PasteInfo::kMaxPasteChars - 1);
        for (const QString &r : shown.split(QLatin1Char('\n'))) {
            QVERIFY(r.size() <= PasteConfirmDialog::kMaxLine + 10);
        }
    }

    void limitCountsCodePoints()
    {
        // 65,536 emoji are 131,072 UTF-16 units but 65,536 characters: allowed.
        QString emoji;
        for (int i = 0; i < PasteInfo::kMaxPasteChars; ++i) {
            emoji += QStringLiteral("\U0001F600");
        }
        QCOMPARE(PasteInfo::codePoints(emoji), PasteInfo::kMaxPasteChars);
        QVERIFY(!PasteInfo::exceedsLimit(emoji));
        QVERIFY(PasteInfo::exceedsLimit(emoji + QLatin1Char('x')));
    }

    void overTheLimitIsRefusedOnEveryPath()
    {
        MainWindow w(idle(), {});
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        w.terminal()->feed("\x1b[?2004h"); // bracketed paste on: not even the markers may go out
        QSignalSpy out(w.terminal(), &Terminal::output);
        auto mouseClick = [&](Qt::MouseButton b) {
            const QPoint p(5, 5);
            for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
                QMouseEvent e(type, QPointF(p), QPointF(w.view()->viewport()->mapToGlobal(p)), b,
                              type == QEvent::MouseButtonPress ? b : Qt::NoButton, {});
                QApplication::sendEvent(w.view()->viewport(), &e);
            }
        };
        MouseSettings m;
        m.middleClick = MiddleClickAction::PasteClipboard;
        w.view()->setMouseSettings(m);
        const QString oneLine(PasteInfo::kMaxPasteChars + 1, QLatin1Char('a')); // 65,537, no line break
        const QString lines = QString(PasteInfo::kMaxPasteChars, QLatin1Char('b')) + QLatin1Char('\n');
        const std::vector<std::pair<const char *, std::function<void()>>> paths = {
            {"Edit > Paste", [&]() { w.action(QStringLiteral("paste"))->trigger(); }},
            {"right-click", [&]() { mouseClick(Qt::RightButton); }},
            {"middle-click", [&]() { mouseClick(Qt::MiddleButton); }},
            {"Edit > Paste Primary (CLIPBOARD as PRIMARY here)", [&]() {
                 if (QApplication::clipboard()->supportsSelection()) {
                     QApplication::clipboard()->setText(QApplication::clipboard()->text(), QClipboard::Selection);
                     w.action(QStringLiteral("pastePrimary"))->trigger();
                 } else {
                     w.view()->pasteClipboard();
                 }
             }},
        };
        // Also with the confirmation turned off: the limit doesn't depend on it.
        for (bool confirm : {true, false}) {
            AppSettings s;
            s.confirmMultilinePaste = confirm;
            s.mouse.middleClick = MiddleClickAction::PasteClipboard; // setSettings sets the view's mouse too
            w.setSettings(s);
            for (const QString &text : {oneLine, lines}) {
                QApplication::clipboard()->setText(text);
                for (const auto &[name, run] : paths) {
                    QString msg;
                    bool confirmShown = false;
                    auto *timer = new QTimer;
                    timer->setInterval(20);
                    QObject::connect(timer, &QTimer::timeout, [&, timer]() {
                        QWidget *mw = QApplication::activeModalWidget();
                        if (!mw) {
                            return;
                        }
                        if (mw->objectName() == QLatin1String("pasteConfirmDialog")) {
                            confirmShown = true;
                        } else if (auto *box = qobject_cast<QMessageBox *>(mw)) {
                            msg = box->objectName() + QLatin1Char('|') + box->text();
                        }
                        QMetaObject::invokeMethod(mw, "reject");
                        timer->stop();
                        timer->deleteLater();
                    });
                    timer->start();
                    run();
                    QVERIFY2(!confirmShown, name); // refused before the confirmation
                    QVERIFY2(msg.startsWith(QStringLiteral("pasteTooLarge|")), name);
                    QVERIFY2(msg.contains(QStringLiteral("%1 characters").arg(text.size())), qPrintable(msg));
                    QVERIFY2(msg.contains(QStringLiteral("limit is %1").arg(PasteInfo::kMaxPasteChars)), qPrintable(msg));
                    QVERIFY2(sentBy(out).isEmpty(), name);
                }
            }
        }
    }

    void cancelIsTheDefaultAndEnterEscapeCancel()
    {
        MainWindow w(idle(), {});
        w.show();
        QSignalSpy out(w.terminal(), &Terminal::output);
        QApplication::clipboard()->setText(QStringLiteral("rm a\nrm b\n"));

        // Initial state: Cancel is the default button and has the focus.
        Seen s1;
        withPasteDialog(&s1, [](QDialog *d) {
            auto *cancel = d->findChild<QDialogButtonBox *>(QStringLiteral("buttons"))->button(QDialogButtonBox::Cancel);
            QVERIFY(cancel->isDefault());
            QVERIFY(!child<QPushButton>(d, "pasteButton")->isDefault());
            QCOMPARE(d->focusWidget(), cancel);
            QTest::keyClick(d->focusWidget(), Qt::Key_Return); // Enter must not confirm
            QCOMPARE(d->result(), int(QDialog::Rejected));
        });
        w.action(QStringLiteral("paste"))->trigger();
        QVERIFY(s1.shown);
        QVERIFY(sentBy(out).isEmpty());

        Seen s2;
        withPasteDialog(&s2, [](QDialog *d) {
            QTest::keyClick(d, Qt::Key_Enter); // keypad Enter, sent to the dialog itself
            QCOMPARE(d->result(), int(QDialog::Rejected));
        });
        w.action(QStringLiteral("paste"))->trigger();
        QVERIFY(s2.shown);
        QVERIFY(sentBy(out).isEmpty());

        Seen s3;
        withPasteDialog(&s3, [](QDialog *d) {
            QTest::keyClick(d, Qt::Key_Escape);
            QCOMPARE(d->result(), int(QDialog::Rejected));
        });
        w.action(QStringLiteral("paste"))->trigger();
        QVERIFY(s3.shown);
        QVERIFY(sentBy(out).isEmpty());
    }

    void pasteNeedsExplicitActivation()
    {
        MainWindow w(idle(), {});
        w.show();
        QSignalSpy out(w.terminal(), &Terminal::output);
        QApplication::clipboard()->setText(QStringLiteral("one\ntwo"));

        // Keyboard focus on Paste, then Space.
        Seen s1;
        withPasteDialog(&s1, [](QDialog *d) {
            auto *paste = child<QPushButton>(d, "pasteButton");
            paste->setFocus();
            QTest::keyClick(paste, Qt::Key_Space);
            QCOMPARE(d->result(), int(QDialog::Accepted));
        });
        w.action(QStringLiteral("paste"))->trigger();
        QCOMPARE(sentBy(out), QByteArray("one\rtwo"));

        // The Alt+P mnemonic is on the button (not on macOS); a click always works.
        Seen s2;
        withPasteDialog(&s2, [](QDialog *d) {
            auto *paste = child<QPushButton>(d, "pasteButton");
#ifndef Q_OS_MACOS // macOS has no Alt mnemonics: Qt drops the & there
            QCOMPARE(QKeySequence::mnemonic(paste->text()), QKeySequence(Qt::ALT | Qt::Key_P));
#endif
            paste->click();
        });
        w.action(QStringLiteral("paste"))->trigger();
        QCOMPARE(sentBy(out), QByteArray("one\rtwo"));
    }

    void confirmedPasteSendsTheOriginalText()
    {
        MainWindow w(idle(), {});
        w.show();
        QSignalSpy out(w.terminal(), &Terminal::output);
        // TAB, CRLF, a lone CR, ESC (stripped by the existing filter) and a
        // forged end-of-paste marker (removed by it): all exactly as before.
        const QString text = QStringLiteral("a\tb\r\nc\rd\x1b[31me\x1b[201~f\n");
        const QByteArray expected = Terminal::preparePasteBytes(text);
        QCOMPARE(expected, QByteArray("a\tb\rc\rd[31mef\r"));
        QApplication::clipboard()->setText(text);

        // Bracketed paste off.
        Seen s1;
        withPasteDialog(&s1, [](QDialog *d) { child<QPushButton>(d, "pasteButton")->click(); });
        w.action(QStringLiteral("paste"))->trigger();
        QVERIFY(s1.shown);
        QCOMPARE(sentBy(out), expected);

        // Bracketed paste on: wrapped, same bytes inside, never the visualization.
        w.terminal()->feed("\x1b[?2004h");
        Seen s2;
        withPasteDialog(&s2, [](QDialog *d) { child<QPushButton>(d, "pasteButton")->click(); });
        w.action(QStringLiteral("paste"))->trigger();
        QVERIFY(s2.shown);
        QCOMPARE(sentBy(out), QByteArray("\x1b[200~") + expected + QByteArray("\x1b[201~"));

        // Cancel with bracketed paste on: nothing, not even the markers.
        Seen s3;
        withPasteDialog(&s3, [](QDialog *d) { d->reject(); });
        w.action(QStringLiteral("paste"))->trigger();
        QVERIFY(s3.shown);
        QVERIFY(sentBy(out).isEmpty());
    }

    void everyPastePathIsGated()
    {
        MainWindow w(idle(), {});
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QSignalSpy out(w.terminal(), &Terminal::output);
        QApplication::clipboard()->setText(QStringLiteral("p\nq\n"));
        MouseSettings m;
        m.middleClick = MiddleClickAction::PasteClipboard;
        w.view()->setMouseSettings(m);

        auto mouseClick = [&](Qt::MouseButton b) {
            const QPoint p(5, 5);
            for (auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
                QMouseEvent e(type, QPointF(p), QPointF(w.view()->viewport()->mapToGlobal(p)), b,
                              type == QEvent::MouseButtonPress ? b : Qt::NoButton, {});
                QApplication::sendEvent(w.view()->viewport(), &e);
            }
        };
        // Each path must show the dialog (Cancel here: nothing may be sent).
        const std::vector<std::pair<const char *, std::function<void()>>> paths = {
            {"Edit > Paste / Ctrl+Shift+V", [&]() { w.action(QStringLiteral("paste"))->trigger(); }},
            {"context menu Paste",
             [&]() {
                 QAction *a = nullptr;
                 for (QAction *c : w.contextMenu()->actions()) {
                     if (c->objectName() == QLatin1String("paste")) {
                         a = c;
                     }
                 }
                 QVERIFY(a);
                 a->trigger();
             }},
            {"right-click", [&]() { mouseClick(Qt::RightButton); }},
            {"middle-click (CLIPBOARD)", [&]() { mouseClick(Qt::MiddleButton); }},
            {"middle-click (PRIMARY)",
             [&]() {
                 MouseSettings pm;
                 pm.middleClick = MiddleClickAction::PastePrimary;
                 w.view()->setMouseSettings(pm);
                 w.terminal()->feed("p\r\nq\r\n");
                 w.action(QStringLiteral("selectAll"))->trigger(); // fills PRIMARY (or the fallback)
                 mouseClick(Qt::MiddleButton);
             }},
            {"Edit > Paste Primary", [&]() { w.action(QStringLiteral("pastePrimary"))->trigger(); }},
        };
        for (const auto &[name, run] : paths) {
            Seen seen;
            withPasteDialog(&seen, [](QDialog *d) { d->reject(); });
            run();
            QVERIFY2(seen.shown, name);
            QVERIFY2(sentBy(out).isEmpty(), name);
        }
        // And a single line goes straight through on every path (no dialog).
        QApplication::clipboard()->setText(QStringLiteral("one line"));
        MouseSettings cm;
        cm.middleClick = MiddleClickAction::PasteClipboard;
        w.view()->setMouseSettings(cm);
        mouseClick(Qt::RightButton);
        QCOMPARE(sentBy(out), QByteArray("one line"));
        mouseClick(Qt::MiddleButton);
        QCOMPARE(sentBy(out), QByteArray("one line"));
        w.action(QStringLiteral("paste"))->trigger();
        QCOMPARE(sentBy(out), QByteArray("one line"));
    }
};

QTEST_MAIN(TstSafePaste)
#include "tst_safepaste.moc"
