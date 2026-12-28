#include "AppSettings.hpp"
#include "CommandLine.hpp"
#include "CredentialProfile.hpp"
#include "FolderColor.hpp"
#include "MainWindow.hpp"
#include "QuickConnectDialog.hpp"
#include "Session.hpp"
#include "SessionDialog.hpp"
#include "SessionExport.hpp"
#include "SessionIndex.hpp"
#include "SessionStore.hpp"
#include "SessionTreeModel.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QStyle>
#include <QStyleOptionSpinBox>
#include <QSpinBox>
#include <QFontComboBox>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QTreeView>

using namespace zterminal;

namespace {

struct EnvGuard {
    QByteArray key;
    QByteArray prev;
    bool had = false;
    EnvGuard(const QByteArray &k, const QByteArray &v)
        : key(k), prev(qgetenv(k.constData())), had(qEnvironmentVariableIsSet(k.constData()))
    {
        qputenv(key.constData(), v);
    }
    ~EnvGuard()
    {
        if (had) {
            qputenv(key.constData(), prev);
        } else {
            qunsetenv(key.constData());
        }
    }
};

SessionConfig makeSsh(const QString &name, const QString &host, const QString &folder = {},
                      const QStringList &tags = {}, bool fav = false)
{
    SessionConfig s;
    s.name = name;
    s.type = SessionConfig::Type::Ssh;
    s.host = host;
    s.user = QStringLiteral("netops");
    s.folder = folder;
    s.tags = tags;
    s.favorite = fav;
    return s;
}

template <class T>
T *child(QWidget *parent, const char *objectName)
{
    auto *w = parent->findChild<T *>(QString::fromLatin1(objectName));
    Q_ASSERT_X(w, "child", objectName);
    return w;
}

} // namespace

class TstSessionOrg : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Same as the app: INI settings under XDG_CONFIG_HOME on every platform
        // (macOS would otherwise use a native plist outside the test directory).
        QSettings::setDefaultFormat(QSettings::IniFormat);
    }

private slots:
    void folderAndTagNormalizationAndIniRoundTrip()
    {
        QCOMPARE(normalizeFolderPath(QString()), QString());
        QCOMPARE(normalizeFolderPath(QStringLiteral("///")), QString());
        QCOMPARE(normalizeFolderPath(QStringLiteral(" /RegionA//Site01/Core/ ")),
                 QStringLiteral("RegionA/Site01/Core"));
        QCOMPARE(normalizeFolderPath(QStringLiteral("RegionA\\Site02\\Edge")),
                 QStringLiteral("RegionA/Site02/Edge"));

        QCOMPARE(parseTagsString(QStringLiteral(" prod , Core, PROD, edge , ")),
                 (QStringList{QStringLiteral("prod"), QStringLiteral("Core"), QStringLiteral("edge")}));
        QCOMPARE(formatTagsString({QStringLiteral("prod"), QStringLiteral("core")}),
                 QStringLiteral("prod, core"));

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        SessionStore store(dir.path());

        SessionConfig s = makeSsh(QStringLiteral("core-rtr-01"), QStringLiteral("core-rtr-01.example.com"),
                                  QStringLiteral("/RegionA/Site01/Core/"),
                                  {QStringLiteral("prod"), QStringLiteral("bgp")}, true);
        QVERIFY(store.save(s));

        const auto loaded = store.load(QStringLiteral("core-rtr-01"));
        QVERIFY(loaded);
        QCOMPARE(loaded->folder, QStringLiteral("RegionA/Site01/Core"));
        QCOMPARE(loaded->tags, (QStringList{QStringLiteral("prod"), QStringLiteral("bgp")}));
        QVERIFY(loaded->favorite);

        // Backwards compatibility: an older INI without folder/tags/favorite loads cleanly.
        const QString legacyPath = store.filePathFor(QStringLiteral("legacy-sw"));
        QFile f(legacyPath);
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write("[session]\nname=legacy-sw\ntype=ssh\nhost=legacy.example.com\n");
        f.close();
        const auto legacy = store.load(QStringLiteral("legacy-sw"));
        QVERIFY(legacy);
        QVERIFY(legacy->folder.isEmpty());
        QVERIFY(legacy->tags.isEmpty());
        QVERIFY(!legacy->favorite);
    }

    void credentialProfileFolderScopeWiredToSessionFolder()
    {
        CredentialProfile p;
        p.id = QStringLiteral("prof-1");
        p.name = QStringLiteral("RegionA Admin");
        p.username = QStringLiteral("netops");
        p.folderScope = QStringLiteral("RegionA/Site01");

        SessionConfig inExact = makeSsh(QStringLiteral("r1"), QStringLiteral("r1.example.com"),
                                        QStringLiteral("RegionA/Site01"));
        SessionConfig inChild = makeSsh(QStringLiteral("r2"), QStringLiteral("r2.example.com"),
                                        QStringLiteral("RegionA/Site01/Core"));
        SessionConfig outOther = makeSsh(QStringLiteral("r3"), QStringLiteral("r3.example.com"),
                                         QStringLiteral("RegionB/Site02"));
        SessionConfig outRoot = makeSsh(QStringLiteral("r4"), QStringLiteral("r4.example.com"), QString());

        QVERIFY(credprofiles::checkScope(p, inExact, inExact.folder).isEmpty());
        QVERIFY(credprofiles::checkScope(p, inChild, inChild.folder).isEmpty());
        QVERIFY(!credprofiles::checkScope(p, outOther, outOther.folder).isEmpty());
        QVERIFY(!credprofiles::checkScope(p, outRoot, outRoot.folder).isEmpty());
    }

    void folderColorPersistenceInheritanceAndTabDots()
    {
        // Palette has 9 curated entries (None + 8 muted colors) with valid Light & Dark values.
        const auto pal = folderColorPalette();
        QVERIFY(pal.size() >= 9);
        QVERIFY(pal.first().id.isEmpty());
        for (int i = 1; i < pal.size(); ++i) {
            QVERIFY(!pal.at(i).id.isEmpty());
            QVERIFY(pal.at(i).color.isValid());
        }

        QTemporaryDir xdg;
        QVERIFY(xdg.isValid());
        EnvGuard env(QByteArrayLiteral("XDG_CONFIG_HOME"), xdg.path().toUtf8());

        SessionStore store;
        FolderColorStore colors = FolderColorStore::besides(store);

        QString err;
        QVERIFY2(colors.setColor(QStringLiteral("RegionA"), QStringLiteral("blue"), &err), qPrintable(err));
        QCOMPARE(colors.colorFor(QStringLiteral("RegionA")), QStringLiteral("blue"));
        // Ancestor inheritance for nested folders without explicit colors.
        QCOMPARE(colors.effectiveColorFor(QStringLiteral("RegionA/Site01/Core")), QStringLiteral("blue"));
        // Explicit override on child wins over ancestor.
        QVERIFY(colors.setColor(QStringLiteral("RegionA/Site01"), QStringLiteral("teal"), &err));
        QCOMPARE(colors.effectiveColorFor(QStringLiteral("RegionA/Site01/Core")), QStringLiteral("teal"));
        // Clearing child restores ancestor inheritance.
        QVERIFY(colors.setColor(QStringLiteral("RegionA/Site01"), QString(), &err));
        QCOMPARE(colors.effectiveColorFor(QStringLiteral("RegionA/Site01/Core")), QStringLiteral("blue"));
        // Reject unknown color id.
        QVERIFY(!colors.setColor(QStringLiteral("RegionA"), QStringLiteral("neon-pink"), &err));

        // Rename prefix migrates color entries.
        colors.renamePrefix(QStringLiteral("RegionA"), QStringLiteral("RegionZ"));
        QCOMPARE(colors.colorFor(QStringLiteral("RegionA")), QString());
        QCOMPARE(colors.effectiveColorFor(QStringLiteral("RegionZ/Site01/Core")), QStringLiteral("blue"));

        // AppSettings::showFolderTabDots defaults true and toggles cleanly.
        AppSettings def;
        QVERIFY(def.showFolderTabDots);
        def.showFolderTabDots = false;
        def.save();
        QVERIFY(!AppSettings::load().showFolderTabDots);
        def.showFolderTabDots = true;
        def.save();

        // MainWindow renders a non-null tab icon for a session in a colored folder when enabled.
        SessionConfig s = makeSsh(QStringLiteral("dot-test"), QStringLiteral("dot.example.com"),
                                  QStringLiteral("RegionZ/Site01/Core"));
        s.type = SessionConfig::Type::LocalShell;
        QVERIFY(store.save(s));

        const LaunchRequest req = parseCommandLine({QStringLiteral("dot-test")});
        MainWindow w(req, {QStringLiteral("dot-test")});
        QVERIFY(!w.tabs()->tabIcon(0).isNull());

        AppSettings off = w.settings();
        off.showFolderTabDots = false;
        w.setSettings(off);
        QVERIFY(w.tabs()->tabIcon(0).isNull());

        off.showFolderTabDots = true;
        w.setSettings(off);
        QVERIFY(!w.tabs()->tabIcon(0).isNull());
    }

    void scaleBenchmark1500SessionsAndIncrementalIndex()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        SessionStore store(dir.path());
        FolderColorStore colors = FolderColorStore::besides(store);
        QVERIFY(colors.setColor(QStringLiteral("Region2"), QStringLiteral("green")));

        constexpr int kRegions = 5;
        constexpr int kSites = 10;
        constexpr int kTiers = 3;
        constexpr int kPerLeaf = 10; // 5 * 10 * 3 * 10 = 1500 sessions
        for (int r = 0; r < kRegions; ++r) {
            for (int si = 0; si < kSites; ++si) {
                for (int t = 0; t < kTiers; ++t) {
                    const QString tierName = (t == 0) ? QStringLiteral("Core")
                                                      : (t == 1 ? QStringLiteral("Dist") : QStringLiteral("Edge"));
                    const QString folder = QStringLiteral("Region%1/Site%2/%3")
                                               .arg(r)
                                               .arg(si, 2, 10, QLatin1Char('0'))
                                               .arg(tierName);
                    for (int k = 0; k < kPerLeaf; ++k) {
                        const QString name = QStringLiteral("r%1-s%2-%3-%4")
                                                 .arg(r)
                                                 .arg(si, 2, 10, QLatin1Char('0'))
                                                 .arg(tierName.toLower())
                                                 .arg(k, 2, 10, QLatin1Char('0'));
                        SessionConfig s = makeSsh(name, name + QStringLiteral(".example.com"), folder,
                                                  {tierName.toLower(), QStringLiteral("region%1").arg(r)},
                                                  (k == 0 && t == 0 && si == 0));
                        QVERIFY(store.save(s));
                    }
                }
            }
        }

        QElapsedTimer timer;
        timer.start();
        SessionIndex idx(store);
        idx.reload();
        const qint64 loadMs = timer.elapsed();
        QCOMPARE(idx.count(), 1500);

        timer.restart();
        const auto hits = idx.search(QStringLiteral("Region2 Site05 Core"), {}, 50);
        const qint64 searchMs = timer.elapsed();
        // Subsequence fuzzy matching also admits looser hits further down, but the
        // 10 sessions in Region2/Site05/Core must rank first.
        QVERIFY(hits.size() >= 10);
        for (int i = 0; i < 10; ++i) {
            QVERIFY2(hits.at(i).name.startsWith(QStringLiteral("r2-s05-core-")), qPrintable(hits.at(i).name));
        }
        if (hits.size() > 10) {
            QVERIFY(hits.at(10).score < hits.at(9).score);
        }

        timer.restart();
        SessionTreeModel model;
        model.rebuild(idx, colors, {});
        const qint64 treeMs = timer.elapsed();

        SessionFilterProxyModel proxy;
        proxy.setSourceModel(&model);
        timer.restart();
        proxy.setFilterQuery(QStringLiteral("r2-s05-core"));
        const qint64 filterMs = timer.elapsed();
        QVERIFY(proxy.rowCount() > 0);

        qInfo("SCALE_BENCH_1500: loadAll=%lldms fuzzySearch=%lldms treeRebuild=%lldms proxyFilter=%lldms",
              static_cast<long long>(loadMs), static_cast<long long>(searchMs),
              static_cast<long long>(treeMs), static_cast<long long>(filterMs));

        // Incremental updates keep index coherent without reloading disk.
        SessionConfig extra = makeSsh(QStringLiteral("inc-node-01"), QStringLiteral("inc.example.com"),
                                      QStringLiteral("Region9/Lab"));
        idx.noteSaved(extra);
        QCOMPARE(idx.count(), 1501);
        QVERIFY(idx.allFolders().contains(QStringLiteral("Region9/Lab")));

        idx.noteRenamed(QStringLiteral("inc-node-01"), QStringLiteral("inc-node-02"));
        QVERIFY(!idx.contains(QStringLiteral("inc-node-01")));
        QVERIFY(idx.contains(QStringLiteral("inc-node-02")));

        idx.noteRemoved(QStringLiteral("inc-node-02"));
        QCOMPARE(idx.count(), 1500);
    }

    void fuzzyQuickConnectAndRecentsOrdering()
    {
        QTemporaryDir xdg;
        QVERIFY(xdg.isValid());
        EnvGuard env(QByteArrayLiteral("XDG_CONFIG_HOME"), xdg.path().toUtf8());

        SessionStore store;
        FolderColorStore colors = FolderColorStore::besides(store);
        QVERIFY(store.save(makeSsh(QStringLiteral("alpha-core"), QStringLiteral("10.1.0.1"),
                                   QStringLiteral("RegionA/Site01"), {QStringLiteral("bgp")})));
        QVERIFY(store.save(makeSsh(QStringLiteral("beta-edge"), QStringLiteral("10.2.0.1"),
                                   QStringLiteral("RegionB/Site02"), {QStringLiteral("wan")})));
        QVERIFY(store.save(makeSsh(QStringLiteral("gamma-core"), QStringLiteral("10.3.0.1"),
                                   QStringLiteral("RegionA/Site01"), {QStringLiteral("bgp")})));

        // Recents deduplicate and stay ordered most-recent-first.
        AppSettings::recordRecentSession(QStringLiteral("alpha-core"));
        AppSettings::recordRecentSession(QStringLiteral("beta-edge"));
        AppSettings::recordRecentSession(QStringLiteral("alpha-core"));
        QCOMPARE(AppSettings::recentSessions(),
                 (QStringList{QStringLiteral("alpha-core"), QStringLiteral("beta-edge")}));

        AppSettings::renameRecentSession(QStringLiteral("beta-edge"), QStringLiteral("beta-renamed"));
        QCOMPARE(AppSettings::recentSessions(),
                 (QStringList{QStringLiteral("alpha-core"), QStringLiteral("beta-renamed")}));
        AppSettings::removeRecentSession(QStringLiteral("beta-renamed"));
        QCOMPARE(AppSettings::recentSessions(), (QStringList{QStringLiteral("alpha-core")}));

        SessionIndex idx(store);
        idx.ensureLoaded();

        // Empty query puts recents first.
        const auto emptyHits = idx.search(QString(), {QStringLiteral("gamma-core")}, 10);
        QCOMPARE(emptyHits.first().name, QStringLiteral("gamma-core"));

        // Multi-token fuzzy query matches folder + tag + host.
        const auto tagHits = idx.search(QStringLiteral("RegionB wan"), {}, 10);
        QCOMPARE(tagHits.size(), 1);
        QCOMPARE(tagHits.first().name, QStringLiteral("beta-edge"));

        // QuickConnectDialog UI flow.
        QuickConnectDialog dlg(idx, colors, {QStringLiteral("gamma-core")});
        auto *filter = child<QLineEdit>(&dlg, "quickConnectFilter");
        auto *list = child<QListWidget>(&dlg, "quickConnectList");
        QCOMPARE(list->count(), 3);
        QCOMPARE(list->item(0)->data(Qt::UserRole).toString(), QStringLiteral("gamma-core"));

        filter->setText(QStringLiteral("RegionB wan"));
        QCOMPARE(list->count(), 1);
        QCOMPARE(list->item(0)->data(Qt::UserRole).toString(), QStringLiteral("beta-edge"));
        QTest::keyClick(filter, Qt::Key_Return);
        QCOMPARE(dlg.result(), int(QDialog::Accepted));
        QCOMPARE(dlg.chosen(), QStringLiteral("beta-edge"));
    }

    void virtualSectionsFilterExpandRestoreAndDragDrop()
    {
        QTemporaryDir xdg;
        QVERIFY(xdg.isValid());
        EnvGuard env(QByteArrayLiteral("XDG_CONFIG_HOME"), xdg.path().toUtf8());

        SessionStore store;
        FolderColorStore colors = FolderColorStore::besides(store);

        // Fresh/small setup: no folders, no favorites, no recents -> flat rows, no virtual sections.
        QVERIFY(store.save(makeSsh(QStringLiteral("root-1"), QStringLiteral("r1.example.com"))));
        SessionIndex idx(store);
        idx.reload();
        SessionTreeModel model;
        model.rebuild(idx, colors, {});
        QCOMPARE(model.rowCount(), 1);
        QCOMPARE(model.data(model.index(0, 0), SessionTreeModel::NodeKindRole).toInt(),
                 int(SessionTreeModel::NodeKind::Session));

        // Add nested folders, a favorite, and a recent -> virtual sections appear.
        QVERIFY(store.save(makeSsh(QStringLiteral("fav-rtr"), QStringLiteral("fav.example.com"),
                                   QStringLiteral("RegionA/Site01"), {}, true)));
        QVERIFY(store.save(makeSsh(QStringLiteral("other-sw"), QStringLiteral("sw.example.com"),
                                   QStringLiteral("RegionB/Site02"))));
        AppSettings::recordRecentSession(QStringLiteral("other-sw"));

        SessionDialog dlg(store, SessionConfig{});
        auto *tree = child<QTreeView>(&dlg, "sessionList");
        auto *filter = child<QLineEdit>(&dlg, "sessionFilter");

        // Collapse all, then expand only RegionA.
        child<QPushButton>(&dlg, "collapseAll")->click();
        auto *proxy = qobject_cast<SessionFilterProxyModel *>(tree->model());
        QVERIFY(proxy);
        QModelIndex regA;
        QModelIndex regB;
        for (int r = 0; r < proxy->rowCount(); ++r) {
            const QModelIndex ix = proxy->index(r, 0);
            if (ix.data(SessionTreeModel::FolderPathRole).toString() == QStringLiteral("RegionA")) {
                regA = ix;
            } else if (ix.data(SessionTreeModel::FolderPathRole).toString() == QStringLiteral("RegionB")) {
                regB = ix;
            }
        }
        QVERIFY(regA.isValid() && regB.isValid());
        tree->expand(regA);
        QVERIFY(tree->isExpanded(regA));
        QVERIFY(!tree->isExpanded(regB));

        // Typing a filter auto-expands matching RegionB.
        filter->setText(QStringLiteral("other-sw"));
        QVERIFY(proxy->rowCount() == 1);
        QVERIFY(tree->isExpanded(proxy->index(0, 0)));

        // Clearing filter restores the saved expand/collapse state (RegionA expanded, RegionB collapsed).
        filter->clear();
        QModelIndex regA2;
        QModelIndex regB2;
        for (int r = 0; r < proxy->rowCount(); ++r) {
            const QModelIndex ix = proxy->index(r, 0);
            if (ix.data(SessionTreeModel::FolderPathRole).toString() == QStringLiteral("RegionA")) {
                regA2 = ix;
            } else if (ix.data(SessionTreeModel::FolderPathRole).toString() == QStringLiteral("RegionB")) {
                regB2 = ix;
            }
        }
        QVERIFY(regA2.isValid() && regB2.isValid());
        QVERIFY(tree->isExpanded(regA2));
        QVERIFY(!tree->isExpanded(regB2));

        // Drag-and-drop: drag "root-1" onto RegionB folder via model MIME API.
        auto *srcModel = qobject_cast<SessionTreeModel *>(proxy->sourceModel());
        QVERIFY(srcModel);
        const QModelIndex srcRoot1 = srcModel->indexForSession(QStringLiteral("root-1"));
        const QModelIndex srcRegB = srcModel->indexForFolder(QStringLiteral("RegionB"));
        QVERIFY(srcRoot1.isValid() && srcRegB.isValid());
        std::unique_ptr<QMimeData> mime(srcModel->mimeData({srcRoot1}));
        QVERIFY(mime);
        QVERIFY(srcModel->dropMimeData(mime.get(), Qt::MoveAction, -1, -1, srcRegB));
        QCOMPARE(store.load(QStringLiteral("root-1"))->folder, QStringLiteral("RegionB"));
    }

    void bulkActionsAndFolderOpenGuard()
    {
        QTemporaryDir xdg;
        QVERIFY(xdg.isValid());
        EnvGuard env(QByteArrayLiteral("XDG_CONFIG_HOME"), xdg.path().toUtf8());

        SessionStore store;
        FolderColorStore colors = FolderColorStore::besides(store);
        QVERIFY(colors.setColor(QStringLiteral("Lab/Rack1"), QStringLiteral("amber")));

        for (int i = 0; i < 12; ++i) {
            QVERIFY(store.save(makeSsh(QStringLiteral("node-%1").arg(i, 2, 10, QLatin1Char('0')),
                                       QStringLiteral("node-%1.example.com").arg(i),
                                       QStringLiteral("Lab/Rack1"))));
        }
        SessionConfig local;
        local.name = QStringLiteral("local-console");
        local.type = SessionConfig::Type::LocalShell;
        local.folder = QStringLiteral("Lab/Rack1");
        QVERIFY(store.save(local));

        SessionDialog dlg(store, SessionConfig{});

        // Bulk edit: username, jump host, credential profile, and tags.
        SessionDialog::BulkEditSpec spec;
        spec.setUsername = true;
        spec.username = QStringLiteral("opsadmin");
        spec.setJumpHost = true;
        spec.jumpHost = QStringLiteral("bastion.example.com");
        spec.setCredentialProfile = true;
        spec.credentialProfile = QStringLiteral("prof-lab");
        spec.setTags = true;
        spec.tags = {QStringLiteral("rack1"), QStringLiteral("managed")};
        spec.appendTags = true;
        const int updated = dlg.applyBulkEdit(
            {QStringLiteral("node-00"), QStringLiteral("node-01"), QStringLiteral("local-console")}, spec);
        QCOMPARE(updated, 3);
        const auto n0 = store.load(QStringLiteral("node-00"));
        QCOMPARE(n0->user, QStringLiteral("opsadmin"));
        QCOMPARE(n0->jumpHost, QStringLiteral("bastion.example.com"));
        QCOMPARE(n0->credentialProfile, QStringLiteral("prof-lab"));
        QCOMPARE(n0->tags, (QStringList{QStringLiteral("rack1"), QStringLiteral("managed")}));
        // Non-SSH session gets tags, not SSH fields.
        const auto loc = store.load(QStringLiteral("local-console"));
        QCOMPARE(loc->tags, (QStringList{QStringLiteral("rack1"), QStringLiteral("managed")}));
        QVERIFY(loc->user.isEmpty());

        // Move selected sessions to another folder.
        QCOMPARE(dlg.moveSessionsToFolder({QStringLiteral("node-00")}, QStringLiteral("Archive/Old")), 1);
        QCOMPARE(store.load(QStringLiteral("node-00"))->folder, QStringLiteral("Archive/Old"));

        // Rename folder subtree migrates sessions and folder colors.
        QCOMPARE(dlg.renameFolderSubtree(QStringLiteral("Lab/Rack1"), QStringLiteral("Lab/Rack2")), 12);
        QCOMPARE(store.load(QStringLiteral("node-01"))->folder, QStringLiteral("Lab/Rack2"));
        QCOMPARE(colors.colorFor(QStringLiteral("Lab/Rack2")), QStringLiteral("amber"));
        QCOMPARE(colors.colorFor(QStringLiteral("Lab/Rack1")), QString());

        // Open folder with >10 sessions triggers confirmation guard.
        QTimer::singleShot(0, &dlg, []() {
            for (QWidget *w : QApplication::topLevelWidgets()) {
                if (auto *box = qobject_cast<QMessageBox *>(w)) {
                    if (box->objectName() == QLatin1String("confirmOpenFolder")) {
                        box->reject();
                        return;
                    }
                }
            }
        });
        QVERIFY(!dlg.openFolderAsTabs(QStringLiteral("Lab/Rack2")));
        QVERIFY(dlg.folderSessionsToOpen().isEmpty());

        QTimer::singleShot(0, &dlg, []() {
            for (QWidget *w : QApplication::topLevelWidgets()) {
                if (auto *box = qobject_cast<QMessageBox *>(w)) {
                    if (box->objectName() == QLatin1String("confirmOpenFolder")) {
                        if (auto *yes = box->findChild<QPushButton *>(QStringLiteral("confirmOpenFolderYes"))) {
                            yes->click();
                            return;
                        }
                    }
                }
            }
        });
        QVERIFY(dlg.openFolderAsTabs(QStringLiteral("Lab/Rack2")));
        QCOMPARE(dlg.folderSessionsToOpen().size(), 12);
    }

    void importExportV2AndV1BackwardsCompat()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        SessionStore store(dir.path());

        SessionConfig s = makeSsh(QStringLiteral("core-01"), QStringLiteral("core-01.example.com"),
                                  QStringLiteral("RegionA/Site01"), {QStringLiteral("prod"), QStringLiteral("core")},
                                  true);
        s.useStoredPassword = true;
        s.credentialProfile = QStringLiteral("prof-id-1");

        QMap<QString, QString> fcolors;
        fcolors.insert(QStringLiteral("RegionA"), QStringLiteral("blue"));
        fcolors.insert(QStringLiteral("RegionA/Site01"), QStringLiteral("teal"));

        const QByteArray json = sessionsToExportJson({s}, {}, fcolors);
        QVERIFY(json.contains(R"("formatVersion": 2)") || json.contains(R"("formatVersion":2)"));
        QVERIFY(json.contains(R"("folderColors")"));

        QString err;
        const auto doc = sessionsFromExportJson(json, &err);
        QVERIFY2(doc, qPrintable(err));
        QCOMPARE(doc->formatVersion, 2);
        QCOMPARE(doc->sessions.size(), 1);
        QCOMPARE(doc->sessions.first().folder, QStringLiteral("RegionA/Site01"));
        QCOMPARE(doc->sessions.first().tags, (QStringList{QStringLiteral("prod"), QStringLiteral("core")}));
        QVERIFY(doc->sessions.first().favorite);
        QCOMPARE(doc->folderColors, fcolors);

        // Import scrubs untrusted credential bindings while preserving folder/tags/favorite.
        const SessionImportResult res = importSessionsFromJson(store, json, SessionImportConflict::Overwrite, &err,
                                                               ImportApproval::Approved);
        QCOMPARE(res.imported, 1);
        const auto imported = store.load(QStringLiteral("core-01"));
        QVERIFY(imported);
        QCOMPARE(imported->folder, QStringLiteral("RegionA/Site01"));
        QCOMPARE(imported->tags, (QStringList{QStringLiteral("prod"), QStringLiteral("core")}));
        QVERIFY(imported->favorite);
        QVERIFY(!imported->useStoredPassword);
        QVERIFY(imported->credentialProfile.isEmpty());

        // Backwards compatibility: formatVersion 1 JSON without folder/tags/favorite/folderColors imports cleanly.
        const QByteArray v1 = QByteArrayLiteral(
            R"({"format":"zterminal-sessions","formatVersion":1,"sessions":[{"name":"v1-host","type":"ssh","host":"v1.example.com","port":22}]})");
        const auto v1doc = sessionsFromExportJson(v1, &err);
        QVERIFY2(v1doc, qPrintable(err));
        QCOMPARE(v1doc->formatVersion, 1);
        QCOMPARE(v1doc->sessions.size(), 1);
        QCOMPARE(v1doc->sessions.first().name, QStringLiteral("v1-host"));
        QVERIFY(v1doc->sessions.first().folder.isEmpty());
        QVERIFY(v1doc->sessions.first().tags.isEmpty());
        QVERIFY(!v1doc->sessions.first().favorite);
        QVERIFY(v1doc->folderColors.isEmpty());
    }

    // ---- 1.14.0: folder management, drag-and-drop, folder picker ----

    void explicitEmptyFoldersPersistAndShow()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        SessionStore store(dir.filePath(QStringLiteral("sessions")));
        FolderColorStore colors = FolderColorStore::besides(store);
        QVERIFY(colors.setColor(QStringLiteral("Lab"), QStringLiteral("blue")));
        QVERIFY(colors.addExplicitFolder(QStringLiteral(" /Empty//One/ ")));
        QVERIFY(colors.addExplicitFolder(QStringLiteral("Region/Sub")));
        // Colors and explicit folders share folders.ini without clobbering each other.
        QVERIFY(colors.setColor(QStringLiteral("Empty"), QStringLiteral("teal")));
        QCOMPARE(colors.explicitFolders(), (QStringList{QStringLiteral("Empty/One"), QStringLiteral("Region/Sub")}));
        QCOMPARE(colors.colorFor(QStringLiteral("Lab")), QStringLiteral("blue"));
        QCOMPARE(colors.colorFor(QStringLiteral("Empty")), QStringLiteral("teal"));

        // Reload from disk (as after an app restart).
        FolderColorStore again = FolderColorStore::besides(store);
        QCOMPARE(again.explicitFolders(), (QStringList{QStringLiteral("Empty/One"), QStringLiteral("Region/Sub")}));

        SessionDialog dlg(store, SessionConfig{});
        QVERIFY(dlg.knownFolders().contains(QStringLiteral("Empty/One")));
        QVERIFY(dlg.knownFolders().contains(QStringLiteral("Empty")));
        QVERIFY(dlg.knownFolders().contains(QStringLiteral("Region")));
        QVERIFY(dlg.selectFolder(QStringLiteral("Empty/One")));
        QCOMPARE(dlg.currentFolderPath(), QStringLiteral("Empty/One"));
        QVERIFY(dlg.selectFolder(QStringLiteral("Region/Sub")));
        QVERIFY(dlg.folderChoices().contains(QStringLiteral("Region/Sub")));
    }

    void createFolderValidation()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        SessionStore store(dir.filePath(QStringLiteral("sessions")));
        QVERIFY(store.save(makeSsh(QStringLiteral("a"), QStringLiteral("a.example.com"), QStringLiteral("Lab"))));
        SessionDialog dlg(store, SessionConfig{});
        QString err;
        QCOMPARE(dlg.createFolder(QStringLiteral("   "), {}, &err), QString());
        QVERIFY(!err.isEmpty());
        QCOMPARE(dlg.createFolder(QStringLiteral("../"), {}, &err), QString());
        QCOMPARE(dlg.createFolder(QStringLiteral("favorites"), {}, &err), QString());
        QVERIFY(err.contains(QStringLiteral("reserved")));
        QCOMPARE(dlg.createFolder(QStringLiteral("Recents/Old"), {}, &err), QString());
        QCOMPARE(dlg.createFolder(QStringLiteral("Lab"), {}, &err), QString());
        QVERIFY(err.contains(QStringLiteral("already exists")));
        QCOMPARE(dlg.createFolder(QStringLiteral(" Rack 2 "), QStringLiteral("Lab"), &err),
                 QStringLiteral("Lab/Rack 2"));
        QCOMPARE(dlg.createFolder(QStringLiteral("Other/Deep"), QStringLiteral("Lab"), &err),
                 QStringLiteral("Other/Deep"));
        QCOMPARE(dlg.currentFolderPath(), QStringLiteral("Other/Deep"));
        QVERIFY(dlg.folderChoices().contains(QStringLiteral("Lab/Rack 2")));
        QVERIFY(FolderColorStore::besides(store).explicitFolders().contains(QStringLiteral("Lab/Rack 2")));
        QVERIFY(store.names() == (QStringList{QStringLiteral("a")}));
    }

    void renameFolderUpdatesExplicitAndForm()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        SessionStore store(dir.filePath(QStringLiteral("sessions")));
        QVERIFY(store.save(makeSsh(QStringLiteral("n1"), QStringLiteral("n1.example.com"), QStringLiteral("Old/Sub"))));
        QVERIFY(store.save(makeSsh(QStringLiteral("n2"), QStringLiteral("n2.example.com"), QStringLiteral("Old"))));
        FolderColorStore colors = FolderColorStore::besides(store);
        QVERIFY(colors.addExplicitFolder(QStringLiteral("Old/Empty")));

        SessionConfig loaded = *store.load(QStringLiteral("n1"));
        SessionDialog dlg(store, loaded);
        auto *folder = child<QComboBox>(&dlg, "sessionFolder");
        QCOMPARE(folder->currentText(), QStringLiteral("Old/Sub"));
        dlg.renameFolderSubtree(QStringLiteral("Old"), QStringLiteral("New"));
        QCOMPARE(store.load(QStringLiteral("n1"))->folder, QStringLiteral("New/Sub"));
        QCOMPARE(store.load(QStringLiteral("n2"))->folder, QStringLiteral("New"));
        QCOMPARE(colors.explicitFolders(), (QStringList{QStringLiteral("New/Empty")}));
        QCOMPARE(folder->currentText(), QStringLiteral("New/Sub"));
        QVERIFY(!dlg.folderChoices().contains(QStringLiteral("Old")));
        QVERIFY(dlg.folderChoices().contains(QStringLiteral("New/Empty")));
        QVERIFY(dlg.selectFolder(QStringLiteral("New/Empty")));
    }

    void deleteFolderMovesSessionsToTopLevel()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        SessionStore store(dir.filePath(QStringLiteral("sessions")));
        QVERIFY(store.save(makeSsh(QStringLiteral("d1"), QStringLiteral("d1.example.com"), QStringLiteral("Del"))));
        QVERIFY(store.save(makeSsh(QStringLiteral("d2"), QStringLiteral("d2.example.com"), QStringLiteral("Del/Sub"))));
        QVERIFY(store.save(makeSsh(QStringLiteral("keep"), QStringLiteral("k.example.com"), QStringLiteral("Other"))));
        FolderColorStore colors = FolderColorStore::besides(store);
        QVERIFY(colors.addExplicitFolder(QStringLiteral("Del/Empty")));
        QVERIFY(colors.addExplicitFolder(QStringLiteral("Lonely")));
        QVERIFY(colors.setColor(QStringLiteral("Del"), QStringLiteral("rose")));

        SessionDialog dlg(store, *store.load(QStringLiteral("d2")));
        auto *folder = child<QComboBox>(&dlg, "sessionFolder");

        // Cancelling the confirmation changes nothing.
        QString seenText;
        QTimer::singleShot(0, &dlg, [&seenText]() {
            for (QWidget *w : QApplication::topLevelWidgets()) {
                if (auto *box = qobject_cast<QMessageBox *>(w)) {
                    if (box->objectName() == QLatin1String("confirmDeleteFolder")) {
                        seenText = box->text() + QLatin1Char('\n') + box->informativeText();
                        box->reject();
                        return;
                    }
                }
            }
        });
        QVERIFY(!dlg.deleteFolder(QStringLiteral("Del")));
        QVERIFY2(seenText.contains(QStringLiteral("Its 2 sessions will be moved to the top level (ungrouped)")),
                 qPrintable(seenText));
        QCOMPARE(store.load(QStringLiteral("d1"))->folder, QStringLiteral("Del"));

        QTimer::singleShot(0, &dlg, []() {
            for (QWidget *w : QApplication::topLevelWidgets()) {
                if (auto *box = qobject_cast<QMessageBox *>(w)) {
                    if (box->objectName() == QLatin1String("confirmDeleteFolder")) {
                        if (auto *yes = box->findChild<QPushButton *>(QStringLiteral("confirmDeleteFolderYes"))) {
                            yes->click();
                            return;
                        }
                    }
                }
            }
        });
        QVERIFY(dlg.deleteFolder(QStringLiteral("Del")));
        // Sessions survive, ungrouped.
        QCOMPARE(store.names().size(), 3);
        QVERIFY(store.load(QStringLiteral("d1"))->folder.isEmpty());
        QVERIFY(store.load(QStringLiteral("d2"))->folder.isEmpty());
        QCOMPARE(store.load(QStringLiteral("keep"))->folder, QStringLiteral("Other"));
        QCOMPARE(folder->currentText(), QString());
        QVERIFY(!dlg.selectFolder(QStringLiteral("Del")));
        QVERIFY(!dlg.selectFolder(QStringLiteral("Del/Sub")));
        QVERIFY(!dlg.selectFolder(QStringLiteral("Del/Empty")));
        QVERIFY(!dlg.folderChoices().contains(QStringLiteral("Del")));
        QCOMPARE(colors.colorFor(QStringLiteral("Del")), QString());

        // Singular wording.
        QVERIFY(dlg.moveSessionsToFolder({QStringLiteral("keep")}, QStringLiteral("Single")) == 1);
        QTimer::singleShot(0, &dlg, [&seenText]() {
            for (QWidget *w : QApplication::topLevelWidgets()) {
                if (auto *box = qobject_cast<QMessageBox *>(w)) {
                    if (box->objectName() == QLatin1String("confirmDeleteFolder")) {
                        seenText = box->informativeText();
                        box->reject();
                        return;
                    }
                }
            }
        });
        QVERIFY(!dlg.deleteFolder(QStringLiteral("Single")));
        QVERIFY2(seenText.contains(QStringLiteral("Its 1 session will be")), qPrintable(seenText));

        // An empty folder is deleted right away, without a confirmation.
        QVERIFY(dlg.deleteFolder(QStringLiteral("Lonely")));
        QVERIFY(!dlg.selectFolder(QStringLiteral("Lonely")));
        QVERIFY(!colors.explicitFolders().contains(QStringLiteral("Lonely")));
    }

    void dragAndDropFoldersAndVirtualGroups()
    {
        QTemporaryDir xdg;
        QVERIFY(xdg.isValid());
        EnvGuard env(QByteArrayLiteral("XDG_CONFIG_HOME"), xdg.path().toUtf8());
        SessionStore store;
        QVERIFY(store.save(makeSsh(QStringLiteral("root-a"), QStringLiteral("a.example.com"))));
        QVERIFY(store.save(makeSsh(QStringLiteral("in-f"), QStringLiteral("f.example.com"), QStringLiteral("FolderF"))));
        QVERIFY(store.save(makeSsh(QStringLiteral("fav"), QStringLiteral("v.example.com"), QStringLiteral("FolderF"), {},
                                   true)));
        AppSettings::recordRecentSession(QStringLiteral("in-f"));

        SessionConfig loaded = *store.load(QStringLiteral("root-a"));
        SessionDialog dlg(store, loaded);
        auto *folder = child<QComboBox>(&dlg, "sessionFolder");
        auto *tree = child<QTreeView>(&dlg, "sessionList");
        auto *proxy = qobject_cast<SessionFilterProxyModel *>(tree->model());
        QVERIFY(proxy);
        auto *model = qobject_cast<SessionTreeModel *>(proxy->sourceModel());
        QVERIFY(model);

        auto drop = [&](const QString &session, const QModelIndex &target) {
            std::unique_ptr<QMimeData> mime(model->mimeData({model->indexForSession(session)}));
            return mime && model->dropMimeData(mime.get(), Qt::MoveAction, -1, -1, target);
        };

        // Into a folder.
        QVERIFY(drop(QStringLiteral("root-a"), model->indexForFolder(QStringLiteral("FolderF"))));
        QCOMPARE(store.load(QStringLiteral("root-a"))->folder, QStringLiteral("FolderF"));
        QCOMPARE(folder->currentText(), QStringLiteral("FolderF"));

        // Onto another session inside the folder: same folder (no change).
        QVERIFY(drop(QStringLiteral("root-a"), model->indexForSession(QStringLiteral("in-f"))));
        QCOMPARE(store.load(QStringLiteral("root-a"))->folder, QStringLiteral("FolderF"));

        // Out to the root (empty viewport area).
        QVERIFY(drop(QStringLiteral("root-a"), QModelIndex()));
        QVERIFY(store.load(QStringLiteral("root-a"))->folder.isEmpty());
        QCOMPARE(folder->currentText(), QString());

        // Onto a top-level ungrouped session: ungrouped.
        QVERIFY(drop(QStringLiteral("in-f"), model->indexForFolder(QStringLiteral("FolderF"))));
        QVERIFY(drop(QStringLiteral("in-f"), model->indexForSession(QStringLiteral("root-a"))));
        QVERIFY(store.load(QStringLiteral("in-f"))->folder.isEmpty());

        // Virtual groups reject drops and never become folders.
        QModelIndex favGroup;
        QModelIndex recGroup;
        QModelIndex favChild;
        for (int r = 0; r < model->rowCount(); ++r) {
            const QModelIndex ix = model->index(r, 0);
            const auto kind = static_cast<SessionTreeModel::NodeKind>(ix.data(SessionTreeModel::NodeKindRole).toInt());
            if (kind == SessionTreeModel::NodeKind::VirtualFavorites) {
                favGroup = ix;
                favChild = model->index(0, 0, ix);
            } else if (kind == SessionTreeModel::NodeKind::VirtualRecents) {
                recGroup = ix;
            }
        }
        QVERIFY(favGroup.isValid());
        QVERIFY(recGroup.isValid());
        QVERIFY(favChild.isValid());
        QVERIFY(!(favGroup.flags() & Qt::ItemIsDropEnabled));
        QVERIFY(!(recGroup.flags() & Qt::ItemIsDropEnabled));
        QVERIFY(!(favGroup.flags() & Qt::ItemIsDragEnabled));
        QVERIFY(!drop(QStringLiteral("root-a"), favGroup));
        QVERIFY(!drop(QStringLiteral("root-a"), recGroup));
        QVERIFY(!drop(QStringLiteral("root-a"), favChild));
        QVERIFY(store.load(QStringLiteral("root-a"))->folder.isEmpty());
        QVERIFY(!store.load(QStringLiteral("root-a"))->favorite);
        QVERIFY(!dlg.knownFolders().contains(QStringLiteral("Favorites")));
        QVERIFY(!dlg.knownFolders().contains(QStringLiteral("Recents")));

        // Folders and virtual groups cannot be dragged.
        const QModelIndex f = model->indexForFolder(QStringLiteral("FolderF"));
        QVERIFY(!(f.flags() & Qt::ItemIsDragEnabled));
        QVERIFY(model->mimeData({f}) == nullptr);
        QVERIFY(model->mimeData({favGroup}) == nullptr);

        // Dropping into an explicit empty folder works and the folder stays listed.
        QVERIFY(dlg.createFolder(QStringLiteral("EmptyTarget")).startsWith(QStringLiteral("EmptyTarget")));
        QVERIFY(drop(QStringLiteral("root-a"), model->indexForFolder(QStringLiteral("EmptyTarget"))));
        QCOMPARE(store.load(QStringLiteral("root-a"))->folder, QStringLiteral("EmptyTarget"));
        QCOMPARE(folder->currentText(), QStringLiteral("EmptyTarget"));
    }

    void folderComboBoxIsEditableAndSyncs()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        SessionStore store(dir.filePath(QStringLiteral("sessions")));
        QVERIFY(store.save(makeSsh(QStringLiteral("c1"), QStringLiteral("c1.example.com"), QStringLiteral("Beta"))));
        QVERIFY(store.save(makeSsh(QStringLiteral("c2"), QStringLiteral("c2.example.com"), QStringLiteral("Alpha/Sub"))));
        SessionDialog dlg(store, SessionConfig{});
        auto *folder = child<QComboBox>(&dlg, "sessionFolder");
        QVERIFY(folder);
        QVERIFY(folder->isEditable());
        QCOMPARE(folder->lineEdit()->placeholderText(), QStringLiteral("Optional, e.g. RegionA/Site01"));
        QCOMPARE(dlg.folderChoices(),
                 (QStringList{QStringLiteral("Alpha"), QStringLiteral("Alpha/Sub"), QStringLiteral("Beta")}));

        // Pick from the dropdown.
        folder->setCurrentIndex(folder->findText(QStringLiteral("Beta")));
        QCOMPARE(dlg.config().folder, QStringLiteral("Beta"));
        // Type a new folder and save: it appears in the tree and the combo.
        folder->setCurrentText(QStringLiteral(" Typed/New "));
        child<QLineEdit>(&dlg, "name")->setText(QStringLiteral("c3"));
        QVERIFY(dlg.saveCurrent());
        QCOMPARE(store.load(QStringLiteral("c3"))->folder, QStringLiteral("Typed/New"));
        QVERIFY(dlg.selectFolder(QStringLiteral("Typed/New")));
        QVERIFY(dlg.folderChoices().contains(QStringLiteral("Typed")));

        // Loading a session shows its folder.
        QVERIFY(dlg.selectSession(QStringLiteral("c2")));
        QVERIFY(dlg.loadSelected());
        QCOMPARE(folder->currentText(), QStringLiteral("Alpha/Sub"));

        // Drag/move updates the field of the loaded session.
        dlg.moveSessionsToFolder({QStringLiteral("c2")}, QStringLiteral("Beta"));
        QCOMPARE(folder->currentText(), QStringLiteral("Beta"));
        QVERIFY(!dlg.folderChoices().contains(QStringLiteral("Alpha/Sub")));
    }

    void fontSizeBoxFitsDefaultText()
    {
        SessionDialog dlg(SessionStore(QDir::temp().filePath(QStringLiteral("zt-font-size-test"))), SessionConfig{});
        auto *size = child<QSpinBox>(&dlg, "fontSize");
        auto *font = child<QFontComboBox>(&dlg, "fontFamily");
        QCOMPARE(size->specialValueText(), QStringLiteral("Default"));
        const int textWidth = size->fontMetrics().horizontalAdvance(QStringLiteral("Default"));
        QStyleOptionSpinBox opt;
        opt.initFrom(size);
        opt.frame = size->hasFrame();
        opt.buttonSymbols = size->buttonSymbols();
        const int chrome = size->style()->sizeFromContents(QStyle::CT_SpinBox, &opt, QSize(0, size->fontMetrics().height()), size)
                               .width();
        QVERIFY2(size->minimumWidth() >= textWidth + chrome,
                 qPrintable(QStringLiteral("minimumWidth %1 < text %2 + chrome %3")
                                .arg(size->minimumWidth()).arg(textWidth).arg(chrome)));
        QCOMPARE(font->sizeAdjustPolicy(), QComboBox::AdjustToMinimumContentsLengthWithIcon);
        QCOMPARE(font->sizePolicy().horizontalPolicy(), QSizePolicy::Expanding);

        // Laid out at the dialog's minimum size, the edit field still fits "Default".
        dlg.resize(dlg.minimumSizeHint());
        dlg.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dlg));
        QStyleOptionSpinBox so;
        so.initFrom(size);
        so.frame = size->hasFrame();
        so.buttonSymbols = size->buttonSymbols();
        so.rect = size->rect();
        const QRect edit = size->style()->subControlRect(QStyle::CC_SpinBox, &so, QStyle::SC_SpinBoxEditField, size);
        QVERIFY2(edit.width() >= textWidth, qPrintable(QStringLiteral("edit field %1 < text %2").arg(edit.width()).arg(textWidth)));
    }
};

QTEST_MAIN(TstSessionOrg)
#include "tst_sessionorg.moc"
