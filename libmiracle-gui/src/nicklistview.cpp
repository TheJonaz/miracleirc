// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/nicklistview.h"

#include <QContextMenuEvent>
#include <QMenu>
#include <QPainter>

#include <algorithm>

namespace miracle::gui {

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

void NickListView::setBackgroundAlpha(int alpha) {
    backgroundAlpha_ = std::clamp(alpha, 0, 255);
    const bool translucent = backgroundAlpha_ < 255;
    // The list fills every pixel it is given below, so it may claim opaque
    // paints while it is solid; a translucent panel must not, or the
    // compositor never sees through it.
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent, !translucent);
    viewport()->setAutoFillBackground(false);
    viewport()->update();
}

void NickListView::paintEvent(QPaintEvent* event) {
    // Source, not the default SourceOver: the fill replaces the pixels with
    // the background's own alpha instead of blending onto whatever the MDI
    // frame painted underneath, which is opaque and would leave the list
    // looking solid however low its opacity was set.
    QPainter painter(viewport());
    QColor background = theme_.background;
    background.setAlpha(backgroundAlpha_);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(event->rect(), background);
    painter.end();

    QListWidget::paintEvent(event);
}

void NickListView::setUsers(const std::vector<User>& users, const PrefixMap& prefixes) {
    const QString previous = currentItem() != nullptr
                                 ? currentItem()->data(Qt::UserRole).toString()
                                 : QString();

    clear();
    nicks_.clear();
    hosts_.clear();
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
        // Colour by rank. The mode letter behind the prefix says which rank
        // it is regardless of the character a given network chose for it:
        // owner and admin (q, a) are the operator/service tier and go purple;
        // op and halfop (o, h) are green; voice (v) is blue; a plain member
        // takes the window's own foreground, which is black in the mIRC
        // theme — the "not op, not voice" case.
        // A plain member takes their own per-nick colour when the theme has a
        // palette (NorthernIRC), otherwise the window foreground. Rank still
        // wins below: an op is gold, voice green, whatever their nick hashes to.
        QColor colour = theme_.nickPalette.isEmpty() ? theme_.foreground : theme_.nickColor(nick);
        if (highest != '\0') {
            switch (prefixes.modeForPrefix(highest)) {
                case 'q':
                case 'a': colour = theme_.nickOper; break;
                case 'o':
                case 'h': colour = theme_.nickOp; break;
                case 'v': colour = theme_.nickVoice; break;
                default:  colour = theme_.nickOp; break;  // an unknown elevated prefix
            }
        }
        // Away users recede: dimmed and italic, so who is actually around
        // reads at a glance without hunting.
        if (user.away) {
            colour = theme_.dim;
            QFont away = item->font();
            away.setItalic(true);
            item->setFont(away);
        }
        item->setForeground(colour);
        nicks_.append(nick);
        if (!user.host.empty()) {
            hosts_.insert(nick.toLower(), QString::fromStdString(user.host));
        }

        if (nick == previous) {
            setCurrentItem(item);
        }
    }
}

QStringList NickListView::nicks() const {
    return nicks_;
}

QString NickListView::maskFor(const QString& nick) const {
    const QString host = hosts_.value(nick.toLower());
    return host.isEmpty() ? nick : QStringLiteral("*!*@") + host;
}

QString NickListView::nickAt(const QPoint& point) const {
    const QListWidgetItem* item = itemAt(point);
    return item != nullptr ? item->data(Qt::UserRole).toString() : QString();
}

void populateNickMenu(QMenu& menu, const QString& nick, const QString& mask,
                      const std::function<void(const QString&)>& query,
                      const std::function<void(const QString&)>& whois,
                      const std::function<void(const QString&, const QString&)>& command,
                      const std::function<void(const QString&)>& draft) {
    menu.addAction(nick)->setEnabled(false);
    menu.addSeparator();

    QObject::connect(menu.addAction(NickListView::tr("Open &Query")), &QAction::triggered,
                     &menu, [query, nick]() { query(nick); });
    QObject::connect(menu.addAction(NickListView::tr("&Whois")), &QAction::triggered,
                     &menu, [whois, nick]() { whois(nick); });

    // Everything below is a slash command against the channel in hand. The
    // command table already knows how; the caller supplies the channel.
    const auto action = [&menu, command](QMenu* into, const QString& label, const QString& name,
                                         const QString& rest) {
        QObject::connect(into->addAction(label), &QAction::triggered, &menu,
                         [command, name, rest]() { command(name, rest); });
    };

    QMenu* ops = menu.addMenu(NickListView::tr("Op/Voice"));
    action(ops, NickListView::tr("Give &op"), QStringLiteral("op"), nick);
    action(ops, NickListView::tr("Take op"), QStringLiteral("deop"), nick);
    action(ops, NickListView::tr("Give &voice"), QStringLiteral("voice"), nick);
    action(ops, NickListView::tr("Take voice"), QStringLiteral("devoice"), nick);
    // Standing instructions rather than a mode now: the next time they join,
    // wherever the rule reaches. Made in the channel, so the rule is for
    // this channel, the way /autoop typed here would be.
    ops->addSeparator();
    action(ops, NickListView::tr("Auto-op %1").arg(mask), QStringLiteral("autoop"), mask);
    action(ops, NickListView::tr("Auto-voice %1").arg(mask), QStringLiteral("autovoice"), mask);

    QMenu* ctcp = menu.addMenu(NickListView::tr("CTCP"));
    for (const char* request : {"VERSION", "TIME", "PING"}) {
        const QString name = QString::fromLatin1(request);
        action(ctcp, name.at(0) + name.mid(1).toLower(), QStringLiteral("ctcp"),
               nick + QLatin1Char(' ') + name);
    }

    menu.addSeparator();
    action(&menu, NickListView::tr("&Kick"), QStringLiteral("kick"), nick);
    action(&menu, NickListView::tr("&Ban"), QStringLiteral("ban"), nick);
    action(&menu, NickListView::tr("Kick and ban"), QStringLiteral("kickban"), nick);
    action(&menu, NickListView::tr("&Ignore"), QStringLiteral("ignore"), nick);

    if (draft) {
        // A server ban is on user@host; *!*@host is the channel ban's shape.
        // Without a host, the nick: ratbox and Unreal both look it up.
        const QString ban = mask.startsWith(QStringLiteral("*!*@")) ? mask.mid(2) : nick;
        QMenu* oper = menu.addMenu(NickListView::tr("O&per"));
        const auto drafted = [&menu, &draft](QMenu* into, const QString& label,
                                             const QString& text) {
            QObject::connect(into->addAction(label), &QAction::triggered, &menu,
                             [draft, text]() { draft(text); });
        };
        drafted(oper, NickListView::tr("&Kill..."), QStringLiteral("/kill %1 ").arg(nick));
        drafted(oper, NickListView::tr("K-line %1...").arg(ban),
                QStringLiteral("/kline %1 ").arg(ban));
        drafted(oper, NickListView::tr("G-line %1...").arg(ban),
                QStringLiteral("/gline %1 ").arg(ban));
        drafted(oper, NickListView::tr("&Shun %1...").arg(ban),
                QStringLiteral("/shun %1 ").arg(ban));
        drafted(oper, NickListView::tr("&Temporary shun..."),
                QStringLiteral("/tempshun %1 ").arg(nick));
        oper->addSeparator();
        drafted(oper, NickListView::tr("Force &part..."),
                QStringLiteral("/sapart %1 ").arg(nick));
        drafted(oper, NickListView::tr("Force &join..."),
                QStringLiteral("/sajoin %1 #").arg(nick));
        drafted(oper, NickListView::tr("Change &nick..."),
                QStringLiteral("/sanick %1 ").arg(nick));
        drafted(oper, NickListView::tr("Change &host..."),
                QStringLiteral("/chghost %1 ").arg(nick));
        oper->addSeparator();
        drafted(oper, NickListView::tr("Admin K-line %1...").arg(ban),
                QStringLiteral("/adminkline %1 ").arg(ban));
        oper->addSeparator();
        QObject::connect(oper->addAction(NickListView::tr("&Address (USERIP)")),
                         &QAction::triggered, &menu,
                         [command, nick]() { command(QStringLiteral("userip"), nick); });
    }
}

void NickListView::contextMenuEvent(QContextMenuEvent* event) {
    const QString nick = nickAt(event->pos());
    if (nick.isEmpty()) {
        return;
    }

    QMenu menu(this);
    populateNickMenu(
        menu, nick, maskFor(nick), [this](const QString& who) { emit queryRequested(who); },
        [this](const QString& who) { emit whoisRequested(who); },
        [this](const QString& name, const QString& rest) { emit commandRequested(name, rest); },
        oper_ ? std::function<void(const QString&)>(
                    [this](const QString& text) { emit draftRequested(text); })
              : std::function<void(const QString&)>());
    menu.exec(event->globalPos());
}

}  // namespace miracle::gui
