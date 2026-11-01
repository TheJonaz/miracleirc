// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QAbstractListModel>
#include <QDateTime>
#include <QStringList>
#include <QVariantMap>

#include <memory>
#include <string_view>
#include <vector>

#include "messagemodel.h"
#include "miracle/eventbus.h"
#include "miracle/events.h"
#include "miracle/net/connection.h"
#include "miracle/session.h"
#include "richtext.h"

class QTimer;

namespace miracle::mobile {

/// One network as the user set it up, kept in QSettings.
struct NetworkConfig {
    QString name;
    QString host;
    int port = 6697;
    bool tls = true;
    bool allowInvalidCertificates = false;
    QString nick;
    QString altNick;
    QString user;
    QString realName;
    QString password;  ///< PASS — what a bouncer such as ZNC logs in with.
    QString saslAccount;
    QString saslPassword;
    QStringList channels;  ///< Joined on every connect.
    bool autoConnect = true;

    [[nodiscard]] QVariantMap toMap() const;
    [[nodiscard]] static NetworkConfig fromMap(const QVariantMap& map);
};

/// The whole client, as the QML sees it: the list of windows across every
/// network (this model's rows), the window in front, and the commands.
///
/// The protocol is libmiracle's, the socket libmiracle-net's, exactly as on
/// the desktop; what lives here is only what a phone shows of it.
class IrcClient : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int currentIndex READ currentIndex WRITE setCurrentIndex NOTIFY currentChanged)
    Q_PROPERTY(miracle::mobile::MessageModel* currentMessages READ currentMessages NOTIFY currentChanged)
    Q_PROPERTY(QString currentTitle READ currentTitle NOTIFY currentChanged)
    Q_PROPERTY(QString currentTopic READ currentTopic NOTIFY currentTopicChanged)
    Q_PROPERTY(QString currentKind READ currentKind NOTIFY currentChanged)
    Q_PROPERTY(QString currentNetwork READ currentNetwork NOTIFY currentChanged)
    Q_PROPERTY(bool currentConnected READ currentConnected NOTIFY networksChanged)
    Q_PROPERTY(QStringList currentNicks READ currentNicks NOTIFY currentNicksChanged)
    Q_PROPERTY(QVariantList networks READ networks NOTIFY networksChanged)
    Q_PROPERTY(int unreadHighlights READ unreadHighlights NOTIFY unreadChanged)
    Q_PROPERTY(QString version READ version CONSTANT)

public:
    enum Role {
        NameRole = Qt::UserRole + 1,
        KindRole,
        NetworkRole,
        NetworkIndexRole,
        UnreadRole,
        HighlightRole,
        ConnectedRole,
        JoinedRole,
    };

    explicit IrcClient(QObject* parent = nullptr);
    ~IrcClient() override;

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] int currentIndex() const;
    void setCurrentIndex(int index);
    [[nodiscard]] MessageModel* currentMessages() const;
    [[nodiscard]] QString currentTitle() const;
    [[nodiscard]] QString currentTopic() const;
    [[nodiscard]] QString currentKind() const;
    [[nodiscard]] QString currentNetwork() const;
    [[nodiscard]] bool currentConnected() const;
    [[nodiscard]] QStringList currentNicks() const;
    [[nodiscard]] QVariantList networks() const;
    [[nodiscard]] int unreadHighlights() const;
    [[nodiscard]] QString version() const;

    /// What was typed in the window in front: a /command, or a message.
    Q_INVOKABLE void sendInput(const QString& text);

    Q_INVOKABLE void connectNetwork(int index);
    Q_INVOKABLE void disconnectNetwork(int index);
    [[nodiscard]] Q_INVOKABLE QVariantMap networkConfig(int index) const;
    /// Saves a network; -1 adds a new one. Returns its index.
    Q_INVOKABLE int saveNetwork(int index, const QVariantMap& config);
    Q_INVOKABLE void removeNetwork(int index);

    Q_INVOKABLE void openQuery(const QString& nick);
    Q_INVOKABLE void joinChannel(const QString& channel);
    /// Leaves a channel, or closes a query; the status window stays.
    Q_INVOKABLE void closeCurrent();
    Q_INVOKABLE void clearCurrent();
    /// A member-list action on `nick` in the window in front: "whois",
    /// "op", "deop", "voice", "devoice", "kick".
    Q_INVOKABLE void nickAction(const QString& nick, const QString& action);
    /// Completes the last word of `text` against the nicks in the window in
    /// front, the way Tab does on the desktop. Returns `text` unchanged when
    /// nothing matches.
    [[nodiscard]] Q_INVOKABLE QString completeNick(const QString& text) const;

    /// The app came back to the front: anything that dropped while it was
    /// away is dialled again now rather than at the end of its backoff.
    void resume();
    /// The app is closing: say goodbye on every network.
    void shutdown();

signals:
    void currentChanged();
    void currentTopicChanged();
    void currentNicksChanged();
    void networksChanged();
    void unreadChanged();
    /// A mention or a private message, for a system notification. Sent even
    /// for the window in front: whether the app itself is in sight is for
    /// the caller to weigh.
    void notify(const QString& title, const QString& text);

private:
    enum class BufferKind { Status, Channel, Query };

    struct Buffer {
        QString name;
        BufferKind kind = BufferKind::Status;
        MessageModel* messages = nullptr;
        QString topic;
        int unread = 0;
        bool highlight = false;
        bool joined = false;
    };

    /// The bus, session and connection for one connect. Remade each time,
    /// so a changed nick or server takes effect on the next connect.
    struct Link {
        explicit Link(SessionConfig config)
            : session(bus, std::move(config)), connection(bus, session) {}
        EventBus bus;
        Session session;
        net::Connection connection;
    };

    struct Net {
        NetworkConfig config;
        std::unique_ptr<Link> link;
        std::vector<std::unique_ptr<Buffer>> buffers;  ///< The status window first.
        QTimer* reconnect = nullptr;
        int attempts = 0;
        bool userQuit = true;
        bool registered = false;
        /// A channel the user asked to join, to bring forward when it does.
        QString switchTo;
    };

    void loadNetworks();
    void storeNetworks() const;
    Net& addNet(NetworkConfig config);
    void dial(Net& net);
    void scheduleReconnect(Net& net);
    void onEvent(Net& net, const Event& event);
    void onNumeric(Net& net, const ev::Numeric& numeric);

    [[nodiscard]] QString displayName(const Net& net) const;
    [[nodiscard]] Buffer* findBuffer(Net& net, const QString& name) const;
    Buffer& buffer(Net& net, const QString& name, BufferKind kind);
    void closeBuffer(Net& net, Buffer* buffer);
    void rebuildRows();
    void touchRow(const Buffer* buffer);
    [[nodiscard]] Net* netOf(const Buffer* buffer) const;
    /// The window in front if it is on `net`, otherwise its status window —
    /// where something with no window of its own goes to be seen.
    Buffer& frontOf(Net& net);

    void line(Net& net, Buffer& buffer, MessageModel::Kind kind, const QString& nick,
              std::string_view text, const std::string& time = {}, bool highlight = false,
              bool linkify = true);
    void runCommand(Net& net, Buffer& buffer, const QString& name, const QString& rest);
    void say(Net& net, Buffer& buffer, const QString& text, bool action);
    [[nodiscard]] bool mentions(const Net& net, std::string_view text) const;
    [[nodiscard]] static QDateTime when(const std::string& time);

    std::vector<std::unique_ptr<Net>> nets_;
    QList<Buffer*> rows_;
    Buffer* current_ = nullptr;
    Ink ink_;
};

}  // namespace miracle::mobile
