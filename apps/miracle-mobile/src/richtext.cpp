// SPDX-License-Identifier: GPL-3.0-or-later

#include "richtext.h"

#include <QStringList>

#include <array>
#include <cstdint>
#include <set>

#include "miracle/format.h"
#include "miracle/linkify.h"

namespace miracle::mobile {

namespace {

QColor resolve(const Color& color) {
    const std::uint32_t rgb = color.resolve();
    return QColor::fromRgb((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff);
}

QString css(const QColor& color) {
    return color.name(QColor::HexRgb);
}

QString styleFor(const TextStyle& style, const Ink& ink) {
    QColor foreground = style.foreground.isDefault() ? ink.foreground : resolve(style.foreground);
    QColor background;
    if (!style.background.isDefault()) {
        background = resolve(style.background);
    }
    // Black text is the most common colour on a white mIRC, and invisible on
    // this background; with no background of its own it is drawn as the
    // default ink instead.
    if (!background.isValid() && style.foreground.kind == Color::Kind::Palette &&
        style.foreground.index == 1) {
        foreground = ink.foreground;
    }
    // The dark end of the palette — navy, blue, purple — was chosen for a
    // white background; on this one it is lifted until it can be read.
    if (!background.isValid() && foreground != ink.foreground && foreground.lightness() < 150) {
        foreground = QColor::fromHsl(foreground.hslHue(), foreground.hslSaturation(), 170);
    }
    if (style.reverse) {
        const QColor swapped = background.isValid() ? background : ink.background;
        background = foreground;
        foreground = swapped;
    }

    QStringList parts;
    if (foreground != ink.foreground) {
        parts << QStringLiteral("color:%1").arg(css(foreground));
    }
    if (background.isValid()) {
        parts << QStringLiteral("background-color:%1").arg(css(background));
    }
    if (style.bold) {
        parts << QStringLiteral("font-weight:bold");
    }
    if (style.italic) {
        parts << QStringLiteral("font-style:italic");
    }
    if (style.underline || style.strikethrough) {
        QStringList lines;
        if (style.underline) {
            lines << QStringLiteral("underline");
        }
        if (style.strikethrough) {
            lines << QStringLiteral("line-through");
        }
        parts << QStringLiteral("text-decoration:%1").arg(lines.join(QLatin1Char(' ')));
    }
    if (style.monospace) {
        parts << QStringLiteral("font-family:monospace");
    }
    return parts.join(QLatin1Char(';'));
}

}  // namespace

QString toHtml(std::string_view raw, std::string_view chanTypes, const Ink& ink, bool linkify) {
    const FormattedText formatted = parseFormatting(raw);
    const std::string& text = formatted.text;
    std::vector<Link> links;
    for (const Link& link : linkify ? detectLinks(text, chanTypes) : std::vector<Link>{}) {
        if (link.kind != LinkKind::Nick) {
            links.push_back(link);
        }
    }

    // Every place the style or the link changes. Between two neighbours,
    // everything is one span inside at most one link, so the tags nest.
    std::set<std::size_t> cuts{0, text.size()};
    for (const StyledRun& run : formatted.runs) {
        cuts.insert(run.begin);
        cuts.insert(run.begin + run.length);
    }
    for (const Link& link : links) {
        cuts.insert(link.begin);
        cuts.insert(link.begin + link.length);
    }

    QString html;
    html.reserve(static_cast<qsizetype>(text.size() * 2));
    std::size_t run = 0;
    std::size_t link = 0;
    for (auto it = cuts.begin(); it != cuts.end() && std::next(it) != cuts.end(); ++it) {
        const std::size_t begin = *it;
        const std::size_t end = *std::next(it);
        while (run < formatted.runs.size() &&
               formatted.runs[run].begin + formatted.runs[run].length <= begin) {
            ++run;
        }
        while (link < links.size() && links[link].begin + links[link].length <= begin) {
            ++link;
        }
        const bool inLink = link < links.size() && links[link].begin <= begin;
        if (inLink && links[link].begin == begin) {
            const QString target = QString::fromStdString(links[link].target);
            const QString href = links[link].kind == LinkKind::Channel
                                     ? QStringLiteral("chan:") + target
                                     : target;
            html += QStringLiteral("<a href=\"%1\" style=\"color:%2\">")
                        .arg(href.toHtmlEscaped(), css(ink.link));
        }

        const QString piece =
            QString::fromUtf8(text.data() + begin, static_cast<qsizetype>(end - begin))
                .toHtmlEscaped();
        const QString style =
            run < formatted.runs.size() ? styleFor(formatted.runs[run].style, ink) : QString();
        if (style.isEmpty()) {
            html += piece;
        } else {
            html += QStringLiteral("<span style=\"%1\">%2</span>").arg(style, piece);
        }

        if (inLink && links[link].begin + links[link].length == end) {
            html += QStringLiteral("</a>");
        }
    }
    return html;
}

QColor nickColor(const QString& nick) {
    // Bright enough to read on the dark background, far enough apart to tell
    // two speakers apart at a glance.
    static const std::array<QColor, 12> palette = {
        QColor(0xff, 0x8a, 0x80), QColor(0xff, 0xb7, 0x4d), QColor(0xff, 0xe0, 0x82),
        QColor(0xae, 0xd5, 0x81), QColor(0x69, 0xf0, 0xae), QColor(0x4d, 0xd0, 0xe1),
        QColor(0x81, 0xd4, 0xfa), QColor(0x9f, 0xa8, 0xda), QColor(0xce, 0x93, 0xd8),
        QColor(0xf4, 0x8f, 0xb1), QColor(0xbc, 0xaa, 0xa4), QColor(0xc5, 0xe1, 0xa5),
    };
    // FNV-1a over the case-folded nick, like the desktop client, so a /nick
    // that only changes case keeps its colour.
    std::uint32_t hash = 2166136261U;
    for (const QChar ch : nick.toCaseFolded()) {
        hash = (hash ^ ch.unicode()) * 16777619U;
    }
    return palette.at(hash % palette.size());
}

}  // namespace miracle::mobile
