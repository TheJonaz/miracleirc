// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDialog>
#include <QList>
#include <QString>
#include <QStringList>

#include <cstdint>

class QLineEdit;
class QListWidget;
class QSpinBox;
class QCheckBox;
class QPlainTextEdit;

namespace miracle::gui {

/// One saved network in the server list: where to dial, who to be there, what
/// to join, and what to run on connect. The perform lines are commands typed
/// as in the edit box (e.g. "/msg NickServ IDENTIFY ...").
struct ServerEntry {
    QString name;
    QString host;
    std::uint16_t port = 6697;
    bool tls = true;
    QString nick;      ///< Optional; empty uses the client's default.
    QString alternative;  ///< Optional second nick, for when the first is taken.
    QString realName;     ///< Optional; empty keeps the client's.
    QString user;         ///< The ident/user field; a bouncer often reads the network from it.
    QString login;     ///< SASL account or the user half of a server password.
    QString password;
    bool sasl = false;
    QStringList channels;         ///< Autojoin.
    QStringList connectCommands;  ///< Raw lines sent at connect, before registration.
    QStringList perform;          ///< Commands run once registered.

    /// The saved networks, in the order they were saved. The server list and
    /// the Connect dialog read and write the one list, so a network saved in
    /// either is there in both.
    [[nodiscard]] static QList<ServerEntry> loadAll();
    static void saveAll(const QList<ServerEntry>& entries);
};

/// mIRC's server list, curated by hand: a list of saved networks on the left
/// and the selected one's settings on the right, with Add / Remove and a
/// Connect that opens the chosen one. Entries persist in QSettings.
class ServerListDialog : public QDialog {
    Q_OBJECT

public:
    explicit ServerListDialog(QWidget* parent = nullptr);

    /// True when the user pressed Connect (not merely closed): the caller
    /// should open selectedEntry().
    [[nodiscard]] bool shouldConnect() const noexcept { return connect_; }
    [[nodiscard]] ServerEntry selectedEntry() const;

private:
    void rebuildList();
    void showEntry(int index);   ///< Populate the form from entries_[index].
    void commitForm();           ///< Write the form back into the current entry.
    void addEntry();
    void removeEntry();

    QList<ServerEntry> entries_;
    int current_ = -1;
    bool connect_ = false;

    QListWidget* list_ = nullptr;
    QLineEdit* name_ = nullptr;
    QLineEdit* host_ = nullptr;
    QSpinBox* port_ = nullptr;
    QCheckBox* ssl_ = nullptr;
    QLineEdit* nick_ = nullptr;
    QLineEdit* login_ = nullptr;
    QLineEdit* password_ = nullptr;
    QCheckBox* sasl_ = nullptr;
    QLineEdit* channels_ = nullptr;
    QPlainTextEdit* onConnect_ = nullptr;
    QPlainTextEdit* perform_ = nullptr;
};

}  // namespace miracle::gui
