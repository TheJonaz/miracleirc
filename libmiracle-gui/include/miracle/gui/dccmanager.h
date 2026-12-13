// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QString>

#include <cstdint>
#include <functional>

class QWidget;
class QTcpServer;
class QTcpSocket;
class QFile;

namespace miracle::gui {

/// DCC file transfer: the direct socket-to-socket half of DCC, on top of the
/// CTCP layer below. SEND opens a listening socket and offers it; a received
/// SEND offer, once accepted, dials the peer and saves the file. Progress and
/// results are reported as lines for the status window.
///
/// The manager knows nothing about which network it is on: the caller gives it
/// a way to send a CTCP to a nick and the local address to advertise, both
/// bound to the active connection when a transfer starts.
class DccManager : public QObject {
    Q_OBJECT

public:
    /// Sends a CTCP request body (without the \001 wrapping or the "DCC "
    /// nothing — the body is e.g. "DCC SEND file 1 2 3") to `nick`.
    using Sender = std::function<void(const QString& nick, const QString& ctcpBody)>;
    /// The local IPv4 address to advertise, in host byte order; 0 if unknown.
    using LocalAddress = std::function<std::uint32_t()>;

    DccManager(QWidget* parent, Sender sender, LocalAddress localAddress);

    /// Offers `filePath` to `nick` (DCC SEND).
    void offerFile(const QString& nick, const QString& filePath);

    /// Handles an incoming CTCP DCC request — `args` is everything after
    /// "DCC ", e.g. "SEND file 3232235521 50000 1024".
    void handleRequest(const QString& fromNick, const QString& args);

signals:
    /// A line for the status window: an offer, progress, a result.
    void status(const QString& text);

private:
    struct Transfer;
    void pumpSend(Transfer* transfer);
    void finish(Transfer* transfer, const QString& outcome);

    QWidget* parent_ = nullptr;
    bool asking_ = false;  ///< An incoming offer is on screen, awaiting an answer.
    Sender sender_;
    LocalAddress localAddress_;
};

}  // namespace miracle::gui
