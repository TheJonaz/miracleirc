// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/connectdialog.h"

#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

namespace miracle::gui {
namespace {

/// Splits the server field into host, port and TLS, mIRC-style: "host",
/// "host:6667" (a plain port), or "host:+6697" (the + meaning TLS). A bare
/// host, or one with no port, is TLS on 6697.
struct Address {
    QString host;
    std::uint16_t port = ConnectDialog::kTlsPort;
    bool tls = true;
};

Address parseAddress(const QString& text) {
    Address out;
    QString s = text.trimmed();
    const int colon = s.lastIndexOf(QLatin1Char(':'));
    // lastIndexOf, and guard against an IPv6 literal's own colons by only
    // treating a trailing ":port" (all digits, maybe a +) as a port.
    if (colon > 0) {
        QString portPart = s.mid(colon + 1);
        bool plus = portPart.startsWith(QLatin1Char('+'));
        if (plus) {
            portPart = portPart.mid(1);
        }
        bool ok = false;
        const uint p = portPart.toUInt(&ok);
        if (ok && p >= 1 && p <= 65535) {
            out.host = s.left(colon);
            out.port = static_cast<std::uint16_t>(p);
            // A "+" forces TLS; otherwise the conventional 6697 is TLS and
            // everything else is plain.
            out.tls = plus || p == ConnectDialog::kTlsPort;
            return out;
        }
    }
    out.host = s;
    return out;
}

}  // namespace

ConnectDialog::ConnectDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Connect"));

    nick_ = new QLineEdit(this);
    nick_->setMinimumWidth(200);
    alt_ = new QLineEdit(this);
    alt_->setPlaceholderText(tr("(optional)"));
    name_ = new QLineEdit(this);
    name_->setPlaceholderText(tr("(optional)"));
    email_ = new QLineEdit(this);
    email_->setPlaceholderText(tr("(optional)"));

    server_ = new QComboBox(this);
    server_->setEditable(true);
    server_->setInsertPolicy(QComboBox::NoInsert);
    server_->lineEdit()->setPlaceholderText(tr("irc.example.net or host:+6697"));

    // The identity block, labels right-aligned as mIRC sets them.
    auto* form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignRight);
    form->addRow(tr("Nickname:"), nick_);
    form->addRow(tr("Alternative:"), alt_);
    form->addRow(tr("Name:"), name_);
    form->addRow(tr("Email:"), email_);
    form->addRow(tr("Server:"), server_);

    // The Connect action sits with the fields, above the dialog's own
    // OK / Cancel / Help — mIRC has both, and they mean different things:
    // Connect opens the connection, OK just keeps the identity.
    auto* connectBtn = new QPushButton(tr("Connect"), this);
    connectBtn->setDefault(true);
    connect(connectBtn, &QPushButton::clicked, this, [this]() {
        connect_ = true;
        accept();
    });

    auto* buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Help, this);
    connect(buttons, &QDialogButtonBox::accepted, this, [this]() {
        connect_ = false;
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::helpRequested, this, []() {
        QDesktopServices::openUrl(QUrl(QStringLiteral("https://miracle.thern.io")));
    });

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addSpacing(4);
    layout->addWidget(connectBtn);
    layout->addSpacing(8);
    layout->addWidget(buttons);

    // Connect needs at least a nick and a server to do anything.
    auto revalidate = [this, connectBtn]() {
        connectBtn->setEnabled(!nick_->text().trimmed().isEmpty() &&
                               !server_->currentText().trimmed().isEmpty());
    };
    connect(nick_, &QLineEdit::textChanged, this, revalidate);
    connect(server_->lineEdit(), &QLineEdit::textChanged, this, revalidate);
    revalidate();
}

QString ConnectDialog::nick() const {
    return nick_->text().trimmed();
}

QString ConnectDialog::alternative() const {
    return alt_->text().trimmed();
}

QString ConnectDialog::realName() const {
    return name_->text().trimmed();
}

QString ConnectDialog::user() const {
    return email_->text().trimmed();
}

void ConnectDialog::setIdentity(const QString& nick, const QString& alternative,
                                const QString& realName, const QString& user) {
    nick_->setText(nick);
    alt_->setText(alternative);
    name_->setText(realName);
    email_->setText(user);
}

QString ConnectDialog::host() const {
    return parseAddress(server_->currentText()).host;
}

std::uint16_t ConnectDialog::port() const {
    return parseAddress(server_->currentText()).port;
}

bool ConnectDialog::useTls() const {
    return parseAddress(server_->currentText()).tls;
}

void ConnectDialog::setServer(const QString& host, std::uint16_t port, bool useTls) {
    // Round-trip the way parseAddress reads it: a bare host for the TLS
    // default, "host:port" for a plain non-default, "host:+port" for TLS on a
    // non-default port.
    QString text = host;
    if (port != kTlsPort || !useTls) {
        text += QLatin1Char(':');
        if (useTls) {
            text += QLatin1Char('+');
        }
        text += QString::number(port);
    }
    server_->setCurrentText(text);
}

void ConnectDialog::setServerHistory(const QStringList& hosts) {
    const QString current = server_->currentText();
    server_->clear();
    server_->addItems(hosts);
    server_->setCurrentText(current);
}

}  // namespace miracle::gui
