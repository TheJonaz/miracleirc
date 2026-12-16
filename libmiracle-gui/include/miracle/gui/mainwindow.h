// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QMainWindow>
#include <QPointer>
#include <QSet>
#include <QString>

#include <memory>
#include <vector>

#include "miracle/fish.h"
#include "miracle/gui/autorule.h"
#include "miracle/gui/panelopacity.h"
#include "miracle/gui/updatechecker.h"

#include "miracle/eventbus.h"
#include "miracle/gui/chatwindow.h"
#include "miracle/gui/serverconnection.h"
#include "miracle/gui/theme.h"
#include "miracle/script.h"
#include "miracle/session.h"

class QMdiArea;
class QMenu;
class QMdiSubWindow;
class QTreeWidget;
class QTreeWidgetItem;
class QLabel;
class QSslCertificate;
class QNetworkAccessManager;
class QNetworkReply;
class QSslError;
class QAction;
class QTimer;
class QToolButton;
class QIcon;
class QSystemTrayIcon;

namespace miracle::net {
class Connection;
}

namespace miracle::gui {

class NotesWindow;
class MediaUploader;

class BanListDialog;
class ChannelListDialog;
class DccManager;

/// The application window: menu bar, tool bar, tree of open windows, and the
/// MDI area they live in.
///
/// It subscribes to the event bus like anything else — it holds no privileged
/// path to the session, and every line it displays arrived as an event that a
/// script will be able to intercept first.
class MainWindow : public QMainWindow, private script::Host {
    Q_OBJECT

public:
    /// `config` is the identity the first network opens with. The window owns
    /// its networks now, rather than being handed one from outside.
    explicit MainWindow(SessionConfig config, QWidget* parent = nullptr);
    ~MainWindow() override;

    void setTheme(Theme theme);

    /// Applies a theme by name ("dark", "light", "mirc"), remembering the
    /// choice so it is restored next launch. The one entry point the Settings
    /// dialog and the persisted preference both go through.
    void applyThemeNamed(const QString& name);
    [[nodiscard]] static Theme themeByName(const QString& name);

    /// Opens a window for `channel` and joins it once registered.
    void autoJoin(const QString& channel);

    /// Dials every network that was open at the last clean shutdown, each in
    /// its own window, rejoining the channels it was on. Called once at
    /// startup; does nothing when there is nothing saved.
    void restoreOpenNetworks();

    /// `allowInvalidCertificates` is passed on to the connection for this
    /// attempt. It is decided per connect rather than remembered as a global
    /// setting: accepting one server's self-signed certificate is not consent
    /// to accept the next one's.
    void connectToServer(const QString& host, std::uint16_t port, bool useTls,
                         bool allowInvalidCertificates = false);

protected:
    void closeEvent(QCloseEvent* event) override;

    /// Coming back to the client counts as reading the window that is in
    /// front: its activity mark goes, rather than sitting there coloured
    /// while the user looks straight at it.
    void changeEvent(QEvent* event) override;

private:
    void buildMenus();
    void buildToolBar();

    /// Keeps the toolbar Connect button's tooltip in step with whether the
    /// active network is connected. The button always opens the Connect dialog
    /// — a second network is opened the same way as the first — so only the
    /// tooltip changes. Called wherever connection state changes, next to
    /// updateStatusBar.
    void updateConnectAction();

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

    /// Wires a network's bus, socket diagnostics and certificate prompt to the
    /// window. Called once per network, and the closure it installs on the bus
    /// remembers which network the events it delivers belong to.
    void registerServer(ServerConnection* server);

    /// Opens a second (or third...) network: builds a ServerConnection with
    /// `config`, registers it, gives it a status window, makes it active, and
    /// returns it. `displayName` labels its tree node until the server reports
    /// its real network name. It does not connect — the caller does that.
    ServerConnection* addServer(SessionConfig config, const QString& displayName);

    /// Dials `server` again after a backoff, unless the drop was asked for.
    /// Called on an unexpected Disconnected; the delay grows with each failed
    /// attempt and is capped, so a server that is down does not get hammered.
    void scheduleReconnect(ServerConnection* server);

    /// Writes out the networks currently open — where each dialled and which
    /// channels it is on — so restoreOpenNetworks can dial them again. Called
    /// as the client closes, and (through scheduleSessionSave) whenever that
    /// set changes, so a client that never closes cleanly is not restored
    /// from a snapshot taken days of joins and parts ago.
    void saveOpenNetworks();
    void scheduleSessionSave();

    /// Playing a text file — ASCII art, usually — into a channel or query, a
    /// line at a time with a pause between, so the server's flood limit is
    /// never reached. One playback per network at a time, for the same
    /// reason: two at once would double the rate.
    struct Playback {
        ServerConnection* server = nullptr;
        QString target;
        QString name;  ///< The file's name, for the messages about it.
        QStringList lines;
        int next = 0;
    };
    void choosePlaybackFile(ServerConnection* server, const QString& target);
    void startPlayback(ServerConnection* server, const QString& target, const QString& path);
    void stopPlayback(const QString& key);
    void playbackTick();

    /// Keeps `server->channels` in step with our own joins and parts.
    void rememberChannel(ServerConnection* server, const QString& channel);
    void forgetChannel(ServerConnection* server, const QString& channel);

    /// `server` is the network the event arrived on — the one whose session it
    /// concerns, which is not always the active one.
    void onEvent(ServerConnection* server, const Event& event);

    // Window operations come in pairs: a version that names the network
    // explicitly — used by onEvent, where the event's network is not always
    // the active one — and a target-only version that acts on the active
    // network, which is what the command handlers and the tree want.
    [[nodiscard]] ChatWindow* statusWindow(ServerConnection* server);
    [[nodiscard]] ChatWindow* statusWindow();
    [[nodiscard]] ChatWindow* findWindow(ServerConnection* server, const QString& target) const;
    [[nodiscard]] ChatWindow* findWindow(const QString& target) const;
    /// Opens `target`'s window, or returns the one already open. `background`
    /// leaves the window in front where it is — a stranger's private message
    /// should not take the edit box away mid-sentence.
    ChatWindow* openWindow(ServerConnection* server, const QString& target, WindowKind kind,
                           bool background = false);
    ChatWindow* openWindow(const QString& target, WindowKind kind);
    /// Puts a line from `server` that belongs to no window of its own in the
    /// window in front, where it will be seen. That window may be on another
    /// network — someone sat in an EFnet channel still wants the IRCnet
    /// notice — and then the line says which network it came from. With no
    /// window in front it goes to the network's status window.
    void appendInFront(ServerConnection* server, LineKind kind, const QString& source,
                       const QString& text);
    /// Sends the channels a restored session asked for — once it is clear
    /// which network this connection actually reached.
    void flushPendingJoins(ServerConnection* server);

    /// Whether this network is still open. A deferred callback holds a bare
    /// pointer, and the network may have been closed in the meantime.
    [[nodiscard]] bool ownsServer(const ServerConnection* server) const;

    /// Takes a sub-window out of the area, bringing forward the window used
    /// before it rather than whichever QMdiArea would pick.
    void removeSubWindow(QMdiSubWindow* sub);

    /// Keeps the window in front maximised, unless the user has tiled or
    /// cascaded. Called wherever the front window can change.
    void settleWindows();

    /// Marks the window in front, and unmarks the others.
    void markActiveWindow(QMdiSubWindow* active);

    /// Disconnects a network, closes its windows and drops it. The last
    /// network is emptied rather than dropped — the client needs one.
    void closeNetwork(ServerConnection* server);

    /// Leaves whatever the window is for and closes it: a part for a channel
    /// still joined, a plain close for anything else.
    void leaveWindow(ServerConnection* server, const QString& target);
    void closeWindow(ServerConnection* server, const QString& target);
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

    /// How an operator command's words become a protocol line. The servers
    /// disagree about argument order — ratbox and its heirs put a ban's
    /// duration first, Unreal and InspIRCd after the mask — so nothing is
    /// reordered; what matters is that a reason with spaces in it arrives
    /// as one trailing parameter rather than as its first word.
    enum class OperForm {
        Pass,      ///< The words as typed.
        Trailing,  ///< `lead` words, then the rest as one trailing parameter.
        Line,      ///< A ban: [duration] mask [duration] [ON server] reason.
        Confirm,   ///< As typed, after asking — it takes a server down.
        Oper,      ///< OPER name password, echoed without the password.
    };

    /// One row of the operator table: a command the server, not the client,
    /// carries out, so there is nothing to do but send it the right shape.
    struct OperSpec {
        const char* names;     ///< Space-separated aliases.
        const char* verb;      ///< The protocol command.
        const char* usage;
        const char* summary;
        OperForm form;
        int lead;              ///< Words before the trailing part, and the minimum.
        const char* fallback;  ///< Trailing text when none is given, or null.
    };

    [[nodiscard]] static const std::vector<OperSpec>& operTable();

    /// Questions any user may ask a server (MOTD, LUSERS, WHO, ...), in the
    /// same shape as the operator table but sent without an echo.
    [[nodiscard]] static const std::vector<OperSpec>& queryTable();

    /// Fills the menu bar's Oper menu for the active network.
    void populateOperMenu(QMenu* menu);

    /// Runs `name` from the operator table. False if it is not there.
    bool runOperCommand(const QString& target, const QString& name, const QString& rest);

    /// Whether this network has made us an IRC operator — 381, or +o on our
    /// own nick — which puts the operator section on the nick menus.
    void setOper(ServerConnection* server, bool oper);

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
    void cmdLinks(const QString& target, const QString& rest);
    void cmdAutoOp(const QString& target, const QString& rest);
    void cmdAutoVoice(const QString& target, const QString& rest);
    void editAutoRules(const QString& target, const QString& rest, char mode);
    void cmdBan(const QString& target, const QString& rest);
    void cmdUnban(const QString& target, const QString& rest);
    void setBan(const QString& target, const QString& rest, bool on);
    void cmdKickban(const QString& target, const QString& rest);
    void cmdKick(const QString& target, const QString& rest);
    void cmdMode(const QString& target, const QString& rest);
    void cmdOp(const QString& target, const QString& rest);
    void cmdDeop(const QString& target, const QString& rest);
    void cmdVoice(const QString& target, const QString& rest);
    void cmdDevoice(const QString& target, const QString& rest);
    void cmdWhois(const QString& target, const QString& rest);
    void cmdWhowas(const QString& target, const QString& rest);
    void cmdCtcp(const QString& target, const QString& rest);
    void cmdBinary(const QString& target, const QString& rest);
    void cmdPing(const QString& target, const QString& rest);
    void cmdQuery(const QString& target, const QString& rest);
    void cmdClear(const QString& target, const QString& rest);
    void cmdClose(const QString& target, const QString& rest);
    void cmdIgnore(const QString& target, const QString& rest);
    void cmdUnignore(const QString& target, const QString& rest);
    void cmdDcc(const QString& target, const QString& rest);
    void cmdAlias(const QString& target, const QString& rest);
    void cmdUnalias(const QString& target, const QString& rest);
    void cmdSetKey(const QString& target, const QString& rest);
    void cmdDelKey(const QString& target, const QString& rest);
    void cmdShowKey(const QString& target, const QString& rest);
    void cmdKeyx(const QString& target, const QString& rest);

    /// FiSH keys live in the settings as "network<US>target<US>cbc:key"
    /// entries under fish/keys; the session holds the current network's.
#ifdef MIRACLE_HAVE_FISH
    /// The active network's FiSH module, or nothing (and says why) when it
    /// is not switched on.
    FishModule* fishHere(const QString& target);
#endif
    void cmdModule(const QString& target, const QString& rest);
    [[nodiscard]] static bool moduleEnabled(const QString& name);
    /// Loads or unloads each module on every network, as the settings say.
    void applyModules();
    [[nodiscard]] static QString fishNetworkId(ServerConnection* server);
    void ensureFishKeys(ServerConnection* server);
    void storeFishKey(ServerConnection* server, const QString& target, const fish::Key* key);
    void cmdOn(const QString& target, const QString& rest);
    void cmdScripts(const QString& target, const QString& rest);
    void cmdLoad(const QString& target, const QString& rest);
    void cmdUnload(const QString& target, const QString& rest);
    void cmdReload(const QString& target, const QString& rest);
    void cmdScriptEditor(const QString& target, const QString& rest);

    // --- scripting (scripting.cpp) -----------------------------------------

    /// Runs one of the client's own commands, or of the server operator's;
    /// false if `name` is neither.
    bool runBuiltin(const QString& target, const QString& name, const QString& rest);

    /// Starts the engine: the typed aliases and handlers, the saved
    /// variables, every script that was loaded last time, then on START.
    void initScripting();
    /// The folder scripts live in, created if need be.
    [[nodiscard]] static QString scriptsDir();
    /// A script's file from what was typed: a name in the scripts folder,
    /// with or without .mrc, or a path.
    [[nodiscard]] static QString scriptPath(const QString& typed);
    /// Reads and loads a script file, reporting to `target`. True on success.
    bool loadScriptFile(const QString& path, const QString& target, bool announce);
    /// The /alias and /on definitions, as the script named "typed".
    script::Engine::LoadResult loadTypedScript();
    void rememberLoadedScripts();

    /// What a script run on `server` from `window` starts with.
    [[nodiscard]] script::Context scriptContext(ServerConnection* server,
                                                const QString& window) const;
    /// Fires a script event; true if a handler halted it.
    bool fireScript(ServerConnection* server, const char* event, script::Context context,
                    const QString& text = QString());
    /// Fires OP/DEOP/VOICE/DEVOICE and MODE for a channel mode change.
    bool fireModeScripts(ServerConnection* server, const ev::ModesChanged& change);
    /// Arms the timer that runs the next due /timer, if there is one.
    void scheduleScriptTimers();
    void saveScriptGlobals();
    [[nodiscard]] ServerConnection* serverFor(const script::Context& context) const;

    // script::Host
    bool command(std::string_view name, std::string_view args,
                 const script::Context& context) override;
    void echo(std::string_view window, std::string_view text,
              const script::Context& context) override;
    std::optional<std::string> identifier(std::string_view name,
                                          const std::vector<std::string>& args,
                                          const script::Context& context) override;
    std::optional<bool> condition(std::string_view op, std::string_view left,
                                  std::string_view right, const script::Context& context) override;
    void error(std::string_view text, const script::Context& context) override;
    void globalsChanged() override;

    /// True when a message from `from` should be suppressed, i.e. its
    /// nick!user@host matches a mask on the ignore list.
    [[nodiscard]] bool isIgnored(const Prefix& from) const;

    /// Flood protection. Counts a line from `from`, said in `where`, and when
    /// it is one more than flood/lines inside flood/seconds puts the sender's
    /// host on the temporary ignore list for flood/minutes and says so there.
    /// True when the line should be dropped.
    bool floodCheck(ServerConnection* server, const Prefix& from, const QString& where);

    /// Whether `text`, said on `server`, should catch the eye: our nick when
    /// that is switched on, or any of the extra words, as whole words.
    [[nodiscard]] bool isHighlight(ServerConnection* server, const QString& text) const;

    /// Reads the highlight settings into highlightOwnNick_/highlightWords_.
    void loadHighlights();

    /// The channel mode letter `nick` holds here — 'o', 'v', 'h'… — or nul.
    [[nodiscard]] char heldMode(ServerConnection* server, const QString& channel,
                                const QString& nick) const;

    /// Hands out op or voice to someone who just joined, when a rule says so
    /// and we hold enough to do it.
    void applyAutoModes(ServerConnection* server, const QString& channel, const Prefix& who);

    /// Someone said something in a channel: if it is the operit word, in a
    /// channel it is allowed in, and we can give op there, asks the server
    /// with a WHOIS whether they are an IRC operator.
    void checkOperit(ServerConnection* server, const QString& channel, const QString& nick,
                     const QString& text);
    /// Reads a WHOIS reply about someone who asked for op, and gives it
    /// when the reply ends having said they are an operator. Returns whether
    /// the line was ours alone, and so is not to be shown.
    bool operitNumeric(ServerConnection* server, int code, const QStringList& params);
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
    /// Opens the ban and exception lists of `channel` on `server` (or raises
    /// them if open) and asks the server for both.
    void openBanList(ServerConnection* server, const QString& channel);
    /// Sets the clock's text to now, and its timer to the next whole minute.
    void tickClock();
    /// A month calendar under the clock, today marked, gone on the next click.
    void showCalendar();
    /// Asks for one list, 'b' or 'e', into an open ban-list window.
    void requestBanList(ServerConnection* server, const QString& channel, char mode);
    /// 367/368 and 348/349: into the channel's ban-list window when it is
    /// open, otherwise as lines in the channel.
    bool banListNumeric(ServerConnection* server, int code, const QStringList& params);

    /// Renders the numerics whose content lives in the parameters rather than
    /// the trailing text, where the generic fallback would throw it away.
    [[nodiscard]] bool showListNumeric(int code, const QString& text,
                                       const QStringList& params);
    void showHelp(const QString& target);
    void showConnectDialog();

    /// Opens the server list, and connects to the chosen saved network —
    /// applying its identity, auto-join and perform — when Connect is pressed.
    void showServerList();

    /// Opens the Options dialog, wired so that a theme pick and any colour
    /// tweak apply live behind it. The one entry point the menu and the
    /// toolbar both use, so neither can forget to connect a signal.
    void openSettings();

    /// The named theme with the user's saved per-colour overrides laid on top.
    /// A theme is a starting point; the Colors page lets a role be nudged from
    /// there, and the tweak is remembered against that theme's name.
    [[nodiscard]] Theme themeWithOverrides(const QString& name) const;

    /// Saves one colour override for the current theme and reapplies, so the
    /// change shows at once. An invalid colour clears that role's override.
    void setColorOverride(const QString& roleId, const QColor& color);

    /// Forgets every colour override for the current theme, putting it back to
    /// how it ships.
    void resetThemeColors();

    /// Applies the panel opacity to the tree, the MDI area and every chat
    /// window's panels, leaving the menu, toolbar and status bar solid. Below
    /// 100 the window is translucent and the desktop shows through the panels.
    void showNotes();

    /// The share button's four ways in: a file from disk, a rectangle of the
    /// desktop, the whole desktop, or this window. All four end in
    /// uploadImage/uploadBytes.
    void uploadFromDisk();
    void shootRegion();
    void shootDesktop();
    void shootThisWindow();
    void uploadImage(const QPixmap& shot);
    void uploadBytes(const QByteArray& bytes, const QString& filename, const QString& type);

    /// Puts `url` where the user can send it: into the window in front, at
    /// the caret, or straight out when the setting says so.
    void deliverUploadedLink(const QUrl& url);
    void applyPanelOpacity();

    /// Where the window sat on the desktop, kept across runs. Saved when the
    /// client closes and put back before it is first shown.
    void saveWindowPlacement();
    void restoreWindowPlacement();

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

    /// Appends to `target`'s window on `server`, or to that network's status
    /// window when there is none. Nothing is ever silently dropped. The
    /// target-only overload acts on the active network.
    void appendTo(ServerConnection* server, const QString& target, LineKind kind,
                  const QString& source, const QString& text,
                  const QString& prefixes = QString(), bool detectLinks = true);
    void appendTo(const QString& target, LineKind kind, const QString& source,
                  const QString& text, const QString& prefixes = QString(),
                  bool detectLinks = true);

    /// The status prefix (@, +, …) `nick` carries in `channel` on this
    /// network, or empty when they carry none or it is not a channel.
    [[nodiscard]] QString prefixIn(ServerConnection* server, const QString& channel,
                                   const QString& nick) const;
    void appendToAll(ServerConnection* server, const std::vector<std::string>& targets,
                     LineKind kind, const QString& source, const QString& text);

    void refreshUsers(ServerConnection* server, const QString& channel);
    void refreshUsers(const QString& channel);

    /// Beeps and raises a desktop notification for a mention or a private
    /// message, each as its own switch allows, and neither while notifications
    /// as a whole are off. The popup needs a system tray to show in.
    void notify(const QString& title, const QString& body);

    /// Appends one line to `target`'s log file for `server`, when logging is
    /// switched on. The plain text is written — colour codes stripped — under
    /// a per-network directory, one file per window.
    void logLine(ServerConnection* server, const QString& target, const QDateTime& when,
                 LineKind kind, const QString& source, const QString& text);
    void refreshTree();
    void updateStatusBar();

    /// Folded so that window lookup agrees with the network about which names
    /// are the same name. `key` uses the active network's case mapping.
    [[nodiscard]] QString key(const QString& target) const;

    /// The map key a window is filed under: the network it belongs to, then
    /// its folded target. Scoping by network is what lets the same channel
    /// name be open on two networks at once. An empty target is that network's
    /// status window.
    [[nodiscard]] QString windowKey(ServerConnection* server, const QString& target) const;

    // The open networks. Declared before active_, which points into this
    // vector, because member initialisation follows declaration order.
    std::vector<std::unique_ptr<ServerConnection>> servers_;

    // The active network — the one input acts on, the toolbar reflects, and
    // the target-only window operations resolve against. It always points at
    // one of servers_; a window's activation moves it (see activateWindow).
    ServerConnection* active_ = nullptr;

    QMdiArea* mdi_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    QLabel* statusNick_ = nullptr;
    QLabel* statusServer_ = nullptr;
    QLabel* statusLag_ = nullptr;
    QLabel* statusUpdate_ = nullptr;  ///< The update mark; hidden until there is one.
    /// The clock at the right end of the status bar: date and time, a click
    /// opens a calendar. View → Clock hides it.
    QToolButton* statusClock_ = nullptr;
    QTimer* clockTimer_ = nullptr;

    QAction* connectAction_ = nullptr;      ///< Connect ⇄ Disconnect, one button.
    QToolButton* favouritesButton_ = nullptr;
    ChannelListDialog* channelList_ = nullptr;  ///< The /list window; created on first use.
    /// Open ban-list windows, by windowKey of their channel. Each deletes
    /// itself on close, which clears its entry here.
    QHash<QString, QPointer<BanListDialog>> banLists_;
    DccManager* dccManager_ = nullptr;          ///< DCC file transfers.

    QSystemTrayIcon* tray_ = nullptr;  ///< For desktop notifications; null when unavailable.

    UpdateChecker* updateChecker_ = nullptr;
    QNetworkAccessManager* downloadNet_ = nullptr;
    UpdateInfo pendingUpdate_;  ///< What the mark, if shown, offers to install.

    Theme theme_;
    QString themeName_ = QStringLiteral("dark");
    NotesWindow* notesWindow_ = nullptr;  ///< Made on first use, then kept.
    MediaUploader* uploader_ = nullptr;   ///< Made on first use, then kept.
    QAction* uploadAction_ = nullptr;     ///< Disabled while an upload runs.
    PanelOpacity panelOpacity_;  ///< Per-panel translucency; 100 = solid.

    /// The sliders' opacity, capped by the theme's own (the Transparent theme
    /// draws every panel at most 55% solid). What is actually applied.
    [[nodiscard]] PanelOpacity effectiveOpacity() const;
    QHash<QString, ChatWindow*> windows_;
    QHash<QString, QMdiSubWindow*> subWindows_;
    bool quitting_ = false;
    QTimer* sessionSaveTimer_ = nullptr;  ///< Coalesces scheduleSessionSave.
    QHash<QString, Playback> playbacks_;  ///< By windowKey.
    QTimer* playbackTimer_ = nullptr;

    /// Window → Tile or Cascade was chosen, and no window has been maximised
    /// since. Until then the client leaves the layout alone; otherwise the
    /// window in front is always maximised.
    bool tiled_ = false;

    /// The timestamp appendTo stamps the next line with, set for the duration
    /// of one event to its IRCv3 server-time and cleared after. Invalid means
    /// "stamp as now" — the common case, and every case outside onEvent.
    QDateTime nextLineTime_;
    /// Like nextLineTime_: whether the event being shown arrived encrypted.
    bool nextLineEncrypted_ = false;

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
    /// No line of the WHOIS in flight has been shown yet, so the next one
    /// opens the block — with a little space before it.
    bool whoisFresh_ = false;

    /// Sets the whois block apart: half a line of space after the newest
    /// line in the window it is answering in.
    void padWhoisWindow();

    /// Certificates the user has trusted this run, keyed by host and digest.
    /// Kept for the lifetime of the process and no longer: reconnecting to
    /// the same server should not ask twice, and the next run should not
    /// inherit a decision made about a certificate it has not seen.
    QSet<QString> trustedCertificates_;

    /// Ignore masks (nick!user@host, wildcards allowed), matched against the
    /// sender of every incoming message. Loaded at startup and persisted on
    /// each /ignore or /unignore. Kept as read: a message from a match never
    /// reaches a window.
    QStringList ignoreMasks_;
    /// Flood protection: when each host was last heard from (ms since the
    /// epoch, oldest first), and the masks it has ignored with when each one
    /// lapses. In memory only — a restart forgives.
    QHash<QString, QList<qint64>> floodSeen_;
    QHash<QString, QDateTime> floodIgnores_;
    QList<AutoRule> autoRules_;  ///< Auto-op and auto-voice, by hostmask.

    /// What highlights a line. Kept here rather than read per line, and
    /// reloaded when the Highlight page changes them.
    bool highlightOwnNick_ = true;
    QStringList highlightWords_;

    /// The scripting engine, and what drives it: the timer that runs
    /// /timer commands when they are due, and the one that saves the
    /// variables a moment after they change rather than on every /inc.
    std::unique_ptr<script::Engine> scripts_;
    /// Set while a network's perform lines run: those are not typed, and on
    /// INPUT is for what is.
    bool inPerform_ = false;
    QTimer* scriptTimer_ = nullptr;
    QTimer* globalsSaveTimer_ = nullptr;
    QPointer<QWidget> scriptEditor_;
};

}  // namespace miracle::gui
