// SPDX-License-Identifier: GPL-3.0-or-later

#include "miracle/gui/serverlistdialog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>

namespace miracle::gui {
namespace {

/// Splits a channel field ("#a #b, #c") into a clean list.
QStringList splitChannels(const QString& text) {
    return text.split(QRegularExpression(QStringLiteral("[\\s,]+")), Qt::SkipEmptyParts);
}

/// One raw line per non-empty line, with a leading "/quote"/"/raw" stripped so
/// what is stored is the bare protocol line.
QStringList rawLines(const QString& text) {
    QStringList out;
    for (const QString& raw : text.split(QLatin1Char('\n'))) {
        QString line = raw.trimmed();
        if (line.isEmpty()) {
            continue;
        }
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

}  // namespace

ServerListDialog::ServerListDialog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(tr("Server List"));
    resize(620, 460);

    list_ = new QListWidget(this);
    list_->setFixedWidth(180);

    name_ = new QLineEdit(this);
    host_ = new QLineEdit(this);
    port_ = new QSpinBox(this);
    port_->setRange(1, 65535);
    port_->setValue(6697);
    ssl_ = new QCheckBox(tr("SSL/TLS"), this);
    ssl_->setChecked(true);
    connect(ssl_, &QCheckBox::toggled, this, [this](bool on) {
        if (on && port_->value() == 6667) {
            port_->setValue(6697);
        } else if (!on && port_->value() == 6697) {
            port_->setValue(6667);
        }
    });

    nick_ = new QLineEdit(this);
    nick_->setPlaceholderText(tr("(default)"));
    login_ = new QLineEdit(this);
    login_->setPlaceholderText(tr("(optional)"));
    password_ = new QLineEdit(this);
    password_->setEchoMode(QLineEdit::Password);
    password_->setPlaceholderText(tr("(optional)"));
    sasl_ = new QCheckBox(tr("Authenticate with SASL"), this);
    channels_ = new QLineEdit(this);
    channels_->setPlaceholderText(tr("#chan1 #chan2"));
    onConnect_ = new QPlainTextEdit(this);
    onConnect_->setPlaceholderText(tr("Sent before registration, one per line,\n"
                                      "e.g. /quote PASS user:pass"));
    onConnect_->setTabChangesFocus(true);
    perform_ = new QPlainTextEdit(this);
    perform_->setPlaceholderText(tr("Commands to run on connect, one per line,\n"
                                    "e.g. /msg NickServ IDENTIFY yourpassword"));
    perform_->setTabChangesFocus(true);

    auto* portRow = new QHBoxLayout;
    portRow->setContentsMargins(0, 0, 0, 0);
    portRow->addWidget(port_);
    portRow->addSpacing(12);
    portRow->addWidget(ssl_);
    portRow->addStretch();

    auto* form = new QFormLayout;
    form->addRow(tr("Name:"), name_);
    form->addRow(tr("Server:"), host_);
    form->addRow(tr("Port:"), portRow);
    form->addRow(tr("Nick:"), nick_);
    form->addRow(tr("Login:"), login_);
    form->addRow(tr("Password:"), password_);
    form->addRow(QString(), sasl_);
    form->addRow(tr("Auto-join:"), channels_);
    form->addRow(tr("Send at connect:"), onConnect_);
    form->addRow(tr("Perform:"), perform_);

    auto* editBox = new QGroupBox(tr("Network"), this);
    editBox->setLayout(form);

    // The list, and Add / Remove beneath it.
    auto* add = new QPushButton(tr("Add"), this);
    auto* remove = new QPushButton(tr("Remove"), this);
    connect(add, &QPushButton::clicked, this, &ServerListDialog::addEntry);
    connect(remove, &QPushButton::clicked, this, &ServerListDialog::removeEntry);
    auto* listButtons = new QHBoxLayout;
    listButtons->addWidget(add);
    listButtons->addWidget(remove);
    auto* leftColumn = new QVBoxLayout;
    leftColumn->addWidget(list_, 1);
    leftColumn->addLayout(listButtons);

    auto* body = new QHBoxLayout;
    body->addLayout(leftColumn);
    body->addWidget(editBox, 1);

    auto* connectBtn = new QPushButton(tr("Connect"), this);
    connectBtn->setDefault(true);
    connect(connectBtn, &QPushButton::clicked, this, [this]() {
        commitForm();
        if (current_ < 0) {
            reject();
            return;
        }
        connect_ = true;
        ServerEntry::saveAll(entries_);
        accept();
    });

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, [this]() {
        commitForm();
        ServerEntry::saveAll(entries_);  // closing keeps edits, just does not connect
        reject();
    });

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(body, 1);
    layout->addWidget(connectBtn);
    layout->addWidget(buttons);

    connect(list_, &QListWidget::currentRowChanged, this, [this](int row) {
        commitForm();
        showEntry(row);
    });

    entries_ = ServerEntry::loadAll();
    rebuildList();
    if (!entries_.isEmpty()) {
        list_->setCurrentRow(0);
    } else {
        showEntry(-1);
    }
}

ServerEntry ServerListDialog::selectedEntry() const {
    if (current_ >= 0 && current_ < entries_.size()) {
        return entries_.at(current_);
    }
    return {};
}

QList<ServerEntry> ServerEntry::loadAll() {
    QSettings settings;
    QList<ServerEntry> entries;
    const int count = settings.beginReadArray(QStringLiteral("servers"));
    for (int i = 0; i < count; ++i) {
        settings.setArrayIndex(i);
        ServerEntry e;
        e.name = settings.value(QStringLiteral("name")).toString();
        e.host = settings.value(QStringLiteral("host")).toString();
        e.port = static_cast<std::uint16_t>(settings.value(QStringLiteral("port"), 6697).toUInt());
        e.tls = settings.value(QStringLiteral("tls"), true).toBool();
        e.nick = settings.value(QStringLiteral("nick")).toString();
        e.alternative = settings.value(QStringLiteral("alternative")).toString();
        e.realName = settings.value(QStringLiteral("realName")).toString();
        e.user = settings.value(QStringLiteral("user")).toString();
        e.login = settings.value(QStringLiteral("login")).toString();
        e.password = settings.value(QStringLiteral("password")).toString();
        e.sasl = settings.value(QStringLiteral("sasl"), false).toBool();
        e.channels = settings.value(QStringLiteral("channels")).toStringList();
        e.connectCommands = settings.value(QStringLiteral("connectCommands")).toStringList();
        e.perform = settings.value(QStringLiteral("perform")).toStringList();
        entries.append(e);
    }
    settings.endArray();
    return entries;
}

void ServerEntry::saveAll(const QList<ServerEntry>& entries) {
    QSettings settings;
    settings.remove(QStringLiteral("servers"));
    settings.beginWriteArray(QStringLiteral("servers"));
    for (int i = 0; i < entries.size(); ++i) {
        settings.setArrayIndex(i);
        const ServerEntry& e = entries.at(i);
        settings.setValue(QStringLiteral("name"), e.name);
        settings.setValue(QStringLiteral("host"), e.host);
        settings.setValue(QStringLiteral("port"), e.port);
        settings.setValue(QStringLiteral("tls"), e.tls);
        settings.setValue(QStringLiteral("nick"), e.nick);
        settings.setValue(QStringLiteral("alternative"), e.alternative);
        settings.setValue(QStringLiteral("realName"), e.realName);
        settings.setValue(QStringLiteral("user"), e.user);
        settings.setValue(QStringLiteral("login"), e.login);
        settings.setValue(QStringLiteral("password"), e.password);
        settings.setValue(QStringLiteral("sasl"), e.sasl);
        settings.setValue(QStringLiteral("channels"), e.channels);
        settings.setValue(QStringLiteral("connectCommands"), e.connectCommands);
        settings.setValue(QStringLiteral("perform"), e.perform);
    }
    settings.endArray();
}

void ServerListDialog::rebuildList() {
    const int keep = current_;
    list_->clear();
    for (const ServerEntry& e : entries_) {
        list_->addItem(e.name.isEmpty() ? e.host : e.name);
    }
    if (keep >= 0 && keep < entries_.size()) {
        list_->setCurrentRow(keep);
    }
}

void ServerListDialog::showEntry(int index) {
    current_ = index;
    const bool have = index >= 0 && index < entries_.size();
    if (!have) {
        name_->clear();
        host_->clear();
        nick_->clear();
        login_->clear();
        password_->clear();
        channels_->clear();
        onConnect_->clear();
        perform_->clear();
        return;
    }
    const ServerEntry& e = entries_.at(index);
    name_->setText(e.name);
    host_->setText(e.host);
    port_->setValue(e.port);
    ssl_->setChecked(e.tls);
    nick_->setText(e.nick);
    login_->setText(e.login);
    password_->setText(e.password);
    sasl_->setChecked(e.sasl);
    channels_->setText(e.channels.join(QLatin1Char(' ')));
    onConnect_->setPlainText(e.connectCommands.join(QLatin1Char('\n')));
    perform_->setPlainText(e.perform.join(QLatin1Char('\n')));
}

void ServerListDialog::commitForm() {
    if (current_ < 0 || current_ >= entries_.size()) {
        return;
    }
    ServerEntry& e = entries_[current_];
    e.name = name_->text().trimmed();
    e.host = host_->text().trimmed();
    e.port = static_cast<std::uint16_t>(port_->value());
    e.tls = ssl_->isChecked();
    e.nick = nick_->text().trimmed();
    e.login = login_->text().trimmed();
    e.password = password_->text();
    e.sasl = sasl_->isChecked();
    e.channels = splitChannels(channels_->text());
    e.connectCommands = rawLines(onConnect_->toPlainText());
    e.perform = perform_->toPlainText().split(QLatin1Char('\n'), Qt::SkipEmptyParts);

    // Keep the visible label in step with the name/host as it is typed.
    if (QListWidgetItem* item = list_->item(current_)) {
        item->setText(e.name.isEmpty() ? e.host : e.name);
    }
}

void ServerListDialog::addEntry() {
    commitForm();
    ServerEntry e;
    e.name = tr("New network");
    entries_.append(e);
    rebuildList();
    list_->setCurrentRow(entries_.size() - 1);
    name_->setFocus();
    name_->selectAll();
}

void ServerListDialog::removeEntry() {
    if (current_ < 0 || current_ >= entries_.size()) {
        return;
    }
    entries_.removeAt(current_);
    current_ = -1;
    rebuildList();
    if (!entries_.isEmpty()) {
        list_->setCurrentRow(0);
    } else {
        showEntry(-1);
    }
}

}  // namespace miracle::gui
