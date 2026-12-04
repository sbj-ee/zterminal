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
// marks (Trojan Source style tricks), line and paragraph separators, BOM,
// fillers that render as blank, variation selectors, and the Unicode tag
// characters (U+E0000-E007F), which can spell out a whole hidden ASCII message
// ("ASCII smuggling") behind an innocent-looking line.
bool isInvisible(char32_t u)
{
    if (u < 0x00ad) {
        return false; // fast path: ASCII and Latin-1 up to the soft hyphen
    }
    return u == 0x00ad                      // soft hyphen
        || u == 0x034f                      // combining grapheme joiner
        || u == 0x061c                      // Arabic letter mark
        || u == 0x115f || u == 0x1160       // Hangul choseong/jungseong fillers
        || u == 0x17b4 || u == 0x17b5       // Khmer inherent vowels
        || (u >= 0x180b && u <= 0x180f)     // Mongolian variation selectors, vowel separator
        || (u >= 0x200b && u <= 0x200f)     // zero-width space/joiners, LRM, RLM
        || u == 0x2028 || u == 0x2029       // line and paragraph separators
        || (u >= 0x202a && u <= 0x202e)     // bidi embeddings and overrides
        || (u >= 0x2060 && u <= 0x206f)     // word joiner, invisible operators, bidi isolates
        || u == 0x3164 || u == 0xffa0       // Hangul fillers
        || (u >= 0xfe00 && u <= 0xfe0f)     // variation selectors
        || u == 0xfeff                      // BOM / zero-width no-break space
        || (u >= 0xfff9 && u <= 0xfffb)     // interlinear annotation controls
        || (u >= 0x1d173 && u <= 0x1d17a)   // musical symbol format characters
        || (u >= 0xe0000 && u <= 0xe007f)   // tag characters
        || (u >= 0xe0100 && u <= 0xe01ef);  // variation selectors supplement
}

// Append one character, shown so it can't move the cursor or hide text: ESC ->
// ␛ etc. (Control Pictures block), C1 -> \xNN, invisible ones -> \uNNNN or,
// beyond the BMP, \UNNNNNNNN. Appends in place: one allocation per character
// made a multi-megabyte paste slow. (Not via QString::fromUcs4: its converter
// swallows a lone BOM.)
void appendVisible(QString &out, char32_t u)
{
    if (u < 0x20) {
        out += QChar(0x2400 + static_cast<char16_t>(u));
    } else if (u == 0x7f) {
        out += QChar(0x2421);
    } else if (u >= 0x80 && u < 0xa0) {
        out += QStringLiteral("\\x%1").arg(static_cast<uint>(u), 2, 16, QLatin1Char('0'));
    } else if (isInvisible(u)) {
        out += u <= 0xffff ? QStringLiteral("\\u%1").arg(static_cast<uint>(u), 4, 16, QLatin1Char('0'))
                           : QStringLiteral("\\U%1").arg(static_cast<uint>(u), 8, 16, QLatin1Char('0'));
    } else if (QChar::requiresSurrogates(u)) {
        out += QChar(QChar::highSurrogate(u));
        out += QChar(QChar::lowSurrogate(u));
    } else {
        out += QChar(static_cast<char16_t>(u));
    }
}

QString visible(const QString &line)
{
    QString out;
    for (const char32_t u : line.toUcs4()) {
        appendVisible(out, u);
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
    return visualize(text, -1, nullptr);
}

QString PasteInfo::visualize(const QString &text, qsizetype maxShown, qsizetype *shownChars)
{
    QString out;
    out.reserve(maxShown >= 0 ? std::min(text.size() + 16, maxShown) : text.size() + 16);
    const auto ucs4 = text.toUcs4();
    const qsizetype n = ucs4.size();
    qsizetype i = 0;
    for (; i < n; ++i) {
        // Stop before a character would take the output past the limit, so an
        // escape like ‮ is never shown cut in half.
        if (maxShown >= 0 && out.size() >= maxShown) {
            break;
        }
        const qsizetype before = out.size();
        const qsizetype first = i; // a CRLF consumes two
        const char32_t u = ucs4.at(i);
        if (u == U'\n') {
            out += QLatin1Char('\n');
        } else if (u == U'\r') {
            out += QChar(0x240d); // \r\n is one line end, shown as ␍ then the break
            out += QLatin1Char('\n');
            if (i + 1 < n && ucs4.at(i + 1) == U'\n') {
                ++i;
            }
        } else {
            appendVisible(out, u);
        }
        if (maxShown >= 0 && out.size() > maxShown) {
            out.truncate(before); // this character didn't fit: leave it out whole
            i = first;
            break;
        }
    }
    if (shownChars) {
        *shownChars = i;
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
