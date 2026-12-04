#pragma once

#include <QDialog>

class QCheckBox;
class QPushButton;
class QShowEvent;

namespace zterminal {

// "Paste N lines?" with the whole text in a scrollable read-only monospace view
// (control and invisible characters made visible), the line and character
// counts, notes on bracketed paste, serial pacing and control characters, and
// "Don't ask again for this session". Cancel is the default button and has the
// focus: Enter and Escape cancel, and Paste (Alt+P) needs a click or Space/Enter
// on the focused button.
class PasteConfirmDialog : public QDialog {
    Q_OBJECT
public:
    struct Context {
        bool bracketedPaste = false;
        bool serialPaced = false;
        int charDelayMs = 0;
        int lineDelayMs = 0;
        qint64 pacedMs = 0;
    };
    // Most UTF-16 units of visualized text the view shows; a longer paste is
    // shown up to here, with a warning. Rows are folded at kMaxLine, so this
    // only bounds memory and setup time (about 0.2 s at the limit).
    static constexpr qsizetype kMaxShown = 1024 * 1024;
    // Longest row shown before it continues on the next after a marked U+21AA:
    // a text view takes ~1 ms per thousand characters per row it lays out, and
    // seconds for a long row mixing fonts (letters and control symbols).
    static constexpr qsizetype kMaxLine = 1024;

    PasteConfirmDialog(const QString &text, const Context &ctx, QWidget *parent = nullptr);
    bool dontAskAgain() const;

protected:
    void showEvent(QShowEvent *e) override;

private:
    QCheckBox *m_dontAsk = nullptr;
    QPushButton *m_cancel = nullptr;
};

} // namespace zterminal
