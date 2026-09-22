// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QListWidget>
#include <QStringList>

#include <functional>

#include "miracle/gui/theme.h"
#include "miracle/network.h"

class QMenu;

namespace miracle::gui {

/// Fills `menu` with everything a nick is good for: a query, a whois, the
/// op and voice modes, CTCP, a kick, a ban, an ignore.
///
/// Shared so that a nick in the scrollback offers exactly what the same nick
/// in the member list offers — two menus that drift apart are worse than one
/// that is slightly wrong. The caller supplies what to do, because the list
/// and the window reach the command table by different routes.
void populateNickMenu(QMenu& menu, const QString& nick,
                      const std::function<void(const QString&)>& query,
                      const std::function<void(const QString&)>& whois,
                      const std::function<void(const QString&, const QString&)>& command);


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

protected:
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    [[nodiscard]] QString nickAt(const QPoint& point) const;

    Theme theme_;
    int backgroundAlpha_ = 255;  ///< 255 = solid.
    QStringList nicks_;
};

}  // namespace miracle::gui
