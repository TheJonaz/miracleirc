// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QString>
#include <QWidget>

#include "miracle/gui/panelopacity.h"
#include "miracle/gui/chatview.h"
#include "miracle/gui/inputbox.h"
#include "miracle/gui/nicklistview.h"
#include "miracle/gui/theme.h"

class QLabel;
class QSplitter;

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

    /// Makes the window's panels — scrollback, edit box and member list —
    /// translucent at `percent` opacity (100 = solid). Re-applied after a theme
    /// change, which resets the backgrounds.
    void setPanelOpacity(PanelOpacity opacity);

    void appendLine(ChatLine line);

    void setTopic(const QString& topic);
    void setUsers(const std::vector<User>& users, const PrefixMap& prefixes);

    /// Marks the window as having unread traffic, for the tree and title bar.
    void setUnread(bool unread, bool highlight = false);
    [[nodiscard]] bool hasUnread() const noexcept { return unread_; }
    [[nodiscard]] bool hasHighlight() const noexcept { return highlight_; }

    void focusInput();

signals:
    void inputSubmitted(const QString& target, const QString& text);
    void linkActivated(const QString& url);
    void queryRequested(const QString& nick);
    void whoisRequested(const QString& nick);

    /// A member-list command carrying this window's channel as its target, so
    /// the main window can run it through the command table unchanged.
    void nickCommand(const QString& target, const QString& name, const QString& rest);

    void activityChanged();

private:
    WindowKind kind_;
    QString target_;
    ServerConnection* server_ = nullptr;

    QLabel* topicLabel_ = nullptr;
    ChatView* chatView_ = nullptr;
    NickListView* nickList_ = nullptr;
    InputBox* input_ = nullptr;
    QSplitter* splitter_ = nullptr;

    bool unread_ = false;
    bool highlight_ = false;
    PanelOpacity panelOpacity_;  ///< 100 = solid; carried across theme changes.
};

}  // namespace miracle::gui
