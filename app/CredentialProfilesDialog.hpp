#pragma once

#include "CredentialProfile.hpp"
#include "SessionStore.hpp"

#include <QDialog>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace zterminal {

// Manager for shared, reusable Credential Profiles stored inside the encrypted
// password vault (vault.bin). Profiles can be created, renamed, have their
// password rotated, carry an optional default SSH username and host/folder
// scope, and be deleted with an option to clear session references.
class CredentialProfilesDialog : public QDialog
{
    Q_OBJECT
public:
    explicit CredentialProfilesDialog(const SessionStore &store, QWidget *parent = nullptr);

    QString selectedProfileId() const;
    QString errorText() const;

    // Public actions for tests and programmatic control.
    void newProfile();
    bool saveCurrent();
    bool deleteSelected();
    void refreshList(const QString &selectId = {});

private:
    void loadIntoForm(const QString &id);
    void updateUsageLabel(const QString &id);
    void updateEnabled();
    void setError(const QString &e);

    SessionStore m_store;
    QString m_editingId; // empty when creating a new profile
    QListWidget *m_list = nullptr;
    QPushButton *m_new = nullptr;
    QPushButton *m_delete = nullptr;
    QLineEdit *m_name = nullptr;
    QLineEdit *m_password = nullptr;
    QLineEdit *m_username = nullptr;
    QLineEdit *m_hostPattern = nullptr;
    QLineEdit *m_folderScope = nullptr;
    QLabel *m_usage = nullptr;
    QPushButton *m_save = nullptr;
    QLabel *m_error = nullptr;
};

} // namespace zterminal
