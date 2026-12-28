#pragma once

#include <functional>

#include "MouseSettings.hpp"
#include "Selection.hpp"
#include "Terminal.hpp"
#include "TerminalSearch.hpp"

#include <vector>

#include <QAbstractScrollArea>
#include <QElapsedTimer>
#include <QFont>
#include <QPoint>
#include <QSet>
#include <QTimer>

namespace zterminal {

class Terminal;

// Renders a Terminal (QPainter on a cell grid) and turns keyboard/mouse input
// into terminal input, selection and clipboard actions (docs/PLAN.md §4.6):
//   - left-drag selects; release copies to PRIMARY (when supported) and CLIPBOARD
//   - double-click selects a word, triple-click a line
//   - right-click pastes CLIPBOARD; Ctrl+right-click requests the context menu
//   - middle-click: paste PRIMARY (default) / paste CLIPBOARD / off
//   - when the program grabbed the mouse, events go to it unless Shift is held
class TerminalView : public QAbstractScrollArea
{
    Q_OBJECT
public:
    explicit TerminalView(Terminal *term, QWidget *parent = nullptr);

    void setTerminalFont(const QFont &font);
    QFont terminalFont() const { return m_font; }
    void setMouseSettings(const MouseSettings &s) { m_mouse = s; }
    const MouseSettings &mouseSettings() const { return m_mouse; }
    // Copy: trim trailing whitespace on every copied line (Preferences, default on).
    void setTrimCopiedWhitespace(bool on) { m_trimCopy = on; }
    // Called with the clipboard text before every paste; returning false drops it
    // (MainWindow's multi-line paste confirmation).
    void setPasteGuard(std::function<bool(const QString &)> guard) { m_pasteGuard = std::move(guard); }
    // Key combinations reserved for app shortcuts; all other keys go to the session.
    void setAppShortcuts(const QSet<int> &combined) { m_appShortcuts = combined; }

    QSize cellSize() const { return {m_cellW, m_cellH}; }
    int gridRows() const { return m_gridRows; }
    int gridCols() const { return m_gridCols; }
    // Terminal size that fits a viewport of the given pixel size.
    QSize gridForPixels(const QSize &px) const;
    // A view that has never been shown (a tab opened in the background) keeps
    // Qt's 100x30 default, i.e. a 1x9 terminal, so a session started in it
    // would get a 1x9 PTY. This sizes it as if it were shown at `outer`
    // (the current tab's size). No-op once the view is visible.
    void presize(const QSize &outer);
    QSize sizeHint() const override;

    const Selection &selection() const { return m_selection; }
    QString selectedText() const;
    int scrollOffset() const { return m_scrollOffset; } // lines above the live screen
    int firstVisibleLine() const;
    // Find highlights (docs/PLAN.md §4.17): every match painted in the match
    // colour, `current` (index into matches, -1 = none) in the current-match colour.
    void setFindMatches(std::vector<FindMatch> matches, int current);
    void clearFindMatches();
    void setCurrentFindMatch(int current);
    const std::vector<FindMatch> &findMatches() const { return m_findMatches; }
    int currentFindMatch() const { return m_findCurrent; }
    // Scroll so the absolute line is visible (centred when it was off-screen).
    void scrollToLine(int absLine);
    static constexpr QRgb kFindMatchBackground = 0xfff0c040;
    static constexpr QRgb kFindCurrentBackground = 0xffff7a00;
    static constexpr QRgb kFindForeground = 0xff000000;
    // Cursor blink (Terminal::cursorBlink(), default on): runs only while the
    // view has focus; the cursor stays solid for a full phase after typing or
    // moving. Half-period from the platform's cursor flash time (0 = no blink).
    bool cursorBlinking() const { return m_blinkTimer.isActive(); }
    bool cursorBlinkPhaseOn() const { return m_blinkOn; }
    int cursorBlinkInterval() const { return m_blinkTimer.interval(); }
    // Input method (CJK, dead keys, emoji pickers): the composition in
    // progress, drawn underlined at the cursor; committed text goes to the
    // session like typed text. The candidate window follows the cursor cell
    // (Qt::ImCursorRectangle).
    QString preeditText() const { return m_preedit; }
    QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;

public slots:
    void copySelection();   // Edit > Copy: PRIMARY (if supported) + CLIPBOARD
    void pasteClipboard();
    void pastePrimary();
    void selectAll();
    void clearSelection();
    void scrollToBottom();

signals:
    // A paste over PasteInfo::kMaxPasteChars was refused (nothing sent).
    void pasteRefused(qsizetype chars);
    void gridSizeChanged(int rows, int cols);
    void contextMenuRequested(const QPoint &globalPos);

protected:
    bool event(QEvent *e) override;
    void paintEvent(QPaintEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void inputMethodEvent(QInputMethodEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void focusInEvent(QFocusEvent *e) override;
    void focusOutEvent(QFocusEvent *e) override;
    bool focusNextPrevChild(bool next) override;
    void scrollContentsBy(int dx, int dy) override;

private:
    void updateMetrics();
    void updateGrid();
    void updateScrollBar();
    void onScrolledIntoHistory(int count, int dropped);
    CellPos cellAt(const QPoint &pos, bool roundToBoundary) const;
    bool forwardsMouse(const QMouseEvent *e) const;
    void pasteText(const QString &text);
    void copyToClipboards(bool toClipboard);
    void copyOnSelect(); // after a mouse selection: PRIMARY, + CLIPBOARD if configured
    void scrollBy(int lines);
    bool isCurrentFindSegment(int i) const;
    QRect cursorRect() const; // viewport pixels of the cursor cell (empty if off-screen)
    void updateBlink();       // start/stop the blink timer for focus and terminal state
    void restartBlink();      // cursor solid now, next toggle a full phase later
    QRect cursorCellRect() const; // viewport pixels of the cursor's single cell (empty if off-screen)
    void sendText(const QString &text, bool alt);
    // Painting helpers. Style index: bold | italic << 1.
    const QFont &fontFor(int style) const;
    void updateRunBatching();
    bool asciiRunMatchesCells(int style) const;

    Terminal *m_term;
    QFont m_font;
    QFont m_fontBold;
    QFont m_fontItalic;
    QFont m_fontBoldItalic;
    // Per style: contiguous printable-ASCII runs may be drawn with one
    // drawText() (checked once per font change). See updateRunBatching().
    bool m_batchAscii[4] = {false, false, false, false};
    // Row scratch buffer, kept across rows and paints so cell text reuses its
    // allocations.
    std::vector<Cell> m_rowBuf;
    Cell m_probe;
    // Per painted cell of the current row, after selection/find/cursor colours.
    struct PaintedCell {
        int col = 0;
        QRgb fg = 0;
        QRgb bg = 0;
        bool fillBg = false;
    };
    std::vector<PaintedCell> m_paintedBuf;
    int m_cellW = 8;
    int m_cellH = 16;
    int m_ascent = 12;
    int m_gridRows = 24;
    int m_gridCols = 80;
    int m_scrollOffset = 0;
    double m_wheelLines = 0; // wheel/trackpad movement not yet scrolled (lines; + = up)
    static constexpr int kMargin = 2;

    MouseSettings m_mouse;
    Selection m_selection;
    bool m_selecting = false;
    int m_clickCount = 0;
    QElapsedTimer m_lastClick;
    QPoint m_lastClickPos;
    bool m_trimCopy = true;
    std::function<bool(const QString &)> m_pasteGuard;
    QString m_lastSelectionText; // PRIMARY fallback where the platform has none
    Qt::MouseButtons m_forwardedButtons;
    Qt::MouseButton m_pendingPasteButton = Qt::NoButton; // right/middle press waiting for its release to paste
    QSet<int> m_appShortcuts;
    bool m_focused = false;
    std::vector<FindMatch> m_findMatches; // sorted by (line, col)
    int m_findCurrent = -1;
    QTimer m_blinkTimer;
    bool m_blinkOn = true;
    QPoint m_lastCursorPos{-1, -1};
    QString m_preedit;
    int m_preeditCursor = 0; // caret inside the preedit (characters)
};

} // namespace zterminal
