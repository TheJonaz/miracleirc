// SPDX-License-Identifier: GPL-3.0-or-later

#include "messagemodel.h"

namespace miracle::mobile {

MessageModel::MessageModel(QObject* parent) : QAbstractListModel(parent) {}

int MessageModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(lines_.size());
}

QVariant MessageModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= rowCount()) {
        return {};
    }
    const Line& line = lines_.at(static_cast<std::size_t>(index.row()));
    switch (role) {
        case TimeRole: return line.time;
        case KindRole: return QVariant::fromValue(line.kind);
        case HtmlRole: return line.html;
        case HighlightRole: return line.highlight;
        default: return {};
    }
}

QHash<int, QByteArray> MessageModel::roleNames() const {
    return {{TimeRole, "time"}, {KindRole, "kind"}, {HtmlRole, "html"},
            {HighlightRole, "highlight"}};
}

void MessageModel::append(Line line) {
    if (static_cast<int>(lines_.size()) >= kLimit) {
        // Dropped in a batch rather than one per line, so a busy channel
        // does not shift the whole view on every message.
        const int drop = kLimit / 10;
        beginRemoveRows({}, 0, drop - 1);
        lines_.erase(lines_.begin(), lines_.begin() + drop);
        endRemoveRows();
    }
    const int row = static_cast<int>(lines_.size());
    beginInsertRows({}, row, row);
    lines_.push_back(std::move(line));
    endInsertRows();
}

void MessageModel::clear() {
    beginResetModel();
    lines_.clear();
    endResetModel();
}

}  // namespace miracle::mobile
