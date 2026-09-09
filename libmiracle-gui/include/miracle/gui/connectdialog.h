// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDialog>
#include <QString>

#include <cstdint>

class QCheckBox;
class QComboBox;
class QLineEdit;

namespace miracle::gui {

/// The Connect dialog, in mIRC's shape: the identity fields — nickname, an
/// alternative, real name, and the address used for ident — over a server
/// field, with Connect, and OK / Cancel / Help beneath.
///
/// The server field carries port and TLS the way mIRC's does, in the address
/// itself: "host", "host:6667" for a plain port, or "host:+6697" where the
/// leading + means TLS. A bare host defaults to TLS on 6697.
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

    // --- server, parsed from the address field ---
    [[nodiscard]] QString host() const;
    [[nodiscard]] std::uint16_t port() const;
    [[nodiscard]] bool useTls() const;

    /// Fills the server field. Pass the raw host; port/TLS are folded in so
    /// the field round-trips (e.g. host + 6697/TLS shows just the host).
    void setServer(const QString& host, std::uint16_t port, bool useTls);

    /// The remembered servers to offer in the drop-down.
    void setServerHistory(const QStringList& hosts);

    /// True when the user pressed Connect (not merely OK): the caller should
    /// open the connection, not just save the identity.
    [[nodiscard]] bool shouldConnect() const { return connect_; }

    static constexpr std::uint16_t kTlsPort = 6697;

private:
    QLineEdit* nick_ = nullptr;
    QLineEdit* alt_ = nullptr;
    QLineEdit* name_ = nullptr;
    QLineEdit* email_ = nullptr;
    QComboBox* server_ = nullptr;
    bool connect_ = false;
};

}  // namespace miracle::gui
