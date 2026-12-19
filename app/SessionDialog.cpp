#include "SessionDialog.hpp"

#include "GroupStore.hpp"

#include "SessionExport.hpp"
#include "SessionTreeModel.hpp"

#include "AppSettings.hpp"
#include "ImportReviewDialog.hpp"
#include "ColorScheme.hpp"
#include "SecureBuffer.hpp"
#include "SerialBackend.hpp"
#include "Vault.hpp"
#include "CredentialProfile.hpp"
#include "CredentialProfilesDialog.hpp"
#include "VaultBindings.hpp"
#include "VaultManager.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileDialog>
#include <QFontComboBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QLabel>
#include <QShortcut>
#include <QMenu>
#include <QKeySequence>
#include <QInputDialog>
#include <QAction>
#include <QLineEdit>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QSet>
#include <QTreeView>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QVBoxLayout>

namespace zterminal {

namespace {
QLineEdit *lineEdit(const char *name, const QString &placeholder)
{
    auto *e = new QLineEdit;
    e->setObjectName(QString::fromLatin1(name));
    e->setPlaceholderText(placeholder);
    return e;
}

QLineEdit *secretEdit(const char *name)
{
    QLineEdit *e = lineEdit(name, QStringLiteral("(unchanged)"));
    e->setEchoMode(QLineEdit::Password);
    e->setContextMenuPolicy(Qt::NoContextMenu);
    e->setDragEnabled(false);
    // Keep input methods from learning/suggesting it (Password echo sets these too; be explicit).
    e->setInputMethodHints(e->inputMethodHints() | Qt::ImhSensitiveData | Qt::ImhNoPredictiveText | Qt::ImhHiddenText);
    e->setToolTip(QStringLiteral("Saved to the encrypted vault when you press Save, never to the session file. "
                                 "Leave empty to keep the stored one."));
    return e;
}
} // namespace

SessionDialog::SessionDialog(const SessionStore &store, const SessionConfig &initial, QWidget *parent)
    : QDialog(parent)
    , m_store(store)
    , m_colors(FolderColorStore::besides(store))
    , m_index(store)
{
    setWindowTitle(QStringLiteral("zterminal Sessions"));
    setObjectName(QStringLiteral("sessionDialog"));

    // Left: saved sessions.
    auto *savedBox = new QGroupBox(QStringLiteral("Saved Sessions"));
    auto *savedLayout = new QVBoxLayout(savedBox);
    m_name = lineEdit("name", QStringLiteral("Session name"));
    savedLayout->addWidget(m_name);
    auto *filterRow = new QHBoxLayout;
    m_filter = lineEdit("sessionFilter", QStringLiteral("Filter by name, host, folder, or tag\u2026"));
    m_filter->setClearButtonEnabled(true);
    m_expandAll = new QPushButton(QStringLiteral("+"));
    m_expandAll->setObjectName(QStringLiteral("expandAll"));
    m_expandAll->setToolTip(QStringLiteral("Expand all folders"));
    m_expandAll->setAutoDefault(false);
    m_expandAll->setFixedWidth(28);
    m_collapseAll = new QPushButton(QStringLiteral("\u2212"));
    m_collapseAll->setObjectName(QStringLiteral("collapseAll"));
    m_collapseAll->setToolTip(QStringLiteral("Collapse all folders"));
    m_collapseAll->setAutoDefault(false);
    m_collapseAll->setFixedWidth(28);
    filterRow->addWidget(m_filter, 1);
    filterRow->addWidget(m_expandAll);
    filterRow->addWidget(m_collapseAll);
    savedLayout->addLayout(filterRow);

    m_model = new SessionTreeModel(this);
    m_proxy = new SessionFilterProxyModel(this);
    m_proxy->setSourceModel(m_model);
    m_tree = new QTreeView;
    m_tree->setObjectName(QStringLiteral("sessionList"));
    m_tree->setModel(m_proxy);
    m_tree->setHeaderHidden(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setMinimumWidth(230);
    m_tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_tree->setDragEnabled(true);
    m_tree->setAcceptDrops(true);
    m_tree->setDropIndicatorShown(true);
    m_tree->setDragDropMode(QAbstractItemView::InternalMove);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    savedLayout->addWidget(m_tree, 1);
    auto *savedButtons = new QHBoxLayout;
    m_load = new QPushButton(QStringLiteral("&Load"));
    m_save = new QPushButton(QStringLiteral("&Save"));
    m_delete = new QPushButton(QStringLiteral("&Delete"));
    m_load->setObjectName(QStringLiteral("load"));
    m_save->setObjectName(QStringLiteral("save"));
    m_delete->setObjectName(QStringLiteral("delete"));
    for (QPushButton *b : {m_load, m_save, m_delete}) {
        b->setAutoDefault(false);
        savedButtons->addWidget(b);
    }
    savedLayout->addLayout(savedButtons);
    auto *ioButtons = new QHBoxLayout;
    m_export = new QPushButton(QStringLiteral("&Export\u2026"));
    m_import = new QPushButton(QStringLiteral("&Import\u2026"));
    m_export->setObjectName(QStringLiteral("exportSessions"));
    m_import->setObjectName(QStringLiteral("importSessions"));
    m_export->setToolTip(QStringLiteral("Save all sessions to a JSON file (passwords are never exported)"));
    m_import->setToolTip(QStringLiteral("Merge sessions from an exported JSON file, after reviewing them "
                                        "(no passwords; \"Use stored password\" is switched off on imported sessions)"));
    for (QPushButton *b : {m_export, m_import}) {
        b->setAutoDefault(false);
        ioButtons->addWidget(b);
    }
    ioButtons->addStretch(1);
    savedLayout->addLayout(ioButtons);
    auto *where = new QLabel(QStringLiteral("<small>Stored in %1 (no passwords; stored passwords live only in the encrypted vault)</small>")
                                 .arg(QDir::toNativeSeparators(m_store.directory()).replace(QDir::homePath(), QStringLiteral("~"))));
    where->setWordWrap(true);
    savedLayout->addWidget(where);

    // Right: connection.
    auto *connBox = new QGroupBox(QStringLiteral("Connection"));
    auto *connLayout = new QVBoxLayout(connBox);
    auto *typeForm = new QFormLayout;
    m_type = new QComboBox;
    m_type->setObjectName(QStringLiteral("type"));
    m_type->addItem(QStringLiteral("Local shell"), SessionConfig::typeToString(SessionConfig::Type::LocalShell));
    m_type->addItem(QStringLiteral("SSH"), SessionConfig::typeToString(SessionConfig::Type::Ssh));
    m_type->addItem(QStringLiteral("Serial"), SessionConfig::typeToString(SessionConfig::Type::Serial));
    typeForm->addRow(QStringLiteral("Type:"), m_type);
    auto *orgRow = new QHBoxLayout;
    m_folder = lineEdit("sessionFolder", QStringLiteral("Optional, e.g. RegionA/Site01"));
    m_favorite = new QCheckBox(QStringLiteral("Favorite"));
    m_favorite->setObjectName(QStringLiteral("sessionFavorite"));
    orgRow->addWidget(m_folder, 1);
    orgRow->addWidget(m_favorite);
    typeForm->addRow(QStringLiteral("Folder:"), orgRow);
    m_tags = lineEdit("sessionTags", QStringLiteral("Optional tags, comma-separated"));
    typeForm->addRow(QStringLiteral("Tags:"), m_tags);
    m_autoLog = new QCheckBox(QStringLiteral("Log this session to a file automatically"));
    m_autoLog->setObjectName(QStringLiteral("autoLog"));
    m_autoLog->setToolTip(QStringLiteral("Starts Session > Start Logging when the session opens "
                                         "(folder and timestamps: Preferences > Session logs)"));
    typeForm->addRow(m_autoLog);
    m_autoReconnect = new QCheckBox(QStringLiteral("Reconnect automatically after a drop"));
    m_autoReconnect->setObjectName(QStringLiteral("autoReconnect"));
    m_autoReconnect->setToolTip(QStringLiteral(
        "SSH: when the connection drops (network error), retry after 2, 4, 8 \u2026 up to 60 s, with Cancel. "
        "Never after a clean exit. Serial ports always reopen when the device comes back."));
    typeForm->addRow(m_autoReconnect);
    m_clipboardWrite = new QCheckBox(QStringLiteral("Let programs set the clipboard (OSC 52)"));
    m_clipboardWrite->setObjectName(QStringLiteral("clipboardWrite"));
    m_clipboardWrite->setToolTip(QStringLiteral(
        "Copying in tmux or vim on the remote host also fills this computer's clipboard. Any program or file shown "
        "in the session can then replace the clipboard, so turn it on only for hosts you trust. Programs can never "
        "read the clipboard."));
    typeForm->addRow(m_clipboardWrite);
    connLayout->addLayout(typeForm);

    m_sshBox = new QGroupBox(QStringLiteral("SSH (runs the system ssh)"));
    m_sshBox->setObjectName(QStringLiteral("sshGroup"));
    auto *sshForm = new QFormLayout(m_sshBox);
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
    connLayout->addWidget(m_sshBox);

    m_serialBox = new QGroupBox(QStringLiteral("Serial"));
    m_serialBox->setObjectName(QStringLiteral("serialGroup"));
    auto *serForm = new QFormLayout(m_serialBox);
    auto *devRow = new QHBoxLayout;
    m_device = new QComboBox;
    m_device->setObjectName(QStringLiteral("serialDevice"));
    m_device->setEditable(true);
    m_device->setInsertPolicy(QComboBox::NoInsert);
    m_device->lineEdit()->setPlaceholderText(QStringLiteral("/dev/ttyUSB0"));
    m_device->setMinimumContentsLength(16);
    auto *rescan = new QPushButton(QStringLiteral("Rescan"));
    rescan->setObjectName(QStringLiteral("rescanPorts"));
    rescan->setAutoDefault(false);
    connect(rescan, &QPushButton::clicked, this, &SessionDialog::refreshPorts);
    devRow->addWidget(m_device, 1);
    devRow->addWidget(rescan);
    serForm->addRow(QStringLiteral("Device:"), devRow);
    m_baud = new QComboBox;
    m_baud->setObjectName(QStringLiteral("baudRate"));
    m_baud->setEditable(true);
    for (int b : {1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600}) {
        m_baud->addItem(QString::number(b));
    }
    m_baud->setValidator(new QIntValidator(50, 4000000, m_baud));
    auto *lineRow = new QHBoxLayout;
    m_dataBits = new QComboBox;
    m_dataBits->setObjectName(QStringLiteral("dataBits"));
    for (int d : {8, 7, 6, 5}) {
        m_dataBits->addItem(QString::number(d), d);
    }
    m_parity = new QComboBox;
    m_parity->setObjectName(QStringLiteral("parity"));
    for (const auto &[label, id] : {std::pair{"None", "none"}, {"Even", "even"}, {"Odd", "odd"}, {"Mark", "mark"}, {"Space", "space"}}) {
        m_parity->addItem(QString::fromLatin1(label), QString::fromLatin1(id));
    }
    m_stopBits = new QComboBox;
    m_stopBits->setObjectName(QStringLiteral("stopBits"));
    m_stopBits->addItem(QStringLiteral("1"), 1);
    m_stopBits->addItem(QStringLiteral("2"), 2);
    lineRow->addWidget(m_baud, 2);
    lineRow->addWidget(new QLabel(QStringLiteral("Data")));
    lineRow->addWidget(m_dataBits);
    lineRow->addWidget(new QLabel(QStringLiteral("Parity")));
    lineRow->addWidget(m_parity);
    lineRow->addWidget(new QLabel(QStringLiteral("Stop")));
    lineRow->addWidget(m_stopBits);
    serForm->addRow(QStringLiteral("Baud:"), lineRow);
    m_flow = new QComboBox;
    m_flow->setObjectName(QStringLiteral("flowControl"));
    m_flow->addItem(QStringLiteral("None"), QStringLiteral("none"));
    m_flow->addItem(QStringLiteral("RTS/CTS (hardware)"), QStringLiteral("rtscts"));
    m_flow->addItem(QStringLiteral("XON/XOFF (software)"), QStringLiteral("xonxoff"));
    serForm->addRow(QStringLiteral("Flow control:"), m_flow);
    auto *keyRow2 = new QHBoxLayout;
    m_enter = new QComboBox;
    m_enter->setObjectName(QStringLiteral("enterSends"));
    m_enter->addItem(QStringLiteral("CR"), QStringLiteral("cr"));
    m_enter->addItem(QStringLiteral("CR+LF"), QStringLiteral("crlf"));
    m_enter->addItem(QStringLiteral("LF"), QStringLiteral("lf"));
    m_localEcho = new QCheckBox(QStringLiteral("Local echo"));
    m_localEcho->setObjectName(QStringLiteral("localEcho"));
    keyRow2->addWidget(m_enter);
    keyRow2->addSpacing(12);
    keyRow2->addWidget(m_localEcho);
    keyRow2->addStretch(1);
    serForm->addRow(QStringLiteral("Enter sends:"), keyRow2);
    auto *paceRow = new QHBoxLayout;
    m_charDelay = new QSpinBox;
    m_charDelay->setObjectName(QStringLiteral("charDelayMs"));
    m_charDelay->setRange(0, 1000);
    m_charDelay->setSuffix(QStringLiteral(" ms/char"));
    m_lineDelay = new QSpinBox;
    m_lineDelay->setObjectName(QStringLiteral("lineDelayMs"));
    m_lineDelay->setRange(0, 10000);
    m_lineDelay->setSingleStep(50);
    m_lineDelay->setSuffix(QStringLiteral(" ms/line"));
    paceRow->addWidget(m_charDelay);
    paceRow->addWidget(m_lineDelay);
    serForm->addRow(QStringLiteral("Paste pacing:"), paceRow);
    m_breakMs = new QSpinBox;
    m_breakMs->setObjectName(QStringLiteral("breakMs"));
    m_breakMs->setRange(10, 5000);
    m_breakMs->setSingleStep(50);
    m_breakMs->setSuffix(QStringLiteral(" ms"));
    serForm->addRow(QStringLiteral("Send Break:"), m_breakMs);
    m_loginUser = lineEdit("loginUser", QStringLiteral("(none)"));
    m_loginUser->setToolTip(QStringLiteral("For Session > Send Stored Login"));
    serForm->addRow(QStringLiteral("Login user:"), m_loginUser);
    m_loginPassword = secretEdit("loginPassword");
    serForm->addRow(QStringLiteral("Login password:"), m_loginPassword);
    auto *paceNote = new QLabel(QStringLiteral(
        "<small>Pacing slows pastes for consoles that drop characters (e.g. Cisco: 5 ms/char, 100 ms/line).</small>"));
    serForm->addRow(paceNote);
    connLayout->addWidget(m_serialBox);
    refreshPorts();

    auto *lookBox = new QGroupBox(QStringLiteral("Appearance for this session"));
    auto *lookForm = new QFormLayout(lookBox);
    m_overrideFont = new QCheckBox(QStringLiteral("Use a different font"));
    m_overrideFont->setObjectName(QStringLiteral("overrideFont"));
    lookForm->addRow(m_overrideFont);
    m_font = new QFontComboBox;
    m_font->setObjectName(QStringLiteral("fontFamily"));
    m_font->setFontFilters(QFontComboBox::MonospacedFonts);
    m_fontSize = new QSpinBox;
    m_fontSize->setObjectName(QStringLiteral("fontSize"));
    m_fontSize->setRange(0, 48);
    m_fontSize->setSpecialValueText(QStringLiteral("Default"));
    auto *fontRow = new QHBoxLayout;
    fontRow->addWidget(m_font, 1);
    fontRow->addWidget(m_fontSize);
    lookForm->addRow(QStringLiteral("Font:"), fontRow);
    m_scheme = new QComboBox;
    m_scheme->setObjectName(QStringLiteral("colorScheme"));
    m_scheme->addItem(QStringLiteral("Default (Preferences)"), QString());
    for (const ColorScheme &cs : ColorScheme::all()) {
        m_scheme->addItem(cs.name, cs.id);
    }
    lookForm->addRow(QStringLiteral("Color scheme:"), m_scheme);
    connLayout->addWidget(lookBox);
    connLayout->addStretch(1);

    m_error = new QLabel;
    m_error->setObjectName(QStringLiteral("error"));
    m_error->setStyleSheet(QStringLiteral("color: #c0392b"));
    m_error->setWordWrap(true);

    auto *buttons = new QDialogButtonBox;
    QPushButton *open = buttons->addButton(QStringLiteral("&Open"), QDialogButtonBox::AcceptRole);
    open->setObjectName(QStringLiteral("open"));
    open->setDefault(true);
    buttons->addButton(QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &SessionDialog::openSession);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *columns = new QHBoxLayout;
    columns->addWidget(savedBox, 2);
    columns->addWidget(connBox, 3);
    auto *layout = new QVBoxLayout(this);
    layout->addLayout(columns);
    layout->addWidget(m_error);
    layout->addWidget(buttons);

    connect(m_load, &QPushButton::clicked, this, &SessionDialog::loadSelected);
    connect(m_save, &QPushButton::clicked, this, &SessionDialog::saveCurrent);
    connect(m_delete, &QPushButton::clicked, this, &SessionDialog::deleteSelected);
    connect(m_export, &QPushButton::clicked, this, &SessionDialog::exportSessions);
    connect(m_import, &QPushButton::clicked, this, &SessionDialog::importSessions);
    connect(m_filter, &QLineEdit::textChanged, this, &SessionDialog::onFilterChanged);
    connect(m_expandAll, &QPushButton::clicked, this, [this]() {
        m_tree->expandAll();
        if (!m_filtering) {
            m_savedExpanded = collectExpandedFolders();
            AppSettings::saveExpandedFolders(m_savedExpanded);
        }
    });
    connect(m_collapseAll, &QPushButton::clicked, this, [this]() {
        m_tree->collapseAll();
        if (!m_filtering) {
            m_savedExpanded.clear();
            AppSettings::saveExpandedFolders({});
        }
    });
    connect(m_tree, &QTreeView::expanded, this, [this]() {
        if (!m_filtering) {
            m_savedExpanded = collectExpandedFolders();
            AppSettings::saveExpandedFolders(m_savedExpanded);
        }
    });
    connect(m_tree, &QTreeView::collapsed, this, [this]() {
        if (!m_filtering) {
            m_savedExpanded = collectExpandedFolders();
            AppSettings::saveExpandedFolders(m_savedExpanded);
        }
    });
    connect(m_tree->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex &, const QModelIndex &) {
                const QString n = currentSessionName();
                if (!n.isEmpty()) {
                    m_name->setText(n);
                }
                updateEnabled();
            });
    connect(m_tree->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            [this]() { updateEnabled(); });
    connect(m_tree, &QTreeView::doubleClicked, this, [this](const QModelIndex &idx) {
        if (idx.isValid() && !idx.data(SessionTreeModel::SessionNameRole).toString().isEmpty()) {
            if (loadSelected()) {
                openSession();
            }
        }
    });
    connect(m_tree, &QTreeView::customContextMenuRequested, this, &SessionDialog::showListMenu);
    connect(m_model, &SessionTreeModel::sessionsDroppedToFolder, this,
            [this](const QStringList &names, const QString &folder) {
                moveSessionsToFolder(names, folder);
            });
    auto *renameShortcut = new QShortcut(QKeySequence(Qt::Key_F2), m_tree);
    renameShortcut->setObjectName(QStringLiteral("renameSessionShortcut"));
    renameShortcut->setContext(Qt::WidgetShortcut);
    connect(renameShortcut, &QShortcut::activated, this, &SessionDialog::renameSelected);
    connect(m_type, &QComboBox::currentIndexChanged, this, [this]() {
        updateEnabled();
        updatePreview();
    });
    connect(m_overrideFont, &QCheckBox::toggled, this, &SessionDialog::updateEnabled);
    connect(m_useStored, &QCheckBox::toggled, this, [this](bool on) {
        if (on && m_credProfile->currentIndex() > 0) {
            const QSignalBlocker block(m_credProfile);
            m_credProfile->setCurrentIndex(0);
        }
        updateEnabled();
        updatePreview();
    });
    connect(m_credProfile, &QComboBox::currentIndexChanged, this, [this]() {
        if (!m_credProfile->currentData().toString().isEmpty() && m_useStored->isChecked()) {
            const QSignalBlocker block(m_useStored);
            m_useStored->setChecked(false);
        }
        updateEnabled();
        updatePreview();
    });
    connect(m_manageProfiles, &QPushButton::clicked, this, &SessionDialog::manageProfiles);
    for (QLineEdit *e : {m_host, m_user, m_key, m_jump, m_extra}) {
        connect(e, &QLineEdit::textChanged, this, &SessionDialog::updatePreview);
    }
    connect(m_port, &QSpinBox::valueChanged, this, &SessionDialog::updatePreview);
    connect(m_keepInterval, &QSpinBox::valueChanged, this, &SessionDialog::updatePreview);
    connect(m_keepCount, &QSpinBox::valueChanged, this, &SessionDialog::updatePreview);

    m_savedExpanded = AppSettings::expandedFolders();
    setConfig(initial);
    if (m_store.contains(initial.name)) {
        m_loadedName = initial.name;
    }
    refreshList(initial.name);
    resize(sizeHint().expandedTo(QSize(760, 0)));
}

void SessionDialog::refreshList(const QString &select)
{
    if (!m_filtering && m_model->rowCount() > 0) {
        m_savedExpanded = collectExpandedFolders();
    }
    const QSignalBlocker block(m_tree->selectionModel());
    m_model->rebuild(m_index, m_colors, AppSettings::recentSessions());
    if (m_filtering) {
        m_tree->expandAll();
    } else {
        applyExpandedFolders(m_savedExpanded);
    }
    if (!select.isEmpty()) {
        selectSession(select);
    }
    updateEnabled();
}

void SessionDialog::onFilterChanged(const QString &text)
{
    const bool nowFiltering = !text.trimmed().isEmpty();
    if (nowFiltering && !m_filtering) {
        m_savedExpanded = collectExpandedFolders();
    }
    // Keep treating the tree as "filtering" until the saved state is restored,
    // so the collapseAll() below doesn't overwrite m_savedExpanded via the
    // collapsed signal.
    m_proxy->setFilterQuery(text);
    if (nowFiltering) {
        m_filtering = true;
        m_tree->expandAll();
    } else {
        m_tree->collapseAll();
        m_filtering = false;
        applyExpandedFolders(m_savedExpanded);
    }
    updateEnabled();
}

QStringList SessionDialog::collectExpandedFolders() const
{
    QStringList out;
    auto walk = [&](const QModelIndex &parent, auto &&self) -> void {
        const int rows = m_proxy->rowCount(parent);
        for (int r = 0; r < rows; ++r) {
            const QModelIndex idx = m_proxy->index(r, 0, parent);
            if (m_tree->isExpanded(idx)) {
                const auto kind = static_cast<SessionTreeModel::NodeKind>(
                    idx.data(SessionTreeModel::NodeKindRole).toInt());
                if (kind == SessionTreeModel::NodeKind::Folder) {
                    out << idx.data(SessionTreeModel::FolderPathRole).toString();
                } else if (kind == SessionTreeModel::NodeKind::VirtualFavorites) {
                    out << QStringLiteral("::favorites");
                } else if (kind == SessionTreeModel::NodeKind::VirtualRecents) {
                    out << QStringLiteral("::recents");
                }
            }
            if (m_proxy->rowCount(idx) > 0) {
                self(idx, self);
            }
        }
    };
    walk({}, walk);
    return out;
}

void SessionDialog::applyExpandedFolders(const QStringList &folders)
{
    const QSet<QString> wanted(folders.constBegin(), folders.constEnd());
    auto walk = [&](const QModelIndex &parent, auto &&self) -> void {
        const int rows = m_proxy->rowCount(parent);
        for (int r = 0; r < rows; ++r) {
            const QModelIndex idx = m_proxy->index(r, 0, parent);
            const auto kind = static_cast<SessionTreeModel::NodeKind>(
                idx.data(SessionTreeModel::NodeKindRole).toInt());
            bool expand = false;
            if (kind == SessionTreeModel::NodeKind::Folder) {
                expand = wanted.contains(idx.data(SessionTreeModel::FolderPathRole).toString());
            } else if (kind == SessionTreeModel::NodeKind::VirtualFavorites) {
                expand = wanted.contains(QStringLiteral("::favorites"));
            } else if (kind == SessionTreeModel::NodeKind::VirtualRecents) {
                expand = wanted.contains(QStringLiteral("::recents"));
            }
            if (expand) {
                m_tree->setExpanded(idx, true);
            }
            if (m_proxy->rowCount(idx) > 0) {
                self(idx, self);
            }
        }
    };
    walk({}, walk);
}

bool SessionDialog::selectSession(const QString &name)
{
    const QModelIndex srcIdx = m_model->indexForSession(name);
    if (!srcIdx.isValid()) {
        return false;
    }
    const QModelIndex proxyIdx = m_proxy->mapFromSource(srcIdx);
    if (!proxyIdx.isValid()) {
        return false;
    }
    for (QModelIndex p = proxyIdx.parent(); p.isValid(); p = p.parent()) {
        m_tree->expand(p);
    }
    m_tree->setCurrentIndex(proxyIdx);
    m_tree->scrollTo(proxyIdx);
    return true;
}

QString SessionDialog::currentSessionName() const
{
    const QModelIndex idx = m_tree->currentIndex();
    if (!idx.isValid()) {
        return {};
    }
    return idx.data(SessionTreeModel::SessionNameRole).toString();
}

QString SessionDialog::currentFolderPath() const
{
    const QModelIndex idx = m_tree->currentIndex();
    if (!idx.isValid()) {
        return {};
    }
    const auto kind = static_cast<SessionTreeModel::NodeKind>(
        idx.data(SessionTreeModel::NodeKindRole).toInt());
    return kind == SessionTreeModel::NodeKind::Folder
        ? idx.data(SessionTreeModel::FolderPathRole).toString()
        : QString();
}

QStringList SessionDialog::selectedSessionNames() const
{
    QStringList out;
    QSet<QString> seen;
    for (const QModelIndex &idx : m_tree->selectionModel()->selectedRows()) {
        const QString n = idx.data(SessionTreeModel::SessionNameRole).toString();
        if (!n.isEmpty() && !seen.contains(n)) {
            seen.insert(n);
            out << n;
        }
    }
    if (out.isEmpty()) {
        const QString cur = currentSessionName();
        if (!cur.isEmpty()) {
            out << cur;
        }
    }
    return out;
}

int SessionDialog::visibleSessionCount() const
{
    int count = 0;
    auto walk = [&](const QModelIndex &parent, auto &&self) -> void {
        const int rows = m_proxy->rowCount(parent);
        for (int r = 0; r < rows; ++r) {
            const QModelIndex idx = m_proxy->index(r, 0, parent);
            const auto kind = static_cast<SessionTreeModel::NodeKind>(
                idx.data(SessionTreeModel::NodeKindRole).toInt());
            if (kind == SessionTreeModel::NodeKind::Session
                && !idx.data(SessionTreeModel::IsVirtualChildRole).toBool()) {
                ++count;
            } else if (kind == SessionTreeModel::NodeKind::Folder) {
                self(idx, self);
            }
        }
    };
    walk({}, walk);
    return count;
}

void SessionDialog::refreshProfiles(const QString &selectId)
{
    const QSignalBlocker block(m_credProfile);
    m_credProfile->clear();
    m_credProfile->addItem(QStringLiteral("(None)"), QString());
    VaultManager &vm = VaultManager::instance();
    bool found = selectId.isEmpty();
    if (vm.isUnlocked()) {
        for (const CredentialProfile &p : credprofiles::list(vm.vault())) {
            m_credProfile->addItem(p.name, p.id);
            if (p.id == selectId) {
                found = true;
            }
        }
    }
    if (!selectId.isEmpty() && !found) {
        const QString label = vm.isUnlocked()
            ? QStringLiteral("Profile missing")
            : QStringLiteral("Saved profile (vault locked)");
        m_credProfile->addItem(label, selectId);
        m_credProfile->setItemData(m_credProfile->count() - 1, vm.isUnlocked(), Qt::UserRole + 1);
    }
    const int idx = m_credProfile->findData(selectId);
    m_credProfile->setCurrentIndex(idx >= 0 ? idx : 0);
}

void SessionDialog::manageProfiles()
{
    VaultManager &vm = VaultManager::instance();
    if (!vm.ensureUnlocked(this, QStringLiteral("Managing shared credential profiles."), /*allowCreate=*/true)) {
        return;
    }
    const QString prevId = m_credProfile->currentData().toString();
    CredentialProfilesDialog dlg(m_store, this);
    dlg.exec();
    const QString keepId = !prevId.isEmpty() ? prevId : dlg.selectedProfileId();
    refreshProfiles(keepId);
    updateEnabled();
    updatePreview();
}

void SessionDialog::updateEnabled()
{
    const bool ssh = m_type->currentData().toString() == SessionConfig::typeToString(SessionConfig::Type::Ssh);
    const bool serial = m_type->currentData().toString() == SessionConfig::typeToString(SessionConfig::Type::Serial);
    m_sshBox->setEnabled(ssh);
    m_sshBox->setVisible(ssh);
    m_serialBox->setEnabled(serial);
    m_serialBox->setVisible(serial);
    m_font->setEnabled(m_overrideFont->isChecked());
    const QString profileId = m_credProfile->currentData().toString();
    const bool hasProfile = !profileId.isEmpty();
    const bool missingProfile = hasProfile && m_credProfile->currentData(Qt::UserRole + 1).toBool();
    m_profileStatus->setText(missingProfile
                                 ? QStringLiteral("Profile missing \u2014 ssh will ask for the password")
                                 : QString());
    m_profileStatus->setVisible(ssh && missingProfile);
    m_useStored->setEnabled(!hasProfile);
    m_sshPassword->setEnabled(!hasProfile && m_useStored->isChecked());
    if (hasProfile) {
        m_sshPassword->clear();
    }
    const bool hasSession = !currentSessionName().isEmpty();
    m_load->setEnabled(hasSession);
    m_delete->setEnabled(hasSession || !selectedSessionNames().isEmpty());
}

void SessionDialog::updatePreview()
{
    const SessionConfig c = config();
    if (c.type != SessionConfig::Type::Ssh) {
        m_preview->clear();
        return;
    }
    SessionConfig previewCfg = c;
    if (!c.credentialProfile.isEmpty() && VaultManager::instance().isUnlocked()) {
        if (const auto p = credprofiles::get(VaultManager::instance().vault(), c.credentialProfile)) {
            previewCfg = credprofiles::applyDefaults(c, *p);
        }
    }
    const SshCommand cmd = buildSshCommand(previewCfg);
    m_preview->setText(cmd.ok() ? shellQuote(QStringList{cmd.program} + cmd.args) : cmd.error);
    m_preview->setCursorPosition(0);
}

QString SessionDialog::shellQuote(const QStringList &argv)
{
    QStringList out;
    for (const QString &a : argv) {
        static const QRegularExpression safe(QStringLiteral("^[A-Za-z0-9_./:@%+=,-]+$"));
        if (safe.match(a).hasMatch()) {
            out << a;
        } else {
            QString q = a;
            q.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
            out << QLatin1Char('\'') + q + QLatin1Char('\'');
        }
    }
    return out.join(QLatin1Char(' '));
}

SessionConfig SessionDialog::config() const
{
    SessionConfig c;
    c.name = m_name->text().trimmed();
    c.type = SessionConfig::typeFromString(m_type->currentData().toString());
    c.folder = normalizeFolderPath(m_folder->text());
    c.tags = parseTagsString(m_tags->text());
    c.favorite = m_favorite->isChecked();
    c.autoLog = m_autoLog->isChecked();
    c.autoReconnect = m_autoReconnect->isChecked();
    c.clipboardWrite = m_clipboardWrite->isChecked();
    if (c.type == SessionConfig::Type::Ssh) {
        c.keepaliveInterval = m_keepInterval->value();
        c.keepaliveCountMax = m_keepCount->value();
        c.host = m_host->text().trimmed();
        c.user = m_user->text().trimmed();
        c.port = m_port->value();
        c.keyFile = m_key->text().trimmed();
        c.jumpHost = m_jump->text().trimmed();
        c.extraArgs = m_extra->text().trimmed();
        c.credentialProfile = m_credProfile->currentData().toString();
        c.useStoredPassword = c.credentialProfile.isEmpty() && m_useStored->isChecked();
    }
    if (c.type == SessionConfig::Type::Serial) {
        c.serialDevice = m_device->currentText().trimmed();
        c.baudRate = m_baud->currentText().toInt();
        c.dataBits = m_dataBits->currentData().toInt();
        c.parity = m_parity->currentData().toString();
        c.stopBits = m_stopBits->currentData().toInt();
        c.flowControl = m_flow->currentData().toString();
        c.localEcho = m_localEcho->isChecked();
        c.enterSends = m_enter->currentData().toString();
        c.charDelayMs = m_charDelay->value();
        c.lineDelayMs = m_lineDelay->value();
        c.breakMs = m_breakMs->value();
        c.loginUser = m_loginUser->text().trimmed();
    }
    if (m_overrideFont->isChecked()) {
        c.fontFamily = m_font->currentFont().family();
    }
    c.fontSize = m_fontSize->value();
    c.colorScheme = m_scheme->currentData().toString();
    return c;
}

void SessionDialog::setConfig(const SessionConfig &s)
{
    m_name->setText(s.name);
    m_type->setCurrentIndex(std::max(0, m_type->findData(SessionConfig::typeToString(s.type))));
    m_folder->setText(s.folder);
    m_tags->setText(formatTagsString(s.tags));
    m_favorite->setChecked(s.favorite);
    m_autoLog->setChecked(s.autoLog);
    m_autoReconnect->setChecked(s.autoReconnect);
    m_clipboardWrite->setChecked(s.clipboardWrite);
    m_keepInterval->setValue(s.keepaliveInterval);
    m_keepCount->setValue(s.keepaliveCountMax);
    m_keepCount->setEnabled(s.keepaliveInterval > 0);
    m_host->setText(s.host);
    m_user->setText(s.user);
    m_port->setValue(s.port);
    m_key->setText(s.keyFile);
    m_jump->setText(s.jumpHost);
    m_extra->setText(s.extraArgs);
    refreshProfiles(s.credentialProfile);
    m_useStored->setChecked(s.credentialProfile.isEmpty() && s.useStoredPassword);
    m_sshPassword->clear();
    m_loginUser->setText(s.loginUser);
    m_loginPassword->clear();
    m_device->setCurrentText(s.serialDevice);
    m_baud->setCurrentText(QString::number(s.baudRate));
    m_dataBits->setCurrentIndex(std::max(0, m_dataBits->findData(s.dataBits)));
    m_parity->setCurrentIndex(std::max(0, m_parity->findData(s.parity)));
    m_stopBits->setCurrentIndex(std::max(0, m_stopBits->findData(s.stopBits)));
    m_flow->setCurrentIndex(std::max(0, m_flow->findData(s.flowControl)));
    m_localEcho->setChecked(s.localEcho);
    m_enter->setCurrentIndex(std::max(0, m_enter->findData(s.enterSends)));
    m_charDelay->setValue(s.charDelayMs);
    m_lineDelay->setValue(s.lineDelayMs);
    m_breakMs->setValue(s.breakMs);
    m_overrideFont->setChecked(!s.fontFamily.isEmpty());
    m_font->setCurrentFont(s.fontFamily.isEmpty() ? AppSettings::load().font() : QFont(s.fontFamily));
    m_fontSize->setValue(s.fontSize);
    m_scheme->setCurrentIndex(std::max(0, m_scheme->findData(s.colorScheme)));
    setError({});
    updateEnabled();
    updatePreview();
}

QString SessionDialog::errorText() const
{
    return m_error->text();
}

void SessionDialog::setError(const QString &e)
{
    m_error->setText(e);
    m_error->setVisible(!e.isEmpty());
}

void SessionDialog::refreshPorts()
{
    const QString current = m_device->currentText();
    m_device->clear();
    m_device->addItems(SerialBackend::availablePorts());
    m_device->setCurrentText(current);
}

bool SessionDialog::loadSelected()
{
    const QString name = currentSessionName();
    if (name.isEmpty()) {
        setError(QStringLiteral("Select a saved session to load."));
        return false;
    }
    const auto s = m_store.load(name);
    if (!s) {
        setError(QStringLiteral("Can't read session \"%1\".").arg(name));
        return false;
    }
    setConfig(*s);
    m_loadedName = s->name;
    if (!s->approved) {
        setError(QStringLiteral("Imported session, not approved yet: check every setting, then press Save to approve it."));
    }
    return true;
}

bool SessionDialog::saveCurrent()
{
    const SessionConfig c = config();
    if (const QString e = validateSessionName(c.name); !e.isEmpty()) {
        setError(e);
        return false;
    }
    if (c.type == SessionConfig::Type::Ssh) {
        if (const SshCommand cmd = buildSshCommand(c); !cmd.ok()) {
            setError(cmd.error);
            return false;
        }
    }
    if (c.type == SessionConfig::Type::Serial) {
        if (const QString e = validateSerial(c); !e.isEmpty()) {
            setError(e);
            return false;
        }
    }
    // Selecting a row only copies its name: without this question, Save would
    // replace that session with settings that were never loaded from it.
    if (c.name != m_loadedName && m_store.contains(c.name)) {
        QMessageBox box(QMessageBox::Warning, QStringLiteral("Save Session"),
                        QStringLiteral("Replace the saved session \"%1\"?").arg(c.name.toHtmlEscaped()),
                        QMessageBox::Yes | QMessageBox::No, this);
        box.setObjectName(QStringLiteral("replaceSession"));
        box.setInformativeText(QStringLiteral("The settings shown here were not loaded from it. "
                                              "Press Load first to edit that session instead."));
        box.setDefaultButton(QMessageBox::No);
        if (box.exec() != QMessageBox::Yes) {
            setError(QStringLiteral("Not saved: \"%1\" was left as it is.").arg(c.name));
            return false;
        }
    }
    QString err;
    if (!m_store.save(c, &err)) {
        setError(err);
        return false;
    }
    m_index.noteSaved(c);
    m_loadedName = c.name;
    setError({});
    refreshList(c.name);
    return storeSecrets(c);
}

bool SessionDialog::storeSecrets(const SessionConfig &c)
{
    QLineEdit *field = nullptr;
    if (c.type == SessionConfig::Type::Ssh) {
        field = m_sshPassword;
    } else if (c.type == SessionConfig::Type::Serial) {
        field = m_loginPassword;
    } else {
        return true;
    }
    const QString key = vaultbind::secretKeyFor(c);
    VaultManager &vm = VaultManager::instance();
    if (c.type == SessionConfig::Type::Ssh && !c.useStoredPassword) {
        // Unticked: forget a stored password if the vault is open (don't prompt just for this).
        if (vm.isUnlocked() && vm.vault().secret(key)) {
            vm.vault().update({}, {key, vaultbind::bindingKey(key)});
        }
        field->clear();
        return true;
    }
    if (field->text().isEmpty()) {
        return true; // "(unchanged)"
    }
    if (!vm.ensureUnlocked(this, QStringLiteral("Saving the password for \"%1\".").arg(c.name.toHtmlEscaped()), true)) {
        field->clear();
        setError(QStringLiteral("Session saved, but its password was NOT stored: the vault is locked."));
        return false;
    }
    SecureBuffer secret = SecureBuffer::fromQString(field->text());
    field->clear();
    // Stored together with the target it is for (vaultBindingFor): the
    // password is only ever sent to this user@host:port / serial device.
    if (!vaultbind::storeSecret(vm.vault(), c, std::move(secret))) {
        setError(QStringLiteral("Session saved, but storing its password failed: %1").arg(vm.vault().lastError()));
        if (!vm.vault().isUnlocked()) {
            vm.lock(); // setSecret's refresh locked it: announce it app-wide
        }
        return false;
    }
    vm.touch();
    return true;
}



void SessionDialog::fillListMenu(QMenu *menu)
{
    QAction *rename = menu->addAction(QStringLiteral("&Rename"));
    rename->setObjectName(QStringLiteral("renameSession"));
    rename->setShortcut(QKeySequence(Qt::Key_F2));
    QAction *dup = menu->addAction(QStringLiteral("D&uplicate"));
    dup->setObjectName(QStringLiteral("duplicateSession"));
    QAction *del = menu->addAction(QStringLiteral("&Delete"));
    del->setObjectName(QStringLiteral("deleteSessionMenu"));
}

void SessionDialog::showListMenu(const QPoint &pos)
{
    const QModelIndex under = m_tree->indexAt(pos);
    if (under.isValid() && !m_tree->selectionModel()->isSelected(under)) {
        m_tree->setCurrentIndex(under);
    }
    const QModelIndex cur = under.isValid() ? under : m_tree->currentIndex();
    if (!cur.isValid()) {
        return;
    }
    const auto kind = static_cast<SessionTreeModel::NodeKind>(
        cur.data(SessionTreeModel::NodeKindRole).toInt());

    if (kind == SessionTreeModel::NodeKind::Folder) {
        const QString folderPath = cur.data(SessionTreeModel::FolderPathRole).toString();
        const QStringList folderSessions = m_index.sessionsInFolder(folderPath, true);
        QMenu menu(this);
        menu.setObjectName(QStringLiteral("folderContextMenu"));
        QAction *openTabs = menu.addAction(QStringLiteral("&Open Folder as Tabs (%1)").arg(folderSessions.size()));
        openTabs->setObjectName(QStringLiteral("openFolderAsTabs"));
        openTabs->setEnabled(!folderSessions.isEmpty());
        menu.addSeparator();
        QMenu *colorMenu = menu.addMenu(QStringLiteral("Folder &Color"));
        colorMenu->setObjectName(QStringLiteral("folderColorMenu"));
        const QString currentColor = m_colors.colorFor(folderPath);
        for (const FolderColorOption &opt : folderColorPalette()) {
            QAction *ca = colorMenu->addAction(AppSettings::folderColorDotIcon(opt.id, 10), opt.label);
            ca->setCheckable(true);
            ca->setChecked(opt.id == currentColor);
            ca->setData(opt.id);
        }
        QAction *renameFolder = menu.addAction(QStringLiteral("&Rename / Move Folder\u2026"));
        renameFolder->setObjectName(QStringLiteral("renameFolder"));
        QAction *bulkFolder = menu.addAction(QStringLiteral("&Bulk Edit Sessions in Folder\u2026"));
        bulkFolder->setObjectName(QStringLiteral("bulkEditFolder"));
        bulkFolder->setEnabled(!folderSessions.isEmpty());
        QAction *chosen = menu.exec(m_tree->viewport()->mapToGlobal(pos));
        if (!chosen) {
            return;
        }
        if (chosen == openTabs) {
            openFolderAsTabs(folderPath);
        } else if (chosen == renameFolder) {
            renameFolderInteractive(folderPath);
        } else if (chosen == bulkFolder) {
            showBulkEditDialog(folderSessions, QStringLiteral("folder \"%1\"").arg(folderPath));
        } else if (chosen->parent() == colorMenu) {
            QString err;
            if (!m_colors.setColor(folderPath, chosen->data().toString(), &err)) {
                setError(err);
            } else {
                setError({});
                refreshList();
            }
        }
        return;
    }

    const QStringList sel = selectedSessionNames();
    if (sel.isEmpty()) {
        return;
    }

    QMenu menu(this);
    menu.setObjectName(QStringLiteral("sessionListMenu"));
    if (sel.size() == 1) {
        fillListMenu(&menu);
        menu.addSeparator();
        QAction *fav = menu.addAction(QStringLiteral("Toggle &Favorite"));
        fav->setObjectName(QStringLiteral("toggleFavorite"));
        QAction *move = menu.addAction(QStringLiteral("&Move to Folder\u2026"));
        move->setObjectName(QStringLiteral("moveToFolder"));
        QAction *chosen = menu.exec(m_tree->viewport()->mapToGlobal(pos));
        if (chosen == menu.findChild<QAction *>(QStringLiteral("renameSession"))) {
            renameSelected();
        } else if (chosen == menu.findChild<QAction *>(QStringLiteral("duplicateSession"))) {
            duplicateSelected();
        } else if (chosen == menu.findChild<QAction *>(QStringLiteral("deleteSessionMenu"))) {
            deleteSelected();
        } else if (chosen == fav) {
            toggleFavoriteSelected();
        } else if (chosen == move) {
            moveSelectedInteractive(sel);
        }
    } else {
        QAction *move = menu.addAction(QStringLiteral("&Move %1 Sessions to Folder\u2026").arg(sel.size()));
        move->setObjectName(QStringLiteral("moveToFolder"));
        QAction *bulk = menu.addAction(QStringLiteral("&Bulk Edit %1 Sessions\u2026").arg(sel.size()));
        bulk->setObjectName(QStringLiteral("bulkEditSessions"));
        QAction *chosen = menu.exec(m_tree->viewport()->mapToGlobal(pos));
        if (chosen == move) {
            moveSelectedInteractive(sel);
        } else if (chosen == bulk) {
            showBulkEditDialog(sel, QStringLiteral("%1 selected sessions").arg(sel.size()));
        }
    }
}

bool SessionDialog::renameSelected()
{
    const QString oldName = currentSessionName();
    if (oldName.isEmpty()) {
        return false;
    }
    QInputDialog dlg(this);
    dlg.setObjectName(QStringLiteral("renameSession"));
    dlg.setWindowTitle(QStringLiteral("Rename Session"));
    dlg.setLabelText(QStringLiteral("New name for \"%1\":").arg(oldName));
    dlg.setTextValue(oldName);
    dlg.setInputMode(QInputDialog::TextInput);
    dlg.setOkButtonText(QStringLiteral("&Rename"));
    if (dlg.exec() != QDialog::Accepted) {
        return false;
    }
    const QString newName = dlg.textValue().trimmed();
    if (newName == oldName) {
        return true;
    }
    if (const QString e = validateSessionName(newName); !e.isEmpty()) {
        setError(e);
        return false;
    }
    // Names are case-sensitive, like contains() and load().
    if (m_store.contains(newName)
        && QFileInfo(m_store.filePathFor(oldName)).canonicalFilePath()
            != QFileInfo(m_store.filePathFor(newName)).canonicalFilePath()) {
        setError(QStringLiteral("A session named \"%1\" already exists.").arg(newName));
        return false;
    }

    VaultManager &vm = VaultManager::instance();
    const QStringList previousPending = vm.exists() ? vaultbind::pendingRenames(vm.vault()) : QStringList();
    bool vaultMoved = false;
    if (vm.isUnlocked()) {
        if (!vaultbind::renameSecrets(vm.vault(), oldName, newName)) {
            setError(QStringLiteral("Can't rename \"%1\": keeping its stored password failed%2.")
                         .arg(oldName,
                              vm.vault().lastError().isEmpty()
                                  ? QString()
                                  : QStringLiteral(" (%1)").arg(vm.vault().lastError())));
            return false;
        }
        vaultMoved = true;
        vm.touch();
    } else if (vm.exists()) {
        // Queue first so a crash mid-rename still moves the password on the
        // next unlock; reconcile only applies it if the file rename stuck.
        if (auto renamed = m_store.load(oldName)) {
            renamed->name = newName;
            vaultbind::queueRename(vm.vault(), oldName, *renamed);
        }
    }

    QString err;
    if (!m_store.rename(oldName, newName, &err)) {
        QString msg = err.isEmpty() ? QStringLiteral("Can't rename \"%1\".").arg(oldName) : err;
        if (vaultMoved) {
            if (!vaultbind::renameSecrets(vm.vault(), newName, oldName)) {
                // Left under the new name, the password would be pruned at
                // the next unlock: say so rather than lose it silently.
                msg += QStringLiteral(" Its stored password could not be moved back and may be lost; "
                                      "re-enter it if it is.");
            }
        } else if (vm.exists() && !vm.isUnlocked()) {
            vaultbind::writePendingRenames(vm.vault(), previousPending);
        }
        setError(msg);
        return false;
    }
    QStringList groupsFailed;
    GroupStore::besides(m_store).renameSessionRef(oldName, newName, &groupsFailed);
    if (m_loadedName == oldName) {
        m_loadedName = newName;
    }
    if (m_name->text() == oldName) {
        m_name->setText(newName);
    }
    m_index.noteRenamed(oldName, newName);
    AppSettings::renameRecentSession(oldName, newName);
    refreshList(newName);
    // The session itself is renamed; a group that couldn't be updated still
    // names the old session and would fail to open it, so say which.
    setError(groupsFailed.isEmpty()
                 ? QString()
                 : QStringLiteral("Renamed, but couldn't update group(s) %1; they still list \"%2\".")
                       .arg(groupsFailed.join(QStringLiteral(", ")), oldName));
    return true;
}

QString uniqueCopyName(const SessionStore &store, const QString &name)
{
    const QString base = QStringLiteral("%1 copy").arg(name);
    if (!store.contains(base) && validateSessionName(base).isEmpty()) {
        return base;
    }
    for (int i = 2; i < 1000; ++i) {
        const QString n = QStringLiteral("%1 copy %2").arg(name).arg(i);
        if (!store.contains(n) && validateSessionName(n).isEmpty()) {
            return n;
        }
    }
    return {};
}

bool SessionDialog::duplicateSelected()
{
    const QString name = currentSessionName();
    if (name.isEmpty()) {
        return false;
    }
    auto src = m_store.load(name);
    if (!src) {
        setError(m_store.unknownSessionMessage(name));
        return false;
    }
    const QString copyName = uniqueCopyName(m_store, name);
    if (copyName.isEmpty()) {
        setError(QStringLiteral("Can't find a free name to duplicate \"%1\".").arg(name));
        return false;
    }
    SessionConfig copy = *src;
    copy.name = copyName;
    VaultManager &vm = VaultManager::instance();
    const bool canCopySecret = vm.isUnlocked();
    if (!canCopySecret) {
        copy.useStoredPassword = false;
    }
    QString err;
    if (!m_store.save(copy, &err)) {
        setError(err);
        return false;
    }
    if (canCopySecret && !vaultbind::copySecrets(vm.vault(), name, copyName)) {
        m_store.remove(copyName);
        setError(QStringLiteral("Can't duplicate \"%1\": copying its stored password failed.").arg(name));
        return false;
    }
    m_index.noteSaved(copy);
    setError({});
    refreshList(copyName);
    return true;
}

bool SessionDialog::deleteSelected()
{
    const QString name = currentSessionName();
    if (name.isEmpty()) {
        return false;
    }
    const std::optional<SessionConfig> old = m_store.load(name);
    // Groups list sessions by name: offer to drop this one from them too.
    const GroupStore groups = GroupStore::besides(m_store);
    const QStringList usedIn = groups.groupsUsing(name);
    bool prune = false;
    if (!usedIn.isEmpty()) {
        const auto ret = QMessageBox::question(
            this, QStringLiteral("Delete Session"),
            QStringLiteral("Used in groups: %1.\n\nRemove it from them too? (Otherwise they keep the name and skip it "
                           "when they open.)")
                .arg(usedIn.join(QStringLiteral(", "))),
            QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, QMessageBox::Yes);
        if (ret == QMessageBox::Cancel) {
            return false;
        }
        prune = ret == QMessageBox::Yes;
    } else {
        // (The groups question above has a Cancel, so it is the confirmation there.)
        const bool hasSecret = old && (old->useStoredPassword || !old->loginUser.isEmpty());
        QMessageBox box(QMessageBox::Warning, QStringLiteral("Delete Session"),
                        QStringLiteral("Delete the saved session \"%1\"?").arg(name.toHtmlEscaped()),
                        QMessageBox::Yes | QMessageBox::Cancel, this);
        box.setObjectName(QStringLiteral("deleteSession"));
        box.setInformativeText(hasSecret ? QStringLiteral("Its stored password is deleted from the vault too. This can't be undone.")
                                         : QStringLiteral("This can't be undone."));
        box.button(QMessageBox::Yes)->setText(QStringLiteral("&Delete"));
        box.setDefaultButton(QMessageBox::Cancel);
        if (box.exec() != QMessageBox::Yes) {
            return false;
        }
    }
    if (!m_store.remove(name)) {
        setError(QStringLiteral("Can't delete \"%1\".").arg(name));
        return false;
    }
    // Forget its stored passwords too: now if the vault is open, otherwise at
    // the next unlock (a secret must not outlive its session and be picked up
    // by a future session with the same name).
    VaultManager &vm = VaultManager::instance();
    if (vm.isUnlocked()) {
        vaultbind::forget(vm.vault(), name);
    } else if (vm.exists()) {
        SessionConfig gone = old.value_or(SessionConfig{});
        gone.name = name;
        vaultbind::queueDeletion(vm.vault(), gone);
    }
    if (prune) {
        groups.removeSessionRef(name);
    }
    m_index.noteRemoved(name);
    AppSettings::removeRecentSession(name);
    if (m_loadedName == name) {
        m_loadedName.clear();
    }
    setError({});
    refreshList();
    return true;
}


bool SessionDialog::exportSessions()
{
    if (m_store.names().isEmpty()) {
        setError(QStringLiteral("No saved sessions to export."));
        return false;
    }
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("Export Sessions"),
        QDir::homePath() + QLatin1Char('/') + defaultSessionsExportFileName(),
        QStringLiteral("zterminal sessions (*.json);;All files (*)"));
    if (path.isEmpty()) {
        return false;
    }
    QString err;
    const QMap<QString, QString> profileNames = VaultManager::instance().isUnlocked()
        ? credprofiles::idToNameMap(VaultManager::instance().vault())
        : QMap<QString, QString>{};
    if (!exportSessionsToFile(m_store, path, &err, profileNames, m_colors.allColors())) {
        setError(err);
        return false;
    }
    setError({});
    QMessageBox::information(this, QStringLiteral("Export Sessions"),
                             QStringLiteral("Exported %1 session(s) to\n%2\n\n"
                                            "Passwords were not included; they stay in the vault.")
                                 .arg(m_store.names().size())
                                 .arg(QDir::toNativeSeparators(path)));
    return true;
}

bool SessionDialog::importSessions()
{
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Import Sessions"), QDir::homePath(),
        QStringLiteral("zterminal sessions (*.json);;All files (*)"));
    if (path.isEmpty()) {
        return false;
    }
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        setError(QStringLiteral("Can't read %1: %2").arg(path, f.errorString()));
        return false;
    }
    return importSessionsFromBytes(f.readAll());
}

bool SessionDialog::importSessionsFromBytes(const QByteArray &bytes)
{
    QString parseErr;
    const auto doc = sessionsFromExportJson(bytes, &parseErr);
    if (!doc) {
        setError(parseErr);
        return false;
    }
    if (doc->sessions.isEmpty()) {
        setError(QStringLiteral("The file contains no sessions."));
        return false;
    }

    int conflicts = 0;
    for (const SessionConfig &s : doc->sessions) {
        if (m_store.contains(s.name)) {
            ++conflicts;
        }
    }
    SessionImportConflict policy = SessionImportConflict::Overwrite;
    if (conflicts > 0) {
        const auto answer = QMessageBox::question(
            this, QStringLiteral("Import Sessions"),
            QStringLiteral("%1 of %2 session(s) already exist. Overwrite them?\n\n"
                           "Yes replaces matching names; No keeps existing ones and only "
                           "adds new names; Cancel aborts. You can review everything before it is saved.")
                .arg(conflicts)
                .arg(doc->sessions.size()),
            QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel, QMessageBox::Cancel);
        if (answer == QMessageBox::Cancel) {
            return false;
        }
        policy = (answer == QMessageBox::Yes) ? SessionImportConflict::Overwrite
                                              : SessionImportConflict::Skip;
    }

    // Review: nothing is written unless the user approves what they see.
    QList<ImportReviewDialog::Entry> entries;
    for (const SessionConfig &s : doc->sessions) {
        ImportReviewDialog::Entry e;
        e.session = s;
        e.replaces = m_store.contains(s.name);
        e.skipped = e.replaces && policy == SessionImportConflict::Skip;
        e.refusal = validateImportedSession(s);
        entries << e;
    }
    ImportReviewDialog review(entries, this);
    if (review.exec() != QDialog::Accepted || review.importableCount() == 0) {
        setError(QStringLiteral("Import cancelled; nothing was changed."));
        return false;
    }

    QString err;
    const SessionImportResult r = importSessionsFromJson(m_store, bytes, policy, &err, ImportApproval::Approved);
    if (!err.isEmpty() && r.imported == 0 && r.overwritten == 0 && r.skipped == 0) {
        setError(err);
        return false;
    }
    m_colors.mergeColors(doc->folderColors);
    m_index.reload();
    refreshList();
    setError({});
    QString msg = QStringLiteral("Imported %1, overwritten %2, skipped %3, refused %4.")
                      .arg(r.imported)
                      .arg(r.overwritten)
                      .arg(r.skipped)
                      .arg(r.rejected);
    if (!r.errors.isEmpty()) {
        msg += QStringLiteral("\n\nNot imported:\n") + r.errors.join(QLatin1Char('\n'));
    }
    msg += QStringLiteral("\n\nThe file contained no passwords. \"Use stored password\" is now off on every imported "
                          "or replaced session, so a password already in your vault is not sent to an imported "
                          "host. To use one, tick it in the session and re-enter the password; stored passwords "
                          "only work for the host they were saved for.");
    QMessageBox::information(this, QStringLiteral("Import Sessions"), msg);
    return true;
}

bool SessionDialog::openSession()
{
    const SessionConfig c = config();
    if (const auto stored = c.name.isEmpty() ? std::nullopt : m_store.load(c.name); stored && !stored->approved) {
        SessionConfig reviewed = *stored;
        reviewed.approved = true;
        if (reviewed == c) {
            setError(QStringLiteral("\"%1\" was imported and hasn't been approved yet. Check its settings and "
                                    "press Save to approve it, then Open.").arg(c.name));
            return false;
        }
    }
    if (!m_sshPassword->text().isEmpty() || !m_loginPassword->text().isEmpty()) {
        setError(QStringLiteral("Press Save to store the password in the vault first (Open never stores it)."));
        return false;
    }
    if (c.type == SessionConfig::Type::Serial) {
        if (const QString e = validateSerial(c); !e.isEmpty()) {
            setError(e);
            return false;
        }
    }
    if (c.type == SessionConfig::Type::Ssh) {
        if (const SshCommand cmd = buildSshCommand(c); !cmd.ok()) {
            setError(cmd.error);
            return false;
        }
    }
    // A tab only opens *as* the saved session when the form matches the saved
    // file. Otherwise it is a one-off built from the connection fields alone,
    // which silently loses everything else; ask instead of guessing.
    if (!c.name.isEmpty()) {
        const std::optional<SessionConfig> stored = m_store.load(c.name);
        if (!stored || *stored != c) {
            QMessageBox box(QMessageBox::Question, QStringLiteral("Open Session"),
                            stored ? QStringLiteral("\"%1\" has changes that are not saved.").arg(c.name.toHtmlEscaped())
                                   : QStringLiteral("\"%1\" is not saved yet.").arg(c.name.toHtmlEscaped()),
                            QMessageBox::NoButton, this);
            box.setObjectName(QStringLiteral("unsavedOpen"));
            box.setInformativeText(
                c.type == SessionConfig::Type::Serial
                    ? QStringLiteral("Opened without saving, it is a one-off serial console: device and baud rate only "
                                     "(8N1, no flow control), with no pacing, stored login, logging or appearance settings.")
                    : QStringLiteral("Opened without saving, it is a one-off session: the stored password, automatic "
                                     "logging, auto-reconnect and appearance settings are not used."));
            QPushButton *saveOpen = box.addButton(QStringLiteral("&Save and Open"), QMessageBox::AcceptRole);
            QPushButton *justOpen = box.addButton(QStringLiteral("Open &Without Saving"), QMessageBox::DestructiveRole);
            box.addButton(QMessageBox::Cancel);
            saveOpen->setObjectName(QStringLiteral("saveAndOpen"));
            justOpen->setObjectName(QStringLiteral("openWithoutSaving"));
            box.setDefaultButton(saveOpen);
            box.exec();
            if (box.clickedButton() == saveOpen) {
                if (!saveCurrent()) {
                    return false; // the reason is already shown
                }
            } else if (box.clickedButton() != justOpen) {
                return false; // Cancel or Escape: back to the dialog
            }
        }
    }
    setError({});
    accept();
    return true;
}

int SessionDialog::moveSessionsToFolder(const QStringList &names, const QString &targetFolder)
{
    const QString norm = normalizeFolderPath(targetFolder);
    int moved = 0;
    QStringList failed;
    for (const QString &name : names) {
        auto s = m_store.load(name);
        if (!s || s->folder == norm) {
            continue;
        }
        s->folder = norm;
        if (m_store.save(*s)) {
            m_index.noteSaved(*s);
            if (m_loadedName == name) {
                m_folder->setText(norm);
            }
            ++moved;
        } else {
            failed << name;
        }
    }
    if (!failed.isEmpty()) {
        setError(QStringLiteral("Could not move: %1").arg(failed.join(QStringLiteral(", "))));
    } else {
        setError({});
    }
    if (moved > 0) {
        refreshList(names.size() == 1 ? names.first() : QString());
    }
    return moved;
}

int SessionDialog::renameFolderSubtree(const QString &oldFolder, const QString &newFolder)
{
    const QString oldNorm = normalizeFolderPath(oldFolder);
    const QString newNorm = normalizeFolderPath(newFolder);
    if (oldNorm.isEmpty() || oldNorm == newNorm) {
        return 0;
    }
    const QString oldSlash = oldNorm + QLatin1Char('/');
    const QStringList affected = m_index.sessionsInFolder(oldNorm, true);
    int moved = 0;
    for (const QString &name : affected) {
        auto s = m_store.load(name);
        if (!s) {
            continue;
        }
        if (s->folder == oldNorm) {
            s->folder = newNorm;
        } else if (s->folder.startsWith(oldSlash)) {
            const QString tail = s->folder.mid(oldSlash.size());
            s->folder = newNorm.isEmpty() ? tail : (newNorm + QLatin1Char('/') + tail);
        }
        if (m_store.save(*s)) {
            m_index.noteSaved(*s);
            if (m_loadedName == name) {
                m_folder->setText(s->folder);
            }
            ++moved;
        }
    }
    m_colors.renamePrefix(oldNorm, newNorm);
    refreshList();
    return moved;
}

int SessionDialog::applyBulkEdit(const QStringList &names, const BulkEditSpec &spec)
{
    int updated = 0;
    QStringList failed;
    for (const QString &name : names) {
        auto s = m_store.load(name);
        if (!s) {
            continue;
        }
        bool changed = false;
        if (s->type == SessionConfig::Type::Ssh) {
            if (spec.setCredentialProfile) {
                s->credentialProfile = spec.credentialProfile;
                if (!s->credentialProfile.isEmpty()) {
                    s->useStoredPassword = false;
                }
                changed = true;
            }
            if (spec.setUsername) {
                s->user = spec.username;
                changed = true;
            }
            if (spec.setJumpHost) {
                s->jumpHost = spec.jumpHost;
                changed = true;
            }
        }
        if (spec.setTags) {
            if (spec.appendTags) {
                QStringList merged = s->tags;
                merged.append(spec.tags);
                s->tags = normalizeTags(merged);
            } else {
                s->tags = normalizeTags(spec.tags);
            }
            changed = true;
        }
        if (!changed) {
            continue;
        }
        if (m_store.save(*s)) {
            m_index.noteSaved(*s);
            if (m_loadedName == name) {
                setConfig(*s);
            }
            ++updated;
        } else {
            failed << name;
        }
    }
    if (!failed.isEmpty()) {
        setError(QStringLiteral("Could not update: %1").arg(failed.join(QStringLiteral(", "))));
    } else {
        setError({});
    }
    if (updated > 0) {
        refreshList();
    }
    return updated;
}

bool SessionDialog::openFolderAsTabs(const QString &folderPath)
{
    const QStringList sessions = m_index.sessionsInFolder(folderPath, true);
    if (sessions.isEmpty()) {
        return false;
    }
    if (sessions.size() > kFolderOpenConfirmThreshold) {
        QMessageBox box(this);
        box.setObjectName(QStringLiteral("confirmOpenFolder"));
        box.setIcon(QMessageBox::Question);
        box.setWindowTitle(QStringLiteral("Open Folder as Tabs"));
        box.setText(QStringLiteral("Open %1 sessions from \"%2\" as tabs?").arg(sessions.size()).arg(folderPath));
        box.setInformativeText(QStringLiteral("Opening many tabs at once can take a moment."));
        QPushButton *yes = box.addButton(QStringLiteral("&Open %1 Tabs").arg(sessions.size()), QMessageBox::AcceptRole);
        yes->setObjectName(QStringLiteral("confirmOpenFolderYes"));
        QPushButton *cancel = box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(cancel);
        box.exec();
        if (box.clickedButton() != yes) {
            return false;
        }
    }
    m_openFolderSessions = sessions;
    accept();
    return true;
}

void SessionDialog::toggleFavoriteSelected()
{
    const QString name = currentSessionName();
    if (name.isEmpty()) {
        return;
    }
    auto s = m_store.load(name);
    if (!s) {
        return;
    }
    s->favorite = !s->favorite;
    if (m_store.save(*s)) {
        m_index.noteSaved(*s);
        if (m_loadedName == name) {
            m_favorite->setChecked(s->favorite);
        }
        refreshList(name);
    }
}

void SessionDialog::moveSelectedInteractive(const QStringList &names)
{
    QInputDialog dlg(this);
    dlg.setObjectName(QStringLiteral("moveToFolderDialog"));
    dlg.setWindowTitle(QStringLiteral("Move to Folder"));
    dlg.setLabelText(QStringLiteral("Folder path for %1 session(s) (leave empty for root):").arg(names.size()));
    if (names.size() == 1) {
        if (const auto s = m_index.get(names.first())) {
            dlg.setTextValue(s->folder);
        }
    }
    dlg.setOkButtonText(QStringLiteral("&Move"));
    if (dlg.exec() == QDialog::Accepted) {
        moveSessionsToFolder(names, dlg.textValue());
    }
}

void SessionDialog::renameFolderInteractive(const QString &oldFolder)
{
    QInputDialog dlg(this);
    dlg.setObjectName(QStringLiteral("renameFolderDialog"));
    dlg.setWindowTitle(QStringLiteral("Rename / Move Folder"));
    dlg.setLabelText(QStringLiteral("New path for folder \"%1\" (leave empty to move to root):").arg(oldFolder));
    dlg.setTextValue(oldFolder);
    dlg.setOkButtonText(QStringLiteral("&Rename"));
    if (dlg.exec() == QDialog::Accepted) {
        renameFolderSubtree(oldFolder, dlg.textValue());
    }
}

void SessionDialog::showBulkEditDialog(const QStringList &names, const QString &scopeLabel)
{
    QDialog dlg(this);
    dlg.setObjectName(QStringLiteral("bulkEditDialog"));
    dlg.setWindowTitle(QStringLiteral("Bulk Edit Sessions"));
    auto *v = new QVBoxLayout(&dlg);
    auto *hdr = new QLabel(QStringLiteral("Apply checked fields to %1 (%2 session(s)):").arg(scopeLabel).arg(names.size()));
    hdr->setWordWrap(true);
    v->addWidget(hdr);

    auto *form = new QFormLayout;
    auto *chkProfile = new QCheckBox(QStringLiteral("Credential profile:"));
    auto *cmbProfile = new QComboBox;
    cmbProfile->addItem(QStringLiteral("(None)"), QString());
    if (VaultManager::instance().isUnlocked()) {
        for (const CredentialProfile &p : credprofiles::list(VaultManager::instance().vault())) {
            cmbProfile->addItem(p.name, p.id);
        }
    }
    cmbProfile->setEnabled(false);
    connect(chkProfile, &QCheckBox::toggled, cmbProfile, &QWidget::setEnabled);
    form->addRow(chkProfile, cmbProfile);

    auto *chkUser = new QCheckBox(QStringLiteral("SSH username:"));
    auto *edUser = new QLineEdit;
    edUser->setPlaceholderText(QStringLiteral("Leave empty to clear"));
    edUser->setEnabled(false);
    connect(chkUser, &QCheckBox::toggled, edUser, &QWidget::setEnabled);
    form->addRow(chkUser, edUser);

    auto *chkJump = new QCheckBox(QStringLiteral("Jump host:"));
    auto *edJump = new QLineEdit;
    edJump->setPlaceholderText(QStringLiteral("Leave empty to clear"));
    edJump->setEnabled(false);
    connect(chkJump, &QCheckBox::toggled, edJump, &QWidget::setEnabled);
    form->addRow(chkJump, edJump);

    auto *chkTags = new QCheckBox(QStringLiteral("Tags:"));
    auto *edTags = new QLineEdit;
    edTags->setPlaceholderText(QStringLiteral("Comma-separated"));
    edTags->setEnabled(false);
    auto *chkAppendTags = new QCheckBox(QStringLiteral("Append to existing tags"));
    chkAppendTags->setChecked(true);
    chkAppendTags->setEnabled(false);
    connect(chkTags, &QCheckBox::toggled, edTags, &QWidget::setEnabled);
    connect(chkTags, &QCheckBox::toggled, chkAppendTags, &QWidget::setEnabled);
    form->addRow(chkTags, edTags);
    form->addRow(QString(), chkAppendTags);
    v->addLayout(form);

    auto *btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    v->addWidget(btns);

    if (dlg.exec() != QDialog::Accepted) {
        return;
    }
    BulkEditSpec spec;
    spec.setCredentialProfile = chkProfile->isChecked();
    spec.credentialProfile = cmbProfile->currentData().toString();
    spec.setUsername = chkUser->isChecked();
    spec.username = edUser->text().trimmed();
    spec.setJumpHost = chkJump->isChecked();
    spec.jumpHost = edJump->text().trimmed();
    spec.setTags = chkTags->isChecked();
    spec.tags = parseTagsString(edTags->text());
    spec.appendTags = chkAppendTags->isChecked();
    applyBulkEdit(names, spec);
}

} // namespace zterminal
