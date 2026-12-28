#pragma once

#include <QGroupBox>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

namespace zterminal {

// "SSH (runs the system ssh)" section of the Sessions dialog: host, user, port,
// key file, jump host, extra options, keepalive, credential profile, stored
// password and the command preview. SessionDialog wires the signals and owns
// the behaviour (profiles, vault, preview).
class SshSettingsWidget : public QGroupBox
{
    Q_OBJECT
public:
    explicit SshSettingsWidget(QWidget *parent = nullptr);

    QLineEdit *m_host = nullptr;
    QLineEdit *m_user = nullptr;
    QSpinBox *m_port = nullptr;
    QLineEdit *m_key = nullptr;
    QLineEdit *m_jump = nullptr;
    QLineEdit *m_extra = nullptr;
    QSpinBox *m_keepInterval = nullptr;
    QSpinBox *m_keepCount = nullptr;
    QComboBox *m_credProfile = nullptr;
    QPushButton *m_manageProfiles = nullptr;
    QLabel *m_profileStatus = nullptr;
    QCheckBox *m_useStored = nullptr;
    QLineEdit *m_sshPassword = nullptr;
    QLineEdit *m_preview = nullptr;
};

} // namespace zterminal
