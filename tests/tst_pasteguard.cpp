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
        QCOMPARE(three.bytes, qsizetype(23)); // CRLF -> CR

        QVERIFY(!PasteInfo::analyze(QString()).needsConfirm());
    }

    void analyzeCountsControls()
    {
        QString big;
        for (int i = 0; i < 50; ++i) {
            big += QStringLiteral("line %1\n").arg(i);
        }
        QCOMPARE(PasteInfo::analyze(big).lines, 50);
        PasteInfo ctl = PasteInfo::analyze(QStringLiteral("echo hi\x1b[2K\x07\n"));
        QCOMPARE(ctl.controlChars, 2);
    }

    void visualizeMarksStandIns()
    {
        using M = PasteInfo::Mark;
        // Plain text: nothing marked.
        QVERIFY(PasteInfo::visualizeForView(QStringLiteral("a\nb"), -1, -1).marks.isEmpty());
        // ESC (1 symbol), a C1 (4-char code), CR of a CRLF (the symbol, not the break).
        const QString t = QStringLiteral("a") + QChar(0x1b) + QStringLiteral("b") + QChar(0x85)
            + QStringLiteral("c\r\nd");
        const PasteInfo::Shown v = PasteInfo::visualizeForView(t, -1, -1);
        QCOMPARE(v.marks, (QList<M>{{1, 1}, {3, 4}, {8, 1}}));
        QCOMPARE(v.text.mid(3, 4), QStringLiteral("\\x85"));
        QCOMPARE(v.text.at(8), QChar(0x240d));
        // A run of stand-ins is one span, and a typed-out code is not marked.
        const PasteInfo::Shown run = PasteInfo::visualizeForView(QString(3, QChar(0x200b)) + QStringLiteral("\\u200b"), -1, -1);
        QCOMPARE(run.marks, (QList<M>{{0, 18}}));
        // A stand-in left out by the limit isn't marked.
        QVERIFY(PasteInfo::visualizeForView(QStringLiteral("ab") + QChar(0x200b), 4, -1).marks.isEmpty());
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
        QCOMPARE(PasteInfo::visualize(QStringLiteral("a\ufe00\ufe0f\U000E0100\U000E01EFb")),
                 QStringLiteral("a\\ufe00\\ufe0f\\U000e0100\\U000e01efb"));
        QCOMPARE(PasteInfo::visualize(QStringLiteral("\u3164\uffa0\u115f\u1160\u180e\u034f\ufff9")),
                 QStringLiteral("\\u3164\\uffa0\\u115f\\u1160\\u180e\\u034f\\ufff9"));
        // Neighbours of those ranges are ordinary text and left alone.
        QCOMPARE(PasteInfo::visualize(QStringLiteral("﷿︐\U000E0080\U000E01F0")),
                 QStringLiteral("﷿︐\U000E0080\U000E01F0"));
        const PasteInfo i = PasteInfo::analyze(QStringLiteral("ls\U000E0072\U000E006D\ufe0f\u3164\n"));
        QCOMPARE(i.invisibleChars, 4);
        QCOMPARE(i.controlChars, 0);
    }

    void visualizeWithALimit()
    {
        const QString zwText = QStringLiteral("abc") + QChar(0x200b) + QStringLiteral("def");
        const auto shown = [](const QString &t, qsizetype max) { return PasteInfo::visualizeForView(t, max, -1); };
        // No limit: everything, and the count says so.
        QCOMPARE(shown(zwText, -1).text, QStringLiteral("abc\\u200bdef"));
        QCOMPARE(shown(zwText, -1).chars, qsizetype(7));
        // An escape that doesn't fit is left out whole, never cut in half.
        QCOMPARE(shown(zwText, 4).text, QStringLiteral("abc"));
        QCOMPARE(shown(zwText, 4).chars, qsizetype(3));
        QCOMPARE(shown(zwText, 9).text, QStringLiteral("abc\\u200b"));
        QCOMPARE(shown(zwText, 9).chars, qsizetype(4));
        // CRLF is shown as one unit (two characters of the text) or not at all.
        QCOMPARE(shown(QStringLiteral("ab\r\ncd"), 3).text, QStringLiteral("ab"));
        QCOMPARE(shown(QStringLiteral("ab\r\ncd"), 3).chars, qsizetype(2));
        QCOMPARE(shown(QStringLiteral("ab\r\ncd"), 4).text, QStringLiteral("ab") + QChar(0x240d) + QLatin1Char('\n'));
        QCOMPARE(shown(QStringLiteral("ab\r\ncd"), 4).chars, qsizetype(4));
        // A surrogate pair isn't split.
        const QString emoji = QStringLiteral("a") + QString::fromUcs4(U"\U0001F600") + QStringLiteral("b");
        QCOMPARE(shown(emoji, 2).text, QStringLiteral("a"));
        QCOMPARE(shown(emoji, 2).chars, qsizetype(1));
        QCOMPARE(shown(QStringLiteral("abc"), 0).text, QString());
        QCOMPARE(shown(QStringLiteral("abc"), 0).chars, qsizetype(0));
        // The output never passes the limit, however the text is made up.
        const PasteInfo::Shown cut = shown(QString(100000, QChar(0x200b)), 1000);
        QCOMPARE(cut.text.size(), qsizetype(996)); // 166 whole "\u200b" escapes
        QCOMPARE(cut.chars, qsizetype(166));
    }

    void visualizeFoldsLongRows()
    {
        using M = PasteInfo::Mark;
        const QChar fold(0x21aa);
        // A row reaching maxLine continues on a new row after a marked U+21AA.
        PasteInfo::Shown s = PasteInfo::visualizeForView(QStringLiteral("abcdefg\nhi"), -1, 3);
        QCOMPARE(s.text, QStringLiteral("abc\n") + fold + QStringLiteral("de\n") + fold + QStringLiteral("fg\nhi"));
        QCOMPARE(s.folds, 2);
        QCOMPARE(s.chars, qsizetype(10)); // every character of the paste is shown
        QCOMPARE(s.marks, (QList<M>{{4, 1}, {8, 1}}));
        // A row exactly maxLine long, ending in a line break, isn't folded.
        s = PasteInfo::visualizeForView(QStringLiteral("abc\ndef\r\n"), -1, 3);
        QCOMPARE(s.folds, 0);
        QCOMPARE(s.text, QStringLiteral("abc\ndef") + QChar(0x240d) + QLatin1Char('\n'));
        // An escape is never folded through: the fold comes before it, and the
        // marker merges with it into one span.
        s = PasteInfo::visualizeForView(QStringLiteral("ab") + QChar(0x200b), -1, 2);
        QCOMPARE(s.text, QStringLiteral("ab\n") + fold + QStringLiteral("\\u200b"));
        QCOMPARE(s.marks, (QList<M>{{3, 7}}));
        // A fold that, with the character after it, won't fit under the limit is left out too.
        s = PasteInfo::visualizeForView(QStringLiteral("abcd"), 4, 2);
        QCOMPARE(s.text, QStringLiteral("ab"));
        QCOMPARE(s.chars, qsizetype(2));
        QCOMPARE(s.folds, 0);
        // visualize() itself never folds or stops.
        QCOMPARE(PasteInfo::visualize(QString(5000, QLatin1Char('x'))), QString(5000, QLatin1Char('x')));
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
