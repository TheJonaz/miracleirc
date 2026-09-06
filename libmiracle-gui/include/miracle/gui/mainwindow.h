// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QHash>
#include <QList>
#include <QMainWindow>
#include <QSet>
#include <QString>

#include "miracle/eventbus.h"
#include "miracle/gui/chatwindow.h"
#include "miracle/gui/theme.h"
#include "miracle/session.h"

class QMdiArea;
class QMdiSubWindow;
class QTreeWidget;
class QTreeWidgetItem;
class QLabel;
class QSslCertificate;
class QSslError;

namespace miracle::net {
class Connection;
}

namespace miracle::gui {

/// The application window: menu bar, tool bar, tree of open windows, and the
/// MDI area they live in.
///
/// It subscribes to the event bus like anything else — it holds no privileged
/// path to the session, and every line it displays arrived as an event that a
/// script will be able to intercept first.
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    MainWindow(EventBus& bus, Session& session, net::Connection& connection,
               QWidget* parent = nullptr);
    ~MainWindow() override;

    void setTheme(Theme theme);

    /// Opens a window for `channel` and joins it once registered.
    void autoJoin(const QString& channel);

    /// `allowInvalidCertificates` is passed on to the connection for this
    /// attempt. It is decided per connect rather than remembered as a global
    /// setting: accepting one server's self-signed certificate is not consent
    /// to accept the next one's.
    void connectToServer(const QString& host, std::uint16_t port, bool useTls,
                         bool allowInvalidCertificates = false);

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void buildMenus();
    void buildToolBar();
    void buildTree();
    void buildStatusBar();

    void onEvent(const Event& event);

    [[nodiscard]] ChatWindow* statusWindow();
    [[nodiscard]] ChatWindow* findWindow(const QString& target) const;
    ChatWindow* openWindow(const QString& target, WindowKind kind);
    void closeWindow(const QString& target);
    void activateWindow(ChatWindow* window);
    [[nodiscard]] ChatWindow* activeWindow() const;

    void handleInput(const QString& target, const QString& text);
    void runCommand(const QString& target, const QString& name, const QString& rest);
    void runConnectCommand(const QString& target, const QString& rest);

    /// Sends a WHOIS and remembers where its replies belong.
    void runWhois(const QString& target, const QString& nick);

    /// Renders one numeric of a WHOIS reply, or returns false if this is not
    /// one of them and it should go wherever numerics normally go.
    [[nodiscard]] bool showWhoisNumeric(int code, const QString& text,
                                        const QStringList& params);
    void showHelp(const QString& target);
    void showConnectDialog();

    /// Asks the user about a certificate that did not validate, remembering
    /// the answer for the rest of the session. Called from the transport
    /// while the handshake is paused, so it must answer before it returns.
    bool confirmCertificate(const QString& host, const QList<QSslError>& errors,
                            const QSslCertificate& certificate);

    /// Appends to `target`'s window, or to the status window when there is no
    /// window for it. Nothing is ever silently dropped.
    void appendTo(const QString& target, LineKind kind, const QString& source,
              const QString& text, const QString& prefixes = QString());
    void appendToAll(const std::vector<std::string>& targets, LineKind kind,
                        const QString& source, const QString& text);

    void refreshUsers(const QString& channel);
    void refreshTree();
    void updateStatusBar();

    /// Folded so that window lookup agrees with the network about which names
    /// are the same name.
    [[nodiscard]] QString key(const QString& target) const;

    EventBus& bus_;
    Session& session_;
    net::Connection& connection_;
    EventBus::Token token_ = 0;

    QMdiArea* mdi_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    QTreeWidgetItem* networkItem_ = nullptr;
    QLabel* statusNick_ = nullptr;
    QLabel* statusServer_ = nullptr;
    QLabel* statusLag_ = nullptr;

    Theme theme_;
    QHash<QString, ChatWindow*> windows_;
    QHash<QString, QMdiSubWindow*> subWindows_;
    QStringList pendingJoins_;
    bool quitting_ = false;

    // What the Connect dialog opens with next time — the last thing that was
    // asked for, so a failed attempt can be corrected rather than retyped.
    QString lastHost_ = QStringLiteral("irc.libera.chat");
    std::uint16_t lastPort_ = 6697;
    bool lastUseTls_ = true;

    /// Where the replies to the WHOIS now in flight should be written —
    /// the window it was asked from, so that looking someone up in a channel
    /// answers in that channel rather than in a status window nobody has in
    /// front of them. Empty when no WHOIS is outstanding.
    QString whoisTarget_;
    bool whoisOutstanding_ = false;

    /// Certificates the user has trusted this run, keyed by host and digest.
    /// Kept for the lifetime of the process and no longer: reconnecting to
    /// the same server should not ask twice, and the next run should not
    /// inherit a decision made about a certificate it has not seen.
    QSet<QString> trustedCertificates_;
};

}  // namespace miracle::gui
