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

    // Everything below is a slash command run against this list's channel. The
    // command table already knows how; the window supplies the channel.
    const auto command = [this, &menu](const QString& label, const QString& name,
                                       const QString& rest) {
        connect(menu.addAction(label), &QAction::triggered, this,
                [this, name, rest]() { emit commandRequested(name, rest); });
    };

    QMenu* ops = menu.addMenu(tr("Op/Voice"));
    const auto opCommand = [this, ops, nick](const QString& label, const QString& name) {
        connect(ops->addAction(label), &QAction::triggered, this,
                [this, name, nick]() { emit commandRequested(name, nick); });
    };
    opCommand(tr("Give &op"), QStringLiteral("op"));
    opCommand(tr("Take op"), QStringLiteral("deop"));
    opCommand(tr("Give &voice"), QStringLiteral("voice"));
    opCommand(tr("Take voice"), QStringLiteral("devoice"));

    QMenu* ctcp = menu.addMenu(tr("CTCP"));
    const auto ctcpCommand = [this, ctcp, nick](const QString& label, const QString& request) {
        connect(ctcp->addAction(label), &QAction::triggered, this,
                [this, nick, request]() {
                    emit commandRequested(QStringLiteral("ctcp"), nick + QLatin1Char(' ') + request);
                });
    };
    ctcpCommand(tr("Version"), QStringLiteral("VERSION"));
    ctcpCommand(tr("Time"), QStringLiteral("TIME"));
    ctcpCommand(tr("Ping"), QStringLiteral("PING"));

    menu.addSeparator();
    command(tr("&Kick"), QStringLiteral("kick"), nick);
    command(tr("&Ignore"), QStringLiteral("ignore"), nick);

    menu.exec(event->globalPos());
}

}  // namespace miracle::gui
