// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/chatwindow.h"

#include "miracle/format.h"
#include "miracle/gui/nicklistview.h"

#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QLineEdit>
#include <QListWidget>
#include <QShortcut>
#include <QSplitter>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace miracle::gui {

ChatWindow::ChatWindow(WindowKind kind, QString target, QWidget* parent)
    : QWidget(parent), kind_(kind), target_(std::move(target)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(1, 1, 1, 1);  // room for the frontmost line
    layout->setSpacing(2);

    if (kind_ == WindowKind::Channel) {
        topicLabel_ = new QLabel(this);
        topicLabel_->setTextFormat(Qt::PlainText);
        topicLabel_->setContentsMargins(6, 3, 6, 3);
        // A long topic must not be allowed to widen the window; elide it and
        // put the whole thing in the tooltip.
        topicLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);

        // The topic is also where you change it from: a cog at the end of the
        // line, rather than remembering that /topic takes the whole new text
        // and retyping what is already there.
        topicEdit_ = new QToolButton(this);
        topicEdit_->setText(QStringLiteral("\u2699"));
        topicEdit_->setToolTip(tr("Change the topic"));
        topicEdit_->setAutoRaise(true);
        topicEdit_->setFocusPolicy(Qt::NoFocus);
        connect(topicEdit_, &QToolButton::clicked, this, &ChatWindow::promptTopic);

        // And the way out, beside it: leaving a channel should not mean
        // remembering that the command for it is /part.
        auto* leave = new QToolButton(this);
        leave->setText(QStringLiteral("\u2715"));
        leave->setToolTip(tr("Leave %1 and close this window").arg(target_));
        leave->setAutoRaise(true);
        leave->setFocusPolicy(Qt::NoFocus);
        connect(leave, &QToolButton::clicked, this,
                [this]() { emit leaveRequested(target_); });

        auto* topicRow = new QHBoxLayout;
        topicRow->setContentsMargins(0, 0, 0, 0);
        topicRow->setSpacing(2);
        topicRow->addWidget(topicLabel_, 1);
        topicRow->addWidget(topicEdit_);
        topicRow->addWidget(leave);
        layout->addLayout(topicRow);
    }

    chatView_ = new ChatView(this);
    input_ = new InputBox(this);

    if (kind_ == WindowKind::Channel) {
        splitter_ = new QSplitter(Qt::Horizontal, this);
        nickList_ = new NickListView(splitter_);
        splitter_->addWidget(chatView_);
        splitter_->addWidget(nickList_);
        splitter_->setStretchFactor(0, 1);
        splitter_->setStretchFactor(1, 0);
        splitter_->setSizes({600, 150});
        layout->addWidget(splitter_, 1);

        input_->setCompletionSource([this]() { return nickList_->nicks(); });

        connect(nickList_, &NickListView::queryRequested, this, &ChatWindow::queryRequested);
        connect(nickList_, &NickListView::whoisRequested, this, &ChatWindow::whoisRequested);
        connect(nickList_, &NickListView::nickActivated, this, &ChatWindow::queryRequested);
        connect(nickList_, &NickListView::commandRequested, this,
                [this](const QString& name, const QString& rest) {
                    emit nickCommand(target_, name, rest);
                });
        connect(nickList_, &NickListView::draftRequested, this, &ChatWindow::draftInput);
    } else {
        layout->addWidget(chatView_, 1);
    }

    layout->addWidget(input_);

    // Find in the scrollback, bound at the window so it works while the edit
    // box has focus (which it almost always does).
    auto* find = new QShortcut(QKeySequence::Find, this);
    find->setContext(Qt::WidgetWithChildrenShortcut);
    connect(find, &QShortcut::activated, this, [this]() { chatView_->promptFind(); });
    auto* findNext = new QShortcut(QKeySequence::FindNext, this);
    findNext->setContext(Qt::WidgetWithChildrenShortcut);
    connect(findNext, &QShortcut::activated, this, [this]() { chatView_->findAgain(); });

    connect(input_, &InputBox::imagePasted, this, &ChatWindow::imagePasted);
    connect(input_, &InputBox::submitted, this, [this](const QString& text) {
        emit inputSubmitted(target_, text);
    });
    connect(chatView_, &ChatView::nickMenuRequested, this,
            [this](const QString& nick, const QPoint& where) {
                QMenu menu(this);
                // The member list knows their host, if they are still here.
                const QString mask = nickList_ != nullptr ? nickList_->maskFor(nick) : nick;
                populateNickMenu(
                    menu, nick, mask, [this](const QString& who) { emit queryRequested(who); },
                    [this](const QString& who) { emit whoisRequested(who); },
                    [this](const QString& name, const QString& rest) {
                        emit nickCommand(target_, name, rest);
                    },
                    oper_ ? std::function<void(const QString&)>(
                                [this](const QString& text) { draftInput(text); })
                          : std::function<void(const QString&)>());
                menu.exec(where);
            });
    connect(chatView_, &ChatView::contextMenuAboutToShow, this,
            [this](QMenu* menu) { emit contextMenuAboutToShow(target_, menu); });
    connect(chatView_, &ChatView::linkActivated, this, &ChatWindow::linkActivated);
    connect(chatView_, &ChatView::clicked, this, &ChatWindow::focusInput);
    connect(chatView_, &ChatView::doubleClicked, this, [this]() {
        if (kind_ == WindowKind::Channel) {
            emit banListRequested(target_);
        }
    });

    setFocusProxy(input_);
}

void ChatWindow::setTheme(const Theme& theme) {
    theme_ = theme;
    chatView_->setTheme(theme);
    if (nickList_ != nullptr) {
        nickList_->setTheme(theme);
    }
    input_->setFont(theme.font);

    // The edit box needs its colours spelled out from the theme, not left to
    // the application palette. setPanelOpacity gives it a palette of its own
    // so it can carry an alpha, and a widget with its own palette stops
    // following later application-wide changes — and MainWindow::setTheme
    // reaches the windows before it sets that application palette. Without
    // this the box would keep whatever colours happened to be resolved the
    // first time round, which for the status window is the default light grey.
    QPalette inputPalette = input_->palette();
    inputPalette.setColor(QPalette::Base, theme.background);
    inputPalette.setColor(QPalette::Text, theme.foreground);
    inputPalette.setColor(QPalette::PlaceholderText, theme.dim);
    input_->setPalette(inputPalette);

    if (topicLabel_ != nullptr) {
        QPalette palette = topicLabel_->palette();
        palette.setColor(QPalette::WindowText, theme.dim);
        topicLabel_->setPalette(palette);
        topicLabel_->setFont(theme.font);
    }

    // A theme change resets the panel backgrounds to opaque; re-apply the
    // remembered translucency on top.
    setPanelOpacity(panelOpacity_);
}

void ChatWindow::setPanelOpacity(PanelOpacity opacity) {
    panelOpacity_ = opacity;
    const auto alphaOf = [](int percent) { return std::clamp(percent, 0, 100) * 255 / 100; };
    chatView_->setBackgroundAlpha(alphaOf(panelOpacity_.chat));

    // The edit box and member list take their background from QPalette::Base;
    // dropping its alpha lets them show through when the window is translucent.
    // Neither may claim to paint every pixel: a list view paints only its rows
    // and the edit box only its panel, so on that claim Qt skips the erase and
    // the text that was there before stays on screen under the new text.
    const auto translucentBase = [](QWidget* widget, QWidget* paintTarget, int alpha) {
        QPalette palette = widget->palette();
        QColor base = palette.color(QPalette::Base);
        base.setAlpha(alpha);
        palette.setColor(QPalette::Base, base);
        widget->setPalette(palette);
        paintTarget->setAttribute(Qt::WA_OpaquePaintEvent, false);
        paintTarget->setAutoFillBackground(true);
    };
    // The edit box belongs to the scrollback: they are one window, and a
    // see-through chat with a solid box under it reads as a mistake.
    translucentBase(input_, input_, alphaOf(panelOpacity_.chat));
    // The member list paints its own background rather than taking a palette
    // alpha: it has to composite with Source to get through the frame.
    if (nickList_ != nullptr) {
        nickList_->setBackgroundAlpha(alphaOf(panelOpacity_.nickList));
    }

    // Nothing underneath a translucent panel may paint an opaque backdrop, or
    // the panel's alpha blends onto that rather than onto what is behind the
    // window, and the panel comes out solid. The scrollback gets away with it
    // because it composites its background with Source, replacing the pixels
    // outright; the member list and the edit box paint the ordinary way, so
    // the window carrying them has to keep out of it. The frame the window
    // sits in is dealt with where MainWindow makes it.
    setAutoFillBackground(false);
    setAttribute(Qt::WA_OpaquePaintEvent, false);
}

void ChatWindow::appendLine(ChatLine line) {
    chatView_->appendLine(std::move(line));
}

void ChatWindow::setFrontmost(bool frontmost) {
    if (frontmost_ == frontmost) {
        return;
    }
    frontmost_ = frontmost;
    update();
}

void ChatWindow::paintEvent(QPaintEvent* event) {
    QWidget::paintEvent(event);
    if (!frontmost_) {
        return;  // the windows behind wear nothing, which is what makes the line read
    }
    // A single pixel, inside the edge, in the colour the theme already uses
    // to mean "this one". The layout keeps a one-pixel margin at all times,
    // so the line appearing does not move the text under it.
    QPainter painter(this);
    painter.setPen(QPen(theme_.selection, 1));
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
}

void ChatWindow::promptTopic() {
    // Seeded with the topic as it stands, so a small correction is a small
    // edit rather than retyping the whole line — which is what /topic asks
    // for and why nobody uses it for a fix.
    bool accepted = false;
    const QString changed =
        QInputDialog::getText(this, tr("Topic for %1").arg(target_), tr("Topic:"),
                              QLineEdit::Normal, topic_, &accepted);
    if (accepted && changed != topic_) {
        emit topicChangeRequested(target_, changed);
    }
}

void ChatWindow::setTopic(const QString& topic) {
    if (topicLabel_ == nullptr) {
        return;
    }
    topic_ = topic;
    // The label is plain text, so colour and bold codes are taken out rather
    // than shown as boxes; the editor still gets them, in topic_.
    const QString shown =
        QString::fromStdString(miracle::stripFormatting(topic.toStdString()));
    topicLabel_->setToolTip(shown);
    const QFontMetrics metrics(topicLabel_->font());
    topicLabel_->setText(
        metrics.elidedText(shown, Qt::ElideRight, std::max(50, topicLabel_->width() - 12)));
}

void ChatWindow::setUsers(const std::vector<User>& users, const PrefixMap& prefixes) {
    if (nickList_ != nullptr) {
        nickList_->setUsers(users, prefixes);
    }
}

void ChatWindow::noteActivity(Activity level) {
    // Only ever upwards. A mention that is then followed by a join must still
    // read as a mention: being named and not noticing is the failure users
    // actually care about.
    if (level <= activity_) {
        return;
    }
    activity_ = level;
    emit activityChanged();
}

void ChatWindow::clearActivity() {
    if (activity_ == Activity::None && unreadLines_ == 0) {
        return;
    }
    activity_ = Activity::None;
    unreadLines_ = 0;
    emit activityChanged();
}

void ChatWindow::noteUnreadLine() {
    ++unreadLines_;
    emit activityChanged();
}

void ChatWindow::insertIntoInput(const QString& text) {
    const QString existing = input_->text();
    const bool needsSpace = !existing.isEmpty() &&
                            !existing.at(input_->cursorPosition() > 0
                                             ? input_->cursorPosition() - 1
                                             : 0)
                                 .isSpace();
    input_->insert(needsSpace ? QLatin1Char(' ') + text : text);
    input_->setFocus();
}

void ChatWindow::focusInput() {
    input_->setFocus();
}

void ChatWindow::setOper(bool oper) {
    oper_ = oper;
    if (nickList_ != nullptr) {
        nickList_->setOper(oper);
    }
}

void ChatWindow::draftInput(const QString& text) {
    input_->setText(text);
    input_->setCursorPosition(static_cast<int>(text.size()));
    input_->setFocus();
}

}  // namespace miracle::gui
