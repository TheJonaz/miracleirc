// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDialog>
#include <QString>

#include <cstdint>

class QCheckBox;
class QLineEdit;
class QSpinBox;

namespace miracle::gui {

/// The Connect dialog: server, port, and whether to use TLS.
///
/// There is deliberately no "accept bad certificates" box here. A certificate
/// that does not validate is a question about one specific certificate, and it
/// is asked when one turns up — with the certificate on screen — rather than
/// answered in advance about a server the user has not reached yet.
class ConnectDialog : public QDialog {
    Q_OBJECT

public:
    explicit ConnectDialog(QWidget* parent = nullptr);

    [[nodiscard]] QString host() const;
    [[nodiscard]] std::uint16_t port() const;
    [[nodiscard]] bool useTls() const;

    void setHost(const QString& host);
    void setPort(std::uint16_t port);
    void setUseTls(bool useTls);

    /// The ports the two modes default to, and what the dialog swaps between
    /// when TLS is toggled and the port has been left alone.
    static constexpr std::uint16_t kTlsPort = 6697;
    static constexpr std::uint16_t kPlainPort = 6667;

private:
    QLineEdit* host_ = nullptr;
    QSpinBox* port_ = nullptr;
    QCheckBox* tls_ = nullptr;
};

}  // namespace miracle::gui
