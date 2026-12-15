// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QAbstractScrollArea>
#include <QDateTime>
#include <QString>
#include <QTextLayout>
#include <QVector>

#include <deque>
#include <functional>
#include <memory>

#include "miracle/format.h"
#include "miracle/gui/theme.h"
#include "miracle/linkify.h"

class QMenu;

namespace miracle::gui {

/// One rendered line of chat.
struct ChatLine {
    QDateTime timestamp;
    LineKind kind = LineKind::Message;
    QString source;          ///< Nick or server name; may be empty.
    QString prefixes;        ///< Status prefixes to show before the nick.
    FormattedText body;

    /// Whether to hunt this line for URLs, channels and addresses. Off for
    /// lines the client builds out of server replies, where a user@host is a
    /// hostmask and not an address anyone can write to.
    bool detectLinks = true;

    /// Your nick, or one of the words you asked to be told about, is in it.
    /// Painted on a tinted band with a bar down the left, so it stands out of
    /// a busy scrollback rather than only colouring the server list.
    bool highlight = false;

    /// Half a line of air under this one. What sets a block — a whois reply —
    /// apart from the conversation around it.
    bool padBelow = false;

    /// Arrived FiSH-encrypted, or went out that way: a padlock after the time.
    bool encrypted = false;
};

/// The scrollback view.
///
/// Written rather than assembled from QTextEdit because a chat window is not
/// a document: lines only ever arrive at the end, the oldest are discarded,
/// and every line can carry its own colours per character. QTextEdit keeps a
/// full document model and re-lays it out on change, which is the wrong shape
/// and the wrong cost — a busy channel would spend its time in the widget
/// rather than in the client.
///
/// **Virtualisation.** Only the lines intersecting the viewport are laid out
/// and painted, so painting cost is bounded by window height rather than by
/// scrollback depth. Heights are cached per line, computed once when the line
/// arrives.
///
/// **The known limit.** A width change invalidates every cached height and
/// costs one layout pass over the whole scrollback. At the default limit of
/// 5000 lines that is a few tens of milliseconds and unnoticeable while
/// dragging a window edge. It is linear, so a scrollback of hundreds of
/// thousands would need a chunked height index — deliberately not built now,
/// because it is real complexity for a case no one has yet asked for.
class ChatView : public QAbstractScrollArea {
    Q_OBJECT

public:
    explicit ChatView(QWidget* parent = nullptr);
    ~ChatView() override;

    void appendLine(ChatLine line);
    void clear();

    /// Puts half a line of space under the newest line. Does nothing on an
    /// empty scrollback, where there is nothing to set apart.
    void padLastLine();

    void setTheme(Theme theme);
    [[nodiscard]] const Theme& theme() const noexcept { return theme_; }

    /// The opacity of the view's own background, 0–255. Below 255 the viewport
    /// paints its background translucently (and stops claiming to be opaque),
    /// so the desktop shows through when the window is translucent. The text
    /// stays fully opaque.
    void setBackgroundAlpha(int alpha);

    /// Asks for a term and searches for it, newest match first. Bound to the
    /// Find shortcut on the window so it works while the edit box has focus.
    void promptFind();

    /// Repeats the last search one match older, wrapping at the top.
    void findAgain();

    /// Searches the scrollback for `query`, newest match first and older on
    /// each repeat, wrapping when it runs out. The match is selected and
    /// scrolled into view. `fresh` restarts from the newest line (a new
    /// search); otherwise it continues from the last match (find-again).
    /// Returns whether anything matched.
    bool findText(const QString& query, bool fresh);

    /// Lines kept before the oldest are discarded. See the note above about
    /// what growing this costs.
    void setScrollbackLimit(int lines);

    /// Qt time format string, or empty to hide timestamps.
    void setTimestampFormat(QString format);

    /// Channel types from ISUPPORT, so that link detection agrees with the
    /// network about what a channel name looks like.
    void setChannelTypes(QString chanTypes);

    /// Says whether a word in a line names someone, so that it is clickable
    /// like the nick at the start of a line. Asked as each line arrives.
    void setNickResolver(std::function<bool(const QString&)> resolver);

    [[nodiscard]] QString selectedText() const;
    [[nodiscard]] bool hasSelection() const;
    [[nodiscard]] int lineCount() const noexcept { return static_cast<int>(entries_.size()); }

public slots:
    void copySelection();
    void selectAll();
    void scrollToBottom();

signals:
    void linkActivated(const QString& target);
    void linkHovered(const QString& target);
    /// A plain click that selected nothing — the cue to put the caret back in
    /// the edit box, so clicking the scrollback never strands it here.
    void clicked();

    /// A double-click on the scrollback, anywhere but a link or a nick.
    void doubleClicked();

    /// The user asked for something from a nick in the scrollback — a click
    /// on it, either button: the same actions the member list offers, on
    /// someone who may since have left.
    void nickMenuRequested(const QString& nick, const QPoint& globalPos);

    /// The scrollback's own right-click menu is built and about to open; a
    /// receiver may add to it. Emitted synchronously, so what it adds is in
    /// the menu that shows.
    void contextMenuAboutToShow(QMenu* menu);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    /// The nick the point falls on: a line's `<nick>` is a handle for that
    /// person, not just text, and so is a nick named in the body. Empty when
    /// the point is on anything else.
    [[nodiscard]] QString nickAt(const QPoint& point) const;

    /// A line plus everything derived from it that is worth keeping.
    struct Entry {
        ChatLine line;
        QString text;                              ///< Timestamp, source and body as displayed.
        QVector<QTextLayout::FormatRange> formats;
        std::vector<Link> links;                   ///< Offsets are into `text`.
        int bodyOffset = 0;                        ///< Where the body starts, for hanging indent.
        int height = -1;                           ///< Cached; -1 means it must be laid out.
    };

    /// A position in the scrollback: which line, and which character in it.
    struct Cursor {
        int line = -1;
        int offset = 0;

        [[nodiscard]] bool isValid() const noexcept { return line >= 0; }
        [[nodiscard]] bool operator<(const Cursor& other) const noexcept {
            return line != other.line ? line < other.line : offset < other.offset;
        }
        [[nodiscard]] bool operator==(const Cursor& other) const noexcept {
            return line == other.line && offset == other.offset;
        }
    };

    void buildEntry(Entry& entry) const;
    [[nodiscard]] std::unique_ptr<QTextLayout> layoutFor(const Entry& entry) const;
    [[nodiscard]] int measure(Entry& entry) const;
    void invalidateHeights();
    void updateScrollRange();
    [[nodiscard]] bool isAtBottom() const;
    [[nodiscard]] int viewportWidth() const;
    [[nodiscard]] int hangingIndent() const;
    /// The space padBelow adds: half the font's line height.
    [[nodiscard]] int padding() const;

    /// Maps a viewport point to the character under it, and reports which
    /// link is there if any.
    [[nodiscard]] Cursor cursorAt(const QPoint& point, const Link** link = nullptr) const;

    [[nodiscard]] std::pair<Cursor, Cursor> orderedSelection() const;

    mutable std::deque<Entry> entries_;
    Theme theme_;
    QString timestampFormat_ = QStringLiteral("HH:mm");
    QString chanTypes_ = QStringLiteral("#&");
    std::function<bool(const QString&)> isNick_;
    int scrollbackLimit_ = 5000;
    int totalHeight_ = 0;
    bool heightsDirty_ = true;

    Cursor selectionAnchor_;
    Cursor selectionCursor_;
    bool selecting_ = false;
    QString hoveredLink_;
    /// The nick a left button went down on. The menu opens on release, and
    /// only if the button came up on the same nick without a drag between.
    QString pressedNick_;

    QString lastFindQuery_;   ///< The active search term, for find-again.
    int findLine_ = -1;       ///< The line the next find-again continues from.
    int backgroundAlpha_ = 255;  ///< 255 opaque; below that, a translucent panel.
};

}  // namespace miracle::gui
