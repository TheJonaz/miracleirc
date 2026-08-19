// SPDX-License-Identifier: GPL-3.0-or-later

#include "mircale/gui/nicklistview.h"

#include <QContextMenuEvent>
#include <QMenu>

namespace mircale::gui {

NickListView::NickListView(QWidget* parent) : QListWidget(parent), theme_(Theme::dark()) {
    setUniformItemSizes(true);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    connect(this, &QListWidget::itemActivated, this, [this](QListWidgetItem* item) {
        emit nickActivated(item->data(Qt::UserRole).toString());
    });
}

void NickListView::setTheme(const Theme& theme) {
    theme_ = theme;
    setFont(theme.font);
    QPalette palette = this->palette();
    palette.setColor(QPalette::Base, theme.background);
    palette.setColor(QPalette::Text, theme.foreground);
    palette.setColor(QPalette::Highlight, theme.selection);
    palette.setColor(QPalette::HighlightedText, theme.selectionText);
    setPalette(palette);
}

void NickListView::setUsers(const std::vector<User>& users, const PrefixMap& prefixes) {
    const QString previous = currentItem() != nullptr
                                 ? currentItem()->data(Qt::UserRole).toString()
                                 : QString();

    clear();
    nicks_.clear();
    nicks_.reserve(static_cast<qsizetype>(users.size()));

    for (const User& user : users) {
        const QString nick = QString::fromStdString(user.nick);
        const char highest = prefixes.highest(user.prefixes);
        const QString shown =
            (highest != '\0' ? QString(QChar::fromLatin1(highest)) : QString()) + nick;

        auto* item = new QListWidgetItem(shown, this);
        item->setData(Qt::UserRole, nick);
        // Status is worth showing in weight as well as in the prefix — the
        // character alone is easy to miss in a long list.
        if (highest != '\0') {
            QFont bold = font();
            bold.setBold(true);
            item->setFont(bold);
        }
        item->setForeground(highest != '\0' ? theme_.ownNick : theme_.foreground);
        nicks_.append(nick);

        if (nick == previous) {
            setCurrentItem(item);
        }
    }
}

QStringList NickListView::nicks() const {
    return nicks_;
}

QString NickListView::nickAt(const QPoint& point) const {
    const QListWidgetItem* item = itemAt(point);
    return item != nullptr ? item->data(Qt::UserRole).toString() : QString();
}

void NickListView::contextMenuEvent(QContextMenuEvent* event) {
    const QString nick = nickAt(event->pos());
    if (nick.isEmpty()) {
        return;
    }

    QMenu menu(this);
    menu.addAction(nick)->setEnabled(false);
    menu.addSeparator();

    connect(menu.addAction(tr("Open &Query")), &QAction::triggered, this,
            [this, nick]() { emit queryRequested(nick); });
    connect(menu.addAction(tr("&Whois")), &QAction::triggered, this,
            [this, nick]() { emit whoisRequested(nick); });

    menu.exec(event->globalPos());
}

}  // namespace mircale::gui
