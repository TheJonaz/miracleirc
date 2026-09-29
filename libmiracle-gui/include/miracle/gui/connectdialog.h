// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDialog>
#include <QList>
#include <QString>

#include "miracle/gui/serverlistdialog.h"

#include <cstdint>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;

namespace miracle::gui {

/// The Connect dialog, in mIRC's shape: the identity fields — nickname, an
/// alternative, real name, and the address used for ident — over a server
/// field with its own port box and an SSL/TLS switch, then Connect, and
/// OK / Cancel / Help beneath.
///
/// The server field holds just the host. Toggling SSL/TLS moves the port
/// between its two conventional defaults (6697 and 6667) unless the port has
/// been set to something else. A host pasted with a port — "host:6667", or
/// "host:+6697" where the + means TLS, as mIRC writes it — is split into the
/// port box and switch, so either way of entering it works.
///
/// Above it all, a Network row: the saved networks, each a whole filled-in
/// dialog, with Save and Delete beside it. Picking one fills the fields;
/// Save keeps what is in them under a name. It is what makes two logins to
/// the same bouncer — two ZNC users, or one user's two networks — two things
/// to pick between rather than fields to retype. The list is the server
/// list's, so its auto-join and perform come along when one is connected.
///
/// There is deliberately no "accept bad certificates" box: a certificate that
/// does not validate is a question about one specific certificate, asked when
/// it turns up with the certificate on screen, not answered in advance.
class ConnectDialog : public QDialog {
    Q_OBJECT

public:
    explicit ConnectDialog(QWidget* parent = nullptr);

    // --- identity ---
    [[nodiscard]] QString nick() const;
    [[nodiscard]] QString alternative() const;
    [[nodiscard]] QString realName() const;
    [[nodiscard]] QString user() const;  ///< From the "Email" field, as mIRC does.

    void setIdentity(const QString& nick, const QString& alternative,
                     const QString& realName, const QString& user);

    /// The server password to send as PASS, in the form locked servers and
    /// bouncers expect: just the password when there is no login, or
    /// "login:password" when there is — which is how ZNC takes its user and
    /// password (and "user/network:password" for a specific network).
    /// Empty when both fields are blank, so no PASS is sent.
    [[nodiscard]] QString serverPassword() const;

    /// Fills the login and password fields from a stored "login:password" (or
    /// bare password), splitting on the first colon.
    void setServerPassword(const QString& combined);

    /// The Login and Password fields, raw. When SASL is on these are the SASL
    /// account and password; when off they combine into the PASS above.
    [[nodiscard]] QString login() const;
    [[nodiscard]] QString password() const;

    /// Whether to authenticate with SASL (using Login/Password as the account
    /// and password) rather than sending them as a server PASS.
    [[nodiscard]] bool useSasl() const;
    void setUseSasl(bool on);

    /// Raw lines to send the moment the connection opens (before NICK/USER),
    /// one per line — e.g. "/quote PASS user:pass" for a bouncer. A leading
    /// "/quote " or "/raw " is stripped; the rest is sent as a raw line.
    [[nodiscard]] QStringList connectCommands() const;
    void setConnectCommands(const QStringList& lines);

    // --- server ---
    [[nodiscard]] QString host() const;
    [[nodiscard]] std::uint16_t port() const;
    [[nodiscard]] bool useTls() const;

    void setServer(const QString& host, std::uint16_t port, bool useTls);

    /// The remembered hosts to offer in the drop-down.
    void setServerHistory(const QStringList& hosts);

    /// Whether to open this connection as a new network in its own window
    /// rather than on the current one — mIRC's "new server window".
    [[nodiscard]] bool newNetwork() const;
    void setNewNetworkDefault(bool on);

    /// The saved network the fields were last filled from, or an entry with
    /// an empty name when none was picked. Its auto-join and perform are for
    /// the caller to apply; the fields themselves are read as usual.
    [[nodiscard]] ServerEntry chosenNetwork() const;

    /// True when the user pressed Connect (not merely OK): the caller should
    /// open the connection, not just save the identity.
    [[nodiscard]] bool shouldConnect() const { return connect_; }

    static constexpr std::uint16_t kTlsPort = 6697;
    static constexpr std::uint16_t kPlainPort = 6667;

private:
    /// Pulls a "host:port" / "host:+port" pasted into the server field apart
    /// into the host field, the port box, and the SSL switch.
    void splitPastedPort();

    /// Fills the network picker from the saved list, selecting `name`.
    void reloadNetworks(const QString& name);
    /// Fills every field from a saved network.
    void applyNetwork(const ServerEntry& entry);
    /// Saves the fields as they stand under a name the user gives.
    void saveNetwork();
    void deleteNetwork();

    QList<ServerEntry> networks_;
    QComboBox* network_ = nullptr;
    QPushButton* deleteNetwork_ = nullptr;

    QLineEdit* nick_ = nullptr;
    QLineEdit* alt_ = nullptr;
    QLineEdit* name_ = nullptr;
    QLineEdit* email_ = nullptr;
    QLineEdit* login_ = nullptr;     ///< Optional account/user, e.g. a ZNC user.
    QLineEdit* password_ = nullptr;  ///< Server/bouncer password (masked).
    QCheckBox* sasl_ = nullptr;      ///< Authenticate with SASL, not PASS.
    QPlainTextEdit* onConnect_ = nullptr;  ///< Raw lines to send at connect.
    QComboBox* server_ = nullptr;
    QSpinBox* port_ = nullptr;
    QCheckBox* ssl_ = nullptr;
    QCheckBox* newNetwork_ = nullptr;
    bool connect_ = false;
};

}  // namespace miracle::gui
