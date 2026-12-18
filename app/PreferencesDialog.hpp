#pragma once

#include "AppSettings.hpp"

#include <QDialog>

class QCheckBox;
class QLabel;
class QComboBox;
class QFontComboBox;
class QLineEdit;
class QSpinBox;

namespace zterminal {

// Settings > Preferences (also Ctrl+Shift+, and the Ctrl+right-click menu):
// global defaults. OK and Apply hand the result to the window, which saves it;
// every open zterminal window then picks the change up (MainWindow watches the file).
class PreferencesDialog : public QDialog
{
    Q_OBJECT
public:
    explicit PreferencesDialog(const AppSettings &current, QWidget *parent = nullptr);
    // NOLINTNEXTLINE(bugprone-derived-method-shadowing-base-method): the dialog's settings, not QDialog's result code
    AppSettings result() const;

signals:
    // Apply pressed: settings to save and apply now, dialog stays open.
    void applied(const zterminal::AppSettings &settings);

private:
    AppSettings m_base;
    QComboBox *m_middle = nullptr;
    QCheckBox *m_copyToClipboard = nullptr;
    QFontComboBox *m_font = nullptr;
    QSpinBox *m_fontSize = nullptr;
    QComboBox *m_scheme = nullptr;
    QCheckBox *m_showTabDots = nullptr;
    QSpinBox *m_scrollback = nullptr;
    QSpinBox *m_vaultAutoLock = nullptr;
    QCheckBox *m_checkUpdates = nullptr;
    QLineEdit *m_logDir = nullptr;
    QCheckBox *m_logTimestamps = nullptr;
    QCheckBox *m_trimCopy = nullptr;
    QCheckBox *m_unlimitedScrollback = nullptr;
    QLabel *m_scrollbackWarning = nullptr;
    QCheckBox *m_confirmPaste = nullptr;
    QString m_initialComboFamily; // what the font combo showed before any edit
};

} // namespace zterminal
