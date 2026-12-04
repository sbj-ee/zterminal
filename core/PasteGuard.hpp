#pragma once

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
    QString preview;             // first lines, controls made visible, long lines cut
    int previewLines = 0;        // lines shown in preview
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
    // The same, stopping before the output would pass maxShown UTF-16 units
    // (never cutting an escape in half). *shownChars, if given, gets how many
    // code points of the text are in the output; fewer than the text has means
    // the rest was left out. maxShown < 0 means no limit.
    static QString visualize(const QString &text, qsizetype maxShown, qsizetype *shownChars);

    static PasteInfo analyze(const QString &text, int maxPreviewLines = 12, int maxLineChars = 200);
    // Rough time a paced serial send takes: charDelay after every byte, the
    // larger of the two after each line end.
    static qint64 pacedMilliseconds(const QByteArray &bytes, int charDelayMs, int lineDelayMs);
};

} // namespace zterminal
