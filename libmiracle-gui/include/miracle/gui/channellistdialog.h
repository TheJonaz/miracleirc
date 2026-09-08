// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDialog>
#include <QString>

class QLineEdit;
class QTreeWidget;
class QLabel;

namespace miracle::gui {

/// The channel list, as mIRC shows it: a window listing every channel the
/// server returned, with its member count and topic, filterable by name or
/// topic, joined by double-clicking a row.
///
/// Modeless on purpose. A `/list` can take a while and return thousands of
/// rows, and there is no reason the rest of the client should be frozen while
/// they arrive or while the user reads them.
class ChannelListDialog : public QDialog {
    Q_OBJECT

public:
    explicit ChannelListDialog(QWidget* parent = nullptr);

    /// Empties the list and shows that a fetch is in progress.
    void beginList();
    /// Adds one channel (a 322 reply).
    void addChannel(const QString& name, int users, const QString& topic);
    /// Marks the fetch complete (a 323 reply), fixing the count in the header.
    void endList();

signals:
    void joinRequested(const QString& channel);

private:
    void applyFilter();
    void joinSelected();
    void updateStatus();

    QLineEdit* filter_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    QLabel* status_ = nullptr;
    bool loading_ = false;
    int count_ = 0;
};

}  // namespace miracle::gui
