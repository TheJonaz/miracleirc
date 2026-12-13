// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>
#include <QImage>
#include <QWidget>

#include "miracle/gui/panelopacity.h"
#include "miracle/gui/chatview.h"
#include "miracle/gui/inputbox.h"
#include "miracle/gui/nicklistview.h"
#include "miracle/gui/theme.h"

class QLabel;
class QToolButton;
class QSplitter;

class QMenu;

namespace miracle::gui {

class ServerConnection;

/// What a window is showing, which decides what it contains and how input is
/// routed.
enum class WindowKind {
    Status,   ///< The server window: numerics, notices, everything unrouted.
    Channel,  ///< Has a topic and a member list.
    Query,    ///< One-to-one.
};

/// One MDI child: the scrollback, an edit box, and for channels a topic bar
/// and member list.
class ChatWindow : public QWidget {
    Q_OBJECT

public:
    ChatWindow(WindowKind kind, QString target, QWidget* parent = nullptr);

    [[nodiscard]] WindowKind kind() const noexcept { return kind_; }
    [[nodiscard]] const QString& target() const noexcept { return target_; }

    /// The network this window belongs to, so a click, a close, or input can
    /// be routed back to the right connection. The window carries the handle
    /// but never looks inside it.
    void setServer(ServerConnection* server) noexcept { server_ = server; }
    [[nodiscard]] ServerConnection* server() const noexcept { return server_; }

    [[nodiscard]] ChatView* chatView() const noexcept { return chatView_; }
    [[nodiscard]] NickListView* nickList() const noexcept { return nickList_; }

    void setTheme(const Theme& theme);

    /// Whether this is the window in front. Draws a thin line in the theme's
    /// selection colour around the edge, and nothing when it is not.
    void setFrontmost(bool frontmost);

    /// Makes the window's panels — scrollback, edit box and member list —
    /// translucent at `percent` opacity (100 = solid). Re-applied after a theme
    /// change, which resets the backgrounds.
    void setPanelOpacity(PanelOpacity opacity);

    void appendLine(ChatLine line);

    void setTopic(const QString& topic);
    /// Asks for a new topic, seeded with the current one.
    void promptTopic();
    void setUsers(const std::vector<User>& users, const PrefixMap& prefixes);

    /// Marks the window as having unread traffic, for the tree and title bar.
    /// What has happened in this window since it was last read. Ordered, and
    /// only ever raised: a channel where someone spoke and then someone
    /// joined still reads as spoken-in, and a mention outranks both.
    enum class Activity { None, Event, Message, Highlight };

    [[nodiscard]] Activity activity() const noexcept { return activity_; }
    [[nodiscard]] bool hasUnread() const noexcept { return activity_ != Activity::None; }
    [[nodiscard]] bool hasHighlight() const noexcept {
        return activity_ == Activity::Highlight;
    }

    /// Raises the mark to `level` if it is higher than what is there.
    void noteActivity(Activity level);
    /// Drops it back to None — the window has been looked at.
    void clearActivity();

    /// Counts one more line said here and not yet read; cleared with the mark.
    void noteUnreadLine();
    [[nodiscard]] int unreadLines() const noexcept { return unreadLines_; }

    void focusInput();

    /// Whether we are an IRC operator on this window's network, which adds
    /// the operator section to its nick menus.
    void setOper(bool oper);

    /// Replaces what is in the edit box with `text`, caret at the end, for
    /// a command the user is to finish.
    void draftInput(const QString& text);

    /// Drops `text` into the edit box at the caret, spaced off whatever is
    /// already there, and puts the focus back. What an upload does with the
    /// link it got.
    void insertIntoInput(const QString& text);

signals:
    void inputSubmitted(const QString& target, const QString& text);
    void linkActivated(const QString& url);
    void queryRequested(const QString& nick);
    void whoisRequested(const QString& nick);

    /// A member-list command carrying this window's channel as its target, so
    /// the main window can run it through the command table unchanged.
    void nickCommand(const QString& target, const QString& name, const QString& rest);

    void activityChanged();

    /// The user asked for a new topic on `target`.
    void topicChangeRequested(const QString& target, const QString& topic);

    /// A channel's scrollback was double-clicked: the cue for its ban list.
    void banListRequested(const QString& channel);

    /// The user pressed the window's own close mark.
    void leaveRequested(const QString& target);

    /// A picture was pasted into this window's edit box.
    void imagePasted(const QImage& image);

    /// The scrollback's right-click menu is about to open; see
    /// ChatView::contextMenuAboutToShow.
    void contextMenuAboutToShow(const QString& target, QMenu* menu);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    WindowKind kind_;
    QString target_;
    ServerConnection* server_ = nullptr;

    QLabel* topicLabel_ = nullptr;
    QToolButton* topicEdit_ = nullptr;
    QString topic_;  ///< The full topic, unelided, to seed the editor with.
    Theme theme_;    ///< Kept for the frame, which is painted rather than styled.
    bool frontmost_ = false;
    bool oper_ = false;
    ChatView* chatView_ = nullptr;
    NickListView* nickList_ = nullptr;
    InputBox* input_ = nullptr;
    QSplitter* splitter_ = nullptr;

    Activity activity_ = Activity::None;
    int unreadLines_ = 0;
    PanelOpacity panelOpacity_;  ///< 100 = solid; carried across theme changes.
};

}  // namespace miracle::gui
