// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/dccmanager.h"

#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHostAddress>
#include <QMessageBox>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

namespace miracle::gui {

struct DccManager::Transfer {
    QTcpSocket* socket = nullptr;
    QFile* file = nullptr;
    qint64 size = 0;
    qint64 done = 0;  ///< Bytes sent (SEND) or received (GET) so far.
    QString name;
    QString peer;
    bool sending = false;
    bool closed = false;
};

namespace {

constexpr qint64 kChunk = 16 * 1024;
constexpr qint64 kMaxBuffered = 64 * 1024;

/// The last three space-separated tokens of a DCC SEND are ip, port and size;
/// everything before them (quotes stripped) is the file name, which may itself
/// contain spaces.
bool parseSend(const QString& rest, QString& name, quint32& ip, quint16& port, qint64& size) {
    const QStringList tokens = rest.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (tokens.size() < 4) {
        return false;
    }
    bool okIp = false;
    bool okPort = false;
    bool okSize = false;
    ip = tokens.at(tokens.size() - 3).toUInt(&okIp);
    port = static_cast<quint16>(tokens.at(tokens.size() - 2).toUShort(&okPort));
    size = tokens.at(tokens.size() - 1).toLongLong(&okSize);
    if (!okIp || !okPort || !okSize) {
        return false;
    }
    // An address of zero is nowhere, a negative size is nothing, and a port
    // below 1024 is somebody's mail or web server rather than a DCC listener:
    // the old trick of an offer that points the victim's client at a service
    // of the sender's choosing. Port 0 is also how a passive ("reverse") offer
    // is spelled, which is not supported and must not be dialled.
    if (ip == 0 || port < 1024 || size < 0) {
        return false;
    }
    name = QStringList(tokens.mid(0, tokens.size() - 3)).join(QLatin1Char(' '));
    if (name.startsWith(QLatin1Char('"')) && name.endsWith(QLatin1Char('"')) && name.size() >= 2) {
        name = name.mid(1, name.size() - 2);
    }
    // A path separator in an offered name is not ours to honour — keep the base.
    return !QFileInfo(name).fileName().isEmpty();
}

}  // namespace

DccManager::DccManager(QWidget* parent, Sender sender, LocalAddress localAddress)
    : QObject(parent),
      parent_(parent),
      sender_(std::move(sender)),
      localAddress_(std::move(localAddress)) {}

void DccManager::offerFile(const QString& nick, const QString& filePath) {
    const QFileInfo info(filePath);
    if (!info.exists() || !info.isFile()) {
        emit status(tr("DCC: no such file: %1").arg(filePath));
        return;
    }
    const quint32 ip = localAddress_ ? localAddress_() : 0;
    if (ip == 0) {
        emit status(tr("DCC: cannot offer a file without a connection to advertise from."));
        return;
    }

    auto* server = new QTcpServer(this);
    if (!server->listen(QHostAddress::Any, 0)) {
        emit status(tr("DCC: could not open a port to send from."));
        server->deleteLater();
        return;
    }
    const quint16 port = server->serverPort();
    const qint64 size = info.size();
    const QString name = info.fileName();
    const QString wire = name.contains(QLatin1Char(' ')) ? QLatin1Char('"') + name + QLatin1Char('"')
                                                         : name;
    sender_(nick, QStringLiteral("DCC SEND %1 %2 %3 %4")
                      .arg(wire, QString::number(ip), QString::number(port), QString::number(size)));
    emit status(tr("DCC: offering %1 (%2 bytes) to %3, waiting for them to accept...")
                    .arg(name, QString::number(size), nick));

    // Abandon the offer if it is never taken up.
    QTimer::singleShot(120000, server, [this, server, name]() {
        if (server->isListening()) {
            server->close();
            server->deleteLater();
            emit status(tr("DCC: offer of %1 timed out.").arg(name));
        }
    });

    connect(server, &QTcpServer::newConnection, this, [this, server, filePath, size, name, nick]() {
        QTcpSocket* socket = server->nextPendingConnection();
        server->close();
        server->deleteLater();
        if (socket == nullptr) {
            return;
        }
        auto* transfer = new Transfer;
        transfer->socket = socket;
        transfer->file = new QFile(filePath, this);
        transfer->size = size;
        transfer->name = name;
        transfer->peer = nick;
        transfer->sending = true;
        socket->setParent(this);
        if (!transfer->file->open(QIODevice::ReadOnly)) {
            finish(transfer, tr("could not be read"));
            return;
        }
        emit status(tr("DCC: sending %1 to %2...").arg(name, nick));
        connect(socket, &QTcpSocket::bytesWritten, this, [this, transfer](qint64) { pumpSend(transfer); });
        connect(socket, &QTcpSocket::readyRead, this, [socket]() { socket->readAll(); });  // ACKs
        connect(socket, &QTcpSocket::disconnected, this, [this, transfer]() {
            finish(transfer, transfer->done >= transfer->size ? tr("sent") : tr("interrupted"));
        });
        connect(socket, &QTcpSocket::errorOccurred, this,
                [this, transfer]() { finish(transfer, tr("failed")); });
        pumpSend(transfer);
    });
}

void DccManager::pumpSend(Transfer* transfer) {
    if (transfer->closed || transfer->socket == nullptr || transfer->file == nullptr) {
        return;
    }
    while (transfer->socket->bytesToWrite() < kMaxBuffered && !transfer->file->atEnd()) {
        const QByteArray block = transfer->file->read(kChunk);
        if (block.isEmpty()) {
            break;
        }
        transfer->socket->write(block);
        transfer->done += block.size();
    }
    if (transfer->file->atEnd() && transfer->socket->bytesToWrite() == 0) {
        finish(transfer, tr("sent"));
    }
}

void DccManager::handleRequest(const QString& fromNick, const QString& args) {
    const int space = args.indexOf(QLatin1Char(' '));
    const QString type = (space < 0 ? args : args.left(space)).toUpper();
    const QString rest = space < 0 ? QString() : args.mid(space + 1);

    if (type != QLatin1String("SEND")) {
        // CHAT and the rest are not handled yet; say so rather than dropping it.
        emit status(tr("DCC: unsupported request \"%1\" from %2.").arg(type, fromNick));
        return;
    }

    QString name;
    quint32 ip = 0;
    quint16 port = 0;
    qint64 size = 0;
    if (!parseSend(rest, name, ip, port, size)) {
        emit status(tr("DCC: malformed SEND from %1.").arg(fromNick));
        return;
    }
    name = QFileInfo(name).fileName();

    // One question at a time. The dialog below runs its own event loop, so
    // further offers arrive while it is up; left alone, a stranger could stack
    // dialogs faster than they can be dismissed. The extra ones are declined
    // and said so, which is also what the user would have done.
    if (asking_) {
        emit status(tr("DCC: declined %1 from %2 (another offer is waiting for an answer).")
                        .arg(name, fromNick));
        return;
    }
    asking_ = true;

    // Plain text, set explicitly: the nick and the file name are the sender's
    // to choose, and a message box left to guess would render "<b>" and
    // friends in them as markup — enough to dress the question up as
    // something else.
    QMessageBox box(parent_);
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(tr("DCC Send"));
    box.setTextFormat(Qt::PlainText);
    box.setText(tr("%1 wants to send you \"%2\" (%3 bytes).\n\nAccept?")
                    .arg(fromNick, name, QString::number(size)));
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    box.setDefaultButton(QMessageBox::No);
    const int answer = box.exec();
    if (answer != QMessageBox::Yes) {
        asking_ = false;
        emit status(tr("DCC: declined %1 from %2.").arg(name, fromNick));
        return;
    }
    const QString savePath = QFileDialog::getSaveFileName(parent_, tr("Save file"), name);
    asking_ = false;
    if (savePath.isEmpty()) {
        return;
    }

    auto* transfer = new Transfer;
    transfer->file = new QFile(savePath, this);
    transfer->size = size;
    transfer->name = name;
    transfer->peer = fromNick;
    transfer->sending = false;
    if (!transfer->file->open(QIODevice::WriteOnly)) {
        emit status(tr("DCC: could not open %1 for writing.").arg(savePath));
        delete transfer->file;
        delete transfer;
        return;
    }
    auto* socket = new QTcpSocket(this);
    transfer->socket = socket;

    connect(socket, &QTcpSocket::readyRead, this, [this, transfer]() {
        QByteArray data = transfer->socket->readAll();
        // Never more than was offered: the size the user agreed to is the
        // most that is written, whatever the other end goes on to send.
        if (data.size() > transfer->size - transfer->done) {
            data.truncate(transfer->size - transfer->done);
        }
        transfer->file->write(data);
        transfer->done += data.size();
        // The DCC acknowledgement: total bytes received so far, big-endian.
        const auto ack = static_cast<quint32>(transfer->done);
        const char bytes[4] = {static_cast<char>((ack >> 24) & 0xFF),
                               static_cast<char>((ack >> 16) & 0xFF),
                               static_cast<char>((ack >> 8) & 0xFF),
                               static_cast<char>(ack & 0xFF)};
        transfer->socket->write(bytes, 4);
        if (transfer->done >= transfer->size) {
            finish(transfer, tr("received"));
        }
    });
    connect(socket, &QTcpSocket::disconnected, this, [this, transfer]() {
        finish(transfer, transfer->done >= transfer->size ? tr("received") : tr("incomplete"));
    });
    connect(socket, &QTcpSocket::errorOccurred, this,
            [this, transfer]() { finish(transfer, tr("failed")); });

    emit status(tr("DCC: connecting to receive %1 from %2...").arg(name, fromNick));
    socket->connectToHost(QHostAddress(ip), port);
}

void DccManager::finish(Transfer* transfer, const QString& outcome) {
    if (transfer->closed) {
        return;
    }
    transfer->closed = true;
    // The socket outlives this function (deleteLater), and may yet have things
    // to say — a disconnect still on its way, an error. Every handler that
    // would hear them holds `transfer`, which is deleted below, so they are all
    // cut off first.
    if (transfer->socket != nullptr) {
        transfer->socket->disconnect(this);
    }
    if (transfer->file != nullptr) {
        transfer->file->flush();
        transfer->file->close();
        transfer->file->deleteLater();
    }
    if (transfer->socket != nullptr) {
        transfer->socket->disconnectFromHost();
        transfer->socket->deleteLater();
    }
    emit status(tr("DCC: %1 %2 (%3/%4 bytes) with %5.")
                    .arg(transfer->name, outcome, QString::number(transfer->done),
                         QString::number(transfer->size), transfer->peer));
    delete transfer;
}

}  // namespace miracle::gui
