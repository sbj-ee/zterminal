#pragma once

#include "FolderColor.hpp"
#include "SessionIndex.hpp"

#include <QDialog>
#include <QString>
#include <QStringList>

class QLabel;
class QLineEdit;
class QListWidget;

namespace zterminal {

// Ctrl+Shift+K: keyboard-first fuzzy Quick Connect palette.
// Searches across folder path, session name, host, and tags using the cached
// SessionIndex. Prioritizes recent sessions when empty or tied.
class QuickConnectDialog : public QDialog
{
    Q_OBJECT
public:
    explicit QuickConnectDialog(const SessionIndex &index, const FolderColorStore &colors,
                                const QStringList &recents, QWidget *parent = nullptr);

    // The chosen session name; empty if cancelled.
    QString chosen() const { return m_chosen; }
    // Session names currently shown (top matches after filtering).
    QStringList visibleSessions() const;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void applyFilter(const QString &text);
    void choose();

    static constexpr qsizetype kMaxVisible = 100;

    const SessionIndex &m_index;
    FolderColorStore m_colors;
    QStringList m_recents;
    QLineEdit *m_filter = nullptr;
    QListWidget *m_list = nullptr;
    QLabel *m_status = nullptr;
    QString m_chosen;
};

} // namespace zterminal
