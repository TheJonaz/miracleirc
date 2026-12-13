// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/banlistdialog.h"

#include <QDateTime>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace miracle::gui {

BanListDialog::BanListDialog(const QString& channel, bool exceptions, QWidget* parent)
    : QDialog(parent), channel_(channel), hasExceptions_(exceptions) {
    setWindowTitle(tr("%1 — Bans").arg(channel));
    setAttribute(Qt::WA_DeleteOnClose);
    resize(620, 420);

    tabs_ = new QTabWidget(this);
    tabs_->addTab(buildPage('b', bans_), tr("Bans (+b)"));
    if (hasExceptions_) {
        tabs_->addTab(buildPage('e', exceptions_), tr("Exceptions (+e)"));
    }

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    QPushButton* refresh = buttons->addButton(tr("Re&fresh"), QDialogButtonBox::ActionRole);
    connect(refresh, &QPushButton::clicked, this, [this]() {
        emit listRequested(channel_, 'b');
        if (hasExceptions_) {
            emit listRequested(channel_, 'e');
        }
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(tabs_, 1);
    layout->addWidget(buttons);
}

QWidget* BanListDialog::buildPage(char mode, Page& page) {
    auto* widget = new QWidget(this);

    page.tree = new QTreeWidget(widget);
    page.tree->setColumnCount(3);
    page.tree->setHeaderLabels({tr("Mask"), tr("Set by"), tr("Date")});
    page.tree->setRootIsDecorated(false);
    page.tree->setUniformRowHeights(true);
    page.tree->setSortingEnabled(true);
    page.tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    page.tree->sortByColumn(2, Qt::DescendingOrder);  // newest first
    page.tree->header()->setStretchLastSection(true);
    page.tree->setColumnWidth(0, 260);
    page.tree->setColumnWidth(1, 150);

    page.status = new QLabel(widget);

    page.input = new QLineEdit(widget);
    page.input->setPlaceholderText(mode == 'b' ? tr("Ban mask, e.g. *!*@some.host")
                                               : tr("Exception mask, e.g. *!*@friend.host"));
    page.add = new QPushButton(tr("&Add"), widget);
    page.remove = new QPushButton(tr("&Remove"), widget);
    page.remove->setEnabled(false);

    const QString sign = QString(QChar::fromLatin1(mode));
    const auto add = [this, &page, sign]() {
        const QString mask = page.input->text().trimmed();
        if (mask.isEmpty() || !canEdit_) {
            return;
        }
        emit modeRequested(channel_, QStringLiteral("+") + sign, {mask});
        page.input->clear();
    };
    connect(page.add, &QPushButton::clicked, this, add);
    connect(page.input, &QLineEdit::returnPressed, this, add);
    connect(page.remove, &QPushButton::clicked, this, [this, &page, sign]() {
        QStringList masks;
        for (const QTreeWidgetItem* item : page.tree->selectedItems()) {
            masks.append(item->text(0));
        }
        if (!masks.isEmpty() && canEdit_) {
            emit modeRequested(channel_, QStringLiteral("-") + sign, masks);
        }
    });
    connect(page.tree, &QTreeWidget::itemSelectionChanged, this, [this, &page]() {
        page.remove->setEnabled(canEdit_ && !page.tree->selectedItems().isEmpty());
    });

    auto* row = new QHBoxLayout;
    row->addWidget(page.input, 1);
    row->addWidget(page.add);
    row->addWidget(page.remove);

    auto* layout = new QVBoxLayout(widget);
    layout->addWidget(page.tree, 1);
    layout->addWidget(page.status);
    layout->addLayout(row);
    return widget;
}

BanListDialog::Page* BanListDialog::pageFor(char mode) {
    if (mode == 'b') {
        return &bans_;
    }
    if (mode == 'e' && hasExceptions_) {
        return &exceptions_;
    }
    return nullptr;
}

void BanListDialog::beginList(char mode) {
    Page* page = pageFor(mode);
    if (page == nullptr) {
        return;
    }
    page->tree->clear();
    page->loading = true;
    updateStatus(mode);
}

void BanListDialog::addEntry(char mode, const QString& mask, const QString& setBy, qint64 when) {
    Page* page = pageFor(mode);
    if (page == nullptr) {
        return;
    }
    // A server that sends nick!user@host as the setter says more than anyone
    // needs; the nick is who did it.
    const QString who = setBy.section(QLatin1Char('!'), 0, 0);
    auto* item = new QTreeWidgetItem;
    item->setText(0, mask);
    item->setText(1, who);
    item->setToolTip(1, setBy);
    if (when > 0) {
        const QDateTime at = QDateTime::fromSecsSinceEpoch(when);
        item->setText(2, at.toString(QStringLiteral("yyyy-MM-dd HH:mm")));
    }
    page->tree->addTopLevelItem(item);
    updateStatus(mode);
}

void BanListDialog::endList(char mode) {
    Page* page = pageFor(mode);
    if (page == nullptr) {
        return;
    }
    page->loading = false;
    updateStatus(mode);
}

void BanListDialog::showError(char mode, const QString& text) {
    Page* page = pageFor(mode);
    if (page == nullptr) {
        return;
    }
    page->loading = false;
    page->status->setText(text);
}

void BanListDialog::setCanEdit(bool canEdit) {
    canEdit_ = canEdit;
    for (Page* page : {&bans_, &exceptions_}) {
        if (page->tree == nullptr) {
            continue;
        }
        page->input->setEnabled(canEdit);
        page->add->setEnabled(canEdit);
        page->remove->setEnabled(canEdit && !page->tree->selectedItems().isEmpty());
        page->input->setToolTip(canEdit ? QString() : tr("Only a channel operator can change this."));
    }
}

void BanListDialog::updateStatus(char mode) {
    Page* page = pageFor(mode);
    if (page == nullptr) {
        return;
    }
    const int count = page->tree->topLevelItemCount();
    if (page->loading) {
        page->status->setText(tr("Loading… %1 so far").arg(count));
        return;
    }
    if (mode == 'b') {
        page->status->setText(count == 0 ? tr("No bans.")
                              : count == 1 ? tr("One ban.")
                                           : tr("%1 bans.").arg(count));
    } else {
        page->status->setText(count == 0 ? tr("No exceptions.")
                              : count == 1 ? tr("One exception.")
                                           : tr("%1 exceptions.").arg(count));
    }
}

}  // namespace miracle::gui
