#include "PasteConfirmDialog.hpp"

#include "PasteGuard.hpp"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShowEvent>
#include <QSyntaxHighlighter>
#include <QTextFormat>
#include <QTextDocument>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace zterminal {

namespace {
QString seconds(qint64 ms)
{
    if (ms < 1000) {
        return QStringLiteral("under a second");
    }
    const qint64 s = (ms + 500) / 1000;
    return s < 120 ? QStringLiteral("about %1 s").arg(s) : QStringLiteral("about %1 min").arg((s + 30) / 60);
}

// Set the stand-ins apart: tinted with the selection color and bold, so
// "\u202e" typed out in the text reads differently from one standing in for
// an invisible character. A highlighter formats each row as it's laid out,
// so, like the layout, it only costs for the rows in sight.
class StandInHighlighter : public QSyntaxHighlighter {
public:
    StandInHighlighter(QTextDocument *doc, QList<PasteInfo::Mark> marks, const QColor &tint)
        : QSyntaxHighlighter(doc)
        , m_marks(std::move(marks))
    {
        m_fmt.setBackground(tint);
        m_fmt.setFontWeight(QFont::Bold);
    }

protected:
    void highlightBlock(const QString &blockText) override
    {
        const qsizetype start = currentBlock().position();
        const qsizetype end = start + blockText.size();
        // First span that ends after this block starts (spans are in order).
        auto it = std::lower_bound(m_marks.cbegin(), m_marks.cend(), start,
                                   [](const PasteInfo::Mark &m, qsizetype pos) { return m.start + m.length <= pos; });
        for (; it != m_marks.cend() && it->start < end; ++it) {
            const qsizetype from = std::max(it->start, start);
            const qsizetype to = std::min(it->start + it->length, end);
            setFormat(static_cast<int>(from - start), static_cast<int>(to - from), m_fmt);
        }
    }

private:
    QList<PasteInfo::Mark> m_marks;
    QTextCharFormat m_fmt;
};

// The line ends (CRLF counted once) in the part past the display cap: a
// command there would run without having been seen, so say so.
QString hiddenLineBreaksNote(const QString &text, qsizetype shownChars)
{
    const auto ucs4 = text.toUcs4();
    qsizetype breaks = 0;
    for (qsizetype i = shownChars; i < ucs4.size(); ++i) {
        if (ucs4.at(i) == U'\n' || ucs4.at(i) == U'\r') {
            ++breaks;
            if (ucs4.at(i) == U'\r' && i + 1 < ucs4.size() && ucs4.at(i + 1) == U'\n') {
                ++i;
            }
        }
    }
    return breaks == 0 ? QString()
                       : QStringLiteral(" The part not shown contains %1 line break(s): commands in it would run "
                                        "unseen. Cancel unless you trust the source.")
                             .arg(breaks);
}

} // namespace

PasteConfirmDialog::PasteConfirmDialog(const QString &text, const Context &ctx, QWidget *parent)
    : QDialog(parent)
{
    const PasteInfo info = PasteInfo::analyze(text);
    // Shown in full up to kMaxShown, rows folded at kMaxLine (see the header).
    // The counts and notes above the view still cover all of it.
    PasteInfo::Shown shown = PasteInfo::visualizeForView(text, kMaxShown, kMaxLine);
    const qsizetype hiddenChars = info.chars - shown.chars;
    setObjectName(QStringLiteral("pasteConfirmDialog"));
    setWindowTitle(QStringLiteral("Confirm paste"));
    auto *layout = new QVBoxLayout(this);

    const QString what = info.lines == 1 ? QStringLiteral("1 line") : QStringLiteral("%1 lines").arg(info.lines);
    auto *head = new QLabel(QStringLiteral("<b>Paste %1 (%2 characters, %3 bytes)?</b>")
                                 .arg(what)
                                 .arg(info.chars)
                                 .arg(info.bytes));
    head->setObjectName(QStringLiteral("pasteSummary"));
    layout->addWidget(head);

    QStringList notes;
    if (ctx.bracketedPaste) {
        notes << QStringLiteral("The program turned on bracketed paste, so it is told this text is pasted. "
                                "Shells such as bash and zsh then wait for Enter, but what happens is up to "
                                "the program: review it as if typed.");
    } else if (info.endsWithNewline || info.lines > 1) {
        notes << QStringLiteral("Each line break acts like pressing Enter: lines may run as they arrive.");
    }
    if (ctx.serialPaced) {
        notes << QStringLiteral("Sent with serial pacing (%1 ms/char, %2 ms/line): %3. Cancel from the bar "
                                "or Session > Cancel Paste.")
                     .arg(ctx.charDelayMs)
                     .arg(ctx.lineDelayMs)
                     .arg(seconds(ctx.pacedMs));
    }
    // Stand-ins (symbols and escape codes) are highlighted in the view, so a
    // real ESC isn't confused with a pasted "␛" or "\x1b" written out.
    if (info.controlChars > 0) {
        notes << QStringLiteral("Contains %1 control character(s), highlighted below as symbols or \\xNN. They "
                                "are removed before sending.")
                     .arg(info.controlChars);
    }
    if (text.contains(QLatin1Char('\t'))) {
        notes << (ctx.bracketedPaste
                      ? QStringLiteral("Tabs are highlighted below as %1 and sent as tabs.").arg(QChar(0x2409))
                      : QStringLiteral("Tabs are highlighted below as %1 and sent as tabs: a shell may take each "
                                       "one as a request to complete what's before it.")
                            .arg(QChar(0x2409)));
    }
    if (info.invisibleChars > 0) {
        notes << QStringLiteral("Contains %1 invisible formatting character(s) (zero-width, direction or "
                                "separator, filler, variation selector or tag), highlighted below as \\uNNNN (or \\UNNNNNNNN above U+FFFF). "
                                "They are sent as they are.")
                     .arg(info.invisibleChars);
    }
    if (shown.folds > 0) {
        notes << QStringLiteral("Lines longer than %1 characters continue on the next row after a highlighted "
                                "%2; that is not a line break.")
                     .arg(kMaxLine)
                     .arg(QChar(0x21aa));
    }
    if (!notes.isEmpty()) {
        auto *n = new QLabel(notes.join(QStringLiteral("\n")));
        n->setObjectName(QStringLiteral("pasteNotes"));
        n->setWordWrap(true);
        layout->addWidget(n);
    }
    if (hiddenChars > 0) {
        auto *t = new QLabel(QStringLiteral("Too long to show in full: the last %1 of %2 characters are not "
                                            "shown below, but all of them will be pasted.")
                                 .arg(hiddenChars)
                                 .arg(info.chars)
                             + hiddenLineBreaksNote(text, shown.chars));
        t->setObjectName(QStringLiteral("pasteTruncated"));
        t->setWordWrap(true);
        QFont f = t->font();
        f.setBold(true);
        t->setFont(f);
        layout->addWidget(t);
    }

    auto *preview = new QPlainTextEdit;
    preview->setObjectName(QStringLiteral("pastePreview"));
    preview->setReadOnly(true);
    preview->setLineWrapMode(QPlainTextEdit::NoWrap);
    preview->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    // All of it up to kMaxShown, not a cut-down preview; past that, the note
    // above and the marker line here say how much was left out.
    preview->setPlainText(hiddenChars > 0
                              ? shown.text + QStringLiteral("\n%1 %2 more character(s) not shown")
                                                 .arg(QChar(0x2026))
                                                 .arg(hiddenChars)
                              : shown.text);
    if (!shown.marks.isEmpty()) {
        QColor tint = palette().color(QPalette::Highlight);
        tint.setAlpha(90);
        preview->document()->setUndoRedoEnabled(false); // read-only: no history to keep
        new StandInHighlighter(preview->document(), std::move(shown.marks), tint); // owned by the document
    }
    preview->setMinimumSize(520, 200);
    layout->addWidget(preview, 1);

    m_dontAsk = new QCheckBox(QStringLiteral("Don't ask again for this session"));
    m_dontAsk->setObjectName(QStringLiteral("dontAskAgain"));
    layout->addWidget(m_dontAsk);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    buttons->setObjectName(QStringLiteral("buttons"));
    QPushButton *paste = buttons->addButton(QStringLiteral("&Paste"), QDialogButtonBox::AcceptRole);
    paste->setObjectName(QStringLiteral("pasteButton"));
    // Cancel is the default: an Enter still held from the shell doesn't paste.
    m_cancel = buttons->button(QDialogButtonBox::Cancel);
    m_cancel->setDefault(true);
    m_cancel->setFocus();
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

void PasteConfirmDialog::showEvent(QShowEvent *e)
{
    QDialog::showEvent(e);
    // Showing moves the focus to the first focusable child (the text view);
    // put it back on Cancel so a stray Space or Enter can't paste.
    m_cancel->setFocus();
}

bool PasteConfirmDialog::dontAskAgain() const
{
    return m_dontAsk->isChecked();
}

} // namespace zterminal
