#pragma once

#include "FolderColor.hpp"
#include "Session.hpp"
#include "SessionIndex.hpp"
#include "SessionStore.hpp"

#include <QDialog>
#include <QStringList>

class QCheckBox;
class QComboBox;
class QFontComboBox;
class QLabel;
class QLineEdit;
class QMenu;
class QModelIndex;
class QPushButton;
class QSpinBox;
class QTreeView;
class QWidget;

namespace zterminal {

class SessionTreeModel;
class SessionFilterProxyModel;

// PuTTY-style session dialog upgraded for 1,000-5,000+ sessions:
//   - Left: cached QTreeView (nested folders, curated folder colors, optional
//     Favorites/Recents virtual sections when non-empty), live recursive filter
//     bar (auto-expands matches, restores expand state when cleared), Expand/
//     Collapse All, multi-selection, drag-and-drop folder moves, and folder /
//     multi-select bulk actions.
//   - Right: connection settings, Open starts the session (or folder tabs).
class SessionDialog : public QDialog
{
    Q_OBJECT
public:
    static constexpr int kFolderOpenConfirmThreshold = 10;

    struct BulkEditSpec {
        bool setCredentialProfile = false;
        QString credentialProfile; // empty = clear profile
        bool setUsername = false;
        QString username;
        bool setJumpHost = false;
        QString jumpHost;
        bool setTags = false;
        QStringList tags;
        bool appendTags = false;
    };

    SessionDialog(const SessionStore &store, const SessionConfig &initial, QWidget *parent = nullptr);

    SessionConfig config() const;
    void setConfig(const SessionConfig &s);
    QString errorText() const;

    // Non-empty if the user chose "Open Folder as Tabs" from the tree menu.
    QStringList folderSessionsToOpen() const { return m_openFolderSessions; }

    // Tree selection & inspection helpers (public for tests).
    bool selectSession(const QString &name);
    QString currentSessionName() const;
    QString currentFolderPath() const;
    QStringList selectedSessionNames() const;
    int visibleSessionCount() const;

    // Button actions (public for tests).
    bool loadSelected();
    bool saveCurrent();
    bool deleteSelected();
    bool renameSelected();
    bool duplicateSelected();
    void showListMenu(const QPoint &pos);
    void fillListMenu(QMenu *menu);
    bool exportSessions();
    bool importSessions();
    bool importSessionsFromBytes(const QByteArray &bytes);
    bool openSession();

    // Folder & bulk operations (public for tests).
    int moveSessionsToFolder(const QStringList &names, const QString &targetFolder);
    int renameFolderSubtree(const QString &oldFolder, const QString &newFolder);
    int applyBulkEdit(const QStringList &names, const BulkEditSpec &spec);
    bool openFolderAsTabs(const QString &folderPath);

    // Folder management (public for tests).
    // All known folders: folders holding sessions plus explicitly created ones
    // (and their ancestors), sorted case-insensitively.
    QStringList knownFolders() const;
    // Creates an explicit folder (visible while empty). parentFolder, when
    // given, prefixes a relative name. Returns the normalized path, or an
    // empty string (with *error set) for an empty name, a reserved virtual
    // group name (Favorites/Recents) or a folder that already exists.
    QString createFolder(const QString &name, const QString &parentFolder = {}, QString *error = nullptr);
    // Deletes a folder: its sessions (and those in subfolders) move to the top
    // level (ungrouped); no session is deleted. Asks for confirmation when the
    // folder holds sessions unless confirm is false. Returns false if cancelled.
    bool deleteFolder(const QString &folder, bool confirm = true);
    void newFolderInteractive(const QString &parentFolder = {});
    void deleteFolderInteractive(const QString &folder);
    bool selectFolder(const QString &folderPath);
    // Items currently offered by the right-side Folder combo box.
    QStringList folderChoices() const;

    static QString shellQuote(const QStringList &argv); // display only

private:
    void refreshList(const QString &select = {});
    void refreshFolderChoices();
    QString folderFieldText() const;
    void setFolderFieldText(const QString &folder);
    void refreshProfiles(const QString &selectId = {});
    void manageProfiles();
    void onFilterChanged(const QString &text);
    QStringList collectExpandedFolders() const;
    void applyExpandedFolders(const QStringList &folders);
    void showBulkEditDialog(const QStringList &names, const QString &scopeLabel);
    void moveSelectedInteractive(const QStringList &names);
    void renameFolderInteractive(const QString &oldFolder);
    void toggleFavoriteSelected();
    void updateEnabled();
    void updatePreview();
    void setError(const QString &e);
    void refreshPorts();
    bool storeSecrets(const SessionConfig &c);

    SessionStore m_store;
    FolderColorStore m_colors;
    SessionIndex m_index;
    SessionTreeModel *m_model = nullptr;
    SessionFilterProxyModel *m_proxy = nullptr;
    QString m_loadedName;
    QStringList m_savedExpanded;
    bool m_filtering = false;
    QStringList m_openFolderSessions;

    QLineEdit *m_name = nullptr;
    QLineEdit *m_filter = nullptr;
    QPushButton *m_expandAll = nullptr;
    QPushButton *m_collapseAll = nullptr;
    QTreeView *m_tree = nullptr;
    QPushButton *m_load = nullptr;
    QPushButton *m_save = nullptr;
    QPushButton *m_delete = nullptr;
    QPushButton *m_export = nullptr;
    QPushButton *m_import = nullptr;
    QPushButton *m_newFolder = nullptr;
    QComboBox *m_type = nullptr;
    QComboBox *m_folder = nullptr; // editable: pick a known folder or type a new one
    QLineEdit *m_tags = nullptr;
    QCheckBox *m_favorite = nullptr;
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
    QCheckBox *m_clipboardWrite = nullptr;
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
