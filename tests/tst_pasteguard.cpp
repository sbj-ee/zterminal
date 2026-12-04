// Safe copy and paste, core parts: trailing-whitespace trimming of copied
// text, paste analysis (line count, preview, control characters, paced send
// time), the multi-line test every paste is gated on, the full-text
// visualization and the bracketed-paste probe.
#include "MouseSettings.hpp"
#include "PasteGuard.hpp"
#include "Selection.hpp"
#include "Terminal.hpp"

#include <QSignalSpy>
#include <QTest>

using namespace zterminal;

class TstPasteGuard : public QObject
{
    Q_OBJECT
    const QString delims = MouseSettings().wordDelimiters;

private slots:
    void copyTrimsTrailingWhitespace()
    {
        Terminal t(5, 30);
        // Printed trailing spaces and a tab, then erased cells after "c".
        t.feed("a b   \r\n\tx\t\r\nc\x1b[K\r\nend  ");
        Selection s;
        s.selectAll(t);
        QCOMPARE(s.text(t).split(QLatin1Char('\n')).mid(0, 4),
                 (QStringList{QStringLiteral("a b"), QStringLiteral("        x"), QStringLiteral("c"), QStringLiteral("end")}));
        // Off: spaces the program printed stay; never-written cells don't.
        QCOMPARE(s.text(t, false).split(QLatin1Char('\n')).mid(0, 4),
                 (QStringList{QStringLiteral("a b   "), QStringLiteral("        x"), QStringLiteral("c"),
                              QStringLiteral("end  ")}));
    }

    void partialLastLineIsTrimmedToo()
    {
        Terminal t(5, 30);
        t.feed("one   \r\ntwo   three");
        Selection s;
        s.begin({0, 0}, Selection::Mode::Char, t, delims);
        s.extend({1, 6}, t, delims); // "two   "
        QCOMPARE(s.text(t), QStringLiteral("one\ntwo"));
        QCOMPARE(s.text(t, false), QStringLiteral("one   \ntwo   "));
    }

    void analyzeCountsLines()
    {
        PasteInfo one = PasteInfo::analyze(QStringLiteral("show vlan"));
        QCOMPARE(one.lines, 1);
        QVERIFY(!one.needsConfirm());

        PasteInfo enter = PasteInfo::analyze(QStringLiteral("reload\n"));
        QCOMPARE(enter.lines, 1);
        QVERIFY(enter.endsWithNewline);
        QVERIFY(enter.needsConfirm()); // would run on paste

        PasteInfo three = PasteInfo::analyze(QStringLiteral("conf t\r\nhostname sw1\rend"));
        QCOMPARE(three.lines, 3);
        QVERIFY(!three.endsWithNewline);
        QVERIFY(three.needsConfirm());
        QCOMPARE(three.preview, QStringLiteral("conf t\nhostname sw1\nend"));
        QCOMPARE(three.bytes, qsizetype(23)); // CRLF -> CR

        QVERIFY(!PasteInfo::analyze(QString()).needsConfirm());
    }

    void previewIsLimitedAndShowsControls()
    {
        QString big;
        for (int i = 0; i < 50; ++i) {
            big += QStringLiteral("line %1\n").arg(i);
        }
        PasteInfo info = PasteInfo::analyze(big, 12);
        QCOMPARE(info.lines, 50);
        QCOMPARE(info.previewLines, 12);
        QVERIFY(info.preview.endsWith(QStringLiteral("line 11")));

        PasteInfo ctl = PasteInfo::analyze(QStringLiteral("echo hi\x1b[2K\x07\n"));
        QCOMPARE(ctl.controlChars, 2);
        QCOMPARE(ctl.preview, QStringLiteral("echo hi\u241b[2K\u2407"));

        PasteInfo longLine = PasteInfo::analyze(QString(500, QLatin1Char('x')) + QStringLiteral("\nb"), 12, 100);
        QCOMPARE(longLine.preview.split(QLatin1Char('\n')).front().size(), 101); // 100 + "…"
    }

    void lineBreakDetection()
    {
        QVERIFY(!PasteInfo::hasLineBreak(QString()));
        QVERIFY(!PasteInfo::hasLineBreak(QStringLiteral("show vlan brief")));
        QVERIFY(!PasteInfo::hasLineBreak(QStringLiteral("tab\tseparated  spaces")));
        QVERIFY(PasteInfo::hasLineBreak(QStringLiteral("a\nb")));
        QVERIFY(PasteInfo::hasLineBreak(QStringLiteral("a\rb")));
        QVERIFY(PasteInfo::hasLineBreak(QStringLiteral("a\r\nb")));
        QVERIFY(PasteInfo::hasLineBreak(QStringLiteral("ls\n"))); // a lone trailing newline runs the command
        QVERIFY(PasteInfo::hasLineBreak(QStringLiteral("ls\r")));
        QVERIFY(PasteInfo::hasLineBreak(QStringLiteral("ls\r\n")));
        QVERIFY(PasteInfo::hasLineBreak(QStringLiteral("\n")));
        // The gate and the analysis agree for every shape of text.
        for (const QString &t : {QString(), QStringLiteral("x"), QStringLiteral("x\n"), QStringLiteral("\n"),
                                 QStringLiteral("\r"), QStringLiteral("a\nb"), QStringLiteral("a\r\nb\r\n"),
                                 QStringLiteral("a\tb"), QStringLiteral("\x1b[2Jx")}) {
            QCOMPARE(PasteInfo::analyze(t).needsConfirm(), PasteInfo::hasLineBreak(t));
        }
    }

    void countsCharactersAndLines()
    {
        const PasteInfo i = PasteInfo::analyze(QStringLiteral("h\u00e9llo\r\nw\U0001F600rld\n"));
        QCOMPARE(i.lines, 2);
        QCOMPARE(i.chars, qsizetype(5 + 2 + 1 + 4 + 1)); // code points, not UTF-16 units
        QCOMPARE(PasteInfo::analyze(QString()).chars, qsizetype(0));
    }

    void visualizeShowsEverything()
    {
        // Plain text, newlines kept as real line breaks.
        QCOMPARE(PasteInfo::visualize(QStringLiteral("a\nb\n")), QStringLiteral("a\nb\n"));
        // TAB, CR (alone and in CRLF), ESC, BEL, NUL, DEL.
        QCOMPARE(PasteInfo::visualize(QStringLiteral("a\tb")), QStringLiteral("a\u2409b"));
        QCOMPARE(PasteInfo::visualize(QStringLiteral("a\r\nb")), QStringLiteral("a\u240d\nb"));
        QCOMPARE(PasteInfo::visualize(QStringLiteral("a\rb")), QStringLiteral("a\u240d\nb"));
        QCOMPARE(PasteInfo::visualize(QStringLiteral("\x1b[31m\x07")), QStringLiteral("\u241b[31m\u2407"));
        QCOMPARE(PasteInfo::visualize(QString(QChar(0))), QStringLiteral("\u2400"));
        QCOMPARE(PasteInfo::visualize(QString(QChar(0x7f))), QStringLiteral("\u2421"));
        // C1 controls as \xNN text.
        QCOMPARE(PasteInfo::visualize(QString(QChar(0x9b))), QStringLiteral("\\x9b"));
        QCOMPARE(PasteInfo::visualize(QString(QChar(0x85))), QStringLiteral("\\x85"));
        // Characters that hide text: zero-width space, right-to-left override,
        // BOM, paragraph separator.
        QCOMPARE(PasteInfo::visualize(QStringLiteral("a\u200b\u202e\ufeff\u2029")),
                 QStringLiteral("a\\u200b\\u202e\\ufeff\\u2029"));
        // Printable non-ASCII is untouched.
        QCOMPARE(PasteInfo::visualize(QStringLiteral("caf\u00e9 \u65e5\U0001F600")), QStringLiteral("caf\u00e9 \u65e5\U0001F600"));
        // Nothing is dropped or cut: a long paste is shown in full.
        QString big;
        for (int i = 0; i < 500; ++i) {
            big += QStringLiteral("line %1 ").arg(i) + QString(300, QLatin1Char('x')) + QLatin1Char('\n');
        }
        QCOMPARE(PasteInfo::visualize(big), big);
        // The count of control characters and of invisible ones.
        const PasteInfo ctl = PasteInfo::analyze(QStringLiteral("a\x1b\u200b\u202e\tb\n"));
        QCOMPARE(ctl.controlChars, 1); // ESC; TAB and the newline are not counted
        QCOMPARE(ctl.invisibleChars, 2);
    }

    void visualizeShowsSmugglingCharacters()
    {
        // Tag characters spell hidden ASCII ("rm" here) after a harmless line;
        // beyond the BMP they show as \UNNNNNNNN.
        QCOMPARE(PasteInfo::visualize(QStringLiteral("ls\U000E0072\U000E006D\n")),
                 QStringLiteral("ls\\U000e0072\\U000e006d\n"));
        QCOMPARE(PasteInfo::visualize(QStringLiteral("a\U000E0001\U000E007Fb")),
                 QStringLiteral("a\\U000e0001\\U000e007fb"));
        // Variation selectors (BMP and supplement), Hangul fillers, Mongolian
        // vowel separator, combining grapheme joiner, interlinear annotation.
        QCOMPARE(PasteInfo::visualize(QStringLiteral("a︀️\U000E0100\U000E01EFb")),
                 QStringLiteral("a\\ufe00\\ufe0f\\U000e0100\\U000e01efb"));
        QCOMPARE(PasteInfo::visualize(QStringLiteral("ㅤﾠᅟᅠ᠎͏￹")),
                 QStringLiteral("\\u3164\\uffa0\\u115f\\u1160\\u180e\\u034f\\ufff9"));
        // Neighbours of those ranges are ordinary text and left alone.
        QCOMPARE(PasteInfo::visualize(QStringLiteral("﷿︐\U000E0080\U000E01F0")),
                 QStringLiteral("﷿︐\U000E0080\U000E01F0"));
        const PasteInfo i = PasteInfo::analyze(QStringLiteral("ls\U000E0072\U000E006D️ㅤ\n"));
        QCOMPARE(i.invisibleChars, 4);
        QCOMPARE(i.controlChars, 0);
    }

    void visualizeWithALimit()
    {
        qsizetype shown = -1;
        // No limit: everything, and the count says so.
        QCOMPARE(PasteInfo::visualize(QStringLiteral("abc​def"), -1, &shown), QStringLiteral("abc\\u200bdef"));
        QCOMPARE(shown, qsizetype(7));
        // An escape that doesn't fit is left out whole, never cut in half.
        QCOMPARE(PasteInfo::visualize(QStringLiteral("abc​def"), 4, &shown), QStringLiteral("abc"));
        QCOMPARE(shown, qsizetype(3));
        QCOMPARE(PasteInfo::visualize(QStringLiteral("abc​def"), 9, &shown), QStringLiteral("abc\\u200b"));
        QCOMPARE(shown, qsizetype(4));
        // CRLF is shown as one unit (two characters of the text) or not at all.
        QCOMPARE(PasteInfo::visualize(QStringLiteral("ab\r\ncd"), 3, &shown), QStringLiteral("ab"));
        QCOMPARE(shown, qsizetype(2));
        QCOMPARE(PasteInfo::visualize(QStringLiteral("ab\r\ncd"), 4, &shown), QStringLiteral("ab␍\n"));
        QCOMPARE(shown, qsizetype(4));
        // A surrogate pair isn't split.
        QCOMPARE(PasteInfo::visualize(QStringLiteral("a\U0001F600b"), 2, &shown), QStringLiteral("a"));
        QCOMPARE(shown, qsizetype(1));
        QCOMPARE(PasteInfo::visualize(QStringLiteral("abc"), 0, &shown), QString());
        QCOMPARE(shown, qsizetype(0));
        // The output never passes the limit, however the text is made up.
        const QString zw(100000, QChar(0x200b));
        const QString cut = PasteInfo::visualize(zw, 1000, &shown);
        QVERIFY(cut.size() <= 1000);
        QCOMPARE(cut.size(), qsizetype(996)); // 166 whole "​" escapes
        QCOMPARE(shown, qsizetype(166));
    }

    void pacedTime()
    {
        QCOMPARE(PasteInfo::pacedMilliseconds("ab\rcd\r", 10, 100), qint64(10 + 10 + 100 + 10 + 10 + 100));
        QCOMPARE(PasteInfo::pacedMilliseconds("ab\rcd\r", 0, 250), qint64(500));
        QCOMPARE(PasteInfo::pacedMilliseconds("ab", 0, 0), qint64(0));
    }

    void bracketedPasteProbeSendsNothing()
    {
        Terminal t(5, 30);
        QSignalSpy out(&t, &Terminal::output);
        QVERIFY(!t.bracketedPasteEnabled());
        t.feed("\x1b[?2004h");
        QVERIFY(t.bracketedPasteEnabled());
        QCOMPARE(out.count(), 0);
        t.feed("\x1b[?2004l");
        QVERIFY(!t.bracketedPasteEnabled());
        // Paste still wraps only when on.
        t.feed("\x1b[?2004h");
        t.paste(QStringLiteral("a\nb"));
        QByteArray all;
        for (const auto &a : out) {
            all += a.at(0).toByteArray();
        }
        QCOMPARE(all, QByteArray("\x1b[200~a\rb\x1b[201~"));
    }
};

QTEST_GUILESS_MAIN(TstPasteGuard)
#include "tst_pasteguard.moc"
