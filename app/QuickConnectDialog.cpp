#include "QuickConnectDialog.hpp"

#include "AppSettings.hpp"

#include <QEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QSet>
#include <QVBoxLayout>

namespace zterminal {

QuickConnectDialog::QuickConnectDialog(const SessionIndex &index, const FolderColorStore &colors,
                                       const QStringList &recents, QWidget *parent)
    : QDialog(parent)
    , m_index(index)
    , m_colors(colors)
    , m_recents(recents)
{
    setObjectName(QStringLiteral("quickConnectDialog"));
    setWindowTitle(QStringLiteral("Quick Connect"));

    m_filter = new QLineEdit;
    m_filter->setObjectName(QStringLiteral("quickConnectFilter"));
    m_filter->setPlaceholderText(QStringLiteral("Type name, host, folder, or tag…"));
    m_filter->setClearButtonEnabled(true);

    m_list = new QListWidget;
    m_list->setObjectName(QStringLiteral("quickConnectList"));
    m_list->setFocusPolicy(Qt::NoFocus); // filter box keeps keyboard focus
    m_list->setUniformItemSizes(true);

    m_status = new QLabel;
    m_status->setObjectName(QStringLiteral("quickConnectStatus"));
    m_status->setStyleSheet(QStringLiteral("color: gray;"));

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_filter);
    layout->addWidget(m_list, 1);
    layout->addWidget(m_status);

    m_filter->installEventFilter(this);
    connect(m_filter, &QLineEdit::textChanged, this, &QuickConnectDialog::applyFilter);
    connect(m_filter, &QLineEdit::returnPressed, this, &QuickConnectDialog::choose);
    connect(m_list, &QListWidget::itemActivated, this, &QuickConnectDialog::choose);
    connect(m_list, &QListWidget::itemDoubleClicked, this, &QuickConnectDialog::choose);

    applyFilter({});
    resize(520, 360);
    m_filter->setFocus();
}

QStringList QuickConnectDialog::visibleSessions() const
{
    QStringList out;
    out.reserve(m_list->count());
    for (int i = 0; i < m_list->count(); ++i) {
        out << m_list->item(i)->data(Qt::UserRole).toString();
    }
    return out;
}

void QuickConnectDialog::applyFilter(const QString &text)
{
    m_list->clear();
    const QList<SessionMatch> allMatches = m_index.search(text, m_recents);
    const QSet<QString> recentSet(m_recents.constBegin(), m_recents.constEnd());
    const qsizetype shown = std::min<qsizetype>(allMatches.size(), kMaxVisible);
    const QMap<QString, QString> colorMap = m_colors.allColors();

    auto effectiveColor = [&colorMap](QString path) -> QString {
        while (!path.isEmpty()) {
            const auto it = colorMap.constFind(path);
            if (it != colorMap.constEnd() && !it.value().isEmpty()) {
                return it.value();
            }
            const qsizetype slash = path.lastIndexOf(QLatin1Char('/'));
            if (slash < 0) {
                break;
            }
            path = path.left(slash);
        }
        return {};
    };

    for (qsizetype i = 0; i < shown; ++i) {
        const auto cfg = m_index.get(allMatches.at(i).name);
        if (!cfg) {
            continue;
        }
        QString label = cfg->name;
        if (!cfg->folder.isEmpty()) {
            label += QStringLiteral("  —  ") + cfg->folder;
        }
        if (cfg->type == SessionConfig::Type::Ssh && !cfg->host.isEmpty()) {
            label += QStringLiteral("  (") + effectiveSshTarget(*cfg).toString() + QLatin1Char(')');
        } else if (cfg->type == SessionConfig::Type::Serial && !cfg->serialDevice.isEmpty()) {
            label += QStringLiteral("  (") + cfg->serialDevice + QLatin1Char(')');
        }
        if (recentSet.contains(cfg->name) && text.trimmed().isEmpty()) {
            label += QStringLiteral("  [recent]");
        } else if (cfg->favorite) {
            label += QStringLiteral("  ★");
        }
        auto *item = new QListWidgetItem(label, m_list);
        item->setData(Qt::UserRole, cfg->name);
        const QString cid = effectiveColor(cfg->folder);
        if (!cid.isEmpty()) {
            item->setIcon(AppSettings::folderColorDotIcon(cid, 10));
        }
    }

    if (m_list->count() > 0) {
        m_list->setCurrentRow(0);
    }

    if (allMatches.isEmpty()) {
        m_status->setText(m_index.count() == 0
                              ? QStringLiteral("No saved sessions yet")
                              : QStringLiteral("No sessions match \"%1\"").arg(text.trimmed()));
    } else if (allMatches.size() > shown) {
        m_status->setText(QStringLiteral("Showing top %1 of %2 matching sessions (Enter to connect)")
                              .arg(shown)
                              .arg(allMatches.size()));
    } else {
        m_status->setText(QStringLiteral("%1 session(s) — Enter to connect, Esc to cancel").arg(allMatches.size()));
    }
}

void QuickConnectDialog::choose()
{
    if (const QListWidgetItem *it = m_list->currentItem()) {
        m_chosen = it->data(Qt::UserRole).toString();
        accept();
    }
}

bool QuickConnectDialog::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_filter && event->type() == QEvent::KeyPress) {
        const auto *ke = static_cast<const QKeyEvent *>(event);
        const int count = m_list->count();
        if (count > 0) {
            int row = m_list->currentRow();
            if (ke->key() == Qt::Key_Down) {
                m_list->setCurrentRow(std::min(count - 1, row + 1));
                return true;
            }
            if (ke->key() == Qt::Key_Up) {
                m_list->setCurrentRow(std::max(0, row - 1));
                return true;
            }
            if (ke->key() == Qt::Key_PageDown) {
                m_list->setCurrentRow(std::min(count - 1, row + 10));
                return true;
            }
            if (ke->key() == Qt::Key_PageUp) {
                m_list->setCurrentRow(std::max(0, row - 10));
                return true;
            }
        }
    }
    return QDialog::eventFilter(watched, event);
}

} // namespace zterminal
