// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/inputbox.h"

#include <QApplication>
#include <QClipboard>
#include <QKeyEvent>
#include <QPainter>

#include "miracle/format.h"

namespace miracle::gui {
namespace {

/// The maximum number of lines kept for arrow-key recall. Generous, because
/// the cost is a few kilobytes and the annoyance of losing a long command is
/// out of proportion to it.
constexpr int kHistoryLimit = 500;

bool isNickCharacter(QChar c) {
    // RFC 2812's nick grammar plus the special characters networks allow.
    return c.isLetterOrNumber() || QStringLiteral("[]\\`_^{|}-").contains(c);
}

}  // namespace

InputBox::InputBox(QWidget* parent) : QLineEdit(parent) {
    setPlaceholderText(tr("Type a message, or /help"));
    connect(this, &QLineEdit::textEdited, this, [this]() { resetCompletion(); });
}

void InputBox::setCompletionSource(std::function<QStringList()> source) {
    completionSource_ = std::move(source);
}

void InputBox::setCompletionSuffix(QString suffix) {
    completionSuffix_ = std::move(suffix);
}

bool InputBox::focusNextPrevChild(bool next) {
    static_cast<void>(next);
    return false;
}

void InputBox::paintEvent(QPaintEvent* event) {
    // Source with a fully transparent fill: it punches a hole rather than
    // painting a colour, and QLineEdit then draws its panel — Base, carrying
    // whatever alpha the opacity setting left on it — onto that hole. One
    // layer of tint, over the desktop, instead of a blend onto the frame.
    QPainter painter(this);
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(event->rect(), Qt::transparent);
    painter.end();

    QLineEdit::paintEvent(event);
}

void InputBox::keyPressEvent(QKeyEvent* event) {
    switch (event->key()) {
        case Qt::Key_Return:
        case Qt::Key_Enter:
            submit();
            return;

        case Qt::Key_Up:
            recallHistory(-1);
            return;

        case Qt::Key_Down:
            recallHistory(1);
            return;

        case Qt::Key_Tab:
            completeNick(false);
            return;

        case Qt::Key_Backtab:
            completeNick(true);
            return;

        default:
            break;
    }

    if (event->matches(QKeySequence::Paste)) {
        const QImage image = QApplication::clipboard()->image();
        if (!image.isNull()) {
            emit imagePasted(image);
            return;
        }
    }

    if (event->modifiers().testFlag(Qt::ControlModifier)) {
        // The formatting shortcuts every IRC client has shared for thirty
        // years. They insert the control code literally, so what the user
        // sees while typing is what goes on the wire.
        switch (event->key()) {
            case Qt::Key_B: insertControlCode(ctrl::kBold); return;
            case Qt::Key_K: insertControlCode(ctrl::kColor); return;
            case Qt::Key_U: insertControlCode(ctrl::kUnderline); return;
            case Qt::Key_I: insertControlCode(ctrl::kItalic); return;
            case Qt::Key_R: insertControlCode(ctrl::kReverse); return;
            case Qt::Key_O: insertControlCode(ctrl::kReset); return;
            default: break;
        }
    }

    QLineEdit::keyPressEvent(event);
}

void InputBox::submit() {
    const QString line = text();
    if (line.isEmpty()) {
        return;
    }

    // Consecutive duplicates are not worth a history slot.
    if (history_.isEmpty() || history_.constLast() != line) {
        history_.append(line);
        while (history_.size() > kHistoryLimit) {
            history_.removeFirst();
        }
    }
    historyIndex_ = history_.size();
    draft_.clear();

    clear();
    resetCompletion();
    emit submitted(line);
}

void InputBox::recallHistory(int direction) {
    if (history_.isEmpty()) {
        return;
    }

    // Stepping off the end of history restores whatever was being typed,
    // rather than leaving the box holding the oldest command.
    if (historyIndex_ == history_.size()) {
        draft_ = text();
    }

    const int next = historyIndex_ + direction;
    if (next < 0 || next > history_.size()) {
        return;
    }

    historyIndex_ = next;
    setText(historyIndex_ == history_.size() ? draft_ : history_.at(historyIndex_));
    setCursorPosition(text().size());
    resetCompletion();
}

void InputBox::completeNick(bool backwards) {
    if (!completionSource_) {
        return;
    }

    if (!completing_) {
        const QString line = text();
        int end = cursorPosition();
        int start = end;
        while (start > 0 && isNickCharacter(line.at(start - 1))) {
            --start;
        }
        if (start == end) {
            return;
        }

        const QString stem = line.mid(start, end - start);
        completionMatches_.clear();
        for (const QString& candidate : completionSource_()) {
            if (candidate.startsWith(stem, Qt::CaseInsensitive)) {
                completionMatches_.append(candidate);
            }
        }
        if (completionMatches_.isEmpty()) {
            return;
        }

        completing_ = true;
        completionStart_ = start;
        completionLength_ = end - start;
        completionIndex_ = backwards ? completionMatches_.size() - 1 : 0;
    } else {
        const int count = completionMatches_.size();
        completionIndex_ = (completionIndex_ + (backwards ? -1 : 1) + count) % count;
    }

    QString replacement = completionMatches_.at(completionIndex_);
    if (completionStart_ == 0) {
        replacement += completionSuffix_;
    }

    QString line = text();
    line.replace(completionStart_, completionLength_, replacement);
    completionLength_ = static_cast<int>(replacement.size());

    // Set the text without going through textEdited, which would clear the
    // cycling state we are in the middle of using.
    const bool wasCompleting = completing_;
    blockSignals(true);
    setText(line);
    blockSignals(false);
    completing_ = wasCompleting;
    setCursorPosition(completionStart_ + completionLength_);
}

void InputBox::insertControlCode(char code) {
    insert(QString(QChar::fromLatin1(code)));
}

void InputBox::resetCompletion() {
    completing_ = false;
    completionMatches_.clear();
}

}  // namespace miracle::gui
