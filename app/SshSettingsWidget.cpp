#include "SshSettingsWidget.hpp"

#include "SessionDialogFields.hpp"

#include "Session.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>

namespace zterminal {

using sessiondialog::lineEdit;
using sessiondialog::secretEdit;

SshSettingsWidget::SshSettingsWidget(QWidget *parent)
    : QGroupBox(QStringLiteral("SSH (runs the system ssh)"), parent)
{
    setObjectName(QStringLiteral("sshGroup"));
    auto *sshForm = new QFormLayout(this);
    m_host = lineEdit("host", QStringLiteral("host name or address"));
    sshForm->addRow(QStringLiteral("Host:"), m_host);
    m_user = lineEdit("user", QStringLiteral("(ssh default)"));
    sshForm->addRow(QStringLiteral("User:"), m_user);
    m_port = new QSpinBox;
    m_port->setObjectName(QStringLiteral("port"));
    m_port->setRange(1, 65535);
    m_port->setValue(22);
    sshForm->addRow(QStringLiteral("Port:"), m_port);
    auto *keyRow = new QHBoxLayout;
    m_key = lineEdit("keyFile", QStringLiteral("(agent / ssh config)"));
    auto *browse = new QPushButton(QStringLiteral("Browse\u2026"));
    browse->setAutoDefault(false);
    connect(browse, &QPushButton::clicked, this, [this]() {
        const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Private key"), QDir::homePath() + QStringLiteral("/.ssh"));
        if (!f.isEmpty()) {
            m_key->setText(f);
        }
    });
    keyRow->addWidget(m_key);
    keyRow->addWidget(browse);
    sshForm->addRow(QStringLiteral("Key file:"), keyRow);
    m_jump = lineEdit("jumpHost", QStringLiteral("[user@]host[:port] (ssh -J)"));
    sshForm->addRow(QStringLiteral("Jump host:"), m_jump);
    m_extra = lineEdit("extraArgs", QStringLiteral("e.g. -4 -o Compression=yes"));
    m_extra->setToolTip(QStringLiteral("ssh options only. Split like a command line (use double quotes for spaces); "
                                       "never passed to a shell."));
    sshForm->addRow(QStringLiteral("Extra options:"), m_extra);
    auto *keepRow = new QHBoxLayout;
    m_keepInterval = new QSpinBox;
    m_keepInterval->setObjectName(QStringLiteral("keepaliveInterval"));
    m_keepInterval->setRange(0, 3600);
    m_keepInterval->setSuffix(QStringLiteral(" s"));
    m_keepInterval->setSpecialValueText(QStringLiteral("off"));
    m_keepInterval->setValue(SessionConfig{}.keepaliveInterval);
    m_keepInterval->setToolTip(QStringLiteral("ssh -o ServerAliveInterval: send a keepalive after this many idle seconds"));
    m_keepCount = new QSpinBox;
    m_keepCount->setObjectName(QStringLiteral("keepaliveCountMax"));
    m_keepCount->setRange(1, 100);
    m_keepCount->setPrefix(QStringLiteral("\u00d7 "));
    m_keepCount->setValue(SessionConfig{}.keepaliveCountMax);
    m_keepCount->setToolTip(QStringLiteral("ssh -o ServerAliveCountMax: give up (drop) after this many unanswered keepalives"));
    keepRow->addWidget(m_keepInterval);
    keepRow->addWidget(m_keepCount);
    keepRow->addStretch(1);
    sshForm->addRow(QStringLiteral("Keepalive:"), keepRow);
    connect(m_keepInterval, &QSpinBox::valueChanged, this, [this](int v) { m_keepCount->setEnabled(v > 0); });
    auto *profileRow = new QHBoxLayout;
    m_credProfile = new QComboBox;
    m_credProfile->setObjectName(QStringLiteral("credentialProfile"));
    m_credProfile->setToolTip(QStringLiteral("Optional shared credential profile from the encrypted vault. "
                                             "Rotating a profile's password updates every session that uses it."));
    m_manageProfiles = new QPushButton(QStringLiteral("&Manage\u2026"));
    m_manageProfiles->setObjectName(QStringLiteral("manageProfiles"));
    m_manageProfiles->setAutoDefault(false);
    profileRow->addWidget(m_credProfile, 1);
    profileRow->addWidget(m_manageProfiles);
    sshForm->addRow(QStringLiteral("Credential profile:"), profileRow);
    m_profileStatus = new QLabel;
    m_profileStatus->setObjectName(QStringLiteral("credentialProfileStatus"));
    m_profileStatus->setWordWrap(true);
    m_profileStatus->setStyleSheet(QStringLiteral("color: #c62828;"));
    m_profileStatus->setVisible(false);
    sshForm->addRow(QString(), m_profileStatus);

    m_useStored = new QCheckBox(QStringLiteral("Use stored password"));
    m_useStored->setObjectName(QStringLiteral("useStoredPassword"));
    m_useStored->setToolTip(QStringLiteral("Answer ssh's first password prompt from the encrypted vault (via SSH_ASKPASS). "
                                           "If it is rejected, ssh asks you in the terminal."));
    sshForm->addRow(m_useStored);
    m_sshPassword = secretEdit("sshPassword");
    sshForm->addRow(QStringLiteral("Password:"), m_sshPassword);
    // Read-only line edit: long commands scroll instead of being clipped.
    m_preview = new QLineEdit;
    m_preview->setObjectName(QStringLiteral("commandPreview"));
    m_preview->setReadOnly(true);
    m_preview->setFrame(false);
    m_preview->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_preview->setToolTip(QStringLiteral("The exact argv zterminal runs (no shell is involved)"));
    sshForm->addRow(QStringLiteral("Runs:"), m_preview);
}

} // namespace zterminal
