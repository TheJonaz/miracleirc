// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QHash>
#include <QList>
#include <QMainWindow>
#include <QSet>
#include <QString>

#include <vector>

#include "miracle/gui/updatechecker.h"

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
class QNetworkAccessManager;
class QNetworkReply;
class QSslError;
class QAction;
class QToolButton;
class QIcon;

namespace miracle::net {
class Connection;
}

namespace miracle::gui {

class ChannelListDialog;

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

    /// Applies a theme by name ("dark", "light", "mirc"), remembering the
    /// choice so it is restored next launch. The one entry point the Settings
    /// dialog and the persisted preference both go through.
    void applyThemeNamed(const QString& name);
    [[nodiscard]] static Theme themeByName(const QString& name);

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

    /// The connect button wears two faces — Connect when there is no session,
    /// Disconnect when there is — so one button is the whole of that state.
    /// Called wherever connection state changes, next to updateStatusBar.
    void updateConnectAction();
    void toggleConnection();

    /// The channel-list button, which is a /list with a toolbar face on it.
    void requestChannelList();

    /// Favourites: a dropdown of saved channels, joined on click, kept in
    /// QSettings so they outlive the session. The menu is rebuilt on demand
    /// rather than kept in step, because it is only ever seen when opened.
    void rebuildFavouritesMenu();
    void addCurrentToFavourites();
    [[nodiscard]] QStringList favouriteChannels() const;
    void setFavouriteChannels(const QStringList& channels);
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

    /// One row of the command table.
    ///
    /// The table is the only place a command is written down: runCommand
    /// dispatches out of it and /help prints out of it, so a command that
    /// exists is documented and a command that is documented exists. The
    /// previous arrangement kept the two lists apart and left a comment
    /// admitting which one would end up lying.
    struct CommandSpec {
        const char* names;    ///< Space-separated aliases; the first is canonical.
        const char* usage;    ///< Shown by /help, and on a usage error.
        const char* summary;  ///< One line, present tense.
        void (MainWindow::*run)(const QString& target, const QString& rest);
    };

    [[nodiscard]] static const std::vector<CommandSpec>& commandTable();

    /// Complains with the command's own usage line. Every handler that can be
    /// called wrongly goes through here, so the wording cannot drift either.
    void usageError(const QString& target, const QString& name);

    /// The channel this command should act on: `rest`'s first word if it looks
    /// like a channel, otherwise the window we were typed in. Returns empty and
    /// complains if neither is a channel.
    [[nodiscard]] QString channelFor(const QString& target, QString& rest,
                                     const QString& name);

    void cmdJoin(const QString& target, const QString& rest);
    void cmdPart(const QString& target, const QString& rest);
    void cmdPartAll(const QString& target, const QString& rest);
    void cmdHop(const QString& target, const QString& rest);
    void cmdMsg(const QString& target, const QString& rest);
    void cmdNotice(const QString& target, const QString& rest);
    void cmdSay(const QString& target, const QString& rest);
    void cmdMe(const QString& target, const QString& rest);
    void cmdDescribe(const QString& target, const QString& rest);
    void cmdAmsg(const QString& target, const QString& rest);
    void cmdAme(const QString& target, const QString& rest);
    void cmdNick(const QString& target, const QString& rest);
    void cmdAway(const QString& target, const QString& rest);
    void cmdBack(const QString& target, const QString& rest);
    void cmdTopic(const QString& target, const QString& rest);
    void cmdNames(const QString& target, const QString& rest);
    void cmdList(const QString& target, const QString& rest);
    void cmdInvite(const QString& target, const QString& rest);
    void cmdKick(const QString& target, const QString& rest);
    void cmdMode(const QString& target, const QString& rest);
    void cmdOp(const QString& target, const QString& rest);
    void cmdDeop(const QString& target, const QString& rest);
    void cmdVoice(const QString& target, const QString& rest);
    void cmdDevoice(const QString& target, const QString& rest);
    void cmdWhois(const QString& target, const QString& rest);
    void cmdWhowas(const QString& target, const QString& rest);
    void cmdCtcp(const QString& target, const QString& rest);
    void cmdPing(const QString& target, const QString& rest);
    void cmdQuery(const QString& target, const QString& rest);
    void cmdClear(const QString& target, const QString& rest);
    void cmdClose(const QString& target, const QString& rest);
    void cmdServer(const QString& target, const QString& rest);
    void cmdHelp(const QString& target, const QString& rest);
    void cmdRaw(const QString& target, const QString& rest);
    void cmdDisconnect(const QString& target, const QString& rest);
    void cmdQuit(const QString& target, const QString& rest);

    /// /op, /deop, /voice and /devoice are one operation with two knobs. MODE
    /// takes several nicks per line, but only as many as the server's MODES
    /// token allows, so the list is sent in batches of that size.
    void applyPrefixMode(const QString& target, const QString& rest,
                         const QString& name, char mode, bool add);

    void runConnectCommand(const QString& target, const QString& rest);

    /// Sends a WHOIS and remembers where its replies belong.
    void runWhois(const QString& target, const QString& nick);

    /// Renders one numeric of a WHOIS reply, or returns false if this is not
    /// one of them and it should go wherever numerics normally go.
    [[nodiscard]] bool showWhoisNumeric(int code, const QString& text,
                                        const QStringList& params);
    /// Renders the numerics whose content lives in the parameters rather than
    /// the trailing text, where the generic fallback would throw it away.
    [[nodiscard]] bool showListNumeric(int code, const QString& text,
                                       const QStringList& params);
    void showHelp(const QString& target);
    void showConnectDialog();

    /// Checks the CDN for a newer build. Called a few seconds after startup
    /// and never blocks; the reply arrives on a signal.
    void checkForUpdate();

    /// Puts (or updates) the clickable mark in the status bar. Deliberately
    /// not a dialog: a new version is worth noticing, not worth interrupting.
    void showUpdateMark(const UpdateInfo& info);

    /// The status mark was clicked: fetch the .deb, showing progress in the
    /// mark itself rather than in a window.
    void startUpdateDownload();
    void onUpdateDownloadProgress(qint64 received, qint64 total);
    void onUpdateDownloadFinished(QNetworkReply* reply, const QString& savedPath);

    /// Installs the downloaded package through pkexec, the same road the
    /// ident page takes for a privileged step, then asks — this once, because
    /// the user asked to be asked — whether to restart into it.
    void installUpdate(const QString& debPath);
    void offerRestart();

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
    QLabel* statusUpdate_ = nullptr;  ///< The update mark; hidden until there is one.

    QAction* connectAction_ = nullptr;      ///< Connect ⇄ Disconnect, one button.
    QToolButton* favouritesButton_ = nullptr;
    ChannelListDialog* channelList_ = nullptr;  ///< The /list window; created on first use.

    UpdateChecker* updateChecker_ = nullptr;
    QNetworkAccessManager* downloadNet_ = nullptr;
    UpdateInfo pendingUpdate_;  ///< What the mark, if shown, offers to install.

    Theme theme_;
    QString themeName_ = QStringLiteral("dark");
    QHash<QString, ChatWindow*> windows_;
    QHash<QString, QMdiSubWindow*> subWindows_;
    QStringList pendingJoins_;
    bool quitting_ = false;

    // What the Connect dialog opens with next time — the last thing that was
    // asked for, so a failed attempt can be corrected rather than retyped.
    QString lastHost_ = QStringLiteral("irc.libera.chat");
    std::uint16_t lastPort_ = 6697;
    bool lastUseTls_ = true;
    /// True once a server has been connected to and remembered, so Connect
    /// can go straight there instead of opening the dialog.
    bool hasSavedServer_ = false;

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
