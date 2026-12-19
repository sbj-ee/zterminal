#include "CredentialProfilesDialog.hpp"

#include "VaultManager.hpp"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace zterminal {

CredentialProfilesDialog::CredentialProfilesDialog(const SessionStore &store, QWidget *parent)
    : QDialog(parent)
    , m_store(store)
{
    setObjectName(QStringLiteral("credentialProfilesDialog"));
    setWindowTitle(QStringLiteral("Credential Profiles"));

    auto *mainLayout = new QVBoxLayout(this);

    auto *intro = new QLabel(QStringLiteral(
        "Shared credential profiles live only inside the encrypted password vault. "
        "Sessions reference a profile by ID, so changing a profile's password updates "
        "every session that uses it."));
    intro->setWordWrap(true);
    mainLayout->addWidget(intro);

    auto *body = new QHBoxLayout;

    // Left pane: list of profiles.
    auto *leftBox = new QGroupBox(QStringLiteral("Profiles"));
    auto *leftLayout = new QVBoxLayout(leftBox);
    m_list = new QListWidget;
    m_list->setObjectName(QStringLiteral("profileList"));
    m_list->setMinimumWidth(190);
    leftLayout->addWidget(m_list, 1);

    auto *listButtons = new QHBoxLayout;
    m_new = new QPushButton(QStringLiteral("&New"));
    m_new->setObjectName(QStringLiteral("newProfile"));
    m_new->setAutoDefault(false);
    m_delete = new QPushButton(QStringLiteral("&Delete"));
    m_delete->setObjectName(QStringLiteral("deleteProfile"));
    m_delete->setAutoDefault(false);
    listButtons->addWidget(m_new);
    listButtons->addWidget(m_delete);
    listButtons->addStretch(1);
    leftLayout->addLayout(listButtons);
    body->addWidget(leftBox, 1);

    // Right pane: editor form.
    auto *rightBox = new QGroupBox(QStringLiteral("Profile Settings"));
    auto *rightLayout = new QVBoxLayout(rightBox);
    auto *form = new QFormLayout;

    m_name = new QLineEdit;
    m_name->setObjectName(QStringLiteral("profileName"));
    m_name->setPlaceholderText(QStringLiteral("e.g. Enterprise"));
    form->addRow(QStringLiteral("&Name:"), m_name);

    m_password = new QLineEdit;
    m_password->setObjectName(QStringLiteral("profilePassword"));
    m_password->setEchoMode(QLineEdit::Password);
    m_password->setPlaceholderText(QStringLiteral("Enter password"));
    form->addRow(QStringLiteral("&Password:"), m_password);

    m_username = new QLineEdit;
    m_username->setObjectName(QStringLiteral("profileUsername"));
    m_username->setPlaceholderText(QStringLiteral("Optional (used when session user is empty)"));
    form->addRow(QStringLiteral("Default &username:"), m_username);

    m_hostPattern = new QLineEdit;
    m_hostPattern->setObjectName(QStringLiteral("profileHostPattern"));
    m_hostPattern->setPlaceholderText(QStringLiteral("Optional, e.g. *.corp.example.com, 10.*"));
    m_hostPattern->setToolTip(QStringLiteral(
        "Optional comma- or space-separated wildcard host patterns. "
        "When set, this profile is only offered to SSH targets whose host matches. "
        "When empty, zterminal asks before sending the password to a new target."));
    form->addRow(QStringLiteral("&Host scope:"), m_hostPattern);

    m_folderScope = new QLineEdit;
    m_folderScope->setObjectName(QStringLiteral("profileFolderScope"));
    m_folderScope->setPlaceholderText(QStringLiteral("Optional folder path (e.g. DC1/Core)"));
    m_folderScope->setToolTip(QStringLiteral(
        "Optional folder prefix. When set, only sessions in this folder (or its subfolders) may use this profile."));
    form->addRow(QStringLiteral("&Folder scope:"), m_folderScope);

    m_usage = new QLabel;
    m_usage->setObjectName(QStringLiteral("profileUsage"));
    m_usage->setWordWrap(true);
    form->addRow(QStringLiteral("Used by:"), m_usage);

    rightLayout->addLayout(form);

    m_error = new QLabel;
    m_error->setObjectName(QStringLiteral("profileError"));
    m_error->setWordWrap(true);
    m_error->setStyleSheet(QStringLiteral("color: #c62828;"));
    m_error->setVisible(false);
    rightLayout->addWidget(m_error);

    auto *saveRow = new QHBoxLayout;
    saveRow->addStretch(1);
    m_save = new QPushButton(QStringLiteral("&Save Profile"));
    m_save->setObjectName(QStringLiteral("saveProfile"));
    m_save->setAutoDefault(false);
    saveRow->addWidget(m_save);
    rightLayout->addLayout(saveRow);
    rightLayout->addStretch(1);

    body->addWidget(rightBox, 2);
    mainLayout->addLayout(body, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    buttons->button(QDialogButtonBox::Close)->setObjectName(QStringLiteral("closeProfiles"));
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::accept);
    mainLayout->addWidget(buttons);

    connect(m_list, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *cur, QListWidgetItem *) {
        if (cur) {
            loadIntoForm(cur->data(Qt::UserRole).toString());
        } else {
            newProfile();
        }
    });
    connect(m_new, &QPushButton::clicked, this, &CredentialProfilesDialog::newProfile);
    connect(m_save, &QPushButton::clicked, this, &CredentialProfilesDialog::saveCurrent);
    connect(m_delete, &QPushButton::clicked, this, &CredentialProfilesDialog::deleteSelected);

    refreshList();
    if (m_list->count() > 0) {
        m_list->setCurrentRow(0);
    } else {
        newProfile();
    }
    resize(660, 420);
}

QString CredentialProfilesDialog::selectedProfileId() const
{
    if (const QListWidgetItem *it = m_list->currentItem()) {
        return it->data(Qt::UserRole).toString();
    }
    return {};
}

QString CredentialProfilesDialog::errorText() const
{
    return m_error->text();
}

void CredentialProfilesDialog::setError(const QString &e)
{
    m_error->setText(e);
    m_error->setVisible(!e.isEmpty());
}

void CredentialProfilesDialog::refreshList(const QString &selectId)
{
    const QSignalBlocker block(m_list);
    m_list->clear();
    VaultManager &vm = VaultManager::instance();
    if (vm.isUnlocked()) {
        vm.refresh();
        for (const CredentialProfile &p : credprofiles::list(vm.vault())) {
            auto *item = new QListWidgetItem(p.name, m_list);
            item->setData(Qt::UserRole, p.id);
            if (!selectId.isEmpty() && p.id == selectId) {
                m_list->setCurrentItem(item);
            }
        }
    }
    updateEnabled();
}

void CredentialProfilesDialog::newProfile()
{
    const QSignalBlocker block(m_list);
    m_list->clearSelection();
    m_list->setCurrentItem(nullptr);
    m_editingId.clear();
    m_name->clear();
    m_password->clear();
    m_password->setPlaceholderText(QStringLiteral("Enter password (required)"));
    m_username->clear();
    m_hostPattern->clear();
    m_folderScope->clear();
    m_usage->setText(QStringLiteral("New profile (not saved yet)"));
    setError({});
    updateEnabled();
    m_name->setFocus();
}

void CredentialProfilesDialog::loadIntoForm(const QString &id)
{
    VaultManager &vm = VaultManager::instance();
    if (!vm.isUnlocked()) {
        newProfile();
        return;
    }
    const auto p = credprofiles::get(vm.vault(), id);
    if (!p) {
        newProfile();
        return;
    }
    m_editingId = p->id;
    m_name->setText(p->name);
    m_password->clear();
    m_password->setPlaceholderText(QStringLiteral("(unchanged — type to rotate password)"));
    m_username->setText(p->username);
    m_hostPattern->setText(p->hostPattern);
    m_folderScope->setText(p->folderScope);
    updateUsageLabel(p->id);
    setError({});
    updateEnabled();
}

void CredentialProfilesDialog::updateUsageLabel(const QString &id)
{
    const QStringList refs = credprofiles::sessionsUsing(m_store, id);
    if (refs.isEmpty()) {
        m_usage->setText(QStringLiteral("0 saved sessions"));
        return;
    }
    constexpr qsizetype kShow = 5;
    QStringList shown = refs.mid(0, kShow);
    QString text = QStringLiteral("%1 saved session(s): %2").arg(refs.size()).arg(shown.join(QStringLiteral(", ")));
    if (refs.size() > kShow) {
        text += QStringLiteral(" (+%1 more)").arg(refs.size() - kShow);
    }
    m_usage->setText(text);
}

void CredentialProfilesDialog::updateEnabled()
{
    m_delete->setEnabled(!selectedProfileId().isEmpty());
}

bool CredentialProfilesDialog::saveCurrent()
{
    VaultManager &vm = VaultManager::instance();
    if (!vm.ensureUnlocked(this, QStringLiteral("Saving a credential profile."), /*allowCreate=*/true)) {
        setError(QStringLiteral("The password vault is locked."));
        return false;
    }
    if (!vm.refresh()) {
        setError(vm.vault().lastError());
        return false;
    }

    CredentialProfile p;
    p.id = m_editingId;
    p.name = m_name->text().trimmed();
    p.username = m_username->text().trimmed();
    p.hostPattern = m_hostPattern->text().trimmed();
    p.folderScope = m_folderScope->text().trimmed();

    QString err;
    const QString pwText = m_password->text();
    if (m_editingId.isEmpty()) {
        if (pwText.isEmpty()) {
            setError(QStringLiteral("Enter a password for the new profile."));
            return false;
        }
        SecureBuffer pw = SecureBuffer::fromQString(pwText);
        m_password->clear();
        if (!credprofiles::create(vm.vault(), p, std::move(pw), &err)) {
            setError(err);
            return false;
        }
        m_editingId = p.id;
    } else {
        std::optional<SecureBuffer> newPw;
        if (!pwText.isEmpty()) {
            newPw = SecureBuffer::fromQString(pwText);
        }
        m_password->clear();
        if (!credprofiles::update(vm.vault(), p, std::move(newPw), &err)) {
            setError(err);
            return false;
        }
    }

    vm.touch();
    setError({});
    refreshList(m_editingId);
    loadIntoForm(m_editingId);
    return true;
}

bool CredentialProfilesDialog::deleteSelected()
{
    const QString id = selectedProfileId();
    if (id.isEmpty()) {
        return false;
    }
    VaultManager &vm = VaultManager::instance();
    if (!vm.ensureUnlocked(this, QStringLiteral("Deleting a credential profile."))) {
        setError(QStringLiteral("The password vault is locked."));
        return false;
    }
    const auto p = credprofiles::get(vm.vault(), id);
    const QString name = p ? p->name : id;
    const QStringList refs = credprofiles::sessionsUsing(m_store, id);

    QMessageBox box(this);
    box.setObjectName(QStringLiteral("deleteProfileConfirm"));
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(QStringLiteral("Delete Credential Profile"));
    box.setText(QStringLiteral("Delete credential profile \"%1\"?").arg(name));

    QPushButton *deleteAndClear = nullptr;
    QPushButton *deleteOnly = nullptr;
    if (!refs.isEmpty()) {
        constexpr qsizetype kShow = 8;
        QString list = refs.mid(0, kShow).join(QStringLiteral(", "));
        if (refs.size() > kShow) {
            list += QStringLiteral(" (+%1 more)").arg(refs.size() - kShow);
        }
        box.setInformativeText(
            QStringLiteral("Referenced by %1 saved session(s): %2.\n\n"
                           "Sessions left pointing at a deleted profile will show \"Profile missing\" "
                           "and ask for a password interactively.")
                .arg(refs.size())
                .arg(list));
        deleteAndClear = box.addButton(QStringLiteral("Delete && &Clear References"), QMessageBox::DestructiveRole);
        deleteAndClear->setObjectName(QStringLiteral("deleteAndClear"));
        deleteOnly = box.addButton(QStringLiteral("&Delete Profile Only"), QMessageBox::DestructiveRole);
        deleteOnly->setObjectName(QStringLiteral("deleteOnly"));
        QPushButton *cancel = box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(cancel);
    } else {
        box.setInformativeText(QStringLiteral("Its password is removed from the vault. This can't be undone."));
        deleteOnly = box.addButton(QStringLiteral("&Delete"), QMessageBox::DestructiveRole);
        deleteOnly->setObjectName(QStringLiteral("deleteOnly"));
        QPushButton *cancel = box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(cancel);
    }

    box.exec();
    const QAbstractButton *clicked = box.clickedButton();
    if (clicked != deleteAndClear && clicked != deleteOnly) {
        return false;
    }

    QString err;
    if (!credprofiles::remove(vm.vault(), id, &err)) {
        setError(err);
        return false;
    }
    vm.touch();

    if (clicked == deleteAndClear) {
        QStringList failed;
        credprofiles::clearSessionRefs(m_store, id, &failed);
        if (!failed.isEmpty()) {
            setError(QStringLiteral("Profile deleted, but could not clear references in: %1")
                         .arg(failed.join(QStringLiteral(", "))));
        } else {
            setError({});
        }
    } else {
        setError({});
    }

    refreshList();
    if (m_list->count() > 0) {
        m_list->setCurrentRow(0);
    } else {
        newProfile();
    }
    return true;
}

} // namespace zterminal
