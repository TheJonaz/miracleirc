// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/net/connection.h"

#include <QSslSocket>
#include <QTimer>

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

    connectTimer_ = new QTimer(this);
    connectTimer_->setSingleShot(true);
    connectTimer_->setInterval(kConnectTimeoutMs);
    connect(connectTimer_, &QTimer::timeout, this, &Connection::onConnectTimeout);

    idleTimer_ = new QTimer(this);
    idleTimer_->setSingleShot(true);
    connect(idleTimer_, &QTimer::timeout, this, &Connection::onIdleTimeout);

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
            return;
        }
        if (!confirmCertificate_) {
            return;
        }
        // Asking may take as long as the user takes to read, which is not a
        // network delay: the attempt timer is paused across the question and
        // resumed only if the answer lets the handshake continue.
        connectTimer_->stop();
        if (confirmCertificate_(host_, errors, socket_->peerCertificate())) {
            socket_->ignoreSslErrors();
            connectTimer_->start();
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
    // A previous attempt may still be sitting in SYN-SENT against a dead
    // address; abort() drops it rather than leaving two sockets racing.
    socket_->abort();

    host_ = host;
    useTls_ = useTls;
    buffer_.clear();
    announcedDisconnect_ = false;

    bus_.publish(ev::Connecting{host.toStdString(), port, useTls});

    if (useTls) {
        socket_->connectToHostEncrypted(host, port);
    } else {
        socket_->connectToHost(host, port);
    }
    connectTimer_->start();
}

void Connection::disconnectFromServer() {
    connectTimer_->stop();
    idleTimer_->stop();
    socket_->disconnectFromHost();
}

void Connection::flush() {
    if (!isConnected()) {
        return;
    }
    // flush() hands the buffered bytes (encrypting them first on a TLS socket)
    // to the kernel; waitForBytesWritten blocks until they are actually gone,
    // capped so a wedged socket cannot hang the shutdown. This is a rare,
    // deliberate synchronous wait — only on the way out.
    socket_->flush();
    socket_->waitForBytesWritten(1000);
}

bool Connection::isConnected() const {
    return socket_ != nullptr && socket_->state() == QAbstractSocket::ConnectedState;
}

std::uint32_t Connection::localAddressV4() const {
    if (socket_ == nullptr) {
        return 0;
    }
    bool ok = false;
    const quint32 address = socket_->localAddress().toIPv4Address(&ok);
    return ok ? address : 0;
}

void Connection::onConnected() {
    // Both connected() and encrypted() land here. For a TLS connection only
    // the second one means we may write, so the plain signal is ignored until
    // the handshake finishes.
    if (useTls_ && !socket_->isEncrypted()) {
        return;
    }
    connectTimer_->stop();
    pingOutstanding_ = false;
    idleTimer_->start(kIdlePingMs);
    session_.onConnected();
}

void Connection::onDisconnected() {
    announceDisconnect(QStringLiteral("connection closed"));
}

void Connection::onSocketError() {
    const QString reason = socket_->errorString();
    emit diagnostic(QStringLiteral("socket: %1").arg(reason));
    announceDisconnect(reason);
}

void Connection::onConnectTimeout() {
    // Nothing arrived in time. Say so, because the alternative — what the
    // user saw before this existed — is a window that reads "Connecting"
    // until the kernel gives up minutes later.
    emit diagnostic(QStringLiteral("connect timed out after %1 s")
                        .arg(kConnectTimeoutMs / 1000));
    announceDisconnect(QStringLiteral("connect timed out"));
    socket_->abort();
}

void Connection::onIdleTimeout() {
    if (!isConnected()) {
        return;
    }
    if (pingOutstanding_) {
        // Asked and heard nothing back, not even unrelated traffic: the path
        // to the server is gone. Close it here rather than wait for a write
        // to fail, which would only happen the next time the user typed.
        emit diagnostic(QStringLiteral("no reply from the server in %1 s")
                            .arg((kIdlePingMs + kPingTimeoutMs) / 1000));
        announceDisconnect(QStringLiteral("ping timeout"));
        socket_->abort();
        return;
    }
    // Before registration a PING draws ERR_NOTREGISTERED on some servers, and
    // the server is busy talking to us then anyway; just look again later.
    if (!session_.registered()) {
        idleTimer_->start(kIdlePingMs);
        return;
    }
    pingOutstanding_ = true;
    session_.sendCommand("PING", {"miracle-keepalive"}, /*trailing=*/true);
    idleTimer_->start(kPingTimeoutMs);
}

void Connection::announceDisconnect(const QString& reason) {
    connectTimer_->stop();
    idleTimer_->stop();
    if (announcedDisconnect_) {
        return;
    }
    announcedDisconnect_ = true;
    session_.onDisconnected(reason.toStdString());
}

void Connection::onReadyRead() {
    buffer_ += socket_->readAll();
    // Anything at all from the server proves the path is alive, so it both
    // answers an outstanding keep-alive and pushes the next one back.
    pingOutstanding_ = false;
    idleTimer_->start(kIdlePingMs);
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
