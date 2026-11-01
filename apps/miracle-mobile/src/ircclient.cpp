// SPDX-License-Identifier: GPL-3.0-or-later

#include "ircclient.h"

#include <QRegularExpression>
#include <QSettings>
#include <QTimer>

#include <algorithm>

#include "miracle/casemap.h"
#include "miracle/format.h"
#include "miracle/parser.h"
#include "miracle/version.h"

namespace miracle::mobile {

namespace {

QString qs(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

std::string ss(const QString& text) {
    return text.toStdString();
}

/// Splits off the first word, for command arguments.
std::pair<QString, QString> firstWord(const QString& text) {
    const QString trimmed = text.trimmed();
    const qsizetype space = trimmed.indexOf(QLatin1Char(' '));
    if (space < 0) {
        return {trimmed, QString()};
    }
    return {trimmed.left(space), trimmed.mid(space + 1).trimmed()};
}

const QString kGrey = QStringLiteral("#7a8599");

}  // namespace

// --- NetworkConfig -----------------------------------------------------------

QVariantMap NetworkConfig::toMap() const {
    return {
        {QStringLiteral("name"), name},
        {QStringLiteral("host"), host},
        {QStringLiteral("port"), port},
        {QStringLiteral("tls"), tls},
        {QStringLiteral("allowInvalidCertificates"), allowInvalidCertificates},
        {QStringLiteral("nick"), nick},
        {QStringLiteral("altNick"), altNick},
        {QStringLiteral("user"), user},
        {QStringLiteral("realName"), realName},
        {QStringLiteral("password"), password},
        {QStringLiteral("saslAccount"), saslAccount},
        {QStringLiteral("saslPassword"), saslPassword},
        {QStringLiteral("channels"), channels.join(QLatin1Char(' '))},
        {QStringLiteral("autoConnect"), autoConnect},
    };
}

NetworkConfig NetworkConfig::fromMap(const QVariantMap& map) {
    NetworkConfig config;
    config.name = map.value(QStringLiteral("name")).toString().trimmed();
    config.host = map.value(QStringLiteral("host")).toString().trimmed();
    config.port = map.value(QStringLiteral("port"), 6697).toInt();
    config.tls = map.value(QStringLiteral("tls"), true).toBool();
    config.allowInvalidCertificates =
        map.value(QStringLiteral("allowInvalidCertificates"), false).toBool();
    config.nick = map.value(QStringLiteral("nick")).toString().trimmed();
    config.altNick = map.value(QStringLiteral("altNick")).toString().trimmed();
    config.user = map.value(QStringLiteral("user")).toString().trimmed();
    config.realName = map.value(QStringLiteral("realName")).toString().trimmed();
    config.password = map.value(QStringLiteral("password")).toString();
    config.saslAccount = map.value(QStringLiteral("saslAccount")).toString().trimmed();
    config.saslPassword = map.value(QStringLiteral("saslPassword")).toString();
    config.channels = map.value(QStringLiteral("channels"))
                          .toString()
                          .split(QRegularExpression(QStringLiteral("[\\s,]+")),
                                 Qt::SkipEmptyParts);
    config.autoConnect = map.value(QStringLiteral("autoConnect"), true).toBool();
    if (config.port <= 0 || config.port > 65535) {
        config.port = config.tls ? 6697 : 6667;
    }
    return config;
}

// --- construction and persistence -------------------------------------------

IrcClient::IrcClient(QObject* parent) : QAbstractListModel(parent) {
    loadNetworks();
    rebuildRows();
    for (const auto& net : nets_) {
        if (net->config.autoConnect) {
            dial(*net);
        }
    }
}

IrcClient::~IrcClient() = default;

void IrcClient::loadNetworks() {
    QSettings settings;
    const int count = settings.beginReadArray(QStringLiteral("networks"));
    for (int i = 0; i < count; ++i) {
        settings.setArrayIndex(i);
        QVariantMap map;
        for (const QString& key : settings.childKeys()) {
            map.insert(key, settings.value(key));
        }
        addNet(NetworkConfig::fromMap(map));
    }
    settings.endArray();
}

void IrcClient::storeNetworks() const {
    QSettings settings;
    settings.remove(QStringLiteral("networks"));
    settings.beginWriteArray(QStringLiteral("networks"), static_cast<int>(nets_.size()));
    for (std::size_t i = 0; i < nets_.size(); ++i) {
        settings.setArrayIndex(static_cast<int>(i));
        const QVariantMap map = nets_[i]->config.toMap();
        for (auto it = map.begin(); it != map.end(); ++it) {
            settings.setValue(it.key(), it.value());
        }
    }
    settings.endArray();
}

IrcClient::Net& IrcClient::addNet(NetworkConfig config) {
    auto net = std::make_unique<Net>();
    net->config = std::move(config);
    net->reconnect = new QTimer(this);
    net->reconnect->setSingleShot(true);
    Net* raw = net.get();
    connect(net->reconnect, &QTimer::timeout, this, [this, raw]() { dial(*raw); });

    auto status = std::make_unique<Buffer>();
    status->kind = BufferKind::Status;
    status->messages = new MessageModel(this);
    net->buffers.push_back(std::move(status));

    nets_.push_back(std::move(net));
    return *raw;
}

// --- the list model -----------------------------------------------------------

int IrcClient::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(rows_.size());
}

QVariant IrcClient::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= rows_.size()) {
        return {};
    }
    const Buffer* buffer = rows_.at(index.row());
    const Net* net = netOf(buffer);
    switch (role) {
        case NameRole:
            return buffer->kind == BufferKind::Status ? displayName(*net) : buffer->name;
        case KindRole:
            return buffer->kind == BufferKind::Status    ? QStringLiteral("status")
                   : buffer->kind == BufferKind::Channel ? QStringLiteral("channel")
                                                          : QStringLiteral("query");
        case NetworkRole: return displayName(*net);
        case NetworkIndexRole: {
            for (std::size_t i = 0; i < nets_.size(); ++i) {
                if (nets_[i].get() == net) {
                    return static_cast<int>(i);
                }
            }
            return -1;
        }
        case UnreadRole: return buffer->unread;
        case HighlightRole: return buffer->highlight;
        case ConnectedRole: return net->registered;
        case JoinedRole: return buffer->kind != BufferKind::Channel || buffer->joined;
        default: return {};
    }
}

QHash<int, QByteArray> IrcClient::roleNames() const {
    return {{NameRole, "name"},           {KindRole, "kind"},
            {NetworkRole, "network"},     {NetworkIndexRole, "networkIndex"},
            {UnreadRole, "unread"},       {HighlightRole, "highlight"},
            {ConnectedRole, "connected"}, {JoinedRole, "joined"}};
}

void IrcClient::rebuildRows() {
    beginResetModel();
    rows_.clear();
    for (const auto& net : nets_) {
        // Status first, then channels, then queries, each alphabetical: the
        // order a list of windows is read in.
        std::vector<Buffer*> rest;
        for (const auto& buffer : net->buffers) {
            if (buffer->kind != BufferKind::Status) {
                rest.push_back(buffer.get());
            }
        }
        std::sort(rest.begin(), rest.end(), [](const Buffer* a, const Buffer* b) {
            if (a->kind != b->kind) {
                return a->kind == BufferKind::Channel;
            }
            return a->name.compare(b->name, Qt::CaseInsensitive) < 0;
        });
        rows_.append(net->buffers.front().get());
        for (Buffer* buffer : rest) {
            rows_.append(buffer);
        }
    }
    if (current_ != nullptr && !rows_.contains(current_)) {
        current_ = nullptr;
    }
    if (current_ == nullptr && !rows_.isEmpty()) {
        current_ = rows_.front();
    }
    endResetModel();
    emit currentChanged();
    emit currentTopicChanged();
    emit currentNicksChanged();
    emit networksChanged();
    emit unreadChanged();
}

void IrcClient::touchRow(const Buffer* buffer) {
    const qsizetype row = rows_.indexOf(const_cast<Buffer*>(buffer));
    if (row >= 0) {
        emit dataChanged(index(static_cast<int>(row)), index(static_cast<int>(row)));
    }
}

IrcClient::Net* IrcClient::netOf(const Buffer* buffer) const {
    for (const auto& net : nets_) {
        for (const auto& owned : net->buffers) {
            if (owned.get() == buffer) {
                return net.get();
            }
        }
    }
    return nullptr;
}

// --- the window in front -----------------------------------------------------

int IrcClient::currentIndex() const {
    return static_cast<int>(rows_.indexOf(current_));
}

void IrcClient::setCurrentIndex(int index) {
    if (index < 0 || index >= rows_.size()) {
        return;
    }
    current_ = rows_.at(index);
    current_->unread = 0;
    current_->highlight = false;
    touchRow(current_);
    emit currentChanged();
    emit currentTopicChanged();
    emit currentNicksChanged();
    emit networksChanged();
    emit unreadChanged();
}

MessageModel* IrcClient::currentMessages() const {
    return current_ != nullptr ? current_->messages : nullptr;
}

QString IrcClient::currentTitle() const {
    if (current_ == nullptr) {
        return QStringLiteral("MiracleIRC");
    }
    return current_->kind == BufferKind::Status ? displayName(*netOf(current_)) : current_->name;
}

QString IrcClient::currentTopic() const {
    if (current_ == nullptr) {
        return {};
    }
    if (current_->kind == BufferKind::Status) {
        const Net* net = netOf(current_);
        return net->registered ? tr("Connected as %1").arg(qs(net->link->session.network().myNick()))
               : net->link && net->link->connection.isConnected() ? tr("Connecting…")
                                                                  : tr("Not connected");
    }
    return qs(stripFormatting(ss(current_->topic)));
}

QString IrcClient::currentKind() const {
    if (current_ == nullptr) {
        return {};
    }
    return current_->kind == BufferKind::Status    ? QStringLiteral("status")
           : current_->kind == BufferKind::Channel ? QStringLiteral("channel")
                                                    : QStringLiteral("query");
}

QString IrcClient::currentNetwork() const {
    return current_ != nullptr ? displayName(*netOf(current_)) : QString();
}

bool IrcClient::currentConnected() const {
    return current_ != nullptr && netOf(current_)->registered;
}

QStringList IrcClient::currentNicks() const {
    if (current_ == nullptr || current_->kind != BufferKind::Channel) {
        return {};
    }
    const Net* net = netOf(current_);
    if (!net->link) {
        return {};
    }
    const Network& network = net->link->session.network();
    const Channel* channel = network.channel(ss(current_->name));
    if (channel == nullptr) {
        return {};
    }
    const PrefixMap& prefixes = network.isupport().prefixes();
    std::vector<std::pair<int, QString>> ranked;
    for (const User& user : channel->users()) {
        const char top = prefixes.highest(user.prefixes);
        const auto rank = top == '\0' ? prefixes.prefixes.size() : prefixes.prefixes.find(top);
        ranked.emplace_back(static_cast<int>(rank),
                            (top == '\0' ? QString() : QString(QLatin1Char(top))) + qs(user.nick));
    }
    std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) {
        if (a.first != b.first) {
            return a.first < b.first;
        }
        return a.second.compare(b.second, Qt::CaseInsensitive) < 0;
    });
    QStringList nicks;
    nicks.reserve(static_cast<qsizetype>(ranked.size()));
    for (const auto& entry : ranked) {
        nicks.append(entry.second);
    }
    return nicks;
}

QVariantList IrcClient::networks() const {
    QVariantList list;
    for (const auto& net : nets_) {
        list.append(QVariantMap{
            {QStringLiteral("name"), displayName(*net)},
            {QStringLiteral("host"), net->config.host},
            {QStringLiteral("connected"), net->registered},
            {QStringLiteral("connecting"),
             !net->registered && !net->userQuit},
        });
    }
    return list;
}

int IrcClient::unreadHighlights() const {
    int count = 0;
    for (const Buffer* buffer : rows_) {
        if (buffer->highlight) {
            ++count;
        }
    }
    return count;
}

QString IrcClient::version() const {
    return qs(kVersionFull);
}

QString IrcClient::displayName(const Net& net) const {
    if (net.link) {
        const std::string_view announced = net.link->session.network().isupport().networkName();
        if (!announced.empty()) {
            return qs(announced);
        }
    }
    return net.config.name.isEmpty() ? net.config.host : net.config.name;
}

IrcClient::Buffer* IrcClient::findBuffer(Net& net, const QString& name) const {
    const CaseMapping mapping =
        net.link ? net.link->session.network().caseMapping() : CaseMapping::Rfc1459;
    for (const auto& buffer : net.buffers) {
        if (buffer->kind != BufferKind::Status &&
            iequals(ss(buffer->name), ss(name), mapping)) {
            return buffer.get();
        }
    }
    return nullptr;
}

IrcClient::Buffer& IrcClient::buffer(Net& net, const QString& name, BufferKind kind) {
    if (kind == BufferKind::Status || name.isEmpty()) {
        return *net.buffers.front();
    }
    if (Buffer* existing = findBuffer(net, name)) {
        return *existing;
    }
    auto created = std::make_unique<Buffer>();
    created->name = name;
    created->kind = kind;
    created->messages = new MessageModel(this);
    Buffer& ref = *created;
    net.buffers.push_back(std::move(created));
    rebuildRows();
    return ref;
}

void IrcClient::closeBuffer(Net& net, Buffer* buffer) {
    if (buffer == nullptr || buffer->kind == BufferKind::Status) {
        return;
    }
    const bool wasCurrent = buffer == current_;
    const auto it = std::find_if(net.buffers.begin(), net.buffers.end(),
                                 [buffer](const auto& owned) { return owned.get() == buffer; });
    if (it == net.buffers.end()) {
        return;
    }
    (*it)->messages->deleteLater();
    net.buffers.erase(it);
    if (wasCurrent) {
        current_ = net.buffers.front().get();
    }
    rebuildRows();
}

IrcClient::Buffer& IrcClient::frontOf(Net& net) {
    if (current_ != nullptr && netOf(current_) == &net) {
        return *current_;
    }
    return *net.buffers.front();
}

// --- connecting --------------------------------------------------------------

void IrcClient::connectNetwork(int index) {
    if (index < 0 || index >= static_cast<int>(nets_.size())) {
        return;
    }
    Net& net = *nets_[static_cast<std::size_t>(index)];
    net.attempts = 0;
    dial(net);
}

void IrcClient::disconnectNetwork(int index) {
    if (index < 0 || index >= static_cast<int>(nets_.size())) {
        return;
    }
    Net& net = *nets_[static_cast<std::size_t>(index)];
    net.userQuit = true;
    net.reconnect->stop();
    if (net.link && net.link->connection.isConnected()) {
        net.link->session.quit(ss(QStringLiteral("MiracleIRC mobile")));
        net.link->connection.flush();
        net.link->connection.disconnectFromServer();
    }
    emit networksChanged();
}

void IrcClient::dial(Net& net) {
    net.reconnect->stop();
    net.userQuit = false;
    if (net.config.host.isEmpty()) {
        return;
    }
    if (net.link && net.link->connection.isConnected()) {
        return;
    }

    SessionConfig config;
    const QString nick = net.config.nick.isEmpty() ? QStringLiteral("miracle") : net.config.nick;
    config.nick = ss(nick);
    config.user = ss(net.config.user.isEmpty() ? nick : net.config.user);
    config.realName = ss(net.config.realName.isEmpty() ? QStringLiteral("MiracleIRC")
                                                       : net.config.realName);
    config.password = ss(net.config.password);
    config.saslAccount = ss(net.config.saslAccount);
    config.saslPassword = ss(net.config.saslPassword);
    config.version = "MiracleIRC " + std::string(kVersionShort) + " (mobile)";
    if (!net.config.altNick.isEmpty()) {
        config.alternativeNicks.push_back(ss(net.config.altNick));
    }

    // The old link, if any, has finished: it is only replaced from a timer or
    // a tap, never from inside one of its own callbacks.
    net.link = std::make_unique<Link>(std::move(config));
    Net* raw = &net;
    net.link->bus.observe([this, raw](const Event& event) { onEvent(*raw, event); });
    net.link->connection.setAllowInvalidCertificates(net.config.allowInvalidCertificates);
    connect(&net.link->connection, &net::Connection::diagnostic, this,
            [this, raw](const QString& text) {
                line(*raw, *raw->buffers.front(), MessageModel::Kind::Error, QString(),
                     ss(text));
            });
    net.link->connection.connectToServer(net.config.host,
                                         static_cast<std::uint16_t>(net.config.port),
                                         net.config.tls);
    emit networksChanged();
}

void IrcClient::scheduleReconnect(Net& net) {
    if (net.userQuit) {
        return;
    }
    // 5 s, doubling to two minutes: soon enough after a tunnel, slow enough
    // not to hammer a server that is down.
    const int delay = std::min(5 << std::min(net.attempts, 5), 120);
    ++net.attempts;
    line(net, *net.buffers.front(), MessageModel::Kind::Server, QString(),
         ss(tr("Reconnecting in %1 s…").arg(delay)));
    net.reconnect->start(delay * 1000);
}

void IrcClient::resume() {
    for (const auto& net : nets_) {
        if (!net->userQuit && net->reconnect->isActive()) {
            net->attempts = 0;
            dial(*net);
        }
    }
}

void IrcClient::shutdown() {
    for (const auto& net : nets_) {
        net->userQuit = true;
        net->reconnect->stop();
        if (net->link && net->link->connection.isConnected()) {
            net->link->session.quit("MiracleIRC mobile");
            net->link->connection.flush();
        }
    }
}

QVariantMap IrcClient::networkConfig(int index) const {
    if (index < 0 || index >= static_cast<int>(nets_.size())) {
        NetworkConfig fresh;
        fresh.nick = QStringLiteral("miracle");
        return fresh.toMap();
    }
    return nets_[static_cast<std::size_t>(index)]->config.toMap();
}

int IrcClient::saveNetwork(int index, const QVariantMap& map) {
    NetworkConfig config = NetworkConfig::fromMap(map);
    int saved = index;
    if (index < 0 || index >= static_cast<int>(nets_.size())) {
        addNet(std::move(config));
        saved = static_cast<int>(nets_.size()) - 1;
        storeNetworks();
        rebuildRows();
        connectNetwork(saved);
        return saved;
    }
    Net& net = *nets_[static_cast<std::size_t>(index)];
    const bool redial = net.config.host != config.host || net.config.port != config.port ||
                        net.config.tls != config.tls || net.config.password != config.password;
    net.config = std::move(config);
    storeNetworks();
    if (redial && net.link && net.link->connection.isConnected()) {
        disconnectNetwork(index);
        QTimer::singleShot(500, this, [this, index]() { connectNetwork(index); });
    }
    rebuildRows();
    return saved;
}

void IrcClient::removeNetwork(int index) {
    if (index < 0 || index >= static_cast<int>(nets_.size())) {
        return;
    }
    disconnectNetwork(index);
    // Kept alive until the event loop is past any callback of its own.
    std::shared_ptr<Net> doomed(std::move(nets_[static_cast<std::size_t>(index)]));
    nets_.erase(nets_.begin() + index);
    if (current_ != nullptr && netOf(current_) == nullptr) {
        current_ = nullptr;
    }
    storeNetworks();
    rebuildRows();
    QTimer::singleShot(1000, this, [doomed]() {
        for (const auto& buffer : doomed->buffers) {
            buffer->messages->deleteLater();
        }
    });
}

// --- lines ---------------------------------------------------------------------

QDateTime IrcClient::when(const std::string& time) {
    if (!time.empty()) {
        QDateTime stamp = QDateTime::fromString(qs(time), Qt::ISODateWithMs);
        if (stamp.isValid()) {
            return stamp.toLocalTime();
        }
    }
    return QDateTime::currentDateTime();
}

bool IrcClient::mentions(const Net& net, std::string_view text) const {
    if (!net.link) {
        return false;
    }
    const QString me = qs(net.link->session.network().myNick());
    if (me.isEmpty()) {
        return false;
    }
    // The nick as a word of its own: "fred" in "fred: hi" and "hi fred!", not
    // in "alfredo".
    const QRegularExpression word(
        QStringLiteral("(^|[^\\w\\[\\]\\\\`^{|}-])%1($|[^\\w\\[\\]\\\\`^{|}-])")
            .arg(QRegularExpression::escape(me)),
        QRegularExpression::CaseInsensitiveOption);
    return word.match(qs(stripFormatting(text))).hasMatch();
}

void IrcClient::line(Net& net, Buffer& buffer, MessageModel::Kind kind, const QString& nick,
                     std::string_view text, const std::string& time, bool highlight,
                     bool linkify) {
    using Kind = MessageModel::Kind;
    const QDateTime stamp = when(time);
    const std::string chanTypes =
        net.link ? std::string(net.link->session.network().isupport().chanTypes()) : "#&";
    const QString body = toHtml(text, chanTypes, ink_, linkify);
    const QString who = nick.toHtmlEscaped();

    QString html = QStringLiteral("<span style=\"color:%1\">%2</span> ")
                       .arg(kGrey, stamp.toString(QStringLiteral("HH:mm")));
    switch (kind) {
        case Kind::Message:
            html += QStringLiteral("<b style=\"color:%1\">%2</b> %3")
                        .arg(nickColor(nick).name(), who, body);
            break;
        case Kind::Own:
            html += QStringLiteral("<b style=\"color:#ffd54f\">%1</b> %2").arg(who, body);
            break;
        case Kind::Action:
            html += QStringLiteral("<i style=\"color:%1\">• %2 %3</i>")
                        .arg(nickColor(nick).name(), who, body);
            break;
        case Kind::Notice:
            html += QStringLiteral("<span style=\"color:#ffab40\">-%1-</span> %2").arg(who, body);
            break;
        case Kind::Event:
            html += QStringLiteral("<span style=\"color:#81c784\">%1</span>").arg(body);
            break;
        case Kind::Server:
            html += QStringLiteral("<span style=\"color:#90a4ae\">%1</span>").arg(body);
            break;
        case Kind::Error:
            html += QStringLiteral("<span style=\"color:#ef5350\">%1</span>").arg(body);
            break;
    }
    buffer.messages->append({stamp, kind, html, highlight});

    if (&buffer == current_) {
        return;
    }
    const bool spoken = kind == Kind::Message || kind == Kind::Action || kind == Kind::Notice;
    if (spoken) {
        ++buffer.unread;
    }
    if (highlight) {
        buffer.highlight = true;
        emit unreadChanged();
    }
    if (spoken || highlight) {
        touchRow(&buffer);
    }
}

// --- events -------------------------------------------------------------------

void IrcClient::onEvent(Net& net, const Event& event) {
    using Kind = MessageModel::Kind;
    Buffer& status = *net.buffers.front();
    const bool currentHere = current_ != nullptr && netOf(current_) == &net;

    std::visit(
        [&](const auto& e) {
            using T = std::decay_t<decltype(e)>;

            if constexpr (std::is_same_v<T, ev::Connecting>) {
                line(net, status, Kind::Server, QString(),
                     ss(tr("Connecting to %1:%2%3")
                            .arg(qs(e.host))
                            .arg(e.port)
                            .arg(e.tls ? tr(" (TLS)") : QString())));

            } else if constexpr (std::is_same_v<T, ev::Registered>) {
                net.registered = true;
                net.attempts = 0;
                line(net, status, Kind::Server, QString(),
                     ss(tr("Connected as %1").arg(qs(e.nick))));
                // Every channel in the setup, and every channel window still
                // open from before a drop.
                QStringList channels = net.config.channels;
                for (const auto& buffer : net.buffers) {
                    if (buffer->kind == BufferKind::Channel &&
                        !channels.contains(buffer->name, Qt::CaseInsensitive)) {
                        channels.append(buffer->name);
                    }
                }
                for (const QString& channel : channels) {
                    net.link->session.join(ss(channel));
                }
                rebuildRows();  // the network's own name has arrived by now

            } else if constexpr (std::is_same_v<T, ev::Disconnected>) {
                net.registered = false;
                for (const auto& buffer : net.buffers) {
                    buffer->joined = false;
                }
                line(net, status, Kind::Error, QString(),
                     ss(tr("Disconnected: %1").arg(qs(e.reason))));
                emit networksChanged();
                emit currentTopicChanged();
                emit currentNicksChanged();
                scheduleReconnect(net);

            } else if constexpr (std::is_same_v<T, ev::ChannelMessage>) {
                const bool mention = mentions(net, e.text);
                Buffer& target = buffer(net, qs(e.channel), BufferKind::Channel);
                line(net, target, e.action ? Kind::Action : Kind::Message, qs(e.from.nick),
                     e.text, e.time, mention);
                if (mention) {
                    emit notify(QStringLiteral("%1 %2").arg(qs(e.from.nick), qs(e.channel)),
                                qs(stripFormatting(e.text)));
                }

            } else if constexpr (std::is_same_v<T, ev::PrivateMessage>) {
                Buffer& target = buffer(net, qs(e.from.nick), BufferKind::Query);
                line(net, target, e.action ? Kind::Action : Kind::Message, qs(e.from.nick),
                     e.text, e.time, true);
                emit notify(qs(e.from.nick), qs(stripFormatting(e.text)));

            } else if constexpr (std::is_same_v<T, ev::NoticeMessage>) {
                Buffer& target =
                    net.link->session.network().isChannel(e.target)
                        ? buffer(net, qs(e.target), BufferKind::Channel)
                    : e.from.isServer() ? status
                                        : frontOf(net);
                line(net, target, Kind::Notice, qs(e.from.nick), e.text, e.time);

            } else if constexpr (std::is_same_v<T, ev::CtcpRequest>) {
                if (e.command == "DCC") {
                    return;  // no file transfer on the phone
                }
                line(net, frontOf(net), Kind::Server, QString(),
                     ss(tr("[ctcp] %1 requested %2").arg(qs(e.from.nick), qs(e.command))),
                     e.time);

            } else if constexpr (std::is_same_v<T, ev::CtcpReply>) {
                line(net, frontOf(net), Kind::Server, QString(),
                     ss(tr("[ctcp] %1 replied: %2 %3")
                            .arg(qs(e.from.nick), qs(e.command), qs(e.args))),
                     e.time);

            } else if constexpr (std::is_same_v<T, ev::Joined>) {
                Buffer& target = buffer(net, qs(e.channel), BufferKind::Channel);
                if (e.self) {
                    target.joined = true;
                    line(net, target, Kind::Event, QString(),
                         ss(tr("You joined %1").arg(qs(e.channel))), e.time);
                    if (net.switchTo.compare(qs(e.channel), Qt::CaseInsensitive) == 0) {
                        net.switchTo.clear();
                        setCurrentIndex(static_cast<int>(rows_.indexOf(&target)));
                    }
                    touchRow(&target);
                } else {
                    line(net, target, Kind::Event, QString(),
                         ss(tr("%1 (%2@%3) joined")
                                .arg(qs(e.who.nick), qs(e.who.user), qs(e.who.host))),
                         e.time, false, false);
                }
                if (&target == current_) {
                    emit currentNicksChanged();
                }

            } else if constexpr (std::is_same_v<T, ev::Parted>) {
                Buffer* target = findBuffer(net, qs(e.channel));
                if (target == nullptr) {
                    return;
                }
                if (e.self) {
                    target->joined = false;
                    touchRow(target);
                }
                line(net, *target, Kind::Event, QString(),
                     ss(e.reason.empty()
                            ? tr("%1 left").arg(qs(e.who.nick))
                            : tr("%1 left (%2)").arg(qs(e.who.nick), qs(e.reason))),
                     e.time);
                if (target == current_) {
                    emit currentNicksChanged();
                }

            } else if constexpr (std::is_same_v<T, ev::Kicked>) {
                Buffer* target = findBuffer(net, qs(e.channel));
                if (target == nullptr) {
                    return;
                }
                if (e.self) {
                    target->joined = false;
                    touchRow(target);
                }
                line(net, *target, Kind::Event, QString(),
                     ss(tr("%1 was kicked by %2 (%3)")
                            .arg(qs(e.who), qs(e.by.nick), qs(e.reason))),
                     e.time, e.self);
                if (target == current_) {
                    emit currentNicksChanged();
                }

            } else if constexpr (std::is_same_v<T, ev::Quit>) {
                const std::string text =
                    ss(e.reason.empty()
                           ? tr("%1 quit").arg(qs(e.who.nick))
                           : tr("%1 quit (%2)").arg(qs(e.who.nick), qs(e.reason)));
                for (const std::string& channel : e.channels) {
                    if (Buffer* target = findBuffer(net, qs(channel))) {
                        line(net, *target, Kind::Event, QString(), text, e.time);
                    }
                }
                if (Buffer* query = findBuffer(net, qs(e.who.nick))) {
                    line(net, *query, Kind::Event, QString(), text, e.time);
                }
                if (currentHere) {
                    emit currentNicksChanged();
                }

            } else if constexpr (std::is_same_v<T, ev::NickChanged>) {
                const std::string text =
                    ss(tr("%1 is now known as %2").arg(qs(e.from), qs(e.to)));
                const Network& network = net.link->session.network();
                for (const auto& buffer : net.buffers) {
                    if (buffer->kind != BufferKind::Channel) {
                        continue;
                    }
                    const Channel* channel = network.channel(ss(buffer->name));
                    if (channel != nullptr && channel->hasUser(e.to, network.caseMapping())) {
                        line(net, *buffer, Kind::Event, QString(), text, e.time);
                    }
                }
                if (Buffer* query = findBuffer(net, qs(e.from))) {
                    query->name = qs(e.to);
                    line(net, *query, Kind::Event, QString(), text, e.time);
                    rebuildRows();
                }
                if (e.self) {
                    line(net, status, Kind::Server, QString(), text, e.time);
                    emit currentTopicChanged();
                }
                if (currentHere) {
                    emit currentNicksChanged();
                }

            } else if constexpr (std::is_same_v<T, ev::TopicChanged>) {
                Buffer& target = buffer(net, qs(e.channel), BufferKind::Channel);
                target.topic = qs(e.topic);
                if (e.who.empty()) {
                    line(net, target, Kind::Server, QString(),
                         ss(tr("Topic: ")) + e.topic, e.time);
                } else {
                    line(net, target, Kind::Event, QString(),
                         ss(tr("%1 changed the topic to: ").arg(qs(e.who.nick))) + e.topic,
                         e.time);
                }
                if (&target == current_) {
                    emit currentTopicChanged();
                }

            } else if constexpr (std::is_same_v<T, ev::ModesChanged>) {
                QString text = qs(e.modes);
                for (const std::string& arg : e.args) {
                    text += QLatin1Char(' ') + qs(arg);
                }
                const QString by = e.who.empty() ? tr("server") : qs(e.who.nick);
                if (net.link->session.network().isChannel(e.target)) {
                    Buffer& target = buffer(net, qs(e.target), BufferKind::Channel);
                    line(net, target, Kind::Event, QString(),
                         ss(tr("%1 sets mode %2").arg(by, text)), e.time);
                    if (&target == current_) {
                        emit currentNicksChanged();
                    }
                } else {
                    line(net, status, Kind::Server, QString(),
                         ss(tr("%1 sets mode %2").arg(by, text)), e.time);
                }

            } else if constexpr (std::is_same_v<T, ev::NamesComplete>) {
                if (current_ != nullptr && current_->kind == BufferKind::Channel &&
                    currentHere) {
                    emit currentNicksChanged();
                }

            } else if constexpr (std::is_same_v<T, ev::Numeric>) {
                onNumeric(net, e);

            } else if constexpr (std::is_same_v<T, ev::ServerError>) {
                line(net, status, Kind::Error, QString(), e.text);
            }
        },
        event);
}

void IrcClient::onNumeric(Net& net, const ev::Numeric& numeric) {
    using Kind = MessageModel::Kind;
    Buffer& status = *net.buffers.front();
    const std::vector<std::string>& params = numeric.params;
    const QString subject = params.size() > 1 ? qs(params[1]) : QString();

    switch (numeric.code) {
        case 1: case 5: case 332: case 333: case 353: case 366: case 433:
            return;  // shown by their own events, or nothing worth showing

        case 311:  // RPL_WHOISUSER
            line(net, frontOf(net), Kind::Server, QString(),
                 ss(tr("%1 is %2@%3 (%4)")
                        .arg(subject, qs(params.size() > 2 ? params[2] : ""),
                             qs(params.size() > 3 ? params[3] : ""), qs(numeric.text))),
                 {}, false, false);
            return;
        case 312:  // RPL_WHOISSERVER
            line(net, frontOf(net), Kind::Server, QString(),
                 ss(tr("%1 is on %2").arg(subject, qs(params.size() > 2 ? params[2] : ""))));
            return;
        case 317:  // RPL_WHOISIDLE
            line(net, frontOf(net), Kind::Server, QString(),
                 ss(tr("%1 has been idle %2 s")
                        .arg(subject, qs(params.size() > 2 ? params[2] : "?"))));
            return;
        case 330:  // RPL_WHOISACCOUNT
            line(net, frontOf(net), Kind::Server, QString(),
                 ss(tr("%1 is logged in as %2")
                        .arg(subject, qs(params.size() > 2 ? params[2] : ""))));
            return;
        case 301: case 313: case 319: case 320: case 335: case 338: case 378: case 671:
            line(net, frontOf(net), Kind::Server, QString(),
                 ss(subject + QLatin1Char(' ')) + numeric.text);
            return;
        case 318:  // RPL_ENDOFWHOIS
            return;

        default:
            break;
    }

    if (numeric.code >= 400 && numeric.code < 600) {
        // An error answers something the user just did, so it goes where
        // they are looking.
        QString text = qs(numeric.text);
        if (!subject.isEmpty() && params.size() > 2) {
            text = subject + QStringLiteral(": ") + text;
        }
        line(net, frontOf(net), Kind::Error, QString(), ss(text));
        return;
    }
    if (!numeric.text.empty()) {
        line(net, status, Kind::Server, QString(), numeric.text);
    }
}

// --- input ----------------------------------------------------------------------

void IrcClient::sendInput(const QString& text) {
    if (current_ == nullptr) {
        return;
    }
    Net& net = *netOf(current_);
    Buffer& here = *current_;
    // A paste of several lines is several messages.
    for (const QString& raw : text.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QString input = raw.trimmed().isEmpty() ? QString() : raw;
        if (input.isEmpty()) {
            continue;
        }
        if (input.startsWith(QLatin1Char('/')) && !input.startsWith(QStringLiteral("//"))) {
            const auto [name, rest] = firstWord(input.mid(1));
            runCommand(net, here, name.toLower(), rest);
        } else {
            say(net, here, input.startsWith(QStringLiteral("//")) ? input.mid(1) : input, false);
        }
    }
}

void IrcClient::say(Net& net, Buffer& buffer, const QString& text, bool action) {
    using Kind = MessageModel::Kind;
    if (buffer.kind == BufferKind::Status) {
        line(net, buffer, Kind::Error, QString(),
             ss(tr("This is the server window — join a channel, or use /msg")));
        return;
    }
    if (!net.registered) {
        line(net, buffer, Kind::Error, QString(), ss(tr("Not connected")));
        return;
    }
    const QString me = qs(net.link->session.network().myNick());
    if (action) {
        net.link->session.action(ss(buffer.name), ss(text));
        line(net, buffer, Kind::Action, me, ss(text));
    } else {
        net.link->session.privmsg(ss(buffer.name), ss(text));
        line(net, buffer, Kind::Own, me, ss(text));
    }
}

void IrcClient::runCommand(Net& net, Buffer& buffer, const QString& name, const QString& rest) {
    using Kind = MessageModel::Kind;
    const auto usage = [&](const QString& text) {
        line(net, buffer, Kind::Error, QString(), ss(tr("Usage: %1").arg(text)));
    };
    const QString here = buffer.kind == BufferKind::Status ? QString() : buffer.name;

    if (name == QLatin1String("connect") || name == QLatin1String("reconnect")) {
        net.attempts = 0;
        if (net.link && net.link->connection.isConnected()) {
            net.link->connection.disconnectFromServer();
        }
        dial(net);
        return;
    }
    if (name == QLatin1String("disconnect")) {
        for (std::size_t i = 0; i < nets_.size(); ++i) {
            if (nets_[i].get() == &net) {
                disconnectNetwork(static_cast<int>(i));
            }
        }
        return;
    }
    if (name == QLatin1String("clear")) {
        buffer.messages->clear();
        return;
    }
    if (name == QLatin1String("close")) {
        closeCurrent();
        return;
    }
    if (name == QLatin1String("help")) {
        line(net, buffer, Kind::Server, QString(),
             ss(tr("Commands: /join /part /msg /query /me /notice /nick /topic /whois "
                   "/op /deop /voice /devoice /kick /mode /away /ctcp /quote /close "
                   "/clear /connect /disconnect /quit")));
        return;
    }

    if (!net.registered && name != QLatin1String("quit")) {
        line(net, buffer, Kind::Error, QString(), ss(tr("Not connected")));
        return;
    }
    Session& session = net.link->session;

    if (name == QLatin1String("join") || name == QLatin1String("j")) {
        const auto [channels, key] = firstWord(rest);
        if (channels.isEmpty()) {
            usage(QStringLiteral("/join #channel [key]"));
            return;
        }
        const QStringList list = channels.split(QLatin1Char(','), Qt::SkipEmptyParts);
        for (QString channel : list) {
            if (!session.network().isChannel(ss(channel))) {
                channel.prepend(QLatin1Char('#'));
            }
            net.switchTo = list.size() == 1 ? channel : net.switchTo;
            session.join(ss(channel), ss(key));
        }
    } else if (name == QLatin1String("part") || name == QLatin1String("leave")) {
        auto [channel, reason] = firstWord(rest);
        if (!session.network().isChannel(ss(channel))) {
            reason = rest;
            channel = buffer.kind == BufferKind::Channel ? buffer.name : QString();
        }
        if (channel.isEmpty()) {
            usage(QStringLiteral("/part [#channel] [reason]"));
            return;
        }
        session.part(ss(channel), ss(reason));
    } else if (name == QLatin1String("msg") || name == QLatin1String("query") ||
               name == QLatin1String("q")) {
        const auto [to, text] = firstWord(rest);
        if (to.isEmpty() || (name == QLatin1String("msg") && text.isEmpty())) {
            usage(QStringLiteral("/%1 <nick> <text>").arg(name));
            return;
        }
        Buffer& target = session.network().isChannel(ss(to))
                             ? this->buffer(net, to, BufferKind::Channel)
                             : this->buffer(net, to, BufferKind::Query);
        if (name != QLatin1String("msg")) {
            setCurrentIndex(static_cast<int>(rows_.indexOf(&target)));
        }
        if (!text.isEmpty()) {
            session.privmsg(ss(to), ss(text));
            line(net, target, Kind::Own, qs(session.network().myNick()), ss(text));
        }
    } else if (name == QLatin1String("me")) {
        if (rest.isEmpty()) {
            usage(QStringLiteral("/me <action>"));
            return;
        }
        say(net, buffer, rest, true);
    } else if (name == QLatin1String("notice")) {
        const auto [to, text] = firstWord(rest);
        if (to.isEmpty() || text.isEmpty()) {
            usage(QStringLiteral("/notice <target> <text>"));
            return;
        }
        session.notice(ss(to), ss(text));
        line(net, buffer, Kind::Notice, qs(session.network().myNick()),
             ss(QStringLiteral("→ %1: %2").arg(to, text)));
    } else if (name == QLatin1String("nick")) {
        if (rest.isEmpty()) {
            usage(QStringLiteral("/nick <new nick>"));
            return;
        }
        session.sendCommand("NICK", {ss(firstWord(rest).first)});
    } else if (name == QLatin1String("topic")) {
        auto [channel, text] = firstWord(rest);
        if (!session.network().isChannel(ss(channel))) {
            text = rest;
            channel = here;
        }
        if (channel.isEmpty()) {
            usage(QStringLiteral("/topic [#channel] [new topic]"));
            return;
        }
        if (text.isEmpty()) {
            session.sendCommand("TOPIC", {ss(channel)});
        } else {
            session.sendCommand("TOPIC", {ss(channel), ss(text)}, true);
        }
    } else if (name == QLatin1String("whois") || name == QLatin1String("wi")) {
        const QString nick = firstWord(rest).first.isEmpty() && buffer.kind == BufferKind::Query
                                 ? buffer.name
                                 : firstWord(rest).first;
        if (nick.isEmpty()) {
            usage(QStringLiteral("/whois <nick>"));
            return;
        }
        session.sendCommand("WHOIS", {ss(nick)});
    } else if (name == QLatin1String("op") || name == QLatin1String("deop") ||
               name == QLatin1String("voice") || name == QLatin1String("devoice")) {
        const QStringList nicks = rest.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (buffer.kind != BufferKind::Channel || nicks.isEmpty()) {
            usage(QStringLiteral("/%1 <nick> [nick…], in a channel").arg(name));
            return;
        }
        const QChar sign = name.startsWith(QLatin1String("de")) ? QLatin1Char('-') : QLatin1Char('+');
        const QChar mode = name.endsWith(QLatin1String("op")) ? QLatin1Char('o') : QLatin1Char('v');
        std::vector<std::string> params{ss(buffer.name),
                                        ss(QString(sign) + QString(nicks.size(), mode))};
        for (const QString& nick : nicks) {
            params.push_back(ss(nick));
        }
        session.sendCommand("MODE", params);
    } else if (name == QLatin1String("kick") || name == QLatin1String("k")) {
        const auto [nick, reason] = firstWord(rest);
        if (buffer.kind != BufferKind::Channel || nick.isEmpty()) {
            usage(QStringLiteral("/kick <nick> [reason], in a channel"));
            return;
        }
        session.sendCommand("KICK", {ss(buffer.name), ss(nick),
                                     ss(reason.isEmpty() ? nick : reason)},
                            true);
    } else if (name == QLatin1String("mode")) {
        QStringList words = rest.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (words.isEmpty() || (!session.network().isChannel(ss(words.front())) &&
                                !session.network().isMe(ss(words.front())))) {
            if (here.isEmpty()) {
                usage(QStringLiteral("/mode [target] <modes> [args]"));
                return;
            }
            words.prepend(here);
        }
        std::vector<std::string> params;
        for (const QString& word : words) {
            params.push_back(ss(word));
        }
        session.sendCommand("MODE", params);
    } else if (name == QLatin1String("away")) {
        if (rest.isEmpty()) {
            session.sendCommand("AWAY", {});
        } else {
            session.sendCommand("AWAY", {ss(rest)}, true);
        }
    } else if (name == QLatin1String("back")) {
        session.sendCommand("AWAY", {});
    } else if (name == QLatin1String("ctcp")) {
        const auto [to, what] = firstWord(rest);
        if (to.isEmpty() || what.isEmpty()) {
            usage(QStringLiteral("/ctcp <nick> <command>"));
            return;
        }
        session.privmsg(ss(to), "\x01" + ss(what.toUpper()) + "\x01");
    } else if (name == QLatin1String("quit")) {
        net.userQuit = true;
        net.reconnect->stop();
        if (net.link && net.link->connection.isConnected()) {
            net.link->session.quit(ss(rest.isEmpty() ? QStringLiteral("MiracleIRC mobile") : rest));
        }
        emit networksChanged();
    } else {
        // Anything else goes to the server as typed — /quote, /raw, or a
        // command this client has no name for.
        const QString lineText =
            (name == QLatin1String("quote") || name == QLatin1String("raw"))
                ? rest
                : name.toUpper() + (rest.isEmpty() ? QString() : QLatin1Char(' ') + rest);
        const ParseResult parsed = parse(ss(lineText));
        if (parsed.error != ParseError::None) {
            line(net, buffer, Kind::Error, QString(), ss(tr("Could not send: %1").arg(lineText)));
            return;
        }
        session.send(parsed.message);
    }
}

// --- actions from the interface ------------------------------------------------

void IrcClient::openQuery(const QString& nick) {
    if (current_ == nullptr || nick.isEmpty()) {
        return;
    }
    Net& net = *netOf(current_);
    Buffer& target = buffer(net, nick, BufferKind::Query);
    setCurrentIndex(static_cast<int>(rows_.indexOf(&target)));
}

void IrcClient::joinChannel(const QString& channel) {
    if (current_ != nullptr && !channel.isEmpty()) {
        runCommand(*netOf(current_), *current_, QStringLiteral("join"), channel);
    }
}

void IrcClient::closeCurrent() {
    if (current_ == nullptr || current_->kind == BufferKind::Status) {
        return;
    }
    Net& net = *netOf(current_);
    if (current_->kind == BufferKind::Channel && current_->joined && net.registered) {
        net.link->session.part(ss(current_->name));
    }
    closeBuffer(net, current_);
}

void IrcClient::clearCurrent() {
    if (current_ != nullptr) {
        current_->messages->clear();
    }
}

void IrcClient::nickAction(const QString& nick, const QString& action) {
    if (current_ == nullptr || nick.isEmpty()) {
        return;
    }
    runCommand(*netOf(current_), *current_, action, nick);
}

QString IrcClient::completeNick(const QString& text) const {
    const qsizetype space = text.lastIndexOf(QLatin1Char(' '));
    const QString word = text.mid(space + 1);
    if (word.isEmpty()) {
        return text;
    }
    static const QString prefixChars = QStringLiteral("~&@%+");
    for (QString nick : currentNicks()) {
        while (!nick.isEmpty() && prefixChars.contains(nick.front())) {
            nick.remove(0, 1);
        }
        if (nick.startsWith(word, Qt::CaseInsensitive)) {
            // At the start of a line a nick is an address, so it gets a colon.
            return text.left(space + 1) + nick + (space < 0 ? QStringLiteral(": ")
                                                            : QStringLiteral(" "));
        }
    }
    return text;
}

}  // namespace miracle::mobile
