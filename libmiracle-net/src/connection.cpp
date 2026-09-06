// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/net/connection.h"

#include <QSslSocket>

#include "miracle/parser.h"

namespace miracle::net {
namespace {

/// IRC caps a line at 512 bytes including CRLF. Servers are not supposed to
/// exceed it, but a buffer that grows without bound on a misbehaving or
/// hostile peer is a memory exhaustion bug, so the cap is generous rather
/// than absent.
constexpr int kMaxBufferBytes = 65536;

}  // namespace

Connection::Connection(EventBus& bus, Session& session, QObject* parent)
    : QObject(parent), bus_(bus), session_(session) {
    socket_ = new QSslSocket(this);

    connect(socket_, &QSslSocket::connected, this, &Connection::onConnected);
    connect(socket_, &QSslSocket::encrypted, this, &Connection::onConnected);
    connect(socket_, &QSslSocket::disconnected, this, &Connection::onDisconnected);
    connect(socket_, &QSslSocket::readyRead, this, &Connection::onReadyRead);
    connect(socket_, &QSslSocket::errorOccurred, this, &Connection::onSocketError);

    connect(socket_, &QSslSocket::sslErrors, this, [this](const QList<QSslError>& errors) {
        for (const QSslError& error : errors) {
            emit diagnostic(QStringLiteral("TLS: %1").arg(error.errorString()));
        }
        if (allowInvalidCertificates_) {
            socket_->ignoreSslErrors();
        }
    });

    outboundToken_ = bus_.subscribe(
        [this](const Event& event) {
            if (const auto* out = std::get_if<ev::RawOut>(&event)) {
                writeMessage(out->message);
            }
            return Propagation::Continue;
        },
        EventBus::kTransportPriority);
}

Connection::~Connection() {
    bus_.unsubscribe(outboundToken_);
}

void Connection::connectToServer(const QString& host, std::uint16_t port, bool useTls) {
    useTls_ = useTls;
    buffer_.clear();
    announcedDisconnect_ = false;

    bus_.publish(ev::Connecting{host.toStdString(), port, useTls});

    if (useTls) {
        socket_->connectToHostEncrypted(host, port);
    } else {
        socket_->connectToHost(host, port);
    }
}

void Connection::disconnectFromServer() {
    socket_->disconnectFromHost();
}

bool Connection::isConnected() const {
    return socket_ != nullptr && socket_->state() == QAbstractSocket::ConnectedState;
}

void Connection::onConnected() {
    // Both connected() and encrypted() land here. For a TLS connection only
    // the second one means we may write, so the plain signal is ignored until
    // the handshake finishes.
    if (useTls_ && !socket_->isEncrypted()) {
        return;
    }
    session_.onConnected();
}

void Connection::onDisconnected() {
    if (announcedDisconnect_) {
        return;
    }
    announcedDisconnect_ = true;
    session_.onDisconnected("connection closed");
}

void Connection::onSocketError() {
    const QString reason = socket_->errorString();
    emit diagnostic(QStringLiteral("socket: %1").arg(reason));
    if (!announcedDisconnect_) {
        announcedDisconnect_ = true;
        session_.onDisconnected(reason.toStdString());
    }
}

void Connection::onReadyRead() {
    buffer_ += socket_->readAll();
    consumeBuffer();
}

void Connection::consumeBuffer() {
    // Frame on LF and let the parser strip any CR — a server that sends a
    // bare LF is out of spec but common enough that dropping the line would
    // lose real traffic.
    int newline = buffer_.indexOf('\n');
    while (newline >= 0) {
        const QByteArray line = buffer_.left(newline);
        buffer_.remove(0, newline + 1);
        session_.onLine(std::string_view(line.constData(), static_cast<std::size_t>(line.size())));
        newline = buffer_.indexOf('\n');
    }

    if (buffer_.size() > kMaxBufferBytes) {
        emit diagnostic(QStringLiteral("discarding %1 bytes of unterminated input")
                            .arg(buffer_.size()));
        buffer_.clear();
    }
}

void Connection::writeMessage(const Message& message) {
    if (!isConnected()) {
        return;
    }
    const std::string line = serialize(message) + "\r\n";
    socket_->write(line.data(), static_cast<qint64>(line.size()));
}

}  // namespace miracle::net
