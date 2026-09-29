// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/connectdialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QMessageBox>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace miracle::gui {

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

    login_ = new QLineEdit(this);
    login_->setPlaceholderText(tr("(optional, e.g. ZNC user or SASL account)"));
    password_ = new QLineEdit(this);
    password_->setEchoMode(QLineEdit::Password);
    password_->setPlaceholderText(tr("(optional)"));
    sasl_ = new QCheckBox(tr("Authenticate with SASL"), this);
    sasl_->setToolTip(tr("Use SASL PLAIN with the login and password above, "
                         "rather than sending a server password."));

    onConnect_ = new QPlainTextEdit(this);
    onConnect_->setPlaceholderText(tr("Sent at connect, before registration, one per line,\n"
                                      "e.g. /quote PASS user:pass"));
    onConnect_->setTabChangesFocus(true);
    onConnect_->setFixedHeight(60);

    server_ = new QComboBox(this);
    server_->setEditable(true);
    server_->setInsertPolicy(QComboBox::NoInsert);
    server_->lineEdit()->setPlaceholderText(tr("irc.example.net"));

    port_ = new QSpinBox(this);
    port_->setRange(1, 65535);
    port_->setValue(kTlsPort);
    port_->setMaximumWidth(90);

    ssl_ = new QCheckBox(tr("SSL/TLS"), this);
    ssl_->setChecked(true);

    // Off by default: the common case is connecting the window you are in.
    // MainWindow ticks it when the current network is already busy, so a
    // second Connect naturally lands in its own window.
    newNetwork_ = new QCheckBox(tr("Open in a new network"), this);

    // The saved networks, over everything they fill in.
    network_ = new QComboBox(this);
    network_->setToolTip(tr("A saved network fills in every field below"));
    auto* saveNetwork = new QPushButton(tr("&Save..."), this);
    saveNetwork->setToolTip(tr("Save these fields as a network to pick next time"));
    deleteNetwork_ = new QPushButton(tr("Delete"), this);
    connect(saveNetwork, &QPushButton::clicked, this, &ConnectDialog::saveNetwork);
    connect(deleteNetwork_, &QPushButton::clicked, this, &ConnectDialog::deleteNetwork);
    connect(network_, &QComboBox::activated, this, [this](int index) {
        const int at = network_->itemData(index).toInt();
        if (at >= 0 && at < networks_.size()) {
            applyNetwork(networks_.at(at));
        }
        deleteNetwork_->setEnabled(at >= 0);
    });
    auto* networkRow = new QHBoxLayout;
    networkRow->setContentsMargins(0, 0, 0, 0);
    networkRow->addWidget(network_, 1);
    networkRow->addWidget(saveNetwork);
    networkRow->addWidget(deleteNetwork_);
    reloadNetworks(QString());

    // Port box and SSL switch share a row.
    auto* portRow = new QHBoxLayout;
    portRow->setContentsMargins(0, 0, 0, 0);
    portRow->addWidget(port_);
    portRow->addSpacing(14);
    portRow->addWidget(ssl_);
    portRow->addStretch();

    // The identity block, labels right-aligned as mIRC sets them.
    auto* form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignRight);
    form->addRow(tr("Network:"), networkRow);
    form->addRow(tr("Nickname:"), nick_);
    form->addRow(tr("Alternative:"), alt_);
    form->addRow(tr("Name:"), name_);
    form->addRow(tr("Email:"), email_);
    form->addRow(tr("Server:"), server_);
    form->addRow(tr("Port:"), portRow);
    form->addRow(tr("Login:"), login_);
    form->addRow(tr("Password:"), password_);
    form->addRow(QString(), sasl_);
    form->addRow(tr("Send at connect:"), onConnect_);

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
    layout->addWidget(newNetwork_);
    layout->addSpacing(4);
    layout->addWidget(connectBtn);
    layout->addSpacing(8);
    layout->addWidget(buttons);

    // Toggling SSL moves a port left at the other mode's default; a port the
    // user typed is left alone.
    connect(ssl_, &QCheckBox::toggled, this, [this](bool on) {
        if (on && port_->value() == kPlainPort) {
            port_->setValue(kTlsPort);
        } else if (!on && port_->value() == kTlsPort) {
            port_->setValue(kPlainPort);
        }
    });

    // A host pasted with a :port is split into the port box on the way out of
    // the field.
    connect(server_->lineEdit(), &QLineEdit::editingFinished, this,
            &ConnectDialog::splitPastedPort);

    auto revalidate = [this, connectBtn]() {
        connectBtn->setEnabled(!nick_->text().trimmed().isEmpty() &&
                               !server_->currentText().trimmed().isEmpty());
    };
    connect(nick_, &QLineEdit::textChanged, this, revalidate);
    connect(server_->lineEdit(), &QLineEdit::textChanged, this, revalidate);
    revalidate();
}

void ConnectDialog::splitPastedPort() {
    QString text = server_->currentText().trimmed();
    const int colon = text.lastIndexOf(QLatin1Char(':'));
    if (colon <= 0) {
        return;
    }
    QString portPart = text.mid(colon + 1);
    const bool plus = portPart.startsWith(QLatin1Char('+'));
    if (plus) {
        portPart = portPart.mid(1);
    }
    bool ok = false;
    const uint p = portPart.toUInt(&ok);
    if (!ok || p < 1 || p > 65535) {
        return;  // not a trailing port (an IPv6 literal, say) — leave it be
    }
    server_->setCurrentText(text.left(colon));
    port_->setValue(static_cast<int>(p));
    // A leading + forces TLS; otherwise the conventional 6697 is TLS and the
    // rest are plain.
    ssl_->setChecked(plus || p == kTlsPort);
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

QString ConnectDialog::serverPassword() const {
    const QString login = login_->text().trimmed();
    const QString password = password_->text();  // never trimmed: a password is literal
    if (login.isEmpty()) {
        return password;
    }
    if (password.isEmpty()) {
        return login;  // a login with no password is unusual, but pass it through as-is
    }
    return login + QLatin1Char(':') + password;
}

void ConnectDialog::setServerPassword(const QString& combined) {
    const int colon = combined.indexOf(QLatin1Char(':'));
    if (colon < 0) {
        login_->clear();
        password_->setText(combined);
    } else {
        login_->setText(combined.left(colon));
        password_->setText(combined.mid(colon + 1));
    }
}

QString ConnectDialog::login() const {
    return login_->text().trimmed();
}

QString ConnectDialog::password() const {
    return password_->text();
}

bool ConnectDialog::useSasl() const {
    return sasl_->isChecked();
}

void ConnectDialog::setUseSasl(bool on) {
    sasl_->setChecked(on);
}

QStringList ConnectDialog::connectCommands() const {
    QStringList out;
    for (const QString& raw : onConnect_->toPlainText().split(QLatin1Char('\n'))) {
        QString line = raw.trimmed();
        if (line.isEmpty()) {
            continue;
        }
        // A leading /quote or /raw is how a person writes "send this line as-is";
        // strip it so what reaches the wire is the bare protocol line.
        for (const QString& prefix : {QStringLiteral("/quote "), QStringLiteral("/raw ")}) {
            if (line.startsWith(prefix, Qt::CaseInsensitive)) {
                line = line.mid(prefix.size()).trimmed();
                break;
            }
        }
        if (!line.isEmpty()) {
            out.append(line);
        }
    }
    return out;
}

void ConnectDialog::setConnectCommands(const QStringList& lines) {
    onConnect_->setPlainText(lines.join(QLatin1Char('\n')));
}

QString ConnectDialog::host() const {
    // Defensive: strip a :port if one is still in the field (e.g. Connect was
    // pressed before the field lost focus and split it).
    QString text = server_->currentText().trimmed();
    const int colon = text.lastIndexOf(QLatin1Char(':'));
    if (colon > 0) {
        QString portPart = text.mid(colon + 1);
        if (portPart.startsWith(QLatin1Char('+'))) {
            portPart = portPart.mid(1);
        }
        bool ok = false;
        portPart.toUInt(&ok);
        if (ok) {
            return text.left(colon);
        }
    }
    return text;
}

std::uint16_t ConnectDialog::port() const {
    return static_cast<std::uint16_t>(port_->value());
}

bool ConnectDialog::useTls() const {
    return ssl_->isChecked();
}

void ConnectDialog::setServer(const QString& host, std::uint16_t port, bool useTls) {
    server_->setCurrentText(host);
    port_->setValue(port);
    ssl_->setChecked(useTls);
}

void ConnectDialog::setServerHistory(const QStringList& hosts) {
    const QString current = server_->currentText();
    server_->clear();
    server_->addItems(hosts);
    server_->setCurrentText(current);
}

bool ConnectDialog::newNetwork() const {
    return newNetwork_->isChecked();
}

void ConnectDialog::setNewNetworkDefault(bool on) {
    newNetwork_->setChecked(on);
}

void ConnectDialog::reloadNetworks(const QString& name) {
    networks_ = ServerEntry::loadAll();
    network_->clear();
    // The first row is "none of them": what the dialog holds when it was
    // filled from the current session rather than from a saved network.
    network_->addItem(tr("(not saved)"), -1);
    for (int i = 0; i < networks_.size(); ++i) {
        const ServerEntry& e = networks_.at(i);
        network_->addItem(e.name.isEmpty() ? e.host : e.name, i);
        if (!name.isEmpty() && e.name.compare(name, Qt::CaseInsensitive) == 0) {
            network_->setCurrentIndex(network_->count() - 1);
        }
    }
    deleteNetwork_->setEnabled(network_->currentData().toInt() >= 0);
}

void ConnectDialog::applyNetwork(const ServerEntry& e) {
    // Blank identity fields in a saved network mean "the usual", so they
    // leave what is in the dialog alone rather than emptying it.
    if (!e.nick.isEmpty()) {
        nick_->setText(e.nick);
    }
    if (!e.alternative.isEmpty()) {
        alt_->setText(e.alternative);
    }
    if (!e.realName.isEmpty()) {
        name_->setText(e.realName);
    }
    if (!e.user.isEmpty()) {
        email_->setText(e.user);
    }
    setServer(e.host, e.port, e.tls);
    // The credentials always, blank or not: a network saved without a
    // password must not connect with the last one's.
    login_->setText(e.login);
    password_->setText(e.password);
    sasl_->setChecked(e.sasl);
    setConnectCommands(e.connectCommands);
}

void ConnectDialog::saveNetwork() {
    const ServerEntry current = chosenNetwork();
    // Offered a name: the network's own when one is picked, else the login —
    // which, for a bouncer, is usually the most telling thing there is.
    QString suggestion = current.name;
    if (suggestion.isEmpty()) {
        suggestion = login().isEmpty() ? host() : login();
    }
    bool ok = false;
    const QString name = QInputDialog::getText(this, tr("Save network"), tr("Name:"),
                                               QLineEdit::Normal, suggestion, &ok)
                             .trimmed();
    if (!ok || name.isEmpty()) {
        return;
    }

    QList<ServerEntry> all = ServerEntry::loadAll();
    auto it = std::find_if(all.begin(), all.end(), [&name](const ServerEntry& e) {
        return e.name.compare(name, Qt::CaseInsensitive) == 0;
    });
    // Saving over an existing name keeps what only the server list edits —
    // its auto-join and perform — and replaces what this dialog shows.
    ServerEntry entry = it != all.end() ? *it : ServerEntry{};
    entry.name = name;
    entry.host = host();
    entry.port = port();
    entry.tls = useTls();
    entry.nick = nick();
    entry.alternative = alternative();
    entry.realName = realName();
    entry.user = user();
    entry.login = login();
    entry.password = password();
    entry.sasl = useSasl();
    entry.connectCommands = connectCommands();
    if (it != all.end()) {
        *it = entry;
    } else {
        all.append(entry);
    }
    ServerEntry::saveAll(all);
    reloadNetworks(name);
}

void ConnectDialog::deleteNetwork() {
    const ServerEntry current = chosenNetwork();
    if (current.name.isEmpty() && current.host.isEmpty()) {
        return;
    }
    const QString label = current.name.isEmpty() ? current.host : current.name;
    if (QMessageBox::question(this, tr("Delete network"),
                              tr("Forget the saved network %1?").arg(label)) !=
        QMessageBox::Yes) {
        return;
    }
    QList<ServerEntry> all = ServerEntry::loadAll();
    const int at = network_->currentData().toInt();
    if (at >= 0 && at < all.size()) {
        all.removeAt(at);
        ServerEntry::saveAll(all);
    }
    reloadNetworks(QString());
}

ServerEntry ConnectDialog::chosenNetwork() const {
    const int at = network_->currentData().toInt();
    return at >= 0 && at < networks_.size() ? networks_.at(at) : ServerEntry{};
}

}  // namespace miracle::gui
