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
    // Most UTF-16 units of visualized text the view shows (about 0.25 s to lay
    // out as a single line); a longer paste is shown up to here, with a warning.
    static constexpr qsizetype kMaxShown = 256 * 1024;

    PasteConfirmDialog(const QString &text, const Context &ctx, QWidget *parent = nullptr);
    bool dontAskAgain() const;

protected:
    void showEvent(QShowEvent *e) override;

private:
    QCheckBox *m_dontAsk = nullptr;
    QPushButton *m_cancel = nullptr;
};

} // namespace zterminal
