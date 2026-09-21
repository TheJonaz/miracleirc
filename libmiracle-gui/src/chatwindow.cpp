// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/chatwindow.h"

#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QShortcut>
#include <QSplitter>
#include <QVBoxLayout>

#include <algorithm>

namespace miracle::gui {

ChatWindow::ChatWindow(WindowKind kind, QString target, QWidget* parent)
    : QWidget(parent), kind_(kind), target_(std::move(target)) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);

    if (kind_ == WindowKind::Channel) {
        topicLabel_ = new QLabel(this);
        topicLabel_->setTextFormat(Qt::PlainText);
        topicLabel_->setContentsMargins(6, 3, 6, 3);
        // A long topic must not be allowed to widen the window; elide it and
        // put the whole thing in the tooltip.
        topicLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        layout->addWidget(topicLabel_);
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

    connect(input_, &InputBox::submitted, this, [this](const QString& text) {
        emit inputSubmitted(target_, text);
    });
    connect(chatView_, &ChatView::linkActivated, this, &ChatWindow::linkActivated);
    connect(chatView_, &ChatView::clicked, this, &ChatWindow::focusInput);

    setFocusProxy(input_);
}

void ChatWindow::setTheme(const Theme& theme) {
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

void ChatWindow::setTopic(const QString& topic) {
    if (topicLabel_ == nullptr) {
        return;
    }
    topicLabel_->setToolTip(topic);
    const QFontMetrics metrics(topicLabel_->font());
    topicLabel_->setText(
        metrics.elidedText(topic, Qt::ElideRight, std::max(50, topicLabel_->width() - 12)));
}

void ChatWindow::setUsers(const std::vector<User>& users, const PrefixMap& prefixes) {
    if (nickList_ != nullptr) {
        nickList_->setUsers(users, prefixes);
    }
}

void ChatWindow::setUnread(bool unread, bool highlight) {
    // A highlight is stickier than ordinary unread traffic: it survives until
    // the window is actually read, because being mentioned and not noticing
    // is the failure users care about.
    const bool changed = unread != unread_ || highlight != highlight_;
    unread_ = unread;
    highlight_ = unread ? (highlight_ || highlight) : false;
    if (changed) {
        emit activityChanged();
    }
}

void ChatWindow::focusInput() {
    input_->setFocus();
}

}  // namespace miracle::gui
