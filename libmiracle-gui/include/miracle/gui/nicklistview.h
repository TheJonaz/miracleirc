// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QHash>
#include <QListWidget>
#include <QStringList>

#include <functional>

#include "miracle/gui/theme.h"
#include "miracle/network.h"

class QMenu;

namespace miracle::gui {

/// Fills `menu` with everything a nick is good for: a query, a whois, the
/// op and voice modes and the standing auto-op and auto-voice, CTCP, a kick,
/// a ban, an ignore.
///
/// Shared so that a nick in the scrollback offers exactly what the same nick
/// in the member list offers — two menus that drift apart are worse than one
/// that is slightly wrong. The caller supplies what to do, because the list
/// and the window reach the command table by different routes.
///
/// `mask` is what the auto-op and auto-voice rules are made for: `*!*@host`
/// when the host is known, since the host is what a rule should follow, and
/// the bare nick when it is not.
///
/// `draft`, given only while we are an IRC operator, adds an Oper section
/// whose entries put a /kill or a ban in the edit box to be finished — a
/// reason and a duration are the operator's to write, and a ban sent from
/// one click is a ban sent by mistake.
void populateNickMenu(QMenu& menu, const QString& nick, const QString& mask,
                      const std::function<void(const QString&)>& query,
                      const std::function<void(const QString&)>& whois,
                      const std::function<void(const QString&, const QString&)>& command,
                      const std::function<void(const QString&)>& draft = {});


/// The channel member list.
///
/// Ordering is not decided here: Channel::sortUsers() already ranks members
/// by the network's own PREFIX ordering, and re-sorting in the view would
/// mean duplicating that knowledge somewhere it does not belong.
class NickListView : public QListWidget {
    Q_OBJECT

public:
    explicit NickListView(QWidget* parent = nullptr);

    void setTheme(const Theme& theme);

    /// How solid the list paints, 0-255. Like the scrollback it composites
    /// its own background with Source rather than blending, so the frame the
    /// window sits in cannot show through as a solid backdrop.
    void setBackgroundAlpha(int alpha);

    /// Replaces the whole list. Cheap enough at channel sizes, and it avoids
    /// an incremental path that could drift out of step with the model.
    void setUsers(const std::vector<User>& users, const PrefixMap& prefixes);

    [[nodiscard]] QStringList nicks() const;

    /// `*!*@host` for someone in the list whose host the server has told us,
    /// otherwise the nick itself — the narrowest thing a rule can follow.
    [[nodiscard]] QString maskFor(const QString& nick) const;

    /// Whether the menu carries the operator section.
    void setOper(bool oper) noexcept { oper_ = oper; }

protected:
    void paintEvent(QPaintEvent* event) override;

signals:
    void nickActivated(const QString& nick);
    void queryRequested(const QString& nick);
    void whoisRequested(const QString& nick);

    /// A context-menu action that maps to a slash command: `name` is the
    /// command (op, kick, ignore...) and `rest` its arguments (the nick, and
    /// more for CTCP). The window that owns this list adds the channel and
    /// hands it to the command table, so the menu owns no protocol knowledge.
    void commandRequested(const QString& name, const QString& rest);

    /// Text for the edit box, to be finished and sent by hand.
    void draftRequested(const QString& text);

protected:
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    [[nodiscard]] QString nickAt(const QPoint& point) const;

    Theme theme_;
    int backgroundAlpha_ = 255;  ///< 255 = solid.
    QStringList nicks_;
    QHash<QString, QString> hosts_;  ///< Nick, folded to lower case, → host.
    bool oper_ = false;
};

}  // namespace miracle::gui
