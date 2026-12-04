#include "PasteGuard.hpp"

#include "Terminal.hpp"

#include <QList>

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
bool appendVisible(QString &out, char32_t u)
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
        return false;
    } else {
        out += QChar(static_cast<char16_t>(u));
        return false;
    }
    return true; // a stand-in, not the character itself
}

} // namespace

qsizetype PasteInfo::codePoints(const QString &text)
{
    qsizetype n = text.size();
    for (qsizetype i = 0; i + 1 < text.size(); ++i) {
        if (text.at(i).isHighSurrogate() && text.at(i + 1).isLowSurrogate()) {
            --n; // a pair is one character
            ++i;
        }
    }
    return n;
}

bool PasteInfo::hasLineBreak(const QString &text)
{
    return text.contains(QLatin1Char('\n')) || text.contains(QLatin1Char('\r'));
}

QString PasteInfo::visualize(const QString &text)
{
    return visualizeForView(text, -1, -1).text;
}

PasteInfo::Shown PasteInfo::visualizeForView(const QString &text, qsizetype maxShown, qsizetype maxLine)
{
    Shown r;
    QString &out = r.text;
    out.reserve(maxShown >= 0 ? std::min(text.size() + 16, maxShown) : text.size() + 16);
    const auto mark = [&r](qsizetype start, qsizetype len) {
        if (!r.marks.isEmpty() && r.marks.last().start + r.marks.last().length == start) {
            r.marks.last().length += len; // one span for a run of stand-ins
        } else {
            r.marks.append({start, len});
        }
    };
    const auto ucs4 = text.toUcs4();
    const qsizetype n = ucs4.size();
    qsizetype lineStart = 0; // where the current shown row starts in out
    qsizetype i = 0;
    for (; i < n; ++i) {
        // Stop before a character would take the output past the limit, so an
        // escape code is never shown cut in half.
        if (maxShown >= 0 && out.size() >= maxShown) {
            break;
        }
        const qsizetype before = out.size();
        const qsizetype first = i; // a CRLF consumes two
        const char32_t u = ucs4.at(i);
        const bool lineEnd = u == U'\n' || u == U'\r';
        // Fold a long row before this character (a line end never needs one).
        qsizetype fold = 0;
        if (maxLine > 0 && !lineEnd && out.size() - lineStart >= maxLine) {
            out += QLatin1Char('\n');
            out += QChar(0x21aa);
            fold = 2;
        }
        const qsizetype at = out.size();
        qsizetype markLen = 0; // how much of what was just added is a stand-in
        if (u == U'\n') {
            out += QLatin1Char('\n');
        } else if (u == U'\r') {
            out += QChar(0x240d); // CRLF is one line end, shown as the CR symbol then the break
            out += QLatin1Char('\n');
            markLen = 1;
            if (i + 1 < n && ucs4.at(i + 1) == U'\n') {
                ++i;
            }
        } else if (appendVisible(out, u)) {
            markLen = out.size() - at;
        }
        if (maxShown >= 0 && out.size() > maxShown) {
            out.truncate(before); // this character didn't fit: leave it out whole
            i = first;
            break;
        }
        if (fold) {
            ++r.folds;
            lineStart = before + 1;
            mark(before + 1, 1); // the marker, not the break
        }
        if (markLen > 0) {
            mark(at, markLen);
        }
        if (lineEnd) {
            lineStart = out.size();
        }
    }
    r.chars = i;
    return r;
}

PasteInfo PasteInfo::analyze(const QString &text)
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
    info.lines = static_cast<int>(t.count(QLatin1Char('\n'))) + 1;
    for (const char32_t u : text.toUcs4()) {
        ++info.chars;
        if (isControl(u)) {
            ++info.controlChars;
        } else if (isInvisible(u)) {
            ++info.invisibleChars;
        }
    }
    info.bytes = Terminal::preparePasteBytes(text).size();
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
