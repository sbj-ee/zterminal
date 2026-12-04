#include "PasteGuard.hpp"

#include "Terminal.hpp"

#include <QStringList>

#include <algorithm>

namespace zterminal {

namespace {

bool isControl(char32_t u)
{
    return (u < 0x20 && u != u'\t' && u != u'\r' && u != u'\n') || u == 0x7f || (u >= 0x80 && u < 0xa0);
}

// Characters that paste as-is but can't be seen: zero-width and directional
// marks (Trojan Source style tricks), line and paragraph separators, BOM.
bool isInvisible(char32_t u)
{
    return u == 0x00ad || u == 0x061c || (u >= 0x200b && u <= 0x200f) || u == 0x2028 || u == 0x2029
        || (u >= 0x202a && u <= 0x202e) || (u >= 0x2060 && u <= 0x2064) || (u >= 0x2066 && u <= 0x206f)
        || u == 0xfeff;
}

// One character, shown so it can't move the cursor or hide text: ESC -> ␛ etc.
// (Control Pictures block), C1 -> \xNN, invisible ones -> \uNNNN. (Not via
// QString::fromUcs4: its converter swallows a lone BOM.)
QString visible(char32_t u)
{
    QString out;
    if (u < 0x20) {
        out += QChar(0x2400 + static_cast<char16_t>(u));
    } else if (u == 0x7f) {
        out += QChar(0x2421);
    } else if (u >= 0x80 && u < 0xa0) {
        out += QStringLiteral("\\x%1").arg(static_cast<uint>(u), 2, 16, QLatin1Char('0'));
    } else if (isInvisible(u)) {
        out += QStringLiteral("\\u%1").arg(static_cast<uint>(u), 4, 16, QLatin1Char('0'));
    } else if (QChar::requiresSurrogates(u)) {
        out += QChar(QChar::highSurrogate(u));
        out += QChar(QChar::lowSurrogate(u));
    } else {
        out += QChar(static_cast<char16_t>(u));
    }
    return out;
}

QString visible(const QString &line)
{
    QString out;
    for (const char32_t u : line.toUcs4()) {
        out += visible(u);
    }
    return out;
}

} // namespace

bool PasteInfo::hasLineBreak(const QString &text)
{
    return text.contains(QLatin1Char('\n')) || text.contains(QLatin1Char('\r'));
}

QString PasteInfo::visualize(const QString &text)
{
    QString out;
    out.reserve(text.size() + 16);
    const QList<char32_t> ucs4 = [&] {
        const auto v = text.toUcs4();
        return QList<char32_t>(v.begin(), v.end());
    }();
    for (qsizetype i = 0; i < ucs4.size(); ++i) {
        const char32_t u = ucs4.at(i);
        if (u == U'\n') {
            out += QLatin1Char('\n');
        } else if (u == U'\r') {
            out += QChar(0x240d); // \r\n is one line end, shown as ␍ then the break
            out += QLatin1Char('\n');
            if (i + 1 < ucs4.size() && ucs4.at(i + 1) == U'\n') {
                ++i;
            }
        } else {
            out += visible(u);
        }
    }
    return out;
}

PasteInfo PasteInfo::analyze(const QString &text, int maxPreviewLines, int maxLineChars)
{
    PasteInfo info;
    if (text.isEmpty()) {
        return info;
    }
    QString t = text;
    t.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    t.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    info.endsWithNewline = t.endsWith(QLatin1Char('\n'));
    if (info.endsWithNewline) {
        t.chop(1);
    }
    const QStringList lines = t.split(QLatin1Char('\n'));
    info.lines = static_cast<int>(lines.size());
    for (const char32_t u : text.toUcs4()) {
        ++info.chars;
        if (isControl(u)) {
            ++info.controlChars;
        } else if (isInvisible(u)) {
            ++info.invisibleChars;
        }
    }
    info.bytes = Terminal::preparePasteBytes(text).size();
    QStringList shown;
    for (const QString &l : lines) {
        if (shown.size() >= maxPreviewLines) {
            break;
        }
        QString v = visible(l);
        if (v.size() > maxLineChars) {
            v = v.left(maxLineChars) + QChar(0x2026);
        }
        shown << v;
    }
    info.previewLines = static_cast<int>(shown.size());
    info.preview = shown.join(QLatin1Char('\n'));
    return info;
}

qint64 PasteInfo::pacedMilliseconds(const QByteArray &bytes, int charDelayMs, int lineDelayMs)
{
    qint64 ms = 0;
    for (qsizetype i = 0; i < bytes.size(); ++i) {
        const bool lineEnd = bytes.at(i) == '\r' || bytes.at(i) == '\n';
        ms += lineEnd ? std::max(charDelayMs, lineDelayMs) : charDelayMs;
    }
    return ms;
}

} // namespace zterminal
