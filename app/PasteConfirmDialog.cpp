#include "PasteConfirmDialog.hpp"

#include "PasteGuard.hpp"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShowEvent>
#include <QVBoxLayout>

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
} // namespace

PasteConfirmDialog::PasteConfirmDialog(const QString &text, const Context &ctx, QWidget *parent)
    : QDialog(parent)
{
    const PasteInfo info = PasteInfo::analyze(text);
    // Shown in full up to a limit. A text view lays out one long line at about
    // 1 ms per thousand characters, so a multi-megabyte paste with no line
    // breaks (or made of escaped characters) froze the UI for seconds to
    // minutes. The counts and notes above the view still cover all of it.
    qsizetype shownChars = 0;
    const QString shown = PasteInfo::visualize(text, kMaxShown, &shownChars);
    const qsizetype hiddenChars = info.chars - shownChars;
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
    if (info.controlChars > 0) {
        notes << QStringLiteral("Contains %1 control character(s), shown as symbols (or \\xNN) below. They are removed "
                                "before sending (except tab and line breaks).")
                     .arg(info.controlChars);
    }
    if (info.invisibleChars > 0) {
        notes << QStringLiteral("Contains %1 invisible formatting character(s) (zero-width, direction or "
                                "separator, filler, variation selector or tag), shown as \\uNNNN.")
                     .arg(info.invisibleChars);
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
                                 .arg(info.chars));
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
    preview->setPlainText(
        hiddenChars > 0 ? shown + QStringLiteral("\n\u2026 %1 more character(s) not shown").arg(hiddenChars) : shown);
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
