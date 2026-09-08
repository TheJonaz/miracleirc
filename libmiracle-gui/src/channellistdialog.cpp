// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/channellistdialog.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace miracle::gui {

ChannelListDialog::ChannelListDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Channel List"));
    resize(560, 460);

    filter_ = new QLineEdit(this);
    filter_->setPlaceholderText(tr("Filter by name or topic"));
    filter_->setClearButtonEnabled(true);
    connect(filter_, &QLineEdit::textChanged, this, &ChannelListDialog::applyFilter);

    tree_ = new QTreeWidget(this);
    tree_->setColumnCount(3);
    tree_->setHeaderLabels({tr("Channel"), tr("Users"), tr("Topic")});
    tree_->setRootIsDecorated(false);
    tree_->setUniformRowHeights(true);
    tree_->setSortingEnabled(true);
    tree_->sortByColumn(1, Qt::DescendingOrder);  // busiest first
    tree_->header()->setStretchLastSection(true);
    tree_->setColumnWidth(0, 180);
    tree_->setColumnWidth(1, 60);
    // Double-click a row to join it.
    connect(tree_, &QTreeWidget::itemActivated, this,
            [this](QTreeWidgetItem* item, int) {
                if (item != nullptr) {
                    emit joinRequested(item->text(0));
                }
            });

    status_ = new QLabel(this);

    auto* buttons = new QDialogButtonBox(this);
    QPushButton* join = buttons->addButton(tr("Join"), QDialogButtonBox::AcceptRole);
    buttons->addButton(QDialogButtonBox::Close);
    connect(join, &QPushButton::clicked, this, &ChannelListDialog::joinSelected);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::hide);
    // Accept role would close the dialog; joining should not, so it is wired
    // directly and the box's accepted() is left unconnected.

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(filter_);
    layout->addWidget(tree_, 1);
    layout->addWidget(status_);
    layout->addWidget(buttons);
}

void ChannelListDialog::beginList() {
    tree_->setSortingEnabled(false);
    tree_->clear();
    count_ = 0;
    loading_ = true;
    updateStatus();
}

void ChannelListDialog::addChannel(const QString& name, int users, const QString& topic) {
    auto* item = new QTreeWidgetItem(tree_);
    item->setText(0, name);
    // An int in the display role sorts numerically, so "9" does not sort after
    // "1000" the way the strings would.
    item->setData(1, Qt::DisplayRole, users);
    item->setText(2, topic);
    item->setToolTip(2, topic);
    ++count_;
    // Re-apply the current filter to the new row rather than leaving it shown
    // when a filter is active.
    if (!filter_->text().isEmpty()) {
        const QString needle = filter_->text();
        const bool match = name.contains(needle, Qt::CaseInsensitive) ||
                           topic.contains(needle, Qt::CaseInsensitive);
        item->setHidden(!match);
    }
    if (count_ % 64 == 0) {
        updateStatus();
    }
}

void ChannelListDialog::endList() {
    loading_ = false;
    tree_->setSortingEnabled(true);
    tree_->sortByColumn(1, Qt::DescendingOrder);
    updateStatus();
}

void ChannelListDialog::applyFilter() {
    const QString needle = filter_->text();
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* item = tree_->topLevelItem(i);
        const bool match = needle.isEmpty() ||
                           item->text(0).contains(needle, Qt::CaseInsensitive) ||
                           item->text(2).contains(needle, Qt::CaseInsensitive);
        item->setHidden(!match);
    }
    updateStatus();
}

void ChannelListDialog::joinSelected() {
    if (QTreeWidgetItem* item = tree_->currentItem()) {
        emit joinRequested(item->text(0));
    }
}

void ChannelListDialog::updateStatus() {
    if (loading_) {
        status_->setText(tr("Loading… %n channel(s)", nullptr, count_));
        return;
    }
    // When a filter hides rows, say how many of the total are showing.
    int shown = 0;
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        if (!tree_->topLevelItem(i)->isHidden()) {
            ++shown;
        }
    }
    if (shown == count_) {
        status_->setText(tr("%n channel(s)", nullptr, count_));
    } else {
        status_->setText(tr("%1 of %2 channels").arg(shown).arg(count_));
    }
}

}  // namespace miracle::gui
