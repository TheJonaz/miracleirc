// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>

#include <cstdint>
#include <memory>

#include "mircale/eventbus.h"
#include "mircale/session.h"

class QSslSocket;

namespace mircale::net {

/// The only part of the client that owns a socket.
///
/// It is deliberately thin: bytes in become lines, which go to the Session;
/// ev::RawOut published on the bus becomes bytes out. All protocol knowledge
/// lives in libmircale, where it can be tested without a network. If logic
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

    [[nodiscard]] bool isConnected() const;

    /// Accept a server certificate that does not validate. Off by default;
    /// exists because self-signed certificates are common on small networks
    /// and refusing them outright would make those networks unreachable.
    void setAllowInvalidCertificates(bool allow) { allowInvalidCertificates_ = allow; }

signals:
    /// Transport-level diagnostics — TLS errors, socket failures. Protocol
    /// traffic travels on the event bus, not here.
    void diagnostic(const QString& text);

private:
    void onConnected();
    void onDisconnected();
    void onReadyRead();
    void onSocketError();

    void writeMessage(const Message& message);
    void consumeBuffer();

    EventBus& bus_;
    Session& session_;
    QSslSocket* socket_ = nullptr;
    EventBus::Token outboundToken_ = 0;
    QByteArray buffer_;
    bool useTls_ = true;
    bool allowInvalidCertificates_ = false;
    bool announcedDisconnect_ = true;
};

}  // namespace mircale::net
