// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QSslCertificate>
#include <QSslError>
#include <QString>

#include <cstdint>
#include <functional>
#include <memory>

#include "miracle/eventbus.h"
#include "miracle/session.h"

class QSslSocket;
class QTimer;

namespace miracle::net {

/// The only part of the client that owns a socket.
///
/// It is deliberately thin: bytes in become lines, which go to the Session;
/// ev::RawOut published on the bus becomes bytes out. All protocol knowledge
/// lives in libmiracle, where it can be tested without a network. If logic
/// starts accumulating here, it belongs one layer down.
///
/// The connection subscribes at EventBus::kTransportPriority so that every
/// other subscriber — a script, a logger, the interface — has already had the
/// chance to inspect or halt an outbound message before it reaches the wire.
class Connection : public QObject {
    Q_OBJECT

public:
    Connection(EventBus& bus, Session& session, QObject* parent = nullptr);
    ~Connection() override;

    void connectToServer(const QString& host, std::uint16_t port, bool useTls);
    void disconnectFromServer();

    /// Pushes anything buffered on the socket out to the network, blocking
    /// briefly until it is written. Needed on the way out: a QUIT written just
    /// before the event loop stops would otherwise sit in the buffer and die
    /// with the process, and the servers we are leaving would never see it.
    void flush();

    [[nodiscard]] bool isConnected() const;

    /// The local end of this connection as an IPv4 address in host byte order —
    /// what a DCC offer advertises so the peer knows where to dial back.
    /// Zero when the socket is not connected or the local end is not IPv4.
    [[nodiscard]] std::uint32_t localAddressV4() const;

    /// Accept a server certificate that does not validate. Off by default;
    /// exists because self-signed certificates are common on small networks
    /// and refusing them outright would make those networks unreachable.
    void setAllowInvalidCertificates(bool allow) { allowInvalidCertificates_ = allow; }
    [[nodiscard]] bool allowInvalidCertificates() const { return allowInvalidCertificates_; }

    /// Asked when the peer presents a certificate that does not validate.
    /// Returning true continues the handshake.
    ///
    /// It is a callback rather than a signal because the answer has to come
    /// back before the slot returns — the handshake is paused only for as
    /// long as we are inside it. The transport therefore knows that someone
    /// decides, without knowing that the decision is a dialog: with no
    /// confirmation installed, as in the headless client, an unverifiable
    /// certificate simply ends the connection.
    using CertificateConfirmation = std::function<bool(
        const QString& host, const QList<QSslError>& errors, const QSslCertificate& certificate)>;
    void setCertificateConfirmation(CertificateConfirmation confirmation) {
        confirmCertificate_ = std::move(confirmation);
    }

    /// How long a connection attempt may sit before it is abandoned. The
    /// whole attempt is covered, TLS handshake included, because a peer that
    /// completes the TCP connection and then stalls is the same dead end to
    /// the user as one that never answers.
    static constexpr int kConnectTimeoutMs = 20000;

    /// Keep-alive. A connection whose network has quietly gone — a laptop off
    /// the wifi, a router rebooted — sends no FIN, so the socket sits there
    /// looking open until something is written to it. After this long with
    /// nothing received, a PING goes out; real traffic resets the clock, so a
    /// busy connection never sends one.
    ///
    /// A minute, and not more: against ZNC a PING after 90 s of silence was
    /// met, often enough to matter, by ZNC closing the connection, every
    /// connection in turn, every 95 s. At 60 to 80 s it answers every time.
    static constexpr int kIdlePingMs = 60000;
    /// How long that PING may go unanswered — by its PONG or by anything else
    /// at all — before the connection is given up for dead and closed, which
    /// is what lets the automatic reconnect start on its own.
    static constexpr int kPingTimeoutMs = 30000;

signals:
    /// Transport-level diagnostics — TLS errors, socket failures. Protocol
    /// traffic travels on the event bus, not here.
    void diagnostic(const QString& text);

private:
    void onConnected();
    void onDisconnected();
    void onReadyRead();
    void onSocketError();
    void onConnectTimeout();
    void onIdleTimeout();

    /// Reports `reason` as a disconnect exactly once per attempt, so that a
    /// failure which produces both an error and a close is announced once.
    void announceDisconnect(const QString& reason);

    void writeMessage(const Message& message);
    void consumeBuffer();

    EventBus& bus_;
    Session& session_;
    QSslSocket* socket_ = nullptr;
    QTimer* connectTimer_ = nullptr;
    QTimer* idleTimer_ = nullptr;
    bool pingOutstanding_ = false;
    EventBus::Token outboundToken_ = 0;
    CertificateConfirmation confirmCertificate_;
    QByteArray buffer_;
    QString host_;
    bool useTls_ = true;
    bool allowInvalidCertificates_ = false;
    bool announcedDisconnect_ = true;
};

}  // namespace miracle::net
