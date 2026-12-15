// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/chatview.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QTextCharFormat>

#include <algorithm>
#include <utility>

namespace miracle::gui {
namespace {

constexpr int kMarginLeft = 6;
constexpr int kMarginRight = 6;
constexpr int kMarginTop = 3;

/// How far wrapped continuation lines are indented, in characters. Aligning
/// the wrap under the message rather than under the timestamp is what makes a
/// busy channel readable at a glance.
constexpr int kIndentChars = 12;

QString prefixFor(LineKind kind) {
    switch (kind) {
        case LineKind::Join:       return QStringLiteral("-->");
        case LineKind::Part:
        case LineKind::Quit:       return QStringLiteral("<--");
        case LineKind::Kick:       return QStringLiteral("<--");
        case LineKind::NickChange:
        case LineKind::Mode:
        case LineKind::Topic:      return QStringLiteral("---");
        case LineKind::Notice:     return QStringLiteral("-");
        case LineKind::Error:      return QStringLiteral("!!");
        case LineKind::Action:     return QStringLiteral("*");
        case LineKind::Server:     return QStringLiteral("*");
        case LineKind::Raw:        return QString();
        case LineKind::Message:
        case LineKind::OwnMessage: return QString();
    }
    return QString();
}

}  // namespace

ChatView::ChatView(QWidget* parent) : QAbstractScrollArea(parent), theme_(Theme::dark()) {
    setFocusPolicy(Qt::StrongFocus);
    viewport()->setCursor(Qt::IBeamCursor);
    viewport()->setMouseTracking(true);
    verticalScrollBar()->setSingleStep(QFontMetrics(theme_.font).height());
}

ChatView::~ChatView() = default;

// --- content --------------------------------------------------------------

void ChatView::appendLine(ChatLine line) {
    const bool stickToBottom = isAtBottom();

    Entry entry;
    entry.line = std::move(line);
    buildEntry(entry);
    entries_.push_back(std::move(entry));

    while (static_cast<int>(entries_.size()) > scrollbackLimit_) {
        totalHeight_ -= std::max(0, entries_.front().height);
        entries_.pop_front();
        // Selection anchors are line indices, so dropping the front shifts
        // them. Rather than fix them up, drop the selection: it is about to
        // be visually wrong anyway and silently selecting different text
        // would be worse than losing it.
        selectionAnchor_ = Cursor{};
        selectionCursor_ = Cursor{};
    }

    if (!heightsDirty_) {
        totalHeight_ += measure(entries_.back());
    }

    updateScrollRange();
    if (stickToBottom) {
        scrollToBottom();
    }
    viewport()->update();
}

void ChatView::padLastLine() {
    if (entries_.empty() || entries_.back().line.padBelow) {
        return;
    }
    const bool stickToBottom = isAtBottom();
    Entry& last = entries_.back();
    last.line.padBelow = true;
    if (!heightsDirty_) {
        totalHeight_ -= std::max(0, last.height);
        last.height = -1;
        totalHeight_ += measure(last);
    } else {
        last.height = -1;
    }
    updateScrollRange();
    if (stickToBottom) {
        scrollToBottom();
    }
    viewport()->update();
}

void ChatView::clear() {
    entries_.clear();
    totalHeight_ = 0;
    selectionAnchor_ = Cursor{};
    selectionCursor_ = Cursor{};
    updateScrollRange();
    viewport()->update();
}

void ChatView::setTheme(Theme theme) {
    theme_ = std::move(theme);
    verticalScrollBar()->setSingleStep(QFontMetrics(theme_.font).height());
    for (Entry& entry : entries_) {
        buildEntry(entry);
    }
    invalidateHeights();
    viewport()->update();
}

void ChatView::setScrollbackLimit(int lines) {
    scrollbackLimit_ = std::max(1, lines);
    while (static_cast<int>(entries_.size()) > scrollbackLimit_) {
        entries_.pop_front();
    }
    invalidateHeights();
    viewport()->update();
}

void ChatView::setTimestampFormat(QString format) {
    timestampFormat_ = std::move(format);
    for (Entry& entry : entries_) {
        buildEntry(entry);
    }
    invalidateHeights();
    viewport()->update();
}

void ChatView::setChannelTypes(QString chanTypes) {
    chanTypes_ = std::move(chanTypes);
    for (Entry& entry : entries_) {
        buildEntry(entry);
    }
    viewport()->update();
}

void ChatView::setNickResolver(std::function<bool(const QString&)> resolver) {
    isNick_ = std::move(resolver);
}

// --- building -------------------------------------------------------------

void ChatView::buildEntry(Entry& entry) const {
    const ChatLine& line = entry.line;

    QString text;
    QVector<QTextLayout::FormatRange> formats;

    const auto addFormat = [&formats](int start, int length, const QTextCharFormat& format) {
        if (length > 0) {
            QTextLayout::FormatRange range;
            range.start = start;
            range.length = length;
            range.format = format;
            formats.append(range);
        }
    };

    if (!timestampFormat_.isEmpty() && line.timestamp.isValid()) {
        const QString stamp = line.timestamp.toString(timestampFormat_) + QLatin1Char(' ');
        QTextCharFormat format;
        format.setForeground(theme_.dim);
        addFormat(0, static_cast<int>(stamp.size()) - 1, format);
        text += stamp;
    }

    if (line.encrypted) {
        text += QStringLiteral("\U0001F512 ");
    }

    const QString marker = prefixFor(line.kind);
    if (!marker.isEmpty()) {
        QTextCharFormat format;
        format.setForeground(theme_.colorFor(line.kind));
        addFormat(static_cast<int>(text.size()), static_cast<int>(marker.size()), format);
        text += marker + QLatin1Char(' ');
    }

    if (!line.source.isEmpty()) {
        // A plain message shows <nick>; everything else shows the bare nick,
        // which is how mIRC distinguishes speech from events. An action keeps
        // the status prefix too — "* @nick waves" — so who holds op in the
        // channel reads the same whether they talk or act.
        const bool speech =
            line.kind == LineKind::Message || line.kind == LineKind::OwnMessage;
        const QString shown =
            speech ? QStringLiteral("<") + line.prefixes + line.source + QStringLiteral("> ")
            : line.kind == LineKind::Action ? line.prefixes + line.source + QLatin1Char(' ')
                                            : line.source + QLatin1Char(' ');
        QTextCharFormat format;
        // With a nick palette (as NorthernIRC has), everyone — including you —
        // is coloured by their own name, so a conversation is a scatter of
        // stable per-person colours. Without one, the flat own/other split.
        const QColor nickColour =
            theme_.nickPalette.isEmpty()
                ? (line.kind == LineKind::OwnMessage ? theme_.ownNick : theme_.otherNick)
                : theme_.nickColor(line.source);
        format.setForeground(nickColour);
        addFormat(static_cast<int>(text.size()), static_cast<int>(shown.size()) - 1, format);
        text += shown;
    }

    entry.bodyOffset = static_cast<int>(text.size());

    const QString body = QString::fromStdString(line.body.text);
    const QColor defaultColor = theme_.colorFor(line.kind);

    for (const StyledRun& run : line.body.runs) {
        // Run offsets are byte offsets into UTF-8; QString is UTF-16, so the
        // conversion has to go through the same decoder to stay aligned.
        const int start =
            entry.bodyOffset +
            static_cast<int>(QString::fromStdString(line.body.text.substr(0, run.begin)).size());
        const int length = static_cast<int>(
            QString::fromStdString(line.body.text.substr(run.begin, run.length)).size());

        QTextCharFormat format;
        QColor foreground = run.style.foreground.isDefault()
                                ? defaultColor
                                : theme_.resolve(run.style.foreground, false);
        QColor background = theme_.resolve(run.style.background, true);
        const bool hasBackground = !run.style.background.isDefault();

        if (run.style.reverse) {
            // Reverse means "swap", and the swap only resolves once the
            // theme's own colours have been substituted in.
            std::swap(foreground, background);
            format.setBackground(background);
        } else if (hasBackground) {
            format.setBackground(background);
        }

        format.setForeground(foreground);
        if (run.style.bold) {
            format.setFontWeight(QFont::Bold);
        }
        format.setFontItalic(run.style.italic);
        format.setFontUnderline(run.style.underline);
        format.setFontStrikeOut(run.style.strikethrough);
        if (run.style.monospace) {
            format.setFontFixedPitch(true);
        }
        addFormat(start, length, format);
    }

    if (line.body.runs.empty() && !body.isEmpty()) {
        QTextCharFormat format;
        format.setForeground(defaultColor);
        addFormat(entry.bodyOffset, static_cast<int>(body.size()), format);
    }

    text += body;
    entry.text = text;

    // Links are detected on the displayed text so that offsets line up with
    // what the layout will paint.
    if (line.detectLinks) {
        entry.links = detectLinks(text.toStdString(), chanTypes_.toStdString());
    }
    // People named in the body: each word made of the characters a nick may
    // hold, asked about in turn. Not inside a link already found, and not a
    // single letter, which in prose is far more often a word than a person.
    if (isNick_ && !line.source.isEmpty()) {
        const auto isNickChar = [](QChar c) {
            return c.isLetterOrNumber() || QStringLiteral("[]\\`_^{|}-").contains(c);
        };
        int i = entry.bodyOffset;
        while (i < text.size()) {
            if (!isNickChar(text.at(i))) {
                ++i;
                continue;
            }
            const int start = i;
            while (i < text.size() && isNickChar(text.at(i))) {
                ++i;
            }
            const QString word = text.mid(start, i - start);
            if (word.size() < 2 || !isNick_(word)) {
                continue;
            }
            Link link;
            link.kind = LinkKind::Nick;
            link.begin = static_cast<std::size_t>(text.left(start).toUtf8().size());
            link.length = static_cast<std::size_t>(word.toUtf8().size());
            link.target = word.toStdString();
            const bool overlaps = std::any_of(
                entry.links.begin(), entry.links.end(), [&link](const Link& other) {
                    return link.begin < other.begin + other.length &&
                           other.begin < link.begin + link.length;
                });
            if (!overlaps) {
                entry.links.push_back(std::move(link));
            }
        }
    }
    for (const Link& link : entry.links) {
        const int start =
            static_cast<int>(QString::fromStdString(text.toStdString().substr(0, link.begin)).size());
        const int length = static_cast<int>(
            QString::fromStdString(text.toStdString().substr(link.begin, link.length)).size());
        QTextCharFormat format;
        if (link.kind == LinkKind::Nick) {
            // In their own colour where there is a nick palette, and not
            // underlined: a person is not an address.
            const QString nick = QString::fromStdString(link.target);
            format.setForeground(theme_.nickPalette.isEmpty() ? theme_.otherNick
                                                              : theme_.nickColor(nick));
        } else {
            format.setForeground(theme_.link);
            format.setFontUnderline(true);
        }
        addFormat(start, length, format);
    }

    entry.formats = formats;
    entry.height = -1;
}

std::unique_ptr<QTextLayout> ChatView::layoutFor(const Entry& entry) const {
    auto layout = std::make_unique<QTextLayout>(entry.text, theme_.font);
    layout->setCacheEnabled(true);

    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout->setTextOption(option);
    layout->setFormats(entry.formats);

    const int width = viewportWidth();
    const int indent = hangingIndent();

    layout->beginLayout();
    qreal y = 0;
    bool first = true;
    while (true) {
        QTextLine line = layout->createLine();
        if (!line.isValid()) {
            break;
        }
        // Continuation lines are pushed right so that wrapped text sits under
        // the message rather than under the timestamp.
        const int x = first ? 0 : indent;
        line.setLineWidth(std::max(1, width - x));
        line.setPosition(QPointF(x, y));
        y += line.height();
        first = false;
    }
    layout->endLayout();
    return layout;
}

int ChatView::measure(Entry& entry) const {
    if (entry.height < 0) {
        const std::unique_ptr<QTextLayout> layout = layoutFor(entry);
        entry.height = static_cast<int>(layout->boundingRect().height());
        if (entry.height <= 0) {
            entry.height = QFontMetrics(theme_.font).height();
        }
        if (entry.line.padBelow) {
            entry.height += padding();
        }
    }
    return entry.height;
}

int ChatView::padding() const {
    return QFontMetrics(theme_.font).height() / 2;
}

void ChatView::invalidateHeights() {
    for (Entry& entry : entries_) {
        entry.height = -1;
    }
    heightsDirty_ = true;
    updateScrollRange();
}

void ChatView::updateScrollRange() {
    if (heightsDirty_) {
        // One pass over the scrollback. Linear, and the reason the scrollback
        // limit exists — see the note on the class.
        totalHeight_ = 0;
        for (Entry& entry : entries_) {
            totalHeight_ += measure(entry);
        }
        heightsDirty_ = false;
    }

    const int visible = viewport()->height() - kMarginTop;
    QScrollBar* bar = verticalScrollBar();
    bar->setPageStep(std::max(1, visible));
    bar->setRange(0, std::max(0, totalHeight_ - visible));
}

int ChatView::viewportWidth() const {
    return std::max(1, viewport()->width() - kMarginLeft - kMarginRight);
}

int ChatView::hangingIndent() const {
    const int indent = QFontMetrics(theme_.font).horizontalAdvance(QLatin1Char('m')) * kIndentChars;
    // Never eat more than a third of the width, or a narrow window would
    // leave no room for the text itself.
    return std::min(indent, viewportWidth() / 3);
}

bool ChatView::isAtBottom() const {
    const QScrollBar* bar = verticalScrollBar();
    return bar->value() >= bar->maximum() - 2;
}

void ChatView::scrollToBottom() {
    verticalScrollBar()->setValue(verticalScrollBar()->maximum());
}

// --- painting -------------------------------------------------------------

void ChatView::setBackgroundAlpha(int alpha) {
    backgroundAlpha_ = std::clamp(alpha, 0, 255);
    const bool translucent = backgroundAlpha_ < 255;
    // A translucent panel must not claim to paint every pixel opaquely, or the
    // compositor never sees through it.
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent, !translucent);
    viewport()->update();
}

void ChatView::paintEvent(QPaintEvent* event) {
    QPainter painter(viewport());
    QColor background = theme_.background;
    background.setAlpha(backgroundAlpha_);
    // Source, not the default SourceOver: the fill replaces the pixels with the
    // background's own alpha rather than blending onto whatever was there, so a
    // translucent panel is genuinely see-through. Text is drawn over it opaquely.
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(event->rect(), background);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);

    if (entries_.empty()) {
        return;
    }
    if (heightsDirty_) {
        updateScrollRange();
    }

    const int scroll = verticalScrollBar()->value();
    const int viewportBottom = scroll + viewport()->height();

    const auto [from, to] = orderedSelection();
    const bool haveSelection = from.isValid() && to.isValid() && !(from == to);

    int y = kMarginTop;
    for (int index = 0; index < static_cast<int>(entries_.size()); ++index) {
        Entry& entry = entries_[static_cast<std::size_t>(index)];
        const int height = measure(entry);

        // The whole point of the widget: everything above or below the
        // viewport is skipped without ever being laid out for painting.
        if (y + height < scroll) {
            y += height;
            continue;
        }
        if (y > viewportBottom) {
            break;
        }

        const std::unique_ptr<QTextLayout> layout = layoutFor(entry);

        QVector<QTextLayout::FormatRange> selections;
        if (haveSelection && index >= from.line && index <= to.line) {
            const int start = index == from.line ? from.offset : 0;
            const int end = index == to.line ? to.offset : static_cast<int>(entry.text.size());
            if (end > start) {
                QTextLayout::FormatRange range;
                range.start = start;
                range.length = end - start;
                range.format.setBackground(theme_.selection);
                range.format.setForeground(theme_.selectionText);
                selections.append(range);
            }
        }

        const QPointF origin(kMarginLeft, y - scroll);

        // A line that names you gets a band in the mention colour, faint
        // enough to read through, and a solid bar at the edge: the band is
        // what catches the eye scrolling back, the bar what survives a theme
        // whose tint comes out close to its background.
        if (entry.line.highlight) {
            const int bandHeight = height - (entry.line.padBelow ? padding() : 0);
            QColor band = theme_.activityHighlight;
            band.setAlpha(48);
            painter.fillRect(QRect(0, y - scroll, viewport()->width(), bandHeight), band);
            painter.fillRect(QRect(0, y - scroll, 3, bandHeight), theme_.activityHighlight);
        }

        // The neon bloom: the line is drawn a few times, nudged a pixel each
        // way at low opacity, before the crisp pass on top. Each glyph keeps
        // its own colour, so the halo is coloured — cyan under a cyan nick,
        // white under white text — which is what reads as glow. Skipped
        // entirely for the flat themes, so they pay nothing for it.
        if (theme_.glow) {
            static const QPointF offsets[] = {
                {1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {-1, -1}, {1, -1}, {-1, 1}};
            painter.save();
            painter.setOpacity(0.28);
            for (const QPointF& offset : offsets) {
                layout->draw(&painter, origin + offset, {});
            }
            painter.restore();
        }

        layout->draw(&painter, origin, selections);
        y += height;
    }
}

void ChatView::resizeEvent(QResizeEvent* event) {
    QAbstractScrollArea::resizeEvent(event);
    const bool stickToBottom = isAtBottom();
    // Width decides wrapping, so every cached height is now wrong.
    invalidateHeights();
    if (stickToBottom) {
        scrollToBottom();
    }
}

// --- hit testing and selection --------------------------------------------

ChatView::Cursor ChatView::cursorAt(const QPoint& point, const Link** link) const {
    if (link != nullptr) {
        *link = nullptr;
    }
    if (entries_.empty()) {
        return Cursor{};
    }

    const int scroll = verticalScrollBar()->value();
    const int target = point.y() + scroll - kMarginTop;

    int y = 0;
    for (int index = 0; index < static_cast<int>(entries_.size()); ++index) {
        Entry& entry = entries_[static_cast<std::size_t>(index)];
        const int height = measure(entry);
        if (target < y + height || index + 1 == static_cast<int>(entries_.size())) {
            const std::unique_ptr<QTextLayout> layout = layoutFor(entry);
            const QPointF local(point.x() - kMarginLeft, target - y);

            for (int i = 0; i < layout->lineCount(); ++i) {
                const QTextLine textLine = layout->lineAt(i);
                const QRectF rect = textLine.rect();
                const bool lastLine = (i + 1 == layout->lineCount());
                if (local.y() < rect.bottom() || lastLine) {
                    const int offset = textLine.xToCursor(local.x());
                    if (link != nullptr) {
                        // Offsets in Link are byte offsets into UTF-8; convert
                        // the UTF-16 cursor before comparing.
                        const std::string utf8 = entry.text.toStdString();
                        const auto byteOffset =
                            entry.text.left(offset).toStdString().size();
                        for (const Link& candidate : entry.links) {
                            if (byteOffset >= candidate.begin &&
                                byteOffset < candidate.begin + candidate.length) {
                                *link = &candidate;
                                break;
                            }
                        }
                    }
                    return Cursor{index, offset};
                }
            }
            return Cursor{index, static_cast<int>(entry.text.size())};
        }
        y += height;
    }
    return Cursor{};
}

std::pair<ChatView::Cursor, ChatView::Cursor> ChatView::orderedSelection() const {
    if (!selectionAnchor_.isValid() || !selectionCursor_.isValid()) {
        return {Cursor{}, Cursor{}};
    }
    if (selectionCursor_ < selectionAnchor_) {
        return {selectionCursor_, selectionAnchor_};
    }
    return {selectionAnchor_, selectionCursor_};
}

void ChatView::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QAbstractScrollArea::mousePressEvent(event);
        return;
    }

    const Link* link = nullptr;
    const Cursor cursor = cursorAt(event->pos(), &link);

    if (link != nullptr && link->kind != LinkKind::Nick) {
        emit linkActivated(QString::fromStdString(link->target));
        return;
    }

    // A press on a nick may be a click on it or the start of a drag that
    // happens to begin there; the release decides which.
    pressedNick_ = nickAt(event->pos());

    selectionAnchor_ = cursor;
    selectionCursor_ = cursor;
    selecting_ = true;
    viewport()->update();
}

void ChatView::mouseMoveEvent(QMouseEvent* event) {
    if (selecting_) {
        selectionCursor_ = cursorAt(event->pos());
        viewport()->update();
        return;
    }

    // Called for the link it reports through the out-parameter; the cursor
    // position itself is only wanted while dragging a selection.
    const Link* link = nullptr;
    static_cast<void>(cursorAt(event->pos(), &link));
    const QString target = link != nullptr && link->kind != LinkKind::Nick
                               ? QString::fromStdString(link->target)
                               : QString();
    // A nick is clickable, so it wears the hand a link does.
    const bool clickable = link != nullptr || !nickAt(event->pos()).isEmpty();
    viewport()->setCursor(clickable ? Qt::PointingHandCursor : Qt::IBeamCursor);
    if (target != hoveredLink_) {
        hoveredLink_ = target;
        emit linkHovered(target);
    }
}

void ChatView::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        selecting_ = false;
        const QString pressed = std::exchange(pressedNick_, QString());
        // A click that drew no selection wants the caret back in the edit
        // box; a click that ends a drag-selection keeps focus here so the
        // selection can be copied with the keyboard. A click on a nick is
        // the nick's menu, as a right-click is.
        if (!hasSelection()) {
            if (!pressed.isEmpty() && nickAt(event->pos()) == pressed) {
                emit nickMenuRequested(pressed, event->globalPosition().toPoint());
            }
            emit clicked();
        }
    }
    QAbstractScrollArea::mouseReleaseEvent(event);
}

void ChatView::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QAbstractScrollArea::mouseDoubleClickEvent(event);
        return;
    }
    // On a link or a nick the first click already did what it does there;
    // a second one is not a request for something else.
    const Link* link = nullptr;
    static_cast<void>(cursorAt(event->pos(), &link));
    if (link != nullptr || !nickAt(event->pos()).isEmpty()) {
        return;
    }
    selectionAnchor_ = Cursor{};
    selectionCursor_ = Cursor{};
    viewport()->update();
    emit doubleClicked();
}

void ChatView::keyPressEvent(QKeyEvent* event) {
    if (event->matches(QKeySequence::Copy)) {
        copySelection();
        return;
    }
    if (event->matches(QKeySequence::SelectAll)) {
        selectAll();
        return;
    }
    if (event->matches(QKeySequence::Find)) {
        promptFind();
        return;
    }
    if (event->matches(QKeySequence::FindNext) || event->matches(QKeySequence::FindPrevious)) {
        findAgain();
        return;
    }
    QAbstractScrollArea::keyPressEvent(event);
}

void ChatView::promptFind() {
    bool ok = false;
    const QString query = QInputDialog::getText(this, tr("Find"), tr("Find in buffer:"),
                                                QLineEdit::Normal, lastFindQuery_, &ok);
    if (ok && !query.isEmpty() && !findText(query, /*fresh=*/true)) {
        QApplication::beep();  // nothing matched
    }
}

void ChatView::findAgain() {
    if (!lastFindQuery_.isEmpty() && !findText(lastFindQuery_, /*fresh=*/false)) {
        QApplication::beep();
    }
}

bool ChatView::findText(const QString& query, bool fresh) {
    if (entries_.empty()) {
        return false;
    }
    const int count = static_cast<int>(entries_.size());
    if (fresh || query != lastFindQuery_) {
        lastFindQuery_ = query;
        findLine_ = count - 1;  // newest line
    }
    if (findLine_ < 0 || findLine_ >= count) {
        findLine_ = count - 1;
    }

    // Walk older, wrapping once through the whole buffer so a find-again from
    // the oldest match returns to the newest rather than giving up.
    for (int step = 0; step < count; ++step) {
        int index = findLine_ - step;
        if (index < 0) {
            index += count;  // wrap
        }
        const Entry& entry = entries_[static_cast<std::size_t>(index)];
        const int at = entry.text.indexOf(query, 0, Qt::CaseInsensitive);
        if (at < 0) {
            continue;
        }

        // Select the match and scroll it into view (a third of the way down,
        // so a little context above it shows too).
        selectionAnchor_ = Cursor{index, at};
        selectionCursor_ = Cursor{index, at + static_cast<int>(query.size())};

        int y = kMarginTop;
        for (int i = 0; i < index; ++i) {
            y += measure(entries_[static_cast<std::size_t>(i)]);
        }
        const int target = std::max(0, y - viewport()->height() / 3);
        verticalScrollBar()->setValue(std::min(target, verticalScrollBar()->maximum()));

        findLine_ = index - 1;  // next find-again continues older
        viewport()->update();
        return true;
    }
    return false;
}

QString ChatView::nickAt(const QPoint& point) const {
    const Cursor cursor = cursorAt(point);
    if (!cursor.isValid() || cursor.line >= static_cast<int>(entries_.size())) {
        return {};
    }
    const Entry& entry = entries_[static_cast<std::size_t>(cursor.line)];
    if (entry.line.source.isEmpty()) {
        return {};
    }
    if (cursor.offset >= entry.bodyOffset) {
        const Link* link = nullptr;
        static_cast<void>(cursorAt(point, &link));
        return link != nullptr && link->kind == LinkKind::Nick
                   ? QString::fromStdString(link->target)
                   : QString();
    }
    // The source sits at the end of the run before the body — after the
    // timestamp and any prefix character. Anything in that run and not in the
    // timestamp is the nick.
    const int nickStart = entry.bodyOffset - static_cast<int>(entry.line.source.size()) - 2;
    return cursor.offset >= nickStart ? entry.line.source : QString();
}

void ChatView::contextMenuEvent(QContextMenuEvent* event) {
    // A nick under the pointer takes precedence: what you want from someone's
    // name is almost never Copy.
    const QString nick = nickAt(event->pos());
    if (!nick.isEmpty()) {
        emit nickMenuRequested(nick, event->globalPos());
        return;
    }

    QMenu menu(this);
    QAction* copy = menu.addAction(tr("&Copy"));
    copy->setEnabled(hasSelection());
    connect(copy, &QAction::triggered, this, &ChatView::copySelection);

    QAction* selectAllAction = menu.addAction(tr("Select &All"));
    connect(selectAllAction, &QAction::triggered, this, &ChatView::selectAll);

    menu.addSeparator();
    QAction* clearAction = menu.addAction(tr("Clear &Window"));
    connect(clearAction, &QAction::triggered, this, &ChatView::clear);

    emit contextMenuAboutToShow(&menu);
    menu.exec(event->globalPos());
}

bool ChatView::hasSelection() const {
    const auto [from, to] = orderedSelection();
    return from.isValid() && to.isValid() && !(from == to);
}

QString ChatView::selectedText() const {
    const auto [from, to] = orderedSelection();
    if (!from.isValid() || !to.isValid() || from == to) {
        return QString();
    }

    QString out;
    for (int index = from.line; index <= to.line && index < static_cast<int>(entries_.size());
         ++index) {
        const QString& text = entries_[static_cast<std::size_t>(index)].text;
        const int start = index == from.line ? from.offset : 0;
        const int end = index == to.line ? to.offset : static_cast<int>(text.size());
        if (end > start) {
            out += text.mid(start, end - start);
        }
        if (index != to.line) {
            out += QLatin1Char('\n');
        }
    }
    return out;
}

void ChatView::copySelection() {
    const QString text = selectedText();
    if (!text.isEmpty()) {
        QApplication::clipboard()->setText(text);
    }
}

void ChatView::selectAll() {
    if (entries_.empty()) {
        return;
    }
    selectionAnchor_ = Cursor{0, 0};
    selectionCursor_ = Cursor{static_cast<int>(entries_.size()) - 1,
                              static_cast<int>(entries_.back().text.size())};
    viewport()->update();
}

}  // namespace miracle::gui
