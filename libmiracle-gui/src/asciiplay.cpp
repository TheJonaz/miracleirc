// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/asciiplay.h"

#include <QFileInfo>
#include <QStringDecoder>

namespace miracle::gui {
namespace {

/// Code page 437, bytes 0x80 to 0xFF. The lower half is ASCII, except that
/// DOS drew glyphs for the control bytes; those are left as control bytes
/// here, because in a file meant for IRC they are mIRC formatting codes.
constexpr char16_t kCp437High[] =
    u"ÇüéâäàåçêëèïîìÄÅ"
    u"ÉæÆôöòûùÿÖÜ¢£¥₧ƒ"
    u"áíóúñÑªº¿⌐¬½¼¡«»"
    u"░▒▓│┤╡╢╖╕╣║╗╝╜╛┐"
    u"└┴┬├─┼╞╟╚╔╩╦╠═╬╧"
    u"╨╤╥╙╘╒╓╫╪┘┌█▄▌▐▀"
    u"αßΓπΣσµτΦΘΩδ∞φε∩"
    u"≡±≥≤⌠⌡÷≈°∙·√ⁿ²■ ";
static_assert(sizeof(kCp437High) / sizeof(char16_t) == 128 + 1, "one glyph per byte");

QString decodeCp437(const QByteArray& bytes) {
    QString out;
    out.reserve(bytes.size());
    for (const char c : bytes) {
        const auto byte = static_cast<unsigned char>(c);
        out.append(byte < 0x80 ? QChar(byte) : QChar(kCp437High[byte - 0x80]));
    }
    return out;
}

QString decode(const QByteArray& bytes, const QString& fileName) {
    QStringDecoder utf8(QStringDecoder::Utf8);
    QString text = utf8.decode(bytes);
    if (!utf8.hasError()) {
        return text;
    }
    const QString suffix = QFileInfo(fileName).suffix().toLower();
    if (suffix == QLatin1String("nfo") || suffix == QLatin1String("diz")) {
        return decodeCp437(bytes);
    }
    return QString::fromLatin1(bytes);
}

QString expandTabs(const QString& line) {
    if (!line.contains(QLatin1Char('\t'))) {
        return line;
    }
    QString out;
    out.reserve(line.size() + 16);
    for (const QChar c : line) {
        if (c == QLatin1Char('\t')) {
            out.append(QString(8 - out.size() % 8, QLatin1Char(' ')));
        } else {
            out.append(c);
        }
    }
    return out;
}

}  // namespace

QStringList asciiPlayLines(const QByteArray& bytes, const QString& fileName) {
    QByteArray body = bytes;
    if (body.startsWith("\xEF\xBB\xBF")) {
        body.remove(0, 3);  // a UTF-8 byte-order mark is not part of the picture
    }
    // DOS art often ends in a ^Z, the old end-of-file marker.
    while (body.endsWith('\x1A')) {
        body.chop(1);
    }

    QStringList lines;
    for (QString line : decode(body, fileName).split(QLatin1Char('\n'))) {
        if (line.endsWith(QLatin1Char('\r'))) {
            line.chop(1);
        }
        lines.append(expandTabs(line));
    }
    while (!lines.isEmpty() && lines.last().trimmed().isEmpty()) {
        lines.removeLast();
    }
    for (QString& line : lines) {
        if (line.isEmpty()) {
            line = QStringLiteral(" ");
        }
    }
    return lines;
}

}  // namespace miracle::gui
