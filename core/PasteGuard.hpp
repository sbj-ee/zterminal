#pragma once

#include <QList>
#include <QString>

namespace zterminal {

// What a paste would do, for the multi-line paste confirmation (PLAN.md §4.14).
struct PasteInfo {
    int lines = 0;               // lines of text (a final newline doesn't add one)
    bool endsWithNewline = false; // the last line would run too
    int controlChars = 0;        // C0/C1 controls other than TAB/CR/LF, and DEL
    int invisibleChars = 0;      // zero-width, bidi, separators, fillers, selectors, tags (sent as-is)
    qsizetype chars = 0;         // characters (Unicode code points) in the text
    qsizetype bytes = 0;         // UTF-8 bytes that would be sent
    // Longest paste accepted, in characters (Unicode code points, so an emoji
    // counts once, not as two UTF-16 units). A longer paste is refused on every
    // path, single-line too: nothing is sent, and the user is told the size.
    static constexpr qsizetype kMaxPasteChars = 65536;
    // Code points in the text (what kMaxPasteChars counts).
    static qsizetype codePoints(const QString &text);
    static bool exceedsLimit(const QString &text) { return codePoints(text) > kMaxPasteChars; }

    // A paste with any line break needs confirming: it would run commands.
    bool needsConfirm() const { return lines > 1 || endsWithNewline; }

    // Whether the text has any line break (\n, \r or \r\n, trailing one
    // included): the one test every paste path is gated on.
    static bool hasLineBreak(const QString &text);
    // Every character of the text, none left out, with the ones that hide
    // or move things made visible: TAB as U+2409, CR as U+240D, ESC as U+241B and
    // the other C0 controls and DEL as Control Pictures, C1 controls as "\xNN"
    // text, and invisible characters (zero-width, bidirectional, U+2028/2029,
    // fillers, variation selectors, tag characters) as "\uNNNN" text, or
    // "\UNNNNNNNN" beyond the BMP.
    // Line breaks stay real line breaks (CR, CRLF and LF each end a line), so
    // the lines read as they will run. For display only: never paste this.
    static QString visualize(const QString &text);
    // A stand-in: a span of the shown text that is a symbol or escape code (or
    // a fold marker), not the character itself.
    struct Mark {
        qsizetype start = 0;
        qsizetype length = 0;
        friend bool operator==(const Mark &, const Mark &) = default;
    };
    struct Shown {
        QString text;      // what the view shows
        qsizetype chars = 0; // code points of the paste in it; fewer than the paste has = the rest left out
        QList<Mark> marks; // the stand-ins, in order, adjacent ones merged
        int folds = 0;     // continuation rows added for long lines
    };
    // visualize() for a view, bounded so it can be laid out quickly: it stops
    // before the shown text would pass maxShown UTF-16 units, and a shown line
    // longer than maxLine continues on a new row that starts with a marked
    // U+21AA. A text view lays out a line at about 1 ms per thousand
    // characters (much worse when it mixes fonts) but only lays out the lines
    // in sight, so it's line length, not total length, that freezes it.
    // Never splits an escape, a CRLF or a surrogate pair. < 0 means no limit.
    static Shown visualizeForView(const QString &text, qsizetype maxShown, qsizetype maxLine);

    // Counts only; the dialog shows the text through visualize().
    static PasteInfo analyze(const QString &text);
    // Rough time a paced serial send takes: charDelay after every byte, the
    // larger of the two after each line end.
    static qint64 pacedMilliseconds(const QByteArray &bytes, int charDelayMs, int lineDelayMs);
};

} // namespace zterminal
