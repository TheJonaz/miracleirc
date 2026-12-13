// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDialog>
#include <QString>
#include <QStringList>

class QLabel;
class QLineEdit;
class QPushButton;
class QTabWidget;
class QTreeWidget;

namespace miracle::gui {

/// A channel's ban list, with its exception list (+e) on a second tab: what
/// double-clicking a channel's scrollback opens. Each entry shows its mask,
/// who set it and when; an op can remove entries or add one.
///
/// The lists are asked for when the window opens and again whenever a ban or
/// exception changes in the channel, so what it shows follows the channel
/// rather than going stale. Modeless, one per channel.
class BanListDialog : public QDialog {
    Q_OBJECT

public:
    /// `exceptions` says whether the network has +e at all; without it the
    /// second tab is left out rather than shown empty.
    BanListDialog(const QString& channel, bool exceptions, QWidget* parent = nullptr);

    [[nodiscard]] const QString& channel() const noexcept { return channel_; }

    /// Empties the list for `mode` ('b' or 'e') and shows that it is loading.
    void beginList(char mode);
    /// One entry (a 367 or 348 reply). `when` is seconds since the epoch, or
    /// 0 when the server did not say.
    void addEntry(char mode, const QString& mask, const QString& setBy, qint64 when);
    /// The list for `mode` is complete (368 or 349).
    void endList(char mode);
    /// The server refused to show a list — not an op on a network that hides
    /// it, typically. Said under the list.
    void showError(char mode, const QString& text);

    /// Whether we may change the lists; the buttons follow it.
    void setCanEdit(bool canEdit);

signals:
    /// Asks for a list again: `mode` is 'b' or 'e'.
    void listRequested(const QString& channel, char mode);
    /// Asks for a mode change, e.g. ("-b", {"*!*@a", "*!*@b"}).
    void modeRequested(const QString& channel, const QString& change, const QStringList& masks);

private:
    struct Page {
        QTreeWidget* tree = nullptr;
        QLabel* status = nullptr;
        QLineEdit* input = nullptr;
        QPushButton* add = nullptr;
        QPushButton* remove = nullptr;
        bool loading = false;
    };

    QWidget* buildPage(char mode, Page& page);
    Page* pageFor(char mode);
    void updateStatus(char mode);

    QString channel_;
    QTabWidget* tabs_ = nullptr;
    Page bans_;
    Page exceptions_;
    bool hasExceptions_ = false;
    bool canEdit_ = true;
};

}  // namespace miracle::gui
