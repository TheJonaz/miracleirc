// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QAbstractListModel>
#include <QDateTime>
#include <QString>

#include <deque>

namespace miracle::mobile {

/// One window's scrollback, for a ListView. Each line arrives already turned
/// into HTML, so the view only has to lay it out.
class MessageModel : public QAbstractListModel {
    Q_OBJECT

public:
    enum class Kind { Message, Own, Action, Notice, Event, Server, Error };
    Q_ENUM(Kind)

    struct Line {
        QDateTime time;
        Kind kind = Kind::Message;
        QString html;  ///< The whole line as displayed, nick and all.
        bool highlight = false;
    };

    enum Role { TimeRole = Qt::UserRole + 1, KindRole, HtmlRole, HighlightRole };

    explicit MessageModel(QObject* parent = nullptr);

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    void append(Line line);
    Q_INVOKABLE void clear();

    /// Lines kept before the oldest go. A phone has less memory to spare
    /// than a desktop, and nobody scrolls back thousands of lines on one.
    static constexpr int kLimit = 2000;

private:
    std::deque<Line> lines_;
};

}  // namespace miracle::mobile
