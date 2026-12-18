#pragma once

#include "Session.hpp"
#include "SessionStore.hpp"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QFontComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QMenu;
class QPushButton;
class QSpinBox;
class QWidget;

namespace zterminal {

// PuTTY-style session dialog: saved sessions on the left (Load / Save / Delete / Export / Import;
// right-click a saved session for Rename, Duplicate and Delete, F2 to rename),
// connection settings on the right, Open starts the session in a new window.
class SessionDialog : public QDialog
{
    Q_OBJECT
public:
    SessionDialog(const SessionStore &store, const SessionConfig &initial, QWidget *parent = nullptr);

    SessionConfig config() const;
    void setConfig(const SessionConfig &s);
    QString errorText() const;

    // Button actions (public for tests). Each returns false and shows the reason
    // in the dialog on failure.
    // Save asks before replacing a saved session other than the one the form
    // was loaded from; Delete always asks; Open asks what to do with a named
    // session whose settings differ from the saved file (or aren't saved yet).
    bool loadSelected();
    bool saveCurrent();
    bool deleteSelected();
    // Rename the selected saved session (a small dialog). Carries the vault
    // password and group memberships with the name. Fails without changing
    // the session file if the vault re-key fails.
    bool renameSelected();
    // Copy the selected session to a new unique name ("<name> copy", then
    // "<name> copy 2", ...). Copies the vault password when the vault is
    // unlocked; otherwise the copy does not claim a stored password.
    bool duplicateSelected();
    // Public for tests: pop the saved-session list's context menu at `pos`.
    void showListMenu(const QPoint &pos);
    // The three actions (Rename, Duplicate, Delete) for that menu.
    void fillListMenu(QMenu *menu);
    // Export/import all saved sessions as JSON (no vault secrets).
    bool exportSessions();
    bool importSessions();
    // The import flow after the file is read: conflict question, review
    // dialog (ImportReviewDialog, must be approved), then save. Public for tests.
    bool importSessionsFromBytes(const QByteArray &bytes);
    // Validates; on success accept()s.
    bool openSession();

    static QString shellQuote(const QStringList &argv); // display only

private:
    void refreshList(const QString &select = {});
    void refreshProfiles(const QString &selectId = {});
    void manageProfiles();
    void updateEnabled();
    void updatePreview();
    void setError(const QString &e);
    void refreshPorts();
    // Writes the typed password(s) to the vault (unlocking/creating it if
    // needed) and clears the fields. Never touches the session file.
    bool storeSecrets(const SessionConfig &c);

    SessionStore m_store;
    // The saved session the form's settings came from (Load, Save, or the
    // session the dialog was opened on); empty for a new, unsaved form.
    QString m_loadedName;
    QLineEdit *m_name = nullptr;
    QListWidget *m_list = nullptr;
    QPushButton *m_load = nullptr;
    QPushButton *m_save = nullptr;
    QPushButton *m_delete = nullptr;
    QPushButton *m_export = nullptr;
    QPushButton *m_import = nullptr;
    QComboBox *m_type = nullptr;
    QWidget *m_sshBox = nullptr;
    QLineEdit *m_host = nullptr;
    QLineEdit *m_user = nullptr;
    QSpinBox *m_port = nullptr;
    QLineEdit *m_key = nullptr;
    QLineEdit *m_jump = nullptr;
    QLineEdit *m_extra = nullptr;
    QComboBox *m_credProfile = nullptr;
    QPushButton *m_manageProfiles = nullptr;
    QLabel *m_profileStatus = nullptr;
    QCheckBox *m_useStored = nullptr;
    QCheckBox *m_autoLog = nullptr;
    QCheckBox *m_autoReconnect = nullptr;
    QSpinBox *m_keepInterval = nullptr;
    QSpinBox *m_keepCount = nullptr;
    QLineEdit *m_sshPassword = nullptr;
    QLineEdit *m_loginUser = nullptr;
    QLineEdit *m_loginPassword = nullptr;
    QLineEdit *m_preview = nullptr;
    QWidget *m_serialBox = nullptr;
    QComboBox *m_device = nullptr;
    QComboBox *m_baud = nullptr;
    QComboBox *m_dataBits = nullptr;
    QComboBox *m_parity = nullptr;
    QComboBox *m_stopBits = nullptr;
    QComboBox *m_flow = nullptr;
    QCheckBox *m_localEcho = nullptr;
    QComboBox *m_enter = nullptr;
    QSpinBox *m_charDelay = nullptr;
    QSpinBox *m_lineDelay = nullptr;
    QSpinBox *m_breakMs = nullptr;
    QCheckBox *m_overrideFont = nullptr;
    QFontComboBox *m_font = nullptr;
    QSpinBox *m_fontSize = nullptr;
    QComboBox *m_scheme = nullptr;
    QLabel *m_error = nullptr;
};

} // namespace zterminal
